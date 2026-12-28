#pragma once
#include "core/additional_actions.hpp"
#include "core/army_receipts.hpp"
#include "core/choice_receipt.hpp"
#include "core/joint_declaration.hpp"
#include "domains/diplomatic_limits.hpp"
#include "core/operation_pages.hpp"
#include "domains/fleet_merge.hpp"
#include "domains/move_point.hpp"
#include <algorithm>
#include <charconv>
#include <cstddef>
#include <nlohmann/json.hpp>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace ai_player::m56 {
using J=nlohmann::json;
inline constexpr char Build[]="M5.6-p0-20261228.1";
// Both queue and ship references must describe a set. Equal vector sizes
// cannot establish delivery when several rows name the very same hull.
inline bool reinforcementRefs(const J& refs){
    if(!refs.is_array()||refs.size()>128)return false;
    std::set<std::uint32_t> seen;
    for(const auto& id:refs)
        if(!id.is_number_integer()||id<0||id>=UINT32_MAX||!seen.insert(id.get<std::uint32_t>()).second)return false;
    return true;
}
inline bool token(const J& id) {
    if (!id.is_string()) return false;
    const auto& s=id.get_ref<const std::string&>();
    return !s.empty() && s.size()<=96 && s.find_first_not_of(
        "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ_.:-")==std::string::npos;
}
inline bool yes(const J& d,const char* key) {return d.contains(key) && d.at(key)==true;}
inline J fields(const J& from) {
    J data=J::object();
    // finish() projects both the request and the result. Store these flags
    // only from a verified transition, including an explicit false value.
    if(yes(from,"readback_confirmed")&&yes(from,"completion_confirmed")&&from.contains("completion_scope")){
        const auto& scope=from.at("completion_scope");
        if(scope.is_string()&&additional::Has(scope.get_ref<const std::string&>())&&scope==from.value("action","")){
            // Preserve the verified identity of a newly created object, and distinguish
            // a confirmed queue change from the subsequent gameplay outcome.
            if(scope=="set_fleet_automation")
                for(auto key:{"automation_keys","previous_automation_keys"})
                    if(from.contains(key)&&from.at(key).is_array())data[key]=from.at(key);
            for(auto key:{
                "activated","exhibit_state","stored_count","displayed_count","automation_group","defaults_cleared","created_template_id","template_overwritten","template_removed","desired_count","previous_queued_count",
                "payment_recheck_required","previous_design_id","installed_design_id","previous_target_design_id","pending_upgrade_design_id",
                "previous_fleet_id","previous_enabled","native_research_queued","research_queue_removed","sale_proceeds_confirmed",
                "effective_target_id","native_order_id","queue_confirmed","mission_completion_confirmed","previous_mission_key",
                "starbase_removed","fleet_removed","fleet_retired","previous_level","current_level",
                "downgraded","previous_stance","previous_cloaked","is_cloaked","cloaking_cooldown",
                "native_execute_returned","start_date_hours","construction_started","module_active","scripted_followups_confirmed",
                "last_activation_hours","same_action_still_available","witness","refund_matches_quote","election_active","support_count",
                "previous_support_count","previous_capital_colony_id","system_in_sector","fleet_id","target_fleet_id",
                "ship_id","army_id","faction_id","position_id","colony_id",
                "system_id","planet_id","sector_id","leader_id","starbase_id","astral_rift_id","storm_id","snare_design_id",
                "megastructure_id","bypass_id","waystation_network_id","ideology_id","relation_id",
                "calling_key","next_calling_key","completion_id","completion_key_id","pending_completions","previous_pending_completions","calling_rejected","completion_acknowledged",
                "active_accord","project_id","first_contact_id","site_id","exhibit_id",
                "vivarium_critter_id","previous_vivarium_count","vivarium_count","critter_removed","cull_reward_confirmed",
                "template_id","target_design_id","enabled","stance","queue_mode",
                "name","mission_key","heir","male","female","bombardment_stance","previous_bombardment_stance","planet_killer_weapon",
                "slot_index","position_key","designation_key","module_key","overclock_key",
                "ship_category_key","action_key","project_key"})
                if(from.contains(key)&&from.at(key).is_primitive())data[key]=from.at(key);
        }else if(scope=="system_restriction"){
            for(auto key:{"restricted","previous_restricted","other_restrictions_preserved"})
                if(from.contains(key)&&from.at(key).is_boolean())data[key]=from.at(key);
        }else if(scope=="auto_research"&&from.contains("previous_enabled")&&from.at("previous_enabled").is_boolean())
            data["previous_enabled"]=from.at("previous_enabled");
    }
    for(const char* k:{"home_starbase_id","previous_home_starbase_id","home_station_ship_id","manual_template_before",
         "manual_template_if_applied","manual_template","manual_template_unchanged","template_quantities_unchanged",
         "desired_ship_count","paid_queue_count","same_frame_readback",
         "template_id","target_design_id","source_desired","template_retrofit_confirmed",
         "all_source_stages","template_capacity_preserved","paid_payloads_preserved","paid_targets_updated",
         "ship_targets_updated","source_ships_unchanged","installed_design_ids_changed","separate_upgrade_order"})
        if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    if(yes(from,"template_retrofit_confirmed")&&from.contains("retrofit")&&from.at("retrofit").is_object())
        data["retrofit"]=from.at("retrofit");
    if(from.contains("refit_groups")&&from.at("refit_groups").is_array()&&from.at("refit_groups").size()<=16)
        data["refit_groups"]=from.at("refit_groups");
    for(auto key:{"refit_group_count","refit_groups_truncated","pending_physical_refit_count",
                  "pending_targets_cleared","equivalent_pending_targets_retained"})
        if(from.contains(key)&&from.at(key).is_primitive())data[key]=from.at(key);
    for(const char* k:{"resolution_id","resolution_key","resolution_outcome","vote","previous_vote",
         "other_ballots_preserved","vote_recorded","subject_count","linked_subject_count","linked_subject_votes_confirmed",
         "subject_rights_verified","subject_votes_excluded","proposal_registered","proposal_withdrawn",
         "emergency_session_started","veto_confirmed","freeze_date_hours_raw","session_ended","is_member","was_member",
         "galactic_focus_confirmed","pass_date_hours_raw","called_in_count","resolution_favors_used","remaining_favor_capacity","favors_applied"})
        if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    if(from.contains("result_query")&&from.at("result_query").is_object()&&from.at("result_query").value("method","")=="get_diplomacy")
        data["result_query"]=from.at("result_query");
    if(from.contains("favors")&&from.at("favors").is_array()&&from.at("favors").size()<=128)
        data["favors"]=from.at("favors");
    if(yes(from,"reset_confirmed")&&from.contains("changed_species_ids")&&from.at("changed_species_ids").is_array()){
        const auto& changed=from.at("changed_species_ids");
        auto& ids=data["changed_species_ids"]=J::array();
        for(const auto& id:changed){if(ids.size()>=64)break;ids.push_back(id);}
        data["changed_species_ids_truncated"]=changed.size()>ids.size()||yes(from,"changed_species_ids_truncated")||
            from.value("changed_count",0u)>ids.size();
    }
    if(from.contains("colony_id")&&from.contains("action")){
        for(auto k:{"colony_id","carrier_id","carrier_type","job_id","job_key","workforce_limit_raw","previous_workforce_limit_raw",
                    "automated_workforce_limit_raw","previous_automated_workforce_limit_raw","limit_kind","favorite","favorite_before",
                    "previous_favorite_key","confirmed_scope","workforce_reallocation_verified","district_id","district_key","previous_level",
                    "level","zone_id","building_id","building_key","building_index","building_enabled","enabled_before",
                    "result_building_id","result_building_key","other_zone_buildings_preserved","designation_key","previous_designation_key",
                    "automatic","previous_automatic","previous_ascension_tier","ascension_tier","pop_group_id","target_pop_group_id",
                    "target_colony_id","moved","source_size","source_size_before","target_size","target_size_before","category_key"})
            if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    }
    if(yes(from,"readback_confirmed")&&(from.value("action","")=="create_species_template"||
       from.value("action","")=="modify_species_template"))
        for(auto key:{"name","plural","adjective"})if(from.contains(key)&&from.at(key).is_string())data[key]=from.at(key);
    for(auto k:{"default_species_confirmed","base_species_id","default_species_id","previous_default_species_id","all_species","matched_count","changed_count","default_rights","reset_confirmed","right_group","right_key","current_key","previous_key","change_unlocked_hours","can_change_now"})
        if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    if(from.contains("right_group")||yes(from,"reset_confirmed"))for(auto k:{"changes","previous_rights","current_rights"})
        if(from.contains(k)&&from.at(k).is_structured()&&from.at(k).size()<=64)data[k]=from.at(k);
    for(auto k:{"policy_change_confirmed","group_key","option_key","previous_option_key","tradition_key","adoption_confirmed",
                "owned","tree_key","tree_newly_adopted","tree_finished_now","additional_finisher_key",
                "edict_key","active_before","active","charge_matches_quote","design_removed_from_empire","retained_native_reference","source_version","source_version_scope"})
        if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    if(yes(from,"policy_change_confirmed")||yes(from,"adoption_confirmed")){
        for(auto k:{"before","after"}){
            const auto state=from.find(k);
            if(state==from.end()||!state->is_object())continue;
            for(auto name:{"ascension_slots","tree_progress","changed_hours"})
                if(state->contains(name)&&state->at(name).size()<=64)
                    data[std::string(name)+"_"+k]=state->at(name);
        }
    }
    for(auto k:{"ascension_slots_before","ascension_slots_after","tree_progress_before","tree_progress_after",
                "changed_hours_before","changed_hours_after"})
        if(from.contains(k)&&from.at(k).size()<=64)data[k]=from.at(k);
    for(auto k:{"full_queue_transition_verified","cancellation_scope","original_queue_sequence","queue_delivery_conflict",
                "original_queue_source","cancelled_queue_count","remaining_queue_count","queued_effect_verified",
                "reinforcement_cancellation","reinforcement_template_id","reinforcement_fleet_id","paid_design_id","paid_stage_index",
                "reinforcement_link_confirmed","reinforcement_link_conflicts",
                "work_done_raw","work_required_raw","queued","entity_delta_observed","item_present",
                "terraforming_state","original_planet_class","remaining_work_raw","time_basis","progress_percent",
                "cancel_source","cancel_sequence"})
        if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    for(auto k:{"trade_id","resource_key","currency_key","trade_side","multiplier","price","amount","amount_raw",
                "total","total_raw","unit_price","quoted_unit_price","credit_received","exchange_confirmed","debit_confirmed",
                "credit_rounded_to_zero","quoted_total_raw","quoted_amount_raw","credit_key","credit_rounding_loss_raw",
                "monthly_settlement_verified","other_monthly_trades_preserved","before_fee_raw","fee_raw"})
        if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    if(from.contains("trade_id"))for(auto k:{"before","after"})
        if(from.contains(k)&&(from.at(k).is_null()||from.at(k).is_object()&&from.at(k).size()<=8))data[k]=from.at(k);
    for(auto k:{"battle_contact","battle_result"})
        if(from.contains(k)&&from.at(k).is_object()&&from.at(k).size()<=16)data[k]=from.at(k);
    for(auto k:{"federation_id","federation_vote","war_invitation","actor_id","voter_id","recipient_id","law_key","recorded_vote",
                "vote_recorded","latest_member_vote","federation_change_confirmed","federation_change_source",
                "recipient_proposal_id","recipient_timeout_hours_raw","federation_type","federation_effect_source",
                "type_change_confirmed","federation_tally_source","federation_vote_state","proposal_date_hours_raw","timeout_hours_raw",
                "vote_observation_source","law_effect_source","law_change_confirmed","effect_source","action_key",
                "overlord_country_id","subject_country_id","subject_integration_active","subject_integration_completed","subject_release_confirmed",
        "integration_started","subject_integration_state","subject_integration_started_hours_raw","subject_integration_finished_hours_raw",
        "subject_integration_completion_source",
                "pre_ftl_actor_id","pre_ftl_country_id","pre_ftl_effect","pre_ftl_active_before","pre_ftl_active","pre_ftl_transition_confirmed","effect_actor_id","effect_recipient_id","sow_peace_effect_confirmed","stacks","sow_peace_hours_raw","opinion_modifier_key","opinion_modifier_before_raw","opinion_modifier_after_raw","insult_confirmed","insult_hours_raw","previous_insult_hours_raw","ideology_invitation_confirmed","ideology_invitation_notification_id","ideology_invitation_hours_raw","final_ideology_change_confirmed",
                "favors","favors_debit_confirmed","favors_before","favors_after","favors_effect_source",
                "secret_fealty_active","pledging_country_id","beneficiary_country_id",
                "request_followup_state","followup_actor_id","followup_recipient_id","followup_proposal_id","followup_action_key","followup_timeout_hours_raw",
                "federation_operation","imperial_membership_confirmed","community_member_country_id","galactic_emperor_id",
                "trade_vote_proposal_id","trade_vote_side","trade_vote_state","trade_vote_federation_id",
                "trade_vote_actor_id","trade_vote_recipient_id","trade_vote_action_key","trade_vote_date_hours_raw",
                "trade_vote_timeout_hours_raw","trade_settlement_confirmed",
                "deal_cancelled","imperial_council_change_confirmed","imperial_council_member","permanent_council_member",
                "source_federation_id","effect_confirmed","trade_settlement_callback","trade_deal_registered","deal_id","trade_effect_source","trade_perspective",
                "trade_has_immediate_terms","trade_has_active_terms","trade_active_terms_verified","trade_registry_required",
                "trade_transfers_verified","agreement_id","source_agreement_id","active_agreement_id","agreement_effect_observed",
                "native_command_returned","usage_change_observed","unlocked","used","cooldown_until_hours_raw","previous_charges","remaining_charges",
                "last_delve_hours","previous_delve_hours","installed_tenet_id","active_count","reroll_count","previously_active",
                "chain_key","event_chain_id","selected","previous_pinned","previous_tracked","pinned","tracked",
                "situation_id","situation_key","approach_key","previous_approach_key","approach_change_confirmed","stage_before","stage_after",
                "ideology_id","tenet_key","tenet_slot","tenet_index","initial_draw","previous_location_type","previous_location_id","previous_fleet_id","replace_leader_id","assignment_cooldown",
                "removed","transfer_confirmed","replacement_confirmed","task","task_changed","previous_task","patron_relation_id","network_id","assignment_type","recalled","assignment_confirmed",
                "dismissed","trait_key","trait_added","autopick","autopick_before","autopick_leader_traits",
                "spy_operation_id","spy_target_id","operation_key","auto_accept","auto_accept_before","operation_created",
                "operation_cancelled","operation_state","espionage_outcome_confirmed","assigned_assets_confirmed","assets_returned","returned_asset_count",
                "process_started","process_kind","final_ideology_change_confirmed",
                "proxy_attacker_count","proxy_war_confirmed","proxy_war_effect_source","completion_scope","individual_war_outcomes_confirmed",
                "agreement_effect_source","defender_war_goal_set","war_start_hours_raw","war_goal","casus_belli","start_day",
                "war_started","invitation_reason","attacker_country_id",
                "invitation_ballot_id","invitation_state","invitation_dispatch_confirmed","invitation_source",
                "invitation_vote_state","invitation_start_hours_raw","invitation_deadline_hours_raw","all_invited_joined",
                "confirmed_count","all_members_eligible",
                "native_accepted","arrival_observed"})
        if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    if(from.contains("asset_ids")&&from.at("asset_ids").is_array()&&from.at("asset_ids").size()<=256)
        data["asset_ids"]=from.at("asset_ids");
    if(from.contains("offered_tenets")&&from.at("offered_tenets").is_array()&&from.at("offered_tenets").size()<=256)
        data["offered_tenets"]=from.at("offered_tenets");
    if(from.contains("member_country_ids")&&from.at("member_country_ids").is_array()&&
       from.at("member_country_ids").size()==2)data["member_country_ids"]=from.at("member_country_ids");
    for(auto k:{"trade","agreement_terms","attacker_war_goal","federation"})
        if(from.contains(k)&&from.at(k).is_object()&&from.at(k).dump().size()<=diplomatic_terms::MaxWireBytes)data[k]=from.at(k);
    for(auto k:{"fleet_ids","fleet_results","attackers"})
        if(from.contains(k)&&from.at(k).is_array()&&from.at(k).size()<=32)data[k]=from.at(k);
    for(auto k:{"survey_orders","survey_commits","invited_attacker_ids","joined_invited_ids","invited_not_observed_ids",
                "invitation_supported_ids","invitation_rejected_ids","invitation_pending_ids",
                "invitation_expired_ids","invitation_unanswered_ids"})
        if(from.contains(k)&&from.at(k).is_array()&&from.at(k).size()<=100)data[k]=from.at(k);
    for(auto k:{"type","toward_system_id","builder_ship_id","owned_entity_id","entity_kind","native_finish_step",
                "dual_construction_queue","construction_stopped","zero_cost_confirmed","builder_fleet_id","station_class",
                "builder_observer_bound","primary_star_id",
                "station_requote_observed","station_release_matches_reservation","station_activation_count",
                "first_station_payment_step",
                "native_order_removed","order_completion_confirmed","no_credit_confirmed",
                "dual_move_queue","move_observer_bound","arrival_confirmed","move_finish_kind","move_finish_step",
                "target_x_raw","target_y_raw",
                "dual_survey_queue","survey_scope","survey_observer_bound","survey_target_count","survey_batch_count",
                "survey_batch_confirmed","scan_work_observed","ship_seen_at_target","ship_contribution_confirmed",
                "move_finish_hours","queue_prefix_preserved","retargeted_in_place","target_system_seen",
                "native_finish_hours","payment_step","payment_hours","refund_hours","refund_confirmed","refund_window",
                "refund_status","reserved_table_cleared","other_orders_preserved","cancelled_native_order_id","cancelled_active_order","cancelled_task","effective_target_id",
                "construction_started","work_done","work_required","work_raw","required_work_raw","station_fleet_id",
                "site_clear_before_finish","native_station_link_confirmed","native_station_create_returned",
                "native_station_create_called","native_station_holder_verified","native_station_finish_without_creation",
                "requested_station_design_id","requested_station_stage_index","created_station_design_id",
                "created_station_stage_index","station_design_preserved",
                "created_station_ship_id","created_station_fleet_id","station_ship_id",
                "district_id","district_level_before","district_level_after","source_district_id","previous_district_key","source_level_before","source_level_after","zone_slot_id","zone_slot_index",
                "building_slot_index","building_key_confirmed","carrier_type","planet_class","built_count_basis",
                "relic_key","last_activated_relic_key","activation_confirmed","native_valid_after","blocked_reason",
                "cooldown_active","cooldown_days_before","cooldown_days_remaining",
                "site_id","chapter","chapter_count","days_left_raw","native_order_active","site_completed","site_locked",
                "built_count_before","built_count_after","buildings_in_zone_before","buildings_in_zone_after"})
        if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    for(auto k:{"native_cost_raw","native_refund_raw","credit_raw","debit_raw","position_raw","arrival_position_raw","upgrade",
                "station_previous_reservation_raw","station_release_credit_raw","first_station_cost_raw",
                "dismantle","refund_quote_raw","refund_stockpile_increase_raw","transfer_stockpile_increase_raw",
                "native_dismantle_quote_raw","quoted_resource_delta_raw"})
        if(from.contains(k)&&from.at(k).is_object()&&from.at(k).size()<=64)data[k]=from.at(k);
    for(auto k:{"authority_key","authority_before","authority_requested","authority_after","authority_change_requested",
                "government_configuration_confirmed","reform_cost_unity_raw","reform_cooldown","reform_cooldown_before",
                "reform_cooldown_after","source_species_id","new_species_id","target_species_id","project_created",
                "project_pairs_confirmed","target_colony_count","population_conversion_confirmed","conversion_confirmed",
                "source_population_before","source_population_after","target_population_before","target_population_after",
                "template_created","template_changed","template_removed_from_empire","removed_from_owned_species",
                "queue_another","uplift_target_confirmed","uplift_confirmed","population_conversion_confirmed",
                "converted_population","uplifted_species_count","uplifted_species_ids_complete","project_completed","project_completion_confirmed","uplifter_country_id","sapient",
                "species_project_state","project_cost_raw","project_instance_observed","late_readback_eligible",
                "native_project_effects_returned","failure_confirmed","population_before","population_after",
                "source_population_at_resolution","target_population_at_resolution","population_basis",
                "population_readback_complete","population_conversion_confirmed","converted_population",
                "destination_population_before","destination_population_after","all_source_colonies","target_colony_count"})
        if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    if(from.contains("colony_ids")&&from.at("colony_ids").is_array()&&from.at("colony_ids").size()<=256)
        data["colony_ids"]=from.at("colony_ids");
    if(from.contains("uplifted_species_ids")&&from.at("uplifted_species_ids").is_array()&&from.at("uplifted_species_ids").size()<=32)
        data["uplifted_species_ids"]=from.at("uplifted_species_ids");
    for(auto k:{"civic_keys_before","civic_keys_after","civic_keys_requested","trait_keys","trait_keys_before","trait_keys_after",
                "add_civics","remove_civics"})
        if(from.contains(k)&&from.at(k).is_array()&&from.at(k).size()<=128)data[k]=from.at(k);
    for(auto k:{"army_ids","transport_assignments","unconfirmed_army_ids","rejected_army_ids","transport_manifest",
                "landed_armies","attackers","defending_armies","not_arrived_armies","absent_from_owned_armies",
                "unverified_armies","ground_loss_armies"})
        if(from.contains(k)&&from.at(k).is_array()&&from.at(k).size()<=army_receipts::Limit)data[k]=from.at(k);
    for(auto k:{"rejected_count","member_validation_complete","army_receipt_offset","army_witness_segments",
                "army_segments_received","army_segment_conflict","landing_confirmed","manifest_resolved","control_confirmed",
                "conflicting_combat","occupied_by_us","landed_count","attacking_count","defending_count",
                "ground_loss_count","ground_combat_side","ground_result_hours","ground_combat_observed","ground_won",
                "ground_outcome","ground_result_confirmed","disembark_observed","landing_terminal","manifest_count",
                "controller_country_id","owner_country_id","ground_combat_id","queue_index","order_present"})
        if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    if(from.contains("component_changes")&&from.at("component_changes").is_array()&&from.at("component_changes").size()<=512)
        data["component_changes"]=from.at("component_changes");
    if(from.contains("untargeted_hull_ids")&&from.at("untargeted_hull_ids").is_array()&&from.at("untargeted_hull_ids").size()<=16)
        data["untargeted_hull_ids"]=from.at("untargeted_hull_ids");
    if(auto pairs=from.find("reinforcement_factory_pairs");pairs!=from.end()&&pairs->is_array()&&pairs->size()<=4096)
        data["reinforcement_factory_pairs"]=*pairs;
    for(auto k:{"reinforcement_targets","reinforcement_deliveries"})
        if(from.contains(k)&&from.at(k).is_array()&&from.at(k).size()<=8)data[k]=from.at(k);
    for(auto k:{"ordered_resources_raw","queued_refit_back_raw"})
        if(from.contains(k)&&from.at(k).is_object()&&from.at(k).size()<=64)data[k]=from.at(k);
    if(from.contains("original_order_records")&&from.at("original_order_records").is_array()&&from.at("original_order_records").size()<=8)
        data["original_order_records"]=from.at("original_order_records");
    if(from.contains("changed_stage_indices")&&from.at("changed_stage_indices").is_array()&&from.at("changed_stage_indices").size()<=32)
        data["changed_stage_indices"]=from.at("changed_stage_indices");
    if(from.contains("fleet_memberships")&&from.at("fleet_memberships").is_array()&&from.at("fleet_memberships").size()<=2)
        data["fleet_memberships"]=from.at("fleet_memberships");
    for(auto key:{"merge_fleet_ids","merge_orders","merge_queue_transitions","original_fleet_templates",
                  "prior_fleet_templates","result_fleet_templates"})
        if(from.contains(key)&&from.at(key).is_array()&&from.at(key).size()<=32)data[key]=from.at(key);
    for(auto key:{"ship_ids","factory_ship_ids","new_queue_items","remaining_queue_items","reinforcement_queues","rebound_hulls","rebound_hull_columns",
                  "template_cancelled_items","cancelled_queue_items","template_cancelled_orders","template_cancellations","queue_cancellations"})
        if(from.contains(key)&&from.at(key).is_array()&&from.at(key).size()<=128)data[key]=from.at(key);
    if(from.contains("upgrade_hulls")&&from.at("upgrade_hulls").is_array()&&from.at("upgrade_hulls").size()<=12)
        data["upgrade_hulls"]=from.at("upgrade_hulls");
    if(auto it=from.find("template_overwrites");it!=from.end()&&it->is_array()&&it->size()<=8)
        data["template_overwrites"]=*it;
    for(auto k:{"template_drift_details","template_recovery_candidates","template_first_observed_writes","template_first_native_joins",
                "template_first_design_assignments","equivalent_rebind_hull_ids"})
        if(from.contains(k)&&from.at(k).is_array()&&from.at(k).size()<=64)data[k]=from.at(k);
    for(auto k:{"template_drift_observed","template_drift_scope","template_drift_truncated",
                "template_add_observer","template_remove_observer","template_attachment_observer","reinforcement_paid_hours",
                "template_join_observer","template_merge_comparison_observer","template_merge_source_observer","template_observed_joins",
                "template_target_observer","template_target_assignments","native_equivalent_rebindings","rebound_hulls_truncated",
                "paid_join_raised_satisfied_quota","quota_change_ship_id","quota_change_design_id",
                "quota_change_sequence","quota_before_join","quota_after_join","prejoin_census_truncated",
                "installed_design_ids_changed","physical_hulls_preserved","equivalent_rebind_hulls_truncated","equivalent_rebind_source",
                "template_paid_rows_removed","retained_queue_order_unchanged","template_cancelled_item_count",
                "template_cancelled_queue_count","template_cancelled_items_truncated","template_cancellation_observed",
                "reinforcement_cancellation_observed","direct_queue_cancellation_observed","queue_cancellations_truncated",
                "template_cancellations_truncated","template_linked_item_count","template_unlinked_item_count","template_linkage_complete",
                "all_items_cancelled","cancelled_queue_items_truncated","uncancelled_deliveries_confirmed","reinforcement_accounting_complete",
                "template_observed_merge_comparisons","template_merge_writer_design_changes",
                "template_overwrite_observer","template_overwrite_count","template_overwrite_quota_changes","template_overwrites_truncated",
                "currently_verified_ship_count","factory_ship_ids_truncated",
                "reinforcement_factory_delivery_confirmed","reinforcement_target_state","reinforcements_ever_joined","reinforcement_observation_ended",
                "template_model_writes","template_paid_attachment_increments","items_with_repeated_attachment_increments",
                "items_changed_during_payment","items_retargeted_before_attachment","template_first_write_details_truncated",
                "incoming_merge_hulls_retargeted","native_hull_selection_verified","station_platform_hulls_preserved",
                "station_platform_orders_retained","station_platform_paid_records_preserved",
                "stages_and_upgrade_targets_unchanged","paid_order_records_unchanged","dual_template_references_confirmed",
                "design_witness_segments","design_segments_received","design_segment_conflict",
                "template_witness_segments","template_segments_received","template_segment_conflict",
                "domestic_witness_segments","domestic_segments_received","domestic_segment_conflict",
                "diplomacy_witness_segments","diplomacy_segments_received","diplomacy_segment_conflict",
                "source_version_scope","dual_source_layout_confirmed","dual_source_references_confirmed",
                "paid_records_compared","dual_saved_layout_confirmed","same_id_edit_supported","native_design_method",
                "old_reference_generation","new_reference_generation","design_stage_count","station_platform_references_preserved",
                "amount","stage_index","expected_desired","expected_template_id","queued_items_unchanged","reinforcements_queued",
                "mia_type","return_date","return_date_hours","missing_in_action","return_confirmed",
                "ship_count_before","surviving_ship_count","ships_no_longer_present","ships_preserved",
                "ship_class","ship_role","delivery_observer","daily_progress","estimated_days","queue_length",
                "queue_source","system_station_index","native_installation_confirmed","installation_hours",
                "matching_key_observed","queue_item_witness","queue_item_missing","delivery_observation_ended","missing_since_hours",
                "requested_design_id","resolved_design_id","design_ref_state","accepted_date","automatic_successor_hulls","all_exact_targets_installed","template_stage_index","desired_before","desired_after",
                "template_size_before_raw","template_size_after_raw","installed_hulls_unchanged","manual_template","upgrade_target_source","failed_stage_index","new_fleet_id","upgrade_order_observed","upgrade_targets_readable","name_kind","auto_generated","required_name_key","source_auto_generated","construction_queue_id","upgrade_hull_count","skipped_hull_count","unchanged_skipped_hulls",
                "changed_stage_count","verified_refit_count","matched_upgrade_hulls","upgrade_hulls_truncated",
                "witnessed_upgrade_queue_items","all_upgrades_confirmed","source_order_records_preserved","order_records_truncated","queued_design_policy",
                "other_fleet_id","source_fleet_id","original_ship_count","verified_ship_count",
                "original_ships_at_primary","original_ships_unlocated","result_ship_count","additional_ship_count",
                "order_token","storm_id","snare_design_id","astral_rift_id","naval_stage","orbit_target_id","orbit_target_kind","dual_installed_roster_confirmed",
                "dual_fleet_roster_confirmed","original_regroup_verified","merge_queue_transition_verified","cancel_orders",
                "primary_queue_transition_verified","primary_queue_preserved","prior_orders_removed","primary_fleet_retained",
                "result_template_id","regroup_observation_ended",
                "changed_design_count","completion_basis","project_id","project_key","project_status_raw",
                "project_before_status_raw","project_mode","project_state","project_started","project_present",
                "dual_project_observed","same_country_project_reobserved","project_operation_id","species_operation_id",
                "project_observation","days_left","days_left_raw",
                "research_area","native_research_queued","project_queue_index","can_start","species_source_count",
                "convert_to_species_id","location_type","location_id","debris_id",
                "target_planet_class","terraforming_started","terraforming_cancelled","link_index","remaining_days",
                "megastructure_id","current_type","target_type","megastructure_state","upgrade_started",
                "original_reference_state","conversion_confirmed","replacement_candidate_id",
                "replacement_candidate_queue_matches","observation_window_ended",
                "original_type","build_queue_id","new_build_queue_id","successor_megastructure_id","dismantle","dismantling",
                "dismantle_started","dismantled","aborted_finish_date_hours","cancellation_basis",
                "native_daily_transition","native_original_removed","native_replacement_ambiguous",
                "transition_hours","progress_at_transition_raw","required_at_transition_raw",
                "refund_scope","refund_quote_raw","refund_stockpile_increase_raw","cost_source",
                "transfer_balances_unchanged",
                "native_dismantle_quote_raw","reservation_matches_dismantle_quote",
                "target_visible","engagement_observed","engagement_state","attack_native_ended","native_order_present",
                "native_order_active","order_acceptance_confirmed","arrival_observed","active_order_contact_observed",
                "preexisting_target_contact","other_combat_contacts_observed","first_attack_attributed","battle_won",
                "first_attack_scope","battle_result_confirmed",
                 "landing_order_id","landing_work_observed","landing_species_observed","planet_colonizing_observed",
                 "landing_observer_bound","landing_correlation","native_landing_confirmed","landing_basis",
                 "landing_hours","landing_work_raw","dual_ship_contribution_confirmed","dual_ship_consumption_confirmed",
                 "colony_established","colonizing","dual_colonizer_payload","original_ship_id","construction_target_id",
                 "landing_identity_conflict","ship_consumption_confirmed","observed_other_colony_id",
                "queue_mode","prior_orders_preserved","prior_orders_replaced","unresolved_refit_count","platform_refit_state",
                "progress_percent","credit_received","army_count","manifest_limit","embarked_count","unconfirmed_count","disband_applied","army_removed",
                 "deposit_id","blocker_cleared","first_contact_id","assignment_confirmed",
                 "template_removed_from_empire","removed_from_owned_species","native_species_reference_retained",
                 "government_configuration_confirmed","draft_civic_count","reform_cost_unity_raw","authority_changed"})
        if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    if(from.contains("result_fleet_ids")&&from.at("result_fleet_ids").is_array()&&
       from.at("result_fleet_ids").size()<=2)data["result_fleet_ids"]=from.at("result_fleet_ids");
    for(auto k:{"reconciled_slot_state","reconciled_tech_key","final_slot_state","reconciled_date","automatic_resubmission","no_execution_confirmed","other_collection_changes","control_scope","control_mode","mode","domain","enabled","dsh_managed","native_ai_suppressed","preselection_scope","preselection_deferred","preselection_released","preselection_until_game_hour","deferred_ai_visits","native_deadline_game_hour","proposal_state","proposal_exact","proposal_actor_id","proposal_recipient_id","reply_source","war_start_day","settlement_time_source","end_day","attackers_surrendered","defenders_surrendered","settlement_attribution","recovery_required","recovery_action","original_fleet_id","original_ship_id","transport_order_id","remaining_effect","expected_version","observed_design_id","native_call_returned","base_design_id","hull_key","draft_source","dual_hull_confirmed","recovered_from_unknown","execution_stage","partial_execution","reconciliation_result","remaining_effects","failure_stage","native_explanation","native_checked",
                "failed_stage_index","failed_section_index","failed_section_key","missing_slot_count",
                "failed_slot_index","failed_slot_key","failed_component_key","failed_stage_power_balance",
                "power_shortfall","component_buildable_by_country","queued_reinforcements_retargeted",
                "paid_reinforcement_records_preserved","reinforcement_policy","queued_refits_retained",
                "queued_refit_policy","queued_refit_target_preserved","refit_cost_record_count","charge_matches_queue_records",
                "reinforcement_item_count","reinforcement_delivery_tracking","reinforcement_tracking_reason","reinforcement_tracking_item_id",
                "template_upgrade_design_id_before","template_upgrade_design_id_after","individual_order_attribution",
                "reinforcements_joined","reinforcement_deliveries_witnessed","queued_reinforcements_remaining","reinforcement_unwitnessed_retired_items",
                "reinforcement_common_fleet_id","reinforcement_common_original_hulls","reinforcement_original_hull_count",
                "reinforcements_with_original_hulls","reinforcements_in_other_fleets",
                "reinforcements_with_upgrade_target","untargeted_hull_count","untargeted_hulls_truncated","upgrade_selection_check","delivery_samples_truncated","reinforcement_targets_truncated","source_version","revision_mode","lifecycle_phase","native_confirmed","claims_before","claims_after","response_confirmed","relation_field","effect_before","effect_after","effect_observed","cause_verified","readback_limit","envoy_id","cost_scope","last_progress_raw","progress_needed_raw","target_fleet_id","tech_key","proposal_accepted","terms_confirmed","observed_terms","accept","proposal_removed","response_submitted","charge_matches_quote","native_order_id","colony_id","template_id","loss_confirmed","retreated","outcome","event","status","reason","action","order_id","queue_id","queue_item_id","build_token","fleet_id",
         "army_id","ship_id","planet_id","target_system_id","target_country_id","system_id","design_id","war_id",
         "peace_status","proposal_id","area","event_token","submitted","do_not_retry","accepted","cost_complete",
         "completion_confirmed","delivery_confirmed","resolution_confirmed","war_end_confirmed","selection_confirmed",
         "cancel_operation_id","cancelled_order_id","cancel_only","same_frame_readback","attack_when_in_range","follow_order_installed","cancellation_pending","refund_matches_debit","refund_step","cancellation_confirmed","readback_confirmed","ground_combat_id","leader_id","new_design_id","old_design_id"})
        if(from.contains(k) && from.at(k).is_primitive()) data[k]=from.at(k);
    for(auto k:{"stored_after_cancel_raw","other_areas_preserved","old_saved_after_cancel_raw","old_saved_minus_active_raw","points_readback_complete","quoted_amounts_match","charge_window","from","to","event_instance_id","event_definition","option_index","requested_option","recorded_option","selected_dialog_option","selection_kind",
            "event_effect_observed","event_after_observed","event_cleanup_observed","event_still_open","refresh_event_token",
            "subject_kind","subject_id","subject_fleet_id","open_on_binding","dialog_history_complete",
            "next_event_token","dialog_step","forced_after_observed","duplicate_native_path_observed","causal_attribution","army_type","stance","stance_before","stance_after",
            "category","installed_key","slot_index","queue_item_confirmed","native_slot_valid","pending_refit_count",
            "original_operation_id","cancelled_by_operation_id","refund_matches_reserved","waiting_refit_count","all_paid_platform_refits_installed",
            "paid_refit_count","expected_refit_count",
            "starbase_id","megastructure_id","building_id","old_building_id","old_building_key","new_building_id","species_id","loaded_species_id","owner_country_id",
            "completion_basis","builder_attribution_confirmed","ship_contribution_confirmed","ship_seen_at_target",
            "strategic_goal_achieved","order_completion_confirmed","survey_native_holder_count","selection_attributed",
            "confirmed_scan_order_id","surveyed_planets","total_planets","surveyed_holders","total_holders","recovery_block",
            "late_readback_eligible","queue_item_witness","source_preserved","native_in_place","previous_designs_preserved",
            "edit_section_index","edit_slot_index","edit_slot_key","before_component_key","after_component_key",
            "changed_component_count","source_id_retained","shipyard_quote_confirmed","shipyard_references_preserved",
            "quote_starbase_id","source_unreferenced","physical_refit_confirmed","power_balance","auto_upgrade","auto_upgrade_confirmed",
            "template_migration_confirmed","template_entries_migrated","ship_upgrade_targets_changed","previous_upgrade_targets_reassigned","installed_hulls_unchanged",
             "shipyard_items_checked","source_shipyard_items_retained","unrelated_references_preserved",
             "station_platform_references_preserved","reference_proof_includes_upgrade_targets",
            "design_addition_observed","replaces_existing","prior_unknown_reason","design_receipt_delivered"})
        if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    for(auto k:{"confirmation_scope","append_queue","replace_current","carrier_id","before_count","after_count","stored_before_raw","saved_before_raw","queued_raw","points_preserved","scope","phase","waiting_for","producer","producer_verified","native_step_source","strategy_ready","local_ready","peer_ready","current_turn","effective_turn","release_turn",
            "applied_turn","released_turn","peer_applied_turn","peer_released_turn","cancel_confirmed_turn","expected_current_tech_key",
            "country_id","control_version","release_confirmed","hold_confirmed","sequence","source","slot",
            "progress_raw","saved_raw","stored_raw","charge_confirmed","charge_count","peer_executed","host_executed","construction_key",
            "earliest_execution_date","construction_type","zone_id","decision_key","queue_append_confirmed","decision_effect_returned","building_enabled",
            "building_key_confirmed","ruin_cleared","previous_zone_id","previous_zone_key","district_key","building_index","building_key","charge_pending","queue_item_id","execution_verified","control_owner"})
        if(from.contains(k)&&from.at(k).is_primitive())data[k]=from.at(k);
    for(auto key:{"fleet_contribution_confirmed","assigned_to_order_fleet","project_objective_met","projects_completed",
        "dual_anomaly_queue","anomaly_state","anomaly_key","anomaly_finish_hours","anomaly_finish_returned",
        "anomaly_cleared","anomaly_still_listed","automation_enabled","anomaly_scope","known_anomaly_count",
        "automation_group","defaults_cleared",
        "anomaly_ordered_count","anomaly_finished_count","unqueued_anomaly_count","unqueued_anomalies_truncated",
        "anomaly_orders_present","active_anomaly_planet_id",
        "dual_collect_queue","collect_data_state","collect_scope","collect_candidate_count","collect_ordered_count",
        "collect_dispatched_complete","queue_limit_reached","unqueued_project_count","unqueued_projects_truncated","queue_mode",
        "native_project_effects_returned","orders_present","archive_operation_id","archive_sequence","archive_native_call_returned",
         "site_stage","site_archive_confirmed","site_selection_can_continue","site_selection_submitted",
         "site_archive_step","site_archive_hours","site_selection_step","site_selection_hours","site_hold_operation_id","site_option_basis","navigation_state",
         "spy_stage","spy_archive_confirmed","spy_selection_can_continue","spy_selection_submitted",
         "spy_archive_step","spy_archive_hours","spy_selection_step","spy_selection_hours","spy_hold_operation_id","spy_option_basis",
        "bypass_id","destination_bypass_id","source_system_id","bypass_active","bypass_usable",
        "dual_navigation_queue","exploration_confirmed","observed_destination_bypass_id",
        "observed_destination_system_id","navigation_witness_hours",
        "in_requested_orbit","objective_observed","native_order_present"})
        if(from.contains(key)&&from.at(key).is_primitive())data[key]=from.at(key);
    for(auto key:{"automation_options","automation_keys","previous_automation_keys",
                  "collect_data_orders","collect_data_targets","collect_data_locations","unqueued_project_ids",
                  "anomaly_orders","anomaly_finishes","unqueued_anomaly_planet_ids"})
        if(from.contains(key)&&from.at(key).is_array()&&from.at(key).size()<=100)data[key]=from.at(key);
    for(auto k:{"sale_proceeds_raw","cull_reward_raw","platform_refits","reserved_resources_raw","refund_raw","release_readback","points_at_request","points_before_cancel","points_after_selection","design_quote","host_source_references","other_areas","preceding_order_ids","paired_effect","paired_action","effect","full_strategy","l0_pair","cancel_stage","selection_stage","charge_raw","domain_hold","native_order_ids","collect_data_targets","transport_manifest","last_replacement","truce_before","truce_after","cost_raw","unquoted_delta_raw","stockpile_delta_raw","research_stockpile_raw","requested_cost_raw","cost_incomplete_reasons"})
        if(from.contains(k)&&from.at(k).size()<=((std::string_view(k)=="native_order_ids"||std::string_view(k)=="preceding_order_ids")?100u:64u))data[k]=from.at(k);
    return data;
}
// Confirmation of the recipient's reply and of the resulting game state are
// separate facts. A trade registration is observable even when individual
// transfers cannot be attributed to the response.
inline bool membershipBallot(std::string_view action){
    return action=="action_invite_to_federation"||action=="action_offer_federation_association_status"||
        action=="action_revoke_federation_association_status"||action=="action_kick_from_federation";
}
inline bool tradeBallotKey(std::string_view key){
    return key=="action_offer_trade_deal"||key=="action_accept_trade_deal_vote";
}
inline bool serialFor(const J& source,const char* key,const J& recipient){
    const auto i=source.find(key);
    if(i==source.end()||!i->is_string()||!recipient.is_number_integer())return false;
    const auto& s=i->get_ref<const std::string&>();
    if(s.empty()||s.size()>20||s.front()=='0')return false;
    std::uint64_t id{};
    const auto parsed=std::from_chars(s.data(),s.data()+s.size(),id);
    return parsed.ec==std::errc{}&&parsed.ptr==s.data()+s.size()&&
        static_cast<std::uint32_t>(id)==recipient.get<std::uint32_t>();
}
inline bool tradeVoteIdentity(const J& v){
    if(!yes(v,"proposal_exact")||v.value("action_key","")!="action_offer_trade_deal"||
       !v.contains("trade")||!v.at("trade").is_object()||v.at("trade").empty())return false;
    for(auto key:{"trade_vote_federation_id","trade_vote_actor_id","trade_vote_recipient_id","proposal_actor_id","proposal_recipient_id"})
        if(!v.contains(key)||!v.at(key).is_number_integer()||v.at(key)<0||v.at(key)>=UINT32_MAX)return false;
    for(auto key:{"trade_vote_date_hours_raw","trade_vote_timeout_hours_raw"})
        if(!v.contains(key)||!v.at(key).is_number_integer()||v.at(key)<0||v.at(key)>UINT32_MAX)return false;
    const auto side=v.value("trade_vote_side","");
    const bool reply=side=="recipient";
    if((!reply&&side!="actor")||v.at("proposal_actor_id")==v.at("proposal_recipient_id")||
       v.at("trade_vote_actor_id")!=v.at(reply?"proposal_recipient_id":"proposal_actor_id")||
       v.at("trade_vote_recipient_id")!=v.at("proposal_recipient_id")||
       v.value("trade_vote_action_key","")!=(reply?"action_accept_trade_deal_vote":"action_offer_trade_deal")||
       !serialFor(v,"trade_vote_proposal_id",v.at("trade_vote_actor_id"))||
       !serialFor(v,"proposal_id",v.at(reply?"proposal_recipient_id":"proposal_actor_id"))||
       reply==(v.at("proposal_id")==v.at("trade_vote_proposal_id")))return false;
    const auto state=v.value("trade_vote_state","");
    if(v.contains("recipient_proposal_id")&&!v.at("recipient_proposal_id").is_null()){
        return state=="passed"&&serialFor(v,"recipient_proposal_id",v.at("proposal_recipient_id"))&&
            v.at("recipient_proposal_id")!=v.at("proposal_id")&&
            v.at("recipient_proposal_id")!=v.at("trade_vote_proposal_id")&&
            v.contains("recipient_timeout_hours_raw")&&v.at("recipient_timeout_hours_raw").is_number_integer();
    }
    return v.contains("proposal_accepted")&&v.at("proposal_accepted").is_null()&&
        (state=="pending"||state=="failed"||state=="expired_without_passage"||
         ((state=="passed"||state=="outcome_unknown")&&v.value("proposal_state","")=="outcome_unknown"));
}
inline bool sameTrade(const J& original,const J& proof){
    if(original.contains("trade")&&(!proof.contains("trade")||proof.at("trade")!=original.at("trade")))return false;
    if(!original.contains("trade_vote_proposal_id"))return !proof.contains("trade_vote_proposal_id")||tradeVoteIdentity(proof);
    if(!tradeVoteIdentity(original)||!tradeVoteIdentity(proof))return false;
    for(auto k:{"trade_vote_proposal_id","trade_vote_side","trade_vote_federation_id","trade_vote_actor_id","trade_vote_recipient_id",
                "trade_vote_action_key","trade_vote_date_hours_raw","trade_vote_timeout_hours_raw"})
        if(original.at(k)!=proof.at(k))return false;
    for(auto k:{"recipient_proposal_id","recipient_timeout_hours_raw"})
        if(original.contains(k)&&!original.at(k).is_null()&&(!proof.contains(k)||proof.at(k)!=original.at(k)))return false;
    return original.at("trade_vote_state")=="pending"||original.at("trade_vote_state")==proof.at("trade_vote_state");
}
inline bool invitationBallotClosed(const J& v){
    if(v.contains("trade_vote_proposal_id")&&tradeVoteIdentity(v)&&v.contains("proposal_accepted")&&v.at("proposal_accepted").is_null()){
        const auto state=v.value("proposal_state","");
        return (state=="ballot_failed"&&v.at("trade_vote_state")=="failed")||
               (state=="ballot_expired"&&v.at("trade_vote_state")=="expired_without_passage");
    }
    if(!yes(v,"proposal_exact")||!membershipBallot(v.value("action_key",""))||
       !v.contains("proposal_accepted")||!v.at("proposal_accepted").is_null()||
       (v.contains("recipient_proposal_id")&&!v.at("recipient_proposal_id").is_null()))return false;
    const auto outcome=v.value("federation_vote_state","");
    const auto state=v.value("proposal_state","");
    return (state=="ballot_failed"&&outcome=="failed")||(state=="ballot_expired"&&outcome=="expired_without_passage");
}
inline bool ballotIdentity(const J& v){
    if(!yes(v,"federation_vote")||!v.contains("proposal_id")||!v.at("proposal_id").is_string()||v.at("proposal_id")=="")return false;
    for(auto k:{"federation_id","actor_id","recipient_id","proposal_date_hours_raw","timeout_hours_raw"})
        if(!v.contains(k)||!v.at(k).is_number_integer())return false;
    const auto action=v.value("action_key","");
    if(action=="action_vote_for_federation_law")
        return !v.contains("federation")&&v.contains("law_key")&&v.at("law_key").is_string()&&v.at("law_key")!="";
    if(v.contains("law_key")||!v.contains("federation")||!v.at("federation").is_object())return false;
    const auto& f=v.at("federation");
    if(tradeBallotKey(action)){
        if(f.size()!=3||!f.contains("trade")||!f.at("trade").is_object()||f.at("trade").empty())return false;
        for(auto k:{"trade_actor_id","trade_recipient_id"})
            if(!f.contains(k)||!f.at(k).is_number_integer()||f.at(k)<0||f.at(k)>=UINT32_MAX)return false;
        return f.at("trade_actor_id")!=f.at("trade_recipient_id")&&f.at("trade_recipient_id")==v.at("recipient_id")&&
            v.at("actor_id")==f.at(action=="action_offer_trade_deal"?"trade_actor_id":"trade_recipient_id");
    }
    if(membershipBallot(action)&&(f.empty()||(f.size()==1&&yes(f,"post_ask"))))return true;
    return (action=="action_vote_for_federation_type"||action=="action_invite_to_federation")&&
        f.contains("type_key")&&f.at("type_key").is_string()&&f.at("type_key")!="";
}
inline bool sameBallot(const J& original,const J& next){
    if(!ballotIdentity(original)||!ballotIdentity(next))return false;
    for(auto k:{"proposal_id","federation_id","actor_id","recipient_id","action_key","proposal_date_hours_raw","timeout_hours_raw"})
        if(original.at(k)!=next.at(k))return false;
    const char* terms=original.contains("law_key")?"law_key":"federation";
    return original.at(terms)==next.at(terms);
}
inline bool tradeComplete(const J& v){
    if(!yes(v,"trade_settlement_callback")||
       (v.contains("trade_vote_proposal_id")&&(!tradeVoteIdentity(v)||v.at("trade_vote_state")!="passed")))return false;
    for(auto k:{"trade_has_immediate_terms","trade_has_active_terms","trade_registry_required"})
        if(!v.contains(k)||!v.at(k).is_boolean())return false;
    const bool immediate=yes(v,"trade_has_immediate_terms"),active=yes(v,"trade_has_active_terms");
    if((!immediate&&!active)||(immediate&&!yes(v,"trade_transfers_verified")))return false;
    if(!active&&!yes(v,"trade_registry_required"))
        return v.value("trade_effect_source","")=="same_response_immediate_transfers";
    return (!active||yes(v,"trade_active_terms_verified"))&&yes(v,"trade_deal_registered")&&
        v.contains("deal_id")&&v.at("deal_id").is_number_integer()&&v.at("deal_id")>=0&&v.at("deal_id")<0xffffffffu&&
        v.value("trade_effect_source","")=="exact_native_copy_and_both_country_lists";
}
// Proposal acceptance and actual annexation can be years apart. The country
// link and the start timestamp identify the same native integration throughout.
inline bool diplomaticPair(const J& v,const char* first,const char* second,bool reverse){
    if(!yes(v,"effect_observed")||!yes(v,"effect_confirmed")||!v.contains(first)||!v.contains(second)||
       !v.contains("proposal_actor_id")||!v.contains("proposal_recipient_id"))return false;
    const auto& a=v.at(first);const auto& b=v.at(second);
    return a.is_number_integer()&&a>=0&&a<UINT32_MAX&&b.is_number_integer()&&b>=0&&b<UINT32_MAX&&a!=b&&
        v.at("proposal_actor_id")== (reverse?b:a)&&v.at("proposal_recipient_id")== (reverse?a:b);
}
inline bool integrationStart(const J& v){
    return v.value("action_key","")=="action_integrate_subject"&&yes(v,"proposal_exact")&&
        yes(v,"proposal_accepted")&&yes(v,"integration_started")&&v.value("proposal_state","")=="accepted"&&
        (!v.contains("response_confirmed")||yes(v,"response_confirmed"))&&
        diplomaticPair(v,"overlord_country_id","subject_country_id",false)&&
        v.value("effect_source","")=="same_response_subject_integration_created"&&
        v.contains("subject_integration_started_hours_raw")&&v.at("subject_integration_started_hours_raw").is_number_integer()&&
        v.at("subject_integration_started_hours_raw")>=0&&v.at("subject_integration_started_hours_raw")<UINT32_MAX;
}
inline bool integrationEnded(const J& v,bool completed){
    return integrationStart(v)&&v.value("subject_integration_state","")== (completed?"integrated":"cancelled")&&
        v.contains("subject_integration_active")&&v.at("subject_integration_active")==false&&
        v.contains("subject_integration_completed")&&v.at("subject_integration_completed")==completed&&
        v.contains("subject_integration_finished_hours_raw")&&v.at("subject_integration_finished_hours_raw").is_number_integer()&&
        v.at("subject_integration_finished_hours_raw")>=v.at("subject_integration_started_hours_raw")&&
        v.at("subject_integration_finished_hours_raw")<UINT32_MAX&&
        v.value("subject_integration_completion_source","")== (completed?
            "same_integration_native_completion_and_subject_removed":"same_integration_cancelled_by_native_action");
}
inline bool integrationFollows(const J& old,const J& next){
    if(!integrationStart(old))return true;
    if(!integrationStart(next))return false;
    for(auto k:{"subject_country_id","overlord_country_id","subject_integration_started_hours_raw","proposal_id"})
        if(!old.contains(k)||!next.contains(k)||old.at(k)!=next.at(k))return false;
    if(integrationEnded(old,true)||integrationEnded(old,false))
        return old.at("subject_integration_state")==next.value("subject_integration_state","")&&
            integrationEnded(next,yes(old,"subject_integration_completed"))&&
            old.at("subject_integration_finished_hours_raw")==next.at("subject_integration_finished_hours_raw");
    return old.value("subject_integration_state","")!="awaiting_removal"||next.value("subject_integration_state","")!="active";
}
inline bool federationRequest(std::string_view action){
    return action=="action_ask_to_join_federation"||action=="action_ask_for_federation_association_status";
}
inline bool followupIdentity(const J& v){
    const auto action=v.value("action_key","");
    if(!federationRequest(action)||!yes(v,"proposal_exact")||!yes(v,"proposal_accepted")||
       v.value("proposal_state","")!="accepted"||!v.contains("proposal_id")||
       (v.contains("response_confirmed")&&!yes(v,"response_confirmed")))return false;
    for(auto key:{"proposal_actor_id","proposal_recipient_id","followup_actor_id","followup_recipient_id"})
        if(!v.contains(key)||!v.at(key).is_number_integer()||v.at(key)<0||v.at(key)>=UINT32_MAX)return false;
    return v.at("proposal_actor_id")!=v.at("proposal_recipient_id")&&
        v.at("proposal_actor_id")==v.at("followup_recipient_id")&&v.at("proposal_recipient_id")==v.at("followup_actor_id")&&
        serialFor(v,"proposal_id",v.at("proposal_recipient_id"))&&serialFor(v,"followup_proposal_id",v.at("proposal_actor_id"))&&
        v.at("proposal_id")!=v.at("followup_proposal_id")&&v.value("followup_action_key","")==
        (action=="action_ask_to_join_federation"?"action_invite_to_federation":"action_offer_federation_association_status");
}
inline bool requestEnded(const J& v){
    const auto state=v.value("request_followup_state","");
    return (state=="rejected"||state=="expired")&&followupIdentity(v);
}
inline bool sameFollowup(const J& prior,const J& next){
    if(!integrationFollows(prior,next))return false;
    if(!prior.contains("request_followup_state"))return true;
    if(!next.contains("request_followup_state")||prior.value("action_key","")!=next.value("action_key",""))return false;
    if(prior.contains("followup_proposal_id")&&!prior.at("followup_proposal_id").is_null()&&
       (!followupIdentity(next)||next.at("followup_proposal_id")!=prior.at("followup_proposal_id")))return false;
    const auto state=prior.value("request_followup_state","");
    return (state!="accepted"&&state!="rejected"&&state!="expired")||next.value("request_followup_state","")==state;
}
inline const char* proposalFollowPhase(const J& v){
    if(federationRequest(v.value("action_key",""))&&yes(v,"proposal_accepted")&&v.contains("request_followup_state")){
        const auto state=v.value("request_followup_state","");
        if(requestEnded(v))return state=="rejected"?"rejected":"expired";
        if(state=="accepted"&&yes(v,"completion_confirmed"))return "completed";
        return state=="awaiting_invitation"||(state=="pending"&&followupIdentity(v))?"executing":"outcome_unknown";
    }
    if(!integrationStart(v))return nullptr;
    if(integrationEnded(v,true))return "completed";
    if(integrationEnded(v,false))return "cancelled";
    const auto state=v.value("subject_integration_state","");
    return state=="active"||state=="awaiting_removal"?"executing":"outcome_unknown";
}
// An actual new war settles the declaration regardless of how many
// invitees joined. Keep the observable participation as a separate fact.
inline bool jointWarConfirmed(const J& args,const J& outcome,std::uint32_t country){
    if(!yes(outcome,"war_started")||!yes(outcome,"readback_confirmed")||!yes(outcome,"completion_confirmed")||
       !outcome.contains("war_id")||!outcome.at("war_id").is_number_integer()||outcome.at("war_id")<0||
       outcome.at("war_id")>=UINT32_MAX||!outcome.contains("start_day")||!outcome.at("start_day").is_number_integer()||
       !outcome.contains("attacker_war_goal")||!outcome.at("attacker_war_goal").is_object()||
       !args.contains("invited_attacker_ids")||!args.at("invited_attacker_ids").is_array()||args.at("invited_attacker_ids").empty())return false;
    const auto& goal=outcome.at("attacker_war_goal");
    if(!goal.contains("actor_id")||goal.at("actor_id")!=country)return false;
    for(auto k:{"target_country_id","war_goal","casus_belli"})
        if(!args.contains(k)||!goal.contains(k)||args.at(k)!=goal.at(k))return false;
    return joint::matches(args,outcome);
}
// The original Execute witness is immutable. Subsequent reads can add
// votes from the bound ballot or the exact resulting war, never a new order.
inline bool updateDeclaration(J& r,const J& proof){
    const bool war=yes(proof,"war_started");
    const bool displaced=proof.value("invitation_state","")=="superseded";
    const bool vote=joint::sameVote(r,proof);
    if((proof.contains("invitation_ballot_id")&&!vote)||(!war&&!displaced&&!vote))return false;
    if(vote&&r.value("invitation_vote_state","")!="pending"&&
       r.value("invitation_vote_state","")!=proof.value("invitation_vote_state",""))return false;
    const char* phase=war?"completed":displaced?"interrupted":joint::ballotEnd(proof);
    if(!phase){
        bool changed=false;
        for(const auto& [key,value]:proof.items())if(!r.contains(key)||r.at(key)!=value){changed=true;break;}
        if(!changed)return false;
    }
    if(vote)for(auto k:{"invitation_pending_ids","invitation_expired_ids","invitation_unanswered_ids"})r.erase(k);
    r.update(fields(proof));
    if(phase){
        r.update({{"status",phase},{"operation_phase",phase},{"operation_confirmed",war},
            {"readback_confirmed",war},{"completion_confirmed",war},{"late_readback_eligible",false},{"do_not_retry",true}});
        r.erase("waiting_for");
        if(war)r.erase("readback_limit");
    }
    return true;
}
inline bool proposalComplete(const J& v){
    if(!yes(v,"proposal_exact")||!v.contains("proposal_accepted")||!v.at("proposal_accepted").is_boolean()||
       (v.contains("response_confirmed")&&!yes(v,"response_confirmed")))return false;
    if(!yes(v,"proposal_accepted"))return yes(v,"response_confirmed");
    if(v.contains("favors")&&(!yes(v,"favors_debit_confirmed")||
       v.value("favors_effect_source","")!="same_response_issuer_favors_debited"||!v.at("favors").is_number_integer()||
       v.at("favors")<1||v.at("favors")>INT32_MAX||!v.contains("favors_before")||!v.contains("favors_after")||
       !v.at("favors_before").is_number_integer()||!v.at("favors_after").is_number_integer()||
       v.at("favors_before")>UINT32_MAX||v.at("favors_after")<0||v.at("favors_before")<v.at("favors_after")||
       v.at("favors_before").get<std::int64_t>()-v.at("favors_after").get<std::int64_t>()!=v.at("favors").get<std::int64_t>()))return false;
    if(v.contains("war_id"))return yes(v,"terms_confirmed")&&yes(v,"war_end_confirmed")&&
        v.value("settlement_attribution","")=="accepted_proposal_native_war_end";
    const auto action=v.value("action_key","");
    if(action=="action_invite_adopt_ideology")return diplomaticPair(v,"effect_actor_id","effect_recipient_id",false)&&
        yes(v,"ideology_invitation_confirmed")&&v.value("effect_source","")=="same_response_sender_invitation_message";
    if(action=="action_insult"||action=="action_sow_peace"){
        if(!diplomaticPair(v,"effect_actor_id","effect_recipient_id",false))return false;
        if(action=="action_insult")return yes(v,"insult_confirmed")&&
            v.value("effect_source","")=="same_response_insult_cooldown_date"&&
            v.contains("previous_insult_hours_raw")&&v.contains("insult_hours_raw")&&
            v.at("previous_insult_hours_raw")!=v.at("insult_hours_raw");
        return yes(v,"sow_peace_effect_confirmed")&&v.contains("stacks")&&v.at("stacks").is_number_integer()&&
            v.at("stacks")>0&&v.at("stacks")<=INT32_MAX&&v.value("effect_source","")=="same_response_sow_peace_opinion_modifier"&&
            v.contains("opinion_modifier_before_raw")&&v.contains("opinion_modifier_after_raw")&&
            v.at("opinion_modifier_before_raw")!=v.at("opinion_modifier_after_raw");
    }
    if(v.contains("pre_ftl_transition_confirmed")){
        const bool enable=!action.starts_with("action_stop_");
        return yes(v,"pre_ftl_transition_confirmed")&&diplomaticPair(v,"pre_ftl_actor_id","pre_ftl_country_id",false)&&
            v.value("effect_source","")=="same_response_recipient_pre_ftl_relation"&&
            v.contains("pre_ftl_active_before")&&v.at("pre_ftl_active_before")==!enable&&
            v.contains("pre_ftl_active")&&v.at("pre_ftl_active")==enable;
    }
    if(action=="action_pledge_secret_fealty"||action=="action_propose_secret_fealty"||
       action=="action_break_secret_fealty"||action=="action_propose_to_break_secret_fealty"){
        const bool propose=action=="action_propose_secret_fealty"||action=="action_propose_to_break_secret_fealty";
        const bool active=action=="action_pledge_secret_fealty"||action=="action_propose_secret_fealty";
        return diplomaticPair(v,"pledging_country_id","beneficiary_country_id",propose)&&
            v.value("effect_source","")=="same_response_secret_fealty_bit"&&
            v.contains("secret_fealty_active")&&v.at("secret_fealty_active")==active;
    }
    if(action=="action_integrate_subject")return integrationEnded(v,true);
    if(action=="action_cancel_subject_integration")
        return diplomaticPair(v,"overlord_country_id","subject_country_id",false)&&
            v.value("effect_source","")=="same_response_subject_integration_removed"&&
            v.value("subject_integration_state","")=="cancelled"&&v.contains("subject_integration_active")&&
            v.at("subject_integration_active")==false&&v.contains("subject_integration_completed")&&
            v.at("subject_integration_completed")==false;
    if(action=="action_release_subject"||action=="action_ask_to_be_released_subject")
        return diplomaticPair(v,"overlord_country_id","subject_country_id",action=="action_ask_to_be_released_subject")&&
            v.value("effect_source","")=="same_response_bilateral_subject_link_removed"&&yes(v,"subject_release_confirmed");
    if(federationRequest(action)||action=="action_ask_to_leave_federation"||action=="action_end_federation_association_status"){
        if(!yes(v,"effect_observed")||!yes(v,"federation_change_confirmed")||!v.contains("federation_id")||
           !v.at("federation_id").is_number_integer()||v.at("federation_id")<0||v.at("federation_id")>=UINT32_MAX)return false;
        const auto op=v.value("federation_operation","");
        if(!federationRequest(action))return op==(action=="action_ask_to_leave_federation"?"leave_on_request":"end_association");
        return followupIdentity(v)&&v.value("request_followup_state","")=="accepted"&&
            op==(action=="action_ask_to_join_federation"?"join_on_request":"associate_on_request");
    }
    if(action=="action_ask_to_join_galactic_empire")
        return yes(v,"effect_observed")&&yes(v,"imperial_membership_confirmed")&&
            v.contains("community_member_country_id")&&v.contains("galactic_emperor_id")&&
            v.contains("proposal_actor_id")&&v.contains("proposal_recipient_id")&&
            v.at("community_member_country_id")==v.at("proposal_actor_id")&&
            v.at("galactic_emperor_id")==v.at("proposal_recipient_id")&&v.at("proposal_actor_id")!=v.at("proposal_recipient_id");
    if(action=="action_cancel_trade_deal")return yes(v,"effect_confirmed")&&yes(v,"deal_cancelled")&&
        v.contains("deal_id")&&v.at("deal_id").is_number_integer()&&v.at("deal_id")>=0&&v.at("deal_id")<0xffffffffu;
    if(action=="action_add_imperial_council_member"||action=="action_remove_imperial_council_member")
        return yes(v,"effect_confirmed")&&yes(v,"imperial_council_change_confirmed")&&
            v.contains("imperial_council_member")&&v.at("imperial_council_member")== (action=="action_add_imperial_council_member");
    if(action=="action_leave_federation"||(membershipBallot(action)&&action!="action_invite_to_federation"))
        return yes(v,"effect_confirmed")&&yes(v,"federation_change_confirmed")&&v.contains("federation_id")&&
            v.at("federation_id").is_number_integer()&&v.at("federation_id")>=0&&v.at("federation_id")<0xffffffffu;
    if(v.contains("federation")&&action=="action_invite_to_federation")
        return yes(v,"federation_change_confirmed")&&v.contains("member_country_ids")&&v.contains("proposal_actor_id")&&
            v.contains("proposal_recipient_id")&&v.at("member_country_ids")==J::array({v.at("proposal_actor_id"),v.at("proposal_recipient_id")})&&
            v.contains("federation_id")&&
            v.at("federation_id").is_number_integer()&&v.at("federation_id")>=0&&v.at("federation_id")<0xffffffffu;
    if(v.contains("agreement_effect_observed"))return yes(v,"agreement_effect_observed")&&
        v.contains("active_agreement_id")&&v.at("active_agreement_id").is_number_integer()&&
        v.value("agreement_effect_source","")=="same_response_active_pair_and_all_terms";
    if(v.contains("trade")||v.contains("trade_deal_registered")||v.value("action_key","")=="action_offer_trade_deal")
        return tradeComplete(v);
    return yes(v,"effect_observed");
}
inline void proposalResult(J& v){
    if(!v.contains("proposal_state"))return;
    const bool complete=proposalComplete(v);
    v["completion_confirmed"]=complete;
    if(v.value("action_key","")=="action_offer_trade_deal"&&v.contains("trade"))
        v["trade_settlement_confirmed"]=yes(v,"proposal_accepted")&&complete?J(true):J(nullptr);
    if(!complete){
        if(integrationStart(v))v.erase("completion_basis");
        return;
    }
    v["completion_basis"]=!yes(v,"proposal_accepted")?"own_decline_confirmed":
        v.contains("war_id")?"accepted_terms_and_war_end":
        v.contains("agreement_effect_observed")?"active_agreement_and_full_terms":
        v.value("action_key","")=="action_invite_to_federation"?"membership_of_both_empires_observed":
        yes(v,"pre_ftl_transition_confirmed")?"pre_ftl_relation_transition":
        yes(v,"insult_confirmed")?"same_response_insult_cooldown_date":
        yes(v,"sow_peace_effect_confirmed")?"same_response_opinion_change":
        yes(v,"ideology_invitation_confirmed")?"ideology_invitation_only":
        yes(v,"subject_release_confirmed")?"subject_independence_observed":
        v.value("action_key","")=="action_integrate_subject"?"same_integration_and_subject_removed":
        v.contains("secret_fealty_active")?(yes(v,"secret_fealty_active")?"secret_fealty_pledged":"secret_fealty_revoked"):
        v.value("action_key","")=="action_cancel_subject_integration"?"subject_integration_cancelled":
        yes(v,"deal_cancelled")?"exact_trade_deal_cancelled":
        yes(v,"imperial_membership_confirmed")?"imperial_membership_verified":
        yes(v,"imperial_council_change_confirmed")?"imperial_council_membership_verified":
        yes(v,"federation_change_confirmed")?"federation_membership_change_verified":
        v.contains("trade_deal_registered")?(yes(v,"trade_has_active_terms")?
            (yes(v,"trade_has_immediate_terms")?"immediate_transfers_and_active_terms":"active_deal_terms_verified"):
            "immediate_transfers_verified"):"bilateral_relation_observed";
}
// Bound to the DLL world, independent of transport connections. Never evict
// a receipt to make room for a second execution of a previously used id.
class Operations {
    struct Entry {std::string player,method;std::uint64_t scope;J arguments,receipt;};
    std::mutex lock;
    std::string world;
    std::map<std::string,Entry> entries;
    std::deque<std::string> ids;
    std::deque<std::string> colonyFollow;
    std::deque<std::string> fleetFollow;
    std::deque<std::string> longFollow;
    // Session-local hotjoin index. No command, grant, or active control
    // version is transferred from an earlier pairing.
    std::map<std::string,J> pairActors;
    std::string pairWorld;
    J priorIds=J::array();
    bool linkedPair{};
    const std::string* priorWorld(const Entry& entry) const {
        if(pairWorld.empty()||!yes(entry.arguments,"p0"))return nullptr;
        const auto it=entry.arguments.find("expected_world_id");
        if(it==entry.arguments.end()||!it->is_string()||*it==pairWorld)return nullptr;
        return it->get_ptr<const std::string*>();
    }
    bool visiblePair(const Entry& entry) const {
        const auto old=priorWorld(entry);
        if(!old)return true;
        const auto a=pairActors.find(*old),b=pairActors.find(pairWorld);
        return linkedPair&&a!=pairActors.end()&&b!=pairActors.end()&&a->second==b->second;
    }
    static bool observingDiplomacy(const J& r){
        if(r.value("method","")=="declare_war")
            return yes(r,"execution_verified")&&yes(r,"late_readback_eligible")&&!yes(r,"completion_confirmed")&&
                r.contains("invited_attacker_ids")&&r.value("waiting_for","")=="war_declaration";
        if(!yes(r,"execution_verified")||!yes(r,"proposal_exact")||!r.contains("proposal_id"))return false;
        if(!r.contains("proposal_state"))return yes(r,"federation_vote")&&r.value("federation_vote_state","")=="pending";
        const auto state=r.value("proposal_state","");
        if(state=="pending")return true;
        if(state!="accepted"||yes(r,"completion_confirmed")||requestEnded(r)||integrationEnded(r,false))return false;
        const auto action=r.value("action_key","");
        return action=="action_integrate_subject"||federationRequest(action)||r.contains("war_id");
    }
    static bool same(const J& a,const J& b,const char* k){
        return a.contains(k)&&!a.at(k).is_null()&&b.contains(k)&&a.at(k)==b.at(k);
    }
    static bool owns(const Entry& entry,const std::string& actor,std::uint64_t scope) {
        return scope && entry.scope ? entry.scope==scope : entry.player==actor;
    }
    J receiptFor(const Entry& entry,const std::string& actor,bool fullManifest=false) const {
        J receipt=entry.receipt;
        if(const auto old=priorWorld(entry))
            receipt.update({{"prior_pair",true},{"origin_world_id",*old},{"do_not_retry",true}});
        if(!fullManifest&&entry.method=="order_army_action")army_receipts::summary(receipt);
        if(entry.player!=actor) {
            receipt["original_player_id"]=entry.player;
            receipt["same_country_order_reobserved"]=true;
            if(entry.method=="set_domain_control"&&entry.receipt.contains("project_id"))
                receipt["same_country_project_reobserved"]=true;
            receipt["do_not_retry"]=true;
            if(entry.method=="queue_construction" || entry.arguments.value("action","")=="enact_decision")
                receipt["same_country_colony_reobserved"]=true;
            if(entry.method=="order_build_special_expansion" || receipt.value("action","")=="build_orbital_station")
                receipt["same_country_fleet_reobserved"]=true;
        }
        return receipt;
    }
    static bool terminal(const J& r) {
        auto p=r.value("operation_phase","");
        return p=="completed"||p=="rejected"||p=="failed"||p=="cancelled"||p=="war_ended"||p=="effect_observed"||p=="response_confirmed"||p=="interrupted"||p=="expired";
    }
    static bool definitelyUnposted(const J& r) {
        return r.value("operation_phase","")=="rejected"&&r.contains("submitted")&&r.at("submitted")==false;
    }
    static bool actorReplacement(const Entry& e){
        return e.player.starts_with("p0-")&&e.method=="set_research"&&yes(e.arguments,"replace_current");
    }
    static bool designMethod(const Entry& e) {
        return e.method=="create_ship_design" || e.method=="update_ship_design";
    }
    static bool compatible(const J& a,const J& b,const char* key) {
        return !a.contains(key)||a.at(key).is_null()||!b.contains(key)||b.at(key).is_null()||same(a,b,key);
    }
    static bool sameWork(const Entry& entry,const std::string& method,const J& args) {
        if(entry.method!=method)return false;
        for(const auto key:{"action","build_token","fleet_id","colony_id","planet_id","target_country_id",
            "site_id","astral_rift_id","project_id","starbase_id","base_design_id","hull_key","event_token","army_id","leader_id","megastructure_id",
            "war_id","proposal_id","area","first_contact_id","relic_key"}){
            if(!compatible(entry.arguments,args,key))return false;
        }
        return true;
    }
    static bool fullRef(const J& row,const char* key) {
        return row.contains(key)&&row.at(key).is_number_integer()&&row.at(key)>=0&&row.at(key)<0xffffffffu;
    }
    static bool anomalyTarget(const J& receipt,const J& edge){
        if(!same(receipt,edge,"anomaly_scope")||!same(receipt,edge,"ship_id")||!same(receipt,edge,"order_token"))return false;
        if(edge.at("anomaly_scope")=="planet")
            return same(receipt,edge,"planet_id")&&same(receipt,edge,"anomaly_key");
        if(edge.at("anomaly_scope")!="system"||!same(receipt,edge,"target_system_id")||
           !same(receipt,edge,"anomaly_orders")||!same(receipt,edge,"known_anomaly_count")||
           !same(receipt,edge,"unqueued_anomaly_count")||!same(receipt,edge,"anomaly_ordered_count")||
           !same(receipt,edge,"unqueued_anomaly_planet_ids")||!edge.at("anomaly_orders").is_array()||
           edge.at("anomaly_orders").empty()||edge.at("anomaly_orders").size()>100||
           !edge.contains("anomaly_finishes")||!edge.at("anomaly_finishes").is_array()||
           edge.at("anomaly_finishes").size()!=edge.value("anomaly_finished_count",UINT32_MAX))return false;
        const auto& orders=edge.at("anomaly_orders");
        std::size_t next{};
        std::uint32_t latest{};
        for(const auto& done:edge.at("anomaly_finishes")){
            if(!done.is_array()||done.size()!=3||!done[2].is_number_integer()||done[2]<0||done[2]>=UINT32_MAX)return false;
            const auto pair=J::array({done[0],done[1]});
            while(next<orders.size()&&orders[next]!=pair)++next;
            if(next==orders.size())return false;
            ++next;
            latest=std::max(latest,done[2].get<std::uint32_t>());
        }
        return edge.value("anomaly_state","")!="completed"||(edge.at("anomaly_finishes").size()==orders.size()&&
            orders.size()==edge.at("known_anomaly_count")&&edge.at("unqueued_anomaly_count")==0&&
            latest==edge.value("anomaly_finish_hours",UINT32_MAX));
    }
#include "core/operation_queue.inc"
    static bool installationProof(const J& receipt,const J& args,const J& edge){
        if(!yes(edge,"completion_confirmed")||!yes(edge,"readback_confirmed")||
           !same(args,edge,"category")||!same(args,edge,"construction_key")||
           !edge.contains("installed_key")||edge.at("installed_key")!=args.at("construction_key"))return false;
        for(auto key:{"country_id","starbase_id","queue_id","queue_item_id"})
            if(!fullRef(edge,key)||!same(receipt,edge,key))return false;
        const auto category=args.value("category","");
        if(category=="platform")return yes(edge,"delivery_confirmed")&&fullRef(edge,"ship_id")&&
            fullRef(edge,"fleet_id")&&fullRef(edge,"design_id")&&same(receipt,edge,"design_id")&&
            edge.value("completion_basis","")=="native_delivery_item_and_station_fleet";
        if((category!="upgrade"&&(category!="module"&&category!="building"))||
           (category!="upgrade"&&!same(args,edge,"slot_index")))return false;
        return yes(edge,"native_installation_confirmed")&&fullRef(edge,"installation_hours")&&
            edge.value("completion_basis","")=="original_station_queue_payload_and_same_hour_installation";
    }
    static bool regroupSelection(const J& args,const J& edge){
        const auto selected=fleet_merge::Parse(args);
        if(!selected||!edge.contains("merge_fleet_ids")||!edge.at("merge_fleet_ids").is_array()||
           edge.at("merge_fleet_ids").size()!=selected->count||!edge.contains("cancel_orders")||
           edge.at("cancel_orders")!=selected->cancel)return false;
        for(unsigned i=0;i<selected->count;++i)if(edge.at("merge_fleet_ids").at(i)!=selected->fleets[i])return false;
        return true;
    }
    static bool attackProof(const J& edge){
        if(!fullRef(edge,"country_id")||!fullRef(edge,"fleet_id")||!fullRef(edge,"target_fleet_id")||
           !fullRef(edge,"native_order_id")||edge.at("fleet_id")==edge.at("target_fleet_id")||
           !edge.contains("first_attack_attributed")||!edge.contains("battle_won"))return false;
        const auto& first=edge.at("first_attack_attributed");
        const auto& won=edge.at("battle_won");
        if(!edge.contains("battle_contact"))return !edge.contains("battle_result")&&won.is_null()&&
            !yes(edge,"battle_result_confirmed")&&(first.is_null()||(first==false&&yes(edge,"preexisting_target_contact")));
        const auto& contact=edge.at("battle_contact");
        for(auto k:{"country_id","fleet_id","target_fleet_id","native_order_id"})
            if(!same(edge,contact,k))return false;
        const auto role=contact.value("source_role","");
        const bool attacker=role=="attacker";
        if((!attacker&&role!="defender")||!yes(edge,"active_order_contact_observed")||
           !fullRef(contact,"system_id")||!fullRef(contact,"engagement_hours")||!fullRef(contact,"source_start_hours")||
           contact.at("source_start_hours")>contact.at("engagement_hours")||!fullRef(contact,"registration_fleet_id")||
           contact.at("registration_fleet_id")!=edge.at(attacker?"fleet_id":"target_fleet_id"))return false;
        if(yes(contact,"initial_engagement")){
            if(!edge.contains("preexisting_target_contact")||edge.at("preexisting_target_contact")!=false||
               contact.at("source_start_hours")!=contact.at("engagement_hours")||first!=attacker)return false;
        }else if(!first.is_null())return false;
        if(!yes(edge,"battle_result_confirmed"))return !edge.contains("battle_result")&&won.is_null();
        if(!edge.contains("battle_result")||!won.is_boolean()||!yes(edge,"readback_confirmed"))return false;
        const auto& result=edge.at("battle_result");
        return same(result,contact,"native_order_id")&&same(result,contact,"engagement_hours")&&
            fullRef(result,"result_hours")&&result.at("result_hours")>=contact.at("engagement_hours")&&
            fullRef(result,"winner_fleet_id")&&fullRef(result,"loser_fleet_id")&&
            result.at("winner_fleet_id")==edge.at(won==true?"fleet_id":"target_fleet_id")&&
            result.at("loser_fleet_id")==edge.at(won==true?"target_fleet_id":"fleet_id");
    }
    // The SP observer binding is recreated on each selection. A retained
    // native watch may publish its final edge under a newer binding of the
    // same country. Update only that original receipt, never its owner.
    static bool reobservedRegroup(const Entry& e,const J& edge,const std::string& session,
                                  const std::string& actor,std::string_view type) {
        // Delivery observers retain their native item across a local
        // release/rebind. Never infer a birth from a missing queue row
        // or a similar ship name. The owner of the ledger stays unchanged.
        if(session.starts_with("sp-")&&((type=="ship_completed"&&e.method=="build_military_ship")||
           (type=="colony_ship_completed"&&e.method=="build_colony_ship"))){
            if(!yes(edge,"delivery_confirmed")||!fullRef(edge,"ship_id")||!fullRef(edge,"fleet_id")||
               edge.value("completion_basis","")!="native_delivery_and_owned_ship_roster")return false;
            for(auto key:{"country_id","starbase_id","design_id","queue_id","queue_item_id","order_id"})
                if(!fullRef(edge,key)||!same(e.receipt,edge,key))return false;
            if((e.receipt.contains("build_token")||edge.contains("build_token"))&&!same(e.receipt,edge,"build_token"))return false;
            if(e.method=="build_colony_ship"&&(!fullRef(edge,"species_id")||!same(e.receipt,edge,"species_id")))return false;
            if(e.arguments.contains("ship_role")&&!same(e.arguments,edge,"ship_role"))return false;
            const auto prefix="observer-"+session+"-"+std::to_string(edge.at("country_id").get<std::uint32_t>())+"-";
            auto bound=[&](const std::string& id){return id.starts_with(prefix)&&id.size()>prefix.size()&&
                id.find_first_not_of("0123456789",prefix.size())==std::string::npos;};
            return bound(actor)&&bound(e.player);
        }
        if(session.starts_with("sp-")&&
           ((type.starts_with("construction_")&&e.method=="queue_construction")||
            (type.starts_with("planet_decision_")&&e.method=="set_domain_control"&&e.arguments.value("action","")=="enact_decision"))){
            if(edge.value("original_player_id","")!=e.player)return false;
            for(auto key:{"country_id","queue_id","colony_id"})
                if(!fullRef(edge,key)||!same(e.receipt,edge,key))return false;
            if(e.method=="queue_construction"){
                for(auto key:{"carrier_id","order_id","construction_key","construction_type"})
                    if(!same(e.receipt,edge,key))return false;
                for(auto key:{"old_building_id","zone_id","zone_slot_id","source_district_id","queue_item_id"})
                    if(fullRef(e.receipt,key)&&!same(e.receipt,edge,key))return false;
            }else if(!same(e.receipt,edge,"operation_id")||!same(e.receipt,edge,"queue_item_id")||
                     !same(e.arguments,edge,"decision_key"))return false;
            const auto prefix="observer-"+session+"-"+std::to_string(edge.at("country_id").get<std::uint32_t>())+"-";
            auto bound=[&](const std::string& id){return id.starts_with(prefix)&&id.size()>prefix.size()&&
                id.find_first_not_of("0123456789",prefix.size())==std::string::npos;};
            return bound(actor)&&bound(e.player);
        }
        const bool expansion=e.method=="order_build_special_expansion"&&
            (type=="waystation_completed"||type.starts_with("special_expansion_")||type=="fleet_order_cancelled")&&
            (same(e.arguments,edge,"toward_system_id")||same(e.arguments,edge,"planet_id"))&&same(e.arguments,edge,"type");
        const bool orbital=e.method=="order_build_outpost"&&e.receipt.value("action","")=="build_orbital_station"&&
            (type.starts_with("outpost_station_")||type=="fleet_order_cancelled")&&
            same(e.arguments,edge,"planet_id")&&e.arguments.contains("station_type")&&
            same(e.receipt,edge,"type")&&e.arguments.at("station_type")==edge.at("type");
        const bool outpost=e.method=="order_build_outpost"&&!e.arguments.contains("station_type")&&
            (type=="outpost_completed"||type=="outpost_interrupted"||type=="fleet_order_cancelled")&&
            same(e.receipt,edge,"primary_star_id")&&edge.value("station_class",0u)==10&&edge.value("type","")=="outpost";
        if((expansion||orbital||outpost)&&session.starts_with("sp-")&&
           fullRef(edge,"country_id")&&fullRef(edge,"native_order_id")&&same(e.receipt,edge,"native_order_id")&&
           same(e.receipt,edge,"order_id")&&same(e.receipt,edge,"ship_id")&&same(e.receipt,edge,"fleet_id")&&
           same(e.receipt,edge,"target_system_id")){
            const auto prefix="observer-"+session+"-"+std::to_string(edge.at("country_id").get<std::uint32_t>())+"-";
            auto bound=[&](const std::string& id){return id.starts_with(prefix)&&id.size()>prefix.size()&&
                id.find_first_not_of("0123456789",prefix.size())==std::string::npos;};
            return bound(actor)&&bound(e.player);
        }
        if(e.method!="order_military_action"||!type.starts_with("military_action_")||
           !session.starts_with("sp-")||!same(e.receipt,edge,"operation_id")||
           !fullRef(edge,"country_id")||!fullRef(edge,"fleet_id")||
           !same(e.arguments,edge,"fleet_id")||!same(e.arguments,edge,"action")||
           !compatible(e.receipt,edge,"country_id")||!compatible(e.receipt,edge,"native_order_id"))return false;
        if(edge.at("action")=="split_ship"){
            if(!fullRef(edge,"ship_id")||!same(e.arguments,edge,"ship_id"))return false;
        }else if(edge.at("action")=="reinforce"){
            if(!fullRef(edge,"template_id")||!same(e.receipt,edge,"template_id")||
               !same(e.receipt,edge,"reinforcement_paid_hours")||!same(e.receipt,edge,"reinforcement_queues")||
               !edge.at("reinforcement_queues").is_array()||edge.at("reinforcement_queues").empty()||
               edge.at("reinforcement_queues").size()>128||!same(e.receipt,edge,"reinforcement_item_count"))return false;
            if(yes(edge,"completion_confirmed")&&(!yes(edge,"individual_order_attribution")||!yes(edge,"delivery_confirmed")))return false;
        }else if(edge.at("action")=="template_add_one"||edge.at("action")=="template_remove_one"){
            if(!fullRef(edge,"design_id")||!same(e.arguments,edge,"design_id")||
               !fullRef(edge,"template_id")||!same(e.receipt,edge,"template_id")||
               !same(e.receipt,edge,"amount")||!same(e.receipt,edge,"stage_index")||
               !same(e.receipt,edge,"desired_before")||!compatible(e.arguments,edge,"amount")||
               !compatible(e.arguments,edge,"stage_index"))return false;
        }else if(edge.at("action")=="upgrade"){
            if(!fullRef(edge,"native_order_id")||!same(e.receipt,edge,"native_order_id")||
               !fullRef(edge,"construction_queue_id")||!same(e.arguments,edge,"construction_queue_id"))return false;
        }else if(edge.at("action")=="merge"){
            if(!regroupSelection(e.arguments,edge))return false;
        }else if(edge.at("action")!="split_template"||!fullRef(edge,"template_id")||
                 !same(e.receipt,edge,"template_id"))return false;
        const auto prefix="observer-"+session+"-"+std::to_string(edge.at("country_id").get<std::uint32_t>())+"-";
        auto belongs=[&](const std::string& id){
            return id.starts_with(prefix)&&id.size()>prefix.size()&&
                id.find_first_not_of("0123456789",prefix.size())==std::string::npos;
        };
        return belongs(e.player)&&belongs(actor);
    }
    // Movement and construction assign order numbers independently. Shipyard
    // orders share the movement sequence but do not always carry a build token.
    static bool orderDomain(std::string_view kind,std::string_view method) {
        if(kind.starts_with("construction_"))return method=="queue_construction";
        if(kind=="fleet_arrived"||kind.starts_with("fleet_move_"))return method=="order_fleet_move";
        if(kind.starts_with("survey_"))return method=="order_survey";
        if(kind.starts_with("outpost_"))return method=="order_build_outpost";
        if(kind.starts_with("colonization_"))return method=="order_colonization";
        if(kind.starts_with("special_expansion_")||kind=="waystation_completed")return method=="order_build_special_expansion";
        if(kind.starts_with("fleet_order_"))return method=="order_fleet_move"||method=="order_survey"||
            method=="order_build_outpost"||method=="order_build_special_expansion"||method=="order_colonization";
        return false;
    }
    static bool designScope(const Entry& e,const std::string& session,const std::string& actor,
                            std::uint32_t country,const J& edge,std::uint64_t scope) {
        if(!designMethod(e)||!owns(e,actor,scope)||!same(e.receipt,edge,"operation_id")||
           !edge.contains("design_name")||
           !e.arguments.contains("name")||edge.at("design_name")!=e.arguments.at("name")||
           !edge.contains("country_id")||edge.at("country_id")!=country||
           edge.value("session_id","")!=session||edge.value("player_id","")!=e.player)return false;
        if(e.arguments.contains("hull_key")){
            if(e.method!="create_ship_design"||e.arguments.contains("base_design_id")||
               e.arguments.contains("revision_mode")||e.arguments.contains("expected_version")||
               !same(e.arguments,edge,"hull_key")||edge.value("draft_source","")!="native_hull_designer"||
               !edge.contains("base_design_id")||!edge.at("base_design_id").is_null())return false;
        }else if(!same(e.arguments,edge,"base_design_id"))return false;
        if(e.arguments.contains("expected_version")&&(!edge.contains("source_version")||
           edge.at("source_version")!=e.arguments.at("expected_version")))return false;
        if(e.arguments.contains("revision_mode")&&!same(e.arguments,edge,"revision_mode"))return false;
        return !(e.method=="create_ship_design"&&edge.value("revision_mode","")=="native_replace");
    }
public:
    void bind(const std::string& session) {
        std::lock_guard guard(lock);
        if(world!=session){
            world=session;entries.clear();ids.clear();colonyFollow.clear();fleetFollow.clear();longFollow.clear();
            pairActors.clear();pairWorld.clear();priorIds.clear();linkedPair=false;
        }
    }
    void pairContext(const std::string& session,const std::string& run,std::uint64_t hostUser,
                     std::uint64_t peerUser,const J& frame,bool linked){
        std::lock_guard guard(lock);
        if(world!=session||session.empty())return;
        linkedPair=linked;
        if(pairWorld!=run){pairWorld=run;priorIds.clear();}
        if(!linked||pairActors.contains(run))return;
        J actors=J::array({hostUser,peerUser,frame.at("ids")});
        for(unsigned i=4;i<10;++i)actors.push_back(frame.at("turn").at(i));
        pairActors.emplace(run,std::move(actors));
        for(const auto& id:ids){
            const auto& entry=entries.at(id);
            if(priorWorld(entry)&&visiblePair(entry)&&yes(entry.receipt,"execution_verified"))
                priorIds.push_back(id);
            if(priorIds.size()==16)break;
        }
    }
    void priorPairIds(J& data){
        std::lock_guard guard(lock);
        if(linkedPair&&!priorIds.empty())data["prior_pair_operation_ids"]=priorIds;
    }
    // Recover the original operation without advancing delivery or accepting
    // a new option. The live site roster, never the journal, defines visibility.
    void linkSpyChoice(J& page,const std::string& actor,std::uint32_t country){
        const auto& keys=choice_receipt::spy;
        if(actor.empty()||!keys.target(page)||!fullRef(page,"event_instance_id"))return;
        std::lock_guard guard(lock);
        for(const auto& key:ids){
            const auto& entry=entries.at(key);
            const auto& args=entry.arguments;
            if(entry.method!="resolve_event"||!owns(entry,actor,0)||!yes(args,"p0")||!visiblePair(entry)||
               args.value(keys.stage,"")!="archive"||!keys.same(page,args)||!same(args,page,"event_instance_id")||
               !fullRef(args,"option_index")||args.value("country_id",UINT32_MAX)!=country||
               definitelyUnposted(entry.receipt))continue;
            page.update({{"archive_operation_id",key},{"archived_option_index",args.at("option_index")},
                {keys.confirmed,yes(entry.receipt,keys.confirmed)},{"selection_available",false},
                {"selection_kind","original_operation_only"}});
            break;
        }
    }
    void linkSiteChoices(J& page,const std::string& actor,std::uint64_t scope,bool paired) {
        const bool rift=page.contains("astral_rifts");
        const char* collection=rift?"astral_rifts":"archaeological_sites";
        const char* targetKey=rift?"astral_rift_id":"site_id";
        if(!page.is_object()||!page.contains(collection)||!page.at(collection).is_array()||
           !fullRef(page,"country_id")||actor.empty())return;
        using Identity=std::pair<std::uint32_t,std::uint32_t>;
        std::map<Identity,J*> visible;
        for(auto& site:page.at(collection)){
            if(!fullRef(site,targetKey)||!site.contains("pending_choices")||!site.at("pending_choices").is_array())continue;
            for(auto& option:site.at("pending_choices")){
                if(!fullRef(option,"event_instance_id"))continue;
                const Identity key{site.at(targetKey).get<std::uint32_t>(),option.at("event_instance_id").get<std::uint32_t>()};
                auto [it,unique]=visible.emplace(key,&option);
                if(!unique)it->second=nullptr;
            }
        }
        if(visible.empty())return;
        std::lock_guard guard(lock);
        for(const auto& id:ids){
            const auto& entry=entries.at(id);
            const auto& args=entry.arguments;
            if(entry.method!="resolve_event"||!owns(entry,actor,scope)||yes(args,"p0")!=paired||!visiblePair(entry)||
               !fullRef(args,targetKey)||!fullRef(args,"event_instance_id")||!fullRef(args,"option_index")||
               (paired&&(!same(args,page,"country_id")||args.value("site_stage","")!="archive"))||
               definitelyUnposted(entry.receipt))continue;
            const auto target=visible.find({args.at(targetKey).get<std::uint32_t>(),args.at("event_instance_id").get<std::uint32_t>()});
            if(target==visible.end()||!target->second)continue;
            auto& choice=*target->second;
            choice.update({{"archive_operation_id",id},{"original_option_index",args.at("option_index")},
                {"site_archive_confirmed",yes(entry.receipt,"site_archive_confirmed")},
                {"selection_kind","original_operation_only"},{"selection_available",false}});
            if(!paired)choice["site_selection_can_continue"]=yes(entry.receipt,"site_selection_can_continue")&&
                entry.receipt.contains("site_selection_submitted")&&entry.receipt.at("site_selection_submitted")==false;
            visible.erase(target);
            if(visible.empty())break;
        }
    }
    std::optional<J> previous(const std::string& id,const std::string& actor,const std::string& method,const J& args,
                              std::uint64_t scope=0) {
        std::lock_guard guard(lock);
        auto i=entries.find(id);
        if(i==entries.end())return {};
        const auto& e=i->second;
        if(!owns(e,actor,scope) || !visiblePair(e) || e.method!=method || e.arguments!=args)
            return J{{"operation_id",id},{"status","invalid_request"},{"reason","operation_id_conflict"},{"do_not_retry",true}};
        auto r=receiptFor(e,actor);r["deduplicated"]=true;r["do_not_retry"]=true;return r;
    }
    struct SiteArchiveStamp {
        std::string hold;
        std::uint32_t source{UINT32_MAX},sequence{},step{},hours{},definition{UINT32_MAX};
    };
    std::optional<J> begin(const std::string& id,const std::string& actor,const std::string& method,const J& args,
                            bool controlRelease=false,std::uint64_t scope=0,unsigned control=UINT32_MAX,
                            SiteArchiveStamp* siteArchive=nullptr) {
        std::lock_guard guard(lock);
        auto reject=[&](const char* why)->std::optional<J>{return J{{"operation_id",id},{"status","invalid_request"},
            {"reason",why},{"operation_phase","rejected"},{"do_not_retry",true}};};
        if(id.empty()||world.empty()||actor.empty()||!token(id))return reject("invalid_operation_scope");
        const auto& choice=choice_receipt::schema(args);
        if(auto it=entries.find(id);it!=entries.end()){
            auto& e=it->second;
            if(!owns(e,actor,scope)||!visiblePair(e)||e.method!=method||e.arguments!=args)return reject("operation_id_conflict");
            if(method=="resolve_event"&&!yes(args,"p0")&&choice.target(args)&&yes(e.receipt,choice.confirmed)&&
                yes(e.receipt,choice.resume)&&e.receipt.contains(choice.submitted)&&
                e.receipt.at(choice.submitted)==false)return {};
            auto r=receiptFor(e,actor);r["deduplicated"]=true;r["do_not_retry"]=true;return r;
        }
        const bool selectSite=method=="resolve_event"&&yes(args,"p0")&&args.value(choice.stage,"")=="select";
        if(selectSite){
            if(!choice.target(args))return reject("invalid_archived_event_target");
            if(!siteArchive||siteArchive->hold.empty()||siteArchive->source==UINT32_MAX||!args.contains("archive_operation_id")||!token(args.at("archive_operation_id"))||control==UINT32_MAX)
                return reject(choice.spy?"spy_selection_requires_archive_receipt":"site_selection_requires_archive_receipt");
            const auto parent=entries.find(args.at("archive_operation_id").get_ref<const std::string&>());
            if(parent==entries.end()||!owns(parent->second,actor,scope)||!visiblePair(parent->second)||parent->second.method!=method)
                return reject(choice.spy?"spy_archive_receipt_missing":"site_archive_receipt_missing");
            const auto& archive=parent->second.receipt;
            if(archive.value("execution_stage","")!=choice.archiveExecution||!yes(archive,choice.confirmed)||
               !yes(archive,"execution_verified")||!fullRef(archive,"sequence")||archive.at("sequence")==0||
               archive.value("control_version",UINT32_MAX)!=control||
               archive.value(choice.hold,"")!=siteArchive->hold||
               !fullRef(archive,"source")||archive.at("source")!=siteArchive->source||
               !fullRef(archive,choice.archiveStep)||!fullRef(archive,choice.archiveHours)||
               !fullRef(archive,"event_definition")||
               !same(parent->second.arguments,args,"expected_world_id")||!same(archive,args,"country_id")||
               !choice.same(archive,args)||!same(archive,args,"event_instance_id")||!same(archive,args,"option_index"))
                return reject(choice.spy?"spy_archive_receipt_mismatch":"site_archive_receipt_mismatch");
            siteArchive->sequence=archive.at("sequence").get<unsigned>();
            siteArchive->step=archive.at(choice.archiveStep).get<unsigned>();
            siteArchive->hours=archive.at(choice.archiveHours).get<unsigned>();
            siteArchive->definition=archive.at("event_definition").get<unsigned>();
        }
        // Releasing control posts no business order and must remain possible
        // with a full or uncertain ledger. The caller validates the Hold.
        if(!controlRelease)for(auto& [other,e]:entries) if(owns(e,actor,scope)&&visiblePair(e)){
            if(selectSite&&e.method==method&&e.arguments.value(choice.stage,"")=="select"&&
               same(e.arguments,args,"archive_operation_id")&&!definitelyUnposted(e.receipt)){
                auto r=receiptFor(e,actor);
                r["deduplicated"]=true;r["do_not_retry"]=true;return r;
            }
            if(method=="resolve_event"&&yes(args,"p0")&&args.value(choice.stage,"")=="archive"&&e.method==method&&
               e.arguments.value(choice.stage,"")=="archive"&&choice.same(e.arguments,args)&&
               same(e.arguments,args,"event_instance_id")&&!definitelyUnposted(e.receipt)){
                if(!same(e.arguments,args,"option_index"))return reject(choice.spy?"original_spy_archive_intent_required":"original_site_archive_intent_required");
                auto r=receiptFor(e,actor);
                r["deduplicated"]=true;r["do_not_retry"]=true;return r;
            }
            if(e.method==method&&same(e.arguments,args,"build_token")&&e.receipt.at("operation_phase")!="rejected"){
                if(e.arguments!=args)return reject("build_token_conflict");
                // Returning the first receipt avoids two outstanding operation
                // ids claiming the same queue item and blocking its delivery.
                auto r=receiptFor(e,actor);r["deduplicated"]=true;r["do_not_retry"]=true;return r;
            }
            if(terminal(e.receipt))continue;
            // A P0 release never submits a business order. An uncertain business
            // outcome must not prevent handing the AI back to the game.
            if(actor.starts_with("p0-")&&(method=="release_construction_control"||method=="release_research_control"))continue;
            const bool unknown=e.receipt.at("operation_phase")=="outcome_unknown";
            // New operation IDs can intentionally append another legal level
            // of the same district. The original ID remains idempotent, and
            // unresolved submissions still take the reconciliation path.
            if(!unknown&&actor.starts_with("p0-")&&method=="queue_construction"&&e.method==method&&
               yes(e.receipt,"queue_item_confirmed")&&yes(e.receipt,"execution_verified")&&
               yes(e.receipt,"queued_effect_verified"))continue;
            // A tokenless request cannot borrow a pending tokened receipt.
            // Doing so would create two operations claiming one delivery,
            // even if the shipyard correctly enqueued only once.
            if(!unknown && method==e.method && (method=="build_colony_ship"||method=="build_military_ship") &&
               !args.contains("build_token") && e.arguments.contains("build_token")){
                auto plain=e.arguments;
                plain.erase("build_token");
                if(plain==args)return reject("pending_ship_build_requires_original_token");
            }
            const bool peace=method=="offer_peace" && method==e.method && same(e.arguments,args,"war_id");
            const bool identical=method==e.method && e.arguments==args && !args.contains("build_token");
            if((unknown && sameWork(e,method,args)) || peace || identical){
                auto r=receiptFor(e,actor);r["status"]=unknown?"outcome_unknown":"operation_pending";
                r["reason"]="reconcile_original_operation";r["do_not_retry"]=true;return r;
            }
        }
        if(entries.size()>=16384&&!controlRelease)return reject("operation_capacity_reached");
        entries.emplace(id,Entry{actor,method,scope,args,{{"operation_id",id},{"method",method},{"status","outcome_unknown"},
            {"operation_phase","outcome_unknown"},{"do_not_retry",true}}});
        ids.push_front(id);return {};
    }
    void finish(const std::string& id,const std::string& status,J& data,const J* templateLinks=nullptr) {
        std::lock_guard guard(lock);
        auto it=entries.find(id); if(it==entries.end())return;
        auto& e=it->second;
        const auto& priorChoice=choice_receipt::schema(e.arguments);
        if(e.method=="resolve_event"&&priorChoice.target(e.arguments)&&yes(e.receipt,priorChoice.resume)&&
            status=="unavailable_action"&&data.value("reason","")=="full_strategy_required"){
            data.update({{"operation_id",id},{"operation_phase",e.receipt.at("operation_phase")},
                {priorChoice.confirmed,true},{priorChoice.submitted,false},{priorChoice.resume,true}});
            return;
        }
        const bool unknown=status=="outcome_unknown"||status=="error"||status=="timeout"||
            (data.contains("submitted")&&data.at("submitted").is_null());
        const bool positive=status=="ok"||status=="pending"||status=="submitted"||status=="queued"||
            status=="construction_pending"||status=="waiting_for_native_decision"||status=="claimed_by_track"||
            status=="preference_queued"||status=="replacement_queued"||status=="waiting_for_selection"||
            status=="already_researching"||status=="completed"||yes(data,"submitted");
        const bool lost=yes(data,"loss_confirmed")||(data.contains("outcome")&&data.at("outcome")=="army_lost");
        const bool replacement=actorReplacement(e);
        const bool stages=!replacement||(data.contains("cancel_stage")&&data.contains("selection_stage")&&
            yes(data.at("cancel_stage"),"cancellation_confirmed")&&yes(data.at("selection_stage"),"selection_confirmed")&&
            yes(data.at("cancel_stage"),"execution_verified")&&yes(data.at("selection_stage"),"execution_verified"));
        if(!stages)data["readback_confirmed"]=false;
        const bool pendingConversion=e.method=="set_domain_control"&&
            (e.arguments.value("action","")=="apply_species_template"||e.arguments.value("action","")=="begin_uplifting")&&
            yes(data,"project_created")&&!yes(data,"completion_confirmed");
        proposalResult(data);
        const bool proposalPending=data.contains("proposal_state")&&!yes(data,"completion_confirmed");
        const bool done=!proposalPending&&!pendingConversion&&stages && positive && !lost && (yes(data,"completion_confirmed")||yes(data,"delivery_confirmed")||
            yes(data,"selection_confirmed")||yes(data,"readback_confirmed")||status=="completed"||status=="already_researching");
        const bool accepted=yes(data,"native_confirmed")||yes(data,"accepted")||yes(data,"response_submitted")||yes(data,"delivery_observer")||yes(data,"native_accepted")||status=="queued";
        const auto proposal=yes(data,"proposal_exact")?data.value("proposal_state",""):"";
        const bool answered=proposal=="accepted"||proposal=="rejected";
        const bool incoming=e.method=="respond_diplomatic_offer";
        const bool confirmed=(done&&!unknown)||(answered&&(incoming?yes(data,"response_confirmed"):
            proposal=="accepted"&&e.method!="offer_peace"));
        const bool projectFailed=e.method=="set_domain_control"&&e.arguments.value("action","")=="start_special_project"&&
            data.value("project_state","")=="failed"&&status=="failed"&&yes(data,"submitted");
        const auto phase=projectFailed?"failed":invitationBallotClosed(data)?(proposal=="ballot_failed"?"failed":"expired"):replacement&&yes(data,"partial_execution")?"failed":proposal=="expired"?"expired":incoming&&answered?(yes(data,"response_confirmed")?"response_confirmed":"failed"):
            proposal=="rejected"?"rejected":proposal=="accepted"?(e.method=="offer_peace"?"accepted":"response_confirmed"):lost?"failed":!pendingConversion&&yes(data,"effect_observed")?"effect_observed":
            yes(data,"response_confirmed")?"response_confirmed":unknown?"outcome_unknown":done?"completed":!positive?"rejected":accepted?"accepted":
            yes(data,"submitted")||status=="submitted"?"submitted":"requested";
        data["operation_id"]=id;data["operation_phase"]=phase;
        if(const auto integrated=proposalFollowPhase(data)){
            data["operation_phase"]=integrated;
            data["readback_confirmed"]=yes(data,"completion_confirmed");
            data["do_not_retry"]=true;
        }
        data["operation_confirmed"]=confirmed;
        if(unknown)data["do_not_retry"]=true;
        // A synchronous native action can publish an edge before Business returns.
        if(terminal(e.receipt)){
            data["operation_phase"]=e.receipt.at("operation_phase");
            data["operation_confirmed"]=yes(e.receipt,"operation_confirmed");data["do_not_retry"]=true;return;
        }
        e.receipt=fields(e.arguments);e.receipt.update(fields(data));
        e.receipt.update({{"status",status},{"method",e.method},{"operation_id",id},{"operation_phase",data.at("operation_phase")},
            {"operation_confirmed",confirmed}});
        if(e.player.starts_with("p0-")&&e.method=="set_domain_control"&&yes(e.receipt,"execution_verified")&&
           yes(e.receipt,"dual_project_observed")&&fullRef(e.receipt,"project_id")&&!terminal(e.receipt))
            longFollow.push_back(id);
        else if(e.player.starts_with("p0-")&&observingDiplomacy(e.receipt))
            longFollow.push_back(id);
        if(e.player.starts_with("p0-")&&yes(e.receipt,"execution_verified")&&
           (yes(e.receipt,"dual_construction_queue")||yes(e.receipt,"dual_move_queue")||yes(e.receipt,"dual_survey_queue")||
            yes(e.receipt,"dual_collect_queue")||yes(e.receipt,"dual_navigation_queue")||yes(e.receipt,"dual_anomaly_queue"))){
            fleetFollow.push_back(id);
            if(fleetFollow.size()>320)fleetFollow.pop_front();
        }
        if(e.player.starts_with("p0-")&&yes(e.receipt,"execution_verified")&&
           ((yes(e.receipt,"queued_effect_verified")&&(e.method=="queue_construction"||
             (e.method=="set_domain_control"&&e.arguments.value("action","")=="enact_decision")))||
            (e.method=="set_domain_control"&&e.arguments.value("action","")=="start_terraforming"&&yes(e.receipt,"terraforming_started")))){
            colonyFollow.push_back(id);
            // Match the two live native history rings. Receipts themselves
            // are retained for the entire world, including unresolved ones.
            if(colonyFollow.size()>128)colonyFollow.pop_front();
        }
        if(e.player.starts_with("p0-")&&e.method=="set_domain_control"&&e.arguments.value("action","")=="cancel_queue"&&
           confirmed&&yes(data,"execution_verified")&&yes(data,"cancellation_confirmed")&&!yes(data,"queue_delivery_conflict")){
            if(yes(data,"reinforcement_cancellation"))pairTemplateCancellation(id,e,data,templateLinks);
            else pairQueueCancellation(id,e,data);
        }
        if(e.player.starts_with("p0-")&&e.method=="order_military_action"&&e.arguments.value("action","")=="template_remove_one"&&
           confirmed&&yes(data,"execution_verified")&&yes(data,"cancellation_confirmed")&&yes(data,"template_paid_rows_removed"))
            pairTemplateCancellation(id,e,data,templateLinks);
        if(e.method=="order_army_action"&&!e.player.starts_with("p0-"))
            army_receipts::summary(data);
        if(e.method=="offer_peace") {
            if(!e.receipt.contains("proposal_accepted"))e.receipt["proposal_accepted"]=nullptr;
            if(!e.receipt.contains("terms_confirmed"))e.receipt["terms_confirmed"]=nullptr;
            if(!e.receipt.contains("war_end_confirmed"))e.receipt["war_end_confirmed"]=false;
        }
    }
    // The design ledger retains the native result until we acknowledge this
    // exact world, binding, operation and source. nullopt means keep pending;
    // false acknowledges an identical terminal receipt without publishing it.
    std::optional<bool> acceptDesign(const std::string& session,const std::string& actor,
                                     std::uint32_t country,const J& edge,std::uint64_t scope=0) {
        std::lock_guard guard(lock);
        if(world!=session||world.empty()||!edge.contains("operation_id")||!token(edge.at("operation_id")))return {};
        const auto it=entries.find(edge.at("operation_id").get_ref<const std::string&>());
        if(it==entries.end()||!designScope(it->second,session,actor,country,edge,scope))return {};
        auto& e=it->second;
        auto& r=e.receipt;
        const bool edit=e.arguments.value("revision_mode","")=="native_component_edit";
        const auto& args=e.arguments;
        const auto editMatches=[&](){
            if(!args.contains("slots")||!args.at("slots").is_array()||!edge.contains("component_changes")||
               !edge.at("component_changes").is_array()||!edge.contains("changed_component_count"))return false;
            const auto& changes=edge.at("component_changes");
            if(changes.empty()||changes.size()>128||changes.size()!=args.at("slots").size()||
               edge.at("changed_component_count")!=changes.size())return false;
            const auto& first=changes[0];
            for(auto k:{"before_component_key","after_component_key"})if(!same(edge,first,k))return false;
            if(!edge.contains("edit_section_index")||!first.contains("section_index")||
               edge.at("edit_section_index")!=first.at("section_index")||!edge.contains("edit_slot_index")||
               !first.contains("slot_index")||edge.at("edit_slot_index")!=first.at("slot_index"))return false;
            std::map<std::pair<std::uint32_t,std::uint32_t>,std::string> pending;
            for(const auto& row:changes){
                if(!fullRef(row,"section_index")||!fullRef(row,"slot_index")||
                   !row.contains("before_component_key")||!row.at("before_component_key").is_string()||
                   !row.contains("after_component_key")||!row.at("after_component_key").is_string()||
                   row.at("before_component_key")==row.at("after_component_key")||
                   !pending.emplace(std::pair{row.at("section_index").get<std::uint32_t>(),row.at("slot_index").get<std::uint32_t>()},
                       row.at("after_component_key").get<std::string>()).second)return false;
            }
            for(const auto& slot:args.at("slots")){
                if(!fullRef(slot,"section_index")||!fullRef(slot,"slot_index")||!slot.contains("component_key"))return false;
                auto i=pending.find({slot.at("section_index").get<std::uint32_t>(),slot.at("slot_index").get<std::uint32_t>()});
                if(i==pending.end()||slot.at("component_key")!=i->second)return false;
                pending.erase(i);
            }
            return pending.empty();
        };
        const bool identity=edit?
            (e.method=="update_ship_design"&&yes(edge,"native_in_place")&&yes(edge,"source_id_retained")&&
            yes(edge,"source_unreferenced")&&yes(edge,"shipyard_quote_confirmed")&&yes(edge,"shipyard_references_preserved")&&
            same(args,edge,"quote_starbase_id")&&edge.contains("design_id")&&edge.at("design_id")==edge.at("base_design_id")&&
            edge.contains("old_design_id")&&edge.at("old_design_id")==edge.at("design_id")&&
            edge.contains("new_design_id")&&edge.at("new_design_id").is_null()&&
            editMatches()):
            (edge.value("revision_mode","")!="native_component_edit"&&!yes(edge,"native_in_place")&&
            edge.contains("design_id")&&edge.contains("base_design_id")&&
            (args.contains("hull_key")?edge.at("base_design_id").is_null():
                edge.at("design_id")!=edge.at("base_design_id"))&&
            edge.contains("new_design_id")&&edge.at("design_id")==edge.at("new_design_id"));
        const bool done=edge.value("event","")=="design_commit_completed"&&
            edge.value("reconciliation_result","")=="executed"&&yes(edge,"native_call_returned")&&
            yes(edge,"readback_confirmed")&&yes(edge,"completion_confirmed")&&
            yes(edge,"submitted")&&!yes(edge,"partial_execution")&&fullRef(edge,"design_id")&&identity;
        const bool negative=edge.value("event","")=="design_commit_failed"&&
            edge.value("reconciliation_result","")=="not_executed"&&yes(edge,"no_execution_confirmed")&&
            edge.value("execution_stage","")=="not_submitted"&&edge.contains("submitted")&&
            edge.at("submitted")==false&&!yes(edge,"native_call_returned")&&!yes(edge,"partial_execution");
        if(!done&&!negative)return {};
        const char* phase=done?"completed":"rejected";
        if(terminal(r)) {
            if(r.at("operation_phase")!=phase||!same(r,edge,"reconciliation_result")||
               (done?!same(r,edge,"design_id"):!yes(r,"no_execution_confirmed")))return {};
            r["design_receipt_delivered"]=true;
            return false;
        }
        // Prepare the complete receipt before replacing the old unknown.
        // A failed allocation or projection must leave the retry lock intact.
        auto next=fields(e.arguments);
        next.update(r);
        if(r.contains("reason"))next["prior_unknown_reason"]=r.at("reason");
        next.update(fields(edge));
        next.update({{"last_event",edge.at("event")},{"last_readback",fields(edge)},{"status",phase},
                     {"operation_phase",phase},{"operation_confirmed",done},{"do_not_retry",true},
                     {"recovered_from_unknown",true},{"design_receipt_delivered",true}});
        r.swap(next);
        return true;
    }
    template<class Observe,class Events>
    void refreshInvitations(const std::string& session,const std::string& actor,const std::string& date,
                            Events& events,Observe&& observe){
        if(actor.starts_with("p0-"))return;
        std::lock_guard guard(lock);
        if(world!=session)return;
        for(auto& [id,e]:entries){
            auto& r=e.receipt;
            if(e.method!="declare_war"||e.player!=actor||terminal(r)||r.value("invitation_vote_state","")!="pending")continue;
            J proof=J::object();
            if(!observe(e.arguments,r,proof)||!joint::sameVote(r,proof)||!updateDeclaration(r,proof))continue;
            proof.update({{"event","war_invitation_updated"},{"game_date",date},{"operation_id",id},
                {"operation_phase",r.at("operation_phase")},{"target_country_id",e.arguments.at("target_country_id")}});
            events.push_back(std::move(proof));
        }
    }
    void event(const std::string& session,const std::string& actor,J& edge,std::uint64_t scope=0) {
        const auto type=edge.value("event","");
        // This is a condensed location notification. Only the garrison
        // result or its exact follow-up can advance the operation itself.
        if(type=="army_batch_embarked"||type=="war_invitation_updated")return;
        if(type=="design_commit_completed"||type=="design_commit_failed") {
            if(edge.contains("country_id")&&edge.at("country_id").is_number_integer())
                acceptDesign(session,actor,edge.at("country_id").get<std::uint32_t>(),edge,scope);
            return;
        }
        std::lock_guard guard(lock);
        if(world!=session)return;
        Entry* match=nullptr;
        for(auto& [_,e]:entries){
            const bool exact=same(e.receipt,edge,"operation_id");
            if(scope&&e.scope&&scope!=e.scope)continue;
            if(actor!=e.player){
                if(e.scope&&scope!=e.scope)continue;
                // These watchers carry the original operation and native object
                // identity through a fresh binding of the same country object.
                const bool watched=scope && e.scope==scope && exact &&
                    (type.starts_with("special_project_")||type.starts_with("species_project_")||type.starts_with("terraforming_")||type.starts_with("excavation_")||
                     type.starts_with("anomaly_research_")||type.starts_with("collect_data_")||type.starts_with("navigation_")||type.starts_with("megastructure_upgrade_")||
                     type.starts_with("megastructure_dismantle_")||
                     type.starts_with("starbase_construction_")||type.starts_with("starbase_platform_upgrade_")||
                     type=="army_disband_completed"||type.starts_with("army_action_embark_all_"));
                const bool design=scope&&scope==e.scope&&exact&&type=="design_commit_outcome_unknown";
                const bool research=scope&&scope==e.scope&&exact&&e.method=="set_research"&&
                    type.starts_with("research_")&&same(e.arguments,edge,"area")&&compatible(e.receipt,edge,"tech_key");
                const bool transit=scope&&scope==e.scope&&orderDomain(type,e.method)&&
                    (e.method=="order_fleet_move"||e.method=="order_survey"||e.method=="order_colonization")&&
                    same(e.receipt,edge,"country_id")&&same(e.receipt,edge,"order_id")&&
                    same(e.receipt,edge,"fleet_id")&&same(e.receipt,edge,"target_system_id")&&
                    compatible(e.receipt,edge,"planet_id")&&compatible(e.receipt,edge,"ship_id");
                if(!watched&&!design&&!research&&!transit&&!reobservedRegroup(e,edge,session,actor,type))continue;
            }
            if(designMethod(e)||type=="design_commit_outcome_unknown") {
                if(type!="design_commit_outcome_unknown"||!exact||!edge.contains("country_id")||
                   !edge.at("country_id").is_number_integer()||
                   !designScope(e,session,actor,edge.at("country_id").get<std::uint32_t>(),edge,scope))continue;
            }
            const bool supplemental=exact && (type=="peace_settlement_readback"||type=="diplomatic_proposal_resolution"||
                type=="diplomatic_effect_observed"||type=="research_replacement_readback");
            if(terminal(e.receipt) && !supplemental)continue;
            auto& r=e.receipt;
            if(type=="diplomatic_proposal_resolution"){
                if(!exact||(e.method!="respond_diplomatic_offer"&&e.method!="propose_diplomatic_action"&&e.method!="offer_peace"))continue;
                if(yes(edge,"proposal_exact")&&(!sameTrade(r,edge)||!sameFollowup(r,edge)||
                   (r.contains("proposal_id")&&!same(r,edge,"proposal_id"))||
                   (r.contains("proposal_actor_id")&&!same(r,edge,"proposal_actor_id"))||
                   (r.contains("proposal_recipient_id")&&!same(r,edge,"proposal_recipient_id"))||
                   (r.contains("agreement_terms")&&!same(r,edge,"agreement_terms"))))continue;
            }
            if(type.starts_with("starbase_platform_upgrade_")&&(!exact||e.method!="set_domain_control"||
                e.arguments.value("action","")!="starbase_upgrade_platforms"||!same(r,edge,"queue_id")||
                !same(r,edge,"starbase_id")))continue;
            if(type.starts_with("starbase_construction_")&&(!exact||e.method!="set_domain_control"||
                e.arguments.value("action","")!="starbase_construction"||!same(r,edge,"queue_id")||
                !same(r,edge,"queue_item_id")||!same(r,edge,"starbase_id")||!same(e.arguments,edge,"category")||
                !same(e.arguments,edge,"construction_key")||!compatible(e.arguments,edge,"slot_index")))continue;
            if(type=="starbase_construction_completed"&&!installationProof(r,e.arguments,edge))continue;
            if(type=="starbase_construction_cancelled"&&(!yes(edge,"cancellation_confirmed")||
               !same(r,edge,"country_id")||!edge.contains("cancel_operation_id")||!token(edge.at("cancel_operation_id"))))continue;
            if(type.starts_with("planet_decision_")&&(!exact||e.method!="set_domain_control"||
                e.arguments.value("action","")!="enact_decision"||!same(r,edge,"queue_id")||
                !same(r,edge,"queue_item_id")||!same(r,edge,"colony_id")||!same(e.arguments,edge,"decision_key")||
                !same(r,edge,"carrier_id")||!same(r,edge,"carrier_type")||
                (type=="planet_decision_completed"&&(!yes(edge,"decision_effect_returned")||
                    edge.value("completion_basis","")!="native_decision_effect_returned"))||
                (type=="planet_decision_cancelled"&&(!yes(edge,"cancellation_confirmed")||
                    !edge.contains("cancel_operation_id")||!token(edge.at("cancel_operation_id"))))))continue;
            if(type.starts_with("excavation_")&&(!exact||e.method!="order_survey"||
                e.arguments.value("action","")!="excavate_site"||!same(e.arguments,edge,"site_id")||
                !same(r,edge,"native_order_id")||!same(e.arguments,edge,"fleet_id")||
                !compatible(r,edge,"country_id")))continue;
            if(type=="outpost_completed"&&(e.method!="order_build_outpost"||e.arguments.contains("station_type")||
               !same(e.arguments,edge,"target_system_id")||!same(r,edge,"fleet_id")||!same(r,edge,"ship_id")||
               !same(r,edge,"order_id")||!compatible(r,edge,"native_order_id")||!fullRef(edge,"native_order_id")||
               !fullRef(edge,"starbase_id")||!fullRef(edge,"primary_star_id")||!same(r,edge,"primary_star_id")||
               edge.value("station_class",0u)!=10||edge.value("entity_kind","")!="starbase"||
               !yes(edge,"order_completion_confirmed")||!yes(edge,"builder_attribution_confirmed")||
               (!yes(edge,"charge_confirmed")&&!yes(edge,"zero_cost_confirmed"))||
               !edge.contains("owned_entity_id")||edge.at("starbase_id")!=edge.at("owned_entity_id")))continue;
            if(type.starts_with("anomaly_research_")&&(!exact||e.method!="order_survey"||!scope||scope!=e.scope||
                e.arguments.value("action","")!="research_anomaly"||!same(e.arguments,edge,"fleet_id")||
                !same(e.arguments,edge,e.arguments.contains("planet_id")?"planet_id":"target_system_id")||
                !same(r,edge,"country_id")||!anomalyTarget(r,edge)||
                !same(r,edge,"ship_id")||!same(r,edge,"native_order_id")||!same(r,edge,"native_order_ids")||
                !same(r,edge,"preceding_order_ids")||!same(r,edge,"queue_mode")||
                (edge.value("anomaly_state","")=="completed"&&(!yes(edge,"anomaly_finish_returned")||
                    !yes(edge,"anomaly_cleared")||!yes(edge,"completion_confirmed")||!fullRef(edge,"anomaly_finish_hours")))))continue;
            if(type.starts_with("collect_data_")&&(!exact||e.method!="order_survey"||
                e.arguments.value("action","")!="collect_data"||!same(e.arguments,edge,"fleet_id")||
                !same(r,edge,"collect_data_orders")||!same(r,edge,"native_order_ids")||!same(r,edge,"collect_data_locations")||
                (e.arguments.contains("project_id")?!same(e.arguments,edge,"project_id"):
                    !same(e.arguments,edge,"target_system_id"))||!compatible(r,edge,"country_id")))continue;
            if(type.starts_with("navigation_")&&(!exact||e.method!="order_fleet_move"||!same(e.arguments,edge,"action")||
                !same(e.arguments,edge,"fleet_id")||!compatible(r,edge,"country_id")||!compatible(r,edge,"native_order_id")||
                !compatible(r,edge,"native_order_ids")||!compatible(r,edge,"preceding_order_ids")||
                !compatible(r,edge,"destination_bypass_id")||
                (e.arguments.contains("planet_id")?!same(e.arguments,edge,"planet_id"):!same(e.arguments,edge,"bypass_id"))||
                (e.arguments.contains("target_system_id")&&!same(e.arguments,edge,"target_system_id"))))continue;
            if(type.starts_with("species_project_")){
                if(!exact||e.method!="set_domain_control"||!same(r,edge,"project_id")||
                   !same(r,edge,"country_id")||!same(e.arguments,edge,"species_id"))continue;
                if(e.arguments.value("action","")=="begin_uplifting"){
                    if(!same(e.arguments,edge,"action")||!yes(r,"uplift_target_confirmed")||!yes(edge,"uplift_target_confirmed")||
                       (type=="species_project_completed"&&(!yes(edge,"uplift_confirmed")||!yes(edge,"completion_confirmed"))))continue;
                }else if(e.arguments.value("action","")!="apply_species_template"||!same(r,edge,"source_species_id"))continue;
            }
            if(type.starts_with("special_project_")&&(!exact||e.method!="set_domain_control"||
                e.arguments.value("action","")!="start_special_project"||!same(r,edge,"project_id")||
                !same(r,edge,"country_id")||!compatible(r,edge,"project_key")))continue;
            if(type.starts_with("terraforming_")&&(!exact||e.method!="set_domain_control"||
                e.arguments.value("action","")!="start_terraforming"||!same(r,edge,"planet_id")||
                !same(r,edge,"target_planet_class")||!compatible(r,edge,"country_id")))continue;
            if((type.starts_with("megastructure_upgrade_")||type.starts_with("megastructure_dismantle_"))&&
               (!exact||e.method!="order_build_special_expansion"||!same(e.arguments,edge,"action")||
                e.arguments.value("action","")!=(type.starts_with("megastructure_upgrade_")?"upgrade":"dismantle")||
                !same(e.arguments,edge,"megastructure_id")||!same(r,edge,"target_type")||!same(r,edge,"country_id")||
                !compatible(r,edge,"original_type")||!compatible(r,edge,"build_queue_id")||
                !compatible(r,edge,"planet_id")||!compatible(r,edge,"system_id")))continue;
            if((type=="fleet_arrived"||type.starts_with("fleet_move_"))&&e.method!="order_fleet_move")continue;
            if(type.starts_with("army_action_")&&e.method!="order_army_action")continue;
            if(type.starts_with("army_action_")&&(edge.value("action","")=="land"||edge.value("action","")=="invade")&&
               (!exact||!same(e.arguments,edge,"action")||!same(e.arguments,edge,"planet_id")||
                !same(e.arguments,edge,"fleet_id")||!same(e.arguments,edge,"army_id")||
                (edge.contains("native_order_id")&&(!same(r,edge,"native_order_id")||!same(r,edge,"colony_id")))))continue;
            if(type.starts_with("army_action_embark_all_")&&(!exact||e.arguments.value("action","")!="embark_all"||
               !same(e.arguments,edge,"action")||!same(e.arguments,edge,"planet_id")||!same(r,edge,"country_id")||
               !same(r,edge,"colony_id")||!same(r,edge,"army_ids")))continue;
            if(type=="army_disband_completed"&&(!exact||e.method!="order_army_action"||e.arguments.value("action","")!="disband"||
                !same(e.arguments,edge,"army_id")||!same(e.arguments,edge,"planet_id")||!compatible(r,edge,"country_id")))continue;
            if(type=="research_cancelled"&&(!exact||e.method!="set_research"||e.arguments.value("action","")!="cancel"||
               !yes(edge,"cancel_only")||!same(e.arguments,edge,"expected_current_tech_key")||
               !same(e.arguments,edge,"area")||!same(r,edge,"country_id")||
               !same(r,edge,"tech_key")||!yes(edge,"cancellation_confirmed")||!yes(edge,"points_preserved")||
               !yes(edge,"other_areas_preserved")||!yes(edge,"completion_confirmed")))continue;
            if(type.starts_with("military_action_")&&e.method!="order_military_action")continue;
            // Home bases are synchronous template edits. A later observation,
            // even of the same station, cannot establish who made the change.
            if(type.starts_with("military_action_")&&
               (edge.value("action","")=="set_home_base"||e.arguments.value("action","")=="set_home_base")&&
               (type!="military_action_outcome_unknown"||!exact||!same(e.arguments,edge,"action")||
                !same(e.arguments,edge,"fleet_id")||!same(e.arguments,edge,"starbase_id")||
                !same(r,edge,"template_id")||yes(edge,"completion_confirmed")||yes(edge,"readback_confirmed")))continue;
            if(type.starts_with("military_action_")&&edge.value("action","")=="merge"&&
               (!exact||!same(e.arguments,edge,"action")||!same(e.arguments,edge,"fleet_id")||
                !regroupSelection(e.arguments,edge)||!compatible(r,edge,"merge_orders")||
                (type.ends_with("_completed")&&(!yes(edge,"original_regroup_verified")||
                 !yes(edge,"primary_fleet_retained")||!fullRef(edge,"verified_ship_count")||
                 !edge.contains("original_ship_count")||edge.at("verified_ship_count")!=edge.at("original_ship_count")))))continue;
            if(type.starts_with("military_action_")&&edge.value("action","")=="upgrade"&&
               (!exact||!same(e.arguments,edge,"action")||!same(e.arguments,edge,"fleet_id")||
                !same(e.arguments,edge,"construction_queue_id")||!same(r,edge,"native_order_id")||
                (type.ends_with("_completed")&&(!yes(edge,"physical_refit_confirmed")||!yes(edge,"all_upgrades_confirmed")))))continue;
            if(type.starts_with("military_action_")&&(edge.value("action","")=="direct_attack"||edge.value("action","")=="follow_fleet")&&
               (!exact||!same(e.arguments,edge,"action")||!same(e.arguments,edge,"fleet_id")||
                 !same(e.arguments,edge,"target_fleet_id")||!same(r,edge,"native_order_id")))continue;
            if(type.starts_with("military_action_")&&edge.value("action","")=="direct_attack"&&
               (!attackProof(edge)||!compatible(r,edge,"country_id")||!compatible(r,edge,"battle_contact")))continue;
            if(type.starts_with("colonization_")&&(e.method!="order_colonization"||!same(r,edge,"order_id")||
               !same(r,edge,"country_id")||!same(r,edge,"fleet_id")||!same(r,edge,"ship_id")||
               !same(r,edge,"planet_id")||!same(r,edge,"target_system_id")))continue;
            if(type.starts_with("army_recruit") && e.method!="recruit_army")continue;
            if(edge.contains("event_token")||e.method=="resolve_event") {
                if(e.method!="resolve_event"||!same(r,edge,"event_token")||!compatible(r,edge,"event_instance_id")||
                   !compatible(r,edge,"subject_kind")||!compatible(r,edge,"subject_id")||!compatible(r,edge,"subject_fleet_id")||
                   (r.contains("option_index")&&edge.contains("requested_option")&&
                    r.at("option_index")!=edge.at("requested_option")))continue;
            }
            const bool ship=type.starts_with("ship_")||type.starts_with("colony_ship_");
            const bool shipMethod=e.method=="build_military_ship"||e.method=="build_colony_ship";
            if(shipMethod||ship) {
                if(!(shipMethod&&ship)||type.starts_with("ship_")!=(e.method=="build_military_ship")||
                    !compatible(r,edge,"design_id")||!compatible(r,edge,"starbase_id")||
                    !compatible(r,edge,"species_id")||!compatible(r,edge,"order_id")||
                    !compatible(r,edge,"queue_id")||!compatible(r,edge,"queue_item_id"))continue;
                if(r.contains("build_token")||edge.contains("build_token")) {
                    if(!same(r,edge,"build_token"))continue;
                } else if(!same(r,edge,"order_id"))continue;
                if(type.ends_with("_cancelled")&&(!exact||!yes(edge,"cancellation_confirmed")||
                   !same(r,edge,"queue_id")||!same(r,edge,"queue_item_id")||!same(r,edge,"country_id")||
                   !same(r,edge,"starbase_id")||!same(r,edge,"design_id")||!same(r,edge,"order_id")||
                   !edge.contains("cancel_operation_id")||!token(edge.at("cancel_operation_id"))))continue;
                if(type.ends_with("_completed")&&(!yes(edge,"delivery_confirmed")||
                   !fullRef(edge,"ship_id")||!fullRef(edge,"fleet_id")))continue;
            }
            // A delayed declaration is attributed by the war record below. A lone
            // event (even one with an order ID) cannot confirm a paired order.
            if(type=="war_declared"){
                if(e.method!="declare_war"||e.player.starts_with("p0-")||!fullRef(edge,"war_id")||
                   (edge.contains("operation_id")&&!edge.at("operation_id").is_null()&&!exact))continue;
            }else if(edge.contains("operation_id")&&!edge.at("operation_id").is_null()){
                if(same(r,edge,"operation_id")){match=&e;break;}
                continue;
            }
            const bool named=orderDomain(type,e.method)&&same(r,edge,"order_id")&&
                compatible(r,edge,"fleet_id")&&compatible(r,edge,"planet_id")&&compatible(r,edge,"target_system_id");
            const bool research=e.method=="set_research"&&same(r,edge,"area")&&
                (same(r,edge,"tech_key")||(edge.contains("to")&&r.contains("tech_key")&&edge.at("to")==r.at("tech_key")))&&
                (type=="research_replaced"||type=="research_action_failed"||type=="research_preference_applied");
            const auto declaration=e.method=="declare_war"&&type=="war_declared"&&yes(edge,"our_principal")&&
                edge.value("our_side","")=="attacker"&&edge.contains("attacker_war_goal")&&[&]{
                    const auto& goal=edge.at("attacker_war_goal");
                    if(!fullRef(goal,"actor_id")||
                       !actor.starts_with("observer-"+session+"-"+std::to_string(goal.at("actor_id").get<std::uint32_t>())+"-"))return false;
                    for(auto key:{"target_country_id","war_goal","casus_belli"})
                        if(!same(e.arguments,goal,key))return false;
                    return !e.arguments.contains("invited_attacker_ids")||
                        (edge.contains("attackers")&&edge.at("attackers").is_array());
                }();
            const bool delivery=ship||(same(r,edge,"build_token")&&type.starts_with("army_recruit")&&e.method=="recruit_army");
            if(!(research || declaration || named || same(r,edge,"event_token") || delivery ||
                (e.method=="offer_peace" && same(r,edge,"war_id") && (type=="war_ended"||type=="war_participation_ended")) ||
                (e.method=="respond_diplomatic_offer" && same(r,edge,"proposal_id"))))continue;
            if(match)return; // overlapping references cannot establish attribution
            match=&e;
        }
        if(!match)return;
        auto& r=match->receipt;
        const bool wasUnknown=r.at("operation_phase")=="outcome_unknown";
        const bool projectEdge=type.starts_with("special_project_")||type.starts_with("species_project_");
        if(projectEdge){
            if(wasUnknown&&r.contains("reason"))r["prior_unknown_reason"]=r.at("reason");
            if(!projectSnapshot(r,edge,true))return;
        }
        if(actor!=match->player){
            r["same_country_order_reobserved"]=true;
            if(type.starts_with("construction_")||type.starts_with("planet_decision_")||type.starts_with("terraforming_")||
               type.starts_with("army_action_embark_all_")||type=="army_disband_completed")
                r["same_country_colony_reobserved"]=true;
            else if(type.starts_with("research_"))r["same_country_research_reobserved"]=true;
            else if(projectEdge)r["same_country_project_reobserved"]=true;
            else r["same_country_fleet_reobserved"]=true;
        }
        r["last_event"]=type;r["last_readback"]=fields(edge);
        if(orderDomain(type,match->method)||match->method=="resolve_event"||type.starts_with("starbase_construction_")||type.starts_with("starbase_platform_upgrade_")||
           match->method=="build_military_ship"||match->method=="build_colony_ship"||
           type.starts_with("army_action_")||type.starts_with("military_action_")||
           type.starts_with("terraforming_")||type.starts_with("megastructure_upgrade_")||
           type.starts_with("megastructure_dismantle_")||type=="army_disband_completed"){
            // Replace stale identity and charge data with the actual terminal
            // readback, retaining a reason only as prior evidence on recovery.
            if(wasUnknown&&r.contains("reason"))r["prior_unknown_reason"]=r.at("reason");
            r.update(fields(edge));
        }
        if(projectEdge){
            edge["project_completion_confirmed"]=yes(r,"project_completion_confirmed");
            edge["completion_confirmed"]=yes(r,"completion_confirmed");
            edge["operation_confirmed"]=yes(r,"operation_confirmed");
            edge["downstream_result"]=r.at("downstream_result");
            edge["project_observation"]="native_journal";
        }else if(type.starts_with("megastructure_upgrade_")||type.starts_with("megastructure_dismantle_")){
            const auto phase=edge.value("megastructure_state","outcome_unknown");
            const bool complete=phase=="completed"&&yes(edge,"completion_confirmed");
            r.update({{"operation_phase",phase},{"status",phase},
                {"operation_confirmed",complete},{"readback_confirmed",complete},{"do_not_retry",true}});
            if(edge.contains("upgrade"))r["upgrade"]=edge.at("upgrade");
            if(!edge.contains("reason"))r.erase("reason");
        }else if(type.starts_with("excavation_")){
            r.update(fields(edge));
            const bool completed=type=="excavation_completed"&&yes(edge,"completion_confirmed");
            const auto phase=completed?"completed":type=="excavation_unconfirmed"?"outcome_unknown":
                yes(edge,"native_order_active")?"executing":"accepted";
            r.update({{"operation_phase",phase},{"status",phase},{"operation_confirmed",completed},{"do_not_retry",true}});
            if(type!="excavation_unconfirmed")r.erase("reason");
        }else if(type.starts_with("navigation_")){
            r.update(fields(edge));
            const auto phase=edge.value("navigation_state","outcome_unknown");
            r.update({{"operation_phase",phase},{"status",phase},{"operation_confirmed",yes(edge,"completion_confirmed")},
                {"readback_confirmed",yes(edge,"completion_confirmed")},{"do_not_retry",true}});
        }else if(type.starts_with("anomaly_research_")){
            r.update(fields(edge));
            const auto phase=edge.value("anomaly_state","outcome_unknown");
            const bool done=phase=="completed"&&yes(edge,"completion_confirmed");
            r.update({{"operation_phase",phase},{"status",phase},{"do_not_retry",true},
                      {"readback_confirmed",done},{"operation_confirmed",done}});
            if(phase!="outcome_unknown")r.erase("reason");
            if(done){r.erase("native_order_present");r.erase("native_order_active");}
        }else if(type.starts_with("collect_data_")){
            r.update(fields(edge));
            const auto phase=edge.value("collect_data_state","outcome_unknown");
            const bool done=phase=="completed"&&yes(edge,"completion_confirmed");
            r.update({{"operation_phase",phase},{"status",phase},{"do_not_retry",true},
                      {"readback_confirmed",done},{"operation_confirmed",done}});
            if(type=="collect_data_progress"&&edge.value("orders_present",0u)>0)r.erase("reason");
        }else if(type=="research_cancelled"){
            r.update(fields(edge));
            r.update({{"operation_phase","completed"},{"status","completed"},{"operation_confirmed",true},
                {"execution_stage","ordinary_research_cancelled"},{"completion_basis","empty_slot_and_points_preserved"}});
        }else if(type=="research_replacement_readback"){
            // This observes the current slot only. A later AI pick is not
            // attributed to a selection whose own receipt was lost.
            r.update(fields(edge));r["last_replacement"]=fields(edge);
        }else if(type=="research_action_failed"){
            r.update(fields(edge));
            if (match->method=="set_research" && edge.value("action_state","")=="withdrawn" &&
                (edge.value("reason","")=="manual_hold_released_before_submission"||
                 edge.value("reason","")=="observation_cleared_before_submission")) {
                r.update({{"operation_phase","cancelled"},{"status","cancelled"},{"submitted",false},
                    {"withdrawn_before_submission",true},{"operation_confirmed",false}});
            } else r["operation_phase"]=edge.value("action_state","")=="outcome_unknown"?"outcome_unknown":"failed";
            r["do_not_retry"]=true;
        }else if(type=="fleet_order_reconfirmed"&&yes(edge,"native_confirmed")){
            r.update(fields(edge));r["operation_phase"]="accepted";r["status"]="accepted";r.erase("reason");
        }else if(type=="army_recruit_queued"||type=="army_recruited"||type=="army_recruit_unconfirmed"){
            r.update(fields(edge));
            const bool delivered=type=="army_recruited"&&yes(edge,"delivery_confirmed");
            r["operation_phase"]=delivered?"completed":type=="army_recruit_queued"?"accepted":"outcome_unknown";
            r["operation_confirmed"]=delivered;r["do_not_retry"]=true;
            if(delivered){
                r["completion_confirmed"]=true;r["status"]="completed";
                r["completion_basis"]="recruitment_item_birth_and_owned_army";
            }
        }else if(type.starts_with("planet_decision_")){
            r.update(fields(edge));
            if(type=="planet_decision_progress"&&r.contains("effect")&&r.at("effect").is_object()){
                if(edge.contains("last_progress_raw"))r["effect"]["work_done_raw"]=edge.at("last_progress_raw");
                if(edge.contains("progress_needed_raw"))r["effect"]["work_required_raw"]=edge.at("progress_needed_raw");
            }
            if(type=="planet_decision_completed"&&yes(edge,"completion_confirmed")){
                if(r.contains("effect")&&r.at("effect").is_object()){
                    auto& effect=r["effect"];
                    effect.update({{"completed",true},{"decision_effect_returned",true}});
                    // A completed script is a terminal witness, not another
                    // sample of a work counter on a destroyed queue item.
                    if(effect.contains("work_done_raw")){
                        effect["last_sampled_work_raw"]=effect.at("work_done_raw");
                        effect.erase("work_done_raw");
                    }
                }
                r["decision_effect_returned"]=true;r["status"]="completed";r["lifecycle_phase"]="completed";r["queued"]=false;
                r.erase("work_done_raw");
                r.update({{"operation_phase","completed"},{"operation_confirmed",true},{"readback_confirmed",true},
                          {"confirmation_scope","native_decision_effect"},{"do_not_retry",true}});
            }else if(type=="planet_decision_cancelled"&&yes(edge,"cancellation_confirmed")){
                if(r.contains("effect")&&r.at("effect").is_object())r["effect"].update({{"completed",false},{"cancelled",true}});
                r.update({{"status","cancelled"},{"operation_phase","cancelled"},{"lifecycle_phase","cancelled"},{"queued",false},
                    {"operation_confirmed",false},{"completion_confirmed",false},{"do_not_retry",true}});
            }else if(type=="planet_decision_unconfirmed"){
                r.update({{"status","outcome_unknown"},{"operation_phase","outcome_unknown"},{"lifecycle_phase","queue_exit_unconfirmed"},{"queued",nullptr},
                    {"operation_confirmed",false},{"do_not_retry",true}});
            }
        }else if(type=="construction_queued"&&yes(edge,"recovered_from_unknown")){
            r.update(fields(edge));r["operation_phase"]="accepted";r["status"]="accepted";r.erase("reason");
        }else if(type=="construction_completed"&&yes(edge,"completion_confirmed")){
            r.update(fields(edge));r["operation_phase"]="completed";r["operation_confirmed"]=true;
        }else if(type=="diplomatic_proposal_resolution" && !yes(edge,"proposal_exact")){
            if(!terminal(r)){r.update(fields(edge));r["operation_phase"]="outcome_unknown";r["do_not_retry"]=true;}
        }else if(type=="diplomatic_proposal_resolution" && yes(edge,"proposal_exact")){
            const auto state=edge.value("proposal_state","");
            r.update(fields(edge));
            proposalResult(r);
            if(match->method=="respond_diplomatic_offer"&&(state=="accepted"||state=="rejected")){
                r["operation_phase"]=yes(edge,"response_confirmed")?"response_confirmed":"failed";
                r["operation_confirmed"]=yes(edge,"response_confirmed");
            }else if(state=="accepted" && match->method=="offer_peace"){
                r["operation_phase"]=yes(r,"war_end_confirmed")?"war_ended":"accepted";
                r["operation_confirmed"]=yes(r,"war_end_confirmed") && yes(r,"terms_confirmed") &&
                    r.value("settlement_attribution","")=="accepted_proposal_native_war_end";
            }else if(state=="accepted"){
                r["operation_phase"]="response_confirmed";r["operation_confirmed"]=true;
            }else if(invitationBallotClosed(edge)){
                r["operation_phase"]=state=="ballot_failed"?"failed":"expired";r["operation_confirmed"]=false;
            }else if(state=="rejected"||state=="expired"){
                r["operation_phase"]=state;r["operation_confirmed"]=false;
            }else if(!terminal(r)){r["operation_phase"]="outcome_unknown";r["do_not_retry"]=true;}
            if(const auto integrated=proposalFollowPhase(r)){
                r["operation_phase"]=integrated;
                r["status"]=integrated;
                r["readback_confirmed"]=yes(r,"completion_confirmed");
                r["do_not_retry"]=true;
            }
        }else if(type=="diplomatic_effect_observed"&&yes(edge,"effect_observed")){
            const bool resolved=yes(r,"proposal_exact")&&terminal(r);
            if(resolved){r["effect_observed"]=true;r["effect_after"]=edge.value("effect_after",J(nullptr));proposalResult(r);}
            else {r.update(fields(edge));r["operation_phase"]="effect_observed";}
        }else if(type=="diplomatic_readback_lost"){
            r["readback_limit"]="bilateral_view_unavailable";r["do_not_retry"]=true;
        }else if(type=="peace_settlement_readback"&&yes(edge,"war_end_confirmed")){
            r["war_end_confirmed"]=true;r["terms_confirmed"]=edge.at("terms_confirmed");
            if(yes(edge,"proposal_exact"))r.update(fields(edge));
            proposalResult(r);
            if(edge.value("settlement_attribution","")=="accepted_proposal_native_war_end"&&
               yes(edge,"proposal_exact")&&yes(edge,"terms_confirmed")&&yes(edge,"proposal_accepted")&&
               r["operation_phase"]!="rejected"&&r["operation_phase"]!="expired"){
                r["operation_confirmed"]=true;
                r["completion_confirmed"]=true;
            }
            if(edge.contains("settlement_attribution"))r["settlement_attribution"]=edge.at("settlement_attribution");
            if(r["operation_phase"]!="rejected"&&r["operation_phase"]!="expired")r["operation_phase"]="war_ended";
        }else if(type=="war_declared"){
            r.update({{"war_id",edge.at("war_id")},{"war_started",true},{"attacker_war_goal",edge.at("attacker_war_goal")},
                {"operation_phase","completed"},{"operation_confirmed",true},{"readback_confirmed",true},
                {"completion_confirmed",true},{"effect_source","new_war_with_exact_principals_goal_and_casus_belli"}});
            if(edge.contains("start_day"))r["start_day"]=edge.at("start_day");
            r.erase("readback_limit");
            if(match->arguments.contains("invited_attacker_ids")){
                joint::participants(match->arguments,edge.at("attackers"),r);
                r.erase("waiting_for");
            }
        }else if(type=="research_preference_applied"||(type=="research_replaced"&&yes(edge,"selection_confirmed"))){
            r.update(fields(edge));
            r["operation_phase"]="completed";r["operation_confirmed"]=true;
        }else if(type=="war_ended"&&yes(edge,"war_end_confirmed")){
            r["war_end_confirmed"]=true;r["operation_phase"]="war_ended";
            // A generic notification can arrive after the attributed receipt.
            // Its lack of terms cannot invalidate a previously observed settlement.
            if(!yes(r,"terms_confirmed"))r["terms_confirmed"]=nullptr;
        }else if(type=="design_commit_outcome_unknown"){
            r.update(fields(edge));r["operation_phase"]="outcome_unknown";r["do_not_retry"]=true;
        }else if(type=="war_participation_ended"||type.ends_with("_outcome_unknown")||(edge.contains("status")&&edge.at("status")=="outcome_unknown")||(edge.contains("action_state")&&edge.at("action_state")=="outcome_unknown")){
            r["operation_phase"]="outcome_unknown";r["do_not_retry"]=true;
        }else if(yes(edge,"loss_confirmed")||(edge.contains("outcome")&&edge.at("outcome")=="army_lost"))r["operation_phase"]="failed";
        else if(type.ends_with("_failed")||type=="event_choice_expired"||type=="native_event_decision")r["operation_phase"]="failed";
        else if(type.ends_with("_interrupted")||(edge.contains("status")&&edge.at("status")=="interrupted"))r["operation_phase"]="interrupted";
        else if(type.ends_with("_cancelled")){
            r["operation_phase"]="cancelled";
            if(type=="construction_cancelled"||type=="ship_cancelled"||type=="colony_ship_cancelled"||
               (type=="military_action_cancelled"&&edge.value("action","")=="reinforce"&&yes(edge,"all_items_cancelled")))
                r.update({{"status","cancelled"},{"operation_confirmed",false},{"do_not_retry",true}});
        }
        else if(yes(edge,"completion_confirmed")||type.ends_with("_completed")||type=="fleet_arrived"||type=="army_recruited"||yes(edge,"resolution_confirmed")){
            r["operation_phase"]="completed";r["operation_confirmed"]=true;
        }else if(type.ends_with("_executing")){r["operation_phase"]="executing";r["do_not_retry"]=true;}
        else if(type=="event_choice_forwarded")r["operation_phase"]="submitted";
        else if(type.ends_with("_accepted")||type.ends_with("_queued"))r["operation_phase"]="accepted";
        if(r.at("operation_phase")=="outcome_unknown") {
            r["status"]="outcome_unknown";r["operation_confirmed"]=false;r["do_not_retry"]=true;
        }else if(wasUnknown){
            r["recovered_from_unknown"]=true;r["status"]=r.at("operation_phase");
            if(!edge.contains("reason"))r.erase("reason");
            if(type.starts_with("military_action_")&&!edge.contains("recovery_required")){
                r["recovery_required"]=false;r.erase("recovery_action");
            }
        }
        if(terminal(r)){r["do_not_retry"]=true;r["status"]=r.at("operation_phase");}
        edge["operation_id"]=r.at("operation_id");edge["operation_phase"]=r.at("operation_phase");
        if(type.starts_with("army_action_")&&edge.value("manifest_count",0u)>army_receipts::PageSize&&
           (edge.value("action","")=="land"||edge.value("action","")=="invade")){
            // The original order retains its disjoint location partition for
            // army_receipt_offset. Avoid an unbounded second copy in events.
            army_receipts::eraseRows(r["last_readback"]);army_receipts::eraseRows(edge);
            edge["army_receipt_offset"]=0;
        }
        if(type.starts_with("army_action_embark_all_")){
            army_receipts::summary(r["last_readback"]);
            army_receipts::summary(edge);
        }
    }
    // Commit a downstream dual terminal under the original owner and exact
    // Execute witness. A pending follow, transport ACK or Host-only snapshot
    // can never release a previously uncertain army order.
    void finishPairedArmy(const std::string& session,const std::string& owner,const J& op){
        if(!op.contains("operation_id")||!token(op.at("operation_id"))||!yes(op,"execution_verified")||
           !op.contains("paired_effect")||!yes(op.at("paired_effect"),"peer_confirmed"))return;
        const bool done=yes(op,"completion_confirmed")&&yes(op,"readback_confirmed")&&
            op.value("operation_phase","")=="completed";
        const bool landing=op.value("action","")=="land"||op.value("action","")=="invade";
        const bool lost=(yes(op,"loss_confirmed")||(landing&&yes(op,"landing_terminal")))&&op.value("operation_phase","")=="failed";
        if(done==lost)return;
        if(landing){
            if(!op.at("paired_effect").contains("host")||!op.contains("effect")||
               !op.at("effect").contains("armies"))return;
            const auto& readback=op.at("paired_effect").at("host");
            if(!yes(readback,"landing_terminal")||!same(op,readback,"native_order_id")||!same(op,readback,"colony_id")||
               readback.value("manifest_count",0u)!=op.at("effect").at("armies").size()||
               done!=yes(readback,"landing_confirmed"))return;
        }
        std::lock_guard guard(lock);
        if(world!=session)return;
        auto i=entries.find(op.at("operation_id").get_ref<const std::string&>());
        if(i==entries.end()||i->second.player!=owner||!owner.starts_with("p0-")||
           (i->second.method!="order_army_action"&&i->second.method!="embark_army"))return;
        auto& r=i->second.receipt;
        if(terminal(r)||!yes(r,"execution_verified"))return;
        for(auto k:{"method","operation_id","country_id","source","sequence","control_version","paired_action","effect"})
            if(!same(r,op,k))return;
        r.update(fields(op));
        r.update({{"operation_phase",op.at("operation_phase")},{"operation_confirmed",done},{"do_not_retry",true}});
        if(done)r.erase("reason");
    }
    void finishPairedMegastructure(const std::string& session,const std::string& owner,const J& op){
        if(!op.contains("operation_id")||!token(op.at("operation_id"))||!yes(op,"execution_verified")||
           !op.contains("paired_effect")||!yes(op.at("paired_effect"),"peer_confirmed")||
           !op.at("paired_effect").contains("host")||!op.contains("paired_action"))return;
        const auto& proof=op.at("paired_effect").at("host");
        const auto action=proof.value("action","");
        if((action!="upgrade"&&action!="dismantle")||!same(op.at("paired_action"),proof,"action")||
           !same(proof,op,"megastructure_id")||!same(proof,op,"target_type")||!same(proof,op,"original_type"))return;
        const auto phase=proof.value("megastructure_state","");
        const bool done=phase=="completed"&&yes(proof,"completion_confirmed")&&yes(op,"readback_confirmed");
        const bool cancelled=(phase=="interrupted"||phase=="cancelled")&&yes(proof,"cancellation_confirmed");
        if(done==cancelled||op.value("operation_phase","")!=phase)return;
        std::lock_guard guard(lock);
        if(world!=session||!owner.starts_with("p0-"))return;
        auto i=entries.find(op.at("operation_id").get_ref<const std::string&>());
        if(i==entries.end()||i->second.player!=owner||i->second.method!="order_build_special_expansion")return;
        auto& r=i->second.receipt;
        if(terminal(r)||!yes(r,"execution_verified"))return;
        for(auto k:{"method","operation_id","country_id","source","sequence","control_version","paired_action","effect",
                    "megastructure_id","target_type","original_type","system_id"})
            if(!same(r,op,k))return;
        r.update(fields(op));
        r.update({{"operation_phase",phase},{"operation_confirmed",done},{"readback_confirmed",done},{"do_not_retry",true}});
        if(!proof.contains("reason"))r.erase("reason");
    }
    void finishPairedDiplomacy(const std::string& session,const std::string& owner,const J& op,bool& changed){
        changed=false;
        if(!op.contains("operation_id")||!token(op.at("operation_id"))||!owner.starts_with("p0-")||
           !yes(op,"execution_verified")||!op.contains("paired_effect")||
           !yes(op.at("paired_effect"),"peer_confirmed")||!op.at("paired_effect").contains("host"))return;
        const auto& proof=op.at("paired_effect").at("host");
        if(op.value("method","")=="declare_war"){
            std::lock_guard guard(lock);
            if(world!=session||!proof.is_object())return;
            auto i=entries.find(op.at("operation_id").get_ref<const std::string&>());
            if(i==entries.end()||i->second.player!=owner||i->second.method!="declare_war")return;
            auto& r=i->second.receipt;
            if(!observingDiplomacy(r)||!fullRef(r,"country_id"))return;
            for(auto k:{"method","operation_id","country_id","source","sequence","control_version","paired_action","effect"})
                if(!same(r,op,k))return;
            if(yes(proof,"war_started")&&(!jointWarConfirmed(r.at("paired_action"),proof,r.at("country_id").get<std::uint32_t>())||
               (fullRef(r,"war_id")&&!same(r,proof,"war_id"))))return;
            if(!updateDeclaration(r,proof))return;
            r["paired_effect"]=op.at("paired_effect");
            changed=true;
            return;
        }
        if(!proof.is_object()||!same(proof,op,"proposal_id"))return;
        const bool ballot=proof.contains("federation_vote_state")&&!proof.contains("proposal_state");
        const auto phase=ballot?proof.value("federation_vote_state",""):proof.value("proposal_state","");
        if(ballot){
            if((phase!="passed"&&phase!="failed"&&phase!="expired_without_passage")||
               !sameBallot(op,proof))return;
        }else if(!yes(proof,"proposal_exact")||(phase!="accepted"&&phase!="rejected"&&phase!="expired"&&
                  !invitationBallotClosed(proof)&&!(phase=="pending"&&tradeVoteIdentity(proof)&&sameTrade(op,proof))&&
                  !(phase=="pending"&&membershipBallot(proof.value("action_key",""))&&
                      proof.contains("recipient_proposal_id")&&same(proof,op,"recipient_proposal_id")))||
                 !same(proof,op,"proposal_actor_id")||!same(proof,op,"proposal_recipient_id")||
                 !same(proof,op,"proposal_state")||yes(op,"completion_confirmed")!=proposalComplete(proof))return;
        std::lock_guard guard(lock);
        if(world!=session)return;
        auto i=entries.find(op.at("operation_id").get_ref<const std::string&>());
        if(i==entries.end()||i->second.player!=owner)return;
        const auto& method=i->second.method;
        if(method!="propose_diplomatic_action"&&method!="respond_diplomatic_offer"&&method!="offer_peace")return;
        auto& r=i->second.receipt;
        if(!yes(r,"execution_verified"))return;
        for(auto k:{"method","operation_id","country_id","source","sequence","control_version","paired_action","effect","proposal_id"})
            if(!same(r,op,k))return;
        if(ballot){
            if(!sameBallot(r,proof))return;
            const auto previous=r.value("federation_vote_state","");
            if(previous!="pending"&&previous!=phase)return;
            changed=previous!=phase;
            r.update(fields(proof));r["paired_effect"]=op.at("paired_effect");
            return;
        }
        if(!same(r,proof,"proposal_actor_id")||!same(r,proof,"proposal_recipient_id")||!sameTrade(r,proof)||
           !sameFollowup(r,proof)||!sameFollowup(proof,op)||!sameFollowup(op,proof)||
           (r.contains("agreement_terms")&&!same(r,proof,"agreement_terms"))||
           (r.contains("federation")&&!same(r,proof,"federation"))||
           (r.contains("recipient_proposal_id")&&!r.at("recipient_proposal_id").is_null()&&!same(r,proof,"recipient_proposal_id"))||
           (yes(r,"completion_confirmed")&&!yes(op,"completion_confirmed"))||
           (r.value("proposal_state","")!="pending"&&r.value("proposal_state","")!=phase))return;
        if(proof.contains("action_key")&&r.contains("action_key")&&!same(r,proof,"action_key"))return;
        for(auto key:{"proposal_state","subject_integration_state","request_followup_state","trade_vote_state",
                      "federation_vote_state","recipient_proposal_id","completion_confirmed"})
            if(op.contains(key)&&(!r.contains(key)||r.at(key)!=op.at(key)))changed=true;
        r.update(fields(op));
        r["paired_effect"]=op.at("paired_effect");
        r["status"]=op.at("operation_phase");
        r.update({{"operation_phase",op.at("operation_phase")},{"operation_confirmed",yes(op,"operation_confirmed")},
                  {"readback_confirmed",yes(op,"readback_confirmed")},{"completion_confirmed",yes(op,"completion_confirmed")},
                  {"do_not_retry",true}});
    }
#include "core/operation_colony.inc"
#include "core/operation_project.inc"
    static bool retiredReinforcement(const J& v){
        return v.value("action","")=="reinforce"&&v.value("naval_stage","")=="outcome_unknown"&&
            v.value("reinforcement_target_state","")=="original_fleet_reference_retired"&&
            v.value("reason","")=="original_fleet_reference_retired"&&yes(v,"reinforcement_observation_ended")&&
            !yes(v,"delivery_confirmed")&&!yes(v,"completion_confirmed")&&!yes(v,"readback_confirmed");
    }
    void finishPairedNavy(const std::string& session,const std::string& owner,const J& op){
        if(!op.contains("operation_id")||!token(op.at("operation_id"))||!yes(op,"execution_verified")||
           !op.contains("paired_action")||!op.contains("paired_effect")||!yes(op.at("paired_effect"),"peer_confirmed")||
           !op.at("paired_effect").contains("host"))return;
        const auto& proof=op.at("paired_effect").at("host");
        const auto& args=op.at("paired_action");
        const auto action=args.value("action",""),phase=proof.value("naval_stage","");
        const bool done=phase=="completed"&&yes(proof,"completion_confirmed")&&yes(proof,"readback_confirmed")&&
            yes(op,"completion_confirmed")&&yes(op,"readback_confirmed");
        const bool removed=phase=="failed"&&action=="reinforce"&&yes(proof,"reinforcement_cancellation_observed")&&
            yes(proof,"reinforcement_accounting_complete")&&yes(proof,"individual_order_attribution")&&
            !yes(proof,"delivery_confirmed")&&!yes(proof,"completion_confirmed")&&!yes(proof,"readback_confirmed");
        const bool retired=retiredReinforcement(proof);
        if((!done&&!removed&&!retired&&!(phase=="failed"&&action=="upgrade"&&proof.value("reason","")=="native_upgrade_cancelled"))||
           phase!=op.value("operation_phase","")||!same(proof,args,"fleet_id")||!same(proof,args,"action"))return;
        if(action=="merge"){
            if(!regroupSelection(args,proof)||!yes(proof,"primary_fleet_retained")||!yes(proof,"merge_queue_transition_verified")||
               !yes(proof,"original_regroup_verified")||!fullRef(proof,"verified_ship_count")||
               !proof.contains("original_ship_count")||proof.at("verified_ship_count")!=proof.at("original_ship_count"))return;
        }else if(action=="upgrade"){
            if(!same(args,proof,"construction_queue_id")||(done&&(!yes(proof,"dual_installed_roster_confirmed")||
               !yes(proof,"all_upgrades_confirmed")||!yes(proof,"physical_refit_confirmed"))))return;
        }else if(action=="reinforce"){
            if(!retired&&(!proof.contains("ship_ids")||!reinforcementRefs(proof.at("ship_ids"))||
                          (!removed&&proof.at("ship_ids").empty())))return;
            if(removed&&(!proof.contains("cancelled_queue_items")||!proof.at("cancelled_queue_items").is_array()||
               proof.at("cancelled_queue_items").empty()||proof.at("cancelled_queue_items").size()>128||
               proof.value("reason","")!=(proof.at("ship_ids").empty()?"all_reinforcements_cancelled":"some_reinforcements_cancelled")||
               (!proof.at("ship_ids").empty()&&!yes(proof,"uncancelled_deliveries_confirmed"))))return;
        }else if(action=="retreat"){
            if(!yes(proof,"retreated")||!yes(proof,"missing_in_action")||!fullRef(proof,"return_date_hours"))return;
        }else if(action!="repair"&&action!="return_to_base")return;
        std::lock_guard guard(lock);
        if(world!=session||!owner.starts_with("p0-"))return;
        auto i=entries.find(op.at("operation_id").get_ref<const std::string&>());
        if(i==entries.end()||i->second.player!=owner||i->second.method!="order_military_action")return;
        auto& r=i->second.receipt;
        if(terminal(r)||!yes(r,"execution_verified"))return;
        for(auto k:{"method","operation_id","country_id","source","sequence","control_version","paired_action","effect"})
            if(!same(r,op,k))return;
        if(!same(r,proof,"country_id")||!same(r,proof,"fleet_id")||!same(r,proof,"action"))return;
        if((action=="repair"||action=="return_to_base"||action=="upgrade")&&!same(r,proof,"native_order_id"))return;
        if(action=="merge"&&(!same(r,proof,"merge_fleet_ids")||!same(r,proof,"original_ship_count")||
           !same(r,proof,"merge_queue_transitions")))return;
        if(action=="reinforce"){
            if(!same(r,proof,"template_id")||!r.at("effect").contains("new_queue_items"))return;
            const auto& ordered=r.at("effect").at("new_queue_items");
            if(yes(r,"reinforcement_observation_ended")||!reinforcementRefs(ordered)||ordered.empty())return;
            if(!retired&&proof.at("ship_ids").size()+(removed?proof.at("cancelled_queue_items").size():0)!=ordered.size())return;
            if(removed){
                const auto& cancelled=proof.at("cancelled_queue_items");
                for(const auto& id:cancelled)
                    if(!id.is_number_unsigned()||std::count(ordered.begin(),ordered.end(),id)!=1||
                       std::count(cancelled.begin(),cancelled.end(),id)!=1)return;
                r["reason"]=proof.at("reason");
            }
        }
        r.update(fields(proof));r["paired_effect"]=op.at("paired_effect");
        r.update({{"operation_phase",phase},{"status",phase},{"operation_confirmed",done},{"completion_confirmed",done},
            {"readback_confirmed",done},{"failure_confirmed",!done&&!retired},{"do_not_retry",true},{"late_readback_eligible",false}});
        if(done)r.erase("reason");
    }
    void finishPairedYard(const std::string& session,const std::string& owner,const J& op){
        if(!op.contains("operation_id")||!token(op.at("operation_id"))||!yes(op,"execution_verified")||
           !yes(op,"completion_confirmed")||!yes(op,"readback_confirmed")||
           op.value("operation_phase","")!="completed"||!op.contains("paired_action")||!op.contains("paired_effect")||
           !yes(op.at("paired_effect"),"peer_confirmed")||!op.at("paired_effect").contains("host"))return;
        const auto& proof=op.at("paired_effect").at("host");
        if(!yes(proof,"readback_confirmed")||!yes(proof,"completion_confirmed"))return;
        std::lock_guard guard(lock);
        if(world!=session||!owner.starts_with("p0-"))return;
        auto i=entries.find(op.at("operation_id").get_ref<const std::string&>());
        if(i==entries.end()||i->second.player!=owner)return;
        const auto& method=i->second.method;
        auto& r=i->second.receipt;
        if(terminal(r)||!yes(r,"execution_verified")||!yes(r,"queue_item_confirmed")||yes(r,"cancellation_confirmed"))return;
        for(auto k:{"method","operation_id","country_id","source","sequence","control_version","paired_action","effect",
                    "starbase_id","queue_id","queue_item_id"})
            if(!same(r,op,k))return;
        for(auto k:{"country_id","starbase_id","queue_id","queue_item_id"})
            if(!fullRef(proof,k)||!same(r,proof,k))return;
        if(method=="set_domain_control"){
            if(r.at("paired_action").value("action","")!="starbase_construction"||
               !installationProof(r,r.at("paired_action"),proof))return;
        }else{
            if((method!="build_colony_ship"&&method!="build_military_ship")||
               !yes(proof,"delivery_confirmed")||!fullRef(proof,"ship_id")||!fullRef(proof,"fleet_id")||
               !same(r,proof,"design_id")||!same(r,proof,method=="build_colony_ship"?"species_id":"ship_role")||
               proof.value("completion_basis","")!="native_delivery_and_owned_ship_roster")return;
        }
        r.update(fields(proof));r["paired_effect"]=op.at("paired_effect");
        r.update({{"operation_phase","completed"},{"status","completed"},{"operation_confirmed",true},
            {"completion_confirmed",true},{"readback_confirmed",true},{"do_not_retry",true},{"late_readback_eligible",false}});
        r.erase("reason");
    }
    void finishPairedAttack(const std::string& session,const std::string& owner,const J& op){
        if(!op.contains("operation_id")||!token(op.at("operation_id"))||!yes(op,"execution_verified")||
           !yes(op,"attack_when_in_range")||!op.contains("paired_effect")||!op.contains("paired_action")||
           !yes(op.at("paired_effect"),"peer_confirmed")||!op.at("paired_effect").contains("host"))return;
        const auto& proof=op.at("paired_effect").at("host");
        if(!attackProof(proof)||proof.value("action","")!="direct_attack"||
           !same(proof,op.at("paired_action"),"action")||!same(proof,op.at("paired_action"),"fleet_id")||
           !same(proof,op.at("paired_action"),"target_fleet_id")||!yes(proof,"order_acceptance_confirmed"))return;
        const auto phase=proof.value("naval_stage","");
        const bool done=phase=="completed"&&yes(proof,"active_order_contact_observed")&&yes(proof,"readback_confirmed")&&
            yes(op,"readback_confirmed")&&yes(op,"completion_confirmed");
        if((!done&&!(phase=="executing"&&proof.contains("battle_contact"))&&
                  !(phase=="outcome_unknown"&&yes(proof,"attack_native_ended")))||phase!=op.value("operation_phase",""))return;
        std::lock_guard guard(lock);
        if(world!=session||!owner.starts_with("p0-"))return;
        auto i=entries.find(op.at("operation_id").get_ref<const std::string&>());
        if(i==entries.end()||i->second.player!=owner||i->second.method!="order_military_action")return;
        auto& r=i->second.receipt;
        if(terminal(r)||!yes(r,"execution_verified")||!compatible(r,proof,"battle_contact"))return;
        for(auto k:{"method","operation_id","country_id","source","sequence","control_version","paired_action","effect",
                    "fleet_id","target_fleet_id","native_order_id"})
            if(!same(r,op,k))return;
        for(auto k:{"country_id","fleet_id","target_fleet_id","native_order_id"})if(!same(r,proof,k))return;
        r.update(fields(proof));r["paired_effect"]=op.at("paired_effect");
        r.update({{"operation_phase",phase},{"status",phase},{"operation_confirmed",done},{"completion_confirmed",done},
            {"readback_confirmed",done},{"do_not_retry",true}});
        if(!proof.contains("reason"))r.erase("reason");
    }
    J pairedFleetPoll(const std::string& session,const std::string& owner,std::uint32_t country){
        std::lock_guard guard(lock);
        J rows=J::array();
        if(session.empty()||session!=world||!owner.starts_with("p0-"))return rows;
        auto n=(std::min<std::size_t>)(fleetFollow.size(),6);
        while(n--){
            auto id=std::move(fleetFollow.front());fleetFollow.pop_front();
            const auto found=entries.find(id);
            if(found==entries.end()||terminal(found->second.receipt))continue;
            const auto& r=found->second.receipt;
            if(found->second.player==owner&&r.contains("country_id")&&r.at("country_id")==country&&visiblePair(found->second))rows.push_back(r);
            fleetFollow.push_back(std::move(id));
        }
        return rows;
    }
    void finishPairedExploration(const std::string& session,const std::string& owner,const J& op){
        if(!op.contains("operation_id")||!token(op.at("operation_id"))||!yes(op,"execution_verified")||
           !op.contains("paired_effect")||!yes(op.at("paired_effect"),"peer_confirmed")||
           !op.at("paired_effect").contains("host"))return;
        const auto& proof=op.at("paired_effect").at("host");
        const bool collect=yes(op,"dual_collect_queue"),anomaly=yes(op,"dual_anomaly_queue");
        if(collect+anomaly+yes(op,"dual_navigation_queue")!=1)return;
        const auto phase=op.value("operation_phase","");
        const auto field=collect?"collect_data_state":anomaly?"anomaly_state":"navigation_state";
        if(!same(op,proof,field)||J(phase)!=proof.at(field)||
           (phase!="completed"&&phase!="effect_observed"&&phase!="interrupted"&&phase!="executing"))return;
        const bool done=phase=="completed";
        if(yes(op,"completion_confirmed")!=done||yes(proof,"completion_confirmed")!=done||
           yes(op,"operation_confirmed")!=done||yes(op,"readback_confirmed")!=done||
           !same(op,proof,"country_id")||!same(op,proof,"fleet_id"))return;
        if(anomaly){
            if(op.value("action","")!="research_anomaly"||!anomalyTarget(op,proof))return;
            for(auto key:{"action","ship_id","native_order_id","native_order_ids",
                          "preceding_order_ids","queue_mode","order_token"})if(!same(op,proof,key))return;
            if(done&&(!same(op,proof,"anomaly_finish_hours")||!fullRef(proof,"anomaly_finish_hours")||
               !yes(proof,"anomaly_cleared")||!yes(proof,"anomaly_finish_returned")||
               proof.value("completion_basis","")!="native_anomaly_finish_and_definition_cleared"))return;
        }else if(collect){
            if(!same(op,proof,op.contains("project_id")?"project_id":"target_system_id")||
               !op.contains("collect_data_orders")||!op.at("collect_data_orders").is_array()||
               !proof.contains("collect_observations")||!proof.at("collect_observations").is_array()||
               proof.at("collect_observations").size()!=op.at("collect_data_orders").size()||
               !same(proof,op,"native_project_effects_returned"))return;
            std::size_t confirmed{};
            for(std::size_t i=0;i<op.at("collect_data_orders").size();++i){
                const auto& report=proof.at("collect_observations")[i];
                const auto& target=op.at("collect_data_orders")[i];
                if(!report.is_array()||report.size()!=7||!target.is_array()||target.size()!=2||
                   report[0]!=target[0]||report[1]!=target[1]||!report[2].is_boolean())return;
                if(report[2]==true)++confirmed;
            }
            if(confirmed!=proof.at("native_project_effects_returned")||
               (done&&(!yes(proof,"project_objective_met")||confirmed!=op.at("collect_data_orders").size()||
                       confirmed!=op.value("collect_candidate_count",0u))))return;
        }else{
            if(!same(op,proof,"action")||!same(op,proof,"native_order_id")||!same(op,proof,"native_order_ids")||
               !same(op,proof,op.at("action")=="orbit_planet"?"planet_id":"bypass_id")||
               !same(op,proof,"preceding_order_ids")||!same(op,proof,"queue_mode"))return;
            if(done&&(!same(op,proof,"navigation_witness_hours")||!same(op,proof,"completion_basis")))return;
            if(op.at("action")=="use_bypass"&&(!same(op,proof,"target_system_id")||!same(op,proof,"destination_bypass_id")||
               (done&&(!yes(proof,"arrival_confirmed")||proof.at("target_system_id")!=proof.at("observed_destination_system_id")||
                      proof.at("destination_bypass_id")!=proof.at("observed_destination_bypass_id")))))return;
            if(done&&op.at("action")=="explore_bypass"&&(!yes(proof,"exploration_confirmed")||!yes(proof,"arrival_confirmed")))return;
            if(done&&op.at("action")=="orbit_planet"&&!yes(proof,"in_requested_orbit"))return;
        }
        std::lock_guard guard(lock);
        if(world!=session||!owner.starts_with("p0-"))return;
        auto found=entries.find(op.at("operation_id").get_ref<const std::string&>());
        if(found==entries.end()||found->second.player!=owner||found->second.method!=((collect||anomaly)?"order_survey":"order_fleet_move"))return;
        auto& r=found->second.receipt;
        if(terminal(r)||!yes(r,"execution_verified")||!yes(r,collect?"dual_collect_queue":anomaly?"dual_anomaly_queue":"dual_navigation_queue"))return;
        if(anomaly&&!anomalyTarget(r,op))return;
        for(auto key:{"country_id","control_version","method","operation_id","action","fleet_id","source","sequence",
                      "native_order_ids","preceding_order_ids","queue_mode","effect","paired_action"})
            if(!same(r,op,key))return;
        for(auto key:{"planet_id","target_system_id","project_id","native_order_id","bypass_id","destination_bypass_id",
                      "collect_data_orders","collect_data_locations","collect_candidate_count"})
            if(r.contains(key)!=op.contains(key)||(r.contains(key)&&!same(r,op,key)))return;
        r.update(fields(op));
        r.update({{"operation_phase",phase},{"status",phase},{"readback_confirmed",done},{"operation_confirmed",done},
                  {"completion_confirmed",done},{"do_not_retry",true},{"late_readback_eligible",phase=="executing"}});
        if(done&&anomaly){r.erase("native_order_present");r.erase("native_order_active");}
        if(done)r.erase("reason");
    }
    void finishPairedSurvey(const std::string& session,const std::string& owner,const J& op){
        if(!op.contains("operation_id")||!token(op.at("operation_id"))||!yes(op,"execution_verified")||
           !yes(op,"dual_survey_queue")||!op.contains("paired_effect")||
           !yes(op.at("paired_effect"),"peer_confirmed")||!op.at("paired_effect").contains("host"))return;
        const auto& proof=op.at("paired_effect").at("host");
        for(auto k:{"country_id","fleet_id","ship_id","target_system_id","native_order_id","survey_commits",
                    "survey_batch_count","survey_target_count","survey_native_holder_count","ship_contribution_confirmed",
                    "strategic_goal_achieved","order_completion_confirmed","completion_confirmed"})
            if(!same(proof,op,k))return;
        if(op.contains("planet_id")!=proof.contains("planet_id")||(op.contains("planet_id")&&!same(proof,op,"planet_id"))||
           !op.contains("survey_orders")||!op.at("survey_orders").is_array()||op.at("survey_orders").empty()||
           !op.at("survey_commits").is_array()||op.at("survey_native_holder_count")!=op.at("survey_commits").size()||
           op.at("survey_batch_count")!=op.at("survey_orders").size())return;
        const bool done=yes(proof,"order_completion_confirmed");
        if(done&&(!yes(proof,"strategic_goal_achieved")||!yes(proof,"survey_batch_confirmed")||
           !yes(proof,"ship_contribution_confirmed")||!yes(op,"readback_confirmed")||!yes(proof,"completion_confirmed")||
           proof.at("survey_target_count")!=op.at("survey_orders").size()||op.at("survey_commits")!=op.at("survey_orders")))return;
        if(!done&&(yes(op,"readback_confirmed")||yes(op,"completion_confirmed")||yes(op,"operation_confirmed")))return;
        std::lock_guard guard(lock);
        if(world!=session||!owner.starts_with("p0-"))return;
        const auto it=entries.find(op.at("operation_id").get_ref<const std::string&>());
        if(it==entries.end()||it->second.player!=owner||it->second.method!="order_survey")return;
        auto& r=it->second.receipt;
        if(terminal(r)||!yes(r,"execution_verified")||!yes(r,"dual_survey_queue")||
           r.contains("planet_id")!=op.contains("planet_id")||(r.contains("planet_id")&&!same(r,op,"planet_id")))return;
        for(auto k:{"method","operation_id","country_id","source","sequence","control_version","native_order_ids",
                    "native_order_id","ship_id","fleet_id","target_system_id","preceding_order_ids","append_queue",
                    "replace_current","survey_orders","survey_scope"})
            if(!same(r,op,k))return;
        if(r.contains("survey_native_holder_count")&&r.at("survey_native_holder_count")>op.at("survey_native_holder_count"))return;
        r.update(fields(op));
        if(done){
            r.update({{"operation_phase","completed"},{"status","completed"},{"operation_confirmed",true},
                {"readback_confirmed",true},{"completion_confirmed",true},{"do_not_retry",true}});
            r.erase("reason");
        }
    }
    void finishPairedMove(const std::string& session,const std::string& owner,const J& op){
        if(!op.contains("operation_id")||!token(op.at("operation_id"))||!yes(op,"execution_verified")||
           !yes(op,"dual_move_queue")||!op.contains("paired_effect")||
           !yes(op.at("paired_effect"),"peer_confirmed")||!op.at("paired_effect").contains("host"))return;
        const auto& proof=op.at("paired_effect").at("host");
        for(auto k:{"country_id","fleet_id","target_system_id","native_order_id","move_finish_kind",
                    "move_finish_step","move_finish_hours","arrival_confirmed","completion_confirmed"})
            if(!same(proof,op,k))return;
        const bool done=yes(proof,"arrival_confirmed")&&yes(proof,"completion_confirmed")&&
            proof.at("move_finish_kind")=="destination_reached"&&same(proof,op,"arrival_position_raw");
        const auto phase=op.value("operation_phase","");
        if(done?phase!="completed"||!yes(op,"readback_confirmed"):phase!="interrupted"||
           (proof.at("move_finish_kind")!="retargeted"&&proof.at("move_finish_kind")!="cancelled"&&
            proof.at("move_finish_kind")!="ended_away_from_target"))return;
        std::lock_guard guard(lock);
        if(world!=session||!owner.starts_with("p0-"))return;
        const auto i=entries.find(op.at("operation_id").get_ref<const std::string&>());
        if(i==entries.end()||i->second.player!=owner||i->second.method!="order_fleet_move")return;
        auto& r=i->second.receipt;
        if(terminal(r)||!yes(r,"execution_verified")||!yes(r,"dual_move_queue"))return;
        fleet_move::Point destination;
        if(!fleet_move::Point::parse(r,destination)||!destination.matches(proof)||!destination.matches(op))return;
        for(auto k:{"method","operation_id","country_id","source","sequence","control_version","native_order_ids",
                    "native_order_id","fleet_id","target_system_id","preceding_order_ids","append_queue","replace_current"})
            if(!same(r,op,k))return;
        r.update(fields(op));
        r.update({{"operation_phase",phase},{"status",phase},{"operation_confirmed",done},
            {"readback_confirmed",done},{"completion_confirmed",done},{"do_not_retry",true}});
        if(done)r.erase("reason");
    }
    void finishPairedSite(const std::string& session,const std::string& owner,const J& op){
        if(!op.contains("operation_id")||!token(op.at("operation_id"))||!yes(op,"execution_verified")||
           !yes(op,"dual_construction_queue")||!op.contains("paired_effect")||
           !yes(op.at("paired_effect"),"peer_confirmed")||!op.at("paired_effect").contains("host"))return;
        const auto& proof=op.at("paired_effect").at("host");
        const bool orbital=op.value("method","")=="order_build_outpost";
        if(!orbital&&op.value("method","")!="order_build_special_expansion")return;
        if(!fullRef(op,"fleet_id")||!same(op,proof,"native_order_id")||!same(op,proof,"builder_ship_id")||
           !same(op,proof,"type")||!same(op,proof,"target_system_id")||!fullRef(proof,"builder_fleet_id")||
           op.at("fleet_id")!=proof.at("builder_fleet_id")||orbital!=proof.contains("station_class")||
           op.contains("planet_id")!=proof.contains("planet_id")||(op.contains("planet_id")&&!same(op,proof,"planet_id")))return;
        const bool done=yes(op,"readback_confirmed")&&yes(op,"completion_confirmed")&&yes(proof,"completion_confirmed")&&
            yes(proof,"builder_attribution_confirmed")&&same(op,proof,"owned_entity_id")&&
            fullRef(proof,"owned_entity_id")&&proof.contains("native_finish_step")&&!proof.contains("refund_step")&&
            (yes(proof,"charge_confirmed")||yes(proof,"zero_cost_confirmed"))&&
            same(proof,op,"native_cost_raw")&&same(proof,op,"debit_raw")&&proof.at("native_cost_raw")==proof.at("debit_raw");
        const bool noCreation=orbital&&proof.contains("native_finish_step")&&!proof.contains("refund_step")&&
            yes(proof,"native_order_removed")&&yes(proof,"native_station_finish_without_creation")&&
            !yes(proof,"native_station_create_returned")&&!yes(proof,"builder_attribution_confirmed")&&
            op.value("reason","")=="native_station_finished_without_creation";
        const bool stopped=yes(op,"construction_stopped")&&(noCreation||(proof.contains("refund_step")&&
            !proof.contains("native_finish_step")&&(orbital?yes(proof,"native_order_removed"):yes(proof,"reserved_table_cleared"))));
        const bool star=orbital&&proof.value("station_class",0u)==10;
        if(orbital&&!same(op,proof,"station_class"))return;
        if(done&&orbital&&(!yes(proof,"native_station_link_confirmed")||!yes(proof,"native_station_create_returned")||
            !yes(proof,"native_station_holder_verified")||!yes(proof,"native_station_create_called")||
            !fullRef(proof,"station_ship_id")||!fullRef(proof,"station_fleet_id")||
            !same(op,proof,"station_ship_id")||!same(op,proof,"station_fleet_id")||
            proof.value("created_station_ship_id",UINT32_MAX)!=proof.at("station_ship_id")||
            proof.value("created_station_fleet_id",UINT32_MAX)!=proof.at("station_fleet_id")||
            proof.value("owner_country_id",UINT32_MAX)!=op.at("country_id")||
            (!star&&proof.at("station_fleet_id")!=proof.at("owned_entity_id"))))return;
        if(star&&(!same(op,proof,"primary_star_id")||proof.at("primary_star_id")!=proof.at("planet_id")||
           (done&&(!same(op,proof,"starbase_id")||proof.at("starbase_id")!=proof.at("owned_entity_id")||
                   proof.value("entity_kind","")!="starbase"||proof.value("owner_country_id",UINT32_MAX)!=op.at("country_id")))))return;
        const auto phase=op.value("operation_phase","");
        if(!((done&&phase=="completed")||(stopped&&phase=="interrupted")||
             (!done&&!stopped&&(phase=="executing"||phase=="outcome_unknown"))))return;
        std::lock_guard guard(lock);
        if(world!=session||!owner.starts_with("p0-"))return;
        const auto i=entries.find(op.at("operation_id").get_ref<const std::string&>());
        if(i==entries.end()||i->second.player!=owner||J(i->second.method)!=op.at("method"))return;
        auto& r=i->second.receipt;
        if(terminal(r)||!yes(r,"execution_verified")||!yes(r,"dual_construction_queue"))return;
        for(auto k:{"method","operation_id","country_id","source","sequence","control_version","native_order_ids",
                    "native_order_id","fleet_id","builder_ship_id","target_system_id","type"})
            if(!same(r,op,k))return;
        if(orbital){
            if(!same(r,op,"ship_id")||!same(r,op,"planet_id")||r.at("ship_id")!=proof.at("builder_ship_id")||
               !same(r,op,"station_class")||(star&&!same(r,op,"primary_star_id")))return;
        }else if(!same(r,op,"paired_action")||!same(r,op,"effect")||
                 !same(r,op,r.contains("planet_id")?"planet_id":"toward_system_id")||
                 !same(r.at("effect"),proof,"position_raw"))return;
        r.update(fields(op));
        r.update({{"operation_phase",phase},{"status",phase},{"operation_confirmed",done},
            {"readback_confirmed",done},{"completion_confirmed",done},{"do_not_retry",true}});
        if(done)r.erase("reason");
    }
    void finishPairedLanding(const std::string& session,const std::string& owner,const J& op){
        if(!op.contains("operation_id")||!token(op.at("operation_id"))||!yes(op,"execution_verified")||
           !yes(op,"dual_colonizer_payload")||!yes(op,"dual_ship_contribution_confirmed")||
           !yes(op,"native_landing_confirmed")||!fullRef(op,"colony_id")||!op.contains("paired_effect")||
           !yes(op.at("paired_effect"),"peer_confirmed")||!op.at("paired_effect").contains("host"))return;
        const auto& proof=op.at("paired_effect").at("host");
        if(!same(proof,op,"colony_id")||!same(proof,op,"planet_id")||!same(proof,op,"loaded_species_id")||
           !fullRef(proof,"landing_order_id")||!fullRef(proof,"original_ship_id")||!fullRef(op,"native_order_id")||
           !fullRef(op,"ship_id")||op.at("native_order_id")!=proof.at("landing_order_id")||
           op.at("ship_id")!=proof.at("original_ship_id"))return;
        const bool done=yes(proof,"completion_confirmed")&&yes(proof,"colony_established")&&
            same(op,proof,"construction_target_id")&&yes(op,"readback_confirmed")&&yes(op,"completion_confirmed");
        if(!done&&op.value("operation_phase","")!="executing")return;
        std::lock_guard guard(lock);
        if(world!=session||!owner.starts_with("p0-"))return;
        auto i=entries.find(op.at("operation_id").get_ref<const std::string&>());
        if(i==entries.end()||i->second.player!=owner||i->second.method!="order_colonization")return;
        auto& r=i->second.receipt;
        if(terminal(r)||!yes(r,"execution_verified")||!compatible(r,op,"colony_id"))return;
        for(auto k:{"method","operation_id","country_id","source","sequence","control_version","native_order_ids",
                    "native_order_id","fleet_id","ship_id","loaded_species_id","planet_id","target_system_id"})
            if(!same(r,op,k))return;
        r.update(fields(op));
        r.update({{"operation_phase",done?"completed":"executing"},{"operation_confirmed",done},
            {"readback_confirmed",done},{"do_not_retry",true}});
        r.erase("reason");
    }
    J pendingAtRelease(const std::string& actor,std::uint64_t scope=0) {
        std::lock_guard guard(lock);
        J items=J::array();
        for(auto& key:ids){
            const auto& e=entries.at(key);
            if(!owns(e,actor,scope)||terminal(e.receipt))continue;
            items.push_back({{"operation_id",key},{"method",e.method},
                {"operation_phase",e.receipt.at("operation_phase")}});
        }
        return items;
    }
    J list(const std::string& actor,const std::string& id="",std::uint64_t scope=0,
           std::optional<std::size_t> armyOffset=std::nullopt,bool beforeArmyFollow=false) {
        std::lock_guard guard(lock);
        if(!id.empty()){
            J out=J::array();
            const auto entry=entries.find(id);
            if(entry!=entries.end()&&owns(entry->second,actor,scope)&&visiblePair(entry->second)){
                auto r=receiptFor(entry->second,actor,true);
                const auto army=entry->second.method=="order_army_action";
                if((armyOffset&&!army)||(army&&!beforeArmyFollow&&!army_receipts::page(r,armyOffset)))
                    return {{"status","invalid_target"},{"reason","original_army_manifest_unavailable"},
                        {"operations",J::array()},{"operation_count",0},{"more_operations",false}};
                const auto& choice=choice_receipt::schema(entry->second.arguments);
                if(r.value("execution_stage","")==choice.archiveExecution){
                    r[choice.selectionState]="not_requested";
                    for(const auto& key:ids){
                        const auto& child=entries.at(key);
                        if(child.method!="resolve_event"||!owns(child,actor,scope)||
                           child.arguments.value(choice.stage,"")!="select"||
                           child.arguments.value("archive_operation_id","")!=id)continue;
                        r[choice.selectionOrder]=key;
                        r[choice.selectionState]=definitelyUnposted(child.receipt)?"not_submitted":
                            child.receipt.value("operation_phase","outcome_unknown");
                        break;
                    }
                }
                out.push_back(std::move(r));
            }
            const auto count=out.size();
            if(armyOffset&&!count)return {{"status","invalid_target"},{"reason","original_army_manifest_unavailable"},
                {"operations",J::array()},{"operation_count",0},{"more_operations",false}};
            return {{"operations",std::move(out)},{"operation_count",count},{"more_operations",false}};
        }
        J out=J::array();size_t count=0;
        for(auto& key:ids){
            const auto& e=entries.at(key);
            if(!owns(e,actor,scope)||!visiblePair(e))continue;
            ++count;if(out.size()<8){
                auto r=receiptFor(e,actor);
                diplomatic_pages::summary(r);
                operation_pages::summary(r);
                out.push_back(std::move(r));
            }
        }
        return {{"operations",std::move(out)},{"operation_count",count},{"more_operations",count>8}};
    }
};
}
