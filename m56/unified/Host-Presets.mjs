// Isolated host-side text revisions. Never write the game's design files.
import { randomUUID } from "node:crypto";
import { constants } from "node:fs";
import { link, lstat, mkdir, open, readdir, realpath, rename, unlink } from "node:fs/promises";
import { dirname, join, resolve } from "node:path";
import { changeDesign } from "./Host-Design.mjs";

const maximum=1024*1024;
const uuid=/^[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}$/u;
const artifact=/^preset-[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}\.txt$/u;
const pinName=/^stage-[a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12}\.txt$/u;
const movedName=/^\.delete-[a-f0-9]{8}(?:-[a-f0-9]{4}){3}-[a-f0-9]{12}\.tmp$/u;
const basename=/^[^<>:"/\\|?*\u0000-\u001f]{1,112}\.txt$/iu;
const revisionPattern=/^v1(?:\.[0-9a-z]{1,16}){5}$/u;
const eq=(a,b)=>a.toLowerCase()===b.toLowerCase();
const identity=stat=>`${stat.dev.toString(36)}.${stat.ino.toString(36)}`;
const revisionOf=stat=>`v1.${identity(stat)}.${stat.size.toString(36)}.${stat.mtimeNs.toString(36)}.${stat.ctimeNs.toString(36)}`;

async function directory(path){
  const exact=resolve(path);
  if(!eq(await realpath(exact),exact)||!(await lstat(exact)).isDirectory())throw Error("preset_directory_not_canonical");
  return exact;
}

async function isolated(host,create=false){
  if(host.screen!=="main_menu"||host.local_menu_controls!==true||!host.host_scope||
      !host.user_root||host.isolated_presets!=="stellaris-ai-player-presets")throw Error("local_main_menu_required");
  const root=await directory(host.user_root), dir=join(root,host.isolated_presets);
  if(create)try {await mkdir(dir);} catch(error){if(error.code!=="EEXIST")throw error;}
  return directory(dir);
}

async function snapshot(path){
  const exact=resolve(path), resolved=await realpath(exact);
  const entry=await lstat(exact,{bigint:true});
  if(!eq(resolved,exact)||!entry.isFile())throw Error("preset_file_not_regular");
  const handle=await open(exact,constants.O_RDONLY|(constants.O_NOFOLLOW??0));
  try {
    const info=await handle.stat({bigint:true});
    const revision=revisionOf(info);
    if(!info.isFile()||info.ino===0n||revision!==revisionOf(entry)||!revisionPattern.test(revision)||info.size>BigInt(maximum))
      throw Error("preset_file_identity_or_size");
    const data=Buffer.alloc(maximum+1);
    let received=0;
    while(received<data.length){
      const {bytesRead}=await handle.read(data,received,data.length-received,received);
      if(!bytesRead)break;
      received+=bytesRead;
    }
    const after=await handle.stat({bigint:true}), current=await lstat(exact,{bigint:true});
    if(BigInt(received)!==info.size||revisionOf(after)!==revision||!current.isFile()||revisionOf(current)!==revision)
      throw Error("preset_file_changed_during_read");
    const text=new TextDecoder("utf-8",{fatal:true,ignoreBOM:true}).decode(data.subarray(0,received));
    return {text,revision,identity:identity(info)};
  }finally{await handle.close();}
}
async function textFile(input){
  // In-process MCP callers can supply bytes, never a path on the host.
  if(typeof input==="string")return (await snapshot(input)).text;
  if(!input||typeof input.text!=="string"||Object.keys(input).length!==1||
      Buffer.byteLength(input.text)>maximum||input.text.includes("\0")||
      Buffer.from(input.text).toString("utf8")!==input.text)throw Error("invalid_preset_text");
  return input.text;
}

// Span scanner adapted from the upstream MIT design_text.ts approach. Keep
// nested blocks, unknown MOD fields, comments and spelling verbatim.
function blocks(text){
  if(Buffer.byteLength(text)>maximum||text.includes("\0"))throw Error("invalid_preset_text");
  let i=0;
  function next(){
    for(;i<text.length;){
      if(/\s/u.test(text[i])){i++;continue;}
      if(text[i]==="#"){while(i<text.length&&text[i]!=="\n")i++;continue;}
      break;
    }
    if(i===text.length)return null;
    const start=i++, c=text[start];
    if(c==='"'){
      while(i<text.length){
        const ch=text[i++];
        if(ch==='"')return {kind:"key",value:text.slice(start+1,i-1).replace(/\\(["\\])/gu,"$1"),start,end:i};
        if(ch==="\\")i++;
      }
      throw Error("unterminated_preset_string");
    }
    if("{}=".includes(c))return {kind:c,start,end:i};
    while(i<text.length&&!/[\s{}="#]/u.test(text[i]))i++;
    return {kind:"key",value:text.slice(start,i),start,end:i};
  }
  const results=[];
  for(let key;(key=next());){
    if(key.kind!=="key"||!key.value||next()?.kind!=="="||next()?.kind!=="{")throw Error("expected_preset_key_equals_block");
    let end, depth=1;
    while(depth){
      const item=next();
      if(!item)throw Error("unterminated_preset_block");
      if(item.kind==="{")depth++;
      if(item.kind==="}")depth--;
      if(depth>128)throw Error("preset_block_too_deep");
      end=item.end;
    }
    results.push({key:key.value,text:text.slice(key.start,end)});
  }
  return results;
}

function single(text){
  const rows=blocks(text), row=rows[0];
  if(rows.length!==1||Buffer.byteLength(row.key)>192||/[\x00-\x1f]/u.test(row.key))throw Error("exactly_one_preset_required");
  return row;
}

async function officialText(client,host,key,source){
  if(source==="prescripted"||source==="user"){
    if(!host.host_scope||!key||host.screen!=="main_menu"||!host.local_menu_controls)
      throw Error("local_main_menu_and_preset_key_required");
    const response=await client.request("get_host_state",{sessionId:host.host_scope,
      parameters:{section:"presets",source,key,text:true}});
    if(response.status==="ok"&&response.data?.key===key&&response.data.source===source&&
       response.data.source_resolution==="native_vfs"&&single(response.data.text).key===key)
      return response.data;
    if(source==="prescripted"||response.data?.reason!=="native_preset_source_path_unavailable")
      return response.status==="ok"?{status:"outcome_unknown",reason:"native_preset_source_identity_mismatch"}:response;
  }
  if(!key||!["game","user"].includes(source))throw Error("preset_key_and_source_required");
  if(host.screen!=="main_menu"||host.local_menu_controls!==true||!host.user_root||!host.game_root)
    throw Error("local_main_menu_required");
  const root=await directory(source==="user"?host.user_root:join(host.game_root,"prescripted_countries"));
  const files=source==="user"?host.user_preset_files:(await readdir(root,{withFileTypes:true}))
    .filter(item=>item.isFile()).map(item=>item.name);
  if(!Array.isArray(files)||files.length>512)throw Error("preset_source_inventory_unavailable");
  const matches=[];
  for(const filename of new Set(files.filter(name=>typeof name==="string"&&basename.test(name)))){
    try {
      for(const row of blocks(await textFile(join(root,filename))))if(row.key===key)matches.push({...row,file:filename});
    }catch(error){if(error.code!=="ENOENT"||source!=="user")throw error;}
  }
  if(matches.length!==1)throw Error(matches.length?"ambiguous_preset_text":"preset_text_not_found");
  return {status:"ok",...matches[0],source,formal_source_read_only:true,
    source_resolution:source==="game"?"base_directory":"user_directory",loaded_bytes_identical:null};
}

function filename(value){
  if(typeof value!=="string"||!artifact.test(value))throw Error("managed_preset_filename_required");
  return value;
}

async function nativeCheck(client,host,file,key){
  const result=await client.request("get_host_state",{sessionId:host.host_scope,
    parameters:{section:"presets",isolated_file:file,key}});
  if(result.status!=="ok"||result.data?.design?.key!==key||result.data.design.source!=="isolated"||result.data.design.valid!==true)
    return {status:"rejected",data:{reason:"native_preset_validation_not_confirmed",native:result,published:false}};
  return result;
}

// The scope captured at startup must still be the live local main menu, with
// the same canonical isolated directory, immediately before a mutation.
async function assertHost(client,host,dir,reason){
  const result=await client.request("get_host_state",{});
  if(result.status!=="ok")throw Error(reason);
  const current=result.data;
  if(!current||current.host_process!==host.host_process||current.host_scope!==host.host_scope||current.screen!=="main_menu"||
      current.local_menu_controls!==true)throw Error(reason);
  let currentDir;
  try{currentDir=await isolated(current);}catch(error){throw Error(reason);}
  if(currentDir!==dir)throw Error(reason);
  return current;
}

function confirmRevision(cursor){
  const revision=typeof cursor==="string"&&cursor.startsWith("confirm:")?cursor.slice(8):"";
  if(!revisionPattern.test(revision))throw Error(cursor==="confirm"
    ? "preset_delete_requires_revision: rerun preset_export and use confirm:<revision>"
    : "preset_delete_requires_confirm_revision");
  return revision;
}

// Restore a moved file without overwriting a newer revision at the original
// name. link() is exclusive, so an existing path is never replaced.
async function restoreRevision(tombstone,path,expected){
  const before=await snapshot(tombstone);
  if(!stillOwned(before,expected.revision)||before.text!==expected.text)
    throw Error("preset_tombstone_identity_changed");
  try{await link(tombstone,path);}catch(error){if(error.code!=="EEXIST")throw error;}
  const [moved,current]=await Promise.all([snapshot(tombstone),snapshot(path)]);
  if(!stillOwned(moved,expected.revision)||moved.text!==expected.text||
      moved.identity!==current.identity||moved.text!==current.text)throw Error("preset_delete_restore_conflict");
  await unlink(tombstone);
}

async function existing(path){
  try{return await snapshot(path);}catch(e){if(e.code==="ENOENT")return null;throw e;}
}

// Hard-link publication and a file rename can change ctime. The remaining
// signature is volume + file id + byte count + nanosecond mtime.
function stillOwned(row,revision){
  return row&&revisionPattern.test(revision)&&
    row.revision.slice(0,row.revision.lastIndexOf("."))===revision.slice(0,revision.lastIndexOf("."));
}

async function unpin(path,copy){
  const current=await existing(path);
  if(!current)return;
  if(!copy||!stillOwned(current,copy.revision)||current.text!==copy.text)throw Error("preset_stage_identity_changed");
  await unlink(path);
}

async function createPin(journal,path,text){
  const handle=await open(path,"wx");
  try{await handle.writeFile(text,"utf8");await handle.sync();}finally{await handle.close();}
  const pinned=await snapshot(path);
  if(pinned.text!==text)throw Error("staged_preset_changed_after_pin");
  await journal.mark("pinned",{stage_revision:pinned.revision});
  return pinned;
}

export async function presetText(client,host,action,value,cursor,operationId,expectedRevision,journal){
  if(action==="preset_export"&&cursor!==undefined)return officialText(client,host,value,cursor);
  let dir;
  try{dir=await isolated(host,["preset_import","preset_clone"].includes(action));}
  catch(error){if(action!=="preset_library"||error.code!=="ENOENT")throw error;}
  if(action==="preset_library"){
    const offset=value===undefined?0:Number(value);
    if(!Number.isSafeInteger(offset)||offset<0)throw Error("invalid_preset_library_offset");
    if(!dir)return {status:"ok",offset,total:0,files:[],entries:[],next_offset:null};
    const files=(await readdir(dir,{withFileTypes:true})).filter(item=>item.isFile()&&artifact.test(item.name)).map(item=>item.name).sort();
    const page=files.slice(offset,offset+32), entries=[];
    for(const file of page){
      try{
        const {text,revision}=await snapshot(join(dir,file));
        entries.push({file,key:single(text).key,revision});
      }catch(error){if(error.code!=="ENOENT")entries.push({file,error:error.message});}
    }
    return {status:"ok",offset,total:files.length,files:page,entries,next_offset:offset+32<files.length?offset+32:null};
  }
  if(action==="preset_export"){
    const file=filename(value), {text,revision}=await snapshot(join(dir,file)), {key}=single(text);
    return {status:"ok",source:"isolated",file,key,text,revision};
  }
  if(action==="preset_delete"){
    const file=filename(value), expected=confirmRevision(cursor), path=join(dir,file);
    if(journal.record){
      const old=journal.record;
      if(old.action!==action||old.target!==file||old.source_revision!==expected)throw Error("operation_id_conflict");
      return {status:old.phase==="deleted"?"ok":"outcome_unknown",operation_id:operationId,original_lookup_only:true,
        historical:true,deleted:old.phase==="deleted"?true:null,phase:old.phase,do_not_retry:true};
    }
    await assertHost(client,host,dir,"host_scope_changed_before_preset_delete");
    const first=await snapshot(path);
    if(first.revision!==expected)throw Error("preset_revision_mismatch");
    const {key}=single(first.text);
    // Rename may change the file's metadata revision. Check the moved file's
    // original identity and exact contents rather than comparing timestamps.
    const stage=".delete-"+randomUUID()+".tmp",tombstone=join(dir,stage);
    await journal.begin(action,{stage,target:file,key,source_revision:expected});
    if(await existing(tombstone))throw Error("preset_tombstone_conflict");
    await rename(path,tombstone);
    let removed=false, failure=null;
    try{
      const moved=await snapshot(tombstone);
      if(moved.identity!==first.identity||moved.text!==first.text)throw Error("preset_revision_mismatch");
      await journal.mark("moved",{stage_revision:moved.revision});
      await assertHost(client,host,dir,"host_scope_changed_before_preset_delete");
      await journal.mark("removing");
      if((await snapshot(tombstone)).revision!==moved.revision)throw Error("preset_revision_mismatch");
      await unlink(tombstone);removed=true;
      await journal.mark("deleted",{},true);
      try{await lstat(path);}catch(error){if(error.code==="ENOENT"){
        return {status:"ok",deleted:true,file,key,source:"isolated",revision:expected};
      }throw error;}
      return {status:"ok",deleted:true,file,key,source:"isolated",revision:expected,path_recreated:true};
    }catch(error){failure=error;}
    if(!removed){
      try{await restoreRevision(tombstone,path,first);await journal.mark("restored",{},true);}
      catch(error){throw Error(failure.message+"; preset_delete_restore_unconfirmed: "+error.message);}
    }
    throw failure;
  }
  if(!["preset_import","preset_edit","preset_change","preset_clone"].includes(action))throw Error("unsupported_preset_text_action");
  const previous=["preset_edit","preset_change"].includes(action)?filename(value):null;
  const input=previous||action==="preset_clone"?cursor:value;
  if(!input||!uuid.test(operationId))throw Error("preset_input_path_and_operation_id_required");
  let text=await textFile(input);
  if(action==="preset_clone"){
    const draft=JSON.parse(text.replace(/^\uFEFF/u,""));
    if(!draft||typeof draft!=="object"||Array.isArray(draft)||
        Object.keys(draft).some(k=>!["source","key","changes"].includes(k))||
        !["prescripted","user","game"].includes(draft.source)||!draft.key||draft.key===value)
      throw Error("preset_clone_requires_source_and_new_key");
    const native=await officialText(client,host,value,draft.source);
    if(native.status!=="ok")return native;
    text=changeDesign(native.text,draft.changes??{},draft.key);
  }
  let previousRevision=null, previousText=null;
  if(previous){
    const token=typeof expectedRevision==="string"&&expectedRevision.startsWith("isolated:")?expectedRevision.slice(9):"";
    if(!revisionPattern.test(token))throw Error(expectedRevision===undefined
      ? "preset_edit_requires_revision: rerun preset_export and append isolated:<revision>"
      : "preset_edit_requires_confirm_revision");
    const before=await snapshot(join(dir,previous));
    if(before.revision!==token)throw Error("preset_revision_mismatch");
    if(action==="preset_change")text=changeDesign(before.text,JSON.parse(text.replace(/^\uFEFF/u,"")));
    if(single(before.text).key!==single(text).key)throw Error("preset_edit_key_changed_use_import");
    previousRevision=before.revision;
    previousText=before.text;
  }
  const {key}=single(text);
  const file=`preset-${operationId}.txt`, stage=`stage-${randomUUID()}.txt`, path=join(dir,stage), destination=join(dir,file);
  if(journal.record){
    const old=journal.record;
    if(old.action!==action||old.target!==file||old.previous!==previous||old.source_revision!==previousRevision||
       old.key!==key)throw Error("operation_id_conflict");
    const published=await existing(destination);
    if(published&&published.text!==text)throw Error("operation_id_conflict");
    const confirmed=old.phase==="published"&&stillOwned(published,old.stage_revision);
    return {status:confirmed?"ok":"outcome_unknown",data:{operation_id:operationId,file,key,
      phase:old.phase,persisted:!!confirmed,deduplicated:true,do_not_retry:true}};
  }
  await journal.begin(action,{stage,target:file,previous,key,source_revision:previousRevision});
  const copy=await createPin(journal,path,text);
  let result;
  try{
    const native=await nativeCheck(client,host,stage,key);
    if(native.status!=="ok"){result=native;return result;}
    await assertHost(client,host,dir,"host_scope_changed_before_preset_publication");
    if(previous){
      const before=await snapshot(join(dir,previous));
      if(before.revision!==previousRevision||before.text!==previousText)throw Error("preset_revision_mismatch");
    }
    if((await snapshot(path)).revision!==copy.revision)throw Error("staged_preset_changed_after_validation");
    await journal.mark("validated");
    await link(path,destination);
    const published=await snapshot(destination);
    const verified=published.identity===copy.identity&&published.text===text;
    if(verified)await journal.mark("linked");
    // Unlinking our temporary hard link can update the published inode's
    // metadata. Let the caller export the durable revision after cleanup.
    result={status:verified?"ok":"outcome_unknown",data:{file,key,previous_revision:previousRevision,edited_from:previous,
      revision_requires_export:true,persisted:verified,native_design:native.data.design}};
    return result;
  }finally{
    if(result?.status!=="outcome_unknown"){
      await unpin(path,copy);
      if(result)await journal.mark(result.status==="ok"?"published":"rejected",{},true);
    }
  }
}

// Start only the revision the caller exported. The observed bytes are
// pinned under a fresh stage name so the native read cannot pick a later
// revision of the managed artifact; the pin is removed by the caller.
export async function isolatedStart(client,host,file,revision,journal){
  if(typeof revision!=="string"||!revisionPattern.test(revision))throw Error("preset_start_requires_revision: rerun preset_export and use isolated:<revision>");
  const dir=await isolated(host), isolated_file=filename(file), path=join(dir,isolated_file);
  await assertHost(client,host,dir,"host_scope_changed_before_preset_start");
  const approved=await snapshot(path);
  if(approved.revision!==revision)throw Error("preset_revision_mismatch");
  const {key}=single(approved.text);
  const pin=`stage-${randomUUID()}.txt`, pinPath=join(dir,pin);
  await journal.begin("start_preset",{stage:pin,target:isolated_file,key,source_revision:revision});
  const copy=await createPin(journal,pinPath,approved.text);
  try{
    await assertHost(client,host,dir,"host_scope_changed_before_preset_start");
    const current=await snapshot(path);
    if(current.revision!==revision||current.text!==approved.text)throw Error("preset_revision_mismatch");
    if((await snapshot(pinPath)).revision!==copy.revision)throw Error("staged_preset_changed_after_pin");
    return {parameters:{action:"start_preset",key,source:"isolated",isolated_file:pin},
      cleanup:async result=>{
        await unpin(pinPath,copy);
        await journal.mark(result.status==="ok"&&result.data?.completion_confirmed?"started":"not_started",{},true);
      }};
  }catch(error){
    // Nothing was submitted yet: the caller only receives the pin after a
    // successful return, so remove it here on every pre-return failure.
    try{await unpin(pinPath,copy);await journal.mark("not_submitted",{},true);}catch{/* Leave the record for recovery. */}
    throw error;
  }
}

// Explicit recovery only; a plain operation lookup must not alter any file.
// No branch ever reissues an opening, validation, edit or delete command.
export async function recoverPreset(client,host,journal,receipt){
  const record=journal.record;
  const {action,operation_id:id,target,stage,phase,stage_revision:revision}=record;
  const unresolved=reason=>({status:"outcome_unknown",operation_id:id,reason,phase,
    original_lookup_only:true,stage_retained:true,do_not_retry:true});
  const done=async (outcome,details={})=>{
    await journal.mark(outcome,{},true);
    return {status:"ok",operation_id:id,recovery:outcome,original_lookup_only:true,native_resubmitted:false,...details};
  };
  filename(target);
  if(action==="preset_delete"?!movedName.test(stage):!pinName.test(stage))throw Error("invalid_host_stage_filename");
  const starting=action==="start_preset";
  if(starting&&record.host_process!==host.host_process)return unresolved("original_game_process_changed");
  let dir;
  if(starting&&host.screen==="in_game"&&host.local_session_controls&&
     host.save_root&&host.isolated_presets==="stellaris-ai-player-presets"){
    dir=await directory(join(dirname(await directory(host.save_root)),host.isolated_presets));
    const now=await client.request("get_host_state",{});
    if(now.status!=="ok"||now.data?.host_process!==host.host_process||now.data?.host_scope!==host.host_scope||
       now.data?.save_root!==host.save_root)return unresolved("host_changed_during_recovery");
  }else{
    dir=await isolated(host);
    await assertHost(client,host,dir,"host_changed_during_recovery");
  }
  const path=join(dir,target),temp=join(dir,stage);
  const [copy,current]=await Promise.all([existing(temp),existing(path)]);
  if(action==="preset_delete"){
    if(!copy){
      if(stillOwned(current,record.source_revision))return done("restored",{deleted:false});
      return unresolved("original_and_tombstone_unconfirmed");
    }
    if(!stillOwned(copy,record.source_revision)||single(copy.text).key!==record.key||
       revision&&!stillOwned(copy,revision)||current&&copy.identity!==current.identity)
      return unresolved("tombstone_identity_or_destination_changed");
    await restoreRevision(temp,path,copy);
    return done("restored",{deleted:false});
  }
  if(copy&&(!stillOwned(copy,revision)||single(copy.text).key!==record.key))
    return unresolved("preset_stage_identity_changed");
  if(starting){
    const exact=receipt?.operation_id===id&&receipt.action===action&&receipt.isolated_file===stage&&
      receipt.host_process===record.host_process&&receipt.submitted_scope===record.host_scope;
    const opened=exact&&receipt.status==="ok"&&receipt.submitted===true&&receipt.completion_confirmed===true&&
      receipt.submitted_scope===record.host_scope&&receipt.source==="isolated"&&receipt.key===record.key&&
      receipt.preset_handoff_confirmed===true;
    const declined=exact&&receipt.submitted===false&&!["pending","outcome_unknown"].includes(receipt.status);
    const unissued=receipt===null&&["planning","pinned"].includes(phase);
    if(!opened&&!declined&&!unissued)return unresolved("original_start_outcome_unconfirmed");
    if(copy&&copy.revision!==revision)return unresolved("preset_stage_revision_changed");
    if(copy)await unpin(temp,copy);
    return done(opened?"started":declined?"not_started":"not_submitted",{native_completion:!!opened});
  }
  if(!["preset_import","preset_edit","preset_change","preset_clone"].includes(action)||
      target!=="preset-"+id+".txt")throw Error("invalid_preset_publication_record");
  if(current){
    if(!["validated","linked"].includes(phase)||!stillOwned(current,revision)||single(current.text).key!==record.key||
        copy&&(copy.identity!==current.identity||copy.text!==current.text))return unresolved("published_revision_changed");
    if(copy)await unpin(temp,copy);
    return done("published",{file:target,persisted:true,revision_requires_export:true});
  }
  if(phase==="linked")return unresolved("published_revision_no_longer_present");
  if(copy&&copy.revision!==revision)return unresolved("preset_stage_revision_changed");
  if(copy)await unpin(temp,copy);
  return done("unpublished",{persisted:false});
}
