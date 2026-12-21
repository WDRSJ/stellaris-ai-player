#pragma once
#include <nlohmann/json.hpp>
#include <set>
#include <string>

namespace ai_player::digest {
using J=nlohmann::json;
inline J Field(const J& obj,const char* k) {
    if (!obj.contains(k)) return nullptr;
    const auto& v=obj.at(k);
    if (v.is_string() && v.get_ref<const std::string&>().size()>160) return nullptr;
    return v;
}
inline J Delta(const J& journal) {
    if (!journal.is_object()) return nullptr;
    std::set<std::string> domains;
    for(const auto& update:journal.at("updates"))
        for (const auto& op:update.at("patch")) {
            const auto& path=op.at("path").get_ref<const std::string&>();
            if (path.empty()) { domains.insert("snapshot");continue; }
            domains.insert(path.substr(1,path.find('/',1)-1));
        }
    return {{"needs_full_snapshot",journal.at("needs_full_snapshot")},{"changed",domains}};
}
inline J Build(const J& eco,const J& deficits,const J& areas,const J& construction,const J& policy,const J& military,
               const J& wars,const J& inbox,const J& orders,const J& changes) {
    J balances=J::object(),research=J::object(),holds=J::array(),idle=J::array();
    if(eco.contains("resources")) for(const auto& row:eco.at("resources")) {
        const auto k=row.value("resource_key","");
        if(k=="energy" || k=="minerals" || k=="food" || k=="alloys" || k=="consumer_goods" ||
           k=="unity" || k=="influence" || k=="physics_research" || k=="society_research" || k=="engineering_research")
            balances[k]=J::array({Field(row,"stockpile"),Field(row,"monthly_net")});
    }
    J shortages=nullptr;
    if(deficits.is_array()) {
        J resources=J::object();
        for(const auto& row:deficits) {
            if(resources.size()==8) break;
            resources[row.at("resource_key").get_ref<const std::string&>()]=
                J::array({Field(row,"stockpile"),Field(row,"monthly_net")});
        }
        shortages={{"count",deficits.size()},{"stockpile_and_monthly_net",std::move(resources)}};
    }
    for(auto key:{"physics","society","engineering"}) {
        if(!areas.contains(key)) { research[key]=nullptr;continue; }
        const auto& a=areas.at(key);
        research[key]={{"state",Field(a,"slot_state")},{"tech",Field(a,"current_tech_key")},
            {"mode",Field(a,"control_mode")},{"pending",Field(a,"pending_tech_key")}};
        if(Field(a,"slot_state")=="idle") idle.push_back(key);
    }
    for(auto k:{"expansion_hold","exploration_hold","colonization_hold","colonizer_build_hold","special_expansion_hold",
                "military","diplomacy","ship_construction","event_resolution","army_transport","army_combat","army_recruitment"})
        if(Field(policy,k)==true) holds.push_back(k);
    J buildings=nullptr;
    if (construction.contains("planets")) {
        size_t pending{},active{},unconfirmed{},manual{};
        for (const auto& p:construction.at("planets")) {
            pending+=p.at("pending").size(); active+=p.at("active_orders").size();
            unconfirmed+=p.at("unconfirmed_orders").size();
            manual+=p.at("mode")=="manual_hold" && p.at("owned")==true;
        }
        buildings={{"mode",Field(construction,"mode")},{"manual_colonies",manual},{"active",active},{"pending",pending},
            {"unconfirmed",unconfirmed},{"roster_complete",Field(construction,"colonies_readable")}};
    }
    return {{"level","L1"},{"delta",Delta(changes)},{"economy",{{"population",Field(eco,"population")},
        {"size",Field(eco,"empire_size")},{"stockpile_and_monthly_net",std::move(balances)},
        {"shortages",std::move(shortages)},{"starbase_capacity",Field(eco,"starbase_capacity")},
        {"naval_capacity_used",Field(eco,"naval_capacity_used")},{"naval_capacity",Field(eco,"naval_capacity")}}},
        {"research",std::move(research)},{"idle_areas",std::move(idle)},{"construction",buildings},
        {"expansion",{{"colonies",Field(eco,"owned_colony_count")},{"planet_watches",Field(policy,"passive_planet_watch_count")},
            {"ship_builds",Field(policy,"passive_ship_build_count")}}},
        {"military",military},{"diplomacy",{{"at_war",Field(wars,"at_war")},
            {"wars",Field(wars,"wars_available")==true?J(wars.at("wars").size()):J(nullptr)},
            {"offers",Field(inbox,"readback_complete")==true?J(inbox.at("offers").size()):J(nullptr)}}},
        {"orders",orders},{"control",{{"managed_domains",holds},{"tracked_fleets",Field(policy,"active_fleet_count")},
            {"fleet_overrides",policy.contains("fleet_assignments")?J(policy.at("fleet_assignments").size()):J(nullptr)}}}};
}
}
