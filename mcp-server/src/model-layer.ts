import { identifier, playerId, sessionId } from "./protocol.js";
import { receiptLayout, responseView } from "./decision-text.js";
import { pairedMandate } from "./lite-instructions.js";
import { z } from "zod";
import type { CallToolResult } from "@modelcontextprotocol/sdk/types.js";
import type { McpServer } from "@modelcontextprotocol/sdk/server/mcp.js";

type Group={name:string;ops:Record<string,string>;description:string};
export const groups:Group[]=[
  {name:"session",ops:{connection:"get_connection",session:"get_session",capabilities:"get_capabilities"},
    description:"Connection, game session and clock, or capabilities. MP diagnostics include separate Host P0 qualification."},
  {name:"control",ops:{identity:"get_identity",state:"get_control_state",changes:"get_changes"},
    description:"Read identity, control or original operation_id. SP op=state with inspect_method=set_empire_control_mode checks full-control readiness. For op=state use batch_id, operation_ids or resume_orders=true to reconcile a set. For a ship series supply ship_count with the first operation_id. For embark_all copy army_receipt.next_offset as army_receipt_offset with the same operation ID. For long orders use next_receipt with the original operation_id. Deals use diplomatic_receipt_offset. Other details use detail_receipt_offset plus detail_version. Restarted pages replace earlier pages. changes reads after_revision. P0 state needs p0=true, country_id and paired identity. After a hot join, read prior_pair_operation_ids using the current pair. Never replay old orders or infer control from them. After release check live tail_confirmed and tail_turn before sealing."},
  {name:"decisions",ops:{pending:"get_pending_events",details:"get_event_details"},
    description:"AI decisions. Details require event_instance_id with event_token from pending, or network_id and spy_operation_id from an espionage operation. Check selection_available, selection_kind and allowed. After a dialog_only choice refresh pending for the next token and read details for dialog_response and updated choices."},
  {name:"designs",ops:{owned:"get_ship_designs",catalog:"get_ship_design_options"},
    description:"For an SP observer use session_id and player_id only for identity. Omit p0 and country_id. owned lists current designs and referenced_noncurrent_design_ids. Query full design_id with reference_offset/reference_limit for ships, upgrades, templates and queues. catalog requires category. Use hulls for designer_selectable options, independent of shipyard availability. With hull_key or base_design_id and stage_index, query sections with section_index, components with section_index and slot_index, or core components without both indices. For large designs use layout_view=stages|sections|slots|core_components with design_id and optionally expected_version. Pass stage_index to select the stage and section_index for slots. Check version and readback before editing."},
  {name:"save_design",ops:{create:"create_ship_design",revise:"update_ship_design"},
    description:"For new hulls validate with hull_key and a name, then create with the same draft and no base, revision or shipyard. Check production with the saved ID. Use create for a new ID from a retired save_as_candidate. Validate with base_design_id and a new name. Omit revision_mode and expected_version for that copy. Revise needs expected_version. Save as new by default. native_replace with name=replace_name_argument creates a successor. Paid builds retain original design and cost. Set auto_upgrade on new ID. Edit other stages via additional_stages, empty a slot with null. Only explicit native_template_replace may also migrate templates and ship upgrade targets to a new ID. SP native_component_edit keeps the same ID and name for 1-512 occupied slots of an unused, single-stage military design. Supply quote_starbase_id. No refit. Never replay."},
  {name:"army",ops:{roster:"get_armies",recruit:"get_army_recruit_options",invasion:"get_invasion_options"},
    description:"Read only. op=recruit queries prices using planet_id and local species_id. op=invasion checks transport fleet_id and optional planet_id, append_queue or replace_current. Use the action for the current controller."},
  {name:"army_order",ops:{embark:"embark_army",order:"order_army_action"},
    description:"Embark needs army_id, planet_id, commit. Order needs action. Move uses fleet_id and target_system_id. Other actions require planet_id and commit. Land/invade order the entire fleet, with optional append_queue or replace_current. Track arrival and combat by operation_id. Retreat needs ground_combat_id."},
  {name:"research",ops:{cards:"get_research",state:"get_research_control_state"},
    description:"cards reads candidates by area. research_view=completed|saved|queue lists known levels, retained points or projects. In SP, use state with session_id, player_id, brief=true. Compare points_before_cancel.progress_raw to old_saved_after_cancel_raw, separately verify stored_raw (area bank). Use control(state,brief=true) for an operation_id. Only P0 adds p0=true and country_id."},
  {name:"research_control",ops:{set:"set_research_mode",release:"release_research_control"},
    description:"Set mode or release unsubmitted choices. Omitted area means all. Use research-only P0 control only for a restricted mandate. Full strategy already includes research when jointly supported. Release can request seal_after_release."},
  {name:"construction",ops:{options:"get_planet_build_options",state:"get_construction_control_state"},
    description:"Options require planet_id. Queued entries are included by default. Use buildable_only=false to inspect blocked options. Use site_page=true for construction_sites and follow each site_query. Sparse reads can return no matches, continue with next_page. For slot_page=true select a zone_slot_id from zone_slots. In SP, state takes only session_id and player_id. Use control(state) for an operation_id. Omit p0 and country_id in SP."},
  {name:"construction_control",ops:{set:"set_construction_mode",release:"release_construction_control"},
    description:"P0 Host whole-empire control requires set manual_hold, p0, scope=full_strategy, confirm, confirmed_roster {a,b,c}, country_id, operation_id and P0 identity. "+pairedMandate+" On pending continue immediately with next_action and the same prefix. For stop use release even during connection_expired. For a one-shot busy slot change submit with both replace_current and cancel_confirm true."},
  {name:"navigate",ops:{move:"order_fleet_move",survey:"order_survey"},
    description:"Survey a whole system with target_system_id or one visible planet with planet_id. To move multiple fleets use op=move, fleet_ids, target_system_id and operation_id. Check control op=state with move_fleet_ids in the original order. Orbit and bypass actions need object IDs and commit=true. For excavate_site or collect_data use op=survey with fleet_id and the target from situations. Append preserves the current queue. Action research_anomaly accepts one planet_id or one target_system_id. Cancel a move using op=move, action=cancel and native_order_id."},
  {name:"frontier_order",ops:{outpost:"order_build_outpost",special:"order_build_special_expansion"},
    description:"Constructor order. For an orbital station use op=outpost with station_type and planet_id, otherwise omit both. Exact fleet_name or target_system_name can replace IDs with operation_id. Special build takes fleet_id, type, target_system_id and either toward_system_id or planet_id directly from frontier candidate arguments. For a single-player observer use commit=true without P0 fields. Follow the returned operation_id using control op=state for charge, progress and entity. Cancel one with action=cancel, fleet_id, native_order_id and commit=true. Check refund and order separately. Never retry unknown."},
  {name:"frontier",ops:{colonies:"get_colonization_options",special:"get_special_expansion_options"},
    description:"For op=special use menu_only=true with fleet_id or ship_id for the builder menu. Find sites with type or station_type=all for orbital stations. Use candidates[].arguments and copy next_page even when empty. Offset scans builder and system pairs, site_offset continues within one pair. Limit and site_limit are 1..16. Colony sites use planet_id."},
   {name:"diplomacy",ops:{contacts:"get_diplomacy",offers:"get_diplomatic_offers",actions:"get_diplomatic_actions"},
     description:"Contacts, offers or actions for target_country_id. Use diplomatic_view=pre_ftl to list observed civilizations and their action targets. Read diplomatic_view=intelligence with target_country_id for known details and stale reports. Use action=action_offer_trade_deal with trade_side=give|receive and trade_clause=resources|actions|specimens|systems|leaders|fleets to page options. Quote trade separately with duration_years and either or both sides. Quote action_cancel_trade_deal with deal_id and the counterparty from trade_deals. For action_invite_to_federation or action_vote_for_federation_type list choices with target_country_id then quote a federation object with type_key and name, or {} for an existing federation invitation. Use diplomatic_view=federation_laws for laws, federation_votes for pending member votes and war_invitations to see incoming joint declarations. Quote a law using action=action_vote_for_federation_law, law_key and the president ID. In contacts use resolutions=true for an exact resolution_id or resolution_view=proposals, members, focus or favors. For proposals add resolution_key and one applicable target. Favors need resolution_id and optionally a list of country_id and count. Use spy_networks=true (network_id for assets and operations, spy_operation_id for assigned assets and pending events, operation_options=true for target and asset quotes), or diplomatic_view=subjects, subject_agreements (your own overlord and your direct subjects), federation, federation_associates or trade_deals. For trade_terms pass deal_id from trade_deals; next_offset pages resource slots in both directions (limit 1–8). For long offers or federation ballots use the exact proposal_id and terms_offset. For a quoted draft keep the same input and change terms_offset."},
  {name:"wars",ops:{active:"get_wars",terms:"get_war_options",claim:"get_claim"},
    description:"Active accepts war_id for one war of the bound empire. Terms require target_country_id. With proxy_war=true browse attackers, then add attacker_country_id for goals. Quote action_start_proxy_war with one or more distinct attackers via diplomacy/actions. Add war_id (including zero) for peace or war_id and defender_war_goals=true to select the lead defender’s goal. Claim requires system_id."},
  {name:"fleet",ops:{list:"get_fleets",check:"get_military_action"},
    description:"Use op=list with fleet_id and detail=true for fleet status or composition=true for installed and desired quantities. Add ship_roster=true or queued_items=true for exact IDs. Separately pass ship_ids alone to locate delivered/original hulls after a regroup. Unobserved does not mean destroyed. Separately use retrofit_options=true, then template_id or fleet_id, then design_id for compatible target_design_id values and a template retrofit action. Use op=check with fleet_id and action. For upgrade omit construction_queue_id to list shipyards, then choose a queue and optionally append_queue or replace_current. Track orders via control op=state and operation_id."},
  {name:"shipyard",ops:{military:"get_military_ship_build_options",colony:"get_colony_ship_build_options"},
    description:"Filter ship quotes by system_id or starbase_id. Use military with starbase_management=true and starbase_id to inspect slots or page category build_queue / shipyard_queue. For military use ship_role science, constructor, military_special or cultural_envoy. Omit for ordinary military."},
  {name:"build_ship",ops:{military:"build_military_ship",colony:"build_colony_ship"},
    description:"Build count=1..10. For a series give a unique operation_id up to 57 characters. If given, build_token must match. Read control state with ship_count and the same ID to reconcile. Each ship has a separate receipt. Colony needs species_id. For military use optional ship_role military_special or a civilian role (science, constructor, cultural_envoy). P0 full control includes build_civilian_ship for jointly supported civilian roles."},
  {name:"colonies",ops:{colonies:"get_colonies",planets:"get_planets"},
    description:"Owned colonies and carriers by planet_id or colony_id. Management pages return up to 32 rows. Follow next_offset. In planets use management=true, exactly one of planet_id or colony_id, and section=population, demographics, jobs, production, designations, ascension, resettlement, buildings, districts, zones, queue, decisions or features. Demographics takes period (last or current) and species_id. Features accept deposit_id with modifier_offset. Queue accepts queue_item_id. Zones accept district_id or zone_slot_id. Buildings accept zone_id or building_id. In jobs page workforce_summary by stratum_offset or pass job_id to page assignment_offset or preview absolute workforce_limit_raw or automated_workforce_limit_raw. Population and resettlement accept pop_group_id. Exact population can page assigned_jobs with assignment_offset. Construction and terraforming use planet_id."},
  {name:"space",ops:{systems:"get_star_systems",galaxy:"get_galaxy",expansion:"get_expansion"},
    description:"In galaxy, overview=true gives visible totals. map=true pages known systems. Select a radius with center_system_id and jumps. In systems, route_fleet_id and system_id return a fleet-specific path. Search by purpose=unsurveyed, outpost, colonizable, deposit, or bodies, projects and debris (with system_id). Use science_fleet_id or constructor_fleet_id for native eligibility. With system_id use purpose=science_tasks + science_fleet_id for rifts, gravity snares and cosmic storms, or purpose=planet_killer_targets + fleet_id for the equipped weapon. Copy next_page even when a search page is empty."},
  {name:"society",ops:{government:"get_government",leaders:"get_leaders",species:"get_species",traditions:"get_traditions"},
     description:"Government positions, leaders, species or traditions. Government discoveries=astral_actions|artifact_actions pages actions with cost and availability. Supply action_key and a known system_id for a targeted astral action. Use empire_choices=shroud|tenets|ideology for exact choices. Species rights=true reads resident rights; use species_id, right_group and right_key for exact options. Page resident species and templates with modification=true. Add species_id for traits, points and picks. Government civics=true uses civic_key for an individual condition or add_civics/remove_civics for a read-only native combined draft check. Government edicts=true reads edicts, optionally filtered by edict_key. SP check_choices=true checks policies, leader hiring or traditions. For traditions use available_only, prerequisite_only, definition_key or tree_key. Add native_detail for effects. leaders: assignments=true lists current posts or choices for one leader_id. available_only filters hire checks. Follow next_definition_offset even on empty pages."}
];

export function groupedRoute(method:string){
  for(const group of groups)for(const [op,atom] of Object.entries(group.ops))
    if(atom===method)return {group,op};
}

export type Route={name:string;op?:string};
export type Spec={description:string;inputSchema:z.AnyZodObject;
  annotations:{readOnlyHint:boolean;destructiveHint?:boolean;openWorldHint?:boolean}};
type Handler=(args:Record<string,unknown>,extra:{signal:AbortSignal})=>Promise<CallToolResult>;
type Entry={spec:Spec;handler:Handler};
type Registry={registerTool(name:string,spec:Spec,handler:Handler):unknown};
const prefix="ai_player_";
const unwrapped=(s:z.ZodTypeAny):z.ZodTypeAny=>{
  if(s instanceof z.ZodDefault)return unwrapped(s.removeDefault());
  if(s instanceof z.ZodOptional)return unwrapped(s.unwrap());
  return s;
};
// DSH expects an object root. The public shape is discovery metadata. Every
// selected operation is parsed again with its original strict schema.
const summaries:Record<string,string>={
  resolve_event:"Requires event_resolution. Ordinary events use event_token; dialog-only choices require full strategy and a fresh token after each step. Use site_id for digs or astral_rift_id for rifts from get_situations, both with site_stage in paired mode only. Spy choices use network_id, spy_operation_id and paired spy_stage. Keep the original option index. In P0 archive first, query the original receipt, then explicitly submit select with archive_operation_id and a new operation_id only when the paired archive is confirmed and selection has not posted. Never replay an unknown outcome.",
  validate_ship_design:"Check owned draft, unique name, all slots of changed sections and cost_complete. No save.",
  recruit_army:"One eligible local recruit per unique build_token. Verify delivery. In SP exact planet_name may replace planet_id with operation_id.",
  list_empires:"List empires and controllers. MP uses session_id without player_id. Select by unambiguous name. prepare_country_id only prepares the selected AI for pairing, never grants control.",
  observe_empire:"Bind an authorized living AI only. Copy the returned observer-… player_id from summary or session(brief=true). Never use session_id as player_id or rebind automatically.",
  clear_observation:"Explicit SP unbind. After full strategy, confirm native handback first. Keep the same binding and no newer operation. Native orders continue.",
  set_research:"In SP omit p0, country_id, confirm and expected_control_version. Select with area, tech_key and operation_id. SP replace_current=false keeps active research and registers a preference for the next open slot. Under research Hold, cancel without replacement using action=cancel, area, expected_current_tech_key and operation_id only. Replacement requires replacement_eligible, replace_current=true and cancel_confirm=true. Include expected_current_tech_key. Query both stages by the original ID. In P0 use confirmed research Hold.",
  queue_construction:"Use construction/options. For district and building omit commit and building_id. Only building takes zone_id of those two. In P0 include confirm=true and operation_id. For clear_deposit_blocker pass planet_id and the exact deposit_id. Save operation_id and verify the original order. A requested SP order awaits submission and can be cancelled by handback. To order another identical SP district or building while the first is pending use queue_another=true with a new operation_id. In SP exact planet_name may replace planet_id with operation_id. For zone use zone_slot_id. For replace_district use district_id of the source. For replace_building, upgrade_building or repair_building use building_id and zone_id. These orders also require construction_key, operation_id and commit=true. Check the matching P0 subpermission included in full control.",
  order_colonization:"Use an owned colony ship with embarked species. Build only after colonization_completed.",
  claim:"Check wars/claim first. Add or remove one claim level.",
  propose_diplomatic_action:"Submit one valid diplomacy/actions choice. Verify response. In SP exact target_country_name may replace target_country_id with operation_id.",
  respond_diplomatic_offer:"Full control includes supported diplomacy. Check the active scope. Ordinary events exclude diplomatic offers. Refresh diplomacy/offers. Match actor_id and decimal proposal_id exactly. For war_invitations set war_invitation=true. A restricted P0 grant needs both respond_diplomatic_offer and war_invitation. For federation_votes set federation_vote=true. Omit both for ordinary offers.",
  declare_war:"Use a valid pair from wars/terms. For allies, repeat terms with war_goal and casus_belli to see willingness, then add invited_attacker_ids to quote the group. Ballots and participation are separate. Read get_wars for visible sides. Absence does not imply a refusal. In SP exact target_country_name may replace target_country_id with operation_id.",
  offer_peace:"Submit valid wars/terms for target and war_id. Verify outcome. In SP exact target_country_name may replace target_country_id with operation_id.",
  order_military_action:"Check fleet/check first. If paid_join_raised_satisfied_quota is true, review the live roster, queue and optional template adjustment before deciding on more ships. set_home_base uses fleet_id and starbase_id and does not move the fleet. Retreat may interrupt orders. Verify native outcome.",
  set_fleet_control:"Manage or release one science, constructor or colony fleet. Active tasks stay protected.",
  set_domain_control:"SP control uses domain and enabled. Business requires action + commit + operation_id with an SP full strategy hold or P0 set_domain_control grant. Confirm in P0 and when SP discovery requires it. auto_research uses area and enabled for a game preference only. set_system_restriction uses system_id and restricted from restriction_check. Use starbase_upgrade_platforms with starbase_id for all eligible defense platforms, after reviewing platform_upgrade. For starbase_construction and starbase_dismantle use shipyard military starbase_management=true. Supply starbase_id, category, construction_key and slot_index except for upgrade and platform. For platform use the quoted design ID as a decimal construction_key. Dismantle needs the installed key. Use get_government edicts=true for edict_add or edict_remove with edict_key. For market_trade or monthly_trade_add/update/remove read get_economy market=true. A monthly update without price clears the per-unit limit. auto_ship_design uses auto_generate boolean and may regenerate designs. policy uses group_key and option_key, hire_leader uses leader_id, cancel_queue/raise_queue/lower_queue use queue_item_id, tradition or ascension_perk use the exact action and tradition_key from choices, situation uses situation_id and approach_key. Use track_event_chain or pin_event_chain with chain_key and selected from get_situations(event_chains=true). Use get_leaders with leader_id and assignments=true for fleet, envoy and other post options. For fleet transfers include previous_fleet_id. Use a hired leader_id with assign_council(position_id), assign_governor(colony_id) or assign_general(army_id). For a transfer include previous_location_type and previous_location_id. To replace an incumbent include replace_leader_id. To vacate use unassign_council, unassign_governor or unassign_general with the exact incumbent and post ID. Check cooldown and read back both slots. Use the quoted community action and targets from contacts. A recorded ballot is separate from the outcome. P0 cast_vote needs its existing grant, resolution_id and vote.",
  set_empire_control_mode:"SP whole strategy requires full_control, scope=full_strategy, confirm=true and bound country_id. Native releases holds. Verify release_readback.confirmed. Never replay.",
  get_events:"P0 reads a current page for C only. Use decisions for options, diplomacy for offers, and wait_for_update for P0 changes.",
  execute_batch:"Up to 8 reads as queries=[{method,op?,params?,tag?,include?,content?}]. Use view=decision or records (JSON Lines), track=true. With a page token omit queries: since_view for changes or refresh_view for fresh facts, read_index selects one item. Continue with next_batch, or from_index=next_index and queries. P0 needs p0=true + country_id.",
  wait_for_update:"L0 读完本页传 next_wait，原输入重读未确认页。until_game_date 只等不调速。watch 选 domains、events、objects 或 thresholds，紧急事件保留。decision_limit 可随唤醒带回专项数据，include_content 可附定义。resync_required 先只读对账。"
};
// A compact operation must be able to reach every atomic value. For example,
// navigate.move and navigate.survey have completely different action enums.
// Apply defaults and the exact per-operation limits only after choosing op.
function discoveryType(variants:z.ZodTypeAny[]):z.ZodTypeAny {
  const types=[...new Set(variants.map(unwrapped))];
  if(types.length===1)return types[0];
  const enums=new Set<string>();
  for(const t of types){
    if(t instanceof z.ZodEnum)for(const key of t.options as string[])enums.add(key);
    else if(t instanceof z.ZodLiteral&&typeof t.value==="string")enums.add(t.value);
    else {enums.clear();break;}
  }
  if(enums.size)return z.enum([...enums] as [string,...string[]]);
  if(types.every(t=>t instanceof z.ZodNumber)){
    const numbers=types as z.ZodNumber[];
    const min=Math.min(...numbers.map(t=>t.minValue??-Infinity));
    const max=Math.max(...numbers.map(t=>t.maxValue??Infinity));
    let value=z.number();
    if(numbers.every(t=>t.isInt))value=value.int();
    if(Number.isFinite(min))value=value.min(min);
    if(Number.isFinite(max))value=value.max(max);
    return value;
  }
  if(types.every(t=>t instanceof z.ZodBoolean))return types[0];
  return z.union(types as [z.ZodTypeAny,z.ZodTypeAny,...z.ZodTypeAny[]]);
}
function schema(g:Group,entries:Entry[]){
  const variants=entries.map(e=>e.spec.inputSchema.shape as z.ZodRawShape);
  const op=z.enum(Object.keys(g.ops) as [string,...string[]]);
  const shape:z.ZodRawShape={op:g.name==="army"
    ?op.describe("recruit is a read-only options/quote query. No commit. Use ai_player_recruit_army to submit.")
    :op};
  for(const field of new Set(variants.flatMap(v=>Object.keys(v)))){
    const types=variants.map(v=>v[field]).filter(Boolean);
    const required=types.length===variants.length && types.every(s=>!s.isOptional());
    const type=discoveryType(types);
    const item=required?type:type.optional();
    if(field==="limit"&&g.name==="frontier")
      shape[field]=item.describe("For op=special use 1..16. Continue with next_offset, not a larger limit.");
    else if(field==="action"&&g.name==="fleet")
      shape[field]=item.describe("Required for op=check. To see the fleet or queue use op=list, fleet_id and detail=true without action.");
    else if((field==="p0"||field==="country_id")&&g.name==="designs")
      shape[field]=item.describe("Only for paired P0. Omit for a single-player observer.");
    else shape[field]=item;
  }
  return z.object(shape).strict();
}

export function modelLayer(server:McpServer,full:boolean,readOnly?:(name:string)=>void){
  const out=server as unknown as {registerTool(name:string,spec:Omit<Spec,"inputSchema">&{
    inputSchema:z.AnyZodObject|z.ZodEffects<z.AnyZodObject>},handler:Handler):unknown};
  const entries=new Map<string,Entry>();
  const target:Registry={registerTool(name,spec,handler){
    if(entries.has(name))throw Error("Duplicate atomic tool "+name);
    entries.set(name,{spec,handler});
  }};
  const routes=new Map<string,Route>();
  function publish(catalog:Record<string,unknown>){
    const used=new Set<string>(), visible:Record<string,unknown>[]=[];
    function add(name:string,spec:Spec,handler:Handler,methods:string[]){
      const read=spec.annotations.readOnlyHint;
      if(read)readOnly?.(name);
      let input=spec.inputSchema;
      // Scoped reads and batches already render their own projections. The
      // other endpoints can use the same wire presentation without allowing
      // a display parameter into a native command or its idempotency key.
      if(!Object.hasOwn(input.shape,"view")){
        const original=handler;
        input=input.extend({view:responseView});
        handler=async({view,...args},extra)=>receiptLayout(await original(args,extra),view);
      }
      // One shared explanation in MCP instructions. Keep the exact validator
      // (including its UTF-8 byte limit), and retain full hints in discover.
      const fields:z.ZodRawShape={};
      for(const [key,documented] of [["session_id",sessionId],["player_id",playerId]] as const){
        const original=input.shape[key];
        if(original===documented)fields[key]=identifier;
        else if(original instanceof z.ZodOptional&&original.unwrap()===documented)fields[key]=identifier.optional();
      }
      if(Object.keys(fields).length)input=input.extend(fields);
      const shape=input.shape;
      // On shared tools, country_id is a P0 argument. A single-player
      // binding always derives its actor from the bridge. Keep an object
      // shape on the Zod v3 refinement so SDK discovery can list all fields.
      const scoped=Object.hasOwn(shape,"p0")&&Object.hasOwn(shape,"country_id")
        ?Object.assign(input.refine(x=>x.country_id===undefined||x.p0===true||
            (!!x.session_id&&x.player_id==="p0-"+x.session_id),{
              path:["country_id"],message:"Omit country_id on a single-player binding."}),{shape})
        :input;
      out.registerTool(name,{...spec,inputSchema:scoped},handler);
      visible.push({name,methods,changes_state:!read,mp_supported:false,
        diagnostic_only:methods.every(k=>["get_session","get_connection","get_capabilities"].includes(k))});
    }
    if(!full)for(const group of groups){
      const name=prefix+group.name;
      const methods=Object.values(group.ops);
      const selected=methods.map(m=>{
        const original=prefix+m;
        const entry=entries.get(original);
        if(!entry || used.has(original) || entries.has(name))throw Error("Bad model mapping "+original);
        used.add(original);
        return entry;
      });
      const read=selected[0].spec.annotations.readOnlyHint;
      if(selected.some(e=>e.spec.annotations.readOnlyHint!==read)) throw Error("Mixed permissions "+name);
      const map=new Map(Object.entries(group.ops));
      for(const [op,m] of map)routes.set(prefix+m,{name,op});
      add(name,{description:group.description,inputSchema:schema(group,selected),
        annotations:{readOnlyHint:read,destructiveHint:selected.some(e=>e.spec.annotations.destructiveHint),openWorldHint:false}},
        async({op,...args},extra)=>{
          const method=map.get(String(op));
          const atom=method?entries.get(prefix+method):undefined;
          const parsed=atom?.spec.inputSchema.safeParse(args);
          if(!atom || !parsed?.success){
            const fields=parsed?.error?.issues.slice(0,6).map(e=>({path:e.path,code:e.code,
              ...(e.code==="unrecognized_keys"?{remove:e.keys.slice(0,12)}:{}),
              ...(e.code==="too_big"?{maximum:String(e.maximum),inclusive:e.inclusive}:{}),
              ...(e.code==="too_small"?{minimum:String(e.minimum),inclusive:e.inclusive}:{}),
              ...(e.code==="invalid_type"&&e.received==="undefined"?{required:true,expected:e.expected}:{}),
              ...(e.code==="invalid_enum_value"?{allowed:e.options.slice(0,32)}:{})}));
            const state=op==="state"&&["construction","research"].includes(group.name);
            const special=method==="get_special_expansion_options"&&fields?.some(e=>e.path[0]==="limit"||e.path[0]==="site_limit");
            const fleet=method==="get_military_action"&&args.action===undefined;
            const hint=special?"special 的 limit 和 site_limit 各为 1 至 16，均可省略。按 next_page 续读同一星系的其余位置。":
              fleet?"查看舰队或工程船用 op=list、fleet_id、detail=true。check 只校验具体军事动作，必须传 action。已发订单用 ai_player_control(op=state,operation_id) 查原单。":
              state&&args.p0!==true?"单人 state 仅传 session_id 和 player_id。查原单用 ai_player_control(op=state,session_id,player_id,operation_id)。":undefined;
            const value={status:"invalid_request",result_scope:"unknown",data:{op,method,reason:"operation_fields_mismatch",submitted:false,fields,hint,
              discover:{method:group.name,op},
              ...(method==="update_ship_design"&&args.expected_version===undefined?
                {revision_hint:"修订需要当前版本。仅另存退役底稿时，先核实 save_as_candidate 并校验草案，使用 op=create，不带 expected_version 或 revision_mode。"}:{}),
              ...(special?{limit_range:{min:1,max:16},suggested_limit:16}:{}),
              ...(fleet?{required:["fleet_id","action"],status_read:{tool:name,op:"list",fleet_id:args.fleet_id,detail:true}}:{}),
              mp_supported:false}};
            return {isError:true,content:[{type:"text",text:JSON.stringify(value)}],structuredContent:value};
          }
          return atom.handler(parsed.data,extra);
        },methods);
    }
    for(const [name,{spec,handler}] of entries){
      if(!full && !name.startsWith(prefix)){
        routes.set(name,routes.get(prefix+name)??{name:prefix+name});
        continue;
      }
      if(used.has(name))continue;
      const method=name.replace(/^ai_player_/,"");
      // Full mode also exposes the historical unprefixed construction names.
      // Reuse the entire registered route so new filters, menus and validation
      // cannot drift between an alias and the prefixed method.
      const alias=full&&!name.startsWith(prefix)?entries.get(prefix+name):undefined;
      if(alias)add(name,alias.spec,alias.handler,[method]);
      else add(name,full?spec:{...spec,description:summaries[method]??spec.description},handler,[method]);
    }
    Object.assign(catalog,{tool_mode:full?"full":"compact",compatibility_count:entries.size,
      internal_method_count:[...entries.keys()].filter(n=>n.startsWith(prefix)).length});
    if(!full)Object.assign(catalog,{mcp_tool_count:visible.length,mcp_tools:visible});
  }
  return {target:target as unknown as McpServer,publish,routes};
}
