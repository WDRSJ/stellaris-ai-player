#pragma once
#include "core/authority.hpp"
#include <optional>

namespace ai_player::science_leader {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using engine::Read;
using engine::Resolve;
using engine::Pointer;
using engine::InvalidId;
namespace cmd=sdk::cmd::assign_leader_command;
struct FleetId {Id value;};
struct ShipId {Id value;};
struct LeaderId {Id value;};
struct Member {
    FleetId fleet;
    ShipId ship;
    Ptr object;
    LeaderId leader;
};
// Use the default subtype from the actual 4.6.2 factory instruction, and
// require the same value in the fresh command. Location type 9 is council
// and has no relation to this subtype.
static_assert(sdk::kExeTimestamp==0x6B12A621 && cmd::kFactoryRva==0xD02B10 &&
    cmd::location==0x24 && sdk::ent::CLeader::location==0x110);
inline std::optional<Id> DefaultKind(Ptr base) {
    constexpr auto instruction=cmd::kFactoryRva+0x44;
    if (!base || Pointer(base+instruction)!=0xC70000000A2840C7ULL ||
        Pointer(base+0x1ED5B20)!=0x000114833904478BULL) return {};
    Id kind{};
    if (!Read(base+instruction+3,kind)) return {};
    return kind;
}
inline std::optional<Member> First(Ptr base,Id country,FleetId id) {
    const auto f=Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,id.value);
    if (!f || !authority::OwnFleet(base,country,id.value)) return {};
    const auto list=f+sdk::ent::CFleet::ships;
    Ptr data=Pointer(list);
    Id count{},first{},backlink{},leader{},again{};
    if (!data || !Read(list+12,count) || !count || count>65536 || !Read(data,first)) return {};
    const auto ship=Resolve(base,sdk::db::CShip,sdk::rt::CShip_id,first);
    if (!ship || !Read(ship+sdk::ent::CShip::fleet,backlink) || backlink!=id.value ||
        !Read(ship+sdk::ent::CShip::leader,leader) || data!=Pointer(list) ||
        !Read(list+12,again) || again!=count || !Read(data,again) || again!=first ||
        Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,id.value)!=f) return {};
    return Member{id,ShipId{first},ship,LeaderId{leader}};
}
inline bool Located(Ptr base,Ptr leader,const Member& member,LeaderId id) {
    const auto kind=DefaultKind(base);
    const auto loc=leader+sdk::ent::CLeader::location;
    std::uint8_t type{};
    Id sub{},target{};
    return kind && leader && member.leader.value==id.value &&
        Resolve(base,sdk::db::CLeader,sdk::rt::CLeader_id,id.value)==leader &&
        Read(loc,type) && type==2 && Read(loc+4,sub) && sub==*kind &&
        Read(loc+8,target) && target==member.ship.value;
}
inline std::optional<Member> Assignment(Ptr base,Id country,Ptr leader,LeaderId id) {
    Id ship_id{},fleet{};
    if (!leader || !Read(leader+sdk::ent::CLeader::location+8,ship_id)) return {};
    auto ship=Resolve(base,sdk::db::CShip,sdk::rt::CShip_id,ship_id);
    if (!ship || !Read(ship+sdk::ent::CShip::fleet,fleet)) return {};
    auto member=First(base,country,{fleet});
    if (!member || member->object!=ship || !Located(base,leader,*member,id)) return {};
    return member;
}
}
