// A durable, per-operation owner for *only* this plugin's temporary files.
// The game ledger is authoritative for native submission and completion.
import { randomUUID } from "node:crypto";
import { link, lstat, mkdir, open, readdir, realpath, rename, rmdir, unlink } from "node:fs/promises";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { setTimeout as wait } from "node:timers/promises";
import { buildId } from "./mcp-server/dist/protocol.js";

const root=dirname(fileURLToPath(import.meta.url)), directory=join(root,"logs","Host-operations");
const idPattern=/^[a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12}$/u;
const ownerPattern=/^([1-9][0-9]{0,9})-([0-9a-f-]{36})\.lock$/u;
const exact=async path=>(await realpath(path)).toLowerCase()===path.toLowerCase();
const filename=id=>join(directory,id+".json");

export function fileStamp(s) {
  if(!s.isFile()||!s.ino||typeof s.dev!=="bigint"||s.dev<0n)throw Error("stage_file_identity_unavailable");
  return [s.dev,s.ino,s.size,s.mtimeNs,s.ctimeNs].map(n=>n.toString(36)).join(".");
}

async function ensure(path,create){
  if(create)try{await mkdir(path);}catch(e){if(e.code!=="EEXIST")throw e;}
  if(!(await lstat(path)).isDirectory()||!await exact(path))throw Error("unsafe_host_journal_directory");
}

async function prepare(create=false){
  try{
    await ensure(join(root,"logs"),create);
    await ensure(directory,create);
    return true;
  }catch(error){if(!create&&error.code==="ENOENT")return false;throw error;}
}

async function read(id){
  if(!idPattern.test(id))throw Error("invalid_operation_id");
  const path=filename(id);
  let stat;
  try{stat=await lstat(path,{bigint:true});}
  catch(error){if(error.code==="ENOENT")return null;throw error;}
  if(!stat.isFile()||stat.size>16384n||!await exact(path))throw Error("invalid_host_operation_record");
  const file=await open(path,"r");
  try{
    if(fileStamp(stat)!==fileStamp(await file.stat({bigint:true})))throw Error("host_operation_record_changed");
    const record=JSON.parse(await file.readFile("utf8"));
    if(record?.schema!==1||record.operation_id!==id||typeof record.action!=="string"||
        typeof record.host_scope!=="string"||!/^[0-9]+\.[0-9]+$/u.test(record.host_process)||
        typeof record.phase!=="string"||!idPattern.test(record.owner)||typeof record.final!=="boolean")
      throw Error("invalid_host_operation_record");
    return record;
  }finally{await file.close();}
}

async function publish(record,initial){
  const path=filename(record.operation_id),temp=join(directory,"."+randomUUID()+".tmp");
  const data=JSON.stringify(record)+"\n";
  if(Buffer.byteLength(data)>16384)throw Error("host_operation_record_limit");
  const handle=await open(temp,"wx");
  try{
    try{await handle.writeFile(data);await handle.sync();}finally{await handle.close();}
    if(initial)await link(temp,path);
    else{
      const current=await read(record.operation_id);
      if(current?.owner!==record.owner||current.sequence!==record.sequence-1)throw Error("host_stage_owner_changed");
      await rename(temp,path);
    }
  }finally{try{await unlink(temp);}catch(e){if(e.code!=="ENOENT")throw e;}}
}

// Windows may briefly deny an atomic rename while another process has the
// journal open. Retry only file publication, never the game operation.
async function save(record,initial){
  for(let attempt=0;;attempt++){
    try{return await publish(record,initial);}
    catch(error){
      const code=error.code;
      if(!code)throw error;
      // The rename/link may already have succeeded before temp cleanup.
      const current=await read(record.operation_id).catch(()=>undefined);
      if(current?.owner===record.owner&&current.sequence===record.sequence&&current.phase===record.phase)return;
      if(attempt>=3||!["EACCES","EBUSY","EPERM","EAGAIN"].includes(code))
        throw Error("host_journal_write_"+code.toLowerCase(),{cause:error});
      await wait(20*(2**attempt));
    }
  }
}

// Ordinary control operations persist their intent, then a submitting
// marker, before the first native write. Staged files have earlier effects.
export const planningOnly=record=>record?.phase==="planning"&&record.sequence===0&&!record.final&&
  record.intent?.action===record.action;

// Reclaim only a dead writer's own lock. A simultaneous recovery cannot
// delete a replacement's different UUID. An unidentified lock is retained.
async function acquire(id) {
  // A fully populated directory becomes visible at once. An interruption
  // during creation cannot strand an ownerless lock at the canonical path.
  const lock=join(directory,id+".busy"),token=randomUUID();
  const temp=join(directory,".claim-"+token),owner=process.pid+"-"+token+".lock";
  await mkdir(temp);
  let marker=false,published=false;
  try{
    const file=await open(join(temp,owner),"wx");
    marker=true;
    await file.close();
    for(let attempt=0;attempt<2&&!published;++attempt){
      try{await rename(temp,lock);published=true;break;}
      catch(error){
        if(!["EEXIST","ENOTEMPTY","EPERM","EACCES"].includes(error.code))throw error;
        if(attempt)throw Error("host_operation_busy");
        try{
          await ensure(lock,false);
          const files=await readdir(lock);
          const match=files.length===1?ownerPattern.exec(files[0]):null;
          if(!match||!idPattern.test(match[2]))throw Error("host_stage_owner_unknown");
          let gone=false;
          try{process.kill(Number(match[1]),0);}catch(e){gone=e.code==="ESRCH";}
          if(!gone)throw Error("host_operation_busy");
          const old=join(lock,match[0]);
          if(!(await lstat(old)).isFile()||!await exact(old))throw Error("host_stage_owner_unknown");
          await unlink(old);
          await rmdir(lock);
        }catch(error){if(error.code!=="ENOENT")throw error;}
      }
    }
    if(!published)throw Error("host_operation_busy");
    return async()=>{await unlink(join(lock,owner));await rmdir(lock);};
  }finally{
    if(!published){
      if(marker)await unlink(join(temp,owner));
      await rmdir(temp);
    }
  }
}

export async function withJournal(host,id,task,onPending=()=>{}){
  if(!idPattern.test(id))throw Error("invalid_operation_id");
  if(!/^[0-9]+\.[0-9]+$/u.test(host.host_process)||!host.host_scope)throw Error("host_process_identity_required");
  await prepare(true);
  const unlock=await acquire(id);
  try{
    let record=await read(id);
    // A pre-existing unfinished ID is lookup-only even if the current caller
    // loses its pipe before seeing the original native receipt.
    if(record&&!record.final&&!planningOnly(record))onPending();
    const journal={
      get record(){return record;},
      async begin(action,details){
        if(record)throw Error("host_operation_already_recorded");
        const value={...details,schema:1,owner:randomUUID(),operation_id:id,action,build:buildId,
          host_process:host.host_process,host_scope:host.host_scope,created_ms:Date.now(),
          phase:"planning",sequence:0,final:false};
        await save(value,true);
        record=value;
        // No native request or game file mutation precedes this durable point.
        if(!planningOnly(record))onPending();
      },
      async mark(phase,details={},final=false){
        if(!record||record.final)throw Error("host_operation_not_pending");
        const value={...record,...details,phase,final,sequence:record.sequence+1,updated_ms:Date.now()};
        const submitting=planningOnly(record)&&phase==="submitting";
        await save(value,false);record=value;
        if(submitting)onPending();
      },
    };
    return await task(journal);
  }finally{await unlock();}
}

export async function journalStatus(host,id) {
  if(!idPattern.test(id)||!await prepare())return null;
  const record=await read(id);
  if(!record)return null;
  const {operation_id,action,phase,final,created_ms,updated_ms,stage,target,build}=record;
  return {operation_id,action,phase,final,created_ms,updated_ms,stage,target,build,
    ...(planningOnly(record)||phase==="not_submitted"?{submitted:false}:{}),
    ...(action==="load"?{load_confirmed:record.load_confirmed,native_status:record.native_status,native_reason:record.native_reason}:{}),
    ...(action==="run_until"?{completion_scope:"clock_only",stopped_because:record.stopped_because,
      target_reached:record.target_reached,handoff:record.handoff,event_attention:record.event_attention}:{}),
    same_host_process:host.host_process===record.host_process,do_not_retry:true};
}

export async function journalList(host,offset) {
  if(!Number.isSafeInteger(offset)||offset<0)throw Error("invalid_host_history_offset");
  if(!await prepare())return {operations:[],next_offset:null};
  const ids=(await readdir(directory)).filter(f=>f.endsWith(".json")&&idPattern.test(f.slice(0,-5)))
    .map(f=>f.slice(0,-5)).sort();
  const operations=[];
  for(const id of ids.slice(offset,offset+32)){
    try{operations.push(await journalStatus(host,id));}
    catch{operations.push({operation_id:id,reason:"host_operation_record_unavailable"});}
  }
  return {operations,offset,total:ids.length,next_offset:offset+32<ids.length?offset+32:null};
}
