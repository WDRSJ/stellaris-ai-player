#pragma once
#include "core/additional_actions.hpp"
#include "domains/galactic_actions.hpp"
#include <array>
#include <cstdint>
#include <string_view>
#include <nlohmann/json.hpp>

namespace ai_player::m56::missions {
// The original 32-bit mask describes method families. These additional
// words describe the actual command observers on each machine. Wire order is
// append-only within a build. A missing or malformed peer map grants nothing.
struct ActionProfiles {
    static constexpr auto keys=[] {
        constexpr auto original=std::to_array<std::string_view>({
        "move","survey","stance","transport_move","retreat","merge","split_template","split_ship",
        "template_add_one","template_remove_one","upgrade","reinforce","repair","return_to_base","direct_attack",
        "embark","embark_all","disband","land","invade","army_retreat","set_army_deploy_in_orbit","set_army_builder_inclusion",
        "orbit_planet","use_bypass","explore_bypass","assign_scientist","auto_survey","research_anomaly","excavate_site","collect_data",
        "create_ship_design","update_ship_design","delete_ship_design","auto_ship_design",
        "starbase_construction","starbase_dismantle","starbase_upgrade_platforms",
        "edict_add","edict_remove","policy","hire_leader","cancel_queue","raise_queue","lower_queue","tradition","situation",
        "ascension_perk","cast_vote","assign_governor","assign_general","assign_council","unassign_governor","unassign_general",
        "unassign_council","assign_first_contact","market_trade","monthly_trade_add","monthly_trade_update","monthly_trade_remove",
        "toggle_building","destroy_building","downgrade_building","destroy_district","enact_decision","set_species_right",
        "set_colony_designation","clear_colony_designation","ascend_colony","resettle_pop","set_job_limit","set_automated_job_limit",
        "set_favorite_job","start_terraforming","cancel_terraforming","activate_relic","set_council_agenda","finish_council_agenda",
        "finish_council_agenda_early","start_special_project","special_build","special_upgrade","special_cancel",
        "create_species_template","modify_species_template","delete_species_template","apply_species_template","reform_government_civics",
        "follow_fleet","clear_orders","go_mia","federation_vote","federation_law","diplomatic_reply",
        "diplomatic_proposal","envoy_relation","trade_draft","claim_add","claim_remove","market_buy","market_sell",
        "special_dismantle","special_abort_dismantle","agreement_draft","defender_war_goal",
        "dismiss_leader","choose_leader_trait","set_autopick_leader_traits","assign_envoy","recall_envoy","change_envoy_task","assign_fleet_leader","unassign_fleet_leader",
        "federation_invite","federation_type","trade_cancel",
        "activate_astral_action","activate_artifact_action","shroud_delve","select_active_tenet","reroll_tenets","ideology_action","cancel_ideology_action","proxy_war",
        "track_event_chain","pin_event_chain","set_default_species_right","reset_species_rights","set_default_species","begin_uplifting",
        "research_system_anomalies",
        "start_spy_operation","cancel_spy_operation","set_spy_operation_auto_accept","spy_event_archive","cancel_move"
        });
        std::array<std::string_view,original.size()+galactic_orders::Actions.size()+7+additional::names.size()> all{};
        std::size_t i=0;
        for(auto name:original)all[i++]=name;
        constexpr std::size_t initialCommunity=12;
        static_assert(galactic_orders::Actions.size()>=initialCommunity);
        for(std::size_t k=0;k<initialCommunity;++k)all[i++]=galactic_orders::Actions[k];
        all[i++]="retrofit_fleet_template";
        for(std::size_t k=initialCommunity;k<galactic_orders::Actions.size();++k)all[i++]=galactic_orders::Actions[k];
        all[i++]="create_ship_design_from_hull";
        all[i++]="set_home_base";
        all[i++]="set_system_restriction";
        all[i++]="auto_research";
        for(auto name:additional::names)all[i++]=name;
        all[i++]="rift_event_archive";
        all[i++]="war_invitation";
        return all;
    }();
    static constexpr std::size_t wordCount=(keys.size()+31)/32;
    static constexpr std::size_t legacyWords=4;
    static_assert(wordCount>=legacyWords);
    std::array<std::uint32_t,wordCount> words{};
    static constexpr std::size_t index(std::string_view key) noexcept {
        for(std::size_t i=0;i<keys.size();++i)if(keys[i]==key)return i;
        return keys.size();
    }
    bool has(std::string_view key) const noexcept {
        const auto i=index(key);
        return i<keys.size()&&(words[i/32]&(1u<<(i%32)))!=0;
    }
    void set(std::string_view key,bool available=true) noexcept {
        const auto i=index(key);
        if(available&&i<keys.size())words[i/32]|=1u<<(i%32);
    }
    static bool valid(const nlohmann::json& packet) {
        auto it=packet.find("action_profiles");
        if(it==packet.end()||!it->is_array()||it->size()<legacyWords||it->size()>wordCount)return false;
        for(const auto& word:*it)if(!word.is_number_integer()||word<0||word>UINT32_MAX)return false;
        return true;
    }
    ActionProfiles common(const nlohmann::json& packet) const {
        ActionProfiles result;
        if(!valid(packet))return result;
        const auto& remote=packet.at("action_profiles");
        // An older peer cannot grant actions beyond its advertised prefix.
        for(std::size_t i=0;i<remote.size();++i)
            result.words[i]=words[i]&remote.at(i).get<std::uint32_t>();
        return result;
    }
    static std::string_view key(std::string_view method,std::string_view action) noexcept {
        if(method=="order_army_action"){
            if(action=="move")return "transport_move";
            if(action=="retreat")return "army_retreat";
            return action;
        }
        if(method=="order_build_special_expansion")
            return action=="upgrade"?"special_upgrade":action=="cancel"?"special_cancel":
                action=="dismantle"?"special_dismantle":action=="abort_dismantle"?"special_abort_dismantle":
                action.empty()||action=="build"?"special_build":"invalid";
        if(method=="order_survey")return action.empty()?"survey":action;
        if(method=="order_fleet_move")return action.empty()?"move":action=="cancel"?"cancel_move":action;
        if(method=="order_military_action"||method=="set_domain_control")return action;
        if(method=="create_ship_design"||method=="update_ship_design")return method;
        if(method=="embark_army")return "embark";
        return {};
    }
    bool allows(std::string_view method,std::string_view action) const noexcept {
        if(method=="propose_diplomatic_action"){
            if(action.empty())return has("envoy_relation")||has("trade_draft")||has("trade_cancel")||has("federation_law")||has("federation_invite")||has("federation_type")||has("agreement_draft")||has("defender_war_goal")||has("proxy_war")||has("diplomatic_proposal");
            if(action=="action_start_proxy_war")return has("proxy_war");
            if(action=="set_defender_war_goal")return has("defender_war_goal");
            if(action=="action_improve_relation"||action=="action_harm_relation")return has("envoy_relation");
            if(action=="action_offer_trade_deal")return has("trade_draft");
            if(action=="action_cancel_trade_deal")return has("trade_cancel");
            if(action=="action_negotiate_existing_agreement"||action=="action_demand_subjugation"||
               action=="action_ask_to_become_subjugated")return has("agreement_draft");
            if(action=="action_invite_to_federation")return has("federation_invite");
            if(action=="action_vote_for_federation_type")return has("federation_type");
            if(action=="action_vote_for_federation_law")return has("federation_law");
            return has("diplomatic_proposal");
        }
        if(method=="claim")return has("claim_add")||has("claim_remove");
        if(method=="respond_diplomatic_offer")return has("diplomatic_reply")||has("federation_vote")||has("war_invitation");
        if(method=="set_domain_control"&&action=="market_trade")return has("market_buy")||has("market_sell");
        const auto k=key(method,action);
        return k.empty()?method!="order_military_action"&&method!="order_army_action"&&method!="set_domain_control":has(k);
    }
};
}
