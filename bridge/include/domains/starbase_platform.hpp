#pragma once
#include "domains/design_pair.hpp"

// Platform builds use the station queue. The native selector at CDFB03
// requests class 7, and CDFBC2..CDFC21 constructs the dedicated payload.
// These are neither the mobile shipyard nor the level-upgrade payload.
namespace ai_player::starbase::platform {
using namespace design_pair;
inline constexpr Ptr BuildTable=0x2599030, Refitting=0x2598ed0;
inline constexpr std::uint8_t Class=7;
inline bool Payload(Ptr b,Ptr p,J& out){
    const auto table=Pointer(p);
    const bool upgrading=table==b+Refitting;
    if(!upgrading&&table!=b+BuildTable)return false;
    Id id{},design{},ship{},stage{};
    if(upgrading){
        if(!Read(p+8,design)||!Read(p+0xc,id)||!Read(p+0x10,ship)||ship==InvalidId)return false;
        out["ship_id"]=ship;
    }else{
        std::uint8_t cls{};
        if(Pointer(p+8)!=b+sdk::vt::CShipDesignImplementation||
           !Read(p+8+rt::CShipDesignImplementation_ship_class,cls)||cls!=Class||
           !Read(p+8+rt::CShipDesignImplementation_design,design)||!Read(p+0x540,id)||!Read(p+8+0x52c,stage))return false;
        out["stage_index"]=stage;
    }
    if(design==InvalidId||id==InvalidId)return false;
    out.update({{"category",upgrading?"platform_refit":"platform"},{"construction_key",std::to_string(design)},
                {"starbase_id",id},{"design_id",design}});
    return true;
}
inline Ptr Hull(Ptr def){
    auto stage=Pointer(def+rt::CShipDesign_stages);
    return stage?Pointer(stage+rt::CShipGrowthStage_ship_size):0;
}
inline bool Designs(Ptr b,Ptr actor,const std::string& key,const auto& each){
    Span list;
    auto at=actor+ent::CCountry::ship_design_collection+ent::CShipDesignCollection::ship_design+rt::CPdxArray_data;
    if(!list.open(at))return false;
    for(Id i=0;i<list.size;++i){
        Id id{},type{};
        if(!Read(list.data+4*i,id))return false;
        if(id==InvalidId||(!key.empty()&&std::to_string(id)!=key))continue;
        const auto def=Resolve(b,db::CShipDesign,rt::CShipDesign_id,id);
        if(!def||!Read(def+ent::CShipDesign::ship_owner_type,type)||type)continue;
        auto hull=Hull(def);
        std::uint8_t cls{};
        if(hull&&Read(hull+0x9f8,cls)&&cls==Class)each(def,std::to_string(id));
    }
    return list.stable(at);
}
// C18C59..C18CA8 attaches the completed hull to the station ship's
// own fleet. Read both ends of the ship/fleet association, including the
// installed ID rather than the pending upgrade reference at +534.
inline J Roster(Ptr b,Id c,Ptr station){
    Id main{},fleet{};
    if(!Read(station+ent::CStarbase::station,main))return nullptr;
    auto obj=Resolve(b,db::CShip,rt::CShip_id,main);
    if(!obj||!Read(obj+ent::CShip::fleet,fleet))return nullptr;
    auto f=Resolve(b,db::CFleet,rt::CFleet_id,fleet);
    Id owner{};
    if(!f||!Read(f+0x44c,owner)||owner!=c)return nullptr;
    const auto at=f+ent::CFleet::ships;
    Span ships;
    if(!ships.open(at,65536))return nullptr;
    bool present=false;
    J attached=J::array();
    for(Id i=0;i<ships.size;++i){
        Id ship{},back{},design{},stage{},upgrade{};
        std::uint8_t cls{};
        if(!Read(ships.data+i*4,ship))return nullptr;
        if(ship==main){present=true;continue;}
        auto hull=Resolve(b,db::CShip,rt::CShip_id,ship);
        auto impl=hull+ent::CShip::ship_design_implementation;
        if(!hull||!Read(hull+ent::CShip::fleet,back)||back!=fleet||!Read(impl+rt::CShipDesignImplementation_ship_class,cls))return nullptr;
        if(cls!=Class)continue;
        if(!Read(impl+rt::CShipDesignImplementation_design,design)||!Read(impl+0x52c,stage)||!Read(impl+0x534,upgrade))return nullptr;
        attached.push_back({{"fleet_id",fleet},{"ship_id",ship},{"design_id",design},{"stage_index",stage},
                            {"upgrade_design_id",upgrade==InvalidId?J(nullptr):J(upgrade)}});
    }
    return present&&ships.stable(at)?attached:J(nullptr);
}
using Ticket=std::shared_ptr<colonizer_build::Launch>;
Ticket Arm(Id country,const J& receipt,bool paired);
bool Confirm(Ptr b,Id country,Ptr station,const J& order,const Ticket& ticket,J& out);
}
