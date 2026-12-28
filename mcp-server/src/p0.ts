import {z} from "zod";
import {groupedRoute} from "./model-layer.js";
import {readL2,spyAssets,resolutionFavors} from "./l2.js";
import {missionMethods,missionError,eventReads,queueMissions,unsupportedVariant,isEmpireSetting} from "./p0-business.js";
import {additionalFields,actionDefinition,actions as playerActions} from "./player-actions.js";
import {setTimeout as wait} from "node:timers/promises";
import {gameDay, deadlineEvidence, nativeClockStalled, type DeadlineCause} from "./l0-delivery.js";
import type {P0Scope,WaitInput} from "./continuity.js";
import {WaitWatch,WatchMemory} from "./wait-watch.js";
import type {LiteRuntime} from "./lite.js";
import {PipeError, type PipeClient} from "./pipe-client.js";
import {buildId, objectId, type RequestArguments, type Response} from "./protocol.js";

type Fields=Record<string,unknown>;
const row=(x:unknown):x is Fields=>!!x&&typeof x==="object"&&!Array.isArray(x);
const controls=new Set(["set_construction_mode","release_construction_control","set_research_mode","release_research_control"]);
const writes=new Set([...controls,...missionMethods,"queue_construction","set_research"]);
const queries=new Set(["get_changes","get_identity","get_control_state","get_construction_control_state","get_research_control_state"]);
const paired=new Set(["get_planets","get_colonies","get_planet_build_options","get_research","get_status"]);
// Same read-only surface as native_session. P0 aliases never route writes or
// control-ledger queries to the paired-read identity.
export const p0Reads=new Set([...paired,"get_events","get_wars","get_armies","get_fleets","get_economy","get_species",
  "get_government","get_traditions","get_leaders","get_diplomacy","get_galaxy","get_expansion","get_situations",
  "get_ship_designs","validate_ship_design","get_star_systems","get_army_recruit_options","get_invasion_options","get_ship_design_options",
  "get_colonization_options","get_colony_ship_build_options","get_military_ship_build_options","get_special_expansion_options",
  "get_diplomatic_actions","get_diplomatic_offers","get_claim","get_war_options","get_military_action"]);
const releaseId=(p:Fields)=>{
  if(typeof p.release_operation_id==="string"&&p.release_operation_id)return p.release_operation_id;
  const h=String(p.hold_operation_id??"");
  return h.endsWith(".hold")&&h.length<=61?h.slice(0,-5)+".release":h.length<=56?h+".release":
    "handover.v"+String(p.control_version)+"."+h.slice(0,38);
};
const orderKeys=["hold","tech","build","release"];
function recipeRelease(saved?:string){
  try{
    const x=JSON.parse(saved??"null");
    return x?.[0]==="release_construction_control"&&x[2]==="acceptance";
  }catch{return false;}
}
function recipeGrant(saved?:string){
  try{
    const x=JSON.parse(saved??"null");
    if(x?.[0]==="set_construction_mode"&&x[2]==="acceptance"&&typeof x[3]==="boolean")
      return {replace:x[3],requireBusy:x[4]===true,params:Object.fromEntries(x[1]) as Fields};
  }catch{}
}

const domainNames=z.array(z.enum(["construction","research"])).min(1).max(2);
const yes=z.literal(true).optional();
const scopeFields={p0:yes,country_id:objectId.optional()};
export const domainActions={
  starbase_upgrade_platforms:["starbase_id"],
  starbase_construction:["starbase_id","category","construction_key"],
  starbase_dismantle:["starbase_id","category","construction_key","slot_index"],
  set_species_right:["species_id","right_group","right_key"],
  set_default_species_right:["right_group","right_key"],reset_species_rights:[],set_default_species:["species_id"],begin_uplifting:["species_id"],
  set_colony_designation:["colony_id","designation_key"],clear_colony_designation:["colony_id"],
  ascend_colony:["colony_id"],resettle_pop:["colony_id","pop_group_id","target_colony_id"],
  set_job_limit:["colony_id","job_id","workforce_limit_raw"],set_automated_job_limit:["colony_id","job_id","workforce_limit_raw"],
  set_favorite_job:["colony_id","job_id","favorite"],
  toggle_building:["colony_id","building_id","building_enabled"],destroy_building:["colony_id","building_id"],
  downgrade_building:["colony_id","building_id"],destroy_district:["colony_id","district_id"],enact_decision:["colony_id","decision_key"],
  market_trade:["resource_key","trade_side","multiplier"],monthly_trade_add:["resource_key","trade_side","amount"],
  monthly_trade_update:["trade_id","amount"],monthly_trade_remove:["trade_id"],
  edict_add:["edict_key"],edict_remove:["edict_key"],auto_ship_design:["auto_generate"],cast_vote:["resolution_id","vote"],policy:["group_key","option_key"],hire_leader:["leader_id"],
  unassign_governor:["leader_id","colony_id"],unassign_general:["leader_id","army_id"],unassign_council:["leader_id","position_id"],
  assign_council:["leader_id","position_id"],assign_governor:["leader_id","colony_id"],assign_general:["leader_id","army_id"],
  cancel_queue:["queue_item_id"],raise_queue:["queue_item_id"],lower_queue:["queue_item_id"],
  tradition:["tradition_key"],ascension_perk:["tradition_key"],situation:["situation_id","approach_key"],
  choose_leader_trait:playerActions.choose_leader_trait.required,
  dismiss_leader:playerActions.dismiss_leader.required,
  assign_fleet_leader:playerActions.assign_fleet_leader.required,
  unassign_fleet_leader:playerActions.unassign_fleet_leader.required,
  retrofit_fleet_template:playerActions.retrofit_fleet_template.required,
  set_galactic_focus:playerActions.set_galactic_focus.required,
  propose_resolution:playerActions.propose_resolution.required,
  support_proposed_resolution:playerActions.support_proposed_resolution.required,
  oppose_proposed_resolution:playerActions.oppose_proposed_resolution.required,
  remove_support_for_proposed_resolution:playerActions.remove_support_for_proposed_resolution.required,
  withdraw_proposed_resolution:playerActions.withdraw_proposed_resolution.required,
  propose_emergency_measure:playerActions.propose_emergency_measure.required,
  veto_resolution:playerActions.veto_resolution.required,
  freeze_proposed_resolution:playerActions.freeze_proposed_resolution.required,
  end_senate_session:playerActions.end_senate_session.required,
  join_community:playerActions.join_community.required,
  leave_community:playerActions.leave_community.required,
  borrow_diplo_weight_for_resolution:playerActions.borrow_diplo_weight_for_resolution.required,
  start_spy_operation:playerActions.start_spy_operation.required,
  cancel_spy_operation:playerActions.cancel_spy_operation.required,
  set_spy_operation_auto_accept:playerActions.set_spy_operation_auto_accept.required,
  assign_envoy:playerActions.assign_envoy.required,
  recall_envoy:playerActions.recall_envoy.required,
  change_envoy_task:playerActions.change_envoy_task.required,
  set_autopick_leader_traits:playerActions.set_autopick_leader_traits.required,
  start_special_project:playerActions.start_special_project.required,
  activate_astral_action:playerActions.activate_astral_action.required,
  activate_artifact_action:playerActions.activate_artifact_action.required,
  shroud_delve:playerActions.shroud_delve.required,
  select_active_tenet:playerActions.select_active_tenet.required,
  reroll_tenets:playerActions.reroll_tenets.required,
  ideology_action:playerActions.ideology_action.required,
  cancel_ideology_action:playerActions.cancel_ideology_action.required,
  track_event_chain:playerActions.track_event_chain.required,
  pin_event_chain:playerActions.pin_event_chain.required,
  activate_relic:playerActions.activate_relic.required,
  assign_first_contact:playerActions.assign_first_contact.required,
  start_terraforming:playerActions.start_terraforming.required,
  cancel_terraforming:playerActions.cancel_terraforming.required,
  set_council_agenda:playerActions.set_council_agenda.required,
  finish_council_agenda:playerActions.finish_council_agenda.required,
  finish_council_agenda_early:playerActions.finish_council_agenda_early.required,
  set_army_deploy_in_orbit:playerActions.set_army_deploy_in_orbit.required,
  set_army_builder_inclusion:playerActions.set_army_builder_inclusion.required,
  delete_ship_design:playerActions.delete_ship_design.required,
  create_species_template:playerActions.create_species_template.required,
  modify_species_template:playerActions.modify_species_template.required,
  apply_species_template:playerActions.apply_species_template.required,
  delete_species_template:playerActions.delete_species_template.required,
  reform_government_civics:playerActions.reform_government_civics.required,
  set_system_restriction:playerActions.set_system_restriction.required,
  auto_research:playerActions.auto_research.required,
  // JSON Schema references the first use of each shared validator. Append
  // new fields so existing clients keep their construction_key reference.
  ...additionalFields
} as const;
const postFields=["replace_leader_id","previous_location_type","previous_location_id"];
const civicFields=playerActions.reform_government_civics.optional;
const actionFields=[...new Set<string>([...Object.values(domainActions).flat(),"all_species","price","currency_key","project_key","link_index","target_planet_class",...postFields,...civicFields,...playerActions.create_species_template.optional,...playerActions.apply_species_template.optional,...playerActions.assign_envoy.optional,...playerActions.assign_fleet_leader.optional,
  "ship_category_key","designation_key",...playerActions.delete_ship_design.optional,...playerActions.activate_astral_action.optional,...playerActions.reroll_tenets.optional])];
const scriptKey=z.string().min(1).max(256).refine(k=>!k.includes("\0")&&Buffer.byteLength(k)<=256);
const automationKeys=z.array(z.string().regex(/^[^,\s/\0]+(?:\/[^,\s/\0]+)?$/u)
  .refine(k=>Buffer.byteLength(k)<=4096)).max(100).refine(keys=>{
    const seen=new Set<string>();
    for(const key of keys){
      const slash=key.indexOf("/");
      if(seen.has(key)||slash>=0&&!seen.has(key.slice(0,slash)))return false;
      seen.add(key);
    }
    return true;
  },"Use each fleet default once, with the parent key before its subkeys.");
function checkDomainAction(args:Fields){
  if(args.p0!==true&&args.action===undefined){
    if(args.commit!==undefined||actionFields.some(k=>k!=="enabled"&&args[k]!==undefined))return "domain_action_fields_mismatch";
    if(!args.domain||typeof args.enabled!=="boolean")return "singleplayer_domain_and_enabled_required";
    return;
  }
  const special=actionDefinition("set_domain_control",args);
  if(special?.singlePlayerOnly&&(args.p0===true||String(args.player_id).startsWith("p0-")))return "native_action_requires_singleplayer";
  if(args.p0!==true&&(!args.session_id||!args.player_id||String(args.player_id).startsWith("p0-")||
      (!special?.soloCommit&&args.confirm!==true)||typeof args.operation_id!=="string"))
    return "singleplayer_full_strategy_confirmation_and_id_required";
  if(args.domain!==undefined||(args.enabled!==undefined&&!special?.required.includes("enabled"))||args.commit!==true||
     typeof args.action!=="string"||!Object.hasOwn(domainActions,args.action))return "p0_domain_action_required";
  const required:readonly string[]=domainActions[args.action as keyof typeof domainActions];
  if((args.plural!==undefined||args.adjective!==undefined)&&args.name===undefined)return "species_name_required";
  const newSlot=args.action==="starbase_construction"&&args.category!=="upgrade"&&args.category!=="platform";
  if(args.action==="starbase_dismantle"&&(args.category==="upgrade"||args.category==="platform"))return "dismantle_requires_module_or_building";
  if(newSlot&&args.slot_index===undefined)return "starbase_slot_index_required";
  const limitAllowed=args.action==="monthly_trade_add"||args.action==="monthly_trade_update";
  const reset=args.action==="reset_species_rights";
  if(reset&&((args.species_id!==undefined)===(args.all_species===true)))return "choose_species_id_or_all_species";
  const terraform=args.action==="start_terraforming";
  const civic=args.action==="reform_government_civics";
  if(civic&&args.authority_key===undefined&&!civicFields.some(k=>Array.isArray(args[k])&&(args[k] as unknown[]).length>0))return "civic_draft_requires_changes";
  if(!civic&&special?.anyOf&&!special.anyOf.some(key=>args[key]!==undefined))return "terraforming_link_or_class_required";
  if(args.action==="change_envoy_task"&& !["galactic_community","strengthen_imperial_authority","undermine_imperial_authority"].includes(String(args.task)))
    return "envoy_task_requires_community_post";
  if(args.action==="assign_fleet_leader"){
    if(args.leader_id!==undefined&&args.replace_leader_id===args.leader_id)return "cannot_replace_same_leader";
    if(args.fleet_id!==undefined&&args.fleet_id===args.previous_fleet_id)return "source_and_target_fleet_must_differ";
  }
  if(args.action==="propose_resolution"&&args.target_country_id!==undefined&&args.ideology_id!==undefined)
    return "choose_one_resolution_target";
  if(args.action==="assign_envoy"){
    const spy=args.task==="spy_network",patron=args.task==="patron_attunement";
    if(spy!==(args.target_country_id!==undefined)||patron!==(args.patron_relation_id!==undefined)||
       patron!==(args.slot_index!==undefined)||(patron&&Number(args.slot_index)>255))return "envoy_post_fields_mismatch";
    if(args.leader_id!==undefined&&args.replace_leader_id===args.leader_id)return "cannot_replace_same_leader";
  }
  const appointment=["assign_governor","assign_general","assign_council"].includes(args.action);
  if(appointment){
    if((args.previous_location_id!==undefined)!==(args.previous_location_type!==undefined))return "previous_post_type_and_id_required";
    if(args.previous_location_type!==undefined&&(args.action==="assign_council"?args.previous_location_type!==9:
        args.previous_location_type!==1&&args.previous_location_type!==3))return "assignment_slot_mismatch";
    if(args.replace_leader_id===args.leader_id&&args.leader_id!==undefined)return "cannot_replace_same_leader";
  }
  const exactTrade=args.action==="monthly_trade_update"||args.action==="monthly_trade_remove";
  if(actionFields.some(k=>!(exactTrade&&(k==="resource_key"||k==="trade_side"||k==="currency_key"))&&!(reset&&(k==="species_id"||k==="all_species"))&&!(k==="slot_index"&&newSlot)&&!(k==="price"&&limitAllowed)&&!(k==="project_key"&&args.action==="start_special_project")&&
       !(terraform&&(k==="link_index"||k==="target_planet_class"))&&
       !special?.optional?.includes(k)&&
      !(appointment&&postFields.includes(k))&&required.includes(k)!==(args[k]!==undefined)))return "domain_action_fields_mismatch";
}


// Shared by compact groups, full names, compatibility aliases and the
// acceptance runner. Extra fields are never forwarded into SP actions.
export function p0Input(method:string,base:z.AnyZodObject,token:z.ZodTypeAny){
  if(method==="get_military_ship_build_options")
    base=base.extend({starbase_management:z.literal(true).optional(),system_id:objectId.optional(),
      category:z.enum(["module","building","upgrade","platform","build_queue","shipyard_queue"]).optional(),
      construction_key:scriptKey.optional(),slot_index:z.number().int().min(0).max(65535).optional()});
  if(method==="get_military_ship_build_options"||method==="build_military_ship")
    base=base.extend({ship_role:z.enum(["science","constructor","military_special","cultural_envoy"]).optional()
      .describe("Omit for ordinary military. For special military use military_special. In P0, science, constructor and cultural_envoy require build_civilian_ship and build_military_ship grants.")});
  if(eventReads.has(method)||p0Reads.has(method))return base.extend(scopeFields);
  if(method==="get_identity")return base.extend(scopeFields);
  if(method==="get_changes")return base.extend({...scopeFields,event_cursor:z.number().int().min(0).max(Number.MAX_SAFE_INTEGER).optional()
    .describe("P0 only. Supply the same L0 event_cursor paired with after_revision. This read never advances confirmation.")});
  if(queries.has(method))return base.extend({...scopeFields,operation_id:token});
  if(!writes.has(method))return base;
  const shape:z.ZodRawShape={...scopeFields,confirm:yes,expected_control_version:objectId.optional(),
    expected_world_id:z.string().regex(/^[A-Za-z0-9_.:-]{1,128}$/).optional()};
  if(controls.has(method))shape.domains=domainNames.optional();
  if(method==="queue_construction"){
    shape.construction_type=z.enum(["district","replace_district","building","zone","upgrade_building","replace_building","repair_building","clear_deposit_blocker"]).describe("For a blocker use planet_id and deposit_id from the clearing option. Other types use construction_key and the selected slot where applicable.");
    shape.construction_key=base.shape.construction_key.optional();
    shape.deposit_id=objectId.optional().describe("For clear_deposit_blocker, the actual deposit instance from construction options.");
    shape.district_id=objectId.optional().describe("Owned district to lose one level in a replace_district order.");
    shape.zone_slot_id=objectId.optional().describe("Full zone_slot_id from a zone option. Use instead of zone_id.");
    shape.building_id=objectId.optional();
    shape.queue_another=yes.describe("Single-player only. Use with a fresh operation_id for another ordinary district level or building of the same type.");
    shape.commit=yes.describe("Required for zone, replace_district and edits to existing buildings. Omit for district, building and clear_deposit_blocker. P0 always requires confirm=true and operation_id.");
  }
  if(method==="set_domain_control"){
    shape.domain=base.shape.domain.optional();
    const actions=Object.keys(domainActions) as [keyof typeof domainActions,...(keyof typeof domainActions)[]];
    shape.action=z.enum(actions).optional().describe("Use commit=true and operation_id. Legacy actions also use confirm=true. Omit domain. Use enabled only for actions requiring a boolean setting.");
    shape.commit=yes;
    for(const name of actionFields)shape[name]=name==="add_civics"||name==="remove_civics"?z.array(scriptKey).max(128).optional():
      name==="favors"?resolutionFavors:
      name==="asset_ids"?spyAssets:
      name==="enabled"?base.shape.enabled.optional().describe("Domain flag or target boolean setting, as listed for this action."):
      name==="area"?z.enum(["physics","society","engineering"]).optional().describe("Exactly one research area for auto_research."):
      name==="auto_accept"?z.boolean().optional().describe("Whether this spy operation should automatically handle its events."):
      name==="restricted"?z.boolean().optional().describe("For set_system_restriction set the absolute target on a known system_id. Recheck restricted_by_empire. Existing fleet routes may not change."):
      name==="trait_keys"?z.array(scriptKey).max(128).optional().describe("Complete ordered trait keys. Omit to inherit."):
      name==="colony_ids"?z.array(objectId).min(1).max(256).optional().describe("Exact owned colonies. Omit to apply to eligible source populations across the empire."):
      name==="queue_mode"?z.enum(["append","replace"]).optional():
      name==="automation_group"?z.number().int().min(-2).max(255).optional()
        .describe("Use the native automation_group of an owned fleet. This changes empire defaults for the group."):
      name==="automation_keys"?automationKeys.optional()
        .describe("Complete set from automation_key_options. Include each parent before key/subkey. [] clears custom defaults. Dispatch separately with order_survey."):
      name==="active_accord"?z.number().int().min(0).max(2147483646).optional():
      name==="calling_key"?scriptKey.optional().describe("Current Shroud patron calling from get_government(civic_targets=true). Rejecting changes this objective."):
      name==="completion_id"?objectId.optional().describe("From patron_relations[].next_completion. Acknowledges that completed calling, without discarding the current objective."):
      name==="heir"?z.boolean().optional():
      name==="male"||name==="female"?scriptKey.optional():
      name==="stance"?z.union([z.literal(0),z.literal(1)]).optional():
      name==="bombardment_stance"?scriptKey.optional().describe("Choose a key from the fleet's bombardment_options. This changes its orbital stance only."):
      name==="name"?scriptKey.optional().describe("New name or template name."):
      name==="task"?z.enum(["spy_network","patron_attunement","galactic_community","federation",
        "strengthen_imperial_authority","undermine_imperial_authority"]).optional():
      name==="category"?z.enum(["module","building","upgrade","platform"]).optional():
      name==="tenet_slot"?z.number().int().min(0).max(1023).optional().describe("Use the zero-based slot on the current tenets page."):
      name==="tenet_index"?z.number().int().min(1).max(1024).optional().describe("Use the offered one-based tier for that slot."):
      name==="initial_draw"?z.literal(true).optional().describe("Only for the initial draw offered by an empty tenet slot. Omit for a paid reroll."):
      name==="expected_version"?z.string().min(1).max(96).optional().describe("Optional pre-submit layout check for delete_ship_design, from the same bound session."):
      name==="all_species"?z.literal(true).optional().describe("Reset individual species overrides to the empire defaults. Omit species_id."):
      name==="chain_key"?scriptKey.optional().describe("Use get_situations(event_chains=true). Set selected to the requested tracking or pin state."):
      name==="slot_index"||name==="link_index"?z.number().int().min(0).max(65535).optional():
      name==="previous_location_type"?z.union([z.literal(0),z.literal(1),z.literal(3),z.literal(9)]).optional()
      .describe("Existing source post: 1 governor, 3 general, 9 council. Include previous_location_id. For an empty post omit both or use 0 alone."):
      name==="previous_location_id"?objectId.optional().describe("Existing source colony_id, army_id or position_id. Pair with previous_location_type."):
      name==="replace_leader_id"?objectId.optional().describe("Exact incumbent of an occupied destination. Omit for an empty post."):
      name.endsWith("_id")?objectId.optional():
      name==="trade_side"?z.enum(["buy","sell"]).optional():
      name==="price"?z.number().int().min(0).max(2147483647).optional().describe("Monthly per-unit limit. Zero or omitted means no limit, including updates."):
      name==="multiplier"||name==="amount"?z.number().int().positive().max(2147483647).optional():
      name==="workforce_limit_raw"?z.number().int().min(0).max(Number.MAX_SAFE_INTEGER).optional().describe("Absolute job limit. 100000 = 1. Use maximum from get_planets management jobs."):
      name==="autopick"||name==="favorite"||name==="building_enabled"||name==="auto_generate"||name==="selected"?z.boolean().optional():name==="vote"?z.enum(["support","oppose","abstain"]).optional():scriptKey.optional();
  }
  if(method==="set_construction_mode"||method==="release_construction_control")
    shape.scope=z.literal("full_strategy").optional().describe("Whole-empire control of AI C or matching release. Persistent control defaults to all shared business capabilities.");
  if(method==="set_research")
    shape.expected_current_tech_key=base.shape.tech_key.optional().describe("Current ordinary technology key for cancellation or replacement in SP or P0. The original slot must still match before cancellation.");
  if(method==="set_construction_mode"){
    shape.p0_accept=yes.describe("One isolated Host test. Require scope=full_strategy, confirmed_roster and a 1-48 character prefix. Wait for research confirmation before construction, then release and observe two common turns before sealing. Resume with the original prefix and approvals. Omit for ongoing control.");
    shape.granted_methods=z.array(z.string().regex(/^[a-z_]{1,64}$/)).min(1).max(64).optional()
      .describe("Optional restriction for persistent full_strategy. Omit for all jointly supported methods and subpermissions. Use war_invitation with respond_diplomatic_offer, cast_vote with set_domain_control, zone, replace_district or upgrade_building with queue_construction, research_anomaly / auto_survey with order_survey or build_civilian_ship with build_military_ship. Fleet queue edits, including set_domain_control with queue_mode, require the method plus append_fleet_orders or replace_fleet_orders for that mode.");
    shape.require_busy=yes.describe("Only for one-shot acceptance with explicit replacement. Never substitute idle research.");
    shape.replace_current=z.boolean().optional();
    shape.cancel_confirm=z.boolean().optional();
    shape.confirmed_roster=z.object({a:objectId,b:objectId,c:objectId}).strict().optional()
      .describe("Confirm Host A, Peer B and independent AI C from this pairing. Human ID 0 is valid.");
  }
  if(method==="release_construction_control"||method==="release_research_control")
    shape.seal_after_release=z.boolean().optional().describe("Legacy Exchange only. Automatic Steam rounds always retain the channel and archive this control separately.");
  return base.extend(shape);
}

export function p0Invalid(method:string,args:Fields){
  const cancelOnly=method==="set_research"&&args.action==="cancel";
  if(method==="set_research"){
    if(cancelOnly){
      if(typeof args.expected_current_tech_key!=="string"||typeof args.operation_id!=="string"||
         (args.p0===true&&Buffer.byteLength(args.expected_current_tech_key)>256)||
         ["tech_key","replace_current","cancel_confirm","force"].some(k=>args[k]!==undefined))
        return "exact_ordinary_research_cancellation_required";
    }else if(args.tech_key===undefined)return "research_tech_key_required";
  }
  if(method==="queue_construction"){
    if(args.queue_another!==undefined&&(args.p0===true||String(args.player_id).startsWith("p0-")||
       !["district","building"].includes(String(args.construction_type))||typeof args.operation_id!=="string"))
      return "additional_copy_requires_sp_district_or_new_building_and_operation_id";
    const blocker=args.construction_type==="clear_deposit_blocker";
    if(blocker&&args.deposit_id===undefined)return "clear_deposit_blocker_requires_deposit_id_from_get_planet_build_options";
    if(blocker?(args.zone_id!==undefined||args.commit!==undefined):args.deposit_id!==undefined)
      return "clear_deposit_blocker_fields_mismatch";
    if(!blocker&&args.construction_key===undefined)return "construction_key_required";
    const zoning=args.construction_type==="zone",replacing=args.construction_type==="replace_district";
    if(replacing?(args.district_id===undefined||args.zone_id!==undefined||args.building_id!==undefined||args.commit!==true||typeof args.operation_id!=="string"):args.district_id!==undefined)return "replacement_district_fields_mismatch";
    if(zoning?(args.zone_slot_id===undefined||args.zone_id!==undefined||args.building_id!==undefined||args.commit!==true||typeof args.operation_id!=="string"):args.zone_slot_id!==undefined)return "zone_slot_fields_mismatch";
    const upgrading=["upgrade_building","replace_building","repair_building"].includes(String(args.construction_type));
    if(zoning||replacing?false:upgrading?(args.building_id===undefined||args.zone_id===undefined||args.commit!==true||typeof args.operation_id!=="string"):
       (args.building_id!==undefined||args.commit!==undefined))return "upgrade_building_fields_mismatch";
  }
  if(method==="set_domain_control"){
    const invalid=checkDomainAction(args);
    if(invalid)return invalid;
  }
  if(p0Reads.has(method)){
    if(args.p0!==true&&args.country_id===undefined)return;
    if(!args.session_id||args.player_id!=="p0-"+args.session_id)return "p0_scope_required";
    return;
  }
  if(!queries.has(method)&&!writes.has(method)&&!eventReads.has(method))return;
  if(args.require_busy&&(!args.p0_accept||!args.replace_current||!args.cancel_confirm))
    return "busy_slot_requires_explicit_acceptance_replacement";
  if(args.granted_methods!==undefined){
    const allowed=args.granted_methods;
    if(method!=="set_construction_mode"||args.p0!==true||args.scope!=="full_strategy"||args.p0_accept||!Array.isArray(allowed)||
       new Set(allowed).size!==allowed.length||allowed.some(m=>m==="append_fleet_orders"||m==="replace_fleet_orders"?!allowed.some(v=>v==="set_domain_control"||queueMissions.has(v)):
         m==="war_invitation"?!allowed.includes("respond_diplomatic_offer"):
         m==="cast_vote"?!allowed.includes("set_domain_control"):
         m==="build_civilian_ship"?!allowed.includes("build_military_ship"):
         (m==="replace_district"||m==="zone"||m==="upgrade_building"||m==="replace_building"||m==="repair_building")?!allowed.includes("queue_construction"):
         (m==="research_anomaly"||m==="auto_survey")?!allowed.includes("order_survey"):!writes.has(m)||controls.has(m)))
      return "invalid_business_grant";
  }
  if(args.confirmed_roster!==undefined){
    const r=args.confirmed_roster;
    if(args.scope!=="full_strategy"||!row(r)||r.c!==args.country_id||new Set([r.a,r.b,r.c]).size!==3)
      return "p0_confirmation_mismatch";
  }
  if(method==="set_construction_mode"&&!args.p0_accept&&
     (args.replace_current!==undefined||args.cancel_confirm!==undefined))return "replacement_requires_acceptance_or_research_order";
  if(args.p0!==true){
    if(method==="get_changes"&&args.event_cursor!==undefined)return "p0_cursor_requires_scope";
    if(method==="set_research"&&!cancelOnly&&args.expected_current_tech_key!==undefined){
      if(args.replace_current!==true||args.cancel_confirm!==true)return "replacement_requires_both_confirmations";
      if(args.expected_current_tech_key===args.tech_key)return "same_technology";
    }
    if((args.confirm!==undefined&&method!=="set_research"&&method!=="queue_construction"&&
         !(method==="set_domain_control"&&args.action!==undefined))||
       ["country_id","domains","scope","p0_accept","seal_after_release",
        "expected_world_id","expected_control_version"].some(k=>args[k]!==undefined)||
       (queries.has(method)&&method!=="get_control_state"&&args.operation_id!==undefined))return "p0_required";
    return;
  }
  if(!args.session_id||args.player_id!=="p0-"+args.session_id||args.country_id===undefined)return "p0_scope_required";
  if(queries.has(method)||eventReads.has(method)){
    if(args.operation_id&&args.inspect_method)return "choose_original_or_inspect";
    return;
  }
  if(args.confirm!==true||typeof args.operation_id!=="string")return "p0_explicit_confirmation_and_id_required";
  if(cancelOnly)return;
  if(missionMethods.has(method))return missionError(method,args);
  if((args.replace_current===true)!==(args.cancel_confirm===true))return "replacement_requires_both_confirmations";
  if(args.expected_current_tech_key!==undefined&&args.replace_current!==true)return "old_tech_only_for_replacement";
  if(args.expected_current_tech_key!==undefined&&args.expected_current_tech_key===args.tech_key)return "same_technology";
  if(controls.has(method)){
    const construction=method.includes("construction");
    const whole=args.scope==="full_strategy";
    const domains=args.domains??(whole?["construction","research"]:[construction?"construction":"research"]);
    if(!Array.isArray(domains)||new Set(domains).size!==domains.length||
       (construction?!domains.includes("construction"):domains.length!==1||domains[0]!=="research")||
       (construction?args.planet_id:args.area)!=="all"||
       (method.startsWith("set_")&&args.mode!=="manual_hold"))return "p0_domain_or_mode_invalid";
    if(whole&&(domains.length!==2||method==="set_construction_mode"&&!args.confirmed_roster))
      return "full_strategy_requires_both_domains_and_host_roster";
    if(args.p0_accept&&(!whole||args.operation_id.length>48))return "p0_accept_full_strategy_and_short_id_required";
  }
}

function validReply(r:Response,s:P0Scope,preflight:Fields){
  const p=r.data.p0;
  return r.session_id===s.session_id&&r.player_id===s.player_id&&r.country_id===s.country_id&&
    r.data.build_id===buildId&&r.data.experiment==="p0"&&r.data.is_multiplayer===true&&
    row(p)&&p.world_id===s.world_id&&p.country_id===s.country_id&&p.player_id===s.player_id&&
    p.role==="host"&&p.owner_verified===true&&p.members_verified===true&&p.world_verified===true&&p.ai_verified===true&&
    p.a===preflight.a&&p.b===preflight.b&&p.c===s.country_id;
}

// Shared by menu projection and the actual Host preflight. Null is the
// original single-domain hold, never a substitute for a strategic grant.
export function businessGrantIssue(method:string,params:Fields,granted:unknown){
  if(isEmpireSetting(method,params.action)&&!Array.isArray(granted))return "outside_granted_methods";
  if(method==="set_domain_control"&&actionDefinition(method,params)?.required.includes("queue_mode")){
    // Menu seeds can omit the mode. Concrete requests also pass the action schema.
    if(!Array.isArray(granted)||!granted.includes(method)||params.append_queue!==undefined||params.replace_current!==undefined||
      !((params.queue_mode===undefined||params.queue_mode==="append")&&granted.includes("append_fleet_orders")||
        (params.queue_mode===undefined||params.queue_mode==="replace")&&granted.includes("replace_fleet_orders")))
      return "fleet_queue_mode_not_granted";
  }
  const fleetGrant=queueMissions.has(method)?
    (params.append_queue===true?"append_fleet_orders":(params.replace_current===true||
      ((method==="order_build_special_expansion"||method==="order_fleet_move")&&params.action==="cancel"))?"replace_fleet_orders":undefined):undefined;
  return fleetGrant&&(!Array.isArray(granted)||!granted.includes(fleetGrant)||
      !granted.includes(method))?"fleet_queue_mode_not_granted":
    method==="respond_diplomatic_offer"&&params.war_invitation===true&&(!Array.isArray(granted)||
      !granted.includes(method)||!granted.includes("war_invitation"))?"war_invitation_not_granted":
    params.action==="cast_vote"&&(!Array.isArray(granted)||
      !granted.includes("cast_vote"))?"vote_not_granted":
    method==="build_military_ship"&&params.ship_role!==undefined&&params.ship_role!=="military_special"&&(!Array.isArray(granted)||
      !granted.includes("build_civilian_ship"))?"civilian_ship_not_granted":
    params.action==="auto_survey"&&(!Array.isArray(granted)||
      !granted.includes("auto_survey"))?"auto_survey_not_granted":
    params.action==="research_anomaly"&&(!Array.isArray(granted)||
      !granted.includes("research_anomaly"))?"anomaly_not_granted":
    ["replace_district","zone","upgrade_building","replace_building","repair_building"].includes(String(params.construction_type))&&(!Array.isArray(granted)||
      !granted.includes(params.construction_type))?(params.construction_type==="replace_district"?"district_replacement_not_granted":params.construction_type==="zone"?"zone_not_granted":"upgrade_not_granted"):
    Array.isArray(granted)&&!granted.includes(method)?"outside_granted_methods":undefined;
}

export class P0 {
  constructor(private bridge:PipeClient,private lite:LiteRuntime,private full=false){}
  private op(op:string){return this.full?{}:{op};}
  private get holdTool(){return this.full?"ai_player_set_construction_mode":"ai_player_construction_control";}
  private get releaseTool(){return this.full?"ai_player_release_construction_control":"ai_player_construction_control";}
  private get queryTool(){return this.full?"ai_player_get_control_state":"ai_player_control";}
  private async preflight(args:RequestArguments,world?:string){
    const epoch=this.lite.version;
    const session=await this.bridge.request("get_session",{signal:args.signal,parameters:{},changesState:false,deadline:args.deadline});
    const p=session.data.p0;
    if(!args.changesState&&args.parameters?.country_id===undefined&&row(p))
      args={...args,parameters:{...args.parameters,country_id:p.country_id}};
    const scope=this.lite.enterP0(epoch,session,args,world);
    return {scope,p:session.data.p0 as Fields,epoch:this.lite.version};
  }
  async pairedRead(method:string,args:RequestArguments,world?:string){
    if(!p0Reads.has(method)||args.changesState)throw new PipeError("invalid_request","paired read only");
    const {scope,epoch,p}=await this.preflight(args,world);
    const {p0,country_id,...parameters}=args.parameters??{};
    const status=method==="get_status";
    const l1=status&&parameters.level==="L1";
    const diagnostic=status&&parameters.diagnostics===true;
    const after=parameters.after_revision;
    if(status){
      delete parameters.level;delete parameters.diagnostics;delete parameters.after_revision;
      if(l1)parameters.outliner=true;
    }
    const playerId="paired-read-"+scope.session_id;
    const guard=()=>this.lite.assertP0(epoch);
    const answer=await readL2({request:async(name,read)=>{
      const r=await this.bridge.request(name,{...read,beforeSend:guard});
      guard();
      if(r.session_id!==scope.session_id||r.player_id!==playerId||r.country_id!==scope.country_id||
         r.data.build_id!==buildId||r.data.experiment!=="paired_read"||
         r.data.writes_allowed!==false||r.data.is_multiplayer!==true)
        throw new PipeError("session_changed","P0 paired read identity changed");
      return r;
    }},method,{...args,playerId,parameters});
    const stopped=!!p.release_operation_id||!!this.bridge.continuity?.p0Stop(scope,p.hold_operation_id);
    const recipe=recipeGrant(this.bridge.continuity?.p0Original(scope,String(p.hold_operation_id??"")));
    const callable=p.authorized===true&&p.hold_confirmed===true&&p.connection_verified===true&&!stopped&&!recipe;
    // Keep the current pair's variant checks for menu generation. Omit
    // diagnostic strings and duplicate strategy state from every read.
    const actions:Fields={};
    if(callable&&row(p.actions)&&Array.isArray(p.granted_methods)){
      for(const key of p.granted_methods){
        const a=p.actions[key];
        if(!row(a)||!writes.has(key))continue;
        actions[key]={experiment_eligible:a.experiment_eligible,granted_actions:a.granted_actions,
          ...(a.granted_actions==null?{supported_actions:a.supported_actions}:{}),
          supported_variants:a.supported_variants,supported_trade_sides:a.supported_trade_sides,
          site_choices:a.site_choices,rift_choices:a.rift_choices,spy_choices:a.spy_choices,research_anomaly_targets:a.research_anomaly_targets};
      }
    }
    answer.data.p0={world_id:scope.world_id,country_id:scope.country_id,player_id:scope.player_id,
      control_version:p.control_version,hold_operation_id:p.hold_operation_id,scope:p.scope,
      granted_methods:p.granted_methods,business_ready:callable,actions,
      ...(recipe?{acceptance_only:true}:{})};
    if(stopped){
      // Suppress submission hints through the local stop-to-release interval.
      // Keep the rules of the game (legality, cost and availability) intact.
      const mark=(v:unknown)=>{
        if(Array.isArray(v)){for(const child of v)mark(child);return;}
        if(!row(v))return;
        if(Object.hasOwn(v,"experiment_eligible"))Object.assign(v,{experiment_eligible:false,reason:"stop_requested"});
        for(const key of ["submission_supported","can_submit","recruit_supported","autopick_submission_supported",
          "first_contact_submission_supported","construction_supported","dismantle_supported","platform_upgrade_supported"])
          if(Object.hasOwn(v,key)){v[key]=false;v.submission_reason="stop_requested";}
        for(const child of Object.values(v))if(child&&typeof child==="object")mark(child);
      };
      mark(answer.data);
      Object.assign(answer.data,{stop_requested:true,submission_supported:false,submission_reason:"stop_requested"});
    }
    if(answer.status==="ok"&&status){
      if(diagnostic)answer.data.diagnostics={source:"p0_session",link:p.link_diagnostics,
        current_turn:p.current_turn,connection_verified:p.connection_verified,interceptions:p.interceptions,
        peer_interceptions:p.peer_interceptions};
      if(after!==undefined)answer.data.change_domains={available:false,after_revision:after,
        reason:"use_p0_l0_revision_cursor_pair"};
      if(l1){
        // Actual P0 samples, each with its own revision. No SP digest
        // fields or claims of an atomic snapshot across game frames.
        const samples:Fields={};
        const deadline=Math.min(args.deadline??Infinity,performance.now()+1800);
        for(const name of ["get_economy","get_research","get_wars"]){
          try{
            const q=await this.pairedRead(name,{...args,deadline,parameters:{p0:true,country_id:scope.country_id,
              ...(name==="get_wars"?{}:{limit:name==="get_economy"?14:2})}},scope.world_id);
            const x=q.data;
            const values:Fields={};
            const keys=name==="get_economy"?["resources","population","empire_size","owned_colony_count","naval_capacity","starbase_capacity"]:
              name==="get_research"?["areas"]:["wars","at_war","war_count"];
            for(const key of keys)if(x[key]!==undefined&&Buffer.byteLength(JSON.stringify(x[key]))<=4400)
              values[key]=x[key];
            if(name==="get_research"&&row(x.areas))values.areas=Object.fromEntries(
              Object.entries(x.areas).filter(([,area])=>row(area)).map(([key,item])=>{
                const a=item as Fields;
                return [key,{slot_state:a.slot_state,current:row(a.current)?a.current.key:null,
                  progress_raw:row(a.current)?a.current.progress_raw:null,queued_items:a.queued_items}];
              }));
            samples[name]={status:q.status,revision:q.revision,game_date:q.game_date,request_id:q.request_id,
              values,next_offset:x.next_offset,readback_complete:x.readback_complete};
          }catch(error){
            if(error instanceof PipeError&&["session_changed","multiplayer_unsupported","cancelled"].includes(error.status))throw error;
            samples[name]={status:error instanceof PipeError?error.status:"readback_unavailable"};break;
          }
        }
        guard();
        Object.assign(answer.data,{level:"L1",summary_scope:"paired_country",atomic:false,samples,
          control_version:p.control_version,game_turn_at_preflight:p.current_turn,hold_confirmed:p.hold_confirmed});
      }
    }
    return answer;
  }
  sessionNext(sessionId:string,p:Fields){
    if(!sessionId||p.role!=="host"||typeof p.player_id!=="string"||p.player_id!=="p0-"+sessionId||
       typeof p.world_id!=="string"||!p.world_id||p.country_id!==p.c||
       p.owner_verified!==true||p.members_verified!==true||p.world_verified!==true||p.ai_verified!==true||
       ![p.a,p.b,p.c].every(x=>objectId.safeParse(x).success)||new Set([p.a,p.b,p.c]).size!==3)return;
    return this.next({session_id:sessionId,player_id:p.player_id,country_id:p.country_id as number,world_id:p.world_id},p);
  }
  private next(scope:P0Scope,p:Fields,requested?:string){
    const h=String(p.hold_operation_id??""),ledger=this.bridge.continuity;
    if(!h||p.scope!=="full_strategy")return;
    const stop=ledger?.p0Stop(scope,h);
    const release=String(p.release_operation_id||stop?.release||releaseId(p)||"");
    const grant=recipeGrant(ledger?.p0Original(scope,h));
    const prefix=grant&&h.endsWith(".hold")?h.slice(0,-5):undefined;
    const current={session_id:scope.session_id,player_id:scope.player_id,country_id:scope.country_id,p0:true};
    const status=(operation_id:string)=>({...this.op("state"),...current,operation_id});
    const stopAction={...this.op("release"),...current,scope:"full_strategy",confirm:true,planet_id:"all",
      operation_id:release||undefined,expected_control_version:p.control_version,expected_world_id:scope.world_id};
    const common={hold:h,version:p.control_version,world_id:scope.world_id,stop_action:stopAction,stop_tool:this.releaseTool,
      connection_verified:p.connection_verified,granted_methods:p.granted_methods};
    if(p.release_operation_id||stop){
      const recorded=!!p.release_operation_id||!!ledger?.p0Original(scope,release);
      return {...common,state:p.release_confirmed?"released":recorded?"release_in_progress":"stop_requested",
        next_action:recorded?status(release):stopAction,next_tool:recorded?this.queryTool:this.releaseTool,stop_requested:true,
        hint:p.release_confirmed?"交还已确认。核查仍在途原单，停止经营。":recorded?
          "停止新增。仅查交还原号，未确认不得报成功。":"停止新增。交还尚未提交，沿用原号交还。"};
    }
    if(prefix&&grant&&p.connection_verified===true){
      const resume={...this.op("set"),...current,scope:"full_strategy",confirm:true,mode:"manual_hold",planet_id:"all",
        operation_id:prefix,expected_world_id:scope.world_id,p0_accept:true,confirmed_roster:{a:p.a,b:p.b,c:p.c},
        ...(grant.replace?{replace_current:true,cancel_confirm:true}:{}),...(grant.requireBusy?{require_busy:true}:{})};
      return {...common,state:"acceptance",prefix,next_action:resume,next_tool:this.holdTool,
        hint:"本局一次验收仍在途。仅在原授权仍有效且未暂停目标时，立即用 next_tool 的 next_action 续办。仅查单不会推进。"};
    }
    if(!p.hold_confirmed||!p.authorized||!p.connection_verified)
      return {...common,state:"business_paused",reason:p.reason,waiting_for:p.waiting_for,next_action:status(h),next_tool:this.queryTool,
        hint:"保留控制并按原号核对。暂停游戏不等于停止。用户叫停时直接用 stop_tool 的 stop_action。"};
    const methods=Array.isArray(p.granted_methods)?p.granted_methods.filter((m):m is string=>
      typeof m==="string"&&writes.has(m)&&!controls.has(m)):[];
    const actions=row(p.actions)?p.actions:{};
    const routes=methods.flatMap(method=>{
      const action=actions[method];
      if(!row(action)||action.experiment_eligible!==true)return [];
      const compact=!this.full&&groupedRoute(method);
      return [{method,...(compact?{tool:"ai_player_"+compact.group.name,op:compact.op}:{tool:"ai_player_"+method})}];
    });
    return {...common,state:"goal",requested,read_tool:"ai_player_get_status",read:{...current,attention:true},
      eligible_routes:row(p.actions)?routes:undefined,inspect_tool:this.queryTool,inspect:{...this.op("state"),...current},
      inspect_field:"inspect_method",
      hint:"按帝国待办和局势自主决策。用 inspect_method 查询已授权方法的 granted_actions 及实时资格，目标与费用另查原生选项。接单后查原号及效果，再读新状态决策。中止时调用 stop_tool 的 stop_action。"};
  }
  private pairedWatch?:{binding:string;values:WatchMemory;blockedDeadline?:string;paused?:boolean};
  async waitForUpdate(input:WaitInput,signal:AbortSignal){
    const deadline=performance.now()+Math.min(input.timeout_ms,50000);
    const until=input.until_game_date, target=until!==undefined?gameDay(until):undefined;
    const session=await this.bridge.request("get_session",{changesState:false,parameters:{},signal,deadline});
    const p=session.data.p0;
    if(!row(p)||!p.hold_operation_id||!this.bridge.continuity)
      throw new PipeError("resync_required","Check the original world and control receipt.");
    const args={sessionId:input.session_id,playerId:input.player_id,signal,changesState:false,
      parameters:{country_id:p.country_id,p0:true}};
    const scope=this.lite.enterP0(this.lite.version,session,args);
    const epoch=this.lite.version;
    return this.bridge.continuity.p0Wait(scope,input,async()=>{
      const binding=JSON.stringify([scope.session_id,scope.world_id,scope.country_id,p.hold_operation_id,epoch]);
      if(this.pairedWatch?.binding!==binding)this.pairedWatch={binding,values:new WatchMemory()};
      const state=this.pairedWatch;
      const watch=input.watch?new WaitWatch(input.watch,state.values):undefined;
      let lastPaused=state.paused,blockedDeadline=target==null?undefined:state.blockedDeadline;
      const commitClock=()=>{
        if(signal.aborted)throw new PipeError("cancelled","Paired wait cancelled.");
        state.paused=lastPaused;
        state.blockedDeadline=blockedDeadline;
      };
      let startDate:string|undefined,observedDate:string|undefined;
      const note=(date:unknown)=>{
        if(gameDay(date)===null)return;
        const d=date as string;
        startDate??=d;
        observedDate=d;
      };
      const evidence=(cause:DeadlineCause,pauseSource?:unknown)=>{
        if(until===undefined)return undefined;
        const resolved:DeadlineCause=cause==="timeout"&&observedDate===undefined?"date_unavailable":cause;
        return deadlineEvidence(until,startDate,observedDate,resolved,
          {...(resolved==="paused"?{pause_source:pauseSource??null}:{}),
            ...(resolved==="date_stalled"?{game_clock_stalled:true}:{})});
      };
      for(;;){
        this.lite.assertP0(epoch);
        const r=await this.bridge.request("get_control_state",{...args,deadline,
          parameters:{...args.parameters,p0_events:true,world_id:scope.world_id,
            since_revision:input.since_revision,event_cursor:input.event_cursor}});
        if(!validReply(r,scope,p))throw new PipeError("session_changed","P0 scope changed.");
        if(r.status!=="ok")return r;
        const {state_revision,events,world_id,continue_from_cursor,has_more_events,wake_reason,writes_allowed}=r.data;
        let remaining=deadline-performance.now();
        if(target!=null)note(r.game_date);
        const p0=row(r.data.p0)?r.data.p0:undefined;
        if(!p0||p0.hold_operation_id!==p.hold_operation_id||
          (p0.control_version!==p.control_version&&!(p0.release_operation_id&&
            typeof p.control_version==="number"&&p0.control_version===p.control_version+1)))
          throw new PipeError("resync_required","Original Hold changed while waiting. Read its receipt.");
        if(!Array.isArray(events)||world_id!==scope.world_id)
          throw new PipeError("resync_required","Unverified paired event page.");
        const stopped=!!p0.release_operation_id||!!this.bridge.continuity?.p0Stop(scope,p.hold_operation_id);
        const disconnected=p0.connection_verified!==true;
        const serverWake=typeof wake_reason==="string"&&wake_reason!==""?wake_reason:undefined;
        // A P0 simulation_day is a real journal occurrence. Re-query the
        // original position while it is the only pending kind; never advance
        // the P0 pair internally, and flush before filling the 16-row page.
        const pulses=(!!watch||target!=null)&&events.length>0&&events.length<16&&has_more_events!==true&&
          events.every(e=>row(e)&&e.event==="simulation_day"&&!watch?.matchesEvent(e));
        const generic=serverWake===undefined||["heartbeat","timeout","none"].includes(serverWake)||
          (pulses&&serverWake==="p0_change");
        const pausedNow=r.data.is_paused??p0.is_paused;
        const resumed=lastPaused===true&&pausedNow===false;
        if(typeof pausedNow==="boolean")lastPaused=pausedNow;
        const clockReading=typeof pausedNow==="boolean"||r.data.game_clock_available===false?
          {is_paused:typeof pausedNow==="boolean"?pausedNow:null,game_speed:r.data.game_speed??null,
            game_clock_available:r.data.game_clock_available,clock_scope:r.data.clock_scope}:{};
        if(target!=null||watch||stopped||disconnected||!generic||resumed){
          // Observation only: never change pause, speed or any control state.
          const attention=events.length>0&&!pulses;
          const paused=pausedNow===true;
          const stalled=nativeClockStalled(r.data);
          const pauseSource=r.data.pause_source??r.data.pause_reason??p0.pause_source;
          const observedDay=gameDay(r.game_date);
          const reached=target!=null&&observedDay!==null&&observedDay>=target;
          const blocked=target!=null&&!reached&&(paused||stalled)?
            JSON.stringify([target,r.game_date,paused,stalled,pauseSource]):undefined;
          if(!blocked)blockedDeadline=undefined;
          if(!stopped&&!disconnected)watch?.observeClock(r);
          if(watch&&!stopped&&!disconnected&&remaining>350){
            const read=async(method:"get_wars"|"get_economy",parameters:Fields)=>{
              const q=await this.pairedRead(method,{...args,deadline,
                parameters:{...args.parameters,...parameters}},scope.world_id);
              this.lite.assertP0(epoch);
              if(signal.aborted)throw new PipeError("cancelled","Paired wait cancelled.");
              const held=q.data.p0;
              if(!row(held)||held.hold_operation_id!==p.hold_operation_id||held.control_version!==p.control_version||
                  q.data.stop_requested||this.bridge.continuity?.p0Stop(scope,p.hold_operation_id))
                throw new PipeError("resync_required","Hold changed during readback. Check the original control receipt.");
              return q;
            };
            if(watch.needsWar)await watch.samplePairedWar(r,events,()=>read("get_wars",{}));
            if(watch.needsEconomy&&generic&&!attention&&!resumed&&deadline-performance.now()>350)
              await watch.sample(r,(offset,limit)=>read("get_economy",{offset,limit}));
            remaining=deadline-performance.now();
          }
          let cause:DeadlineCause|undefined;
          if(stopped)cause="stop_requested";
          else if(disconnected)cause="resync_required";
          else if(attention||!generic||resumed||watch?.triggered||watch?.unavailableOnly)cause="attention";
          else if(reached)cause="reached";
          else if(blocked&&(remaining<350||blockedDeadline!==blocked)){
            blockedDeadline=blocked;
            cause=paused?"paused":"date_stalled";
          }
          else if(remaining<350)cause=observedDay===null?"date_unavailable":"timeout";
          if(cause!==undefined){
            if(!stopped&&!disconnected)commitClock();
            const extra:Fields={};
            const report=watch?.result(events,input.event_cursor,undefined,!stopped&&!disconnected);
            if(cause==="stop_requested"||cause==="resync_required")extra.wake_reason=cause;
            else if(resumed)extra.wake_reason="game_resumed";
            else if(report?.matches.length)extra.wake_reason="watch_matched";
            else if(generic){
              if(attention)extra.wake_reason="urgent_event";
              else if(watch?.unavailableOnly)extra.wake_reason="watch_unavailable";
              else if(cause==="reached")extra.wake_reason="game_date_reached";
              else if(cause==="paused"||cause==="date_stalled")extra.wake_reason="game_date_blocked";
              else extra.wake_reason="timeout";
            }
            const dl=evidence(cause,pauseSource);
            return {...r,revision:Number(state_revision),data:{events,world_id,continue_from_cursor,has_more_events,
              wake_reason:extra.wake_reason??serverWake,server_wake_reason:serverWake??null,...(dl?{deadline:dl}:{}),
              ...clockReading,...(watch?.pairedWar?{at_war:watch.pairedWar.value}:{}),...(report?{watch:report}:{}),
              writes_allowed:!!writes_allowed&&!stopped&&!disconnected,
              ...(disconnected?{connection_verified:false,resync_required:true}:{}),
              ...(stopped?{stop_requested:true}:{}),hold_operation_id:p.hold_operation_id,
              goal_next:stopped||disconnected?undefined:this.next(scope,p0),is_multiplayer:true,mp_supported:false}};
          }
        }
        if((events.length&&!pulses)||remaining<350){
          commitClock();
          return {...r,revision:Number(state_revision),data:{events,world_id,continue_from_cursor,has_more_events,
            wake_reason:events.length?"urgent_event":"timeout",server_wake_reason:serverWake??null,...clockReading,
            hold_operation_id:p.hold_operation_id,writes_allowed:!!writes_allowed&&!stopped,
            goal_next:row(r.data.p0)?this.next(scope,r.data.p0):undefined,is_multiplayer:true,mp_supported:false}};
        }
        await wait(Math.min(pausedNow===true?2500:1250,remaining-250),undefined,{signal});
      }
    },p.hold_operation_id,{connected:p.connection_verified===true,releasing:!!p.release_operation_id});
  }
  async request(method:string,args:RequestArguments,world?:string,approvedReplacement?:boolean,requireBusy=false,receiptOnly=false):Promise<Response>{
    if(p0Reads.has(method)&&!args.changesState)return this.pairedRead(method,args,world);
    const gettingControl=method==="set_construction_mode"&&args.parameters?.scope==="full_strategy"&&!world;
    const qualified=gettingControl?await this.qualify(args):undefined;
    const {scope,p,epoch}=qualified?
      {scope:qualified.scope,p:qualified.session.data.p0 as Fields,epoch:this.lite.version}:await this.preflight(args,world);
    const params=args.parameters!,id=args.operationId;
    if(params.expected_world_id!==undefined&&params.expected_world_id!==scope.world_id)
      throw new PipeError("session_changed","Original world changed. Do not rebind or resubmit.");
    const guard=()=>this.lite.assertP0(epoch);
    const inspect=async(parameters:Fields,deadline?:number)=>{
      const r=await this.bridge.request("get_control_state",{sessionId:scope.session_id,playerId:scope.player_id,
        parameters,changesState:false,signal:args.signal,beforeSend:guard,deadline});
      guard();
      if(!validReply(r,scope,p)||(parameters.operation_id&&r.status==="ok"&&r.data.operation_id!==parameters.operation_id)){
        this.lite.invalidate(true);
        throw new PipeError("session_changed","P0 readback did not match the original scope or order.");
      }
      if(row(r.data.operation)&&r.data.operation.execution_stage==="waiting_for_next_turn"){
        r.data.hint="取消已由双端确认，尚需后续共同回合。若游戏已暂停，请玩家确认后推进时间。按原号续查，勿补单。";
      }
      return r;
    };
    if(eventReads.has(method)&&!args.changesState){
      const r=await this.bridge.request(method,{...args,beforeSend:guard});
      guard();
      if(!validReply(r,scope,p)){
        this.lite.invalidate(true);
        throw new PipeError("session_changed","Event response did not match this world and roster.");
      }
      return r;
    }
    if(queries.has(method)&&!args.changesState){
      if(method==="get_identity"){
        const r=await inspect({p0:true,country_id:scope.country_id});
        const x=r.data.p0;
        if(r.status!=="ok")return r;
        return {...r,data:{build_id:r.data.build_id,session_generation:r.data.session_generation,
          is_multiplayer:true,experiment:"p0",mp_supported:false,
          writes_allowed:false,p0:x,goal_next:row(x)?this.next(scope,x):undefined}};
      }
      if(method==="get_changes"){
        if(params.event_cursor===undefined)throw new PipeError("invalid_cursor","Supply event_cursor and the matching after_revision from P0 L0.");
        const r=await inspect({p0:true,country_id:scope.country_id,p0_events:true,world_id:scope.world_id,
          since_revision:params.after_revision,event_cursor:params.event_cursor});
        return {...r,revision:r.status==="ok"?Number(r.data.state_revision):r.revision,
          data:{...r.data,journal:"p0_control",writes_allowed:false,confirmation_advanced:false}};
      }
      const r=await inspect(params);
      if(world||r.status!=="ok"||!row(r.data.p0))return r;
      const id=typeof params.operation_id==="string"?params.operation_id:undefined;
      const prior=row(r.data.operation)&&r.data.operation.prior_pair===true;
      const state=r.data.p0,next=this.next(scope,state,prior?undefined:id);
      if(next)r.data.goal_next=next;
      if(method==="get_control_state"&&!params.inspect_method&&this.bridge.continuity)
        Object.assign(r.data,this.bridge.continuity.p0References(scope,id));
      if(next?.state==="goal")r.data.next_wait=this.bridge.continuity?.p0Start(scope,state.l0_pair,state.hold_operation_id);
      // A hot join can restart the control counter at the old value. An
      // earlier receipt must never produce a selection or a follow-up action.
      if(prior){
        r.data.hint="同局上次配对的原单。勿重发。按当前配对查询队列和最终效果，控制权只看当前 p0。";
        return r;
      }
      const archive=r.data.operation;
      if(id&&row(archive)&&archive.operation_id===id&&archive.method==="resolve_event"){
        const kind=archive.execution_stage==="dual_spy_archive"?"spy":archive.execution_stage==="dual_site_archive"?"site":undefined;
        if(kind&&archive[kind+"_archive_confirmed"]===true){
          const hold=archive[kind+"_hold_operation_id"],child=archive[kind+"_selection_operation_id"];
          const phase=archive[kind+"_selection_state"];
          if(next?.state==="goal"&&archive.control_version===state.control_version&&
             typeof hold==="string"&&hold===state.hold_operation_id&&(phase==="not_requested"||phase==="not_submitted")){
            r.data[kind+"_selection_next"]={tool:"ai_player_resolve_event",requires_new_operation_id:true,arguments:{
              [kind+"_stage"]:"select",archive_operation_id:id,
              ...(kind==="spy"?{network_id:archive.network_id,spy_operation_id:archive.spy_operation_id}:
                archive.astral_rift_id!=null?{astral_rift_id:archive.astral_rift_id}:{site_id:archive.site_id}),
              event_instance_id:archive.event_instance_id,option_index:archive.option_index,
              session_id:scope.session_id,player_id:scope.player_id,country_id:scope.country_id,p0:true,confirm:true,commit:true,
              expected_world_id:scope.world_id,expected_control_version:state.control_version
            }};
          }
          if(typeof child==="string"&&phase!=="not_submitted")
            r.data[kind+"_selection_lookup"]={...this.op("state"),session_id:scope.session_id,player_id:scope.player_id,
              country_id:scope.country_id,p0:true,operation_id:child};
        }
      }
      // Internal batch reconciliation needs the original receipt only. A player
      // opening one receipt still gets the customary status and research summary.
      if(!receiptOnly&&next?.state==="goal"&&id&&row(r.data.operation)&&
           r.data.operation.control_version===state.control_version&&
           r.data.operation.execution_stage!=="dual_site_archive"&&r.data.operation.execution_stage!=="dual_spy_archive"&&
           !row(r.data.operation.army_receipt)&&!row(r.data.operation.diplomatic_receipt)&&!row(r.data.operation.detail_receipt)&&
          r.data.operation.operation_phase==="completed"&&r.data.operation.readback_confirmed===true){
        // Fresh decision input after this exact Hold/order. Scope and date
        // are attached to each sample. No model choice is made by the MCP.
        const reads:Fields={};
        const deadline=performance.now()+1500;
        for(const method of ["get_status","get_research"]){
          try{
            guard();
            const sample=await this.pairedRead(method,{sessionId:scope.session_id,playerId:scope.player_id,
              changesState:false,parameters:{p0:true,country_id:scope.country_id,...(method==="get_research"?{limit:2}:{})},
              signal:args.signal,deadline},scope.world_id);
            if(sample.status!=="ok"){reads[method]={status:sample.status};continue;}
            const data=sample.data;
            const rows:Fields={};
            if(method==="get_research"&&row(data.areas)){
              for(const [area,v] of Object.entries(data.areas)){
                if(!row(v))continue;
                rows[area]={slot_state:v.slot_state,current:row(v.current)?v.current.key:null,
                  progress_raw:row(v.current)?v.current.progress_raw:undefined,
                  candidates:Array.isArray(v.candidates)?v.candidates.filter(row).slice(0,2).map(c=>({
                    key:c.key,availability:c.availability,replacement_eligible:c.replacement_eligible})):[]};
              }
            }else{
              for(const key of ["capital_colony_id","population_raw","empire_size_raw","country_type","is_paused","resources","economy","pending_events","fleet_count","planet_count"]){
                if(data[key]!==undefined&&Buffer.byteLength(JSON.stringify(data[key]))<1024)rows[key]=data[key];
              }
            }
            reads[method]={status:"ok",request_id:sample.request_id,revision:sample.revision,game_date:sample.game_date,summary:rows};
          }catch(error){
            reads[method]={status:error instanceof PipeError?error.status:"readback_unavailable"};
            break;
          }
        }
        r.data.decision_input={read_after:id,control_version:state.control_version,world_id:scope.world_id,
          choices_require_live_recheck:true,reads};
      }
      if(id&&r.data.operation_count===0&&id.length<=48&&
         recipeGrant(this.bridge.continuity?.p0Original(scope,id+".hold"))){
        // A recipe prefix is a group, not a native operation. Query exact
        // child identities. Never manufacture a receipt for a missing order.
        const children:Fields[]=[],stages:Fields={};
        for(const key of orderKeys){
          const child=id+"."+key;
          const read=await inspect({p0:true,country_id:scope.country_id,operation_id:child});
          const x=read.data.operation;
          if(read.status!=="ok"||!row(read.data.p0)||read.data.p0.control_version!==state.control_version)
            return {...r,status:"resync_required",data:{...r.data,reason:"control_changed_during_readback"}};
          if(row(x)&&x.operation_id===child){
            children.push(x);stages[key]=x.partial_execution?"partial":x.operation_phase;
          }else stages[key]=this.bridge.continuity?.p0Original(scope,child)?"outcome_unknown":"not_submitted";
        }
        Object.assign(r.data,{query_kind:"acceptance_prefix",operation_count:children.length,
          operations:children,stages,readback_only:true});
      }
      return r;
    }
    if(!writes.has(method)||!args.changesState||!id||params.confirm!==true||params.p0!==true)
      throw new PipeError("invalid_request","Explicit P0 operation required.");
    const release=method.startsWith("release_");
    if(release&&/^s[a-f0-9]{32}\.\d+$/.test(scope.world_id))params.seal_after_release=false;
    const continuity=this.bridge.continuity;
    const read={p0:true,country_id:scope.country_id};
    // The DLL resolves omitted persistent grants from this pair at Hold
    // acquisition. Never expand a saved scope on retry or after reconnect.
    if(world&&method==="set_construction_mode"&&params.scope==="full_strategy")
      params.granted_methods=["set_research","queue_construction"];
    const signature=JSON.stringify([method,Object.keys(params).sort().map(k=>[k,params[k]]),
      ...(world?["acceptance",approvedReplacement,requireBusy]:[])]);
    const original=async()=>{
      if(continuity?.p0Original(scope,id)!==signature)
        throw new PipeError("invalid_request","operation_id_conflict");
      const r=await inspect({...read,operation_id:id});
      if(!world&&row(r.data.p0)){
        const state=r.data.p0;
        const next=this.next(scope,state,id);
        if(next)r.data.goal_next=next;
        if(next?.state==="goal")r.data.next_wait=continuity?.p0Start(scope,state.l0_pair,state.hold_operation_id);
      }
      if(r.status!=="ok"||!row(r.data.operation)||r.data.operation.operation_id!==id||r.data.operation.method!==method)
        return {...r,status:"outcome_unknown",data:{...r.data,do_not_retry:true,readback_only:true,
          operation_phase:"outcome_unknown",reason:"original_receipt_unconfirmed"}};
      return {...r,data:{...r.data,deduplicated:true,do_not_retry:true,readback_only:true}};
    };
    // Explicit stop always takes the DLL's existing release identity. A
    // changed spelling, timeout or restart cannot create a second release.
    if(release&&typeof p.release_operation_id==="string"&&p.release_operation_id){
      const r=await inspect({...read,operation_id:p.release_operation_id});
      return {...r,data:{...r.data,readback_only:true,do_not_retry:true,goal_next:this.next(scope,r.data.p0 as Fields)}};
    }
    if(continuity?.p0Original(scope,id)!==undefined)return original();
    if(row(params.confirmed_roster)&&["a","b","c"].some(k=>p[k]!== (params.confirmed_roster as Fields)[k]))
      throw new PipeError("session_changed","Confirmed roster does not match the current world.");
    // Hold acquisition checks the action, never a pre-existing hold.
    // For handback, ownership and same-world identity are independent of
    // eligibility for a new order. The DLL checks them again on the sim thread.
    const r=await inspect({...read,inspect_method:method,...(params.scope==="full_strategy"?{scope:params.scope}:{})});
    if(continuity?.p0Original(scope,id)!==undefined)return original();
    const state=r.data.p0 as Fields,action=r.data.inspected_action;
    const domain=method==="queue_construction"?"construction":method==="set_research"?"research":undefined;
    // A recipe's business orders and handback belong to this exact Hold.
    // The DLL also fences the expected version and world on the game thread.
    const ownHold=!world||(!release&&!domain)||state.hold_operation_id===id.slice(0,id.lastIndexOf("."))+".hold";
    const versionOK=params.expected_control_version===undefined||params.expected_control_version===state.control_version;
    const scopeOK=release?(params.scope==="full_strategy")===(state.scope==="full_strategy"):
      !domain||((!world||state.scope==="full_strategy")&&
        (state.scope!=="full_strategy"||(state.strategy_ready===true&&state.local_ready===true&&state.peer_ready===true&&
          state.hold_confirmed===true&&Number.isSafeInteger(state.effective_turn)&&Number(state.effective_turn)>0&&
          state.applied_turn===state.effective_turn&&state.peer_applied_turn===state.effective_turn)));
    const h=String(state.hold_operation_id??"");
    const priorStop=continuity?.p0Stop(scope,h);
    if(release&&priorStop&&priorStop.release!==id)
      return {...r,status:"unavailable_action",data:{...r.data,submitted:false,reason:"original_release_required",
        goal_next:this.next(scope,state),operation_id:priorStop.release}};
    if(h&&!release&&!controls.has(method)){
      const recipe=recipeGrant(continuity?.p0Original(scope,h));
      const reason=priorStop?"stop_requested":recipe&&!world?"use_original_acceptance":
        businessGrantIssue(method,params,state.granted_methods);
      if(reason)return {...r,status:"unavailable_action",data:{...r.data,operation_id:id,submitted:false,reason,
        goal_next:this.next(scope,state),writes_allowed:false}};
    }
    const missionOK=!missionMethods.has(method)||(!world&&state.scope==="full_strategy"&&state.hold_confirmed===true);
    const unavailable=missionMethods.has(method)&&row(action)&&unsupportedVariant(method,params,action);
    const ready=!unavailable&&missionOK&&ownHold&&versionOK&&scopeOK&&r.status==="ok"&&row(action)&&action.implemented===true&&
      action.method===method&&action.build_id===buildId&&action.profile==="4.6.2-6B12A621"&&
      Number.isSafeInteger(state.control_version)&&p.control_version===state.control_version&&
      (release?!!state.hold_operation_id:(p.connection_verified===true&&((!domain&&!missionMethods.has(method))||state.authorized===true)&&
        state.connection_verified===true&&action.experiment_eligible===true&&
        (!domain||(row(state.domain_hold)&&state.domain_hold[domain]===true&&
          row(state.hooks)&&state.hooks[domain]===true))));
    if(!ready)return {...r,status:"unavailable_action",data:{...r.data,operation_id:id,submitted:false,
      goal_next:this.next(scope,state),
      reason:!ownHold?"hold_owner_changed":!versionOK?"stale_control_version":!scopeOK?"control_scope_or_strategy_unconfirmed":
        unavailable?"paired_variant_observer_unavailable":row(action)&&action.reason!=="eligible"&&action.reason||state.reason||"p0_preflight_failed",writes_allowed:false}};
    if(!continuity&&!release)throw new PipeError("resync_required","The P0 continuation checkpoint is unavailable.");
    let stopSaved:boolean|undefined;
    if(release&&h&&continuity)stopSaved=continuity.stopP0(scope,{hold:h,release:id,version:Number(state.control_version)});
    const parameters:Fields={...params,expected_world_id:scope.world_id,expected_control_version:state.control_version};
    if(parameters.scope==="full_strategy")parameters.domains=["construction","research"];
    if(world&&method==="queue_construction"){
      // Only the acceptance recipe has a prerequisite order. A stand-alone
      // construction Hold keeps its existing independent domain semantics.
      const techId=id.slice(0,id.lastIndexOf("."))+".tech";
      const research=await inspect({...read,operation_id:techId});
      const t=research.data.operation;
      if(research.status!=="ok"||!row(t)||t.method!=="set_research"||t.operation_id!==techId||
         t.operation_phase!=="completed"||t.control_version!==state.control_version||t.country_id!==scope.country_id||
         t.execution_verified!==true||t.readback_confirmed!==true||t.selection_confirmed!==true||
         t.host_executed!==true||t.peer_executed!==true||t.partial_execution||
         (t.cancel_stage!==undefined&&(!row(t.cancel_stage)||!row(t.selection_stage)||
           t.cancel_stage.execution_verified!==true||t.selection_stage.execution_verified!==true)))
        return {...r,status:"unavailable_action",data:{...r.data,submitted:false,operation_id:id,reason:"research_not_confirmed"}};
    }
    if(method==="set_research"&&params.replace_current===true&&params.expected_current_tech_key===undefined){
      // Direct selection by area and new key still binds the cancellation to
      // the exact old card. The adapter validates the entire live queue again.
      const player="paired-read-"+scope.session_id;
      const quote=await this.bridge.request("get_research",{sessionId:scope.session_id,playerId:player,
        parameters:{offset:0,limit:1},changesState:false,signal:args.signal,beforeSend:guard});
      guard();
      const data=quote.data;
      if(quote.status!=="ok"||quote.session_id!==scope.session_id||quote.player_id!==player||
         quote.country_id!==scope.country_id||data.build_id!==buildId||data.experiment!=="paired_read"||
         data.writes_allowed!==false||data.is_multiplayer!==true)throw new PipeError("session_changed","paired_read_unavailable");
      const area=row(data.areas)&&data.areas[String(params.area)];
      const current=row(area)&&area.current;
      if(!row(area)||area.slot_state!=="researching"||area.queued_items!==1||!row(current)||current.slot!==0||
         current.special_project!==false||typeof current.key!=="string"||!current.key||current.key===params.tech_key)
        return {...r,status:"unavailable_action",data:{...r.data,submitted:false,operation_id:id,
          reason:row(area)&&area.replacement_reason||(row(current)&&current.key===params.tech_key?"same_technology":"ordinary_research_slot_required")}};
      parameters.expected_current_tech_key=current.key;
    }
    const reply=await this.bridge.request(method,{...args,parameters,beforeSend:()=>{
      guard();
      if(continuity){
        if(!release&&!controls.has(method)&&continuity.p0Stop(scope,h))
          throw new PipeError("cancelled","stop_requested");
        let saved=false;
        try{saved=continuity.rememberP0(scope,id,signature,controls.has(method)&&!release);}
        catch{if(release)return;throw new PipeError("resync_required","Could not save the P0 operation reference.");}
        if(!saved)throw new PipeError("resync_required","Query the original P0 operation.");
      }
    }});
    if(epoch!==this.lite.version||!validReply(reply,scope,p)||reply.data.operation_id!==id){
      this.lite.invalidate(true);
      throw new PipeError("outcome_unknown","P0 scope changed or receipt missing. Query the original operation.");
    }
    if(reply.status==="outcome_unknown"){
      this.lite.lost();
      reply.data.do_not_retry=true;
    }
    if(!world&&row(reply.data.p0)){
      let current=reply.data.p0;
      // A user stop uses the same independent native release path as the
      // standalone process. No waiting for a pending business receipt.
      if(release&&params.scope==="full_strategy"&&["pending","submitted","ok","completed"].includes(reply.status)){
        const until=performance.now()+2600,version=reply.data.control_version??current.control_version;
        const tail:Fields={operation_id:id,confirmed:false,do_not_retry:true};
        reply.data.release_readback=tail;
        try{
          while(performance.now()<until){
            const readback=await inspect({...read,operation_id:id},until);
            if(!row(readback.data.p0)||!row(readback.data.operation))break;
            const q=readback.data.p0,order=readback.data.operation;
            if(q.control_version!==version||q.hold_operation_id!==h||q.release_operation_id!==id||
               order.control_version!==version||order.operation_id!==id||order.method!==method)break;
            current=q;
            Object.assign(tail,{phase:order.operation_phase,waiting_for:q.waiting_for,control_version:version,
              turn:q.released_turn,peer_turn:q.peer_released_turn});
            if(order.release_confirmed&&order.operation_phase==="completed"&&order.readback_confirmed&&
               q.release_confirmed===true&&Number(q.release_turn)>0&&q.release_turn===order.release_turn&&
               q.released_turn===q.release_turn&&q.peer_released_turn===q.released_turn&&
               [q.local_hold,q.domain_hold].every(m=>row(m)&&m.research===false&&m.construction===false)){
              tail.confirmed=true;
              reply.data.operation=order;
              reply.status="completed";
              break;
            }
            if(q.connection_verified!==true||performance.now()+200>=until)break;
            await wait(175,undefined,{signal:args.signal});
          }
        }catch(error){tail.reason=error instanceof PipeError?error.status:"release_unconfirmed";}
        reply.data.p0=current;
        if(continuity)Object.assign(reply.data,continuity.p0References(scope,id));
      }
      reply.data.goal_next=this.next(scope,current,id);
      if(!release&&current.hold_confirmed===true)
        reply.data.next_wait=continuity?.p0Start(scope,current.l0_pair??reply.data.l0_pair,current.hold_operation_id);
      if(stopSaved===false)reply.data.stop_checkpoint_error=true;
    }
    return reply;
  }

  // Wait only before the first Hold. A temporary lack of a common native
  // turn or fresh echo must not open a new scope or extend an expired lease.
  private async qualify(args:RequestArguments){
    const deadline=performance.now()+5000;
    const confirmed=args.parameters?.confirmed_roster;
    const transient=new Set(["local_frame_missing","native_turn_missing","peer_heartbeat_pending",
      "peer_echo_pending","paired_turn_pending","requalification_pending","actor_check_pending"]);
    let world:string|undefined;
    let probes=0;
    for(;;){
      const epoch=this.lite.version;
      const session=await this.bridge.request("get_session",{signal:args.signal,parameters:{},changesState:false,deadline});
      probes++;
      const d=session.data,p=d.p0;
      if(epoch!==this.lite.version||session.status!=="ok"||session.session_id!==args.sessionId||
         d.build_id!==buildId||d.mode!=="multiplayer"||d.is_multiplayer!==true)
        throw new PipeError("session_changed","P0 session or bridge changed before Hold.");
      if(row(p)){
        if((row(confirmed)&&["a","b","c"].some(k=>p[k]!==undefined&&p[k]!==confirmed[k]))||
           (p.c!==undefined&&p.c!==args.parameters?.country_id)||
           (p.role!==undefined&&p.role!=="host")||(p.player_id!==undefined&&p.player_id!==args.playerId)||
           (world!==undefined&&p.world_id!==undefined&&world!==p.world_id))
          throw new PipeError("session_changed","P0 confirmation does not match this world or roster.");
        if(typeof p.world_id==="string"&&p.world_id)world=p.world_id;
        // Original receipts and a safely attributed handback remain available
        // even after the right to place new orders has been lost.
        if(p.control_version||p.hold_operation_id||(p.connection_verified===true&&p.world_verified===true)){
          const scope=this.lite.enterP0(epoch,session,args,world);
          return {scope,session,probes};
        }
      }
      const reason=row(p)&&typeof p.reason==="string"?p.reason:"local_frame_missing";
      if(!transient.has(reason)||performance.now()+200>=deadline)
        throw new PipeError("unavailable_action",reason);
      await wait(175,undefined,{signal:args.signal});
    }
  }

  // The packaged recipe can only call the same validated atomic tools.
  // Its suborders are bound to this world and the user-approved id prefix.
  async acceptance(args:RequestArguments,external:AbortSignal,invoke:(method:string,args:Fields,signal:AbortSignal,world:string)=>Promise<Fields>){
    const {scope,session,probes}=await this.qualify(args);
    const {session_id,player_id,country_id,world_id}=scope,operation_id=args.operationId!;
    if(args.parameters?.expected_world_id!==undefined&&args.parameters.expected_world_id!==world_id)
      throw new PipeError("session_changed","Acceptance cannot move to a new world.");
    const replace=args.parameters?.replace_current===true&&args.parameters?.cancel_confirm===true;
    const requireBusy=args.parameters?.require_busy===true;
    const saved=(key:string)=>this.bridge.continuity?.p0Original(scope,operation_id+"."+key);
    const hint=saved("hold");
    const resume_only=hint!==undefined;
    const live=session.data.p0 as Fields;
    if(!resume_only&&args.parameters?.expected_control_version!==undefined&&
       args.parameters.expected_control_version!==live.control_version)
      throw new PipeError("session_changed","Control version changed before Hold.");
    if(resume_only&&live.hold_operation_id!==operation_id+".hold"){
      const check=await invoke("get_control_state",{session_id,player_id,country_id,p0:true,operation_id:operation_id+".hold"},
        args.signal,world_id);
      return {status:"partial",session_id,player_id,country_id,data:{operation_id,readback_only:true,
        reason:"original_hold_not_current",do_not_retry:true,original:row(check.data)?check.data.operation:undefined}};
    }
    // Never turn a persistent manual Hold into an automatic handback by
    // reusing its prefix. Disk references are not a new authorization.
    if(resume_only|| (session.data.p0 as Fields).hold_operation_id===operation_id+".hold"){
      let recipe=false;
      try{
        const parsed=JSON.parse(hint??"null");
        recipe=parsed?.[0]==="set_construction_mode"&&parsed?.[2]==="acceptance";
      }catch{}
      if(!recipe)throw new PipeError("invalid_request","Use the original control query and explicit release for a manual Hold.");
    }
    const suffix:Record<string,string>={set_construction_mode:".hold",queue_construction:".build",
      set_research:".tech",release_construction_control:".release"};
    const veto=this.bridge.continuity?.p0Stop(scope,operation_id+".hold");
    if(resume_only&&veto&&!recipeRelease(saved("release"))){
      // The user explicitly handed this Hold back. No return to the test
      // recipe, even if the model has an old next_action or a lost reply.
      const check=await invoke("get_control_state",{session_id,player_id,country_id,p0:true,operation_id:veto.release},
        args.signal,world_id);
      return {status:"partial",session_id,player_id,country_id,data:{operation_id,readback_only:true,do_not_retry:true,
        reason:"stop_requested",goal_next:this.next(scope,live),release:live.release_confirmed?"confirmed":"unconfirmed",
        release_operation_id:veto.release,original:row(check.data)?check.data.operation:undefined}};
    }
    const sent:string[]=[];
    for(const [method,tail] of Object.entries(suffix)){
      const key=tail.slice(1),record=saved(key);
      if(record===undefined)continue;
      let match=false;
      try{
        const parsed=JSON.parse(record);
        match=resume_only&&parsed?.[0]===method&&parsed?.[2]==="acceptance"&&parsed?.[3]===replace&&(parsed?.[4]===true)===requireBusy;
      }catch{}
      if(!match)throw new PipeError("invalid_request","Use the original P0 prefix and the same approvals.");
      sent.push(key);
    }
    const call=async(method:string,input:Fields={})=>{
      const invalid={status:"invalid_request",data:{reason:"p0_accept_scope_mismatch"}};
      const quote=paired.has(method),read=method==="get_control_state",session=method==="get_session";
      const player=quote?"paired-read-"+session_id:player_id;
      if((!session&&!quote&&!read&&!Object.hasOwn(suffix,method))||input.p0_accept||
         (method==="set_research"&&!replace&&(input.cancel_confirm||input.replace_current))||
         (input.session_id!==undefined&&input.session_id!==session_id)||
         (input.player_id!==undefined&&input.player_id!==player)||
         (!session&&!quote&&(input.p0!==true||input.country_id!==country_id))||
         (Object.hasOwn(suffix,method)&&(input.operation_id!==operation_id+suffix[method]||
           sent.includes(suffix[method].slice(1)))))return invalid;
      const signal=args.signal;
      signal.throwIfAborted();
      return invoke(method,session?input:{...input,session_id,player_id:player},signal,world_id);
    };
    const recipe=new URL("../P0.mjs",import.meta.url);
    const {runP0}=await import(recipe.href);
    const result=await runP0({call,session_id,player_id,country_id,operation_id,resume_only,signal:args.signal,
      initial_session:session,qualification_probes:probes,replace,sent,requireBusy,
      scan:this.bridge.continuity?.p0Scan(scope,operation_id+".hold")});
    const d=result.data;
    if(d.pending_stage&&d.quote_cursor)
      d.quote_cursor_saved=this.bridge.continuity?.saveP0Scan(scope,operation_id+".hold",d.quote_cursor)===true;
    if(d.pending_stage||d.release==="unconfirmed"||d.release==="confirmed"&&d.seal!=="sealed_and_received"&&!d.delivery?.terminal){
      const hold=operation_id+".hold",stop=this.bridge.continuity?.p0Stop(scope,hold);
      if(!external.aborted&&saved("hold")&&(!stop||stop.release===operation_id+".release")&&
         !["different_release_order","hold_owner_changed","hold_not_confirmed_query_original"].includes(d.reason)){
        const next={...this.op("set"),session_id,player_id,...args.parameters,expected_world_id:world_id,operation_id};
        result.status="pending";
        result.data={pending_stage:d.pending_stage??(d.release==="confirmed"?"delivery":"release"),
          next_action:next,...d,hint:"原验收尚在途，请在授权有效且未叫停时立即按 next_action 续办。禁止改号。"+(d.hint??""),
          resume_tool:this.holdTool,auto_continue:true};
      }
    }
    return result;
  }
}
