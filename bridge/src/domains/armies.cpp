#include "domains/armies.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/wars.hpp"
#include "core/authority.hpp"
#include "sdk/semantics.hpp"
#include <algorithm>
#include <set>
#include <vector>

namespace ai_player::armies {
namespace {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using Json=nlohmann::json;
using namespace sdk::ent;
using engine::Read;
using engine::Resolve;
using engine::InvalidId;
namespace db=sdk::db;
namespace rt=sdk::rt;
Json Ref(Id id) { return id==InvalidId ? Json(nullptr) : Json(id); }
Json Text(const std::string& s) { return s.empty() ? Json(nullptr) : Json(s); }
bool Is(Ptr ptr,Id id) { Id v{};return Read(ptr,v) && v==id; }

// 8EDAD8/8EDAF0 read country +2B74/+2B68. CFleet::ships already
// addresses the data field. All other arrays here point at the CPdxArray.
using Refs=std::vector<Id>;
std::optional<Refs> Array(Ptr at,Id stride=4,Id field=0) {
    Ptr data{},end{};Id n{};
    if (!Read(at,data) || !Read(at+12,n) || n>65536 || (n && !data)) return {};
    Refs ids(n);
    if (stride==4 && n) {
        if (!engine::Copy(ids.data(),data,n*sizeof(Id))) return {};
    } else for (Id i=0;i<n;++i) if (!Read(data+i*stride+field,ids[i])) return {};
    if (!Read(at,end) || end!=data || !Is(at+12,n)) return {};
    return ids;
}
struct Links {
    // Cache reverse lookups only for the duration of this main-thread read.
    std::map<Ptr,std::optional<std::set<Id>>> tables;
    std::optional<std::set<Id>> opponents;
    bool AtWar(Ptr base,Ptr actor,Id self,Id owner) {
        if (!opponents) {
            opponents.emplace();
            const auto roster=wars::Read(base,actor,self);
            if (roster.value("wars_available",false)) for (const auto& w:roster.at("wars"))
                for (const auto& other:w.at(w.at("our_side")=="attacker"?"defenders":"attackers"))
                    opponents->insert(other.get<Id>());
        }
        return opponents->contains(owner);
    }
    std::optional<bool> Has(Ptr at,Id id,Id stride=4,Id field=0) {
        auto [it,inserted]=tables.try_emplace(at);
        if (inserted) {
            auto refs=Array(at,stride,field);
            if (refs) {
                auto& ids=it->second.emplace(refs->begin(),refs->end());
                if (ids.size()!=refs->size() || ids.contains(InvalidId)) it->second.reset();
            }
        }
        if (!it->second) return {};
        return it->second->contains(id);
    }
};
bool Locate(Ptr base,Ptr actor,Id country,Ptr army,Id id,Position& p,Links& links) {
    if (!Read(army+CArmy::colony,p.colony) || !Read(army+CArmy::ship,p.ship) ||
        !Read(army+CArmy::ground_combat,p.combat) || (p.colony==InvalidId)==(p.ship==InvalidId)) return false;
    if (p.ship!=InvalidId) {
        const auto ship=Resolve(base,db::CShip,rt::CShip_id,p.ship);
        if (p.combat!=InvalidId || !ship || !Is(ship+CShip::army,id) || !Read(ship+CShip::fleet,p.fleet)) return false;
        const auto fleet=Resolve(base,db::CFleet,rt::CFleet_id,p.fleet);
        const bool own=fleet && Is(fleet+0x44C,country) &&
            links.Has(actor+CCountryFleetsManager::owned_fleets,p.fleet,0x20,CCountryFleetsManager_SOwnedFleetEntry::fleet)==true &&
            links.Has(fleet+CFleet::ships,p.ship)==true;
        // B54080..B5409C. A transport command is not proof of arrival.
        if (own && Is(fleet+0x448,country)) {
            const auto active=engine::Pointer(fleet+0x2C8);
            if (active && engine::Pointer(active)==base+0x25C6C00 && Is(active+0x18,0x33A6)) {
                if (!Read(active+CFleetOrder::order_id,p.landing_order) || p.landing_order==InvalidId ||
                    !Read(active+CLandArmiesFleetOrder::colony,p.landing_colony) ||
                    !Resolve(base,db::CColony,rt::CColony_id,p.landing_colony)) return false;
            }
        }
        return own;
    }
    const auto colony=Resolve(base,db::CColony,rt::CColony_id,p.colony);
    std::uint8_t tag{}; Id obj{};
    if (!colony || !Read(colony+CColony::carrier,obj) || !Read(colony+CColony::carrier+4,tag)) return false;
    if (tag==0) {
        const auto planet=Resolve(base,db::CPlanet,rt::CPlanet_id,obj);
        if (!planet || !Is(planet+CPlanet::colony,p.colony)) return false;
        p.planet=obj;
        // Report only self and known empires, only while our own army is
        // stationed here. Never derive control from a battle ending.
        const auto visible=[&](Ptr field){
            Id ref{};
            return Read(planet+field,ref) && (ref==country || diplomacy::Known(base,country,ref)) ? ref : InvalidId;
        };
        p.owner=visible(CPlanet::owner);
        p.controller=visible(CPlanet::controller);
        if (p.owner!=InvalidId && p.controller!=InvalidId) {
            if (p.owner==country || p.controller!=country) p.occupied_by_us=false;
            else if (links.AtWar(base,actor,country,p.owner)) p.occupied_by_us=true;
        }
    } else if (tag==1) {
        const auto vessel=Resolve(base,db::CShip,rt::CShip_id,obj);
        if (!vessel || !Is(vessel+CShip::colony,p.colony)) return false;
        p.carrier=obj;
    } else return false;
    if (p.combat==InvalidId) return links.Has(colony+CColony::army+rt::CPdxArray_data,id)==true;
    // 70A235..70A279 read the two participant arrays. Do not return enemy IDs.
    const auto battle=Resolve(base,db::CGroundCombat,rt::CGroundCombat_id,p.combat);
    if (!battle || !Is(battle+CGroundCombat::colony,p.colony) || !Is(colony+CColony::ground_combat,p.combat)) return false;
    const auto a=links.Has(battle+CGroundCombat::attackers+rt::CPdxArray_data,id);
    const auto d=links.Has(battle+CGroundCombat::defenders+rt::CPdxArray_data,id);
    if (!a || !d || *a==*d) return false;
    p.attacker=*a;
    return true;
}
struct Record { Ptr army{}; std::optional<Position> location; };
struct Roster { std::map<Id,Record> rows; bool complete{}; };
Roster ReadRoster(Ptr base,Id country) {
    const auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    if (!authority::Actor(base,country,actor)) return {};
    const auto at=actor+CCountry::owned_armies+rt::CPdxArray_data;
    const auto ids=Array(at);
    if (!ids) return {};
    Roster result;
    result.complete=true;
    Links links;
    for (const auto id:*ids) {
        auto army=Resolve(base,db::CArmy,rt::CArmy_id,id);
        std::uint8_t alive{};
        if (!army || !Is(army+CArmy::owner,country) || !Read(army+CArmy::alive,alive) || alive!=1 ||
            result.rows.contains(id)) {result.complete=false;continue;}
        auto& row=result.rows[id];
        row.army=army;
        Position p;
        if (Locate(base,actor,country,army,id,p,links)) row.location=p;
        else result.complete=false;
    }
    if (!authority::Actor(base,country,actor) || Array(at)!=ids) return {};
    return result;
}
Json Place(const Position& p) {
    return {{"planet_id",Ref(p.planet)},{"colony_id",Ref(p.colony)},{"colony_carrier_ship_id",Ref(p.carrier)},
        {"planet_owner_country_id",Ref(p.owner)},{"planet_controller_country_id",Ref(p.controller)},
        {"landing_order_id",Ref(p.landing_order)},{"landing_colony_id",Ref(p.landing_colony)},
        {"occupied_by_us",p.occupied_by_us ? Json(*p.occupied_by_us) : Json(nullptr)},
        {"ship_id",Ref(p.ship)},{"fleet_id",Ref(p.fleet)},{"ground_combat_id",Ref(p.combat)},
        {"state",p.combat!=InvalidId?"ground_combat":p.ship!=InvalidId?"transport":"ground"},
        {"combat_side",p.combat==InvalidId?Json(nullptr):Json(p.attacker?"attacker":"defender")}};
}
Json Fixed(Ptr at) {
    std::int64_t value{};
    return Read(at,value) && value>=0 ? Json(value/100000.0) : Json(nullptr);
}
Json Describe(Ptr base,Id country,Id id,const Record& r,bool detail) {
    const auto army=r.army,type=engine::Pointer(army+CArmy::type);
    const auto key=engine::DefinitionKey(type);
    Json row={{"army_id",id},{"owner_country_id",country},{"internal_key",Text(key)},
        {"type_key",Text(key)},{"localized_name",Text(engine::Localize(base,key))},
        {"health",Fixed(army+CArmy::health)},{"max_health",Fixed(army+CArmy::max_health)},
        {"location_readable",r.location.has_value()}};
    Id holder{};std::uint8_t alive{};
    const bool holderRead=Read(army+CArmy::leader,holder);
    row["leader_id"]=holderRead?Ref(holder):Json(nullptr);
    row["leader_vacant"]=holderRead?Json(holder==InvalidId):Json(nullptr);
    row["alive"]=Read(army+CArmy::alive,alive)&&alive<=1?Json(alive==1):Json(nullptr);
    if (r.location) row.update(Place(*r.location));
    else {
        row.update(Place({}));
        row["state"]="unknown";
        row["reason"]="location_or_conversion_unconfirmed";
    }
    Id species{};
    const auto sp=Read(army+CArmy::species,species)?Resolve(base,db::CSpecies,rt::CSpecies_id,species):0;
    row["species_id"]=sp?Json(species):Json(nullptr);
    if (detail) {
        // 8EE363/8EE399 and 8F427D on 4.6.2 use +33D. +355 from
        // older helper code overlaps this build's fixed-point base morale.
        std::uint8_t flag{};
        row["morale"]=type && Read(type+0x33D,flag) && flag==1 ? Fixed(army+0x158) : Json(nullptr);
        row["disengaged"]=Read(army+CArmy::disengaged,flag) && flag<=1 ? Json(flag==1) : Json(nullptr);
        Id hours{};
        row["retreat_date_hours"]=Read(army+CArmy::retreat_date,hours) && hours ? Json(hours) : Json(nullptr);
        row["retreat_date"]=nullptr;
        if (engine::semantic_detail::Profile(base) && engine::Pointer(base+sdk::fn::CPersistentName_BuildString)==0x83485708245C8948ULL) {
            row["name"]=Text(engine::PersistentName(base,army+CArmy::name));
            row["species_name"]=sp ? Text(engine::PersistentName(base,sp+CSpecies::name)) : Json(nullptr);
        }
    }
    return row;
}
}
std::optional<ManifestRead> ReadManifest(Ptr base,Id country,const std::set<Id>& manifest) {
    const auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    if(manifest.empty()||manifest.contains(InvalidId)||!authority::Actor(base,country,actor))return {};
    const auto at=actor+CCountry::owned_armies+rt::CPdxArray_data;
    const auto ids=Array(at);
    if(!ids)return {};
    const std::set<Id> owned(ids->begin(),ids->end());
    if(owned.size()!=ids->size()||owned.contains(InvalidId))return {};
    ManifestRead result;
    Links links;
    for(Id id:manifest){
        if(!owned.contains(id)){result.absent.insert(id);continue;}
        const auto army=Resolve(base,db::CArmy,rt::CArmy_id,id);
        std::uint8_t alive{};
        Position p;
        if(army&&Is(army+CArmy::owner,country)&&Read(army+CArmy::alive,alive)&&alive==1&&
           Locate(base,actor,country,army,id,p,links))result.located.emplace(id,p);
        else result.unverified.insert(id);
    }
    if(!authority::Actor(base,country,actor)||Array(at)!=ids)return {};
    return result;
}

std::optional<std::set<Id>> TransportManifest(Ptr base,Id country,Id fleet) {
    if(!authority::OwnFleet(base,country,fleet))return {};
    const auto f=Resolve(base,db::CFleet,rt::CFleet_id,fleet);
    if(!f)return {};
    const auto ships=Array(f+CFleet::ships);
    if(!ships||ships->empty())return {};
    std::map<Id,Id> shipByArmy;
    std::set<Id> manifest;
    for(Id sid:*ships){
        const auto obj=Resolve(base,db::CShip,rt::CShip_id,sid);
        Id id{};
        if(!obj||!Is(obj+CShip::fleet,fleet)||!Read(obj+CShip::army,id)||id==InvalidId||
           !manifest.insert(id).second)return {};
        shipByArmy.emplace(id,sid);
    }
    const auto current=ReadManifest(base,country,manifest);
    if(!current||current->located.size()!=manifest.size())return {};
    for(const auto& [id,p]:current->located){
        if(p.fleet!=fleet||p.ship!=shipByArmy.at(id)||p.combat!=InvalidId)return {};
    }
    if(!authority::OwnFleet(base,country,fleet)||Array(f+CFleet::ships)!=ships)return {};
    return manifest;
}

bool InTransport(Ptr base,Id country,Id army,Id fleet) {
    const auto manifest=TransportManifest(base,country,fleet);
    return manifest&&manifest->contains(army);
}

Json Summary(Ptr base,Id country) {
    const auto roster=ReadRoster(base,country);
    Id transported{},garrison{},fighting{},away{},unknown{};
    for(const auto& [id,r]:roster.rows){
        if(!r.location){++unknown;continue;}
        const auto& p=*r.location;
        if(p.ship!=InvalidId)++transported;
        else if(p.combat!=InvalidId)++fighting;
        else if(p.owner==country)++garrison;
        else ++away;
    }
    return {{"readback_complete",roster.complete},{"observed_count",roster.rows.size()},
        {"total_count",roster.complete?Json(roster.rows.size()):Json(nullptr)},
        {"transport_armies_count",transported},{"garrison_armies_count",garrison},
        {"ground_combat_count",fighting},{"on_foreign_colonies",away},{"unresolved_positions",unknown}};
}

Json List(Ptr base,Id country,const Json& params) {
    const auto roster=ReadRoster(base,country);
    const auto offset=params.value("offset",0u);
    const auto limit=std::clamp(params.value("limit",8u),1u,32u);
    const bool detail=params.value("detail",false) || params.contains("army_id");
    Json rows=Json::array();Id count{};
    for (const auto& [id,r]:roster.rows) {
        if (params.contains("army_id") && params["army_id"]!=id) continue;
        if (params.contains("fleet_id") && (!r.location || params["fleet_id"]!=r.location->fleet)) continue;
        if (params.contains("planet_id") && (!r.location || params["planet_id"]!=r.location->planet)) continue;
        if (count++<offset || rows.size()>=limit) continue;
        rows.push_back(Describe(base,country,id,r,detail));
    }
    const auto next=offset+rows.size();
    return {{"country_id",country},{"offset",offset},{"limit",limit},{"readback_complete",roster.complete},
        {"reason",roster.complete?Json(nullptr):Json("army_roster_or_location_incomplete")},
        {"total_count",roster.complete?Json(count):Json(nullptr)},{"observed_count",count},
        {"returned_count",rows.size()},{"has_more",next<count},{"next_offset",next<count?Json(next):Json(nullptr)},
        {"armies",std::move(rows)}};
}

void Watch::Sample(Ptr base,Id country,const std::string& date,Json& events) {
    if (country_!=country) { *this={};country_=country; }
    const auto roster=ReadRoster(base,country);
    auto emit=[&](const char* name,Id id,Json data) {
        data.update({{"event",name},{"urgent",true},{"game_date",date},{"country_id",country},{"army_id",Ref(id)}});
        events.push_back(std::move(data));
    };
    if (!roster.complete) {
        if (!gap_ && last_) emit("army_readback_incomplete",InvalidId,Json::object());
        gap_=true;
        return;
    }
    std::map<Id,Position> current;
    for (const auto& [id,r]:roster.rows) current.emplace(id,*r.location);
    if (last_) {
        for (const auto& [id,before]:*last_) {
            const auto it=current.find(id);
            if (it==current.end()) {
                const auto a=Resolve(base,db::CArmy,rt::CArmy_id,id);
                std::uint8_t alive{};
                std::int64_t hp{};
                const bool lost=a && Is(a+CArmy::owner,country) && Read(a+CArmy::alive,alive) && !alive &&
                    Read(a+CArmy::health,hp) && !hp;
                emit("army_roster_removed",id,{{"previous",Place(before)},{"loss_confirmed",lost},{"sampling_gap",gap_}});
                continue;
            }
            const auto& after=it->second;
            if (after==before) continue;
            const bool same=before.planet!=InvalidId && before.planet==after.planet && before.colony==after.colony;
            const bool transfer=same && before.owner!=InvalidId && after.owner!=InvalidId && before.owner!=after.owner;
            const bool control=same && before.controller!=InvalidId && after.controller!=InvalidId &&
                before.controller!=after.controller;
            const auto name=after.combat!=InvalidId && after.combat!=before.combat?"army_entered_combat":
                before.combat!=InvalidId && after.combat==InvalidId?"army_left_combat":
                before.ship==InvalidId && after.ship!=InvalidId?"army_embarked":
                before.ship!=InvalidId && after.ship==InvalidId?"army_landed":transfer?"army_planet_ownership_changed":
                control?"army_planet_control_changed":before.landing_order!=after.landing_order?
                "army_landing_order_changed":"army_location_changed";
            Json data={{"previous",Place(before)},{"current",Place(after)},{"sampling_gap",gap_},
                {"landing_observed",before.ship!=InvalidId && after.planet!=InvalidId},
                {"landing_target_matched",before.landing_colony!=InvalidId && after.colony!=InvalidId ?
                    Json(before.landing_colony==after.colony) : Json(nullptr)},
                {"ownership_transfer_observed",transfer},{"control_change_observed",control},
                {"occupied_by_us",after.occupied_by_us ? Json(*after.occupied_by_us) : Json(nullptr)},
                {"combat_ended",nullptr}};
            if (same && before.combat!=InvalidId && after.combat==InvalidId) {
                const auto col=Resolve(base,db::CColony,rt::CColony_id,after.colony);
                Id active{};
                if (col && Read(col+CColony::ground_combat,active) && (active==InvalidId || active==before.combat))
                    data["combat_ended"]=active==InvalidId;
            }
            emit(name,id,std::move(data));
        }
        for (const auto& [id,after]:current) if (!last_->contains(id)) emit("army_roster_added",id,Place(after));
    }
    gap_=false;
    last_=std::move(current);
}
} // namespace ai_player::armies
