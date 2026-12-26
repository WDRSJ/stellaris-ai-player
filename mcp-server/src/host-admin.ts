// Local host administration. It has no player_id or empire grant and never
// participates in a batch, observation cursor, strategy lease or peer route.
import type { McpServer } from "@modelcontextprotocol/sdk/server/mcp.js";
import { randomUUID } from "node:crypto";
import { lstatSync, readFileSync, realpathSync } from "node:fs";
import { dirname, join } from "node:path";
import { fileURLToPath } from "node:url";
import { z } from "zod";
import { layout, responseView } from "./decision-text.js";
import { READ_BUDGET } from "./response-page.js";
import { buildId } from "./protocol.js";
import type { PipeClient } from "./pipe-client.js";

type Row=Record<string,unknown>;
type RunHost=(pipe:PipeClient,args:unknown[],options:{
  signal:AbortSignal;expectedScope?:string;onScope:(scope?:string,process?:string)=>void;onPending:()=>void;
})=>Promise<Row>;
const entry=new URL("../../Host-Session.mjs",import.meta.url);
const root=dirname(fileURLToPath(entry));
const literal=(v:unknown):v is Row=>v!==null&&typeof v==="object"&&!Array.isArray(v);
function regular(path:string){
  const stat=lstatSync(path);
  return stat.isFile()&&realpathSync.native(path).toLowerCase()===path.toLowerCase();
}
export function unifiedHostAvailable(){
  try{
    const stamp=join(root,"unified.json"),manifest=join(root,"stl-plugin.json");
    if(!regular(stamp)||!regular(manifest)||!regular(fileURLToPath(entry)))return false;
    const metadata=JSON.parse(readFileSync(stamp,"utf8").replace(/^\uFEFF/u,""));
    const plugin=JSON.parse(readFileSync(manifest,"utf8").replace(/^\uFEFF/u,""));
    return metadata?.build_id===buildId&&metadata.protocol_version===1&&
      plugin?.id==="stellaris-ai-player"&&plugin.dll==="stellaris_ai_player.dll"&&
      regular(join(root,plugin.dll))&&lstatSync(join(root,plugin.dll)).size===metadata.dll_bytes;
  }catch{return false;}
}

const reads=["state","operation","history","saves","galaxy","presets","preset","preset_library","preset_export","page"] as const;
const writes=["pause","speed","run_until","save","load","set_galaxy","return_to_menu","start_random","start_preset",
  "close_start_screen","preset_import","preset_clone","preset_edit","preset_change","preset_delete","recover"] as const;
const uuid=z.string().regex(/^[0-9a-f]{8}(?:-[0-9a-f]{4}){3}-[0-9a-f]{12}$/u);
const key=z.string().min(1).max(192).regex(/^[^\x00-\x1f]+$/u);
const basename=z.string().min(1).max(255).regex(/^[^<>:"/\\|?*\x00-\x1f]+$/u);
const input=z.object({
  op:z.enum([...reads,...writes]),
  host_scope:z.string().min(1).max(128).optional().describe("Current state.host_scope. Required for each write."),
  operation_id:uuid.optional().describe("Fresh lowercase UUID for a write. Original UUID for operation/recover."),
  commit:z.literal(true).optional(),
  paused:z.boolean().optional(),game_speed:z.number().int().min(1).max(5).optional(),
  days:z.number().int().min(1).max(177131970).optional(),
  until_date:z.string().regex(/^\d{4,6}\.(0[1-9]|1[0-2])\.(0[1-9]|[12]\d|30)$/u).optional(),
  max_seconds:z.number().int().min(1).max(600).optional().describe("Local run_until wall-clock budget. Defaults to 60 seconds."),
  name:basename.optional(),campaign:basename.optional(),file:basename.optional(),
  key:key.optional(),new_key:key.optional(),source:z.enum(["prescripted","user","game","isolated"]).optional(),
  revision:z.string().regex(/^v1(?:\.[a-z0-9]{1,16}){5}$/u).optional(),
  settings:z.record(z.union([z.number().finite(),z.boolean(),z.string().max(192),z.null()])).optional(),
  changes:z.record(z.union([z.string().max(65536),z.array(z.string().max(512)).max(512)])).optional(),
  text:z.string().min(1).max(1048576).optional().describe("One UTF-8 empire design block. Never a local path."),
  offset:z.number().int().min(0).max(Number.MAX_SAFE_INTEGER).optional(),
  limit:z.number().int().min(1).max(32).optional(),
  part_token:uuid.optional(),opening_operation_id:uuid.optional(),
}).strict();
type Args=z.infer<typeof input>;
const writing=(q:Args)=>writes.some(op=>op===q.op);
function command(q:Args):unknown[]{
  const {op,operation_id:id}=q;
  const write=writing(q);
  if(write&&(!q.host_scope||!id||q.commit!==true))throw Error("host_write_requires_scope_operation_id_and_commit");
  function only(...fields:(keyof Args)[]){
    const allowed=new Set<string>(["op",...fields,...(write?["commit","host_scope","operation_id"]:[])]);
    if(Object.keys(q).some(k=>!allowed.has(k)))throw Error("unexpected_host_parameters");
  }
  function need<T>(v:T|undefined,field:string):T{
    if(v===undefined)throw Error("host_requires_"+field);
    return v;
  }
  const file=()=>need(q.file,"file"),design=()=>need(q.key,"key"),revision=()=>need(q.revision,"revision");
  const source=()=>need(q.source,"source");
  const draft=()=>({text:need(q.text,"text")});
  switch(op){
    case "state":case "galaxy":only();return [op];
    case "operation":only("operation_id");return [op,need(id,"operation_id")];
    case "history":case "preset_library":only("offset");return [op,q.offset];
    case "saves":only("campaign","offset");return [op,q.campaign,q.offset];
    case "presets":only("offset","limit");return [op,q.offset,q.limit];
    case "preset":
      only("source","key");
      if(q.source&&q.source!=="prescripted"&&q.source!=="user")throw Error("native_preset_source_required");
      return [op,design(),q.source];
    case "preset_export":
      if(source()==="isolated"){only("source","file");return [op,file()];}
      only("source","key");return [op,design(),q.source];
    case "page":only("part_token","offset");return [op,need(q.part_token,"part_token"),need(q.offset,"offset")];
    case "run_until":{
      only("days","until_date","game_speed","max_seconds");
      if(q.days!=null&&q.until_date!=null)throw Error("choose_days_or_until_date");
      const {days,until_date,game_speed,max_seconds}=q;
      return [op,JSON.stringify({days,until_date,game_speed,max_seconds}),id];
    }
    case "pause":only("paused");return [op,q.paused===false?"off":"on",id];
    case "speed":only("game_speed");return [op,String(need(q.game_speed,"game_speed")),id];
    case "save":only("name");return [op,need(q.name,"name"),id];
    case "load":only("campaign","file");return [op,need(q.campaign,"campaign"),file(),id];
    case "set_galaxy":only("settings");return [op,JSON.stringify(need(q.settings,"settings")),id];
    case "return_to_menu":case "start_random":case "recover":only();return [op,id];
    case "close_start_screen":only("opening_operation_id");return [op,q.opening_operation_id,id];
    case "start_preset":
      if(source()==="isolated"){only("source","file","revision");return [op,file(),"isolated:"+revision(),id];}
      if(q.source==="game")throw Error("use_native_preset_source_or_clone");
      only("source","key");return [op,design(),q.source,id];
    case "preset_import":only("text");return [op,draft(),id];
    case "preset_clone":
      only("source","key","new_key","changes");
      if(source()==="isolated")throw Error("use_preset_change_for_isolated");
      return [op,design(),{text:JSON.stringify({source:q.source,key:need(q.new_key,"new_key"),changes:q.changes})},id];
    case "preset_edit":only("file","revision","text");return [op,file(),draft(),"isolated:"+revision(),id];
    case "preset_change":
      only("file","revision","changes");
      return [op,file(),{text:JSON.stringify(need(q.changes,"changes"))},"isolated:"+revision(),id];
    case "preset_delete":only("file","revision");return [op,file(),"confirm:"+revision(),id];
  }
}

const privateFields=new Set(["game_root","user_root","save_root","host_process","user_preset_files","path"]);
function visible(value:unknown):unknown{
  if(Array.isArray(value))return value.map(visible);
  if(!literal(value))return value;
  return Object.fromEntries(Object.entries(value).filter(([k])=>!privateFields.has(k)).map(([k,v])=>{
    if(typeof v==="string"&&["error","cleanup_error","file"].includes(k)&&/(?:[a-z]:[\\/]|\\\\)/iu.test(v))
      return [k,"local_file_detail_withheld"];
    return [k,visible(v)];
  }));
}
type Part={text:string;scope:string;process:string;expires:number;summary:Row};
const parts=new Map<string,Part>();
function fragment(token:string,part:Part,offset:number):Row{
  if(offset>=part.text.length||/[\uDC00-\uDFFF]/u.test(part.text[offset]))throw Error("bad_host_page_offset");
  let end=Math.min(offset+READ_BUDGET-1024,part.text.length);
  for(;;){
    if(end<part.text.length&&/[\uDC00-\uDFFF]/u.test(part.text[end]))--end;
    const result={...part.summary,part_token:token,offset,next_offset:end<part.text.length?end:null,
      format:"json_text_concat_then_parse",part:part.text.slice(offset,end)};
    if(Buffer.byteLength(JSON.stringify(result))<=READ_BUDGET)return result;
    end=offset+Math.floor((end-offset)*0.75);
    if(end<=offset)throw Error("host_page_unavailable");
  }
}
function bound(body:Row,scope?:string,process?:string):Row{
  const text=JSON.stringify(body);
  if(Buffer.byteLength(text)<=READ_BUDGET)return body;
  const data=literal(body.data)?body.data:body;
  const summary={status:body.status,operation_id:body.operation_id??data.operation_id,submitted:data.submitted,
    completion_confirmed:data.completion_confirmed,do_not_retry:body.do_not_retry??data.do_not_retry};
  if(!scope||!process)return {...summary,detail_unavailable:"active_local_host_scope_required"};
  if(parts.size>=4)parts.delete(parts.keys().next().value!);
  const token=randomUUID(),part={text,scope,process,expires:Date.now()+180000,summary};
  parts.set(token,part);
  return fragment(token,part,0);
}
function hostResult(body:Row){
  return {content:[{type:"text" as const,text:JSON.stringify(body)}],structuredContent:body,
    isError:!["ok","pending","operation_pending"].includes(String(body.status))};
}
export function registerHost(server:McpServer,client:PipeClient){
  server.registerTool("ai_player_host_session",{
    description:"Local main menu or single-player host only. Independent of empire control. Begin with state. Writes need current host_scope, fresh operation_id and commit=true. op=pause pauses by default. Resume requires op=pause, paused=false. Omit paused on run_until. run_until can change the local SP clock. Give days or until_date, optionally game_speed and max_seconds. Already pending events leave time unchanged. Otherwise it stops on attention, date, pause or the time limit. For uncertain outcomes use operation then recover with the ORIGINAL ID. Load uses an isolated copy. Preset edits create isolated revisions. For part_token continue via page with next_offset.",
    inputSchema:input.extend({view:responseView}),annotations:{readOnlyHint:false,destructiveHint:true,openWorldHint:false},
  },async({view,...args},{signal})=>{
    const response=(body:Row)=>layout(hostResult(body),view);
    let scoped:string|undefined,owner:string|undefined;
    let pending=false;
    try{
      const argv=command(args);
      for(const [key,p] of parts)if(p.expires<Date.now())parts.delete(key);
      if(args.op==="page"){
        const token=args.part_token!,part=parts.get(token);
        if(!part)throw Error("host_page_expired");
        const current=await client.request("get_host_state",{signal});
        if(current.status!=="ok"||current.data.host_scope!==part.scope||current.data.host_process!==part.process){
          parts.delete(token);throw Error("host_page_scope_changed");
        }
        return response(fragment(token,part,args.offset!));
      }
      if(!unifiedHostAvailable())throw Error("unified_host_unavailable");
      const host=await import(entry.href) as {runHost:RunHost};
      const raw=await host.runHost(client,argv,{signal,expectedScope:args.host_scope,
        onPending:()=>{pending=true;},
        onScope:(scope,process)=>{scoped=scope;owner=process;}});
      if(literal(raw.data)&&raw.data.host_process===owner&&typeof raw.data.resulting_scope==="string")
        scoped=raw.data.resulting_scope;
      const body={status:"ok",...(visible(raw) as Row)};
      if(args.op==="state"&&body.status==="ok")Object.assign(body,{
        host_actions:{read:reads,write:writes,scope:"local_menu_or_single_player_only",
          run_until:"days or until_date, optional game_speed and max_seconds. A bounded run owns only its final pause. Use operation with the original UUID to read back.",
          save:"name without .sav",load:"campaign and file from saves. Use recover at the main menu to remove the copy.",
          preset:"presets and preset use native keys. preset_export takes source+key or source=isolated+file.",
          preset_change:"file, revision and changes. Use preset_export for the current revision.",
          preset_clone:"source, key, new_key and optional changes. Use text for preset_import or preset_edit.",
          sources:["prescripted","user","isolated","game (base text only)"]}});
      return response(bound(body,scoped,owner));
    }catch(error){
      const reason=error instanceof Error&&/^[a-z0-9_]{1,128}$/u.test(error.message)?error.message:
        literal(error)&&typeof error.status==="string"?error.status:"host_request_unavailable";
      const uncertain=pending&&writing(args);
      const transport=literal(error)&&typeof error.status==="string"&&/^[a-z0-9_]{1,64}$/u.test(error.status)
        ?error.status:signal.aborted?"cancelled":"invalid_request";
      return response({status:uncertain?"outcome_unknown":transport,reason,
        operation_id:args.operation_id,submitted:uncertain?null:false,
        ...(uncertain?{do_not_retry:true,lookup:"operation"}:
          reason==="operation_id_conflict"?{lookup:"operation",do_not_retry:true}:
          reason==="host_write_requires_scope_operation_id_and_commit"?{missing:["host_scope","operation_id","commit"].filter(k=>!(args as Row)[k])}:
          reason==="unexpected_host_parameters"&&args.op==="run_until"?
            {allowed:["op","operation_id","host_scope","commit","days","until_date","game_speed","max_seconds"],choose_one:["days","until_date"]}:{})});
    }
  });
}
