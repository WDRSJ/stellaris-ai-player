#include "core/authority.hpp"
#include "domains/action_orders.hpp"
#include <MinHook.h>
#include <array>
#include <atomic>
#include <intrin.h>

// CColonizePlanetFleetOrder's slot 14 owns the landing. Only a successful
// E01910 call can reach E0186B, where the game consumes the first ship.
// Observe that exact edge and the newly linked colony in the same hour.
namespace ai_player::colonization::landing {
struct Entry {
    Address base{},world{},owner{},fleetObject{},shipObject{},planetObject{},orderObject{},payload{};
    Id country{},fleet{},ship{},species{},system{},planet{},order{};
    std::atomic_flag entered=ATOMIC_FLAG_INIT;
    std::atomic_bool published{};
    Evidence evidence;
    Address colonyObject{};
};
namespace {
namespace order=ent::CColonizePlanetFleetOrder;
namespace p=ent::CPlanet;
namespace colony=ent::CColony;
using engine::Read;
constexpr Address Finish=0xe01760,Consume=0xdd1be0;
using FinishFn=Address(*)(Address,Address);
using ConsumeFn=Address(*)(Address,std::uint8_t,std::uint8_t);
std::atomic<FinishFn> nextFinish{};
std::atomic<ConsumeFn> nextConsume{};
std::atomic<Address> installed{},active{};
std::array<std::atomic<std::weak_ptr<Entry>>,512> watched{};
std::atomic_size_t high{};

bool SameActor(const Entry& w) noexcept {
    return w.world&&Pointer(w.base+sdk::glob::g_CurrentGameState)==w.world&&
        authority::Actor(w.base,w.country,w.owner)&&Resolve(w.base,db::CPlanet,rt::CPlanet_id,w.planet)==w.planetObject;
}
bool Original(const Entry& w,Address object,Address fleet) noexcept {
    Id native{},token{},planet{},ship{},species{};
    return object&&w.orderObject==object&&fleet==w.fleetObject&&SameActor(w)&&
        Resolve(w.base,db::CFleet,rt::CFleet_id,w.fleet)==fleet&&
        Pointer(object)==w.base+action_orders::ColonizeTable&&Read(object+ent::CFleetOrder::order_id,native)&&
        native==w.order&&Read(object+0x18,token)&&token==action_orders::ColonizeToken&&
        Read(object+order::planet,planet)&&planet==w.planet&&
        First(w.base,w.country,w.fleet,ship,species)&&ship==w.ship&&species==w.species&&
        Resolve(w.base,db::CShip,rt::CShip_id,ship)==w.shipObject&&
        Pointer(w.shipObject+ent::CShip::colonization_data)==w.payload;
}
bool EmptyPlanet(const Entry& w) noexcept {
    Id carrier{},system{},owner{};
    return Read(w.planetObject+p::coordinate+ent::CCelestialCoordinate::origin,system)&&system==w.system&&
        Read(w.planetObject+p::owner,owner)&&(owner==InvalidId||owner==w.country)&&
        Read(w.planetObject+p::colony,carrier)&&carrier==InvalidId;
}
struct Frame {
    const Entry* watch{};
    Evidence proof;
    Address colonyObject{};
    bool entered{},conflict{};
};
thread_local Frame* current{};
bool NewColony(Frame& f) noexcept {
    const auto& w=*f.watch;
    Id id{},owner{},system{},carrier{},species{},hour{};
    std::uint8_t kind{};
    if(!SameActor(w)||!Read(w.world+rt::CGameState_date_hours,hour)||hour!=f.proof.hours||
       !Read(w.planetObject+p::coordinate+ent::CCelestialCoordinate::origin,system)||system!=w.system||
       !Read(w.planetObject+p::owner,owner)||owner!=w.country||!Read(w.planetObject+p::colony,id)||id==InvalidId)return false;
    const auto ptr=Resolve(w.base,db::CColony,rt::CColony_id,id);
    if(!ptr||!Read(ptr+colony::carrier,carrier)||carrier!=w.planet||
       !Read(ptr+colony::carrier+sizeof(Id),kind)||kind||
       !Read(ptr+colony::colonizing_species,species)||(species!=InvalidId&&species!=w.species))return false;
    if(f.colonyObject&&(f.colonyObject!=ptr||f.proof.colony!=id))return false;
    f.colonyObject=ptr;f.proof.colony=id;
    f.proof.speciesObserved|=species==w.species;
    return true;
}
// Read an actual tombstone, never infer consumption from Resolve returning
// zero. A missing table, unreadable slot or reused slot stays unknown.
bool Consumed(const Entry& w) noexcept {
    const auto refs=engine::OpenReferenceTable(w.base,db::CShip);
    const auto index=w.ship&rt::TPdxRef_index_mask;
    Address ptr{};
    if(!refs.slots||index>=refs.capacity||!Read(refs.slots+Address(index)*rt::TPdxRefDatabase_slot_size+
       rt::TPdxRefDatabase_slot_object,ptr))return false;
    if(!ptr)return true;
    Id id{},flags{};
    return ptr==w.shipObject&&Read(ptr+rt::CShip_id,id)&&id==w.ship&&Read(ptr+0x510,flags)&&(flags&8);
}
Address OnConsume(Address ship,std::uint8_t remove,std::uint8_t battle){
    auto* frame=current;
    const bool exact=frame&&frame->watch&&ship==frame->watch->shipObject&&remove==1&&!battle&&
        reinterpret_cast<Address>(_ReturnAddress())==frame->watch->base+0xe01870;
    if(exact){
        const auto& w=*frame->watch;
        Id first{},species{};
        if(frame->entered||!First(w.base,w.country,w.fleet,first,species)||first!=w.ship||species!=w.species||
           Resolve(w.base,db::CShip,rt::CShip_id,first)!=ship||
           Pointer(ship+ent::CShip::colonization_data)!=w.payload)frame->conflict=true;
        frame->entered=true;
        if(!frame->conflict)NewColony(*frame);
    }
    const auto returned=nextConsume.load()(ship,remove,battle);
    if(exact&&!frame->conflict)frame->proof.consumed=Consumed(*frame->watch);
    return returned;
}
Address RunFinish(Address object,Address fleet,Frame* frame){
    auto* previous=current;
    current=frame;
    __try {return nextFinish.load()(object,fleet);}
    __finally {current=previous;}
}
Address OnFinish(Address object,Address fleet){
    Watch watch;
    Frame sample;
    const auto limit=high.load();
    for(size_t i=0;i<limit;++i){
        auto candidate=watched[i].load().lock();
        if(!candidate||candidate->orderObject!=object||candidate->fleetObject!=fleet||
           !Original(*candidate,object,fleet)||!EmptyPlanet(*candidate))continue;
        std::uint8_t orbitKind{};Id orbit{};
        if(!Read(fleet+0x67c,orbitKind)||orbitKind!=1||!Read(fleet+0x678,orbit)||orbit!=candidate->planet||
           !Read(object+order::progress,sample.proof.work)||sample.proof.work<1000000||
           !Read(candidate->world+rt::CGameState_date_hours,sample.proof.hours)||
           candidate->entered.test_and_set(std::memory_order_acq_rel))continue;
        watch=std::move(candidate);sample.watch=watch.get();break;
    }
    const auto returned=RunFinish(object,fleet,watch?&sample:nullptr);
    if(!watch||!sample.entered||sample.conflict||!NewColony(sample))return returned;
    sample.proof.planet=watch->planet;sample.proof.ship=watch->ship;
    sample.proof.species=watch->species;sample.proof.order=watch->order;
    watch->evidence=sample.proof;watch->colonyObject=sample.colonyObject;
    watch->published.store(true,std::memory_order_release);
    return returned;
}
}
bool Ready(Address b) noexcept {return b&&active.load()==b;}
bool Install(Address b) noexcept {
    Address prior{};
    if(!b||!installed.compare_exchange_strong(prior,b))return Ready(b);
    if(Pointer(b+action_orders::ColonizeTable+14*8)!=b+Finish||
       Pointer(b+action_orders::ColonizeTable+22*8)!=b+0xe01fb0||
       Pointer(b+Finish)!=0x6c894808245c8948ULL||Pointer(b+0xe017d6)!=0x0f010000067cbf80ULL||
       Pointer(b+0xe017ef)!=0xe88b48fff9308ce8ULL||Pointer(b+0xe0184e)!=0x74c084000000bde8ULL||
       Pointer(b+0xe01853)!=0x208f8b485c74c084ULL||Pointer(b+0xe01857)!=0xe8000003208f8b48ULL||
       Pointer(b+0xe0185e)!=0xc03345ff53d1cde8ULL||Pointer(b+0xe0186b)!=0x7e8348fffd0370e8ULL||
       Pointer(b+0xe01910)!=0x74894808245c8948ULL||Pointer(b+0xe01ed2)!=0x8d4cc03202eb01b0ULL||
       Pointer(b+0xe01fb0)!=0x4000000088b98148ULL||Pointer(b+0xe01fb7)!=0xc3c09d0f000f4240ULL||
       Pointer(b+0xd9489d)!=0x4400000320818b48ULL||
       Pointer(b+Consume)!=0x0510818b38ec8348ULL||Pointer(b+0xdd1ecd)!=0x4808000005108b83ULL)return false;
    auto* first=reinterpret_cast<void*>(b+Finish);
    auto* second=reinterpret_cast<void*>(b+Consume);
    void* next{};
    if(MH_CreateHook(first,reinterpret_cast<void*>(&OnFinish),&next)!=MH_OK||!next)return false;
    nextFinish.store(reinterpret_cast<FinishFn>(next));
    next=nullptr;
    if(MH_CreateHook(second,reinterpret_cast<void*>(&OnConsume),&next)!=MH_OK||!next)return false;
    nextConsume.store(reinterpret_cast<ConsumeFn>(next));
    if(MH_EnableHook(second)!=MH_OK)return false;
    if(MH_EnableHook(first)!=MH_OK){MH_DisableHook(second);return false;}
    active.store(b);return true;
}
void Disable() noexcept {
    if(const auto b=active.exchange(0)){
        MH_DisableHook(reinterpret_cast<void*>(b+Finish));
        MH_DisableHook(reinterpret_cast<void*>(b+Consume));
    }
}
bool First(Address b,Id country,Id fleet,Id& ship,Id& species) noexcept {
    const auto f=Resolve(b,db::CFleet,rt::CFleet_id,fleet);
    Id n{},id{},parent{},flags{};std::uint8_t cls{};
    if(!f||!authority::OwnFleet(b,country,fleet)||!engine::Read(f+0x1280,cls)||cls!=action_orders::ColonizerClass||
       !engine::Read(f+ent::CFleet::ships+12,n)||!n||n>65536||!engine::Read(Pointer(f+ent::CFleet::ships),id))return false;
    const auto first=Resolve(b,db::CShip,rt::CShip_id,id);
    if(!first||!engine::Read(first+0xa58,parent)||parent!=fleet||!engine::Read(first+0x510,flags)||(flags&8))return false;
    const auto loaded=action_orders::ColonizingSpecies(b,first);
    if(loaded==InvalidId)return false;
    ship=id;species=loaded;return true;
}
Watch Arm(Address b,Id country,Id fleet,Id ship,Id species,Id system,Id planet,Id native) noexcept {
    try {
        if(!Ready(b)||native==InvalidId||system==InvalidId||planet==InvalidId)return {};
        auto w=std::make_shared<Entry>();
        w->base=b;w->world=Pointer(b+sdk::glob::g_CurrentGameState);
        w->country=country;w->fleet=fleet;w->ship=ship;w->species=species;
        w->planet=planet;w->system=system;w->order=native;
        w->owner=Resolve(b,db::CCountry,rt::CCountry_id,country);
        w->fleetObject=Resolve(b,db::CFleet,rt::CFleet_id,fleet);
        w->shipObject=Resolve(b,db::CShip,rt::CShip_id,ship);
        w->planetObject=Resolve(b,db::CPlanet,rt::CPlanet_id,planet);
        if(!w->planetObject||!w->shipObject||!w->fleetObject||!SameActor(*w)||!EmptyPlanet(*w))return {};
        w->payload=Pointer(w->shipObject+ent::CShip::colonization_data);
        const auto activeOrder=Pointer(w->fleetObject+0x2c8),pending=Pointer(w->fleetObject+0x2d8);
        const auto empty=Pointer(b+0x3358200);
        Id count{};
        if(!empty||!activeOrder||!engine::Read(w->fleetObject+0x2e4,count)||count>100||(count&&!pending))return {};
        for(Id i=activeOrder==empty?1:0;i<=count;++i){
            const auto ptr=i?Pointer(pending+8*(i-1)):activeOrder;
            Id id{};
            if(!ptr||ptr==empty||!engine::Read(ptr+ent::CFleetOrder::order_id,id))return {};
            if(id!=native)continue;
            if(w->orderObject)return {};
            w->orderObject=ptr;
        }
        if(!w->orderObject||!Original(*w,w->orderObject,w->fleetObject))return {};
        for(size_t i=0;i<watched.size();++i){
            auto prior=watched[i].load();
            if(!prior.expired()||!watched[i].compare_exchange_strong(prior,std::weak_ptr<Entry>(w)))continue;
            size_t limit=high.load();
            while(limit<=i&&!high.compare_exchange_weak(limit,i+1)){}
            return w;
        }
    }catch(...){}
    return {};
}
std::optional<Evidence> Read(const Watch& w) noexcept {
    if(w&&w->published.load(std::memory_order_acquire))return w->evidence;
    return {};
}
json Describe(const Watch& w,bool includeSettlement){
    const auto proof=Read(w);
    if(!proof)return nullptr;
    const auto& f=*proof;
    json result={{"landing_order_id",f.order},{"planet_id",f.planet},{"original_ship_id",f.ship},
        {"loaded_species_id",f.species},{"colony_id",f.colony},{"landing_hours",f.hours},
        {"landing_work_raw",std::to_string(f.work)},{"landing_work_observed",true},
        {"landing_species_observed",f.speciesObserved},{"native_landing_confirmed",true},
        {"ship_contribution_confirmed",true},{"ship_consumption_confirmed",f.consumed?json(true):json(nullptr)},
        {"landing_basis","original_order_success_branch_and_new_owned_colony"}};
    if(!includeSettlement)return result;
    if(!SameActor(*w)||Resolve(w->base,db::CColony,rt::CColony_id,f.colony)!=w->colonyObject)return nullptr;
    const auto p=ReadPlanet(w->base,w->country,f.planet);
    if(!p.readable||!p.owned||p.system_id!=w->system||p.colony_id!=f.colony||
       (p.colonizing&&p.species_id!=w->species))return nullptr;
    const bool done=p.established&&!p.colonizing&&p.m3_ready&&p.construction_target_id!=InvalidId;
    result.update({{"completion_confirmed",done},{"colony_established",p.established&&!p.colonizing},
        {"colonizing",p.colonizing},{"construction_target_id",done?json(p.construction_target_id):json(nullptr)}});
    return result;
}
}
