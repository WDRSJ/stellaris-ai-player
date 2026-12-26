#pragma once

#include "domains/empire_settings.hpp"
#include "domains/fleet_composition.hpp"

// Stellaris 4.6.2. The command targets a fleet template and an orbitable,
// never a movement order or a ship's current position.
namespace ai_player::home_base {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using Byte=std::uint8_t;
using Json=nlohmann::json;
using engine::InvalidId;
using engine::Read;
using engine::Resolve;
using engine::Pointer;
using empire_settings::Matches;
namespace db=sdk::db;
namespace ent=sdk::ent;
namespace rt=sdk::rt;
namespace cmd=sdk::cmd::set_home_base_command;
inline constexpr auto field=ent::CFleetTemplate::home_base;
static_assert(sdk::kExeTimestamp==0x6B12A621&&cmd::kToken==0x3B91&&cmd::kSize==0x48&&
    cmd::kVtableRva==0x259CF50&&cmd::kFactoryRva==0xB6E3D0&&cmd::owner==0x20&&
    cmd::template_==0x24&&cmd::orbitable==0x28&&cmd::is_human_request==0x40&&
    field==0x68&&ent::CFleetTemplate::is_edited_by_human==0x98);

inline bool Profile(Ptr b) noexcept {
    // Execute has no call site. It writes +70/+74, the optional +78
    // payload and the template's manual flag. Check the actual stores.
    return b&&Pointer(b+0xB6E40A)==0xffffffff2040c748ULL&&Pointer(b+0xB6E419)==0x8348405088305088ULL&&
        Pointer(b+0xA2C680)==0x8d4820ec83485340ULL&&Pointer(b+0xA14AB6)==0x128b047502047a80ULL&&
        Pointer(b+0xB65EB8)==0x245c8d4c70588944ULL&&Pointer(b+0xB65EC1)==0x4978c08348745888ULL&&
        Pointer(b+0xB65F21)==0x9882884040b60f41ULL&&Pointer(b+0xB65F26)==0x8348000000988288ULL;
}
struct Link {
    Id model{InvalidId},stationShip{InvalidId},prior{InvalidId};
    Byte kind{},extra{},manual{};
    bool operator==(const Link&) const = default;
};
inline bool Inspect(Ptr b,Id c,Id f,Id target,Link& out) noexcept {
    const auto empire=Resolve(b,db::CCountry,rt::CCountry_id,c);
    const auto fleet=Resolve(b,db::CFleet,rt::CFleet_id,f);
    const auto port=Resolve(b,db::CStarbase,rt::CStarbase_id,target);
    Link link;
    if(!empire||!fleet||!port||!authority::Actor(b,c,empire)||!authority::OwnFleet(b,c,f)||
       !military::IsMilitary(fleet)||!Read(fleet+ent::CFleet::fleet_template,link.model)||
       !design_template::Includes(empire+ent::CCountry::fleet_template_manager+0x10,link.model)||
       !Read(port+ent::CStarbase::station,link.stationShip)||!empire_settings::OwnedStation(b,c,target))return false;
    const auto model=Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,link.model);
    Byte flags{};
    if(!model||!Matches(model+ent::CFleetTemplate::fleet,f)||
       !Read(model+ent::CFleetTemplate::killed,flags)||(flags&2)||
       !Read(model+field+8,link.prior)||!Read(model+field+12,link.kind)||
       !Read(model+field+16,link.extra)||link.extra>1||
       !Read(model+ent::CFleetTemplate::is_edited_by_human,link.manual)||link.manual>1||
       !Matches(port+ent::CStarbase::station,link.stationShip)||
       !Matches(fleet+ent::CFleet::fleet_template,link.model)||!authority::OwnFleet(b,c,f))return false;
    out=link;
    return true;
}
inline bool Selected(const Link& link,Id target) noexcept {
    return target!=InvalidId&&link.kind==2&&link.prior==target;
}
inline bool Applied(Ptr b,Id c,Id f,Id target,const Link& before) noexcept {
    Link after;
    return !Selected(before,target)&&Inspect(b,c,f,target,after)&&Selected(after,target)&&!after.extra&&
        after.model==before.model&&after.stationShip==before.stationShip&&after.manual==before.manual&&
        empire_settings::HomeStarbase(b,c,f,after.model)==target;
}
inline bool Match(Ptr b,Ptr at,Id c,Id target,const Link& link) noexcept {
    Byte kind{},extra{},manual{};
    return at&&Pointer(at)==b+cmd::kVtableRva&&Matches(at+cmd::owner,c)&&
        Matches(at+cmd::template_,link.model)&&Matches(at+cmd::orbitable,target)&&
        Read(at+cmd::orbitable+4,kind)&&kind==2&&Read(at+cmd::orbitable+8,extra)&&!extra&&
        Read(at+cmd::is_human_request,manual)&&manual==link.manual;
}
// Only the private object returned by B6E3D0 is populated. D17A01..D17A2C
// builds the country, template, station, kind 2 and absent optional field.
// 1176DD6 (0) and 160ED7E (1) both feed A33E60 -> A33F1D -> 12857A9
// -> 1285823. Use the variant that preserves this template's manual flag.
inline bool Fill(Ptr b,Ptr at,Id c,Id target,const Link& link) noexcept {
    Byte extra{},manual{};
    if(!at||Pointer(at)!=b+cmd::kVtableRva||!Matches(at+cmd::owner,InvalidId)||
       !Matches(at+cmd::template_,InvalidId)||!Matches(at+cmd::orbitable,InvalidId)||
       !Read(at+cmd::orbitable+8,extra)||extra||!Read(at+cmd::is_human_request,manual)||manual||
       c==InvalidId||link.model==InvalidId||target==InvalidId||link.manual>1||Selected(link,target))return false;
    *reinterpret_cast<Id*>(at+cmd::owner)=c;
    *reinterpret_cast<Id*>(at+cmd::template_)=link.model;
    *reinterpret_cast<Id*>(at+cmd::orbitable)=target;
    *reinterpret_cast<Byte*>(at+cmd::orbitable+4)=2;
    *reinterpret_cast<Byte*>(at+cmd::is_human_request)=link.manual;
    return Match(b,at,c,target,link);
}

// Compare the entire template and paid orders around this one Execute.
// Keep the resource and design details local, including in a paired game.
inline Json Pending(Ptr b,Id c,Id f,Id model) {
    fleet_composition::Frame frame;
    frame.fleet=Resolve(b,db::CFleet,rt::CFleet_id,f);
    const auto entry=Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,model);
    std::int64_t size{};
    if(!entry||!frame.fleet||!fleet_composition::Template(b,c,f,frame)||frame.model!=model||
       !Read(entry+ent::CFleetTemplate::fleet_size,size)||size<0)return nullptr;
    Json rows=Json::array(),paid=Json::array();
    for(const auto& [key,row]:frame.rows){
        rows.push_back(Json::array({key.first,key.second,row.templateRows,row.desired,row.items}));
#ifdef M56_PRODUCTION
        for(auto id:row.items){
            const auto item=Resolve(b,db::CConstructionQueueItem,8,id);
            Id queue{};
            if(!item||!Read(item+ent::CConstructionQueueItem::queue,queue)||queue==InvalidId)return nullptr;
            design_pair::Link order{id,queue,InvalidId,InvalidId,0};
            if(!design_pair::yardPayload(b,c,Pointer(item+ent::CConstructionQueueItem::back),order)||
               order.reinforcement!=model||order.stage!=key.second)return nullptr;
            auto details=design_pair::yardState(b,c,id,queue,order.which);
            if(details.is_null())return nullptr;
            paid.push_back(std::move(details));
        }
#else
        if(!row.items.empty())return nullptr;
#endif
    }
    return {{"size",size},{"desired",frame.desired},{"manual",frame.manual},
        {"rows",std::move(rows)},{"paid",std::move(paid)}};
}
} // namespace ai_player::home_base
