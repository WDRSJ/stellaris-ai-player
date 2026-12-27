import { randomUUID } from "node:crypto";
import { gameDay } from "./l0-delivery.js";
import { isDeepStrictEqual } from "node:util";

type Row=Record<string,unknown>;
const record=(x:unknown):x is Row=>!!x&&typeof x==="object"&&!Array.isArray(x);
const size=(x:unknown)=>Buffer.byteLength(JSON.stringify(x));
const selectors:Record<string,string>={
  fleets:"fleet_id",systems:"system_id",planets:"planet_id",colonies:"planet_id",
  designs:"design_id",contacts:"country_id",hired_leaders:"leader_id",non_roster_candidates:"leader_id",
  armies:"army_id",templates:"species_id",surveyed_sites:"planet_id",council_positions:"position_id",
  resources:"resource_key",choices:"tradition_key",pending_events:"event_instance_id",
  astral_rifts:"astral_rift_id",vivarium_critters:"vivarium_critter_id",archaeological_sites:"site_id",event_chains:"entry_token",held_relics:"relic_key"
};
const simple=["name","display_name","localized_name"];
const identity=(r:Row)=>Object.fromEntries(Object.entries(r).filter(([k,v])=>
  (simple.includes(k)||k.endsWith("_id")||k.endsWith("_key")||k==="key"||k==="action"||k==="event_token"||k==="entry_token"||
   k==="subject_kind"||k==="role"||k==="design_version"||k==="construction_type")&&(typeof v==="number"||typeof v==="string")));
const normalize=(s:string)=>s.normalize("NFC").trim();
type Scope={session:unknown;player:unknown;country:unknown;build:unknown;generation:unknown;world:unknown;control:unknown};
export function readScope(v:Row):Scope{
  const d=v.data as Row,p=record(d.p0)?d.p0:{};
  return {session:v.session_id,player:p.player_id??v.player_id,country:v.country_id,build:d.build_id,
    generation:d.session_generation,world:p.world_id??d.world_id,control:p.control_version??d.control_version};
}
type Query={method:string;name?:string;params?:Row;list?:string;where?:Row;fields?:string[];resume_name?:string;since_view?:string;
  track?:boolean;sort?:string;descending?:boolean;expected_revision?:number;expected_count?:number};
type Search={
  kind:"search";scope:Scope;query:Row;revision:unknown;total:unknown;pages:number;offset:number;
  matched:number;unnamed:number;partial:boolean;targets:Row[];seen:number;
};
type View={kind:"view";scope:Scope;query:Row;revision:number;day:number|null;rows:Row[]};
type State=Search|View;
function identityQuery({track,since_view,resume_name,expected_revision,expected_count,...q}:Query){return q;}
// A token references read-only, projected information within one MCP process.
// A current production read is required before a comparison or continuation.
// No token is usable to authorize, replay, or infer a write.
export class PlayerViews{
  private readonly saved=new Map<string,State>();
  private keep(v:State,token=randomUUID()){
    while(this.saved.size>=64)this.saved.delete(this.saved.keys().next().value!);
    this.saved.set(token,v);
    return token;
  }
  lookup(q:Query,who:Row){
    if(!q.resume_name)return;
    const s=this.saved.get(q.resume_name);
    if(s?.kind!=="search"||s.scope.session!==who.session_id||s.scope.player!==who.player_id||
      who.country_id!==undefined&&who.country_id!==s.scope.country||!isDeepStrictEqual(identityQuery(q),s.query))return;
    return structuredClone(s);
  }
  // Source cursors are authoritative even when no visible rows matched.
  scan(prior:Search|undefined,q:Query,v:Row,list:string,source:unknown,selected:Row[]){
    const scope=readScope(v),d=v.data as Row,revision=v.revision;
    const next=list==="choices"?d.next_definition_offset:list==="non_roster_candidates"?d.next_candidate_offset:d.next_offset;
    const total=list==="choices"?d.definition_count:list==="non_roster_candidates"?undefined:d.total_count;
    const state:Search=prior??{kind:"search",scope,query:identityQuery(q),revision,total,
      pages:0,offset:0,matched:0,unnamed:0,partial:false,targets:[],seen:0};
    if(!Object.hasOwn(selectors,list)||!Array.isArray(source)||q.params?.list_key!==undefined)
      return {problem:"name_collection_unavailable"};
    if(!isDeepStrictEqual(scope,state.scope))return {problem:"scope_changed"};
    if(scope.generation==null||scope.build==null||revision==null||revision!==state.revision||total!==state.total||
      d.scan_revision_changed===true||d.offset!==undefined&&d.offset!==state.offset)
      return {problem:"collection_changed_restart"};
    const field=selectors[list];
    state.pages++;
    state.seen+=source.length;
    state.partial ||= d.response_incomplete===true||d.readback_complete===false||d.colonies_readable===false||
      d.collection_verified===false||d.truncated===true||d.has_more===true&&next==null&&
      !["non_roster_candidates","choices"].includes(list);
    for(const r of source){
      if(!record(r)||r[field]==null){
        if(list!=="contacts"||!record(r)||r.contact_state!=="first_contact_in_progress")state.partial=true;
        continue;
      }
      if(!simple.some(k=>typeof r[k]==="string"&&normalize(String(r[k]))))state.unnamed++;
    }
    for(const r of selected){
      state.matched++;
      if(r[field]==null)state.partial=true;
      if(state.targets.length<8)state.targets.push(identity(r));
    }
    if(next===null)return {state,done:true};
    if(typeof next!=="number"||!Number.isSafeInteger(next)||next<=state.offset||next>0x100000)
      return {problem:"name_cursor_unavailable"};
    state.offset=next;
    return {state,done:false};
  }
  names(s:Search,done:boolean){
    const complete=done&&!s.partial&&!s.unnamed;
    const token=done||size(s)>32768?undefined:this.keep(s);
    return {status:"ok",name:s.query.name,pages:s.pages,source_rows:s.seen,matches:s.matched,
      targets:s.targets,targets_truncated:s.matched>s.targets.length,unreadable_names:s.unnamed,complete,
      resolution:s.matched>1?"ambiguous":!complete?"incomplete":s.matched?"unique":"not_found",
      unique_target:complete&&s.matched===1?s.targets[0]:undefined,resume_name:token,
      next_offset:done?null:s.offset,token_unavailable:!done&&!token};
  }
  prepareDelta(q:Query,v:Row,page:Row):{page:Row;commit?:()=>void}{
    if(!Array.isArray(page.rows))return {page};
    const scope=readScope(v),query=identityQuery(q),prior=q.since_view?this.saved.get(q.since_view):undefined;
    if(scope.generation==null||scope.build==null||!Number.isSafeInteger(v.revision)||page.response_incomplete===true||page.readback_complete===false)
      return {page:{...page,view_reset:"source_incomplete"}};
    const state:View={kind:"view",scope,query,revision:v.revision as number,day:gameDay(v.game_date),rows:page.rows};
    if(size(state)>262144)return {page:{...page,view_reset:"view_too_large"}};
    const token=randomUUID();
    const commit=()=>{if(!this.saved.has(token))this.keep(state,token);};
    if(!q.since_view)return {page:{...page,view_token:token},commit};
    if(!prior||prior.kind!=="view"||!isDeepStrictEqual(prior.scope,scope)||!isDeepStrictEqual(prior.query,query))
      return {page:{...page,view_token:token,view_reset:"scope_query_or_cache_changed"},commit};
    if(prior.revision>state.revision||prior.day!=null&&state.day!=null&&prior.day>state.day)
      return {page:{...page,view_token:token,view_reset:"time_changed"},commit};
    const changes:Row[]=[];
    page.rows.forEach((row,index)=>{
      if(!isDeepStrictEqual(prior.rows[index],row))changes.push({index,row});
    });
    const {rows,...header}=page;
    return {page:{...header,view_token:token,previous_revision:prior.revision,changes,...(header.row_count!==undefined?{source_total_count:header.row_count}:{}),row_count:rows.length,
      previous_count:prior.rows.length,delta_scope:"projected_page_by_index",
      hint:"在上一页按 index 替换行，再截到 row_count。离开本页不能证明对象已删除。"},commit};
  }
}
