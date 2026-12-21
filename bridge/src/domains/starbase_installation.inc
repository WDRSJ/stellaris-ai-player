// Passive station completion evidence, included inside ai_player::starbase.
// A157CE and A15805 call CConstructionQueueItem::Finish before retiring
// that item. At 89F51B it passes the original payload, item and notify flag
// to slot 4. Cancellation and independent construction do not use that item.
namespace installation {
enum class Kind : unsigned { Building,Module,Upgrade };
struct Entry {
    Ptr base{},world{},owner{},station{},queue{},item{},payload{},definition{};
    Id country{},site{},queueId{},itemId{},slot{InvalidId},submitted{},finished{};
    Kind kind{};
    std::atomic_flag entered=ATOMIC_FLAG_INIT;
    std::atomic_bool confirmed{};
};
namespace {
using Fn=void(*)(Ptr,Ptr,std::uint8_t);
struct Method {
    Ptr table,finish,prefix;
    const char* category;
    std::atomic<Fn> next{};
    std::atomic_bool enabled{};
};
Method methods[]={
    {0x2532e38,0x9d9160,0x6c894808245c8948ULL,"building"},
    {0x2532ee8,0x9daf60,0x57565510245c8948ULL,"module"},
    {0x2532f98,0x9dcf90,0x74894808245c8948ULL,"upgrade"}
};
std::atomic<Ptr> installed{};
std::array<std::atomic<std::weak_ptr<Entry>>,512> watched{};
std::atomic_size_t high{};
Method& MethodFor(Kind kind) noexcept {return methods[static_cast<unsigned>(kind)];}

bool SameStation(const Entry& e,Id& hour) noexcept {
    return e.world&&Pointer(e.base+sdk::glob::g_CurrentGameState)==e.world&&
        authority::Actor(e.base,e.country,e.owner)&&e.station&&
        Resolve(e.base,db::CStarbase,rt::CStarbase_id,e.site)==e.station&&
        Read(e.world+rt::CGameState_date_hours,hour)&&hour>=e.submitted&&hour!=InvalidId;
}
bool Exact(const Entry& e) noexcept {
    Queues current;
    Id parent{},payer{},site{},slot{},owner{};
    const auto& method=MethodFor(e.kind);
    return method.enabled.load()&&e.queue&&e.item&&e.payload&&e.definition&&
        EffectiveQueues(e.base,e.station,current)&&current.construction==e.queueId&&
        Resolve(e.base,db::CConstructionQueue,rt::CConstructionQueue_id,e.queueId)==e.queue&&
        Read(e.queue+ent::CConstructionQueue::owner,owner)&&owner==e.country&&
        Resolve(e.base,db::CConstructionQueueItem,8,e.itemId)==e.item&&
        Read(e.item+ent::CConstructionQueueItem::queue,parent)&&parent==e.queueId&&
        Read(e.item+ent::CConstructionQueueItem::paying_country,payer)&&payer==e.country&&
        Pointer(e.item+ent::CConstructionQueueItem::back)==e.payload&&Pointer(e.payload)==e.base+method.table&&
        Pointer(e.payload+8)==e.definition&&Read(e.payload+0x10,site)&&site==e.site&&
        (e.kind==Kind::Upgrade||(e.slot<512&&Read(e.payload+0x14,slot)&&slot==e.slot));
}
bool Installed(const Entry& e,bool expected) noexcept {
    Ptr value{};
    if(e.kind==Kind::Upgrade){
        if(!Read(e.station+ent::CStarbase::level,value)||!value)return false;
        if(!expected&&Pointer(value+0x138)!=e.definition)return false;
    }else{
        const auto at=e.station+(e.kind==Kind::Module?0x5e0:0x5f8);
        Span slots;
        if(!slots.open(at,512)||(e.slot<slots.size&&!Read(slots.data+8*e.slot,value))||!slots.stable(at))return false;
    }
    return (value==e.definition)==expected;
}
template<Kind K> void OnFinish(Ptr payload,Ptr item,std::uint8_t notify){
    auto& method=MethodFor(K);
    Ticket selected;
    Id hour{};
    bool duplicate{};
    if(method.enabled.load()&&reinterpret_cast<Ptr>(_ReturnAddress())==installed.load()+0x89f51e){
        const auto end=high.load();
        for(size_t i=0;i<end;++i){
            auto ticket=watched[i].load().lock();
            if(!ticket||ticket->kind!=K||ticket->item!=item||ticket->payload!=payload||
               !SameStation(*ticket,hour)||!Exact(*ticket)||!Installed(*ticket,false))continue;
            if(selected){duplicate=true;break;}
            selected=std::move(ticket);
        }
    }
    if(duplicate||(selected&&selected->entered.test_and_set()))selected.reset();
    method.next.load()(payload,item,notify);
    Id after{};
    if(selected&&SameStation(*selected,after)&&hour==after&&Installed(*selected,true)){
        selected->finished=hour;
        selected->confirmed.store(true,std::memory_order_release);
    }
}
template<Kind K> void Enable(Ptr b) noexcept {
    auto& m=MethodFor(K);
    if(Pointer(b+m.table+0x20)!=b+m.finish||Pointer(b+m.finish)!=m.prefix)return;
    auto* target=reinterpret_cast<void*>(b+m.finish);
    void* next{};
    if(MH_CreateHook(target,reinterpret_cast<void*>(&OnFinish<K>),&next)!=MH_OK||!next)return;
    m.next.store(reinterpret_cast<Fn>(next));
    if(MH_EnableHook(target)==MH_OK)m.enabled.store(true);
}
}
void Install(Ptr b) noexcept {
    Ptr prior{};
    if(!b||!installed.compare_exchange_strong(prior,b)||
       !cb::Calls(b,0xa157ce,0x89f500)||!cb::Calls(b,0xa15805,0x89f500)||
       Pointer(b+0x89f511)!=0x48d78b4818498b48ULL||Pointer(b+0x89f516)!=0x2050ff018b48d78bULL||
       !cb::Calls(b,0x9d91e3,0x8b98f0)||!cb::Calls(b,0x9daff8,0x8b78b0)||!cb::Calls(b,0x9dd02c,0x8c17b0))return;
    Enable<Kind::Building>(b);Enable<Kind::Module>(b);Enable<Kind::Upgrade>(b);
}
void Disable() noexcept {
    for(auto& m:methods)
        if(m.enabled.exchange(false))MH_DisableHook(reinterpret_cast<void*>(installed.load()+m.finish));
}
Ticket Arm(Id c,const J& args,const J& receipt) noexcept {
    try{
        const auto b=installed.load();
        if(!b||!receipt.value("queue_item_confirmed",false))return {};
        auto e=std::make_shared<Entry>();
        e->base=b;e->world=Pointer(b+sdk::glob::g_CurrentGameState);e->country=c;
        e->site=args.at("starbase_id").get<Id>();e->slot=args.value("slot_index",InvalidId);
        e->queueId=receipt.at("queue_id").get<Id>();e->itemId=receipt.at("queue_item_id").get<Id>();
        const auto cat=args.at("category");
        e->kind=cat=="module"?Kind::Module:cat=="building"?Kind::Building:Kind::Upgrade;
        if(cat!=MethodFor(e->kind).category||(e->kind==Kind::Upgrade&&e->slot!=InvalidId))return {};
        e->owner=Resolve(b,db::CCountry,rt::CCountry_id,c);
        e->station=Resolve(b,db::CStarbase,rt::CStarbase_id,e->site);
        e->queue=Resolve(b,db::CConstructionQueue,rt::CConstructionQueue_id,e->queueId);
        e->item=Resolve(b,db::CConstructionQueueItem,8,e->itemId);
        if(!e->item||!SameStation(*e,e->submitted))return {};
        e->payload=Pointer(e->item+ent::CConstructionQueueItem::back);
        e->definition=e->payload?Pointer(e->payload+8):0;
        if(!Exact(*e)||J(DefinitionKey(e->definition))!=args.at("construction_key")||!Installed(*e,false))return {};
        for(size_t i=0;i<watched.size();++i){
            auto previous=watched[i].load();
            if(!previous.expired()||!watched[i].compare_exchange_strong(previous,std::weak_ptr<Entry>(e)))continue;
            size_t limit=high.load();
            while(limit<=i&&!high.compare_exchange_weak(limit,i+1)){}
            return e;
        }
    }catch(...){}
    return {};
}
bool Installed(const Ticket& ticket) noexcept {
    return ticket&&ticket->confirmed.load();
}
bool Confirm(Ptr b,Id country,const J& args,const J& receipt,const Ticket& e,J& result){
    Id now{};
    if(!e||e->base!=b||e->country!=country||!e->confirmed.load(std::memory_order_acquire)||
       e->queueId!=receipt.value("queue_id",InvalidId)||e->itemId!=receipt.value("queue_item_id",InvalidId)||
       e->site!=args.value("starbase_id",InvalidId)||e->slot!=args.value("slot_index",InvalidId)||
       args.at("category")!=MethodFor(e->kind).category||!SameStation(*e,now)||now<e->finished||
       J(DefinitionKey(e->definition))!=args.at("construction_key"))return false;
    result.update({{"country_id",country},{"starbase_id",e->site},{"category",args.at("category")},
        {"queue_id",e->queueId},{"queue_item_id",e->itemId},{"construction_key",args.at("construction_key")},
        {"installed_key",args.at("construction_key")},{"installation_hours",e->finished},
        {"native_installation_confirmed",true},{"completion_confirmed",true},{"readback_confirmed",true},
        {"completion_basis","original_station_queue_payload_and_same_hour_installation"}});
    if(e->slot!=InvalidId)result["slot_index"]=e->slot;
    return true;
}
}
