#pragma once
#include "core/additional_actions.hpp"
#include "core/operations.hpp"
#include "core/p0_action_profiles.hpp"
#include "core/colony_receipt.hpp"
#include "domains/empire_reform_receipt.hpp"
#include "domains/diplomatic_agreement_receipt.hpp"
#include "domains/fleet_merge.hpp"
#include "domains/fleet_group.hpp"
#include "domains/fleet_automation.hpp"
#include "domains/navigation.hpp"
#include <array>
#include <algorithm>
#include <set>
#include <memory>
#include <vector>

namespace ai_player::m56::missions {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
inline constexpr std::array names{"order_fleet_move","order_survey","order_colonization","order_build_outpost","resolve_event","recruit_army","order_army_action","order_military_action","claim","propose_diplomatic_action","respond_diplomatic_offer","declare_war","offer_peace","embark_army","build_military_ship","build_colony_ship","order_build_special_expansion","set_domain_control","create_ship_design","update_ship_design"};
constexpr unsigned adapter(std::string_view m) noexcept {
    if(m=="create_ship_design"||m=="update_ship_design")return 1u<<23;
    for(unsigned i=0;i<names.size();++i)if(m==names[i])return 4u<<i;
    return 0;
}
inline constexpr unsigned militaryExtended=1u<<20,armyExtended=1u<<21,scientistExtended=1u<<22;
inline constexpr unsigned voting=1u<<24,exploration=1u<<25,queueManagement=1u<<26,
    policy=1u<<27,hiring=1u<<28,tradition=1u<<29,situation=1u<<30,marketOrders=1u<<31;
inline constexpr unsigned mask=~3u;
inline bool archivedEvent(std::string_view method,const J& args){
    return method=="resolve_event"&&choice_receipt::archived(args);
}
inline constexpr std::array domesticNames{"starbase_construction","starbase_dismantle","edict_add","edict_remove","policy","hire_leader","dismiss_leader","choose_leader_trait","set_autopick_leader_traits","assign_envoy","recall_envoy","change_envoy_task","start_spy_operation","cancel_spy_operation","set_spy_operation_auto_accept","assign_fleet_leader","unassign_fleet_leader","cancel_queue","raise_queue","lower_queue","tradition","ascension_perk","situation","cast_vote","auto_ship_design","assign_governor","assign_general","assign_council","unassign_governor","unassign_general","unassign_council","assign_first_contact","market_trade","monthly_trade_add","monthly_trade_update","monthly_trade_remove","toggle_building","destroy_building","downgrade_building","destroy_district","enact_decision","set_species_right","set_default_species_right","reset_species_rights","set_default_species","begin_uplifting","set_colony_designation","clear_colony_designation","ascend_colony","resettle_pop","set_job_limit","set_automated_job_limit","set_favorite_job","retrofit_fleet_template","set_system_restriction","auto_research"};
constexpr bool queuedDomainAction(std::string_view action) noexcept {
    return action=="lock_bypass"||action=="active_reconnaissance"||action=="assist_detection"||action=="terraform_fleet"||
           action=="explore_astral_rift"||action=="initiate_cosmic_storm"||action=="sustain_cosmic_storm"||
           action=="send_gravity_snare"||action=="use_planet_killer";
}
constexpr unsigned domesticFlag(std::string_view action){
    if(action=="set_system_restriction")return exploration;
    if(action=="auto_research")return policy;
    if(additional::Has(action)){
        if(action=="leave_archaeological_site"||action=="cancel_special_project"||action.ends_with("_first_contact"))return situation;
        if(action=="downgrade_starbase"||action=="dismantle_starbase"||action=="overclock_megastructure"||
           action=="build_megastructure_module"||action=="dismantle_megastructure_module")return queueManagement;
        if(queuedDomainAction(action)||action=="switch_fleet_mission"||action=="set_fleet_automation"||action=="set_bombardment_stance"||
           action=="set_ship_design_upgrade_target"||action.ends_with("_fleet_template")||
           action=="disband_fleet"||action=="set_force_evasive_pathfinding"||action=="toggle_fleet_rally_troops"||
           action.ends_with("_cloaking")||action=="set_space_fauna_growth_stance")return militaryExtended;
        return policy;
    }
    if(action=="create_species_template"||action=="modify_species_template"||action=="delete_species_template"||
       action=="apply_species_template"||action=="reform_government_civics")return policy;
    if(action=="cast_vote"||galactic_orders::Recognized(action))return voting;
    if(action=="retrofit_fleet_template")return militaryExtended;
    if(action=="start_spy_operation"||action=="cancel_spy_operation"||action=="set_spy_operation_auto_accept")return situation;
    if(action=="set_army_deploy_in_orbit"||action=="set_army_builder_inclusion")return armyExtended;
    if(action=="auto_ship_design"||action=="delete_ship_design")return adapter("create_ship_design");
    if(action=="activate_astral_action"||action=="activate_artifact_action"||action=="shroud_delve"||
       action=="select_active_tenet"||action=="reroll_tenets"||action=="ideology_action"||action=="cancel_ideology_action")return policy;
    if(action=="set_species_right"||action=="set_default_species_right"||action=="reset_species_rights"||action=="set_default_species"||action=="begin_uplifting"||action=="policy"||action=="edict_add"||action=="edict_remove"||action=="activate_relic"||
       action=="set_council_agenda"||action=="finish_council_agenda"||action=="finish_council_agenda_early")return policy;
    if(action=="hire_leader"||action=="dismiss_leader"||action=="choose_leader_trait"||action=="set_autopick_leader_traits")return hiring;
    // Same CAssignLeaderCommand observer as the first-ship scientist assignment.
    if(action=="assign_fleet_leader"||action=="unassign_fleet_leader"||
       action=="assign_envoy"||action=="recall_envoy"||action=="change_envoy_task"||action=="assign_first_contact"||action=="assign_governor"||action=="assign_general"||action=="assign_council"||
       action=="unassign_governor"||action=="unassign_general"||action=="unassign_council")return scientistExtended;
    if(action=="tradition"||action=="ascension_perk")return tradition;
    if(action=="situation"||action=="start_special_project"||action=="track_event_chain"||action=="pin_event_chain")return situation;
    if(action=="market_trade"||action=="monthly_trade_add"||action=="monthly_trade_update"||action=="monthly_trade_remove")return marketOrders;
    if(action=="starbase_construction"||action=="starbase_dismantle"||action=="starbase_upgrade_platforms"||
       action=="start_terraforming"||action=="cancel_terraforming")return queueManagement;
    if(action=="set_colony_designation"||action=="clear_colony_designation")return queueManagement;
    if(action=="ascend_colony"||action=="resettle_pop"||action=="set_job_limit"||action=="set_automated_job_limit"||action=="set_favorite_job")return queueManagement;
    if(action=="toggle_building"||action=="destroy_building"||action=="downgrade_building"||action=="destroy_district"||action=="enact_decision")return queueManagement;
    if(action=="cancel_queue"||action=="raise_queue"||action=="lower_queue")return queueManagement;
    return 0;
}
inline unsigned required(std::string_view method,const J& args){
    auto bit=adapter(method);
    if(method=="order_military_action"&&args.value("action","")!="stance")bit|=militaryExtended;
    if(method=="order_army_action"&&args.value("action","")!="move")bit|=armyExtended;
    if(method=="order_survey"&&args.contains("action")&&args.at("action")!="survey")
        bit|=args.at("action")=="assign_scientist"?scientistExtended:exploration;
    if(method=="order_fleet_move"&&(navigation::IsAction(args.value("action",""))||args.value("action","")=="cancel"))bit|=exploration;
    if(method=="set_domain_control")bit|=domesticFlag(args.value("action",""));
    return bit;
}
inline J supportedActions(std::string_view method,unsigned adapters=mask){
    if(!(adapters&adapter(method)))return J::array();
    if(method=="order_army_action")return adapters&armyExtended?J::array({"move","embark","embark_all","disband","land","invade","retreat"}):J::array({"move"});
    if(method=="order_military_action")return adapters&militaryExtended?
        J::array({"stance","retreat","merge","split_template","split_ship","template_add_one","template_remove_one","upgrade","reinforce","repair","return_to_base","direct_attack","follow_fleet","clear_orders","go_mia","set_home_base"}):J::array({"stance"});
    if(method=="order_fleet_move")return adapters&exploration?
        J::array({"move","orbit_planet","use_bypass","explore_bypass","cancel"}):J::array({"move"});
    if(method=="order_survey"){
        J actions=J::array({"survey"});
        if(adapters&scientistExtended)actions.push_back("assign_scientist");
        if(adapters&exploration){actions.push_back("auto_survey");actions.push_back("research_anomaly");actions.push_back("excavate_site");actions.push_back("collect_data");}
        return actions;
    }
    if(method=="order_build_special_expansion")return J::array({"build","upgrade","cancel","dismantle","abort_dismantle"});
    if(method=="set_domain_control"){
        J actions=J::array();
        for(auto key:additional::names)if(adapters&domesticFlag(key))actions.push_back(key);
        for(const auto* key:domesticNames)if(adapters&domesticFlag(key))actions.push_back(key);
        if(adapters&voting)for(const auto* key:galactic_orders::Actions)actions.push_back(key);
        if(adapters&adapter("create_ship_design"))actions.push_back("delete_ship_design");
        if(adapters&situation)for(const auto* key:{"start_special_project","track_event_chain","pin_event_chain"})actions.push_back(key);
        if(adapters&policy){
            for(const auto* verb:{"activate_astral_action","activate_artifact_action","shroud_delve","select_active_tenet","reroll_tenets","ideology_action","cancel_ideology_action",
                "activate_relic","set_council_agenda","finish_council_agenda","finish_council_agenda_early",
                "create_species_template","modify_species_template","delete_species_template","apply_species_template","reform_government_civics"})
                actions.push_back(verb);
        }
        if(adapters&armyExtended){
            actions.push_back("set_army_deploy_in_orbit");
            actions.push_back("set_army_builder_inclusion");
        }
        if(adapters&queueManagement){
            actions.push_back("starbase_upgrade_platforms");
            actions.push_back("start_terraforming");
            actions.push_back("cancel_terraforming");
        }
        return actions;
    }
    return J::array();
}
inline bool reconcileProposal(const J& args,const J& v,J& out){
    if(!yes(v,"proposal_exact")||!v.contains("proposal_id")||!v.at("proposal_id").is_string()||
       !v.contains("proposal_actor_id")||!v.contains("proposal_recipient_id")||!out.contains("country_id")||
       !v.contains("proposal_state")||!v.at("proposal_state").is_string())return false;
    if(!sameTrade(out,v))return false;
    const bool reply=args.contains("proposal_id");
    if(reply){
        if(args.at("proposal_id")!=v.at("proposal_id")||!args.contains("actor_id")||
           args.at("actor_id")!=v.at("proposal_actor_id")||out.at("country_id")!=v.at("proposal_recipient_id")||
           !args.contains("accept")||!args.at("accept").is_boolean()||!v.contains("response_confirmed")||
           !v.contains("proposal_accepted"))return false;
        if(v.at("proposal_accepted").is_null()){
            if(!yes(args,"accept")||v.at("response_confirmed")!=false||!tradeVoteIdentity(v)||
               v.at("trade_vote_side")!="recipient"||
               !(invitationBallotClosed(v)||(v.at("proposal_state")=="pending"&&v.at("trade_vote_state")=="pending")))return false;
        }else if(!yes(v,"response_confirmed")||args.at("accept")!=v.at("proposal_accepted"))return false;
    }else{
        if(!args.contains("target_country_id")||args.at("target_country_id")!=v.at("proposal_recipient_id")||
           out.at("country_id")!=v.at("proposal_actor_id")||v.contains("response_confirmed"))return false;
        if(args.contains("action")&&(!v.contains("action_key")||args.at("action")!=v.at("action_key")))return false;
        if(args.contains("war_id")&&(!v.contains("war_id")||args.at("war_id")!=v.at("war_id")))return false;
        if(args.contains("favors")&&(!v.contains("favors")||v.at("favors")!=args.at("favors")))return false;
        if(args.value("action","")=="action_sow_peace"&&(!v.contains("stacks")||
           args.value("stacks",1u)!=v.at("stacks")))return false;
        if(args.contains("federation")&&(!v.contains("federation")||args.at("federation")!=v.at("federation")))return false;
        if(args.contains("trade")&&(!v.contains("trade")||args.at("trade")!=v.at("trade")))return false;
        if(args.contains("deal_id")&&(!v.contains("deal_id")||args.at("deal_id")!=v.at("deal_id")))return false;
        if(args.contains("agreement")){
            const auto& terms=args.at("agreement");
            if(!terms.is_object()||!v.contains("agreement_terms"))return false;
            if(terms.contains("agreement_id")&&(!v.contains("source_agreement_id")||
               terms.at("agreement_id")!=v.at("source_agreement_id")))return false;
            if(diplomatic_agreements::Identity(terms)!=v.at("agreement_terms"))return false;
        }
    }
    if(out.contains("proposal_id")&&out.at("proposal_id")!=v.at("proposal_id"))return false;
    if(out.contains("recipient_proposal_id")&&!out.at("recipient_proposal_id").is_null()&&
       (!v.contains("recipient_proposal_id")||out.at("recipient_proposal_id")!=v.at("recipient_proposal_id")))return false;
    if(out.contains("proposal_state")&&out.at("proposal_state")!="pending"&&
       out.at("proposal_state")!=v.at("proposal_state"))return false;
    if(!sameFollowup(out,v)||(yes(out,"completion_confirmed")&&!proposalComplete(v)))return false;
    out.update(fields(v));
    proposalResult(out);
    const auto state=v.value("proposal_state","");
    const bool done=yes(out,"completion_confirmed");
    const bool answered=state=="accepted"||state=="rejected";
    out["native_accepted"]=true;
    out["readback_confirmed"]=done;
    out["operation_confirmed"]=answered&&(reply?yes(v,"response_confirmed"):state=="accepted"&&(!v.contains("war_id")||done));
    out["operation_phase"]=done?"completed":invitationBallotClosed(v)?(state=="ballot_failed"?"failed":"expired"):
        state=="expired"?"expired":state=="rejected"?"rejected":
        state=="accepted"?(v.contains("war_id")?"accepted":"response_confirmed"):
        state=="pending"?"submitted":"outcome_unknown";
    if(const auto phase=proposalFollowPhase(out))out["operation_phase"]=phase;
    out["status"]=out.at("operation_phase");
    return true;
}
// Both Execute callbacks compared the whole queue before publishing this
// record. Verify the command, item generation and direction here too. Large
// queues retain the local context of the changed index on the control wire.
inline bool queueTransition(const J& effect,const J& args,J& result){
    const auto action=args.value("action","");
    if(!yes(effect,"completed")||!yes(effect,"full_queue_transition_verified")||
       effect.value("action","")!=action||!yes(args,"commit")||!effect.contains("before")||!effect.contains("after"))return false;
    const auto id=[](const J& row,const char* key)->std::uint32_t{
        if(!row.contains(key)||!row.at(key).is_number_integer()||row.at(key)<0||row.at(key)>=UINT32_MAX)return UINT32_MAX;
        return row.at(key).get<std::uint32_t>();
    };
    const auto& before=effect.at("before");const auto& after=effect.at("after");
    const auto item=id(args,"queue_item_id"),queue=id(effect,"queue_id");
    if(item==UINT32_MAX||queue==UINT32_MAX||id(effect,"queue_item_id")!=item||
       id(before,"queue_item_id")!=item||id(after,"queue_item_id")!=item||
       id(before,"queue_id")!=queue||id(after,"queue_id")!=queue||!yes(before,"item_exists"))return false;
    auto size=id(before,"queue_length"),pos=id(before,"position"),next=id(after,"position");
    const bool cancel=action=="cancel_queue",raise=action=="raise_queue";
    if(size>65536||pos>=size||id(after,"queue_length")!=size-static_cast<unsigned>(cancel)||
       !after.contains("item_exists")||after.at("item_exists")!=!cancel)return false;
    if(cancel){
        if(!yes(effect,"cancellation_confirmed")||!after.contains("position")||!after.at("position").is_null())return false;
        if(yes(effect,"reinforcement_cancellation")&&
           (id(effect,"reinforcement_fleet_id")==UINT32_MAX||id(effect,"reinforcement_template_id")==UINT32_MAX||
            id(effect,"paid_design_id")==UINT32_MAX||id(effect,"paid_stage_index")>=32||
            effect.value("refund_scope","")!="single_queue_item"||effect.contains("original_operation_id")))return false;
        if(yes(effect,"refund_confirmed")&&(!yes(effect,"refund_matches_reserved")||!effect.contains("refund_raw")||
            !effect.at("refund_raw").is_object()||effect.at("refund_raw").empty()||
            !effect.contains("reserved_resources_raw")||effect.at("refund_raw")!=effect.at("reserved_resources_raw")))return false;
    }else if(next>=size||(raise?(!pos||next!=pos-1):action!="lower_queue"||next!=pos+1))return false;
    const auto cell=[&](const J& state,unsigned index){
        const bool whole=state.contains("items");
        auto start=whole?0u:id(state,"context_offset");
        const auto* name=whole?"items":"context_items";
        if(index<start||!state.contains(name)||!state.at(name).is_array()||index-start>=state.at(name).size())return UINT32_MAX;
        const auto& value=state.at(name).at(index-start);
        if(!value.is_number_integer()||value<0||value>=UINT32_MAX)return UINT32_MAX;
        return value.get<std::uint32_t>();
    };
    if(cell(before,pos)!=item)return false;
    if(cancel){
        if(pos+1<size&&(cell(before,pos+1)==UINT32_MAX||cell(after,pos)!=cell(before,pos+1)))return false;
        if(pos&&(cell(before,pos-1)==UINT32_MAX||cell(after,pos-1)!=cell(before,pos-1)))return false;
    }else if(cell(after,next)!=item||cell(before,next)==item||cell(before,next)==UINT32_MAX||
             cell(after,pos)!=cell(before,next))return false;
    for(auto key:{"queue_id","queue_item_id","action","cancellation_confirmed","full_queue_transition_verified",
                  "reserved_resources_raw","refund_confirmed","refund_matches_reserved","refund_raw","stockpile_delta_raw"})
        if(effect.contains(key))result[key]=effect.at(key);
    if(cancel&&yes(effect,"reinforcement_cancellation"))
        for(auto key:{"reinforcement_cancellation","reinforcement_fleet_id","reinforcement_template_id",
                      "paid_design_id","paid_stage_index","refund_scope"})result[key]=effect.at(key);
    return true;
}
// The complete ship lists are compared in effectReceipt. Groups are
// bounded navigation hints and must reconcile with the underlying result.
inline bool refitGroups(const J& e,const J& target,std::size_t pending){
    if(!e.contains("refit_groups")||!e.at("refit_groups").is_array()||!e.contains("refit_group_count")||
       !e.at("refit_group_count").is_number_unsigned()||!e.contains("refit_groups_truncated")||
       !e.contains("pending_physical_refit_count")||e.at("pending_physical_refit_count")!=pending)return false;
    const auto groups=e.at("refit_group_count").get<std::size_t>();
    if(groups>pending||e.at("refit_groups").size()!=(std::min)(groups,std::size_t(16))||
       e.at("refit_groups_truncated")!=(groups>16))return false;
    std::size_t shown{};
    for(const auto& row:e.at("refit_groups")){
        if(!row.contains("fleet_id")||!row.contains("target_design_id")||row.at("target_design_id")!=target||
           !row.contains("pending_ship_count")||!row.at("pending_ship_count").is_number_unsigned()||
           !row.contains("ship_ids")||!row.at("ship_ids").is_array()||!row.contains("ship_ids_truncated"))return false;
        const auto count=row.at("pending_ship_count").get<std::size_t>();
        if(!count||count>pending-shown||row.at("ship_ids").size()!=(std::min)(count,std::size_t(4))||
           row.at("ship_ids_truncated")!=(count>4))return false;
        shown+=count;
    }
    return groups>16?shown<pending:shown==pending;
}
// The wire command describes the finished design, not the editor's source.
// Both observers must agree on the complete layout before comparing its
// first stage with the requested hull. Large layouts use a string table.
inline bool matchesDesignHull(const J& action,const J& hull){
    if(!hull.is_string()||hull.get_ref<const std::string&>().empty()||
       !action.contains("layout")||!action.at("layout").is_array()||action.at("layout").empty())return false;
    const auto& first=action.at("layout").at(0);
    if(first.is_array())return !action.contains("layout_encoding")&&first.size()==3&&first.at(0)==hull;
    if(!first.is_object()||action.value("layout_encoding","")!="ordered_string_table_and_stage_refs"||
       !first.contains("keys")||!first.at("keys").is_array()||
       !first.contains("stage")||!first.at("stage").is_array()||first.at("stage").size()!=3)return false;
    const auto& index=first.at("stage").at(0);
    const auto& keys=first.at("keys");
    return index.is_number_integer()&&index>=0&&index<keys.size()&&keys.at(index.get<std::size_t>())==hull;
}
inline bool effectReceipt(const J& h,const J& p,const J& args,J& out){
    if(!h.contains("paired_action")||!h.at("paired_action").is_object()||!p.contains("paired_action")||
       !p.contains("effect")||!h.contains("effect")||h.at("effect")!=p.at("effect")||
       !h.at("effect").is_object()||h.at("effect").empty()||!yes(h.at("effect"),"observed")||
       h.at("paired_action")!=p.at("paired_action")||h.at("paired_action").empty()||
       !h.contains("method")||!adapter(h.at("method").get<std::string>()))return false;
    auto requested=args;
    for(auto key:{"p0","confirm","country_id","expected_world_id","expected_control_version"})requested.erase(key);
    if(h.at("method")=="set_domain_control"){
        const auto verb=requested.value("action","");
        if(additional::Has(verb)){
            const auto& e=h.at("effect");
            if(!yes(requested,"commit")||h.at("paired_action")!=requested||!yes(e,"completed")||
                !yes(e,"readback_confirmed")||!yes(e,"completion_confirmed")||!e.contains("completion_scope")||
                e.at("completion_scope")!=verb||!e.contains("country_id")||!h.contains("country_id")||
                !p.contains("country_id")||h.at("country_id")!=e.at("country_id")||p.at("country_id")!=e.at("country_id")||
                (args.contains("country_id")&&args.at("country_id")!=e.at("country_id"))||
                !e.contains("step")||!e.contains("hours"))return false;
            for(const auto& [k,v]:requested.items())
                if(k!="commit"&&(!e.contains(k)||e.at(k)!=v))return false;
            if(verb=="set_fleet_automation"){
                if(!e.contains("automation_group")||!e.at("automation_group").is_number_integer()||
                   !e.contains("automation_keys")||!e.contains("previous_automation_keys")||
                   e.at("automation_keys")==e.at("previous_automation_keys")||!e.contains("defaults_cleared")||
                   e.at("defaults_cleared")!=e.at("automation_keys").empty())return false;
                for(const char* k:{"automation_keys","previous_automation_keys"}){
                    if(!e.contains(k)||!e.at(k).is_array())return false;
                    out[k]=e.at(k);
                }
            }
            for(const auto& [k,v]:e.items())if(v.is_primitive()&&k!="step"&&k!="hours"&&k!="observed")out[k]=v;
        }
        if(verb=="set_system_restriction"||verb=="auto_research"){
            const auto& e=h.at("effect");
            const bool system=verb=="set_system_restriction";
            const char* target=system?"system_id":"area";
            const char* value=system?"restricted":"enabled";
            const char* prior=system?"previous_restricted":"previous_enabled";
            const char* preserved=system?"other_restrictions_preserved":"other_areas_preserved";
            const auto ref=[](const J& row,const char* key){
                const auto i=row.find(key);
                return i!=row.end()&&i->is_number_integer()&&*i>=0&&*i<UINT32_MAX;
            };
            if(requested.size()!=4||!yes(requested,"commit")||h.at("paired_action")!=requested||
               !ref(h,"country_id")||!ref(p,"country_id")||!ref(e,"country_id")||!ref(e,"step")||!ref(e,"hours")||
               h.at("country_id")!=p.at("country_id")||h.at("country_id")!=e.at("country_id")||
               (args.contains("country_id")&&args.at("country_id")!=e.at("country_id"))||
               !yes(e,"completed")||!yes(e,"completion_confirmed")||!yes(e,"readback_confirmed")||
               !e.contains("action")||e.at("action")!=verb||
               !e.contains("completion_scope")||e.at("completion_scope")!=(system?"system_restriction":"auto_research")||
               !requested.contains(target)||!e.contains(target)||e.at(target)!=requested.at(target)||
               !requested.contains(value)||!requested.at(value).is_boolean()||!e.contains(value)||e.at(value)!=requested.at(value)||
               !e.contains(prior)||e.at(prior)!=!requested.at(value).get<bool>()||!yes(e,preserved))return false;
            if(system){
                if(!ref(requested,target)||!ref(e,target))return false;
            }else if(e.at(target)!="physics"&&e.at(target)!="society"&&e.at(target)!="engineering")return false;
            for(auto key:{target,value,prior,preserved,"completion_scope","readback_confirmed"})out[key]=e.at(key);
        }
        if(verb=="retrofit_fleet_template"){
            const auto& e=h.at("effect");
            if(h.at("paired_action")!=requested||!yes(requested,"commit")||!yes(e,"completed")||
               !yes(e,"template_retrofit_confirmed")||!yes(e,"all_source_stages")||!yes(e,"template_capacity_preserved")||
               !yes(e,"paid_payloads_preserved")||!yes(e,"readback_confirmed")||!yes(e,"completion_confirmed")||
               !e.contains("country_id")||!h.contains("country_id")||e.at("country_id")!=h.at("country_id")||
               !e.contains("retrofit")||!e.at("retrofit").is_object())return false;
            for(auto key:{"action","template_id","design_id","target_design_id"})
                if(!requested.contains(key)||!e.contains(key)||e.at(key)!=requested.at(key))return false;
            const auto& proof=e.at("retrofit");
            for(auto key:{"stages","ships","paid_rows"})if(!proof.contains(key)||!proof.at(key).is_array())return false;
            if(proof.at("stages").empty()||!e.contains("paid_targets_updated")||
               proof.at("paid_rows").size()!=e.at("paid_targets_updated"))return false;
            if(!yes(e,"physical_hulls_preserved")||!yes(e,"native_hull_selection_verified")||
               !e.contains("physical_refit_confirmed")||e.at("physical_refit_confirmed")!=false)return false;
            const auto& target=requested.at("target_design_id");
            std::size_t pending{},rebound{},cleared{},retained{};
            for(const auto& row:proof.at("ships")){
                if(!row.is_array()||row.size()!=8||!row.at(7).is_boolean())return false;
                const bool changed=row.at(3)!=row.at(5)||row.at(4)!=row.at(6);
                if(row.at(7)==false){
                    if(changed)return false;
                }else if(!changed){
                    if(row.at(4)!=requested.at("design_id"))return false;
                    ++retained;
                }else if(row.at(3)!=row.at(5)){
                    if(row.at(5)!=target||!row.at(6).is_null())return false;
                    ++rebound;
                }else if(row.at(5)==target){
                    if(!row.at(6).is_null())return false;
                    ++cleared;
                }else{
                    if(row.at(6)!=target)return false;
                    ++pending;
                }
            }
            if(!refitGroups(e,target,pending)||!e.contains("installed_design_ids_changed")||
               e.at("installed_design_ids_changed")!=rebound||!e.contains("native_equivalent_rebindings")||
               e.at("native_equivalent_rebindings")!=rebound||!e.contains("pending_targets_cleared")||
               e.at("pending_targets_cleared")!=cleared||!e.contains("equivalent_pending_targets_retained")||
               e.at("equivalent_pending_targets_retained")!=retained||!e.contains("ship_targets_updated")||
               e.at("ship_targets_updated")!=pending+rebound+cleared)return false;
            out.update(fields(e));
        }
        if(verb=="cast_vote"||galactic_orders::Recognized(verb)){
            const auto& e=h.at("effect");
            if(!yes(requested,"commit")||h.at("paired_action")!=requested||!yes(e,"completed")||
               !e.contains("confirmation_scope")||!e.at("confirmation_scope").is_string()||e.at("confirmation_scope")=="")return false;
            const auto id=[&](const char* field){
                return e.contains(field)&&e.at(field).is_number_integer()&&e.at(field)>=0&&e.at(field)<UINT32_MAX;
            };
            if(verb!="cast_vote"&&(!id("country_id")||!h.contains("country_id")||e.at("country_id")!=h.at("country_id")||
               !yes(e,"readback_confirmed")||!yes(e,"completion_confirmed")))return false;
            for(const auto& [key,value]:requested.items()){
                if(key=="commit"||(key=="action"&&verb=="cast_vote"))continue;
                if(!e.contains(key)||e.at(key)!=value)return false;
            }
            const bool membership=verb=="join_community"||verb=="leave_community";
            if(!membership&&(!id("resolution_id")||!e.contains("resolution_key")||
               !e.at("resolution_key").is_string()||e.at("resolution_key")==""))return false;
            if(verb=="cast_vote"||verb=="support_proposed_resolution"||verb=="oppose_proposed_resolution"||
               verb=="remove_support_for_proposed_resolution"){
                if(!yes(e,"vote_recorded")||!yes(e,"other_ballots_preserved")||
                   !yes(e,"subject_rights_verified")||!id("linked_subject_count")||
                   (e.at("linked_subject_count")!=0&&!yes(e,"linked_subject_votes_confirmed")))return false;
                if(verb!="cast_vote"&&e.value("vote","")!=(verb=="support_proposed_resolution"?"support":
                    verb=="oppose_proposed_resolution"?"oppose":"abstain"))return false;
                out["completion_basis"]="native_ballot_recorded";
            }else if(verb=="propose_resolution"){
                if(!yes(e,"proposal_registered"))return false;
            }else if(verb=="withdraw_proposed_resolution"){
                if(!yes(e,"proposal_withdrawn"))return false;
            }else if(verb=="propose_emergency_measure"){
                if(!yes(e,"emergency_session_started"))return false;
            }else if(verb=="veto_resolution"||verb=="end_senate_session"){
                if(!yes(e,verb=="veto_resolution"?"veto_confirmed":"session_ended")||
                   !e.contains("resolution_outcome")||e.at("resolution_outcome").is_null())return false;
            }else if(verb=="freeze_proposed_resolution"){
                if(!e.contains("freeze_date_hours_raw")||!e.at("freeze_date_hours_raw").is_number_integer())return false;
            }else if(membership){
                if(!e.contains("is_member")||e.at("is_member")!=(verb=="join_community"))return false;
            }else if(verb=="set_galactic_focus"){
                if(!yes(e,"galactic_focus_confirmed")||e.value("resolution_outcome","")!="passed"||
                   e.at("confirmation_scope")!="focus_resolution_passed"||!e.contains("pass_date_hours_raw")||
                   !e.at("pass_date_hours_raw").is_number_integer())return false;
            }else if(verb=="borrow_diplo_weight_for_resolution"){
                if(!yes(e,"favors_applied")||!requested.contains("favors")||!requested.at("favors").is_array()||
                   requested.at("favors").empty()||requested.at("favors").size()>128)return false;
            }else return false;
            out.update(fields(e));
        }
        if((verb=="cancel_queue"||verb=="raise_queue"||verb=="lower_queue")&&
           !queueTransition(h.at("effect"),requested,out))return false;
        if(colony_receipt::Handles(verb)){
            const auto& e=h.at("effect");
            if(!colony_receipt::Transition(requested,e))return false;
            out.update(fields(e));
        }
        if(verb=="enact_decision"){
            const auto& e=h.at("effect");
            const auto ref=[&](const char* k){return e.contains(k)&&e.at(k).is_number_integer()&&e.at(k)>=0&&e.at(k)<UINT32_MAX;};
            if(e.value("action","")!=verb||!ref("colony_id")||!ref("carrier_id")||!ref("carrier_type")||e.at("carrier_type")>1||
               !requested.contains("colony_id")||e.at("colony_id")!=requested.at("colony_id")||
               !requested.contains("decision_key")||!e.contains("decision_key")||e.at("decision_key")!=requested.at("decision_key")||
               !e.contains("queued")||!e.at("queued").is_boolean())return false;
            if(yes(e,"queued")){
                if(!yes(e,"queue_append_confirmed")||yes(e,"completed")||yes(e,"decision_effect_returned")||
                   !ref("queue_id")||!ref("queue_item_id"))return false;
                out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false},
                    {"queue_item_confirmed",true},{"queued_effect_verified",true},{"lifecycle_phase","queued"},
                    {"late_readback_eligible",true}});
            }else{
                if(!yes(e,"completed")||!yes(e,"decision_effect_returned")||yes(e,"queue_append_confirmed")||
                   e.contains("queue_item_id"))return false;
                out.update({{"completion_basis","native_decision_effect_returned"},{"lifecycle_phase","completed"}});
            }
            for(auto k:{"action","queue_id","queue_item_id","colony_id","queue_append_confirmed","decision_key",
                        "decision_effect_returned","carrier_id","carrier_type","queued","charge_confirmed","cost_raw",
                        "charge_matches_quote","stockpile_delta_raw","unquoted_delta_raw","reserved_resources_raw","charge_raw",
                        "charge_window","work_done_raw","work_required_raw"})
                if(e.contains(k))out[k]=e.at(k);
        }
    }
    if(h.at("method")=="set_domain_control"&&empire_reforms::Kind(requested.value("action",""))){
        if(!empire_reforms::Reconcile(requested,h.at("paired_action"),h.at("effect"),out))return false;
        if(requested.value("action","")=="apply_species_template")
            out.update({{"dual_project_observed",true},{"late_readback_eligible",true}});
        return true;
    }
    if(h.at("method")=="resolve_event"){
        const auto& e=h.at("effect");
        const auto& native=h.at("paired_action");
        const auto& keys=choice_receipt::schema(requested);
        if(requested.value(keys.stage,"")!="archive"||!requested.contains("option_index")||
           !h.contains("archive_option_intent")||h.at("archive_option_intent")!=requested.at("option_index")||
           !yes(e,keys.confirmed)||!yes(e,"completed")||!choice_receipt::Keys::id(e,"event_definition")||
           !choice_receipt::Keys::id(e,"step")||!choice_receipt::Keys::id(e,"hours")||
           !keys.same(native,e)||!e.contains("event_instance_id")||!native.contains("event_instance_id")||
           native.at("event_instance_id")!=e.at("event_instance_id"))return false;
        const auto option=requested.at("option_index");
        requested.erase("option_index");
        if(requested!=native)return false;
        keys.copy(out,e);
        out.update({{"paired_action",native},{"effect",e},{keys.stage,"archive"},
            {"event_instance_id",e.at("event_instance_id")},{"event_definition",e.at("event_definition")},{"option_index",option},
            {keys.confirmed,true},{keys.submitted,false},{"resolution_confirmed",false},
            {keys.archiveStep,e.at("step")},{keys.archiveHours,e.at("hours")},
            {"execution_stage",keys.archiveExecution},{"completion_confirmed",true}});
        return true;
    }
    if(h.at("method")=="order_military_action"&&fleet_group::Handles(requested.value("action","")))
        return fleet_group::Reconcile(requested,h.at("paired_action"),h.at("effect"),out);
    if(h.at("method")=="order_military_action"&&requested.value("action","")=="merge"){
        const auto merge=fleet_merge::Parse(requested);
        if(!merge)return false;
        requested=merge->payload();
        const auto& effect=h.at("effect");
        if(!yes(effect,"merge_queue_transition_verified")||!yes(effect,"primary_queue_transition_verified")||
           !effect.contains("cancel_orders")||effect.at("cancel_orders")!=merge->cancel||
           !effect.contains("merge_fleet_ids")||effect.at("merge_fleet_ids").size()!=merge->count)return false;
        for(unsigned i=0;i<merge->count;++i)if(effect.at("merge_fleet_ids").at(i)!=merge->fleets[i])return false;
    }
    if(h.at("method")=="order_military_action"){
        const auto action=requested.value("action","");
        const auto& e=h.at("effect");
        if(action=="merge"||action=="split_template"||action=="split_ship"){
            if(!yes(e,"original_regroup_verified")||!requested.contains("fleet_id")||!e.contains("fleet_id")||
               e.at("fleet_id")!=requested.at("fleet_id")||e.value("action","")!=action||!e.contains("native_regroup_witness"))return false;
            const auto& witness=e.at("native_regroup_witness");
            if(!witness.contains("hulls")||!witness.at("hulls").is_array()||witness.at("hulls").empty()||
               !e.contains("original_ship_count")||witness.at("hulls").size()!=e.at("original_ship_count")||
               !witness.contains("fleets")||!e.contains("original_fleet_templates")||witness.at("fleets")!=e.at("original_fleet_templates"))
                return false;
            if(action=="split_ship"&&(!requested.contains("ship_id")||!e.contains("ship_id")||e.at("ship_id")!=requested.at("ship_id")))return false;
            if(yes(e,"completed")){
                if(!yes(e,"readback_confirmed")||!e.contains("verified_ship_count")||
                   e.at("verified_ship_count")!=e.at("original_ship_count")||!e.contains("result_fleet_templates")||
                   e.at("result_fleet_templates").size()!=(action=="merge"?1u:2u))return false;
            }else if(action!="merge"||e.value("naval_stage","")!="accepted")return false;
            out.update(fields(e));
            out.update({{"native_accepted",true},{"dual_fleet_roster_confirmed",true},
                {"status",yes(e,"completed")?"completed":"accepted"},{"readback_confirmed",yes(e,"completed")}});
        }else if(action=="set_home_base"){
            // Both observers decoded the actual template/ref and manual bit.
            // The caller supplies just the fleet and station, never a template.
            const auto ref=[](const J& row,const char* key){
                return row.contains(key)&&row.at(key).is_number_integer()&&row.at(key)>=0&&row.at(key)<UINT32_MAX;
            };
            if(requested.size()!=3||!ref(requested,"fleet_id")||!ref(requested,"starbase_id")||
               !ref(h,"country_id")||!ref(p,"country_id")||!ref(e,"country_id")||
               e.at("country_id")!=h.at("country_id")||e.at("country_id")!=p.at("country_id")||
               !ref(e,"fleet_id")||e.at("fleet_id")!=requested.at("fleet_id")||
               !ref(e,"starbase_id")||e.at("starbase_id")!=requested.at("starbase_id")||
               !ref(e,"home_starbase_id")||e.at("home_starbase_id")!=e.at("starbase_id")||
               !ref(e,"home_station_ship_id")||!ref(e,"template_id")||
               !e.contains("previous_home_starbase_id")||(!e.at("previous_home_starbase_id").is_null()&&
                 (!ref(e,"previous_home_starbase_id")||e.at("previous_home_starbase_id")==e.at("home_starbase_id")))||
               e.value("action","")!=action||!yes(e,"completed")||!yes(e,"readback_confirmed")||
               !yes(e,"same_frame_readback")||e.value("naval_stage","")!="completed"||
               e.value("completion_basis","")!="same_template_home_starbase"||
               !e.contains("manual_template")||!e.at("manual_template").is_boolean()||
               !e.contains("manual_template_before")||e.at("manual_template_before")!=e.at("manual_template")||
               !yes(e,"manual_template_unchanged")||!yes(e,"template_quantities_unchanged")||
               !yes(e,"queued_items_unchanged")||!ref(e,"desired_ship_count")||!ref(e,"paid_queue_count"))return false;
            requested.update({{"template_id",e.at("template_id")},{"manual_template",e.at("manual_template")}});
            if(requested!=h.at("paired_action"))return false;
            out.update(fields(e));
            out.update({{"status","completed"},{"native_accepted",true},{"readback_confirmed",true}});
        }else if(action=="repair"||action=="return_to_base"||action=="reinforce"||action=="retreat"){
            if(!requested.contains("fleet_id")||!e.contains("fleet_id")||e.at("fleet_id")!=requested.at("fleet_id")||
               e.value("action","")!=action)return false;
            if(action=="reinforce"&&(!e.contains("new_queue_items")||!reinforcementRefs(e.at("new_queue_items"))||
                e.at("new_queue_items").empty()||!e.contains("template_id")||!e.at("template_id").is_number_integer()||
                e.at("template_id")<0||e.at("template_id")>=UINT32_MAX))return false;
            if(action=="retreat"&&!yes(e,"left_combat"))return false;
            if((action=="repair"||action=="return_to_base")&&(!e.contains("native_order_id")||
               e.value("order_token",0u)!=(action=="repair"?0x3052u:0x32c9u)))return false;
            out.update(fields(e));
            if(action=="retreat"&&yes(e,"completed")&&e.contains("completion"))out.update(fields(e.at("completion")));
            out.update({{"status",yes(e,"completed")?"completed":"accepted"},{"native_accepted",true},
                {"readback_confirmed",yes(e,"completed")}});
        }
    }
    if(h.at("method")=="order_military_action"&&requested.value("action","")=="upgrade"){
        const auto& e=h.at("effect");
        for(auto key:{"append_queue","replace_current"})if(requested.contains(key)&&!requested.at(key).is_boolean())return false;
        const bool replace=yes(requested,"replace_current");
        if((replace&&yes(requested,"append_queue"))||!yes(e,"order_acceptance_confirmed")||
           e.value("order_token",0u)!=0x3a9c||!e.contains("preceding_order_ids")||!e.at("preceding_order_ids").is_array()||
           !e.contains("native_order_ids")||!e.at("native_order_ids").is_array()||!e.contains("native_order_id")||
           !e.at("native_order_id").is_number_integer()||e.at("native_order_id")<0||e.at("native_order_id")>=UINT32_MAX||
           e.value("queue_mode","")!=(replace?"replace":"append"))return false;
        for(auto key:{"action","construction_queue_id","fleet_id"})
            if(!requested.contains(key)||!e.contains(key)||requested.at(key)!=e.at(key))return false;
        const auto& before=e.at("preceding_order_ids");
        if(!e.contains("native_upgrade_witness")||!e.at("native_upgrade_witness").contains("hulls")||
           !e.at("native_upgrade_witness").at("hulls").is_array()||e.at("native_upgrade_witness").at("hulls").empty())return false;
        out["original_ship_count"]=e.at("native_upgrade_witness").at("hulls").size();
        out["dual_fleet_roster_confirmed"]=true;
        if(before.size()>100||(!replace&&before.size()>=100))return false;
        auto expected=replace?J::array():before;
        for(const auto& prior:before)if(prior==e.at("native_order_id"))return false;
        expected.push_back(e.at("native_order_id"));
        if(expected!=e.at("native_order_ids"))return false;
        requested.erase("append_queue");requested.erase("replace_current");
        requested[replace?"replace_current":"append_queue"]=true;
        out.update(fields(e));
        out.update({{"native_accepted",true},{"status","accepted"},{"readback_confirmed",false}});
    }
    if(h.at("method")=="order_military_action"&&(requested.value("action","")=="template_add_one"||
       requested.value("action","")=="template_remove_one")){
        const auto& e=h.at("effect");
        if(!yes(e,"completed")||!yes(e,"installed_hulls_unchanged")||
           !yes(e,"manual_template")||!yes(e,"stages_and_upgrade_targets_unchanged")||
           !requested.contains("fleet_id")||!requested.contains("design_id")||
           !e.contains("native_template_witness"))return false;
        const auto& graph=e.at("native_template_witness");
        if(!graph.contains("hulls")||!graph.at("hulls").is_array()||graph.at("hulls").empty()||
           !graph.contains("paid")||!graph.at("paid").is_array()||!e.contains("reinforcements_queued")||
           graph.at("paid").size()!=e.at("reinforcements_queued"))return false;
        out["dual_template_references_confirmed"]=true;
        for(const char* field:{"fleet_id","design_id","template_id","stage_index","amount","desired_before","desired_after"})
            if(!e.contains(field)||!e.at(field).is_number_unsigned()||e.at(field)>=UINT32_MAX)return false;
        const auto amount=e.at("amount").get<Id>(),before=e.at("desired_before").get<Id>(),after=e.at("desired_after").get<Id>();
        const bool add=requested.at("action")=="template_add_one";
        if(!amount||amount>65536||before>65536||after>65536||e.at("stage_index")>=32||
           requested.at("fleet_id")!=e.at("fleet_id")||requested.at("design_id")!=e.at("design_id")||
           (add?before+amount!=after:after+amount!=before)||
           (requested.contains("amount")?requested.at("amount")!=amount:amount!=1)||
           (requested.contains("stage_index")&&requested.at("stage_index")!=e.at("stage_index"))||
           (requested.contains("expected_template_id")&&requested.at("expected_template_id")!=e.at("template_id"))||
           (requested.contains("expected_desired")&&requested.at("expected_desired")!=before))return false;
        const auto& paid=graph.at("paid");
        if(!add&&!after&&!paid.empty()){
            if(!yes(e,"template_paid_rows_removed")||!yes(e,"cancellation_confirmed")||
               !yes(e,"retained_queue_order_unchanged")||yes(e,"queued_items_unchanged")||yes(e,"paid_order_records_unchanged")||
               !e.contains("template_cancelled_item_count")||e.at("template_cancelled_item_count")!=paid.size()||
               !e.contains("reserved_resources_raw")||!e.at("reserved_resources_raw").is_object()||
               e.value("refund_scope","")!="template_batch"||e.value("refund_window","")!="native_template_execution")return false;
            J keys=J::array();
            Id previous=UINT32_MAX;
            for(const auto& record:paid){
                for(const auto key:{"queue_id","queue_item_id","design_id","stage_index","reinforcement_template_id"})
                    if(!record.contains(key)||!record.at(key).is_number_unsigned()||record.at(key)>=UINT32_MAX)return false;
                const auto id=record.at("queue_item_id").get<Id>();
                if((previous!=UINT32_MAX&&id<=previous)||record.at("stage_index")!=e.at("stage_index")||
                   record.at("reinforcement_template_id")!=e.at("template_id")||!record.contains("resources_raw")||
                   !record.at("resources_raw").is_object())return false;
                previous=id;
                keys.push_back(J::array({record.at("queue_id"),id,record.at("design_id"),record.at("stage_index")}));
            }
            if(keys.size()<=128?(!e.contains("template_cancelled_items")||e.at("template_cancelled_items")!=keys):
                                !yes(e,"template_cancelled_items_truncated"))return false;
            if(yes(e,"refund_confirmed")&&(!yes(e,"refund_matches_reserved")||e.at("reserved_resources_raw").empty()||
               !e.contains("refund_raw")||e.at("refund_raw")!=e.at("reserved_resources_raw")))return false;
            for(const char* field:{"template_paid_rows_removed","cancellation_confirmed","template_cancelled_item_count",
                   "template_cancelled_queue_count","template_cancelled_items","template_cancelled_items_truncated",
                   "retained_queue_order_unchanged","reserved_resources_raw","stockpile_delta_raw","refund_raw",
                   "refund_scope","refund_window","refund_matches_reserved","refund_confirmed"})
                if(e.contains(field))out[field]=e.at(field);
        }else if(!yes(e,"queued_items_unchanged")||!yes(e,"paid_order_records_unchanged")||
                 yes(e,"cancellation_confirmed")||yes(e,"template_paid_rows_removed"))return false;
        requested.update({{"amount",amount},{"stage_index",e.at("stage_index")},{"expected_desired",before},
                          {"expected_template_id",e.at("template_id")}});
        for(const char* field:{"fleet_id","design_id","template_id","stage_index","amount","desired_before","desired_after",
                               "reinforcements_queued","queued_items_unchanged","installed_hulls_unchanged","manual_template",
                               "stages_and_upgrade_targets_unchanged","paid_order_records_unchanged",
                               "template_size_before_raw","template_size_after_raw"})
            if(e.contains(field))out[field]=e.at(field);
    }
    if(h.at("method")=="order_army_action"&&(requested.value("action","")=="land"||requested.value("action","")=="invade")){
        const auto& effect=h.at("effect");
        const bool append=yes(requested,"append_queue"),replace=yes(requested,"replace_current");
        if((append&&replace)||!yes(effect,"order_acceptance_confirmed")||effect.value("order_token",0u)!=0x33a6||
           effect.value("queue_mode",2)!=(replace?0:1)||yes(effect,"queue_prefix_preserved")==replace||
           !effect.contains("preceding_order_ids")||!effect.at("preceding_order_ids").is_array()||
           effect.at("preceding_order_ids").size()>(replace?100u:99u)||
           (!append&&!replace&&!effect.at("preceding_order_ids").empty())||
           effect.value("queue_index",101u)!=(replace?0u:effect.at("preceding_order_ids").size()))return false;
        for(auto key:{"append_queue","replace_current"})if(requested.contains(key)&&!requested.at(key).is_boolean())return false;
        requested.erase("append_queue");requested.erase("replace_current");
        requested[replace?"replace_current":"append_queue"]=true;
        for(auto key:{"preceding_order_ids","queue_mode","queue_index","queue_prefix_preserved","target_system_id",
                      "owner_country_id","controller_country_id","order_acceptance_confirmed","order_token"})
            if(effect.contains(key))out[key]=effect.at(key);
        out["append_queue"]=append;out["replace_current"]=replace;
        auto armies=h.at("effect").find("armies");
        if(!requested.contains("army_id")||!requested.contains("planet_id")||!requested.contains("fleet_id")||
           !h.at("effect").contains("native_order_id")||!h.at("effect").contains("colony_id")||
           armies==h.at("effect").end()||!armies->is_array()||
           armies->empty()||armies->size()>army_receipts::Limit||
           std::count(armies->begin(),armies->end(),requested.at("army_id"))!=1)return false;
        Id previous{};
        bool first=true;
        for(const auto& id:*armies){
            if(!id.is_number_unsigned()||id>=UINT32_MAX||(!first&&id<=previous))return false;
            previous=id.get<Id>();first=false;
        }
        out.update({{"action",requested.at("action")},{"army_count",armies->size()},
            {"fleet_id",requested.at("fleet_id")},{"planet_id",requested.at("planet_id")},
            {"colony_id",h.at("effect").at("colony_id")},{"native_order_id",h.at("effect").at("native_order_id")},
            {"status","accepted"},{"native_accepted",true},{"readback_confirmed",false}});
        out["army_id"]=requested.at("army_id");requested.erase("army_id");
    }
    if(h.at("method")=="create_ship_design"||h.at("method")=="update_ship_design"){
        const auto& e=h.at("effect");
        const auto& action=h.at("paired_action");
        const bool fresh=requested.contains("hull_key");
        if(fresh==requested.contains("base_design_id"))return false;
        if(fresh&&(h.at("method")!="create_ship_design"||requested.contains("expected_version")||
           requested.contains("revision_mode")||requested.contains("quote_starbase_id")||h.contains("design_quote")||
           !matchesDesignHull(action,requested.at("hull_key"))))return false;
        auto revision=requested.value("revision_mode","save_as_new_design");
        if(requested.contains("auto_upgrade")){
            if(!yes(e,"auto_upgrade_confirmed")||!e.contains("auto_upgrade")||!action.contains("auto_upgrade")||
               e.at("auto_upgrade")!=requested.at("auto_upgrade")||action.at("auto_upgrade")!=e.at("auto_upgrade"))return false;
            out["auto_upgrade"]=e.at("auto_upgrade");out["auto_upgrade_confirmed"]=true;
        }
        const bool migrate=revision=="native_template_replace";
        const bool replace=revision=="native_replace"||migrate;
        if((!replace&&revision!="save_as_new_design")||e.value("revision_mode","")!=revision||
           !e.contains("native_design_witness")||!yes(e,"station_platform_references_preserved")||
           !yes(e,"reference_proof_includes_upgrade_targets")||!e.contains("physical_refit_confirmed")||
           e.at("physical_refit_confirmed")!=false)return false;
        const auto& witness=e.at("native_design_witness");
        if(!witness.contains("schema")||witness.at("schema")!=1||!witness.contains("source"))return false;
        if(replace){
            const auto& original=witness.at("source");
            if(!original.is_object()||!original.contains("design_id")||!requested.contains("base_design_id")||
               original.at("design_id")!=requested.at("base_design_id")||!original.contains("layout")||
               !original.at("layout").is_array()||original.at("layout").empty()||!action.contains("layout")||
               original.at("layout").size()!=action.at("layout").size()||
               !requested.contains("expected_version")||!requested.at("expected_version").is_string()||
               !h.contains("source_references")||!e.contains("source_reference_counts")||
               h.at("source_references")!=e.at("source_reference_counts"))return false;
            for(auto k:{"ships","templates","yard_links","paid_orders","incoming"})
                if(!witness.contains(k)||!witness.at(k).is_array())return false;
            out.update({{"source_version",requested.at("expected_version")},{"source_version_scope","host_session_snapshot"},
                {"dual_source_layout_confirmed",true},{"dual_source_references_confirmed",true},
                {"paid_records_compared",witness.at("paid_orders").size()}});
        }else if(!witness.at("source").is_null())return false;
        out.update({{"physical_refit_confirmed",false},{"dual_saved_layout_confirmed",true},
                    {"same_id_edit_supported",false},{"native_design_method",replace?"update_ship_design":"create_ship_design"}});
        if(migrate){
            if(!yes(e,"physical_hulls_preserved")||!yes(e,"native_hull_selection_verified")||
               !yes(e,"unrelated_references_preserved")||
               e.value("revision_mode","")!=revision||!e.contains("template_entries_migrated")||
               !h.contains("source_references")||!h.at("source_references").is_object())return false;
            std::set<Id> affected,rebound;
            for(const auto& row:witness.at("ships")){
                if(!row.is_array()||(row.size()!=7&&row.size()!=8)||!row.at(0).is_number_unsigned()||
                   !row.at(5).is_number_unsigned())return false;
                const Id ship=row.at(0).get<Id>();
                const bool selected=row.at(5)!=0xffffffffu;
                if(selected&&!affected.insert(ship).second)return false;
                if(row.size()==8&&(!selected||row.at(7)!=true||!rebound.insert(ship).second))return false;
            }
            if(!e.contains("native_equivalent_rebindings")||e.at("native_equivalent_rebindings")!=rebound.size()||
               !e.contains("installed_design_ids_changed")||e.at("installed_design_ids_changed")!=rebound.size()||
               !e.contains("installed_hulls_unchanged")||e.at("installed_hulls_unchanged")!=rebound.empty()||
               !e.contains("template_target_assignments")||e.at("template_target_assignments")!=affected.size()||
               !e.contains("ship_upgrade_targets_changed")||e.at("ship_upgrade_targets_changed")!=affected.size()-rebound.size()||
               (!rebound.empty()&&e.value("equivalent_rebind_source","")!="native_template_target_assignment"))return false;
            if(!e.contains("new_design_id")||!refitGroups(e,e.at("new_design_id"),affected.size()-rebound.size()))return false;
            const auto& links=h.at("source_references");
            if(e.at("template_entries_migrated")==0){
                if(!e.contains("template_migration_confirmed")||!e.at("template_migration_confirmed").is_null()||
                   !links.contains("fleet_template_entries")||links.at("fleet_template_entries")!=0||
                   !links.contains("active_ships")||!links.at("active_ships").is_number_unsigned()||
                   links.at("active_ships")==0||!e.contains("untargeted_hull_count")||
                   e.at("untargeted_hull_count")!=links.at("active_ships")||
                   !affected.empty())return false;
            }else if(!yes(e,"template_migration_confirmed")||e.at("template_entries_migrated")<=0)return false;
            for(auto k:{"template_migration_confirmed","template_entries_migrated","ship_upgrade_targets_changed",
                        "refit_groups","refit_group_count","refit_groups_truncated","pending_physical_refit_count",
                        "template_target_assignments","native_equivalent_rebindings","installed_design_ids_changed",
                        "physical_hulls_preserved","equivalent_rebind_hull_ids","equivalent_rebind_hulls_truncated","equivalent_rebind_source",
                        "incoming_merge_hulls_retargeted","native_hull_selection_verified","station_platform_hulls_preserved",
                        "station_platform_orders_retained","station_platform_paid_records_preserved",
                        "previous_upgrade_targets_reassigned","untargeted_hull_count","untargeted_hull_ids",
                        "untargeted_hulls_truncated","queued_refits_retained","queued_refit_target_preserved",
                        "queued_refit_policy","paid_reinforcement_records_preserved","queued_reinforcements_retargeted",
                        "reinforcement_targets","reinforcement_targets_truncated","source_order_records_preserved",
                        "source_shipyard_items_retained","physical_refit_confirmed","installed_hulls_unchanged","unrelated_references_preserved"})
                if(e.contains(k))out[k]=e.at(k);
        }else if(!yes(e,"references_preserved")||yes(e,"template_migration_confirmed"))return false;
        if(!yes(requested,"commit")||!requested.contains("name")||
           !h.contains("design_request")||h.at("design_request")!=requested||!h.contains("source_references")||
           (fresh?!h.at("source_references").is_null():!h.at("source_references").is_object())||
           !action.contains("layout")||!action.at("layout").is_array()||
           action.at("layout").empty()||!action.contains("name")||action.at("name")!=requested.at("name")||
           !yes(e,"completed")||!yes(e,"other_designs_preserved")||
           !e.contains("design_id")||!e.contains("new_design_id")||e.at("design_id")!=e.at("new_design_id")||
           !e.at("design_id").is_number_integer()||e.at("design_id")<0||e.at("design_id")>=UINT32_MAX||
           (!fresh&&e.at("design_id")==requested.at("base_design_id"))||e.value("native_in_place",true)||
           yes(e,"replaces_existing")!=replace||yes(e,"source_preserved")==replace||
           (replace&&(!e.contains("replaced_design_id")||e.at("replaced_design_id")!=requested.at("base_design_id"))))return false;
        if(requested.contains("quote_starbase_id")){
            if(!h.contains("design_quote"))return false;
            const auto& quote=h.at("design_quote");
            if(!yes(quote,"cost_complete")||!yes(quote,"reference_quote_matches")||
               !quote.contains("cost_raw")||!quote.at("cost_raw").is_object()||
               !quote.contains("quote_starbase_id")||quote.at("quote_starbase_id")!=requested.at("quote_starbase_id")||
               !quote.contains("reference_design_id")||quote.at("reference_design_id")!=requested.at("base_design_id"))return false;
            out["design_quote"]=quote;
            out["cost_complete"]=true;out["cost_raw"]=quote.at("cost_raw");
        }
        out["old_design_id"]=fresh?J(nullptr):requested.at("base_design_id");
        out["host_source_references"]=h.at("source_references");
        for(auto k:{"design_id","new_design_id","native_in_place","revision_mode","source_preserved","replaces_existing",
            "station_platform_references_preserved","station_platform_orders_retained","station_platform_paid_records_preserved",
            "old_reference_generation","new_reference_generation","design_stage_count","source_order_records_preserved",
            "source_shipyard_items_retained","order_records_truncated"})
            if(e.contains(k))out[k]=e.at(k);
        if(fresh)out.update({{"hull_key",requested.at("hull_key")},{"draft_source","native_hull_designer"},
            {"base_design_id",nullptr},{"source_preserved",nullptr},{"dual_hull_confirmed",true}});
        requested=action;
    }
    if(h.at("method")=="build_military_ship"||h.at("method")=="build_colony_ship"){
        if(requested.contains("build_token")){
            if(!h.contains("build_token")||h.at("build_token")!=requested.at("build_token"))return false;
            out["build_token"]=requested.at("build_token");requested.erase("build_token");
        }
        const auto& e=h.at("effect");
        if(!yes(e,"queue_item_confirmed")||!e.contains("queue_id")||!e.contains("queue_item_id")||
           !requested.contains("starbase_id")||!requested.contains("design_id")||
           !e.contains("starbase_id")||e.at("starbase_id")!=requested.at("starbase_id")||
           !e.contains("design_id")||e.at("design_id")!=requested.at("design_id"))return false;
        if(h.at("method")=="build_colony_ship"){
            if(!e.contains("species_id")||!requested.contains("species_id")||e.at("species_id")!=requested.at("species_id"))return false;
        }else if(e.value("ship_role","")!=requested.value("ship_role","military"))return false;
        out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false}});
        for(auto k:{"starbase_id","design_id","ship_role","species_id","queue_id","queue_item_id","queue_item_confirmed",
            "charge_raw","charge_confirmed","charge_count","delivery_confirmed","reserved_resources_raw","stockpile_delta_raw"})
            if(e.contains(k))out[k]=e.at(k);
        if(h.contains("cost_raw")&&h.at("cost_raw").is_object()){
            out["cost_raw"]=h.at("cost_raw");
            out["charge_matches_quote"]=yes(e,"charge_confirmed")?J(h.at("cost_raw")==e.at("charge_raw")):J(nullptr);
        }
    }
    if(h.at("method")=="order_fleet_move"&&requested.value("action","")=="cancel"){
        const auto& e=h.at("effect");
        if(requested.size()!=4||!yes(requested,"commit")||!yes(e,"completed")||!yes(e,"other_orders_preserved")||
           !yes(e,"cancellation_confirmed")||!yes(e,"readback_confirmed")||
           !e.contains("preceding_order_ids")||!e.at("preceding_order_ids").is_array()||
           e.at("preceding_order_ids").size()>100||!e.contains("native_order_ids")||!e.at("native_order_ids").is_array())return false;
        const auto token=e.value("order_token",0u);
        const auto task=e.value("cancelled_task","");
        if(token==0x4681){
            if(task!="auto_survey"||!e.contains("automation_options")||!fleet_automation::Mask(e))return false;
        }else if(token==0x2d0d){
            if(!task.empty())return false;
        }else if(!((token==0x3b0d&&task=="lock_bypass")||(token==0x3335&&task=="active_reconnaissance")||
                    (token==0x3334&&task=="assist_detection")||(token==0x45b7&&task=="terraform_fleet")||
                    (token==0x3add&&task=="use_planet_killer")||
                    (token==0x4282&&task=="explore_astral_rift")||(token==0x43ea&&task=="initiate_cosmic_storm")||
                    (token==0x43ec&&task=="sustain_cosmic_storm"&&e.value("storm_id",UINT32_MAX)!=UINT32_MAX)||
                    (token==0x42f2&&task=="send_gravity_snare"&&e.value("system_id",UINT32_MAX)!=UINT32_MAX&&
                     e.value("snare_design_id",UINT32_MAX)!=UINT32_MAX))||
                 e.value("effective_target_id",UINT32_MAX)==UINT32_MAX)return false;
        for(const auto* key:{"fleet_id","native_order_id","action"})
            if(!requested.contains(key)||!e.contains(key)||requested.at(key)!=e.at(key))return false;
        const auto index=e.value("queue_index",100u);
        auto remaining=e.at("preceding_order_ids");
        if(index>=remaining.size()||remaining.at(index)!=requested.at("native_order_id"))return false;
        remaining.erase(index);
        if(remaining!=e.at("native_order_ids")||
           std::find(remaining.begin(),remaining.end(),requested.at("native_order_id"))!=remaining.end())return false;
        out.update(fields(e));
    }
    if(h.at("method")=="order_build_special_expansion"&&requested.value("action","")=="cancel"){
        const auto& effect=h.at("effect");
        if(!yes(requested,"commit")||!yes(effect,"completed")||!yes(effect,"other_orders_preserved")||
           !effect.contains("builder_fleet_id")||!requested.contains("fleet_id")||effect.at("builder_fleet_id")!=requested.at("fleet_id")||
           (effect.contains("station_class")&&(!effect.contains("planet_id")||!effect.contains("type")||
            (effect.at("station_class")!=5&&effect.at("station_class")!=6&&effect.at("station_class")!=9&&
             !(effect.at("station_class")==10&&effect.at("type")=="outpost"&&effect.contains("primary_star_id")&&
               effect.at("planet_id")==effect.at("primary_star_id")))))||
           !yes(effect,"cancellation_confirmed")||!effect.contains("refund_step")||
           !effect.contains("native_order_id")||!requested.contains("native_order_id")||
           requested.at("native_order_id")!=effect.at("native_order_id")||
           !effect.contains("preceding_order_ids")||!effect.at("preceding_order_ids").is_array()||
           !effect.contains("native_order_ids")||!effect.at("native_order_ids").is_array())return false;
        J expected=J::array();
        for(const auto& id:effect.at("preceding_order_ids"))if(id!=effect.at("native_order_id"))expected.push_back(id);
        if(expected!=effect.at("native_order_ids")||expected.size()+1!=effect.at("preceding_order_ids").size())return false;
        out.update(fields(effect));
    }else if(h.at("method")=="order_build_special_expansion"&&requested.value("action","build")=="build"){
        const auto& effect=h.at("effect");
        if(!requested.contains("fleet_id")||!requested.contains("type")||!requested.contains("target_system_id")||
           requested.contains("planet_id")==requested.contains("toward_system_id")||
           !effect.contains("builder_fleet_id")||effect.at("builder_fleet_id")!=requested.at("fleet_id")||
           !effect.contains("target_system_id")||effect.at("target_system_id")!=requested.at("target_system_id")||
           !effect.contains("type")||effect.at("type")!=requested.at("type")||
           requested.contains("planet_id")!=effect.contains("planet_id")||
           (requested.contains("planet_id")&&effect.at("planet_id")!=requested.at("planet_id")))return false;
        for(auto k:{"fleet_id","type","target_system_id","planet_id","toward_system_id"})
            if(requested.contains(k))out[k]=requested.at(k);
        out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false},
            {"dual_construction_queue",true},{"lifecycle_phase","queued"}});
        if(!effect.contains("preceding_order_ids")||
           !effect.at("preceding_order_ids").is_array()||!effect.contains("native_order_ids")||
           !effect.at("native_order_ids").is_array()||effect.at("native_order_ids").empty()||
           !effect.contains("stockpile_delta_raw")||!effect.contains("reserved_resources_raw")||
           (yes(requested,"replace_current")&&yes(requested,"append_queue"))||
           effect.at("preceding_order_ids").empty()==(yes(requested,"append_queue")||yes(requested,"replace_current")))return false;
        out["cost_raw"]=h.value("cost_raw",J(nullptr));
        out["stockpile_delta_raw"]=effect.at("stockpile_delta_raw");
        if(!effect.contains("native_order_id")||!effect.contains("builder_ship_id")||
           !effect.at("native_order_id").is_number_integer()||!effect.at("builder_ship_id").is_number_integer()||
           effect.at("native_order_id")<0||effect.at("native_order_id")>=UINT32_MAX||
           effect.at("builder_ship_id")<0||effect.at("builder_ship_id")>=UINT32_MAX||
           std::count(effect.at("native_order_ids").begin(),effect.at("native_order_ids").end(),effect.at("native_order_id"))!=1)return false;
        for(auto k:{"builder_ship_id","native_order_id","native_order_ids","payment_step","payment_hours",
                    "charge_window","native_cost_raw","reserved_resources_raw","debit_raw"})
            if(effect.contains(k))out[k]=effect.at(k);
        const bool charged=yes(effect,"charge_confirmed")&&effect.contains("payment_step")&&
            effect.contains("native_cost_raw")&&effect.contains("debit_raw")&&effect.at("debit_raw").is_object()&&
            !effect.at("debit_raw").empty()&&effect.at("debit_raw")==effect.at("native_cost_raw")&&
            effect.at("debit_raw")==effect.at("reserved_resources_raw");
        out["charge_confirmed"]=charged;
        out["charge_count"]=charged?J(1):J(nullptr);
        out["charge_matches_quote"]=charged&&out.at("cost_raw").is_object()?J(out.at("cost_raw")==out.at("debit_raw")):J(nullptr);
    }
    if(h.at("method")=="set_domain_control"&&domesticFlag(requested.value("action",""))==marketOrders){
        const auto& e=h.at("effect");
        auto action=requested.value("action","");
        if(e.value("action","")!=action)return false;
        if(action=="market_trade"){
            if(!yes(e,"debit_confirmed")||!e.contains("completed")||!e.at("completed").is_boolean()||
               yes(e,"completed")!=yes(e,"exchange_confirmed")||
               (yes(e,"completed")&&!yes(e,"credit_received")&&!yes(e,"credit_rounded_to_zero"))||
               !e.contains("debit_raw")||!e.contains("credit_raw")||!e.contains("stockpile_delta_raw")||!e.at("stockpile_delta_raw").is_object()||
               !requested.contains("resource_key")||!e.contains("resource_key")||requested.at("resource_key")!=e.at("resource_key")||
               !requested.contains("trade_side")||!e.contains("trade_side")||requested.at("trade_side")!=e.at("trade_side"))return false;
        }else{
            if(action!="monthly_trade_remove"&&!requested.contains("price"))requested["price"]=0;
            if(!yes(e,"completed")||!yes(e,"other_monthly_trades_preserved")||!e.contains("trade_id")||
               !e.contains("before")||!e.contains("after")||
               (action!="monthly_trade_add"&&(!requested.contains("trade_id")||requested.at("trade_id")!=e.at("trade_id"))))return false;
            const auto& prior=e.at("before");const auto& updated=e.at("after");
            if(action=="monthly_trade_add"){if(!prior.is_null())return false;}
            else if(!prior.is_object()||!prior.contains("trade_id")||prior.at("trade_id")!=e.at("trade_id"))return false;
            if(action=="monthly_trade_remove"){if(!updated.is_null())return false;}
            else{
                if(!updated.is_object()||!updated.contains("trade_id")||updated.at("trade_id")!=e.at("trade_id"))return false;
                for(auto key:{"amount","price","trade_side","resource_key"}){
                    const auto& source=action=="monthly_trade_update"&&(std::string_view(key)=="trade_side"||std::string_view(key)=="resource_key")?prior:requested;
                    if(!source.contains(key)||!updated.contains(key)||source.at(key)!=updated.at(key))return false;
                }
            }
        }
        out.update(fields(e));
        out["confirmation_scope"]=action=="market_trade"?"instant_market_balances":"monthly_order_terms";
        if(!yes(e,"completed"))out.update({{"status","outcome_unknown"},{"readback_confirmed",false},
            {"operation_phase","outcome_unknown"},{"do_not_retry",true},{"reason","market_credit_not_observed"}});
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="begin_uplifting"){
        const auto& e=h.at("effect");
        if(e.value("action","")!="begin_uplifting"||!yes(e,"project_created")||!yes(e,"uplift_target_confirmed")||
           yes(e,"completed")||yes(e,"uplift_confirmed")||!requested.contains("species_id")||!e.contains("species_id")||
           e.at("species_id")!=requested.at("species_id")||!e.contains("project_id")||
           !e.at("project_id").is_number_integer()||e.at("project_id")<0||e.at("project_id")>=UINT32_MAX||
           !e.contains("project_state")||!e.at("project_state").is_string())return false;
        out.update(fields(e));
        out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false},
            {"confirmation_scope","native_project_created"},{"dual_project_observed",true},{"late_readback_eligible",true}});
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="set_default_species"){
        const auto& e=h.at("effect");
        const auto ref=[](const J& id){return id.is_number_integer()&&id>=0&&id<UINT32_MAX;};
        if(!yes(e,"completed")||!yes(e,"default_species_confirmed")||e.value("action","")!="set_default_species"||
           !requested.contains("species_id")||!ref(requested.at("species_id"))||!e.contains("species_id")||
           e.at("species_id")!=requested.at("species_id")||!e.contains("base_species_id")||!ref(e.at("base_species_id"))||
           !e.contains("default_species_id")||e.at("default_species_id")!=e.at("species_id")||
           !e.contains("previous_default_species_id")||e.at("previous_default_species_id")==e.at("species_id")||
           (!e.at("previous_default_species_id").is_null()&&!ref(e.at("previous_default_species_id"))))return false;
        out.update(fields(e));
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="reset_species_rights"){
        const auto& e=h.at("effect");
        if(!yes(e,"completed")||!yes(e,"reset_confirmed")||e.value("action","")!="reset_species_rights")return false;
        if(yes(requested,"all_species")){
            if(requested.contains("species_id")||!yes(e,"all_species")||e.contains("species_id")||
               !e.value("changed_count",0u)||e.value("changed_count",0u)>e.value("matched_count",0u))return false;
        }else if(requested.contains("all_species")||yes(e,"all_species")||
           !requested.contains("species_id")||!e.contains("species_id")||e.at("species_id")!=requested.at("species_id")||
           !e.contains("previous_rights")||!e.contains("current_rights")||e.at("previous_rights")==e.at("current_rights"))return false;
        out.update(fields(e));
    }
    if(h.at("method")=="set_domain_control"&&(requested.value("action","")=="set_species_right"||
       requested.value("action","")=="set_default_species_right")){
        const auto& e=h.at("effect");
        const bool defaults=requested.at("action")=="set_default_species_right";
        if(defaults?(!yes(e,"default_rights")||e.contains("species_id")||requested.contains("species_id")):
           (yes(e,"default_rights")||!requested.contains("species_id")||!e.contains("species_id")||
            e.at("species_id")!=requested.at("species_id")))return false;
        for(auto name:{"action","right_group","right_key"})
            if(!requested.contains(name)||!e.contains(name)||requested.at(name)!=e.at(name))return false;
        if(!yes(e,"completed")||e.value("current_key","")!=requested.value("right_key","")||
           !e.contains("previous_key")||e.at("previous_key")==e.at("current_key"))return false;
        out.update(fields(e));
    }
    if(h.at("method")=="set_domain_control"&&(requested.value("action","")=="policy"||
       requested.value("action","")=="tradition"||requested.value("action","")=="ascension_perk")){
        const auto& e=h.at("effect");
        const auto action=requested.value("action","");
        if(!yes(e,"completed")||e.value("action","")!=action||!e.contains("before")||!e.contains("after")||
           !e.at("before").is_object()||!e.at("after").is_object())return false;
        const auto& before=e.at("before");
        const auto& after=e.at("after");
        if(action=="policy"){
            if(!yes(e,"policy_change_confirmed")||!e.contains("previous_option_key")||
               !before.contains("current")||e.at("previous_option_key")!=before.at("current")||
               !after.contains("current")||after.at("current")==before.at("current"))return false;
            for(auto name:{"group_key","option_key"})
                if(!requested.contains(name)||!e.contains(name)||requested.at(name)!=e.at(name))return false;
            if(after.at("current")!=requested.at("option_key")||
               J(before.value("group_key",""))!=requested.at("group_key")||J(after.value("group_key",""))!=requested.at("group_key"))return false;
        }else{
            if(!yes(e,"adoption_confirmed")||!yes(e,"owned")||!requested.contains("tradition_key")||
               !e.contains("tradition_key")||e.at("tradition_key")!=requested.at("tradition_key")||
               before.value("matches",2u)!=0||after.value("matches",2u)!=1)return false;
            for(const auto* state:{&before,&after})
                if(state->value("kind","")!=action||J(state->value("key",""))!=requested.at("tradition_key"))return false;
        }
        out.update(fields(e));
    }
    if(h.at("method")=="set_domain_control"&&(requested.value("action","")=="edict_add"||requested.value("action","")=="edict_remove")){
        const auto& e=h.at("effect");
        const bool add=requested.at("action")=="edict_add";
        if(!yes(e,"completed")||e.value("action","")!=requested.value("action","")||!requested.contains("edict_key")||
            e.value("edict_key","")!=requested.value("edict_key","")||!e.contains("active")||e.at("active")!=add||
            !e.contains("active_before")||e.at("active_before")!=!add)return false;
        out.update(fields(e));
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="start_terraforming"){
        const auto& e=h.at("effect");
        if(!yes(e,"terraforming_started")||!e.contains("link_index")||!e.at("link_index").is_number_unsigned()||
           !e.contains("target_planet_class")||!e.contains("planet_id")||!requested.contains("planet_id")||
           requested.at("planet_id")!=e.at("planet_id")||
           (requested.contains("target_planet_class")&&requested.at("target_planet_class")!=e.at("target_planet_class"))||
           (requested.contains("link_index")&&requested.at("link_index")!=e.at("link_index")))return false;
        requested.erase("target_planet_class");
        requested["link_index"]=e.at("link_index");
        out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false}});
        for(auto name:{"planet_id","planet_class","link_index","target_planet_class","terraforming_started","cost_raw",
                       "stockpile_delta_raw","charge_matches_quote","reserved_resources_raw","last_progress_raw",
                       "progress_needed_raw","remaining_days","remaining_work_raw","time_basis","progress_percent"})
            if(e.contains(name))out[name]=e.at(name);
        out.update({{"action","start_terraforming"},{"lifecycle_phase","executing"},{"late_readback_eligible",true}});
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="start_special_project"){
        const auto& e=h.at("effect");
        if(e.value("action","")!="start_special_project"||!e.contains("country_id")||e.at("country_id")!=h.at("country_id")||
           !requested.contains("project_id")||!e.contains("project_id")||e.at("project_id")!=requested.at("project_id")||
           !e.contains("project_before_status_raw")||e.at("project_before_status_raw")!=0||
           !e.contains("project_status_raw")||!e.contains("project_key")||!e.at("project_key").is_string()||
           (requested.contains("project_key")&&(!e.contains("project_key")||e.at("project_key")!=requested.at("project_key"))))return false;
        requested.erase("project_key");
        out.update({{"action","start_special_project"},{"dual_project_observed",true}});
        const auto state=e.value("project_state","");
        if(state=="in_progress"&&e.at("project_status_raw")==1&&yes(e,"native_research_queued")&&!yes(e,"completed"))
            out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false},{"late_readback_eligible",true}});
        else if(state=="failed"&&e.at("project_status_raw")==4&&yes(e,"failure_confirmed")&&!yes(e,"completed"))
            out.update({{"status","failed"},{"readback_confirmed",false},{"late_readback_eligible",false}});
        else if(state!="completed"||e.at("project_status_raw")!=2||!yes(e,"completed")||!yes(e,"project_completion_confirmed"))return false;
        for(auto name:{"project_id","project_key","project_present","project_status_raw","project_state",
                       "project_before_status_raw","native_research_queued","research_area","last_progress_raw",
                       "progress_needed_raw","stockpile_delta_raw","charge_matches_quote",
                       "project_queue_index","project_mode","chain_key","event_chain_id","project_completion_confirmed",
                       "failure_confirmed","completion_basis","native_project_effects_returned"})
            if(e.contains(name))out[name]=e.at(name);
    }
    if(h.at("method")=="order_survey"&&requested.value("action","")=="excavate_site"){
        const auto& e=h.at("effect");
        for(auto name:{"site_id","fleet_id"})if(!requested.contains(name)||!e.contains(name)||e.at(name)!=requested.at(name))return false;
        if(!e.contains("native_order_id")||!e.at("native_order_id").is_number_integer()||e.at("native_order_id")<0||
           e.at("native_order_id")>=UINT32_MAX||(!yes(e,"native_order_present")&&!yes(e,"completed")))return false;
        if(requested.contains("append_queue")&&requested.at("append_queue")==false)requested.erase("append_queue");
        if(!yes(e,"completed"))out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false}});
        for(auto name:{"site_id","fleet_id","native_order_id","native_order_active","site_completed","fleet_contribution_confirmed",
                       "chapter","chapter_count","days_left_raw"})if(e.contains(name))out[name]=e.at(name);
    }
    if(h.at("method")=="order_survey"&&(requested.value("action","")=="research_anomaly"||
        requested.value("action","")=="auto_survey")){
        const auto& e=h.at("effect");
        const bool target=requested.at("action")=="research_anomaly";
        const bool system=target&&requested.contains("target_system_id");
        const auto ref=[&](const J& v){return v.is_number_integer()&&v>=0&&v<UINT32_MAX;};
        const bool append=yes(requested,"append_queue"),replace=yes(requested,"replace_current");
        if(!yes(requested,"commit")||(append&&replace)||!requested.contains("fleet_id")||
           !e.contains("fleet_id")||e.at("fleet_id")!=requested.at("fleet_id")||!e.contains("action")||
           e.at("action")!=requested.at("action")||!yes(e,"native_order_present")||
           !e.contains("native_order_id")||!ref(e.at("native_order_id"))||!e.contains("native_order_ids")||
           !e.at("native_order_ids").is_array()||e.at("native_order_ids").empty()||e.at("native_order_ids").size()>100||
           (!system&&e.at("native_order_ids").back()!=e.at("native_order_id"))||!e.contains("preceding_order_ids")||
           !e.at("preceding_order_ids").is_array()||e.at("preceding_order_ids").size()>100||
           (!append&&!replace&&!e.at("preceding_order_ids").empty())||
           e.value("queue_mode","")!=(replace?"replace":"append")||yes(e,"queue_prefix_preserved")==replace||
           yes(e,"prior_orders_replaced")!=(replace&&!e.at("preceding_order_ids").empty())||
           e.value("order_token",UINT32_MAX)!=(target?0x2d19u:0x4681u)||
           yes(e,"completed")==target||yes(e,"automation_enabled")==target)return false;
        std::set<Id> orders;
        for(auto key:{"preceding_order_ids","native_order_ids"})for(const auto& order:e.at(key))
            if(!ref(order)||!orders.insert(order.get<Id>()).second)return false;
        if(target){
            if(!e.contains("ship_id")||!ref(e.at("ship_id")))return false;
            if(system){
                if(requested.contains("planet_id")||e.contains("planet_id")||!e.contains("target_system_id")||
                   e.at("target_system_id")!=requested.at("target_system_id")||e.value("anomaly_scope","")!="system"||
                   !e.contains("anomaly_orders")||!e.at("anomaly_orders").is_array()||e.at("anomaly_orders").empty()||
                   e.at("anomaly_orders").size()!=e.value("anomaly_ordered_count",0u)||
                   e.at("anomaly_orders").size()+e.value("unqueued_anomaly_count",UINT32_MAX)!=e.value("known_anomaly_count",0u)||
                   !e.contains("unqueued_anomaly_planet_ids")||!e.at("unqueued_anomaly_planet_ids").is_array()||
                   e.at("unqueued_anomaly_planet_ids").size()!=std::min(100u,e.value("unqueued_anomaly_count",0u)))return false;
                std::set<Id> planets;
                const auto& ids=e.at("native_order_ids");
                auto next=ids.begin();
                for(const auto& row:e.at("anomaly_orders")){
                    if(!row.is_array()||row.size()!=2||!ref(row[0])||!ref(row[1])||
                       !planets.insert(row[1].get<Id>()).second)return false;
                    next=std::find(next,ids.end(),row[0]);
                    if(next==ids.end())return false;
                    ++next;
                }
                if(next!=ids.end()||e.at("anomaly_orders").front()[0]!=e.at("native_order_id"))return false;
                for(const auto& id:e.at("unqueued_anomaly_planet_ids"))
                    if(!ref(id)||!planets.insert(id.get<Id>()).second)return false;
                for(auto key:{"target_system_id","known_anomaly_count","anomaly_ordered_count","anomaly_orders",
                    "unqueued_anomaly_count","unqueued_anomaly_planet_ids","unqueued_anomalies_truncated"})
                    if(e.contains(key))out[key]=e.at(key);
            }else if(!e.contains("planet_id")||!requested.contains("planet_id")||e.at("planet_id")!=requested.at("planet_id")||
                     e.value("anomaly_scope","")!="planet"||e.value("anomaly_key","").empty())return false;
            out["anomaly_scope"]=e.at("anomaly_scope");
            if(!replace)requested["append_queue"]=true;
            out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false},
                {"dual_anomaly_queue",true},{"anomaly_state","accepted"},{"do_not_retry",true}});
        }else{
            const auto settings=fleet_automation::Mask(requested);
            if(!settings||e.at("native_order_ids").size()!=1)return false;
            const auto options=fleet_automation::Options(settings);
            // Older survey-only archives recorded neither a mode nor the
            // activity array. Never infer either for explicit queue edits.
            const bool legacy=settings==fleet_automation::Survey&&!append&&!replace&&
                !h.at("paired_action").contains("append_queue");
            if(e.contains("automation_options")?e.at("automation_options")!=options:!legacy)return false;
            if(settings==fleet_automation::Survey)requested.erase("automation_options");
            else requested["automation_options"]=options;
            if(!replace&&!legacy)requested["append_queue"]=true;
            out["automation_options"]=options;
        }
        for(auto key:{"action","fleet_id","planet_id","ship_id","anomaly_key","native_order_id","native_order_ids",
                      "order_token","queue_prefix_preserved","prior_orders_replaced","preceding_order_ids","queue_mode",
                      "native_order_active","native_order_present","automation_enabled"})
            if(e.contains(key))out[key]=e.at(key);
    }
    if(h.at("method")=="order_survey"&&requested.value("action","")=="collect_data"){
        const auto& e=h.at("effect");
        const bool byProject=requested.contains("project_id"),append=yes(requested,"append_queue"),replace=yes(requested,"replace_current");
        const auto key=byProject?"project_id":"target_system_id";
        if(byProject==requested.contains("target_system_id")||!e.contains(key)||requested.at(key)!=e.at(key)||
           (append&&replace)||!yes(e,"native_confirmed")||e.value("queue_mode",UINT32_MAX)!=(replace?2u:append?1u:0u)||
           e.value("collect_scope","")!=(byProject?"project":"system")||!e.contains("preceding_order_ids")||
           !e.at("preceding_order_ids").is_array()||e.at("preceding_order_ids").size()>100||
           (append&&!yes(e,"queue_prefix_preserved"))||!e.contains("collect_data_locations")||
           !e.at("collect_data_locations").is_array()||!e.contains("unqueued_project_ids")||
           !e.at("unqueued_project_ids").is_array()||e.at("unqueued_project_ids").size()>100)return false;
        if(!requested.contains("fleet_id")||!e.contains("fleet_id")||requested.at("fleet_id")!=e.at("fleet_id")||
           !e.contains("collect_data_orders")||!e.at("collect_data_orders").is_array()||e.at("collect_data_orders").empty()||
           e.at("collect_data_orders").size()>100||!e.contains("native_order_ids")||!e.at("native_order_ids").is_array()||
           e.at("native_order_ids").size()!=e.at("collect_data_orders").size())return false;
        J projectIds=J::array(),ids=J::array();
        for(const auto& row:e.at("collect_data_orders")){
            if(!row.is_array()||row.size()!=2||!row[0].is_number_integer()||!row[1].is_number_integer()||
               row[0]<0||row[1]<0||row[0]>=UINT32_MAX||row[1]>=UINT32_MAX||
               std::find(projectIds.begin(),projectIds.end(),row[0])!=projectIds.end()||
               std::find(ids.begin(),ids.end(),row[1])!=ids.end()||
               (requested.contains("project_id")&&row[0]!=requested.at("project_id")))return false;
            projectIds.push_back(row[0]);ids.push_back(row[1]);
        }
        if(ids!=e.at("native_order_ids")||ids.size()!=e.at("collect_data_locations").size()||
           ids.size()!=e.value("collect_ordered_count",UINT32_MAX)||e.value("collect_candidate_count",UINT32_MAX)>4096||
           e.value("collect_candidate_count",0u)!=ids.size()+e.value("unqueued_project_count",UINT32_MAX)||
           (byProject&&e.value("collect_candidate_count",0u)!=1))return false;
        for(std::size_t i=0;i<ids.size();++i){
            const auto& where=e.at("collect_data_locations")[i];
            if(!where.is_array()||where.size()!=4||where[0]!=projectIds[i]||
               std::find(e.at("preceding_order_ids").begin(),e.at("preceding_order_ids").end(),ids[i])!=e.at("preceding_order_ids").end())return false;
        }
        if(requested.contains("replace_current")&&requested.at("replace_current")==false)requested.erase("replace_current");
        if(requested.contains("append_queue")&&requested.at("append_queue")==false)requested.erase("append_queue");
        for(auto name:{"collect_data_locations","collect_candidate_count","collect_ordered_count","collect_scope",
                       "unqueued_project_count","unqueued_project_ids","unqueued_projects_truncated","preceding_order_ids",
                       "queue_prefix_preserved","queue_limit_reached","append_queue","replace_current","queue_mode"})
            if(e.contains(name))out[name]=e.at(name);
        out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false},{"fleet_id",e.at("fleet_id")},
            {"action","collect_data"},{"dual_collect_queue",true},
            {"native_order_ids",e.at("native_order_ids")},{"collect_data_orders",e.at("collect_data_orders")}});
        if(requested.contains("project_id"))out["project_id"]=requested.at("project_id");
        if(requested.contains("target_system_id"))out["target_system_id"]=requested.at("target_system_id");
    }
    if(h.at("method")=="order_military_action"&&(requested.value("action","")=="direct_attack"||requested.value("action","")=="follow_fleet")){
        const auto& e=h.at("effect");
        const bool replace=yes(requested,"replace_current"),append=yes(requested,"append_queue");
        if(!e.contains("native_order_id")||!e.at("native_order_id").is_number_unsigned()||e.at("native_order_id")>=UINT32_MAX||
           !e.contains("fleet_id")||!requested.contains("fleet_id")||requested.at("fleet_id")!=e.at("fleet_id")||
           !e.contains("order_token")||e.at("order_token")!=0x33a2||!e.contains("target_fleet_id")||
           !requested.contains("target_fleet_id")||requested.at("target_fleet_id")!=e.at("target_fleet_id")||
           !e.contains("preceding_order_ids")||!e.at("preceding_order_ids").is_array()||
           !e.contains("native_order_ids")||!e.at("native_order_ids").is_array()||(replace&&append))return false;
        const auto& old=e.at("preceding_order_ids");
        if(old.size()>100||(!replace&&old.size()>=100)||e.at("target_fleet_id")==e.at("fleet_id"))return false;
        for(const auto& earlier:old)
            if(!earlier.is_number_integer()||earlier<0||earlier>=UINT32_MAX||earlier==e.at("native_order_id")||
               std::count(old.begin(),old.end(),earlier)!=1)return false;
        auto expected=replace?J::array():old;
        if(!replace&&!append&&!old.empty())return false;
        expected.push_back(e.at("native_order_id"));
        if(expected!=e.at("native_order_ids")||yes(e,"prior_orders_preserved")==replace)return false;
        requested.erase("append_queue");
        if(!replace)requested.erase("replace_current");
        out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false},
            {"native_order_id",e.at("native_order_id")},{"preceding_order_ids",old},{"native_order_ids",expected},
            {"prior_orders_preserved",!replace},{"prior_orders_replaced",replace&&!old.empty()}});
        const bool follow=requested.at("action")=="follow_fleet";
        if(!e.contains("attack_when_in_range")||e.at("attack_when_in_range")!=!follow)return false;
        out.update({{"action",requested.at("action")},{"fleet_id",e.at("fleet_id")},
            {"target_fleet_id",e.at("target_fleet_id")},{"attack_when_in_range",!follow}});
        if(!follow){
            if(!e.contains("preexisting_target_contact")||
               !(e.at("preexisting_target_contact").is_boolean()||e.at("preexisting_target_contact").is_null())||
               yes(e,"completed")||yes(e,"battle_result_confirmed")||yes(e,"first_attack_attributed"))return false;
            out["preexisting_target_contact"]=e.at("preexisting_target_contact");
            out["first_attack_attributed"]=yes(e,"preexisting_target_contact")?J(false):J(nullptr);
            if(yes(e,"preexisting_target_contact"))out["first_attack_scope"]="target_already_engaged_before_order";
            out["battle_won"]=nullptr;
        }
        if(follow){
            if(!yes(e,"follow_order_installed")||!yes(e,"completed"))return false;
            out.update({{"status","completed"},{"readback_confirmed",true},{"follow_order_installed",true},
                {"completion_basis","non_attack_follow_order_installed"},{"arrival_observed",nullptr}});
        }
    }
    if(h.at("method")=="order_fleet_move"&&navigation::IsAction(requested.value("action",""))){
        const auto& e=h.at("effect");
        const auto action=requested.at("action");
        const char* target=action=="orbit_planet"?"planet_id":"bypass_id";
        const bool replace=yes(requested,"replace_current");
        const bool append=yes(requested,"append_queue")||(!replace&&action=="orbit_planet");
        if((replace&&append)||!yes(e,"native_confirmed")||e.value("queue_mode",UINT32_MAX)!=(replace?2u:append?1u:0u)||
           !e.contains("preceding_order_ids")||!e.at("preceding_order_ids").is_array()||e.at("preceding_order_ids").size()>100||
           !e.contains("native_order_ids")||!e.at("native_order_ids").is_array()||
           e.at("native_order_ids").empty()||e.at("native_order_ids").size()>100||
           (append&&!yes(e,"queue_prefix_preserved")))return false;
        if(!requested.contains(target)||!e.contains(target)||e.at(target)!=requested.at(target)||
            !requested.contains("fleet_id")||!e.contains("fleet_id")||e.at("fleet_id")!=requested.at("fleet_id")||
            !e.contains("native_order_id")||!e.at("native_order_id").is_number_integer()||e.at("native_order_id")<0||
            e.at("native_order_id")>=UINT32_MAX||(!yes(e,"native_order_present")&&!yes(e,"completion_confirmed")))return false;
        if(action=="use_bypass"){
            if(!requested.contains("target_system_id")||!e.contains("target_system_id")||e.at("target_system_id")!=requested.at("target_system_id")||
                !e.contains("destination_bypass_id")||(requested.contains("destination_bypass_id")&&
                requested.at("destination_bypass_id")!=e.at("destination_bypass_id")))return false;
            requested["destination_bypass_id"]=e.at("destination_bypass_id");
        }
        if(std::count(e.at("native_order_ids").begin(),e.at("native_order_ids").end(),e.at("native_order_id"))!=1)return false;
        requested.erase("append_queue");requested.erase("replace_current");
        if(append)requested["append_queue"]=true;
        if(replace)requested["replace_current"]=true;
        if(!yes(e,"completed"))out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false}});
        out["dual_navigation_queue"]=true;
        for(auto name:{"action","fleet_id","planet_id","bypass_id","destination_bypass_id","source_system_id","target_system_id","native_order_id",
                       "queue_mode","append_queue","replace_current","queue_prefix_preserved","native_order_ids","preceding_order_ids",
                       "navigation_state","arrival_confirmed","exploration_confirmed","navigation_witness_hours","completion_basis"})
            if(e.contains(name))out[name]=e.at(name);
    }
    if(h.at("method")=="order_army_action"&&requested.value("action","")=="embark_all"){
        const auto& e=h.at("effect");
        const auto& command=h.at("paired_action");
        if(!command.contains("planet_id")||!requested.contains("planet_id")||
           command.at("planet_id")!=requested.at("planet_id")||!yes(requested,"commit"))return false;
        if(command.value("action","")=="embark"){
            if(!command.contains("army_id")||!command.at("army_id").is_number_unsigned()||command.at("army_id")>=UINT32_MAX)return false;
            const auto id=command.at("army_id");
            requested["action"]="embark";
            requested["army_id"]=id;
            out.update({{"army_ids",J::array({id})},{"army_count",1},{"partial_execution",false}});
            if(yes(e,"completed")){
                if(!e.contains("ship_id")||!e.contains("fleet_id"))return false;
                out.update({{"embarked_count",1},{"unconfirmed_count",0},
                    {"transport_assignments",J::array({J::array({id,e.at("ship_id"),e.at("fleet_id")})})},
                    {"unconfirmed_army_ids",J::array()}});
            }else out.update({{"embarked_count",0},{"unconfirmed_count",1},
                {"transport_assignments",J::array()},{"unconfirmed_army_ids",J::array({id})},
                {"status","outcome_unknown"},{"readback_confirmed",false},{"reason","embark_batch_not_fully_verified"}});
        }else{
            if(command.value("action","")!="embark_all"||!command.contains("army_ids")||!e.contains("army_ids")||
               !e.at("army_ids").is_array()||e.at("army_ids")!=command.at("army_ids")||
               !e.contains("transport_assignments")||!e.at("transport_assignments").is_array()||
               !e.contains("unconfirmed_army_ids")||!e.at("unconfirmed_army_ids").is_array()||
               e.at("army_ids").empty()||e.at("army_ids").size()>army_receipts::Limit||
               e.value("army_count",0u)!=e.at("army_ids").size()||
               e.value("embarked_count",0u)!=e.at("transport_assignments").size()||
               e.value("unconfirmed_count",0u)!=e.at("unconfirmed_army_ids").size()||
               yes(e,"completed")!=e.at("unconfirmed_army_ids").empty()||
               yes(e,"partial_execution")!=(!e.at("unconfirmed_army_ids").empty()&&!e.at("transport_assignments").empty()))return false;
            std::set<Id> unused;
            for(const auto& id:e.at("army_ids")){
                if(!id.is_number_unsigned()||id>=UINT32_MAX||(!unused.empty()&&id<=*unused.rbegin())||
                   !unused.insert(id.get<Id>()).second)return false;
            }
            std::set<Id> ships;
            for(const auto& row:e.at("transport_assignments")){
                if(!row.is_array()||row.size()!=3||!row.at(0).is_number_unsigned()||row.at(0)>=UINT32_MAX||
                   !row.at(1).is_number_unsigned()||row.at(1)>=UINT32_MAX||!row.at(2).is_number_unsigned()||
                   row.at(2)>=UINT32_MAX||unused.erase(row.at(0).get<Id>())!=1||
                   !ships.insert(row.at(1).get<Id>()).second)return false;
            }
            for(const auto& id:e.at("unconfirmed_army_ids")){
                if(!id.is_number_unsigned()||id>=UINT32_MAX||unused.erase(id.get<Id>())!=1)return false;
            }
            if(!unused.empty())return false;
            requested["army_ids"]=e.at("army_ids");
            for(auto key:{"army_ids","transport_assignments","unconfirmed_army_ids","partial_execution","army_count","embarked_count","unconfirmed_count"})
                if(e.contains(key))out[key]=e.at(key);
            if(!yes(e,"completed"))out.update({{"status","outcome_unknown"},{"readback_confirmed",false},
                {"reason","embark_batch_not_fully_verified"}});
        }
        out["action"]="embark_all";
        out["planet_id"]=command.at("planet_id");
        if(e.contains("colony_id"))out["colony_id"]=e.at("colony_id");
    }
    if(h.at("method")=="propose_diplomatic_action"&&requested.contains("agreement")){
        const auto& native=h.at("paired_action");
        if(!h.contains("country_id")||!diplomatic_action::MatchAgreementRequest(requested,native))return false;
        const auto& contract=native.at("agreement");
        const auto& owner=contract.at("owner_country_id");
        const auto& subject=contract.at("subject_country_id");
        const auto& c=h.at("country_id");
        const auto& target=requested.at("target_country_id");
        if(!((owner==c&&subject==target)||(subject==c&&owner==target)))return false;
        requested=native;
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="delete_ship_design"&&
       requested.contains("expected_version")){
        // Only the host owns the read token. The vanilla command carries
        // the full design ID, which both processes must independently see.
        if(!h.contains("design_request")||h.at("design_request")!=requested)return false;
        out["source_version"]=requested.at("expected_version");
        out["source_version_scope"]="host_pre_submit_session_snapshot";
        requested.erase("expected_version");
    }
    if(requested!=h.at("paired_action"))return false;
    if(h.at("method")=="propose_diplomatic_action"&&requested.value("action","")=="action_start_proxy_war"){
        const auto& e=h.at("effect");
        if(!yes(e,"completed")||!yes(e,"proxy_war_confirmed")||!yes(e,"readback_confirmed")||
           !e.contains("country_id")||!h.contains("country_id")||e.at("country_id")!=h.at("country_id")||
           e.value("proxy_war_effect_source","")!="instigator_registry_append_and_all_attacker_goals"||
           e.value("completion_scope","")!="proxy_war_initiation"||
           !e.contains("individual_war_outcomes_confirmed")||!e.at("individual_war_outcomes_confirmed").is_null())return false;
        for(auto k:{"action","target_country_id","attackers"})
            if(!requested.contains(k)||!e.contains(k)||e.at(k)!=requested.at(k))return false;
        const auto& attackers=e.at("attackers");
        if(!attackers.is_array()||attackers.empty()||attackers.size()>32||
           e.value("proxy_attacker_count",0u)!=attackers.size())return false;
        out.update(fields(e));
    }
    if(h.at("method")=="propose_diplomatic_action"&&requested.value("action","")=="set_defender_war_goal"){
        const auto& e=h.at("effect");
        if(!yes(e,"completed")||!yes(e,"defender_war_goal_set")||!yes(e,"readback_confirmed")||
           !e.contains("country_id")||!h.contains("country_id")||e.at("country_id")!=h.at("country_id")||
           !e.contains("war_start_hours_raw"))return false;
        for(auto k:{"action","war_id","target_country_id","war_goal","casus_belli"})
            if(!requested.contains(k)||!e.contains(k)||e.at(k)!=requested.at(k))return false;
        out.update(fields(e));
    }
    if(h.at("method")=="declare_war"){
        const auto& e=h.at("effect");
        if(!h.contains("country_id")||h.at("paired_action")!=requested||!e.contains("step")||!e.contains("hours"))return false;
        if(requested.contains("invited_attacker_ids")){
            const auto& invited=requested.at("invited_attacker_ids");
            if(yes(e,"completed")){
                if(!jointWarConfirmed(requested,e,h.at("country_id").get<Id>()))return false;
            }else{
                if(!invited.is_array()||invited.empty()||e.value("waiting_for","")!="war_declaration"||
                   !e.contains("country_id")||h.at("country_id")!=e.at("country_id")||
                   yes(e,"readback_confirmed")||yes(e,"completion_confirmed"))return false;
                for(auto k:{"target_country_id","war_goal","casus_belli","invited_attacker_ids"})
                    if(!requested.contains(k)||!e.contains(k)||requested.at(k)!=e.at(k))return false;
                out.update({{"status","submitted"},{"readback_confirmed",false},{"operation_confirmed",false},
                    {"waiting_for","war_declaration"},{"late_readback_eligible",true}});
            }
        }else{
            if(!yes(e,"completed")||!e.contains("attacker_war_goal")||!e.contains("war_id")||
               !e.contains("start_day")||!yes(e,"readback_confirmed")||
               e.contains("invited_attacker_ids")||e.contains("joined_invited_ids"))return false;
            const auto& goal=e.at("attacker_war_goal");
            if(!goal.contains("actor_id")||goal.at("actor_id")!=h.at("country_id"))return false;
            for(auto k:{"target_country_id","war_goal","casus_belli"})
                if(!requested.contains(k)||!goal.contains(k)||goal.at(k)!=requested.at(k))return false;
        }
        out.update(fields(e));
    }
    if(h.at("effect").contains("proposal")){
        if((h.at("method")!="propose_diplomatic_action"&&h.at("method")!="respond_diplomatic_offer"&&h.at("method")!="offer_peace")||
           !reconcileProposal(requested,h.at("effect").at("proposal"),out)||
           yes(out,"completion_confirmed")!=yes(h.at("effect"),"completed"))return false;
    }
    if((h.at("method")=="propose_diplomatic_action"&&(requested.value("action","")=="action_vote_for_federation_law"||
        requested.value("action","")=="action_vote_for_federation_type"))||
       (h.at("method")=="respond_diplomatic_offer"&&(yes(requested,"federation_vote")||yes(requested,"war_invitation")))){
        const auto& e=h.at("effect");
        const bool cast=h.at("method")=="respond_diplomatic_offer";
        const bool invitation=cast&&yes(requested,"war_invitation");
        if(invitation){
            if(!yes(e,"war_invitation")||e.contains("federation_vote")||requested.contains("federation_vote"))return false;
            for(auto key:{"proposal_date_hours_raw","timeout_hours_raw","recipient_id"})
                if(!e.contains(key)||!e.at(key).is_number_integer())return false;
            for(auto key:{"war_goal","casus_belli"})
                if(!e.contains(key)||!e.at(key).is_string()||e.at(key)=="")return false;
        }
        if(!yes(e,"proposal_exact")||!yes(e,"completed")||!e.contains("proposal_id")||!e.at("proposal_id").is_string()||
           (!invitation&&!ballotIdentity(e))||!e.contains("recorded_vote")||!e.contains("voter_id")||
           !h.contains("country_id")||e.at("voter_id")!=h.at("country_id")||!e.contains("actor_id")||!e.contains("recipient_id"))return false;
        if(cast){
            if(!yes(e,"vote_recorded")||!requested.contains("accept")||!requested.at("accept").is_boolean()||
               !requested.contains("actor_id")||!requested.contains("proposal_id")||requested.at("actor_id")!=e.at("actor_id")||
               requested.at("proposal_id")!=e.at("proposal_id")||requested.at("accept")!=e.at("recorded_vote"))return false;
        }else{
            const auto* field=requested.at("action")=="action_vote_for_federation_law"?"law_key":"federation";
            if(!requested.contains(field)||!e.contains(field)||requested.at(field)!=e.at(field)||
               !e.contains("action_key")||e.at("action_key")!=requested.at("action")||!requested.contains("target_country_id")||
               e.at("actor_id")!=h.at("country_id")||e.at("recipient_id")!=requested.at("target_country_id"))return false;
        }
        out.update(fields(e));
        out["completion_basis"]=invitation?"own_war_invitation_vote_recorded":cast?"own_federation_vote_recorded":"federation_proposal_registered";
        if(tradeBallotKey(e.value("action_key","")))out["trade_settlement_confirmed"]=nullptr;
    }
    if(h.at("method")=="embark_army"||(h.at("method")=="order_army_action"&&
       (requested.value("action","")=="embark"||requested.value("action","")=="retreat"))){
        const auto& e=h.at("effect");
        const auto retreat=requested.value("action","")=="retreat";
        if(!requested.contains("army_id")||!requested.contains("planet_id"))return false;
        if(yes(e,"completed")&&(!e.contains("ship_id")||!e.contains("fleet_id")||
           !e.contains("army_id")||requested.at("army_id")!=e.at("army_id")||yes(e,"loss_confirmed")))return false;
        if(yes(e,"loss_confirmed")){
            if(!retreat||!yes(e,"army_lost")||!e.contains("army_id")||requested.at("army_id")!=e.at("army_id")||
               !requested.contains("ground_combat_id")||!e.contains("ground_combat_id")||
               e.at("ground_combat_id")!=requested.at("ground_combat_id"))return false;
            out.update({{"status","failed"},{"reason","confirmed_army_loss"},{"readback_confirmed",false}});
        }else if(!yes(e,"completed"))out.update({{"status","outcome_unknown"},{"readback_confirmed",false},
            {"late_readback_eligible",true},{"reason","army_transition_unconfirmed"}});
        for(auto key:{"army_id","planet_id","colony_id","ground_combat_id","ship_id","fleet_id","loss_confirmed","retreated","outcome"})
            if(e.contains(key))out[key]=e.at(key);
    }
    if(h.at("method")=="order_army_action"&&requested.value("action","")=="disband"){
        const auto& e=h.at("effect");
        if(!yes(e,"disband_applied")||!e.contains("army_id")||e.at("army_id")!=requested.at("army_id")||
           !e.contains("planet_id")||e.at("planet_id")!=requested.at("planet_id"))return false;
        out.update({{"army_id",e.at("army_id")},{"planet_id",e.at("planet_id")},
            {"disband_applied",true},{"army_removed",yes(e,"army_removed")}});
        if(!yes(e,"army_removed"))out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false}});
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="delete_ship_design"){
        const auto& e=h.at("effect");
        if(!yes(e,"completed")||!yes(e,"design_removed_from_empire")||!e.contains("design_id")||
           !requested.contains("design_id")||requested.at("design_id")!=e.at("design_id"))return false;
        for(auto key:{"design_id","design_removed_from_empire","retained_native_reference"})
            if(e.contains(key))out[key]=e.at(key);
    }
    if(h.at("method")=="set_domain_control"&&domesticFlag(requested.value("action",""))==armyExtended){
        const auto& e=h.at("effect");
        if(!yes(e,"completed")||!requested.contains("selected")||!e.contains("selected")||
           requested.at("selected")!=e.at("selected")||!e.contains("planet_id")||
           e.at("planet_id")!=requested.at("planet_id"))return false;
        for(auto key:{"planet_id","colony_id","previous_selected","selected"})if(e.contains(key))out[key]=e.at(key);
    }
    if(h.at("method")=="set_domain_control"&&requested.contains("action")){
        const auto& a=requested.at("action");
        if(a=="start_spy_operation"||a=="cancel_spy_operation"||a=="set_spy_operation_auto_accept"){
            const auto& e=h.at("effect");
            if(!yes(requested,"commit")||!yes(e,"completed")||!yes(e,"readback_confirmed")||
               !e.contains("operation_key")||!e.at("operation_key").is_string()||e.at("operation_key")==""||
               !requested.contains("network_id")||!h.contains("country_id")||!e.contains("country_id")||
               h.at("country_id")!=e.at("country_id"))return false;
            for(auto key:{"network_id","spy_operation_id","target_country_id"})
                if(!e.contains(key)||!e.at(key).is_number_integer()||e.at(key)<0||e.at(key)>=0xffffffffu)return false;
            for(const auto& [name,value]:requested.items())
                if(name!="commit"&&(!e.contains(name)||e.at(name)!=value))return false;
            if(a=="start_spy_operation"){
                if(!yes(e,"operation_created")||!yes(e,"assigned_assets_confirmed")||e.value("operation_state","")!="active"||
                   !requested.contains("operation_key")||!requested.contains("spy_target_id")||
                   !requested.contains("asset_ids")||!requested.at("asset_ids").is_array()||requested.at("asset_ids").size()>256||
                   !requested.contains("auto_accept")||!requested.at("auto_accept").is_boolean())return false;
                out["completion_scope"]="operation_started";
                out["espionage_outcome_confirmed"]=nullptr;
            }else{
                if(!requested.contains("spy_operation_id"))return false;
                if(a=="cancel_spy_operation"){
                    if(!yes(e,"operation_cancelled")||!yes(e,"assets_returned")||e.value("operation_state","")!="cancelled")return false;
                }else if(!requested.contains("auto_accept")||!requested.at("auto_accept").is_boolean()||
                    !e.contains("auto_accept_before")||e.at("auto_accept_before")!=!requested.at("auto_accept").get<bool>())return false;
            }
            out.update(fields(e));
        }
        if(a=="assign_fleet_leader"||a=="unassign_fleet_leader"){
            const auto& e=h.at("effect");
            if(!yes(requested,"commit")||!yes(e,"completed")||!yes(e,"assignment_confirmed")||
               !yes(e,"readback_confirmed")||!yes(e,"completion_confirmed")||!e.contains("ship_id")||
               !e.at("ship_id").is_number_integer()||e.at("ship_id")<0||e.at("ship_id")>=0xffffffffu||
               !requested.contains("leader_id")||!requested.contains("fleet_id"))return false;
            for(const auto& [name,value]:requested.items())
                if(name!="commit"&&(!e.contains(name)||e.at(name)!=value))return false;
            if(a=="unassign_fleet_leader"&&!yes(e,"removed"))return false;
            if(requested.contains("replace_leader_id")&&!yes(e,"replacement_confirmed"))return false;
            if(requested.contains("previous_fleet_id")&&!yes(e,"transfer_confirmed"))return false;
            out.update(fields(e));
        }
        if(a=="assign_envoy"||a=="recall_envoy"||a=="change_envoy_task"){
            const auto& e=h.at("effect");
            if(!yes(requested,"commit")||!yes(e,"completed")||!yes(e,"assignment_confirmed")||
               !yes(e,"readback_confirmed")||!yes(e,"completion_confirmed")||!e.contains("assignment_type")||
               !e.contains("previous_location_type")||!requested.contains("leader_id"))return false;
            for(const auto& [name,value]:requested.items())
                if(name!="commit"&&(!e.contains(name)||e.at(name)!=value))return false;
            if(a=="recall_envoy"&&!yes(e,"recalled"))return false;
            if(a!="recall_envoy"&&!requested.contains("task"))return false;
            if(a=="change_envoy_task"&&(!yes(e,"task_changed")||!e.contains("previous_task")||
               e.at("previous_task")==requested.at("task")))return false;
            if(requested.contains("replace_leader_id")&&!yes(e,"replacement_confirmed"))return false;
            out.update(fields(e));
        }
        if(a=="dismiss_leader"||a=="choose_leader_trait"||a=="set_autopick_leader_traits"){
            const auto& e=h.at("effect");
            if(!yes(requested,"commit")||!yes(e,"completed")||!yes(e,"completion_confirmed")||
               !yes(e,"readback_confirmed")||!e.contains("action")||e.at("action")!=a)return false;
            if(a=="set_autopick_leader_traits"){
                if(!requested.contains("autopick")||!requested.at("autopick").is_boolean()||
                   !e.contains("autopick_before")||!e.contains("autopick_leader_traits")||
                   e.at("autopick_before")!=!requested.at("autopick").get<bool>()||
                   e.at("autopick_leader_traits")!=requested.at("autopick"))return false;
            }else{
                if(!requested.contains("leader_id")||!e.contains("leader_id")||requested.at("leader_id")!=e.at("leader_id"))return false;
                if(a=="dismiss_leader"){if(!yes(e,"dismissed"))return false;}
                else if(!yes(e,"trait_added")||!requested.contains("trait_key")||!e.contains("trait_key")||
                        requested.at("trait_key")!=e.at("trait_key"))return false;
            }
            out.update(fields(e));
        }
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="situation"){
        const auto& e=h.at("effect");
        if(!yes(e,"completed")||!yes(e,"approach_change_confirmed")||e.value("action","")!="situation"||
           !h.contains("country_id")||!e.contains("country_id")||h.at("country_id")!=e.at("country_id")||
           !e.contains("previous_approach_key")||!e.contains("situation_key")||!e.contains("stage_before")||
           !e.contains("stage_after"))return false;
        for(auto key:{"situation_id","approach_key"})
            if(!requested.contains(key)||!e.contains(key)||requested.at(key)!=e.at(key))return false;
        if(e.at("previous_approach_key")==e.at("approach_key"))return false;
        out.update(fields(e));
        out["completion_confirmed"]=true;
    }
    if(h.at("method")=="set_domain_control"&&requested.contains("agenda_key")){
        const auto& e=h.at("effect");
        const auto key=requested.value("action","")=="set_council_agenda"?"selected_agenda_key":"finished_agenda_key";
        if(!yes(e,"completed")||!e.contains(key)||e.at(key)!=requested.at("agenda_key"))return false;
        out[key]=e.at(key);
        for(auto field:{"cooldown_until_hours","stockpile_delta_raw"})if(e.contains(field))out[field]=e.at(field);
    }
    if(h.at("method")=="set_domain_control"){
        const auto action=requested.value("action","");
        const bool discovery=action=="activate_astral_action"||action=="activate_artifact_action";
        if(action=="track_event_chain"||action=="pin_event_chain"){
            const auto& e=h.at("effect");
            const auto changed=action=="track_event_chain"?"tracked":"pinned";
            const auto unchanged=action=="track_event_chain"?"pinned":"tracked";
            if(!h.contains("country_id")||!e.contains("country_id")||e.at("country_id")!=h.at("country_id")||
               !e.contains("action")||e.at("action")!=action||!e.contains("completed")||!e.at("completed").is_boolean()||
               !requested.contains("chain_key")||!requested.at("chain_key").is_string()||
               !requested.contains("selected")||!requested.at("selected").is_boolean()||
               !e.contains("event_chain_id")||!e.at("event_chain_id").is_number_integer())return false;
            for(auto key:{"chain_key","selected"})if(!e.contains(key)||e.at(key)!=requested.at(key))return false;
            if(yes(e,"completed")){
                for(auto key:{"tracked","pinned","previous_tracked","previous_pinned"})
                    if(!e.contains(key)||!e.at(key).is_boolean())return false;
                if(e.at(changed)!=requested.at("selected")||e.at(changed)==e.at(std::string("previous_")+changed)||
                   e.at(unchanged)!=e.at(std::string("previous_")+unchanged))return false;
            }
            for(auto key:{"chain_key","event_chain_id","selected","tracked","pinned","previous_tracked","previous_pinned","completion_basis"})
                if(e.contains(key))out[key]=e.at(key);
            out["completion_confirmed"]=yes(e,"completed");
            if(!yes(e,"completed"))out.update({{"readback_confirmed",false},{"operation_phase","outcome_unknown"},
                {"status","outcome_unknown"},{"reason","event_chain_change_unconfirmed"},{"do_not_retry",true}});
        }
        if(discovery||action=="shroud_delve"||action=="select_active_tenet"||action=="reroll_tenets"||
           action=="ideology_action"||action=="cancel_ideology_action"){
            const auto& e=h.at("effect");
            if(!h.contains("country_id")||!e.contains("country_id")||e.at("country_id")!=h.at("country_id")||
               !e.contains("action")||e.at("action")!=action||!e.contains("completed")||!e.at("completed").is_boolean())return false;
            for(auto key:{"action_key","system_id","ideology_id","tenet_key","tenet_slot","tenet_index","initial_draw"})
                if(requested.contains(key)&&(!e.contains(key)||e.at(key)!=requested.at(key)))return false;
            if(discovery&&(!yes(e,"native_command_returned")||!requested.contains("action_key")||
               yes(e,"completed")!=yes(e,"activation_confirmed")||
               (yes(e,"completed")&&!yes(e,"usage_change_observed")&&!yes(e,"quoted_amounts_match"))))return false;
            out.update(fields(e));
            out["completion_confirmed"]=yes(e,"completed");
            if(!yes(e,"completed"))out.update({{"readback_confirmed",false},{"operation_phase","outcome_unknown"},
                {"status","outcome_unknown"},{"reason","native_action_effect_unconfirmed"},{"do_not_retry",true}});
        }
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="activate_relic"){
        const auto& e=h.at("effect");
        if(!yes(e,"completed")||!yes(e,"activation_confirmed")||!requested.contains("relic_key")||
           !e.contains("relic_key")||requested.at("relic_key")!=e.at("relic_key"))return false;
        for(auto key:{"relic_key","activation_confirmed","cost_raw","cooldown_days_remaining",
                      "charge_matches_quote","stockpile_delta_raw"})if(e.contains(key))out[key]=e.at(key);
    }
    if(h.at("method")=="order_build_special_expansion"&&requested.value("action","")=="upgrade"){
        const auto& e=h.at("effect");
        if(!yes(e,"upgrade_started")||!e.contains("megastructure_id")||!requested.contains("megastructure_id")||
           e.at("megastructure_id")!=requested.at("megastructure_id")||!e.contains("target_type")||
           !requested.contains("type")||e.at("target_type")!=requested.at("type"))return false;
        if(!yes(e,"completed"))out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false}});
        for(auto name:{"megastructure_id","current_type","target_type","megastructure_state","upgrade","upgrade_started",
                       "original_type","original_reference_state","build_queue_id","system_id","planet_id",
                       "cost_raw","charge_matches_quote","stockpile_delta_raw","completion_confirmed","completion_basis",
                       "conversion_confirmed","successor_megastructure_id"})if(e.contains(name))out[name]=e.at(name);
    }
    if(h.at("method")=="order_build_special_expansion"&&
       (requested.value("action","")=="dismantle"||requested.value("action","")=="abort_dismantle")){
        const auto& e=h.at("effect");
        const bool abort=requested.at("action")=="abort_dismantle";
        if(!yes(requested,"commit")||!e.contains("action")||e.at("action")!=requested.at("action")||
           !requested.contains("megastructure_id")||!e.contains("megastructure_id")||
           e.at("megastructure_id")!=requested.at("megastructure_id")||!e.contains("original_type")||
           !e.contains("current_type")||e.at("original_type")!=e.at("current_type")||
           !e.contains("dismantling")||e.at("dismantling")!=!abort)return false;
        if(abort){
            if(!yes(e,"cancellation_confirmed")||!yes(e,"completed")||!yes(e,"completion_confirmed")||
               !e.contains("aborted_finish_date_hours")||!e.contains("refund_confirmed"))return false;
        }else{
            if(!yes(e,"dismantle_started")||yes(e,"completed")||!e.contains("dismantle")||
               !e.at("dismantle").is_object()||!e.at("dismantle").contains("actor_id")||
               e.at("dismantle").at("actor_id")!=h.at("country_id")||
               !e.at("dismantle").contains("finish_date_hours")||e.at("dismantle").at("finish_date_hours").is_null())
                return false;
            out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false}});
        }
        out.update(fields(e));
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="cancel_terraforming"){
        const auto& e=h.at("effect");
        if(!yes(e,"cancellation_confirmed")||!yes(e,"completed")||!requested.contains("planet_id")||
           !e.contains("planet_id")||requested.at("planet_id")!=e.at("planet_id"))return false;
        for(auto name:{"planet_id","link_index","target_planet_class","terraforming_cancelled","cancellation_confirmed",
                       "stockpile_delta_raw","refund_confirmed","refund_raw","refund_matches_reserved","refund_status",
                       "reserved_resources_raw"})if(e.contains(name))out[name]=e.at(name);
        out["action"]="cancel_terraforming";
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="starbase_upgrade_platforms"){
        const auto& e=h.at("effect");
        if(!yes(e,"queue_item_confirmed")||!e.contains("platform_refits")||!e.at("platform_refits").is_array()||
           e.at("platform_refits").empty()||!e.contains("starbase_id")||!requested.contains("starbase_id")||
           e.at("starbase_id")!=requested.at("starbase_id"))return false;
        out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false}});
        for(auto name:{"starbase_id","queue_id","platform_refits","paid_refit_count","expected_refit_count","partial_execution",
                       "charge_raw","charge_confirmed","stockpile_delta_raw"})
            if(e.contains(name))out[name]=e.at(name);
        if(h.contains("cost_raw")&&h.at("cost_raw").is_object()){
            out["cost_raw"]=h.at("cost_raw");
            out["charge_matches_quote"]=yes(e,"charge_confirmed")&&h.at("cost_raw")==e.at("charge_raw");
        }
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="assign_first_contact"){
        const auto& e=h.at("effect");
        if(!yes(e,"completed")||!yes(e,"assignment_confirmed")||!e.contains("after")||!e.at("after").is_object())return false;
        const auto& after=e.at("after");
        for(auto key:{"first_contact_id","leader_id"}){
            if(!requested.contains(key)||!after.contains(key)||requested.at(key)!=after.at(key))return false;
            out[key]=after.at(key);
        }
        if(!after.contains("assigned_envoy_id")||after.at("assigned_envoy_id")!=requested.at("leader_id"))return false;
        out["assignment_confirmed"]=true;
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="starbase_dismantle"){
        const auto& e=h.at("effect");
        if(!yes(e,"completed")||!yes(e,"slot_empty")||!e.contains("installed_before")||
           !requested.contains("construction_key")||e.at("installed_before")!=requested.at("construction_key"))return false;
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="starbase_construction"){
        const auto& e=h.at("effect");
        if(!yes(e,"queue_item_confirmed")||!e.contains("queue_id")||!e.contains("queue_item_id")||!e.contains("charge_raw"))return false;
        out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false}});
        if(!e.contains("starbase_id")||!requested.contains("starbase_id")||requested.at("starbase_id")!=e.at("starbase_id"))return false;
        for(auto name:{"action","category","construction_key","slot_index"})if(requested.contains(name))out[name]=requested.at(name);
        for(auto name:{"starbase_id","queue_id","queue_item_id","queue_item_confirmed","charge_raw","charge_confirmed",
                       "stockpile_delta_raw","reserved_resources_raw","design_id"})if(e.contains(name))out[name]=e.at(name);
        if(h.contains("cost_raw")&&h.at("cost_raw").is_object()){
            out["cost_raw"]=h.at("cost_raw");
            out["charge_matches_quote"]=yes(e,"charge_confirmed")?J(h.at("cost_raw")==e.at("charge_raw")):J(nullptr);
        }
    }
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="auto_ship_design"){
        const auto& e=h.at("effect");
        if(!yes(e,"completed")||!e.contains("auto_generate_before")||!e.contains("auto_generate_designs")||
           !requested.contains("auto_generate")||!requested.at("auto_generate").is_boolean()||
           e.at("auto_generate_designs")!=requested.at("auto_generate")||
           e.at("auto_generate_before")!=!requested.at("auto_generate").get<bool>())return false;
    }
    out["paired_action"]=requested;
    out["effect"]=h.at("effect");
    if(yes(out,"dual_hull_confirmed"))out.at("effect")["source_preserved"]=nullptr;
    // The complete, equal native graphs are preserved once in the paired
    // order proof. Do not multiply every paid item in status and L0 replies.
    out.at("effect").erase("native_design_witness");
    out.at("effect").erase("native_template_witness");
    out.at("effect").erase("native_regroup_witness");
    out.at("effect").erase("native_upgrade_witness");
    out["completion_confirmed"]=yes(h.at("effect"),"completed");
    out["execution_stage"]="dual_native_effect";
    if(yes(out,"dual_project_observed")&&!yes(out,"completion_confirmed")&&!yes(out,"failure_confirmed"))
        out["execution_stage"]=yes(out,"project_created")?"dual_species_project_created":"dual_research_queue_confirmed";
    if(h.at("method")=="set_domain_control"&&requested.value("action","")=="enact_decision"&&yes(out,"queue_append_confirmed"))
        out["execution_stage"]="dual_decision_queue_confirmed";
    if(out.value("reason","")=="embark_batch_not_fully_verified")out["execution_stage"]="dual_partial_embark_observation";
    return true;
}
void followPaired(Ptr image,Id country,J& op,const J& remote);
enum class Stage { created,origin,broadcast,received,executed };
struct Passengers {
    using Rows=std::vector<std::pair<Id,Id>>;
    std::shared_ptr<const Rows> values;
    const auto& operator[](std::size_t i) const noexcept {return (*values)[i];}
    bool operator==(const Passengers& other) const noexcept {
        return values==other.values||(values&&other.values&&*values==*other.values);
    }
};
struct Ticket {
    Id country{},source{},sequence{},fleet{},target{};
    unsigned bit{};
    Id event{},definition{},option{};
    Passengers passengers{};
    Id count{};
    Id previous{};
    bool replace{};
    Id stationPlanet{UINT32_MAX};
    std::uint8_t stationClass{};
    Id site{UINT32_MAX};
    bool astralRift{};
    Id archiveSequence{};
    Id surveyPlanet{UINT32_MAX};
    std::uint64_t eventSubjectKind{};
    Id eventSubjectId{UINT32_MAX},eventSubjectFleet{UINT32_MAX};
    Id spyNetwork{UINT32_MAX},spyOperation{UINT32_MAX};
    fleet_move::Point point;
    bool archived()const noexcept {return site!=UINT32_MAX||spyOperation!=UINT32_MAX;}
    auto operator==(const Ticket&) const -> bool = default;
};
void beginHold(Ptr image,Id country,std::uint64_t epoch) noexcept;
J queryEvent(Ptr image,Id country,std::string_view method,const J& params);
unsigned switchRole(bool host) noexcept;
unsigned install(Ptr image,bool host) noexcept;
bool observingOutpost(Ptr image) noexcept;
bool observingStance(Ptr image) noexcept;
unsigned nativeAdapters() noexcept;
std::optional<bool> stanceMenu(Ptr image,Ptr state,Id country,Id fleet,Id desired) noexcept;
const char* prepare(Ptr image,Id country,Id source,unsigned bit,const J& p,Ptr& cmd,J& receipt);
bool arm(Ptr cmd,const std::string& id,const J& receipt);
void appendConfirmed(bool ok) noexcept;
void observe(Ptr command,Stage stage) noexcept;
Ticket before(Ptr cmd) noexcept;
void after(const Ticket&) noexcept;
void collect(J& events);
void retire(const std::string& id) noexcept;
void follow(Ptr image,Id country,J& operation);
void followStation(Ptr image,Id country,J& operation,const J& remote);
void receiveStations(Ptr image,Id country,const J& remote);
void receiveMoves(Ptr image,Id country,const J& remote);
void followMove(Ptr image,Id country,J& op,const J& remote);
void followSurvey(Ptr image,Id country,J& op,const J& remote);
void constructionResult(J& operation,const J& proof,bool station);
void receiveLandings(Ptr image,Id country,const J& remote);
void followLanding(Ptr image,Id country,J& operation,const J& remote);
}
