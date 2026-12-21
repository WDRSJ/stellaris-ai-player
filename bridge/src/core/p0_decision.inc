// Colony decision slot 8 constructs two CScopes (782191..7821FB). Use
// its Potential predicate before ever returning a name, then validate the
// command separately to keep unmet, visible decisions discoverable.
struct Carrier {Id id,type;};
struct Selection {Carrier target;Id country,pad;Ptr def;};
static_assert(sizeof(Selection)==0x18);
struct Definitions {
    Ptr data{};
    Id count{};
    bool open(){
        const auto db=Pointer(base+sdk::glob::TGameDatabase_CDecisionsDatabase_pInstance);
        data=Pointer(db+sdk::rt::TGameDatabase_items);
        count=get(db+sdk::rt::TGameDatabase_count);
        return data&&count&&count<=65536;
    }
    Ptr find(std::string_view key)const{
        if(key.empty())return 0;
        for(Id i=0;i<count;++i){
            auto d=Pointer(data+i*sizeof(Ptr));
            if(d&&engine::DefinitionKey(d)==key)return d;
        }
        return 0;
    }
};
bool decisionProfile(){
    return Pointer(base+0x429770)==0x8b4820ec83485340ULL&&Pointer(base+0x427420)==0xcd840fd28548ULL&&
        Pointer(base+0x4e98c0)==0x44884410245c8948ULL&&Pointer(base+0x2d0040)==0x8d4820ec83485340ULL&&
        Pointer(base+0x2d00b0)==0x8b4820ec83485340ULL&&Pointer(base+0x4eca90)==0x5756551024548948ULL&&
        Pointer(base+0x2584930+0x60)==base+0xbd2650;
}
int potential(Ptr def,Carrier target,Id country)noexcept{
    alignas(16) std::uint8_t scopes[2][0x170]{};
    __try{
        using Init=void*(*)(void*);
        auto init=reinterpret_cast<Init>(base+0x429770);
        init(scopes[0]);init(scopes[1]);
        reinterpret_cast<void(*)(void*,const Carrier*)>(base+0x427420)(scopes[0],&target);
        *reinterpret_cast<Ptr*>(&scopes[1][8])=4;
        *reinterpret_cast<Id*>(&scopes[1][0x10])=country;
        *reinterpret_cast<void**>(&scopes[0][0x38])=scopes[1];
        const bool ok=reinterpret_cast<bool(*)(Ptr,void*,bool)>(base+0x4e98c0)(def,scopes[0],false);
        // Same CScope destructor used after the demolition trigger at 4A7C4F.
        auto release=reinterpret_cast<void(*)(void*)>(base+0x2d00b0);
        release(scopes[1]);release(scopes[0]);
        return ok?1:0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
bool measure(const Selection& data,tradition_quote::Table& t)noexcept{
    __try{
        reinterpret_cast<void(*)(const Selection*,tradition_quote::Table*,std::int64_t,void*)>(base+0x4eca90)(&data,&t,100000,nullptr);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// Buildable slot 11 resolves the scoped duration via 4EBF80. Slot 10
// resolves local speed. Both take a typed carrier, including ark ships.
struct DecisionBuildable { Ptr vt,def; Carrier target; };
static_assert(sizeof(DecisionBuildable)==0x18);
bool decisionTiming(const Planet& p,Ptr def,std::int64_t& required,std::int64_t& speed)noexcept{
    if(!def||!p.carrier||!decisionProfile())return false;
    const DecisionBuildable item{base+0x2584930,def,{p.carrier_id,p.carrier_type}};
    using Measure=std::int64_t*(*)(const DecisionBuildable*,std::int64_t*,void*);
    auto duration=Pointer(item.vt+8*sdk::vt::CBuildableBase_CalcProgressionTimeNeeded);
    auto rate=Pointer(item.vt+8*sdk::vt::CBuildableBase_CalcProgressionSpeed);
    if(duration!=base+0xbd2610||rate!=base+0xbd2480||Pointer(duration)!=0x83485708245c8948ULL||
       Pointer(rate)!=0x6c894808245c8948ULL)return false;
    __try{
        return reinterpret_cast<Measure>(duration)(&item,&required,nullptr)==&required&&required>=0&&
            reinterpret_cast<Measure>(rate)(&item,&speed,nullptr)==&speed&&speed>=0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
J price(const Planet& p,Ptr def,J* quote=nullptr){
    // Same CDecisionCost record and 1.0 fixed-point factor as 782357.
    const auto db=Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto data=Pointer(db+sdk::rt::TGameDatabase_items);
    const auto n=get(db+sdk::rt::TGameDatabase_count);
    if(!data||!n||n>65536)return nullptr;
    std::vector<std::int64_t> values(n);
    tradition_quote::Table t{};
    t.holder=&t.storage;t.storage={values.data(),n,n};
    t.allocator=&t.stack;t.stack={base+0x25366a0,values.data(),n};
    if(!measure({{p.carrier_id,p.carrier_type},p.country_id,0,def},t)||t.holder!=&t.storage||t.storage.data!=values.data()||
       t.allocator!=&t.stack||t.storage.size!=n||t.storage.capacity!=n||t.stack.data!=values.data()||
       t.stack.capacity!=n||t.stack.vt!=base+0x25366a0||Pointer(db+sdk::rt::TGameDatabase_items)!=data||
       get(db+sdk::rt::TGameDatabase_count)!=n)return nullptr;
    J result=J::object(),amounts=J::object();
    for(Id i=0;i<n;++i)if(values[i]){
        auto resource=Pointer(data+i*sizeof(Ptr));
        auto key=engine::DefinitionKey(resource);
        if(key.empty()||get(resource+8)!=i||result.contains(key))return nullptr;
        result[key]=std::to_string(values[i]);
        if(quote)amounts[key]=values[i];
    }
    if(quote){
        (*quote)["raw_per_unit"]=100000;
        (*quote)["can_cover_price"]=amounts.empty()?J(true):J(nullptr);
        if(!amounts.empty()){
            auto detail=tradition_quote::Amounts(charge::Read(base,world(),p.country_id).balances,amounts);
            if(detail.is_object())for(auto k:{"cost","stockpile_raw","deficit_raw","can_cover_price"})
                (*quote)[k]=detail.at(k);
        }
    }
    return result;
}
// The synchronous branch at 781AB6 invokes the decision's effect. Record
// only this exact caller, matching the selected definition and typed scope.
struct Invocation {
    Ptr def{},carrier{};
    Id country{};
    bool returned{};
};
thread_local Invocation* active{};
struct Capture {
    Invocation* old{};
    explicit Capture(Invocation& v):old(active){active=v.def?&v:nullptr;}
    ~Capture(){active=old;}
};
using Apply=void(*)(Ptr,Ptr);
Apply original{};
void onApply(Ptr def,Ptr scope){
    auto v=active;
    if(v&&(v->def!=def||reinterpret_cast<Ptr>(_ReturnAddress())!=base+0x781abb||
           get(Pointer(scope+0x38)+0x10)!=v->country||
           reinterpret_cast<Ptr(*)(Ptr)>(base+0xb04f50)(scope)!=v->carrier))v=nullptr;
    original(def,scope);
    if(v)v->returned=true;
}
bool install(){
    static std::once_flag once;
    static bool ok{};
    std::call_once(once,[]{
        if(Pointer(base+0x4ea040)!=0x4156415441575540ULL||Pointer(base+0x781abb)!=0x4489480000015ce9ULL||
           Pointer(base+0x4ea34c)!=0x74f6854d905050ffULL||Pointer(base+0xb04f50)!=0x08418b4828ec8348ULL)return;
        auto at=reinterpret_cast<void*>(base+0x4ea040);
        if(MH_CreateHook(at,reinterpret_cast<void*>(onApply),reinterpret_cast<void**>(&original))!=MH_OK)return;
        if(MH_EnableHook(at)==MH_OK)ok=true;
        else MH_RemoveHook(at);
    });
    return ok;
}
bool queued(Ptr def){
    std::int64_t time{};
    return (Read(def+0xc68,time)&&time>0)||get(def+0xc84)!=0;
}
