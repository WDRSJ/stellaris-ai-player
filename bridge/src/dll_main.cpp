#include "context/player_context.hpp"
#include "core/game_profile.hpp"
#include "core/operations.hpp"
#include "core/p0.hpp"
#include "core/paired_menu.hpp"
#include "core/steam_pair.hpp"
#include "core/p0_effects.hpp"
#include "domains/fleet_group.hpp"
#include "domains/notifications.hpp"
#include "core/strategy.hpp"
#include <MinHook.h>
#include "core/native_session.hpp"
#include "core/settlement.hpp"
#include "core/m56_evidence.hpp"
#include "domains/science_leader.hpp"
#include "domains/leader_orders.hpp"
#include "domains/spy_orders.hpp"
#include "domains/galactic_orders.hpp"
#include "domains/template_retrofit.hpp"
#include "domains/fleet_templates.hpp"
#include "domains/fleet_locations.hpp"
#include "domains/system_restriction_action.hpp"
#include "domains/auto_research_action.hpp"
#include "domains/additional_orders.hpp"
#include "domains/spy_event.hpp"
#include "core/frame_queue.hpp"
#include "core/order_metrics.hpp"
#include "domains/digest.hpp"
#include "core/observer_mode.hpp"
#include "core/peer_compatibility.hpp"
#include "core/game_clock.hpp"
#include "core/host_session.hpp"
#include "core/plugin.hpp"
#include "core/state_journal.hpp"
#include "core/update_journal.hpp"
#include "domains/construction_control.hpp"
#include "domains/construction_native.hpp"
#include "domains/economy_research.hpp"
#include "domains/empire_reforms.hpp"
#include "domains/fleet_control.hpp"
#include "domains/fleet_native.hpp"
#include "domains/outpost.hpp"
#include "domains/special_native.hpp"
#include "domains/wars.hpp"
#include "domains/designs.hpp"
#include "domains/design_pair.hpp"
#include "domains/design_catalog.hpp"
#include "domains/design_draft.hpp"
#include "domains/design_commit.hpp"
#include "domains/managed_events.hpp"
#include "domains/embark.hpp"
#include "domains/force_orders.hpp"
#include "domains/armies.hpp"
#include "domains/recruit.hpp"
#include "domains/recruit_orders.hpp"
#include "domains/invasion.hpp"
#include "domains/military.hpp"
#include "domains/reinforcement.hpp"
#include "domains/starbase.hpp"
#include "core/battle_watch.hpp"
#include "domains/empire_control.hpp"
#include "domains/diplomacy_dispatch.hpp"
#include "sdk/semantics.hpp"
#include "domains/government.hpp"
#include "domains/relics.hpp"
#include "domains/discoveries.hpp"
#include "domains/empire_choices.hpp"
#include "domains/council_agenda.hpp"
#include "domains/army_settings.hpp"
#include "domains/design_remove.hpp"
#include "domains/sectors.hpp"
#include "domains/terraforming.hpp"
#include "domains/archaeology.hpp"
#include "domains/event_chains.hpp"
#include "domains/situation_log.hpp"
#include "domains/navigation.hpp"
#include "domains/first_contact.hpp"
#include "domains/status.hpp"
#include "domains/world.hpp"
#include "hooks/present_hook.hpp"
#include "hooks/construction_decision.hpp"
#include "hooks/research_picker.hpp"
#include "ipc/pipe_server.hpp"
#include "ipc/wire_config.hpp"
#include "sdk/stellaris_sdk.hpp"

#include <fstream>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <semaphore>
#include <stdexcept>
#include <string_view>
#include <unordered_set>
#include <utility>
#include <vector>

#include "domains/upstream_read.inc"
#include "domains/diplomatic_details.inc"

namespace m51::observer {nlohmann::json stats();}
namespace ai_player {
namespace {

using namespace std::literals;

constexpr std::array diplomacy_reads{"get_diplomatic_actions"sv,"get_diplomatic_offers"sv,"get_claim"sv,"get_war_options"sv};
constexpr std::array diplomacy_writes{"propose_diplomatic_action"sv,"respond_diplomatic_offer"sv,"claim"sv,"declare_war"sv,"offer_peace"sv};
constexpr std::array event_reads{"get_pending_events"sv,"get_event_details"sv};
constexpr std::array design_reads{"get_ship_designs"sv,"get_ship_design_options"sv,"validate_ship_design"sv};
constexpr std::array ground_reads{"get_armies"sv,"get_army_recruit_options"sv,"get_invasion_options"sv};
constexpr std::array domain_methods{
    event_reads[0],event_reads[1],
    design_reads[0],design_reads[1],design_reads[2],
    ground_reads[0],ground_reads[1],ground_reads[2],
    diplomacy_reads[0],diplomacy_reads[1],diplomacy_reads[2],diplomacy_reads[3],
    "get_status"sv, "get_economy"sv, "get_planets"sv, "get_colonies"sv, "get_colonization_options"sv, "get_colony_ship_build_options"sv, "get_species"sv, "get_research"sv,
    "get_military_ship_build_options"sv, "get_military_action"sv, "get_wars"sv, "get_special_expansion_options"sv, "get_galaxy"sv, "get_expansion"sv, "get_fleets"sv, "get_star_systems"sv, "get_government"sv, "get_leaders"sv,
    "get_diplomacy"sv, "get_situations"sv, "get_events"sv, "get_traditions"sv
};
constexpr std::array context_methods{
    "get_connection"sv, "get_capabilities"sv, "get_session"sv, "list_empires"sv, "observe_empire"sv,
    "get_host_state"sv, "host_control"sv,
    "clear_observation"sv, "get_identity"sv, "get_control_state"sv, "get_changes"sv, "set_research"sv,
    "set_research_mode"sv, "release_research_control"sv, "get_research_control_state"sv, "wait_for_update"sv
};
constexpr std::array construction_methods{
    "get_planet_build_options"sv, "queue_construction"sv, "set_construction_mode"sv,
    "release_construction_control"sv, "get_construction_control_state"sv
};
constexpr std::array fleet_methods{"update_ship_design"sv,"recruit_army"sv,"create_ship_design"sv,"order_army_action"sv,"order_military_action"sv, "build_military_ship"sv, "order_build_special_expansion"sv, "order_fleet_move"sv, "order_survey"sv, "order_build_outpost"sv, "order_colonization"sv, "build_colony_ship"sv};
constexpr std::array control_methods{"set_fleet_control"sv, "set_domain_control"sv, "set_empire_control_mode"sv};

Json Reply(const Json& id, std::string_view status, Json data = Json::object()) {
    return {{"protocol_version", wire::version}, {"request_id", id}, {"status", status},
            {"session_id", nullptr}, {"player_id", nullptr}, {"country_id", nullptr},
            {"game_date", nullptr}, {"revision", 0}, {"data", std::move(data)}};
}

Json Message(std::string_view text) { return {{"message", text}}; }

bool IsIdentifier(const Json& value) {
    if (!value.is_string()) return false;
    const auto& id = value.get_ref<const std::string&>();
    return !id.empty() && id.size() <= 128;
}

bool IsGameKey(const Json& value) {
    if(!value.is_string())return false;
    const auto& key=value.get_ref<const std::string&>();
    return !key.empty()&&key.size()<=256&&key.find('\0')==key.npos;
}

bool NullOrIdentifier(const Json& value, std::string_view expected) {
    return value.is_null() || (value.is_string() && value.get_ref<const std::string&>() == expected);
}

std::optional<std::uint64_t> Unsigned(const Json& object, const char* key, std::uint64_t maximum) {
    const auto found = object.find(key);
    if (found == object.end() || !found->is_number_integer()) return std::nullopt;
    if (!found->is_number_unsigned() && found->get<std::int64_t>() < 0) return std::nullopt;
    const auto number = found->get<std::uint64_t>();
    return number <= maximum ? std::optional(number) : std::nullopt;
}

bool ValidResolutionRead(const Json& p){
    if(!m56::yes(p,"resolutions"))return false;
    const bool proposals=p.contains("resolution_view")&&p.at("resolution_view")=="proposals";
    const bool favors=p.contains("resolution_view")&&p.at("resolution_view")=="favors";
    const bool members=p.contains("resolution_view")&&p.at("resolution_view")=="members";
    const bool focus=p.contains("resolution_view")&&p.at("resolution_view")=="focus";
    if(p.contains("resolution_view")&&!proposals&&!favors&&!members&&!focus)return false;
    if((p.contains("target_country_id")&&p.contains("ideology_id"))||
       (favors&&!p.contains("resolution_id")))return false;
    for(const auto& [k,v]:p.items()){
        if(k=="resolutions"||k=="resolution_view"||k=="limit"||k=="offset")continue;
        if(!members&&!proposals&&!focus&&k=="resolution_id"&&Unsigned(p,k.c_str(),0xfffffffeu))continue;
        if(proposals||focus){
            if(k=="resolution_key"&&v.is_string()&&v.get_ref<const std::string&>().size()<=256&&IsGameKey(v))continue;
            if(proposals&&p.contains("resolution_key")&&(k=="target_country_id"||k=="ideology_id")&&Unsigned(p,k.c_str(),0xfffffffeu))continue;
        }
        if(favors&&k=="favors"&&v.is_array()&&!v.empty()&&v.size()<=128){
            std::vector<std::uint32_t> seen;
            std::uint64_t total=0;
            for(const auto& row:v){
                if(!row.is_object()||row.size()!=2)return false;
                const auto who=Unsigned(row,"country_id",0xfffffffeu),count=Unsigned(row,"count",0x7fffffffu);
                if(!who||!count||!*count||std::ranges::find(seen,*who)!=seen.end())return false;
                total+=*count;
                if(total>0x7fffffffu)return false;
                seen.push_back(static_cast<std::uint32_t>(*who));
            }
            continue;
        }
        return false;
    }
    return true;
}

bool ValidSpyRead(const Json& p){
    const bool options=p.contains("operation_options");
    if(options&&(p.at("operation_options")!=true||!Unsigned(p,"network_id",0xfffffffeu)||
       (p.contains("limit")&&!Unsigned(p,"limit",8))))return false;
    for(const auto& [k,v]:p.items()){
        if(k=="spy_networks"||k=="network_id"||k=="offset"||k=="limit")continue;
        if(options){
            if(k=="operation_options"||(k=="operation_key"&&v.is_string()&&v.get_ref<const std::string&>().size()<=256&&IsGameKey(v)))continue;
            if(k=="spy_target_id"&&p.contains("operation_key")&&Unsigned(p,"spy_target_id",0xfffffffeu))continue;
            if(k=="auto_accept"&&v.is_boolean())continue;
            if(k=="asset_ids"&&v.is_array()&&v.size()<=spy_orders::MaxAssets){
                std::vector<std::uint32_t> seen;
                for(const auto& id:v){
                    if(!id.is_number_integer()||id<0||id>=0xffffffffu)return false;
                    auto raw=id.get<std::uint32_t>();
                    if(std::ranges::find(seen,raw)!=seen.end())return false;
                    seen.push_back(raw);
                }
                continue;
            }
        }else if(k=="asset_offset"||k=="operation_offset"||k=="spy_operation_id"||
                 k=="operation_asset_offset"||k=="operation_event_offset")continue;
        return false;
    }
    return true;
}

Json SpyRead(std::uintptr_t image,std::uintptr_t country,std::uint32_t actor,Json args){
    args.erase("spy_networks");
    if(args.contains("operation_options"))return spy_orders::Options(image,actor,args);
    return upstream_read::SpyNetworks(image,country,actor,args);
}

bool ValidDesignRead(const Json& p){
    const bool layout=p.contains("layout_view");
    for(const auto& [k,v]:p.items()){
        if(k=="offset"||k=="limit"||(k=="design_id"&&Unsigned(p,"design_id",0xfffffffeu)))continue;
        if(layout){
            if(k=="layout_view"&&(v=="stages"||v=="sections"||v=="slots"||v=="core_components"))continue;
            if(k=="expected_version"&&IsIdentifier(v))continue;
            if(k=="stage_index"&&Unsigned(p,"stage_index",255))continue;
            if(k=="section_index"&&Unsigned(p,"section_index",255))continue;
        }else{
            if(k=="detail"&&v.is_boolean())continue;
            if(k=="reference_offset"&&Unsigned(p,"reference_offset",1048576u))continue;
            if(k=="reference_limit"&&Unsigned(p,"reference_limit",128).value_or(0)>0)continue;
            if(k=="hull_key"&&v.is_string()&&!v.get_ref<const std::string&>().empty())continue;
        }
        return false;
    }
    return !layout||(p.contains("design_id")&&(p.at("layout_view")=="slots")==p.contains("section_index")&&
                    (p.at("layout_view")!="stages"||!p.contains("stage_index")));
}

bool MapRead(const Json& p) {
    return p.contains("purpose")||p.contains("route_fleet_id");
}

Json QueryMap(std::uintptr_t base,std::uint32_t country,const Json& p,bool paired,space::OutpostInspector inspect,
              bool pairedCollect=false) {
    const auto bad=[](const char* reason)->Json{return {{"status","invalid_request"},{"reason",reason}};};
    const auto unavailable=[](const char* reason)->Json{
        return {{"status","unavailable_action"},{"reachable",nullptr},{"readback_complete",false},{"reason",reason}};
    };
    const auto route=p.contains("route_fleet_id");
    if(route==p.contains("purpose")||(!route&&!p.at("purpose").is_string()))return bad("map_mode_mismatch");
    const auto purpose=p.value("purpose","");
    const bool body=purpose=="colonizable"||purpose=="deposit"||purpose=="bodies";
    const bool killerTargets=purpose=="planet_killer_targets";
    const bool scienceTasks=purpose=="science_tasks"||killerTargets;
    const char* taskFleet=killerTargets?"fleet_id":"science_fleet_id";
    const bool projectsHere=purpose=="projects"||purpose=="debris"||scienceTasks;
    if(!route&&!body&&!projectsHere&&purpose!="unsurveyed"&&purpose!="outpost")return bad("unknown_search_purpose");
    for(const auto& [key,v]:p.items()){
        if(key=="purpose"||(key=="only_unsurveyed"&&v==false)||(key=="detail"&&v==false))continue;
        if(key=="offset"&&Unsigned(p,"offset",0x100000))continue;
        if(key=="limit"&&Unsigned(p,"limit",route?100u:50u)&&v>0)continue;
        if(key=="window_id"&&m56::token(v)&&v.get_ref<const std::string&>().starts_with("map-"))continue;
        if((key=="system_id"||(route&&key=="route_fleet_id"))&&Unsigned(p,key.c_str(),0xfffffffeu))continue;
        if(route)return bad("route_requires_only_fleet_and_system");
        if(projectsHere){
            if(key==taskFleet&&Unsigned(p,taskFleet,0xfffffffeu))continue;
            if(scienceTasks&&key=="available_only"&&v.is_boolean())continue;
            return bad("project_map_filter_not_applicable");
        }
        if((key=="from_system_id"||(key=="body_start"&&body)||
            (key=="deposit_start"&&purpose=="deposit")||(key=="species_id"&&purpose=="colonizable")||
            (key=="constructor_fleet_id"&&purpose=="outpost")||(key=="science_fleet_id"&&purpose=="unsurveyed"))&&
            Unsigned(p,key.c_str(),0xfffffffeu))continue;
        if(key=="resource"&&purpose=="deposit"&&IsGameKey(v))continue;
        if(key=="max_jumps"&&Unsigned(p,key.c_str(),0xffffffu))continue;
        if(key=="available_only"&&v.is_boolean()&&(purpose=="outpost"||purpose=="colonizable"||
           (purpose=="unsurveyed"&&p.contains("science_fleet_id"))))continue;
        return bad("map_filter_not_applicable");
    }
    if((route||purpose=="bodies"||projectsHere)&&!p.contains("system_id"))return bad("system_id_required");
    if(scienceTasks&&!p.contains(taskFleet))return bad(killerTargets?"fleet_id_required":"science_fleet_id_required");
    if(!p.contains("window_id")&&(p.value("offset",0u)||p.value("body_start",0u)||p.value("deposit_start",0u)))
        return bad("map_window_required");
    if(p.contains("deposit_start")&&!p.contains("body_start"))return bad("deposit_cursor_requires_body");
    const auto state=engine::Pointer(base+sdk::glob::g_CurrentGameState);
    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    std::uint32_t hours{};
    const auto live=[&]{
        std::uintptr_t load{};
        return state&&fleet_native::FrameReady(base)&&authority::Actor(base,country,actor)&&
            engine::Read(base+sdk::glob::s_pLoadGameProgress,load)&&!load&&
            engine::Pointer(base+sdk::glob::g_CurrentGameState)==state;
    };
    if(!live()||!engine::Read(state+sdk::rt::CGameState_date_hours,hours))return unavailable("map_frame_unavailable");
    if(projectsHere){
        auto info=scienceTasks?space::ScienceTasks(base,country,p,hours):
            projects::SystemProjects(base,country,p,hours,paired,pairedCollect);
        std::uint32_t after{};
        if(!live()||!engine::Read(state+sdk::rt::CGameState_date_hours,after)||after!=hours)
            return unavailable("map_observation_changed");
        return info;
    }
    if(route)return fleet_native::Route(base,country,p.at("route_fleet_id").get<std::uint32_t>(),
        p.at("system_id").get<std::uint32_t>(),p.value("offset",0u),p.value("limit",20u),p.value("window_id",""));
    for(const auto key:{"constructor_fleet_id","science_fleet_id"}){
        if(!p.contains(key))continue;
        const auto fleet=p.at(key).get<std::uint32_t>();
        if(!authority::OwnFleet(base,country,fleet))return unavailable("map_fleet_not_controlled");
        const auto view=space::ReadFleet(base,country,fleet);
        if(!view.readable||!(purpose=="outpost"?view.constructor:view.science))return unavailable("map_fleet_role_mismatch");
    }
    auto page=space::FindSystems(base,country,p,inspect);
    if(page.value("status","")!="ok")return page;
    if(p.contains("science_fleet_id"))
        fleet_native::SurveyChecks(base,country,p.at("science_fleet_id").get<std::uint32_t>(),page,false,paired);
    if(p.value("available_only",false)){
        Json filtered=Json::array();
        unsigned rejected{},unknown{};
        for(auto& row:page.at("systems")){
            const auto& check=purpose=="unsurveyed"&&row.contains("survey_check")?row.at("survey_check"):row;
            const char* key=purpose=="outpost"?"can_build_outpost":purpose=="unsurveyed"?"native_valid":"currently_available";
            if(m56::yes(check,key)||m56::yes(check,"native_append_valid"))filtered.push_back(std::move(row));
            else if(check.contains(key)&&check.at(key)==false)++rejected;
            else ++unknown;
        }
        page["returned_count"]=filtered.size();page["systems"]=std::move(filtered);
        page["rejected_on_page"]=rejected;page["unverified_on_page"]=unknown;
        if(unknown)page["readback_complete"]=false;
    }
    std::uint32_t after{};
    if(!live()||!engine::Read(state+sdk::rt::CGameState_date_hours,after)||hours!=after)
        return unavailable("map_observation_changed");
    return page;
}

template<class Supported>
void DescribeTemplateActions(Json& data,const Json& params,Supported supported){
    if(data.contains("delete_check")&&data.at("delete_check").is_object()){
        auto& check=data.at("delete_check");
        check["submission_supported"]=supported("delete_species_template");
        if(check.at("submission_supported")==true&&check.contains("native_valid")&&check.at("native_valid")==true)
            check["arguments"]={{"action","delete_species_template"},{"species_id",check.at("species_id")}};
    }
    if(params.contains("template_action")&&params.at("template_action").is_string()){
        const auto action=params.at("template_action").get<std::string>()+"_species_template";
        data["submission_supported"]=empire_reforms::Kind(action).has_value()&&supported(action);
    }
}

void DescribeResearchCancellation(Json& data,const Json& control,bool paired,bool profile){
    if(!data.is_object()||!data.contains("areas")||!data.at("areas").is_object())return;
    for(auto& [area,slot]:data.at("areas").items()){
        if(!slot.is_object())continue;
        const bool known=paired||control.contains(area);
        const auto& gate=paired||!known?control:control.at(area);
        const bool ready=paired?gate.value("experiment_eligible",false):
            known&&gate.value("control_mode","")=="manual_hold"&&!gate.value("replacement_requested",false)&&
            !gate.value("cancellation_pending",false)&&(!gate.contains("pending_tech_key")||gate.at("pending_tech_key").is_null());
        const auto& current=slot.at("current");
        const bool valid=slot.value("ordinary_cancellation_candidate",false)&&current.is_object()&&
            current.contains("key")&&current.at("key").is_string()&&!current.at("key").get_ref<const std::string&>().empty()&&
            current.at("key").get_ref<const std::string&>().size()<=(paired?256u:4096u);
        Json cancel={{"method","set_research"},{"action","cancel"},{"requires_replacement",false},
            {"profile_available",profile},{"control_ready",ready},{"slot_eligible",valid},
            {"preflight_eligible",profile&&ready&&valid},{"native_validation","at_dispatch"}};
        if(!profile)cancel["reason"]="native_cancel_profile_unavailable";
        else if(!valid)cancel["reason"]=slot.contains("cancellation_blocker")&&!slot.at("cancellation_blocker").is_null()?
            slot.at("cancellation_blocker"):Json("current_technology_unavailable");
        else if(!ready)cancel["reason"]=paired?gate.value("reason","common_hold_unconfirmed"):
            !known||gate.value("control_mode","")!="manual_hold"?"manual_hold_required":"research_order_pending";
        if(valid)cancel["arguments"]={{"area",area},{"action","cancel"},{"expected_current_tech_key",current.at("key")}};
        slot["cancellation"]=std::move(cancel);
        if(!slot.contains("candidates")||!slot.at("candidates").is_array())continue;
        for(auto& card:slot.at("candidates")){
            if(!card.is_object()||!card.contains("key")||!card.at("key").is_string())continue;
            const auto& key=card.at("key").get_ref<const std::string&>();
            const bool supported=!key.empty()&&key.size()<=(paired?256u:4096u);
            const bool idle=slot.value("slot_state","")=="idle";
            const bool busy=current.is_object()&&current.contains("key")&&current.at("key")!=key;
            const auto& requirements=card.at("requirements");
            // An idle selection, a preference for the next open SP slot and
            // cancelling an active research project have distinct semantics.
            if(supported&&idle&&m56::yes(card,"availability")&&(!paired||ready))
                card["selection_arguments"]={{"area",area},{"tech_key",key}};
            if(supported&&!paired&&busy&&m56::yes(requirements,"native_area_matches")&&
               !m56::yes(requirements,"level_cap_reached")&&!m56::yes(gate,"replacement_requested")&&
               !m56::yes(gate,"cancellation_pending")&&(!gate.contains("pending_tech_key")||gate.at("pending_tech_key").is_null()))
                card["preference_arguments"]={{"area",area},{"tech_key",key},{"replace_current",false}};
            const bool eligible=supported&&valid&&profile&&ready&&m56::yes(card,"replacement_eligible");
            card["replacement_preflight_eligible"]=eligible;
            if(eligible)card["replacement_arguments"]={{"area",area},{"tech_key",key},
                {"expected_current_tech_key",current.at("key")},{"replace_current",true},{"cancel_confirm",true}};
        }
    }
}

void DescribeRecruitment(Json& menu,const Json& readiness) {
    if(!menu.is_object())return;
    const bool eligible=readiness.value("experiment_eligible",false);
    menu["quote_only"]=true;
    menu["submission_method"]="recruit_army";
    menu["submission_wired"]=readiness.value("implemented",Json(nullptr));
    menu["submission_supported"]=menu["recruit_supported"]=eligible;
    menu["recruit_readiness"]=readiness;
    const auto options=menu.find("options");
    if(options==menu.end()||!options->is_array()||m56::yes(menu,"residents_only"))return;
    for(auto& row:*options){
        row["submission_supported"]=eligible;
        const auto native=row.value("native_valid",Json(nullptr));
        row["can_submit"]=eligible?native:Json(false);
        if(!eligible)row["submission_reason"]=readiness.value("reason","submission_unavailable");
    }
}

bool ValidColonyRead(const Json& params) {
    const auto planet=Unsigned(params,"planet_id",0xfffffffeu);
    const auto colony=Unsigned(params,"colony_id",0xfffffffeu);
    return !(planet && colony) && (!(planet||colony) || !params.contains("offset") || params.at("offset")==0) &&
        params.size()==params.contains("offset")+params.contains("limit")+planet.has_value()+colony.has_value();
}
Json ReadColonyRoster(std::uintptr_t base,std::uintptr_t actor,std::uint32_t c,const Json& params,
                      std::uint32_t offset,std::uint32_t limit) {
    if(!params.contains("planet_id")&&!params.contains("colony_id"))
        return QueryEconomyResearch(base,actor,c,"get_planets",offset,limit);
    return QueryOwnedColony(base,actor,c,
        static_cast<std::uint32_t>(Unsigned(params,"planet_id",0xfffffffeu).value_or(engine::InvalidId)),
        static_cast<std::uint32_t>(Unsigned(params,"colony_id",0xfffffffeu).value_or(engine::InvalidId)));
}

bool ChartRead(const Json& p) {
    return p.contains("overview")||p.contains("map")||p.contains("center_system_id")||
        p.contains("jumps")||p.contains("system_id")||p.contains("lane_offset")||p.contains("window_id");
}
Json QueryChart(std::uintptr_t image,std::uint32_t c,const Json& p){
    const auto bad=[]()->Json{return {{"status","invalid_request"},{"reason","galaxy_view_fields_mismatch"}};};
    const bool overview=m56::yes(p,"overview"),exact=p.contains("system_id");
    for(const auto& [k,v]:p.items()){
        if(k=="offset"&&Unsigned(p,"offset",0x100000u)&&(!exact||v==0))continue;
        if(k=="limit"&&Unsigned(p,"limit",100)&&v>0)continue;
        if(k=="window_id"&&m56::token(v)&&v.get_ref<const std::string&>().starts_with("map-"))continue;
        if(overview&&k=="overview")continue;
        if(overview)return bad();
        if(k=="map"&&v==true)continue;
        if(exact){
            if(k=="system_id"&&Unsigned(p,"system_id",0xfffffffeu))continue;
            if(k=="lane_offset"&&Unsigned(p,"lane_offset",8192u))continue;
        }else{
            if(k=="center_system_id"&&Unsigned(p,"center_system_id",0xfffffffeu))continue;
            if(k=="jumps"&&Unsigned(p,"jumps",0x100000u))continue;
        }
        return bad();
    }
    if((!overview&&!exact&&!m56::yes(p,"map")&&!p.contains("center_system_id")&&!p.contains("jumps"))||
       (p.value("offset",0u)>0&&!p.contains("window_id")))return bad();
    const auto actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,c);
    const auto live=[&]{
        std::uintptr_t loading{};
        return actor&&fleet_native::FrameReady(image)&&authority::Actor(image,c,actor)&&
            engine::Read(image+sdk::glob::s_pLoadGameProgress,loading)&&!loading;
    };
    if(!live())return {{"status","unavailable_action"},{"reason","visible_map_unavailable"}};
    auto page=space::GalaxyChart(image,c,p);
    if(!live())return {{"status","resync_required"},{"reason","galaxy_actor_changed"}};
    return page;
}
bool HasSectorSelector(const Json& params) {
    return params.contains("sectors")||params.contains("sector_id")||params.contains("unassigned");
}
bool ValidSectorSelector(const Json& params) {
    if(!params.contains("sectors")||params.at("sectors")!=true)return false;
    for(const auto& [key,value]:params.items()){
        if(key=="sectors"||key=="offset"||key=="limit")continue;
        if(key=="sector_id"&&Unsigned(params,"sector_id",0xfffffffeu)&&!params.contains("unassigned"))continue;
        if(key=="unassigned"&&value==true&&!params.contains("sector_id"))continue;
        return false;
    }
    return true;
}
Json ReadSectors(std::uintptr_t image,std::uintptr_t country,std::uint32_t c,const Json& params,
                 std::uint32_t offset,std::uint32_t limit){
    const auto exact=static_cast<std::uint32_t>(Unsigned(params,"sector_id",0xfffffffeu).value_or(engine::InvalidId));
    return sectors::Page(image,country,c,exact,params.contains("unassigned"),offset,std::min(limit,32u));
}

bool Writes(std::string_view method) noexcept {
    return method=="host_control" || method=="embark_army" || method=="resolve_event" ||
        std::ranges::find(diplomacy_writes,method)!=diplomacy_writes.end() ||
        std::ranges::find(fleet_methods,method)!=fleet_methods.end() ||
        std::ranges::find(control_methods,method)!=control_methods.end() ||
        method=="observe_empire" || method=="clear_observation" || method=="set_research" ||
        method=="set_research_mode" || method=="release_research_control" ||
        method=="queue_construction" || method=="set_construction_mode" || method=="release_construction_control";
}
Json RouteB() { return m56::session::report(); }

class Runtime {
public:
    Runtime(Settings configuration, std::uintptr_t base)
        : settings(std::move(configuration)), image(base), supported(MatchesBuild(base)), players(base),
          accepting(CreateEventW(nullptr, TRUE, settings.mode == Mode::host, nullptr)),
          suspended(CreateEventW(nullptr, TRUE, settings.mode != Mode::host, nullptr)) {
        if (!accepting || !suspended) throw std::runtime_error("Could not create pipe state events");
    }

    void RunPipe(HANDLE stop) {
        const HANDLE events[]{stop, accepting.get()};
        while (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
            ServePipe(stop, suspended.get(), [this](Json request, const PipeConnected& connected) {
                return Process(std::move(request), connected);
            });
        }
    }

    std::atomic_uint64_t frames_entered{},frames_deferred{},frames_reentrant{},frames_processed{};
    std::atomic_flag sampling=ATOMIC_FLAG_INIT;
    void RegisterHostRuntime(std::chrono::steady_clock::time_point now,std::string_view role,std::uint64_t generation) {
        if(bootstrapRole!=role || bootstrapGeneration!=generation) {
            if(settings.log_enabled)Log(settings,"AI Player role: "+std::string(role));
            bootstrapRole=role;
            bootstrapGeneration=generation;
            bootstrapDone=false;
            bootstrapPublished=false;
            nextBootstrap=now;
            // Keep the previous child handle to prevent overlapping registrations.
            // Its exit code can never complete a new role's registration.
            if(bootstrapProcess)bootstrapStale=true;
        }
        if(now<nextBootstrap)return;
        if(!bootstrapPublished){
            bootstrapPublished=host_session::PublishRole(settings.directory,role,generation,m56::Build);
            if(!bootstrapPublished){nextBootstrap=now+5s;return;}
        }
        if(bootstrapProcess){
            if(WaitForSingleObject(bootstrapProcess.get(),0)!=WAIT_OBJECT_0)return;
            DWORD status{};
            const bool stale=std::exchange(bootstrapStale,false);
            bootstrapDone=!stale&&GetExitCodeProcess(bootstrapProcess.get(),&status)&&status!=75;
            bootstrapProcess.reset();
            if(!stale){nextBootstrap=now+30s;return;}
        }
        if(bootstrapDone||(role!="host"&&role!="sp"))return;
        nextBootstrap=now+30s;
        const auto node=settings.directory/L"runtime"/L"node.exe";
        const auto task=settings.directory/L"Host-DSH.mjs";
        const auto regular=[](const std::filesystem::path& path){
            std::error_code error;
            return std::filesystem::is_regular_file(std::filesystem::symlink_status(path,error));
        };
        if(!regular(settings.directory/L"unified.json")||!regular(node)||!regular(task))return;
        auto args=L"\""+node.wstring()+L"\" \""+task.wstring()+L"\" --auto "+
            (role=="host"?L"host ":L"sp ")+std::to_wstring(GetCurrentProcessId())+L" "+std::to_wstring(generation);
        STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION process{};
        if(CreateProcessW(node.c_str(),args.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,nullptr,
            settings.directory.c_str(),&si,&process)){
            CloseHandle(process.hThread);
            bootstrapProcess.reset(process.hProcess);
            nextBootstrap=now;
        }else Log(settings,"DSH registration helper unavailable");
    }
    void OnFrame() {
        if(++frames_entered==1&&settings.log_enabled)Log(settings,"First game frame observed");
        if(sampling.test_and_set()){++frames_reentrant;return;}
        struct Unlock {std::atomic_flag& flag;~Unlock(){flag.clear();}} unlock{sampling};
        // Smoothing Present can occur during an active simulation tick. Defer
        // the complete sample and both queues, including non-fleet writes.
        if (engine::Pointer(image+sdk::glob::g_CurrentInGameIdler) && !fleet_native::FrameReady(image)) {++frames_deferred;return;}
        ++frames_processed;
        const auto now = std::chrono::steady_clock::now();
        if (now >= next_sample) {
            next_sample = now + 250ms;
            FlushDailyLogs();
            m56::automatic::discovery();
            players.Refresh();
            if(settings.mode==Mode::automatic){
                const auto& world=players.CurrentSession();
                const auto native=m56::session::current();
                const bool hostWorld=world&&(!world->multiplayer||(native.identified()&&native.host));
                const bool menu=!world&&engine::Pointer(image+sdk::glob::g_CurrentFrontEndIdler)&&
                    !engine::Pointer(image+sdk::glob::g_CurrentInGameIdler)&&!native.identified();
                const bool allowed=hostWorld||menu;
                const auto role=hostWorld?(world->multiplayer?"host":"sp"):menu?"menu":
                    (world&&world->multiplayer&&native.identified()&&!native.host?"peer":"unknown");
                RegisterHostRuntime(now,role,world?world->generation:0);
                if(allowed!=published_){
                    if(allowed){ResetEvent(suspended.get());SetEvent(accepting.get());}
                    else{ResetEvent(accepting.get());SetEvent(suspended.get());}
                    published_=allowed;
                }
            }
            RecordState(true);
        } else if (game_clock.TransitionPending(image)) {
            players.Refresh();
            RecordState();
        }
        if(hostAdvance.armed)ObserveHostAdvance(false);
        queue.Process(settings.frame_budget);
        // Performance can render inside a simulation tick. Fleet dispatch waits
        // for the next ordinary Present without delaying M0-M3 requests.
        if (fleet_native::FrameReady(image)) {
            if (fleet_sample_pending) {
                players.Refresh();
                RecordState();
            }
            space_queue.Process(settings.frame_budget);
        } else if (!players.CurrentSession()) {
            // Return game_not_loaded to stale clients, even in the main menu.
            space_queue.Process(settings.frame_budget);
        }
    }

    void OnSessionChanged() noexcept {
        if(settings.mode==Mode::automatic){
            ResetEvent(accepting.get());SetEvent(suspended.get());published_=false;
        }
        m56::automatic::soloEnd("session_changed");
        m56::solo::reset();
        m51::observer::boundary();
        m56::automatic::leave();
        m56::session::revoke();
        managed_events::Revoke();
        players.NotifySessionStarted();
        fleet_orders.Invalidate();
        fleets::ResetSurveyReadback();
        if (construction_hooks::Available()) construction::Invalidate();
        updates.Invalidate(players.Lifecycle());
    }

    bool FleetLocked(std::uint32_t country, std::uint32_t fleet) const noexcept {
        return fleet_orders.Locked(country, fleet);
    }

    bool FleetGuard(std::uint32_t country, std::uint32_t object, fleet_native::AiAction action) const noexcept {
        if(action==fleet_native::AiAction::RecruitArmy && !recruit::HasOrder(image,country,object)) return false;
        return fleet_orders.Guard(country, object, action, true);
    }

    std::uintptr_t OnResearchChoice(std::uintptr_t status, std::uint8_t area, std::uintptr_t original) {
        return players.PickResearch(status, area, original);
    }

    void OnLogicDay() {
        try {
            construction::OnLogicTick();
            PublishDailyEvents();
        } catch (...) {
            OutputDebugStringA("Stellaris AI Player construction tracking failed");
        }
        players.ProcessResearchFallback();
    }

    Json Process(Json request, const PipeConnected& connected) {
        const Json id = request.contains("request_id") && IsIdentifier(request["request_id"])
            ? request["request_id"] : Json(nullptr);
        if (id.is_null() || !request.contains("protocol_version") ||
            !request["protocol_version"].is_number_integer() || request["protocol_version"] != wire::version ||
            !request.contains("method") || !IsIdentifier(request["method"]) ||
            !request.contains("session_id") || !(request["session_id"].is_null() || IsIdentifier(request["session_id"])) ||
            !request.contains("player_id") || !(request["player_id"].is_null() || IsIdentifier(request["player_id"])) ||
            !request.contains("parameters") || !request["parameters"].is_object()) {
            return Reply(id, "invalid_request", Message("Invalid IPC envelope or protocol version"));
        }

        const std::string_view method = request["method"].get_ref<const std::string&>();
        if (method == "get_capabilities") return Capabilities(id);
        if(Writes(method)) {
            if(!request.contains("operation_id"))request["operation_id"]=id;
            if(!m56::token(request.at("operation_id")))return Reply(id,"invalid_request",Message("Invalid operation_id"));
        }
        if (method!="embark_army" && method!="resolve_event" && std::ranges::find(context_methods, method) == context_methods.end() &&
            std::ranges::find(fleet_methods, method) == fleet_methods.end() &&
            std::ranges::find(diplomacy_writes,method)==diplomacy_writes.end() &&
            std::ranges::find(control_methods, method) == control_methods.end() &&
            std::ranges::find(construction_methods, method) == construction_methods.end() &&
            std::ranges::find(domain_methods, method) == domain_methods.end()) {
            return Reply(id, "unsupported_action", Message("Unknown bridge method"));
        }
        if (!supported) return Reply(id, "unsupported_build", Message("SDK requires an exact PE build match"));
        if (!hooks_ready) return Reply(id, "error", Message("DX11 game-thread or session hook setup failed"));

        if (method == "wait_for_update") {
            if (multiplayer_seen.load()) return Reply(id,"multiplayer_unsupported",{{"mp_supported",false}});
            return WaitForUpdate(request, connected);
        }
        const bool space_write = method=="embark_army" || method=="resolve_event" || std::ranges::find(diplomacy_writes,method)!=diplomacy_writes.end() ||
            std::ranges::find(fleet_methods,method) != fleet_methods.end() ||
            std::ranges::find(control_methods,method) != control_methods.end();
        const bool changes_state=Writes(method);
        if (changes_state && !connected()) return Reply(id,"not_bound");
        const bool space_request = m56::yes(request.at("parameters"),"p0") ||
            (request.at("player_id").is_string()&&request.at("player_id").get_ref<const std::string&>().starts_with("paired-read-")) ||
            std::ranges::find(event_reads,method)!=event_reads.end() || std::ranges::find(design_reads,method)!=design_reads.end() || std::ranges::find(ground_reads,method)!=ground_reads.end() || std::ranges::find(diplomacy_reads,method)!=diplomacy_reads.end() ||
            method=="get_military_action" || method=="get_wars" ||
            method=="get_military_ship_build_options" || method=="get_special_expansion_options" || method == "get_star_systems" || method == "get_fleets" || space_write ||
            method=="get_colonization_options" || method=="get_colony_ship_build_options" ||
            method=="get_control_state" || method=="get_identity" || method=="observe_empire";
        const Json operation=changes_state?request.at("operation_id"):Json(nullptr);
        auto uncertain=[&] {return Reply(id,"outcome_unknown",{{"operation_id",operation},{"operation_phase","outcome_unknown"},
            {"do_not_retry",true},{"readback_required",true}});};
        auto ticket = (space_request ? space_queue : queue).Enqueue(
            [this, request = std::move(request), writer=connected.lease] { return Dispatch(request,writer); });
        if (!ticket) return Reply(id, "timeout", Message("Game-thread queue is full or stopped"));
        const auto deadline=std::chrono::steady_clock::now()+settings.request_timeout;
        if (changes_state) {
            while (std::chrono::steady_clock::now()<deadline &&
                   ticket->result.wait_for(25ms)!=std::future_status::ready) {
                if (connected()) continue;
                connected.lease->store(false);
                return ticket->Cancel()?Reply(id,"not_bound",{{"do_not_retry",true}}):uncertain();
            }
        }
        if (ticket->result.wait_until(deadline) != std::future_status::ready) {
            if (ticket->Cancel()) return Reply(id, "timeout", Message("Request expired before a game frame accepted it"));
            return changes_state
                ? uncertain()
                : Reply(id, "timeout", Message("Game-thread query did not finish before the deadline"));
        }
        try {
            return ticket->result.get();
        } catch (const std::exception& error) {
            Log(settings, error.what());
            return changes_state?uncertain():Reply(id, "error", Message("Game query failed"));
        }
    }

    Settings settings;
    const std::uintptr_t image;
    FrameQueue queue;
    FrameQueue space_queue;
    const bool supported;
    bool hooks_ready = false;
    bool picker_ready = false;

private:
    struct CloseEvent { void operator()(HANDLE h) const noexcept { CloseHandle(h); } };

    Json WaitForUpdate(const Json& request, const PipeConnected& connected) {
        const auto& id = request.at("request_id");
        const auto& params = request.at("parameters");
        const auto since = Unsigned(params, "since_revision", 9007199254740991ULL);
        const auto cursor = Unsigned(params, "event_cursor", 9007199254740991ULL);
        const auto timeout = Unsigned(params, "timeout_ms", 60000u);
        if (request.at("session_id").is_null() || request.at("player_id").is_null() || !since
            || !cursor || (params.contains("timeout_ms") && (!timeout || *timeout < 100u))) {
            return Reply(id, "invalid_request", Message("Expected bound scope, since_revision and event_cursor"));
        }
        if (!wait_slots.try_acquire()) return Reply(id, "server_busy", Message("Too many pending long polls"));
        struct Permit {
            std::counting_semaphore<4>& slots;
            ~Permit() { slots.release(); }
        } permit{wait_slots};
        // Internal catch-up reads must not spend the client's last 100 ms
        // waiting at the head while an unacknowledged MCP page is ready.
        const bool poll = params.contains("poll_only") && params.at("poll_only")==true;
        auto result = updates.Wait(request, *since, *cursor, std::chrono::milliseconds(poll?0u:timeout.value_or(20000u)), connected);
        if(params.value("foreground_wait",false) && result.value("status","")=="ok")
            m56::automatic::soloActivity(request);
        result["protocol_version"] = wire::version;
        const auto& reason = result.at("data").at("wake_reason");
        if (reason != "timeout") {
            auto event = Json{{"event", "update_wait"}, {"wake_reason", reason},
                {"from_cursor",*cursor},{"to_cursor",result.at("data").at("event_cursor")},
                {"event_count",result.at("data").at("events").size()}, {"game_date", result.at("game_date")}};
            LogResearch(event);
        }
        return result;
    }

    void LogResearch(Json& event) const noexcept {
        if (!settings.log_enabled || event.empty()) return;
        try {
            event["thread_id"] = GetCurrentThreadId();
            Log(settings, event.dump());
        } catch (...) {
            OutputDebugStringA("Could not format Stellaris AI Player research log entry");
        }
    }

    void FlushDailyLogs() {
        std::vector<Json> batches;
        {
            std::lock_guard lock(daily_logs_mutex);
            batches.swap(daily_logs);
        }
        for (auto& batch : batches)
            for (auto& event : batch) LogResearch(event);
    }

    void PublishDailyEvents() {
        // Only event delivery is serialized with the frame. Native submission
        // and readback have finished; on contention the frame can drain the batch.
        std::unique_lock publish(construction_publication, std::try_to_lock);
        if (!publish) return;
        auto batch = construction::TakeDailyEvents();
        if (!batch) return;
        Json events = Json::array();
        for (auto& event : batch->events){
            operations.event(batch->session_id,batch->player_id,event);
            auto record=event;record["country_id"]=batch->country_id;m56::trace("order",record);
        }
        for (const auto& event : batch->events)
            if (event.at("event") != "construction_native_blocked") events.push_back(event);
        if (!events.empty() && !updates.AppendScoped(batch->session_id, batch->player_id,
                batch->country_id, batch->lifecycle, events)) {
            construction::RestoreDailyEvents(std::move(*batch));
            return;
        }
        publish.unlock();
        if (settings.log_enabled) {
            for (auto& event : batch->events) {
                event["country_id"]=batch->country_id;
                if(event.contains("operation_id"))event.update({{"session_id",batch->session_id},{"player_id",batch->player_id},
                    {"build_id",m56::Build},{"pid",GetCurrentProcessId()},{"monotonic_ms",GetTickCount64()}});
            }
            std::lock_guard lock(daily_logs_mutex);
            daily_logs.push_back(std::move(batch->events));
        }
    }

    void LogColonyIssue(std::string_view method, const Json& details) const {
        if (!settings.log_enabled) return;
        Json entry = details;
        entry["event"] = "colony_resolution_failed";
        entry["method"] = method;
        if (const auto& player = players.CurrentPlayer()) entry["country_id"] = player->country_id;
        if (const auto& session = players.CurrentSession()) entry["game_date"] = session->game_date;
        Log(settings, entry.dump(-1, ' ', false, Json::error_handler_t::replace));
    }
    actions::Mask Actions() const {
        const bool ok = supported && hooks_ready;
        const bool fleets = ok && fleet_native::Available();
        return {ok && picker_ready, ok && construction_hooks::NextDayEnabled() && construction_hooks::SuppressionEnabled(),
                fleets, fleets && fleet_native::OutpostAvailable() && outpost::Available(image),
                fleets && fleet_native::ColonizationAvailable() && colonization::Available(image),
                fleets && colonization::Available(image) && colonizer_build::Available(image) &&
                fleet_native::ColonyBuildGuardAvailable() && colonizer_build::DeliveryHookAvailable(),
                fleets && special_native::Available(image) && engine::Pointer(image+0x25B07D0+16)==image+0xE1A720,
                fleets && fleet_native::DisbandFleetAvailable() && fleet_native::DisbandShipAvailable() &&
                    fleet_native::ReassignShipAvailable() && military::Available(image,"stance"),
                fleets && fleet_native::ColonyBuildGuardAvailable() && colonizer_build::MilitaryAvailable(image) &&
                    colonizer_build::MilitaryDeliveryAvailable(),
                fleets && (diplomatic_action::Available(image)||diplomatic_inbox::Available(image)||
                    claims::Available(image)||war_actions::Available(image)||diplomatic_action::VoteProfile(image)),
                fleets && fleet_native::ColonyBuildGuardAvailable() && recruit::Available(image),
                fleets && fleet_native::TransportGuardAvailable(),
                fleets && invasion::SubmissionProfile(image),fleets && managed_events::Ready(image)};
    }
    Json MilitaryCapabilities() const {
        Json r=Json::object();
        for (auto name:{"stance","reinforce","retreat","split_template","split_ship","template_add_one","template_remove_one","merge","upgrade","repair","return_to_base","set_home_base"})
            r[name]=supported && hooks_ready && fleet_native::Available() && military::Available(image,name);
        r["move"]=supported && hooks_ready && fleet_native::Available();
        r["direct_attack"]=supported && hooks_ready && fleet_native::Available() && fleet_attack::Profile(image);
        r["follow_fleet"]=r.at("direct_attack");
        r["clear_orders"]=supported&&hooks_ready&&fleet_native::Available()&&fleet_group::Profile(image,false);
        r["go_mia"]=supported&&hooks_ready&&fleet_native::Available()&&fleet_group::Profile(image,true);
        return r;
    }
    Json Capabilities(const Json& id) const {
        const Json queries = supported && hooks_ready ? Json(domain_methods) : Json::array();
        const bool space_ready = supported && hooks_ready && fleet_native::Available();
        Json controls = picker_ready ? Json({"research"}) : Json::array();
        if (construction_hooks::Available()) controls.push_back("construction");
        if (space_ready) controls.push_back("fleets");
        const auto mask=Actions();
        for(std::size_t i=10;i<mask.size();++i) if(mask[i]) controls.push_back(actions::registry[i].domain);
        return Reply(id, supported ? (hooks_ready ? "ok" : "error") : "unsupported_build", {
            {"build_target", game_profile::kTimestampText}, {"build_supported", supported}, {"hooks_ready", hooks_ready},
            {"singleplayer_observation", supported && hooks_ready}, {"multiplayer_observation", false},
            {"all_live_empire_types", supported && hooks_ready}, {"control_modes_scoped_to_save", true},
            {"control_survives_console_play",false},{"ai_only",true},{"writer_connection_required",true}, {"force_default", true},
            {"singleplayer_research_preferences", picker_ready},
            {"engine_queries", queries}, {"takeover", picker_ready && m56::strategy::available() &&
                construction_hooks::Available() && managed_events::Installed() && fleet_native::Available()},
            {"takeover_scope","singleplayer_full_strategy_requires_confirmed_bound_actor"},
            {"strategy_native",m56::strategy::status()},
            {"native_ai_suppression", construction_hooks::SuppressionEnabled()}, {"milestone", "M5.6"},{"build_id",m56::Build},{"experimental_eligibility",{{"multiplayer_read","session_roster"},{"paired_read","first_qualified_session_read_only"},{"multiplayer_write",false},{"p0","paired_isolated_host_action_readiness"}}},
            {"performance_loaded",GetModuleHandleW(L"stellaris_perf.dll")!=nullptr},
            {"performance_diagnostics",{{"observed_module","stellaris_perf.dll"},{"runtime_version_verified",false},
                {"present_entered",frames_entered.load()},{"present_deferred",frames_deferred.load()},
                {"present_reentrant",frames_reentrant.load()},{"present_processed",frames_processed.load()},
                {"ai_post_hook",fleet_native::Available()},{"construction_hook",construction_hooks::Available()},
                {"coexistence_verified",false}}},{"capture_status",m56::statistics()},{"trace_armed",m56::capturing()},{"action_capability_dimensions",5},{"observation_marker","M51-OBSERVE.enabled"},{"observation_exclusive",false},{"observation_profile","m56-concurrent"},{"online_control","p0_isolated_candidate_only"},{"mp_supported",false},{"route_b",RouteB()},
            {"diplomacy",Actions()[9]}, {"diplomatic_tools",Actions()[9]?Json(diplomacy_writes):Json::array()},
            {"diplomatic_proposals",supported && hooks_ready && diplomatic_action::Available(image)},
            {"diplomatic_responses",supported && hooks_ready && diplomatic_inbox::Available(image)},
            {"claims",supported && hooks_ready && claims::Available(image)},
            {"peace_profile_verified",space_ready && war_actions::PeaceAvailable(image)},{"war_options",supported && hooks_ready && war_actions::Available(image)},{"military",Actions()[7]},{"ship_construction",Actions()[8]},
            {"tactical_heartbeat_days",settings.tactical_days},{"war_observation",supported && hooks_ready},
            {"military_commands",MilitaryCapabilities()},
            {"pending_event_access",{{"status","partial"},{"read",supported && hooks_ready && fleet_native::EventPostAvailable() && event_source::Profile(image)},
                {"selection",space_ready && managed_events::Ready(image)},{"coverage","verified_primary_owned_subjects"},
                {"inherited_on_strategy_hold",true},{"dialog_history_replay",false},
                {"execution_track","native_ai_selection"},{"exclusive",false},{"primary_preselection_gate",managed_events::Installed()},{"delays_ai",managed_events::Installed()},
                {"preference_lease_game_hours",managed_events::PreferenceHours},{"requires_domain","event_resolution"},
                {"human_windows",false},{"mp_supported",false},{"auto_manage",false}}},
            {"ship_designer",{{"status","partial"},{"read",supported && hooks_ready},
                {"validate",space_ready && design_draft::Available(image) && design_commit::Profile(image)},
                {"create",space_ready && design_draft::Available(image) && design_commit::Profile(image)},{"update",space_ready && design_draft::Available(image) && design_commit::Profile(image)},
                {"revision_mode","save_as_new_design"},{"revision_modes",{"save_as_new_design","native_replace","native_template_replace",design_component_edit::Mode}},
                {"in_place_same_id",space_ready && design_draft::Available(image) && design_commit::Profile(image) && design_component_edit::Profile(image)},
                {"in_place_scope","sp_unused_literal_military_single_stage_one_occupied_slot_verified_yard"},{"cost_complete",false},{"draft_quote","quote_starbase_id_stage0_domestic_military_requires_native_parity"},
                {"basis","owned_indexed_stage_all_stages_rechecked"},{"section_replacement",space_ready && design_draft::Available(image)},{"mp_supported",false}}},
            {"armies",{{"status","partial"},{"read",supported && hooks_ready},{"move_transport",space_ready},
                {"recruit",space_ready && recruit::Available(image)},{"embark",space_ready && embark::Profile(image)},
                {"land",space_ready && invasion::SubmissionProfile(image)},{"invade",space_ready && invasion::SubmissionProfile(image)},
                {"ground_retreat",space_ready && embark::RetreatProfile(image)},
                {"mp_supported",false},{"auto_manage",false}}},
            {"special_expansion",Actions()[6]}, {"verification_status","implemented_pending_verification"},
            {"unverified_components",{"M4.1c","M4-Runtime Lite","M4.1d","M4.2","M4.3","M5","M5.2","M5.3a","M5.3b","M5.3c","M5.3","M5.4","M5.5","M3-K01"}},
            {"runtime", "M4-Runtime Lite"}, {"session_lifecycle", supported && hooks_ready},
            {"event_buffer_capacity",128},{"critical_recovery_capacity",UpdateJournal::CriticalCapacity},
            {"digest_levels",{"L0","L1","L2"}},{"order_statistics","confirmed_tracked_async_orders"}, {"civilization_fingerprint", supported && hooks_ready},
            {"game_clock_awareness", supported && hooks_ready}, {"clock_control", false},
            {"wartime_micro_pause_reserved", settings.reserved_wartime_pause}, {"wartime_micro_pause_active", false},
            {"empire_control_modes", supported && hooks_ready}, {"control_tools", control_methods},
            {"empire_capability_filtering",supported && hooks_ready},
            {"colonization",Actions()[4]}, {"colonizer_build",Actions()[5]},
            {"colony_ship_construction",Actions()[5]},
            {"colony_ship_build_options",supported && hooks_ready && colonizer_build::Available(image)},
            {"colony_ship_delivery_observer",colonizer_build::DeliveryHookAvailable()},
            {"outpost_construction", Actions()[3]}, {"persistent_fleet_control", space_ready},
            {"ai_disband_fleet_guard", fleet_native::DisbandFleetAvailable()},
            {"ai_disband_ship_guard", fleet_native::DisbandShipAvailable()},
            {"ai_reassign_ship_guard", fleet_native::ReassignShipAvailable()},
            {"destruction_cause_tracking", false},
            {"control_domains", controls},
            {"science_ship_survey", space_ready}, {"fleet_movement", space_ready},
            {"fleet_task_protection", space_ready}, {"fleet_tools", space_ready ? Json(fleet_methods) : Json::array()},
            {"mod_semantic_descriptions", supported && hooks_ready && engine::semantic_detail::Profile(image)},
            {"ship_colony_zone_reconciliation", construction_hooks::NextDayEnabled()},
            {"singleplayer_construction_control", construction_hooks::Available()},
            {"next_day_construction", construction_hooks::NextDayEnabled()},
            {"weekly_construction", construction_hooks::WeeklyEnabled()},
            {"planet_construction", construction_hooks::NextDayEnabled()},
            {"ship_colony_construction", construction_hooks::NextDayEnabled()},
            {"construction_completion_events", construction_hooks::NextDayEnabled()},
            {"next_day_research", picker_ready && construction_hooks::Available()},
            {"construction_tools", construction_hooks::Available() ? Json(construction_methods) : Json::array()},
            {"construction_categories", construction_hooks::Available() ? Json({"district", "building"}) : Json::array()},
            {"singleplayer_research_control", picker_ready}, {"active_research_cancellation",picker_ready && construction_hooks::Available() && players.ResearchCancellationAvailable()},
            {"cancellation_requires",{"manual_hold","single_technology","action=cancel","expected_current_tech_key"}},
            {"replacement_requires",{"manual_hold","single_technology","replace_current","cancel_confirm","current_candidate"}},
            {"research_update_events", supported && hooks_ready}, {"strategic_heartbeat_days", UpdateJournal::HeartbeatDays},
            {"multiplayer_sync", false}, {"native_game_commands", false}, {"batch_commands", false},
            {"events", supported && hooks_ready && fleet_native::EventPostAvailable() && event_source::Profile(image)}, {"tracked_events_read", supported && hooks_ready},
            {"open_player_event_metadata", supported && hooks_ready}, {"event_resolution", space_ready && managed_events::Ready(image)},
            {"save_binding_restore", false}, {"configured_mode", settings.mode == Mode::host ? "host" : "auto"},
            {"change_scope", Json::array({"session", "game_date", "observed_country", "empire_summary",
                "open_player_events", "research_control", "construction_revision", "fleet_revision", "game_clock"})}
        });
    }

    Json StateReply(const Json& id, std::string_view status, Json data = Json::object()) const {
        if(data.is_object()){
            data["build_id"]=m56::Build;
            if(auto& s=players.CurrentSession())data["session_generation"]=std::to_string(s->generation);
        }
        game_clock.Decorate(data);
        auto result = Reply(id, status, std::move(data));
        result["revision"] = journal.Revision();
        if (const auto& session = players.CurrentSession()) {
            result["session_id"] = session->id;
            result["game_date"] = session->game_date;
        }
        if (const auto& player = players.CurrentPlayer()) {
            result["player_id"] = player->player_id;
            result["country_id"] = player->country_id;
        }
        return result;
    }

    Json Identity(bool details=false) const {
        const auto& player = players.CurrentPlayer();
        if (!player) return {{"context", "none"}, {"bound", false}, {"native_ai_suppressed", false}};
        Json identity{{"context", "singleplayer_research"}, {"control_domains", Json::array()},
                {"bound", true}, {"native_ai_suppressed", construction_hooks::SuppressionEnabled() && construction::HasManualHold()},
                {"pending_research", players.ResearchPreferences()},
                {"display_name", settings.display_name}, {"empire_name", player->display_name},
                {"session_generation", player->session_generation}};
        if(picker_ready)identity["control_domains"].push_back("research");
        if(construction_hooks::Available())identity["control_domains"].push_back("construction");
        identity.update(players.BoundEmpireInfo());
        identity.update(actions::Read(players, fleet_orders, player->country_id, Actions(),
            actions::Evaluate(image,player->country_id,Actions(),details)));
        auto& capabilities=identity["action_capabilities"];
        const bool space_ready=supported && hooks_ready && fleet_native::Available();
        const bool choice=space_ready && managed_events::Ready(image);
        capabilities["resolve_event"]={{"engine_supported",true},{"runtime_verified",choice},{"control_supported",false},{"empire_applicable","unknown"},
            {"currently_available",false},{"availability_state",choice?"query_required":"unavailable"},
            {"currently_available_state",choice?"query_required":"unavailable"},{"availability_known",!choice},
            {"mp_supported",false},{"auto_manage",false},{"unavailable_reason",choice?"query_new_ai_event":"native_event_source_unavailable"}};
        const auto draft_failure=design_draft::ProfileFailure(image);
        const bool designer=space_ready && !draft_failure && design_commit::Profile(image);
        capabilities["resolve_event"].update({{"event_preselection_supported",managed_events::Installed()},
            {"event_preselection_scope","primary_owned_ai_subject"},{"exclusive",false}});
        for(const auto key:{"ship_design_create","ship_design_update","ship_design_validate"}) {
            const bool enabled=designer;
            capabilities[key]={{"engine_supported",true},{"runtime_verified",enabled},{"control_supported",false},{"empire_applicable","unknown"},
                {"currently_available",false},{"availability_known",!enabled},{"mp_supported",false},
                {"currently_available_state",enabled?"query_required":"unavailable"},
                {"availability_state",enabled?"query_required":"unavailable"},{"auto_manage",false},
                {"unavailable_reason",enabled?"validate_exact_draft":!space_ready?"simulation_profile_unverified":draft_failure?draft_failure:"commit_profile_unverified"}};
        }
        const bool peace=space_ready && war_actions::PeaceAvailable(image);
        const bool needs_war=peace && battle.war==false;
        const auto peace_state=!peace || needs_war?"unavailable":battle.war?"query_required":"unknown";
        capabilities["offer_peace"]={{"engine_supported",true},{"runtime_verified",peace},
            {"control_supported",false},{"empire_applicable","unknown"},{"currently_available",false},
            {"availability_state",peace_state},{"currently_available_state",peace_state},{"availability_known",!peace || needs_war},
            {"unavailable_reason",!peace?"peace_profile_unverified":needs_war?"no_active_war":battle.war?"query_exact_war":"war_roster_unknown"},{"mp_supported",false}};
        const bool cancel=picker_ready && construction_hooks::Available() && players.ResearchCancellationAvailable();
        capabilities["research_cancel"]={{"engine_supported",true},{"runtime_verified",cancel},
            {"control_supported",false},{"empire_applicable","unknown"},{"currently_available",false},
            {"availability_state",cancel?"query_required":"unavailable"},{"currently_available_state",cancel?"query_required":"unavailable"},{"availability_known",!cancel},
            {"method","set_research"},{"action","cancel"},{"target_field","expected_current_tech_key"},
            {"unavailable_reason",cancel?"query_ordinary_research_slot":"ai_empire_cancellation_unverified"},{"mp_supported",false}};
        capabilities["research_cancel"]["control_supported"]=cancel;
        const bool can_move=space_ready;
        for (const auto key:{"army_recruit","army_embark","army_move","army_land","army_invade","army_retreat"}) {
            const bool embark_action=std::string_view(key)=="army_embark";
            const bool supported_action=can_move && (std::string_view(key)=="army_move" ||
                (embark_action && embark::Profile(image)) ||
                (std::string_view(key)=="army_recruit" && recruit::Available(image)) ||
                (std::string_view(key)=="army_retreat" && embark::RetreatProfile(image)) ||
                ((std::string_view(key)=="army_land" || std::string_view(key)=="army_invade") && invasion::SubmissionProfile(image)));
            const auto state=supported_action?"query_required":"unavailable";
            capabilities[key]={{"engine_supported",true},{"runtime_verified",supported_action},
                {"control_supported",(std::string_view(key)=="army_recruit" && Actions()[10]) || (std::string_view(key)=="army_move" && Actions()[11])},{"empire_applicable","unknown"},
                {"currently_available",false},{"availability_state",state},{"currently_available_state",state},
                {"availability_known",!supported_action},{"mp_supported",false},{"auto_manage",false},
                {"unavailable_reason",supported_action?(embark_action?"query_ground_army_and_planet":
                    std::string_view(key)=="army_recruit"?"query_colony_type_and_species":
                    std::string_view(key)=="army_retreat"?"query_ground_combat":"query_transport_and_target"):"native_submission_unverified"}};
        }
        for (auto name:{"army_embark","army_retreat"}) {
            if (space_ready) if (const auto why=embark::ProfileFailure(image,std::string_view(name)=="army_retreat"))
                capabilities[name]["unavailable_reason"]=why;
        }
        identity["full_strategy"]=m56::solo::status(player->country_id);
        if(m56::solo::held(player->country_id)){
            identity["empire_decision_pending"]=event_watch.WaitingForChoice();
            identity["context"]="singleplayer_strategy";
            identity["native_ai_suppressed"]=true;
            identity["control_domains"].push_back("full_strategy");
            identity["domain_native_actions"]=std::move(identity["native_actions"]);
            identity["native_actions"]=Json::array();
        }
        if (space_ready) identity["control_domains"].push_back("fleets");
        const auto mask=Actions();
        for(std::size_t i=10;i<mask.size();++i) if(mask[i]) identity["control_domains"].push_back(actions::registry[i].domain);
        if(identity.value("army_transport",false) ||
            (identity.value("army_recruitment",false) && recruit::HasActiveOrder(image,player->country_id)))
            identity["native_ai_suppressed"]=true;
        const bool science=space_ready&&science_leader::Profile(image);
        capabilities["assign_scientist"]={{"engine_supported",true},{"runtime_verified",science},
            {"empire_applicable","unknown"},{"control_supported",false},{"availability_known",!science},
            {"availability_state",science?"query_required":"unavailable"},{"currently_available",false},{"mp_supported",false}};
        for(auto& [key,entry]:capabilities.items())if(entry.is_object()){
            if(entry.contains("runtime_verified"))entry["native_profile_ready"]=entry.at("runtime_verified");
            entry["runtime_verified"]=false;
            if(!m56::yes(entry,"availability_known") && entry.value("availability_state","unknown")!="unavailable")
                entry["currently_available"]=nullptr;
        }
        identity["verification_scope"]=std::string(m56::Build)+"_no_live_acceptance";
        return identity;
    }

    void RecordState(bool sample_events = false, std::uint64_t* before_events = nullptr) {
        const auto& session = players.CurrentSession();
        const auto& player = players.CurrentPlayer();
        const auto session_id = session ? session->id : std::string{};
        const auto player_id = player ? player->player_id : std::string{};
        m56::solo::sync(session&&!session->multiplayer,session?session->generation:0,
                        player?player->country_id:engine::InvalidId);
        if(sample_events&&session&&!session->multiplayer)
            m56::automatic::soloObserve(session_id,session->game_date);
        operations.bind(session_id);
        if(session_id!=journal_session)m56::effects::marketSession(session_id);
        design_ledger.Bind(session_id);
        order_metrics::Bind(session_id);
        if(session && (sample_events || session->multiplayer))m56::sample(image,session->id,session->generation,session->game_date);
        multiplayer_seen.store(session && session->multiplayer);
        const bool new_scope = session_id != journal_session || player_id != journal_player;
        if(new_scope) designs::ObserveCountry(session_id,player?player->country_id:engine::InvalidId);
        Json snapshot{{"session_id", session ? Json(session_id) : Json(nullptr)},
                      {"game_date", session ? Json(session->game_date) : Json(nullptr)},
                      {"country_id", player ? Json(player->country_id) : Json(nullptr)}};
        Json events = Json::array();
        Json diagnostics = Json::array();
        Json research = Json::object();
        if (construction_hooks::Available()) construction::SyncScope(image, players);
        fleet_orders.Sync(image, players);
        recruitment.Sync(session_id);
        if(embark_session!=session_id) {
            settlements.clear();treaties.pending.clear();
            embark_session=session_id;
            uncertain_embarks.clear();
            uncertain_landings.clear();
            force_watch={};station_watch={};project_watch={};species_watch.Clear();terraform_watch={};
            projects::ClearProjectObservations();
            archaeology_watch={};spy_watch={};collect_watch={};mega_upgrade_watch={};navigation_watch={};garrison_watch={};
        }
        if (new_scope) {
            battle={};
            army_watch={};
            attention_watch.Reset();
            design_watch={};
            event_watch.Reset();
            reinforcement_tracker.Reset();
            inbox_tracker.Reset();
            fleet_orders.PendingOffers(engine::InvalidId,{});
        }
        fleet_sample_pending |= sample_events || new_scope;
        const bool safe_sample=fleet_sample_pending && fleet_native::FrameReady(image);
        if (safe_sample) {
            fleet_orders.Reconcile();
            fleet_sample_pending = false;
        }
        if (player) {
            events = players.SampleResearchControl();
            if (safe_sample && session && !session->multiplayer) {
                const auto c=player->country_id;
                const auto inbox_start=events.size();
                inbox_tracker.Sample(image,c,events);
                for (auto i=inbox_start;i<events.size();++i) events[i]["game_date"]=session->game_date;
                if (fleet_orders.Guard(c,engine::InvalidId,fleet_native::AiAction::Diplomacy))
                    fleet_orders.PendingOffers(c,diplomacy::Respondable(diplomatic_inbox::Read(image,c),c));
                if(players.BoundActorLive()){
                    settlements.sample(image,c,player->player_id,session->game_date,events);
                    treaties.sample(image,c,player->player_id,session->game_date,events);
                    operations.refreshInvitations(session_id,player_id,session->game_date,events,
                        [&](const Json& args,const Json& receipt,Json& proof){
                            return war_actions::RefreshInvitation(image,c,args,receipt,proof);
                        });
                }
                battle.Sample(image,c,players.GameDay(),session->game_date,events);
                if (!fleet_orders.Policy(c).value("event_resolution",false)) event_watch.Cancel();
                if (players.BoundActorLive()) event_watch.Sample(image,c,players,session->game_date,events,&last_open_events);
                else event_watch.Reset();
                if (players.BoundActorLive()) {
                    design_watch.Sample(image,c,session->game_date,events);
                    design_ledger.Reconcile(image,c,session->id,session->game_date,events,player->player_id,player->order_scope);
                    design_ledger.Deliver(operations,c,session_id,player_id,session->game_date,events,player->order_scope);
                    m56::effects::decisionEvents(c,player_id,session->game_date,events);
                }
                if (players.BoundActorLive()) recruitment.Sample(image,c,session->game_date,events);
                if (players.BoundActorLive()) army_watch.Sample(image,c,session->game_date,events);
                if (const auto view=military::Observe(image,c)) {
                    battle.Combat(*view,session->game_date,events);
                    const auto start=events.size();
                    reinforcement_tracker.Sample(image,c,view->fleets,events);
                    for (auto i=start;i<events.size();++i) events[i]["game_date"]=session->game_date;
                } else reinforcement_tracker.Reset();
            }
            snapshot["at_war"]=battle.war ? Json(*battle.war) : Json(nullptr);
            for(auto& receipt:fleet_orders.DrainReceipts(player->country_id)){
                operations.event(session_id,player_id,receipt,player->order_scope);
                if(receipt.contains("operation_id")){
                    m56::trace("readback",receipt);
                    LogResearch(receipt);
                }
            }
            auto fleet_events = fleet_orders.Drain(player->country_id);
            for (auto& event : fleet_events) events.push_back(std::move(event));
            if (safe_sample && session && !session->multiplayer && players.BoundActorLive())
                station_watch.Sample(image,player->country_id,player->order_scope,session->game_date,events);
            if (safe_sample && session && !session->multiplayer && players.BoundActorLive()){
                project_watch.Sample(image,player->country_id,player->order_scope,session->game_date,events);
                species_watch.Sample(image,player->country_id,player->order_scope,session->game_date,events);
                const auto first=events.size();
                attention_watch.Sample(image,player->country_id,false,events);
                for(auto i=first;i<events.size();++i)events[i]["game_date"]=session->game_date;
            }
            if (safe_sample && session && !session->multiplayer && players.BoundActorLive())
                collect_watch.Sample(image,player->country_id,player->order_scope,session->game_date,events);
            if (safe_sample && session && !session->multiplayer && players.BoundActorLive())
                m56::effects::anomalyEvents(player->country_id,player->order_scope,session->game_date,events);
            if (safe_sample && session && !session->multiplayer && players.BoundActorLive())
                navigation_watch.Sample(image,player->country_id,player->order_scope,session->game_date,events);
            if (safe_sample && session && !session->multiplayer && players.BoundActorLive())
                terraform_watch.Sample(image,player->country_id,player->order_scope,session->game_date,events);
            if (safe_sample && session && !session->multiplayer && players.BoundActorLive())
                mega_upgrade_watch.Sample(image,player->country_id,player->order_scope,session->game_date,events);
            if (safe_sample && session && !session->multiplayer && players.BoundActorLive())
                garrison_watch.Sample(image,player->country_id,player->order_scope,session->game_date,events);
            if (safe_sample && session && !session->multiplayer && players.BoundActorLive())
                archaeology_watch.Sample(image,player->country_id,player->order_scope,session->game_date,events);
            if (safe_sample && session && !session->multiplayer && players.BoundActorLive())
                force_watch.Sample(image,player->country_id,session->game_date,events,[&](const force_orders::Order& o){
                    uncertain_embarks.erase({o.country,o.army});
                    if (o.action=="invade" || o.action=="land") uncertain_landings.erase({o.country,o.fleet});
                });
            snapshot["fleet_revision"] = fleet_orders.Revision(player->country_id);
            research = players.ResearchControl();
            snapshot["empire_summary"] = ReadEmpireSummary(players.ResolveCountry(player->country_id));
            snapshot["research_control"] = research;
            snapshot["strategy_held"]=m56::solo::held(player->country_id);
            if(m56::solo::active())if(const auto why=m56::solo::fault())snapshot["strategy_fault"]=why;
            if (!session || session->multiplayer || !players.BoundActorLive()) last_open_events=nullptr;
            snapshot["open_player_events"] = last_open_events;
        } else if (new_scope) {
            last_open_events = nullptr;
        }
        game_clock.Sample(image, players, events, snapshot);
        std::unique_lock publish(construction_publication);
        if (player && construction_hooks::Available()) {
            auto economic = construction::Sample(sample_events, players.GameDay(), session->game_date);
            for (auto& event : economic) {
                if (fleet_orders.CoverIdle(player->country_id,event)) continue;
                if (event.at("event") == "construction_native_blocked") diagnostics.push_back(std::move(event));
                else events.push_back(std::move(event));
            }
            snapshot["construction_revision"] = construction::Revision();
        }
        for(auto& edge:events) {
            // Attention observations cannot themselves confirm a player order.
            if(edge.value("event","").starts_with("attention_"))continue;
            operations.event(session_id,player_id,edge,player?player->order_scope:0);
            if(player){auto record=edge;record["country_id"]=player->country_id;m56::trace("readback",record);}
        }
        journal.Record(std::move(snapshot), new_scope);
        journal_session = session_id;
        journal_player = player_id;
        auto state = StateReply(nullptr, "ok", {{"areas", std::move(research)}});
        state["data"]["at_war"]=battle.war?Json(*battle.war):Json(nullptr);
        const bool heartbeat=updates.Record(std::move(state),events,players.GameDay(),players.SampledLifecycle(),
            battle.war,settings.tactical_days,before_events);
        publish.unlock();
        for (auto& event : diagnostics) LogResearch(event);
        for (auto& event : events) {
            if(player&&event.contains("operation_id"))event.update({{"country_id",player->country_id},
                {"session_id",session_id},{"player_id",player_id},{"build_id",m56::Build},
                {"pid",GetCurrentProcessId()},{"monotonic_ms",GetTickCount64()}});
            LogResearch(event);
        }
        if (heartbeat) {
            auto event = Json{{"event", battle.war.value_or(false)?"tactical_heartbeat":"strategic_heartbeat"}, {"game_date", session->game_date},
                {"bound_country_id", player->country_id}};
            LogResearch(event);
        }
    }

    Json Fingerprint(std::uint32_t id) const {
        const auto& session = players.CurrentSession();
        const auto& player = players.CurrentPlayer();
        if (!session || session->multiplayer || id==engine::InvalidId) return nullptr;
        const auto country = players.ResolveCountry(id);
        if (!country) return nullptr;
        const bool bound = player && player->country_id == id;
        const auto species = QueryEconomyResearch(image, country, id, "get_species", 0, 1);
        const auto name = country + sdk::ent::CCountry::name;
        auto title = bound ? player->display_name : engine::PersistentName(image, name);
        if (title.empty()) title = engine::String(name + sdk::ent::CPersistentName::key);
        // Same bound-country origin checked in p0::matches. Never project
        // another country's origin from a fingerprint-only roster request.
        std::uint32_t origin{};
        const bool hasOrigin=bound&&engine::Read(country+sdk::ent::CCountry::starting_system,origin)
            &&origin!=engine::InvalidId;
        return {{"starting_system",hasOrigin?Json(origin):Json(nullptr)},{"country_id",id},{"empire_name",title},{"bound",bound},
            {"name_key",engine::String(name + sdk::ent::CPersistentName::key)},
            {"founder_species",species.contains("founder_species") ? species.at("founder_species") : Json(nullptr)},
            {"session_id",session->id},{"session_generation",std::to_string(session->generation)},
            {"persistent_save_id",nullptr}};
    }

    // Explicitly paired, read-only, first qualified local scope for C. Never instantiate a
    // PlayerContext or enter any command/control path for multiplayer.
    Json PairedQuery(const Json& request,const Session& scope) {
        const auto& id=request.at("request_id");
        const auto& p=request.at("parameters");
        const auto& method=request.at("method").get_ref<const std::string&>();
        const auto deny=[&]{return StateReply(id,"multiplayer_unsupported",{{"is_multiplayer",true},
            {"mp_supported",false},{"route_b",RouteB()},{"writes_allowed",false}});};
        if(request.at("session_id")!=scope.id||request.at("player_id")!="paired-read-"+scope.id||
           request.value("build_id","")!=m56::Build||!fleet_native::FrameReady(image))return deny();
        const auto frame=m56::session::current();
        const auto c=m56::session::resolve(image,frame,scope.id);if(!c)return deny();
        const auto country=players.ResolveCountry(*c);
        if(!authority::Actor(image,*c,country))return deny();
        if(!m56::session::canRead(frame,*c,method,true)){
            auto r=deny();
            r["data"]["qualification"]=m56::session::readiness(frame,*c,method,true);
            if(Writes(method))r["data"]["submitted"]=false;
            return r;
        }
        const auto off=Unsigned(p,"offset",0x100000),limit=Unsigned(p,"limit",100);
        if((p.contains("offset")&&!off)||(p.contains("limit")&&!limit)||limit==0)return StateReply(id,"invalid_request");
        const auto authorized=c;
        const bool diplomacyRead=std::ranges::find(diplomacy_reads,method)!=diplomacy_reads.end();
        const bool ground=std::ranges::find(ground_reads,method)!=ground_reads.end();
        const bool domainRead=diplomacyRead||ground||method=="get_colonization_options"||method=="get_military_ship_build_options"||
            method=="get_colony_ship_build_options"||method=="get_special_expansion_options"||method=="get_ship_designs"||method=="validate_ship_design"||
            method=="get_ship_design_options"||method=="get_military_action";
        const bool civicPage=method=="get_leaders"||method=="get_diplomacy"||method=="get_government"||method=="get_situations"||method=="get_traditions";
        const bool spyRead=method=="get_diplomacy"&&p.contains("spy_networks")&&p.at("spy_networks")==true;
        const bool dipDetails=method=="get_diplomacy"&&p.contains("diplomatic_view");
        if(spyRead&&!ValidSpyRead(p))return StateReply(id,"invalid_request");
        const bool resolutionRead=method=="get_diplomacy"&&p.contains("resolutions");
        if(resolutionRead&&!ValidResolutionRead(p))return StateReply(id,"invalid_request");
        if(civicPage)for(const auto& [k,v]:p.items()){
            if(k=="offset"||k=="limit")continue;
            if(dipDetails){
                if(k=="diplomatic_view"||k=="deal_id"||(k=="target_country_id"&&(p.at("diplomatic_view")=="intelligence"||p.at("diplomatic_view")=="pre_ftl"))||
                       ((k=="proposal_id"||k=="terms_offset")&&p.at("diplomatic_view")=="federation_votes")||
                       (k=="proposal_id"&&p.at("diplomatic_view")=="war_invitations"))continue;
                return StateReply(id,"invalid_request");
            }
            if(method=="get_government"&&(p.contains("archive")||p.contains("civic_targets"))){
                if(((k=="archive"&&(v==true||v=="vivarium"))||(k=="civic_targets"&&v==true))&&p.contains("archive")!=p.contains("civic_targets"))continue;
                return StateReply(id,"invalid_request");
            }
            if(method=="get_government"&&(p.contains("discoveries")||p.contains("empire_choices"))){
                if(p.contains("discoveries")?discoveries::ReadArgument(p,k,v):empire_choices::ReadArgument(p,k,v))continue;
                return StateReply(id,"invalid_request");
            }
            if(spyRead)continue;
            if(method=="get_leaders"&&((k=="assignments"&&v==true&&p.contains("leader_id"))||(k=="leader_id"&&Unsigned(p,k.c_str(),0xfffffffeu))||
               (k=="check_choices"&&v.is_boolean())))continue;
            if(method=="get_government"&&relics::ReadArgument(p,k,v))continue;
            if(method=="get_government"&&council_agenda::ReadArgument(p,k,v))continue;
            if(method=="get_government"&&p.contains("civics")&&p.at("civics")==true&&
                (k=="civics"||(k=="authorities"&&v==true)||((k=="civic_key"||k=="authority_key")&&v.is_string()&&v.get_ref<const std::string&>().size()<=256&&IsGameKey(v))||
                 ((k=="add_civics"||k=="remove_civics")&&v.is_array()&&v.size()<=empire_reforms::MaxCivics)))continue;
            if(method=="get_situations"&&p.contains("situation_id")){
                if((k=="situation_id"&&Unsigned(p,"situation_id",0xfffffffeu))||(k=="check_choices"&&v.is_boolean())||
                   (k=="approach_offset"&&Unsigned(p,k.c_str(),0x100000u)))continue;
                return StateReply(id,"invalid_request");
            }
            if(method=="get_situations"&&p.contains("event_chains")){
                if(event_chains::ReadArgument(p,k,v))continue;
                return StateReply(id,"invalid_request");
            }
            if(method=="get_situations"&&archaeology::ReadArgument(p,k,v))continue;
            if(resolutionRead)continue;
            if(method=="get_diplomacy"&&p.value("first_contacts",false)&&!p.contains("resolutions")&&
               ((k=="first_contacts"&&v==true)||(k=="first_contact_id"&&Unsigned(p,k.c_str(),0xfffffffeu))||
                (k=="check_choices"&&v.is_boolean())))continue;
            if(method=="get_government"&&p.value("edicts",false)&&(((k=="active_only"||k=="available_only")&&v.is_boolean())||(k=="edicts"&&v==true)||(k=="edict_key"&&v.is_string()&&!v.get_ref<const std::string&>().empty()&&v.get_ref<const std::string&>().size()<=256)))continue;
            if(method=="get_government"&&(k=="policy_offset"||k=="option_offset")&&Unsigned(p,k.c_str(),0x100000u))continue;
            if(method=="get_government"&&!p.value("edicts",false)&&!p.value("relics",false)&&
               ((k=="group_key"||k=="option_key")&&IsGameKey(v)||k=="check_choices"&&v.is_boolean()))continue;
            if(method=="get_situations"&&((k=="approach_offset"&&Unsigned(p,k.c_str(),0x100000u))||
                (k=="project_id"&&Unsigned(p,k.c_str(),0xfffffffeu))||(k=="projects"&&v==true)||
                (k=="check_choices"&&v.is_boolean())))continue;
            if(method=="get_traditions"&&k=="tradition_kind"&&(v=="tradition"||v=="ascension_perk"||v=="tree"))continue;
            if(method=="get_traditions"&&(k=="definition_key"||k=="tree_key")&&v.is_string()&&!v.get_ref<const std::string&>().empty()&&v.get_ref<const std::string&>().size()<=256)continue;
            if(method=="get_traditions"&&(k=="available_only"||k=="check_choices"||k=="prerequisite_only"||k=="native_detail")&&v.is_boolean())continue;
            return StateReply(id,"invalid_request");
        }
        const bool researchLedger=method=="get_research"&&p.contains("research_view");
        if(researchLedger&&!ValidResearchLedger(p))return StateReply(id,"invalid_request");
        const bool budgetRead=method=="get_economy"&&p.contains("breakdown")&&p.at("breakdown")==true;
        const bool marketRead=method=="get_economy"&&p.contains("market")&&p.at("market")==true;
        const bool rightsRead=method=="get_species"&&p.contains("rights")&&p.at("rights")==true;
        const bool modificationRead=method=="get_species"&&p.contains("modification")&&p.at("modification")==true;
        const bool speciesBrowser=method=="get_species"&&p.contains("species_view");
        const bool manageColony=method=="get_planets"&&p.contains("management")&&p.at("management")==true;
        const bool colonyRead=method=="get_colonies"||(method=="get_planets"&&!manageColony);
        if(colonyRead&&!ValidColonyRead(p))return StateReply(id,"invalid_request",{{"reason","colony_selector_mismatch"}});
        const bool chartRead=method=="get_galaxy"&&ChartRead(p);
        const bool sectorRead=method=="get_galaxy"&&HasSectorSelector(p);
        if(sectorRead&&!ValidSectorSelector(p))return StateReply(id,"invalid_request",{{"reason","sector_query_fields_mismatch"}});
        const bool attentionRead=method=="get_status"&&m56::yes(p,"attention");
        const bool outlinerRead=method=="get_status"&&m56::yes(p,"outliner");
        if(outlinerRead&&p.size()!=1)return StateReply(id,"invalid_request");
        if(!researchLedger&&!attentionRead&&!outlinerRead&&!rightsRead&&!modificationRead&&!speciesBrowser&&!manageColony&&!budgetRead&&!marketRead&&!civicPage&&!domainRead&&!sectorRead&&!chartRead&&!colonyRead&&method!="get_wars"&&method!="get_control_state"&&method!="get_planet_build_options"&&method!="get_star_systems"&&method!="get_fleets"&&
           p.size()!=off.has_value()+limit.has_value())return StateReply(id,"invalid_request");
        const auto from=static_cast<std::uint32_t>(off.value_or(0)),size=static_cast<std::uint32_t>(limit.value_or(20));
        Json data;
        if(method=="get_control_state"){
            if(!p.empty()&&(p.size()!=1||!p.contains("inspect_method")||!m56::token(p.at("inspect_method"))||
                !Writes(p.at("inspect_method").get<std::string>())))return StateReply(id,"invalid_request");
            data={{"route_b",RouteB()},{"control_state","paired_read_only"},{"common_hold",nullptr},
                {"common_release_confirmed",nullptr},{"capture_status",m56::statistics()}};
            if(p.contains("inspect_method"))
                data["inspected_action"]=m56::session::readiness(frame,*c,p.at("inspect_method").get<std::string>(),true);
        }else if(method=="get_planet_build_options"){
            auto planet=Unsigned(p,"planet_id",0xfffffffeU);
            if(!planet)return StateReply(id,"invalid_request");
            construction::OptionFilters filter;
            for(auto& [k,v]:p.items()){
                if(k=="planet_id"||k=="offset"||k=="limit")continue;
                if(k=="construction_type"&&v.is_string()&&(v=="building"||v=="district"||v=="replace_district"||v=="zone"||v==construction::BlockerAction||construction::EditsBuilding(v.get_ref<const std::string&>()))){filter.type=v.get<std::string>();continue;}
                if(k=="deposit_id"&&Unsigned(p,"deposit_id",0xfffffffeU)){filter.deposit=v.get<std::uint32_t>();continue;}
                if(k=="building_id"&&Unsigned(p,"building_id",0xfffffffeU)){filter.building=v.get<std::uint32_t>();continue;}
                if(k=="construction_key"&&v.is_string()&&!v.get_ref<const std::string&>().empty()&&v.get_ref<const std::string&>().size()<=4096){
                    filter.key=v.get<std::string>();if(filter.key.find('\0')!=filter.key.npos)return StateReply(id,"invalid_request");continue;
                }
                if((k=="district_id"||k=="zone_id"||k=="zone_slot_id")&&Unsigned(p,k.c_str(),0xfffffffeU)){filter.zone=v.get<std::uint32_t>();continue;}
                if(!v.is_boolean())return StateReply(id,"invalid_request");
                if(k=="detail")filter.detail=v.get<bool>();
                else if(k=="site_page")filter.site_page=v.get<bool>();
                else if(k=="include_queued")filter.include_queued=v.get<bool>();
                else if(k=="include_built")filter.include_built=v.get<bool>();
                else if(k=="buildable_only")filter.buildable_only=v.get<bool>();
                else return StateReply(id,"invalid_request");
            }
            if((filter.type==construction::BlockerAction?filter.zone.has_value():filter.deposit.has_value())||
               (filter.site_page&&(filter.zone||(!filter.type.empty()&&filter.type!="district"&&filter.type!="building")))||
               (filter.type=="replace_district"?(!filter.zone||p.contains("zone_id")):p.contains("district_id"))||
               (filter.type=="zone"?p.contains("zone_id"):p.contains("zone_slot_id"))||
               (filter.type=="district"&&filter.zone)||(construction::EditsBuilding(filter.type)?
               (!filter.building||!filter.zone):filter.building.has_value()))return StateReply(id,"invalid_request");
            const auto entry=construction::ResolvePlanet(image,*c,static_cast<std::uint32_t>(*planet));
            if(!entry.reason.empty()||!entry.target.colony||entry.target.country_id!=*c)return deny();
            if(!p.contains("buildable_only"))filter.buildable_only=filter.type!=construction::BlockerAction&&filter.key.empty()&&entry.target.queue!=0;
            if(!p.contains("include_queued"))filter.include_queued=true;
            if(!p.contains("detail"))filter.detail=!filter.key.empty();
            data=construction::Options(image,entry.target,from,size,filter);
            if(!data.is_object())return deny();
            data["quote_only"]=true;
            data["inspected_action"]=m56::session::readiness(frame,*c,"queue_construction",true);
        }else if(colonyRead){
            data=ReadColonyRoster(image,country,*c,p,from,size);
            if(!data.is_object()||!data.contains("planets"))return deny();
            if(method=="get_colonies"){data["colonies"]=std::move(data.at("planets"));data.erase("planets");}
        }else if(domainRead){
            const auto actor=*authorized;
            const auto& params=p;
            auto bindings=[&](){designs::BindVersions(scope.id,"p0-"+scope.id);};
            if(diplomacyRead){
                    auto result=diplomacy::Dispatch(image,engine::Pointer(image+sdk::glob::g_CurrentGameState),actor,method,p);
                    if(result.status!="ok")return StateReply(id,result.status);
                    data=std::move(result.data);
            }else if(ground){
                const bool menu=method=="get_army_recruit_options";
                const bool settings=method=="get_armies"&&m56::yes(params,"army_settings");
                const bool garrison=method=="get_armies"&&m56::yes(params,"garrison_actions");
                for (const auto& [k,v]:params.items()) {
                    if(garrison&&k=="garrison_actions")continue;
                    if(garrison&&k!="planet_id"&&k!="army_id")return StateReply(id,"invalid_request");
                    if (k=="offset" || k=="limit" || (k=="detail" && v.is_boolean())) continue;
                    if(settings&&k=="army_settings")continue;
                    if(settings&&k!="planet_id")return StateReply(id,"invalid_request");
                    if(method=="get_invasion_options"&&(k=="append_queue"||k=="replace_current")&&v.is_boolean())continue;
                    if(menu&&k=="residents_only"&&v.is_boolean())continue;
                if (menu && k=="army_type" && v.is_string() && !v.empty() &&
                        v.get_ref<const std::string&>().size()<=4096 && v.get_ref<const std::string&>().find('\0')==std::string::npos) continue;
                    if ((k=="planet_id" || (menu && k=="species_id") || (!menu && k=="fleet_id") ||
                        (method=="get_armies" && k=="army_id")) && Unsigned(params,k.c_str(),0xfffffffeU)) continue;
                    return StateReply(id,"invalid_request");
                }
                if (((menu||settings||garrison) && !params.contains("planet_id")) || limit.value_or(8)>32) return StateReply(id,"invalid_request");
                data=settings?army_settings::Page(image,actor,params.at("planet_id").get<std::uint32_t>(),
                    true):
                    garrison?embark::garrison::Options(image,actor,params.at("planet_id").get<std::uint32_t>(),
                        static_cast<std::uint32_t>(Unsigned(params,"army_id",0xfffffffeU).value_or(engine::InvalidId)),
                         true,true):
                    menu?recruit::MultiplayerOptions(image,actor,p):method=="get_armies"?armies::List(image,actor,p):invasion::Options(image,actor,p);
                if(menu)DescribeRecruitment(data,m56::p0::inspectBusiness(image,scope.id,actor,"recruit_army"));
                if((settings||garrison)&&data.is_object()){
                    const auto key=settings?"settings":"options";
                    if(data.contains(key)&&data.at(key).is_array())for(auto& row:data.at(key)){
                        const auto action=row.value("action","");
                        const bool enabled=settings?m56::p0::hasDomainAction(image,scope.id,actor,action):
                            m56::p0::hasGarrisonActions(image,scope.id,actor,action);
                        row["submission_supported"]=enabled;
                        if(!enabled||!m56::yes(row,"native_valid"))row.erase("arguments");
                    }
                }
            }else if(method=="get_military_action"){
                const auto fleet=Unsigned(params,"fleet_id",0xfffffffeU);
                if (!fleet || !params.contains("action") || !params.at("action").is_string()) return StateReply(id,"invalid_request");
                const auto action=params.at("action").get<std::string>();
                if(action=="upgrade"&&!params.contains("construction_queue_id")){
                    data=military::UpgradeSites(image,actor,params);
                    if(!data.is_object())return StateReply(id,"invalid_request");
                }else if(fleet_group::Handles(action)){
                    data=fleet_group::Dispatch(image,actor,params,false,[&]{
                        return m56::session::current()==frame&&m56::pairedRead(image,scope.id,frame.epoch,frame.local,frame.members)==authorized&&
                            authority::Actor(image,actor,country)&&fleet_native::FrameReady(image);
                    });
                }else if (action=="direct_attack"||action=="follow_fleet") {
                    auto target=Unsigned(params,"target_fleet_id",0xfffffffeU);
                    const auto queue=fleet_attack::Selection(params);
                    if (!target || !queue || params.size()!=3+params.contains("append_queue")+params.contains("replace_current") ||
                        *target==*fleet) return StateReply(id,"invalid_request");
                    const auto f=static_cast<std::uint32_t>(*fleet),enemy=static_cast<std::uint32_t>(*target);
                    data=fleet_attack::Dispatch(image,actor,f,enemy,false,[&]{
                        return m56::session::current()==frame&&m56::pairedRead(image,scope.id,frame.epoch,frame.local,frame.members)==authorized&&
                            authority::Actor(image,actor,country)&&fleet_native::FrameReady(image);
                    },nullptr,*queue,action=="direct_attack");
            }else{
                const auto merge=action=="merge"?fleet_merge::Parse(params):std::nullopt;
                const auto edit=design_template::ParseEdit(params);
                const char* key=action=="split_ship"?"ship_id":design_template::Action(action)?"design_id":action=="upgrade"?"construction_queue_id":
                                action=="set_home_base"?"starbase_id":action=="stance"?"stance":nullptr;
                auto arg=key?Unsigned(params,key,action=="stance"?2:0xfffffffeU):std::optional<std::uint64_t>{};
                if (!edit||(design_template::Action(action)?!arg:action=="merge"?(!merge||params.size()!=3+params.contains("cancel_orders")):
                    ((key && !arg) || params.size()!=(key?3u:2u)+(action=="upgrade"?params.contains("append_queue")+params.contains("replace_current"):0u) ||
                    (!key && action!="split_template" && action!="reinforce" && action!="retreat" && action!="repair" && action!="return_to_base")))) return StateReply(id,"invalid_request");
                const auto f=static_cast<std::uint32_t>(*fleet);
                const auto a=static_cast<std::uint32_t>(arg.value_or(UINT32_MAX));
                const auto state=engine::Pointer(image+sdk::glob::g_CurrentGameState);
                const bool ok=fleet_native::Available() && military::Available(image,action);
                Json diagnostic=Json::object();
                const auto legal=ok ? (merge?military::LegalMerge(image,state,actor,*merge,&diagnostic):
                    military::Legal(image,state,actor,f,action,a,&diagnostic,*edit)) : std::optional<bool>{};
                Json receipt{{"action",action},{"fleet_id",f},{"engine_supported",ok},{"task_locked",nullptr},
                    {"native_valid",legal?Json(*legal):Json(nullptr)},{"currently_available",legal.value_or(false)},{"availability_state",legal?(*legal?"available":"unavailable"):"unknown"},
                    {"execution_track","main_thread"},{"mp_supported",false}};
                receipt.update(diagnostic);
                if(merge)receipt["arguments"]=merge->payload();
                if(action=="upgrade"&&legal==true)force_orders::PreviewUpgrades(image,actor,f,receipt);
                if(!ok)receipt["reason"]="military_profile_unavailable";
                if(action=="repair" || action=="return_to_base")
                    receipt["native_order"]=action=="repair"?"repair_fleet_order":"return_fleet_order";
                data=std::move(receipt);
                }
            }else if(method=="get_special_expansion_options"){
                if(params.contains("megastructure_id"))data=special_native::upgrade::Page(image,actor,params,
                    m56::p0::hasSpecialUpgrade(image,scope.id,actor),
                    m56::p0::hasSpecialUpgrade(image,scope.id,actor,"dismantle"),
                    m56::p0::hasSpecialUpgrade(image,scope.id,actor,"abort_dismantle"));
                else {
                    // Orbital holders use the outpost command and the paired
                    // station observer. No megastructure capability is needed.
                    if (!params.contains("station_type")&&!Actions()[6]) return StateReply(id,"unavailable_action",{{"reason","special_profile_unavailable"}});
                    data=special_native::Discover(image,actor,params);
                }
                if(data.is_null())return StateReply(id,"invalid_request");
            }else if(method=="get_military_ship_build_options"&&params.value("starbase_management",false)){
                data=starbase::Options(image,actor,params);
                m56::effects::yardQueueChecks(image,actor,false,data);
                if(!data.is_object())return StateReply(id,"invalid_request");
            }else if(method=="get_military_ship_build_options"){
                const auto yard=Unsigned(params,"starbase_id",0xfffffffeU), design=Unsigned(params,"design_id",0xfffffffeU), location=Unsigned(params,"system_id",0xfffffffeU);
                if ((params.contains("ship_role")&&(!params.at("ship_role").is_string()||params.at("ship_role")==""||
                    !colonizer_build::StandardHull(colonizer_build::OrdinaryClass(params.at("ship_role").get_ref<const std::string&>()))))||
                    limit.value_or(8)>32 || params.size()!=params.contains("offset")+params.contains("limit")+yard.has_value()+design.has_value()+location.has_value()+params.contains("ship_role"))
                    return StateReply(id,"invalid_request");
                if (!colonizer_build::MilitaryAvailable(image)) return StateReply(id,"unavailable_action");
                bindings();
                data=colonizer_build::MilitaryOptions(image,actor,from,static_cast<std::uint32_t>(limit.value_or(8)),
                    static_cast<std::uint32_t>(yard.value_or(UINT32_MAX)),static_cast<std::uint32_t>(design.value_or(UINT32_MAX)),params.value("ship_role",""),static_cast<std::uint32_t>(location.value_or(UINT32_MAX)));
                if (!data.is_object()) return StateReply(id,"unavailable_action");
            }else if(method=="validate_ship_design"){
                bindings();data=design_draft::ValidatePaired(image,*c,p);
            }else if(method=="get_ship_designs"||method=="get_ship_design_options"){
                if(size>32)return StateReply(id,"invalid_request");
                if(method=="get_ship_designs") {
                    if(!ValidDesignRead(params))return StateReply(id,"invalid_request");
                    bindings();
                    data=designs::List(image,actor,params);
                    design_pair::append(image,actor,params,data);
                    if(const auto design=Unsigned(params,"design_id",0xfffffffeu);design&&!params.contains("layout_view"))
                        design_remove::Describe(image,actor,static_cast<std::uint32_t>(*design),data,
                            m56::p0::hasDomainAction(image,scope.id,actor,"delete_ship_design"));
                } else { bindings(); data=design_catalog::Options(image,actor,params); }
            }else if(method=="get_colonization_options"||method=="get_colony_ship_build_options"){
                const auto n=static_cast<std::uint32_t>(limit.value_or(8));
                const auto paging=params.contains("limit")+params.contains("offset");
                const auto planet=Unsigned(params,"planet_id",0xfffffffeu), yard=Unsigned(params,"starbase_id",0xfffffffeu),
                    design=Unsigned(params,"design_id",0xfffffffeu), species=Unsigned(params,"species_id",0xfffffffeu), location=Unsigned(params,"system_id",0xfffffffeu);
                const bool candidates=method=="get_colonization_options";
                if (n>32 || params.size()!=paging+(candidates?planet.has_value():yard.has_value()+design.has_value()+species.has_value()+location.has_value()))
                    return StateReply(id,"invalid_request");
                if (!colonization::Available(image)) return StateReply(id,"unavailable_action",{{"reason","colonization_profile_unavailable"}});
                const auto list=colonization::ListSpecies(image,actor);
                if (!candidates) {
                    if (!list) return StateReply(id,"unavailable_action",{{"reason","species_list_unavailable"}});
                    bindings();
                    data=colonizer_build::Options(image,actor,*list,from,n,static_cast<std::uint32_t>(yard.value_or(UINT32_MAX)),
                        static_cast<std::uint32_t>(design.value_or(UINT32_MAX)),static_cast<std::uint32_t>(species.value_or(UINT32_MAX)),static_cast<std::uint32_t>(location.value_or(UINT32_MAX)));
                } else {
                    data=space::QueryColonizationOptions(image,actor,from,n,static_cast<std::uint32_t>(planet.value_or(UINT32_MAX)));
                    if (!data.is_object()) return StateReply(id,"unavailable_action",{{"reason","colonization_readback_unavailable"}});
                }
            }else return deny();
        }else if(method=="get_star_systems"&&MapRead(p)){
            data=QueryMap(image,*c,p,true,Actions()[3]?&outpost::Describe:nullptr,
                m56::p0::hasExploration(image,scope.id,*c,"order_survey","collect_data"));
            if(const auto system=Unsigned(p,"system_id",0xfffffffeu);system&&data.value("status","")=="ok")
                system_restriction::Describe(image,*c,static_cast<std::uint32_t>(*system),data,
                    m56::p0::hasDomainAction(image,scope.id,*c,system_restriction::Action));
        }else if(method=="get_star_systems"){
            for(const auto& [k,v]:p.items())
                if(k!="limit"&&k!="offset"&&!((k=="detail"||k=="only_unsurveyed")&&v.is_boolean())&&
                   !(k=="max_distance_from_capital"&&Unsigned(p,k.c_str(),0xffffffu))&&
                   !((k=="system_id"||k=="constructor_fleet_id"||k=="science_fleet_id")&&Unsigned(p,k.c_str(),0xfffffffeu)))return StateReply(id,"invalid_request");
            const auto hops=Unsigned(p,"max_distance_from_capital",0xffffffu);
            const auto exact=Unsigned(p,"system_id",0xfffffffeu);
            const auto detail=p.value("detail",false);
            data=space::QuerySystems(image,*c,p.value("only_unsurveyed",false),hops?std::optional(static_cast<std::uint32_t>(*hops)):std::nullopt,from,size,Actions()[3]?&outpost::Describe:nullptr,
                static_cast<std::uint32_t>(Unsigned(p,"constructor_fleet_id",0xfffffffeu).value_or(engine::InvalidId)),
                static_cast<std::uint32_t>(exact.value_or(engine::InvalidId)),detail,
                false);
            if(exact)system_restriction::Describe(image,*c,static_cast<std::uint32_t>(*exact),data,
                m56::p0::hasDomainAction(image,scope.id,*c,system_restriction::Action));
            if(detail&&data.is_object()&&data.contains("systems")&&data.at("systems").is_array()){
                Json choices=Json::array();
                for(auto key:{"orbit_planet","use_bypass","explore_bypass"})
                    if(m56::p0::hasExploration(image,scope.id,*c,"order_fleet_move",key))choices.push_back(key);
                for(auto& row:data.at("systems")){
                    row["navigation_submission_supported"]=!choices.empty();
                    row["navigation_actions"]=choices;
                }
            }
            if(const auto science=Unsigned(p,"science_fleet_id",0xfffffffeu);science&&data.is_object()){
                fleet_native::SurveyChecks(image,*c,static_cast<std::uint32_t>(*science),data,exact.has_value()&&detail,true);
                if(detail){
                    const auto support=m56::p0::inspectBusiness(image,scope.id,*c,"order_survey");
                    data["research_anomaly_targets"]=support.value("research_anomaly_targets",Json::object());
                    m56::effects::anomalyChecks(image,*c,static_cast<std::uint32_t>(*science),data,true);
                }
            }
        }
        else if(attentionRead){
            Json args=p;
            args.erase("attention");
            data=notifications::Read(image,*c,true,args);
        }else if(method=="get_status")data=ReadPlayerOverview(image,country,*c,outlinerRead);
        else if(method=="get_wars"){
            const auto war=Unsigned(p,"war_id",0xfffffffeu);
            if(p.size()!=(war.has_value()?1u:0u))return StateReply(id,"invalid_request");
            data=wars::Read(image,country,*c,static_cast<std::uint32_t>(war.value_or(engine::InvalidId)));
        }
        else if(method=="get_fleets"&&p.contains("ship_ids")){
            if(!fleet_composition::LocationFields(p))return StateReply(id,"invalid_request");
            data=fleet_composition::Locations(image,*c,p.at("ship_ids"),from,size);
        }
        else if(method=="get_fleets"&&p.contains("role")&&p.at("role")=="templates"){
            if(!fleet_templates::ValidRead(p))return StateReply(id,"invalid_request");
            data=fleet_templates::Page(image,*c,p,from,size);
        }
        else if(method=="get_fleets"&&p.contains("retrofit_options")){
            if(!template_retrofit::ValidRead(p))return StateReply(id,"invalid_request");
            data=template_retrofit::Options(image,*c,p);
            m56::p0::DescribeMenu(image,scope.id,*c,method,p,data);
        }
        else if(method=="get_fleets"){
            if(!space::CompositionFields(p))return StateReply(id,"invalid_request");
            for(const auto& [k,v]:p.items())
                if(k!="offset"&&k!="limit"&&k!="composition"&&k!="ship_roster"&&k!="queued_items"&&!(k=="detail"&&v.is_boolean())&&
                   !(k=="role"&&v.is_string())&&!(k=="megastructure_offset"&&Unsigned(p,k.c_str(),0x100000u))&&
                   !(k=="fleet_id"&&Unsigned(p,"fleet_id",0xfffffffeu)))return StateReply(id,"invalid_request");
            const auto only=static_cast<std::uint32_t>(Unsigned(p,"fleet_id",0xfffffffeu).value_or(engine::InvalidId));
            const auto role=p.value("role","");
            if((role.empty()&&p.contains("role"))||role.size()>4096||role.find('\0')!=role.npos)return StateReply(id,"invalid_request");
            data=space::QueryFleets(image,*c,role,from,size,only,p.value("detail",only!=engine::InvalidId),
                p.value("composition",false),p.value("ship_roster",false),p.value("queued_items",false));
            if(p.value("queued_items",false))m56::effects::yardQueueChecks(image,*c,true,data);
            if(data.is_object()&&(p.value("queued_items",false)||p.value("detail",only!=engine::InvalidId)))
                m56::p0::DescribeMenu(image,scope.id,*c,method,p,data);
            if(auto mega=Unsigned(p,"megastructure_offset",0x100000u);mega&&data.is_object())
                data["owned_megastructures"]=space::OwnedMegastructures(image,*c,static_cast<std::uint32_t>(*mega),(std::min)(size,24u));
        }
        else if(dipDetails)data=diplomatic_details::Read(image,country,*c,p);
        else if(spyRead)data=SpyRead(image,country,*c,p);
        else if(method=="get_diplomacy"&&p.value("resolutions",false))data=m56::effects::resolutionPage(image,*c,p);
        else if(method=="get_diplomacy"&&p.value("first_contacts",false))data=first_contact::Page(image,country,*c,from,size,
            static_cast<std::uint32_t>(Unsigned(p,"first_contact_id",0xfffffffeu).value_or(engine::InvalidId)));
        else if(method=="get_government"&&p.contains("archive"))data=field_orders::Archive(image,*c,from,size,p.at("archive")=="vivarium");
        else if(method=="get_government"&&p.contains("civic_targets"))data=civic::Details(image,*c);
        else if(method=="get_government"&&p.contains("civics")&&p.at("civics")==true){
            data=QueryGovernment(image,country,*c,method,from,size,p);
            if(data.is_object()&&data.contains("check_scope"))
                data["submission_supported"]=m56::p0::hasDomainAction(image,scope.id,*c,"reform_government_civics");
        }
        else if(method=="get_government"&&p.contains("discoveries"))
            data=discoveries::Page(image,*c,p,from,size,true);
        else if(method=="get_government"&&p.contains("empire_choices"))
            data=empire_choices::Page(image,*c,p,from,size,true);
        else if(method=="get_government"&&p.value("relics",false))data=relics::Read(image,*c,p,from,size,false,
            m56::p0::hasDomainAction(image,scope.id,*c,"activate_relic"));
        else if(method=="get_government"&&p.value("edicts",false))data=m56::effects::edictPage(image,*c,p);
        else if(method=="get_government"&&p.value("agendas",false))data=council_agenda::Page(image,*c,p,from,size,
            m56::p0::hasDomainAction(image,scope.id,*c,"set_council_agenda"));
        else if(speciesBrowser)data=QuerySpeciesBrowser(image,country,*c,p,from,size,
            m56::p0::hasDomainAction(image,scope.id,*c,"set_default_species"),
            m56::p0::hasDomainAction(image,scope.id,*c,"begin_uplifting"));
        else if(modificationRead){
            data=QuerySpeciesModification(image,country,*c,p,from,size);
            if(data.is_object())DescribeTemplateActions(data,p,[&](std::string_view action){
                return m56::p0::hasDomainAction(image,scope.id,*c,action);
            });
        }
        else if(rightsRead)data=m56::effects::rightsPage(image,*c,p);
        else if(manageColony&&terraforming::IsQuery(p))data=terraforming::Read(image,*c,p,from,size,
            m56::p0::hasDomainAction(image,scope.id,*c,"start_terraforming"),
            m56::p0::hasDomainAction(image,scope.id,*c,"cancel_terraforming"));
        else if(manageColony)data=m56::effects::colonyPage(image,*c,p);
        else if(researchLedger)data=ResearchLedger(image,country,*c,p,from,size);
        else if(budgetRead)data=m56::effects::budgetPage(image,*c,p);
        else if(marketRead){
            auto query=p;query.erase("market");
            data=m56::effects::marketPage(image,*c,query);
        }
        else if(method=="get_economy"||method=="get_species"||method=="get_research"){
            data=QueryEconomyResearch(image,country,*c,method,from,size);
            if(method=="get_research"){
                const auto access=m56::p0::inspectBusiness(image,scope.id,*c,"set_research");
                DescribeResearchCancellation(data,access,true,access.contains("both_observers_ready")&&
                    access.at("both_observers_ready")==true&&players.ResearchCancellationAvailable());
            }
        }
        else if(method=="get_government"||method=="get_traditions"||method=="get_leaders"||method=="get_diplomacy")
            data=QueryGovernment(image,country,*c,method,from,size,p);
        else if(method=="get_situations"&&p.contains("situation_id")){
            if(from)return StateReply(id,"invalid_request");
            data=situation_log::Exact(image,*c,p.at("situation_id").get<std::uint32_t>());
        }
        else if(method=="get_situations"&&p.value("event_chains",false))
            data=event_chains::Page(image,*c,p,from,size,true);
        else if(method=="get_situations"&&(p.value("archaeological_sites",false)||p.value("astral_rifts",false))){
            data=archaeology::Page(image,*c,p,from,size,false,m56::p0::hasExploration(image,scope.id,*c,"order_survey","excavate_site"),
                m56::p0::hasSiteChoices(image,scope.id,*c,p.value("astral_rifts",false)));
            operations.linkSiteChoices(data,"p0-"+scope.id,0,true);
        }else if(method=="get_situations")
            data=QueryWorld(image,country,*c,method,from,size,p.value("projects",false),
                static_cast<std::uint32_t>(Unsigned(p,"project_id",0xfffffffeu).value_or(engine::InvalidId)),
                p.value("check_choices",false),true,m56::p0::hasDomainAction(image,scope.id,*c,"start_special_project"),
                m56::p0::hasExploration(image,scope.id,*c,"order_survey","collect_data"));
        else if(chartRead)data=QueryChart(image,*c,p);
        else if(sectorRead)data=ReadSectors(image,country,*c,p,from,size);
        else if(method=="get_events")
            data=QueryWorld(image,country,*c,method,from,size,false,engine::InvalidId,false,true,
                m56::p0::hasDomainAction(image,scope.id,*c,"start_special_project"),
                m56::p0::hasExploration(image,scope.id,*c,"order_survey","collect_data"));
        else if(method=="get_galaxy"||method=="get_expansion")
            data=QueryWorld(image,country,*c,method,from,size);
        else return deny();
        if(!data.is_object()||m56::session::resolve(image,frame,scope.id)!=c||m56::session::current()!=frame||
            !authority::Actor(image,*c,country)||players.SampledLifecycle()!=players.Lifecycle())return deny();
        if(method=="get_situations"||method=="get_events")operations.linkProjects(data,"p0-"+scope.id,0,true);
        if(domainRead||dipDetails||spyRead||resolutionRead||(manageColony&&!terraforming::IsQuery(p))||
           (method=="get_situations"&&p.contains("event_chains"))||
           (method=="get_government"&&(p.contains("discoveries")||p.contains("empire_choices")))||
           (method=="get_economy"&&m56::yes(p,"market")))
            m56::p0::DescribeMenu(image,scope.id,*c,method,p,data);
        if(!dipDetails&&!spyRead&&!p.contains("archive")&&!p.contains("civic_targets")&&!p.contains("event_chains")&&!p.contains("discoveries")&&!p.contains("empire_choices")&&!p.value("edicts",false)&&!p.value("relics",false)&&!p.value("archaeological_sites",false)&&!p.value("astral_rifts",false)&&
           !(method=="get_leaders"&&p.contains("leader_id")))
            DescribePairedChoices(image,country,*c,method,from,size,data,p);
        if(method=="get_diplomacy"&&p.value("first_contacts",false))
            data["first_contact_submission_supported"]=m56::p0::hasDomainAction(image,scope.id,*c,"assign_first_contact");
        if(!p.contains("event_chains")&&!p.contains("discoveries")&&!p.contains("empire_choices")&&p.value("check_choices",false)&&
           (method=="get_situations"||method=="get_government"||method=="get_leaders"||
            (method=="get_diplomacy"&&p.value("first_contacts",false))))
            m56::effects::civicChoices(image,*c,method,data,true);
        if(method=="get_leaders")m56::p0::DescribeMenu(image,scope.id,*c,method,p,data);
        if(method=="get_diplomacy"&&!dipDetails&&!spyRead&&!p.value("resolutions",false)&&!p.value("first_contacts",false))data["agenda"]=m56::effects::agenda(image,*c);
        data["qualification"]=m56::session::readiness(frame,*c,method,true);
        data.update({{"is_multiplayer",true},{"mp_supported",false},{"experiment","paired_read"},
            {"writes_allowed",false},{"control_supported",false},{"world_verified",false}});
        const auto outcome=(attentionRead||chartRead||(method=="get_star_systems"&&MapRead(p)))?data.value("status","unavailable_action"):
            method=="get_military_action"&&p.value("action","")=="upgrade"&&!p.contains("construction_queue_id")?
            data.value("status","ok"):std::string("ok");
        auto r=StateReply(id,outcome,std::move(data));r["player_id"]=request.at("player_id");r["country_id"]=*c;
        // The resolver above rechecked the frame and the scoped actor after
        // the query. This is a local readback only, never a write or game ACK.
        if(method=="get_status"&&!attentionRead)m56::trace("paired_probe",{{"method","get_status"},{"country_id",*c},
            {"status","ok"},{"readback_confirmed",true}});
        return r;
    }

    void ObserveHostAdvance(bool interrupt) {
        if(!hostAdvance.armed)return;
        auto it=hostOperations.find(hostAdvance.operation);
        if(it==hostOperations.end()){hostAdvance.End();return;}
        const auto& current=players.CurrentSession();
        const bool same=current&&!current->multiplayer&&current->id==it->second.second.value("submitted_scope","")&&
            current->generation==hostAdvance.generation&&players.SampledLifecycle()==players.Lifecycle()&&
            !m56::session::current().identified();
        if(!same){
            it->second.second.update({{"status","outcome_unknown"},{"clock_run_active",false},
                {"stopped_because","left_game"},{"completion_confirmed",false},{"is_paused",nullptr}});
            hostAdvance.End();return;
        }
        hostAdvance.Sample(image,current->generation,event_watch.WaitingForChoice(),interrupt,it->second.second);
    }

    static std::uintptr_t OpeningPlayer(std::uintptr_t imageBase) noexcept {
#if defined(M56_SESSION_FIXTURE) && !defined(M56_PRODUCTION)
        return 0;
#else
        // The same local-player getter as PlayerManager::LocalObservedCountryId.
        __try { return reinterpret_cast<std::uintptr_t(*)()>(imageBase+sdk::fn::GetPlayerCountry)(); }
        __except(EXCEPTION_EXECUTE_HANDLER){return 0;}
#endif
    }
    std::optional<host_session::PausedOpening::Frame> PausedOpeningFrame(const Json& state) {
        // Called only after the local in-game, readable clock/UI, lifecycle
        // and date checks below. A generated directory alone is not proof.
        if(!m56::yes(state,"is_paused")||state.value("pause_reason","")!="manual_or_native"||
           state.at("clock_locked")!=false||state.at("paused_by_popup")!=false||
           state.at("start_screen_shown")!=false||state.at("host_window_count")!=0||
           !state.at("host_window_kind").is_null()||state.value("save_campaign_source","")!="native_generated_directory"||
           state.value("save_campaign","").empty())return {};
        host_session::PausedOpening::Frame f;
        f.scope=state.at("host_scope").get<std::string>();
        f.campaign=state.at("save_campaign").get<std::string>();
        f.date=state.at("game_date").get<std::string>();
        f.lifecycle=players.SampledLifecycle();
        f.state=engine::Pointer(image+sdk::glob::g_CurrentGameState);
        f.idler=engine::Pointer(image+sdk::glob::g_CurrentInGameIdler);
        if(!f.state||!f.idler||f.lifecycle!=players.Lifecycle()||!fleet_native::FrameReady(image))return {};
        f.actor=OpeningPlayer(image);
        std::uint32_t humans{};
        if(!f.actor||!engine::Read(f.actor+sdk::rt::CCountry_id,f.country)||f.country==engine::InvalidId||
           players.ResolveCountry(f.country)!=f.actor||!engine::Read(f.actor+0x361C,humans)||humans!=1||
           !engine::Read(f.actor+sdk::ent::CCountry::capital,f.capital)||f.capital==engine::InvalidId)return {};
        const auto owned=construction::ResolveColony(image,f.country,f.capital);
        if(!owned.reason.empty()||owned.target.country!=f.actor||!owned.target.colony||!owned.target.carrier||
           players.Lifecycle()!=f.lifecycle||f.state!=engine::Pointer(image+sdk::glob::g_CurrentGameState)||
           f.idler!=engine::Pointer(image+sdk::glob::g_CurrentInGameIdler))return {};
        f.colony=owned.target.colony;
        f.carrier=owned.target.carrier;
        return f;
    }

    Json HostRequest(const Json& request,const authority::Connection& writer) {
        const auto& id=request.at("request_id");
        const auto& params=request.at("parameters");
        const auto& session=players.CurrentSession();
        if(!request.at("player_id").is_null()||settings.mode==Mode::peer||
           (session&&session->multiplayer)||m56::session::current().identified())
            return Reply(id,"invalid_request",{{"reason","local_host_scope_required"}});
        auto state=host_session::State(image);
        const auto screen=state.value("screen","");
        std::string scope;
        if(session){
            scope=session->id;
            state["local_session_id"]=scope;
            if(m56::yes(state,"local_session_controls")){
                state.update(host_session::ClockState(image));
                if(event_watch.WaitingForChoice())state["empire_decision_pending"]=true;
                if(hostAdvance.armed&&hostAdvance.generation==session->generation)
                    state["active_run_operation_id"]=hostAdvance.operation;
            }
            hostMenuAddress=0;
        }else if(screen=="main_menu"){
            const auto front=engine::Pointer(image+sdk::glob::g_CurrentFrontEndIdler);
            const auto lifecycle=players.Lifecycle();
            if(front!=hostMenuAddress||lifecycle!=hostMenuLifecycle){
                hostMenuAddress=front;hostMenuLifecycle=lifecycle;
                hostMenuScope="host-menu-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(++hostMenuSequence);
            }
            scope=hostMenuScope;
        }
        if(!scope.empty())state["host_scope"]=scope;
        // A temporary in-game idler can already expose a date and session while
        // the galaxy is being built. A missing view is not a dismissed intro.
        const bool worldReady=session&&screen=="in_game"&&players.SampledLifecycle()==players.Lifecycle()&&
            m56::yes(state,"local_session_controls")&&m56::yes(state,"clock_readable")&&
            m56::yes(state,"host_windows_readable")&&state.contains("start_screen_shown")&&
            state.at("game_date")==session->game_date&&
            m56::yes(state,"start_screen_shown")==(state.at("host_window_kind")=="start_screen");
        if(!hostTransition.empty()){
            auto& [intent,receipt]=hostOperations.at(hostTransition);
            const auto expected=receipt.value("expected_screen","");
            const bool ready=screen=="main_menu"?m56::yes(state,"local_menu_controls"):m56::yes(state,"local_session_controls");
            const auto action=intent.value("action","");
            const bool preset=action=="start_preset",launch=preset||action=="start_random";
            const bool intro=m56::yes(state,"start_screen_shown");
            // Some starts omit the introduction and remain manually paused.
            // A visible intro always takes priority over either fallback.
            const auto paused=launch&&worldReady&&!intro?PausedOpeningFrame(state):std::nullopt;
            const bool initialized=hostOpening.Observe(paused,GetTickCount64());
            bool advanced=false;
            if(launch&&worldReady&&!intro&&state.contains("save_campaign")&&
               !m56::yes(state,"is_paused")&&!m56::yes(state,"clock_locked")){
                if(receipt.value("candidate_scope","")!=scope)
                    receipt.update({{"candidate_scope",scope},{"candidate_day",players.GameDay()}});
                else advanced=players.GameDay()>receipt.at("candidate_day").get<std::uint32_t>();
            }else{
                receipt.erase("candidate_scope");
                receipt.erase("candidate_day");
            }
            const bool arrived=expected=="main_menu"||(worldReady&&
                (launch?(intro||advanced||initialized):action=="load"&&m56::yes(state,"isolated_save_destination")));
            if(ready&&arrived&&!scope.empty()&&scope!=receipt.value("submitted_scope","")&&expected==screen){
                receipt.erase("candidate_scope");
                receipt.erase("candidate_day");
                const bool handed=!preset||host_session::FinishPresetHandoff(intent.value("key",""),receipt.value("source",""));
                const bool confirmed=m56::yes(receipt,"submitted")&&handed;
                const bool closePending=confirmed&&(launch||(action=="load"&&intro));
                receipt.update({{"status",!confirmed?"outcome_unknown":closePending?"pending":"ok"},
                                {"completion_confirmed",confirmed&&!closePending},{"screen",screen},{"resulting_scope",scope}});
                if(action=="load")receipt["isolated_save_destination"]=true;
                if(confirmed&&expected=="in_game"){
                    receipt["start_screen"]=intro?"shown":"not_shown";
                    receipt["completion_basis"]=intro?"start_screen_observed":advanced?"simulation_advanced":
                        initialized?"paused_world_initialized":"isolated_save_loaded";
                    if(initialized)receipt.update({{"opening_date",paused->date},{"local_capital_verified",true},
                        {"stable_samples",hostOpening.samples},{"stable_ms",hostOpening.last-hostOpening.first}});
                    if(closePending)receipt["awaiting_start_screen_close"]=true;
                }
                if(preset)receipt["preset_handoff_confirmed"]=handed;
                if(!confirmed)receipt["reason"]=!handed?"native_preset_handoff_unconfirmed":"host_transition_submission_unconfirmed";
                if(session)receipt["local_session_id"]=session->id;
                hostTransition.clear();
            }else if(GetTickCount64()-receipt.value("submitted_ms",std::uint64_t{})>120000&&ready){
                receipt.erase("candidate_scope");
                receipt.erase("candidate_day");
                hostOpening={};
                if(preset)host_session::CancelPresetHandoff();
                receipt.update({{"status","outcome_unknown"},{"reason","host_transition_not_observed"},{"do_not_retry",true}});
                hostTransition.clear();
            }
        }
        if(request.at("method")=="get_host_state"){
            if(params.size()==1&&params.contains("section")&&params.at("section")=="galaxy"){
                auto galaxy=host_session::GalaxyState(image);
                const auto status=galaxy.value("status","outcome_unknown");
                return Reply(id,status,std::move(galaxy));
            }
            if(params.contains("section")&&params.at("section")=="presets"){
                if((params.contains("isolated_file")||params.contains("text"))&&(scope.empty()||request.at("session_id")!=scope||!authority::Live(writer)))
                    return Reply(id,"not_bound",{{"reason","current_local_host_scope_required"},{"submitted",false}});
                auto preset=host_session::PresetState(image,params);
                const auto status=preset.value("status","outcome_unknown");
                return Reply(id,status,std::move(preset));
            }
            if(!params.empty()){
                const bool compare=params.contains("expected_parameters");
                if(params.size()!=(compare?2u:1u)||!params.contains("operation_id")||!m56::token(params.at("operation_id"))||
                   (compare&&!params.at("expected_parameters").is_object()))
                    return Reply(id,"invalid_request");
                const auto prior=hostOperations.find(params.at("operation_id").get_ref<const std::string&>());
                state["operation"]=prior==hostOperations.end()?Json(nullptr):prior->second.second;
                if(compare)state["operation_matches"]=prior==hostOperations.end()?Json(nullptr):
                    Json(prior->second.first==params.at("expected_parameters"));
            }
            return Reply(id,"ok",std::move(state));
        }
        if(scope.empty()||request.at("session_id")!=scope||!authority::Live(writer)||
            (session&&players.SampledLifecycle()!=players.Lifecycle()))
            return Reply(id,"not_bound",{{"reason","current_local_host_scope_required"},{"submitted",false}});
        if(!params.contains("action")||!params.at("action").is_string())return Reply(id,"invalid_request");
        const auto op=request.at("operation_id").get<std::string>();
        if(auto prior=hostOperations.find(op);prior!=hostOperations.end()){
            if(prior->second.first!=params)return Reply(id,"invalid_request",{{"reason","operation_id_conflict"},{"submitted",false}});
            auto retained=prior->second.second;
            retained["deduplicated"]=true;
            return Reply(id,retained.value("status","outcome_unknown"),retained);
        }
        if(!hostTransition.empty())return Reply(id,"operation_pending",{{"original_operation_id",hostTransition},{"submitted",false}});
        if(params.value("action","")=="return_to_menu"&&m56::solo::active())
            return Reply(id,"unavailable_action",{{"reason","release_full_strategy_before_leaving"},{"submitted",false}});
        if(params.at("action")=="run_until"&&(!session||!m56::yes(state,"local_session_controls")||hostAdvance.armed))
            return Reply(id,hostAdvance.armed?"operation_pending":"unavailable_action",
                {{"reason",hostAdvance.armed?"clock_run_in_progress":"local_single_player_session_required"},
                 {"submitted",false},{"original_operation_id",hostAdvance.operation}});
        if(params.at("action")=="interrupt_run"){
            if(params.size()!=2||!params.contains("run_operation_id")||!hostAdvance.armed||
               params.at("run_operation_id")!=hostAdvance.operation||!session||session->generation!=hostAdvance.generation)
                return Reply(id,"invalid_target",{{"reason","original_clock_run_not_active"},{"submitted",false}});
            ObserveHostAdvance(true);
            return Reply(id,"ok",{{"original_operation_id",params.at("run_operation_id")},{"lookup","operation"}});
        }
        Json nativeArgs=params;
        bool ownsQuickStart=false;
        Json* awaitingIntro=nullptr;
        if(params.at("action")=="close_start_screen"&&params.contains("opening_operation_id")){
            if(params.size()!=2||!m56::token(params.at("opening_operation_id")))return Reply(id,"invalid_request");
            const auto opening=hostOperations.find(params.at("opening_operation_id").get_ref<const std::string&>());
            if(opening==hostOperations.end()||!worldReady||opening->second.second.value("local_session_id","")!=scope||
               (!m56::yes(opening->second.second,"completion_confirmed")&&!m56::yes(opening->second.second,"awaiting_start_screen_close")))
                return Reply(id,"invalid_request",{{"reason","host_opening_scope_changed"},{"submitted",false}});
            const auto start=opening->second.first.value("action","");
            ownsQuickStart=start=="start_random"||start=="start_preset";
            if(!ownsQuickStart&&start!="load")return Reply(id,"invalid_request");
            if(opening->second.second.value("completion_basis","")=="paused_world_initialized"&&
               (!hostOpening.candidate||PausedOpeningFrame(state)!=hostOpening.candidate))
                return Reply(id,"not_bound",{{"reason","paused_opening_changed"},{"submitted",false}});
            if(m56::yes(opening->second.second,"awaiting_start_screen_close"))awaitingIntro=&opening->second.second;
            nativeArgs.erase("opening_operation_id");
        }
        if(hostOperations.size()>=4096)return Reply(id,"server_busy",{{"reason","host_operation_capacity"},{"submitted",false}});
        auto [entry,_]=hostOperations.emplace(op,std::pair{params,Json{{"status","outcome_unknown"},{"submitted",nullptr}}});
        auto& receipt=entry->second.second;
        if(params.at("action")=="run_until"){
            receipt=hostAdvance.Begin(image,nativeArgs,session->generation,op,writer,event_watch.WaitingForChoice());
        }else{
            receipt=host_session::Execute(image,nativeArgs,writer.get());
            if(hostAdvance.armed&&params.at("action")=="pause"&&m56::yes(receipt,"is_paused"))
                ObserveHostAdvance(false);
        }
        if(ownsQuickStart&&m56::yes(receipt,"completion_confirmed")&&authority::Live(writer))
            receipt["quick_start_cleared"]=host_session::FinishRandomStart(image);
        if(awaitingIntro){
            auto& opening=*awaitingIntro;
            const bool closed=m56::yes(receipt,"completion_confirmed")&&(!ownsQuickStart||m56::yes(receipt,"quick_start_cleared"))&&
                players.SampledLifecycle()==players.Lifecycle();
            opening.erase("awaiting_start_screen_close");
            opening.update({{"status",closed?"ok":"outcome_unknown"},{"completion_confirmed",closed},{"intro_operation_id",op}});
            if(closed){
                if(m56::yes(receipt,"submitted"))opening["start_screen"]="closed";
                else if(opening.at("start_screen")=="shown")opening["start_screen"]="already_closed";
            }else opening.update({{"reason","host_intro_close_unconfirmed"},{"do_not_retry",true}});
        }
        receipt["operation_id"]=op;
        receipt["action"]=params.at("action");
        receipt["host_process"]=state.at("host_process");
        receipt["submitted_scope"]=scope;
        if(params.contains("isolated_file"))receipt["isolated_file"]=params.at("isolated_file");
        if(receipt.contains("expected_screen")){
            hostOpening={};
            receipt["submitted_ms"]=GetTickCount64();
            hostTransition=op;
        }
        return Reply(id,receipt.value("status","outcome_unknown"),receipt);
    }

    // The frame queues run outside simulation ticks. Observe the whole request,
    // including script predicates, vtable calls and host-side MP preparation.
    // Do not sample native synchronized Execute or normal SP writes here.
    struct RandomSample {
        std::uintptr_t state{};
        std::uint32_t hours{},step{},count{};
    };
    bool SampleRandom(RandomSample& s) const noexcept {
        // 4.6.2: RNG increments the global at 1C3E090. Save token 400F
        // reads the same counter at 2E48B6. Never write it back.
        static_assert(sdk::kExeTimestamp==0x6B12A621);
        if(engine::Pointer(image+0x1C3E090)!=0x4401728041058944ULL ||
           engine::Pointer(image+0x2E48B6)!=0x0FBA0308181C1D8BULL)return false;
        s.state=engine::Pointer(image+sdk::glob::g_CurrentGameState);
        return s.state && engine::Read(s.state+sdk::rt::CGameState_date_hours,s.hours) &&
            engine::Read(s.state+sdk::rt::CGameState_step_in_day,s.step) &&
            engine::Read(image+0x33660D8,s.count);
    }
    std::unordered_set<std::string> randomReported;
    std::uint64_t randomGeneration{};
    void ReportRandom(const Json& request,const RandomSample& before,bool mp) noexcept {
        try {
            RandomSample after;
            if(!SampleRandom(after)||after.state!=before.state||after.hours!=before.hours||
               after.step!=before.step||after.count==before.count)return;
            const auto& session=players.CurrentSession();
            if(!session||session->multiplayer!=mp)return;
            if(randomGeneration!=session->generation){
                randomGeneration=session->generation;
                randomReported.clear();
            }
            const auto& method=request.at("method").get_ref<const std::string&>();
            if(!randomReported.insert(method).second)return;
            const Json row={{"event","local_random_count_changed"},{"method",method},
                {"build_id",m56::Build},{"game_date",session->game_date},{"step",before.step},
                {"multiplayer",mp},{"request_id",request.at("request_id")},{"monotonic_ms",GetTickCount64()},
                {"before",before.count},{"after",after.count}};
            if(mp)m56::automatic::noteLocalRandomDelta(row);
            Log(settings,row.dump());
        } catch(...) {} // diagnostics must never alter a reply or retry an order
    }
    Json Dispatch(const Json& request,const authority::Connection& writer) {
        const auto& current=players.CurrentSession();
        const bool mp=current&&current->multiplayer;
        RandomSample before;
        const bool observe=current&&(mp||!Writes(request.at("method").get_ref<const std::string&>()))&&SampleRandom(before);
        auto reply=DispatchRequest(request,writer);
        if(observe)ReportRandom(request,before,mp);
        return reply;
    }
    const char* StrategyIssue(std::uint32_t country,m56::solo::Generation generation,const authority::Connection& writer,
                              std::shared_ptr<const m56::solo::Binding>* prepared) {
        if(!m56::strategy::available())return m56::strategy::reason();
        if(const auto why=m56::solo::bindingIssue(image,country,generation,prepared))return why;
        return !fleet_native::FrameReady(image)?"fleet_frame":!construction_hooks::Available()?"construction_hooks":
            !managed_events::Installed()?"event_hooks":!managed_events::Ready(image)?"event_frame":
            !players.Authorizes(writer)?"writer_binding":nullptr;
    }
    Json DispatchRequest(const Json& request,const authority::Connection& writer) {
        players.Refresh();
        const auto& query=request.at("method");
        RecordState(query=="get_control_state"||query=="get_ship_designs");
        const auto& id = request.at("request_id");
        const auto& method = request.at("method").get_ref<const std::string&>();
        const auto& params = request.at("parameters");
        const auto& session = players.CurrentSession();
        const auto& player = players.CurrentPlayer();
        if(method=="get_host_state"||method=="host_control")return HostRequest(request,writer);
        if (method == "get_connection") return StateReply(id, session ? "ok" : "game_not_loaded", {{"bridge_connected", true}});
        if (!session) {
            std::uintptr_t progress{};
            const bool loading = !engine::Read(image + sdk::glob::s_pLoadGameProgress, progress) || progress;
            const bool menu = !loading && !engine::Pointer(image + sdk::glob::g_CurrentInGameIdler);
            return StateReply(id, "game_not_loaded", {{"is_multiplayer",nullptr},{"writes_allowed",false},{"mp_supported",false},{"loading",loading},{"main_menu",menu},
                {"lifecycle_state",menu ? "returned_to_main_menu" : "loading"},{"event_cursor",updates.Cursor()}});
        }
        if(!session->multiplayer && player && players.Authorizes(writer) && m56::solo::active())
            m56::automatic::soloActivity(request);
        if (method == "get_session") {
            bool resumed=false;
            if(!session->multiplayer && player && !consumer.empty() && request.contains("consumer_id") &&
                request.at("consumer_id")==consumer && request.contains("resume_scope")) {
                const auto expected=Json{{"session_id",session->id},{"generation",std::to_string(session->generation)},
                    {"player_id",player->player_id},{"country_id",player->country_id}};
                if(request.at("resume_scope")==expected && players.Resume(writer)){
                    resumed=true;
                    if(m56::solo::held(player->country_id)&&fleet_orders.Policy(player->country_id).value("event_resolution",false))
                        event_watch.Arm(writer);
                    m56::trace("resume",{{"country_id",player->country_id}});
                }
            }
            // An optional previous country ID is only a read-only candidate. It never selects
            // an observation or grants authority in the current save.
            const auto prior = Unsigned(params,"fingerprint_country_id",0xfffffffeU);
            const auto candidate = player ? player->country_id : static_cast<std::uint32_t>(prior.value_or(engine::InvalidId));
            auto result = StateReply(id, "ok", {{"mode", session->multiplayer ? "multiplayer" : "singleplayer"},
                {"session_generation",std::to_string(session->generation)},{"event_cursor",updates.Cursor()},
                {"is_multiplayer",session->multiplayer},{"mp_supported",false},{"route_b",RouteB()},
                {"is_human_controlled",player?Json(!players.BoundActorLive()):Json(nullptr)},
                {"writes_allowed",players.Authorizes(writer)},
                {"civilization_fingerprint",session->multiplayer?Json(nullptr):Fingerprint(candidate)}});
            auto& data = result.at("data");
            data["writer_resumed"]=resumed;
            if(player&&players.Authorizes(writer)){
                if(!session->multiplayer)data["research_slots"]=players.ResearchControl(true);
                data.update(operations.list(player->player_id,{},player->order_scope));
                if(!session->multiplayer)construction::AttachQueueProgress(player->country_id,player->player_id,data);
                auto policy=Identity(false);
                for(auto key:{"mode","native_ai_suppressed","full_strategy","managed_actions","object_overrides","control_domains","session_generation"})
                    if(policy.contains(key))data["control_readback"][key]=policy.at(key);
            }
            if(session->multiplayer){
                data["auto_pair"]=m56::automatic::status();
                if(auto p=m56::p0::status(image,session->id);p.is_object())data["p0"]=std::move(p);
                data["strategy_native"]=m56::strategy::status();
                data["experimental_eligibility"]={{"list_empires",true},{"writes",false},{"p0_actions","data.p0.actions"}};
                if(data.contains("p0")){
                    auto& p=data.at("p0");
                    auto& route=data.at("route_b");
                    route["p0_scope_only"]=true;
                    route["host_authorized"]=p.at("authorized");
                    route["connection_verified"]=p.at("connection_verified");
                    route["world_verified"]=p.at("world_verified");
                    route["common_release_confirmed"]=p.at("release_confirmed");
                    route["suppression_replicated"]=false;
                    route["host_producer_witnessed"]=m56::yes(p,"hold_confirmed")&&p.value("scope","")=="full_strategy";
                    route["reason"]=p.at("reason");
                    route["peer_evidence"]="executed_step_and_control_receipt";
                }
                const auto frame=m56::session::current();
                if(auto c=m56::session::resolve(image,frame,session->id);c&&m56::session::canRead(frame,*c,"get_status",true))
                    data["paired_read"]={{"player_id","paired-read-"+session->id},{"country_id",*c},
                        {"control",false},{"writes",false},{"world_verified",false}};
            }
            data["lifecycle_state"] = session->multiplayer ?
                (data.contains("p0")&&m56::yes(data.at("p0"),"world_verified")?"paired_experiment":"multiplayer_unsupported") :
                data.value("game_clock_status","")=="stalled" ? "date_stalled" :
                data.value("game_clock_status","")=="paused" ? "paused" :
                data.value("game_clock_available",false) ? "running" : "loading";
            return result;
        }
        if(session->multiplayer && method=="list_empires" && request.at("session_id")==session->id &&
            request.at("player_id").is_null() && request.value("build_id","")==m56::Build){
            auto offset=Unsigned(params,"offset",0x100000),limit=Unsigned(params,"limit",100);
            auto prepare=Unsigned(params,"prepare_country_id",0xfffffffeU);
            if(params.size()!=offset.has_value()+limit.has_value()+prepare.has_value()||limit==0)return StateReply(id,"invalid_request");
            auto data=players.ListEmpires(static_cast<std::uint32_t>(offset.value_or(0)),static_cast<std::uint32_t>(limit.value_or(32)));
            data.update({{"is_multiplayer",true},{"writes_allowed",false},{"mp_supported",false},{"experiment","session_roster"}});
            data["auto_pair"]=prepare?m56::automatic::prepare(image,static_cast<std::uint32_t>(*prepare)):m56::automatic::status();
            return StateReply(id,"ok",std::move(data));
        }
        if(session->multiplayer&&m56::yes(params,"p0")){
            if(!fleet_native::FrameReady(image)||players.SampledLifecycle()!=players.Lifecycle())return StateReply(id,"session_changed");
            if(method=="create_ship_design"||method=="update_ship_design"||
               (method=="set_domain_control"&&params.contains("action")&&params.at("action")=="delete_ship_design"))
                designs::BindVersions(session->id,"p0-"+session->id);
            auto data=m56::p0::request(image,session->id,request,operations,writer);
            auto status=data.value("status","error");
            auto result=StateReply(id,status,data);
            if(data.contains("p0")){
                result["player_id"]=data.at("p0").at("player_id");
                result["country_id"]=data.at("p0").at("country_id");
            }
            return result;
        }
        if(session->multiplayer)return PairedQuery(request,*session);
        if(params.contains("p0")||request.at("player_id")=="p0-"+session->id)return StateReply(id,"session_changed");
        if (!NullOrIdentifier(request.at("session_id"), session->id)) return StateReply(id, "session_changed");
        if (!NullOrIdentifier(request.at("player_id"), player ? player->player_id : std::string{})) {
            return StateReply(id, "not_bound", Message("Observation context is no longer current"));
        }

        if (Writes(method) && method!="observe_empire") {
            if (request.at("session_id").is_null() || request.at("player_id").is_null() ||
                !players.Authorizes(writer)) return StateReply(id,"not_bound",
                    {{"reason","active_singleplayer_ai_binding_required"},{"writes_allowed",false}});
        }
        if (method == "observe_empire") {
            const auto target = Unsigned(params, "country_id", 0xfffffffeU);
            if (!target || request.at("session_id").is_null()) return StateReply(id, "invalid_request");
            if(m56::solo::active()&&(!player||player->country_id!=*target))
                return StateReply(id,"invalid_request",{{"reason","release_full_strategy_before_rebinding"}});
            if (!players.ObserveAuthorized(static_cast<std::uint32_t>(*target),writer))
                return StateReply(id,"invalid_target",{{"reason","live_ai_and_writer_connection_required"}});
            consumer=request.contains("consumer_id")&&m56::token(request.at("consumer_id"))?
                request.at("consumer_id").get<std::string>():"";
            players.AllowResume(!consumer.empty());
            m56::trace("authorized",{{"country_id",player->country_id}});
            // A new binding advances the journal floor. Start AFTER that fence,
            // but BEFORE its first three research samples and any other edges.
            auto start = updates.Cursor();
            RecordState(false, &start);
            auto binding = Identity();
            binding["civilization_fingerprint"] = Fingerprint(player->country_id);
            binding["event_cursor"] = start;
            binding["writes_allowed"]=players.Authorizes(writer);
            return StateReply(id, "ok", std::move(binding));
        }
        if (method == "clear_observation") {
            if(m56::solo::active())
                return StateReply(id,"invalid_request",{{"reason","release_full_strategy_before_unbinding"}});
            if (request.at("session_id").is_null() || request.at("player_id").is_null()) return StateReply(id, "invalid_request");
            event_watch.Reset();
            if (player) fleet_orders.Clear(player->country_id);
            consumer.clear();players.AllowResume(false);
            if (!players.ClearObservation()) return StateReply(id, "not_bound");
            if (construction_hooks::Available()) construction::ClearCurrent();
            RecordState();
            return StateReply(id, "ok", Identity());
        }
        if (method == "get_identity" || method == "get_control_state") {
            if(!session->multiplayer&&method=="get_control_state"&&params.contains("inspect_method")&&
               params.at("inspect_method")=="set_empire_control_mode"){
                if(params.size()!=1)return StateReply(id,"invalid_request",{{"reason","inspect_strategy_separately"}});
                if(!player||!players.BoundActorLive()||request.at("session_id")!=session->id||request.at("player_id")!=player->player_id)
                    return StateReply(id,"not_bound");
                const auto c=player->country_id;
                const char* why=m56::solo::active()?"strategy_already_active_read_control_state":StrategyIssue(c,session->generation,writer,nullptr);
                Json probe={{"method","set_empire_control_mode"},{"mode","full_control"},{"scope","full_strategy"},
                    {"ready_now",!why},{"read_only",true}};
                if(why)probe["unavailable_component"]=why;
                return StateReply(id,"ok",{{"full_strategy",m56::solo::status(c)},{"inspected_action",std::move(probe)}});
            }
            if(method=="get_control_state" && params.contains("operation_id")){
                if(!player || !players.BoundActorLive() || request.at("session_id")!=session->id || request.at("player_id")!=player->player_id)
                    return StateReply(id,"not_bound");
                const auto armyOffset=Unsigned(params,"army_receipt_offset",4096);
                const auto diplomaticOffset=Unsigned(params,"diplomatic_receipt_offset",m56::diplomatic_pages::MaxOffset);
                if(!m56::operation_pages::valid(params)||
                    params.size()!=1+params.contains("army_receipt_offset")+params.contains("diplomatic_receipt_offset")+
                        params.contains("detail_receipt_offset")+params.contains("detail_version")||
                    !m56::token(params.at("operation_id"))||(params.contains("army_receipt_offset")&&!armyOffset)||
                    (params.contains("diplomatic_receipt_offset")&&(!diplomaticOffset||armyOffset)))return StateReply(id,"invalid_request");
                const auto& operation=params.at("operation_id").get_ref<const std::string&>();
                auto record=operations.list(player->player_id,operation,player->order_scope,
                    armyOffset?std::optional<std::size_t>(static_cast<std::size_t>(*armyOffset)):std::nullopt);
                if(record.value("status","")=="invalid_target")return StateReply(id,"invalid_target",std::move(record));
                if(record.at("operation_count")==1){
                    construction::AttachQueueProgress(player->country_id,player->player_id,record);
                    auto& original=record.at("operations").at(0);
                    if(m56::ballotIdentity(original)&&m56::yes(original,"proposal_exact")){
                        Json observed;
                        if(diplomatic_action::FollowVote(image,player->country_id,original,observed)&&
                           m56::sameBallot(original,observed))
                            original.update(m56::fields(observed));
                    }
                    const auto current=project_watch.Read(image,player->country_id,player->order_scope,operation);
                    if(current.is_object())m56::Operations::projectSnapshot(original,current);
                    const auto templ=species_watch.Read(image,player->country_id,player->order_scope,operation);
                    if(templ.is_object())m56::Operations::projectSnapshot(original,templ);
                }
                if(!m56::operation_pages::project(record,params))
                    return StateReply(id,"invalid_target",m56::operation_pages::unavailable(params));
                record["research_slots"]=players.ResearchControl(true);
                record["design_reconciliation"]=design_ledger.State(player->country_id,player->player_id,operation,player->order_scope);
                return StateReply(id,"ok",std::move(record));
            }
            if(params.contains("army_receipt_offset")||params.contains("diplomatic_receipt_offset")||
                m56::operation_pages::requested(params))return StateReply(id,"invalid_request");
            auto data=Identity(method=="get_control_state");
            if(player&&method=="get_control_state"&&players.BoundActorLive()){
                data["research_slots"]=players.ResearchControl(true);
                data.update(operations.list(player->player_id,{},player->order_scope));
                if(!session->multiplayer)construction::AttachQueueProgress(player->country_id,player->player_id,data);
                // Keep older orders discoverable across Goal reconnects and handback.
                // pendingAtRelease filters by actor and world, independent of the recent page.
                if(!session->multiplayer || (data.value("mode","")=="native" && data.value("more_operations",false))){
                    auto pending=operations.pendingAtRelease(player->player_id,player->order_scope);
                    data["unresolved_count"]=pending.size();
                    while(pending.size()>32)pending.erase(pending.end()-1);
                    data["unresolved_operations"]=std::move(pending);
                }
                data["design_reconciliation"]=design_ledger.State(player->country_id,player->player_id,{},player->order_scope);
            }
            return StateReply(id, method == "get_identity" && !player ? "not_bound" : "ok",std::move(data));
        }
        if (method == "get_changes") {
            const auto after = Unsigned(params, "after_revision", 9007199254740991ULL);
            if (!after || request.at("session_id").is_null()) return StateReply(id, "invalid_request");
            return StateReply(id, "ok", journal.Changes(*after));
        }
        const bool control=(std::ranges::find(control_methods,method)!=control_methods.end() && !(method=="set_domain_control"&&params.contains("action"))) ||
            method=="set_research_mode"||method=="release_research_control"||method=="set_construction_mode"||method=="release_construction_control";
        if(!Writes(method))return Business(request,writer);
        const auto op=request.at("operation_id").get<std::string>();
        const bool acquireStrategy=method=="set_empire_control_mode"&&params.contains("scope");
        const bool handback=method=="set_empire_control_mode"&&params.contains("mode")&&params.at("mode")=="native";
        if(m56::solo::active()&&!handback){
            if(m56::solo::fault())return StateReply(id,"unavailable_action",{{"reason",m56::solo::fault()},{"submitted",false}});
            if(control&&!acquireStrategy)return StateReply(id,"invalid_request",{{"reason","release_full_strategy_first"}});
        }
        const bool strategyRelease=handback&&m56::solo::active()&&params.size()==1;
        if(handback&&!strategyRelease)if(auto prior=operations.previous(op,player->player_id,method,params,player->order_scope)){
            const auto status=prior->value("status","outcome_unknown");
            return StateReply(id,status,std::move(*prior));
        }
        const bool track=!control||acquireStrategy||strategyRelease;
        if(track) if(auto prior=operations.begin(op,player->player_id,method,params,strategyRelease,player->order_scope)){
            const auto status=prior->value("status","outcome_unknown");
            return StateReply(id,status,std::move(*prior));
        }
        auto evidence=m56::fields(params);
        if(control){
            evidence["control_scope"]=params.value("domain",method);
            evidence["control_mode"]=params.contains("mode")?params.at("mode"):method.starts_with("release_")?Json("native"):Json(nullptr);
        }
        evidence.update({{"operation_id",op},{"method",method},{"country_id",player->country_id},
            {"session_id",session->id},{"player_id",player->player_id},{"game_date",session->game_date},
            {"build_id",m56::Build},{"pid",GetCurrentProcessId()},{"request_id",id},{"monotonic_ms",GetTickCount64()},{"stage","request"}});
        m56::trace("request",evidence);
        if(settings.log_enabled)Log(settings,evidence.dump());
        auto reply=Business(request,writer);
        auto& data=reply.at("data");
        if(!data.is_object())data=Json::object();
        const auto status=reply.at("status").get<std::string>();
        if(track)operations.finish(op,status,data);
        else data["operation_id"]=op;
        if(method=="set_domain_control"&&params.value("action","")=="enact_decision"&&player&&session&&!session->multiplayer)
            m56::effects::decisionControl(player->country_id,player->player_id,op,params,data);
        evidence.update(m56::fields(data));evidence["status"]=status;
        evidence["stage"]=control?"control":"receipt";evidence["monotonic_ms"]=GetTickCount64();
        if(data.contains("operation_phase"))evidence["operation_phase"]=data.at("operation_phase");
        if(acquireStrategy||strategyRelease)m56::automatic::soloControl(evidence,operations);
        m56::trace(control?"control":"receipt",evidence);
        if(settings.log_enabled)Log(settings,evidence.dump());
        return reply;
    }

    Json Business(const Json& request,const authority::Connection& writer) {
        const auto& id=request.at("request_id");
        const auto& method=request.at("method").get_ref<const std::string&>();
        const auto& params=request.at("parameters");
        const auto& session=players.CurrentSession();
        const auto& player=players.CurrentPlayer();
        if(method=="set_domain_control"&&params.value("action","")=="start_special_project"){
            if(!m56::yes(params,"commit")||(params.contains("confirm")&&!m56::yes(params,"confirm")))
                return StateReply(id,"invalid_request",{{"reason","project_fields_mismatch"},{"submitted",false}});
            if(!player||!session||session->multiplayer)return StateReply(id,"multiplayer_unsupported",
                {{"reason","project_paired_execution_unverified"},{"submitted",false}});
            const auto c=player->country_id;
            const auto live=[&]{return players.Authorizes(writer)&&players.BoundActorLive()&&
                player&&player->country_id==c&&m56::solo::held(c)&&!m56::solo::fault()&&
                players.SampledLifecycle()==players.Lifecycle()&&fleet_native::FrameReady(image);};
            if(!live())return StateReply(id,"unavailable_action",{{"reason","full_strategy_required"},{"submitted",false}});
            auto data=project_watch.Start(image,c,player->order_scope,request.at("operation_id").get_ref<const std::string&>(),params,live);
            const auto status=data.value("status","outcome_unknown");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if(method=="set_domain_control"&&terraforming::IsAction(params.value("action",""))){
            if(!player||!session||session->multiplayer)return StateReply(id,"multiplayer_unsupported",
                {{"reason","terraforming_paired_execution_unverified"},{"submitted",false}});
            const auto c=player->country_id;
            const auto live=[&]{return players.Authorizes(writer)&&players.BoundActorLive()&&
                player&&player->country_id==c&&m56::solo::held(c)&&!m56::solo::fault()&&
                players.SampledLifecycle()==players.Lifecycle()&&fleet_native::FrameReady(image);};
            if(!live())return StateReply(id,"unavailable_action",{{"reason","full_strategy_required"},{"submitted",false}});
            Json terraform_events=Json::array();
            auto data=terraform_watch.Order(image,c,player->order_scope,session->game_date,
                request.at("operation_id").get_ref<const std::string&>(),params,live,terraform_events);
            const auto status=data.value("status","outcome_unknown");
            for(auto& event:terraform_events){
                operations.event(session->id,player->player_id,event,player->order_scope);
                m56::trace("readback",event);
                LogResearch(event);
            }
            RecordState();
            if(!terraform_events.empty()&&player&&session)
                updates.AppendScoped(session->id,player->player_id,c,players.SampledLifecycle(),terraform_events);
            return StateReply(id,status,std::move(data));
        }
        if(method=="set_domain_control"&&params.value("action","")=="reform_government_civics"){
            if(!player||!session||session->multiplayer)return StateReply(id,"multiplayer_unsupported",
                {{"reason","government_reform_paired_execution_unverified"},{"submitted",false}});
            const auto c=player->country_id;
            const auto live=[&]{return players.Authorizes(writer)&&players.BoundActorLive()&&
                player&&player->country_id==c&&m56::solo::held(c)&&!m56::solo::fault()&&
                players.SampledLifecycle()==players.Lifecycle()&&fleet_native::FrameReady(image);};
            auto data=ExecuteGovernmentReform(image,c,params,live);
            const auto status=data.value("status","unavailable_action");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if(const auto kind=empire_reforms::Kind(params.value("action",""));
            method=="set_domain_control"&&kind&&*kind!=empire_reforms::Government){
            if(!player||!session||session->multiplayer)return StateReply(id,"not_bound",{{"submitted",false}});
            const auto c=player->country_id;
            const auto species=Unsigned(params,"species_id",0xfffffffeu);
            if(!species)return StateReply(id,"invalid_request",{{"submitted",false}});
            const auto live=[&]{return players.Authorizes(writer)&&players.BoundActorLive()&&
                player&&player->country_id==c&&m56::solo::held(c)&&!m56::solo::fault()&&
                players.SampledLifecycle()==players.Lifecycle()&&fleet_native::FrameReady(image);};
            auto args=params;
            if(args.contains("confirm")&&!m56::yes(args,"confirm"))return StateReply(id,"invalid_request",{{"submitted",false}});
            args.erase("confirm");
            auto data=*kind==empire_reforms::Delete?
                ExecuteDeleteSpeciesTemplate(image,c,static_cast<std::uint32_t>(*species),args,live):
                ExecuteSpeciesTemplate(image,c,static_cast<std::uint32_t>(*species),args,live,&species_watch,
                    player->order_scope,request.at("operation_id").get_ref<const std::string&>());
            const auto status=data.value("status","outcome_unknown");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if(method=="set_domain_control"&&params.value("action","")=="delete_ship_design"){
            if(!player||!session||session->multiplayer)return StateReply(id,"not_bound",{{"submitted",false}});
            const auto c=player->country_id;
            const auto design=Unsigned(params,"design_id",0xfffffffeu);
            if(!design)return StateReply(id,"invalid_request",{{"submitted",false}});
            const auto live=[&]{return players.Authorizes(writer)&&players.BoundActorLive()&&
                player&&player->country_id==c&&m56::solo::held(c)&&!m56::solo::fault()&&
                players.SampledLifecycle()==players.Lifecycle()&&fleet_native::FrameReady(image);};
            auto args=params;
            if(args.contains("confirm")&&!m56::yes(args,"confirm"))return StateReply(id,"invalid_request",{{"submitted",false}});
            args.erase("confirm");
            designs::BindVersions(session->id,player->player_id);
            auto data=design_remove::Execute(image,c,static_cast<std::uint32_t>(*design),args,live);
            const auto status=data.value("status","outcome_unknown");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if(method=="set_domain_control"&&(params.value("action","")==template_retrofit::Action||
           params.value("action","")==system_restriction::Action||
           additional::Has(params.value("action",""))||params.value("action","")==auto_research::Action||
           galactic_orders::Kind(params.value("action",""))||
           spy_orders::Kind(params.value("action",""))||leader_orders::Kind(params.value("action",""))||
           leader_orders::FleetAction(params.value("action",""))||leader_orders::EnvoyAction(params.value("action","")))){
            if(!player||!session||session->multiplayer)return StateReply(id,"not_bound",{{"submitted",false}});
            if(!m56::yes(params,"commit")||(params.contains("confirm")&&!m56::yes(params,"confirm")))
                return StateReply(id,"invalid_request",{{"submitted",false}});
            const auto c=player->country_id;
            const auto generation=session->generation;
            const auto live=[&]{return players.Authorizes(writer)&&players.BoundActorLive()&&
                session&&session->generation==generation&&player&&player->country_id==c&&
                m56::solo::held(c)&&!m56::solo::fault()&&players.SampledLifecycle()==players.Lifecycle()&&
                fleet_native::FrameReady(image);};
            if(!live())return StateReply(id,"unavailable_action",{{"reason","full_strategy_required"},{"submitted",false}});
            auto args=params;
            args.erase("confirm");
            Json data=Json::object();
            const auto status=additional::Has(args.value("action",""))?additional::Execute(image,c,args,data,live):
                args.value("action","")==auto_research::Action?
                auto_research::Execute(image,c,args,data,live):args.value("action","")==system_restriction::Action?
                system_restriction::Execute(image,c,args,data,live):args.value("action","")==template_retrofit::Action?
                template_retrofit::Execute(image,c,args,data,live):galactic_orders::Kind(args.value("action",""))?
                galactic_orders::Execute(image,c,args,data,live):spy_orders::Kind(args.value("action",""))?
                spy_orders::Execute(image,c,args,data,live):leader_orders::Execute(image,c,args,data,live);
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if(const auto setting=army_settings::Kind(params.value("action",""));method=="set_domain_control"&&setting){
            if(!player||!session||session->multiplayer)return StateReply(id,"not_bound",{{"submitted",false}});
            const auto c=player->country_id;
            const auto live=[&]{return players.Authorizes(writer)&&players.BoundActorLive()&&
                player&&player->country_id==c&&m56::solo::held(c)&&!m56::solo::fault()&&
                players.SampledLifecycle()==players.Lifecycle()&&fleet_native::FrameReady(image);};
            auto args=params;
            if(args.contains("confirm")&&!m56::yes(args,"confirm"))return StateReply(id,"invalid_request",{{"submitted",false}});
            args.erase("confirm");
            auto data=army_settings::Execute(image,c,*setting,args,live);
            const auto status=data.value("status","outcome_unknown");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        const auto commandAction=method=="set_domain_control"?params.value("action",""):std::string{};
        const auto agenda=council_agenda::Kind(commandAction);
        const auto discovery=discoveries::Kind(commandAction);
        const auto empireChoice=empire_choices::Kind(commandAction);
        const auto logChoice=event_chains::Kind(commandAction);
        if(agenda||discovery||empireChoice||logChoice){
            if(!player||!session||session->multiplayer)return StateReply(id,"not_bound",{{"submitted",false}});
            const auto c=player->country_id;
            const auto live=[&]{return players.Authorizes(writer)&&players.BoundActorLive()&&
                player&&player->country_id==c&&m56::solo::held(c)&&!m56::solo::fault()&&
                players.SampledLifecycle()==players.Lifecycle()&&fleet_native::FrameReady(image);};
            auto args=params;
            if(args.contains("confirm")&&!m56::yes(args,"confirm"))return StateReply(id,"invalid_request",{{"submitted",false}});
            args.erase("confirm");
            auto data=discovery?discoveries::Execute(image,c,*discovery,args,live):
                logChoice?event_chains::Execute(image,c,*logChoice,args,live):
                empireChoice?empire_choices::Execute(image,c,*empireChoice,args,live):
                council_agenda::Execute(image,c,*agenda,args,live);
            const auto status=data.value("status","outcome_unknown");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if(method=="set_domain_control"&&params.value("action","")=="activate_relic"){
            if(!player||!session||session->multiplayer)return StateReply(id,"multiplayer_unsupported",
                {{"reason","relic_activation_paired_execution_unverified"},{"submitted",false}});
            const auto c=player->country_id;
            const auto live=[&]{return players.Authorizes(writer)&&player&&player->country_id==c&&
                m56::solo::held(c)&&!m56::solo::fault();};
            if(!live())return StateReply(id,"unavailable_action",{{"reason","full_strategy_required"},{"submitted",false}});
            auto data=relics::Activate(image,c,params,live);
            const auto status=data.value("status","outcome_unknown");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if(method=="resolve_event"&&m56::choice_receipt::archived(params)){
            const auto& keys=m56::choice_receipt::schema(params);
            if(!keys.target(params)||params.contains("event_token")||params.contains(keys.stage)||
               params.contains("archive_operation_id"))return StateReply(id,"invalid_request",{{"submitted",false}});
            if(!player||!session||session->multiplayer)return StateReply(id,"multiplayer_unsupported",
                {{"reason","archived_choice_paired_execution_unavailable"},{"submitted",false}});
            const auto c=player->country_id;
            const auto live=[&]{return players.Authorizes(writer)&&players.BoundActorLive()&&player&&player->country_id==c&&
                m56::solo::held(c)&&!m56::solo::fault()&&players.SampledLifecycle()==players.Lifecycle()&&fleet_native::FrameReady(image);};
            if(!live())return StateReply(id,"unavailable_action",{{"reason","full_strategy_required"},{"submitted",false}});
            const auto& order=request.at("operation_id").get_ref<const std::string&>();
            auto data=keys.spy?spy_watch.ResolveChoice(image,c,player->order_scope,order,params,live):
                archaeology_watch.ResolveChoice(image,c,player->order_scope,order,params,live);
            const auto status=data.value("status","outcome_unknown");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if(method=="order_fleet_move"&&navigation::IsAction(params.value("action",""))){
            if(!player||!session||session->multiplayer)return StateReply(id,"multiplayer_unsupported",
                {{"reason","native_navigation_paired_execution_unavailable"},{"submitted",false}});
            const auto c=player->country_id;
            const auto live=[&]{return players.Authorizes(writer)&&players.BoundActorLive()&&player&&player->country_id==c&&
                m56::solo::held(c)&&!m56::solo::fault()&&players.SampledLifecycle()==players.Lifecycle()&&fleet_native::FrameReady(image);};
            if(!live())return StateReply(id,"unavailable_action",{{"reason","full_strategy_required"},{"submitted",false}});
            auto data=navigation_watch.Start(image,c,player->order_scope,request.at("operation_id").get_ref<const std::string&>(),params,live);
            const auto status=data.value("status","outcome_unknown");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if(method=="order_survey"&&params.value("action","")=="collect_data"){
            if(!player||!session||session->multiplayer)return StateReply(id,"multiplayer_unsupported",
                {{"reason","collect_data_paired_execution_unavailable"},{"submitted",false}});
            const auto c=player->country_id;
            const auto live=[&]{return players.Authorizes(writer)&&players.BoundActorLive()&&
                player&&player->country_id==c&&m56::solo::held(c)&&!m56::solo::fault()&&
                players.SampledLifecycle()==players.Lifecycle()&&fleet_native::FrameReady(image);};
            if(!live())return StateReply(id,"unavailable_action",{{"reason","full_strategy_required"},{"submitted",false}});
            auto data=collect_watch.Start(image,c,player->order_scope,request.at("operation_id").get_ref<const std::string&>(),params,live);
            const auto status=data.value("status","outcome_unknown");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if(method=="order_survey"&&params.value("action","")=="excavate_site"){
            if(!player||!session||session->multiplayer)return StateReply(id,"multiplayer_unsupported",
                {{"reason","excavation_paired_execution_unverified"},{"submitted",false}});
            const auto c=player->country_id;
            const auto live=[&]{return players.Authorizes(writer)&&player&&player->country_id==c&&
                m56::solo::held(c)&&!m56::solo::fault();};
            if(!live())return StateReply(id,"unavailable_action",{{"reason","full_strategy_required"},{"submitted",false}});
            auto data=archaeology_watch.Start(image,c,player->order_scope,request.at("operation_id").get_ref<const std::string&>(),params,live);
            const auto status=data.value("status","outcome_unknown");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if ((method=="set_domain_control"&&params.contains("action"))||
            (method=="order_survey"&&(params.value("action","")=="auto_survey"||params.value("action","")=="research_anomaly"))) {
            const bool survey=params.value("action","")=="auto_survey"||params.value("action","")=="research_anomaly";
            if(!player||!session||session->multiplayer||survey!=(method=="order_survey")||!m56::yes(params,"commit")||
                (!survey&&params.value("action","")!="assign_first_contact"&&!m56::yes(params,"confirm")))return StateReply(id,"invalid_request");
            const auto c=player->country_id;
            auto live=[&]{return players.Authorizes(writer)&&player&&player->country_id==c&&m56::solo::held(c)&&!m56::solo::fault();};
            if(!live())return StateReply(id,"unavailable_action",{{"reason","full_strategy_required"},{"submitted",false}});
            if(survey&&force_watch.Busy(image,c,params.value("fleet_id",0xffffffffu)))return StateReply(id,"fleet_busy",{{"submitted",false}});
            auto data=starbase::Handles(params)?starbase::Submit(image,c,params,live):m56::effects::singleAction(image,c,params,live,
                player->order_scope,request.at("operation_id").get_ref<const std::string&>(),&species_watch);
            if(starbase::Handles(params)&&(data.contains("queue_item_id")||data.contains("platform_refits"))&&data.value("status","")=="ok")
                station_watch.Add(c,player->order_scope,request.at("operation_id").get<std::string>(),data);
            if(data.value("status","")=="ok"&&data.value("action","")=="cancel_queue"&&!m56::yes(data,"reinforcement_cancellation")){
                station_watch.Cancel(c,player->order_scope,params.at("queue_item_id").get<std::uint32_t>(),
                    request.at("operation_id").get_ref<const std::string&>(),data);
                fleet_orders.CancelBuild(c,player->order_scope,params.at("queue_item_id").get<std::uint32_t>(),
                    request.at("operation_id").get_ref<const std::string&>(),data);
                construction::OnQueueCancellation(c, params.at("queue_item_id").get<std::uint32_t>(),
                    request.at("operation_id").get_ref<const std::string&>(), data);
                // RecordState observes a missing queue item. Bind a verified
                // cancellation first so it cannot consume the decision as an
                // unconfirmed disappearance before the outer receipt returns.
                m56::effects::decisionControl(c,player->player_id,request.at("operation_id").get_ref<const std::string&>(),params,data);
            }
            auto status=data.value("status","outcome_unknown");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if (std::ranges::find(control_methods,method) != control_methods.end()) {
            if (!player || request.at("session_id").is_null() || request.at("player_id").is_null())
                return StateReply(id, "not_bound");
            const auto c=player->country_id;
            const bool empire=method=="set_empire_control_mode";
            const bool acquire=empire&&params.contains("scope");
            const bool release=empire&&params.contains("mode")&&params.at("mode")=="native";
            std::shared_ptr<const m56::solo::Binding> prepared;
            if(acquire){
                const auto confirmed=Unsigned(params,"country_id",0xfffffffeU);
                if(params.size()!=4||!confirmed||*confirmed!=c||params.at("scope")!="full_strategy"||
                   !params.contains("mode")||params.at("mode")!="full_control"||!m56::yes(params,"confirm"))
                    return StateReply(id,"invalid_request",{{"reason","explicit_strategy_scope_and_bound_country_required"}});
                if(m56::solo::active())return StateReply(id,"invalid_request",{{"reason","strategy_already_active_read_control_state"}});
                if(!m56::strategy::available())return StateReply(id,"unavailable_action",
                    {{"reason",m56::strategy::reason()},{"submitted",false}});
                const char* missing=StrategyIssue(c,session->generation,writer,&prepared);
                if(missing)return StateReply(id,"unavailable_action",{{"reason","strategy_controller_or_hooks_unavailable"},
                    {"unavailable_component",missing},{"submitted",false}});
            }
            Json policy=acquire?Json{{"mode","full_control"}}:params;
            // Hybrid selects individual domains only. The optional confirmation
            // and country identify this bound actor, never a full-strategy Hold.
            if(empire&&!acquire&&params.value("mode","")=="hybrid"){
                if((params.contains("country_id")&&Unsigned(params,"country_id",0xfffffffeU)!=c)||
                    (params.contains("confirm")&&!m56::yes(params,"confirm")))
                    return StateReply(id,"invalid_request",{{"reason","hybrid_bound_country_or_confirmation_mismatch"},{"submitted",false}});
                policy.erase("country_id");
                policy.erase("confirm");
            }
            auto result = method == "set_fleet_control" ? fleet_orders.Manage(c, policy)
                : actions::Apply(players, fleet_orders, c, Actions(), method, policy,
                    release?actions::Metrics{}:actions::Evaluate(image,c,Actions(),true));
            if(result.status=="ok"&&acquire){
                if(!players.Authorizes(writer)||!m56::solo::acquire(prepared)){
                    result.status="unavailable_action";
                    result.data.update({{"reason","strategy_activation_changed"},{"partial_execution",true},
                        {"recovery_action","read_control_state_and_release_native"}});
                }else{
                    result.data["readback_confirmed"]=m56::solo::held(c);
                    result.data["native_ai_suppressed"]=m56::solo::held(c);
                }
            }
            if(result.status=="ok"&&release&&m56::solo::active()){
                m56::solo::release();
                result.data["readback_confirmed"]=!m56::solo::active()&&result.data.value("mode","")=="native";
                result.data["native_ai_suppressed"]=false;
            }
            if(acquire&&result.status=="ok"){
                result.data["domain_native_actions"]=std::move(result.data["native_actions"]);
                result.data["native_actions"]=Json::array();
            }
            if(empire)result.data["full_strategy"]=m56::solo::status(c);
            // Only the effective policy can revoke a pending preference.
            // A rejected domain plan must not silently consume one.
            if(!fleet_orders.Policy(player->country_id).value("event_resolution",false)) event_watch.Cancel();
            else if(result.status=="ok"&&players.Authorizes(writer))event_watch.Arm(writer);
            RecordState();
            result.data["event_cursor"] = updates.Cursor();
            return StateReply(id, result.status, std::move(result.data));
        }
        const bool diplomacy_write=std::ranges::find(diplomacy_writes,method)!=diplomacy_writes.end();
        if (diplomacy_write || std::ranges::find(diplomacy_reads,method)!=diplomacy_reads.end()) {
            if (!player || request.at("session_id").is_null() || request.at("player_id").is_null())
                return StateReply(id,"not_bound");
            if (players.SampledLifecycle()!=players.Lifecycle() || !fleet_native::FrameReady(image))
                return StateReply(id,"unavailable_action");
            const auto state=engine::Pointer(image+sdk::glob::g_CurrentGameState);
            const auto c=player->country_id;
            if (!players.ResolveCountry(c)) return StateReply(id,"invalid_target");
            std::optional<m56::Settlement::Watch> settlement;
            if(method=="offer_peace"){
                auto war=Unsigned(params,"war_id",0xfffffffeu),target=Unsigned(params,"target_country_id",0xfffffffeu);
                if(!war||!target||!params.contains("peace_status")||!params.at("peace_status").is_string())
                    return StateReply(id,"invalid_request");
                settlement=m56::Settlement::prepare(wars::Read(image,players.ResolveCountry(c),c),c,
                    static_cast<std::uint32_t>(*target),static_cast<std::uint32_t>(*war),
                    params.at("peace_status").get<std::string>(),request.at("operation_id").get<std::string>());
                if(!settlement)return StateReply(id,"invalid_target",{{"reason","peace_principals_or_start_unverified"}});
            }
            if(settlement){
                settlement->priorTruce=m56::Treaties::truce(image,c,settlement->other);
                settlement->player=player->player_id;
            }
            std::optional<m56::Treaties::Order> change;
            const bool ballot=params.contains("war_invitation")||params.contains("law_key")||params.contains("federation_vote")||
                (params.contains("action")&&params.at("action")=="action_vote_for_federation_type");
            const bool directWarOrder=method=="propose_diplomatic_action"&&params.contains("action")&&
                (params.at("action")=="set_defender_war_goal"||params.at("action")==std::string(war_actions::ProxyAction));
            const bool bilateral=method=="propose_diplomatic_action"&&!directWarOrder&&!ballot&&params.contains("action")&&
                params.at("action").is_string()&&m56::Treaties::tracksRelation(params.at("action").get_ref<const std::string&>());
            if(bilateral&&params.contains("action")&&params.at("action").is_string()){
                auto target=Unsigned(params,"target_country_id",0xfffffffeu),envoy=Unsigned(params,"envoy_id",0xfffffffeu);
                if(target)change=m56::Treaties::prepare(image,c,static_cast<std::uint32_t>(*target),
                    params.at("action").get<std::string>(),static_cast<std::uint32_t>(envoy.value_or(engine::InvalidId)),
                    player->player_id,request.at("operation_id").get<std::string>());
            }
            auto probe=directWarOrder?m56::Treaties::Probe{}:m56::Treaties::begin(image,c,method,params,diplomacy_write?
                request.at("operation_id").get<std::string>():std::string{},player->player_id);
            if(probe&&probe->incoming&&probe->requested&&probe->war==engine::InvalidId)
                change=m56::Treaties::prepare(image,c,probe->actor,probe->key,engine::InvalidId,player->player_id,probe->operation);
            auto result=diplomacy::Dispatch(image,state,c,method,params);
            if((bilateral||(method=="respond_diplomatic_offer"&&change))&&
               (result.status=="ok"||result.status=="outcome_unknown")){
                if(change)change->proposal=probe;
                if(change&&players.Authorizes(writer)&&fleet_native::FrameReady(image))treaties.track(image,*change,result.data);
                else result.data.update({{"effect_observed",nullptr},{"proposal_accepted",nullptr},
                     {"readback_limit","no_stable_bilateral_baseline"},{"do_not_retry",true}});
            }
            if(ballot&&diplomacy_write&&result.status=="ok"&&m56::yes(result.data,"proposal_exact")){
                const bool cast=params.contains("federation_vote")||params.contains("war_invitation");
                const bool verified=!cast||m56::yes(result.data,"vote_recorded");
                result.data.update({{"readback_confirmed",verified},{"completion_confirmed",verified},
                    {"completion_basis",params.contains("war_invitation")?"own_war_invitation_vote_recorded":cast?"own_federation_vote_recorded":"federation_proposal_registered"}});
            }
            if(diplomacy_write&&!ballot&&!directWarOrder)settlements.finish(image,probe,settlement,result.status,result.data,
                players.Authorizes(writer)&&fleet_native::FrameReady(image));
            result.data["mp_supported"]=false;
            if (diplomacy_write) {
                result.data["execution_track"]="main_thread";
                result.data["event_cursor"]=updates.Cursor();
                if (result.status=="outcome_unknown") result.data["do_not_retry"]=true;
            }
            return StateReply(id,result.status,std::move(result.data));
        }
        if (method=="get_military_action" || method=="order_military_action") {
            if (!player || request.at("session_id").is_null() || request.at("player_id").is_null())
                return StateReply(id,"not_bound");
            const auto c=player->country_id;
            const auto fleet=Unsigned(params,"fleet_id",0xfffffffeU);
            if (!fleet || !params.contains("action") || !params.at("action").is_string()) return StateReply(id,"invalid_request");
            const auto action=params.at("action").get<std::string>();
            if(method=="get_military_action"&&action=="upgrade"&&!params.contains("construction_queue_id")){
                if(!players.BoundActorLive()||!fleet_native::FrameReady(image))return StateReply(id,"not_bound");
                auto page=military::UpgradeSites(image,c,params);
                if(!page.is_object())return StateReply(id,"invalid_request");
                // The shipyard list and the exact queue check must apply
                // the same idle-only conflict rule. Keep native verdicts.
                const auto source=static_cast<std::uint32_t>(*fleet);
                if(!m56::yes(params,"append_queue")&&!m56::yes(params,"replace_current")&&
                   (fleet_orders.Locked(c,source)||force_watch.Busy(image,c,source))&&page.contains("rows")){
                    page["task_locked"]=true;
                    for(auto& row:page.at("rows"))if(m56::yes(row,"currently_available"))
                        row.update({{"currently_available",false},{"task_locked",true},{"reason","pending_fleet_order"}});
                }
                if(!players.BoundActorLive()||players.SampledLifecycle()!=players.Lifecycle())return StateReply(id,"session_changed");
                const auto status=page.value("status","ok");
                return StateReply(id,status,std::move(page));
            }
            if(fleet_group::Handles(action)){
                const bool submit=method=="order_military_action";
                const auto generation=session->generation;
                auto receipt=fleet_group::Dispatch(image,c,params,submit,[&]{
                    return players.BoundActorLive()&&players.CurrentSession()->generation==generation&&
                        players.CurrentPlayer()->country_id==c&&(!submit||players.Authorizes(writer))&&
                        fleet_native::Available()&&fleet_native::FrameReady(image);
                });
                const auto status=receipt.value("status","outcome_unknown");
                return StateReply(id,status,std::move(receipt));
            }
            if (action=="direct_attack"||action=="follow_fleet") {
                auto target=Unsigned(params,"target_fleet_id",0xfffffffeU);
                const auto queue=fleet_attack::Selection(params);
                if (!target || !queue || params.size()!=3+params.contains("append_queue")+params.contains("replace_current") ||
                    *target==*fleet) return StateReply(id,"invalid_request");
                const auto f=static_cast<std::uint32_t>(*fleet),enemy=static_cast<std::uint32_t>(*target);
                const bool submit=method=="order_military_action";
                const bool idleLocked=(!submit||*queue==fleet_attack::Mode::Idle)&&
                    (fleet_orders.Locked(c,f)||force_watch.Busy(image,c,f));
                if(submit&&idleLocked)
                    return StateReply(id,"fleet_busy",{{"submitted",false},{"reason","pending_fleet_order"}});
                const auto generation=session->generation;
                auto track=submit?force_orders::Military(image,c,f,action,enemy,
                    request.at("operation_id").get_ref<const std::string&>()):std::nullopt;
                auto receipt=fleet_attack::Dispatch(image,c,f,enemy,submit,[&]{
                    return players.BoundActorLive() && players.CurrentSession()->generation==generation &&
                        players.CurrentPlayer()->country_id==c && (!submit || players.Authorizes(writer)) &&
                        fleet_native::Available() && fleet_native::FrameReady(image);
                },nullptr,*queue,action=="direct_attack");
                // Read-only queries expose all three native choices. A
                // conflict in idle mode must not hide append or replace.
                if(!submit&&idleLocked&&receipt.contains("queue_modes")){
                    auto& idle=receipt.at("queue_modes").at("idle");
                    idle.update({{"available",false},{"reason","pending_fleet_order"}});
                    if(*queue==fleet_attack::Mode::Idle)
                        receipt.update({{"currently_available",false},{"task_locked",true},{"reason","pending_fleet_order"}});
                }
                if (track && receipt.contains("native_order_id")&&!m56::yes(receipt,"completion_confirmed")) {
                    track->native=receipt.at("native_order_id").get<std::uint32_t>();
                    track->accepted=receipt.value("native_accepted",false);
                    if(action=="direct_attack")force_orders::BindAttack(image,*track,receipt);
                    force_watch.Add(std::move(*track));
                }
                const auto status=receipt.value("status","outcome_unknown");
                return StateReply(id,status,std::move(receipt));
            }
            const auto merge=action=="merge"?fleet_merge::Parse(params):std::nullopt;
            const auto edit=design_template::ParseEdit(params);
            const char* key=action=="split_ship"?"ship_id":design_template::Action(action)?"design_id":action=="upgrade"?"construction_queue_id":
                            action=="set_home_base"?"starbase_id":action=="stance"?"stance":nullptr;
            auto arg=key?Unsigned(params,key,action=="stance"?2:0xfffffffeU):std::optional<std::uint64_t>{};
            if (!edit||(design_template::Action(action)?!arg:action=="merge"?(!merge||params.size()!=3+params.contains("cancel_orders")):
                ((key && !arg) || params.size()!=(key?3u:2u)+(action=="upgrade"?params.contains("append_queue")+params.contains("replace_current"):0u) ||
                (!key && action!="split_template" && action!="reinforce" && action!="retreat" && action!="repair" && action!="return_to_base")))) return StateReply(id,"invalid_request");
            const auto f=static_cast<std::uint32_t>(*fleet);
            const auto a=static_cast<std::uint32_t>(arg.value_or(UINT32_MAX));
            const auto state=engine::Pointer(image+sdk::glob::g_CurrentGameState);
            const bool ok=fleet_native::Available() && military::Available(image,action);
            const bool supply=action=="reinforce";
            const bool locked=supply?force_watch.UnboundReinforcement(image,c,f):
                !merge&&!design_template::Action(action)&&
                !(action=="upgrade"&&(m56::yes(params,"append_queue")||m56::yes(params,"replace_current")))&&
                action!="retreat"&&action!="stance"&&action!="set_home_base"&&(fleet_orders.Locked(c,f)||force_watch.Busy(image,c,f));
            Json diagnostic=Json::object();
            const auto legal=ok && !locked ? (merge?military::LegalMerge(image,state,c,*merge,&diagnostic):
                military::Legal(image,state,c,f,action,a,&diagnostic,*edit)) : std::optional<bool>{};
            Json receipt{{"action",action},{"fleet_id",f},{"engine_supported",ok},{"task_locked",locked},
                {"native_valid",legal?Json(*legal):Json(nullptr)},{"currently_available",legal.value_or(false)},{"availability_state",legal?(*legal?"available":"unavailable"):"unknown"},
                {"execution_track","main_thread"},{"mp_supported",false}};
            receipt.update(diagnostic);
            if(merge)receipt["arguments"]=merge->payload();
            if(action=="upgrade"&&legal==true)force_orders::PreviewUpgrades(image,c,f,receipt);
            if(!ok)receipt["reason"]="military_profile_unavailable";
            else if(locked)receipt.update({{"reason",supply?"previous_reinforcement_payment_unverified":"pending_fleet_order"},
                {"availability_state","unavailable"},{"native_checked",false},{"submitted",false}});
            if(action=="repair" || action=="return_to_base")
                receipt["native_order"]=action=="repair"?"repair_fleet_order":"return_fleet_order";
            if (method=="get_military_action") return StateReply(id,"ok",std::move(receipt));
            if (!legal.value_or(false) || !players.Authorizes(writer) || !players.ResolveCountry(c) || players.SampledLifecycle()!=players.Lifecycle())
                return StateReply(id,locked?"fleet_busy":legal?"invalid_target":"unavailable_action",std::move(receipt));
            auto tracked=force_orders::Military(image,c,f,action,a,request.at("operation_id").get<std::string>(),merge?&*merge:nullptr,*edit);
            if (!tracked || !players.Authorizes(writer) || !fleet_native::FrameReady(image))
                return StateReply(id,"unavailable_action",{{"reason","military_baseline_unavailable"},{"submitted",false}});
            const auto outcome=merge?military::ExecuteMerge(image,state,c,*merge):military::Execute(image,state,c,f,action,a,*edit);
            using enum fleet_native::Result;
            receipt["submitted"]=outcome==Submitted?Json(true):outcome==OutcomeUnknown?Json(nullptr):Json(false);
            receipt["completion_confirmed"]=outcome==Submitted && action=="stance";
            if(outcome==Submitted&&(design_template::Action(action)||action=="set_home_base")&&players.Authorizes(writer)&&
               std::string_view(force_orders::Navy(image,*tracked,receipt,Json::array(),true))=="completed")
                receipt.update({{"completion_confirmed",true},{"readback_confirmed",true},{"same_frame_readback",true}});
            if ((outcome==Submitted || outcome==OutcomeUnknown) && !receipt.at("completion_confirmed").get<bool>()) {
                if(outcome==Submitted&&(action=="repair"||action=="return_to_base")){
                    // military::Queued has already proved the typed clone
                    // and its full order ID. Sample the orbit child now as
                    // a short return can finish between publication frames.
                    tracked->accepted=true;
                    receipt["order_acceptance_confirmed"]=true;
                    if(std::string_view(force_orders::Navy(image,*tracked,receipt,Json::array(),true))=="completed")
                        receipt.update({{"completion_confirmed",true},{"readback_confirmed",true},{"same_frame_readback",true}});
                }
                if(action=="upgrade") force_orders::ObserveUpgrade(image,*tracked,&receipt);
                if(action=="merge"||action=="split_ship"||action=="split_template")
                    force_orders::ObserveRegroup(image,*tracked,receipt);
#ifdef M56_PRODUCTION
                if(action=="reinforce")receipt["reinforcement_delivery_tracking"]=
                    design_delivery::Bind(image,c,f,tracked->model,tracked->supply,receipt);
#endif
                if (tracked->native!=engine::InvalidId) receipt["native_order_id"]=tracked->native;
                if (tracked->model!=engine::InvalidId) receipt["template_id"]=tracked->model;
                receipt["do_not_retry"]=true;
                if(!receipt.value("completion_confirmed",false))force_watch.Add(std::move(*tracked));
            }
            if(outcome==OutcomeUnknown) receipt["do_not_retry"]=true;
            receipt["event_cursor"]=updates.Cursor();
            return StateReply(id,outcome==Submitted?"ok":outcome==Rejected?"invalid_target":
                outcome==Unavailable?"unavailable_action":"outcome_unknown",std::move(receipt));
        }
        if (method=="create_ship_design" || method=="validate_ship_design" || method=="update_ship_design") {
            const bool commit=method!="validate_ship_design";
            if((params.contains("revision_mode") && (method=="create_ship_design"||!params.contains("expected_version")||
                (params.at("revision_mode")!="save_as_new_design"&&params.at("revision_mode")!="native_replace"&&
                 params.at("revision_mode")!="native_template_replace"&&params.at("revision_mode")!=design_component_edit::Mode)))||
               (params.contains("quote_starbase_id")&&!Unsigned(params,"quote_starbase_id",0xfffffffeu))||
               (method=="update_ship_design" && !params.contains("expected_version")) ||
               (method=="create_ship_design" && params.contains("expected_version")) ||
               (params.contains("expected_version") && !IsIdentifier(params.at("expected_version"))))
                return StateReply(id,"invalid_request");
            if (!player || request.at("session_id").is_null() || request.at("player_id").is_null() ||
                !players.BoundActorLive()) return StateReply(id,"not_bound");
            const auto source=Unsigned(params,"base_design_id",0xfffffffeU);
            const bool hull=params.contains("hull_key");
            if((hull?(params.contains("base_design_id")||params.contains("expected_version")||
                      params.contains("revision_mode")||params.contains("quote_starbase_id")||
                      !params.at("hull_key").is_string()||params.at("hull_key").get_ref<const std::string&>().empty()):!source) ||
               !params.contains("name") || !params.at("name").is_string() ||
               (commit && (!params.contains("commit") || params.at("commit")!=true)) ||
               (!commit && params.contains("commit"))) return StateReply(id,"invalid_request");
            const auto c=player->country_id;
            const auto generation=session->generation;
            const auto name=params.at("name").get<std::string>();
            const auto scope=[&] {
                return players.BoundActorLive() && players.CurrentPlayer()->country_id==c &&
                    players.CurrentSession()->generation==generation && (!commit || players.Authorizes(writer))
                    && fleet_native::FrameReady(image) && authority::Actor(image,c,players.ResolveCountry(c));
            };
            if(!scope() || !fleet_native::Available() || !design_commit::Profile(image)) return StateReply(id,"unavailable_action",
                {{"reason","design_profile_or_scope_unavailable"}});
            designs::BindVersions(session->id,player->player_id);
            design_ledger.Bind(session->id);
            Json draft=params,receipt;
            const auto designWorld=session->id,designPlayer=player->player_id;
            bool nativeEntered=false;
            draft.erase("commit");
            try {
                receipt=design_draft::Validate(image,c,draft,[&](std::uintptr_t command,const design_component_edit::Prepared* edit) {
                    return design_ledger.Inspect(image,c,command,static_cast<std::uint32_t>(source.value_or(engine::InvalidId)),name,commit,scope,draft.value("expected_version",std::string{}),
                        commit?request.at("operation_id").get<std::string>():std::string{},
                        draft.value("revision_mode",std::string{"save_as_new_design"}),designPlayer,&nativeEntered,edit,player->order_scope,draft.value("hull_key",std::string{}));
                });
            } catch(...) {
                receipt=commit?design_commit::unknown():design_commit::reject("draft_readback_failed");
            }
            if(commit && receipt.value("status","")=="outcome_unknown" && !receipt.contains("operation_id")){
                // Both an exception before reservation and a lost wrapper return
                // can produce the draft's generic unknown envelope.
                receipt=design_ledger.RecoverCallback(c,designWorld,designPlayer,
                    request.at("operation_id").get_ref<const std::string&>(),nativeEntered);
            }
            if(!receipt.contains("cost_complete")) {
                receipt["cost_complete"]=false;
                receipt["cost_incomplete_reasons"]={"native_draft_unavailable"};
            }
            const auto status=receipt.value("status",std::string("unavailable_action"));
            receipt["event_cursor"]=updates.Cursor();
            receipt["mp_supported"]=false;
            receipt["session_generation"]=generation;
            return StateReply(id,status,std::move(receipt));
        }
        if(method=="recruit_army"){
            if(!player || !players.Authorizes(writer)) return StateReply(id,"not_bound");
            if(params.size()!=5 || !Unsigned(params,"planet_id",0xfffffffeU) || !Unsigned(params,"species_id",0xfffffffeU) ||
                !params.contains("commit") || params.at("commit")!=true || !params.contains("army_type") ||
                !params.at("army_type").is_string() || !params.contains("build_token") || !IsIdentifier(params.at("build_token")))
                return StateReply(id,"invalid_request");
            const auto& token=params.at("build_token").get_ref<const std::string&>();
            if(token.size()>64 || token.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_.-")!=std::string::npos)
                return StateReply(id,"invalid_request");
            const auto c=player->country_id;
            const auto generation=session->generation;
            try {
                auto r=recruitment.Submit(image,c,params,[&]{
                    return players.Authorizes(writer) && players.CurrentSession()->generation==generation &&
                        players.CurrentPlayer()->country_id==c && fleet_native::Available() && fleet_native::FrameReady(image);
                });
                const auto status=r.at("status").get<std::string>();
                r["mp_supported"]=false;
                r["event_cursor"]=updates.Cursor();
                return StateReply(id,status,std::move(r));
            } catch(...) { return StateReply(id,"outcome_unknown",{{"do_not_retry",true},{"mp_supported",false}}); }
        }
        if(method=="order_army_action"&&(params.value("action","")=="embark_all"||params.value("action","")=="disband")){
            if(!player||!session||session->multiplayer)return StateReply(id,"not_bound");
            const auto c=player->country_id;
            const auto live=[&]{return players.Authorizes(writer)&&player&&player->country_id==c&&
                players.BoundActorLive()&&players.SampledLifecycle()==players.Lifecycle()&&fleet_native::FrameReady(image);};
            auto data=garrison_watch.Submit(image,c,player->order_scope,request.at("operation_id").get_ref<const std::string&>(),params,live);
            const auto status=data.value("status","outcome_unknown");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if (method=="embark_army" || (method=="order_army_action" && params.contains("action") && params.at("action")!="move")) {
            const auto verb=method=="embark_army"?"embark":params.at("action").is_string()?params.at("action").get<std::string>():"";
            const bool landing=verb=="land" || verb=="invade",retreat=verb=="retreat";
            auto fleet=Unsigned(params,"fleet_id",0xfffffffeU),combat=Unsigned(params,"ground_combat_id",0xfffffffeU);
            if((!landing && !retreat && verb!="embark") || (landing && !fleet) || (retreat && !combat))
                return StateReply(id,"invalid_request");
            const auto army=Unsigned(params,"army_id",0xfffffffeU),planet=Unsigned(params,"planet_id",0xfffffffeU);
            for(const auto key:{"append_queue","replace_current"})
                if(params.contains(key)&&(!landing||!params.at(key).is_boolean()))return StateReply(id,"invalid_request");
            const bool append=params.value("append_queue",false),replace=params.value("replace_current",false);
            if(!army || !planet || (append&&replace) || params.size()!=3u+(method=="order_army_action")+(landing || retreat)+
                params.contains("append_queue")+params.contains("replace_current") || !params.contains("commit") || params.at("commit")!=true)
                return StateReply(id,"invalid_request");
            if(!player || !players.Authorizes(writer)) return StateReply(id,"not_bound");
            const auto c=player->country_id,a=static_cast<std::uint32_t>(*army);
            const auto generation=session->generation;
            const auto live=[&](){
                return players.Authorizes(writer) && players.CurrentSession()->generation==generation &&
                    players.CurrentPlayer()->country_id==c && fleet_native::Available() && fleet_native::FrameReady(image) &&
                    authority::Actor(image,c,players.ResolveCountry(c));
            };
            const auto f=static_cast<std::uint32_t>(fleet.value_or(UINT32_MAX));
            if(!live()) return StateReply(id,"unavailable_action",{{"reason","actor_or_frame_unavailable"}});
            if(const auto why=landing?(invasion::SubmissionProfile(image)?nullptr:"invasion_profile_unverified"):embark::ProfileFailure(image,retreat))
                return StateReply(id,"unavailable_action",{{"reason",why},{"runtime_verified",false},{"submitted",false}});
            if (!append&&!replace&&((landing && fleet_orders.Locked(c,f)) || (!retreat && force_watch.Busy(image,c,f,a))))
                return StateReply(id,"fleet_busy");
            auto unknown=[&](){return StateReply(id,"outcome_unknown",{{"army_id",a},{"do_not_retry",true},
                {"reason","army_action_unconfirmed"},{"action",verb},{"mp_supported",false}});};
            if(uncertain_embarks.contains({c,a}) || (landing && uncertain_landings.contains({c,f}))) return unknown();
            force_orders::Order tracked{request.at("operation_id").get<std::string>(),verb,c,f};
            tracked.army=a;
            tracked.planet=static_cast<std::uint32_t>(*planet);
            tracked.combat=static_cast<std::uint32_t>(combat.value_or(engine::InvalidId));
            if (landing) {
                const auto unit=engine::Resolve(image,sdk::db::CArmy,sdk::rt::CArmy_id,a);
                const auto destination=engine::Resolve(image,sdk::db::CPlanet,sdk::rt::CPlanet_id,tracked.planet);
                if (!unit || !destination || !armies::InTransport(image,c,a,f) ||
                    !engine::Read(unit+sdk::ent::CArmy::ship,tracked.ship) || tracked.ship==engine::InvalidId ||
                    !engine::Read(destination+sdk::ent::CPlanet::colony,tracked.colony) || tracked.colony==engine::InvalidId)
                    return StateReply(id,"invalid_target",{{"reason","army_or_colony_reference_unresolved"}});
            }
            uncertain_embarks.emplace(c,a);
            if(landing) uncertain_landings.emplace(c,f);
            try {
                auto target=static_cast<std::uint32_t>(*planet);
                auto receipt=landing?invasion::Submit(image,c,a,f,target,verb=="invade",live,append,replace,&tracked.groundLanding):
                    retreat?embark::Retreat(image,c,a,target,static_cast<std::uint32_t>(*combat),live):
                    embark::Submit(image,c,a,target,live);
                receipt["action"]=verb;
                const auto status=receipt.at("status").get<std::string>();
                if(status=="outcome_unknown" || !live()) {
                    force_watch.Add(tracked);
                    return unknown();
                }
                if (status=="ok" && landing) {
                    tracked.native=receipt.value("native_order_id",engine::InvalidId);
                    tracked.accepted=receipt.value("native_accepted",false);
                    receipt["ship_id"]=tracked.ship;
                    force_watch.Add(tracked);
                }
                receipt["event_cursor"]=updates.Cursor();
                receipt["mp_supported"]=false;
                receipt["session_generation"]=generation;
                auto reply=StateReply(id,status,std::move(receipt));
                uncertain_embarks.erase({c,a});
                if(landing) uncertain_landings.erase({c,f});
                return reply;
            } catch(...) { force_watch.Add(tracked);return unknown(); }
        }
        if (method=="order_army_action") {
            const auto army=Unsigned(params,"army_id",0xfffffffeU),fleet=Unsigned(params,"fleet_id",0xfffffffeU);
            const auto target=Unsigned(params,"target_system_id",0xfffffffeU);
            if (params.size()!=4 || !params.contains("action") || params.at("action")!="move" ||
                !army || !fleet || !target) return StateReply(id,"invalid_request");
            if(!player || !players.Authorizes(writer)) return StateReply(id,"not_bound");
            const auto c=player->country_id;
            const auto f=static_cast<std::uint32_t>(*fleet),a=static_cast<std::uint32_t>(*army);
            if (!fleet_native::FrameReady(image) || !fleet_native::Available()) return StateReply(id,"unavailable_action");
            if(uncertain_landings.contains({c,f}) || uncertain_embarks.contains({c,a})) return StateReply(id,"outcome_unknown",{{"do_not_retry",true}});
            if (!authority::OwnFleet(image,c,f) || !armies::InTransport(image,c,a,f) || !players.Authorizes(writer))
                return StateReply(id,"invalid_target",{{"reason","transport_identity_unverified"}});
            if (force_watch.Busy(image,c,f,a)) return StateReply(id,"fleet_busy");
            auto unit=engine::Resolve(image,sdk::db::CArmy,sdk::rt::CArmy_id,a);
            force_orders::Order tracked{request.at("operation_id").get<std::string>(),"move",c,f,
                static_cast<std::uint32_t>(*target),a};
            if (!unit || !engine::Read(unit+sdk::ent::CArmy::ship,tracked.ship) || tracked.ship==engine::InvalidId)
                return StateReply(id,"invalid_target",{{"reason","transport_ship_unresolved"}});
            // Same native path and dedup ledger as a direct move, no implicit replacement.
            auto result=fleet_orders.Dispatch(c,false,{{"fleet_id",f},{"target_system_id",*target}},false,false,false);
            if ((result.status=="ok" || result.status=="outcome_unknown") && result.data.contains("order_id")) {
                tracked.move=result.data.at("order_id").get<std::uint64_t>();
                result.data["transport_ship_id"]=tracked.ship;
                force_watch.Add(std::move(tracked));
            }
            RecordState();
            result.data["army_id"]=a;
            result.data["event_cursor"]=updates.Cursor();
            result.data["scope"]="entire_transport_fleet";
            return StateReply(id,result.status,std::move(result.data));
        }
        if(method=="order_build_special_expansion"&&special_native::upgrade::Action(params.value("action",""))){
            if(!player||!session||session->multiplayer)return StateReply(id,"not_bound");
            const auto c=player->country_id;
            const auto live=[&]{return players.Authorizes(writer)&&player&&player->country_id==c&&
                players.BoundActorLive()&&players.SampledLifecycle()==players.Lifecycle()&&
                m56::solo::held(c)&&!m56::solo::fault()&&fleet_native::FrameReady(image);};
            auto data=mega_upgrade_watch.Start(image,c,player->order_scope,request.at("operation_id").get_ref<const std::string&>(),params,live);
            const auto status=data.value("status","outcome_unknown");
            RecordState();
            return StateReply(id,status,std::move(data));
        }
        if (std::ranges::find(fleet_methods, method) != fleet_methods.end()) {
            if (!player || request.at("session_id").is_null() || request.at("player_id").is_null())
                return StateReply(id, "not_bound");
            if(auto f=Unsigned(params,"fleet_id",0xfffffffeU);f&&force_watch.Busy(image,player->country_id,static_cast<std::uint32_t>(*f))&&
               !(method=="order_fleet_move"&&(params.value("action","")=="cancel"||
                   m56::yes(params,"append_queue")||m56::yes(params,"replace_current"))))
                return StateReply(id,"fleet_busy",{{"reason","active_military_or_army_order"}});
            if(method=="order_survey" && params.contains("action")){
                auto f=Unsigned(params,"fleet_id",0xfffffffeU),l=Unsigned(params,"leader_id",0xfffffffeU);
                if(!f||!l||params.size()!=4||params.at("action")!="assign_scientist"||!m56::yes(params,"commit"))
                    return StateReply(id,"invalid_request");
                const auto c=player->country_id;
                auto data=science_leader::Assign(image,c,static_cast<std::uint32_t>(*f),static_cast<std::uint32_t>(*l),
                    [&]{return players.Authorizes(writer)&&player->country_id==c&&fleet_native::FrameReady(image);});
                auto status=data.value("status","outcome_unknown");
                return StateReply(id,status,std::move(data));
            }
            if (method=="order_build_special_expansion" && !Actions()[6])
                return StateReply(id,"unavailable_action",{{"reason","special_profile_unavailable"}});
            if (method=="build_military_ship" && !Actions()[8])
                return StateReply(id,"unavailable_action",{{"reason","military_ship_delivery_or_guard_unavailable"}});
            if (method=="build_colony_ship" && !Actions()[5])
                return StateReply(id,"unavailable_action",{{"reason","colonizer_delivery_or_guard_unavailable"}});
            if(method=="build_colony_ship" || method=="build_military_ship") designs::BindVersions(session->id,player->player_id);
            auto result = (method=="build_colony_ship" || method=="build_military_ship") ?
                fleet_orders.Build(player->country_id,params,method=="build_military_ship",
                    request.at("operation_id").get_ref<const std::string&>(),player->order_scope)
                : fleet_orders.Dispatch(player->country_id, method=="order_survey",params,
                    method=="order_build_outpost",method=="order_colonization",method=="order_build_special_expansion");
            RecordState();
            result.data["event_cursor"] = updates.Cursor();
            return StateReply(id, result.status, std::move(result.data));
        }
        if (std::ranges::find(construction_methods, method) != construction_methods.end()) {
            if (!player || request.at("session_id").is_null() || request.at("player_id").is_null())
                return StateReply(id, "not_bound");
            if (!construction_hooks::Available())
                return StateReply(id, "unavailable_action", Message("Construction hook profile is unavailable"));
            auto answer = construction::Dispatch(method, params);
            if (method == "get_planet_build_options" && answer.status == "invalid_target")
                LogColonyIssue(method, answer.data);
            RecordState();
            if(method=="get_construction_control_state" && answer.status=="ok")
                answer.data["research_slots"]=players.ResearchControl(true);
            answer.data["event_cursor"] = updates.Cursor();
            return StateReply(id, answer.status, std::move(answer.data));
        }
        if (method == "get_research_control_state" || method == "release_research_control" || method == "set_research_mode") {
            if (!player || request.at("player_id").is_null() || request.at("session_id").is_null())
                return StateReply(id, "not_bound");
            if (!picker_ready && method == "set_research_mode" && (!params.contains("mode") || params.at("mode")!="native"))
                return StateReply(id,"unavailable_action",{{"reason","research_picker_unavailable"},{"submitted",false}});
            if (method != "get_research_control_state") {
                const bool release = method == "release_research_control";
                const auto area = params.find("area");
                const auto mode = params.find("mode");
                if ((area != params.end() && !area->is_string()) || (!release && (mode == params.end() || !mode->is_string()))
                    || params.size() != static_cast<std::size_t>(!release) + (area != params.end())) {
                    return StateReply(id, "invalid_request");
                }
                const auto status = players.SetResearchMode(params.value("area", "all"),
                    release ? "native" : mode->get<std::string>(), release);
                if (status != "ok") return StateReply(id, status);
                RecordState();
            } else if (!params.empty()) {
                return StateReply(id, "invalid_request");
            }
            return StateReply(id, "ok", {{"areas", players.ResearchControl()}, {"event_cursor", updates.Cursor()},
                {"strategic_heartbeat_days", UpdateJournal::HeartbeatDays}});
        }
        if (method == "set_research") {
            if (!picker_ready)
                return StateReply(id,"unavailable_action",{{"reason","research_picker_unavailable"},{"submitted",false}});
            if(params.contains("action")){
                if(params.size()!=3||params.at("action")!="cancel"||!params.contains("area")||!params.at("area").is_string()||
                   !params.contains("expected_current_tech_key")||!params.at("expected_current_tech_key").is_string())
                    return StateReply(id,"invalid_request",{{"reason","exact_ordinary_research_cancellation_required"},{"submitted",false}});
                if(!player||request.at("session_id").is_null()||request.at("player_id").is_null()||!players.Authorizes(writer))
                    return StateReply(id,"not_bound");
                if(!construction_hooks::Available()||!hooks_ready||session->multiplayer)
                    return StateReply(id,"unavailable_action",{{"reason","research_cancellation_track_unavailable"},{"submitted",false}});
                Json data=Json::object();
                const auto result=players.CancelResearch(params.at("area").get_ref<const std::string&>(),
                    params.at("expected_current_tech_key").get_ref<const std::string&>(),data,writer,
                    request.at("operation_id").get_ref<const std::string&>());
                RecordState();
                return StateReply(id,result,std::move(data));
            }
            const auto area = params.find("area");
            const auto key = params.find("tech_key");
            if (request.at("session_id").is_null() || request.at("player_id").is_null() ||
                area == params.end() || !area->is_string() || key == params.end() || !key->is_string() ||
                (params.contains("replace_current") && !params.at("replace_current").is_boolean()) ||
                (params.contains("force") && !params.at("force").is_boolean()) ||
                (params.contains("cancel_confirm") && (!params.at("cancel_confirm").is_boolean() ||
                 (params.at("cancel_confirm")==true && !params.value("replace_current",false)))) ||
                (params.contains("expected_current_tech_key") && (!m56::yes(params,"cancel_confirm") ||
                 !params.at("expected_current_tech_key").is_string() ||
                 params.at("expected_current_tech_key").get_ref<const std::string&>().empty() ||
                 params.at("expected_current_tech_key").get_ref<const std::string&>().size()>4096)) ||
                params.size() != 2u + params.contains("replace_current") + params.contains("force") + params.contains("cancel_confirm") + params.contains("expected_current_tech_key")) {
                return StateReply(id, "invalid_request", Message("Expected a session, a bound player, area and tech_key"));
            }
            if (!player) return StateReply(id, "not_bound");
            Json data = Json::object();
            const bool confirm=params.value("cancel_confirm",false);
            if(confirm && (!players.Authorizes(writer) || !construction_hooks::Available() || !players.ResearchCancellationAvailable()))
                return StateReply(id,"replacement_failed",{{"reason","ai_empire_cancellation_unverified"},{"cancellation_attempted",false}});
            const auto result = players.SetResearchPreference(area->get_ref<const std::string&>(),
                key->get_ref<const std::string&>(), params.value("replace_current", true), data, params.value("force", true), confirm, writer,request.at("operation_id").get_ref<const std::string&>(),params.value("expected_current_tech_key",""));
            auto event = Json{{"event", "research_preference"}, {"game_date", session->game_date},
                {"bound_country_id", player->country_id}, {"status", result}, {"details", data}};
            LogResearch(event);
            RecordState();
            return StateReply(id, result, std::move(data));
        }

        const auto offset = Unsigned(params, "offset", 0x100000u);
        const auto limit = Unsigned(params, "limit", 100);
        if ((params.contains("offset") && !offset) || (params.contains("limit") && (!limit || !*limit))) {
            return StateReply(id, "invalid_request", Message("Invalid page offset or limit"));
        }
        const auto from = static_cast<std::uint32_t>(offset.value_or(0));
        const auto size = static_cast<std::uint32_t>(limit.value_or(settings.page_size));
        if (method == "list_empires") return StateReply(id, "ok", players.ListEmpires(from, size));
        if (!player) return StateReply(id, "not_bound");
        if(method=="get_events" && !players.BoundActorLive()) return StateReply(id,"not_bound");
        const auto country = players.ResolveCountry(player->country_id);
        if (!country) {
            if (method == "get_planets") LogColonyIssue(method, {{"planet_id", nullptr}, {"reason", "bound_country_unresolved"}});
            return StateReply(id, "invalid_target");
        }

        Json data;
        if(method=="resolve_event" || std::ranges::find(event_reads,method)!=event_reads.end()) {
            const bool list=method=="get_pending_events",write=method=="resolve_event";
            if(request.at("session_id").is_null() || request.at("player_id").is_null() || !players.BoundActorLive())
                return StateReply(id,"not_bound");
            if(!fleet_native::FrameReady(image)) return StateReply(id,"unavailable_action");
            const auto instance=Unsigned(params,"event_instance_id",0x7fffffff),index=Unsigned(params,"option_index",63);
            if(method=="get_event_details"&&m56::choice_receipt::isSpy(params)){
                if(!instance||!*instance||!m56::choice_receipt::spy.target(params)||limit.value_or(8)>32||
                   params.size()!=3+params.contains("limit")+params.contains("offset"))return StateReply(id,"invalid_request");
                const auto countryId=player->country_id;
                const auto orderScope=player->order_scope;
                auto detail=spy_event::Details(image,countryId,params.at("network_id").get<std::uint32_t>(),
                    params.at("spy_operation_id").get<std::uint32_t>(),static_cast<std::uint32_t>(*instance),
                    from,static_cast<std::uint32_t>(limit.value_or(8)));
                if(!players.BoundActorLive()||!player||player->country_id!=countryId||player->order_scope!=orderScope)
                    return StateReply(id,"session_changed");
                if(!m56::yes(detail,"available")||!m56::choice_receipt::spy.same(detail,params)||
                   !detail.contains("event_instance_id")||detail.at("event_instance_id")!=*instance)
                    return StateReply(id,"unavailable_action",{{"reason",detail.value("reason","spy_event_not_active")}});
                spy_watch.Continuation(detail,orderScope);
                const bool held=m56::solo::held(countryId)&&!m56::solo::fault();
                detail["submission_supported"]=held;
                if(m56::yes(detail,"native_archived")){
                    // An already archived event may continue only the exact SP order.
                    const bool resume=held&&m56::yes(detail,"choice_profile_ready")&&m56::yes(detail,"spy_selection_can_continue")&&
                        detail.contains("archive_operation_id")&&detail.contains("archived_option_index");
                    detail["selection_available"]=resume;
                    detail["selection_kind"]="original_operation_only";
                    if(detail.contains("options")&&detail.at("options").is_array())for(auto& option:detail["options"]){
                        if(!option.is_object())continue;
                        const bool exact=resume&&option.contains("option_index")&&
                            option.at("option_index")==detail.at("archived_option_index");
                        option["selection_available"]=exact&&m56::yes(option,"allowed");
                        if(!exact)option["allowed"]=false;
                    }
                }else if(!held)detail["selection_available"]=false;
                return StateReply(id,"ok",std::move(detail));
            }
            const auto token=params.find("event_token");
            if(limit.value_or(8)>32 || (params.contains("event_instance_id") && (!instance || !*instance)) ||
               (!list && (!instance || token==params.end() || !token->is_string() ||
                  token->get_ref<const std::string&>().empty() || token->get_ref<const std::string&>().size()>20)) ||
               (write && (!index || !params.contains("commit") || params.at("commit")!=true))) return StateReply(id,"invalid_request");
            for(const auto& [key,v]:params.items()) {
                if(key=="event_instance_id" || (!list && key=="event_token") || (write && (key=="commit" || key=="option_index"))
                    || (!write && (key=="offset" || key=="limit"))) continue;
                return StateReply(id,"invalid_request");
            }
            RecordState(true);
            if(!players.BoundActorLive() || (write && !players.Authorizes(writer))) return StateReply(id,"not_bound");
            const bool enabled=fleet_orders.Policy(player->country_id).value("event_resolution",false);
            if(write && !enabled) return StateReply(id,"unavailable_action",
                {{"reason","event_resolution_domain_inactive"},{"mp_supported",false},{"submitted",false}});
            data=event_watch.Query(method,static_cast<std::uint32_t>(instance.value_or(engine::InvalidId)),
                list?std::string{}:token->get<std::string>(),static_cast<std::uint32_t>(index.value_or(engine::InvalidId)),
                from,static_cast<std::uint32_t>(limit.value_or(8)),writer);
            if(write&&m56::solo::held(player->country_id)&&data.value("status","")=="preference_queued"){
                m56::solo::choicePending=true;
                data["execution_track"]="next_held_daily_event_pass";
            }
            data["event_resolution_active"]=enabled;
            data["exclusive"]=false;
            if(!enabled) data["selection_available"]=false;
            const auto status=data.at("status").get<std::string>();
            data["event_cursor"]=updates.Cursor();
            data["mp_supported"]=false;
            data["session_generation"]=player->session_generation;
            return StateReply(id,status,std::move(data));
        }
        if(method=="get_ship_designs" || method=="get_ship_design_options") {
            if(request.at("session_id").is_null() || request.at("player_id").is_null() ||
               !players.BoundActorLive()) return StateReply(id,"not_bound");
            if(!fleet_native::FrameReady(image)) return StateReply(id,"unavailable_action",{{"reason","simulation_not_ready"}});
            const auto c=player->country_id;
            if(limit.value_or(8)>32) return StateReply(id,"invalid_request");
            if(method=="get_ship_designs") {
                if(!ValidDesignRead(params))return StateReply(id,"invalid_request");
                designs::BindVersions(session->id,player->player_id);
                data=designs::List(image,c,params);
                design_pair::append(image,c,params,data,false);
                if(const auto design=Unsigned(params,"design_id",0xfffffffeu);design&&!params.contains("layout_view"))
                    design_remove::Describe(image,c,static_cast<std::uint32_t>(*design),data,true);
                if(data.is_object()&&!params.contains("layout_view"))data["design_reconciliation"]=design_ledger.State(c,player->player_id,{},player->order_scope);
            } else { designs::BindVersions(session->id,player->player_id); data=design_catalog::Options(image,c,params); }
            if(!players.BoundActorLive()) return StateReply(id,"session_changed");
            if(!data.is_object()) return StateReply(id,"unavailable_action",{{"reason","design_readback_unavailable"}});
            data["event_cursor"]=updates.Cursor();
            data["session_generation"]=player->session_generation;
            data["mp_supported"]=false;
            return StateReply(id,"ok",std::move(data));
        }
        if (std::ranges::find(ground_reads,method)!=ground_reads.end()) {
            if (request.at("session_id").is_null() || request.at("player_id").is_null() ||
                !players.BoundActorLive()) return StateReply(id,"not_bound");
            if (!fleet_native::FrameReady(image)) return StateReply(id,"unavailable_action",{{"reason","simulation_not_ready"}});
            const bool menu=method=="get_army_recruit_options";
            const bool settings=method=="get_armies"&&m56::yes(params,"army_settings");
            const bool garrison=method=="get_armies"&&m56::yes(params,"garrison_actions");
            for (const auto& [k,v]:params.items()) {
                if(garrison&&k=="garrison_actions")continue;
                if(garrison&&k!="planet_id"&&k!="army_id")return StateReply(id,"invalid_request");
                if (k=="offset" || k=="limit" || (k=="detail" && v.is_boolean())) continue;
                if(settings&&k=="army_settings")continue;
                if(settings&&k!="planet_id")return StateReply(id,"invalid_request");
                if(method=="get_invasion_options"&&(k=="append_queue"||k=="replace_current")&&v.is_boolean())continue;
                if(menu && k=="build_token" && IsIdentifier(v)) continue;
                if(menu&&k=="residents_only"&&v.is_boolean())continue;
                if (menu && k=="army_type" && v.is_string() && !v.empty() &&
                    v.get_ref<const std::string&>().size()<=4096 && v.get_ref<const std::string&>().find('\0')==std::string::npos) continue;
                if ((k=="planet_id" || (menu && k=="species_id") || (!menu && k=="fleet_id") ||
                    (method=="get_armies" && k=="army_id")) && Unsigned(params,k.c_str(),0xfffffffeU)) continue;
                return StateReply(id,"invalid_request");
            }
            if (((menu||settings||garrison) && !params.contains("planet_id")) || limit.value_or(8)>32) return StateReply(id,"invalid_request");
            const auto c=player->country_id;
            if(menu){
                auto args=params;
                args.erase("build_token");
                data=recruit::Options(image,c,args);
                const bool profile=fleet_native::Available()&&recruit::Available(image);
                const bool eligible=profile&&players.BoundActorLive()&&fleet_native::FrameReady(image);
                DescribeRecruitment(data,{{"method","recruit_army"},{"implemented",profile},
                    {"experiment_eligible",eligible},{"writer_required",true},
                    {"reason",eligible?"eligible":profile?"actor_or_frame_unavailable":"recruit_observer_unavailable"}});
                data["recruit_orders"]=recruitment.Read(c,params.at("planet_id").get<std::uint32_t>(),params.value("build_token",""));
            }else if(settings)data=army_settings::Page(image,c,params.at("planet_id").get<std::uint32_t>(),true);
            else if(garrison)data=embark::garrison::Options(image,c,params.at("planet_id").get<std::uint32_t>(),
                static_cast<std::uint32_t>(Unsigned(params,"army_id",0xfffffffeU).value_or(engine::InvalidId)),true);
            else data=method=="get_armies" ? armies::List(image,c,params)
                : invasion::Options(image,c,params);
            if(!players.BoundActorLive()) return StateReply(id,"session_changed");
            if(!data.is_object()) return StateReply(id,"unavailable_action",{{"reason","army_readback_unavailable"}});
            data["country_id"]=c;
            data["event_cursor"]=updates.Cursor();
            data["session_generation"]=player->session_generation;
            data["mp_supported"]=false;
            if (menu && data.contains("reason") && data.at("reason").is_string()) {
                const auto why=data.at("reason").get<std::string>();
                return StateReply(id,why=="invalid_request"?"invalid_request":
                    why=="resident_species_unverified" || why=="owned_planet_required"?"invalid_target":"unavailable_action",std::move(data));
            }
            return StateReply(id,"ok",std::move(data));
        }
        if (method=="get_wars" || method=="get_military_ship_build_options") {
            if (request.at("session_id").is_null() || request.at("player_id").is_null()) return StateReply(id,"not_bound");
            const auto c=player->country_id;
            if (method=="get_wars") {
                const auto war=Unsigned(params,"war_id",0xfffffffeu);
                if(params.size()!=(war.has_value()?1u:0u))return StateReply(id,"invalid_request");
                data=wars::Read(image,country,c,static_cast<std::uint32_t>(war.value_or(engine::InvalidId)));
                return StateReply(id,"ok",std::move(data));
            }
            if(params.value("starbase_management",false)){
                auto result=starbase::Options(image,c,params);
                if(!result.is_object())return StateReply(id,"invalid_request");
                m56::effects::yardQueueChecks(image,c,false,result);
                return StateReply(id,"ok",std::move(result));
            }
            const auto yard=Unsigned(params,"starbase_id",0xfffffffeU), design=Unsigned(params,"design_id",0xfffffffeU), location=Unsigned(params,"system_id",0xfffffffeU);
            if ((params.contains("ship_role")&&(!params.at("ship_role").is_string()||params.at("ship_role")==""||
                    !colonizer_build::StandardHull(colonizer_build::OrdinaryClass(params.at("ship_role").get_ref<const std::string&>()))))||
                limit.value_or(8)>32 || params.size()!=params.contains("offset")+params.contains("limit")+yard.has_value()+design.has_value()+location.has_value()+params.contains("ship_role"))
                return StateReply(id,"invalid_request");
            if (!colonizer_build::MilitaryAvailable(image)) return StateReply(id,"unavailable_action");
            designs::BindVersions(session->id,player->player_id);
            data=colonizer_build::MilitaryOptions(image,c,from,static_cast<std::uint32_t>(limit.value_or(8)),
                static_cast<std::uint32_t>(yard.value_or(UINT32_MAX)),static_cast<std::uint32_t>(design.value_or(UINT32_MAX)),params.value("ship_role",""),static_cast<std::uint32_t>(location.value_or(UINT32_MAX)));
            if (!data.is_object()) return StateReply(id,"unavailable_action");
            data["submission_supported"]=Actions()[8];
            fleet_orders.Describe(c,data);
            return StateReply(id,"ok",std::move(data));
        }
        if (method=="get_special_expansion_options") {
            if (request.at("session_id").is_null() || request.at("player_id").is_null()) return StateReply(id,"not_bound");
            if (!params.contains("megastructure_id")&&!Actions()[params.contains("station_type")?3:6])
                return StateReply(id,"unavailable_action",{{"reason",params.contains("station_type")?"station_profile_unavailable":"special_profile_unavailable"}});
            data=special_native::Discover(image,player->country_id,params);
            if(data.is_null())return StateReply(id,"invalid_request");
            if (!data.is_object()) return StateReply(id,"unavailable_action");
            return StateReply(id,"ok",std::move(data));
        }
        if (method=="get_colonization_options" || method=="get_colony_ship_build_options") {
            if (request.at("session_id").is_null() || request.at("player_id").is_null()) return StateReply(id,"not_bound");
            const auto c=player->country_id;
            const auto n=static_cast<std::uint32_t>(limit.value_or(8));
            const auto paging=params.contains("limit")+params.contains("offset");
            const auto planet=Unsigned(params,"planet_id",0xfffffffeu), yard=Unsigned(params,"starbase_id",0xfffffffeu),
                design=Unsigned(params,"design_id",0xfffffffeu), species=Unsigned(params,"species_id",0xfffffffeu), location=Unsigned(params,"system_id",0xfffffffeu);
            const bool candidates=method=="get_colonization_options";
            if (n>32 || params.size()!=paging+(candidates?planet.has_value():yard.has_value()+design.has_value()+species.has_value()+location.has_value()))
                return StateReply(id,"invalid_request");
            if (!colonization::Available(image)) return StateReply(id,"unavailable_action",{{"reason","colonization_profile_unavailable"}});
            const auto list=colonization::ListSpecies(image,c);
            if (!candidates) {
                if (!list) return StateReply(id,"unavailable_action",{{"reason","species_list_unavailable"}});
                designs::BindVersions(session->id,player->player_id);
                data=colonizer_build::Options(image,c,*list,from,n,static_cast<std::uint32_t>(yard.value_or(UINT32_MAX)),
                    static_cast<std::uint32_t>(design.value_or(UINT32_MAX)),static_cast<std::uint32_t>(species.value_or(UINT32_MAX)),static_cast<std::uint32_t>(location.value_or(UINT32_MAX)));
                data["submission_supported"]=Actions()[5];
            } else {
                data=space::QueryColonizationOptions(image,c,from,n,static_cast<std::uint32_t>(planet.value_or(UINT32_MAX)));
                if (!data.is_object()) return StateReply(id,"unavailable_action",{{"reason","colonization_readback_unavailable"}});
                if (list && !data.at("options").empty() && colonizer_build::Available(image)) {
                    // Sample one native quote per species, in registry order. No cheapest-design heuristic.
                    auto quotes=colonizer_build::Options(image,c,*list,0,static_cast<std::uint32_t>(list->size()));
                    for (auto& row:data.at("options")) if (row.contains("species_options") && row.at("species_options").is_array())
                        for (auto& s:row.at("species_options")) for (const auto& quote:quotes.at("options")) {
                            if (s.at("species_id")!=quote.at("species_id") || quote.at("effective_cost").is_null()) continue;
                            s["effective_cost"]=quote.at("effective_cost");
                            s["cost_basis"]="colony_ship_build_only";
                            s["cost_starbase_id"]=quote.at("starbase_id");
                            s["cost_design_id"]=quote.at("design_id");
                            s.erase("cost_unavailable_reason");
                            break;
                        }
                }
            }
            fleet_orders.Describe(c,data);
            // Costs and terminal history are attached after the native page.
            // Trim in reverse slot order, preserving a valid resume cursor.
            constexpr auto budget=wire::max_response_bytes-65536;
            auto& rows=data.at("options");
            if (data.dump().size()>budget) {
                data["terminal_orders"]=Json::array();
                data["terminal_history_omitted"]=true;
                while (rows.size()>1 && data.dump().size()>budget) {
                    data["next_offset"]=candidates?rows.back().at("source_offset"):Json(from+rows.size()-1);
                    rows.erase(rows.end()-1);
                }
                if (data.dump().size()>budget && candidates && !rows.empty()) {
                    rows[0]["species_options"]=nullptr;
                    rows[0]["species_unavailable_reason"]="response_size_limit";
                }
                if (data.dump().size()>budget) return StateReply(id,"unavailable_action",{{"reason","response_size_limit"}});
            }
            data["country_id"]=c;
            data["event_cursor"]=updates.Cursor();
            return StateReply(id,"ok",std::move(data));
        }
        if(method=="get_star_systems"&&MapRead(params)){
            if(!player||!session||request.at("session_id")!=session->id||request.at("player_id")!=player->player_id||
               !players.BoundActorLive())return StateReply(id,"not_bound");
            data=QueryMap(image,player->country_id,params,false,Actions()[3]?&outpost::Describe:nullptr);
            if(const auto system=Unsigned(params,"system_id",0xfffffffeu);system&&data.value("status","")=="ok")
                system_restriction::Describe(image,player->country_id,static_cast<std::uint32_t>(*system),data,
                    m56::solo::held(player->country_id)&&!m56::solo::fault());
            if(!players.BoundActorLive()||players.SampledLifecycle()!=players.Lifecycle())return StateReply(id,"session_changed");
            const auto status=data.value("status","unavailable_action");
            data["event_cursor"]=updates.Cursor();
            return StateReply(id,status,std::move(data));
        }
        if (method == "get_fleets" || method == "get_star_systems") {
            const auto only=Unsigned(params,method=="get_fleets"?"fleet_id":"system_id",0xfffffffeu);
            if (params.contains("detail") && !params.at("detail").is_boolean()) return StateReply(id,"invalid_request");
            const auto detail=params.value("detail",only.has_value());
            const auto paging = params.contains("limit") + params.contains("offset") + params.contains("detail") + only.has_value();
            if(method=="get_fleets"&&params.contains("ship_ids")){
                if(!fleet_composition::LocationFields(params))return StateReply(id,"invalid_request");
                data=fleet_composition::Locations(image,player->country_id,params.at("ship_ids"),from,size);
            }else if(method=="get_fleets"&&params.contains("role")&&params.at("role")=="templates"){
                if(!fleet_templates::ValidRead(params))return StateReply(id,"invalid_request");
                data=fleet_templates::Page(image,player->country_id,params,from,size);
            }else if(method=="get_fleets"&&params.contains("retrofit_options")){
                if(!template_retrofit::ValidRead(params))return StateReply(id,"invalid_request");
                data=template_retrofit::Options(image,player->country_id,params);
            }else if (method == "get_fleets") {
                const auto mega = Unsigned(params, "megastructure_offset", 0x100000u);
                if (!space::CompositionFields(params)||params.size() != paging + params.contains("role") + mega.has_value()
                    + params.contains("composition") + params.contains("ship_roster") + params.contains("queued_items")
                    || (params.contains("megastructure_offset") && !mega)
                    || (params.contains("role") && !params.at("role").is_string())) return StateReply(id, "invalid_request");
                const auto role = params.value("role", "");
                if ((role.empty() && params.contains("role")) || role.size() > 4096 || role.find('\0') != role.npos)
                    return StateReply(id, "invalid_request");
                data = space::QueryFleets(image, player->country_id, role, from, size, static_cast<std::uint32_t>(only.value_or(engine::InvalidId)),detail,
                    params.value("composition",false),params.value("ship_roster",false),params.value("queued_items",false));
                if(params.value("queued_items",false))m56::effects::yardQueueChecks(image,player->country_id,true,data);
                if (mega && data.is_object()) data["owned_megastructures"] = space::OwnedMegastructures(
                    image, player->country_id, static_cast<std::uint32_t>(*mega), (std::min)(size, 24u));
                if (role!="attack_targets"&&role!="follow_targets"&&data.is_object() && data.contains("fleets") && data.at("fleets").is_array())
                    fleet_orders.Describe(player->country_id, data);
            } else {
                if (request.at("session_id").is_null() || request.at("player_id").is_null())
                    return StateReply(id, "not_bound");
                const auto hops = Unsigned(params, "max_distance_from_capital", 0xffffffu);
                const auto constructor_id = Unsigned(params, "constructor_fleet_id", 0xfffffffeu);
                const auto science_id = Unsigned(params, "science_fleet_id", 0xfffffffeu);
                if ((params.contains("max_distance_from_capital") && !hops)
                    || (params.contains("constructor_fleet_id") && !constructor_id)
                    || (params.contains("science_fleet_id") && !science_id)
                    || (params.contains("only_unsurveyed") && !params.at("only_unsurveyed").is_boolean())
                    || params.size() != paging + params.contains("only_unsurveyed") + hops.has_value() + constructor_id.has_value() + science_id.has_value())
                    return StateReply(id, "invalid_request");
                data = space::QuerySystems(image, player->country_id, params.value("only_unsurveyed", false),
                    hops ? std::optional(static_cast<std::uint32_t>(*hops)) : std::nullopt, from, size,
                    Actions()[3] ? &outpost::Describe : nullptr,
                    static_cast<std::uint32_t>(constructor_id.value_or(engine::InvalidId)),static_cast<std::uint32_t>(only.value_or(engine::InvalidId)),detail,
                    detail&&navigation::Profile(image));
                if(only)system_restriction::Describe(image,player->country_id,static_cast<std::uint32_t>(*only),data,
                    m56::solo::held(player->country_id)&&!m56::solo::fault());
                if(science_id)fleet_native::SurveyChecks(image,player->country_id,
                    static_cast<std::uint32_t>(*science_id),data,only.has_value()&&detail);
                if(science_id&&detail)m56::effects::anomalyChecks(image,player->country_id,
                    static_cast<std::uint32_t>(*science_id),data,false);
            }
            if (!data.is_object()) return StateReply(id, "unavailable_action", Message("Space data unavailable"));
            data["event_cursor"] = updates.Cursor();
            return StateReply(id, "ok", std::move(data));
        }
        const bool spyRead=method=="get_diplomacy"&&params.contains("spy_networks")&&params.at("spy_networks")==true;
        const bool dipDetails=method=="get_diplomacy"&&params.contains("diplomatic_view");
        if(spyRead&&!ValidSpyRead(params))return StateReply(id,"invalid_request");
        const bool resolutionRead=method=="get_diplomacy"&&params.contains("resolutions");
        if(resolutionRead&&!ValidResolutionRead(params))return StateReply(id,"invalid_request");
        if(method=="get_diplomacy"||method=="get_government"||method=="get_situations"||method=="get_traditions"||method=="get_leaders"){
            for(const auto& [k,v]:params.items()){
                if(k=="offset"||k=="limit")continue;
                if(dipDetails){
                    if(k=="diplomatic_view"||k=="deal_id"||(k=="target_country_id"&&(params.at("diplomatic_view")=="intelligence"||params.at("diplomatic_view")=="pre_ftl"))||
                       ((k=="proposal_id"||k=="terms_offset")&&params.at("diplomatic_view")=="federation_votes")||
                       (k=="proposal_id"&&params.at("diplomatic_view")=="war_invitations"))continue;
                    return StateReply(id,"invalid_request");
                }
                if(method=="get_government"&&(params.contains("archive")||params.contains("civic_targets"))){
                    if(((k=="archive"&&(v==true||v=="vivarium"))||(k=="civic_targets"&&v==true))&&params.contains("archive")!=params.contains("civic_targets"))continue;
                    return StateReply(id,"invalid_request");
                }
                if(method=="get_government"&&(params.contains("discoveries")||params.contains("empire_choices"))){
                    if(params.contains("discoveries")?discoveries::ReadArgument(params,k,v):empire_choices::ReadArgument(params,k,v))continue;
                    return StateReply(id,"invalid_request");
                }
                if(spyRead)continue;
                if(resolutionRead)continue;
                if(method=="get_diplomacy"&&params.value("first_contacts",false)&&!params.contains("resolutions")&&
                   ((k=="first_contacts"&&v==true)||(k=="first_contact_id"&&Unsigned(params,k.c_str(),0xfffffffeu))||
                    (k=="check_choices"&&v.is_boolean())))continue;
                if(method=="get_leaders"&&((k=="leader_id"&&Unsigned(params,k.c_str(),0xfffffffeu))||
                   (k=="assignments"&&v==true&&params.contains("leader_id"))))continue;
                if(method=="get_government"&&relics::ReadArgument(params,k,v))continue;
                if(method=="get_government"&&council_agenda::ReadArgument(params,k,v))continue;
                if(method=="get_government"&&params.contains("civics")&&params.at("civics")==true&&
                   (k=="civics"||(k=="authorities"&&v==true)||((k=="civic_key"||k=="authority_key")&&v.is_string()&&v.get_ref<const std::string&>().size()<=256&&IsGameKey(v))||
                    ((k=="add_civics"||k=="remove_civics")&&v.is_array()&&v.size()<=empire_reforms::MaxCivics)))continue;
                if(method=="get_situations"&&params.contains("situation_id")){
                    if((k=="situation_id"&&Unsigned(params,"situation_id",0xfffffffeu))||(k=="check_choices"&&v.is_boolean())||
                       (k=="approach_offset"&&Unsigned(params,k.c_str(),0x100000u)))continue;
                    return StateReply(id,"invalid_request");
                }
                if(method=="get_situations"&&params.contains("event_chains")){
                    if(event_chains::ReadArgument(params,k,v))continue;
                    return StateReply(id,"invalid_request");
                }
                if(method=="get_situations"&&archaeology::ReadArgument(params,k,v))continue;
                if(method=="get_government"&&params.value("edicts",false)&&(((k=="active_only"||k=="available_only")&&v.is_boolean())||(k=="edicts"&&v==true)||(k=="edict_key"&&v.is_string()&&!v.get_ref<const std::string&>().empty()&&v.get_ref<const std::string&>().size()<=256)))continue;
                if(method=="get_government"&&(k=="policy_offset"||k=="option_offset")&&Unsigned(params,k.c_str(),0x100000u))continue;
                if(method=="get_government"&&!params.value("edicts",false)&&!params.value("relics",false)&&
                   (k=="group_key"||k=="option_key")&&IsGameKey(v))continue;
                if(method=="get_situations"&&((k=="approach_offset"&&Unsigned(params,k.c_str(),0x100000u))||
                    (k=="project_id"&&Unsigned(params,k.c_str(),0xfffffffeu))||(k=="projects"&&v==true)))continue;
                if(method=="get_traditions"&&k=="tradition_kind"&&(v=="tradition"||v=="ascension_perk"||v=="tree"))continue;
            if(method=="get_traditions"&&(k=="definition_key"||k=="tree_key")&&v.is_string()&&!v.get_ref<const std::string&>().empty()&&v.get_ref<const std::string&>().size()<=256)continue;
                if(((method=="get_traditions"&&(k=="available_only"||k=="prerequisite_only"||k=="native_detail"))||k=="check_choices")&&v.is_boolean())continue;
                return StateReply(id,"invalid_request");
            }
        }
        if (method == "get_status") {
            if(m56::yes(params,"attention")){
                if(!session||!player||session->multiplayer||request.at("session_id")!=session->id||
                   request.at("player_id")!=player->player_id||!players.BoundActorLive())return StateReply(id,"not_bound");
                Json args=params;
                args.erase("attention");
                data=notifications::Read(image,player->country_id,false,args);
                if(!players.BoundActorLive()||players.SampledLifecycle()!=players.Lifecycle())return StateReply(id,"session_changed");
                const auto outcome=data.value("status","unavailable_action");
                return StateReply(id,outcome,std::move(data));
            }
            const bool outliner=m56::yes(params,"outliner");
            const auto after=Unsigned(params,"after_revision",9007199254740991ULL);
            const bool l1=params.contains("level") && params.at("level")=="L1";
            if ((params.contains("diagnostics") && !params.at("diagnostics").is_boolean()) ||
                (params.contains("after_revision") && (!after || !l1)) ||
                params.size()!=l1+outliner+params.contains("diagnostics")+after.has_value())
                return StateReply(id,"invalid_request");
            if ((l1 || outliner || params.value("diagnostics",false)) && (request.at("session_id").is_null() ||
                request.at("player_id").is_null() || !players.BoundActorLive())) return StateReply(id,"not_bound");
            if (l1) {
                const auto c=player->country_id;
                const auto econ=QueryEconomyResearch(image,country,c,"get_economy",0,100,false);
                const auto buildings=construction::Dispatch("get_construction_control_state",Json::object());
                const auto policy=fleet_orders.Policy(c);
                Json forces=nullptr;
                if (const auto m=military::Observe(image,c)) {
                    forces={{"fleets",m->fleets.size()},{"ships",m->ships.size()},
                        {"engaged",m->combat_complete?Json(m->engaged.size()):Json(nullptr)},
                        {"hostile_systems",m->intel_complete?Json(m->hostile_systems.size()):Json(nullptr)},
                        {"threatened",m->combat_complete?Json(m->threatened_owned_systems.size()):Json(nullptr)}};
                }
                const auto offers=diplomatic_inbox::Available(image)?diplomatic_inbox::Read(image,c):Json(nullptr);
                const auto changes=after?journal.Changes(*after):Json(nullptr);
                data=digest::Build(econ,QueryResourceDeficits(image,country,c),
                    players.ResearchControl(),buildings.status=="ok"?buildings.data:Json(nullptr),
                    policy,forces,wars::Read(image,country,c),offers,order_metrics::Snapshot().at("session"),changes);
                data["control"]["writes_allowed"]=players.Authorizes(writer);
                const auto livePolicy=Identity(false);
                data["control"]["mode"]=livePolicy.at("mode");
                data["control"]["full_strategy"]=livePolicy.at("full_strategy");
                data["observed_event_cursor"]=updates.Cursor();
                data["mp_supported"]=false;
                if (!players.BoundActorLive()) return StateReply(id,"session_changed");
            }else data=ReadEmpireSummary(country);
            if(player&&session&&!session->multiplayer&&players.BoundActorLive()&&fleet_native::FrameReady(image)){
                const auto overview=ReadPlayerOverview(image,country,player->country_id,l1||outliner);
                if(overview.is_object())data.update(overview);
                else if(outliner)return StateReply(id,"unavailable_action",{{"reason","overview_scope_changed"}});
            }else if(outliner)return StateReply(id,"unavailable_action",{{"reason","overview_frame_unavailable"}});
            if(params.value("diagnostics",false)) {
                data["dll_orders"]=order_metrics::Snapshot();
                data["observed_event_cursor"]=updates.Cursor();
            }
        }
        else if(method=="get_galaxy"&&ChartRead(params)){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())return StateReply(id,"not_bound");
            data=QueryChart(image,player->country_id,params);
            if(!players.BoundActorLive()||players.SampledLifecycle()!=players.Lifecycle())return StateReply(id,"session_changed");
            const auto status=data.value("status","unavailable_action");
            data["event_cursor"]=updates.Cursor();
            return StateReply(id,status,std::move(data));
        }
        else if(method=="get_galaxy"&&HasSectorSelector(params)){
            if(!ValidSectorSelector(params))return StateReply(id,"invalid_request",{{"reason","sector_query_fields_mismatch"}});
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())return StateReply(id,"not_bound");
            data=ReadSectors(image,country,player->country_id,params,from,size);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
            if(!data.is_object())return StateReply(id,"unavailable_action",{{"reason","sector_roster_unavailable"}});
        }
        else if(method=="get_diplomacy"&&params.value("resolutions",false)){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())return StateReply(id,"not_bound");
            data=m56::effects::resolutionPage(image,player->country_id,params,true);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
        }
        else if(method=="get_species"&&params.contains("species_view")){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())return StateReply(id,"not_bound");
            const bool available=!session->multiplayer&&m56::solo::held(player->country_id)&&!m56::solo::fault();
            data=QuerySpeciesBrowser(image,country,player->country_id,params,from,size,available,available);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
        }
        else if(method=="get_species"&&params.contains("modification")&&params.at("modification")==true){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())return StateReply(id,"not_bound");
            data=QuerySpeciesModification(image,country,player->country_id,params,from,size);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
            if(data.is_object())DescribeTemplateActions(data,params,[&](std::string_view){
                return !session->multiplayer&&m56::solo::held(player->country_id)&&!m56::solo::fault();
            });
        }
        else if(method=="get_species"&&params.contains("rights")&&params.at("rights")==true){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())return StateReply(id,"not_bound");
            data=m56::effects::rightsPage(image,player->country_id,params);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
        }
        else if(method=="get_planets"&&params.contains("management")&&params.at("management")==true){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())return StateReply(id,"not_bound");
            if(terraforming::IsQuery(params)){
                data=terraforming::Read(image,player->country_id,params,from,size,true,true);
                if(data.contains("status")){
                    const auto status=data.at("status").get<std::string>();
                    return StateReply(id,status,std::move(data));
                }
            }else data=m56::effects::colonyPage(image,player->country_id,params);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
        }
        else if(dipDetails||spyRead){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())return StateReply(id,"not_bound");
            if(dipDetails)data=diplomatic_details::Read(image,country,player->country_id,params);
            else data=SpyRead(image,country,player->country_id,params);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
        }
        else if(method=="get_diplomacy"&&params.value("first_contacts",false))
            data=first_contact::Page(image,country,player->country_id,from,size,
                static_cast<std::uint32_t>(Unsigned(params,"first_contact_id",0xfffffffeu).value_or(engine::InvalidId)));
        else if(method=="get_government"&&params.contains("civics")&&params.at("civics")==true){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())return StateReply(id,"not_bound");
            data=QueryGovernment(image,country,player->country_id,method,from,size,params);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
            if(data.is_object()&&data.contains("check_scope"))
                data["submission_supported"]=!session->multiplayer&&m56::solo::held(player->country_id)&&!m56::solo::fault();
        }
        else if(method=="get_government"&&(params.contains("archive")||params.contains("civic_targets")||params.contains("discoveries")||params.contains("empire_choices")||params.value("agendas",false))){
            if(!player||!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())
                return StateReply(id,"not_bound");
            const auto c=player->country_id;
            const bool allowed=!session->multiplayer&&m56::solo::held(c)&&!m56::solo::fault();
            data=params.contains("archive")?field_orders::Archive(image,c,from,size,params.at("archive")=="vivarium"):
                params.contains("civic_targets")?civic::Details(image,c):
                params.contains("discoveries")?discoveries::Page(image,c,params,from,size,allowed):
                params.contains("empire_choices")?empire_choices::Page(image,c,params,from,size,allowed):
                council_agenda::Page(image,c,params,from,size,allowed);
            if(!players.BoundActorLive()||!player||player->country_id!=c)return StateReply(id,"session_changed");
            if(!data.is_object()||data.value("available",true)==false)
                return StateReply(id,"unavailable_action",data.is_object()?std::move(data):Message("Government choices unavailable"));
        }
        else if(method=="get_government"&&params.value("relics",false)){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())return StateReply(id,"not_bound");
            data=relics::Read(image,player->country_id,params,from,size,true);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
            if(!data.is_object())return StateReply(id,"unavailable_action",{{"reason","relic_roster_unavailable"}});
        }
        else if(method=="get_government"&&params.value("edicts",false)){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())return StateReply(id,"not_bound");
            data=m56::effects::edictPage(image,player->country_id,params);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
        }
        else if(method=="get_economy"&&params.contains("breakdown")&&params.at("breakdown")==true){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())return StateReply(id,"not_bound");
            data=m56::effects::budgetPage(image,player->country_id,params);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
        }
        else if(method=="get_economy"&&params.contains("market")&&params.at("market")==true){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())return StateReply(id,"not_bound");
            auto query=params;query.erase("market");
            data=m56::effects::marketPage(image,player->country_id,query);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
        }
        else if(method=="get_planets"||method=="get_colonies"){
            if(!ValidColonyRead(params))return StateReply(id,"invalid_request",{{"reason","colony_selector_mismatch"}});
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
            data=ReadColonyRoster(image,country,player->country_id,params,from,size);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
        }
        else if(method=="get_research"&&params.contains("research_view")){
            if(!ValidResearchLedger(params))return StateReply(id,"invalid_request");
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())
                return StateReply(id,"not_bound");
            data=ResearchLedger(image,country,player->country_id,params,from,size);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
        }
        else data = QueryEconomyResearch(image, country, player->country_id, method, from, size);
        if(method=="get_research")DescribeResearchCancellation(data,players.ResearchControl(),false,
            !session->multiplayer&&picker_ready&&construction_hooks::Available()&&players.ResearchCancellationAvailable());
        if ((method == "get_planets" || method=="get_colonies") && data.is_object()&&!params.value("management",false)) {
            if (method=="get_colonies") {
                data["colonies"]=std::move(data.at("planets"));
                data.erase("planets");
            }
            for (const auto& problem : data.at("target_diagnostics")) LogColonyIssue(method, problem);
            if (!data.at("colonies_readable").get<bool>()) return StateReply(id, "unavailable_action", std::move(data));
        }
        if(data.is_null()&&method=="get_situations"&&params.contains("situation_id")){
            if(from)return StateReply(id,"invalid_request");
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())
                return StateReply(id,"not_bound");
            data=situation_log::Exact(image,player->country_id,params.at("situation_id").get<std::uint32_t>());
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
        }
        else if(data.is_null()&&method=="get_situations"&&params.value("event_chains",false)){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())
                return StateReply(id,"not_bound");
            const auto c=player->country_id;
            const bool allowed=session&&!session->multiplayer&&m56::solo::held(c)&&!m56::solo::fault();
            data=event_chains::Page(image,c,params,from,size,allowed);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
        }
        else if(data.is_null()&&method=="get_situations"&&(params.value("archaeological_sites",false)||params.value("astral_rifts",false))){
            if(!players.BoundActorLive()||request.at("session_id").is_null()||request.at("player_id").is_null())
                return StateReply(id,"not_bound");
            data=archaeology::Page(image,player->country_id,params,from,size,true);
            operations.linkSiteChoices(data,player->player_id,player->order_scope,false);
            if(!players.BoundActorLive())return StateReply(id,"session_changed");
            if(!data.is_object())return StateReply(id,"unavailable_action",{{"reason","archaeological_site_roster_unavailable"}});
        }
        else if(data.is_null()&&method=="get_situations")
            data=QueryWorld(image,country,player->country_id,method,from,size,params.value("projects",false),
                static_cast<std::uint32_t>(Unsigned(params,"project_id",0xfffffffeu).value_or(engine::InvalidId)),
                params.value("check_choices",false));
        else if (data.is_null()) data = QueryWorld(image, country, player->country_id, method, from, size);
        if((method=="get_situations"||method=="get_events")&&players.BoundActorLive())
            operations.linkProjects(data,player->player_id,player->order_scope,false);
        if (data.is_null()) data = QueryGovernment(image, country, player->country_id, method, from, size,params);
        // Reuse the same bound-country candidate views in SP. These are
        // discovery records only. The native command still checks legality.
        if ((method=="get_leaders"&&!params.contains("leader_id")) || method=="get_traditions" || method=="get_situations"&&!params.contains("event_chains")&&!params.value("archaeological_sites",false))
            DescribePairedChoices(image,country,player->country_id,method,from,size,data,params);
        if((method=="get_government"||method=="get_leaders"||method=="get_situations"||
            method=="get_diplomacy"&&params.value("first_contacts",false))&&params.value("check_choices",false)&&!params.value("edicts",false)&&
            !params.contains("event_chains")&&!params.contains("discoveries")&&!params.contains("empire_choices"))
            m56::effects::civicChoices(image,player->country_id,method,data);
        if(method=="get_diplomacy"&&!dipDetails&&!spyRead&&!params.value("resolutions",false)&&!params.value("first_contacts",false)&&data.is_object())data["agenda"]=m56::effects::agenda(image,player->country_id,true);
        if (data.is_null()) return StateReply(id, "unavailable_action", Message("Engine data unavailable for this context"));
        if (method == "get_research"&&!params.contains("research_view")) {
            auto event = players.ResearchReadback(data);
            LogResearch(event);
        }
        return StateReply(id, "ok", std::move(data));
    }

    PlayerManager players;
    std::string consumer;
    m56::Operations operations;
    m56::Settlement settlements;
    m56::Treaties treaties;
    GameClock game_clock;
    BattleWatch battle;
    armies::Watch army_watch;
    notifications::Tracker attention_watch;
    force_orders::Watch force_watch;
    starbase::Watch station_watch;
    projects::Watch project_watch;
    empire_reforms::Watch species_watch;
    projects::CollectWatch collect_watch;
    navigation::Watch navigation_watch;
    terraforming::Watch terraform_watch;
    special_native::upgrade::Watch mega_upgrade_watch;
    embark::garrison::Watch garrison_watch;
    archaeology::Watch archaeology_watch;
    spy_event::Watch spy_watch;
    recruit::Orders recruitment;
    std::set<std::pair<std::uint32_t,std::uint32_t>> uncertain_landings;
    std::string embark_session;
    std::set<std::pair<std::uint32_t,std::uint32_t>> uncertain_embarks;
    managed_events::Watch event_watch;
    designs::Watch design_watch;
    design_commit::Ledger design_ledger;
    reinforcement::Tracker reinforcement_tracker;
    diplomatic_inbox::Tracker inbox_tracker;
    fleets::Control fleet_orders;
    StateJournal journal;
    UpdateJournal updates;
    std::mutex construction_publication;
    std::mutex daily_logs_mutex;
    std::vector<Json> daily_logs;
    std::counting_semaphore<4> wait_slots{4};
    std::string journal_session;
    std::string journal_player;
    Json last_open_events;
    std::chrono::steady_clock::time_point next_sample{};
    bool fleet_sample_pending{};
    std::unique_ptr<void, CloseEvent> accepting, suspended;
    std::atomic_bool published_{false};
    std::unique_ptr<void,CloseEvent> bootstrapProcess;
    std::chrono::steady_clock::time_point nextBootstrap{};
    std::string bootstrapRole;
    std::uint64_t bootstrapGeneration{};
    bool bootstrapDone{},bootstrapPublished{},bootstrapStale{};
    std::uintptr_t hostMenuAddress{};
    std::uint64_t hostMenuLifecycle{},hostMenuSequence{};
    std::string hostMenuScope,hostTransition;
    host_session::PausedOpening hostOpening;
    host_session::Advance hostAdvance;
    std::map<std::string,std::pair<Json,Json>> hostOperations;
    std::atomic_bool multiplayer_seen{false};
};

std::atomic<Runtime*> live_runtime{nullptr};
std::atomic<HANDLE> stop_event{nullptr};

bool FleetLocked(std::uint32_t country, std::uint32_t fleet) noexcept {
    if (auto runtime = live_runtime.load()) return runtime->FleetLocked(country, fleet);
    return false;
}

bool FleetGuard(std::uint32_t country, std::uint32_t object, fleet_native::AiAction action) noexcept {
    if (auto runtime = live_runtime.load()) return runtime->FleetGuard(country, object, action);
    return false;
}

void OnFrame() noexcept {
    if (auto runtime = live_runtime.load()) {
        try {
            runtime->OnFrame();
        } catch (const std::exception& error) {
            static std::atomic_flag reported=ATOMIC_FLAG_INIT;
            if(runtime->settings.log_enabled&&!reported.test_and_set())Log(runtime->settings,error.what());
            OutputDebugStringA(error.what());
        }
    }
}

void OnSessionChanged() noexcept {
    if (auto runtime = live_runtime.load()) runtime->OnSessionChanged();
}

void OnLogicDay(std::uintptr_t) noexcept {
    if (auto runtime = live_runtime.load()) {
        try {
            runtime->OnLogicDay();
        } catch (...) {
            OutputDebugStringA("Stellaris AI Player daily control callback failed");
        }
    }
}

std::uintptr_t OnResearchChoice(std::uintptr_t status, std::uint8_t area, std::uintptr_t original) noexcept {
    if (const auto runtime = live_runtime.load()) {
        try {
            return runtime->OnResearchChoice(status, area, original);
        } catch (...) {
            OutputDebugStringA("Stellaris AI Player research callback failed");
        }
    }
    return original;
}

// Opt-in Host diagnostic. Consume a build-specific marker before normal
// initialization. There is no command pipe, pairing, or control mask here.
// All game reads are in the profiled callbacks. This thread samples counters.
bool ObserveP04Once(const std::filesystem::path& directory,HANDLE stop){
    const auto request=directory/L"P04-Observe.once";
    const auto attr=GetFileAttributesW(request.c_str());
    if(attr==INVALID_FILE_ATTRIBUTES)return false;
    if(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))return true;
    {
        std::ifstream input(request,std::ios::binary);
        std::string build;std::getline(input,build);
        if(build!=m56::Build)return true;
    }
    const auto logs=directory/L"logs";
    std::filesystem::create_directories(logs);
    if(GetFileAttributesW(logs.c_str())&FILE_ATTRIBUTE_REPARSE_POINT)return true;
    const auto label=L"p04-observe-"+std::to_wstring(GetCurrentProcessId())+L"-"+std::to_wstring(GetTickCount64());
    if(!MoveFileW(request.c_str(),(logs/(label+L".used")).c_str()))return true;
    const auto image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    const bool supported=MatchesBuild(image);
    const auto mh=supported?MH_Initialize():MH_ERROR_UNSUPPORTED_FUNCTION;
    const bool installed=(mh==MH_OK||mh==MH_ERROR_ALREADY_INITIALIZED)&&m56::strategy::observe(image);
    const auto file=logs/(label+L".json"),temp=logs/(label+L".tmp");
    Json previous=nullptr;
    do{
        Json sample={{"build",m56::Build},{"host_solo_observation",true},{"game_profile",supported},
            {"observers_installed",installed},{"command_pipe",false},{"control_requested",false},
            {"runtime_verified",false},{"observations",m56::strategy::observations()}};
        if(sample!=previous){
            std::ofstream out(temp,std::ios::binary|std::ios::trunc);
            out<<sample.dump(2);out.close();
            if(out.good()&&m56::commitSnapshot(temp,file))previous=sample;
        }
    }while(installed&&WaitForSingleObject(stop,1000)==WAIT_TIMEOUT);
    m56::strategy::remove();
    return true;
}

DWORD WINAPI Initialize(LPVOID argument) noexcept {
    auto module = static_cast<HMODULE>(argument);
    const auto selected=m51::observer::mode(module);
    if(selected==m51::observer::Mode::disabled) return 1;
    // The legacy marker requests extra tracing, never exclusivity.
    const HANDLE stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (!stop) return 1;
    stop_event.store(stop);
    Runtime* runtime = nullptr;
    try {
        // Stay resident so callbacks and a blocked pipe cannot outlive the DLL's code.
        HMODULE pinned = nullptr;
        if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN,
                                reinterpret_cast<LPCWSTR>(module), &pinned)) {
            throw std::runtime_error("Cannot pin plugin module for game lifetime");
        }
        auto settings = ReadSettings(module);
        const bool unified=std::filesystem::is_regular_file(settings.directory/L"unified.json");
        bool pairedAsPeer=false;
        if(unified){
            std::ifstream meta(settings.directory/L"unified.json");
            const auto release=Json::parse(meta);
            if(release.at("build_id")!=m56::Build||release.at("protocol_version")!=wire::version)
                throw std::runtime_error("Unified package mismatch");
            settings.mode=Mode::automatic;
            // The pairing is only a transport expectation. A real native
            // frame must match it before the P0 observer can qualify.
            if(std::ifstream input(settings.directory/L"m56-run.json");input){
                const auto pair=Json::parse(input,nullptr,false);
                pairedAsPeer=pair.is_object()&&pair.contains("role")&&pair.at("role")=="Peer";
            }
        }else if(std::ifstream f(settings.directory/L"candidate.json");f){
            auto release=Json::parse(f);
            if(release.at("build_id")!=m56::Build||release.at("protocol_version")!=wire::version)
                throw std::runtime_error("Candidate metadata mismatch");
            if(release.at("role")=="Peer")settings.mode=Mode::peer;
            else if(release.at("role")=="Host")settings.mode=Mode::host;
            else throw std::runtime_error("Unknown candidate role");
        }
        const bool peer=settings.mode==Mode::peer;
        if(settings.mode==Mode::host&&ObserveP04Once(settings.directory,stop)){
            stop_event.store(nullptr);CloseHandle(stop);return 0;
        }
        const bool paired=m56::start(settings.directory,peer||pairedAsPeer);
        if(paired&&m56::p0Round())m56::automatic::watchLegacy(settings.directory);
        const bool platform=unified&&!paired;
        const bool trace=platform||paired||selected==m51::observer::Mode::observe;
        const bool ready=trace&&MatchesBuild(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)))&&m51::observer::preflight();
        if (peer) {
            const bool ok=ready && m51::observer::init(argument,false,paired)==0;
            if(ok&&paired)m56::observerDiagnostics(&m51::observer::stats);
            if(paired){
                const bool sessionReady=m56::session::install(ok);
                if(sessionReady&&m56::p0Round()){
                    auto image=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
                    const auto hook=PrepareResearchPickerHook(image,[]() noexcept ->std::uint64_t{return 0;});
                    const bool picker=hook.target&&MH_CreateHook(hook.target,hook.detour,hook.original)==MH_OK&&
                        MH_EnableHook(hook.target)==MH_OK;
                    const bool build=construction_hooks::Install(image,&OnLogicDay);
                    projects::InstallCollectReadback(image);
                    archaeology::InstallReadback(image);
                    navigation::InstallReadback(image);
                    // A dedicated peer has no Runtime or command pipe. It still
                    // needs the same passive witnesses before profile publication.
                    fleets::InstallSurveyReadback(image);
                    fleet_move::Install(image);
                    m56::effects::installAnomalyReadback(image);
                    special_native::upgrade::InstallObservers(image);
                    colonization::landing::Install(image);
                    fleet_attack::InstallObservers(image);
                    invasion::InstallObservers(image);
                    starbase::installation::Install(image);
                    if(build&&picker)m56::strategy::install(image);
                    Log(settings,m56::strategy::status().dump());
                    m56::p0::install(image,false,build,picker);
                }
                Log(settings,sessionReady?"Peer native session installed":"Peer native session unavailable");
                Log(settings,m56::session::report().at("session_diagnostic").dump());
            }
            Log(settings,ok?"Peer observer ready, no command pipe":"Peer observer inactive: check pairing / native profile");
            if(!ok)m56::trace("observer_unavailable",Json::object());
            stop_event.store(nullptr);
            CloseHandle(stop);
            return 0;
        }
        runtime = new Runtime(std::move(settings), reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)));
        live_runtime.store(runtime);
        if (runtime->supported) {
            runtime->hooks_ready = StartEngineHooks(runtime->image, &OnFrame, &OnSessionChanged, runtime->picker_ready);
            if(runtime->hooks_ready&&(unified||settings.mode==Mode::automatic))
                m56::session::install(true); // Read-only discovery even without pairing.
            if (runtime->hooks_ready) Log(runtime->settings,designs::InstallHistory(runtime->image)?"M56 design lineage ready":"M56 design lineage unavailable");
            if (runtime->picker_ready) SetResearchChoiceCallback(&OnResearchChoice);
            if (runtime->hooks_ready) Log(runtime->settings, construction_hooks::Install(runtime->image, &OnLogicDay)
                ? "M3.2 Final construction hooks ready (next_day)" : "M3.2 Final construction hooks unavailable");
            if (runtime->hooks_ready) Log(runtime->settings, fleet_native::Install(runtime->image, &FleetLocked,
                    &FleetGuard, &outpost::Execute)
                ? "M4.1c fleet commands and AI guard ready" : "M4.1c fleet command profile or guard unavailable");
            if (runtime->hooks_ready) Log(runtime->settings, fleets::InstallSurveyReadback(runtime->image)
                ? "Native survey order readback ready" : "Native survey order readback unavailable");
            if (runtime->hooks_ready) Log(runtime->settings, host_session::InstallPresetHandoff(runtime->image)
                ? "Native preset selection ready" : "Native preset selection unavailable "+host_session::PresetHandoffDiagnostic());
            if (runtime->hooks_ready){
                fleet_native::SetEventPost(&managed_events::OnPost);
                Log(runtime->settings,managed_events::Install(runtime->image)?"M56 primary arbitration ready":"M56 primary arbitration unavailable");
                special_native::upgrade::InstallObservers(runtime->image);
                colonization::landing::Install(runtime->image);
                fleet_attack::InstallObservers(runtime->image);
                invasion::InstallObservers(runtime->image);
                fleet_move::Install(runtime->image);
                m56::effects::installAnomalyReadback(runtime->image);
                starbase::installation::Install(runtime->image);
                Log(runtime->settings,projects::InstallCollectReadback(runtime->image)?"Fleet project readback ready":"Fleet project readback unavailable");
                Log(runtime->settings,archaeology::InstallReadback(runtime->image)?"Excavation readback ready":"Excavation readback unavailable");
                Log(runtime->settings,navigation::InstallReadback(runtime->image)?"Navigation readback ready":"Navigation readback unavailable");
                Log(runtime->settings,m56::Treaties::Install(runtime->image)?"M56 diplomatic observer ready":"M56 diplomatic observer unavailable");
            }
            if (runtime->hooks_ready) Log(runtime->settings, fleet_native::OutpostAvailable() && outpost::Available(runtime->image)
                ? "M4.1c outpost profile ready" : "M4.1c outpost profile unavailable");
            if (runtime->hooks_ready) Log(runtime->settings,recruit::Install(runtime->image)
                ? "M5.6 recruitment observer ready":"M5.6 recruitment unavailable");
            if (runtime->hooks_ready) Log(runtime->settings, colonizer_build::Install(runtime->image)
                ? "M4.1c colony ship delivery observer ready" : "M4.1c colony ship delivery observer unavailable");
            if (runtime->hooks_ready) Log(runtime->settings, fleet_native::ColonizationAvailable() && colonization::Available(runtime->image)
                ? "M4.1c colony command profile ready" : "M4.1c colony command profile unavailable");
        }
        if(trace){
            if(platform&&ready&&runtime->hooks_ready)
                m56::automatic::enable(runtime->settings.directory,construction_hooks::Available(),runtime->picker_ready);
            const bool ok=ready&&runtime->hooks_ready&&m51::observer::init(argument,true,paired||platform)==0;
            if(platform&&!ok)m56::automatic::stop();
            if(ok&&paired)m56::observerDiagnostics(&m51::observer::stats);
            if(paired){
                const bool sessionReady=m56::session::install(ok);
                if(sessionReady&&m56::p0Round()){
                    if(construction_hooks::Available()&&runtime->picker_ready)m56::strategy::install(runtime->image);
                    Log(runtime->settings,m56::strategy::status().dump());
                    m56::p0::install(runtime->image,!pairedAsPeer,construction_hooks::Available(),runtime->picker_ready);
                    if(unified){
                        const auto exe=runtime->settings.directory/L"exchange"/L"Exchange.exe";
                        const DWORD attr=GetFileAttributesW(exe.c_str());
                        if(attr!=INVALID_FILE_ATTRIBUTES&&!(attr&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT))){
                            std::wstring cmd=L"\""+exe.wstring()+L"\" run --unified "+
                                (pairedAsPeer?L"Peer":L"Host")+L" --parent "+std::to_wstring(GetCurrentProcessId());
                            STARTUPINFOW si{};si.cb=sizeof(si);PROCESS_INFORMATION process{};
                            if(CreateProcessW(exe.c_str(),cmd.data(),nullptr,nullptr,FALSE,CREATE_NO_WINDOW,
                                nullptr,exe.parent_path().c_str(),&si,&process)){
                                CloseHandle(process.hThread);CloseHandle(process.hProcess);
                            }else Log(runtime->settings,"Exchange unavailable, use 4-Run for this round");
                        }
                    }
                }
                Log(runtime->settings,sessionReady?"Host native session installed":"Host native session unavailable");
                Log(runtime->settings,m56::session::report().at("session_diagnostic").dump());
            }
            Log(runtime->settings,ok?"Concurrent native evidence ready":"Native observer unavailable, command pipe independent");
            if(!ok)m56::trace("observer_unavailable",Json::object());
        }
        // Also install the passive common producer hook without a pairing or capture.
        // No strategy state changes until an explicit bound single-player order.
        if(runtime->picker_ready&&construction_hooks::Available()&&!m56::strategy::available())
            m56::strategy::install(runtime->image);
        Log(runtime->settings, runtime->picker_ready ? "Single-player research picker ready" :
            runtime->hooks_ready ? "Research picker unavailable; frame and session hooks active" : "Engine hooks unavailable");
        runtime->RunPipe(stop);
    } catch (const std::exception& error) {
        if (runtime) Log(runtime->settings, error.what());
        else OutputDebugStringA(error.what());
    }
    m56::automatic::stop();
    m56::session::remove();
    SetResearchChoiceCallback(nullptr);
    recruit::Remove();
    colonizer_build::Remove();
    special_native::upgrade::DisableObservers();
    colonization::landing::Disable();
    starbase::installation::Disable();
    fleet_attack::DisableObservers();
    invasion::DisableObservers();
    fleet_move::Disable();
    fleets::DisableSurveyReadback();
    m56::effects::disableAnomalyReadback();
    projects::RemoveCollectReadback();
    archaeology::RemoveReadback();
    navigation::RemoveReadback();
    managed_events::Revoke();
    managed_events::Remove();m56::Treaties::Remove();
    fleet_native::SetEventPost(nullptr);
    fleet_native::Remove();
    m56::strategy::remove();
    construction_hooks::Remove();
    DeactivateEngineCallbacks();
    live_runtime.store(nullptr);
    if (runtime) {
        runtime->queue.Stop();
        runtime->space_queue.Stop();
    }
    m56::shutdown(1500);
    stop_event.store(nullptr);
    CloseHandle(stop);
    return 0;
}

} // namespace
} // namespace ai_player

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        const HANDLE worker = CreateThread(nullptr, 0, &ai_player::Initialize, instance, 0, nullptr);
        if (!worker) return FALSE;
        CloseHandle(worker);
    } else if (reason == DLL_PROCESS_DETACH) {
        ai_player::m56::signalStop();
        if (const HANDLE stop = ai_player::stop_event.load()) SetEvent(stop);
    }
    return TRUE;
}
