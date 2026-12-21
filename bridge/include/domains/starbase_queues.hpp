#pragma once
#include "sdk/access.hpp"

namespace ai_player::starbase {
// In 4.6.2 both native selectors test the station ship's hull flags.
// 8B3298 / 8B3338 use its CColonyCarrier queue instead of +880 / +884.
// The same choice is made by BDD90B, BDDA3B and BDDB66 on command creation.
struct Queues {
    std::uint32_t construction{engine::InvalidId},ships{engine::InvalidId},carrier{engine::InvalidId};
    bool shipBased{};
};
inline bool EffectiveQueues(std::uintptr_t base,std::uintptr_t station,Queues& out) noexcept {
    using namespace sdk;
    using engine::Pointer;
    using engine::Read;
    using Id=std::uint32_t;
    using Get=Id*(*)(std::uintptr_t,Id*);
    static_assert(kExeTimestamp==0x6b12a621&&ent::CShip::build_queue==0x104&&
        ent::CStarbase::build_queue==0x880&&ent::CStarbase::shipyard_build_queue==0x884&&
        fn::CStarbase_GetShipsBuildQueueRef==0x8b32c0);
    Id ref{},normal{},yard{};
    if(!base||!station||!Read(station+rt::CStarbase_id,ref)||
       engine::Resolve(base,db::CStarbase,rt::CStarbase_id,ref)!=station||
       !Read(station+ent::CStarbase::build_queue,normal)||!Read(station+ent::CStarbase::shipyard_build_queue,yard)||
       Pointer(base+0x8b3220)!=0x74894808245c8948ULL||Pointer(base+0x8b32c0)!=0x74894808245c8948ULL||
       Pointer(base+0x8b3282)!=0x8b00000168838b48ULL||Pointer(base+0x8b3322)!=0x8b00000168838b48ULL||
       Pointer(base+0x8b3298)!=0x06eb00000104838bULL||Pointer(base+0x8b3338)!=0x06eb00000104838bULL||
       Pointer(base+0x8b32a0)!=0x8b4800000880868bULL||Pointer(base+0x8b3340)!=0x8b4800000884868bULL)return false;
    Queues value;
    __try{
        if(reinterpret_cast<Get>(base+0x8b3220)(station,&value.construction)!=&value.construction||
           reinterpret_cast<Get>(base+0x8b32c0)(station,&value.ships)!=&value.ships)return false;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    if(!Read(station+ent::CStarbase::station,value.carrier))return false;
    if(value.construction!=normal||value.ships!=yard){
        const auto ship=engine::Resolve(base,db::CShip,rt::CShip_id,value.carrier);
        Id queue{};
        if(!ship||!Read(ship+ent::CShip::build_queue,queue)||queue!=value.construction||queue!=value.ships)return false;
        value.shipBased=true;
    }
    if(engine::Resolve(base,db::CStarbase,rt::CStarbase_id,ref)!=station)return false;
    out=value;
    return true;
}
}
