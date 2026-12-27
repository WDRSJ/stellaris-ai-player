#pragma once
#include "domains/design_pair.hpp"
#include <atomic>
#include <map>
#include <memory>

namespace ai_player::fleet_design {
using namespace design_pair;
// 1603E11..1603E20 select the current empire's actual collection for the
// attached template, including shared fleets under the empire's control.
inline Ptr Collection(Ptr b,Ptr actor,Ptr model,Id& owner) noexcept {
    __try{
        owner=reinterpret_cast<Id(*)(Ptr)>(b+0xf40a60)(model);
        if(owner>2)return 0;
        return reinterpret_cast<Ptr(*)(Ptr,Id)>(b+0x7dfce0)(actor,owner);
    }__except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
inline Ptr Hull(Ptr b,Id design,Id stage){
    const auto d=Resolve(b,db::CShipDesign,rt::CShipDesign_id,design);
    Span stages;
    if(!d||!stages.open(d+rt::CShipDesign_stages,32)||stage>=stages.size)return 0;
    return Pointer(stages.data+stage*0x110+rt::CShipGrowthStage_ship_size);
}
}

// DF1A50 changes a ship's requested design. E8FE40 can also permit a
// direct ID rebind at DF1B72. Neither path pays for or executes a refit.
// Restrict observation to F3FEA0's template loop and C150AD's delivery.
namespace ai_player::design_delivery {
using namespace design_pair;
inline constexpr Ptr TargetRva=0xdf1a50;
inline constexpr Ptr TargetOriginal=0x83485618245c8948ULL;
inline std::atomic<Ptr> targetBase{},targetPatch{};
inline bool TargetProfile(Ptr b) noexcept {
    if(!b)return false;
    const Ptr entry=Pointer(b+TargetRva);
    return (entry==TargetOriginal||((entry&255)==0xe9&&targetBase.load()==b&&targetPatch.load()==entry))&&
        Pointer(b+sdk::vt::CShipDesignImplementation+0x38)==b+TargetRva&&
        Pointer(b+sdk::vt::CShipDesignImplementation+0x40)==b+0x2a0310&&
        Pointer(b+0x2a0310)==0xffff0000053481c7ULL&&Pointer(b+0xdf1a81)==0xffff0000053481c7ULL&&
        Pointer(b+0xdf1b63)==0x74c0840009e2d8e8ULL&&Pointer(b+0xdf1b72)==0x50ff000005309e89ULL&&
        Pointer(b+0xdf1b7d)==0x8b48000005349e89ULL&&Pointer(b+0xf3fffb)==0x8b3850ff10558b41ULL;
}
inline bool TargetAvailable(Ptr b) noexcept {
    return b&&targetBase.load()==b&&Pointer(b+TargetRva)==targetPatch.load()&&TargetProfile(b);
}
enum class TargetSource : std::uint8_t { None,Factory,Template };
struct TargetEvent {
    TargetSource source{};
    Id country{},hours{},ship{},fleet{},stage{},installed{},pending{},requested{},after{},next{};
    bool rebound() const noexcept {return installed!=after&&after==requested&&next==InvalidId;}
    bool retainedPending() const noexcept {
        return source==TargetSource::Template&&pending!=InvalidId&&requested!=pending&&requested!=installed&&
            after==installed&&next==pending;
    }
};
struct TargetSample {
    Ptr world{};
    TargetEvent event{};
};
inline TargetSample BeforeTarget(Ptr b,Ptr caller,Ptr impl,Id requested) noexcept {
    if(!b||b!=targetBase.load()||impl<ent::CShip::ship_design_implementation||
       (caller!=b+0xc15328&&caller!=b+0xf40002)||requested==InvalidId)return {};
    const Ptr ship=impl-ent::CShip::ship_design_implementation;
    TargetSample s;
    auto& e=s.event;
    s.world=Pointer(b+sdk::glob::g_CurrentGameState);
    if(!s.world||!Read(s.world+rt::CGameState_date_hours,e.hours)||e.hours>=0x80000000u||
       Pointer(impl)!=b+sdk::vt::CShipDesignImplementation||
       !Read(ship+rt::CShip_id,e.ship)||Resolve(b,db::CShip,rt::CShip_id,e.ship)!=ship||
       !Read(ship+ent::CShip::fleet,e.fleet)||!Read(impl+0x530,e.installed)||e.installed==InvalidId||
       !Read(impl+0x534,e.pending)||!Read(impl+0x52c,e.stage)||e.stage>=32)return {};
    const Ptr fleet=Resolve(b,db::CFleet,rt::CFleet_id,e.fleet);
    const auto valid=[&](Id design) noexcept {
        const Ptr obj=Resolve(b,db::CShipDesign,rt::CShipDesign_id,design);
        Id count{};
        return obj&&Read(obj+rt::CShipDesign_stages+12,count)&&e.stage<count&&count<=32;
    };
    if(!fleet||!Read(fleet+0x44c,e.country)||!authority::OwnFleet(b,e.country,e.fleet)||
       !valid(e.installed)||!valid(requested))return {};
    e.source=caller==b+0xc15328?TargetSource::Factory:TargetSource::Template;
    e.requested=requested;
    return s;
}
// A command allocates its own candidate list before entering native code.
// The callback records one edge per ship without allocations, pointers to
// engine objects or an unbounded history of unrelated gameplay.
struct TargetSlot {
    Id fleet{},stage{},installed{},pending{};
    std::atomic<Id> attempts{};
    std::atomic_bool ready{};
    TargetEvent event{};
};
struct TargetMonitor {
    Ptr world{};
    Id country{},hours{};
    std::map<Id,TargetSlot> rows;
};
inline std::array<std::atomic<std::weak_ptr<TargetMonitor>>,32> targetMonitors;
class TargetWatch {
    std::shared_ptr<TargetMonitor> monitor;
public:
    // Each candidate is {ship, fleet, installed design, stage, pending design}.
    template<class Rows>
    bool Start(Ptr b,Id country,const Rows& rows){
        monitor.reset();
        if(!TargetAvailable(b))return false;
        auto m=std::make_shared<TargetMonitor>();
        m->country=country;
        m->world=Pointer(b+sdk::glob::g_CurrentGameState);
        if(!m->world||!Read(m->world+rt::CGameState_date_hours,m->hours)||m->hours>=0x80000000u)return false;
        for(const auto& [ship,fleet,installed,stage,pending]:rows){
            if(ship==InvalidId||fleet==InvalidId||installed==InvalidId||stage>=32||m->rows.size()>=65536)return false;
            auto [pos,added]=m->rows.try_emplace(ship);
            if(!added)return false;
            auto& row=pos->second;
            row.fleet=fleet;row.stage=stage;row.installed=installed;row.pending=pending;
        }
        if(m->rows.empty())return false;
        for(auto& slot:targetMonitors){
            auto old=slot.load();
            if(old.expired()&&slot.compare_exchange_strong(old,std::weak_ptr<TargetMonitor>(m))){
                monitor=std::move(m);return true;
            }
        }
        return false;
    }
    bool Verified(Id ship,Id fleet,Id stage,Id installed,Id pending,Id requested,Id after,Id next) const noexcept {
        if(!monitor)return false;
        const auto it=monitor->rows.find(ship);
        if(it==monitor->rows.end()||!it->second.ready.load(std::memory_order_acquire))return false;
        const auto& e=it->second.event;
        return e.ship==ship&&e.fleet==fleet&&e.stage==stage&&e.installed==installed&&e.pending==pending&&
            e.requested==requested&&e.after==after&&e.next==next&&it->second.attempts.load()==1;
    }
};
inline bool FinishTarget(Ptr b,Ptr impl,TargetSample& s) noexcept {
    auto& e=s.event;
    if(e.source==TargetSource::None)return false;
    const auto current=BeforeTarget(b,b+(e.source==TargetSource::Factory?0xc15328:0xf40002),impl,e.requested);
    const auto& now=current.event;
    if(now.source!=e.source||current.world!=s.world||now.hours!=e.hours||now.country!=e.country||
       now.ship!=e.ship||now.stage!=e.stage||now.fleet!=e.fleet)return false;
    e.after=now.installed;e.next=now.pending;
    const bool retained=e.retainedPending();
    if(retained){
        // DF1B11 leaves a different pending ID alone if the native
        // comparison of its name, metadata and all stages succeeds.
        if(!Resolve(b,db::CShipDesign,rt::CShipDesign_id,e.pending)||
           Pointer(b+0xdf1b11)!=0x75c0840014ab9ae8ULL||Pointer(b+0xf3c776)!=0x5c8b48fffffec5e9ULL||
           Pointer(b+0xf3c685)!=0x74c084fff537b6e8ULL)return false;
    }else if(e.after==e.installed&&(e.next==e.pending||
             (e.requested==e.installed?e.next!=InvalidId:e.next!=e.requested)))return false;
    if(e.after!=e.installed&&!e.rebound())return false;
    if(e.source==TargetSource::Template)for(auto& slot:targetMonitors){
        auto watch=slot.load().lock();
        if(!watch||watch->world!=s.world||watch->country!=e.country||e.hours<watch->hours)continue;
        const auto it=watch->rows.find(e.ship);
        if(it==watch->rows.end())continue;
        auto& row=it->second;
        if(row.attempts.fetch_add(1)||row.fleet!=e.fleet||row.stage!=e.stage||
           row.installed!=e.installed||row.pending!=e.pending)continue;
        row.event=e;
        row.ready.store(true,std::memory_order_release);
    }
    // Publish an observed no-op to its exact command only. It must not
    // count as a changed target on a prior reinforcement order.
    return !retained;
}
}
