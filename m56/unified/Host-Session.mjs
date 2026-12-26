// Local host administration. This entry is separate from the empire MCP catalog.
import { randomUUID } from "node:crypto";
import { constants } from "node:fs";
import { copyFile, lstat, mkdir, open, readdir, realpath, stat, unlink } from "node:fs/promises";
import { join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { isDeepStrictEqual } from "node:util";
import { setTimeout as wait } from "node:timers/promises";
import { inflateRawSync } from "node:zlib";
import { readSettings } from "./mcp-server/dist/config.js";
import { PipeClient } from "./mcp-server/dist/pipe-client.js";
import { isolatedStart, presetText, recoverPreset } from "./Host-Presets.mjs";
import { fileStamp, journalList, journalStatus, planningOnly, withJournal } from "./Host-Journal.mjs";

const oneMiB = 1024 * 1024;
const pageSize = 32;
const validName = name => typeof name === "string" && name.length > 0 &&
  !/[<>:"/\\|?*\x00-\x1f]/u.test(name) && !/[. ]$/u.test(name);
const samePath = (a,b) => a.toLowerCase() === b.toLowerCase();
const operationIdPattern=/^[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}$/u;
const reconnecting=new Set(["pipe_connection_lost","pipe_not_available","pipe_connect_timeout",
  "pipe_connect_failed","pipe_busy","request_timeout","invalid_pipe_response","outcome_unknown"]);

async function entries(dir) {
  try {
    if (!samePath(await realpath(dir), dir)) throw Error("save_directory_link");
    return await readdir(dir, { withFileTypes: true });
  } catch (error) {
    if (error.code === "ENOENT") return [];
    throw error;
  }
}

async function campaignSaves(root, campaign) {
  if (!validName(campaign)) throw Error("invalid_campaign");
  const rows = [];
  const dir = join(root, campaign);
  for (const entry of await entries(dir)) {
    if (!entry.isFile() || !entry.name.toLowerCase().endsWith(".sav")) continue;
    const path = join(dir, entry.name);
    try {
      if (!samePath(await realpath(path),path)) continue;
      const file = await stat(path);
      if (file.isFile()) rows.push({ campaign, file: entry.name, path,
        modified: file.mtime.toISOString(), mtime: file.mtimeMs, bytes: file.size });
    } catch (error) {
      if (error.code !== "ENOENT") throw error;
    }
  }
  return rows.sort((a,b) => b.mtime-a.mtime || a.file.localeCompare(b.file));
}

async function campaigns(root) {
  return (await entries(root)).filter(entry => entry.isDirectory() && validName(entry.name)).map(entry => entry.name);
}

// Read only the archive directory and the small meta entry.
// Adapted from Yidhar/stellaris-mcp, MIT.
async function metadata(path) {
  let handle;
  try {
    handle = await open(path, "r");
    const size = (await handle.stat()).size;
    async function read(at,length) {
      if (at<0 || length<0 || at+length>size) throw Error("invalid_zip_bounds");
      const data = Buffer.alloc(length);
      if ((await handle.read(data,0,length,at)).bytesRead!==length) throw Error("incomplete_zip_read");
      return data;
    }
    const tailSize = Math.min(size,65535+22);
    const tail = await read(size-tailSize,tailSize);
    let end = tailSize-22;
    for (; end>=0; --end) {
      if (tail.readUInt32LE(end)===0x06054b50 && end+22+tail.readUInt16LE(end+20)===tailSize) break;
    }
    if (end<0 || tail.readUInt32LE(end+4)!==0) return null;
    const directorySize = tail.readUInt32LE(end+12);
    if (directorySize>16*oneMiB) return null;
    const directory = await read(tail.readUInt32LE(end+16),directorySize);
    for (let pos=0; pos+46<=directorySize;) {
      if (directory.readUInt32LE(pos)!==0x02014b50) return null;
      const nameSize=directory.readUInt16LE(pos+28);
      const next=pos+46+nameSize+directory.readUInt16LE(pos+30)+directory.readUInt16LE(pos+32);
      if (next>directorySize) return null;
      if (directory.toString("ascii",pos+46,pos+46+nameSize)==="meta") {
        const method=directory.readUInt16LE(pos+10);
        const compressed=directory.readUInt32LE(pos+20), plain=directory.readUInt32LE(pos+24);
        if (compressed>oneMiB || plain>oneMiB || (directory.readUInt16LE(pos+8)&1)) return null;
        const headerAt=directory.readUInt32LE(pos+42);
        const header=await read(headerAt,30);
        if (header.readUInt32LE(0)!==0x04034b50 || header.readUInt16LE(8)!==method) return null;
        const data=await read(headerAt+30+header.readUInt16LE(26)+header.readUInt16LE(28),compressed);
        const unpacked=method===0?data:method===8?inflateRawSync(data,{maxOutputLength:oneMiB}):null;
        if (!unpacked || unpacked.length!==plain) return null;
        const text=unpacked.toString("utf8");
        const field=key=>text.match(new RegExp("(?:^|\\n)\\s*"+key+'\\s*=\\s*"([^"]*)"','u'))?.[1]??null;
        const ironman=text.match(/(?:^|\n)\s*ironman\s*=\s*(yes|no)/u)?.[1];
        const dlcs=text.match(/required_dlcs\s*=\s*\{([^}]*)\}/u)?.[1];
        return { version:field("version"), empire:field("name"), date:field("date"),
          ironman:ironman===undefined?null:ironman==="yes",
          required_dlcs:dlcs===undefined?null:[...dlcs.matchAll(/"([^"]+)"/gu)].map(x=>x[1]) };
      }
      pos=next;
    }
    return null;
  } catch {
    return null;
  } finally {
    await handle?.close();
  }
}

async function saveList(root,campaign,offset) {
  if (campaign) {
    const rows=await campaignSaves(root,campaign);
    return { campaign, offset, next_offset:offset+pageSize<rows.length?offset+pageSize:null,
      saves:await Promise.all(rows.slice(offset,offset+pageSize).map(async ({path,mtime,...row}) =>
        ({...row,meta:await metadata(path)}))) };
  }
  const rows=[];
  for (const folder of await campaigns(root)) {
    const files=await campaignSaves(root,folder);
    if (files.length) rows.push({ latest:files[0], save_count:files.length });
  }
  rows.sort((a,b)=>b.latest.mtime-a.latest.mtime||a.latest.campaign.localeCompare(b.latest.campaign));
  return { offset, next_offset:offset+pageSize<rows.length?offset+pageSize:null,
    campaigns:await Promise.all(rows.slice(offset,offset+pageSize).map(async ({latest,save_count}) =>
      ({campaign:latest.campaign,save_count,latest_file:latest.file,modified:latest.modified,meta:await metadata(latest.path)}))) };
}

async function sameBytes(leftPath,rightPath) {
  const left=await open(leftPath,"r");
  try {
    const right=await open(rightPath,"r");
    try {
      const length=(await left.stat()).size;
      if ((await right.stat()).size!==length) return false;
      const first=Buffer.alloc(oneMiB),second=Buffer.alloc(oneMiB);
      for (let offset=0; offset<length; offset+=oneMiB) {
        const bytes=Math.min(oneMiB,length-offset);
        if ((await left.read(first,0,bytes,offset)).bytesRead!==bytes ||
            (await right.read(second,0,bytes,offset)).bytesRead!==bytes ||
            !first.subarray(0,bytes).equals(second.subarray(0,bytes))) return false;
      }
      return true;
    } finally { await right.close(); }
  } finally { await left.close(); }
}

async function saveStamp(path) {
  if(!samePath(await realpath(path),path))throw Error("save_file_link");
  return fileStamp(await lstat(path,{bigint:true}));
}

async function stageSave(host,campaign,name,operationId,journal) {
  if (!host.save_root || !validName(campaign) || !validName(name) || !operationIdPattern.test(operationId) ||
      host.isolated_campaign!=="stellaris-ai-player-isolated") throw Error("exact_campaign_and_file_required");
  const filename=name.toLowerCase().endsWith(".sav")?name:name+".sav";
  const matches=(await campaignSaves(host.save_root,campaign)).filter(row=>row.file.toLowerCase()===filename.toLowerCase());
  if (matches.length!==1) throw Error("exact_save_not_found");
  const source=matches[0];
  const original=await saveStamp(source.path);
  const meta=await metadata(source.path);
  if (!meta) throw Error("save_metadata_unreadable");
  if (!samePath(await realpath(host.save_root),host.save_root)) throw Error("save_directory_link");
  const dir=join(host.save_root,host.isolated_campaign);
  try { await mkdir(dir); }
  catch (error) { if(error.code!=="EEXIST")throw error; }
  if (!samePath(await realpath(dir),dir)) throw Error("isolated_directory_link");
  const file="sap-isolated-"+operationId+".sav";
  const path=join(dir,file);
  await journal.begin("load",{stage:file,campaign,target:source.file,source_stamp:original});
  await copyFile(source.path,path,constants.COPYFILE_EXCL);
  const copy=await saveStamp(path);
  await journal.mark("copied",{stage_stamp:copy});
  if(!await sameBytes(source.path,path)||await saveStamp(source.path)!==original||await saveStamp(path)!==copy)
    throw Error("save_changed_during_staging");
  await journal.mark("pinned");
  return { file,source:{campaign,file:source.file},meta };
}

function declinedLoad(record,receipt){
  return record?.action==="load"&&record.menu_scope&&receipt?.operation_id===record.operation_id&&
    receipt.action==="load"&&receipt.host_process===record.host_process&&receipt.submitted_scope===record.menu_scope&&
    receipt.submitted===false&&receipt.completion_confirmed!==true&&
    ["invalid_request","invalid_target","unavailable_action","not_bound"].includes(receipt.status)&&
    typeof receipt.reason==="string"&&receipt.reason.length>0&&
    (receipt.file===undefined||receipt.file===record.stage)&&
    (receipt.campaign===undefined||receipt.campaign==="stellaris-ai-player-isolated");
}

async function recoverSave(client,host,journal,receipt){
  const record=journal.record,id=record.operation_id;
  const pending=reason=>({status:"outcome_unknown",operation_id:id,reason,phase:record.phase,
    original_lookup_only:true,stage_retained:true,do_not_retry:true});
  // A process restart loses the native ledger. Only a previously persisted
  // exact rejection can survive that loss. Never infer one from an absent ID.
  const savedDecline=receipt===null&&["declined","removing"].includes(record.phase)&&
    record.declined_stage===record.stage&&record.declined_root===host.save_root&&
    declinedLoad(record,record.declined_receipt);
  if(record.host_process!==host.host_process&&!savedDecline)return pending("original_game_process_changed");
  if(host.screen!=="main_menu"||!host.local_menu_controls||!host.save_root||
     host.isolated_campaign!=="stellaris-ai-player-isolated")return pending("return_to_local_menu_before_stage_cleanup");
  if(record.stage!=="sap-isolated-"+id+".sav"||!validName(record.campaign)||!validName(record.target)||
     !record.target.toLowerCase().endsWith(".sav")||!record.stage_stamp)
    return pending("isolated_save_ownership_unconfirmed");
  const exact=receipt?.operation_id===id&&receipt.action==="load"&&
      receipt.host_process===record.host_process&&receipt.submitted_scope===record.menu_scope;
  const loaded=exact&&receipt.status==="ok"&&receipt.file===record.stage&&
    receipt.campaign===host.isolated_campaign&&receipt.isolated_save_destination===true&&
    receipt.submitted_scope===record.menu_scope&&receipt.completion_confirmed===true&&receipt.submitted===true;
  let declined=savedDecline;
  if(declinedLoad(record,receipt)){
    // Rejections often have no file field. Verify the original submitted
    // parameters in the DLL ledger before accepting an ID-only receipt.
    const proof=await nativeHistory(client,id,{action:"load",file:record.stage});
    const original=proof.data?.operation;
    if(proof.status!=="ok"||proof.data?.operation_matches!==true||proof.data.host_process!==record.host_process||
       !declinedLoad(record,original)||original.status!==receipt.status||original.reason!==receipt.reason)
      return pending("original_load_rejection_unconfirmed");
    if(record.phase!=="removing")await journal.mark("declined",{
      declined_stage:record.stage,declined_root:host.save_root,declined_receipt:original,
      native_status:original.status,native_reason:original.reason});
    declined=true;
  }
  const unissued=receipt===null&&(["copied","pinned","menu"].includes(record.phase)||
    (record.phase==="removing"&&record.previously_unissued===true));
  if(!loaded&&!declined&&!unissued)return pending("original_load_outcome_unconfirmed");
  const source=join(host.save_root,record.campaign,record.target),path=join(host.save_root,host.isolated_campaign,record.stage);
  if(record.phase==="removing"){
    try{await lstat(path);}
    catch(error){
      if(error.code!=="ENOENT")throw error;
      await journal.mark("isolated_copy_removed",{load_confirmed:!!loaded},true);
      return {status:"ok",operation_id:id,recovery:"isolated_copy_already_absent",native_resubmitted:false,load_confirmed:!!loaded};
    }
  }
  if(samePath(source,path)||record.stage_stamp===record.source_stamp||!samePath(await realpath(host.save_root),host.save_root)||
      await saveStamp(source)!==record.source_stamp||await saveStamp(path)!==record.stage_stamp||
      !await sameBytes(source,path))return pending("save_stage_or_source_changed");
  await journal.mark("removing",{previously_unissued:unissued});
  const current=await client.request("get_host_state",{});
  if(current.status!=="ok"||current.data?.host_scope!==host.host_scope||current.data?.host_process!==host.host_process||
     current.data?.save_root!==host.save_root||current.data.screen!=="main_menu"||!current.data.local_menu_controls||
     current.data.isolated_campaign!==host.isolated_campaign||
     await saveStamp(path)!==record.stage_stamp||await saveStamp(source)!==record.source_stamp)
    return pending("host_or_save_changed_before_cleanup");
  await unlink(path);
  await journal.mark("isolated_copy_removed",{load_confirmed:!!loaded},true);
  return {status:"ok",operation_id:id,recovery:"isolated_copy_removed",native_resubmitted:false,load_confirmed:!!loaded};
}

async function finishLoad(client,host,journal,load){
  const record=journal.record;
  if(record.final&&record.phase==="isolated_copy_removed")
    return {...load,stage_retained:false,cleanup:record.phase};
  const retained={...load,stage_retained:true,cleanup:"recover_in_main_menu"};
  if(load.status!==load.data?.status||!declinedLoad(record,load.data))return retained;
  // A cleanup failure must never hide a definite refusal or retry the load.
  try{
    const cleanup=await recoverSave(client,host,journal,load.data);
    if(cleanup.status==="ok")return {...load,stage_retained:false,cleanup:cleanup.recovery};
    return {...retained,cleanup_reason:cleanup.reason};
  }catch(error){
    return {...retained,stage_retained:journal.record.phase==="removing"?null:true,
      cleanup_reason:error.code??"isolated_copy_cleanup_unconfirmed"};
  }
}

const transitions=new Set(["start_random","start_preset","load","return_to_menu"]);
const unknown=(operation_id,reason)=>({status:"outcome_unknown",data:{operation_id,reason,
  submitted:null,completion_confirmed:false,do_not_retry:true,original_lookup_only:true}});
const verified=(receipt,host,parameters,id)=>receipt?.operation_id===id&&receipt.action===parameters.action&&
  receipt.host_process===host.host_process&&receipt.submitted_scope===host.host_scope;

async function nativeHistory(client,operationId,parameters){
  return client.request("get_host_state",{parameters:{operation_id:operationId,expected_parameters:parameters}});
}

// The host owns the deadline and the stop, including while MCP is away.
// Poll only the original receipt. Never unpause again to finish a run.
function clockReceipt(receipt){
  if(receipt?.action!=="run_until")return receipt;
  const result={...receipt,completion_scope:"clock_only"};
  const stop=receipt.stopped_because;
  if(stop==="empire_decision"){
    result.handoff="inspect_pending_empire_decisions";
    result.event_attention=true;
  }else if(["pending_events","event","popup"].includes(stop)){
    result.handoff="inspect_host_window";
    result.event_attention=true;
  }else if(stop==="time_limit"||stop==="date"){
    result.handoff="read_back_original_operations";
  }
  if(receipt.clock_run_active||["pending","outcome_unknown"].includes(receipt.status))result.clock_lookup="operation";
  return result;
}

async function followRun(client,id,outcome,host,parameters) {
  if(!["pending","outcome_unknown"].includes(outcome.status))return outcome;
  const deadline=performance.now()+((parameters.max_seconds??60)*1000)+2500;
  while(performance.now()<deadline){
    await wait(350,undefined,{signal:client.signal});
    try{
      const read=await client.request("get_host_state",{parameters:{operation_id:id,expected_parameters:parameters},deadline});
      if(read.status!=="ok")continue;
      if(read.data?.host_process!==host.host_process)return unknown(id,"original_game_process_changed");
      const receipt=read.data.operation;
      if(!receipt)return unknown(id,"clock_run_not_in_native_ledger");
      if(read.data.operation_matches!==true||!verified(receipt,host,parameters,id))
        return unknown(id,"clock_run_identity_changed");
      outcome={status:receipt.status,data:receipt};
      if(!receipt.clock_run_active)return outcome;
      if(read.data.host_scope!==host.host_scope)return unknown(id,"original_world_changed");
    }catch(error){if(!reconnecting.has(error.status))throw error;}
  }
  return {...outcome,data:{...outcome.data,do_not_retry:true,lookup:"operation"}};
}

function pausedOpening(world,receipt) {
  return (receipt.action==="start_random"||receipt.action==="start_preset")&&
    receipt.expected_screen==="in_game"&&receipt.resulting_scope!==receipt.submitted_scope&&
    receipt.start_screen==="not_shown"&&receipt.local_capital_verified===true&&
    Number.isSafeInteger(receipt.stable_samples)&&receipt.stable_samples>=3&&
    Number.isSafeInteger(receipt.stable_ms)&&receipt.stable_ms>=2000&&
    world.is_paused===true&&world.pause_reason==="manual_or_native"&&world.paused_by_popup===false&&
    world.clock_locked===false&&world.start_screen_shown===false&&world.host_window_count===0&&world.host_window_kind===null&&
    typeof world.game_date==="string"&&world.game_date.length>0&&world.game_date===receipt.opening_date&&
    world.save_campaign_source==="native_generated_directory"&&typeof world.save_campaign==="string"&&world.save_campaign.length>0;
}

function openingFrame(world,receipt) {
  return world?.host_process===receipt.host_process&&world.screen==="in_game"&&
    world.local_session_controls===true&&world.host_scope===receipt.resulting_scope&&
    world.local_session_id===receipt.local_session_id&&receipt.local_session_id===receipt.resulting_scope&&
    world.clock_readable===true&&world.host_windows_readable===true&&typeof world.start_screen_shown==="boolean"&&
    world.start_screen_shown===(world.host_window_kind==="start_screen")&&
    (receipt.completion_basis!=="paused_world_initialized"||pausedOpening(world,receipt));
}

async function followTransition(client,operationId,outcome,host,parameters) {
  if(parameters.action==="run_until"){
    const result=await followRun(client,operationId,outcome,host,parameters);
    return {...result,data:clockReceipt(result.data)};
  }
  if (!transitions.has(parameters.action)||!["pending","outcome_unknown"].includes(outcome.status)) return outcome;
  const deadline=performance.now()+90000;
  for (let attempt=0; attempt<90&&performance.now()<deadline; ++attempt) {
    await wait(1000,undefined,{signal:client.signal});
    try {
      const read=await client.request("get_host_state",{parameters:{operation_id:operationId,expected_parameters:parameters},deadline});
      if(read.status!=="ok")continue;
      if(read.data?.host_process!==host.host_process)return unknown(operationId,"original_game_process_changed");
      const observed=read.data.operation;
      if(!observed)continue;
      if(read.data.operation_matches!==true||!verified(observed,host,parameters,operationId))
        return unknown(operationId,"host_operation_identity_changed");
      outcome={status:observed.status,data:observed};
      if(observed.awaiting_start_screen_close===true||observed.completion_confirmed&&observed.expected_screen==="in_game"){
        if(!openingFrame(read.data,observed))return unknown(operationId,"opening_session_changed");
        return outcome;
      }
      if(observed.completion_confirmed||observed.submitted===false||observed.do_not_retry||!observed.expected_screen)
        return outcome;
    } catch (error) { if(!reconnecting.has(error.status))throw error; }
  }
  return {...outcome,data:{...outcome.data,do_not_retry:true,lookup:"operation"}};
}

async function transition(client,host,parameters,operationId) {
  if (!host.host_scope) throw Error("current_local_host_scope_required");
  let outcome;
  try {
    outcome=await client.request("host_control",{sessionId:host.host_scope,changesState:true,operationId,parameters});
  } catch (error) {
    if(!reconnecting.has(error.status))throw error;
    outcome=unknown(operationId,error.status);
  }
  if(["timeout","request_timeout"].includes(outcome.status))outcome=unknown(operationId,outcome.status);
  if(outcome.data?.operation_id&&!outcome.data?.original_lookup_only&&!verified(outcome.data,host,parameters,operationId))
    return unknown(operationId,"native_host_receipt_scope_changed");
  return followTransition(client,operationId,outcome,host,parameters);
}

async function confirmSave(client,host,record,outcome){
  const {operation_id:id,intent,campaign,file}=record;
  const pending=(reason)=>({...outcome,data:{...outcome.data,reason,completion_confirmed:false,
      do_not_retry:true,lookup:"recover"}});
  const receipt=outcome.data;
  if(!validName(campaign)||!validName(file)||record.preexisting!==false||!host.save_root||
     !verified(receipt,record,intent,id)||receipt.submitted!==true||receipt.file!==file||receipt.campaign!==campaign)
    return pending("native_save_destination_unconfirmed");
  // The same stem can exist in many campaigns. Require a newly created file
  // in the exact directory chosen by the native save manager and two stable
  // observations before interpreting its metadata.
  const path=join(host.save_root,campaign,file);
  let previous;
  for(let attempt=0;attempt<30;++attempt){
    await wait(500,undefined,{signal:client.signal});
    try{
      const stamp=await saveStamp(path);
      if(previous!==stamp){previous=stamp;continue;}
      const meta=await metadata(path);
      if(!meta||await saveStamp(path)!==stamp)continue;
      const read=await nativeHistory(client,id,intent);
      if(read.status!=="ok")continue;
      const original=read.data?.operation;
      if(read.data?.host_process!==record.host_process||read.data.host_scope!==record.host_scope||
         read.data.save_root!==host.save_root||read.data.operation_matches!==true||
         !verified(original,record,intent,id)||original.submitted!==true||original.file!==file||
         original.campaign!==campaign||read.data.save_campaign!==campaign)
        return pending("host_or_campaign_changed_before_save_observed");
      if(await saveStamp(path)!==stamp)continue;
      return {...outcome,status:"ok",data:{...receipt,status:"ok",completion_confirmed:true,
        completion_basis:"native_submit_and_new_campaign_file",meta}};
    }catch(error){
      if(!["ENOENT","EBUSY","EPERM","EACCES"].includes(error.code)&&!reconnecting.has(error.status))throw error;
    }
  }
  return pending("matching_save_not_yet_stable");
}

async function ordinaryResult(client,host,journal,result){
  const record=journal.record,id=record.operation_id;
  const exact=verified(result.data,record,record.intent,id);
  if(record.action==="save"&&result.status==="pending"&&exact)
    result=await confirmSave(client,host,record,result);
  const completed=exact&&result.status==="ok"&&result.data.completion_confirmed===true;
  const declined=result.data?.submitted===false&&!["pending","outcome_unknown","operation_pending"].includes(result.status);
  if(!record.final&&(completed||declined))await journal.mark(completed?"completed":"rejected",
      {native_status:result.status,completion_basis:result.data?.completion_basis,
       ...(record.action==="run_until"&&exact?{stopped_because:result.data.stopped_because,
         target_reached:result.data.target_reached,handoff:result.data.handoff,event_attention:result.data.event_attention}:{}),
      },true);
  if(!completed&&!declined)result={...result,do_not_retry:true,lookup:"operation"};
  return result;
}

async function ordinary(client,host,parameters,id,journal){
  const record=journal.record,action=parameters.action;
  if(record&&(record.action!==action||!isDeepStrictEqual(record.intent,parameters)))throw Error("operation_id_conflict");
  if(record&&record.host_process!==host.host_process)return unknown(id,"original_game_process_changed");
  const history=await nativeHistory(client,id,parameters);
  if(history.status!=="ok")return history;
  if(history.data?.host_process!==host.host_process||!Object.hasOwn(history.data,"operation"))
    return unknown(id,"native_history_unconfirmed");
  const prior=history.data.operation;
  if(prior){
    if(history.data.operation_matches!==true||!record||!verified(prior,record,parameters,id))throw Error("operation_id_conflict");
    let result=await followTransition(client,id,{status:prior.status,data:prior},record,parameters);
    if(action==="save"&&record.final&&record.completion_basis){
      // The DLL knows a save was submitted. Its separate disk observation
      // belongs to this historical record, even after changing campaigns.
      result={status:"ok",data:{...prior,status:"ok",completion_confirmed:true,
        completion_basis:record.completion_basis,historical:true}};
    }else result=await ordinaryResult(client,host,journal,result);
    return {...result,data:{...result.data,deduplicated:true,original_lookup_only:true,do_not_retry:true}};
  }
  if(prior===null&&(planningOnly(record)||record?.phase==="not_submitted")){
    // The guard preceding transition() never committed. Close this ID
    // without issuing a command, even on an explicit recovery.
    if(!record.final)await journal.mark("not_submitted",{},true);
    return {status:"unavailable_action",reason:"host_request_not_submitted",operation_id:id,
      phase:"not_submitted",submitted:false,native_resubmitted:false,original_lookup_only:true};
  }
  if(record)return unknown(id,"original_operation_not_in_native_ledger");
  if(history.data.host_scope!==host.host_scope)throw Error("current_local_host_scope_required");
  let details={intent:parameters};
  if(action==="save"){
    const campaign=history.data.save_campaign,file=parameters.name+".sav";
    if(!validName(campaign)||!host.save_root||history.data.save_root!==host.save_root)
      throw Error("native_save_campaign_unavailable");
    if((await campaignSaves(host.save_root,campaign)).some(row=>samePath(row.file,file)))
      return {status:"invalid_target",data:{reason:"save_exists",submitted:false}};
    details={...details,campaign,file,preexisting:false};
  }
  try{
    await journal.begin(action,details);
    await journal.mark("submitting");
  }catch(error){
    if(!error.message?.startsWith("host_journal_write_"))throw error;
    return {status:"unavailable_action",reason:error.message,operation_id:id,submitted:false,
      native_resubmitted:false,phase:journal.record?.phase??"journal_unconfirmed",lookup:"operation"};
  }
  let result=await transition(client,host,parameters,id);
  if(action==="start_random"||action==="start_preset")result=await openPlayableWorld(client,result,id,parameters);
  return ordinaryResult(client,host,journal,result);
}

async function openPlayableWorld(client,result,operationId,parameters) {
  const opening=result.data,sessionId=opening?.local_session_id;
  const paused=opening?.completion_basis==="paused_world_initialized";
  if(opening?.deduplicated||opening?.original_lookup_only)return result;
  // A load without an introduction is already complete. New games require
  // the original session's intro handoff, including clearing quick start.
  if(result.status==="ok"&&parameters.action==="load"&&opening?.isolated_save_destination===true&&
      opening.completion_confirmed===true&&opening.start_screen==="not_shown")return result;
  if(result.status!=="ok"&&opening?.awaiting_start_screen_close!==true)return result;
  const failed=reason=>({...result,status:"outcome_unknown",data:{...opening,status:"outcome_unknown",reason,
    completion_confirmed:false,do_not_retry:true,lookup:"operation"}});
  if(result.status!=="pending"||!sessionId||opening.resulting_scope!==sessionId||opening.operation_id!==operationId||
      opening.action!==parameters.action||opening.submitted!==true||opening.completion_confirmed!==false||
      opening.action==="start_preset"&&opening.preset_handoff_confirmed!==true||
      opening.action==="load"&&opening.isolated_save_destination!==true||
      !(opening.start_screen==="shown"&&opening.completion_basis==="start_screen_observed"||
        opening.start_screen==="not_shown"&&(opening.completion_basis==="simulation_advanced"||paused)))
    return failed("opening_readiness_unconfirmed");
  const introId=operationId+"-intro";
  try {
    const intro=await client.request("host_control",{sessionId,changesState:true,
      operationId:introId,parameters:{action:"close_start_screen",opening_operation_id:operationId}});
    if(intro.status!=="ok"||intro.data?.operation_id!==introId||intro.data.action!=="close_start_screen"||
       intro.data.host_process!==opening.host_process||intro.data.submitted_scope!==sessionId||
       intro.data.completion_confirmed!==true||intro.data.start_screen_shown!==false||
       paused&&intro.data.submitted!==false||
       opening.action!=="load"&&intro.data.quick_start_cleared!==true)return failed("host_intro_close_unconfirmed");
    const read=await nativeHistory(client,operationId,parameters),final=read.data?.operation;
    if(read.status!=="ok"||read.data?.operation_matches!==true||!openingFrame(read.data,opening)||
       read.data.start_screen_shown!==false||final?.intro_operation_id!==introId||final.operation_id!==operationId||
       final.action!==opening.action||final.host_process!==opening.host_process||final.submitted_scope!==opening.submitted_scope||
       paused&&(final.completion_basis!==opening.completion_basis||!pausedOpening(read.data,final))||
       final.local_session_id!==sessionId||final.resulting_scope!==sessionId||final.status!=="ok"||
       final.completion_confirmed!==true||final.start_screen!==(intro.data.submitted?"closed":
         opening.start_screen==="shown"?"already_closed":"not_shown"))return failed("opening_readback_unconfirmed");
    return {status:"ok",data:final};
  } catch (error) {
    return failed(error.status??"opening_readback_unconfirmed");
  }
}

const writeArity=new Map([
  ["pause",1],["speed",1],["run_until",1],["save",1],["set_galaxy",1],["load",2],
  ["return_to_menu",0],["start_random",0],["start_preset",2],
  ["close_start_screen",1],
  ["preset_import",1],["preset_clone",2],["preset_change",3],["preset_edit",3],["preset_delete",2],
  ["recover",0],
]);
const readArity=new Map([
  ["state",0],["saves",2],["galaxy",0],["presets",2],["preset",2],
  ["preset_library",1],["preset_export",2],["history",1],["operation",1],
]);

export async function runHost(pipe,args,{signal,expectedScope,onOperation=()=>{},onScope=()=>{},onPending=()=>{}}={}){
  if(!signal)throw Error("host_cancellation_signal_required");
  const client={signal,request:(method,args={})=>pipe.request(method,{...args,signal}),
    interrupt:async(scope,operationId)=>{
      try{await pipe.request("host_control",{changesState:true,sessionId:scope,operationId:operationId+"-stop",
        parameters:{action:"interrupt_run",run_operation_id:operationId},signal:AbortSignal.timeout(2000)});}
      catch{/* The native deadline still applies. Only the original receipt can confirm the pause. */}
    }};
  if(args[0]==="start_preset"&&args.length===3&&operationIdPattern.test(args[2]))
    args=["start_preset",args[1],undefined,args[2]];
  const [action="state",value,cursor,extra]=args;
  const writing=writeArity.has(action),count=(writing?writeArity:readArity).get(action);
  if(count===undefined)throw Error("unknown_host_operation");
  let id;
  if(writing){
    const legacy=count===1&&cursor===""&&extra&&args.length===4;
    if(!legacy&&args.length>count+2)throw Error("unexpected_host_parameters");
    id=(legacy?extra:args[count+1])??(action==="recover"?null:randomUUID());
    if(typeof id!=="string"||!operationIdPattern.test(id))throw Error("invalid_operation_id");
    onOperation(id);
  }else if(args.length>count+1)throw Error("unexpected_host_parameters");
  const reply=await client.request("get_host_state",{});
  if(reply.status!=="ok")return reply;
  const host=reply.data;
  onScope(host.host_scope,host.host_process);
  if(expectedScope!==undefined&&expectedScope!==host.host_scope)
    return {status:"not_bound",reason:"current_local_host_scope_required",submitted:false};
  if(writing)return withJournal(host,id,async journal=>{
    signal.throwIfAborted();
    const result=await perform(client,host,action,value,cursor,extra,id,journal);
    return {...result,operation_id:id};
  },onPending);
  return perform(client,host,action,value,cursor,extra);
}

async function perform(client,host,action,value,cursor,extra,operationId,journal) {
  if (action==="state") return host;
  if(action==="history")return journalList(host,Number(value??0));
  if (action==="saves") {
    const offset=cursor===undefined?0:Number(cursor);
    if (!Number.isSafeInteger(offset)||offset<0||!host.save_root) throw Error("invalid_save_inventory_request");
    return saveList(host.save_root,value,offset);
  }
  if (action==="operation") {
    if(!value)throw Error("operation_id_required");
    const native=await client.request("get_host_state",{parameters:{operation_id:value}});
    const stage=await journalStatus(host,value);
    if(native.data?.operation?.action==="run_until")
      return {...native,stage,data:{...native.data,operation:clockReceipt(native.data.operation)}};
    return {...native,stage};
  }
  if(action==="recover"){
    const record=journal.record;
    if(!record)return {status:"invalid_target",reason:"host_stage_not_found"};
    if(record.final)return {status:"ok",historical:true,phase:record.phase,native_resubmitted:false,
      ...(record.phase==="not_submitted"?{submitted:false}:{}),
      ...(record.action==="load"?{load_confirmed:record.load_confirmed,native_status:record.native_status,native_reason:record.native_reason}:{}),
      ...(record.action==="run_until"?{completion_scope:"clock_only",stopped_because:record.stopped_because,
        handoff:record.handoff,target_reached:record.target_reached}:{})};
    if(record.intent&&record.intent.action===record.action){
      const result=await ordinary(client,host,record.intent,value,journal);
      return {...result,native_resubmitted:false,original_lookup_only:true};
    }
    const native=await client.request("get_host_state",{parameters:{operation_id:value}});
    if(native.status!=="ok"||native.data?.host_process!==host.host_process||
        !Object.hasOwn(native.data,"operation"))return {status:"outcome_unknown",reason:"native_history_unconfirmed"};
    if(record.action==="load")return recoverSave(client,host,journal,native.data.operation);
    return recoverPreset(client,host,journal,native.data.operation);
  }
  if (action==="galaxy") return client.request("get_host_state",{parameters:{section:"galaxy"}});
  if (action==="presets") return client.request("get_host_state",{parameters:{section:"presets",
    ...(value===undefined?{}:{offset:Number(value)}),...(cursor===undefined?{}:{limit:Number(cursor)})}});
  if (action==="preset") {
    if (!value) throw Error("preset_key_required");
    return client.request("get_host_state",{parameters:{section:"presets",key:value,...(cursor?{source:cursor}:{})}});
  }
  if (["preset_library","preset_import","preset_export","preset_edit","preset_change","preset_clone","preset_delete"].includes(action))
    return presetText(client,host,action,value,cursor,operationId,extra,journal);
  if (action==="set_galaxy") {
    if (!host.host_scope || !host.local_menu_controls || !value) throw Error("local_main_menu_and_galaxy_settings_required");
    return ordinary(client,host,{action,settings:JSON.parse(value)},operationId,journal);
  }
  if (action==="return_to_menu"||action==="start_random")return ordinary(client,host,{action},operationId,journal);
  if (action==="start_preset") {
    if(!value||!operationIdPattern.test(operationId))throw Error("preset_key_and_valid_operation_id_required");
    let parameters,cleanup=null;
    if(cursor==="isolated"||(typeof cursor==="string"&&cursor.startsWith("isolated:"))){
      // An existing native receipt owns its original stage filename. Do not
      // generate a different stage or submit a second start for the same ID.
      const read=await client.request("get_host_state",{parameters:{operation_id:operationId}});
      if(read.status!=="ok")return read;
      if(!read.data||!Object.hasOwn(read.data,"operation"))throw Error("preset_start_original_lookup_unconfirmed");
      const prior=read.data.operation;
      const row=journal.record;
      if(row&&(row.action!==action||row.target!==value||"isolated:"+row.source_revision!==cursor))
        throw Error("operation_id_conflict");
      if(read.data.host_process!==host.host_process||row&&row.host_process!==host.host_process)
        return unknown(operationId,"original_game_process_changed");
      if(prior!==null){
        if(!row||!verified(prior,row,{action},operationId)||prior.isolated_file!==row.stage)
          throw Error("preset_start_operation_id_conflict");
        const original=await followTransition(client,operationId,{status:prior.status,data:prior},row,
          {action,key:row.key,source:"isolated",isolated_file:row.stage});
        return {...original,data:{...original.data,deduplicated:true,do_not_retry:true,original_lookup_only:true},
          stage:await journalStatus(host,operationId)};
      }
      if(row)return {status:"outcome_unknown",reason:"original_opening_not_in_native_ledger",
        stage:await journalStatus(host,operationId),do_not_retry:true};
      // cursor is isolated:<revision>; the observed bytes are pinned under
      // a fresh stage name, so the native read cannot follow a
      // later edit of the managed artifact.
      const started=await isolatedStart(client,host,value,
        typeof cursor==="string"&&cursor.startsWith("isolated:")?cursor.slice("isolated:".length):undefined,journal);
      parameters=started.parameters;cleanup=started.cleanup;
      await journal.mark("submitting");
    } else return ordinary(client,host,{action,key:value,...(cursor?{source:cursor}:{})},operationId,journal);
    let result,thrown=null,cleanupError=null,retained=false;
    try{ result=await openPlayableWorld(client,await transition(client,host,parameters,operationId),operationId,parameters); }
    catch(error){ thrown=error; }
    finally{
      // A pending/unconfirmed native start may still read the pinned stage
      // file. Retain it in that case instead of unlinking bytes in use; the
      // stage name is outside the managed preset inventory.
      if(cleanup){
        if(thrown||result?.data?.operation_id!==operationId||result?.data?.isolated_file!==parameters.isolated_file||
            ["pending","outcome_unknown"].includes(result?.status)||
            !(result?.data?.completion_confirmed===true&&result?.data?.preset_handoff_confirmed===true||
              result?.data?.submitted===false))retained=true;
        else try{ await cleanup(result); }catch(error){ cleanupError=error; }
      }
    }
    if(thrown){
      if(retained&&thrown instanceof Error)thrown.message+="; preset_stage_retained";
      throw thrown;
    }
    if(cleanupError)return {status:"outcome_unknown",reason:"preset_start_stage_cleanup_unconfirmed",
      data:{...result?.data,result,cleanup_error:cleanupError.message}};
    if(retained)return {...result,preset_stage_retained:true,
      preset_stage_note:"native start outcome unconfirmed; pinned preset stage was not deleted"};
    return result;
  }
  if (action==="load") {
    if(!operationIdPattern.test(operationId))throw Error("invalid_operation_id");
    const history=await client.request("get_host_state",{parameters:{operation_id:operationId}});
    if (history.status!=="ok")return history;
    if(!history.data||!Object.hasOwn(history.data,"operation"))throw Error("save_load_original_lookup_unconfirmed");
    const prior=history.data.operation;
    const record=journal.record;
    if(history.data.host_process!==host.host_process||record&&record.host_process!==host.host_process)
      return unknown(operationId,"original_game_process_changed");
    if(record&&(record.action!==action||record.campaign!==value||!validName(cursor)||
        record.target.toLowerCase()!==(cursor.toLowerCase().endsWith(".sav")?cursor:cursor+".sav").toLowerCase()))
      throw Error("operation_id_conflict");
    if(prior!==null){
      const menu={host_scope:record?.menu_scope,host_process:record?.host_process};
      if(!record||record.stage!=="sap-isolated-"+operationId+".sav"||!verified(prior,menu,{action},operationId)||
          prior.submitted!==false&&(prior.file!==record.stage||prior.campaign!==host.isolated_campaign))
        throw Error("operation_id_conflict");
      const load=await followTransition(client,operationId,{status:prior.status,data:prior},menu,{action,file:record.stage});
      return finishLoad(client,host,journal,{...load,data:{...load.data,deduplicated:true,do_not_retry:true,original_lookup_only:true}});
    }
    // Reconciliation never requires access to the formal save or another
    // staged copy, and never sends a new intro or native load command.
    if(record)return {status:"outcome_unknown",reason:"original_load_not_in_native_ledger",
      stage:await journalStatus(host,operationId),do_not_retry:true};
    if(!host.local_session_controls&&!host.local_menu_controls)throw Error("local_host_not_ready");
    const staged=await stageSave(host,value,cursor,operationId,journal);
    let menu=host;
    if (host.screen==="in_game") {
      await journal.mark("menu");
      const exit=await transition(client,host,{action:"return_to_menu"},operationId+"-menu");
      if(exit.status!=="ok")return exit;
      const refreshed=await client.request("get_host_state",{});
      if(refreshed.status!=="ok")return refreshed;
      menu=refreshed.data;
      if(exit.data?.resulting_scope!==menu.host_scope||!exit.data?.completion_confirmed)
        return unknown(operationId,"menu_transition_scope_changed");
    }
    if (menu.screen!=="main_menu"||!menu.local_menu_controls||menu.host_process!==host.host_process||
        menu.save_root!==host.save_root) throw Error("local_main_menu_required");
    if(await saveStamp(join(host.save_root,host.isolated_campaign,staged.file))!==journal.record.stage_stamp)
      throw Error("staged_save_changed_before_native_load");
    await journal.mark("submitting",{menu_scope:menu.host_scope});
    const parameters={action,file:staged.file};
    const load=await openPlayableWorld(client,await transition(client,menu,parameters,operationId),operationId,parameters);
    if(load.data?.completion_confirmed===true&&load.data?.file===staged.file)await journal.mark("loaded");
    return finishLoad(client,menu,journal,{...load,source:staged.source,meta:staged.meta});
  }
  if (!host.local_session_id || !host.local_session_controls) throw Error("local_single_player_session_required");
  if(action==="run_until"){
    const request=JSON.parse(value??"{}");
    if(!request||Array.isArray(request)||typeof request!=="object"||
       Object.keys(request).some(k=>!["days","until_date","game_speed","max_seconds"].includes(k))||
       request.days!==undefined&&request.until_date!==undefined)throw Error("invalid_run_until_parameters");
    const intent={action,...request};
    const fresh=!journal.record;
    try{return await ordinary(client,host,intent,operationId,journal);}
    finally{
      if(fresh&&client.signal.aborted&&journal.record?.phase==="submitting")
        await client.interrupt(host.host_scope,operationId);
    }
  }
  if(action==="close_start_screen"){
    if(value&&!operationIdPattern.test(value))throw Error("invalid_opening_operation_id");
    return ordinary(client,host,{action,...(value?{opening_operation_id:value}:{})},operationId,journal);
  }
  const parameters=action==="save"&&validName(value)?{action,name:value.replace(/\.sav$/iu,""),
    campaign:journal.record?.intent?.campaign??host.save_campaign}:
    action==="speed"&&/^[1-5]$/u.test(value??"")?{action,game_speed:Number(value)}:
    action==="pause"&&["on","off"].includes(value)?{action,paused:value==="on"}:null;
  if(!parameters||action==="save"&&!validName(parameters.name))throw Error("invalid_host_clock_or_save_parameters");
  return ordinary(client,host,parameters,operationId,journal);
}

// Imported from the unified MCP entry only on an explicit host call. Do not
// open a second pipe, install signal handlers or write stdout on import.
if(process.argv[1]&&samePath(fileURLToPath(import.meta.url),resolve(process.argv[1]))){
  let currentOperation,pending=false;
  const controller=new AbortController(),pipe=new PipeClient(readSettings());
  const cancel=()=>controller.abort();
  process.once("SIGINT",cancel);
  process.once("SIGTERM",cancel);
  try{
    const result=await runHost(pipe,process.argv.slice(2),
      {signal:controller.signal,onOperation:id=>{currentOperation=id;},onPending:()=>{pending=true;}});
    console.log(JSON.stringify(result,null,2));
    if(result.status&&!["ok","pending"].includes(result.status))process.exitCode=1;
  }catch(error){
    console.error(JSON.stringify({status:pending?"outcome_unknown":error.status??"error",reason:error.message,
      operation_id:currentOperation,submitted:pending?null:false,...(pending?{do_not_retry:true,lookup:"operation"}:{})}));
    process.exitCode=1;
  }finally{
    process.off("SIGINT",cancel);
    process.off("SIGTERM",cancel);
    pipe.close();
  }
}
