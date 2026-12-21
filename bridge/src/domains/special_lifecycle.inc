// 4.6.2 / 6B12A621. These are passive observers of the game's stage
// transitions. No observer initiates a command or writes to a game object.
#include <MinHook.h>
#include <intrin.h>
namespace ai_player::special_native::upgrade {
namespace lifecycle {
namespace m=ent::CMegaStructure;
namespace u=ent::SMegaStructureUpgrade;
namespace q=ent::CConstructionQueue;
enum class Event { None,Finished,Conversion,OwnerCleared,Dismantled,Abort,RuleAbort };
struct Result {
    Event event{};
    Id hours{InvalidId},created{InvalidId};
    Address createdObject{};
    std::int64_t progress{},required{};
    bool killed{},spawned{},ambiguous{},daily{};
    json refund;
};
struct Anchor {
    Address world{},object{},owner{},type{},target{},queueObject{};
    Id id{InvalidId},country{InvalidId},planet{InvalidId},system{InvalidId},queue{InvalidId};
    std::int64_t x{},y{};
    bool upgrade{};
};
}
struct Observation {
    lifecycle::Anchor origin;
    std::atomic_flag publishing=ATOMIC_FLAG_INIT;
    std::atomic_bool ready{};
    lifecycle::Result result;
    void Publish(lifecycle::Result sample) noexcept {
        if(publishing.test_and_set(std::memory_order_acq_rel))return;
        result=std::move(sample);
        ready.store(true,std::memory_order_release);
    }
};
namespace lifecycle {
using Watches=std::vector<std::shared_ptr<Observation>>;
std::array<std::atomic<std::weak_ptr<Observation>>,1024> slots{};
std::atomic_size_t high{};
std::atomic<Address> installed{};
constexpr Address Finish=0xeab1e0,Create=0xea3c10,Kill=0xea9710,Transfer=0xea4d70,Abort=0xea9570;
constexpr Address AbortScript=0xe6f7f0;
using Unary=Address(*)(Address);
using AbortEffect=Address(*)(Address,Address,Address,Address);
using Assign=Address(*)(Address,Address);
using Spawn=Address(*)(Address,Address,Address,Address,Address,Address);
std::atomic<Unary> finish{},kill{},abortCall{};
std::atomic<AbortEffect> abortScript{};
std::atomic_bool beforeAbortScript{};
std::atomic<Assign> transfer{};
std::atomic<Spawn> spawn{};
std::atomic_bool finishing{},creating{},killing{},transferring{},aborting{};

// EA92D1 and EA933F write and pay this particular object's dismantle
// table. EA9641 uses it for the reverse transfer before firing scripts.
// It is unrelated to the builder's reservation or the upgrade's quote.
json DismantlePrice(Address b,Address object){
    const auto db=Pointer(b+glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto definitions=Pointer(db+rt::TGameDatabase_items);
    const auto table=Pointer(object+0x1e0),data=Pointer(table);
    Id count{},n{};
    if(!db||!definitions||!table||!data||!Read(db+rt::TGameDatabase_count,count)||
       !count||count>4096||!Read(table+12,n)||n!=count)return nullptr;
    json result=json::object();
    for(Id i=0;i<count;++i){
        std::int64_t amount{};
        if(!Read(data+8*i,amount)||amount<0)return nullptr;
        if(!amount)continue;
        const auto def=Pointer(definitions+8*i);
        Id index{};
        if(!def||!Read(def+8,index)||index!=i)return nullptr;
        const auto key=engine::DefinitionKey(def);
        if(key.empty()||result.contains(key))return nullptr;
        result[key]=std::to_string(amount);
    }
    return Read(table+12,n)&&n==count&&Pointer(table)==data&&Pointer(object+0x1e0)==table&&
        Pointer(db+rt::TGameDatabase_items)==definitions?result:json(nullptr);
}
json Refund(const charge::Snapshot& pre,const charge::Snapshot& post,const json& amounts,bool beforeScript=false){
    const auto check=charge::Compare(post,pre,amounts.is_object()?amounts:json::object());
    const bool quoted=amounts.is_object()&&!amounts.empty();
    const auto& verdict=check.at("charge_matches_quote");
    const auto& delta=check.at("stockpile_delta_raw");
    json out={{"refund_confirmed",nullptr},{"refund_quote_raw",amounts},{"refund_raw",nullptr},
        {"refund_stockpile_increase_raw",delta},{"refund_matches_reserved",quoted?verdict:json(nullptr)},
        {"refund_scope","dismantle_abort_only"},{"refund_status","unverified"},
        {"refund_window",beforeScript?"dismantle_credit_before_script":"dismantle_abort_including_script"}};
    if(quoted&&verdict==true){
        out.update({{"refund_confirmed",true},{"refund_raw",amounts},{"refund_status","credited_reserved_amount"}});
        return out;
    }
    // Partial or zero receipt is attributable only inside EA9570 and
    // before E6F7F0 can run a mod's on-abort effects.
    if(!beforeScript||!amounts.is_object()||!delta.is_object()||delta.size()!=amounts.size()||
       !check.contains("unquoted_delta_raw")||!check.at("unquoted_delta_raw").empty())return out;
    json credit=json::object();
    for(const auto& [key,amount]:amounts.items()){
        if(!delta.contains(key))return out;
        const auto& value=delta.at(key);
        const auto added=std::stoll(value.get_ref<const std::string&>());
        if(added<0||added>std::stoll(amount.get_ref<const std::string&>()))return out;
        if(added)credit[key]=value;
    }
    out.update({{"refund_confirmed",!credit.empty()},{"no_credit_confirmed",credit.empty()},
        {"refund_status",!quoted?"no_reserved_resources":credit.empty()?"no_stockpile_credit":"partial_stockpile_credit"},
        {"refund_raw",std::move(credit)}});
    return out;
}
Address Queue(Address b,Id id,Id country) noexcept {
    const auto ptr=Resolve(b,sdk::db::CConstructionQueue,rt::CConstructionQueue_id,id);
    Id owner{};
    return ptr&&Read(ptr+q::owner,owner)&&owner==country?ptr:0;
}
void Register(Address b,Witness& w){
    if(installed.load()!=b||!w.coordinate_readable||w.system==InvalidId)return;
    const bool isUpgrade=w.action=="upgrade";
    if(isUpgrade?(!finishing.load()&&!transferring.load()):(!killing.load()&&!aborting.load()))return;
    auto item=std::make_shared<Observation>();
    item->origin={w.world,w.object,w.owner,w.original_type,w.target_type,w.queue_object,
        w.id,w.country,w.planet,w.system,w.queue,w.x,w.y,isUpgrade};
    for(size_t i=0;i<slots.size();++i){
        auto prior=slots[i].load();
        if(!prior.expired()||!slots[i].compare_exchange_strong(prior,std::weak_ptr<Observation>(item)))continue;
        size_t bound=high.load();
        while(bound<=i&&!high.compare_exchange_weak(bound,i+1)){}
        w.observation=std::move(item);
        return;
    }
}
bool Stable(Address b,const Anchor& a) noexcept {
    return a.world&&Pointer(b+glob::g_CurrentGameState)==a.world&&authority::Actor(b,a.country,a.owner);
}
bool Position(Address ptr,const Anchor& a) noexcept {
    Id system{},planet{};std::int64_t x{},y{};
    return Read(ptr+m::planet,planet)&&planet==a.planet&&Read(ptr+m::coordinate+cc::origin,system)&&
        system==a.system&&Read(ptr+m::coordinate+cc::x,x)&&x==a.x&&Read(ptr+m::coordinate+cc::y,y)&&y==a.y;
}
bool Identity(Address b,Address ptr,Id id,const Anchor& a,bool matchQueue=true) noexcept {
    Id owner{},queue{};
    if(!ptr||Resolve(b,sdk::db::CMegaStructure,rt::CMegaStructure_id,id)!=ptr||
       !Read(ptr+m::owner,owner)||owner!=a.country||!Position(ptr,a))return false;
    if(!matchQueue)return true;
    if(!Read(ptr+m::build_queue,queue))return false;
    if(queue!=a.queue)return a.upgrade&&ptr==a.object&&id==a.id&&a.queue==InvalidId&&
        Pointer(ptr+m::type)==a.target&&Queue(b,queue,a.country);
    return queue==InvalidId||(a.queueObject&&Queue(b,queue,a.country)==a.queueObject);
}
Watches Begin(Address b,Address object,bool upgrade,Result& result) {
    Watches found;
    const auto limit=high.load();
    if(!b||!limit||!object)return found;
    for(size_t i=0;i<limit;++i){
        auto w=slots[i].load().lock();
        if(!w||w->ready.load(std::memory_order_acquire))continue;
        const auto& a=w->origin;
        if(a.object!=object||a.upgrade!=upgrade||!Stable(b,a)||!Identity(b,object,a.id,a)||
           Pointer(object+m::type)!=a.type||!Read(a.world+rt::CGameState_date_hours,result.hours))continue;
        std::uint8_t killed{},dismantling{};
        if(!Read(object+m::killed,killed)||killed)continue;
        if(upgrade){
            if(Pointer(object+u::upgrade_to)!=a.target||!Read(object+u::progress,result.progress)||
               !Read(a.target+0x5b0,result.required))continue;
        }else{
            Id actor{};
            if(!Read(object+m::is_dismantling,dismantling)||dismantling!=1||
               !Read(object+m::dismantle_actor,actor)||actor!=a.country||
               !Read(object+m::dismantle_progress,result.progress)||!Read(a.type+0x5b8,result.required))continue;
        }
        if(result.progress<0||result.required<0)continue;
        found.push_back(std::move(w));
    }
    return found;
}
bool SameHour(Address b,const Anchor& a,const Result& result) noexcept {
    Id hour{};
    return Stable(b,a)&&Read(a.world+rt::CGameState_date_hours,hour)&&hour==result.hours;
}
struct Frame { const Anchor* origin{};Result* result{}; };
thread_local Frame* current{};

// The daily update compares progress against the target's +5B0 and
// calls EAB1E0. EAB358 changes +178 in place, EAB37B clears +90 and
// scripts then run. Bind any replacement only inside this exact call.
Address RunFinish(Address p,Frame* frame){
    auto* prior=current;
    current=frame;
    __try {return finish.load()(p);}
    __finally {current=prior;}
}
Address OnFinish(Address p){
    const auto b=installed.load();
    Result data;
    data.daily=reinterpret_cast<Address>(_ReturnAddress())==b+0xeaab70;
    Watches watches;
    try {watches=Begin(b,p,true,data);}catch(...){}
    Frame frame{watches.empty()?nullptr:&watches.front()->origin,&data};
    const auto returned=RunFinish(p,frame.origin?&frame:nullptr);
    if(!frame.origin||(data.daily&&data.progress<data.required))return returned;
    for(auto& watch:watches){
        const auto& a=watch->origin;
        if(!SameHour(b,a,data))continue;
        const auto now=Resolve(b,sdk::db::CMegaStructure,rt::CMegaStructure_id,a.id);
        std::uint8_t killed{};
        if(!data.killed&&now==p&&Identity(b,p,a.id,a)&&Read(p+m::killed,killed)&&!killed&&
           Pointer(p+m::type)==a.target&&Pointer(p+u::upgrade_to)==Pointer(b+0x3358f00)){
            data.event=Event::Finished;
        }else if(data.killed&&data.spawned&&!data.ambiguous&&a.queueObject&&a.queue!=InvalidId&&
                 data.created!=a.id&&Identity(b,data.createdObject,data.created,a)&&
                 Pointer(data.createdObject+m::type)==a.target){
            data.event=Event::Conversion;
        }else if(data.killed){
            // A completed old stage with no unique queue-linked successor
            // still supplies useful evidence, never an inferred conversion.
            data.event=Event::None;
        }else continue;
        try {watch->Publish(data);}catch(...){}
    }
    return returned;
}
Address OnCreate(Address p,Address name,Address type,Address point,Address owner,Address body){
    const auto returned=spawn.load()(p,name,type,point,owner,body);
    const auto* edge=current;
    if(!edge||!edge->origin||type!=edge->origin->target||owner!=edge->origin->owner||
       reinterpret_cast<Address>(_ReturnAddress())!=installed.load()+0x308950)return returned;
    auto& data=*edge->result;
    const auto& a=*edge->origin;
    Id id{};
    if(Read(p+rt::CMegaStructure_id,id)&&id!=a.id&&Identity(installed.load(),p,id,a,false)&&
       Pointer(p+m::type)==type){
        if(data.spawned&&(data.created!=id||data.createdObject!=p))data.ambiguous=true;
        data.spawned=true;data.created=id;data.createdObject=p;
    }
    return returned;
}
Address OnKill(Address p){
    const auto b=installed.load();
    const bool daily=reinterpret_cast<Address>(_ReturnAddress())==b+0xeaac89;
    auto* edge=current;
    const bool old=edge&&edge->origin&&edge->origin->object==p&&
        Identity(b,p,edge->origin->id,*edge->origin)&&Pointer(p+m::type)==edge->origin->target;
    Result data;
    Watches watches;
    if(daily)try {watches=Begin(b,p,false,data);}catch(...){}
    const auto returned=kill.load()(p);
    auto killed=[&](const Anchor& a){
        const auto refs=engine::OpenReferenceTable(b,sdk::db::CMegaStructure);
        const auto index=a.id&rt::TPdxRef_index_mask;
        Address now{};Id id{};
        std::uint8_t dead{};
        if(!refs.slots||index>=refs.capacity||!Read(refs.slots+Address(index)*rt::TPdxRefDatabase_slot_size+
           rt::TPdxRefDatabase_slot_object,now))return false;
        return !now||(now==p&&Read(p+rt::CMegaStructure_id,id)&&id==a.id&&Read(p+m::killed,dead)&&dead==1);
    };
    if(old&&killed(*edge->origin))edge->result->killed=true;
    for(auto& w:watches)if(SameHour(b,w->origin,data)&&killed(w->origin)&&data.progress>=data.required){
        data.event=Event::Dismantled;data.killed=true;data.daily=true;
        try {w->Publish(data);}catch(...){}
    }
    return returned;
}
Address OnTransfer(Address p,Address owner){
    const auto b=installed.load();
    Result data;
    Watches watches;
    charge::Snapshot starting;
    try {
        watches=Begin(b,p,true,data);
        if(!watches.empty()){
            const auto& a=watches.front()->origin;
            starting=charge::Read(b,a.world,a.country);
        }
    }catch(...){}
    const auto returned=transfer.load()(p,owner);
    for(auto& w:watches){
        const auto& a=w->origin;
        Id now{};
        // EA59B4 can clear an upgrade under a change of control. A
        // change of owner by itself proves neither cancellation nor refund.
        if(!SameHour(b,a,data)||Resolve(b,sdk::db::CMegaStructure,rt::CMegaStructure_id,a.id)!=p||
           !Read(p+m::owner,now)||now==a.country||Pointer(p+m::type)!=a.type||
           Pointer(p+u::upgrade_to)!=Pointer(b+0x3358f00)||!Position(p,a))continue;
        data.event=Event::OwnerCleared;
        // Ownership scripts can change many balances. Keep the full
        // original owner's net delta separate from any refund verdict.
        try {
            const auto delta=charge::Compare(charge::Read(b,a.world,a.country),starting,json::object());
            const auto& change=delta.at("stockpile_delta_raw");
            data.refund={{"transfer_stockpile_increase_raw",change},
                {"transfer_balances_unchanged",change.is_object()?json(change.empty()):json(nullptr)}};
        }catch(...){}
        try {w->Publish(data);}catch(...){}
    }
    return returned;
}
struct AbortWindow {
    const Anchor* origin{};
    const Result* result{};
    charge::Snapshot after;
    bool seen{},ambiguous{};
};
thread_local AbortWindow* abortWindow{};
// E6F7F0 is reached after EA964E credits the actor and immediately
// before script evaluation. Returning the original result also keeps
// the parent EA9570 and its normal daily revalidation path unchanged.
Address OnAbortScript(Address type,Address planet,Address actor,Address object){
    const auto b=installed.load();
    if(abortWindow&&reinterpret_cast<Address>(_ReturnAddress())==b+0xea96e7)try {
        auto& edge=*abortWindow;
        const auto& a=*edge.origin;
        Id payer{};std::uint8_t dismantling{};std::int64_t progress{};
        if(edge.seen)edge.ambiguous=true;
        if(!edge.seen&&a.object==object&&a.owner==actor&&a.type==type&&SameHour(b,a,*edge.result)&&
           Identity(b,object,a.id,a)&&Read(object+m::dismantle_actor,payer)&&payer==a.country&&
           Read(object+m::is_dismantling,dismantling)&&!dismantling&&Read(object+m::dismantle_progress,progress)&&!progress){
            edge.after=charge::Read(b,a.world,a.country);
            edge.seen=true;
        }
    }catch(...){}
    return abortScript.load()(type,planet,actor,object);
}
Address RunAbort(Address p,AbortWindow* sample){
    auto* prior=abortWindow;
    abortWindow=sample;
    __try {return abortCall.load()(p);}
    __finally {abortWindow=prior;}
}
Address OnAbort(Address p){
    const auto b=installed.load();
    const bool daily=reinterpret_cast<Address>(_ReturnAddress())==b+0xeaac22;
    Result data;
    Watches watches;
    charge::Snapshot funds;
    json price;
    try {
        watches=Begin(b,p,false,data);
        if(!watches.empty()){
            const auto& a=watches.front()->origin;
            funds=charge::Read(b,a.world,a.country);
            price=DismantlePrice(b,p);
        }
    }catch(...){}
    AbortWindow window;
    if(!watches.empty()&&beforeAbortScript.load()){
        window.origin=&watches.front()->origin;
        window.result=&data;
    }
    const auto returned=RunAbort(p,window.origin?&window:nullptr);
    for(auto& w:watches)try {
        const auto& a=w->origin;
        std::uint8_t active{};
        Id actor{};std::int64_t progress{};
        if(!SameHour(b,a,data)||!Identity(b,p,a.id,a)||Pointer(p+m::type)!=a.type||
           !Read(p+m::is_dismantling,active)||active||!Read(p+m::dismantle_progress,progress)||progress||
           !Read(p+m::dismantle_actor,actor)||actor==a.country)continue;
        data.event=daily?Event::RuleAbort:Event::Abort;
        data.refund=window.seen&&!window.ambiguous?Refund(funds,window.after,price,true):
            Refund(funds,charge::Read(b,a.world,a.country),price);
        w->Publish(data);
    }catch(...){}
    return returned;
}
template<class F>
bool Attach(Address b,Address rva,Address prefix,F observer,std::atomic<F>& original) noexcept {
    if(Pointer(b+rva)!=prefix)return false;
    auto* target=reinterpret_cast<void*>(b+rva);
    void* next{};
    if(MH_CreateHook(target,reinterpret_cast<void*>(observer),&next)!=MH_OK||!next)return false;
    original.store(reinterpret_cast<F>(next));
    return MH_EnableHook(target)==MH_OK;
}
}
void InstallObservers(Address b) noexcept {
    using namespace lifecycle;
    Address expected=0;
    if(!b||!installed.compare_exchange_strong(expected,b))return;
    if(Pointer(b+0xeaac84)==0xcb8b48ffffea87e8ULL&&Pointer(b+0xea9726)==0x480100000c2c81c6ULL)
        killing=Attach(b,Kill,0xb98020ec83485340ULL,&OnKill,kill);
    if(killing&&Pointer(b+0x30894b)==0xc68b4900b9b2c0e8ULL&&Pointer(b+0xea3c58)==0xe8000001789e8948ULL)
        creating=Attach(b,Create,0x894820ec83485640ULL,&OnCreate,spawn);
    if(Pointer(b+0xeaab6b)==0x4cbb8300000670e8ULL&&Pointer(b+0xeaab5f)==0x7c000005b0873b48ULL&&
       Pointer(b+0xeab358)==0x4800000178878948ULL&&Pointer(b+0xeab37b)==0x4400000090878948ULL)
        finishing=Attach(b,Finish,0x74894810245c8948ULL,&OnFinish,finish);
    if(Pointer(b+0xea4d9d)==0x44000001d0818b44ULL&&Pointer(b+0xea59b4)==0xba00000090868948ULL)
        transferring=Attach(b,Transfer,0x74894810245c8948ULL,&OnTransfer,transfer);
    if(Pointer(b+0xeaac1d)==0x4865ebffffe94ee8ULL&&Pointer(b+0xea9580)==0x480000000c2d81c6ULL&&
       Pointer(b+0xea964e)==0x5c8b48ffa3871de8ULL&&Pointer(b+0xea9700)==0x8348000006e08789ULL)
        aborting=Attach(b,Abort,0x8b4820ec83485740ULL,&OnAbort,abortCall);
    if(aborting&&Pointer(b+0xea961f)==0x4800002f408b8b48ULL&&Pointer(b+0xea9641)==0x45000001e0978d48ULL&&
       Pointer(b+0xea96d8)==0x4c000001788f8b48ULL&&Pointer(b+0xea96e2)==0x058b48fffc6109e8ULL)
        beforeAbortScript=Attach(b,AbortScript,0x54894818245c8948ULL,&OnAbortScript,abortScript);
}
void DisableObservers() noexcept {
    using namespace lifecycle;
    const auto b=installed.load();
    auto disable=[&](std::atomic_bool& enabled,Address offset){
        if(enabled.exchange(false))MH_DisableHook(reinterpret_cast<void*>(b+offset));
    };
    disable(finishing,Finish);disable(creating,Create);disable(killing,Kill);
    disable(transferring,Transfer);disable(aborting,Abort);
    disable(beforeAbortScript,AbortScript);
}
}
