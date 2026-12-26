import type { CallToolResult } from "@modelcontextprotocol/sdk/types.js";
import { z } from "zod";
import { groupedRoute, groups, type Spec } from "./model-layer.js";
import { cleanText } from "./response-page.js";
import { readScope } from "./player-view.js";

export type Row=Record<string,unknown>;
export type PlayerReadContext={signal:AbortSignal;inspectRead?:boolean;receiptOnly?:boolean};
export type Handler=(args:Row,ctx:PlayerReadContext)=>Promise<CallToolResult>;
export type Entry={spec:Spec;handler:Handler};
export const record=(x:unknown):x is Row=>!!x&&typeof x==="object"&&!Array.isArray(x);
export const word=z.string().regex(/^[a-z][a-z0-9_]{0,79}$/);
export const label=z.string().regex(/^[A-Za-z0-9_.-]{1,64}$/);
export const scope=["session_id","player_id","country_id","p0"];
export const pick=(r:Row,keys:readonly string[])=>Object.fromEntries(keys.filter(k=>Object.hasOwn(r,k)).map(k=>[k,r[k]]));
export const bytes=(value:unknown)=>Buffer.byteLength(JSON.stringify(value));
export const compact=(method:string)=>groups.find(g=>g.name===method);
export const unprefix=(method:string)=>method.replace(/^ai_player_/u,"");
export function result(v:Row,error=v.status!=="ok"):CallToolResult{
  const value=cleanText(v) as Row;
  return {content:[{type:"text",text:JSON.stringify(value)}],structuredContent:value,...(error?{isError:true}:{})};
}
export function problem(reason:string,data:Row={}){
  return result({status:"invalid_request",data:{reason,...data,submitted:false}});
}
export function matchesObserver(who:Row,v:Row){
  const d=v.data;
  if(!record(d))return false;
  const paired=who.player_id==="p0-"+who.session_id&&v.player_id==="paired-read-"+who.session_id&&
    record(d.p0)&&d.p0.player_id===who.player_id;
  return v.session_id===who.session_id&&(paired||v.player_id===who.player_id)&&v.country_id!=null&&
    (who.country_id===undefined||v.country_id===who.country_id);
}
type ReadScope=ReturnType<typeof readScope>;
export const readScopeMatches=(prior:ReadScope,current:ReadScope)=>prior.session===current.session&&prior.player===current.player&&
  prior.country===current.country&&prior.build===current.build&&prior.generation===current.generation&&
  (prior.world==null||current.world==null||prior.world===current.world)&&
  (prior.control==null||current.control==null||prior.control===current.control);

// Resolve compact and atomic names once, then use the exact atomic schema and handler.
// Nested parameters can never override the caller's binding.
export function resolveCall(raw:string,op:string|undefined,params:Row):{method:string;params:Row}|{reason:string;ops?:string[]}{
  const method=unprefix(raw),group=compact(method),chosen=op??params.op;
  if(scope.some(k=>Object.hasOwn(params,k)))return {reason:"nested_identity_forbidden"};
  if(group&&(typeof chosen!=="string"||!Object.hasOwn(group.ops,chosen)))
    return {reason:"compact_operation_required",ops:Object.keys(group.ops)};
  if(!group&&chosen!==undefined&&groupedRoute(method)?.op!==chosen||op!==undefined&&params.op!==undefined&&op!==params.op)
    return {reason:"operation_mismatch"};
  const {op:_,...fields}=params;
  const atom=group?group.ops[String(chosen)]:method;
  if(atom==="get_planets"&&fields.section!==undefined&&fields.management===undefined&&
     (fields.colony_id===undefined)!==(fields.planet_id===undefined))fields.management=true;
  return {method:atom,params:fields};
}
export function scopedRead(method:string,entry?:Entry):entry is Entry{
  return !!entry?.spec.annotations.readOnlyHint&&Object.hasOwn(entry.spec.inputSchema.shape,"player_id")&&
    !["list_empires","wait_for_update","execute_batch","get_session"].includes(method);
}
export function invalidFields(e:z.ZodError){
  return e.issues.flatMap(x=>x.code==="unrecognized_keys"?x.keys.map(k=>[...x.path,k].join(".")):[x.path.join(".")]).slice(0,8);
}
