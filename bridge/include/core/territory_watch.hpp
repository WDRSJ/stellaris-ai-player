#pragma once
#include "domains/colony_resolver.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/space.hpp"
#include <map>
#include <set>

namespace ai_player {
// Only compare full, typed native references. A missing queue, a ship colony
// or a synthetic MCP planet alias is not evidence of territorial loss.
class TerritoryWatch {
    using Id=std::uint32_t;
    using Address=std::uintptr_t;
    using Json=nlohmann::json;
    struct Record {
        Id planet{},system{engine::InvalidId},controller{engine::InvalidId};
        std::optional<bool> occupied;
    };
    using Roster=std::map<Id,Record>;
    std::optional<Roster> previous_;
    static Id FormerOwner(Address base,Id self,Id colony,const Record& rec) {
        // The old binding authorizes no foreign colony query. Only inspect
        // the same planet's public owner after a fresh survey/visibility check.
        if (rec.system==engine::InvalidId) return engine::InvalidId;
        const auto view=space::ReadSurveyState(base,self,rec.system);
        if (!view.readable || !view.known || !view.survey_readable || !view.surveyed ||
            view.country_id!=self || view.system_id!=rec.system) return engine::InvalidId;
        const auto p=engine::Resolve(base,sdk::db::CPlanet,sdk::rt::CPlanet_id,rec.planet);
        Id linked{},location{},owner{};
        using namespace sdk::ent;
        if (!p || !engine::Read(p+CPlanet::coordinate+CCelestialCoordinate::origin,location) ||
            location!=rec.system || !engine::Read(p+CPlanet::colony,linked) || linked!=colony ||
            !engine::Read(p+CPlanet::owner,owner) || !diplomacy::Known(base,self,owner)) return engine::InvalidId;
        return owner;
    }
public:
    void Sample(Address base,Id self,const Json& wars,const std::string& date,Json& out) {
        const auto owned=construction::OwnedColonies(base,self);
        if (!owned.readable) return;
        std::set<Id> enemies;
        if (wars.value("wars_available",false)) for (const auto& w:wars.at("wars"))
            for (const auto& other:w.at(w.at("our_side")=="attacker"?"defenders":"attackers"))
                enemies.insert(other.get<Id>());
        using namespace sdk::ent;
        Roster next;
        for (const auto& item:owned.entries) {
            if (!item.reason.empty()) return; // preserve last complete baseline
            const auto& p=item.target;
            if (!p.planet) continue;
            Id owner{},controller{};
            if (!engine::Read(p.planet+CPlanet::owner,owner) || owner!=self) return;
            auto& r=next[p.colony_id];
            r.planet=p.carrier_id;
            engine::Read(p.planet+CPlanet::coordinate+CCelestialCoordinate::origin,r.system);
            if (!engine::Read(p.planet+CPlanet::controller,controller)) continue;
            if (controller==self) {
                r.controller=self;
                r.occupied=false;
            } else if (diplomacy::Known(base,self,controller)) {
                r.controller=controller;
                if (enemies.contains(controller)) r.occupied=true;
            }
        }
        if (previous_) {
            for (const auto& [id,old]:*previous_) {
                auto found=next.find(id);
                if (found==next.end()) {
                    const auto owner=FormerOwner(base,self,id,old);
                    const bool changed=owner!=engine::InvalidId;
                    out.push_back({{"event",changed?"colony_ownership_changed":"colony_roster_removed"},
                        {"colony_id",id},{"planet_id",old.planet},{"previous_owner_country_id",self},
                        {"owner_country_id",changed?Json(owner):Json(nullptr)},{"occupied",nullptr},
                        {"urgent",true},{"game_date",date}});
                    continue;
                }
                auto& r=found->second;
                if (old.planet!=r.planet) continue;
                // Gaps preserve the last *internal* comparison sample. Do not
                // disclose a previously known actor after communications lapse.
                if (r.controller==engine::InvalidId) {
                    r.controller=old.controller;
                    r.occupied=old.occupied;
                    continue;
                }
                if (!r.occupied.has_value() && r.controller==old.controller) {
                    r.occupied=old.occupied;
                    continue;
                }
                const bool occupation=r.occupied && (old.occupied ? r.occupied!=old.occupied : *r.occupied);
                if (!occupation && (old.controller==engine::InvalidId || r.controller==old.controller)) continue;
                out.push_back({{"event",occupation?"colony_occupation_changed":"colony_control_changed"},
                    {"colony_id",id},{"planet_id",r.planet},{"owner_country_id",self},
                    {"controller_country_id",r.controller},{"occupied",r.occupied?Json(*r.occupied):Json(nullptr)},
                    {"previous_state_known",old.occupied.has_value()},{"urgent",true},{"game_date",date}});
            }
            for (const auto& [id,r]:next) if (!previous_->contains(id))
                out.push_back({{"event","colony_roster_added"},{"colony_id",id},{"planet_id",r.planet},
                    {"owner_country_id",self},{"urgent",true},{"game_date",date}});
        }
        previous_=std::move(next);
    }
};
} // namespace ai_player
