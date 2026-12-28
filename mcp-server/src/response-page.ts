// Keep the JSON usable by a model. Never trim a submitted command into a false failure.
import { warReceiptFields } from "./war-facts.js";
import { READ_BUDGET, legacyField, researchNext } from "./l2.js";
export { READ_BUDGET };
export { decisionTables, expandDecisionTables } from "./brief-tables.js";
export { decisionView } from "./brief-decision.js";
type Row=Record<string,unknown>;
const size=(x:unknown)=>Buffer.byteLength(JSON.stringify(x),"utf8");
const record=(v:unknown):v is Row=>!!v && typeof v==="object" && !Array.isArray(v);
// Preserve evidence at every response size. A native order, a debit, a
// completed entity and a settlement are independent observations.
const extraEffectFields=[
  "created_template_id","template_overwritten","template_removed","desired_count","previous_queued_count","payment_recheck_required",
  "previous_design_id","installed_design_id","previous_target_design_id","pending_upgrade_design_id","previous_fleet_id","previous_enabled",
  "native_research_queued","research_queue_removed","sale_proceeds_confirmed","effective_target_id","native_order_id","queue_confirmed",
  "mission_completion_confirmed","previous_mission_key","starbase_removed","fleet_removed","fleet_retired","previous_level",
  "current_level","downgraded","previous_stance","previous_cloaked","is_cloaked","cloaking_cooldown",
  "native_execute_returned","start_date_hours","construction_started","module_active","scripted_followups_confirmed","last_activation_hours",
  "same_action_still_available","witness","election_active","support_count","previous_support_count","previous_capital_colony_id",
  "system_in_sector","fleet_id","target_fleet_id","ship_id","army_id","faction_id",
  "position_id","colony_id","system_id","planet_id","sector_id","leader_id",
  "starbase_id","megastructure_id","bypass_id","waystation_network_id","ideology_id","relation_id",
  "active_accord","project_id","first_contact_id","site_id","exhibit_id","template_id","vivarium_critter_id","previous_vivarium_count","vivarium_count","critter_removed","cull_reward_confirmed","cull_reward_raw",
  "target_design_id","enabled","stance","queue_mode","name","mission_key","bombardment_stance","previous_bombardment_stance","planet_killer_weapon",
  "heir","male","female","slot_index","position_key","designation_key",
  "module_key","overclock_key","ship_category_key","action_key","project_key",
  "plural","adjective","refund_quote_raw","refund_matches_quote",
  "activated","exhibit_state","stored_count","displayed_count","sale_proceeds_raw",
  "automation_group","automation_keys","previous_automation_keys","defaults_cleared",
  "cancelled_task","cancelled_native_order_id","cancelled_active_order","order_token","other_orders_preserved","prior_orders_replaced",
  "astral_rift_id","storm_id","snare_design_id",
  ...warReceiptFields,"attackers",
  "calling_key","next_calling_key","completion_id","completion_key_id","pending_completions","previous_pending_completions","calling_rejected","completion_acknowledged",
].join(" ");
const effectFields=extraEffectFields+" failure_stage failed_stage_index failed_section_index failed_section_key failed_slot_index failed_slot_key failed_component_key missing_slot_count failed_stage_power_balance power_shortfall power_balance"+
   " hull_key draft_source dual_hull_confirmed order_acceptance_confirmed native_order_present native_order_active dual_project_observed project_observation project_ledger_phase days_left same_country_project_reobserved project_operation_id species_operation_id project_completion_confirmed native_project_effects_returned uplifted_species_ids uplifted_species_count uplifted_species_ids_complete uplifter_country_id subject_kind subject_id subject_fleet_id open_on_binding dialog_history_complete duplicate_native_path_observed refresh_event_token selection_kind situation_id situation_key approach_key previous_approach_key approach_change_confirmed stage_before stage_after chain_key event_chain_id selected previous_pinned previous_tracked pinned tracked policy_change_confirmed group_key option_key previous_option_key tradition_key adoption_confirmed owned tree_key tree_newly_adopted tree_finished_now additional_finisher_key tree_progress_before tree_progress_after ascension_slots_before ascension_slots_after changed_hours_before changed_hours_after edict_key active_before active design_removed_from_empire retained_native_reference source_version source_version_scope process_started process_kind final_ideology_change_confirmed market_fee_percent credit_key debit_raw credit_raw debit_confirmed credit_received credit_rounded_to_zero credit_rounding_loss_raw before_fee_raw fee_raw quoted_total_raw quoted_amount_raw quoted_unit_price action_key usage_change_observed native_command_returned system_id unlocked used previous_charges remaining_charges cooldown_until_hours_raw ideology_id tenet_slot tenet_index tenet_key initial_draw last_delve_hours previous_delve_hours installed_tenet_id active_count reroll_count offered_tenets previously_active native_order_id fleet_id ship_id builder_ship_id type target_system_id toward_system_id planet_id owned_entity_id entity_id completion_basis charge_confirmed cost_raw refund_status refund_confirmed refund_raw work_done work_required construction_started completion_confirmed new_design_id base_design_id observed_design_id source_id_retained native_in_place changed_component_count source_order_records_preserved physical_refit_confirmed template_migration_confirmed actual_refit_count paid_reinforcement_records_preserved queued_reinforcements_retargeted previous_upgrade_targets_reassigned edict_key active active_before decision_key trade_id price amount resource_key currency_key stockpile_delta_raw charge_matches_quote building_id building_slot_index district_id colony_id queue_append_confirmed selected_dialog_option next_event_token event_cleanup_observed leader_id previous_location_id replace_leader_id"+
  " site_id chapter chapter_count days_left_raw native_order_active site_completed site_locked relic_key activation_confirmed last_activated_relic_key native_valid_after cooldown_active cooldown_days_before cooldown_days_remaining"+
  " cancel_only cancellation_pending same_frame_readback follow_order_installed attack_when_in_range stance_options native_method same_country_research_reobserved source_population_at_resolution target_population_at_resolution population_basis population_readback_complete population_conversion_confirmed converted_population native_project_effects_returned failure_confirmed source_population_before target_population_before source_population_after target_population_after species_project_state project_id project_key project_state project_mode project_status_raw project_before_status_raw project_present project_started research_area native_research_queued project_queue_index progress_date last_progress_raw progress_needed_raw deposit_id blocker_cleared first_contact_id assignment_confirmed planet_class target_planet_class terraforming_started terraforming_cancelled"+
   " template_removed_from_empire removed_from_owned_species native_species_reference_retained government_configuration_confirmed draft_civic_count reform_cost_unity_raw authority_changed"+
   " landing_order_id landing_work_observed landing_species_observed planet_colonizing_observed landing_identity_conflict ship_contribution_confirmed ship_consumption_confirmed strategic_goal_achieved order_completion_confirmed"+
   " construction_type carrier_id carrier_type lifecycle_phase queued_effect_verified entity_delta_observed decision_effect_returned builder_attribution_confirmed downstream_result readback_limit work_done_raw work_required_raw full_queue_transition_verified"+
   " terraforming_state link_index original_planet_class remaining_work_raw remaining_days time_basis progress_percent"+
   " retrofit target_design_id source_desired template_retrofit_confirmed all_source_stages template_capacity_preserved paid_payloads_preserved paid_targets_updated ship_targets_updated source_ships_unchanged installed_design_ids_changed separate_upgrade_order"+
  " template_id desired_before desired_after stage_index expected_template_id reinforcements_queued queued_items_unchanged paid_order_records_unchanged"+
   " template_overwrite_observer template_overwrite_count template_overwrite_quota_changes template_overwrites_truncated"+
   " original_ship_count verified_ship_count original_ships_at_primary original_ships_unlocated result_ship_count additional_ship_count"+
   " factory_ship_ids factory_ship_ids_truncated reinforcement_factory_pairs currently_verified_ship_count"+
   " reinforcement_factory_delivery_confirmed reinforcement_target_state reinforcements_ever_joined reinforcement_common_fleet_id reinforcement_common_original_hulls reinforcement_original_hull_count reinforcements_with_original_hulls reinforcements_in_other_fleets reinforcement_observation_ended"+
   " template_model_writes template_paid_attachment_increments template_observed_joins template_observed_merge_comparisons template_merge_writer_design_changes"+
   " template_drift_observed template_drift_truncated template_join_observer template_merge_comparison_observer template_merge_source_observer"+
   " template_target_observer template_target_assignments native_equivalent_rebindings installed_design_ids_changed"+
   " refit_group_count refit_groups_truncated pending_physical_refit_count pending_targets_cleared equivalent_pending_targets_retained"+
   " paid_join_raised_satisfied_quota quota_change_ship_id quota_change_design_id quota_change_sequence"+
   " quota_before_join quota_after_join prejoin_census_truncated"+
   " physical_hulls_preserved equivalent_rebind_hulls_truncated equivalent_rebind_source rebound_hulls_truncated"+
   " reinforcement_item_count reinforcements_joined reinforcement_deliveries_witnessed queued_reinforcements_remaining individual_order_attribution"+
   " reinforcement_accounting_complete uncancelled_deliveries_confirmed retained_queue_order_unchanged template_cancelled_queue_count"+
   " native_station_create_called native_station_holder_verified native_station_finish_without_creation native_station_create_returned"+
   " native_station_link_confirmed station_ship_id station_fleet_id station_design_preserved created_station_design_id requested_station_design_id"+
   " station_requote_observed station_release_matches_reservation station_activation_count first_station_payment_step"+
   " arrival_confirmed move_finish_kind move_finish_step move_finish_hours queue_prefix_preserved retargeted_in_place"+
   " survey_scope survey_target_count survey_observer_bound survey_batch_count survey_batch_confirmed survey_native_holder_count scan_work_observed"+
   " anomaly_key anomaly_scope anomaly_state anomaly_finish_hours anomaly_finish_returned anomaly_cleared anomaly_still_listed automation_enabled automation_options dual_anomaly_queue known_anomaly_count anomaly_ordered_count anomaly_finished_count unqueued_anomaly_count unqueued_anomalies_truncated anomaly_orders_present active_anomaly_planet_id primary_star_id builder_observer_bound"+
   " restricted previous_restricted other_restrictions_preserved template_id starbase_id home_starbase_id previous_home_starbase_id manual_template_before manual_template manual_template_unchanged"+
   " home_station_ship_id template_quantities_unchanged queued_items_unchanged desired_ship_count paid_queue_count same_frame_readback area enabled previous_enabled other_areas_preserved auto_research_enabled"+
   " navigation_state navigation_witness_hours exploration_confirmed observed_destination_bypass_id observed_destination_system_id bypass_id destination_bypass_id source_system_id in_requested_orbit objective_observed"+
   " collect_scope collect_data_state collect_candidate_count collect_ordered_count unqueued_project_count unqueued_projects_truncated queue_limit_reached collect_dispatched_complete native_project_effects_returned project_objective_met";
// Keep immediate action proof separate from eventual results on condensed
// control pages. Never manufacture a completion when only queued.
const commandProof="galactic_focus_confirmed pass_date_hours_raw called_in_count resolution_favors_used remaining_favor_capacity linked_subject_count linked_subject_votes_confirmed subject_rights_verified subject_votes_excluded proposal_registered proposal_withdrawn emergency_session_started veto_confirmed freeze_date_hours_raw session_ended is_member favors_applied favors other_ballots_preserved result_query network_id spy_operation_id spy_target_id operation_key target_country_id auto_accept auto_accept_before asset_ids operation_state operation_created operation_cancelled completion_scope assigned_assets_confirmed assets_returned returned_asset_count quoted_resource_delta_raw espionage_outcome_confirmed all_species changed_species_ids changed_species_ids_truncated matched_count changed_count default_rights reset_confirmed current_rights previous_rights same_country_colony_reobserved same_country_fleet_reobserved original_player_id previous_zone_id previous_zone_key zone_id source_district_id previous_district_key source_level_before source_level_after old_building_id new_building_id building_slot_index building_key_confirmed ruin_cleared completion_basis war_start_day proposal_actor_id proposal_recipient_id reply_source paid_refit_count cost_basis cost_scope charge_raw charge_window original_operation_id refund_matches_reserved refund_confirmed refund_raw current_key change_unlocked_hours can_change_now expected_refit_count waiting_refit_count verified_refit_count all_paid_platform_refits_installed physical_refit_confirmed district_level_before district_level_after right_group right_key previous_key war_id peace_status proposal_id target_country_id truce_before truce_after terms_confirmed war_end_confirmed observed_terms settlement_attribution settlement_time_source end_day attackers_surrendered defenders_surrendered target_fleet_id zone_slot_id zone_slot_index district_id previous_ascension_tier moved source_size_before source_size target_size_before target_size target_pop_group_id species_id progress_raw progress_needed_raw queue_id cost_raw previous_workforce_limit_raw previous_automated_workforce_limit_raw previous_favorite_key workforce_reallocation_verified confirmed_scope designation_key previous_designation_key automatic previous_automatic installed_key queue_item_confirmed execution_confirmed submitted accepted event_token event_instance_id option_index requested_option recorded_option event_after_observed dialog_step causal_attribution starbase_id category slot_index construction_key pop_group_id target_colony_id ascension_tier job_id job_key workforce_limit_raw automated_workforce_limit_raw favorite action execution_verified confirmation_scope delivery_confirmed completion_confirmed event_effect_observed event_still_open event_cleanup_observed resolution_confirmed next_event_token selected_dialog_option queued queue_append_confirmed building_enabled enabled_before trade_side monthly_settlement_verified exchange_confirmed resolution_id resolution_key previous_vote vote vote_recorded resolution_outcome other_ballots_preserved";
const effectProof=(op:Row)=>{
  const e=op.effect;
  if(!record(e))return {};
  if(op.method!=="set_domain_control"&&!(op.method==="order_fleet_move"&&e.action==="cancel")&&
     !(op.method==="order_survey"&&e.action==="auto_survey"))return {};
  const keys=(commandProof+" "+effectFields+" completed observed queued group_key option_key tradition_key approach_key situation_id position_id army_id auto_generate auto_generate_designs other_monthly_trades_preserved building_key district_key result_query queue_item_id reserved_resources_raw cancellation_confirmed full_queue_transition_verified").split(" ");
  const out:Row=Object.fromEntries(keys.filter(k=>Object.hasOwn(e,k)).map(k=>[k,e[k]]));
  if((e.action==="set_species_right"||e.action==="set_default_species_right")&&record(e.changes)&&size(e.changes)<1800)out.changes=e.changes;
  for(const k of ["before","after"])if(Object.hasOwn(e,k)&&size(e[k]??null)<=600)out[k]=e[k];
  return {effect:out};
};
const diplomaticProof=("proposal_id proposal_exact proposal_state proposal_actor_id proposal_recipient_id proposal_accepted response_confirmed "+
  "proposal_date_hours_raw timeout_hours_raw recipient_proposal_id recipient_timeout_hours_raw action_key trade_perspective trade_settlement_callback "+
  "trade_has_immediate_terms trade_has_active_terms trade_registry_required trade_deal_registered trade_transfers_verified trade_active_terms_verified "+
  "effect_source overlord_country_id subject_country_id subject_integration_active subject_integration_completed subject_release_confirmed "+
  "integration_started subject_integration_state subject_integration_started_hours_raw subject_integration_finished_hours_raw "+
  "subject_integration_completion_source secret_fealty_active pledging_country_id beneficiary_country_id "+
  "pre_ftl_actor_id pre_ftl_country_id pre_ftl_effect pre_ftl_active_before pre_ftl_active pre_ftl_transition_confirmed effect_actor_id effect_recipient_id sow_peace_effect_confirmed stacks sow_peace_hours_raw opinion_modifier_key opinion_modifier_before_raw opinion_modifier_after_raw insult_confirmed insult_hours_raw previous_insult_hours_raw ideology_invitation_confirmed ideology_invitation_notification_id ideology_invitation_hours_raw final_ideology_change_confirmed "+
  "favors favors_debit_confirmed favors_before favors_after favors_effect_source "+
  "request_followup_state followup_actor_id followup_recipient_id followup_proposal_id followup_action_key followup_timeout_hours_raw "+
  "federation_operation imperial_membership_confirmed community_member_country_id galactic_emperor_id "+
  "trade_effect_source effect_confirmed deal_id deal_cancelled imperial_council_member permanent_council_member imperial_council_change_confirmed agreement_effect_observed active_agreement_id agreement_effect_source source_agreement_id "+
  "war_invitation recorded_vote federation_id federation_vote federation_vote_state federation_tally_source actor_id recipient_id voter_id vote_recorded recorded_vote latest_member_vote "+
  "federation_change_confirmed member_country_ids federation_type federation_effect_source law_key law_change_confirmed law_effect_source "+
  "domestic_witness_segments domestic_segments_received domestic_segment_conflict "+
  "uplift_target_confirmed uplift_confirmed project_completion_confirmed default_species_confirmed base_species_id default_species_id previous_default_species_id "+
  "trade_vote_proposal_id trade_vote_side trade_vote_state trade_vote_federation_id trade_vote_actor_id trade_vote_recipient_id trade_settlement_confirmed "+
  "trade_vote_action_key trade_vote_date_hours_raw trade_vote_timeout_hours_raw "+
  "diplomacy_witness_segments diplomacy_segments_received diplomacy_segment_conflict diplomatic_terms_field diplomatic_receipt_offset "+
  "attackers proxy_attacker_count proxy_war_confirmed proxy_war_effect_source completion_scope individual_war_outcomes_confirmed "+
  warReceiptFields.join(" ")+" "+
  "diplomatic_receipt peer_confirmed original_evidence_retained").split(" ");
const cancellationFields="cancel_operation_id cancelled_by_operation_id original_operation_id cancelled_order_id cancellation_confirmed refund_confirmed refund_matches_reserved refund_matches_debit refund_step refund_raw cancellation_scope queue_delivery_conflict original_queue_source original_queue_sequence cancelled_queue_count remaining_queue_count execution_stage reconciliation_result no_execution_confirmed submitted completion_confirmed do_not_retry queue_item_id queue_id "+
  "newly_cancelled_queue_count all_items_cancelled template_cancellation_observed template_paid_rows_removed template_cancelled_item_count "+
  "reinforcement_cancellation reinforcement_fleet_id reinforcement_template_id paid_design_id paid_stage_index "+
  "reinforcement_link_confirmed reinforcement_link_conflicts reinforcement_cancellation_observed direct_queue_cancellation_observed "+
  "queue_cancellations_truncated template_cancellations_truncated "+
  "template_linked_item_count template_unlinked_item_count template_linkage_complete template_queue_conflicts refund_scope refund_window";
const siteEventFields="spy_hold_operation_id spy_option_basis network_id spy_operation_id spy_stage spy_archive_confirmed spy_archive_step spy_archive_hours spy_selection_submitted spy_selection_can_continue spy_selection_step spy_selection_hours spy_selection_operation_id spy_selection_state site_hold_operation_id site_option_basis site_id astral_rift_id event_instance_id option_index event_definition site_stage archive_operation_id archive_sequence site_archive_confirmed site_archive_step site_archive_hours site_selection_submitted site_selection_can_continue site_selection_step site_selection_hours site_selection_operation_id site_selection_state resolution_confirmed original_operation_id".split(" ");
// Batch summaries and the detailed fallback must recognize the same native
// evidence, especially two-stage events, cancellations and paired receipts.
export const receiptFieldNames: ReadonlySet<string> = new Set([
  ...commandProof.split(" "), ...effectFields.split(" "), ...cancellationFields.split(" "),
  ...siteEventFields, ...diplomaticProof,
]);
const textFields=/^(?:.*_)?(?:reason|message|description|tooltip|name|title|explanation|hint|blocker|blockers)$/;
export function cleanText(value:unknown,display=false):unknown {
  if (typeof value==="string") {
    if(!/[\x00-\x1f\x7f]/u.test(value)) return value;
    return value.replace(/\x13[^\x13]*\x13/gu,"").replace(/\x11[\w!]/gu,"")
      .replace(/[\x00-\x1f\x7f]/gu,display?" ":"").trim();
  }
  if(Array.isArray(value)) return value.map(v=>cleanText(v,display));
  if(record(value)) return Object.fromEntries(Object.entries(value).map(([k,v])=>[k,cleanText(v,textFields.test(k))]));
  return value;
}
const pages:Record<string,string>={
  ...legacyField,get_status:"attention",get_war_options:"checks",
  get_pending_events:"pending_events",get_event_details:"options",
  get_ship_designs:"designs",get_ship_design_options:"options",
  get_armies:"armies",get_army_recruit_options:"options",get_invasion_options:"options",
  get_fleets:"fleets",get_star_systems:"systems",get_planet_build_options:"options",
  get_colony_ship_build_options:"options",get_military_ship_build_options:"options",
  get_colonization_options:"options",get_diplomatic_offers:"offers",get_diplomatic_actions:"actions",get_military_action:"rows"
};
const detailMethods=new Set([...Object.keys(legacyField),"get_star_systems","get_fleets","get_ship_designs","get_ship_design_options"]);
function detailArray(root:unknown,path:string):unknown[]|undefined {
  if(!/^[a-z_]{1,64}(?:\.[0-9]{1,6}\.[a-z_]{1,64}){0,5}$/u.test(path)) return;
  const parts=path.split(".");
  for(const part of parts) {
    if(!root || typeof root!=="object" || !Object.hasOwn(root,part)) return;
    root=(root as Row)[part];
  }
  return Array.isArray(root)?root:undefined;
}
function listSummary(value:Row,prefix=""):Row {
  const copy={...value};
  const omitted:Row={};
  for(const [field,list] of Object.entries(value)) {
    if(!Array.isArray(list) || size(list)<=1024 || !/^[a-z_]{1,64}$/u.test(field)) continue;
    omitted[prefix+field]=list.length;
    delete copy[field];
  }
  if(Object.keys(omitted).length) {
    copy.detail_lists=omitted;
    copy.detail_hint="Use the exact object ID or definition key with list_key and list_offset.";
  }
  return copy;
}
function detailPage<T extends {status:string,data:Row}>(method:string,reply:T,params:Row,rows:unknown[]):T {
  const key=String(params.list_key);
  const single=rows.length===1 && record(rows[0])?rows[0]:undefined;
  let path=key;
  const evidence:Row={};
  if(method==="get_ship_designs") {
    // The DLL filters by full design ID before paging. A leading designs.0
    // names that singleton, never a position in an unfiltered roster.
    const d=reply.data;
    for(const field of ["session_generation","readback_complete","readback_issues","readback_issue_items",
      "verified_empty_name_count","verified_empty_name_design_ids","verified_empty_name_ids_truncated",
      "readback_issue_items_truncated","collection_verified","name_comparison_ready"]) if(Object.hasOwn(d,field)) evidence[field]=d[field];
    if(record(d.design_reference_check))evidence.reference_query={design_id:params.design_id,reference_offset:0,reference_limit:12};
    if(d.reason) evidence.source_reason=d.reason;
    if(typeof params.design_id!=="number" || !single || single.design_id!==params.design_id)
      return {...reply,status:"invalid_target",data:{...evidence,reason:"detail_design_unverified",list_key:key}};
    for(const field of ["design_id","reference_generation","design_version","version_source","version_unavailable_reason",
      "detail_unavailable_reason","name_issue","name_state","identity_source","revision_block","hull_key"]) if(Object.hasOwn(single,field)) evidence[field]=single[field];
    if(key.startsWith("designs.0.")) path=key.slice("designs.0.".length);
  }
  const a=detailArray(single,path);
  if(!a) return {...reply,status:"invalid_target",data:{...evidence,reason:"detail_list_unavailable",list_key:key}};
  const from=Number(params.list_offset??0);
  const items:unknown[]=[];
  const identity=Object.fromEntries(Object.entries(params).filter(([k])=>k.endsWith("_id") ||
    k==="key" || (k.endsWith("_key") && k!=="list_key")));
  const build=()=>{
    const more=from+items.length<a.length;
    return {...reply,data:{...identity,...evidence,list_key:key,items,offset:from,total_count:a.length,
      returned_count:items.length,has_more:more,next_offset:more?from+items.length:null,
      next_page:more?{...params,list_offset:from+items.length}:null}};
  };
  for(let i=from;i<a.length && items.length<32;i++) {
    const item=a[i];
    items.push(item);
    if(size(build())>READ_BUDGET-512) {
      items.pop();
      if(items.length || !record(item)) break;
      items.push(listSummary(item,key+"."+i+"."));
      if(size(build())>READ_BUDGET-512) items.pop();
      break;
    }
  }
  if(!items.length && from<a.length) return {...reply,status:"unavailable_action",
    data:{...identity,...evidence,list_key:key,offset:from,reason:"single_detail_exceeds_budget"}};
  return build();
}
function progress(v:unknown,offset:number) {
  return typeof v==="number" && Number.isSafeInteger(v) && v>offset && v<=0x100000;
}
// The DLL scans sparse country references. Only the low 24 bits identify
// the table slot. A continuation must never repeat a pairing preparation.
function rosterPage<T extends {status:string,data:Row,session_id?:unknown}>(reply:T,params:Row,rows:unknown[]):T {
  const d=reply.data,offset=Number(d.offset??params.offset??0),budget=READ_BUDGET-512;
  const cursor=(offset:unknown)=>({session_id:reply.session_id,offset,limit:params.limit});
  const unavailable=(reason:string)=>({...reply,status:"unavailable_action",
    data:{auto_pair:d.auto_pair,pairing_check:d.pairing_check,reason,readback_complete:false,
      do_not_retry:params.prepare_country_id!==undefined,read_only_page:{...cursor(offset),limit:1}}});
  let next=d.next_offset??null;
  const finish=()=>Object.assign(d,{empires:rows,offset,next_offset:next,returned_count:rows.length,
    has_more:next!==null,next_page:next===null?null:cursor(next)});
  if(next!==null&&!progress(next,offset))return unavailable("roster_cursor_invalid");
  finish();
  while(rows.length>1 && size(reply)>budget){
    const omitted=rows.pop(),id=record(omitted)?omitted.country_id:undefined;
    if(typeof id!=="number"||!Number.isSafeInteger(id)||id<0||id>=0xffffffff)
      return unavailable("roster_cursor_invalid");
    const slot=id&0xffffff;
    if(!progress(slot,offset)||(typeof next==="number"&&slot>=next))return unavailable("roster_cursor_invalid");
    next=slot;
    finish();
  }
  if(size(reply)>budget&&rows.length===1&&record(rows[0])){
    const {civics,ethics,founder_species_name,...identity}=rows[0];
    rows[0]={...identity,roster_detail_omitted:true};
  }
  return size(reply)<=budget?reply:unavailable("single_roster_entry_exceeds_budget");
}
// A native search cursor can stay in one system or on one planet. A page
// shortened here resumes at the first unreturned source, including full IDs.
function mapPage<T extends {status:string,data:Row}>(reply:T,params:Row,preserve:boolean):T{
  const d=reply.data;
  const rows=d.systems,route=params.route_fleet_id!=null;
  const invalid=()=>({...reply,status:"resync_required",data:{reason:"map_cursor_invalid",readback_complete:false,restart_offset:0}});
  if(!Array.isArray(rows)||d.offset!==(params.offset??0))return invalid();
  const cursor=[Number(d.offset),Number(d.body_start??0),Number(d.deposit_start??0)];
  const next=(at:unknown,body:unknown,deposit:unknown)=>{
    const point=[at,body,deposit];
    const valid=point.every(v=>typeof v==="number"&&Number.isSafeInteger(v)&&v>=0&&v<0xffffffff);
    const i=point.findIndex((v,n)=>v!==cursor[n]);
    if(!valid||i<0||Number(point[i])<=cursor[i]||typeof d.window_id!=="string"||
       (params.window_id!=null&&params.window_id!==d.window_id))return false;
    const page:Row={...params,offset:at,window_id:d.window_id};
    delete page.body_start;delete page.deposit_start;
    if(!route&&["bodies","colonizable","deposit"].includes(String(params.purpose))){
      page.body_start=body;
      if(params.purpose==="deposit")page.deposit_start=deposit;
    }
    Object.assign(d,{next_offset:at,has_more:true,next_page:page});
    if(!route)Object.assign(d,{next_body_start:body,next_deposit_start:deposit});
    return true;
  };
  if(d.next_offset==null){d.next_page=null;d.has_more=false;}
  else if(!next(d.next_offset,d.next_body_start??0,d.next_deposit_start??0))return invalid();
  if(preserve)return reply;
  while(rows.length>1&&size(reply)>READ_BUDGET-512){
    const last=rows.pop();
    if(!record(last)||!(route?next(last.step,0,0):next(last.source_offset,last.source_body_id,last.source_deposit_id)))
      return invalid();
    d.returned_count=rows.length;
    d.source_page_trimmed=true;
  }
  return reply;
}

export function pageReply<T extends {status:string,data:Row}>(method:string,reply:T,params:Row,preserveDetail=false):T {
  const d=reply.data;
  if(method==="list_empires"&&reply.status==="ok"&&Array.isArray(d.empires))
    return rosterPage(reply,params,d.empires.slice());
  if(method==="get_special_expansion_options"&&reply.status==="ok"&&params.megastructure_id==null&&Object.hasOwn(d,"next_offset")){
    const next=d.next_offset,site=d.next_site_offset,offset=Number(params.offset??0),start=Number(params.site_offset??0);
    const cursor=(v:unknown):v is number=>typeof v==="number"&&Number.isSafeInteger(v)&&v>=0&&v<=0xfffffffe;
    // A continuation may stay on the same builder and system only if the
    // position within that pair advances. Reset it on the next pair.
    if((site!=null&&!cursor(site))||(next==null?site!=null:
        !cursor(next)||next<offset||next===offset&&(!cursor(site)||site<=start)))
      return {...reply,status:"unavailable_action",data:{reason:"construction_site_cursor_invalid",readback_complete:false}};
    const page:Row={...params,offset:next};
    if(site!=null)page.site_offset=site;
    else delete page.site_offset;
    d.next_page=next==null?null:page;
    d.has_more=next!=null;
    if(size(reply)>READ_BUDGET-512&&Array.isArray(d.builders)){
      d.builders=d.builders.map(x=>record(x)?{fleet_id:x.fleet_id,ship_id:x.ship_id,menu_query:x.menu_query}:x);
      d.builder_details_omitted=true;
    }
    if(size(reply)>READ_BUDGET-512&&Array.isArray(d.options)&&params.station_type&&d.options.length){
      // Each valid station already has its full arguments in options.
      d.candidates=d.options.filter(x=>record(x)&&x.currently_available===true).map(x=>record(x)?
        {arguments:x.arguments,site_index:x.site_index,can_submit:x.can_submit,submission_supported:x.submission_supported}:x);
      d.candidate_details_in_options=true;
    }
    return reply;
  }
  if(reply.status!=="ok" || (method!=="get_research" && !Object.hasOwn(pages,method))) return reply;
  if(method==="get_star_systems"&&(params.route_fleet_id!=null||params.purpose!=null))return mapPage(reply,params,preserveDetail);
  const legacy=record(d.page)?d.page:undefined;
  const offset=Number(d.offset??legacy?.offset??params.offset??0);
  // The optional definition and candidate streams have sparse cursors
  // independent of the player's adopted traditions or employed leaders.
  const leader=method==="get_leaders"&&params.leader_id!=null;
  const extra=method==="get_traditions"?"definition":method==="get_leaders"&&!leader?"candidate":undefined;
  if(extra&&Object.hasOwn(d,"next_"+extra+"_offset")){
    const cursor=d["next_"+extra+"_offset"];
    if(cursor!==null&&!progress(cursor,offset))
      return {...reply,status:"unavailable_action",data:{reason:"choice_cursor_invalid",readback_complete:false}};
    d["next_"+extra+"_page"]=cursor===null?null:{...params,offset:cursor};
  }
  const research=method==="get_research"&&params.research_view==null;
  const next=Object.hasOwn(d,"next_offset")?d.next_offset:research?researchNext(d):legacy?.next_offset;
  const invalid=()=>({...reply,status:"unavailable_action",data:{reason:"l2_cursor_invalid",readback_complete:false}});
  if(next!==null && next!==undefined && !progress(next,offset)) return invalid();
  if(method==="get_diplomatic_offers"||method==="get_diplomatic_actions"||method==="get_diplomacy"&&params.diplomatic_view==="federation_votes"){
    const quote=method==="get_diplomatic_actions";
    const items=quote?[d]:method==="get_diplomatic_offers"?d.offers:d.rows;
    if(Array.isArray(items))for(const item of items){
      if(!record(item))return invalid();
      if(params.proposal_id!=null&&item.proposal_id!==params.proposal_id)return invalid();
      if(item.terms_paged!==true)continue;
      const page=item.terms_page,from=Number(params.terms_offset??0);
      if(!record(page)){
        if(quote||params.proposal_id!=null||typeof item.proposal_id!=="string"||item.terms_offset!==0)return invalid();
        item.next_terms_page={proposal_id:item.proposal_id,terms_offset:0,
          ...(method==="get_diplomacy"?{diplomatic_view:"federation_votes"}:{actor_id:item.actor_id})};
        continue;
      }
      if(page.offset!==from||!Array.isArray(page.terms)||!page.terms.length||page.terms.length>24||
         page.count!==page.terms.length||typeof page.total!=="number"||!Number.isSafeInteger(page.total)||
         page.total<from+page.terms.length||page.total>262144||
         page.terms.some(term=>!record(term)||!Array.isArray(term.path)||!term.path.length||!Object.hasOwn(term,"value")))return invalid();
      const more=from+page.terms.length<page.total;
      if(page.has_more!==more||page.next_offset!==(more?from+page.terms.length:null))return invalid();
      // Do not multiply a large quotation by copying its entire draft into
      // the continuation. A draft page always reuses the exact original input.
      item.next_terms_page=more?quote?{reuse_draft:true,terms_offset:page.next_offset}:
        {proposal_id:item.proposal_id,terms_offset:page.next_offset,
         ...(method==="get_diplomacy"?{diplomatic_view:"federation_votes"}:{actor_id:item.actor_id})}:null;
    }
  }
  if(research && next!==undefined) {
    d.offset=offset;
    d.next_offset=next;
    d.has_more=next!==null;
    d.next_page=d.has_more?{...params,offset:next}:null;
    return reply;
  }
  if(method==="get_ship_designs"){
    if(params.layout_view!=null){
      if(d.design_id!==params.design_id||d.layout_view!==params.layout_view||!Array.isArray(d.rows)||
         d.rows.some((row,i)=>!record(row)||row.source_offset!==offset+i)||
         (d.next_offset!=null&&d.next_offset!==offset+d.rows.length))return invalid();
      if(typeof d.design_version==="string")params={...params,expected_version:d.design_version};
    }else{
      const reference=record(d.design_reference_check)?d.design_reference_check:d;
      if(reference.current_owned===false&&reference.save_as_candidate===true&&reference.design_id===params.design_id)
        reference.save_as_new={validate:{method:"validate_ship_design",base_design_id:reference.design_id,requires:["name"]},
          omit:["expected_version","revision_mode"],compact_commit:{tool:"ai_player_save_design",op:"create"},
          original_retained:true,requires_native_validation:true};
      const from=Number(params.reference_offset??0);
      const refs=Array.isArray(reference.references)?reference.references:
        Array.isArray(reference.referenced_noncurrent_design_ids)?reference.referenced_noncurrent_design_ids:undefined;
      if(refs){
        const more=()=>typeof reference.next_reference_offset==="number";
        if(more()&&(!refs.length||reference.next_reference_offset!==from+refs.length))return invalid();
        const update=()=>{
          d.next_reference_page=more()?{...(params.design_id==null?{}:{design_id:params.design_id}),
            reference_offset:reference.next_reference_offset,reference_limit:params.reference_limit??24,
            offset:0,limit:1}:null;
        };
        update();
        if(!preserveDetail&&!params.list_key){
          while(refs.length>1&&size(reference===d?refs:reference)>Math.floor(READ_BUDGET/2)){
            refs.pop();reference.next_reference_offset=from+refs.length;
          }
          update();
        }
      }
    }
  }
  const chart=method==="get_galaxy"&&(params.overview===true||params.map===true||params.system_id!=null||
    params.jumps!=null||params.center_system_id!=null);
  const slotPage=method==="get_planet_build_options"&&d.slot_page===true;
  const sitePage=method==="get_planet_build_options"&&d.site_page===true;
  const sparseBuild=method==="get_planet_build_options"&&d.sparse_page===true;
  const field=sitePage?"construction_sites":slotPage?"zone_slots":method==="get_ship_designs"&&params.layout_view!=null||method==="get_research"&&params.research_view!=null?"rows":chart&&params.overview===true?"known_empires":method==="get_diplomatic_actions"&&Array.isArray(d.rows)?"rows":leader?(params.assignments?"assignment_options":"trait_options"):method==="get_government"&&params.authorities===true?"authority_options":
    method==="get_species"&&params.species_view!==undefined?"rows":
    method==="get_species"&&params.modification===true?(params.species_id==null?"species":"trait_catalog"):method==="get_government"&&params.civics===true?"civic_options":
    method==="get_fleets"&&(params.composition===true||params.retrofit_options===true||params.ship_ids!=null)?"rows":
    method==="get_species"&&params.rights===true?"rows":method==="get_military_ship_build_options"&&params.starbase_management===true?"rows":
    method==="get_fleets"&&params.role==="templates"?(params.template_id==null?"templates":"designs"):
    method==="get_government"&&params.archive==="vivarium"?"vivarium_critters":
    method==="get_government"&&params.archive===true?"exhibits":
    method==="get_government"&&params.discoveries!=null?"rows":method==="get_government"&&params.empire_choices!=null?"options":
    method==="get_government"&&params.edicts===true?"edicts":
     method==="get_government"&&params.relics===true?"held_relics":method==="get_diplomacy"&&(params.spy_networks===true||params.diplomatic_view!==undefined)?"rows":
     method==="get_diplomacy"&&params.first_contacts===true?"first_contacts":
    method==="get_planets"&&params.section==="terraforming"?"options":
    method==="get_situations"&&params.event_chains===true?"event_chains":
    method==="get_situations"&&params.astral_rifts===true?"astral_rifts":
    method==="get_situations"&&params.archaeological_sites===true?"archaeological_sites":
    method==="get_species"&&params.rights===true||method==="get_economy"&&(params.market===true||params.breakdown===true)||method==="get_planets"&&params.management===true||method==="get_diplomacy"&&params.resolutions===true?"rows":pages[method];
  const rows=d[field];
  if(!Array.isArray(rows)) return chart||sitePage||sparseBuild?invalid():reply;
  if(sitePage){
    const count=Number(d.construction_site_count);
    if(slotPage||sparseBuild||d.planet_id!==params.planet_id||offset!==(params.offset??0)||
       !Number.isSafeInteger(count)||count<0||count>0x100000||rows.length!==Math.min(Number(d.limit),Math.max(0,count-offset))||
       (offset+rows.length<count?next!==offset+rows.length:next!=null))return invalid();
    for(const [i,site] of rows.entries()){
      if(!record(site)||site.source_offset!==offset+i||site.planet_id!==d.planet_id||site.colony_id!==d.colony_id||
         !record(site.site_query)||site.site_query.planet_id!==site.planet_id||site.site_query.construction_type!==site.construction_type||
         site.site_query.site_page!==undefined||site.site_query.offset!==undefined||
         (site.construction_type==="building"?site.zone_id==null||site.zone_id!==site.site_query.zone_id:
          site.construction_type!=="district"||site.site_query.zone_id!==undefined))return invalid();
    }
  }
  if(sparseBuild){
    const count=Number(d.source_total_count),end=Number(d.source_end);
    if(slotPage||d.planet_id!==params.planet_id||offset!==(params.offset??0)||d.source_offset!==offset||
       !Number.isSafeInteger(count)||count<0||count>0x100000||!Number.isSafeInteger(end)||end<offset||
       end-offset>256||end>Math.max(offset,count)||d.source_scanned!==end-offset||(end<count?next!==end:next!=null))return invalid();
    let previous=offset-1;
    for(const row of rows){
      if(!record(row)||typeof row.source_offset!=="number"||!Number.isSafeInteger(row.source_offset)||
         row.source_offset<=previous||row.source_offset>=end)return invalid();
      previous=row.source_offset;
    }
  }
  if(chart){
    if(typeof d.window_id!=="string"||params.window_id!=null&&d.window_id!==params.window_id||
       d.offset!==(params.offset??0)||rows.some((r,i)=>!record(r)||r.source_offset!==offset+i)||
       next!=null&&next!==offset+rows.length)return invalid();
    for(const r of rows)if(record(r)&&record(r.next_lanes)){
      if(!progress(r.next_lanes.lane_offset,Number(r.lane_offset??0))||r.next_lanes.system_id!==r.system_id)return invalid();
      if(params.system_id!==undefined)r.next_lanes={...params,...r.next_lanes,window_id:d.window_id};
    }
  }
  // Management accepts exactly one outer selector. A planet is not a colony
  // reference. The native page resolves both after checking owner and scope.
  // Keep the caller's selector on every continuation, even for a ship colony.
  const management=method==="get_planets"&&params.management===true&&params.section!=="terraforming";
  const byPlanet=params.planet_id!=null;
  const target=byPlanet?{planet_id:params.planet_id}:{colony_id:params.colony_id};
  const colony=byPlanet?d.colony_id:params.colony_id;
  if(management&&(byPlanet===(params.colony_id!=null)||typeof colony!=="number"||
     !Number.isSafeInteger(colony)||colony<0||colony>=0xffffffff||
     byPlanet&&d.planet_id!==params.planet_id||d.colony_id!=null&&d.colony_id!==colony||
     d.section!=null&&params.section!=null&&d.section!==params.section||
     rows.some(r=>!record(r)||params.section!=="queue"&&r.colony_id!=null&&r.colony_id!==colony||
       r.owner_colony_id!=null&&r.owner_colony_id!==colony||
       r.planet_id!=null&&d.planet_id!=null&&r.planet_id!==d.planet_id)))return invalid();
  if(management&&d.limit!=null&&d.total_count!=null){
    const width=d.limit,total=d.total_count;
    const cap=params.section==="features"?8:params.section==="queue"?12:32;
    if(offset!==(params.offset??0)||typeof width!=="number"||!Number.isSafeInteger(width)||
       width<1||width>Math.min(cap,Number(params.limit??32))||typeof total!=="number"||
       !Number.isSafeInteger(total)||total<0||rows.length>Math.min(width,Math.max(0,total-offset))||
       (offset+width<total?next!==offset+width:next!=null))return invalid();
  }
  if(management&&params.section==="features"){
    if(params.deposit_id!=null&&(rows.length>1||next!=null))return invalid();
    let previous=offset-1;
    for(const row of rows){
      if(!record(row)||row.colony_id!==colony||row.deposit_id==null||
          params.deposit_id!=null&&row.deposit_id!==params.deposit_id)return invalid();
      if(params.deposit_id==null&&row.source_offset!=null){
        const index=row.source_offset;
        if(typeof index!=="number"||!Number.isSafeInteger(index)||index<=previous||
           index>=offset+Number(d.limit??8)||d.total_count!=null&&index>=Number(d.total_count))return invalid();
        previous=index;
      }
      if(row.next_modifier_offset==null)continue;
      if(!progress(row.next_modifier_offset,Number(params.modifier_offset??0))||
          Number(row.next_modifier_offset)>65536)return invalid();
      row.next_modifier_page={management:true,section:"features",...target,
        deposit_id:row.deposit_id,modifier_offset:row.next_modifier_offset};
    }
  }
  if(management&&params.section==="population"){
    if(params.pop_group_id!=null&&(rows.length>1||next!=null))return invalid();
    for(const row of rows){
      if(!record(row)||row.colony_id!==colony||row.pop_group_id==null)return invalid();
      if(params.pop_group_id==null)continue;
      const from=Number(params.assignment_offset??0);
      if(row.pop_group_id!==params.pop_group_id||row.assignment_scope!=="group_jobs"||
         row.assignment_offset!==from||!Array.isArray(row.assigned_jobs)||row.assigned_jobs.length>16)return invalid();
      const ids=new Set<number>();
      for(const [index,job] of row.assigned_jobs.entries()){
        if(!record(job)||job.assignment_index!==from+index||typeof job.job_id!=="number"||
           !Number.isSafeInteger(job.job_id)||job.job_id<0||job.job_id>=0xffffffff||ids.has(job.job_id)||
           typeof job.amount!=="number"||!Number.isSafeInteger(job.amount)||job.amount<0)return invalid();
        ids.add(job.job_id);
      }
      if(row.assignment_count==null){
        if(row.assignment_page_complete!==false||ids.size||row.next_assignment_offset!=null)return invalid();
        continue;
      }
      const count=Number(row.assignment_count),stop=from+ids.size;
      if(!Number.isSafeInteger(count)||count<0||count>16384||ids.size!==Math.min(16,Math.max(0,count-from))||
         (stop<count?row.next_assignment_offset!==stop:row.next_assignment_offset!=null))return invalid();
      if(stop<count)row.next_assignment_page={management:true,section:"population",...target,
        pop_group_id:row.pop_group_id,assignment_offset:stop};
    }
  }
  if(management&&params.section==="jobs"){
    if(params.job_id!=null&&(rows.length>1||next!=null))return invalid();
    const summary=d.workforce_summary;
    if(record(summary)&&summary.next_stratum_offset!=null){
      const from=Number(params.stratum_offset??0);
      if(params.job_id!=null||summary.stratum_offset!==from||!Array.isArray(summary.strata)||
         !progress(summary.next_stratum_offset,from)||summary.next_stratum_offset!==from+summary.strata.length||
         Number(summary.next_stratum_offset)>=Number(summary.strata_count)||Number(summary.strata_count)>16384)return invalid();
      summary.next_stratum_page={management:true,section:"jobs",...target,
        limit:1,stratum_offset:summary.next_stratum_offset};
    }
    for(const row of rows){
      if(!record(row)||row.colony_id!==colony||row.job_id==null||
        (params.job_id!=null&&row.job_id!==params.job_id))return invalid();
      const from=Number(params.assignment_offset??0);
      if(row.assignment_scope!=="job_group_cells"||row.assignment_offset!==from||!Array.isArray(row.assigned_groups))return invalid();
      if(row.assignment_count==null){
        if(row.assignment_page_complete!==false||row.assigned_groups.length||row.next_assignment_offset!=null)return invalid();
        continue;
      }
      const count=Number(row.assignment_count),stop=Math.min(from+16,count);
      if(!Number.isSafeInteger(count)||count<0||count>16384||
         !Number.isSafeInteger(row.assignment_unreadable)||Number(row.assignment_unreadable)<0||
         row.assigned_groups.length+Number(row.assignment_unreadable)!==Math.max(0,stop-from)||
         (stop<count?row.next_assignment_offset!==stop:row.next_assignment_offset!=null))return invalid();
      let last=from-1;
      for(const entry of row.assigned_groups){
        if(!record(entry)||typeof entry.assignment_index!=="number"||!Number.isSafeInteger(entry.assignment_index)||
           entry.assignment_index<=last||entry.assignment_index>=stop||typeof entry.pop_group_id!=="number"||
           !Number.isSafeInteger(entry.pop_group_id)||entry.pop_group_id<0||entry.pop_group_id>=0xffffffff||
           typeof entry.amount!=="number"||!Number.isSafeInteger(entry.amount)||entry.amount<0)return invalid();
        last=entry.assignment_index;
      }
      if(row.next_assignment_offset==null)continue;
      row.next_assignment_page={management:true,section:"jobs",...target,
        job_id:row.job_id,assignment_offset:row.next_assignment_offset,
        ...(params.workforce_limit_raw!=null?{workforce_limit_raw:params.workforce_limit_raw}:{}),
        ...(params.automated_workforce_limit_raw!=null?{automated_workforce_limit_raw:params.automated_workforce_limit_raw}:{})};
    }
  }
  if(method==="get_event_details"&&params.spy_operation_id!==undefined){
    if(d.kind!=="espionage"||d.network_id!==params.network_id||d.spy_operation_id!==params.spy_operation_id||
       d.event_instance_id!==params.event_instance_id||d.event_token!==undefined||
       rows.some(r=>!record(r)||!Number.isSafeInteger(r.option_index)||Number(r.option_index)<0||Number(r.option_index)>=64))
      return invalid();
  }
  if(method==="get_diplomacy"&&params.operation_options===true){
    if(params.spy_networks!==true||params.network_id==null||rows.length>8)return invalid();
    for(const row of rows){
      if(!record(row)||row.network_id!==params.network_id||typeof row.operation_key!=="string"||
         params.operation_key!=null&&row.operation_key!==params.operation_key||
         params.spy_target_id!=null&&row.spy_target_id!==params.spy_target_id)return invalid();
    }
  }
  if(method==="get_diplomacy"&&params.spy_networks===true&&params.network_id!=null&&params.operation_options!==true){
    // The stored asset, operation, assigned asset and event histories
    // advance independently. Never use a nested cursor as a network offset.
    const network={spy_networks:true,network_id:params.network_id};
    const advance=(row:Row,key:string,max:number,scope:Row)=>{
      const cursor=row["next_"+key+"_offset"];
      if(cursor==null)return true;
      if(!progress(cursor,Number(params[key+"_offset"]??0))||Number(cursor)>max)return false;
      row["next_"+key+"_page"]={...scope,[key+"_offset"]:cursor};
      return true;
    };
    if(rows.length>1||next!=null)return invalid();
    for(const row of rows){
      if(!record(row)||row.network_id!==params.network_id||
         !advance(row,"asset",65536,network)||!advance(row,"operation",65536,network))return invalid();
      if(Array.isArray(row.active_operations)&&params.spy_operation_id!=null){
        const operation={...network,spy_operation_id:params.spy_operation_id};
        if(row.active_operations.length>1)return invalid();
        for(const op of row.active_operations)if(!record(op)||op.spy_operation_id!==params.spy_operation_id||
          !advance(op,"operation_asset",65536,operation)||!advance(op,"operation_event",4096,operation))return invalid();
      }
    }
  }
  d.offset=offset;
  d.next_offset=next??null;
  // The host compressed even 2,489 bytes. Keep the actionable columns on a
  // normal menu page. Exact-key and detail requests retain the full quote.
  const menu=method==="get_planet_build_options" && !params.detail && !params.construction_key;
  if(menu&&!slotPage&&!sitePage&&!preserveDetail) {
    for(const row of rows) if(record(row)) {
      for(const k of ["internal_key","planet_id","district_key","zone_key","requirements","resource_cost"])
        if(k!=="planet_id" || row[k]===d.planet_id) delete row[k];
      for(const k of ["reason","unavailable_reason","estimated_days","localized_name"])
        if(row[k]===null) delete row[k];
    }
    d.compact=true;
    d.catalog_count_before_filters=d.unfiltered_entries;
  }
  const budget=menu?3900:READ_BUDGET-512;
  const attention=method==="get_status"&&params.attention===true;
  if(attention&&next!=null&&typeof d.window_id!=="string")return invalid();
  if(method==="get_economy"&&params.market===true){
    if(params.market_view==="history"){
      if(rows.some(r=>!record(r)||!Number.isSafeInteger(r.posting))||
         (d.next_before_posting!=null&&(!rows.length||rows[rows.length-1].posting!==d.next_before_posting)))return invalid();
      while(!preserveDetail&&rows.length>1&&size(reply)>budget){
        rows.pop();d.next_before_posting=rows[rows.length-1].posting;
      }
      d.returned_count=rows.length;d.has_more=d.next_before_posting!=null;
      d.next_page=d.has_more?{...params,before_posting:d.next_before_posting}:null;
      return reply;
    }
    const orders=Array.isArray(d.monthly_trades)?d.monthly_trades:[];
    // Quotes and monthly orders share offset, including a page where one
    // stream is already empty. Shorten both to exactly the same width.
    let width=Math.max(rows.length,orders.length);
    while(!preserveDetail&&width>1&&size(reply)>budget){
      --width;
      if(rows.length>width)rows.length=width;
      if(orders.length>width)orders.length=width;
      d.next_offset=offset+width;
    }
    d.returned_count=rows.length;d.returned_monthly_count=orders.length;
    d.has_more=d.next_offset!=null;
    d.next_page=d.has_more?{...params,offset:d.next_offset}:null;
    return reply;
  }
  const total=attention?(d.readback_complete===true?(params.attention_id?rows.length:d.observed_count):null):
    d.total_count??d.total??d.total_networks??d.count??legacy?.total_entries??null;
  const finish=()=>{
    d.returned_count=rows.length;
    if(params.diplomatic_view==="subjects"||params.diplomatic_view==="subject_agreements")d.row_count=rows.length;
    d.total_count=total;
    d.has_more=typeof d.next_offset==="number";
    d.next_page=d.has_more?{...params,...(attention||chart?{window_id:d.window_id}:{}),offset:d.next_offset}:null;
    if(legacy) {
      legacy.next_offset=d.next_offset;
      legacy.returned_count=rows.length;
      legacy.has_more=d.has_more;
    }
  };
  finish();
  if(typeof params.list_key==="string") {
    if(!rows.length && d.has_more && d.exact_filter) return reply;
    return detailPage(method,reply,params,rows);
  }
  if(preserveDetail)return reply;
  if(size(reply)<=budget) return reply;
  if(Array.isArray(d.terminal_orders) && d.terminal_orders.length) {
    d.terminal_orders=[]; d.terminal_history_omitted=true;
  }
  if(record(d.hostile_intel) && size(d.hostile_intel)>READ_BUDGET/3) {
    d.hostile_intel={omitted:true,reason:"response_budget"};
  }
   if((!leader&&Object.hasOwn(legacyField,method)||params.discoveries!=null||params.empire_choices!=null||params.diplomatic_view==="trade_deals"||method==="get_diplomatic_actions"||method==="get_diplomatic_offers") && rows.length>1 && size(reply)>budget &&
      (d.exact_filter || (d.next_offset??total)!==offset+rows.length)) {
    // Sparse native scans cannot resume at offset + returned_count. Direct
    // reads shrink before reaching here, batch readers can retry this page.
    return {...reply,status:"unavailable_action",data:{reason:"sparse_page_exceeds_budget",readback_complete:false,
      retry_page:{...params,offset,limit:Math.max(1,Math.floor(rows.length/2))}}};
  }
  while(rows.length>1 && size(reply)>budget) {
    const last=rows.pop();
    d.next_offset=method==="get_colonization_options"||sparseBuild?last.source_offset:offset+rows.length;
    if(sparseBuild){
      d.source_end=d.next_offset;
      d.source_scanned=Number(d.next_offset)-offset;
      d.diagnostics_scope="native_scan_before_response_trim";
    }
    if(!progress(d.next_offset,offset)) return invalid();
    if(method==="get_war_options" && Array.isArray(d.options)) {
      d.options=d.options.filter(x=>record(x) && Number(x.index)<Number(d.next_offset));
      d.available_count_on_page=(d.options as unknown[]).length;
      d.all_candidates_checked=false;
      if(!d.available_count_on_page) {d.currently_available=null;d.candidate_state="more_candidates";}
    }
    finish();
  }
  if(detailMethods.has(method) && size(reply)>READ_BUDGET-512 && rows.length===1 && record(rows[0])) {
    rows[0]=listSummary(rows[0]);
  }
  return reply;
}
// A wait token may acknowledge this exact page. Keep its events, predicates
// and continuation together, even when the page also contains an order or a
// large paired control directory. Never send a token for events we dropped.
function boundedWait(safe:Row,d:Row):Row {
  const {events,event_cursor,wake_reason,lifecycle_state,session_generation,resync_required,has_more_events,history_gap,
    next_wait,watch,confirmation_advanced,reason,resume_from,resume_pair,stop_requested,deadline,attention_links,
    level,history_gaps,observed_event_cursor,continue_from_cursor,confirmed_cursor,response_retry,
    build_id,mode,is_multiplayer,world_id,control_version,p0_resume_pair,unacknowledged_pair,
    requires_confirmation,since_revision}=d;
  // Keep explicit 0, false and null. A timed-out read does not imply that
  // the game was paused, and a shared clock can be unavailable.
  const clock=Object.fromEntries(["is_paused","game_speed","clock_scope","game_clock_available","game_clock_status",
    "game_clock_stalled","game_days_advanced","pause_source","pause_reason","at_war","read_status"]
    .filter(key=>Object.hasOwn(d,key)).map(key=>[key,d[key]]));
  const pair=record(d.p0)?d.p0:undefined;
  const p0=pair&&Object.fromEntries(["player_id","country_id","world_id","hold_operation_id","release_operation_id",
    "control_version","hold_confirmed","release_confirmed","connection_verified","world_verified","members_verified",
    "owner_verified","execution_fault","release_requested","stop_requested"]
    .filter(key=>Object.hasOwn(pair,key)).map(key=>[key,pair[key]]));
  const identity={status:safe.status,session_id:safe.session_id,player_id:safe.player_id,country_id:safe.country_id,
    revision:safe.revision,game_date:safe.game_date};
  const compact={...identity,data:{level,events,event_cursor,wake_reason,lifecycle_state,session_generation,
    next_wait,watch,confirmation_advanced,reason,resume_from,resume_pair,stop_requested,has_more_events,deadline,attention_links,
    continue_from_cursor,confirmed_cursor,resync_required:resync_required===true||!!d.resync,history_gap,history_gaps,
    observed_event_cursor,response_retry,build_id,mode,is_multiplayer,world_id,control_version,p0,p0_resume_pair,
    unacknowledged_pair,requires_confirmation,
    ...clock,since_revision,writes_allowed:false,response_incomplete:true,readback_required:true,
    allow_historical_replay:false}};
  if(size(compact)<=READ_BUDGET-64)return compact;
  if(attention_links){
    const page={...compact,data:{...compact.data,attention_links:undefined,attention_links_omitted:true}};
    if(size(page)<=READ_BUDGET-64)return page;
  }
  const retry={...identity,status:next_wait||watch?"resync_required":identity.status,data:{
    events:[],writes_allowed:false,resync_required:true,response_incomplete:true,wake_reason:"resync_required",
    allow_historical_replay:false,reason:"response_size_limit",
    hint:next_wait?"L0 本页未交付。先只读核对当前战局、待办与在途原单。":undefined}};
  const withClock={...retry,data:{...retry.data,...clock}};
  const withDeadline={...withClock,data:{...withClock.data,deadline}};
  if(size(withDeadline)<=READ_BUDGET-64)return withDeadline;
  return size(withClock)<=READ_BUDGET-64?withClock:retry;
}

export function bounded(value:Row):Row {
  const safe=cleanText(value) as Row;
  if(size(safe)<=READ_BUDGET-64) return safe;
  if(record(safe.data)&&Array.isArray(safe.data.mcp_tools)&&!record(safe.data.watch)&&!record(safe.data.next_wait)) {
    const {build_id,bridge_build_id,mcp_build_id,bridge_build_matches,experimental_eligibility,control_scope,mcp_tools,mcp_tool_count,tool_mode,compatibility_count,internal_method_count,mcp_server_version,mcp_milestone,bridge_milestone_matches,mp_supported,milestone,verification_status,runtime,runtime_lite,control_domains,military_commands,armies,ship_designer,pending_event_access}=safe.data;
    const catalog={...safe,data:{build_id,bridge_build_id,mcp_build_id,bridge_build_matches,experimental_eligibility,control_scope,mcp_tools,mcp_tool_count,tool_mode,compatibility_count,internal_method_count,mcp_server_version,mcp_milestone,bridge_milestone_matches,mp_supported,milestone,verification_status,runtime,runtime_lite,control_domains,military_commands,armies,ship_designer,pending_event_access,
      other_capabilities_omitted:true}};
    if(size(catalog)<=READ_BUDGET-64) return catalog;
  }
  const d=record(safe.data)?safe.data:{};
  const original=record(d.operation)?d.operation:Array.isArray(d.operations)&&d.operations.length===1&&record(d.operations[0])?d.operations[0]:undefined;
  // The per-method directory can dwarf a complete session or operation.
  // Prefer the complete live payload without that directory. In particular
  // never discard a delivered event page while retaining its next_wait token.
  if(record(d.p0)&&record(d.p0.actions)){
    const {actions,...control}=d.p0;
    const reduced={...safe,data:{...d,p0:{...control,actions_omitted:true},
      action_lookup:"get_control_state(inspect_method)"}};
    if(size(reduced)<=READ_BUDGET-64)return reduced;
  }
  if(record(d.watch)||(record(d.next_wait)&&Array.isArray(d.events)))
    return boundedWait(safe,d);
  if(original&&record(original.detail_receipt)){
    const exact={...safe,data:{operation_id:original.operation_id,operation_phase:original.operation_phase,
      operations:[original],operation_count:1,session_generation:d.session_generation,build_id:d.build_id,
      next_receipt:d.next_receipt,experiment:d.experiment,other_details_omitted:true}};
    const both={...exact,data:{...exact.data,operation:original}};
    if(size(both)<=READ_BUDGET-64)return both;
    if(size(exact)<=READ_BUDGET-64)return exact;
  }
  if(original&&(original.method==="order_survey"||original.method==="order_fleet_move")){
    const pick=(r:Row,names:string)=>Object.fromEntries(names.split(" ").filter(k=>Object.hasOwn(r,k)).map(k=>[k,r[k]]));
    const operation=pick(original,commandProof+" "+effectFields+" method operation_id operation_phase operation_confirmed status action source sequence country_id control_version execution_verified host_executed peer_executed submitted readback_confirmed native_confirmed append_queue replace_current preceding_order_ids native_order_ids confirmed_scan_order_id survey_orders survey_commits collect_data_orders unqueued_project_ids orders_present reason do_not_retry");
    Object.assign(operation,pick(original,"anomaly_orders anomaly_finishes unqueued_anomaly_planet_ids"));
    if(Array.isArray(original.collect_data_targets)){
      const names=["project_id","native_order_id","project_present","project_status_raw","native_order_present","native_order_active","native_effect_returned","debris_id"];
      Object.assign(operation,{collect_target_columns:names,collect_target_rows:original.collect_data_targets.map(r=>record(r)?names.map(k=>r[k]??null):null)});
    }
    const exact={...safe,data:{operation,operations:[operation],operation_count:1,operation_id:original.operation_id,
      operation_phase:original.operation_phase,session_generation:d.session_generation,build_id:d.build_id,
      experiment:d.experiment,other_details_omitted:true}};
    if(size(exact)<=READ_BUDGET-64)return exact;
  }
  if(original&&(original.method==="propose_diplomatic_action"||original.method==="respond_diplomatic_offer")){
    const keys=[...diplomaticProof,"method","operation_id","operation_phase","status","source","sequence","control_version",
      "execution_stage","execution_verified","readback_confirmed","completion_confirmed","completion_basis","submitted","do_not_retry",
      "reason","trade","agreement_terms","federation","effect_observed","native_accepted","response_confirmed"];
    const operation=Object.fromEntries(keys.filter(k=>Object.hasOwn(original,k)).map(k=>[k,original[k]]));
    const exact={...safe,data:{operation_id:original.operation_id,operation_phase:original.operation_phase,operation,
      operations:[operation],operation_count:1,session_generation:d.session_generation,build_id:d.build_id,
      next_receipt:d.next_receipt,experiment:d.experiment,other_details_omitted:true}};
    if(size(exact)<=READ_BUDGET-64)return exact;
  }
  // Keep the exact read-only page ahead of wide control diagnostics. It is
  // already bounded by the native ledger and must not be clipped per row.
  const army=record(d.operation)?d.operation:Array.isArray(d.operations)&&record(d.operations[0])?d.operations[0]:undefined;
  if(army&&record(army.army_receipt)){
    const {operation_id,operation_phase,army_receipt,army_count,embarked_count,unconfirmed_count,rejected_count,
      member_validation_complete,late_readback_eligible,observation_window_ended,army_receipt_offset,reason,
      action,fleet_id,planet_id,native_order_id,ground_outcome,ground_won,ground_combat_id,ground_combat_side,
      landed_count,ground_loss_count,attacking_count,defending_count,control_confirmed,landing_confirmed,manifest_resolved,
      execution_verified,completion_confirmed,readback_confirmed,submitted,do_not_retry,partial_execution}=army;
    const operation={operation_id,operation_phase,army_receipt,army_count,embarked_count,unconfirmed_count,rejected_count,
      member_validation_complete,late_readback_eligible,observation_window_ended,army_receipt_offset,reason,
      action,fleet_id,planet_id,native_order_id,ground_outcome,ground_won,ground_combat_id,ground_combat_side,
      landed_count,ground_loss_count,attacking_count,defending_count,control_confirmed,landing_confirmed,manifest_resolved,
      execution_verified,completion_confirmed,readback_confirmed,submitted,do_not_retry,partial_execution};
    const exact={...safe,data:{operation_id,operation_phase,operation,operations:[operation],operation_count:1,
      session_generation:d.session_generation,build_id:d.build_id,other_details_omitted:true}};
    if(size(exact)<=READ_BUDGET-64)return exact;
  }
  if(record(d.next_action)&&d.resume_tool&&d.experiment==="p0"){
    const {operation_id,build_id,country_id,experiment,world_id,stages,pending_stage,next_action,
      resume_tool,auto_continue,release,seal,release_error,hint,reason,tech_result,build_result,
      tech_verified,build_verified,tail_confirmed,quoted_colony,quote_cursor_saved}=d;
    const pending={...safe,data:{operation_id,build_id,country_id,experiment,world_id,stages,pending_stage,
      next_action,resume_tool,auto_continue,release,seal,release_error,hint,reason,tech_result,build_result,
      tech_verified,build_verified,tail_confirmed,quoted_colony,quote_cursor_saved,
      response_incomplete:true,readback_required:true,budget_reason:"response_size_limit",mp_supported:false}};
    if(size(pending)<=READ_BUDGET-64)return pending;
  }
  if((record(d.p0)||record(d.auto_pair))&&!(Array.isArray(d.events)&&d.events.length)){
    // Keep the live identity, operation and continuation under the response
    // ceiling even when adding more capability rows to the session.
    const {actions,strategy,...control}=record(d.p0)?d.p0:{};
    const {next_wait,auto_pair,pairing_check,p0_stop,p0_operation_ids,p0_resume_pair,paired_read,build_id,session_generation,mode,decision_input,
      is_multiplayer,mp_supported,goal_next,operation,operation_id,operation_phase,experiment,
       operation_count,more_operations,inspected_action,reason,hint,site_selection_next,site_selection_lookup,spy_selection_next,spy_selection_lookup}=d;
    const concise={...safe,data:{next_wait,auto_pair,pairing_check,p0_stop,p0_operation_ids,p0_resume_pair,paired_read,build_id,
      reconcile_ids:d.reconcile_ids,reconcile_before:d.reconcile_before,prior_pair_operation_ids:d.prior_pair_operation_ids,paired_experiment:d.paired_experiment,
      lifecycle_state:d.lifecycle_state,requires_confirmation:d.requires_confirmation,resync_required:d.resync_required,
      session_generation,mode,is_multiplayer,mp_supported,goal_next,decision_input,operation,operation_id,operation_phase,
       operation_count,more_operations,inspected_action,experiment,reason,hint,p0:control,site_selection_next,site_selection_lookup,spy_selection_next,spy_selection_lookup,
      writes_allowed:false,response_incomplete:true,readback_required:true,budget_reason:"response_size_limit"}};
    if(size(concise)<=READ_BUDGET-64)return concise;
  }
  if(Array.isArray(d.events))return boundedWait(safe,d);
  if(record(d.action_capabilities)) {
    const {mode,bound,action_capabilities,managed_actions,unsupported_actions,control_domains,session_generation,native_ai_suppressed,release_readback}=d;
    const state={...safe,data:{mode,bound,action_capabilities,managed_actions,unsupported_actions,control_domains,
      goal_next:d.goal_next,next_wait:d.next_wait,operation_id:d.operation_id,operation_phase:d.operation_phase,full_strategy:d.full_strategy,
      unresolved_count:d.unresolved_count,unresolved_operations:d.unresolved_operations,
      readback_confirmed:d.readback_confirmed,stop_checkpoint_error:d.stop_checkpoint_error,build_id:d.build_id,
      session_generation,native_ai_suppressed,release_readback,research_slots:d.research_slots,
      is_paused:d.is_paused,pause_source:d.pause_source,response_incomplete:true,readback_required:true}};
    if(size(state)<=READ_BUDGET-64) return state;
  }
  const keep=[...diplomaticProof,...commandProof.split(" "),...effectFields.split(" "),"preselection_scope","preselection_deferred","preselection_released","preselection_until_game_hour","deferred_ai_visits","native_deadline_game_hour","proposal_state","proposal_exact","proposal_actor_id","proposal_recipient_id","reply_source","war_start_day","settlement_attribution","recovery_required","recovery_action","original_fleet_id","original_ship_id","transport_order_id","remaining_effect","expected_version","observed_design_id","native_call_returned","base_design_id","recovered_from_unknown","last_replacement","remaining_effects","no_execution_confirmed","performance_diagnostics","performance_loaded","native_session_epoch","capture_status","qualification","inspected_action","common_hold","common_release_confirmed","implemented","experiment_eligible","production_supported","execution_stage","partial_execution","design_reconciliation","reconciliation_result","relation_field","effect_observed","cause_verified","proposal_accepted","response_confirmed","truce_before","truce_after","paired_read","experiment","writes_allowed","control_readback","is_multiplayer","world_verified","charge_matches_quote","quoted_amounts_match","unquoted_delta_raw","charge_window","selection_kind","refresh_event_token","assigned_ship_id","assigned_fleet_id","leader_identity","combat_target_fleet_ids","target_fleet_id","operation_id","operation_phase","operation_confirmed","operation_count","more_operations","war_end_confirmed","terms_confirmed","resync_required","resume_pair","resume_from","build_id","bridge_build_id","mcp_build_id","bridge_build_matches","experimental_eligibility","availability_state","engine_supported","control_supported","currently_available","empire_applicable","runtime_verified","design_ref_state","resolved_design_id","requested_design_id","automatic_rebind","country_id","session_generation","order_id","status","lifecycle_phase","reason","event_cursor",
    "release_readback","do_not_retry","deduplicated","native_confirmed","design_id","submitted","readback_confirmed",
    "research_slots","is_paused","pause_source","unresolved_count","unresolved_operations",...cancellationFields.split(" "),
     "next_wait","deadline","attention_links","goal_next","unacknowledged_pair","stop_requested","full_strategy","stop_checkpoint_error",
     ...siteEventFields,"site_selection_next","site_selection_lookup","spy_selection_next","spy_selection_lookup",
    "lease_until_game_hour","event_resolution_active","exclusive","event_instance_id","event_token","option_index","resolution_confirmed","army_id","fleet_id","ship_id","cost_complete","cost_incomplete_reasons","revision_mode","design_version","queue_item_id","build_token","delivery_confirmed","loss_confirmed"];
  const data=Object.fromEntries(keep.filter(k=>d[k]!==undefined && (k==="next_wait"||size(d[k])<1024)).map(k=>[k,d[k]]));
  if(record(d.operation)&&d.operation.method==="resolve_event"&&(d.operation.site_id!=null||d.operation.astral_rift_id!=null)){
    const op=d.operation;
    data.operation=Object.fromEntries([...siteEventFields,"method","operation_id","operation_phase","status","sequence","source",
      "execution_stage","execution_verified","readback_confirmed","control_version","reason","submitted","do_not_retry"]
      .filter(k=>Object.hasOwn(op,k)).map(k=>[k,op[k]]));
  }
  if(Array.isArray(d.operations))data.operations=d.operations.slice(0,8).filter(record).map(op=>
    ({...effectProof(op),...Object.fromEntries([...diplomaticProof,...commandProof.split(" "),...effectFields.split(" "),...cancellationFields.split(" "),"preselection_scope","preselection_deferred","preselection_released","preselection_until_game_hour","deferred_ai_visits","native_deadline_game_hour","proposal_state","proposal_exact","proposal_actor_id","proposal_recipient_id","reply_source","war_start_day","settlement_attribution","recovery_required","recovery_action","original_fleet_id","original_ship_id","transport_order_id","remaining_effect","expected_version","observed_design_id","native_call_returned","base_design_id","recovered_from_unknown","operation_id","operation_phase","method","status","operation_confirmed","do_not_retry","reason","reconciliation_result","partial_execution","execution_stage","charge_matches_quote","quoted_amounts_match","unquoted_delta_raw","charge_window","selection_kind","refresh_event_token","cost_complete","cost_incomplete_reasons","war_end_confirmed","terms_confirmed","proposal_accepted"].filter(k=>k in op).map(k=>[k,op[k]]))}));
  const limited={status:safe.status,session_id:safe.session_id,player_id:safe.player_id,country_id:safe.country_id,
    revision:safe.revision,game_date:safe.game_date,data:{...data,response_incomplete:true,
    budget_reason:"response_size_limit",hint:"Use a smaller read page or an exact ID. Never resubmit an order to fetch detail."}};
  return size(limited)<=READ_BUDGET-64 ? limited : {status:typeof safe.status==="string" && safe.status.length<128?safe.status:"outcome_unknown",
    data:{response_incomplete:true,do_not_retry:true,readback_required:true,budget_reason:"response_size_limit"}};
}

// The SP construction request and its original operation are two views of
// one asynchronous order. Never turn control release into a precondition.
function constructionReceipt(v:Row,d:Row):Row|undefined {
  if(resultScope(v)!=="singleplayer"||d.p0||d.release_readback||d.stop_requested)return;
  const rows=Array.isArray(d.operations)?d.operations.filter(record):[];
  if(rows.length>1&&!d.operation_id&&!record(d.operation)){
    const pending=rows.filter(op=>op.method==="queue_construction"&&op.operation_phase==="requested"&&
      op.submitted!==true&&op.submitted_date==null&&op.queue_item_id==null&&typeof op.operation_id==="string");
    if(pending.length)return {construction_hint:"本页仍有仅接单的建设。未提交即交还会撤销。等待游戏走时后按各自原号查回执，叫停仍立即交还。",
      pending_builds_in_page:pending.length,pending_build_ids:pending.slice(0,3).map(op=>op.operation_id),
      pending_build_ids_truncated:pending.length>3};
  }
  const direct=record(d.operation)?d.operation:rows.length===1?rows[0]:
    (d.operation_id?rows.find(op=>op.operation_id===d.operation_id):undefined)??d;
  if(!direct.operation_id||d.operation_id&&d.operation_id!==direct.operation_id)return;
  if(direct.method!=="queue_construction"&&!(direct===d&&typeof d.construction_type==="string"&&
      d.order_id!=null&&(d.planned_execution_track==="next_day"||v.status==="construction_pending")))return;
  const phase=direct.operation_phase??d.operation_phase;
  const status=direct.status??v.status;
  const item=direct.queue_item_id;
  const next=direct.earliest_execution_date;
  const report=(stage:string,hint:string):Row=>({construction_stage:stage,construction_hint:hint,
    operation_id:direct.operation_id,phase,earliest_execution_date:next,queue_item_id:item});
  const last=record(direct.last_readback)?direct.last_readback:undefined;
  if(direct.reason==="control_released_before_submission"||last?.reason==="control_released_before_submission")
    return report("cancelled_before_submission","交还时尚未提交，原单已撤销。不能据此报告入队、扣费或退款。");
  if(phase==="cancelled"||status==="cancelled"||direct.cancellation_confirmed===true)
    return report("cancelled","原单已撤销。按原号和撤单号分别核实入队记录与退款。");
  if(["failed","rejected","expired","interrupted"].includes(String(phase)))
    return report("stopped","本单未确认完工。按原号核对原因、队列和实扣，勿重复提交。");
  if(phase==="outcome_unknown"||status==="outcome_unknown")
    return report("unconfirmed","执行结果待核实。按原号只读查队列和目标实物，勿重复提交。");
  if(direct.completion_confirmed===true)
    return report("completed","原单已确认完工。当前建筑、区划或地块状态仍以本次行星读回为准。");
  if(typeof item==="number"&&item>=0&&item<0xffffffff&&
      (status==="queued"||phase==="queued"||phase==="accepted"||direct.last_event==="construction_queued"||
        direct.queue_item_confirmed===true||direct.queue_item_matched===true))
    return report("queued","已见原队列项。扣费查 charge_matches_quote，完工查 completion_confirmed，未确认时按原号续查。");
  if(phase==="submitted"||status==="submitted"||direct.submitted===true||direct.submitted_date!=null)
    return report("submitted","已提交，入队待核实。按原号续查队列项和扣费，勿重发。");
  if(phase==="requested"||["construction_pending","waiting_for_native_decision","claimed_by_track"].includes(String(status))){
    const when=typeof next==="string"?"最早执行日 "+next:"通常需跨游戏日";
    const paused=d.is_paused===true?"保持暂停，说明待走时。":"用 wait_for_update 等变化。";
    return report("pending_submission","仅接单，入队未确认。未提交即交还会撤销。"+when+"。"+paused+"按原号查回执，叫停仍立即交还。");
  }
  return report("unconfirmed","按原号核对队列项、实扣和完工证据，勿据受理状态重发。");
}

// The Desktop save-token plugin can present only the first ~260 characters
// of a long single-line result. Front-load current facts, never a proposed
// action or a fabricated success. The full payload remains authoritative.
export function frontMatter(v:Row):Row {
  if(!record(v.data))return v;
  const d=v.data;
  const state=record(d.control_readback)?d.control_readback:d;
  const strategy=record(state.full_strategy)?state.full_strategy:undefined;
  const p=record(d.p0)?d.p0:undefined;
  const stop=record(d.release_readback)?d.release_readback:undefined;
  const waitToken=record(d.next_wait)?d.next_wait.wait_token:undefined;
  const build=constructionReceipt(v,d);
  const paired=p&&d.paired_experiment===true&&p.role==="host";
  const summary:Row={...build,wait_token:waitToken,
    ...(paired?{p0_player_id:p.player_id,p0_country_id:p.country_id,hold_confirmed:p.hold_confirmed,
      connection_verified:p.connection_verified,release_confirmed:p.release_confirmed}:{}),
    player_id:v.player_id,session_id:v.session_id,country_id:v.country_id};
  // Keep a live decision visible even if the desktop elides a large queue
  // or a control page. Never infer idle slots from a historical operation.
  if(!stop&&!d.operation_id&&record(d.research_slots)&&!d.resync_required&&!d.history_gap){
    const idle=Object.entries(d.research_slots).filter(([,s])=>s==="idle").map(([area])=>area);
    if(idle.length)summary.idle_research=idle;
    if(v.game_date)summary.as_of=v.game_date;
    if(d.is_paused===true)summary.pause_source=d.pause_source??"unknown";
  }
  if(record(d.stop_requested))summary.stop_requested=true;
  const cancellation=d.cancel_operation_id?d:Array.isArray(d.operations)&&d.operations.length===1&&
    record(d.operations[0])&&d.operations[0].cancel_operation_id?d.operations[0]:undefined;
  if(cancellation){
    summary.cancellation_confirmed=cancellation.cancellation_confirmed;
    summary.refund_confirmed=cancellation.refund_confirmed??null;
    summary.refund_matches_reserved=cancellation.refund_matches_reserved??null;
    summary.refund_matches_debit=cancellation.refund_matches_debit??null;
    summary.operation_id=cancellation.operation_id;
    summary.cancel_operation_id=cancellation.cancel_operation_id;
  }
  if(record(d.next_wait)){
    summary.next_wait_ms=d.next_wait.timeout_ms;
    if(d.next_wait.until_game_date!==undefined)summary.until_game_date=d.next_wait.until_game_date;
  }
  else if(record(d.goal_next)&&d.goal_next.recommended_wait_ms)summary.next_wait_ms=d.goal_next.recommended_wait_ms;
  if(stop){
    summary.release_confirmed=stop.confirmed;
    if(Array.isArray(stop.unresolved_operations))summary.visible_unresolved=stop.unresolved_operations.length;
    if(stop.all_orders_visible!==undefined)summary.all_orders_visible=stop.all_orders_visible;
    if(stop.unresolved_count!==undefined)summary.unresolved_count=stop.unresolved_count;
  }
  if(strategy)summary.full_strategy_active=strategy.active;
  if(d.operation_id)summary.operation_id=d.operation_id;
  if(d.requires_confirmation===true)summary.requires_confirmation=true;
  if(d.operation_phase)summary.phase=d.operation_phase;
  if(strategy)summary.fault=strategy.fault;
  if(p)Object.assign(summary,{hold_confirmed:p.hold_confirmed,release_confirmed:p.release_confirmed,
    control_version:p.control_version,connection_verified:p.connection_verified});
  if(record(d.goal_next))summary.next_state=d.goal_next.state;
  if(d.pending_stage)Object.assign(summary,{pending_stage:d.pending_stage,resume_tool:d.resume_tool});
  if(d.reason)summary.reason=d.reason;
  if(d.l0_pair||d.unacknowledged_pair||d.resume_pair)
    summary.l0_pair=d.unacknowledged_pair??d.resume_pair??d.l0_pair;
  if(d.level==="L0")Object.assign(summary,{wake:d.wake_reason,resync_required:d.resync_required,
    has_more:d.has_more_events});
  if(record(d.deadline)){
    const deadline=d.deadline;
    Object.assign(summary,{deadline_met:deadline.met,deadline_cause:deadline.cause,
      deadline_until:deadline.until_game_date,deadline_observed:deadline.observed_game_date});
  }
  if(Array.isArray(d.operations)&&d.operations.length===1&&record(d.operations[0])&&
     (!d.operation_id||d.operation_id===d.operations[0].operation_id)){
    const op=d.operations[0];
    if(op.method==="set_research"&&record(op.last_readback)&&op.last_readback.cancellation_confirmed===true){
      const r=op.last_readback;
      Object.assign(summary,{operation_id:op.operation_id,old_saved_after_cancel_raw:r.old_saved_after_cancel_raw,
        points_preserved:r.points_preserved,selection_confirmed:r.selection_confirmed});
    }
    Object.assign(summary,{operation_id:op.operation_id,phase:op.operation_phase,
      confirmed:op.operation_confirmed,queue_item_id:op.queue_item_id,queue_item_confirmed:op.queue_item_confirmed,
      completion_confirmed:op.completion_confirmed,charge_confirmed:op.charge_confirmed,
      charge_matches_quote:op.charge_matches_quote,quoted_amounts_match:op.quoted_amounts_match,
      unquoted_delta_raw:op.unquoted_delta_raw});
  }
  if(record(d.areas)){
    const changes=Object.entries(d.areas).filter(([,a])=>record(a)&&record(a.last_replacement)&&a.last_replacement.cancellation_confirmed===true);
    if(changes.length===1){
      const [name,info]=changes[0];
      if(record(info)&&record(info.last_replacement)){
        const r=info.last_replacement;
        Object.assign(summary,{...(r.cancel_only===true?{cancellation_area:name}:{replacement_area:name}),old_saved_after_cancel_raw:r.old_saved_after_cancel_raw,
          points_preserved:r.points_preserved,selection_confirmed:r.selection_confirmed});
      }
    }
    for(const [area,info] of Object.entries(d.areas)){
      if(!record(info))continue;
      const c=record(info.current)?info.current:undefined;
      const replacement=record(info.last_replacement)?info.last_replacement:undefined;
      summary[area]={state:info.slot_state,auto_research_enabled:info.auto_research_enabled,current:c?.key??info.current_tech_key,progress_raw:c?.progress_raw,
        replacement:replacement?.state,eligible_in_page:Array.isArray(info.candidates)?
          info.candidates.filter(x=>record(x)&&x.replacement_eligible===true).length:undefined};
    }
  }
  if(Array.isArray(d.options)&&d.planet_id!=null){
    Object.assign(summary,{planet_id:d.planet_id,options_in_page:d.options.length,next_offset:d.next_offset,
      queue_status:d.queue_status,readback_complete:d.readback_complete});
  }
  if(Array.isArray(d.empires))
    Object.assign(summary,{in_page:d.empires.length,next_offset:d.next_offset,unique:d.unique,ai_candidate:d.ai_candidate});
  if(d.is_multiplayer!==undefined)summary.is_multiplayer=d.is_multiplayer;
  if(d.is_paused!==undefined)summary.is_paused=d.is_paused;
  if(!Object.values(summary).some(x=>x!==undefined))return v;
  const bytes=size(v);
  if(bytes<1700&&!build)return v;
  // DSH Desktop may preserve only the first 260 characters. Do not bury the
  // binding behind request metadata or substitute the session for the player.
  const extra=size(summary);
  if((extra>1024||bytes+extra+96>READ_BUDGET)&&build&&bytes+size(build)+96<=READ_BUDGET){
    const {summary:prior,...rest}=v;
    return {status:v.status,summary:build,...rest};
  }
  if(extra>1024||bytes+extra+96>READ_BUDGET)
    return waitToken?{status:v.status,summary:{wait_token:waitToken},...v}:
      {status:v.status,player_id:v.player_id,session_id:v.session_id,country_id:v.country_id,...v};
  // A second projection must not put an older report ahead of this sample.
  const {summary:previous,...payload}=v;
  return {status:v.status,summary,game_date:v.game_date,...payload};
}

// The mode is descriptive only. Never use this projection as authority or
// derive a paired confirmation from a successful single-player operation.
export function resultScope(value:Row):"singleplayer"|"multiplayer"|"unknown" {
  const data=record(value.data)?value.data:{};
  const player=typeof value.player_id==="string"?value.player_id:"";
  const sp=data.is_multiplayer===false||data.mode==="singleplayer"||player.startsWith("observer-");
  const mp=data.is_multiplayer===true||data.mode==="multiplayer"||player.startsWith("p0-")||player.startsWith("paired-read-");
  if(sp!==mp)return sp?"singleplayer":"multiplayer";
  if(!sp&&Array.isArray(value.results)&&value.results.length){
    const modes=new Set(value.results.map(r=>record(r)?resultScope(r):"unknown"));
    if(modes.size===1)return [...modes][0];
  }
  return "unknown";
}

// Opt-in, loss-aware projection. It never changes native filters or cursors
// and never discards a candidate from a page. Omit brief for full detail.
export function briefRead<T extends {status:string;data:Row}>(method:string,reply:T):T{
  const d=reply.data;
  if(method==="get_control_state"&&Array.isArray(d.operations)&&d.operations.some(op=>record(op)&&(record(op.army_receipt)||record(op.diplomatic_receipt)||record(op.detail_receipt)||op.detail_receipt_offset!==undefined||op.trade!=null||op.agreement_terms!=null||op.federation_vote===true||op.attackers!=null)))return reply;
  if(reply.status!=="ok"||d.resync_required||d.response_incomplete||d.is_multiplayer===true||
     d.p0||d.mode==="multiplayer"||d.experiment||d.requires_confirmation||d.history_gap)return reply;
  const pick=(r:Row,names:string)=>Object.fromEntries(names.split(" ").filter(k=>Object.hasOwn(r,k)).map(k=>[k,r[k]]));
  // A restored per-technology balance is distinct from the area's bank
  // and the new queue item. Retain the three observations under their
  // original keys even when the host shortens prior tool messages.
  const replacement=(r:Row)=>{
    if(r.cancellation_confirmed!==true||r.selection_confirmed!==true||r.points_readback_complete!==true||
       r.partial_execution||r.recovery_required||r.reason||r.do_not_retry)return r;
    const out=pick(r,"state event area from to game_date cancellation_confirmed selection_confirmed old_saved_after_cancel_raw stored_before_raw stored_after_cancel_raw stored_raw saved_before_raw other_areas_preserved points_preserved points_readback_complete");
    for(const k of ["points_at_request","points_before_cancel","points_after_selection"]){
      const amount=r[k];
      if(record(amount))out[k]=pick(amount,"progress_raw scale");
      else if(k in r)out[k]=amount;
    }
    return out;
  };
  const core=pick(d,"next_wait watch build_id session_generation event_cursor readback_complete is_paused pause_source research_slots offset next_offset has_more returned_count reason");
  const data:Row={...core,brief:true};
  if(method==="get_status"&&d.level==="L1"&&!d.l0_delivery&&d.delta!==true){
    Object.assign(data,pick(d,"level country_id country_type game_date game_speed game_clock_status idle_areas observed_event_cursor orders construction research economy situation_log military contacts diplomacy leaders expansion society population_raw empire_size_raw detail_queries"));
    if(record(d.control))data.control=pick(d.control,"mode full_strategy managed_actions native_ai_suppressed");
    data.full_detail="Omit brief for stats and the complete outliner.";
  }else if(method==="get_session"||method==="get_control_state"||method==="get_identity"){
    const state=record(d.control_readback)?d.control_readback:d;
    Object.assign(data,pick(d,"mode bound is_multiplayer mp_supported writes_allowed lifecycle_state game_clock_status is_human_controlled writer_resumed resume_pair unacknowledged_pair stop_requested operation_count more_operations empire_name display_name empire_type controller_type unresolved_count unresolved_operations inspected_action"));
    if(record(state.full_strategy))data.full_strategy=pick(state.full_strategy,"active country_id owner generation fault new_orders_allowed_by_strategy daily_passes_suppressed");
    if(record(d.goal_next))data.goal_next=pick(d.goal_next,"state recommended_wait_ms stop_tool stop_action read_tool read wait_tool wait wait_field receipt_tool receipt unresolved_count hint");
    if(Array.isArray(d.operations)){
      if(method==="get_session"&&d.operations.length>1){
        data.operation_count=d.operation_count??d.operations.length;
        data.operations_omitted=true;
        data.operation_hint="查原号用 control(state) 或 full 的 get_control_state。";
      }else data.operations=d.operations.map(op=>{
        if(!record(op))return op;
        const item=pick(op,"operation_id method status detail_receipt_offset original_evidence_retained operation_phase operation_confirmed selection_confirmed cancellation_confirmed readback_confirmed partial_execution charge_confirmed charge_matches_quote quoted_amounts_match unquoted_delta_raw stockpile_delta_raw charge_window charge_count charge_raw queue_item_id old_building_id new_building_id selection_kind refresh_event_token reason do_not_retry recovery_required recovery_action");
        Object.assign(item,pick(op,commandProof+" "+effectFields+" "+diplomaticProof.join(" ")),effectProof(op));
        if(Array.isArray(d.operations)&&d.operations.length===1&&Array.isArray(op.refit_groups))
          Object.assign(item,pick(op,"action target_design_id new_design_id refit_groups equivalent_rebind_hull_ids"));
        if(op.action==="reform_government_civics"&&d.operations instanceof Array&&d.operations.length===1)
          Object.assign(item,pick(op,"authority_key authority_before authority_requested authority_after authority_change_requested reform_cooldown reform_cost_unity_raw add_civics remove_civics civic_keys_before civic_keys_after"));
        // Another ship may complete a survey before the assigned ship arrives.
        if(op.method==="order_survey"||op.completion_basis==="country_system_surveyed")
          Object.assign(item,pick(op,"completion_basis ship_contribution_confirmed ship_seen_at_target confirmed_scan_order_id surveyed_planets total_planets"));
        if(op.method==="order_survey"&&d.operations instanceof Array&&d.operations.length===1)
          Object.assign(item,pick(op,"survey_orders survey_commits surveyed_holders total_holders native_order_ids collect_data_orders unqueued_project_ids anomaly_orders anomaly_finishes unqueued_anomaly_planet_ids"));
        if(op.method==="order_military_action"&&(op.action==="repair"||op.action==="return_to_base"))
          Object.assign(item,pick(op,"action fleet_id order_acceptance_confirmed native_order_present native_order_active"));
        if(op.method==="order_military_action"&&(op.action==="reinforce"||op.action==="template_remove_one"))
          Object.assign(item,pick(op,cancellationFields+" action execution_verified template_id fleet_id detail_receipt_offset"));
        if(op.method==="order_military_action"&&Array.isArray(d.operations)&&d.operations.length===1){
          if(op.action==="reinforce")Object.assign(item,pick(op,
            "template_overwrites template_first_native_joins template_first_observed_writes template_first_design_assignments equivalent_rebind_hull_ids rebound_hulls rebound_hull_columns "+
            "template_recovery_candidates template_cancellations queue_cancellations cancelled_queue_items"));
          if(op.action==="template_remove_one")Object.assign(item,pick(op,
            "template_cancelled_orders reserved_resources_raw refund_raw refund_matches_reserved refund_confirmed"));
        }
        if(op.action==="merge"||op.action==="split_ship"||op.action==="split_template")
          Object.assign(item,pick(op,"original_ship_count verified_ship_count original_ships_at_primary original_ships_unlocated result_ship_count additional_ship_count result_fleet_ids"));
        if(op.action==="reinforce"){
          Object.assign(item,pick(op,"factory_ship_ids factory_ship_ids_truncated currently_verified_ship_count fleet_id template_id charge_matches_queue_records reinforcement_item_count queued_reinforcements_remaining reinforcement_deliveries_witnessed reinforcement_factory_delivery_confirmed reinforcements_joined reinforcements_ever_joined reinforcement_common_fleet_id reinforcement_common_original_hulls reinforcement_original_hull_count reinforcements_with_original_hulls reinforcements_in_other_fleets reinforcement_target_state reinforcement_unwitnessed_retired_items completion_confirmed completion_basis delivery_samples_truncated delivery_preview delivery_preview_truncated"));
          if(!item.delivery_preview&&Array.isArray(op.reinforcement_deliveries)){
            item.delivery_preview=op.reinforcement_deliveries.slice(0,6).filter(record).map((r:Row)=>
              pick(r,"queue_item_id ship_id current_fleet_id current_fleet_original_hull_count factory_delivery_confirmed ever_verified_at_target current_membership_verified currently_at_original_fleet still_queued queue_retired_without_factory_receipt"));
            item.delivery_preview_truncated=op.delivery_samples_truncated===true||op.reinforcement_deliveries.length>6;
          }
        }
        if(op.method==="order_colonization")
          Object.assign(item,pick(op,"original_fleet_id original_ship_id"));
        if(op.native_order_id!==undefined||op.design_id!==undefined||op.base_design_id!==undefined||
           op.method==="order_build_special_expansion"||op.method==="order_military_action")
          Object.assign(item,pick(op,effectFields+" action design_id order_id queue_id "+cancellationFields));
        if(op.method==="set_research"){
          Object.assign(item,pick(op,"area tech_key expected_current_tech_key action cancel_only cancellation_confirmed replace_current points_preserved other_areas_preserved final_slot_state"));
          if(record(op.last_readback))item.last_readback=replacement(op.last_readback);
        }
        if(op.method==="queue_construction")
          Object.assign(item,pick(op,"planet_id colony_id order_id construction_key construction_type zone_id queue_id cost_raw requested_cost_raw completion_confirmed accepted_date earliest_execution_date planned_execution_track execution_track submitted submitted_date queue_item_confirmed queue_item_matched queue_item_observed last_event progress_date last_progress_raw progress_needed_raw building_id built_count_before built_count_after buildings_in_zone_before buildings_in_zone_after"));
        if(op.cancel_operation_id!==undefined||op.action==="cancel_queue"||op.method==="queue_construction"&&op.operation_phase==="cancelled")
          Object.assign(item,pick(op,cancellationFields+" action execution_verified"));
        if(op.proposal_id!==undefined||op.response_submitted!==undefined||op.proposal_state!==undefined)
          Object.assign(item,pick(op,"proposal_id proposal_state proposal_exact proposal_accepted response_submitted response_confirmed effect_observed cause_verified war_end_confirmed terms_confirmed observed_terms settlement_attribution settlement_time_source end_day attackers_surrendered defenders_surrendered"));
        return item;
      });
    }
    if(record(d.civilization_fingerprint))data.civilization_fingerprint=pick(d.civilization_fingerprint,"bound empire_name country_id");
  }else if((method==="get_research"||method==="get_research_control_state")&&record(d.areas)){
    const areas:Row={};
    for(const [name,info] of Object.entries(d.areas)){
      if(!record(info))return reply;
      const item=pick(info,"current_tech_key pending_tech_key control_mode slot_state auto_research_enabled action_state queued_items stored_raw point_scale last_error last_replacement candidate_readback_complete cancellation cancellation_pending");
      if(record(info.last_replacement))item.last_replacement=replacement(info.last_replacement);
      if("current" in info)item.current=record(info.current)?pick(info.current,"key progress_raw stored_raw queued_raw saved_raw slot special_project completed_level effective_cost_raw remaining_raw"):info.current;
      if(Array.isArray(info.candidates))item.candidates=info.candidates.map(c=>record(c)?
        pick(c,"key display_name availability replacement_eligible replacement_preflight_eligible effective_cost completed_level saved_raw remaining_raw"):c);
      areas[name]=item;
    }
    data.areas=areas;
  }else if(method==="get_colonies"&&Array.isArray(d.colonies)){
    Object.assign(data,pick(d,"colonies_readable total_count target_diagnostics next_page country_id game_date game_hours"));
    data.colonies=d.colonies.map(c=>record(c)?pick(c,"planet_id colony_id carrier_type carrier_id ship_id name display_name planet_class system_id size governor_id construction_queue_id sector_id population designation_key ascension_tier colony_date free_housing free_amenities stability crime unemployed last_month_net_change demographics_page species_population_complete"):c);
  }else if(method==="get_construction_control_state"&&Array.isArray(d.planets)){
    Object.assign(data,pick(d,"mode colonies_readable decision_cycles supported_types"));
    const fields="order_id operation_id status construction_type construction_key zone_id old_building_id building_id new_building_id queue_item_id queue_item_matched charge_matches_quote quoted_amounts_match unquoted_delta_raw stockpile_delta_raw charge_window cost_raw reason deposit_id blocker_cleared progress_date last_progress_raw progress_needed_raw "+cancellationFields;
    const lists=["pending","active_orders","unconfirmed_orders","terminal_orders"];
    const involved=d.planets.filter(p=>record(p)&&(p.owned===false||p.resolution_reason||
      lists.some(k=>Array.isArray(p[k])&&p[k].length)));
    data.idle_planets_omitted=d.planets.length-involved.length;
    data.planets=involved.map(p=>{
      const result=pick(p,"planet_id colony_id carrier_id ship_id owned resolution_reason mode");
      for(const k of lists)if(Array.isArray(p[k])&&p[k].length)
        result[k]=p[k].map((o:unknown)=>record(o)?pick(o,fields):o);
      return result;
    });
  }else if(method==="get_planet_build_options"&&Array.isArray(d.options)){
    if(d.slot_page===true&&Array.isArray(d.zone_slots))data.zone_slots=d.zone_slots;
    if(d.site_page===true&&Array.isArray(d.construction_sites))data.construction_sites=d.construction_sites;
    Object.assign(data,pick(d,"site_page requires_site_filter construction_site_count source_combination_count sparse_page source_offset source_end source_total_count source_scanned source_scan_limit validation_call_limit validation_call_upper_bound diagnostics_scope"));
    Object.assign(data,pick(d,"slot_page catalog_hint requires_slot_filter source_removable source_reason previous_district_key planet_id colony_id queue_id queue_status free_jobs queue_filter_complete queue_page queue_next_page queue_length queue_preview_complete zone_slots_next_page zone_slot_count catalog_scope readback_complete"));
    data.options=d.options.map(c=>record(c)?
      pick(c,"source_offset construction_key construction_type district_id zone_slot_id zone_id building_id matching_building_ids display_name can_build availability cost_complete cost_raw effective_cost queued reason deposit_id native_valid arguments"):c);
  }else return reply;
  return {...reply,data};
}
