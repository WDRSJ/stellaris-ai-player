#include "domains/special_receipt.hpp"
#include "domains/space_station.hpp"
#include "domains/action_orders.hpp"
#include "domains/outpost.hpp"
#include "domains/charge_readback.hpp"
#include "domains/special_entity.hpp"
#include <MinHook.h>
#include <array>
#include <mutex>
#include <intrin.h>

// 4.6.2 PE 6B12A621. D891C2 allocates the native id *before* invoking
// CBuildMegaStructureFleetOrder slot 9 at D89385 / D893AF. This is the only
// place a submitted command may acquire a watch. Never match a later order by
// its owner, date, system or type alone. All hooks always run the game once.
namespace ai_player::special_receipt {
using engine::Read;
using engine::Pointer;
using engine::Resolve;
using engine::InvalidId;
using J=nlohmann::json;
namespace k=sdk::ent::CBuildMegaStructureFleetOrder;
namespace pos=sdk::ent::CCelestialCoordinate;
struct Entry {
    Ptr base{},state{},order{}; // compare addresses only, never dereference a saved order
    Id country{},fleet{},ship{},system{},id=InvalidId,planet=InvalidId;
    Id stationClass{};
    std::string type;
    std::int64_t x{},y{};
    J evidence=J::object();
    bool conflict{};
};
namespace {
std::mutex gate;
std::array<std::weak_ptr<Entry>,256> watches;
thread_local Watch issuing;
enum Phase:unsigned { Pay, Refund, Complete };
using Original=Ptr(*)(Ptr,Ptr);
struct Site {Ptr offset,slot,bytes;};
constexpr std::array sites{
    Site{0xe1b370,0x48,0x6c894808245c8948ULL},
    Site{0xe1b4e0,0x50,0x74894808245c8948ULL},
    Site{0xe1c710,0x70,0x74894808245c8948ULL}};
Original original[3]{};
std::atomic<Ptr> active{};
Ptr installed{},patch[3]{};
void InstallStations(Ptr b) noexcept;
void RemoveStations() noexcept;

bool Builder(const Entry& e,Ptr f) noexcept {
    namespace d=sdk::db;
    namespace rt=sdk::rt;
    namespace ent=sdk::ent;
    Id ship{},fleet{},count{};
    if(!f||!authority::OwnFleet(e.base,e.country,e.fleet)||
       Resolve(e.base,d::CFleet,rt::CFleet_id,e.fleet)!=f||
       !Read(f+ent::CFleet::ships+12,count)||count!=1||
       !Read(Pointer(f+ent::CFleet::ships),ship)||ship!=e.ship)return false;
    auto s=Resolve(e.base,d::CShip,rt::CShip_id,ship);
    return s&&Read(s+ent::CShip::fleet,fleet)&&fleet==e.fleet;
}

struct Observation {
    Watch entry;
    charge::Snapshot funds;
    charge::Snapshot activationFunds;
    bool requoted{};
    J table;
    Id hours{},step{};
    std::int64_t progress{},required{};
    bool siteClear{};
    Id stationShip=InvalidId,stationFleet=InvalidId;
    Id stationDesign=InvalidId,stationStage=InvalidId,createdDesign=InvalidId,createdStage=InvalidId;
    bool creationCalled{},ambiguousCreation{},holderConfirmed{},creationReturnedNull{};
};
bool Clock(Ptr state,Id& hours,Id& step) noexcept {
    Id day{},sub{};
    if(!Read(state+sdk::rt::CGameState_date_hours,hours)||!Read(state+0xc4,day)||
       !Read(state+8,sub)||sub>=10||day>(UINT32_MAX-sub)/10)return false;
    step=day*10+sub;
    return true;
}

std::optional<Id> Entity(const Entry& e){
    if(e.stationClass==action_orders::OutpostClass){
        if(outpost::PrimaryStar(e.base,e.system)!=e.planet)return {};
        const auto system=space::ReadSystem(e.base,e.country,e.system);
        Id owner{},count{},existing{};
        if(!system.known||!system.readable||!system.system||
           !Read(system.system+sdk::rt::CGalacticObject_owner,owner))return {};
        if(owner==InvalidId){
            const auto list=system.system+sdk::ent::CGalacticObject::starbases;
            if(!Read(list+sdk::rt::CPdxArray_count,count))return {};
            if(!count||(Read(Pointer(list+sdk::rt::CPdxArray_data),existing)&&existing==InvalidId))return InvalidId;
            return {};
        }
        if(owner!=e.country)return {};
        const auto id=outpost::Landed(e.base,system);
        return id==InvalidId?std::nullopt:std::optional<Id>(id);
    }
    if(e.stationClass){
        const auto planet=Resolve(e.base,sdk::db::CPlanet,sdk::rt::CPlanet_id,e.planet);
        Id ref{},owner{},origin{};std::uint8_t cls{};
        if(!planet||!Read(planet+sdk::ent::CPlanet::shipclass_orbital_station,ref)||
           !Read(planet+sdk::ent::CPlanet::coordinate+pos::origin,origin)||origin!=e.system)return {};
        if(ref==InvalidId)return InvalidId;
        const auto f=Resolve(e.base,sdk::db::CFleet,sdk::rt::CFleet_id,ref);
        if(!f||!Read(f+sdk::ent::CFleet::ship_class,cls)||cls!=e.stationClass||
           !Read(f+0x44c,owner)||owner!=e.country)return {};
        return ref;
    }
    return special_entity::Find(e.base,space::ReadSurveyState(e.base,e.country,e.system),e.type,e.planet);
}
bool LinkStation(const Entry& w,Id ship,Id fleet,Id entity,J& out){
    if(ship==InvalidId||fleet==InvalidId||entity==InvalidId||!w.stationClass)return false;
    const auto vessel=Resolve(w.base,sdk::db::CShip,sdk::rt::CShip_id,ship);
    const auto deployed=Resolve(w.base,sdk::db::CFleet,sdk::rt::CFleet_id,fleet);
    Id assigned{},owner{},count{};
    if(!vessel||!deployed||!Read(vessel+sdk::ent::CShip::fleet,assigned)||assigned!=fleet||
       !Read(deployed+0x44c,owner)||owner!=w.country||!Read(deployed+sdk::ent::CFleet::ships+12,count)||
       !count||count>8192)return false;
    const auto members=Pointer(deployed+sdk::ent::CFleet::ships);
    if(!members)return false;
    unsigned linked{};
    for(Id i=0;i<count;++i){
        Id id{};if(!Read(members+i*4,id))return false;
        if(id==ship)++linked;
    }
    Id check{};
    if(linked!=1||Pointer(deployed+sdk::ent::CFleet::ships)!=members||
       !Read(deployed+sdk::ent::CFleet::ships+12,check)||check!=count||
       Resolve(w.base,sdk::db::CShip,sdk::rt::CShip_id,ship)!=vessel||
       Resolve(w.base,sdk::db::CFleet,sdk::rt::CFleet_id,fleet)!=deployed)return false;
    const bool star=w.stationClass==action_orders::OutpostClass;
    if(star){
        const auto starbase=Resolve(w.base,sdk::db::CStarbase,sdk::rt::CStarbase_id,entity);
        Id station{};
        if(!starbase||!Read(starbase+sdk::ent::CStarbase::station,station)||station!=ship)return false;
        out["starbase_id"]=entity;
    }else if(entity!=fleet)return false;
    out.update({{"owned_entity_id",entity},{"entity_kind",star?"starbase":"orbital_station_fleet"},
        {"owner_country_id",owner},{"station_ship_id",ship},{"station_fleet_id",fleet},
        {"native_station_link_confirmed",true},{"builder_attribution_confirmed",true}});
    return true;
}
J ResourceTable(Ptr base,Ptr order,bool station=false) {
    const auto db=Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto defs=Pointer(db+sdk::rt::TGameDatabase_items);
    const auto table=Pointer(order+(station?0x590:k::resources)),data=Pointer(table);
    Id count{},n{};
    if(!defs||!data||!Read(db+sdk::rt::TGameDatabase_count,count)||count==0||count>4096||
       !Read(table+12,n)||n!=count)return nullptr;
    J entries=J::object();
    for(Id i=0;i<count;++i){
        std::int64_t raw{};
        if(!Read(data+8*i,raw)||raw<0)return nullptr;
        if(!raw)continue;
        auto key=engine::DefinitionKey(Pointer(defs+8*i));
        if(key.empty()||entries.contains(key))return nullptr;
        entries[key]=std::to_string(raw);
    }
    return Read(table+12,n)&&n==count&&Pointer(table)==data?entries:J(nullptr);
}

Observation Begin(Phase phase,Ptr order,Ptr fleet,Ptr caller){
    auto b=active.load();
    if(!b||!order||Pointer(order)!=b+action_orders::MegaTable)return {};
    Id id{},system{},token{},planet{};
    std::int64_t x{},y{};
    if(!Read(order+sdk::ent::CFleetOrder::order_id,id)||id==InvalidId||
       !Read(order+0x18,token)||token!=action_orders::MegaToken||
       !Read(order+k::coordinate+pos::origin,system)||!Read(order+k::planet,planet)||
       !Read(order+k::coordinate+pos::x,x)||!Read(order+k::coordinate+pos::y,y))return {};
    Watch w;
    {
        std::lock_guard lock(gate);
        if(phase==Pay){
            if(!issuing||(caller!=b+0xd89388&&caller!=b+0xd893b2))return {};
            w=issuing;
        }else for(const auto& slot:watches){
            if(auto p=slot.lock();p&&p->order==order&&p->id==id){
                if(w)return {};
                w=std::move(p);
            }
        }
        if(!w||w->conflict||w->base!=b||w->state!=Pointer(b+sdk::glob::g_CurrentGameState)||
           w->system!=system||!Builder(*w,fleet)||
           w->type!=engine::DefinitionKey(Pointer(order+k::type)))return {};
        if(phase==Pay){
            if(w->order){w->conflict=true;return {};}
            w->order=order;w->id=id;w->x=x;w->y=y;w->planet=planet;
        }else if(w->x!=x||w->y!=y||w->planet!=planet)return {};
    }
    Observation t;
    if(!Clock(w->state,t.hours,t.step))return {};
    if(phase==Complete){
        // E1C857 creates the entity, E1CA4B can immediately replace it
        // with a waystation via a scripted completion effect.
        auto p=space::ReadFleetPosition(b,fleet);
        auto type=Pointer(order+k::type);
        if(!p.readable||p.in_ftl||p.system_id!=system||Pointer(fleet+0x2c8)!=order||
           !Read(order+k::progress,t.progress)||t.progress<0||
           !Read(type+0x5b0,t.required)||t.required<0)return {};
        t.siteClear=Entity(*w)==InvalidId;
    }else{
        t.funds=charge::Read(b,w->state,w->country);
        if(phase==Refund)t.table=ResourceTable(b,order);
    }
    t.entry=std::move(w);
    return t;
}

void End(Phase phase,Observation& t,Ptr order,Ptr fleet){
    auto& w=*t.entry;
    Id hours{},step{};
    if(active.load()!=w.base||Pointer(w.base+sdk::glob::g_CurrentGameState)!=w.state||
       !Clock(w.state,hours,step)||hours!=t.hours||step!=t.step||!Builder(w,fleet))return;
    J out=J::object();
    if(phase==Complete){
        auto id=Entity(w);
        out["native_finish_step"]=step;
        out["native_finish_hours"]=hours;
        out["work_raw"]=std::to_string(t.progress);
        out["required_work_raw"]=std::to_string(t.required);
        if(w.stationClass){
            out["site_clear_before_finish"]=t.siteClear;
            out["native_station_create_called"]=t.creationCalled;
            out["native_station_holder_verified"]=t.holderConfirmed;
            out["native_station_finish_without_creation"]=StationReady(w.base)&&!t.ambiguousCreation&&
                (!t.creationCalled||(t.holderConfirmed&&t.creationReturnedNull));
            out["native_station_create_returned"]=t.creationCalled&&!t.ambiguousCreation&&t.holderConfirmed&&
                t.stationShip!=InvalidId&&t.stationFleet!=InvalidId;
            if(t.stationDesign!=InvalidId&&t.stationStage<32){
                out["requested_station_design_id"]=t.stationDesign;
                out["requested_station_stage_index"]=t.stationStage;
            }
            if(out.at("native_station_create_returned")==true){
                out["created_station_ship_id"]=t.stationShip;
                out["created_station_fleet_id"]=t.stationFleet;
                if(t.createdDesign!=InvalidId&&t.createdStage<32){
                    out["created_station_design_id"]=t.createdDesign;
                    out["created_station_stage_index"]=t.createdStage;
                    if(out.contains("requested_station_design_id"))
                        out["station_design_preserved"]=t.stationDesign==t.createdDesign&&t.stationStage==t.createdStage;
                }
                if(t.siteClear&&id)LinkStation(w,t.stationShip,t.stationFleet,*id,out);
            }
        }else if(t.siteClear&&id&&*id!=InvalidId){
            out["owned_entity_id"]=*id;
            out["entity_kind"]=w.type=="waystation_megastructure"?"waystation":"megastructure";
            out["builder_attribution_confirmed"]=true;
        }
    }else{
        // Slot 9 computes the actual table and calls 8E1B00. Slot 10 calls
        // 8E1D70 and then zeroes the same table. Read it on the correct side.
        auto funds=charge::Read(w.base,w.state,w.country);
        auto table=ResourceTable(w.base,order,w.stationClass!=0);
        const bool payment=phase==Pay;
        const auto& amounts=payment?table:t.table;
        if(payment&&w.stationClass){
            // OnStart returns a previous reservation before pricing the
            // holder again. A net-zero change can hide both transactions.
            // If the optional intermediate sample is unavailable, only a
            // verified empty old table permits the one-window comparison.
            const bool prior=t.table.is_object();
            out["station_requote_observed"]=t.requoted;
            out["station_previous_reservation_raw"]=t.table;
            if(!t.requoted&&(!prior||!t.table.empty()))return;
            if(t.requoted&&prior&&!t.table.empty()){
                auto released=charge::Compare(t.activationFunds,t.funds,t.table);
                out["station_release_credit_raw"]=released.at("stockpile_delta_raw");
                out["station_release_matches_reservation"]=released.at("charge_matches_quote");
            }
        }
        const auto& preDebit=t.requoted?t.activationFunds:t.funds;
        auto observed=payment?charge::Compare(preDebit,funds,amounts):charge::Compare(funds,t.funds,amounts);
        bool verified=amounts.is_object()&&!amounts.empty()&&observed.at("charge_matches_quote")==true&&
                      (payment||(table.is_object()&&table.empty()));
        if(payment)out["zero_cost_confirmed"]=amounts.is_object()&&amounts.empty()&&
            observed.at("charge_matches_quote")==true&&observed.at("stockpile_delta_raw").is_object()&&
            observed.at("stockpile_delta_raw").empty();
        out[payment?"charge_confirmed":"refund_confirmed"]=verified;
        out[payment?"payment_step":"refund_step"]=step;
        out[payment?"payment_hours":"refund_hours"]=hours;
        out[payment?"native_cost_raw":"native_refund_raw"]=amounts;
        out[payment?"debit_raw":"credit_raw"]=observed.at("stockpile_delta_raw");
        if(!payment){
            out["refund_window"]=w.stationClass?"native_station_order_refund":"native_special_order_slot_10";
            out["reserved_table_cleared"]=table.is_object()&&table.empty();
            out["refund_status"]=verified?"credited_reserved_amount":"unverified";
            if(verified)out["refund_raw"]=amounts;
            else if(w.stationClass&&amounts.is_object()&&amounts.empty()&&out.at("reserved_table_cleared")==true&&
                    observed.at("charge_matches_quote")==true&&out.at("credit_raw").is_object()&&out.at("credit_raw").empty()){
                // A queued station has not reached slot 11 yet. State only
                // the observed empty reservation, including after a reload.
                out["refund_status"]="no_reserved_resources";
                out["refund_raw"]=J::object();
                out["no_credit_confirmed"]=true;
            }
            // The amount handed to 8E1D70 is a reservation, not evidence
            // that a capped stockpile actually received that amount. Keep
            // observed partial or zero credits distinct from unreadable data.
            else if(out.at("reserved_table_cleared")==true&&amounts.is_object()&&!amounts.empty()&&
                    observed.contains("unquoted_delta_raw")&&observed.at("unquoted_delta_raw").empty()&&
                    out.at("credit_raw").is_object()&&out.at("credit_raw").size()==amounts.size()){
                J credited=J::object();
                bool bounded=true;
                for(const auto& [key,amount]:amounts.items()){
                    const auto& delta=out.at("credit_raw").at(key);
                    const auto added=std::stoll(delta.get_ref<const std::string&>());
                    if(added<0||added>std::stoll(amount.get_ref<const std::string&>())){bounded=false;break;}
                    if(added)credited[key]=delta;
                }
                if(bounded){
                    out["refund_confirmed"]=!credited.empty();
                    out["refund_status"]=credited.empty()?"no_stockpile_credit":"partial_stockpile_credit";
                    out["refund_raw"]=std::move(credited);
                }
            }
        }
    }
    std::lock_guard lock(gate);
    if(phase==Pay&&w.stationClass){
        const auto count=w.evidence.value("station_activation_count",0u);
        out["station_activation_count"]=count+1;
        if(count&&t.requoted&&t.table.is_object()&&w.evidence.contains("native_cost_raw")&&
           t.table==w.evidence.at("native_cost_raw")&&step>=w.evidence.value("payment_step",UINT32_MAX)&&
           !w.evidence.contains("refund_step")&&!w.evidence.contains("native_finish_step")){
            if(count==1){
                w.evidence["first_station_payment_step"]=w.evidence.at("payment_step");
                w.evidence["first_station_cost_raw"]=w.evidence.at("native_cost_raw");
            }
            w.evidence.erase("station_release_credit_raw");
            w.evidence.erase("station_release_matches_reservation");
            w.evidence.update(out);
            return;
        }
    }
    if(w.evidence.contains(phase==Pay?"payment_step":phase==Refund?"refund_step":"native_finish_step")||
       (phase==Complete&&w.evidence.contains("refund_step"))||
       (phase==Refund&&w.evidence.contains("native_finish_step")))w.conflict=true;
    else w.evidence.update(out);
}
template<Phase phase> Ptr Observe(Ptr order,Ptr fleet){
    Observation t;
    try { t=Begin(phase,order,fleet,reinterpret_cast<Ptr>(_ReturnAddress())); } catch(...) {}
    const Ptr result=original[phase](order,fleet);
    if(t.entry)try{End(phase,t,order,fleet);}catch(...){}
    return result;
}
#include "space_station_receipt.inc"
}
Capture::Capture(const Watch& next) noexcept : saved(std::move(issuing)) {issuing=next;}
Capture::~Capture(){issuing=std::move(saved);}
bool Ready(Ptr b) noexcept {
    if(!b||active.load()!=b)return false;
    for(unsigned i=0;i<sites.size();++i)
        if(Pointer(b+sites[i].offset)!=patch[i]||
           Pointer(b+action_orders::MegaTable+sites[i].slot)!=b+sites[i].offset)return false;
    return true;
}
void Remove() noexcept {
    RemoveStations();
    if(active.exchange(0))for(auto s:sites)MH_DisableHook(reinterpret_cast<void*>(installed+s.offset));
}
bool Install(Ptr b) noexcept {
    if(!b||installed)return Ready(b);
    if(!special_native::Available(b)||Pointer(b+0xd89385)!=0x8f8d4856eb4850ffULL||
       Pointer(b+0xd893af)!=0x8b480e8b494850ffULL||Pointer(b+0xe1d210)!=0xb0888b4830418b48ULL||
       !special_native::Calls(b,0xe1b433,0x8e1b00)||
       !special_native::Calls(b,0xe1b56e,0x8e1d70)||!special_native::Calls(b,0xe1c857,0x3087b0)||
       !special_native::Calls(b,0xe1ca4b,0xe6aa30))return false;
    for(auto s:sites)if(Pointer(b+s.offset)!=s.bytes||
       Pointer(b+action_orders::MegaTable+s.slot)!=b+s.offset)return false;
    installed=b;
    constexpr Original hooks[]={Observe<Pay>,Observe<Refund>,Observe<Complete>};
    for(unsigned i=0;i<sites.size();++i){
        auto at=reinterpret_cast<void*>(b+sites[i].offset);
        void* next{};
        if(MH_CreateHook(at,reinterpret_cast<void*>(hooks[i]),&next)!=MH_OK||!next)break;
        original[i]=reinterpret_cast<Original>(next);
        if(MH_EnableHook(at)!=MH_OK)break;
        patch[i]=Pointer(b+sites[i].offset);
        if((patch[i]&255)!=0xe9)break;
        if(i+1==sites.size()){active.store(b);InstallStations(b);return true;}
    }
    for(unsigned i=0;i<sites.size();++i)if(original[i])
        MH_DisableHook(reinterpret_cast<void*>(b+sites[i].offset));
    return false;
}

Watch Arm(Ptr b,Id c,Id f,Id s,Id system,const std::string& type){
    if(!Ready(b)||type.empty()||s==InvalidId||system==InvalidId)return {};
    auto w=std::make_shared<Entry>();
    w->base=b;w->state=Pointer(b+sdk::glob::g_CurrentGameState);
    w->country=c;w->fleet=f;w->ship=s;w->system=system;w->type=type;
    if(!w->state||!Builder(*w,Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,f)))return {};
    std::lock_guard lock(gate);
    for(auto& slot:watches)if(slot.expired()){slot=w;return w;}
    return {};
}
// After reloading, a live order can be cancelled without a local enqueue
// watch. Bind the exact pointer and coordinates before the request. Never
// synthesize a historical payment from a current reservation.
Watch WatchExisting(Ptr b,Id c,Id f,Id s,const space::OrderSnapshot& order){
    const auto native=order.id,system=order.target_system_id;
    const bool station=order.station&&order.holder_kind==0&&order.holder_id!=InvalidId&&
        (order.station_class==5||order.station_class==6||order.station_class==9||
         (order.outpost&&order.station_class==action_orders::OutpostClass));
    if(station==bool(order.mega_type)||system==InvalidId)return {};
    auto type=station?space::OrbitalClass(b,order.station_class):engine::DefinitionKey(order.mega_type);
    if(order.outpost)type="outpost";
    else if(station){
        if(!type.starts_with("shipclass_"))return {};
        type.erase(0,10);
    }
    auto w=station?ArmStation(b,c,f,s,system,order.holder_id,type,order.station_class):Arm(b,c,f,s,system,type);
    if(!w||native==InvalidId)return {};
    auto fleet=Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,f);
    Id count{};
    if(!fleet||!Read(fleet+0x2e4,count)||count>fleet_native::QueueLimit)return {};
    Ptr selected{};
    for(Id i=0;i<=count;++i){
        auto ptr=i?Pointer(Pointer(fleet+0x2d8)+8*(i-1)):Pointer(fleet+0x2c8);
        Id id{},target{};
        if(!ptr||Pointer(ptr)!=b+(station?action_orders::StationTable:action_orders::MegaTable)||
           !Read(ptr+sdk::ent::CFleetOrder::order_id,id)||id!=native)continue;
        if(selected)return {};
        if(station){
            space::OrderSnapshot live;
            if(!space::ReadOrderForReceipt(b,ptr,!i,live)||!live.station||live.outpost!=order.outpost||live.holder_kind||
               live.station_class!=order.station_class||live.holder_id!=order.holder_id||live.target_system_id!=system)return {};
            selected=ptr;
            continue;
        }
        if(!Read(ptr+k::coordinate+pos::origin,target)||target!=system||
           engine::DefinitionKey(Pointer(ptr+k::type))!=type||
           !Read(ptr+k::planet,w->planet)||!Read(ptr+k::coordinate+pos::x,w->x)||!Read(ptr+k::coordinate+pos::y,w->y))return {};
        selected=ptr;
    }
    if(!selected)return {};
    std::lock_guard lock(gate);
    for(const auto& slot:watches)if(auto other=slot.lock();other&&other->order==selected&&
       other->id==native&&other->state==w->state&&!other->conflict&&other->fleet==f&&other->ship==s&&
       other->country==c&&other->system==system&&other->type==type&&other->stationClass==w->stationClass&&
       other->x==w->x&&other->y==w->y&&other->planet==w->planet)return other;
    w->order=selected;w->id=native;
    return w;
}
bool Matches(const Watch& w,Id native) noexcept {
    std::lock_guard lock(gate);
    return w&&!w->conflict&&w->order&&w->id==native&&native!=InvalidId;
}
bool HasTerminalEvidence(const Watch& w){
    if(!w)return false;
    std::lock_guard lock(gate);
    return w->order&&!w->conflict&&(w->evidence.contains("native_finish_step")||w->evidence.contains("refund_step"));
}
void RefreshStation(const Watch& w){
    if(!w)return;
    Id ship=InvalidId,fleet=InvalidId;
    bool ended{};
    {
        std::lock_guard lock(gate);
        if(w->conflict||!w->order||!w->stationClass||w->base!=active.load()||
           Pointer(w->base+sdk::glob::g_CurrentGameState)!=w->state)return;
        const auto& e=w->evidence;
        ended=(e.contains("refund_step")&&!e.contains("native_finish_step"))||
              (e.contains("native_finish_step")&&e.value("native_station_finish_without_creation",false));
        if(ended){if(e.value("native_order_removed",false))return;}
        else{
            if(!e.contains("native_finish_step")||!e.value("site_clear_before_finish",false)||
               !e.value("native_station_create_returned",false)||e.value("native_station_link_confirmed",false))return;
            ship=e.value("created_station_ship_id",InvalidId);fleet=e.value("created_station_fleet_id",InvalidId);
        }
    }
    J observed=J::object();
    if(ended){
        const auto f=space::ReadFleet(w->base,w->country,w->fleet,w->ship);
        if(!f.readable||!f.controlled||!f.owned||!f.orders_readable||f.orders.size()!=f.order_count||
           f.fleet_id!=w->fleet||f.ship_id!=w->ship)return;
        for(const auto& order:f.orders)if(order.id==w->id)return;
        observed["native_order_removed"]=true;
    }else{
        const auto entity=Entity(*w);
        if(!entity||!LinkStation(*w,ship,fleet,*entity,observed))return;
    }
    std::lock_guard lock(gate);
    if(!w->conflict&&w->base==active.load()&&Pointer(w->base+sdk::glob::g_CurrentGameState)==w->state)
        w->evidence.update(observed);
}
J Describe(const Watch& w){
    std::lock_guard lock(gate);
    J out={{"builder_attribution_confirmed",false},{"charge_confirmed",false},
           {"refund_confirmed",false},{"completion_confirmed",false}};
    if(!w||!w->order||w->conflict){
        out["receipt_status"]=w&&w->conflict?"conflict":"unobserved";
        return out;
    }
    out.update(w->evidence);
    out["builder_ship_id"]=w->ship;
    out["builder_fleet_id"]=w->fleet;
    out["target_system_id"]=w->system;
    out["type"]=w->type;
    if(w->stationClass)out["station_class"]=w->stationClass;
    if(w->stationClass==action_orders::OutpostClass)out["primary_star_id"]=w->planet;
    out["native_order_id"]=w->id;
    if(w->planet!=InvalidId)out["planet_id"]=w->planet;
    if(!w->stationClass)out["position_raw"]={{"origin",w->system},{"x",std::to_string(w->x)},{"y",std::to_string(w->y)}};
    else out["charge_pending"]=!out.contains("payment_step")&&!out.contains("refund_step");
    if(out.contains("payment_step"))out["charge_window"]=w->stationClass?"native_station_activation":"special_native_enqueue";
    if(out.contains("refund_step")){
        out["refund_matches_debit"]=out.at("charge_confirmed")==true&&out.contains("refund_raw")
            ?J(out.at("debit_raw")==out.at("credit_raw")):J(nullptr);
    }
    out["completion_confirmed"]=out.at("builder_attribution_confirmed")==true&&
        (out.at("charge_confirmed")==true||out.value("zero_cost_confirmed",false))&&!out.contains("refund_step");
    return out;
}
bool StationReady(Ptr b) noexcept {
    if(!b||stationActive.load()!=b||!Ready(b)||!createPatch||Pointer(b+0xebb5d0)!=createPatch)return false;
    for(unsigned i=0;i<stationSites.size();++i)
        if(Pointer(b+stationSites[i].offset)!=stationPatch[i])return false;
    return true;
}
Watch ArmStation(Ptr b,Id c,Id f,Id s,Id system,Id planet,const std::string& type,Id cls){
    if(!StationReady(b)||planet==InvalidId||(cls!=5&&cls!=6&&cls!=9&&cls!=action_orders::OutpostClass))return {};
    if(cls==action_orders::OutpostClass&&(type!="outpost"||outpost::PrimaryStar(b,system)!=planet))return {};
    auto w=Arm(b,c,f,s,system,type);
    if(!w)return {};
    std::lock_guard lock(gate);
    w->stationClass=cls;w->planet=planet;
    return w;
}
}
