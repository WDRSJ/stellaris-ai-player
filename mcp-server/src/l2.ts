import { z } from "zod";
import type { PipeClient } from "./pipe-client.js";
import { objectId, type RequestArguments, type Response } from "./protocol.js";

type Row=Record<string,unknown>;
const row=(v:unknown):v is Row=>!!v && typeof v==="object" && !Array.isArray(v);
const key=z.string().min(1).max(4096).refine(s=>!s.includes("\0") && Buffer.byteLength(s)<=4096).optional();
const id=objectId.optional();
export const resolutionFavors=z.array(z.object({country_id:objectId,count:z.number().int().positive().max(2147483647)}).strict())
  .min(1).max(128)
  .refine(rows=>new Set(rows.map(r=>r.country_id)).size===rows.length&&rows.reduce((sum,r)=>sum+r.count,0)<=2147483647,
    "Select each country once and keep the total within the native count range.")
  .transform(rows=>[...rows].sort((a,b)=>a.country_id-b.country_id)).optional();
export const spyAssets=z.array(objectId).max(256).refine(ids=>new Set(ids).size===ids.length,
  "Use distinct asset IDs from this network. An empty list assigns none.").optional();
const colony={planet_id:id,colony_id:id};
const filters:Record<string,z.ZodRawShape>={
  get_planets:colony,get_colonies:colony,get_species:{species_id:id},get_economy:{resource_key:key},
  get_research:{area:z.enum(["physics","engineering","society"]).optional(),tech_key:key},
  get_leaders:{leader_id:id},get_diplomacy:{target_country_id:id},get_government:{position_id:id},
  get_galaxy:{system_id:id},get_expansion:{planet_id:id},get_traditions:{key},
  get_situations:{situation_id:id,planet_id:id,key}
};
export const legacyField:Record<string,string>={
  get_planets:"planets",get_colonies:"colonies",get_species:"templates",get_economy:"resources",
  get_leaders:"hired_leaders",get_diplomacy:"contacts",get_government:"council_positions",
  get_galaxy:"systems",get_expansion:"surveyed_sites",get_traditions:"items",get_situations:"items"
};
export function l2Input(method:string,base:z.AnyZodObject):z.AnyZodObject {
  if(method==="get_research")return base.extend({...filters[method],
    research_view:z.enum(["completed","queue","saved"]).optional().describe("Bound empire’s completed levels, ordered research and projects, or retained progress. Omit for the current cards.")});
  if(method==="get_traditions")return base.extend({...filters[method],
    tradition_kind:z.enum(["tradition","ascension_perk","tree"]).optional()});
  if(method==="get_galaxy")return base.extend({...filters[method],sectors:z.literal(true).optional(),
    sector_id:id,unassigned:z.literal(true).optional(),overview:z.literal(true).optional(),map:z.literal(true).optional(),
    center_system_id:id,jumps:z.number().int().min(0).max(0x100000).optional(),
    lane_offset:z.number().int().min(0).max(8192).optional(),window_id:z.string().regex(/^map-[0-9]+-[0-9]+$/).max(64).optional()});
  if(method==="get_planets")return base.extend({...colony,management:z.literal(true).optional()
      .describe("Implied by section plus exactly one owned planet_id or colony_id. Management limit 1–32. Features scan at most 8 source positions and queues return up to 12 items per page."),
    stratum_offset:z.number().int().min(0).max(16384).optional(),job_id:id,assignment_offset:z.number().int().min(0).max(16384).optional(),
    deposit_id:id,modifier_offset:z.number().int().min(0).max(65536).optional(),
    link_index:id,target_planet_class:key,
    queue_item_id:id,district_id:id,zone_slot_id:id,zone_id:id,building_id:id,
    species_id:id,period:z.enum(["current","last"]).optional(),
    workforce_limit_raw:z.number().int().min(0).max(Number.MAX_SAFE_INTEGER).optional(),
    automated_workforce_limit_raw:z.number().int().min(0).max(Number.MAX_SAFE_INTEGER).optional(),
    section:z.enum(["buildings","districts","zones","queue","decisions","jobs","population","demographics","production","designations","ascension","resettlement","terraforming","features"]).optional(),decision_key:key,pop_group_id:id,target_colony_id:id});
  if(method==="get_diplomacy")return base.extend({...filters[method],resolutions:z.literal(true).optional(),resolution_id:id,
    resolution_view:z.enum(["proposals","members","favors","focus"]).optional(),
    resolution_key:z.string().min(1).max(256).refine(k=>!k.includes("\0")&&Buffer.byteLength(k)<=256).optional(),
    ideology_id:id,favors:resolutionFavors,
    first_contacts:z.literal(true).optional(),first_contact_id:id,check_choices:z.boolean().optional(),
    spy_networks:z.literal(true).optional(),network_id:id,asset_offset:z.number().int().min(0).max(65536).optional(),
    operation_options:z.literal(true).optional().describe("Use the network ID for operation types, then operation_key for target quotes. Up to 8 rows."),
    operation_key:z.string().min(1).max(256).refine(s=>!s.includes("\0")&&Buffer.byteLength(s)<=256).optional(),
    spy_target_id:id,asset_ids:spyAssets,auto_accept:z.boolean().optional(),
    operation_offset:z.number().int().min(0).max(65536).optional(),spy_operation_id:id,
    operation_asset_offset:z.number().int().min(0).max(65536).optional(),
    operation_event_offset:z.number().int().min(0).max(4096).optional(),
    proposal_id:z.string().regex(/^[1-9][0-9]{0,19}$/).optional().describe("Exact federation vote or war invitation ID as a decimal string."),
    terms_offset:z.number().int().min(0).max(262144).optional().describe("Page long federation vote terms using proposal_id."),
    diplomatic_view:z.enum(["federation","federation_associates","federation_laws","federation_votes","war_invitations","subjects","subject_agreements","trade_deals","trade_terms","intelligence","pre_ftl"]).optional(),deal_id:id});
  if(method==="get_species")return base.extend({...filters[method],rights:z.literal(true).optional(),right_group:key,right_key:key,
    species_view:z.enum(["empire","galaxy"]).optional().describe("Player-visible populations and owned templates. Add species_id to inspect traits and native eligibility."),
    default_rights:z.literal(true).optional().describe("Use rights=true without species_id for empire defaults and reset scope."),
    trait_key:z.string().min(1).max(256).refine(s=>Buffer.byteLength(s)<=256&&!s.includes("\0")).optional(),
    editor_only:z.boolean().optional().describe("Limit the trait catalog to the species editor's visible choices."),
    available_only:z.boolean().optional().describe("Show native toggles permitted against the current trait set."),
    modification:z.literal(true).optional(),template_action:z.enum(["create","modify","apply"]).optional(),
    name:z.string().min(1).max(256).optional(),plural:z.string().min(1).max(256).optional(),adjective:z.string().min(1).max(256).optional(),trait_keys:z.array(z.string().min(1).max(256)).max(128).optional(),
    source_species_id:id,colony_ids:z.array(objectId).min(1).max(256).optional()});
  if(method==="get_government")return base.extend({...filters[method],edicts:z.literal(true).optional(),edict_key:key,
    active_only:z.boolean().optional(),available_only:z.boolean().optional(),
    discoveries:z.enum(["astral_actions","artifact_actions"]).optional().describe("Available definitions, activation conditions, usage, costs and target requirements."),
    archive:z.union([z.literal(true),z.literal("vivarium")]).optional().describe("true: exhibits and auto-culling settings. vivarium: owned live creatures, capacity and cull rewards."),
    civic_targets:z.literal(true).optional().describe("Elections, factions, Shroud accords and callings, crisis path, objectives and currency. A met currency threshold does not imply level advancement. Check projects and events."),
    empire_choices:z.enum(["shroud","tenets","ideology"]).optional(),
    action_key:z.string().min(1).max(256).optional(),tenet_key:z.string().min(1).max(256).optional(),ideology_id:id,system_id:id,
    relics:z.literal(true).optional(),relic_key:key,civics:z.literal(true).optional(),civic_key:z.string().min(1).max(256).optional(),
    authorities:z.literal(true).optional(),authority_key:z.string().min(1).max(256).optional(),
    add_civics:z.array(z.string().min(1).max(256)).max(128).optional(),remove_civics:z.array(z.string().min(1).max(256)).max(128).optional()});
  if(method==="get_leaders")return base.extend({...filters[method],assignments:z.literal(true).optional()});
  if(method==="get_situations")return base.extend({...filters[method],project_id:id,projects:z.literal(true).optional(),
    event_chains:z.literal(true).optional().describe("Read this country's active chains, visible counters, points of interest, missions and linked special projects. Supply chain_key or check_choices=true for native pin and track actions."),
    chain_key:z.string().min(1).max(256).regex(/^[^\0\r\n\t]+$/).optional().describe("Exact active chain in the event_chains view."),
    astral_rifts:z.literal(true).optional(),astral_rift_id:id,archaeological_sites:z.literal(true).optional(),site_id:id,science_fleet_id:id});
  if(method==="get_economy")return base.extend({...filters[method],market:z.literal(true).optional(),
    market_view:z.enum(["quotes","monthly","history"]).optional().describe("History records observed budget postings. Use next_before_posting for the next page."),
    trade_id:z.number().int().nonnegative().max(2147483647).optional().describe("Read a single monthly order, optionally preview its revised amount and price."),
    before_posting:z.number().int().positive().max(4294967294).optional(),
    breakdown:z.literal(true).optional(),period:z.enum(["current","last"]).optional(),
    amount:z.number().int().positive().max(2147483647).optional(),price:z.number().int().min(0).max(2147483647).optional(),
    trade_side:z.enum(["buy","sell"]).optional(),multiplier:z.number().int().positive().max(2147483647).optional()});
  return Object.hasOwn(filters,method)?base.extend(filters[method]):base;
}
export const READ_BUDGET=24*1024;
export function researchNext(d:Row):unknown {
  if(!row(d.areas)) return undefined;
  const offsets:number[]=[];
  for(const area of Object.values(d.areas)) {
    if(!row(area) || !row(area.page) || !Array.isArray(area.candidates)) return undefined;
    const next=area.page.next_offset;
    if(next!==null) {
      if(typeof next!=="number" || !Number.isSafeInteger(next)) return undefined;
      offsets.push(next);
    }
  }
  return offsets.length?Math.min(...offsets):null;
}
function select(method:string,d:Row,match:Row):number | undefined {
  if(method==="get_research") {
    if(!row(d.areas)) return;
    if(match.area!==undefined) {
      if(!Object.hasOwn(d.areas,String(match.area))) return;
      d.areas={ [String(match.area)]:d.areas[String(match.area)] };
    }
    let count=0;
    for(const area of Object.values(d.areas as Row)) {
      if(!row(area) || !Array.isArray(area.candidates) || !row(area.page)) return;
      if(match.tech_key!==undefined) {
        area.candidates=area.candidates.filter(x=>row(x) && x.key===match.tech_key);
        area.page.returned_count=(area.candidates as unknown[]).length;
        area.current_matches=row(area.current) && area.current.key===match.tech_key;
        if(area.current_matches) count++;
      }
      count+=(area.candidates as unknown[]).length;
    }
    return count;
  }
  const field=legacyField[method];
  const rows=d[field];
  if(!Array.isArray(rows)) return;
  const fits=(item:unknown)=>row(item) && Object.entries(match).every(([k,v])=>item[k==="target_country_id"?"country_id":k]===v);
  const selected=rows.filter(fits);
  d[field]=selected;
  if(method==="get_species") {
    if(fits(d.founder_species)) return selected.length+1;
    d.founder_species=null;
  }
  return selected.length;
}

// The DLL pages source positions. In particular a deposit or an unreadable
// job can consume a position without returning a visible row. A smaller
// page must be sampled from the same native offset, never a sliced prefix.
async function readColonySection(client:Pick<PipeClient,"request">,args:RequestArguments):Promise<Response> {
  const q={...args.parameters};
  const cap=q.section==="features"?8:q.section==="queue"?12:32;
  const requested=Number(q.limit??16);
  if(!Number.isSafeInteger(requested)||requested<1||requested>32)
    return client.request("get_planets",args);
  let width=Math.min(requested,cap);
  let scope:Response|undefined;
  for(let attempt=0;;attempt++){
    const reply=await client.request("get_planets",{...args,parameters:{...q,limit:width}});
    if(reply.status!=="ok")return reply;
    const d=reply.data;
    scope??=reply;
    if((args.sessionId!==undefined&&reply.session_id!==args.sessionId)||
       (args.playerId!==undefined&&reply.player_id!==args.playerId)||
       reply.session_id!==scope.session_id||reply.player_id!==scope.player_id||reply.country_id!==scope.country_id||
       d.session_generation!==scope.data.session_generation||d.build_id!==scope.data.build_id||
       (d.country_id!=null&&d.country_id!==reply.country_id))
      return {...reply,status:"session_changed",data:{reason:"l2_scope_changed",readback_complete:false}};
    if(d.available===false||!Array.isArray(d.rows))return reply;
    if(d.colony_id!==scope.data.colony_id||d.planet_id!==scope.data.planet_id||d.section!==scope.data.section||
       (q.colony_id!=null&&q.colony_id!==d.colony_id)||(q.planet_id!=null&&q.planet_id!==d.planet_id)||
       (q.section!=null&&d.section!==q.section))
      return {...reply,status:"unavailable_action",data:{reason:"colony_page_target_changed",readback_complete:false}};
    // Leave room for the projected assignment, stratum and modifier cursors.
    const bytes=Buffer.byteLength(JSON.stringify(reply))+256*d.rows.length;
    if(bytes>READ_BUDGET-1536&&d.rows.length>1&&width>1&&attempt<3){
      width=attempt===2?1:Math.max(1,Math.min(width-1,Math.floor(width*(READ_BUDGET-3072)/bytes)));
      continue;
    }
    if(attempt||requested>cap)d.effective_limit=d.limit??width;
    if(attempt){
      d.page_reread=true;
      d.scan_revision_changed=scope.revision!==reply.revision;
    }
    return reply;
  }
}

// Older DLL queries page native arrays or sparse reference tables. Advance
// only by the cursor from the DLL, never by the number of visible matches.
// No write, event stream, or native filtered query goes through this loop.
export async function readL2(client:Pick<PipeClient,"request">,method:string,args:RequestArguments):Promise<Response> {
  if(!args.changesState&&method==="get_planets"&&args.parameters?.management===true&&args.parameters.section!=="terraforming")
    return readColonySection(client,args);
  if(args.changesState || (method==="get_research"&&args.parameters?.research_view!==undefined) || (method==="get_leaders"&&args.parameters?.leader_id!==undefined) || ((method==="get_colonies"||method==="get_planets")&&
      (args.parameters?.planet_id!==undefined||args.parameters?.colony_id!==undefined)) || (method==="get_species"&&(args.parameters?.rights===true||args.parameters?.modification===true||args.parameters?.species_view!==undefined)) ||
    (method==="get_diplomacy"&&(args.parameters?.resolutions===true||args.parameters?.first_contacts===true||
      args.parameters?.spy_networks===true||args.parameters?.diplomatic_view!==undefined)) ||
    (method==="get_government"&&(args.parameters?.edicts===true||args.parameters?.relics===true||args.parameters?.discoveries!=null||
      args.parameters?.archive!=null||args.parameters?.civic_targets===true||args.parameters?.empire_choices!=null||args.parameters?.agendas===true||args.parameters?.civics===true)) ||
    (method==="get_galaxy"&&["sectors","overview","map","center_system_id","jumps","system_id","lane_offset","window_id"].some(k=>args.parameters?.[k]!==undefined)) ||
    (method==="get_situations"&&(args.parameters?.astral_rifts===true||args.parameters?.archaeological_sites===true||args.parameters?.event_chains===true||
      args.parameters?.situation_id!==undefined)) ||
    (method==="get_planets"&&args.parameters?.management===true) || (method==="get_economy"&&(args.parameters?.market===true||args.parameters?.breakdown===true)) || !Object.hasOwn(filters,method)) return client.request(method,args);
  const native={...args.parameters};
  const match:Row={};
  for(const k of Object.keys(filters[method])) if(native[k]!==undefined) {
    match[k]=native[k];
    delete native[k];
  }
  const filtered=Object.keys(match).length>0;
  const exact=Object.keys(match).some(k=>k!=="area");
  const start=Number(native.offset??0);
  let at=start;
  let scope:Response|undefined;
  let shrinks=0,incomplete=false;
  const fail=(r:Response,reason:string,status="unavailable_action"):Response=>
    ({...r,status,data:{reason,readback_complete:false}});
  for(let n=1;;n++) {
    const result=await client.request(method,{...args,parameters:n===1?{...native}:{...native,offset:at}});
    if(result.status!=="ok") return result;
    const d=result.data;
    scope??=result;
    if(result.session_id!==scope.session_id || result.player_id!==scope.player_id ||
       result.country_id!==scope.country_id || d.session_generation!==scope.data.session_generation ||
       (args.sessionId!==undefined && args.sessionId!==result.session_id) ||
       (args.playerId!==undefined && args.playerId!==result.player_id)) return fail(result,"l2_scope_changed","session_changed");
    const count=filtered?select(method,d,match):undefined;
    if(filtered && count===undefined) return fail(result,"l2_detail_unavailable");
    const page=row(d.page)?d.page:d;
    const next=method==="get_research"?researchNext(d):page.next_offset;
    incomplete ||= d.readback_complete===false || d.colonies_readable===false ||
      (Array.isArray(d.target_diagnostics) && d.target_diagnostics.length>0) ||
      (row(d.areas) && Object.values(d.areas).some(a=>row(a) && a.candidate_readback_complete===false));
    if(filtered) {
      if(next!==null && (typeof next!=="number" || !Number.isSafeInteger(next) || next<=at || next>0x100000))
        return fail(result,"l2_cursor_invalid");
      if(exact && count===0 && typeof next==="number" && n<8) {at=next;continue;}
      const unique=match.key===undefined && exact;
      d.exact_filter=match;
      d.match_count=count;
      d.count_scope="source";
      d.scan_start_offset=start;
      d.source_next_offset=next;
      d.scan_revision_changed=scope.revision!==result.revision;
      if(incomplete || (!count && d.scan_revision_changed)) d.readback_complete=false;
      if(unique && count) d.next_offset=null;
      else d.next_offset=next;
      d.offset=at;
    }
    // Re-read a smaller native page when sparse source positions are not
    // available. This avoids dropping or repeating rows after byte trimming.
    const sourceRows=d[legacyField[method]];
    const choices=method==="get_traditions"?d.definition_keys:method==="get_leaders"?d.non_roster_candidates:null;
    const width=Math.max(Array.isArray(sourceRows)?sourceRows.length:Number(native.limit??32),
      Array.isArray(choices)?choices.length:0);
    const bytes=Buffer.byteLength(JSON.stringify(result));
    if(!exact && bytes>READ_BUDGET-1024 && width>1 && shrinks<3 && n<8) {
      ++shrinks;
      native.limit=shrinks===3?1:Math.max(1,Math.floor(width*(READ_BUDGET-2048)/bytes));
      continue;
    }
    if(shrinks) d.effective_limit=native.limit;
    return result;
  }
}
