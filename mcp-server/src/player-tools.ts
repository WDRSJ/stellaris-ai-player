import { randomUUID } from "node:crypto";
import { isDeepStrictEqual } from "node:util";
import type { McpServer } from "@modelcontextprotocol/sdk/server/mcp.js";
import type { CallToolResult } from "@modelcontextprotocol/sdk/types.js";
import { z } from "zod";
import { groupedRoute, groups, type Spec } from "./model-layer.js";
import { domainActions } from "./p0.js";
import { additionalActions, actionDefinition, actions as playerActions, galacticActions, automationByRole } from "./player-actions.js";
import { visibleWarFields } from "./war-facts.js";
import { READ_BUDGET, cleanText } from "./response-page.js";
import { objectId, revision, type Response } from "./protocol.js";
import { contentQuerySchema, enrich as enrichVisible } from "./content-index.js";
import { additionalStages, stageChanges } from "./design-input.js";
import { bilateralTrade, federationDraft, proxyAttackers, subjectAgreement } from "./diplomacy-input.js";
import { PlayerViews, readScope } from "./player-view.js";
import { BatchOrders } from "./batch-orders.js";
import { Observations } from "./observation.js";
import { decisionRecords, layout } from "./decision-text.js";
import { PlayerOrders, resolveHints } from "./player-orders.js";
import { ShipSeries } from "./ship-series.js";
import { FleetMoves } from "./fleet-moves.js";
import { combatArgs, playerMenu } from "./player-menu.js";
import { legacyField } from "./l2.js";
import { inspectBytes as bytes, inspectFragments, inspectSummary } from "./player-inspect-page.js";

import { type Row, type PlayerReadContext, type Entry, type Handler, record, word, pick, scope,
  compact, unprefix, result, problem, matchesObserver, readScopeMatches, resolveCall, scopedRead } from "./player-dispatch.js";
export type { PlayerReadContext } from "./player-dispatch.js";
type Sink={registerTool(name:string,spec:Spec,handler:Handler):unknown};
const path=z.string().max(192).regex(/^[a-zA-Z_0-9]+(?:\.[a-zA-Z_0-9]+){0,7}$/);
const value=z.union([z.string().max(4096),z.boolean(),z.number().finite(),z.null()]);
const readParam=z.union([value,z.array(z.string().min(1).max(256)).max(128),z.array(objectId).max(256),
  bilateralTrade,subjectAgreement,federationDraft,proxyAttackers,stageChanges.sections.unwrap(),stageChanges.slots.unwrap(),
  stageChanges.core_components.unwrap(),additionalStages]);
const request=z.object({
  method:word.describe("Atomic or compact read, with or without ai_player_. Example: fleet with op=list, or get_fleets."),
  op:word.optional().describe("Required on grouped tools such as society or fleet. May instead go inside params."),
  params:z.record(word,readParam).optional().describe("Exact read filters, paging and bounded trade, subject, species or civic drafts. Each read validates its own fields under the outer binding."),
  list:path.optional().describe("A path under data, such as areas.physics.candidates or construction_queue. Omit for primary rows, use data for root."),
  fields:z.array(path).min(1).max(32).optional(),
  menu:z.union([z.boolean(),z.literal("compact")]).optional().describe("True adds action routes. compact omits broad route lists and bulky detail, retaining visible IDs, status, prices and menus. No execution."),
  content:contentQuerySchema.optional().describe("Resolve visible definitions on this same native page with the menu. Filter by kind, keys or search. Use offset for more."),
  where:z.record(path,value).optional().describe("Exact matches on this native page. Missing is distinct from null and 0."),
  name:z.string().trim().min(1).max(256).optional().describe("Resolve an exact displayed name across the bound roster or map, offset 0. Only unique_target identifies a unique result."),
  resume_name:z.string().uuid().optional().describe("Continue the same query with this token after a partial name scan. A collection change requires a fresh lookup."),
  track:z.boolean().optional().describe("Keep this projected page for change comparison. No write, no event acknowledgment."),
  since_view:z.string().uuid().optional().describe("Use view_token from this identical method, page and projection. Reports indexed row changes or resets with a full page."),
  sort:path.optional().describe("Ascending within the returned source page. Null and unavailable last."),
  descending:z.boolean().optional(),expected_revision:revision.optional(),expected_count:revision.optional()
}).strict();
const extra={
  discover:z.object({method:word.optional(),op:word.optional(),action:word.optional(),offset:z.number().int().min(0).optional(),limit:z.number().int().min(1).max(20).optional()}).strict().optional()
    .describe("Use {} for paged read and action routes. Use method and op for a group, or set_domain_control and action for one business command."),
  inspect:z.array(request).min(1).max(8).optional()
    .describe("Up to eight bound read-only queries with their own sample and native cursor. Use next_inspect for a split result."),
  inspect_token:z.string().uuid().optional().describe("Resume a split inspect result. Copy data.next_inspect directly as the tool arguments.")
};
const primary:Record<string,string>={...legacyField,get_pending_events:"pending_events",get_event_details:"options",get_ship_designs:"designs",
  get_fleets:"fleets",get_star_systems:"systems",get_planet_build_options:"options",get_armies:"armies",get_wars:"wars",
  get_ship_design_options:"options",get_army_recruit_options:"options",get_invasion_options:"options",get_war_options:"checks",
  get_colony_ship_build_options:"options",get_military_ship_build_options:"options",get_colonization_options:"options",
  get_diplomatic_actions:"actions",get_diplomatic_offers:"offers",get_special_expansion_options:"candidates"};
// Only the original authorized read handler can provide rows. This table names
// related views, never an entitlement or a guessed native eligibility result.
const related:Record<string,string[]>={
  queue_construction:["get_planet_build_options","get_construction_control_state","get_planets"],
  set_research:["get_research","get_research_control_state"],order_fleet_move:["get_fleets","get_star_systems"],
  order_survey:["get_fleets","get_star_systems","get_leaders","get_situations"],
  order_build_outpost:["get_star_systems","get_fleets","get_special_expansion_options"],order_build_special_expansion:["get_special_expansion_options","get_fleets","get_star_systems"],
  order_colonization:["get_colonization_options","get_fleets","get_colonies"],
  resolve_event:["get_pending_events","get_event_details","get_diplomacy"],recruit_army:["get_army_recruit_options","get_armies"],
  embark_army:["get_armies","get_fleets"],order_army_action:["get_armies","get_invasion_options"],
  order_military_action:["get_military_action","get_fleets","get_military_ship_build_options"],claim:["get_claim","get_star_systems"],
  propose_diplomatic_action:["get_diplomatic_actions","get_diplomacy"],respond_diplomatic_offer:["get_diplomatic_offers","get_diplomacy"],
  declare_war:["get_war_options","get_wars"],offer_peace:["get_war_options","get_wars"],
  build_military_ship:["get_military_ship_build_options","get_fleets"],build_colony_ship:["get_colony_ship_build_options","get_fleets"],
  create_ship_design:["get_ship_designs","get_ship_design_options","validate_ship_design"],
  update_ship_design:["get_ship_designs","get_ship_design_options","validate_ship_design","get_military_ship_build_options"],
  set_domain_control:["get_galaxy","get_fleets","get_species","get_military_ship_build_options","get_planets","get_economy","get_government","get_traditions","get_leaders","get_planet_build_options","get_situations","get_diplomacy","get_armies","get_colonies","get_star_systems","get_research"]
};
// Each queue has its own source of identities. A queue item ID is never an
// entitlement. The native command rechecks the queue, payer and full order.
const queueSources=[
  {method:"get_planets",params:{management:true,section:"queue"},needs:["colony_id"]},
  {method:"get_army_recruit_options",fields:"recruitment_queue.items",needs:["planet_id"]},
  {method:"get_military_ship_build_options",params:{starbase_management:true,category:"build_queue"},needs:["starbase_id"]},
  {method:"get_military_ship_build_options",params:{starbase_management:true,category:"shipyard_queue"},needs:["starbase_id"]},
  {method:"get_fleets",params:{composition:true,queued_items:true},needs:["fleet_id"]}
];
const queueReads=[...new Set(["get_planet_build_options",...queueSources.map(v=>v.method)])];
const readsByAction:Record<string,string[]>={
  ...Object.fromEntries(Object.entries(additionalActions).map(([key,act])=>[key,[act.refresh({}).method]])),
  auto_research:["get_research"],
  set_system_restriction:["get_star_systems"],
  auto_ship_design:["get_ship_designs"],
  retrofit_fleet_template:["get_fleets","get_ship_designs"],
  ...Object.fromEntries(Object.keys(galacticActions).map(action=>[action,["get_diplomacy"]])),
  starbase_upgrade_platforms:["get_military_ship_build_options"],
  starbase_construction:["get_military_ship_build_options"],starbase_dismantle:["get_military_ship_build_options"],
  set_species_right:["get_species"],set_default_species_right:["get_species"],reset_species_rights:["get_species"],set_default_species:["get_species"],begin_uplifting:["get_species"],
  set_colony_designation:["get_planets"],clear_colony_designation:["get_planets"],
  ascend_colony:["get_planets"],resettle_pop:["get_planets"],
  set_job_limit:["get_planets"],set_automated_job_limit:["get_planets"],set_favorite_job:["get_planets"],
  toggle_building:["get_planets"],destroy_building:["get_planets"],downgrade_building:["get_planets"],
  destroy_district:["get_planets"],enact_decision:["get_planets"],edict_add:["get_government"],edict_remove:["get_government"],
  market_trade:["get_economy"],monthly_trade_add:["get_economy"],monthly_trade_update:["get_economy"],monthly_trade_remove:["get_economy"],
  tradition:["get_traditions","get_economy"],ascension_perk:["get_traditions"],policy:["get_government"],hire_leader:["get_leaders"],choose_leader_trait:["get_leaders"],
  start_spy_operation:["get_diplomacy"],cancel_spy_operation:["get_diplomacy"],set_spy_operation_auto_accept:["get_diplomacy"],
  dismiss_leader:["get_leaders"],assign_fleet_leader:["get_leaders","get_fleets"],
  unassign_fleet_leader:["get_leaders","get_fleets"],assign_envoy:["get_leaders","get_diplomacy"],recall_envoy:["get_leaders"],change_envoy_task:["get_leaders"],set_autopick_leader_traits:["get_leaders"],situation:["get_situations"],
  cast_vote:["get_diplomacy"],assign_council:["get_government","get_leaders"],assign_governor:["get_colonies","get_leaders"],
  unassign_governor:["get_colonies","get_leaders"],unassign_council:["get_government","get_leaders"],unassign_general:["get_armies","get_leaders"],
  assign_general:["get_armies","get_leaders"],cancel_queue:[...queueReads,"get_construction_control_state"],
  raise_queue:queueReads,lower_queue:queueReads
};
const specialFields={
  build:{required:["session_id","player_id","fleet_id","target_system_id","type"],exactly_one:["planet_id","toward_system_id"],
    omit:["action","native_order_id","ship_id"],optional:{commit:true},at_most_one_true:["append_queue","replace_current"],
    source:"Copy frontier op=special candidates[].arguments fields directly to the request. Do not nest under arguments. Keep type and all site IDs unchanged."},
  cancel:{required:["session_id","player_id","fleet_id","native_order_id"],fixed:{action:"cancel",commit:true},
    omit:["target_system_id","type","toward_system_id","planet_id","ship_id","append_queue","replace_current"]},
  upgrade:{required:["session_id","player_id",...playerActions.upgrade.required],fixed:{action:"upgrade",commit:true},
    omit:["fleet_id","target_system_id","toward_system_id","planet_id","native_order_id","append_queue","replace_current"]}
};
function route(method:string,full:boolean){
  const grouped=full?undefined:groupedRoute(method);
  if(grouped)return {tool:"ai_player_"+grouped.group.name,op:grouped.op};
  return {tool:"ai_player_"+method};
}
function reads(method:string,args:Row){
  const native=actionDefinition(method,args);
  if(native)return [native.refresh(args).method];
  const action=String(args.action);
  return method==="set_domain_control"&&Object.hasOwn(readsByAction,action)?readsByAction[action]:
    Object.hasOwn(related,method)?related[method]:[];
}
function fieldInfo(t:z.ZodTypeAny):Row{
  let x=t;
  while(x instanceof z.ZodOptional||x instanceof z.ZodDefault||x instanceof z.ZodEffects||x instanceof z.ZodNullable)
    x=x instanceof z.ZodEffects?x.innerType():x._def.innerType;
  const type=x instanceof z.ZodNumber?{type:x.isInt?"integer":"number",min:x.minValue??undefined,max:x.maxValue??undefined}
    :x instanceof z.ZodEnum?{type:"string",choices:x.options}:x instanceof z.ZodLiteral?{value:x.value}
    :x instanceof z.ZodString?{type:"string",max_length:x.maxLength??undefined}:x instanceof z.ZodBoolean?{type:"boolean"}
    :x instanceof z.ZodUnion?{any_of:x.options.map(fieldInfo)}
    :x instanceof z.ZodArray?{type:"array",items:fieldInfo(x.element)}
    :x instanceof z.ZodObject?{type:"object",fields:Object.fromEntries(Object.entries(x.shape as z.ZodRawShape).map(([k,v])=>[k,fieldInfo(v)]))}:{};
  return {required:!t.isOptional(),...type,hint:t.description??x.description};
}
function get(v:unknown,path:string):unknown{
  for(const k of path.split(".")){
    if((!record(v)&&!Array.isArray(v))||!Object.hasOwn(v,k))return undefined;
    v=(v as Row)[k];
  }
  return v;
}
const sameName=(s:unknown,t:string)=>typeof s==="string"&&s.normalize("NFC").trim()===t.normalize("NFC");
function compare(a:unknown,b:unknown,desc:boolean){
  if(a==null||b==null)return Number(a==null)-Number(b==null);
  return (desc?-1:1)*(typeof a==="number"&&typeof b==="number"?a-b:String(a).localeCompare(String(b)));
}
type Query=z.infer<typeof request>;
type ReadScope=ReturnType<typeof readScope>;
type InspectFragmentPage={page:Row;parts:ReturnType<typeof inspectFragments>;offset:number;commit?:()=>void};
type PendingInspect={who:Row;queries:Query[];index:number;scope:ReadScope;detail?:InspectFragmentPage;ready?:{page:Row;commit?:()=>void};expires:number};
const inspectLimit=READ_BUDGET-1024;
const detailLimit=7000;
function pageRows(q:Query,v:Row){
  const d=v.data as Row;
  const subpage=q.method==="get_ship_designs"&&q.params?.layout_view!=null||q.method==="get_research"&&q.params?.research_view!==undefined||q.method==="get_fleets"&&(q.params?.composition===true||q.params?.retrofit_options===true)||
    q.method==="get_species"&&q.params?.rights===true||q.method==="get_military_ship_build_options"&&q.params?.starbase_management===true||q.method==="get_economy"&&(q.params?.market===true||q.params?.breakdown===true)||q.method==="get_planets"&&q.params?.management===true||
    q.method==="get_government"&&q.params?.edicts===true||q.method==="get_diplomacy"&&q.params?.resolutions===true;
  const list=q.list??(q.method==="get_research"&&q.menu&&q.params?.area&&!q.params.research_view?
    `areas.${String(q.params.area)}.candidates`:q.method==="get_economy"&&q.params?.market===true&&q.params?.market_view!=="history"&&
    (q.params.market_view==="monthly"||q.params.trade_id!=null)?"monthly_trades":q.method==="get_status"&&q.params?.attention===true?"attention":q.method==="get_control_state"&&q.params?.operation_id!=null&&Array.isArray(d.operations)?"operations":subpage&&Array.isArray(d.rows)?"rows":subpage&&Array.isArray(d.edicts)?"edicts":
    q.method==="get_planet_build_options"&&d.site_page===true?"construction_sites":
    q.method==="get_planet_build_options"&&(d.slot_page===true||d.requires_slot_filter===true)?"zone_slots":
    q.method==="get_galaxy"&&q.params?.overview===true?"known_empires":
    q.method==="get_galaxy"&&q.params?.sectors===true?(q.params.sector_id!=null||q.params.unassigned===true?"sector":"sectors"):
    q.method==="get_fleets"&&q.params?.megastructure_offset!=null&&q.menu?"owned_megastructures.items":
    q.method==="get_situations"&&(q.params?.projects===true||q.params?.project_id!=null)?"items":
    q.method==="get_fleets"&&q.params?.ship_ids!=null?"rows":
    q.method==="get_fleets"&&q.params?.role==="templates"?(q.params.template_id==null?"templates":"designs"):
    q.method==="get_government"&&q.params?.archive==="vivarium"?(Array.isArray(d.vivarium_critters)?"vivarium_critters":"data"):
    q.method==="get_government"&&q.params?.archive?(Array.isArray(d.exhibits)?"exhibits":"data"):q.method==="get_government"&&q.params?.civic_targets?"data":
    q.method==="get_government"&&q.params?.discoveries?"rows":q.method==="get_government"&&q.params?.empire_choices?"options":
    q.method==="get_government"&&q.params?.relics===true?"held_relics":q.method==="get_diplomacy"&&q.params?.diplomatic_view==="trade_terms"?"data":
    q.method==="get_diplomacy"&&(q.params?.spy_networks===true||q.params?.diplomatic_view!==undefined)?"rows":
    q.method==="get_diplomacy"&&q.params?.first_contacts===true?"first_contacts":
    q.method==="get_government"&&q.params?.agendas===true?"options":
    q.method==="get_government"&&q.params?.civics===true?(q.params.authorities===true?"authority_options":
      q.params.add_civics!==undefined||q.params.remove_civics!==undefined||q.params.authority_key!==undefined?"data":"civic_options"):
    q.method==="get_diplomatic_actions"&&(q.params?.favors!==undefined||q.params?.stacks!==undefined||q.params?.attackers!==undefined||q.params?.deal_id!==undefined||q.params?.trade!==undefined||q.params?.law_key!==undefined||q.params?.federation!==undefined||q.params?.agreement!==undefined)?"data":
    q.method==="get_diplomatic_actions"&&Array.isArray(d.rows)?"rows":
    q.method==="get_leaders"&&q.params?.assignments===true?"assignment_options":
    q.method==="get_leaders"&&q.params?.leader_id!=null&&Array.isArray(d.trait_options)?"trait_options":
    q.method==="get_species"&&q.params?.species_view!==undefined?"rows":
    q.method==="get_species"&&q.params?.template_action!==undefined?"data":
    q.method==="get_species"&&q.params?.modification===true?(q.params.species_id==null?"species":"trait_catalog"):
    q.method==="get_military_action"&&d.upgrade_sites===true?"rows":
    q.method==="get_armies"&&q.params?.army_settings===true?"settings":
    q.method==="get_armies"&&q.params?.garrison_actions===true?"options":
    q.method==="get_planets"&&q.params?.section==="terraforming"?"options":
    q.method==="get_situations"&&q.params?.event_chains===true?"event_chains":
    q.method==="get_situations"&&q.params?.astral_rifts===true?"astral_rifts":
    q.method==="get_situations"&&q.params?.archaeological_sites===true?"archaeological_sites":
    q.method==="get_special_expansion_options"&&(q.params?.menu_only===true||q.params?.megastructure_id!=null||
      q.params?.station_type&&Array.isArray(d.options)&&d.options.length>0)?"options":
    d.list_key?"items":Array.isArray(d.choices)?"choices":primary[q.method]??"data");
  const source=list==="data"?d:get(d,list);
  const candidates:Row[]=source===undefined?[]:(Array.isArray(source)?source:[source]).map(x=>record(x)?x:{value:x});
  const selected=candidates.filter(x=>Object.entries(q.where??{}).every(([k,t])=>get(x,k)===t)&&
    (!q.name||["name","display_name","localized_name"].some(k=>sameName(x[k],q.name!))));
  return {source,candidates,selected,list};
}
// Filtering the display must not change which native rows drive the menu.
// Keep zero and false, in particular for country 0 and disabled actions.
const designFailureFields=["failure_stage","failed_stage_index","failed_section_index","failed_section_key","failed_slot_index",
  "failed_slot_key","failed_component_key","missing_slot_count","failed_stage_power_balance","power_shortfall","power_balance"];
const negotiationFacts=new Set(("terms_page terms_fields terms_offset next_terms_page terms_scope terms_complete terms_reason "+
  "counter_offer_scope counter_offer_reason trade_perspective peace_status_perspective effects_perspective native_effects native_explanation "+
  "agreement_terms prior_agreement_terms discrete_term_options resource_term_options outgoing_terms incoming_terms "+
  "duration_years date_hours_raw trade agreement federation trade_side peace_terms relation attitude").split(" "));
const designFacts=new Set([...designFailureFields,...("draft_source draft_stages draft_stages_source expected_version revision_mode "+
  "section_slot size_kind type_kind category stage_sources stage_source_count stage_sources_complete stage_sources_truncated "+
  "draft_source_state referenced_source_query owned_design_ids buildability_scope availability_state availability_scope "+
  "hull_keys slots power base_stats stat_scope stage_upkeep stage_cost changed_stage_indices source_name_kind shipyard_state").split(" ")]);
const fleetFacts=new Set(("ship_role role estimated_days build_time_days resource_deficit_raw deficit_raw stockpile_raw "+
  "ship_roster_query queued_items_query installed_basis queued_basis factory_ship_ids delivery_samples delivery_preview "+
  "quota_before_join quota_after_join quota_change_sequence desired_before desired_after desired_now desired_if_applied "+
  "expected_desired amount reinforcements_queued reinforcement template_recovery_candidates "+
  "reinforcement_factory_pairs reinforcement_target_state queued_reinforcements_remaining reinforcement_deliveries_witnessed "+
  "reinforcements_joined reinforcements_ever_joined reinforcements_in_other_fleets completion_basis native_explanation").split(" "));
const compactDetails:Record<string,Set<string>>={
  get_diplomatic_offers:negotiationFacts,get_diplomatic_actions:negotiationFacts,get_diplomacy:negotiationFacts,get_war_options:negotiationFacts,
  get_ship_design_options:designFacts,get_ship_designs:designFacts,validate_ship_design:designFacts,
  get_fleets:fleetFacts,get_military_ship_build_options:fleetFacts,get_military_action:fleetFacts,get_control_state:fleetFacts
};
function compactOption(method:string,row:Row){
  return Object.fromEntries(Object.entries(row).filter(([key,v])=>
    compactDetails[method]?.has(key)||visibleWarFields.has(key)||key==="planet_killer_weapon"||key==="bombardment_stance"||
    (key==="selection_kind"||key==="native_tooltip"||key==="condition_hint")&&"option_index" in row||
    key==="factory_ship_ids"||key==="casus_belli_localized"||
    key==="native_explanation"&&(row.action==="use_planet_killer"||"invitation_eligible" in row||"invited_attacker_ids" in row)||
    /^(?:effective_cost|cost|cost_raw|resource_cost|resource_cost_raw|charge_raw|resource_deficit|missing_resources|requirements|unmet_conditions|rejection_reasons)$/u.test(key)||
    typeof v==="boolean"||(v===null||typeof v!=="object")&&
      (/_(?:id|key|name|index|valid|available|allowed|supported|cost|cost_raw|reason|status|count|progress|complete|locked|visible|verified|confirmed)$/u.test(key)||
       /^(?:key|name|index|type|kind|action|available|allowed|eligible|selectable|active|locked|enabled|selected|reason|status|state|can_submit|affordable|quantity|progress|description|stage|level|position|war_goal|casus_belli|approach|value|count)$/u.test(key))));
}
function project(q:Query,v:Row,full:boolean,entries:Map<string,Entry>){
  const d=v.data as Row;
  const {source,candidates,selected,list}=pageRows(q,v);
  const menuParams=q.method==="get_planets"&&q.params?.management===true&&d.colony_id!=null
    ?{...q.params,colony_id:d.colony_id}:q.params??{};
  const menu=(list:string,row:Row)=>playerMenu(q.method,list,row,menuParams,
    m=>route(m,full),m=>entries.get(m)?.spec.inputSchema.shape,d.is_multiplayer===true,d.stop_requested===true,record(d.p0)?d.p0:undefined);
  // The active process is a sibling of options, even when options is empty.
  const terraform=q.method==="get_planets"&&q.params?.section==="terraforming"&&list==="options";
  const current=terraform&&record(d.current_process)?d.current_process:undefined;
  // A collection can be empty and still expose actions such as creating the first template.
  const settings=q.method==="get_government"&&q.params?.archive?
    pick(d,["exhibits_available","auto_buy","auto_culling","culling_categories","vivarium_count","vivarium_capacity","vivarium_used","vivarium_available"]):
    q.method==="get_fleets"&&q.params?.role==="templates"?pick(d,["template_id","can_create_fleet_template"]):{};
  const collectionMenu=q.menu&&list!=="data"&&(Object.keys(settings).length||q.method==="get_wars"||q.method==="get_diplomatic_offers")?menu("data",settings):[];
  const base={method:q.method,...settings,...(collectionMenu.length?{collection_menu:collectionMenu}:{}),...pick(v,["game_date","country_id","revision","result_scope"]),
    ...pick(d,["market_view","is_galactic_market","market_fee_percent","market_fee_by_side_percent","next_before_posting",
      "history_truncated","monthly_budget_observer","tradable_resources_count","trade_found","trade_id","raw_scale","currency_key","currency_stockpile_raw","max_multiplier","monthly_readable","row_count","monthly_count",
      "session_generation","build_id","event_cursor","stop_requested","quote_only","submission_supported","submission_readiness","submission_method","submission_scope","can_submit","survey_fleet","survey_probe_reason","fleet_revision","readback_complete","response_incomplete","unreadable_targets","unreadable_definitions","complete",
      "offset","next_offset","next_candidate_offset","next_definition_offset","definition_count","tradition_kind","tradition_quote","ascension_slots","eligibility_reason","total_count","has_more",
      "event_instance_id","event_token","previous_dialog_option","completed_dialog_options","dialog_step","selection_available",
      "subject_kind","subject_id","subject_fleet_id","dialog_history_complete","open_on_binding",
      "unresolved_subject_count","unaddressable_options_count","unavailable_instance_count","event_registry_available","review_method","coverage",
      "requires_resolution","terminal_choice_count","native_deadline_game_hour","deadline_game_hour","event_kind","event_resolution_active",
      "scan_revision_changed","source_next_offset","choice_eligibility","reason","detail_lists","more_operations","truncated","terminal_history_omitted"]),
    ...(q.method==="get_fleets"&&q.params?.retrofit_options===true?pick(d,["retrofit_view","available","fleet_id","template_id",
      "design_id","ship_owner_type","all_source_stages","separate_upgrade_order","references_complete","observed_ship_count","paid_queue_count"]):{}),
    ...(q.method==="get_fleets"&&q.params?.ship_ids!=null?pick(d,["ship_locations","page_unverified_count","unverified_means"]):{}),
    ...(q.method==="get_fleets"&&q.params?.composition===true?pick(d,["fleet_id","ship_class","composition","ship_roster","queued_items",
      "template_id","template_readable","template_reason","manual_template","installed_count","desired_count","queued_count",
      "incoming_merge_count","incoming_included_in_installed","installed_basis","queued_basis","ship_roster_query","queued_items_query"]):{}),
    ...(q.method==="get_status"&&q.params?.attention===true?pick(d,["kind","attention_id","attention_found","window_id",
      "window_scope","sources","observed_count","values_as_of_hours","player_ui_equivalence_verified","notification_scope",
      "alert_scope","empty_means","native_alert_banners_available","restart_offset"]):{}),
    ...(q.method==="get_diplomacy"&&q.params?.spy_networks===true?pick(d,["available","scope","network_found",
      "operation_options","network_id","operation_key","spy_target_id","target_country_id","asset_ids","auto_accept",
      "native_asset_limit","transport_asset_limit","stored_asset_count","auto_accept_explicit","spy_target_type","spy_target_found","cursor_scope",
      "total_networks","network_array_stable","unresolved_network_ref_count","unresolved_network_refs",
      "unresolved_network_refs_truncated","omitted"]):{}),
    ...(q.method==="get_army_recruit_options"?pick(d,["planet_id","army_queue_id","residents_only","resident_species_ids","resident_species_count","resident_species_ids_truncated","species_readback_complete",
      "native_probe_supported","quote_only","submission_wired","submission_supported","recruit_supported","recruit_readiness","submission_method"]):{}),
    ...(q.method==="get_planet_build_options"?pick(d,["requires_slot_filter","slot_page","catalog_hint","source_removable","source_reason","previous_district_key","planet_id","colony_id","queue_page",
      "queue_length","queue_preview_complete","queue_next_page","zone_slots_next_page","zone_slot_count",
      "site_page","requires_site_filter","construction_site_count","source_combination_count","sparse_page",
      "source_offset","source_end","source_total_count","source_scanned","source_scan_limit","validation_call_limit",
      "validation_call_upper_bound","diagnostics_scope","unknown_native_count","unknown_visibility_count","unknown_built_count",
      "queue_filter_complete","readback_complete","catalog_scope","unavailable_hidden_count"]):{}),
    ...(q.method==="get_ship_design_options"?pick(d,["category","hull_key","section_key","component_key","stage_index",
      "section_index","slot_filter","design_validation_required","availability_scope","placement","unknown_count","ambiguous_component_keys"]):{}),
    ...(q.method==="get_ship_designs"?pick(d,["layout_view","design_id","design_version","layout_version_checked","current_owned",
      "verified_empty_name_count","verified_empty_name_design_ids","verified_empty_name_ids_truncated",
      "stage_count","stage_index","section_index","section_key","hull_key","reference_readback_complete","reference_scope",
      "referenced_noncurrent_design_ids","referenced_draft_candidates","next_reference_offset","next_reference_page","design_reference_check"]):{}),
    ...(q.method==="get_ship_designs"&&record(d.deletion)?{
      deletion:{...d.deletion,...(q.menu?{menu:menu("deletion",d.deletion)}:{})}}:{}),
    ...(q.method==="get_military_ship_build_options"&&q.params?.starbase_management===true?
      {...pick(d,["starbase_management","submission_supported","slot_compatible_count"]),...(list==="rows"?pick(d,["station"]):{}),
       ...(d.station?{queue_lists:["station.build_queue.orders","station.shipyard_build_queue.orders"]}:{})}:{}),
    ...(q.method==="get_economy"&&q.params?.breakdown===true?pick(d,["resource_key","period","available","totals","category_sums",
      "totals_match_categories","unreadable_categories","unavailable_series"]):{}),
    ...(q.method==="get_special_expansion_options"&&q.params?.megastructure_id==null?pick(d,[
      "menu_only","site_validation_required","fleet_id","ship_id","station_type","site_offset","site_limit","next_site_offset",
      "site_count","returned_site_count","site_probes","builder_count","builders_truncated","pair_count","queue_issue",
      "currently_available","registry_incomplete","write_method","detail_filter_hint"]):{}),
    ...(q.method==="get_special_expansion_options"&&q.params?.megastructure_id!=null?
      {...pick(d,["megastructure_id","type","upgrade","submission_supported","system_id"]),
       ...Object.fromEntries(["dismantle_option","abort_dismantle_option"].flatMap(k=>{
         const o=d[k];
         return record(o)?[[k,{...o,...(q.menu?{menu:menu(k,o)}:{})}]]:[];
       }))}:{}),
    ...(q.method==="get_star_systems"&&q.params?.purpose==="planet_killer_targets"?
      pick(d,["fleet_id","system_id","purpose","planet_killer_weapon","window_id","next_page","values_as_of_hours"]):{}),
    ...(q.method==="get_war_options"?pick(d,["query","war_id","proxy_war","action","target_country_id",
      "attacker_country_id","max_attackers","automatic_attackers","automatic_defenders","participant_scope",
      "projected_attackers","projected_defenders","war_projection_only","readback_complete","currently_available","war_goal","casus_belli",
      "localized_name","casus_belli_localized","localization_key","casus_belli_localization_key","invitation_query_supported"]):{}),
    ...(q.method==="get_diplomatic_actions"?pick(d,["trade_clause","trade_side","own_specimen_auto_buy","trade_clause_views","clause_fields",
      "favor_picker_available","available_favors","favors","favors_spent_on_acceptance","acceptance_favors",
      "stacks","minimum_stacks","maximum_stacks","stack_possible","stack_explanation",
      "terms_paged","terms_fields","terms_page","next_terms_page","terms_inline",
      "paired_draft_byte_limit","min_duration_years","max_duration_years","action_value_denominator","readback_complete"]):{}),
    ...(q.method==="get_government"&&(q.params?.discoveries||q.params?.empire_choices)?
      pick(d,["discoveries","empire_choices","ideology_id","readback_complete","cursor_basis","current_tenets","last_delve_hours"]):{}),
    ...(q.method==="get_situations"?pick(d,["project_found","special_project_count","special_projects_available",
      "unresolved_project_rows","situation_count","situations_available","unresolved_situation_rows",
      "anomaly_count","anomalies_available","unresolved_anomaly_rows"]):{}),
    ...(q.method==="get_situations"&&q.params?.event_chains===true?
      pick(d,["chain_key","chain_found","available","source","readback_complete","incomplete_sources","observed_count","reason"]):{}),
    ...(q.method==="get_diplomacy"&&q.params?.diplomatic_view==="intelligence"?
      pick(d,["target_country_id","intel_raw","target_intel_raw","unlocked_information","stale_information","visible_information","relative_power","readback_complete"]):{}),
    ...(q.method==="get_diplomacy"&&String(q.params?.diplomatic_view).startsWith("federation")?
      pick(d,["leader_country_id","federation_id","member_country_id","vote_permitted_by_agreement","active_laws",
        "federation_type","experience","cohesion","succession","perks","recent_observed_results"]):{}),
    ...(q.method==="get_pending_events"?pick(d,["primary_routing","coverage","routed_since_binding","scope_unverified",
      "choices_unverified","preserved_native","preselection_armed"]):{}),
    ...((q.method==="get_planets"||q.method==="get_colonies")&&d.exact_filter?
      pick(d,["exact_filter","match_count","owned_colony_found","count_scope","colonies_readable"]):{}),
    ...(q.method==="get_research"&&q.params?.research_view?pick(d,["research_view","point_scale","area_reserves_raw","unreadable_entries"]):{}),
    ...(q.method==="get_research"&&record(d.areas)?{
      slots:Object.fromEntries(Object.entries(d.areas).filter(([,slot])=>record(slot)).map(([area,slot])=>[area,{
        ...pick(slot as Row,["current","stored_raw","point_scale","queued_items","slot_state","auto_research_enabled","candidate_readback_complete","page"]),
        ...(q.menu?{menu:menu(`areas.${area}`,slot as Row)}:{})}])),
      cancellations:Object.fromEntries(Object.entries(d.areas)
      .filter(([,v])=>record(v)&&record(v.cancellation)).map(([area,v])=>{
        const cancel=(v as Row).cancellation as Row;
        return [area,{...cancel,...(q.menu?{menu:menu(`areas.${area}.cancellation`,cancel)}:{})}];
      }))}:{}),
    ...(q.method==="get_leaders"?{
      ...pick(d,["autopick_leader_traits","autopick_submission_supported","leader_id","leader_found","next_candidate_page",
        "trait_options_readable","available_trait_selections","trait_option_count","assignment_option_count","pagination_scope"]),
      ...((list==="trait_options"||list==="assignment_options")&&Array.isArray(d.hired_leaders)?{hired_leaders:d.hired_leaders.filter(record).map(x=>
        ({...x,...(q.menu?{menu:menu("hired_leaders",x)}:{})}))}:{}),
      ...(q.menu&&typeof d.autopick_leader_traits==="boolean"?{autopick_menu:menu("autopick",d)}:{})}:{}),
    ...(q.method==="get_galaxy"&&d.window_id!=null?
      pick(d,["overview","map","window_id","window_scope","values_as_of_hours","center_system_id","jumps","distance_unit",
        "visibility_scope","system_count","visible_hyperlanes","owned_systems","unclaimed_frontier_systems","capital_system_id",
        "capital_system","intel","surveyed_systems","unsurveyed_systems","survey_unknown_systems","known_empire_scope","unresearched_anomalies"]):{}),
    ...(q.method==="get_star_systems"&&(q.params?.purpose!=null||q.params?.route_fleet_id!=null)?
      pick(d,["purpose","window_id","window_scope","values_as_of_hours","distance_unit","distance_readable","from_system_id",
        "collect_system_check","system_id","science_fleet_id","total_count",
        "route_fleet_id","fleet_role","to_system_id","jumps","estimated_days","estimated_days_raw","time_scale","timing_available",
        "basis","queue_included","reachable","known_system_count","source_systems_scanned","source_planets_scanned","source_deposits_scanned",
        "unreadable_sources","rejected_on_page","unverified_on_page","resource_match","species_id","unconnected_systems_included"]):{}),
    ...(q.method==="get_wars"?pick(d,["at_war","wars_available","war_id","active_war_found"]):{}),
     ...(q.method==="get_species"&&q.params?.species_view!==undefined?pick(d,
       ["available","species_view","population_scope","species_found","unreadable","readback_complete","default_template_adapter"]):{}),
     ...(q.method==="get_species"&&q.params?.rights===true?{
       ...pick(d,["available","selected","default_rights","subject_scope","native_adapter","unreadable","species_id","right_group","right_key",
         "unreadable_targets","inherits_parent_rights","governed_by_base_species","effective_record_stored","readback_complete"]),
       ...(record(d.reset_check)?{reset_check:{...d.reset_check,...(q.menu?{menu:menu("reset_check",d.reset_check)}:{})}}:{})}:{}),
     ...(q.method==="get_species"&&q.params?.modification===true?{
       ...pick(d,["available","trait_points","trait_picks","current_traits","current_traits_complete","catalog_scope",
         "editor_only","available_only","trait_found","catalog_definition_count","population_readback_complete",
         "colony_count_observed","resident_colonies_complete"]),
       ...(record(d.species)?{species:d.species}:{}),
       ...(record(d.delete_check)?{delete_check:{...d.delete_check,...(q.menu?{menu:menu("delete_check",d.delete_check)}:{})}}:{})}:{}),
     ...(q.method==="get_government"&&q.params?.civics===true?pick(d,["available","points_total","points_used","points_free","can_reform","reform_reason","reform_cost_unity_raw"]):{}),
    ...(q.method==="get_planets"&&q.params?.management===true?pick(d,["planet_id","colony_id","section","available",
      "blockers_count","natural_features_count","planet_deposit_count","raw_scale","unreadable_deposits","queue_filter_complete","workforce_summary",
      "unreadable_targets","readback_complete","native_adapter","native_adapter_scope","all_native_adapters_on_page",
      "any_submission_supported_on_page","any_can_submit_on_page","carrier_type","carrier_id","queue_id","queue_length",
      "disabled","parallel_slots","occupied_slot_count","population","enslaved_population","period",
      "monthly_population","species_history_readable","count_scope"]):{}),
    ...(terraform?{...pick(d,["process_readable","active","planet_class","planet_class_name","options_available","submission_supported",
        "cancellation_supported","candidate_scope","unreadable_links","readback_complete"]),
      ...(current?{current_process:{...current,...(q.menu?{menu:menu("current_process",current)}:{})}}:{})}:{}),
    ...(q.method==="get_traditions"?pick(d,["summary","next_definition_page","definition_count","ascension_slots"]):{}),
    ...(q.method==="get_government"&&q.params?.edicts===true?pick(d,["available","active_count","summary","active_only","available_only","cost_scope"]):{}),
    ...(q.method==="get_government"&&q.params?.agendas===true?{
      ...pick(d,["available","current_agenda"]),
      ...(q.menu&&record(d.current_agenda)?{current_agenda:{...d.current_agenda,menu:menu("current_agenda",d.current_agenda)}}:{})}:{}),
    ...(q.method==="get_diplomacy"?pick(d,["available","section","self","proposal_found","agreement_count","page_complete","count_scope","reference_gaps","omitted","is_member","member_count","history_scope","proposed_count","passed_count","failed_count",
      "resolution_view","is_member","current_resolution_id","current_resolution_key","current_vote","vote_reason","supporter_count","opponent_count","subject_votes_excluded","subject_count","linked_subject_count","subject_rights_verified","agenda"]):{}),
    ...(q.method==="get_event_details"?pick(d,["script_key","event_key","title","description","dialog_response","dialog_count","native_path",
       "kind","network_id","spy_operation_id","spy_stage","native_archived","archive_operation_id","archived_option_index",
       "spy_archive_confirmed","spy_selection_can_continue","submission_supported"]):{}),
    next_page:record(d.next_page)?Object.fromEntries(Object.entries(d.next_page).filter(([key])=>!scope.includes(key))):d.next_page,
    policy_next_page:record(d.policies)?d.policies.next_page:undefined,
    revision_changed:q.expected_revision===undefined?undefined:q.expected_revision!==v.revision,
    count_changed:q.expected_count===undefined?undefined:d.total_count==null?null:q.expected_count!==d.total_count,
    list,...(q.menu==="compact"?{}:{actions:Object.keys(related).filter(k=>related[k].includes(q.method)).map(k=>route(k,full))})};
  if(source===undefined)return {...base,status:"field_unavailable",available_fields:Object.keys(d)};
  if(q.sort)selected.sort((a,b)=>compare(get(a,q.sort!),get(b,q.sort!),!!q.descending));
  const rows=q.fields?selected.map(x=>{
    const supplied=q.fields!.filter(k=>get(x,k)!==undefined);
    const absent=q.fields!.filter(k=>get(x,k)===undefined);
    return {...Object.fromEntries(supplied.map(k=>[k,get(x,k)])),...(absent.length?{missing_fields:absent}:{})};
  }):q.menu==="compact"?selected.map(row=>compactOption(q.method,row)):selected;
  if(!q.menu)return {...base,status:"ok",rows,source_rows:candidates.length,matched_on_page:rows.length};
  const context=q.method==="get_ship_designs"?pick(d,["design_version","current_owned","design_reference_check"]):
    q.method==="get_event_details"?pick(d,["selection_available","dialog_step","subject_kind","subject_id","subject_fleet_id",
      "spy_stage","archive_operation_id","archived_option_index","spy_selection_can_continue","submission_supported"]):
    q.method==="get_planets"&&q.params?.management===true?pick(d,["planet_id"]):
    q.method==="get_military_ship_build_options"&&q.params?.starbase_management===true?pick(d,["submission_supported"]):{};
  const menus=selected.map(row=>menu(list,{...context,...row}));
  return {...base,status:"ok",rows:rows.map((row,i)=>({...row,menu:menus[i]})),source_rows:candidates.length,matched_on_page:rows.length,
    menu_scope:"visible_arguments_only_check_active_binding_and_current_conditions",
    menu_hint:"调用 tool 时展开 params，保留 op 和当前绑定，补齐 missing。原生资格以 evidence 为准。"};
}
function enrich(method:string,args:Row,res:CallToolResult,full:boolean){
  const v=res.structuredContent;
  if(!v||!record(v.data)||!Object.hasOwn(related,method))return res;
  const d=v.data, op=d.operation_id;
  const denied=d.operation_phase==="rejected"||d.submitted===false&&res.isError;
  const native=actionDefinition(method,args);
  const quote=record(d.tradition_quote)?d.tradition_quote:undefined;
  const lookupId=typeof d.original_operation_id==="string"?d.original_operation_id:op;
  const lookup=typeof lookupId==="string"?{...route("get_control_state",full),operation_id:lookupId,...(d.ship_count?{ship_count:d.ship_count}:{}),
    ...(method==="order_fleet_move"&&Array.isArray(d.fleet_ids)?{move_fleet_ids:d.fleet_ids}:{})}:undefined;
  if(!lookup&&!denied)return res;
  const follow={lookup,
    ...(method==="respond_diplomatic_offer"&&args.war_invitation===true?{
      inspect:[{method:"get_diplomacy",params:{diplomatic_view:"war_invitations",proposal_id:args.proposal_id},menu:"compact"},
        {method:"get_wars",menu:"compact"}],
      hint:"表决按原单核对，是否参战看当前阵容。提案消失不能证明已经参战。"}:{}),
    ...(method==="declare_war"&&!denied?{
      inspect:[{method:"get_wars",params:typeof d.war_id==="number"?{war_id:d.war_id}:{},menu:"compact"}],
      hint:"表决和实际参战分开看。参战名单受通讯范围限制，未列出不代表拒绝。"}:{}),
    ...(method==="order_military_action"&&args.action==="set_home_base"?
      {inspect:[{method:"get_fleets",params:{fleet_id:args.fleet_id,detail:true},menu:true}]}:{}),
    ...(native&&(args.action==="auto_research"||args.action==="set_system_restriction"||typeof args.action==="string"&&Object.hasOwn(additionalActions,args.action))?
      {inspect:[native.refresh(d.readback_confirmed===true&&d.created_template_id!=null?
        {...args,template_id:d.created_template_id}:d.readback_confirmed===true&&args.action==="destroy_fleet_template"?
        {}:d.readback_confirmed===true&&args.action==="create_sector"?{sector_id:d.sector_id}:args)]}:{}),
    ...(method==="set_domain_control"&&args.action==="cancel_queue"&&typeof op==="string"&&lookupId!==op?
      {cancellation_lookup:{...route("get_control_state",full),operation_id:op}}:{}),
    ...(!denied&&d.colony_id!=null&&d.queue_item_id!=null&&
      (method==="queue_construction"||method==="set_domain_control"&&args.action==="enact_decision")?
      {inspect:[{method:"get_planets",params:{management:true,colony_id:d.colony_id,section:"queue",
        queue_item_id:d.queue_item_id},menu:true}]}:{}),
    ...(method==="set_domain_control"&&args.action==="cast_vote"?{
    inspect:[{method:"get_diplomacy",params:{resolutions:true,resolution_id:args.resolution_id},list:"rows"},
      {method:"get_diplomacy",params:{resolutions:true},list:"ballots",menu:true}],
    hint:"原单确认本国选票。原议案进入 passed 或 failed 名单才有可核结局。未列出时结果未知。"}:{}),...(method==="resolve_event"&&(args.site_id!=null||args.astral_rift_id!=null)?{
    inspect:[{method:"get_situations",menu:true,...(args.astral_rift_id!=null?
      {params:{astral_rifts:true,astral_rift_id:args.astral_rift_id},list:"astral_rifts"}:
      {params:{archaeological_sites:true,site_id:args.site_id},list:"archaeological_sites"})}],
      ...(d.execution_stage==="dual_site_archive"&&d.site_archive_confirmed===true?{
        hint:"双端已确认归档。按原号查询阶段和后续选择；若选择已提交或结果未知，只查选择原单。"}:
     d.site_selection_can_continue===true?{continue_selection:{...route("resolve_event",full),
      ...pick(args,["site_id","astral_rift_id","event_instance_id","option_index"]),commit:true,operation_id:op,
      hint:"归档已经确认。用原 operation_id 继续这一项选择。"}}:{})}:{}),...(method==="resolve_event"&&args.spy_operation_id!=null?{
      inspect:[{method:"get_diplomacy",params:{spy_networks:true,...pick(args,["network_id","spy_operation_id"])},menu:true}],
      ...(d.execution_stage==="dual_spy_archive"&&d.spy_archive_confirmed===true?
        {hint:"双端归档已确认。按原号查看下一步。若已经提交选择，仅查询该选择的原单。"}:
        d.spy_selection_can_continue===true?{continue_selection:{...route("resolve_event",full),
          ...pick(args,["network_id","spy_operation_id","event_instance_id","option_index"]),commit:true,operation_id:op}}:{})
    }:{}),...(method==="resolve_event"&&args.site_id==null&&args.astral_rift_id==null&&args.spy_operation_id==null?{
    inspect:[{method:"get_pending_events",params:{event_instance_id:args.event_instance_id},menu:"compact"}],
    after_confirmation:{...route("get_pending_events",full),event_instance_id:args.event_instance_id},
    hint:"按实例查当前待办。追问后用新 token 读回答和选项。状态不明时查原单，勿重复选择。"}:{}),...(denied?{refresh:reads(method,args).map(m=>route(m,full)),
    basis:quote&&quote.can_cover_price===false?"visible_price_shortfall":
      d.native_explanation?"native_explanation":d.reason==="native_validation_rejected"?"native_rejection_detail_unknown":"see_receipt",
    ...(!native&&method==="queue_construction"&&args.planet_id!=null?
      {inspect:[{method:"get_planet_build_options",params:{...pick(args,["planet_id","construction_type","construction_key","district_id","zone_id","zone_slot_id","building_id","deposit_id"]),buildable_only:false,detail:true},menu:true}]}:{}),
    ...(native?{inspect:[native.refresh(args)]}:{}),
    ...(method==="order_fleet_move"&&["orbit_planet","use_bypass","explore_bypass"].includes(String(args.action))?
      {inspect:[{method:"get_fleets",params:{fleet_id:args.fleet_id,detail:true}},
        ...(typeof (d.source_system_id??args.target_system_id)==="number"?[{method:"get_star_systems",
          params:{system_id:d.source_system_id??args.target_system_id,detail:true},menu:true}]:[])]}:{}),
    ...(method==="offer_peace"?{inspect:[{method:"get_wars",menu:true},{method:"get_war_options",params:pick(args,["war_id","target_country_id"]),menu:true}]}:{}),
    ...(method==="propose_diplomatic_action"&&args.target_country_id!=null&&
       bytes(pick(args,["trade","agreement","attackers","federation"]))>4096?
      {inspect:[{method:"get_diplomatic_actions",params:pick(args,["action","target_country_id"]),
        reuse_exact_draft_fields:Object.keys(pick(args,["trade","agreement","attackers","federation"])),menu:true}]}:
      method==="propose_diplomatic_action"&&args.target_country_id!=null?
      {inspect:[{method:"get_diplomatic_actions",params:{target_country_id:args.target_country_id,action:args.action,...(args.favors!==undefined?{favors:args.favors}:args.stacks!==undefined?{stacks:args.stacks}:args.attackers!==undefined?{attackers:args.attackers}:args.deal_id!==undefined?{deal_id:args.deal_id}:args.trade!==undefined?{trade:args.trade}:args.law_key!==undefined?{law_key:args.law_key}:args.agreement!==undefined?{agreement:args.agreement}:args.federation!==undefined?{federation:args.federation}:{available_only:false})},menu:true}]}:{}),
    ...(method==="order_military_action"&&(args.action==="go_mia"||args.action==="clear_orders")?
      {inspect:[{method:"get_military_action",params:pick(args,["action","fleet_id","fleet_ids","mia_type"]),menu:true}]}:{}),
    ...(method==="order_military_action"&&args.action==="upgrade"?
      {inspect:[{method:"get_military_action",params:pick(args,["action","fleet_id","append_queue","replace_current"]),menu:true}]}:{}),
    ...(method==="order_military_action"&&(args.action==="direct_attack"||args.action==="follow_fleet")?
      {inspect:[{method:"get_military_action",params:pick(args,["action","fleet_id","target_fleet_id","append_queue","replace_current"]),menu:true}]}:{}),
    ...(method==="set_domain_control"&&["starbase_construction","starbase_dismantle","starbase_upgrade_platforms"].includes(String(args.action))?
      {inspect:[{method:"get_military_ship_build_options",params:{starbase_management:true,starbase_id:args.starbase_id,
        ...(args.action==="starbase_construction"?pick(args,["category","construction_key","slot_index"]):{})},menu:true}]}:{}),
    ...(method==="set_domain_control"&&(args.action==="set_default_species"||args.action==="begin_uplifting")?
      {inspect:[{method:"get_species",params:{species_view:"empire",species_id:args.species_id},menu:true}]}:{}),
    ...(method==="set_domain_control"&&["set_species_right","set_default_species_right","reset_species_rights"].includes(String(args.action))?
      {inspect:[{method:"get_species",params:{rights:true,...(args.action==="set_default_species_right"||args.all_species===true?{default_rights:true}:{}),...pick(args,["species_id","right_group","right_key"])},menu:true}]}:{}),
    ...(method==="set_domain_control"&&["set_colony_designation","clear_colony_designation"].includes(String(args.action))?
      {inspect:[{method:"get_planets",params:{management:true,colony_id:args.colony_id,section:"designations"},menu:true}]}:{}),
    ...(method==="set_domain_control"&&["ascend_colony","resettle_pop"].includes(String(args.action))?
      {inspect:[{method:"get_planets",params:{management:true,colony_id:args.colony_id,
        section:args.action==="ascend_colony"?"ascension":"resettlement",...pick(args,["pop_group_id","target_colony_id"])},menu:true}]}:{}),
    ...(method==="set_domain_control"&&["set_job_limit","set_automated_job_limit","set_favorite_job"].includes(String(args.action))?
      {inspect:[{method:"get_planets",params:{management:true,colony_id:args.colony_id,section:"jobs",job_id:args.job_id,
        ...(args.action==="set_job_limit"?pick(args,["workforce_limit_raw"]):
            args.action==="set_automated_job_limit"?{automated_workforce_limit_raw:args.workforce_limit_raw}:{})},menu:true}]}:{}),
    ...(method==="set_domain_control"&&["toggle_building","destroy_building","downgrade_building","destroy_district","enact_decision"].includes(String(args.action))?
      {inspect:[{method:"get_planets",params:{management:true,colony_id:args.colony_id,
        section:args.action==="destroy_district"?"districts":args.action==="enact_decision"?"decisions":"buildings",
        ...pick(args,["decision_key","building_id","district_id"])},menu:true}]}:{}),
    ...(method==="set_domain_control"&&["edict_add","edict_remove"].includes(String(args.action))?
      {inspect:[{method:"get_government",params:{edicts:true,edict_key:args.edict_key},menu:true}]}:{}),
    ...(method==="set_domain_control"&&["monthly_trade_add","monthly_trade_remove","monthly_trade_update","market_trade"].includes(String(args.action))?
      {inspect:[{method:"get_economy",params:{market:true,...((args.trade_id??d.trade_id??(record(d.effect)?d.effect.trade_id:undefined))!=null?
          {trade_id:args.trade_id??d.trade_id??(record(d.effect)?d.effect.trade_id:undefined)}:
          pick(args,["resource_key","trade_side","multiplier","amount","price"]))},menu:true}]}:{}),
    ...(method==="set_domain_control"&&args.action==="policy"?
      {inspect:[{method:"get_government",params:{check_choices:true,...pick(args,["group_key","option_key"])},list:"policies.groups",menu:true}]}:{}),
    ...(method==="set_domain_control"&&args.p0!==true&&args.action==="situation"?
      {inspect:[{method:"get_situations",params:{situation_id:args.situation_id,check_choices:true},menu:true}]}:{}),
    ...(method==="set_domain_control"&&args.p0!==true&&/^(?:un)?assign_(?:council|governor|general)$/u.test(String(args.action))?
      {inspect:[...new Set([args.leader_id,args.replace_leader_id].filter(x=>x!=null))].map(leader_id=>
        ({method:"get_leaders",params:{check_choices:true,leader_id},list:"hired_leaders",menu:true}))}:{}),
    ...(method==="set_domain_control"&&args.p0!==true&&args.action==="hire_leader"?
      {inspect:[{method:"get_leaders",params:{check_choices:true},where:{leader_id:args.leader_id},list:"non_roster_candidates",menu:true}]}:{}),
    ...(method==="set_domain_control"&&typeof args.tradition_key==="string"?{inspect:[
      {method:"get_traditions",params:{definition_key:args.tradition_key}},
      {method:"get_traditions",params:{available_only:true,limit:8}},
      ...(quote?.can_cover_price===false&&args.p0!==true?[{method:"get_traditions",params:{prerequisite_only:true,limit:8},
        fields:["name","action","tradition_key","selectable","reason"]}]:[])]}:{}),
    ...(quote&&quote.can_cover_price===false?{required:quote.cost,current:quote.stockpile,deficit:quote.deficit,
      price_explanation:record(quote.deficit)&&record(quote.stockpile)&&record(quote.cost)?Object.entries(quote.deficit)
        .map(([k,v])=>[k,"需要",String((quote.cost as Row)[k]),"当前",String((quote.stockpile as Row)[k]),"缺少",String(v)].join(" ")).join("，"):undefined}:{}),
    ...(method==="order_survey"&&args.action===undefined?{inspect:[
      {method:"get_fleets",params:{fleet_id:args.fleet_id,detail:true},fields:["fleet_id","system_id","has_scientist","can_survey","native_order_count","current_activity"]},
      {method:"get_star_systems",params:{system_id:args.target_system_id,science_fleet_id:args.fleet_id},fields:["survey_check","system_id","surveyed","surveyed_holders","total_holders","distance_from_capital","hyperlane_distance_to_owned"]}]}:{})
    }:{})};
  const revised={...v,data:{...d,follow_up:follow}};
  if(bytes(revised)>READ_BUDGET-64)return res;
  return {...res,structuredContent:revised,content:[{type:"text" as const,text:JSON.stringify(revised)}]};
}
export function playerTools(target:McpServer,full:boolean,readVersion:()=>number=()=>0,orderDirectory?:string):McpServer{
  const entries=new Map<string,Entry>();
  const observations=new Observations(entries,readVersion);
  const batches=new BatchOrders(entries,readVersion,orderDirectory);
  let views=new PlayerViews(),inspectEpoch=readVersion();
  const pendingInspect=new Map<string,PendingInspect>();
  function refreshInspectionEpoch(){
    const current=readVersion();
    if(current!==inspectEpoch){
      pendingInspect.clear();
      views=new PlayerViews();
      inspectEpoch=current;
    }
    return current;
  }
  const orders=new PlayerOrders(entries,inspect,result);
  const ships=new ShipSeries(entries,result);
  const moves=new FleetMoves(entries,result);
  const catalog=(q:NonNullable<z.infer<typeof extra.discover>>)=>{
    const all=[...entries.keys()];
    const method=q.method&&unprefix(q.method),group=method?compact(method):undefined;
    const atomic=method?groupedRoute(method):undefined;
    if(method&&!group&&!entries.has(method))return problem("unknown_method",{method:q.method});
    const selector=q.action??q.op;
    if(method==="set_domain_control"&&selector&&Object.hasOwn(domainActions,selector)){
      const special=actionDefinition(method,{action:selector});
      const required=domainActions[selector as keyof typeof domainActions];
      const appointment=["assign_governor","assign_general","assign_council"].includes(selector);
      const exact=selector==="monthly_trade_update"||selector==="monthly_trade_remove";
      const optional=[...new Set([...(special?.optional??[]),...(appointment?["previous_location_type","previous_location_id","replace_leader_id"]:[]),
        ...(["monthly_trade_update","monthly_trade_add"].includes(selector)?["price"]:[]),
        ...(exact?["resource_key","trade_side","currency_key"]:[]),
        ...(selector==="starbase_construction"?["slot_index"]:[]),...(selector==="start_special_project"?["project_key"]:[])])];
      const extra=selector==="reset_species_rights"?["species_id","all_species"]:special?.anyOf;
      const fields=[...new Set([...required,...optional,...(extra??[])])];
      const schema=entries.get(method)!.spec.inputSchema.shape;
      const params={action:selector,commit:true};
      return result({status:"ok",data:{routes:[{method,...route(method,full),read_only:false,action:selector,
        singleplayer:{...params,...(special?.soloCommit?{}:{confirm:true})},
        multiplayer:special?.singlePlayerOnly?null:{...params,p0:true,confirm:true},
        identity:["session_id","player_id","operation_id"],multiplayer_identity:["country_id"],
        required,optional,...(extra?selector==="reset_species_rights"?{exactly_one:extra}:{one_or_more:extra}:{}),
        ...(appointment?{transfer_pair:["previous_location_type","previous_location_id"]}:{}),
        ...(exact?{matching_only:["resource_key","trade_side","currency_key"]}:{}),
        ...(selector==="starbase_construction"?{slot_index_required_for:["building","module"]}:{}),
        ...(special?.required.includes("queue_mode")?{queue_grants:{append:"append_fleet_orders",replace:"replace_fleet_orders"}}:{}),
        ...(["cancel_queue","raise_queue","lower_queue"].includes(selector)?{queue_sources:queueSources}:{}),
        parameters:Object.fromEntries(fields.filter(k=>schema[k]).map(k=>[k,fieldInfo(schema[k])])),
        reads:readsByAction[selector]??reads(method,params)}],scope:"registered_route_check_current_grant_and_native_conditions"}});
    }
    if(method==="set_empire_control_mode"&&selector&&["full_control","hybrid","native"].includes(selector)){
      const mode=selector;
      return result({status:"ok",data:{routes:[{method,...route(method,full),read_only:false,mode,
        identity:["session_id","player_id","operation_id"],singleplayer:mode==="full_control"?
          {mode,scope:"full_strategy",confirm:true,country_id:"current bound country_id"}:{mode},
        ...(mode==="hybrid"?{managed_actions:fieldInfo(entries.get(method)!.spec.inputSchema.shape.managed_actions)}:{})}],
        scope:"singleplayer_only",...(mode==="full_control"?{readiness:{method:"get_control_state",params:{inspect_method:"set_empire_control_mode"}}}:{}),hint:"Use scope=full_strategy only for explicit complete management. Hybrid only selects domain holds."}});
    }
    if(q.action)return problem("unknown_action",{method:q.method,action:q.action,hint:"Discover this method without action for its fields and choices."});
    if(q.op&&(group?!Object.hasOwn(group.ops,q.op):atomic?.op!==q.op))return problem("unknown_operation",{method:q.method,op:q.op,
      choices:group?Object.keys(group.ops).map(op=>({method:group.name,op})):atomic?[{method:atomic.group.name,op:atomic.op},{method}]:
        method?[{method}]:groups.filter(item=>Object.hasOwn(item.ops,q.op!)).map(item=>({method:item.name,op:q.op}))});
    const selected=group?(q.op?[group.ops[q.op]]:Object.values(group.ops)):method?[method]:all;
    if(method&&selected.some(k=>!entries.has(k)))return problem("unknown_method",{method:q.method});
    const start=q.offset??0, page=selected.slice(start,start+(q.limit??12));
    const describe=(method:string)=>{
      const registered=entries.get(method)!;
      const {spec}=registered;
      const details=q.method?{description:spec.description,
        parameters:Object.fromEntries(Object.entries(spec.inputSchema.shape as z.ZodRawShape).map(([k,t])=>[k,fieldInfo(t)])),
        ...resolveHints(method),
        ...(method==="order_army_action"?{required_by_action:{move:["army_id","fleet_id","target_system_id"],embark:["army_id","planet_id","commit"],
          embark_all:["planet_id","commit"],disband:["army_id","planet_id","commit"],
          land:["army_id","planet_id","fleet_id","commit"],invade:["army_id","planet_id","fleet_id","commit"],retreat:["army_id","planet_id","ground_combat_id","commit"]},
          landing_queue:"Land and invade apply to the full transport manifest. For a busy fleet preview and submit with either append_queue or replace_current."}:{}),
        ...(["get_military_action","order_military_action"].includes(method)?{additional_field_by_action:combatArgs,
          ...(method==="get_military_action"?{upgrade_without_queue:"List shipyard queues. Optional starbase_id / system_id filters."}:{})}:{}),
        ...(method==="order_survey"?{required_by_action:{survey:["fleet_id"],assign_scientist:["fleet_id","leader_id","commit"],
          auto_survey:["fleet_id","commit"],research_anomaly:["fleet_id","commit"],
          excavate_site:[...playerActions.excavate_site.required,"commit"],collect_data:["fleet_id","commit"]},
          one_of_by_action:{collect_data:playerActions.collect_data.anyOf,research_anomaly:["planet_id","target_system_id"]},survey_target:["planet_id","target_system_id"],
          auto_survey:{automation_options:automationByRole,default:["survey"],queue:"Idle unless append_queue or replace_current. Check native_orders[].automation_options."},
          survey_fields:"Omit action for ordinary survey. Use a visible planet_id to limit the survey to that planet. Check survey_commits [order ID, holder kind, holder ID] and ship_contribution_confirmed separately from strategic_goal_achieved. Excavation uses a visible site_id from get_situations(archaeological_sites=true). For research_anomaly inspect anomalies[].research_checks or research_system_checks via get_star_systems with system_id, detail and science_fleet_id. For a system read anomaly_orders [order ID, planet ID] and anomaly_finishes [order ID, planet ID, hours]."}:{}),
         ...(method==="set_domain_control"?{required_by_action:domainActions,
           science_tasks:"Check get_star_systems(purpose=science_tasks, system_id, science_fleet_id). Use a returned queue mode. Read native_orders by native_order_id for progress or cancellation. Dispatch confirms the queue change only.",
           planet_killer:"For a fleet with planet_killer_weapon, check get_star_systems(purpose=planet_killer_targets, system_id, fleet_id). Use an available queue mode. The equipped weapon determines the effect. Check native_orders for progress or cancellation. Dispatch alone does not confirm firing.",
           exactly_one_by_action:{reset_species_rights:["species_id","all_species"]},
           one_or_more_by_action:{start_terraforming:playerActions.start_terraforming.anyOf,
             reform_government_civics:playerActions.reform_government_civics.anyOf},
           optional_by_action:{create_species_template:playerActions.create_species_template.optional,
             modify_species_template:playerActions.modify_species_template.optional,apply_species_template:playerActions.apply_species_template.optional},
           paired_execution:"Check the current Hold and inspect_method for granted_actions within the shared capabilities.",
          starbase_conditions:{starbase_upgrade_platforms:{scope:"all currently eligible attached platforms",preview:"platform_upgrade"},
            starbase_construction:{slot_index_required:["module","building"],slot_index_forbidden:["upgrade","platform"],platform_construction_key:"native defense platform design ID as decimal string from the shipyard"},
            starbase_dismantle:{category:["module","building"],construction_key:"current installed key in this slot"}},
          appointment_conditions:{
          transfer:["previous_location_type","previous_location_id"],occupied_destination:["replace_leader_id"],
          source_types:{governor:1,general:3,council:9},scope:"assign_governor, assign_general or assign_council only"}}:{}),
         ...(method==="get_diplomacy"?{diplomatic_views:["federation","federation_associates","federation_laws","federation_votes","war_invitations","subjects","subject_agreements","trade_deals","trade_terms","intelligence","pre_ftl"],
           resolution_view:{params:{resolutions:true},lists:["rows","ballots","actions"],lookup:"resolution_id",
          views:{proposals:["resolution_key","target_country_id","ideology_id"],members:[],focus:["resolution_key"],favors:["resolution_id","favors"]}}}:{}),
           ...(method==="get_government"?{discovery_views:["astral_actions","artifact_actions"],empire_choices:["shroud","tenets","ideology"],
             civic_view:{params:{civics:true},lists:["civic_options","current_civics"],lookup:"civic_key",
             authorities:{params:{civics:true,authorities:true},list:"authority_options"},
             draft:{one_or_more:["add_civics","remove_civics","authority_key"],omit:["civic_key","offset","limit"],read_only:true,
               write:"set_domain_control:reform_government_civics"}}}:{}),
          ...(method==="set_research"?{selection:{required:["area","tech_key"]},
            preference:{single_player:true,replace_current:false,keeps_current:true},
            replacement:{required:["area","tech_key","expected_current_tech_key","operation_id"],replace_current:true,cancel_confirm:true,
              read:"get_research",requires_research_hold:true},cancel_only:{
            required:["area","expected_current_tech_key","operation_id"],action:"cancel",read:"get_research",
            omit:["tech_key","force","cancel_confirm","replace_current"],requires_research_hold:true}}:{}),
          ...(method==="get_species"?{rights_view:{params:{rights:true},list:"rows",selectors:["species_id","right_group","right_key"],
            defaults:{rights:true,default_rights:true},detail:"reset_check",actions:["set_species_right","set_default_species_right","reset_species_rights"]},
            modification_view:{params:{modification:true},list:"species",details:["trait_catalog","current_traits","delete_check"],
            detail_requires:["species_id"],template_action:["create","modify","apply"],
            write:"set_domain_control",actions:["create_species_template","modify_species_template","apply_species_template","delete_species_template"]}}:{}),
        ...(method==="queue_construction"?{additional_copy:{single_player:true,types:["district","building"],
          queue_another:true,new_operation_id:true,retry:"reuse_operation_id"}}:{}),
        ...(["queue_construction","get_planet_build_options"].includes(method)&&spec.inputSchema.shape.district_id?{
          replace_district:{type:"replace_district",required:["planet_id","district_id",...(method==="queue_construction"?["construction_key","commit","operation_id"]:[])],
            omit:["zone_slot_id","zone_id","building_id"],source:"get_planets management=true section=districts"}}:{}),
        ...(["queue_construction","get_planet_build_options"].includes(method)?{zone:{type:"zone",required:["planet_id",...(method==="queue_construction"?["zone_slot_id","construction_key","commit","operation_id"]:[])],
          omit:["zone_id","building_id"],inspect_before_replacing:["current_zone_key","buildings_in_current_zone"]},existing_building:{
          types:["upgrade_building","replace_building","repair_building"],required:["planet_id","zone_id","building_id",
            ...(method==="queue_construction"?["construction_key","commit","operation_id"]:[])]},
          clear_deposit_blocker:{required:playerActions.clear_deposit_blocker.required}}:{}),
        ...(method==="order_build_special_expansion"?{required_by_action:specialFields}:{}),
        source_reads:reads(method,{}).map(k=>({method:k,...route(k,full)})),
        related_writes:Object.keys(related).filter(k=>related[k].includes(method)).map(k=>({method:k,...route(k,full)}))}:undefined;
      return {method,...route(method,full),read_only:spec.annotations.readOnlyHint,...details};
    };
    const routes=page.map(describe);
    while(routes.length>1&&bytes(routes)>READ_BUDGET-1024)routes.pop();
    return result({status:"ok",data:{routes,
      ...(group?{group:"ai_player_"+group.name,ops:group.ops,description:group.description}:{}),
      next_offset:start+routes.length<selected.length?start+routes.length:null,
      scope:"registered_routes_only",hint:"目录只表示接口。用当前绑定读取候选和费用，核对可用条件。受理后以原单查实际结果。"}});
  };
  async function inspect(args:Row,queries:Query[],ctx:PlayerReadContext,token?:string,view?:unknown){
    let epoch=refreshInspectionEpoch();
    const footprint=(page:Row)=>view!=="records"?bytes(page):Math.max(bytes(page),
      Buffer.byteLength(decisionRecords({data:{replies:[JSON.parse(JSON.stringify(page))]}})));
    const resumed=token?pendingInspect.get(token):undefined;
    if(token&&(!resumed||resumed.expires<=Date.now()))
      return problem("inspect_snapshot_unavailable_restart",{readback_only:true,
        hint:"Repeat the original inspection on the current binding, not the expired token."});
    if(resumed&&!scope.some(k=>args[k]!==undefined))args=resumed.who;
    if(!args.session_id||!args.player_id)return problem("bound_identity_required");
    const who=pick(args,scope);
    const canUse=(v:Row)=>matchesObserver(who,v);
    if(token){
      if(!resumed||resumed.expires<=Date.now()||!isDeepStrictEqual(resumed.who,who))
        return problem("inspect_snapshot_unavailable_restart");
      const status=entries.get("get_status")!;
      const parsed=status.spec.inputSchema.safeParse(who);
      if(!parsed.success)return problem("bound_identity_required");
      // Recheck the binding before disclosing the sampled detail. Ordinary
      // status does not acknowledge an L0 page or execute a command.
      const live=(await status.handler(parsed.data,{...ctx,inspectRead:true})).structuredContent;
      if(!live||live.status!=="ok"||!canUse(live)||readVersion()!==epoch||!readScopeMatches(resumed.scope,readScope(live)))
        return problem("inspect_scope_changed_restart");
      queries=resumed.queries;
    }
    const replies:Row[]=[];
    let prior=resumed?.scope, used=0;
    const stop=(i:number,reason:string,more:Row={})=>result({status:"batch_stopped",data:{replies,next_index:i,reason,...more}});
    const send=(i:number,detail?:InspectFragmentPage,ready?:PendingInspect["ready"])=>{
      const more=i<queries.length;
      let next_inspect:Row|undefined;
      if(more&&prior){
        const now=Date.now();
        for(const [key,state] of pendingInspect)if(state.expires<=now)pendingInspect.delete(key);
        while(pendingInspect.size>=64)pendingInspect.delete(pendingInspect.keys().next().value!);
        const next=randomUUID();
        pendingInspect.set(next,{who,queries,index:i,scope:prior,detail,ready,expires:now+300000});
        next_inspect={...who,inspect_token:next,...(view?{view}:{})};
      }
      const samples=new Set(replies.map(item=>`${item.game_date??""}/${item.revision??""}`));
      // A batch can straddle midnight. Only promote a date shared by all samples on this page.
      const date=replies[0]?.game_date;
      const game_date=replies.every(r=>r.game_date===date)?date:undefined;
      return result({status:"ok",...who,country_id:prior?.country,game_date,data:{
        build_id:prior?.build,session_generation:prior?.generation,next_inspect,replies,next_index:more?i:null,
        atomic:false,mixed_samples:samples.size>1||undefined,scope:"visible_source_page_or_name_scan"}});
    };
    const deliverDetail=(i:number,detail:InspectFragmentPage)=>{
      const {page,parts,offset,commit}=detail;
      const preview=offset===0?inspectSummary(page):pick(page,["method","status","list","country_id","game_date","revision","result_scope"]);
      const reply:Row={...preview,query_index:i,fragmented:true,fragment_offset:offset};
      const fragments=[];
      let size=bytes(reply),end=offset;
      while(end<parts.length){
        const width=bytes(parts[end])+1;
        if(fragments.length&&size+width>detailLimit)break;
        fragments.push(parts[end++]);
        size+=width;
      }
      reply.fragments=fragments;
      reply.detail_complete=end===parts.length;
      if(end===parts.length){
        Object.assign(reply,pick(page,["view_token","next_page","next_offset","next_candidate_offset","next_definition_offset","policy_next_page","has_more"]));
        commit?.();
      }
      replies.push(reply);
      return end===parts.length?send(i+1):send(i,{...detail,offset:end});
    };
    if(resumed?.detail)return deliverDetail(resumed.index,resumed.detail);
    const first=resumed?.index??0;
    for(let i=first;i<queries.length;i++){
      if(i===first&&resumed?.ready){
        replies.push(resumed.ready.page);
        resumed.ready.commit?.();
        used=footprint(resumed.ready.page);
        continue;
      }
      const query=queries[i];
      const {method:raw,op,...rest}=query;
      const call=resolveCall(raw,op,query.params??{});
      if("reason" in call)return stop(i,call.reason,{method:raw,ops:call.ops});
      const q:Query={...rest,method:call.method,...(query.params?{params:call.params as Query["params"]}:{})};
      const entry=entries.get(q.method);
      if(!scopedRead(q.method,entry))return stop(i,"scoped_domain_read_required",{method:q.method});
      if(q.name&&q.method==="get_star_systems"&&(q.params?.purpose!=null||q.params?.route_fleet_id!=null))
        return stop(i,"resolve_name_in_system_roster_before_map_search");
      if(q.resume_name&&!q.name)return stop(i,"missing_name");
      if(q.name&&q.content)return stop(i,"resolve_name_before_reading_page_content");
      if(q.name&&((q.params?.offset??0)!==0||q.track||q.since_view||q.menu))
        return stop(i,"name_scan_requires_first_page_without_view_or_menu");
      let scan=views.lookup(q,who);
      if(q.resume_name&&!scan)return stop(i,"name_lookup_expired_restart");
      let answerPage:Row;
      let commit:(()=>void)|undefined;
      const until=performance.now()+1800;
      for(let pass=0;;pass++){
        const parsed=entry.spec.inputSchema.safeParse({...q.params,...who,...(scan?{offset:scan.offset}:{})});
        if(!parsed.success)return stop(i,"read_fields_mismatch",{fields:parsed.error.issues.slice(0,4).map(x=>x.path),method:q.method});
        if(ctx.signal.aborted)return stop(i,"cancelled");
        const answer=await entry.handler(parsed.data,q.name?ctx:{...ctx,inspectRead:true});
        const v=answer.structuredContent;
        if(!v||!record(v.data)||v.status!=="ok"||answer.isError)
          return stop(i,String(v?.status??"unavailable_action"),{detail:record(v?.data)?v.data.reason:undefined,
            ...(q.method==="validate_ship_design"&&record(v?.data)?pick(v.data,designFailureFields):{})});
        const d=v.data;
        const current=readScope(v);
        // Entering MP for the very first read may establish a new scope.
        // Don't reuse even a same-session search or page after a release.
        if(!prior&&!scan)epoch=refreshInspectionEpoch();
        if(readVersion()!==epoch||!canUse(v)||prior&&!readScopeMatches(prior,current))
          return stop(i,"scope_changed");
        prior={...current,world:current.world??prior?.world,control:current.control??prior?.control};
        if(!q.name){
          answerPage=project(q,v,full,entries);
          if(q.track||q.since_view)({page:answerPage,commit}=views.prepareDelta(q,v,answerPage));
          if(q.content&&answerPage.status==="ok"){
            // Authorize against the live, unprojected reply. Do not read the
            // game twice or derive definitions from generated action params.
            const extended=await enrichVisible(q.method,v as Response,q.content,ctx.signal,answerPage);
            if(ctx.signal.aborted)return stop(i,"cancelled");
            if(readVersion()!==epoch)return stop(i,"scope_changed");
            answerPage.content=extended.data.content??{status:"native_page_full",next_offset:q.content.offset??0};
          }
          break;
        }
        const {list,source,selected}=pageRows(q,v);
        const scanned=views.scan(scan,q,v,list,source,selected);
        if(!scanned.state)return stop(i,scanned.problem!,{method:q.method,resolution:"incomplete"});
        scan=scanned.state;
        if(scanned.done||pass>=7||performance.now()>=until){
          answerPage={method:q.method,list,...pick(v,["revision","game_date","country_id"]),session_generation:d.session_generation,
            build_id:current.build,world_id:current.world,control_version:current.control,...views.names(scan,scanned.done)};
          break;
        }
      }
      const n=footprint(answerPage);
      if(n>inspectLimit){
        const {view_token,...rest}=cleanText(answerPage) as Row;
        const detail={page:{...rest,view_token},parts:inspectFragments(rest),offset:0,commit};
        if(used+detailLimit>inspectLimit)return send(i,detail);
        return deliverDetail(i,detail);
      }
      if(used+n>inspectLimit)return send(i,undefined,{page:answerPage,commit});
      replies.push(answerPage);used+=n;
      commit?.();
    }
    return send(queries.length);
  }
  return {registerTool(name:string,spec:Spec,handler:Handler){
    const method=name.replace(/^ai_player_/u,"");
    if(method==="get_event_details")spec={...spec,description:spec.description+" After a confirmed dialog choice, read dialog_response for its localized reply and options for further actions. Visible primary event options may include a native_tooltip or a condition_hint. Preview text does not prove a charge or outcome."};
    if(method==="get_economy")spec={...spec,description:spec.description+" With market=true choose quotes, monthly or history in market_view. Exact trade_id selects one monthly order, add amount and optional price to preview its update. History is observed budget entries, paged by before_posting."};
    if(method==="get_traditions")spec={...spec,description:spec.description+" SP check_choices=true reads choices and native_valid. available_only=true filters valid choices. Use definition_key for exact native rejection text. Use action=ascension_perk only for perk keys.",
      inputSchema:spec.inputSchema.extend({
        native_detail:z.boolean().optional().describe("Resolve country-specific descriptions and effects for visible choices. Continue via next_definition_offset."),
        tree_key:z.string().min(1).max(256).optional().describe("Choices in one tree. Continue from next_definition_offset even when a page is empty."),
        prerequisite_only:z.boolean().optional().describe("Unowned choices meeting native prerequisites. Check selectable before committing."),
        definition_key:z.string().min(1).max(256).optional().describe("One native definition and its current eligibility."),
        check_choices:z.boolean().optional().describe("Native validity, prerequisites and adoption key."),
        available_only:z.boolean().optional().describe("Select currently valid tradition or ascension choices.")
      })};
    if(["get_leaders","get_government","get_situations"].includes(method)){
      const hint=method==="get_leaders"?"non_roster_candidates[].hire_check and occupied field_vacate_check / council_vacate_check under hired_leaders":method==="get_government"?
        "policies.groups[].options[].native_valid":"items[].approach_checks";
      spec={...spec,description:spec.description+" check_choices=true includes "+hint+". Recheck on submit.",
        inputSchema:spec.inputSchema.extend({check_choices:z.boolean().optional().describe("Native preflight on this page in "+hint+".")})};
    }
    const offset=z.number().int().min(0).max(0x100000).optional();
    if(method==="get_government")spec={...spec,inputSchema:spec.inputSchema.extend({
      agendas:z.literal(true).optional().describe("Read current council agenda, selectable definitions and launch choices."),
      agenda_key:z.string().min(1).max(256).optional().describe("Read one exact council agenda definition."),
      policy_offset:offset.describe("Resume policies.next_page independently of council positions."),
      option_offset:offset.describe("Option index within the selected policy."),
      group_key:z.string().min(1).max(256).optional().describe("Read the exact active policy group."),
      option_key:z.string().min(1).max(256).optional().describe("Read one option of the specified policy group.")
    })};
    if(method==="get_situations")spec={...spec,inputSchema:spec.inputSchema.extend({
      approach_offset:offset.describe("Use next_approach_offset for more approaches at this situation_id.")
    })};
    if(name.startsWith("ai_player_")){
      ({spec,handler}=orders.wrap(method,{spec,handler}));
      ({spec,handler}=ships.wrap(method,{spec,handler}));
      ({spec,handler}=moves.wrap(method,{spec,handler}));
      ({spec,handler}=observations.wrap(method,{spec,handler}));
      if(method==="get_control_state")({spec,handler}=batches.wrapLookup({spec,handler}));
      entries.set(method,{spec,handler});
    }
    const sink=target as unknown as Sink;
    if(method==="execute_batch"){
      const batch=batches.entry();
      entries.set("submit_orders",batch);
      sink.registerTool("ai_player_submit_orders",batch.spec,batch.handler);
    }
    // Expose the same bounded, scope-checked player menus on direct colony reads.
    // Keep the atomic handler in entries so inspect never calls itself.
    if(method==="get_planet_build_options"||method==="get_planets")
      return sink.registerTool(name,{...spec,
        description:spec.description+" With both IDs, menu=true returns the get_status inspect view of this page with native action arguments. Continue next_inspect through get_status.",
        inputSchema:spec.inputSchema.extend({menu:request.shape.menu})},async({menu,...args},ctx)=>{
          if(!menu)return handler(args,ctx);
          const params=Object.fromEntries(Object.entries(args).filter(([k])=>!scope.includes(k)&&k!=="view"));
          const query=request.safeParse({method,params,menu});
          if(!query.success)return problem("invalid_menu_filters");
          return layout(await inspect(pick(args,scope),[query.data],ctx,undefined,args.view),args.view);
        });
    if(method==="get_status")return sink.registerTool(name,{...spec,
      description:spec.description+" Use discover={} for routes or select a method and op. Use inspect with both IDs for up to eight reads. Set menu=true for row actions. For split results copy next_inspect to this tool.",
      inputSchema:spec.inputSchema.extend(extra)},async({discover,inspect:queries,inspect_token,...args},ctx)=>{
        if([discover,queries,inspect_token].filter(Boolean).length>1)return problem("choose_discover_inspect_or_continuation");
        const view=args.view;
        if(discover||queries||inspect_token){
          delete args.brief;
          delete args.view;
          if(typeof args.limit==="number"&&(queries||discover)){
            const limit=args.limit;
            if(discover&&record(discover)&&discover.limit===undefined)discover={...discover,limit:Math.min(20,limit)};
            if(Array.isArray(queries))queries=queries.map((q:Query)=>{
              const call=resolveCall(q.method,q.op,q.params??{});
              if("reason" in call||call.params.limit!=null||!entries.get(call.method)?.spec.inputSchema.shape.limit)return q;
              return {...q,params:{...q.params,limit}};
            });
            delete args.limit;
          }
          if(Object.keys(args).some(k=>!scope.includes(k)))return problem("status_filter_requires_plain_status",
            {hint:"Put each read filter in inspect[].params. For plain status select one of attention, outliner or level."});
        }
        if(discover)return layout(await catalog(discover as NonNullable<z.infer<typeof extra.discover>>),view);
        if(typeof inspect_token==="string")return layout(await inspect(args,[],ctx,inspect_token,view),view);
        if(queries)return layout(await inspect(args,queries as Query[],ctx,undefined,view),view);
        return handler(args,ctx);
      });
    return sink.registerTool(name,spec,spec.annotations.readOnlyHint?handler:
      async(args,ctx)=>enrich(method,args,await handler(args,ctx),full));
  }} as unknown as McpServer;
}
