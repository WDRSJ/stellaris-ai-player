#pragma once
#include <cstdint>
#include <optional>
#include <set>
#include <vector>
#include <nlohmann/json.hpp>
#include "core/territory_watch.hpp"
#include "domains/wars.hpp"

namespace ai_player {
// Only complete observations advance a baseline. Binding to an ongoing war
// must not produce a synthetic declaration or reveal unknown targets.
class BattleWatch {
    using Id=std::uint32_t;
    using Json=nlohmann::json;
    using Seen=std::optional<std::set<Id>>;
    Seen wars_,engaged_,hostile_,threatened_;
    TerritoryWatch territory_;
    Id last_day_{};
    Id last_country_{engine::InvalidId};
    static void Edges(Seen& previous,const std::vector<Id>& ids,const char* name,const char* field,
                      const std::string& date,Json& out) {
        std::set<Id> next(ids.begin(),ids.end());
        if (previous) for (Id id:next) if (!previous->contains(id))
            out.push_back({{"event",name},{field,id},{"urgent",true},{"game_date",date}});
        previous=std::move(next);
    }
public:
    std::optional<bool> war;
    void Sample(std::uintptr_t base,Id country,Id day,const std::string& date,Json& out) {
        if (country!=last_country_ || day<last_day_) *this={};
        last_country_=country;
        const auto actor=diplomacy::relations::Country(base,country);
        if (!actor) { war.reset(); return; }
        const auto page=wars::Read(base,actor,country);
        Wars(page,day,date,out,base);
        territory_.Sample(base,country,page,date,out);
    }
    void Wars(const Json& page,Id day,const std::string& date,Json& out,std::uintptr_t base=0) {
        if (day<last_day_) *this={};
        war.reset();
        if (!page.value("wars_available",false) || !page.at("at_war").is_boolean()) return;
        war=page.at("at_war").get<bool>();
        std::set<Id> next;
        for (const auto& w:page.at("wars")) {
            const auto id=w.at("war_id").get<Id>();
            if (!next.insert(id).second || !wars_ || wars_->contains(id)) continue;
            const bool started=w.contains("start_day") && w.at("start_day").is_number_integer() &&
                w.at("start_day")>=last_day_ && w.at("start_day")<=day;
            out.push_back({{"event",started?"war_declared":"war_joined"},{"war_id",id},{"urgent",true},{"game_date",date},
                {"our_side",w.value("our_side","unknown")},{"start_day",w.contains("start_day")?w.at("start_day"):Json(nullptr)},
                {"our_principal",w.contains("our_principal")?w.at("our_principal"):Json(nullptr)},
                {"peace_query",w.contains("peace_query")?w.at("peace_query"):Json(nullptr)}});
            if(started&&w.value("our_side","")=="attacker"){
                for(auto key:{"attackers","attacker_war_goal"})if(w.contains(key))out.back()[key]=w.at(key);
            }
        }
        if (wars_) for (Id id:*wars_) if (!next.contains(id)) {
            // Leaving an alliance or an invalidated war reference does not
            // prove the entire war has ended. Never infer a peace treaty.
            const auto w=engine::Resolve(base,sdk::db::CWar,sdk::rt::CWar_id,id);
            std::uint8_t end{};
            const bool ended=w && engine::Read(w+sdk::ent::CWar::end,end) && end==1;
            out.push_back({{"event",ended?"war_ended":"war_participation_ended"},{"war_id",id},
                {"war_end_confirmed",ended},{"urgent",true},{"game_date",date}});
        }
        wars_=std::move(next);
        last_day_=day;
    }
    template<class T> void Combat(const T& view,const std::string& date,Json& out) {
        if (view.combat_complete) Edges(engaged_,view.engaged,"fleet_engaged","fleet_id",date,out);
        if (view.intel_complete) {
            Edges(hostile_,view.hostile_systems,"hostile_detected","system_id",date,out);
        }
        if (view.combat_complete) {
            Edges(threatened_,view.threatened_owned_systems,"system_under_attack","system_id",date,out);
        }
    }
};
}
