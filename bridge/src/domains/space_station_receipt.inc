// Slot 9 creates the design. Slot 11 first refunds any old reservation,
// requotes against the actual holder, then charges the active station order.
// Neither queue acceptance nor the end of a movement task proves payment.
constexpr std::array stationSites{
    Site{0xdfdfc0,0x48,0x74894808245c8948ULL},Site{0xdfe690,0x58,0x5641554154415540ULL},
    Site{0xdffe60,0x60,0x74894808245c8948ULL},Site{0xdff460,0x70,0x74894810245c8948ULL},
    Site{0xdfe120,0x50,0x74894808245c8948ULL}};
Original stationOriginal[stationSites.size()]{};
Ptr stationPatch[stationSites.size()]{};
std::atomic<Ptr> stationActive{};
// DFF5E0 directly returns the newly built CShip. The outpost branch
// resolves this same object through DC4380 -> CShip::fleet at DFF7B5.
thread_local Observation* creatingStation{};
thread_local Observation* pricingStation{};
using PriceStation=Ptr(*)(Ptr,Ptr,Ptr,Ptr);
PriceStation previousPrice{};
bool pricingEnabled{};
// DFE7FA returns any reservation and DFE82A clears the resource table.
// E00F80 is the station-only price calculation immediately before DFE987.
// Leave the global economy functions and unrelated quotes untouched.
__declspec(noinline) Ptr PricedStation(Ptr order,Ptr quote,Ptr fleet,Ptr tooltip){
    const auto b=stationActive.load();
    auto* t=pricingStation;
    if(t&&t->entry&&b&&reinterpret_cast<Ptr>(_ReturnAddress())==b+0xdfe8cd&&
       order==t->entry->order&&quote&&!tooltip&&!t->requoted&&Builder(*t->entry,fleet)){
        try {
            Id hours{},step{};
            if(Clock(t->entry->state,hours,step)&&t->hours==hours&&t->step==step){
                auto funds=charge::Read(b,t->entry->state,t->entry->country);
                if(funds.country==t->entry->country&&funds.hours==hours&&funds.balances.is_object()){
                    t->activationFunds=std::move(funds);
                    t->requoted=true;
                }
            }
        }catch(...){}
    }
    return previousPrice(order,quote,fleet,tooltip);
}
using CreateStation=Ptr(*)(Ptr,Ptr,Ptr);
CreateStation previousCreate{};
Ptr createPatch{};
__declspec(noinline) Ptr CreatedStation(Ptr holder,Ptr fleet,Ptr design){
    const auto b=stationActive.load();
    const auto caller=reinterpret_cast<Ptr>(_ReturnAddress());
    const auto t=creatingStation;
    if(!b||caller!=b+0xdff5e5||!t||!t->entry)return previousCreate(holder,fleet,design);
    if(t->creationCalled){t->ambiguousCreation=true;return previousCreate(holder,fleet,design);}
    t->creationCalled=true;
    // DFF5D1 resolves kind zero through F7F9F2 to the selected planet's
    // deposit holder at +20. Preserve its full reference and the actual
    // design passed to the factory before temporary objects are released.
    const auto planet=Resolve(b,sdk::db::CPlanet,sdk::rt::CPlanet_id,t->entry->planet);
    t->holderConfirmed=planet&&holder==planet+0x20;
    if(t->holderConfirmed&&design&&Pointer(design)==b+sdk::vt::CShipDesignImplementation){
        Read(design+0x530,t->stationDesign);
        Read(design+0x52c,t->stationStage);
    }
    const auto ship=previousCreate(holder,fleet,design);
    t->creationReturnedNull=!ship;
    Id ref{},assigned{};
    if(!ship||!t->holderConfirmed||!Builder(*t->entry,fleet)||!Read(ship+sdk::rt::CShip_id,ref)||ref==InvalidId||
       Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,ref)!=ship||!Read(ship+sdk::ent::CShip::fleet,assigned)||
       assigned==InvalidId||assigned==t->entry->fleet)return ship;
    t->stationShip=ref;t->stationFleet=assigned;
    const auto installedDesign=ship+sdk::ent::CShip::ship_design_implementation;
    Read(installedDesign+0x530,t->createdDesign);
    Read(installedDesign+0x52c,t->createdStage);
    return ship;
}
Observation BeginStation(unsigned slot,Ptr order,Ptr fleet,Ptr caller){
    const auto b=stationActive.load();
    Id token{},native{},kind{},planet{};std::uint8_t cls{};
    if(!b||!order||Pointer(order)!=b+action_orders::StationTable||
        !Read(order+0x570,cls)||(cls!=5&&cls!=6&&cls!=9&&cls!=action_orders::OutpostClass)||
        !Read(order+0x18,token)||token!=action_orders::StationToken||
        !Read(order+sdk::ent::CFleetOrder::order_id,native)||native==InvalidId||!Read(order+0x30,kind)||kind||
        !Read(order+0x34,planet)||planet==InvalidId)return {};
    Watch w;
    {
        std::lock_guard lock(gate);
        if(!slot){
            if(!issuing||(caller!=b+0xd89388&&caller!=b+0xd893b2))return {};
            w=issuing;
        }else for(auto& item:watches)if(auto p=item.lock();p&&p->order==order&&p->id==native&&p->stationClass){
            if(w)return {};
            w=std::move(p);
        }
        if(!w||w->conflict||w->base!=b||w->stationClass!=cls||w->planet!=planet||
           w->state!=Pointer(b+sdk::glob::g_CurrentGameState)||!Builder(*w,fleet))return {};
        if(!slot){
            if(w->order){w->conflict=true;return {};}
            w->order=order;w->id=native;
            return {};
        }
        if(w->evidence.contains("native_finish_step")||w->evidence.contains("refund_step"))return {};
    }
    Observation t;
    if(!Clock(w->state,t.hours,t.step))return {};
    if(slot==3){
        auto p=space::ReadFleetPosition(b,fleet);
        std::int32_t amount{};
        if(!p.readable||p.in_ftl||p.system_id!=w->system||Pointer(fleet+0x2c8)!=order||
           !Read(order+0x580,t.progress)||t.progress<0||
           Pointer(b+action_orders::StationTable+0xe8)!=b+0x1cbe20||
           !Read(b+0x1cbe23,amount)||amount<=0)return {};
        t.required=amount;
        t.siteClear=Entity(*w)==InvalidId;
    }else{
        t.funds=charge::Read(b,w->state,w->country);
        t.table=ResourceTable(b,order,true);
        if(!t.table.is_object()&&slot!=1)return {};
    }
    t.entry=std::move(w);
    return t;
}
Ptr RunStationFinish(Ptr order,Ptr fleet,Observation* sample){
    auto* outer=creatingStation;
    creatingStation=sample;
    Ptr result{};
    __try {result=stationOriginal[3](order,fleet);}
    __finally {creatingStation=outer;}
    return result;
}
Ptr RunStationActivation(Ptr order,Ptr fleet,Observation* sample){
    auto* outer=pricingStation;
    pricingStation=sample;
    Ptr result{};
    __try {result=stationOriginal[1](order,fleet);}
    __finally {pricingStation=outer;}
    return result;
}
template<unsigned slot> Ptr Station(Ptr order,Ptr fleet){
    Observation t;
    try{t=BeginStation(slot,order,fleet,reinterpret_cast<Ptr>(_ReturnAddress()));}catch(...){}
    Ptr result{};
    if constexpr(slot==3)result=RunStationFinish(order,fleet,t.entry?&t:nullptr);
    else if constexpr(slot==1)result=RunStationActivation(order,fleet,t.entry?&t:nullptr);
    else result=stationOriginal[slot](order,fleet);
    if(t.entry)try{
        if(slot==1&&Pointer(fleet+0x2c8)!=order)return result;
        End(slot==1?Pay:slot==3?Complete:Refund,t,order,fleet);
    }catch(...){}
    return result;
}
void RemoveStations() noexcept {
    if(stationActive.exchange(0)){
        for(auto s:stationSites)MH_DisableHook(reinterpret_cast<void*>(installed+s.offset));
        if(previousCreate)MH_DisableHook(reinterpret_cast<void*>(installed+0xebb5d0));
        if(pricingEnabled)MH_DisableHook(reinterpret_cast<void*>(installed+0xe00f80));
    }
}
void InstallStations(Ptr b) noexcept {
    if(!special_native::Calls(b,0xdfe987,0x8e1b00)||!special_native::Calls(b,0xdfffd0,0x8e1d70)||
       Pointer(b+0xdff5d1)!=0x458d4c0018037ae8ULL||Pointer(b+0xf7f9f2)!=0x48023da967058b48ULL||
       Pointer(b+0xf7fa2a)!=0x48c9854820418d48ULL||Pointer(b+0xdff5ac)!=0x0fc084000bb3efe8ULL||
       !special_native::Calls(b,0xdff5e0,0xebb5d0)||Pointer(b+0x1cbe20)!=0x480098968002c748ULL||
       Pointer(b+0xebb5d0)!=0x44894c20245c8948ULL||Pointer(b+0xdff5e0)!=0xe08b4c000bbfebe8ULL||
       Pointer(b+0xebbe72)!=0x9c8b48000000a9e8ULL||Pointer(b+0xdff7b5)!=0x2cb883fffc4bc6e8ULL)return;
    for(auto s:stationSites)if(Pointer(b+s.offset)!=s.bytes||
       Pointer(b+action_orders::StationTable+s.slot)!=b+s.offset)return;
    constexpr Original hooks[]={Station<0>,Station<1>,Station<2>,Station<3>,Station<4>};
    for(unsigned i=0;i<stationSites.size();++i){
        auto at=reinterpret_cast<void*>(b+stationSites[i].offset);
        void* next{};
        if(MH_CreateHook(at,reinterpret_cast<void*>(hooks[i]),&next)!=MH_OK||!next)break;
        stationOriginal[i]=reinterpret_cast<Original>(next);
        if(MH_EnableHook(at)!=MH_OK)break;
        stationPatch[i]=Pointer(b+stationSites[i].offset);
        if((stationPatch[i]&255)!=0xe9)break;
        if(i+1==stationSites.size()){
            auto create=reinterpret_cast<void*>(b+0xebb5d0);
            void* originalCreate{};
            if(MH_CreateHook(create,reinterpret_cast<void*>(&CreatedStation),&originalCreate)!=MH_OK||!originalCreate)break;
            previousCreate=reinterpret_cast<CreateStation>(originalCreate);
            if(MH_EnableHook(create)!=MH_OK)break;
            createPatch=Pointer(b+0xebb5d0);
            if((createPatch&255)!=0xe9){MH_DisableHook(create);break;}
            if(Pointer(b+0xe00f80)==0x6c894810245c8948ULL&&Pointer(b+0xdfe8c8)==0x438b48000026b3e8ULL&&
               Pointer(b+0xdfe7fa)==0x878b49ffae3571e8ULL&&Pointer(b+0xdfe82a)==0x49c2ff48d134894cULL){
                auto price=reinterpret_cast<void*>(b+0xe00f80);
                void* originalPrice{};
                if(MH_CreateHook(price,reinterpret_cast<void*>(&PricedStation),&originalPrice)==MH_OK&&originalPrice){
                    previousPrice=reinterpret_cast<PriceStation>(originalPrice);
                    pricingEnabled=MH_EnableHook(price)==MH_OK;
                }
            }
            stationActive.store(b);return;
        }
    }
    for(unsigned i=0;i<stationSites.size();++i)if(stationOriginal[i])
        MH_DisableHook(reinterpret_cast<void*>(b+stationSites[i].offset));
}
