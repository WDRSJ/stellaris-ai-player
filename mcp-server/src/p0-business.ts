import {additionalActions} from "./player-actions.js";
export const missionMethods=new Set(["order_fleet_move","order_survey","order_colonization","order_build_outpost",
  "resolve_event","recruit_army","order_army_action","order_military_action","claim","propose_diplomatic_action",
  "respond_diplomatic_offer","declare_war","offer_peace","embark_army","build_military_ship","build_colony_ship","order_build_special_expansion","set_domain_control","create_ship_design","update_ship_design"]);
export const queueMissions=new Set(["order_fleet_move","order_survey","order_build_outpost","order_colonization","order_build_special_expansion","order_military_action","order_army_action"]);
export const eventReads=new Set(["get_pending_events","get_event_details"]);

export const federationActions=["action_invite_to_federation","action_vote_for_federation_type"] as const;
export function isFederationDraft(action:unknown){return federationActions.some(a=>a===action);}
export const agreementActions=["action_negotiate_existing_agreement","action_demand_subjugation","action_ask_to_become_subjugated"] as const;
export function isAgreementAction(action:unknown) {
  return agreementActions.some(a=>a===action);
}
export function draftError(method:string,p:Record<string,unknown>):string|undefined {
  if(method==="respond_diplomatic_offer"&&p.war_invitation&&p.federation_vote)
    return "choose_exactly_one_ballot_type";
  if(method==="get_war_options"||method==="declare_war"){
    if(method==="get_war_options"&&(p.war_goal!==undefined||p.casus_belli!==undefined||p.invited_attacker_ids!==undefined)&&
      (!p.war_goal||!p.casus_belli||p.war_id!==undefined||p.proxy_war||p.defender_war_goals||p.attacker_country_id!==undefined))
      return "ordinary_invitation_requires_exact_war_goal_and_casus_belli";
    if(p.invited_attacker_ids!==undefined){
      const ids=p.invited_attacker_ids;
      if(!Array.isArray(ids)||!ids.length||ids.length>100||new Set(ids).size!==ids.length||
         ids.some(id=>!Number.isInteger(id)||id<0||id>=0xffffffff||id===p.target_country_id||id===p.country_id))
         return "distinct_third_country_invitees_required";
      if(method==="get_war_options"&&p.offset)return "invitation_quote_has_no_offset";
    }
    return;
  }
  const write=method==="propose_diplomatic_action";
  if(!write&&method!=="get_diplomatic_actions")return;
  if(p.favors!==undefined&&(!p.action||p.action==="action_sow_peace"||p.stacks!==undefined))
    return "favors_require_non_stacking_action";
  if(p.stacks!==undefined&&p.action!=="action_sow_peace")return "stacks_require_sow_peace";
  if(p.terms_offset!==undefined&&(write||p.trade===undefined&&p.agreement===undefined))
    return "terms_offset_requires_draft_quote";
  if(p.action==="action_start_proxy_war"){
    if(!Array.isArray(p.attackers)||p.attackers.length===0)return "quote_attackers_from_proxy_war_options";
    if(p.attackers.some(a=>a.country_id===p.target_country_id))return "proxy_target_cannot_attack_itself";
  }else if(p.attackers!==undefined)return "unexpected_proxy_attackers";
  if(p.action==="set_defender_war_goal"){
    if(!write||p.war_id==null||!p.casus_belli||!p.war_goal||p.envoy_id!=null)return "exact_defender_war_goal_required";
  }else if([p.war_id,p.casus_belli,p.war_goal].some(v=>v!==undefined))return "unexpected_defender_war_goal_fields";
  const trade=p.action==="action_offer_trade_deal",law=p.action==="action_vote_for_federation_law",agreement=isAgreementAction(p.action);
  if(p.deal_id!==undefined&&p.action!=="action_cancel_trade_deal"||write&&p.action==="action_cancel_trade_deal"&&p.deal_id==null)
    return "exact_trade_deal_id_required";
  if((p.trade_clause!==undefined||p.trade_side!==undefined)&&
      (write||!trade||p.trade!==undefined||p.trade_clause===undefined||p.trade_side===undefined||p.target_country_id==null))
    return "trade_clause_read_requires_side_action_and_target_without_draft";
  if((p.trade!==undefined&&!trade)||(write&&trade&&p.trade===undefined))return "exact_trade_draft_required";
  if((p.law_key!==undefined&&!law)||(write&&law&&p.law_key===undefined))return "exact_federation_law_required";
  if((p.agreement!==undefined&&!agreement)||(write&&agreement&&p.agreement===undefined))return "exact_agreement_draft_required";
  if(p.federation!==undefined&&!isFederationDraft(p.action)||write&&isFederationDraft(p.action)&&p.federation===undefined)
    return "exact_federation_draft_required";
  if(p.federation!==undefined&&(!p.federation||typeof p.federation!=="object"||Array.isArray(p.federation)||
     p.action==="action_vote_for_federation_type"&&!Object.hasOwn(p.federation,"type_key")))
    return "federation_type_and_name_required";
  if(p.attackers!==undefined||p.trade!==undefined||p.law_key!==undefined||p.agreement!==undefined||p.federation!==undefined||p.deal_id!==undefined){
    if([p.offset,p.limit,p.available_only,p.envoy_id].some(v=>v!==undefined))return "exact_draft_excludes_paging_filters_and_envoys";
  }
  if(p.agreement!==undefined){
    if(!p.agreement||typeof p.agreement!=="object"||Array.isArray(p.agreement))return "agreement_object_required";
    const a=p.agreement as Record<string,unknown>;
    const change=p.action==="action_negotiate_existing_agreement";
    if(change!==(a.agreement_id!==undefined)||(!change&&a.agreement_preset===undefined))
      return "agreement_id_or_preset_mismatch";
  }
}
export function isEmpireSetting(method:string,action:unknown){
  return method==="order_military_action"&&action==="set_home_base"||
    method==="set_domain_control"&&(action==="set_system_restriction"||action==="auto_research"||typeof action==="string"&&Object.hasOwn(additionalActions,action));
}
// Advertised lists describe observer intersection, never strategic consent.
// Older peers may omit lists for legacy commands. The new settings require
// a positive action grant from a current full-strategy pair.
export function unsupportedVariant(method:string,p:Record<string,unknown>,readiness:Record<string,unknown>){
  if(method==="resolve_event"&&(p.spy_stage!==undefined&&readiness.spy_choices===false||
     p.site_stage!==undefined&&(p.astral_rift_id!=null?readiness.rift_choices:readiness.site_choices)===false))return true;
  const actions=readiness.granted_actions??readiness.supported_actions,variants=readiness.supported_variants;
  const mode=p.action??({order_fleet_move:"move",order_survey:"survey",order_build_special_expansion:"build"} as Record<string,string>)[method];
  if(isEmpireSetting(method,mode)&&!Array.isArray(readiness.granted_actions))return true;
  if(Array.isArray(actions)&&mode!==undefined&&!actions.includes(mode))return true;
  if(method==="order_survey"&&mode==="research_anomaly"){
    const targets=readiness.research_anomaly_targets;
    if(targets&&typeof targets==="object"&&
       ((p.planet_id!==undefined&&"planet_id" in targets&&targets.planet_id===false)||
        (p.target_system_id!==undefined&&"target_system_id" in targets&&targets.target_system_id===false)))return true;
  }
  if(method==="set_domain_control"&&mode==="market_trade"&&Array.isArray(readiness.supported_trade_sides)&&
     !readiness.supported_trade_sides.includes(p.trade_side))return true;
  if(!Array.isArray(variants))return false;
  if(method==="create_ship_design")return !variants.includes(p.hull_key!==undefined?"hull_key":"base_design_id");
  if(method==="claim")return !variants.includes(p.remove?"claim_remove":"claim_add");
  if(method==="respond_diplomatic_offer")return !variants.includes(p.war_invitation?"war_invitation":p.federation_vote?"federation_vote":"diplomatic_reply");
  if(method==="propose_diplomatic_action"){
    const key=mode==="action_start_proxy_war"?"proxy_war":mode==="set_defender_war_goal"?"defender_war_goal":isAgreementAction(mode)?"agreement_draft":mode==="action_offer_trade_deal"?"trade_draft":mode==="action_cancel_trade_deal"?"trade_cancel":
      mode==="action_invite_to_federation"?"federation_invite":mode==="action_vote_for_federation_type"?"federation_type":
      mode==="action_vote_for_federation_law"?"federation_law":
      mode==="action_improve_relation"||mode==="action_harm_relation"?"envoy_relation":"diplomatic_proposal";
    return !variants.includes(key);
  }
  return false;
}

export function mergeFieldsValid(p:Record<string,unknown>) {
  if (p.fleet_id===undefined ||
      Object.keys(p).some(key=>!["action","fleet_id","other_fleet_id","fleet_ids","cancel_orders"].includes(key))) return false;
  if (p.fleet_ids===undefined) return p.other_fleet_id!==undefined&&p.other_fleet_id!==p.fleet_id;
  return p.other_fleet_id===undefined&&Array.isArray(p.fleet_ids)&&p.fleet_ids[0]===p.fleet_id&&
    new Set(p.fleet_ids).size>=2;
}
export function fleetGroupFieldsValid(p:Record<string,unknown>){
  if(p.fleet_id===undefined||!["clear_orders","go_mia"].includes(String(p.action))||
     (p.action==="go_mia"?p.mia_type!=="return_home":p.mia_type!==undefined)||
     Object.keys(p).some(k=>!["fleet_id","fleet_ids","action","mia_type"].includes(k)))return false;
  return p.fleet_ids===undefined||(Array.isArray(p.fleet_ids)&&p.fleet_ids.length>=1&&p.fleet_ids.length<=32&&
    p.fleet_ids[0]===p.fleet_id&&new Set(p.fleet_ids).size===p.fleet_ids.length);
}
export function homeBaseFieldsValid(p:Record<string,unknown>){
  return p.action==="set_home_base"&&p.fleet_id!=null&&p.starbase_id!=null&&
    Object.keys(p).every(k=>["action","fleet_id","starbase_id"].includes(k));
}
export function upgradeFieldsValid(p:Record<string,unknown>,read=false){
  if(p.action!=="upgrade"||p.fleet_id==null||p.append_queue===true&&p.replace_current===true)return false;
  const sites=read&&p.construction_queue_id===undefined;
  const optional=sites?["system_id","starbase_id","offset","limit"]:["construction_queue_id"];
  return (sites||p.construction_queue_id!==undefined)&&
    Object.keys(p).every(k=>["action","fleet_id","append_queue","replace_current",...optional].includes(k));
}
export function directAttackFieldsValid(p:Record<string,unknown>){
  return p.fleet_id!==undefined&&p.target_fleet_id!==undefined&&p.fleet_id!==p.target_fleet_id&&
    !(p.append_queue===true&&p.replace_current===true)&&
    Object.keys(p).every(key=>["action","fleet_id","target_fleet_id","append_queue","replace_current"].includes(key));
}

// The protocol schema validates IDs, keys and enum values. Keep each variant
// narrow before staging the operation. A missing ID and numeric zero differ.
export function designEditError(method:string,p:Record<string,unknown>){
  if(["validate_ship_design","create_ship_design","update_ship_design"].includes(method)){
    const hull=p.hull_key!==undefined;
    if(hull===(p.base_design_id!==undefined))return "choose_one_of_hull_key_or_base_design_id";
    if(hull&&(method==="update_ship_design"||p.expected_version!==undefined||p.revision_mode!==undefined))
      return "hull_draft_creates_new_id_only";
    if(hull&&p.quote_starbase_id!==undefined)return "quote_hull_at_shipyard_after_saving";
    // The native recipe has a separate slot map per stage. Preserve repeats
    // across stages but reject duplicate writes to one mount before dispatch.
    for(const stage of [p,...(Array.isArray(p.additional_stages)?p.additional_stages:[])]){
      if(Array.isArray(stage.slots)&&
          new Set(stage.slots.map((slot:{section_index:number;slot_index:number})=>
            slot.section_index+":"+slot.slot_index)).size!==stage.slots.length)
        return "duplicate_design_slot";
    }
  }
  if(p.revision_mode!=="native_component_edit")return;
  if((method!=="validate_ship_design"&&method!=="update_ship_design")||
      p.p0===true||p.country_id!==undefined||p.player_id==="p0-"+p.session_id||
      p.player_id==="paired-read-"+p.session_id)return "component_edit_single_player_only";
  if(p.additional_stages!==undefined||p.auto_upgrade!==undefined||!p.expected_version||p.quote_starbase_id===undefined||(p.stage_index??0)!==0||
     !Array.isArray(p.slots)||!p.slots.length||p.slots.some(s=>s.component_key===null)||
     [p.sections,p.core_components].some(x=>x!==undefined&&(!Array.isArray(x)||x.length!==0)))
    return "component_edit_requires_version_yard_and_occupied_slots";
}
export function missionError(method:string,p:Record<string,unknown>){
  if(!missionMethods.has(method)||p.p0!==true||method==="set_domain_control")return;
  if(method==="order_survey"&&p.automation_options!==undefined&&p.action!=="auto_survey")return "automation_options_require_auto_survey";
  if(p.revision_mode==="native_component_edit")return "component_edit_single_player_only";
  if(method==="create_ship_design"||method==="update_ship_design")
    return p.commit===true&&!!p.name&&((p.base_design_id!==undefined)!==(p.hull_key!==undefined))&&
      (method==="create_ship_design"?p.expected_version===undefined&&p.revision_mode===undefined:!!p.expected_version)
      ?undefined:"design_source_commit_or_version_missing";
  if(method==="build_military_ship"||method==="build_colony_ship")
    return p.starbase_id!==undefined&&p.design_id!==undefined&&(method!=="build_colony_ship"||p.species_id!==undefined)&&
      (p.ship_role===undefined||(method==="build_military_ship"&&["constructor","science","military_special","cultural_envoy"].includes(String(p.ship_role))))&&
      (p.build_token===undefined||p.build_token===p.operation_id)?undefined:"ship_fields_or_build_token_mismatch";
  if(method==="resolve_event")return p.commit===true?undefined:"event_commit_required";
  if(method==="recruit_army")return p.commit===true&&p.build_token?undefined:"recruitment_commit_and_token_required";
  if(method==="claim")return p.system_id!==undefined&&typeof p.remove==="boolean"?undefined:"claim_fields_required";
  if(method==="propose_diplomatic_action"){
    const invalid=draftError(method,p);
    if(invalid)return invalid;
    const envoy=["action_improve_relation","action_harm_relation"].includes(String(p.action));
    return p.target_country_id!==undefined&&!!p.action&&(p.envoy_id!==undefined)===envoy?undefined:"proposal_fields_mismatch";
  }
  if(method==="respond_diplomatic_offer")
    return p.actor_id!==undefined&&!!p.proposal_id&&typeof p.accept==="boolean"?undefined:"exact_offer_required";
  if(method==="declare_war")return p.target_country_id!==undefined&&!!p.war_goal&&!!p.casus_belli?draftError(method,p):"exact_war_goal_required";
  if(method==="offer_peace")return p.target_country_id!==undefined&&p.war_id!==undefined&&!!p.peace_status?undefined:"exact_peace_terms_required";
  if(method==="order_military_action"){
    if(p.action==="set_home_base"||p.starbase_id!==undefined){
      const {p0,country_id,session_id,player_id,confirm,operation_id,expected_world_id,expected_control_version,...selection}=p;
      return homeBaseFieldsValid(selection)?undefined:"home_base_fields_mismatch";
    }
    if(p.action==="upgrade"){
      const {p0,country_id,session_id,player_id,confirm,operation_id,expected_world_id,expected_control_version,...selection}=p;
      return upgradeFieldsValid(selection)?undefined:"upgrade_requires_shipyard_queue";
    }
    if(p.action==="merge"||p.action==="direct_attack"||p.action==="follow_fleet"||p.action==="clear_orders"||p.action==="go_mia"){
      const {p0,country_id,session_id,player_id,confirm,operation_id,expected_world_id,expected_control_version,...selection}=p;
      if(p.action==="clear_orders"||p.action==="go_mia")
        return fleetGroupFieldsValid(selection)?undefined:"fleet_group_fields_mismatch";
      return p.action==="merge"?(mergeFieldsValid(selection)?undefined:"merge_fleet_fields_mismatch"):
        (directAttackFieldsValid(selection)?undefined:"direct_attack_fields_mismatch");
    }
    const required=({stance:"stance",direct_attack:"target_fleet_id",merge:"other_fleet_id",split_ship:"ship_id",template_add_one:"design_id",template_remove_one:"design_id",
      upgrade:"construction_queue_id"} as Record<string,string>)[String(p.action)];
    if(!["stance","retreat","split_template","split_ship","template_add_one","template_remove_one","upgrade","reinforce","repair","return_to_base","direct_attack"].includes(String(p.action))||
       (required!=="design_id"&&(p.amount!==undefined||p.expected_desired!==undefined||p.stage_index!==undefined||p.expected_template_id!==undefined))||
       p.fleet_id===undefined||["stance","target_fleet_id","other_fleet_id","fleet_ids","mia_type","cancel_orders","append_queue","replace_current",
         "ship_id","design_id","construction_queue_id"].some(k=>(p[k]!==undefined)!==(required===k)))
      return "military_action_fields_mismatch";
    return;
  }
  if(method==="order_army_action"||method==="embark_army"){
    const act=method==="embark_army"?"embark":String(p.action);
    const moving=act==="move",landing=act==="land"||act==="invade";
    if(!["move","embark","embark_all","disband","retreat","land","invade"].includes(act)||
       (!landing&&(p.append_queue!==undefined||p.replace_current!==undefined))||(p.append_queue&&p.replace_current)||
       (p.army_id!==undefined)!==(act!=="embark_all")||
       (p.planet_id!==undefined)===moving||(p.target_system_id!==undefined)!==moving||
       (p.fleet_id!==undefined)!==(moving||landing)||(p.ground_combat_id!==undefined)!==(act==="retreat")||
       (moving?p.commit!==undefined:p.commit!==true))return "army_action_fields_mismatch";
    return;
  }
  if(method==="order_build_special_expansion"&&p.action==="cancel")return p.fleet_id!==undefined&&p.native_order_id!==undefined&&p.commit===true&&!p.append_queue&&!p.replace_current?undefined:"special_cancel_fields_mismatch";
  if(method==="order_build_special_expansion"&&(p.action==="dismantle"||p.action==="abort_dismantle"))
    return p.megastructure_id!==undefined&&p.commit===true&&!p.append_queue&&!p.replace_current&&
      [p.fleet_id,p.type,p.native_order_id,p.target_system_id,p.planet_id,p.toward_system_id].every(v=>v===undefined)
      ?undefined:"megastructure_dismantle_fields_mismatch";
  if(method==="order_build_special_expansion"&&p.action==="upgrade")
    return p.megastructure_id!==undefined&&typeof p.type==="string"&&p.commit===true&&!p.append_queue&&!p.replace_current&&
      [p.fleet_id,p.native_order_id,p.target_system_id,p.planet_id,p.toward_system_id].every(v=>v===undefined)
      ?undefined:"megastructure_upgrade_fields_mismatch";
  if(method==="order_survey"&&p.action==="excavate_site")
    return p.commit===true&&p.fleet_id!==undefined&&p.site_id!==undefined&&!p.replace_current&&
      [p.leader_id,p.ship_id,p.planet_id,p.target_system_id,p.project_id].every(v=>v===undefined)
      ?undefined:"excavation_fields_mismatch";
  if(method==="order_survey"&&p.action==="collect_data")
    return p.commit===true&&p.fleet_id!==undefined&&(p.project_id!==undefined)!==(p.target_system_id!==undefined)&&
      !(p.append_queue&&p.replace_current)&&[p.leader_id,p.ship_id,p.planet_id,p.site_id].every(v=>v===undefined)
      ?undefined:"collect_data_fields_mismatch";
  if(method==="order_fleet_move"&&(p.target_x_raw!==undefined||p.target_y_raw!==undefined)&&
    (p.action!==undefined||p.target_system_id===undefined||p.target_x_raw===undefined||p.target_y_raw===undefined))
    return "local_coordinates_require_both_axes_and_system_move";
  if(method==="order_fleet_move"&&p.action==="cancel")
    return p.commit===true&&p.fleet_id!==undefined&&p.native_order_id!==undefined&&!p.append_queue&&!p.replace_current&&
      [p.planet_id,p.ship_id,p.target_system_id,p.bypass_id,p.destination_bypass_id].every(v=>v===undefined)?
      undefined:"move_cancellation_fields_mismatch";
  if(method==="order_fleet_move"&&p.native_order_id!==undefined)return "native_order_id_requires_cancel";
  if(method==="order_fleet_move"&&p.action!==undefined){
    const orbit=p.action==="orbit_planet",use=p.action==="use_bypass",explore=p.action==="explore_bypass";
    return (orbit||use||explore)&&p.commit===true&&p.fleet_id!==undefined&&!(p.append_queue&&p.replace_current)&&p.ship_id===undefined&&
      (p.planet_id!==undefined)===orbit&&(p.bypass_id!==undefined)===(use||explore)&&(p.target_system_id!==undefined)===use&&
      (use||p.destination_bypass_id===undefined)?undefined:"native_navigation_fields_mismatch";
  }
  if(method==="order_survey"&&(p.action==="research_anomaly"||p.action==="auto_survey"))
    return p.commit===true&&p.fleet_id!==undefined&&p.leader_id===undefined&&p.ship_id===undefined&&
      Number(p.planet_id!==undefined)+Number(p.target_system_id!==undefined)===Number(p.action==="research_anomaly")&&
      p.project_id===undefined&&p.site_id===undefined&&!(p.append_queue&&p.replace_current)?undefined:"exploration_fields_mismatch";
  if(p.append_queue||p.replace_current){
    if(!queueMissions.has(method)||p.action!==undefined)return "p0_idle_fleet_required";
    if(p.append_queue&&p.replace_current)return "mutually_exclusive_queue_modes";
  }
  if(method==="order_survey"&&(p.action||p.leader_id!==undefined||p.commit!==undefined))
    return p.action==="assign_scientist"&&p.leader_id!==undefined&&p.commit===true&&p.fleet_id!==undefined&&
      p.ship_id===undefined&&p.planet_id===undefined&&p.target_system_id===undefined?undefined:"scientist_assignment_fields_mismatch";
  if(p.fleet_id===undefined||(method==="order_colonization"?p.planet_id:method==="order_survey"?p.planet_id??p.target_system_id:p.target_system_id)===undefined)
    return "fleet_and_target_required";
}
