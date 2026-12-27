#pragma once
#include "domains/diplomacy_read.hpp"
#include "domains/space.hpp"
#include "core/authority.hpp"

namespace ai_player::first_contact {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using J=nlohmann::json;
namespace fields=sdk::ent::CFirstContact;

// Adapted from Yidhar/stellaris-mcp PR 3 (MIT). Preserve full references;
// unread contacted empires remain anonymous in the delegated perspective.
inline Ptr ResolveOwned(Ptr base,Id actor,Id id){
    const auto contact=engine::Resolve(base,sdk::db::CFirstContact,sdk::rt::CFirstContact_id,id);
    Id owner{},peer{};
    if(!contact||!engine::Read(contact+fields::owner,owner)||owner!=actor||
       !engine::Read(contact+fields::country,peer)||
       (peer!=engine::InvalidId&&diplomacy::Known(base,actor,peer)))return 0;
    return contact;
}

// 4.6.2 pin/track executors 154E334 and 154E4D4 write independent bytes.
inline std::optional<bool> Mark(Ptr contact,bool pin) {
    std::uint8_t v{};
    if (!contact || !engine::Read(contact+(pin?0x20:0x21),v) || v>1) return {};
    return v!=0;
}

inline J Page(Ptr base,Ptr country,Id actor,Id offset,Id limit,Id exact){
    if(!authority::Actor(base,actor,country))return nullptr;
    const auto table=engine::OpenReferenceTable(base,sdk::db::CFirstContact);
    if(!table.slots||table.capacity>65536)return nullptr;
    J rows=J::array();
    Id count{};
    const auto append=[&](Id id){
        const auto contact=ResolveOwned(base,actor,id);
        if(!contact||count++<offset||rows.size()>=limit)return;
        auto read=[&]<class T>(std::ptrdiff_t field,T){
            T value{};
            if(!engine::Read(contact+field,value))return J(nullptr);
            if constexpr(std::is_same_v<T,Id>)if(value==engine::InvalidId)return J(nullptr);
            return J(value);
        };
        const auto sys=read(fields::location,Id{});
        const auto stage=engine::Pointer(contact+fields::stage);
        const auto name=engine::PersistentName(base,contact+fields::name);
        J envoy=read(fields::leader,Id{});
        if(envoy.is_number_unsigned()){
            const auto l=engine::Resolve(base,sdk::db::CLeader,sdk::rt::CLeader_id,envoy.get<Id>());
            Id owner{};
            if(!l||!engine::Read(l+sdk::ent::CLeader::country,owner)||owner!=actor)envoy=nullptr;
        }
        const auto tracked=Mark(contact,false),pinned=Mark(contact,true);
        rows.push_back({{"first_contact_id",id},{"name",name.empty()?J(nullptr):J(name)},
            {"system_id",sys.is_number_unsigned()&&space::ReadSurveyState(base,actor,sys.get<Id>()).known?sys:J(nullptr)},
            {"tracked",tracked?J(*tracked):J(nullptr)},{"pinned",pinned?J(*pinned):J(nullptr)},
            {"assigned_envoy_id",envoy},{"stage_key",stage?J(engine::String(stage+0x20)):J(nullptr)},
            {"clues",read(fields::clues,std::int32_t{})},{"difficulty",read(fields::difficulty,std::int32_t{})},
            {"days_left_raw",read(fields::days_left,std::int64_t{})}});
    };
    if(exact!=engine::InvalidId)append(exact);
    else for(Id i=0;i<table.capacity;++i){
        const auto slot=table.At(i);
        Id id{};
        if(slot&&engine::Read(slot+sdk::rt::CFirstContact_id,id))append(id);
    }
    const auto after=engine::OpenReferenceTable(base,sdk::db::CFirstContact);
    if(after.slots!=table.slots||after.capacity!=table.capacity||!authority::Actor(base,actor,country))return nullptr;
    const auto next=std::min(offset,count)+static_cast<Id>(rows.size());
    return {{"first_contacts",std::move(rows)},{"count",count},{"offset",offset},
        {"next_offset",next<count?J(next):J(nullptr)},{"perspective_country_id",actor}};
}
}
