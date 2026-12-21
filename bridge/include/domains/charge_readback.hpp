#pragma once
#include "core/authority.hpp"
#include <nlohmann/json.hpp>
#include <cstdint>
#include <string>

namespace ai_player::charge {
using Json = nlohmann::json;
using Id = std::uint32_t;
using Ptr = std::uintptr_t;

// Keep native fixed-point units as exact decimal strings at the wire boundary.
// Never carry resource pointers across the call, even when a command is rejected.
struct Snapshot {
    Id hours{}, country{};
    Json balances = nullptr;
    Json research_mirror = nullptr;
};

struct ExecutionWindow {
    Snapshot before, after;
    bool executed{};
};

// 4.6.2. The table at economy+28 is only a mirror for three resources.
// 89F3E0 -> 8E1B00 calls vtable +98 and +A0 with r8d=0. 8E27A0 copies
// the table then replaces db+C0/C8/D0's indices with stored_techpoints.
// 8E2840 writes back the entire table and the three actual bank values.
// Model those reads directly. Never invoke the setter or alter game data.
inline bool ReadResearch(Ptr base, Ptr actor, Ptr economy, Ptr db, Ptr defs, Id n, Snapshot& s) {
    using engine::Pointer;
    constexpr auto statusOffset=sdk::ent::CCountry::tech_status;
    constexpr auto bankOffset=statusOffset+sdk::ent::CTechnologyStatus::stored_techpoints;
    static_assert(sdk::kExeTimestamp==0x6B12A621 && bankOffset==0x1B30 && sdk::ent::CCountry::type+0x18==0x2F40);
    const auto vt=Pointer(economy);
    if (!vt || Pointer(vt+0x98)!=base+0x8E27A0 || Pointer(vt+0xA0)!=base+0x8E2840 ||
        Pointer(economy+0x10)!=actor || Pointer(actor+statusOffset+0x10)!=actor) return false;
    Json mirror=Json::object();
    for (Id area=0; area<3; ++area) {
        const auto def=Pointer(db+0xC0+area*sizeof(Ptr));
        Id index{};
        if (!def || !engine::Read(def+8,index) || index>=n || Pointer(defs+index*sizeof(Ptr))!=def) return false;
        const auto key=engine::DefinitionKey(def);
        std::int64_t stored{};
        if ((key!="physics_research" && key!="society_research" && key!="engineering_research") ||
            mirror.contains(key) || !s.balances.contains(key) ||
            !engine::Read(actor+bankOffset+area*sizeof(stored),stored) || stored<0) return false;
        mirror[key]=s.balances.at(key);
        s.balances[key]=stored;
    }
    s.research_mirror=std::move(mirror);
    return true;
}

inline Snapshot Read(Ptr base, Ptr state, Id country) {
    using engine::Pointer;
    Snapshot s;
    if (!state || Pointer(base+sdk::glob::g_CurrentGameState)!=state) return {};
    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    if (!authority::Actor(base,country,actor) || !engine::Read(state+sdk::rt::CGameState_date_hours,s.hours)) return {};
    const auto db=Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto defs=db ? Pointer(db+sdk::rt::TGameDatabase_items) : 0;
    const auto economy=Pointer(actor+sdk::ent::CCountry::type+0x18);
    const auto holder=economy ? Pointer(economy+0x28) : 0;
    const auto values=holder ? Pointer(holder) : 0;
    Id n{}, count{};
    if (!defs || !values || !engine::Read(db+sdk::rt::TGameDatabase_count,n) || !n || n>65536 ||
        !engine::Read(holder+12,count) || count!=n) return {};
    s.balances=Json::object();
    s.country=country;
    for (Id i=0; i<n; ++i) {
        const auto def=Pointer(defs+i*sizeof(Ptr));
        Id index{};
        if (!def || !engine::Read(def+8,index) || index!=i) return {};
        const auto key=engine::DefinitionKey(def);
        std::int64_t balance{};
        if (key.empty() || s.balances.contains(key) || !engine::Read(values+i*sizeof(balance),balance)) return {};
        s.balances[key]=balance;
    }
    if ((s.balances.contains("physics_research") || s.balances.contains("society_research") ||
         s.balances.contains("engineering_research") || Pointer(db+0xC0) || Pointer(db+0xC8) || Pointer(db+0xD0)) &&
        !ReadResearch(base,actor,economy,db,defs,n,s)) return {};
    Id current{};
    if (Pointer(base+sdk::glob::g_CurrentGameState)!=state || !authority::Actor(base,country,actor) ||
        Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance)!=db ||
        Pointer(actor+sdk::ent::CCountry::type+0x18)!=economy || Pointer(economy+0x28)!=holder ||
        Pointer(db+sdk::rt::TGameDatabase_items)!=defs || Pointer(holder)!=values ||
        !engine::Read(state+sdk::rt::CGameState_date_hours,current) || current!=s.hours) return {};
    return s;
}

inline Json Compare(const Snapshot& before,const Snapshot& after,const Json& price,bool synchronous=true,bool require_written_mirror=false) {
    Json result{{"charge_matches_quote",nullptr},{"stockpile_delta_raw",nullptr},
        {"charge_window",synchronous ? "native_execute" : "native_post_only"}};
    const auto& a=before.balances;
    const auto& b=after.balances;
    if (before.country==UINT32_MAX || before.country!=after.country || before.hours!=after.hours || !price.is_object() ||
        !a.is_object() || !b.is_object() || a.empty() || a.size()!=b.size()) return result;
    for (const auto& [key,v]:price.items()) if (!a.contains(key) || !v.is_string()) return result;
    if (!before.research_mirror.is_null() || !after.research_mirror.is_null()) {
        const auto& pre=before.research_mirror;
        const auto& post=after.research_mirror;
        if (!pre.is_object() || !post.is_object() || pre.size()!=3 || post.size()!=3) return result;
        Json trace=Json::object();
        bool written=true;
        for (const auto& [key,old]:pre.items()) {
            if (!post.contains(key) || !a.contains(key) || !b.contains(key)) return result;
            trace[key]={{"stored_before",a.at(key).dump()},{"stored_after",b.at(key).dump()},
                        {"mirror_before",old.dump()},{"mirror_after",post.at(key).dump()}};
            written &= post.at(key)==b.at(key);
        }
        result["research_stockpile_raw"]=std::move(trace);
        // Only a direct payment is known to end in 8E2840. Refund witnesses
        // call Compare with the chronological order reversed.
        if (require_written_mirror && !written) return result;
    }
    Json changes=Json::object();
    bool match=true, quoted=!price.empty();
    Json extra=Json::object();
    for (const auto& [key,value]:a.items()) {
        if (!b.contains(key)) return result;
        const auto x=value.get<std::int64_t>(), y=b.at(key).get<std::int64_t>();
        if ((y<0 && x>INT64_MAX+y) || (y>0 && x<INT64_MIN+y)) return result;
        if (x==y && !price.contains(key)) continue;
        const auto delta=std::to_string(x-y);
        changes[key]=delta;
        if (!price.contains(key)) extra[key]=delta;
        else if (delta!=price.at(key).get_ref<const std::string&>()) quoted=false;
        if (delta!=price.value(key,"0")) match=false;
    }
    result["stockpile_delta_raw"]=std::move(changes);
    // Keep the strict all-resources verdict even if only a non-quoted balance changed.
    if (synchronous) {
        result["charge_matches_quote"]=match;
        result["quoted_amounts_match"]=quoted;
        result["unquoted_delta_raw"]=std::move(extra);
    }
    return result;
}
} // namespace ai_player::charge
