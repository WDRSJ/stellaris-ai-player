#pragma once

#include "sdk/access.hpp"
#include <nlohmann/json.hpp>
#include <algorithm>
#include <set>
#include <vector>

namespace ai_player::wars {
namespace detail {
using Address = std::uintptr_t;
using Id = std::uint32_t;
using Row = nlohmann::json;
using namespace sdk::ent;

// 9281: AB5886..AB5915 walks THIS country's refs, four bytes apiece.
// BC7DB4/BC7DD0 count + data for relations, BC7E63/BC7E6E for wars.
constexpr auto active = CCountry::relations_manager + CCountryRelationsManager::wars;
static_assert(active + sdk::rt::CPdxArray_data == 0x3070);
static_assert(active + sdk::rt::CPdxArray_count == 0x307c);
static_assert(sdk::db::CWar == 0x335a280 && sdk::rt::CWar_id == 0x20);
constexpr Id maxWars = 256, maxParticipants = 4096;
struct Array {
    Address data{};
    Id count{};
    bool read(Address at, Id limit) {
        return engine::Read(at + sdk::rt::CPdxArray_count, count) && count <= limit &&
            engine::Read(at + sdk::rt::CPdxArray_data, data) && (count == 0 || data != 0);
    }
    bool unchanged(Address at) const {
        Array after;
        return after.read(at, count) && after.count == count && after.data == data;
    }
};

inline bool readContacts(Address base, Address country, Id owner, std::set<Id>& known) {
    // 717476..717492 serializes bit 3 as communications (token 3417).
    // First-contact-only bit 16 gives no permission to disclose an ID.
    const auto relations = country + CCountry::relations_manager + 0x10;
    Array contacts;
    if (!contacts.read(relations, 16384)) return false;
    for (Id i = 0; i < contacts.count; ++i) {
        const auto rel = engine::Pointer(contacts.data + sizeof(Address) * i);
        Id from{}, to{};
        std::uint8_t flags{};
        if (!rel || !engine::Read(rel + CRelation::owner, from) || from != owner ||
            !engine::Read(rel + CRelation::country, to) || to == owner ||
            !engine::Read(rel + CRelation::communications, flags) || !(flags & 8)) continue;
        if (engine::Resolve(base, sdk::db::CCountry, sdk::rt::CCountry_id, to)) known.insert(to);
    }
    return contacts.unchanged(relations);
}

// 9EE390..9EE42E sums base and battle contributions, then 9EE4D0
// caches the attacker (R8B=1) and defender (R8B=0) results. No native
// function is executed here. Never label serialized attrition as the total.
inline Row exhaustion(Address war, bool attack) {
    std::int64_t total{}, stored{}, cached{};
    const auto at = war + (attack ? 0x1c0 : 0x200);
    const auto field = attack ? CWar::attacker_war_exhaustion : CWar::defender_war_exhaustion;
    if (!engine::Read(war + field, stored) || !engine::Read(at + 8, cached) || stored != cached ||
        !engine::Read(at, total) || total < 0 || total > 9007199254740991LL) return nullptr;
    return total;
}

inline Row visible(Id id,const std::set<Id>& known) {
    return id!=engine::InvalidId&&known.contains(id)?Row(id):Row(nullptr);
}
inline Row goal(Address b,Address war,Id ref,bool attack,const std::set<Id>& known) {
    const auto at=war+(attack?CWar::attacker_war_goal:CWar::defender_war_goal);
    const auto type=engine::Pointer(at+CWarGoal::type);
    Id bound{},actor{},target{};std::uint8_t accomplished{};
    if(!type||engine::Pointer(at)!=b+0x25922C8||
       !engine::Read(at+CWarGoal::war,bound)||bound!=ref||
       !engine::Read(at+CWarGoal::actor,actor)||!engine::Read(at+CWarGoal::target,target)||
       !engine::Read(at+CWarGoal::accomplished,accomplished)||accomplished>1)return nullptr;
    auto key=engine::DefinitionKey(type),cb=engine::DefinitionKey(engine::Pointer(type+0x80));
    if(key.empty()||engine::Pointer(at+CWarGoal::type)!=type)return nullptr;
    return {{"war_goal",std::move(key)},{"casus_belli",cb.empty()?Row(nullptr):Row(cb)},
        {"actor_id",visible(actor,known)},{"target_country_id",visible(target,known)},
        {"accomplished",accomplished!=0}};
}
inline Row participant(Address base,Address at,Id country,const std::set<Id>& known) {
    // A1372F..A137B5 serializes this enum through the registered tokens.
    // The first entry in each side, independent of how it joined, leads it.
    constexpr const char* calls[]{"primary","alliance","subject","overlord","guarantee","free",
        "defensive","offensive","galactic_empire","secret_fealty","trade_deal","primary"};
    Id caller{},kind{};
    Row out={{"country_id",country},{"called_by_country_id",nullptr},{"call_type",nullptr}};
    if(engine::Read(at+SWarParticipant::caller,caller))out["called_by_country_id"]=visible(caller,known);
    if(engine::Pointer(base+0xA1372F)==0x48FA8B4810416348ULL&&engine::Read(at+SWarParticipant::call_type,kind)&&
       kind<std::size(calls))out["call_type"]=calls[kind];
    return out;
}
inline Row forcePeace(Address war,bool attacker) {
    std::uint8_t active{};Id date{};
    if(!engine::Read(war+(attacker?CWar::attacker_force_peace:CWar::defender_force_peace),active)||active>1)return nullptr;
    Row out={{"timer_active",active!=0},{"date_hours_raw",nullptr},{"day",nullptr}};
    if(active&&engine::Read(war+(attacker?CWar::attacker_force_peace_date:CWar::defender_force_peace_date),date)&&date) {
        out["date_hours_raw"]=date;
        if(date>=0x029C55C0u)out["day"]=(date-0x029C55C0u)/24;
    }
    return out;
}
inline bool occupation(Address base,Address war,bool attackers,std::int64_t& ratio,Id& systems,Id& colonies) noexcept {
    // War view 111B476..111B4E9, 1393EB5 and AD646F. The first boolean
    // selects the side being occupied (+88 for attackers). These are the
    // panel's counts and weighted fraction, never a third party's roster.
    if(engine::Pointer(base+0x9EF000)!=0x45204B894DDC8B4CULL||
       engine::Pointer(base+0x9EF036)!=0xC08445000000A0B9ULL||
       engine::Pointer(base+0x9EF449)!=0x48000186A0C76948ULL||
       engine::Pointer(base+0x111B490)!=0x9E8B48FF8D3B6BE8ULL)return false;
    using Fn=std::int64_t*(*)(Address,std::int64_t*,bool,Id*,Id*);
    __try {
        return reinterpret_cast<Fn>(base+0x9EF000)(war,&ratio,attackers,&systems,&colonies)==&ratio&&
            ratio>=0&&ratio<=100000;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
inline Row occupationSide(Address base,Address war,bool attackers) {
    std::int64_t ratio{};Id systems{},colonies{};
    if(!occupation(base,war,attackers,ratio,systems,colonies))return nullptr;
    return {{"fraction_raw",ratio},{"fraction_denominator",100000},{"occupied_systems",systems},
            {"occupied_colonies",colonies}};
}

inline Row unavailable() {
    return {{"wars_available",false}, {"at_war",nullptr}, {"wars",Row::array()}};
}
} // namespace detail

// Use only on the game thread with the current binding. No foreign war
// table enumeration. Unreadable state is unknown and cannot imply peace.
inline nlohmann::json Read(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id,
                           std::uint32_t only=engine::InvalidId) {
    using namespace detail;
    const auto unavailable=[&] {
        auto out=detail::unavailable();
        if(only!=engine::InvalidId){out["war_id"]=only;out["active_war_found"]=nullptr;}
        return out;
    };
    const auto owner = [&] {
        return country && engine::Resolve(base, sdk::db::CCountry, sdk::rt::CCountry_id, country_id) == country;
    };
    Array refs;
    if (!owner() || !refs.read(country + active, maxWars)) return unavailable();
    std::vector<Id> ids(refs.count);
    if (refs.count && !engine::Copy(ids.data(), refs.data, ids.size() * sizeof(Id))) return unavailable();
    std::set<Id> known, seen;
    if (refs.count && (only==engine::InvalidId || std::ranges::find(ids,only)!=ids.end()) &&
        !readContacts(base, country, country_id, known)) known.clear();
    known.insert(country_id);
    auto rows = Row::array();
    Id remaining = maxParticipants;
    bool atWar=false;
    for (const auto id : ids) {
        if (!seen.insert(id).second) continue;
        const auto war = engine::Resolve(base, sdk::db::CWar, sdk::rt::CWar_id, id);
        std::uint8_t ended{};
        if (!war || !engine::Read(war + CWar::end, ended) || ended > 1) return unavailable();
        if (ended) continue;

        const bool show=only==engine::InvalidId || id==only;
        std::set<Id> participants;
        bool offensive = false, defensive = false;
        auto participantsDetail=Row::array();
        auto side = [&](Address field, Row& visible, bool& ours, Id& principal) {
            Array members;
            if (!members.read(field, remaining) || !members.count) return false;
            remaining -= members.count;
            for (Id i = 0; i < members.count; ++i) {
                // 9E7C10..9E7C4E compares full IDs at +8, stride 18h.
                Id participant{};
                if (!engine::Read(members.data + i * 0x18 + SWarParticipant::country, participant) ||
                    participant == engine::InvalidId || !participants.insert(participant).second) return false;
                if (participant == country_id) ours = true;
                if (!i) principal = participant;
                if (show && known.contains(participant)) {
                    visible.push_back(participant);
                    if(only!=engine::InvalidId) {
                        auto entry=detail::participant(base,members.data+i*0x18,participant,known);
                        entry["side"]=field==war+CWar::attackers?"attacker":"defender";
                        entry["principal"]=i==0;
                        participantsDetail.push_back(std::move(entry));
                    }
                }
            }
            return members.unchanged(field);
        };
        auto attackers = Row::array(), defenders = Row::array();
        Id attackLead{}, defenseLead{};
        if (!side(war + CWar::attackers, attackers, offensive, attackLead) ||
            !side(war + CWar::defenders, defenders, defensive, defenseLead) || offensive == defensive) return unavailable();
        if (engine::Resolve(base, sdk::db::CWar, sdk::rt::CWar_id, id) != war ||
            !engine::Read(war + CWar::end, ended) || ended) return unavailable();
        atWar=true;
        if (!show) continue;
        const bool principal=(offensive?attackLead:defenseLead)==country_id;
        const Id other=offensive?defenseLead:attackLead;
        const bool knownLeader=known.contains(other);

        // CWar serializer 9E773A, token 2D90. Same epoch as PlayerManager::GameDay.
        constexpr Id firstHour = 0x029c55c0;
        Id hours{};
        Row start = nullptr;
        if (engine::Read(war + 0xc8, hours) && hours >= firstHour) start = (hours - firstHour) / 24u;
        rows.push_back({{"war_id",id},{"our_side",offensive ? "attacker" : "defender"},
            {"our_principal",principal},{"opposing_principal_id",knownLeader?Row(other):Row(nullptr)},
            {"peace_query",principal && knownLeader ? Row{{"target_country_id",other},{"war_id",id}} : Row(nullptr)},
            {"peace_query_reason",!principal?"not_principal":!knownLeader?"unknown_opposing_principal":"query_required"},
            {"start_day",start},{"attackers",std::move(attackers)},{"defenders",std::move(defenders)},
             {"participant_scope","self_and_established_communications"},
             {"attacker_war_exhaustion_raw",exhaustion(war,true)},
             {"defender_war_exhaustion_raw",exhaustion(war,false)}});
        auto& row=rows.back();
        std::uint8_t set{};
        const bool assigned=engine::Read(war+CWar::have_defender_war_goal,set)&&set<=1;
        row["attacker_war_goal"]=goal(base,war,id,true,known);
        row["defender_war_goal_set"]=assigned?Row(set!=0):Row(nullptr);
        row["defender_war_goal"]=assigned&&set?goal(base,war,id,false,known):Row(nullptr);
        row["defender_goal_query"]=!offensive&&principal&&knownLeader&&assigned&&!set?
            Row{{"target_country_id",other},{"war_id",id},{"defender_war_goals",true}}:Row(nullptr);
        if(only!=engine::InvalidId) {
            Id instigator{};
            row["instigator_id"]=engine::Read(war+CWar::instigator,instigator)?visible(instigator,known):Row(nullptr);
            row["participants"]=std::move(participantsDetail);
            row["attacker_force_peace"]=forcePeace(war,true);
            row["defender_force_peace"]=forcePeace(war,false);
            row["attacker_territory_occupation"]=occupationSide(base,war,true);
            row["defender_territory_occupation"]=occupationSide(base,war,false);
        }
        if (engine::Resolve(base, sdk::db::CWar, sdk::rt::CWar_id, id) != war ||
            !engine::Read(war + CWar::end, ended) || ended) return unavailable();
    }
    if (!refs.unchanged(country + active) || !owner()) return unavailable();
    if (refs.count) {
        std::vector<Id> current(refs.count);
        if (!engine::Copy(current.data(),refs.data,current.size()*sizeof(Id)) || current != ids) return unavailable();
    }
    const bool found=!rows.empty();
    Row result={{"wars_available",true},{"at_war",atWar},{"wars",std::move(rows)}};
    if(only!=engine::InvalidId){result["war_id"]=only;result["active_war_found"]=found;}
    return result;
}
} // namespace ai_player::wars
