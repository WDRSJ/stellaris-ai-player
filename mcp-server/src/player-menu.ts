import { attentionTargets, subjectTargets } from "./attention-links.js";
import { businessGrantIssue, domainActions } from "./p0.js";
import { unsupportedVariant } from "./p0-business.js";
import { actionMenu, automationByRole, automationOptions, galacticActions, type PlayerAction } from "./player-actions.js";

type Row=Record<string,unknown>;
type Route=(method:string)=>{tool:string;op?:string};
type Schema=(method:string)=>Record<string,{isOptional():boolean;readonly options?:unknown}>|undefined;
const record=(v:unknown):v is Row=>typeof v==="object"&&!!v&&!Array.isArray(v);
const fields=(keys:string[],r:Row)=>Object.fromEntries(keys.filter(k=>Object.hasOwn(r,k)&&r[k]!=null).map(k=>[k,r[k]]));
const items=(v:unknown)=>Array.isArray(v)?v.filter(record):[];
import {isAgreementAction,isFederationDraft} from "./p0-business.js";
export const combatArgs:Record<string,string>={direct_attack:"target_fleet_id",follow_fleet:"target_fleet_id",merge:"other_fleet_id",split_ship:"ship_id",
  template_add_one:"design_id",template_remove_one:"design_id",stance:"stance",upgrade:"construction_queue_id",set_home_base:"starbase_id"};
const native=["outpost_probe_fleet_id","outpost_native_valid","outpost_resource_deficit","restricted_by_empire","quote_available","eligibility_checked","submission_reason","reserved_resources_raw","queue_item_id","position","progress_raw","progress_needed_raw","level","district_key","district_level_before","district_level_after","replacement","existing_key","current_key","can_submit","can_land","can_invade","native_land_armies_valid","current_zone_key","buildings_in_current_zone","zone_slot_index","native_valid","native_slot_valid","submission_supported","slot_enabled","selected","available","active_designation_key","automatic","native_append_valid","native_replace_valid","selectable","owned","adoption_met","currently_available","allowed","can_build","option_allowed","approach_locked",
  "auto_research_enabled","manual_template_before","manual_template_if_applied","home_starbase_id","automation_options",
  "invitation_eligible","invitation_willing","acceptance_confirmed","invited_attacker_ids",
  "automation_keys","automation_key_options","snare_design_id",
  "prerequisite_met","option_potential","group_potential","reason","unavailable_reason","native_explanation","cost","effective_cost","estimated_days","estimate_excludes_queue_wait","deficit_raw","stockpile_raw","quote",
  "native_settlement_eligible_now","current_budget_total","amount_raw","total_raw","cost_raw","price_condition","meets_price_now","current_total_raw","selection_available","dialog_step",
  "empire_applicable","availability_state","assigned","current_task","current_target_country_id","acceptance_mode","acceptance_reason","auto_accepted",
  "acceptance","acceptance_scope","acceptance_is_decision","acceptance_favors","native_acceptance_threshold_met","trade_willingness_raw","trade_willingness_percent",
  "assignment_cooldown","incumbent_can_leave","selection_kind","blocked_reason","closes_event","deadline","expires_at","replacement_eligible","replacement_preflight_eligible","effective_cost_raw","saved_raw","remaining_raw","can_cover_price",
  "can_start","can_cancel","append_reason","append_native_explanation","can_activate","project_mode","research_area","cooldown_until","cost_complete"];
// Only the selected source row and its own explicit read filters can supply
// arguments. No order ID, grant, confirmation or replacement is generated.
export function playerMenu(method:string,list:string,row:Row,p:Row,route:Route,schema:Schema,paired=false,stopped=false,policy?:Row){
  const cards:Row[]=[];
  function add(name:string,seed:Row,gate:Row={},extra:string[]=[],read=false){
    const shape=schema(name);
    if(!shape)return;
    // Check the offered queue mode and preserve all original evidence.
    // A valid append or replacement does not make an immediate start valid.
    const probe=name==="order_survey"&&(seed.action==null||seed.action==="collect_data"||seed.action==="excavate_site");
    const invalid=probe&&seed.append_queue===true?gate.native_append_valid!==true:
      probe&&seed.replace_current===true?gate.native_replace_valid!==true:gate.native_valid===false;
    if(!read&&(stopped||gate.submission_supported===false||gate.can_submit===false||gate.allowed===false||
        gate.selectable===false||invalid))return;
    if(!read&&paired){
      if(!policy||policy.release_operation_id||policy.business_ready===false||
         policy.hold_confirmed===false||policy.connection_verified===false||
         policy.scope==="full_strategy"&&!Array.isArray(policy.granted_methods)||
         businessGrantIssue(name,seed,policy.granted_methods))return;
      const actions=record(policy.actions)?policy.actions:undefined;
      const check=actions?.[name];
      if((record(check)&&check.experiment_eligible===false)||unsupportedVariant(name,seed,record(check)?check:{}))return;
    }
    const needed=Object.keys(shape).filter(k=>!["session_id","player_id","country_id","p0"].includes(k)&&!shape[k].isOptional());
    if(shape.fleet_name)needed.push("fleet_id");
    if(shape.planet_name)needed.push("planet_id");
    if(shape.target_country_name)needed.push("target_country_id");
    if(name==="order_build_outpost"||name==="order_fleet_move"&&(!seed.action||seed.action==="use_bypass"))needed.push("target_system_id");
    const params=fields(Object.keys(shape),seed);
    const missing=[...new Set([...needed,...extra])].filter(k=>params[k]==null);
    const evidence=fields(native,gate);
    cards.push({...route(name),read_only:read,params,...(missing.length?{missing}:{}),
      ...(Object.keys(evidence).length?{evidence}:{})});
  }
  const read=(method:string,params:Row)=>add(method,params,{},[],true);
  if(method==="get_fleets"&&list==="rows"&&Array.isArray(p.ship_ids)&&row.membership_verified===true&&row.fleet_id!=null)
    read("get_fleets",{fleet_id:row.fleet_id,composition:true});
  const checkedRefits=new Set<string>();
  function refitChecks(source:Row){
    const check=source.refit_check;
    if(record(check)&&record(check.arguments)){
      const a=check.arguments;
      if(check.method==="get_military_action"&&a.action==="upgrade"&&a.fleet_id!=null&&
         a.fleet_id===source.fleet_id&&!checkedRefits.has("fleet/"+a.fleet_id)){
        checkedRefits.add("fleet/"+a.fleet_id);
        read("get_military_action",{action:"upgrade",fleet_id:a.fleet_id});
      }else if(check.method==="get_military_ship_build_options"&&a.starbase_management===true&&
               a.starbase_id!=null&&a.starbase_id===source.starbase_id&&!checkedRefits.has("station/"+a.starbase_id)){
        checkedRefits.add("station/"+a.starbase_id);
        read("get_military_ship_build_options",{starbase_management:true,starbase_id:a.starbase_id});
      }
    }
    const retrofit=source.retrofit_check;
    if(record(retrofit)&&retrofit.method==="get_fleets"&&record(retrofit.arguments)){
      const a=retrofit.arguments;
      if(a.retrofit_options===true&&a.design_id!=null&&a.template_id!=null&&a.design_id===source.design_id&&
         a.template_id===source.template_id&&!checkedRefits.has("template/"+a.template_id+"/"+a.design_id)){
        checkedRefits.add("template/"+a.template_id+"/"+a.design_id);
        read("get_fleets",{retrofit_options:true,template_id:a.template_id,design_id:a.design_id});
      }
    }
  }
  const business=(action:keyof typeof domainActions,params:Row,gate:Row={})=>
    add("set_domain_control",{action,...params},gate,["operation_id","commit","confirm",...domainActions[action]]);
  function nativeAction(action:PlayerAction,params:Row,gate:Row){
    const card=actionMenu(action,params,paired);
    if(card)add(card.method,card.seed,gate,card.required);
  }
  const fleet_id=row.fleet_id??p.fleet_id, planet_id=row.planet_id??p.planet_id;
  if(method==="get_control_state"&&list==="operations"&&typeof row.operation_id==="string"){
    // A factory witness identifies a ship, not its current fleet. Refresh
    // membership from the native roster even after a merge or a split.
    const ids=row.method==="order_military_action"&&row.action==="reinforce"&&Array.isArray(row.factory_ship_ids)
      ?row.factory_ship_ids:row.method==="build_military_ship"?[row.ship_id]:[];
    const ships=Array.from(new Set(ids.filter(id=>Number.isInteger(id)&&id>=0&&id<0xffffffff)));
    if(ships.length)read("get_fleets",{ship_ids:ships.slice(0,128)});
    if(row.created_template_id!=null&&row.readback_confirmed===true)
      read("get_fleets",{role:"templates",template_id:row.created_template_id});
    if(row.method==="update_ship_design"||row.method==="set_domain_control"&&row.action==="retrofit_fleet_template"){
      const design_id=row.method==="update_ship_design"?row.new_design_id:row.target_design_id;
      if(design_id!=null&&row.readback_confirmed===true){
        read("get_ship_designs",{design_id,detail:true,reference_offset:0,reference_limit:12});
        for(const group of items(row.refit_groups))if(group.target_design_id===design_id)refitChecks(group);
      }
    }
    if(row.method==="order_military_action"&&row.action==="reinforce"){
      for(const link of [...items(row.template_cancellations),...items(row.queue_cancellations)])
        if(typeof link.cancel_operation_id==="string")read("get_control_state",{operation_id:link.cancel_operation_id});
      if(row.fleet_id!=null)read("get_fleets",{fleet_id:row.fleet_id,composition:true,queued_items:true});
      // A paged receipt can retain the witnessed quota change while its
      // recovery candidates are on a later page. Recheck the *written*
      // design (it can differ from the paid design) against the live fleet.
      // With no explicit stage the native reader rejects ambiguous rows.
      let quotaCheck=false;
      for(const option of items(row.template_recovery_candidates)){
        const args=option.arguments;
        if(!record(args)||option.method!=="order_military_action"||args.action!=="template_remove_one"||
           args.fleet_id!==row.fleet_id||args.expected_template_id!==row.template_id||args.design_id==null||
           args.stage_index==null||args.expected_desired!==option.desired_now)continue;
        read("get_military_action",fields(["action","fleet_id","design_id","stage_index","expected_desired","expected_template_id"],args));
        if(args.design_id===row.quota_change_design_id)quotaCheck=true;
      }
      if(row.paid_join_raised_satisfied_quota===true&&row.fleet_id!=null&&row.template_id!=null){
        read("get_fleets",{fleet_id:row.fleet_id,composition:true});
        if(!quotaCheck&&row.quota_change_design_id!=null&&typeof row.quota_before_join==="number"&&
           row.quota_before_join>0&&row.quota_after_join===row.quota_before_join+1)
          read("get_military_action",{action:"template_remove_one",fleet_id:row.fleet_id,design_id:row.quota_change_design_id,
            expected_desired:row.quota_after_join,expected_template_id:row.template_id});
      }
    }
    if(row.method==="order_military_action"&&row.action==="template_remove_one")
      for(const link of items(row.template_cancelled_orders))
        if(typeof link.original_operation_id==="string")read("get_control_state",{operation_id:link.original_operation_id});
    if(row.method==="set_domain_control"&&row.action==="cancel_queue"){
      if(typeof row.original_operation_id==="string")read("get_control_state",{operation_id:row.original_operation_id});
      if(row.reinforcement_cancellation===true&&row.reinforcement_fleet_id!=null)
        read("get_fleets",{fleet_id:row.reinforcement_fleet_id,composition:true,queued_items:true});
    }
    for(const key of ["diplomatic_receipt","army_receipt","detail_receipt"]){
      const page=row[key],offset=record(page)?page.next_offset:row[key+"_offset"];
      if(typeof offset==="number"&&Number.isSafeInteger(offset)&&offset>=0)
        read("get_control_state",{operation_id:row.operation_id,[key+"_offset"]:offset,
          ...(key==="detail_receipt"&&record(page)?{detail_version:page.version}:{})});
    }
  }
  // Use the same action metadata as discovery. Missing or stale observations
  // must not turn into an invented toggle state, target or legal quote.
  const choice=(action:PlayerAction,seed:Row={})=>nativeAction(action,seed,{});
  if(method==="get_fleets"&&list==="fleets"&&row.fleet_id!=null){
    const fleet_id=row.fleet_id;
    for(const a of ["disband_fleet","activate_cloaking","deactivate_cloaking"] as const)
      if(row["can_"+a]===true)choice(a,{fleet_id});
    if(typeof row.force_evasive_pathfinding==="boolean")
      choice("set_force_evasive_pathfinding",{fleet_id,enabled:!row.force_evasive_pathfinding});
    if(row.rally_troops_available===true&&typeof row.rally_troops==="boolean")
      choice("toggle_fleet_rally_troops",{fleet_id,enabled:!row.rally_troops});
    for(const m of items(row.mission_options))
      if(m.available===true&&typeof m.mission_key==="string"&&m.selected!==true)
        nativeAction("switch_fleet_mission",{fleet_id,mission_key:m.mission_key},m);
    for(const option of items(row.bombardment_options))
      if(option.available===true&&typeof option.bombardment_stance==="string"&&option.selected!==true)
        nativeAction("set_bombardment_stance",{fleet_id,bombardment_stance:option.bombardment_stance},option);
    if(Number.isInteger(row.automation_group)&&Array.isArray(row.automation_keys)&&
       Array.isArray(row.automation_key_options)&&row.controlled!==false&&row.owned!==false)
      nativeAction("set_fleet_automation",{automation_group:row.automation_group},row);
    const stance=row.space_fauna_growth_stance;
    if(stance===0||stance===1)choice("set_space_fauna_growth_stance",{fleet_id,stance:1-stance});
    if(typeof row.can_disband_fleet==="boolean")choice("rename_fleet",{fleet_id});
  }
  if(method==="get_fleets"&&p.role==="templates"){
    if(row.can_create_fleet_template===true)choice("create_fleet_template");
    if(list==="templates"&&row.template_id!=null){
      const template_id=row.template_id;
      read("get_fleets",{role:"templates",template_id});
      for(const a of ["copy_fleet_template","destroy_fleet_template","overwrite_fleet_template"] as const)
        if(row["can_"+a]===true)nativeAction(a,{template_id},row);
    }
  }
  if(method==="get_military_ship_build_options"&&p.starbase_management===true&&row.starbase_id!=null)
    for(const a of ["downgrade_starbase","dismantle_starbase"] as const)
      if(row["can_"+a]===true)choice(a,{starbase_id:row.starbase_id});
  if(method==="get_situations"&&list==="archaeological_sites"&&row.excavator_fleet_id!=null&&row.site_id!=null)
    choice("leave_archaeological_site",{site_id:row.site_id});
  if(method==="get_diplomacy"&&list==="first_contacts"&&row.first_contact_id!=null){
    if(typeof row.tracked==="boolean")choice("track_first_contact",{first_contact_id:row.first_contact_id,enabled:!row.tracked});
    if(typeof row.pinned==="boolean")choice("pin_first_contact",{first_contact_id:row.first_contact_id,enabled:!row.pinned});
  }
  if(method==="get_government"&&p.archive==="vivarium"&&list==="vivarium_critters"&&row.vivarium_critter_id!=null){
    if(row.can_cull===true)choice("cull_vivarium_critter",{vivarium_critter_id:row.vivarium_critter_id});
    if(typeof row.ship_category_key==="string"&&typeof row.category_auto_culling==="boolean")
      choice("configure_auto_culling",{ship_category_key:row.ship_category_key,enabled:!row.category_auto_culling});
  }
  if(method==="get_government"&&p.archive===true){
    if(row.vivarium_available===true)read("get_government",{archive:"vivarium"});
    if(typeof row.auto_culling==="boolean"){
      choice("configure_auto_culling",{enabled:!row.auto_culling});
      for(const c of items(row.culling_categories))
        if(typeof c.ship_category_key==="string"&&typeof c.enabled==="boolean")
          choice("configure_auto_culling",{enabled:!c.enabled,ship_category_key:c.ship_category_key});
    }
    if(typeof row.auto_buy==="boolean")choice("configure_auto_buy",{enabled:!row.auto_buy});
    if(row.exhibit_id!=null){
      const exhibit_id=row.exhibit_id;
      if(row.location==="display"&&row.exhibit_state===1&&!row.specimen_key)choice("unlock_exhibit",{exhibit_id});
      if(row.specimen_key){
        choice("sell_specimen",{exhibit_id});
        if(row.location==="storage")choice("display_specimen",{exhibit_id});
        if(row.location==="display"){
          choice("store_specimen",{exhibit_id});
          if(row.exhibit_state===2&&typeof row.activated==="boolean")choice("toggle_exhibit",{exhibit_id,enabled:!row.activated});
        }
      }
    }
  }
  if(method==="get_government"&&p.civic_targets===true){
    if(list==="data"){
      choice("rename_country");
      if(record(row.crisis_progression)&&row.crisis_progression.active===true)
        read("get_situations",{projects:true});
      if(record(row.ruler_titles))choice("rename_ruler_titles",{heir:false});
      if(record(row.heir_titles))choice("rename_ruler_titles",{heir:true});
      if(row.ideology_id!=null)choice("rename_ideology",{ideology_id:row.ideology_id});
      for(const network of items(row.waystation_networks))if(network.waystation_network_id!=null)
        choice("rename_waystation_network",{waystation_network_id:network.waystation_network_id});
      if(Array.isArray(row.council_position_definitions))
        for(const position_key of row.council_position_definitions)if(typeof position_key==="string"&&position_key)
          choice("unlock_council_position",{position_key});
      if(record(row.election)){
        if(row.election.active===false&&record(row.emergency_election))
          nativeAction("emergency_election",{},row.emergency_election);
        if(row.election.manual_selection===true&&Array.isArray(row.election.candidate_leader_ids)){
          for(const leader_id of new Set([...row.election.candidate_leader_ids,row.election.incumbent_leader_id]))
            if(Number.isSafeInteger(leader_id))choice("elect_ruler",{leader_id});
        }
      }
    }
    const support=list==="election.support_candidates"?[row]:record(row.election)?items(row.election.support_candidates):[];
    for(const candidate of support)if(candidate.leader_id!=null)
      nativeAction("support_election_candidate",{leader_id:candidate.leader_id},candidate);
    for(const faction of list==="factions"?[row]:items(row.factions)){
      const faction_id=faction.faction_id;
      if(faction_id==null)continue;
      choice("rename_faction",{faction_id});
      for(const option of items(faction.actions))if(typeof option.action_key==="string"&&option.action_key)
        nativeAction("faction_action",{faction_id,action_key:option.action_key},option);
    }
    for(const relation of list==="patron_relations"?[row]:items(row.patron_relations)){
      for(const option of items(relation.accords))if(relation.relation_id!=null&&option.active_accord!=null)
        nativeAction("activate_accord",{relation_id:relation.relation_id,active_accord:option.active_accord},option);
      const {relation_id,calling,next_completion}=relation;
      if(relation_id==null||relation.callings_readable!==true)continue;
      if(record(calling)&&calling.native_valid===true&&calling.completed===false&&calling.calling_key)
        nativeAction("reject_calling",{relation_id,calling_key:calling.calling_key},calling);
      if(record(next_completion)&&next_completion.native_valid===true&&next_completion.completion_id!=null&&next_completion.completion_key_id!=null)
        nativeAction("confirm_calling_completion",{relation_id,...fields(["completion_key_id","completion_id"],next_completion)},next_completion);
    }
  }
  if(method==="get_government"&&list==="council_positions"&&row.position_id!=null)
    choice("rename_council_titles",{position_id:row.position_id});
  if(method==="get_galaxy"&&p.sectors===true&&(list==="sectors"||list==="sector")){
    const sector_id=row.sector_id;
    if(sector_id!=null){
      choice("rename_sector",{sector_id});
      if(typeof row.auto_expand==="boolean")choice("set_sector_auto_expand",{sector_id,enabled:!row.auto_expand});
      if(row.is_core===false)choice("delete_sector",{sector_id});
      // An adjacent system must be selected by the player. Do not pick one
      // from an unrelated page or identify it by a planet reference.
      choice("add_to_sector",{sector_id});
      if(Array.isArray(row.known_system_ids))
        for(const system_id of row.known_system_ids)if(Number.isSafeInteger(system_id))
          choice("remove_from_sector",{sector_id,system_id});
    }
    for(const colony of items(row.colonies)){
      const planet_id=colony.planet_id;
      if(planet_id==null)continue;
      if(colony.carrier_type==="planet")choice("rename_planet",{planet_id});
      if(typeof colony.colony_automation==="boolean")
        choice("set_colony_automation",{planet_id,enabled:!colony.colony_automation});
      if(row.unassigned===true)choice("create_sector",{planet_id});
      if(sector_id!=null&&row.capital_planet_id!==planet_id)
        choice("move_sector_capital",{sector_id,planet_id});
    }
  }
  if(method==="get_star_systems"&&list==="systems"&&row.owned_by_empire===true&&row.system_id!=null)
    choice("rename_system",{system_id:row.system_id});
  if(method==="get_leaders"&&list==="hired_leaders"&&row.leader_id!=null)choice("rename_leader",{leader_id:row.leader_id});
  if(method==="get_armies"&&list==="armies"&&row.army_id!=null)choice("rename_army",{army_id:row.army_id});
  if(method==="get_fleets"&&list==="fleets"&&row.controlled===true){
    if(row.ship_id!=null&&row.is_colonizer===true&&typeof row.pending_automation==="boolean"&&
       (row.pending_designation_key===null||typeof row.pending_designation_key==="string")){
      // Preserve the current designation on automation changes. Omission
      // selects automatic designation, so never infer it from a missing key.
      choice("set_pending_colony_designation",{ship_id:row.ship_id,enabled:!row.pending_automation,
        designation_key:row.pending_designation_key??undefined});
    }
    if(row.ship_count===1&&row.ship_id!=null)choice("rename_ship",{ship_id:row.ship_id});
    else for(const ship of items(row.ships))if(ship.ship_id!=null)choice("rename_ship",{ship_id:ship.ship_id});
  }
  if(method==="get_fleets"&&list==="rows"&&p.composition===true&&p.ship_roster===true&&
      row.ship_id!=null&&fleet_id!=null&&fleet_id===p.fleet_id)choice("rename_ship",{ship_id:row.ship_id});
  if(method==="get_fleets"&&list==="owned_megastructures.items"&&row.megastructure_id!=null){
    const megastructure_id=row.megastructure_id;
    const price=(table:unknown,key:string)=>record(table)&&record(table[key])?{cost_raw:table[key]}:{};
    if(Array.isArray(row.overclock_options))for(const key of row.overclock_options)
      if(typeof key==="string"&&key&&key!==row.overclock_key)
        nativeAction("overclock_megastructure",{megastructure_id,overclock_key:key},price(row.overclock_costs_raw,key));
    if(Array.isArray(row.modules)){
      const occupied=new Set<number>();
      for(const slot of items(row.modules)){
        const {slot_index,module_key}=slot;
        if(typeof slot_index!=="number"||!Number.isSafeInteger(slot_index)||slot_index<0)continue;
        occupied.add(slot_index);
        if(typeof module_key==="string"&&module_key)
          choice("dismantle_megastructure_module",{megastructure_id,slot_index,module_key});
      }
      const capacity=row.module_capacity;
      if(typeof capacity==="number"&&Number.isSafeInteger(capacity)&&capacity>0&&Array.isArray(row.module_options)){
        // Avoid the module × slot cross product. A unique free slot is
        // unambiguous. Otherwise leave slot_index for the player to select.
        let first:number|undefined,more=false;
        for(let i=0;i<capacity;++i)if(!occupied.has(i)){
          if(first!==undefined){more=true;break;}
          first=i;
        }
        if(first!==undefined)for(const key of row.module_options)if(typeof key==="string"&&key)
          nativeAction("build_megastructure_module",{megastructure_id,module_key:key,...(more?{}:{slot_index:first})},
            price(row.module_costs_raw,key));
      }
    }
  }
  if(method==="get_status"&&list==="attention"){
    for(const {method:name,params} of attentionTargets(row))
      if(name!=="get_status"||params.attention_id!==p.attention_id)read(name,params);
  }
  if(method==="get_status"&&list==="data"){
    const destinations=[...items(row.detail_queries),...items(record(row.outliner)?row.outliner.detail_queries:[])];
    for(const dest of destinations){
      if(typeof dest.method!=="string"||!dest.method.startsWith("get_"))continue;
      const args=record(dest.params)?dest.params:{};
      if(dest.method==="get_status"&&args.outliner===true&&row.outliner)continue;
      read(dest.method,args);
    }
  }
  if(method==="get_government"&&list==="data"&&p.civics===true&&row.submission_supported===true&&row.selectable===true)
    nativeAction("reform_government_civics",fields(["add_civics","remove_civics","authority_key"],p),row);
  if(method==="get_government"&&list==="authority_options"&&row.authority_key!=null)
    read(method,{civics:true,authority_key:row.authority_key});
  if(typeof row.operation_id==="string"&&["operations","terminal_orders","active_orders","dsh_orders"].includes(list))
    read("get_control_state",{operation_id:row.operation_id});
  if(method==="get_galaxy"&&list==="known_empires"&&row.country_id!=null)
    read("get_diplomacy",{target_country_id:row.country_id});
  if(method==="get_galaxy"&&list==="systems"&&row.system_id!=null){
    const system_id=row.system_id;
    read("get_star_systems",{system_id,detail:true});
    read("get_galaxy",{center_system_id:system_id,jumps:1});
    if(record(row.next_lanes))read("get_galaxy",row.next_lanes);
    if(row.starbase_count!=null&&Number(row.starbase_count)>0)read("get_military_ship_build_options",{system_id});
    if(row.has_anomaly===true)read("get_star_systems",{purpose:"bodies",system_id});
  }
  if(method==="get_galaxy"&&p.sectors===true){
    if(list==="sectors"){
      if(row.unassigned===true)read("get_galaxy",{sectors:true,unassigned:true});
      else if(row.sector_id!=null)read("get_galaxy",{sectors:true,sector_id:row.sector_id});
    }
    if(list==="sector")for(const colony of items(row.colonies))
      if(colony.colony_id!=null)read("get_colonies",{colony_id:colony.colony_id});
  }
  if(method==="get_economy"&&list==="resources"&&typeof row.resource_key==="string"){
    for(const period of ["current","last"])read("get_economy",{breakdown:true,resource_key:row.resource_key,period});
    read("get_economy",{market:true,resource_key:row.resource_key});
  }
  if(method==="get_economy"&&p.market===true){
    const pair=fields(["resource_key","trade_side"],row);
    if(p.market_view==="history"){
      if(row.trade_id!=null)read("get_economy",{market:true,trade_id:row.trade_id});
      return cards;
    }
    if(list==="rows"&&p.amount!=null){
      business("monthly_trade_add",{...pair,...fields(["amount","price"],record(row.arguments)?row.arguments:p)},row);
    }else if(list==="rows"){
      business("market_trade",record(row.arguments)?fields(["resource_key","trade_side","multiplier"],row.arguments):
        {...pair,multiplier:row.multiplier??p.multiplier??1},row);
      if(row.monthly_add_supported!==false)business("monthly_trade_add",pair);
    }
    if(list==="monthly_trades"){
      read("get_economy",{market:true,market_view:"history",trade_id:row.trade_id});
      if(p.trade_id==null)read("get_economy",{market:true,trade_id:row.trade_id});
      if(row.update_supported!==false){
        const edit=row.proposed_update;
        if(record(edit)&&record(edit.arguments)&&edit.can_update===true)
          business("monthly_trade_update",fields(["trade_id","amount","price"],edit.arguments),edit);
        else add("get_economy",{market:true,...fields(["trade_id","price"],row)},row,["amount"],true);
      }
      if(row.remove_supported!==false&&row.can_remove!==false)business("monthly_trade_remove",fields(["trade_id"],row),row);
    }
  }
  if(method==="get_star_systems"&&list==="systems"){
    const system_id=row.system_id,target_system_id=system_id;
    if(p.purpose==="science_tasks"||p.purpose==="planet_killer_targets"){
      const killer=p.purpose==="planet_killer_targets";
      const a=row.arguments;
      if(row.native_valid===true&&record(a)&&a.action===row.action&&a.fleet_id===(killer?p.fleet_id:p.science_fleet_id)&&
         row.fleet_id===a.fleet_id&&a.commit===true&&system_id===p.system_id&&Array.isArray(row.queue_modes)){
        const task=a.action;
        const same=(key:string)=>row[key]!=null&&a[key]===row[key];
        if(killer!==(task==="use_planet_killer"))return cards;
        if(task==="use_planet_killer"&&same("planet_id")||
           task==="explore_astral_rift"&&same("astral_rift_id")||
           task==="initiate_cosmic_storm"&&same("planet_id")||
           task==="sustain_cosmic_storm"&&same("planet_id")&&same("storm_id")||
           task==="send_gravity_snare"&&same("system_id")&&same("target_fleet_id")&&row.snare_design_id!=null)
          for(const queue_mode of ["append","replace"])if(row.queue_modes.includes(queue_mode))
            nativeAction(task,{...a,queue_mode},row);
      }
      return cards;
    }
    if(p.purpose==="projects"||p.purpose==="debris"){
      if(row.project_id!=null)read("get_situations",{projects:true,project_id:row.project_id});
      if(row.collect_data_available===true&&row.project_id!=null){
        const gate=record(row.collect_data_check)?row.collect_data_check:{};
        const selection={project_id:row.project_id,fleet_id:p.science_fleet_id};
        if(p.science_fleet_id==null||gate.fleet_id===p.science_fleet_id){
          if(p.science_fleet_id==null||gate.native_valid===true)nativeAction("collect_data",selection,gate);
          if(gate.native_append_valid===true)nativeAction("collect_data",{...selection,append_queue:true},gate);
          if(gate.native_replace_valid===true)nativeAction("collect_data",{...selection,replace_current:true},gate);
        }
        if(p.science_fleet_id==null)nativeAction("collect_data",{target_system_id},gate);
      }
      if(row.debris_id!=null&&p.purpose==="projects")read("get_star_systems",{purpose:"debris",system_id,science_fleet_id:p.science_fleet_id});
      return cards;
    }
    if(p.route_fleet_id!=null){
      read("get_star_systems",{system_id,detail:true});
      if(row.step!==0&&system_id===p.system_id)
        add("order_fleet_move",{fleet_id:p.route_fleet_id,target_system_id},row,["operation_id"]);
      return cards;
    }
    if(system_id!=null&&system_id===p.system_id&&typeof row.restricted_by_empire==="boolean"){
      const check=row.restriction_check;
      if(record(check)&&check.action==="set_system_restriction"&&
          check.native_valid===true&&check.submission_supported===true&&record(check.arguments)&&
          check.arguments.action===check.action&&check.arguments.system_id===system_id&&
          check.arguments.restricted===!row.restricted_by_empire&&check.arguments.commit===true)
        nativeAction("set_system_restriction",check.arguments,{...check,restricted_by_empire:row.restricted_by_empire});
    }
    if(row.planet_id!=null&&p.purpose!=null)
      read("get_colonization_options",{planet_id:row.planet_id});
    if(row.body_details_truncated===true)read("get_star_systems",{purpose:"bodies",system_id});
    if(system_id!=null&&(row.storm_id!=null||row.has_astral_rift===true||p.system_id===system_id))
      add("get_star_systems",{system_id,purpose:"science_tasks",science_fleet_id:p.science_fleet_id,
        available_only:true},{},["science_fleet_id"],true);
    for(const key of ["project_query","debris_query"])
      if(record(row[key]))read("get_star_systems",{...row[key],science_fleet_id:p.science_fleet_id});
    const pathFleet=p.science_fleet_id??p.constructor_fleet_id;
    if(pathFleet!=null)read("get_star_systems",{system_id,route_fleet_id:pathFleet});
    const survey=(check:unknown,planet_id?:unknown)=>{
      if(!record(check)||system_id==null||check.fleet_id==null||check.planet_id!==planet_id||
         (p.science_fleet_id!=null&&check.fleet_id!==p.science_fleet_id))return;
      const seed={fleet_id:check.fleet_id,target_system_id,...(planet_id==null?{}:{planet_id})};
      if(check.native_valid===true&&check.can_start!==false)
        add("order_survey",seed,check,["operation_id"]);
      if(check.native_append_valid===true)
        add("order_survey",{...seed,append_queue:true},check,["operation_id"]);
    };
    if(row.planet_id==null&&row.surveyed!==true)survey(row.survey_check);
    const surveyBodies=row.planet_id!=null?[row]:items(row.planets);
    for(const planet of surveyBodies)if(planet.planet_id!=null&&planet.surveyed===false)
      survey(planet.survey_check,planet.planet_id);
    if(system_id!=null&&row.surveyed===false&&!record(row.survey_check)){
      if(p.science_fleet_id==null)read("get_fleets",{role:"science"});
      add("get_star_systems",{system_id,science_fleet_id:p.science_fleet_id,detail:true},{},["science_fleet_id"],true);
    }
    if(system_id!=null&&p.constructor_fleet_id!=null){
      // Only the requested constructor's exact native quote is useful here.
      // A map row can legitimately omit large MOD cost tables. Fetch the
      // exact system again instead of constructing a blank-price order.
      const exact=row.outpost_probe_fleet_id===p.constructor_fleet_id&&
        row.can_build_outpost===true&&row.outpost_native_valid===true&&
        row.cost_complete===true&&record(row.cost_raw)&&row.detail_omitted!==true&&
        record(row.outpost_resource_deficit)&&(!paired||!Object.keys(row.outpost_resource_deficit).length);
      if(exact)add("order_build_outpost",{fleet_id:p.constructor_fleet_id,target_system_id},
        {...row,can_build:true,effective_cost:row.outpost_effective_cost},["operation_id"]);
      else if(row.can_build_outpost!==false)
        read("get_star_systems",{system_id,constructor_fleet_id:p.constructor_fleet_id,detail:true});
    }
    for(const check of items(row.research_system_checks))if(record(check.arguments)&&check.submission_supported!==false)
      add("order_survey",check.arguments,check,["commit","operation_id"]);
    for(const anomaly of items(row.anomalies))if(anomaly.planet_id!=null){
      const checks=items(anomaly.research_checks);
      if(checks.length){
        for(const check of checks)if(record(check.arguments)&&check.submission_supported!==false)
          add("order_survey",check.arguments,check,["commit","operation_id"]);
      }else add("order_survey",{action:"research_anomaly",fleet_id:p.science_fleet_id,planet_id:anomaly.planet_id},
        {},["fleet_id","commit","operation_id"]);
    }
    if(row.navigation_submission_supported===true){
      const canNavigate=(key:string)=>Array.isArray(row.navigation_actions)?row.navigation_actions.includes(key):!paired;
      for(const planet of items(row.planets))if(planet.planet_id!=null&&canNavigate("orbit_planet"))
        add("order_fleet_move",{action:"orbit_planet",planet_id:planet.planet_id,commit:true},planet,["fleet_id","operation_id"]);
      for(const bypass of items(row.bypasses))if(bypass.bypass_id!=null){
        if(canNavigate("explore_bypass"))add("order_fleet_move",{action:"explore_bypass",bypass_id:bypass.bypass_id,commit:true},bypass,["fleet_id","operation_id"]);
        if(canNavigate("use_bypass"))for(const destination of items(bypass.destinations))
          add("order_fleet_move",{action:"use_bypass",bypass_id:bypass.bypass_id,commit:true,...fields(["target_system_id","destination_bypass_id"],destination)},
            bypass,["fleet_id","operation_id"]);
      }
    }
    read("get_star_systems",{system_id,detail:true,...fields(["science_fleet_id"],p)});
    read("get_special_expansion_options",{target_system_id});
    read("get_special_expansion_options",{station_type:"all",target_system_id});
    read("get_claim",{system_id});
  }
  if(method==="get_fleets"&&list==="rows"&&p.retrofit_options===true){
    const template_id=row.template_id??p.template_id;
    if(template_id==null)return cards;
    const query={retrofit_options:true,template_id};
    if(row.design_id==null)read(method,query);
    else if(row.target_design_id==null)read(method,{...query,design_id:row.design_id});
    else{
      if(p.target_design_id==null)read(method,{...query,design_id:row.design_id,target_design_id:row.target_design_id});
      if(row.selectable===true&&record(row.arguments)&&row.arguments.action==="retrofit_fleet_template"&&
         row.arguments.template_id===template_id&&row.arguments.design_id===p.design_id&&
         row.arguments.target_design_id===row.target_design_id)nativeAction("retrofit_fleet_template",row.arguments,row);
    }
    if(row.fleet_id!=null)read(method,{fleet_id:row.fleet_id,composition:true});
    return cards;
  }
  if(method==="get_fleets"&&list==="rows"&&p.composition===true&&fleet_id!=null&&fleet_id===p.fleet_id){
    if(p.ship_roster===true){
      if(row.ship_id!=null){
        choice("rename_ship",{ship_id:row.ship_id});
        choice("set_ship_design_upgrade_target",{fleet_id,ship_id:row.ship_id});
      }
      if(record(row.split_query)&&row.split_query.ship_id===row.ship_id&&row.split_query.fleet_id===fleet_id)
        read("get_military_action",{action:"split_ship",fleet_id,ship_id:row.ship_id});
      read("get_fleets",{fleet_id,composition:true});
    }else if(p.queued_items===true){
      if(row.queue_item_id!=null&&row.queue_id!=null&&row.paid_order_link_verified===true&&row.submission_supported===true){
        for(const check of items(row.actions)){
          if(!record(check.arguments)||check.arguments.queue_item_id!==row.queue_item_id||check.native_valid!==true)continue;
          const action=check.arguments.action;
          if(action==="cancel_queue"||action==="raise_queue"||action==="lower_queue")
            business(action,{queue_item_id:row.queue_item_id},check);
        }
      }
      if(row.starbase_id!=null)read("get_military_ship_build_options",{starbase_management:true,starbase_id:row.starbase_id,category:"shipyard_queue"});
      read("get_fleets",{fleet_id,composition:true});
    }else{
      read("get_fleets",{fleet_id,composition:true,ship_roster:true});
      if(row.incoming_roster_verified===true&&Array.isArray(row.incoming_fleet_ids))
        for(const parent of row.incoming_fleet_ids)
          if(Number.isInteger(parent)&&parent>=0&&parent<0xffffffff&&parent!==fleet_id)
            read("get_fleets",{fleet_id:parent,composition:true,ship_roster:true});
      if(typeof row.queued_count==="number"&&row.queued_count>0)read("get_fleets",{fleet_id,composition:true,queued_items:true});
      if(row.design_id!=null&&Number(row.desired_count)>0)read("get_fleets",{fleet_id,retrofit_options:true,design_id:row.design_id});
      if(row.template_edit_target_exact!==false&&row.design_id!=null&&row.stage_index!=null&&typeof row.desired_count==="number")
        for(const action of ["template_add_one","template_remove_one"])if(action==="template_add_one"||row.desired_count>0)
          read("get_military_action",{action,fleet_id,design_id:row.design_id,stage_index:row.stage_index,expected_desired:row.desired_count,
            ...(row.template_id!=null?{expected_template_id:row.template_id}:{})});
    }
    return cards;
  }
  if(method==="get_fleets"&&list==="items"&&p.list_key==="native_orders"&&record(row.cancel_arguments)&&
     row.cancel_arguments.fleet_id===p.fleet_id&&row.cancel_arguments.native_order_id===row.native_order_id)
    add(row.cancel_method==="order_fleet_move"?"order_fleet_move":"order_build_special_expansion",row.cancel_arguments,row,["operation_id"]);
  if(method==="get_fleets"&&list==="fleets"){
    if(p.role==="attack_targets"||p.role==="follow_targets"){
      add("get_military_action",{action:p.role==="follow_targets"?"follow_fleet":"direct_attack",target_fleet_id:row.target_fleet_id??fleet_id},row,["fleet_id"],true);
      return cards;
    }
    if(p.fleet_id!=null||row.role==="military")read("get_fleets",{role:"attack_targets"});
    if(p.fleet_id!=null){
      read("get_fleets",{role:"follow_targets"});
      if(record(row.detail_lists)&&row.detail_lists.native_orders!=null)
        read("get_fleets",{fleet_id,detail:true,list_key:"native_orders",list_offset:0});
      if(Array.isArray(row.native_orders))for(const order of row.native_orders)
        if(record(order)&&record(order.cancel_arguments)&&order.cancel_arguments.fleet_id===fleet_id&&
           order.cancel_arguments.native_order_id===order.native_order_id)
          add(order.cancel_method==="order_fleet_move"?"order_fleet_move":"order_build_special_expansion",order.cancel_arguments,order,["operation_id"]);
      read("get_military_action",{fleet_id,action:"clear_orders"});
      read("get_military_action",{fleet_id,action:"go_mia",mia_type:"return_home"});
      if(row.role!=="military")add("get_military_action",{action:"follow_fleet",fleet_id},{},["target_fleet_id"],true);
      if(Array.isArray(row.stance_options))for(const stance of row.stance_options)
        add("get_military_action",{fleet_id,action:"stance",stance},row,[],true);
    }
    read("get_fleets",{fleet_id,detail:true});
    if(fleet_id!=null){
      read("get_fleets",{fleet_id,composition:true});
      if(row.template_id!=null||row.fleet_template_id!=null||row.role==="military")
        read("get_fleets",{fleet_id,retrofit_options:true});
    }
    add("get_star_systems",{route_fleet_id:fleet_id},{},["system_id"],true);
    const science=row.role==="science"||row.can_survey===true||row.is_science===true;
    const constructor=row.is_constructor===true||row.role==="constructor";
    if(science||constructor||Array.isArray(row.automation_options)){
      const automation_options=Array.isArray(row.automation_options)?row.automation_options:
        science&&constructor?[...automationOptions]:[...(science?automationByRole.science:automationByRole.constructor)];
      const missing=["commit","operation_id"];
      if(!automation_options.includes("survey"))missing.push("automation_options");
      const busy=Number(row.native_order_count)>0||Array.isArray(row.native_orders)&&row.native_orders.length>0;
      const modes=busy?[{append_queue:true},{replace_current:true}]:[{}];
      if(automation_options.length&&row.controlled!==false&&row.owned!==false)
        for(const mode of modes)add("order_survey",{action:"auto_survey",fleet_id,...mode},{automation_options},missing);
    }
    if(row.planet_killer_weapon&&row.system_id!=null)
      read("get_star_systems",{purpose:"planet_killer_targets",fleet_id,system_id:row.system_id});
    if(science){
      if(row.system_id!=null)
        read("get_star_systems",{purpose:"science_tasks",science_fleet_id:fleet_id,system_id:row.system_id,available_only:true});
      read("get_star_systems",{science_fleet_id:fleet_id,purpose:"unsurveyed",...(row.system_id!=null?{from_system_id:row.system_id}:{})});
      add("order_survey",{action:"assign_scientist",fleet_id},{},["leader_id","commit","operation_id"]);
    }
    if(constructor){
      read("get_special_expansion_options",{fleet_id,menu_only:true});
      read("get_special_expansion_options",{fleet_id});
      read("get_special_expansion_options",{fleet_id,station_type:"all"});
      read("get_star_systems",{constructor_fleet_id:fleet_id,purpose:"outpost",...(row.system_id!=null?{from_system_id:row.system_id}:{})});
    }
    if(row.is_colonizer===true)read("get_colonization_options",{});
    if(row.role==="military"){
      if(p.fleet_id!=null&&row.controlled!==false&&row.owned!==false)
        read("get_military_ship_build_options",{starbase_management:true});
      if(row.in_combat===true){
        add("get_military_action",{fleet_id,action:"retreat"},{},[],true);
        if(Array.isArray(row.combat_target_fleet_ids))for(const target_fleet_id of row.combat_target_fleet_ids)
          add("get_military_action",{action:"direct_attack",target_fleet_id},{},["fleet_id"],true);
      }
      const choices=schema("get_military_action")?.action?.options;
      if(row.in_combat!==true&&p.fleet_id!=null&&Array.isArray(choices))for(const action of choices){
        if(typeof action!=="string"||action==="clear_orders"||action==="go_mia"||(action==="stance"&&Array.isArray(row.stance_options)))continue;
        add("get_military_action",{fleet_id,action},{},action!=="upgrade"&&combatArgs[action]?[combatArgs[action]]:[],true);
      }else if(row.in_combat!==true)read("get_military_action",{fleet_id});
    }
    add("order_fleet_move",{fleet_id});
  }
  if(method==="get_special_expansion_options"&&list==="options"&&record(row.site_query))
    read(method,fields(["fleet_id","type"],row.site_query));
  if(method==="get_special_expansion_options"&&list==="builders"&&record(row.menu_query))
    read(method,fields(["fleet_id","menu_only"],row.menu_query));
  if(method==="get_special_expansion_options"&&list==="builders"&&Array.isArray(row.orders))
    for(const order of row.orders)if(record(order)&&record(order.cancel_arguments)&&
       order.cancel_arguments.fleet_id===fleet_id&&order.cancel_arguments.native_order_id===order.native_order_id)
      add("order_build_special_expansion",order.cancel_arguments,order,["operation_id"]);
  if(method==="get_special_expansion_options"&&list==="candidates"&&record(row.arguments)&&!row.arguments.station_type&&row.arguments.type)
    add("order_build_special_expansion",fields(["fleet_id","target_system_id","type","planet_id","toward_system_id","append_queue","replace_current"],row.arguments),row,["target_system_id","type"]);
  if(method==="get_special_expansion_options"&&(list==="options"||list==="candidates")&&record(row.arguments)&&row.arguments.station_type)
    add("order_build_outpost",fields(["fleet_id","target_system_id","planet_id","station_type","append_queue","replace_current"],row.arguments),row,["station_type","planet_id"]);
  if(method==="get_special_expansion_options"&&(list==="dismantle_option"||list==="abort_dismantle_option")&&
     row.submission_supported!==false&&record(row.arguments)&&row.arguments.megastructure_id===p.megastructure_id&&
     (row.arguments.action==="dismantle"||row.arguments.action==="abort_dismantle")&&list===row.arguments.action+"_option")
    nativeAction(row.arguments.action,row.arguments,row);
  if(method==="get_special_expansion_options"&&list==="options"&&record(row.arguments)&&row.arguments.action==="upgrade")
    nativeAction("upgrade",row.arguments,row);
  if(method==="get_planets"&&p.management===true&&p.section==="population"&&row.pop_group_id!=null){
    const colony_id=row.colony_id??p.colony_id;
    const group={management:true,section:"population",colony_id,pop_group_id:row.pop_group_id};
    if(p.pop_group_id==null)read(method,group);
    else{
      if(row.next_assignment_offset!=null)read(method,{...group,assignment_offset:row.next_assignment_offset});
      for(const job of items(row.assigned_jobs))if(job.job_id!=null)
        read(method,{management:true,section:"jobs",colony_id,job_id:job.job_id});
      if(row.species_id!=null)
        read(method,{management:true,section:"demographics",colony_id,species_id:row.species_id});
    }
    read(method,{...group,section:"resettlement"});
    if(row.species_id!=null)read("get_species",{species_id:row.species_id});
  }
  if(method==="get_planets"&&p.management===true&&p.section==="demographics"&&row.species_id!=null){
    if(row.currently_present===true)read("get_species",{species_id:row.species_id});
    for(const period of ["last","current"])if(p.species_id==null||(p.period??"last")!==period)
      read(method,{management:true,section:"demographics",colony_id:p.colony_id,species_id:row.species_id,period});
  }
  if(method==="get_planets"&&p.management===true&&p.section==="districts"&&row.district_id!=null&&planet_id!=null&&
     schema("get_planet_build_options")?.district_id){
    if(row.level!==0)read("get_planet_build_options",{planet_id,construction_type:"replace_district",district_id:row.district_id,buildable_only:true});
    if(row.zone_slot_count!==0)read(method,{management:true,section:"zones",colony_id:p.colony_id,district_id:row.district_id});
  }
  if(method==="get_planets"&&p.management===true&&p.section==="zones"){
    if(row.zone_slot_id!=null&&planet_id!=null)
      read("get_planet_build_options",{planet_id,construction_type:"zone",zone_slot_id:row.zone_slot_id});
    if(row.zone_id!=null&&planet_id!=null){
      read("get_planet_build_options",{planet_id,construction_type:"building",zone_id:row.zone_id});
      read(method,{management:true,section:"buildings",colony_id:p.colony_id,zone_id:row.zone_id});
    }
    if(row.queue_item_id!=null)read(method,{management:true,section:"queue",colony_id:p.colony_id,queue_item_id:row.queue_item_id});
  }
  if(method==="get_planets"&&p.management===true&&p.section==="queue"){
    for(const item of items(row.actions)){
      if(item.native_valid!==true||!record(item.arguments)||item.arguments.queue_item_id!==row.queue_item_id)continue;
      const a=item.arguments.action;
      if(a==="cancel_queue"||a==="raise_queue"||a==="lower_queue")business(a,{queue_item_id:row.queue_item_id},item);
    }
  }
  if(method==="get_planets"&&p.management===true&&p.section==="jobs"){
    const colony_id=row.colony_id??p.colony_id;
    // DSH can quote any absolute limit before submitting. Zero and the
    // current maximum are just two examples already checked by the bridge.
    if(row.job_id!=null){
      const scope={management:true,section:"jobs",colony_id,job_id:row.job_id};
      if(Number(row.max_workforce_raw)>0)add(method,scope,row,["workforce_limit_raw"],true);
      if(Number(row.max_automated_workforce_raw)>0)add(method,scope,row,["automated_workforce_limit_raw"],true);
    }
    if(row.next_assignment_offset!=null&&row.job_id!=null)
      read(method,{management:true,section:"jobs",colony_id,job_id:row.job_id,assignment_offset:row.next_assignment_offset});
    if(p.job_id!=null){
      for(const group of items(row.assigned_groups))if(group.pop_group_id!=null)
        read(method,{management:true,section:"population",colony_id,pop_group_id:group.pop_group_id});
    }else if(row.job_id!=null)read(method,{management:true,section:"jobs",colony_id,job_id:row.job_id});
    for(const item of items(row.actions)){
      if(!record(item.arguments)||item.native_valid!==true)continue;
      const a=item.arguments.action??item.action;
      if(typeof a!=="string"||!Object.hasOwn(domainActions,a))continue;
      const action=a as keyof typeof domainActions;
      business(action,fields([...domainActions[action]],item.arguments),item);
    }
  }
  // Terraforming has its own selector (link_index or target_planet_class) below.
  if((method==="get_planets"&&p.management===true&&p.section!=="terraforming"||method==="get_government"&&p.edicts===true)&&record(row.arguments)){
    const a=row.arguments.action;
    if(typeof a==="string"&&Object.hasOwn(domainActions,a)){
      const action=a as keyof typeof domainActions;
      if(method!=="get_planets"||row.native_valid===true)business(action,fields([...domainActions[action]],row.arguments),row);
      if(a==="toggle_building"&&p.management===true&&row.building_id!=null&&row.zone_id!=null&&planet_id!=null)
        for(const construction_type of ["upgrade_building","replace_building",...(row.ruined===true?["repair_building"]:[])])
          read("get_planet_build_options",{planet_id,construction_type,zone_id:row.zone_id,building_id:row.building_id,buildable_only:true});
    }
  }
  if(method==="get_species"&&list==="trait_catalog"&&p.modification===true&&p.species_id!=null&&schema(method)?.trait_key){
    const species_id=p.species_id;
    if(typeof row.trait_key==="string"&&p.trait_key!==row.trait_key)
      read(method,{modification:true,species_id,trait_key:row.trait_key});
    if(p.available_only!==true)read(method,{modification:true,species_id,available_only:true});
    if(p.editor_only!==true)read(method,{modification:true,species_id,editor_only:true});
  }
  if(method==="get_species"&&list==="data"&&p.template_action!=null&&row.submission_supported===true&&
      row.native_valid===true&&row.selectable!==false){
    const action=p.template_action==="apply"?"apply_species_template":p.template_action==="modify"?"modify_species_template":"create_species_template";
    nativeAction(action,fields(["species_id","source_species_id","colony_ids","trait_keys","name","plural","adjective"],p),row);
  }
  if(method==="get_species"&&p.rights===true&&schema(method)?.default_rights){
    if(list==="rows"&&p.default_rights!==true&&p.species_id==null)read(method,{rights:true,default_rights:true});
    if(list==="reset_check"&&record(row.arguments)&&row.arguments.action==="reset_species_rights"&&
       row.native_valid===true&&row.selectable===true&&row.native_adapter!==false){
      if(p.default_rights===true&&row.arguments.all_species===true&&row.arguments.species_id==null)
        business("reset_species_rights",{all_species:true},row);
      else if(p.default_rights!==true&&p.species_id!=null&&row.arguments.species_id===p.species_id&&row.arguments.all_species==null)
        business("reset_species_rights",{species_id:p.species_id},row);
    }
    if(list==="rows"&&p.default_rights===true&&record(row.arguments)&&row.arguments.action==="set_default_species_right"&&
       row.native_valid===true&&row.selectable===true&&row.native_adapter!==false)
      business("set_default_species_right",fields(["right_group","right_key"],row.arguments),row);
  }
  if(method==="get_species"&&row.species_id!=null&&schema(method)?.species_view){
    const species_id=row.species_id;
    if(p.species_view==null||p.species_id==null)read(method,{species_view:p.species_view??"empire",species_id});
    if(p.species_view==="galaxy")read(method,{species_view:"empire",species_id});
    else if(p.species_view==="empire")read(method,{species_view:"galaxy",species_id});
    if(p.species_view!==undefined&&row.base_species_id!=null&&row.base_species_id!==species_id)
      read(method,{species_view:p.species_view,species_id:row.base_species_id});
    if(record(row.home)&&row.home.planet_id!=null)read("get_planets",{planet_id:row.home.planet_id});
    const choice=row.default_check;
    if(p.species_view==="empire"&&record(choice)&&choice.native_valid===true&&choice.selectable===true&&
       choice.native_adapter===true&&record(choice.arguments)&&choice.arguments.action==="set_default_species"&&
       choice.arguments.species_id===species_id)business("set_default_species",{species_id},choice);
    const uplift=row.uplift_check;
    if(p.species_view==="empire"&&p.species_id===species_id&&record(uplift)&&uplift.native_valid===true&&
       uplift.selectable===true&&uplift.native_adapter===true&&record(uplift.arguments)&&
       uplift.arguments.action==="begin_uplifting"&&uplift.arguments.species_id===species_id)
      business("begin_uplifting",{species_id},uplift);
  }
  if(method==="get_species"&&p.species_view!=="galaxy"&&row.species_id!=null&&schema(method)?.rights){
    if(p.modification!==true||p.species_id==null)read(method,{modification:true,species_id:row.species_id});
    if(p.template_action===undefined)for(const template_action of ["create","modify","apply"])
      read(method,{modification:true,species_id:row.species_id,template_action});
    if((p.rights!==true||p.species_id==null)&&row.sapient!==false)read(method,{rights:true,species_id:row.species_id});
    else if(record(row.arguments)&&row.arguments.action==="set_species_right"&&row.native_valid===true&&
            row.selectable===true&&row.native_adapter!==false&&row.arguments.species_id===p.species_id&&Object.hasOwn(domainActions,"set_species_right"))
      add("set_domain_control",fields(["action","species_id","right_group","right_key"],row.arguments),row,
        ["commit","confirm","operation_id","species_id","right_group","right_key"]);
  }
  if(method==="get_ship_designs"&&list==="designs"){
    const design_id=row.design_id;
    read("get_ship_designs",{design_id,detail:true});
    read("get_ship_designs",{design_id,layout_view:"stages",...(row.design_version?{expected_version:row.design_version}:{})});
    if(record(row.design_reference_check)&&p.design_id===design_id){
      const check=row.design_reference_check;
      if(check.save_as_candidate===true&&row.current_owned===false)
        read("validate_ship_design",{base_design_id:design_id});
      if(typeof check.current_successor_design_id==="number"&&check.current_successor_design_id!==design_id)
        read(method,{design_id:check.current_successor_design_id,detail:true});
      for(const ref of items(check.references))refitChecks(ref);
      if(typeof check.next_reference_offset==="number"&&check.next_reference_offset>Number(p.reference_offset??0))
        read(method,{design_id,reference_offset:check.next_reference_offset,reference_limit:p.reference_limit??24});
    }
    if(row.current_owned!==false){
      if(row.ship_role==="defense_platform"&&record(row.quote_parameters)&&
         row.quote_parameters.category==="platform"&&row.quote_parameters.construction_key===String(design_id)){
        read("get_military_ship_build_options",{starbase_management:true});
        add("get_military_ship_build_options",{starbase_management:true,category:"platform",construction_key:String(design_id)},{},["starbase_id"],true);
      }else if(row.ship_role==="colony")read("get_colony_ship_build_options",{design_id});
      else if(["science","constructor","military_special","cultural_envoy"].includes(String(row.ship_role)))
        read("get_military_ship_build_options",{design_id,ship_role:row.ship_role});
      else if(row.ship_class===0||row.ship_class==null)read("get_military_ship_build_options",{design_id});
      if(row.ship_size_designable!==false){
        read("validate_ship_design",{base_design_id:design_id});
        if(typeof row.design_version==="string"){
          const check=record(row.design_reference_check)?row.design_reference_check:{};
          for(const mode of Array.isArray(check.revision_candidates)?check.revision_candidates:["save_as_new_design"]){
            if(mode==="native_component_edit"&&paired)continue;
            add("validate_ship_design",{base_design_id:design_id,expected_version:row.design_version,revision_mode:mode,
              ...(mode!=="save_as_new_design"&&typeof check.replace_name_argument==="string"?{name:check.replace_name_argument}:{})},
              {},mode==="native_component_edit"?["slots","quote_starbase_id"]:[],true);
          }
        }
      }
    }
  }
  if(method==="get_ship_designs"&&list==="rows"&&p.layout_view){
    const next={design_id:p.design_id,stage_index:row.stage_index,
      ...(row.design_version?{expected_version:row.design_version}:{})};
    if(p.layout_view==="stages"){
      for(const layout_view of ["sections","core_components"])read(method,{...next,layout_view});
    }else if(p.layout_view==="sections"){
      read(method,{...next,layout_view:"slots",section_index:row.section_index});
      if(row.current_owned===true&&row.section_index!=null)
        read("get_ship_design_options",{category:"sections",base_design_id:p.design_id,stage_index:row.stage_index,section_index:row.section_index});
      read("get_ship_design_options",{category:"sections",section_key:row.section_key,detail:true});
    }else{
      if(row.component_key)read("get_ship_design_options",{category:"components",component_key:row.component_key,detail:true});
      if(row.current_owned===true&&Number(row.stage_index)<32&&(p.layout_view!=="slots"||Number(row.slot_index)<512))
        read("get_ship_design_options",{category:"components",base_design_id:p.design_id,stage_index:row.stage_index,
          ...fields(["section_index","slot_index"],row)});
    }
  }
  if(method==="get_ship_design_options"&&list==="options"){
    if(p.category==="hulls"&&row.hull_key){
      read("get_ship_designs",{hull_key:row.hull_key});
      read(method,{category:"sections",hull_key:row.hull_key});
      if(row.designer_selectable===true){
        read("validate_ship_design",{hull_key:row.hull_key});
        read(method,{category:"components",hull_key:row.hull_key,stage_index:0});
        add(method,{category:"sections",hull_key:row.hull_key,stage_index:0},{},["section_index"],true);
      }
      for(const source of items(row.stage_sources))
        read("get_ship_designs",{design_id:source.base_design_id,layout_view:"sections",stage_index:source.stage_index});
    }
    if(row.component_key)read(method,{category:"components",component_key:row.component_key,detail:true});
    if(row.section_key)read(method,{category:"sections",section_key:row.section_key,detail:true});
  }
  if(method==="validate_ship_design"&&list==="data"&&row.valid===true&&row.submitted===false&&
     (p.hull_key!=null?row.hull_key===p.hull_key:
      p.base_design_id!=null&&row.base_design_id===p.base_design_id)&&row.name===p.name){
    // Catalog indices describe the source layout. A changed section must
    // use its own slot keys, not indices from the previous layout.
    if(p.hull_key!=null)for(const stage of items(row.draft_stages)){
      if(stage.stage_index==null)continue;
      const source={hull_key:p.hull_key,stage_index:stage.stage_index};
      read("get_ship_design_options",{...source,category:"components"});
      add("get_ship_design_options",{...source,category:"sections"},{},["section_index"],true);
      if(!p.sections&&!p.additional_stages)
        add("get_ship_design_options",{...source,category:"components"},{},["section_index","slot_index"],true);
    }
    const target=p.expected_version!=null?"update_ship_design":"create_ship_design";
    add(target,fields(["base_design_id","hull_key","name","expected_version","revision_mode","stage_index","auto_upgrade",
      "slots","sections","core_components","additional_stages","quote_starbase_id"],p),row,
      paired?["commit","confirm","operation_id"]:["commit","operation_id"]);
  }
  if(method==="get_ship_designs"&&list==="deletion"&&record(row.arguments)&&row.arguments.action==="delete_ship_design")
    nativeAction("delete_ship_design",row.arguments,row);
  if(method==="get_species"&&list==="delete_check"&&record(row.arguments)&&row.arguments.action==="delete_species_template")
    nativeAction("delete_species_template",row.arguments,row);
  if(["get_planets","get_colonies"].includes(method)&&["planets","colonies"].includes(list)){
    if(row.planet_id!=null&&row.colony_id!=null){
      if(row.carrier_type!=="ship")choice("rename_planet",{planet_id:row.planet_id});
      if(row.is_capital!==true)choice("move_capital",{planet_id:row.planet_id});
      choice("create_sector",{planet_id:row.planet_id});
    }
    read("get_planet_build_options",{planet_id,buildable_only:false,include_queued:true});
    read("get_planet_build_options",{planet_id,site_page:true});
    read("get_planet_build_options",{planet_id,construction_type:"clear_deposit_blocker",include_queued:true});
    read("get_planets",{management:true,section:"terraforming",planet_id});
    read("get_army_recruit_options",{planet_id});
    if(planet_id!=null){
      read("get_armies",{planet_id,army_settings:true});
      read("get_armies",{planet_id,garrison_actions:true});
    }
    read("get_planet_build_options",{planet_id,construction_type:"zone",buildable_only:true});
    if(row.colony_id!=null&&p.colony_id==null&&p.planet_id==null)read("get_colonies",{colony_id:row.colony_id});
    if(row.governor_id!=null)read("get_leaders",{leader_id:row.governor_id});
    if(row.colony_id!=null)for(const section of ["buildings","districts","zones","queue","decisions","jobs","population","demographics","production","ascension","designations","features"])
      read("get_planets",{management:true,colony_id:row.colony_id,section});
    if(row.colony_id!=null&&row.governor_id!==undefined){
      business("assign_governor",{colony_id:row.colony_id,replace_leader_id:row.governor_id});
      if(row.governor_id!=null)business("unassign_governor",{colony_id:row.colony_id,leader_id:row.governor_id});
    }
  }
  if(method==="get_planet_build_options"&&list==="construction_queue"&&row.item_id!=null&&row.owner_colony_id!=null)
    read("get_planets",{management:true,section:"queue",colony_id:row.owner_colony_id,queue_item_id:row.item_id});
  if(method==="get_planets"&&p.section==="features"&&row.deposit_id!=null){
    const target={management:true,section:"features",colony_id:p.colony_id,deposit_id:row.deposit_id};
    if(p.deposit_id==null)read(method,target);
    if(row.next_modifier_offset!=null)read(method,{...target,modifier_offset:row.next_modifier_offset});
    if(row.queue_item_id!=null)read(method,{management:true,section:"queue",colony_id:p.colony_id,queue_item_id:row.queue_item_id});
    if(row.is_blocker===true)read("get_planet_build_options",{planet_id,construction_type:"clear_deposit_blocker",
      deposit_id:row.deposit_id,buildable_only:false,include_queued:true,detail:true});
  }
  if(method==="get_planet_build_options"&&list==="construction_sites"&&planet_id!=null&&record(row.site_query)&&
     row.site_query.planet_id===planet_id&&row.site_query.construction_type===row.construction_type){
    read(method,row.site_query);
    if(record(row.inspect_site)&&row.inspect_site.colony_id===row.colony_id)read("get_planets",row.inspect_site);
    if(row.zone_slot_id!=null)read(method,{planet_id,construction_type:"zone",zone_slot_id:row.zone_slot_id});
  }
  if(method==="get_planet_build_options"&&list==="zone_slots"&&planet_id!=null&&row.zone_slot_id!=null)
    read("get_planet_build_options",{planet_id,construction_type:"zone",zone_slot_id:row.zone_slot_id});
  if(method==="get_planet_build_options"&&list==="options"){
    const kind=row.construction_type??p.construction_type,upgrade=["upgrade_building","repair_building","replace_building"].includes(String(kind));
    if(row.can_build!==true||row.availability_state==="unknown")return cards;
    if(!paired&&(kind==="district"||kind==="building")&&(row.queued===true||row.reserved_by_order===true))
      add("queue_construction",{planet_id,construction_type:kind,construction_key:row.construction_key,queue_another:true,
        ...(kind==="building"?{zone_id:row.zone_id??p.zone_id}:{})},row,kind==="building"?["zone_id","operation_id"]:["operation_id"]);
    if(kind==="clear_deposit_blocker"&&record(row.arguments))
      nativeAction("clear_deposit_blocker",row.arguments,row);
    else if(kind!=="clear_deposit_blocker")add("queue_construction",{planet_id,construction_type:kind,construction_key:row.construction_key,
      ...(kind==="district"?{}:kind==="replace_district"?{district_id:row.district_id??p.district_id}:kind==="zone"?{zone_slot_id:row.zone_slot_id??p.zone_slot_id}:{zone_id:row.zone_id??p.zone_id}),...(upgrade?{building_id:row.building_id??p.building_id}:{})},row,
      kind==="replace_district"?["district_id","commit","operation_id"]:kind==="zone"?["zone_slot_id","commit","operation_id"]:upgrade?["zone_id","building_id","commit","operation_id"]:kind==="building"?["zone_id"]:[]);
  }
  if(method==="get_traditions"&&list==="choices"&&(row.action==="tradition"||row.action==="ascension_perk"))
    business(row.action,{tradition_key:row.tradition_key},row);
  if(method==="get_government"&&list==="council_positions"&&row.leader_id!==undefined){
    business("assign_council",{position_id:row.position_id,replace_leader_id:row.leader_id});
    if(row.leader_id!=null)business("unassign_council",{position_id:row.position_id,leader_id:row.leader_id});
  }
  if(method==="get_armies"&&list==="armies"&&row.army_id!=null&&row.location_readable===true){
    if(row.state==="transport"&&row.fleet_id!=null){
      read("get_invasion_options",{fleet_id:row.fleet_id});
      add("order_army_action",{action:"move",army_id:row.army_id,fleet_id:row.fleet_id},{},["target_system_id","operation_id"]);
    }
    if(row.state==="ground"&&row.planet_id!=null)
      add("order_army_action",{action:"embark",army_id:row.army_id,planet_id:row.planet_id},{},["commit","operation_id"]);
    if(row.state==="ground_combat"&&row.planet_id!=null&&row.ground_combat_id!=null)
      add("order_army_action",{action:"retreat",army_id:row.army_id,planet_id:row.planet_id,ground_combat_id:row.ground_combat_id},{},["commit","operation_id"]);
  }
  if(method==="get_armies"&&list==="settings"&&record(row.arguments)&&
    (row.action==="set_army_deploy_in_orbit"||row.action==="set_army_builder_inclusion"))
    nativeAction(row.action,row.arguments,row);
  if(method==="get_armies"&&p.garrison_actions===true&&list==="options"&&record(row.arguments)&&
    (row.action==="embark_all"||row.action==="disband"))
    add("order_army_action",{...fields(["planet_id","army_id"],row.arguments),action:row.action,commit:true},row,
      ["commit","operation_id",...(paired?["confirm"]:[])]);
  if(method==="get_invasion_options"&&list==="options"&&(row.action==="land"||row.action==="invade")&&row.transport_army_id!=null)
    add("order_army_action",{action:row.action,army_id:row.transport_army_id,planet_id:row.planet_id,fleet_id:p.fleet_id,
        ...fields(["append_queue","replace_current"],p),commit:true},row,["operation_id",...(paired?["confirm"]:[])]);
  if(method==="get_armies"&&list==="armies"&&row.leader_id!==undefined){
    business("assign_general",{army_id:row.army_id,replace_leader_id:row.leader_id});
    if(row.leader_id!=null)business("unassign_general",{army_id:row.army_id,leader_id:row.leader_id});
  }
  if(method==="get_leaders"&&list==="assignment_options"&&record(row.arguments)&&
     row.arguments.leader_id===p.leader_id&&row.native_valid===true&&row.selectable!==false){
    const a=row.arguments.action;
    if(a==="assign_scientist"&&row.method==="order_survey")add("order_survey",row.arguments,row,["commit","operation_id"]);
    else if(a==="assign_envoy"||a==="recall_envoy"||a==="change_envoy_task"||
            a==="assign_fleet_leader"||a==="unassign_fleet_leader")nativeAction(a,row.arguments,row);
    else if(a==="assign_governor"||a==="unassign_governor"||a==="assign_general"||a==="unassign_general"||
      a==="assign_council"||a==="unassign_council"||a==="assign_first_contact")business(a,row.arguments,row);
  }
  if(method==="get_leaders"&&list==="autopick"&&typeof row.autopick_leader_traits==="boolean"&&
     row.autopick_submission_supported!==false)
    nativeAction("set_autopick_leader_traits",{autopick:!row.autopick_leader_traits},{});
  if(method==="get_leaders"&&list==="trait_options"&&p.leader_id!=null&&row.native_valid===true&&
     typeof row.trait_key==="string"&&(row.leader_id==null||row.leader_id===p.leader_id))
    nativeAction("choose_leader_trait",{leader_id:p.leader_id,trait_key:row.trait_key},row);
  if(method==="get_leaders"&&list==="hired_leaders"&&row.leader_id!=null){
    if(p.leader_id!==row.leader_id||p.assignments===true)read("get_leaders",{leader_id:row.leader_id,check_choices:true});
    if(p.assignments!==true)read("get_leaders",{leader_id:row.leader_id,assignments:true});
    if(record(row.dismiss_check)&&row.dismiss_check.native_valid===true)
      nativeAction("dismiss_leader",{leader_id:row.leader_id},row.dismiss_check);
  }
  if(method==="get_leaders"&&list==="hired_leaders"&&row.leader_id!=null&&!row.is_ruler){
    for(const [type,key,target,action,remove] of [
      [1,"assigned_colony_id","colony_id","assign_governor","unassign_governor"],
      [3,"assigned_army_id","army_id","assign_general","unassign_general"],
      [9,"assigned_position_id","position_id","assign_council","unassign_council"]] as const)
      if(row[key]!=null){
        const guard=type===9?row.council_vacate_check:row.field_vacate_check;
        business(remove,{leader_id:row.leader_id,[target]:row[key]},record(guard)?guard:{});
        business(action,{leader_id:row.leader_id,previous_location_type:type,previous_location_id:row[key]});
      }
  }
  if(method==="get_government"&&list==="policies.groups")
    for(const o of items(row.options))if(o.selected!==true)business("policy",{group_key:row.group_key,option_key:o.key},
      {group_potential:row.group_potential,...o});
  if(method==="get_situations"&&list==="items"&&row.kind==="anomaly"&&row.planet_id!=null){
    if(row.system_id!=null)read("get_star_systems",{system_id:row.system_id,purpose:"bodies"});
    add("order_survey",{action:"research_anomaly",planet_id:row.planet_id},{},["fleet_id","commit","operation_id"]);
  }
  if(method==="get_situations"&&typeof row.chain_key==="string"&&p.chain_key!==row.chain_key)
    read("get_situations",{event_chains:true,chain_key:row.chain_key});
  if(method==="get_situations"&&list==="event_chains"){
    for(const option of items(row.log_actions))if(record(option.arguments)&&option.native_valid===true&&
        (option.action==="track_event_chain"||option.action==="pin_event_chain"))
      nativeAction(option.action,option.arguments,option);
    if(row.project_id!=null)read("get_situations",{projects:true,project_id:row.project_id,check_choices:true});
    if(row.system_id!=null)read("get_star_systems",{system_id:row.system_id});
  }
  if(row.astral_rift_id!=null&&method==="get_star_systems"&&p.purpose!=="science_tasks")
    read("get_situations",{astral_rifts:true,astral_rift_id:row.astral_rift_id});
  if(method==="get_situations"&&(list==="archaeological_sites"||list==="astral_rifts")){
    const location=list==="astral_rifts"?{astral_rift_id:row.astral_rift_id}:{site_id:row.site_id};
    if(list==="astral_rifts"&&row.astral_rift_id!=null&&p.astral_rift_id==null&&p.check_choices!==true)
      read("get_situations",{astral_rifts:true,...location});
    for(const event of items(row.pending_choices))if(typeof event.archive_operation_id==="string"){
      read("get_control_state",{operation_id:event.archive_operation_id});
      if(!paired&&event.site_selection_can_continue===true&&event.original_option_index!=null)
        add("resolve_event",{...location,event_instance_id:event.event_instance_id,
          option_index:event.original_option_index,operation_id:event.archive_operation_id},event,["commit"]);
    }
    for(const event of items(row.pending_choices))if(event.selection_available===true)
      for(const option of items(event.options))if(option.allowed===true&&option.selection_kind==="resolve")
         add("resolve_event",{...location,event_instance_id:event.event_instance_id,option_index:option.option_index,
           ...(event.site_stage==="archive"?{site_stage:"archive"}:{})},
          option,["commit","operation_id"]);
    if(record(row.arguments)&&row.arguments.action==="excavate_site"&&row.arguments.site_id===row.site_id&&
       (p.science_fleet_id==null||row.arguments.fleet_id===p.science_fleet_id)){
      if(row.arguments.fleet_id==null||row.native_valid===true)nativeAction("excavate_site",row.arguments,row);
      if(row.native_append_valid===true)nativeAction("excavate_site",{...row.arguments,append_queue:true},row);
    }
    if(p.science_fleet_id==null)read("get_fleets",{role:"science"});
  }
  if(method==="get_situations"&&list==="items"&&row.situation_id!=null){
    if(p.situation_id!==row.situation_id||p.check_choices!==true)
      read("get_situations",{situation_id:row.situation_id,check_choices:true});
    if(row.next_approach_offset!=null)
      read("get_situations",{situation_id:row.situation_id,check_choices:true,approach_offset:row.next_approach_offset});
    if(record(row.target)){
      const t=row.target;
      if(t.colony_id!=null)read("get_planets",{management:true,colony_id:t.colony_id});
      if(t.system_id!=null)read("get_star_systems",{system_id:t.system_id});
      if(t.fleet_id!=null)read("get_fleets",{fleet_id:t.fleet_id,detail:true});
      if(t.target_country_id!=null)read("get_diplomacy",{target_country_id:t.target_country_id});
    }
    const options=items(row.approach_checks);
    const keys=Array.isArray(row.approach_keys)?row.approach_keys:[];
    for(const key of keys)if(key!==row.approach)business("situation",{situation_id:row.situation_id,approach_key:key},
      options.find(o=>o.approach_key===key)??fields(["approach_locked"],row));
  }
  if(method==="get_leaders"&&list==="non_roster_candidates")business("hire_leader",{leader_id:row.leader_id},record(row.hire_check)?row.hire_check:row);
  if(method==="get_research"&&/^areas\.(physics|society|engineering)$/u.test(list)&&typeof row.auto_research_enabled==="boolean"){
    const area=list.split(".")[1];
    if(p.area==null||p.area===area)
      nativeAction("auto_research",{area,enabled:!row.auto_research_enabled},row);
  }
  if(method==="get_research"&&/^areas\.(physics|society|engineering)\.candidates$/u.test(list)){
    const area=list.split(".")[1];
    for(const field of ["selection_arguments","preference_arguments","replacement_arguments"]){
      const args=row[field];
      if(!record(args)||args.area!==area||args.tech_key!==row.key||
         field==="preference_arguments"&&paired||
         field==="replacement_arguments"&&(row.replacement_preflight_eligible!==true||args.replace_current!==true||
           args.cancel_confirm!==true||typeof args.expected_current_tech_key!=="string"))continue;
      add("set_research",fields(["area","tech_key","expected_current_tech_key","replace_current","cancel_confirm"],args),
        row,paired?["confirm","operation_id"]:["operation_id"]);
    }
  }
  if(method==="get_research"&&list==="rows"){
    if(row.kind==="special_project"&&row.project_id!=null)
      read("get_situations",{projects:true,project_id:row.project_id});
    else if(row.kind==="technology"&&typeof row.key==="string")
      read("get_research",{tech_key:row.key,...(row.area?{area:row.area}:{})});
  }
  if(method==="get_research"&&/^areas\.(physics|society|engineering)\.cancellation$/u.test(list)&&
     row.preflight_eligible===true&&record(row.arguments)&&row.arguments.action==="cancel"&&
     row.arguments.area===list.split(".")[1]&&typeof row.arguments.expected_current_tech_key==="string")
    add("set_research",fields(["area","action","expected_current_tech_key"],row.arguments),row,
      paired?["confirm","operation_id"]:["operation_id"]);
  if(method==="get_army_recruit_options"&&list==="options"){
    if(p.residents_only===true&&row.species_id!=null){
      read("get_army_recruit_options",{planet_id,species_id:row.species_id,army_type:p.army_type,detail:true});
      read("get_species",{species_id:row.species_id});
    }else if(row.species_id==null)read("get_army_recruit_options",{planet_id,army_type:row.army_type,residents_only:true});
    else if(row.submission_supported===true&&row.can_submit===true)
      add("recruit_army",{planet_id,army_type:row.army_type,species_id:row.species_id},row);
  }
  if(method==="get_military_ship_build_options"&&p.starbase_management===true&&row.management_method==="set_domain_control"&&
    row.queue_item_id!=null&&Array.isArray(row.management_actions)){
    for(const action of ["cancel_queue","raise_queue","lower_queue"] as const)
      if(row.management_actions.includes(action))business(action,{queue_item_id:row.queue_item_id},row);
  }
  if(method==="get_military_ship_build_options"&&p.starbase_management===true&&p.category!=="shipyard_queue"&&p.category!=="build_queue"&&list==="rows"&&(row.starbase_id??p.starbase_id)!=null){
    const target={starbase_management:true,starbase_id:row.starbase_id??p.starbase_id};
    if(row.starbase_id!=null&&(p.starbase_id==null||p.starbase_id===row.starbase_id)&&row.owned!==false&&row.controlled!==false)
      add("get_military_action",{action:"set_home_base",starbase_id:row.starbase_id},{},["fleet_id"],true);
    function fromArgs(name:"starbase_construction"|"starbase_dismantle",args:unknown,source:Row){
      if(!record(args)||args.action!==name||args.starbase_id!==target.starbase_id||row.submission_supported!==true)return;
      const required=[...domainActions[name] as readonly string[],...((args.category==="upgrade"||args.category==="platform")?[]:["slot_index"])];
      add("set_domain_control",{action:name,...fields(required,args)},source,["commit","confirm","operation_id",...required]);
    }
    function slotMenu(category:string,slot:Row){
      if(slot.slot_index==null)return;
      if(slot.slot_enabled!==false)read(method,{...target,category,slot_index:slot.slot_index});
      fromArgs("starbase_dismantle",slot.dismantle_arguments,slot);
    }
    if(!p.category){
      read(method,{...target,category:"build_queue"});
      read(method,{...target,category:"shipyard_queue"});
      read(method,{...target,category:"upgrade"});
      read(method,{...target,category:"platform"});
      const preview=row.platform_upgrade;
      if(record(preview)&&preview.native_valid===true&&record(preview.arguments)&&preview.arguments.action==="starbase_upgrade_platforms"
         &&preview.arguments.starbase_id===target.starbase_id&&row.submission_supported===true&&Object.hasOwn(domainActions,"starbase_upgrade_platforms"))
        add("set_domain_control",fields(["action","starbase_id"],preview.arguments),preview,["commit","confirm","operation_id"]);
      for(const category of ["module","building"]){
        read(method,{...target,category});
        for(const slot of items(row[category+"s"]))fromArgs("starbase_dismantle",slot.dismantle_arguments,slot);
      }
    }else if((p.category==="module"||p.category==="building")&&p.slot_index==null){
      slotMenu(p.category,row);
    }else fromArgs("starbase_construction",row.arguments,row);
  }
  if(method==="get_military_ship_build_options"&&list==="options"&&row.currently_available!==false&&row.can_build!==false)
    add("build_military_ship",{starbase_id:row.starbase_id??p.starbase_id,design_id:row.design_id,ship_role:p.ship_role},row,["build_token"]);
  if(method==="get_colony_ship_build_options"&&list==="options")
    add("build_colony_ship",{starbase_id:row.starbase_id??p.starbase_id,design_id:row.design_id,species_id:row.species_id??p.species_id},row,["build_token"]);
  if(method==="get_colonization_options"&&list==="options")add("order_colonization",{planet_id},row);
  if(method==="get_pending_events"&&list==="pending_events"){
    read("get_event_details",fields(["event_instance_id","event_token"],row));
    for(const link of subjectTargets(row))read(link.method,link.params);
  }
  if(method==="get_event_details"&&list==="options"){
    const target=fields(["event_instance_id","event_token","network_id","spy_operation_id"],p);
    if(typeof row.archive_operation_id==="string"){
      read("get_control_state",{operation_id:row.archive_operation_id});
      if(!paired&&row.selection_available===true&&row.spy_selection_can_continue===true&&row.option_index===row.archived_option_index&&row.allowed===true)
        add("resolve_event",{...target,operation_id:row.archive_operation_id,option_index:row.option_index},row,["commit"]);
    }else if(row.selection_available===true&&row.allowed===true){
      add("resolve_event",{...target,option_index:row.option_index,...(paired&&p.spy_operation_id!=null?{spy_stage:"archive"}:{})},
        row,paired?["operation_id","commit","confirm"]:["operation_id","commit"]);
    }
    for(const link of subjectTargets(row))read(link.method,link.params);
  }
  if(method==="get_diplomacy"&&p.resolutions===true){
    if(list==="ballots")business("cast_vote",fields(["vote","resolution_id"],row),row);
    const command=(option:Row)=>{
      const a=option.arguments;
      if(!record(a)||typeof a.action!=="string"||!Object.hasOwn(galacticActions,a.action)||
         option.selectable===false||option.native_valid===false)return;
      nativeAction(a.action as keyof typeof galacticActions,a,option);
    };
    if(list==="rows"||list==="actions"||list==="data"){
      command(row);
      for(const option of items(row.actions))command(option);
    }
    if(list==="data"){
      for(const resolution_view of ["proposals","members","focus"])if(p.resolution_view!==resolution_view)
        read(method,{resolutions:true,resolution_view});
      if(row.current_resolution_id!=null)
        read(method,{resolutions:true,resolution_view:"favors",resolution_id:row.current_resolution_id});
    }
    if(list==="rows"&&p.resolution_view==="focus"&&typeof row.resolution_key==="string"&&p.resolution_key!==row.resolution_key)
      read(method,{resolutions:true,resolution_view:"focus",resolution_key:row.resolution_key});
    if(list==="rows"&&p.resolution_view==="proposals"&&typeof row.resolution_key==="string"){
      const target=fields(["target_country_id","ideology_id"],row);
      if(p.resolution_key!==row.resolution_key||Object.keys(target).length)
        read(method,{resolutions:true,resolution_view:"proposals",resolution_key:row.resolution_key,...target});
    }
    if(list==="rows"&&row.resolution_id!=null){
      if(p.resolution_id!==row.resolution_id||p.resolution_view!==undefined)
        read(method,{resolutions:true,resolution_id:row.resolution_id});
      if(row.stage==="voting"||row.stage==="proposed")
        read(method,{resolutions:true,resolution_view:"favors",resolution_id:row.resolution_id});
    }
  }
  if((method==="get_wars"||method==="get_diplomatic_offers")&&list==="data")
    read("get_diplomacy",{diplomatic_view:"war_invitations"});
  if(method==="get_diplomacy"&&list==="rows"){
    if(p.diplomatic_view==="war_invitations"&&row.war_invitation===true&&
       row.actor_id!=null&&typeof row.proposal_id==="string"&&(p.proposal_id==null||p.proposal_id===row.proposal_id)){
      if(p.proposal_id==null)read(method,{diplomatic_view:p.diplomatic_view,proposal_id:row.proposal_id});
      if(row.can_vote===true)for(const accept of [true,false])
        add("respond_diplomatic_offer",{actor_id:row.actor_id,proposal_id:row.proposal_id,war_invitation:true,accept},row,
          paired?["confirm","operation_id"]:["operation_id"]);
    }
    if(p.diplomatic_view==="federation"||p.diplomatic_view==="federation_associates"){
      read("get_diplomacy",{diplomatic_view:"federation_laws"});
      read("get_diplomacy",{diplomatic_view:"federation_votes"});
    }
    if(p.diplomatic_view==="federation_votes"&&row.proposal_id!=null){
      if(record(row.next_terms_page))read(method,row.next_terms_page);
      else if(p.proposal_id==null)read(method,{diplomatic_view:"federation_votes",proposal_id:row.proposal_id});
    }
    if(p.diplomatic_view==="federation_votes"&&row.can_vote===true&&row.actor_id!=null&&row.proposal_id!=null)
      for(const accept of [true,false])if(row[accept?"can_accept":"can_reject"]!==false)
        add("respond_diplomatic_offer",{...fields(["proposal_id","actor_id"],row),federation_vote:true,accept},row);
    if(row.type_vote_target_country_id!=null)
      read("get_diplomatic_actions",{action:"action_vote_for_federation_type",target_country_id:row.type_vote_target_country_id});
    if(p.diplomatic_view==="federation_laws"&&typeof row.law_key==="string")
      add("get_diplomatic_actions",{action:"action_vote_for_federation_law",law_key:row.law_key,
        target_country_id:row.target_country_id??row.leader_country_id},row,[],true);
    if(p.diplomatic_view==="subjects")read("get_diplomacy",{diplomatic_view:"subject_agreements"});
    if(p.diplomatic_view==="subject_agreements")read("get_diplomacy",{diplomatic_view:"subjects"});
    if(p.diplomatic_view==="trade_deals"&&row.deal_id!=null){
      read("get_diplomacy",{diplomatic_view:"trade_terms",deal_id:row.deal_id});
      if(row.native_killed_flag===false&&row.other_country_id!=null)
        read("get_diplomatic_actions",{action:"action_cancel_trade_deal",target_country_id:row.other_country_id,deal_id:row.deal_id});
    }
    if(p.spy_networks===true&&row.network_id!=null){
      const network={spy_networks:true,network_id:row.network_id};
      if(p.network_id==null)read("get_diplomacy",network);
      else if(p.operation_options===true){
        const quote={...network,operation_options:true,operation_key:row.operation_key,
          ...fields(["asset_ids","auto_accept"],p)};
        if(p.operation_key==null)read("get_diplomacy",quote);
        else {
          const target={...quote,...fields(["spy_target_id"],row)};
          if(row.spy_target_id!=null){
            for(const auto_accept of [false,true])if(auto_accept!==p.auto_accept)
              read("get_diplomacy",{...target,auto_accept});
          }
          const args=row.arguments;
          if(record(args)&&args.action==="start_spy_operation"&&args.network_id===p.network_id&&
             args.operation_key===row.operation_key&&args.spy_target_id===row.spy_target_id&&
             row.native_valid===true&&row.selectable!==false)
            nativeAction("start_spy_operation",args,row);
        }
        read("get_diplomacy",{...network,asset_offset:0});
      }else {
        read("get_diplomacy",{...network,operation_options:true});
        if(row.stored_assets_state==="use_asset_offset"&&Number(row.stored_asset_count)>0)
          read("get_diplomacy",{...network,asset_offset:0});
        if(p.spy_operation_id!=null||row.active_operations_state==="use_operation_offset")
          read("get_diplomacy",{...network,operation_offset:0});
        if(row.next_asset_offset!=null)read("get_diplomacy",{...network,asset_offset:row.next_asset_offset});
        if(row.next_operation_offset!=null)read("get_diplomacy",{...network,operation_offset:row.next_operation_offset});
        for(const op of items(row.active_operations))if(op.spy_operation_id!=null){
          const detail={...network,spy_operation_id:op.spy_operation_id};
          if(p.spy_operation_id==null)read("get_diplomacy",detail);
          else if(p.spy_operation_id===op.spy_operation_id){
            for(const [key,action] of [["cancel_check","cancel_spy_operation"],
                                      ["auto_accept_check","set_spy_operation_auto_accept"]] as const){
              const check=op[key];
              if(!record(check)||check.native_valid!==true||check.selectable===false||!record(check.arguments))continue;
              const args=check.arguments;
              if(args.action===action&&args.network_id===p.network_id&&args.spy_operation_id===op.spy_operation_id)
                nativeAction(action,args,check);
            }
          }
          for(const e of items(op.pending_events))
            if(e.event_instance_id!=null&&e.network_id===row.network_id&&e.spy_operation_id===op.spy_operation_id)
              read("get_event_details",{network_id:row.network_id,spy_operation_id:op.spy_operation_id,event_instance_id:e.event_instance_id});
          if(op.next_operation_asset_offset!=null)read("get_diplomacy",{...detail,operation_asset_offset:op.next_operation_asset_offset});
          if(op.next_operation_event_offset!=null)read("get_diplomacy",{...detail,operation_event_offset:op.next_operation_event_offset});
        }
      }
    }
  }
  if(method==="get_diplomacy"&&list==="rows"&&p.diplomatic_view==="pre_ftl"&&row.target_country_id!=null){
    read("get_diplomatic_actions",{target_country_id:row.target_country_id});
    if(row.system_id!=null)read("get_star_systems",{system_id:row.system_id});
  }
  if(method==="get_diplomacy"&&list==="contacts"&&row.country_id!=null){
    read("get_diplomacy",{diplomatic_view:"subjects"});
    read("get_diplomacy",{diplomatic_view:"subject_agreements"});
    read("get_diplomacy",{diplomatic_view:"intelligence",target_country_id:row.country_id});
    read("get_diplomatic_actions",{target_country_id:row.country_id,available_only:false});
    read("get_war_options",{target_country_id:row.country_id});
    read("get_war_options",{target_country_id:row.country_id,proxy_war:true});
  }
  if(method==="get_diplomatic_offers"&&list==="offers"){
    if(record(row.next_terms_page))read("get_diplomatic_offers",row.next_terms_page);
    else if(p.proposal_id==null)read("get_diplomatic_offers",fields(["proposal_id","actor_id"],row));
    if(row.war_id!=null)read("get_wars",{war_id:row.war_id});
    if(record(row.counter_offer_arguments)&&row.counter_offer_arguments.target_country_id===row.actor_id&&
       row.counter_offer_arguments.action==="action_offer_trade_deal"&&record(row.counter_offer_arguments.trade))
      read("get_diplomatic_actions",fields(["action","target_country_id","trade"],row.counter_offer_arguments));
    for(const accept of [true,false])add("respond_diplomatic_offer",{...fields(["proposal_id","actor_id"],row),accept},
      {submission_supported:row.submission_supported,allowed:row[accept?"can_accept":"can_reject"],deadline:row.timeout_hours_raw,reason:row.waiting_for_vote?"vote_required":undefined});
  }
  if(method==="get_diplomatic_actions"&&list==="data"&&
     (p.favors!=null||(p.action==="action_sow_peace"&&p.stacks!=null)||(p.action==="action_start_proxy_war"&&Array.isArray(p.attackers))||(p.action==="action_cancel_trade_deal"&&p.deal_id!=null)||(p.action==="action_offer_trade_deal"&&record(p.trade))||(isAgreementAction(p.action)&&record(p.agreement))||
      (isFederationDraft(p.action)&&record(p.federation))||
      (p.action==="action_vote_for_federation_law"&&typeof p.law_key==="string"))&&row.native_valid===true&&row.currently_available!==false&&row.submission_supported===true)
  {
    const seed=fields(["action","target_country_id","trade","law_key","agreement","federation","deal_id","attackers","stacks","favors"],p);
    const reuse:string[]=[];
    for(const key of ["trade","agreement","federation","attackers"]){
      if(seed[key]!=null&&Buffer.byteLength(JSON.stringify(seed[key]))>4096){
        reuse.push(key);
        delete seed[key];
      }
    }
    const count=cards.length;
    add("propose_diplomatic_action",seed,row,[...reuse,...(paired?["confirm","operation_id"]:["operation_id"])]);
    if(reuse.length&&cards.length>count)cards[count].reuse_exact_draft_fields=reuse;
  }
  if(method==="get_diplomatic_actions"&&(list==="actions"||list==="rows")){
    const action=p.trade_clause?p.action:row.action??row.action_key??p.action;
    const supported=schema("propose_diplomatic_action")?.action?.options;
    const seed={action,target_country_id:p.target_country_id};
    if(row.navigation==="pre_ftl_homeworld"){
      read("get_diplomacy",{diplomatic_view:"pre_ftl",target_country_id:p.target_country_id});
      return cards;
    }
    if(row.favor_picker_available===true&&Number(row.available_favors)>0)
      add("get_diplomatic_actions",seed,row,["favors"],true);
    if(action==="action_sow_peace"&&row.maximum_stacks!=null)
      add("get_diplomatic_actions",seed,row,["stacks"],true);
    if(row.navigation==="peace"&&action==="action_offer_peace_diplomacy_view"){
      for(const q of items(row.peace_queries))
        if(q.war_id!=null&&q.target_country_id===p.target_country_id)
          read("get_war_options",{war_id:q.war_id,target_country_id:q.target_country_id});
      if(!cards.length)read("get_wars",{});
      return cards;
    }
    if(row.navigation==="claims"&&action==="action_make_claims_diplomacy_view"){
      read("get_galaxy",{map:true});
      add("get_claim",{}, {},["system_id"],true);
      return cards;
    }
    if(row.navigation==="spy_network"&&(action==="action_build_spy_network"||action==="action_manage_spy_network")){
      read("get_diplomacy",{spy_networks:true,...(row.network_id!=null?{network_id:row.network_id}:{})});
      for(const choice of items(row.assignment_options)){
        const args=choice.arguments;
        if(!record(args)||args.leader_id==null||choice.leader_id!==args.leader_id||
           choice.native_valid!==true||choice.selectable!==true)continue;
        if(args.action==="assign_envoy"&&args.task==="spy_network"&&args.target_country_id===p.target_country_id)
          nativeAction("assign_envoy",args,choice);
        if(args.action==="recall_envoy"&&args.leader_id===row.spy_master_leader_id)
          nativeAction("recall_envoy",args,choice);
      }
      if(row.assignment_sources_complete!==true)read("get_leaders",{});
      return cards;
    }
    if(action==="action_start_proxy_war"){
      read("get_war_options",{target_country_id:p.target_country_id,proxy_war:true});
      return cards;
    }
    if(isFederationDraft(action)){
      if(row.name_required===true&&typeof row.type_key==="string")
        cards.push({...route("get_diplomatic_actions"),read_only:true,params:{...seed,federation:{type_key:row.type_key}},missing:["federation.name"]});
      else if(record(row.federation))read("get_diplomatic_actions",{...seed,federation:row.federation});
      else read("get_diplomatic_actions",seed);
      return cards;
    }
    if(isAgreementAction(action)){
      add("get_diplomatic_actions",seed,row,["agreement"],true);
      return cards;
    }
    if(action==="action_vote_for_federation_law"&&typeof row.law_key==="string"){
      read("get_diplomatic_actions",{...seed,law_key:row.law_key});
      return cards;
    }
    if(action==="action_cancel_trade_deal"){
      if(row.deal_id!=null)read("get_diplomatic_actions",{...seed,deal_id:row.deal_id});
      else read("get_diplomacy",{diplomatic_view:"trade_deals"});
      return cards;
    }
    if(action==="action_offer_trade_deal"&&Array.isArray(row.trade_clause_views)&&!p.trade_clause){
      for(const trade_clause of row.trade_clause_views)
        if(typeof trade_clause==="string")for(const trade_side of ["give","receive"])
          read("get_diplomatic_actions",{...seed,trade_clause,trade_side});
    }
    if(action==="action_offer_trade_deal"||action==="action_vote_for_federation_law"){
      add("get_diplomatic_actions",seed,row,[action==="action_offer_trade_deal"?"trade":"law_key"],true);
      return cards;
    }
    if(typeof action!=="string"||!Array.isArray(supported)||!supported.includes(action)||row.submission_supported===false)return cards;
    const candidates=items(row.envoys);
    if(candidates.length){
      for(const envoy of candidates)
        add("propose_diplomatic_action",{...seed,envoy_id:envoy.envoy_id},{...row,...envoy},["envoy_id"]);
    }else add("propose_diplomatic_action",seed,row,
      ["action_improve_relation","action_harm_relation"].includes(action)?["envoy_id"]:[]);
  }
  if(method==="get_claim"&&list==="data")add("claim",fields(["system_id","remove"],p),row);
  if(method==="get_military_action"&&list==="rows"&&p.action==="upgrade"&&record(row.arguments)&&
     row.native_valid===true&&row.currently_available===true&&row.arguments.fleet_id===p.fleet_id&&
     row.arguments.action==="upgrade"&&row.arguments.construction_queue_id!=null&&
     row.arguments.construction_queue_id===row.construction_queue_id)
    add("order_military_action",row.arguments,row,paired?["confirm","operation_id"]:["operation_id"]);
  if(method==="get_military_action"&&list==="data"&&row.upgrade_sites!==true){
    if(p.action==="set_home_base"||record(row.arguments)&&row.arguments.action==="set_home_base"){
      const a=row.arguments;
      if(p.action==="set_home_base"&&row.action===p.action&&record(a)&&a.action===p.action&&
         a.fleet_id!=null&&a.fleet_id===p.fleet_id&&a.fleet_id===row.fleet_id&&
         a.starbase_id!=null&&a.starbase_id===p.starbase_id&&a.starbase_id===row.starbase_id&&
         row.template_id!=null&&row.home_starbase_id!==undefined&&row.home_starbase_id!==a.starbase_id&&
         typeof row.manual_template_before==="boolean"&&row.manual_template_before===row.manual_template_if_applied&&
         row.currently_available===true&&row.native_valid===true)
        add("order_military_action",fields(["fleet_id","action","starbase_id"],a),row,paired?["confirm","operation_id"]:["operation_id"]);
      return cards;
    }
    if(p.action==="reinforce"&&fleet_id!=null){
      read("get_fleets",{fleet_id,composition:true});
      if(record(row.reinforcement)&&Number(row.reinforcement.queued_count)>0)
        read("get_fleets",{fleet_id,composition:true,queued_items:true});
    }
    if(row.native_zero_removes_paid_orders===true&&fleet_id!=null)
      read("get_fleets",{fleet_id,composition:true,queued_items:true});
    const args=fields(["fleet_id","action","stance","target_fleet_id","other_fleet_id","fleet_ids","mia_type","cancel_orders",
      "append_queue","replace_current","ship_id","design_id","amount","expected_desired","expected_template_id","stage_index","construction_queue_id"],record(row.arguments)?{...p,...row.arguments}:p);
    if((args.action==="direct_attack"||args.action==="follow_fleet")&&record(row.queue_modes)){
      delete args.append_queue;
      delete args.replace_current;
      for(const [mode,selector] of [["idle",{}],["append",{append_queue:true}],["replace",{replace_current:true}]] as const){
        const verdict=row.queue_modes[mode];
        if(record(verdict)&&verdict.available===true)add("order_military_action",{...args,...selector},verdict,
          paired?["confirm","operation_id"]:["operation_id"]);
      }
    }else if(row.currently_available!==false&&row.native_valid!==null)
      add("order_military_action",args,row,paired?["confirm","operation_id"]:["operation_id"]);
  }
  if(method==="get_wars"&&list==="wars"&&record(row.peace_query)&&row.peace_query.war_id===row.war_id)
    read("get_war_options",fields(["war_id","target_country_id"],row.peace_query));
  if(method==="get_wars"&&list==="wars"&&record(row.defender_goal_query)&&row.defender_goal_query.war_id===row.war_id)
    read("get_war_options",fields(["war_id","target_country_id","defender_war_goals"],row.defender_goal_query));
  if(method==="get_war_options"&&(list==="checks"||list==="options")&&row.native_valid===true){
    if(p.proxy_war===true){
      if(p.attacker_country_id==null&&row.attacker_country_id!=null)
        read("get_war_options",{target_country_id:p.target_country_id,proxy_war:true,attacker_country_id:row.attacker_country_id});
      if(record(row.attacker)&&row.attacker.country_id===p.attacker_country_id)
        read("get_diplomatic_actions",{action:"action_start_proxy_war",target_country_id:p.target_country_id,
          attackers:[fields(["country_id","casus_belli","war_goal"],row.attacker)]});
    }else if(p.defender_war_goals===true){
      if(row.action==="set_defender_war_goal"&&p.war_id===row.war_id&&p.target_country_id===row.target_country_id)
        add("propose_diplomatic_action",fields(["action","target_country_id","war_id","casus_belli","war_goal"],row),row);
    }else if(p.war_id!=null)add("offer_peace",{target_country_id:p.target_country_id,war_id:p.war_id,peace_status:row.peace_status},row);
    else {
      const pair={target_country_id:p.target_country_id,casus_belli:row.casus_belli,war_goal:row.war_goal};
      if(p.war_goal!=null||p.casus_belli!=null||p.invited_attacker_ids!=null){
        if(p.war_goal!==row.war_goal||p.casus_belli!==row.casus_belli||p.target_country_id!==row.target_country_id||
          !Array.isArray(row.invited_attacker_ids))return cards;
        const quote={...pair,invited_attacker_ids:row.invited_attacker_ids};
        if(row.invitation_willing===true&&p.invited_attacker_ids==null)read("get_war_options",quote);
        else if(row.can_submit===true&&JSON.stringify(p.invited_attacker_ids)===JSON.stringify(row.invited_attacker_ids))
          add("declare_war",quote,row);
      }else{
        add("declare_war",pair,row);
        if(row.invitation_query_supported===true)read("get_war_options",pair);
      }
    }
  }
  if(method==="get_situations"&&row.kind==="special_project"){
    if(row.system_id!=null)read("get_star_systems",{system_id:row.system_id,purpose:row.debris_id==null?"projects":"debris"});
    for(const key of ["project_operation_id","species_operation_id"])
      if(typeof row[key]==="string")read("get_control_state",{operation_id:row[key]});
    if(row.is_uplift===true&&row.uplift_species_id!=null)
      read("get_species",{modification:true,species_id:row.uplift_species_id});
    if(record(row.arguments)&&row.arguments.action==="start_special_project")
      nativeAction("start_special_project",row.arguments,row);
  }
  if(method==="get_situations"&&row.native_research_queued===true&&row.project_id!=null)
    choice("cancel_special_project",{project_id:row.project_id});
  if(method==="get_situations"&&row.collect_data_available===true&&row.project_id!=null){
    nativeAction("collect_data",{project_id:row.project_id},row);
    if(row.system_id!=null)nativeAction("collect_data",{target_system_id:row.system_id},row);
    read("get_fleets",row.debris_id==null?{role:"science"}:{});
  }
  if(method==="get_government"&&(p.discoveries||p.empire_choices)){
    if(record(row.arguments)&&row.native_valid===true&&typeof row.action==="string"&&
       ["activate_astral_action","activate_artifact_action","shroud_delve","select_active_tenet","reroll_tenets","ideology_action","cancel_ideology_action"].includes(row.action))
      nativeAction(row.action as PlayerAction,row.arguments,row);
    if(p.discoveries==="astral_actions"&&row.requires_system===true&&row.can_start_targeting===true&&row.action_key!=null)
      add("get_government",{discoveries:p.discoveries,action_key:row.action_key},row,["system_id"],true);
    if(p.empire_choices&&p.ideology_id==null&&row.ideology_id!=null)
      read("get_government",{empire_choices:p.empire_choices,ideology_id:row.ideology_id});
  }
  if(method==="get_government"&&list==="held_relics"&&row.relic_key!=null&&record(row.arguments))
    nativeAction("activate_relic",{relic_key:row.relic_key},row);
  if(method==="get_government"&&p.agendas===true){
    if(list==="options"&&record(row.arguments)&&row.arguments.action==="set_council_agenda")
      nativeAction("set_council_agenda",row.arguments,row);
    if(list==="current_agenda")for(const candidate of items(row.actions)){
      if(record(candidate.arguments)&&(candidate.action==="finish_council_agenda"||candidate.action==="finish_council_agenda_early"))
        nativeAction(candidate.action,candidate.arguments,candidate);
    }
  }
  if(method==="get_diplomacy"&&list==="first_contacts"&&row.first_contact_id!=null){
    read("get_diplomacy",{first_contacts:true,first_contact_id:row.first_contact_id,check_choices:true});
    for(const envoy of items(row.envoy_candidates))if(record(envoy.arguments))
      nativeAction("assign_first_contact",envoy.arguments,envoy);
  }
  if(method==="get_planets"&&p.section==="terraforming"&&p.link_index==null&&row.link_index!=null&&list==="options")
    read(method,{management:true,section:"terraforming",planet_id:p.planet_id,link_index:row.link_index});
  if(method==="get_planets"&&p.section==="terraforming"&&record(row.arguments)&&
      (row.arguments.action==="start_terraforming"||row.arguments.action==="cancel_terraforming"))
    nativeAction(row.arguments.action,row.arguments,row);
  return cards;
}
