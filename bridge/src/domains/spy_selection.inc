bool Field(const J& p,const char* field,Id& value,Id max=InvalidId-1) {
    if(!p.contains(field)||!p.at(field).is_number_integer()||p.at(field)<0||p.at(field)>max)return false;
    value=p.at(field).get<Id>();
    return true;
}
bool Unique(const Refs& ids) {
    std::set<Id> seen;
    for(const auto id:ids)if(id==InvalidId||!seen.insert(id).second)return false;
    return true;
}
bool List(Ptr at,Id max,Refs& rows) {
    Id capacity{};
    return Read(at+0x10,capacity)&&dt::Array(at,max,rows)&&rows.size()<=capacity&&Is(at+0x10,capacity)&&Unique(rows);
}
bool Assets(const J& p,Refs& ids) {
    const auto& assets=p.at("asset_ids");
    if(!assets.is_array()||assets.size()>MaxAssets)return false;
    for(const auto& asset:assets) {
        if(!asset.is_number_integer()||asset<0||asset>=InvalidId)return false;
        ids.push_back(asset.get<Id>());
    }
    return Unique(ids);
}
struct Request {
    unsigned which{};
    Id network{InvalidId},operation{InvalidId},target{InvalidId};
    std::string key;
    Refs assets;
    bool accept{};
    J Args()const {
        J p={{"action",Actions[which]},{"network_id",network},{"commit",true}};
        if(which==Start)p.update({{"operation_key",key},{"spy_target_id",target},{"asset_ids",assets}});
        else p["spy_operation_id"]=operation;
        if(which!=Cancel)p["auto_accept"]=accept;
        return p;
    }
    bool Parse(const J& p) {
        if(!p.is_object()||!p.contains("action")||!p.at("action").is_string()||!Field(p,"network_id",network))return false;
        const auto kind=Kind(p.at("action").get_ref<const std::string&>());
        if(!kind)return false;
        which=*kind;
        if(which!=Cancel) {
            if(!p.contains("auto_accept")||!p.at("auto_accept").is_boolean())return false;
            accept=p.at("auto_accept").get<bool>();
        }
        if(which==Start) {
            if(!p.contains("operation_key")||!p.at("operation_key").is_string()||
               !Field(p,"spy_target_id",target)||!p.contains("asset_ids")||!Assets(p,assets))return false;
            key=p.at("operation_key").get<std::string>();
            if(!dt::Key(key))return false;
        } else if(!Field(p,"spy_operation_id",operation))return false;
        return p==Args();
    }
};
struct Frame {
    Ptr b{},world{},idler{},owner{},network{},other{};
    Id c{},hours{},ref{},partner{};
    std::uint8_t paired{};
    Refs networks,active,stored;
    bool Stable(bool idle=false)const {
        Ptr load{};
        Refs list;
        return b&&world&&idler&&owner&&network&&other&&authority::Actor(b,c,owner)&&
            Is(b+sdk::glob::g_CurrentGameState,world)&&Is(b+sdk::glob::g_CurrentInGameIdler,idler)&&
            Read(b+sdk::glob::s_pLoadGameProgress,load)&&!load&&Is(world+rt::CGameState_date_hours,hours)&&
            Is(idler+rt::CGameIdler_is_multiplayer,paired)&&(!idle||fleet_native::FrameReady(b))&&
            List(owner+Networks,4096,list)&&list==networks&&List(network+Active,65536,list)&&list==active&&
            List(network+net::stored_assets,65536,list)&&list==stored&&Is(network+net::owner,c)&&
            Is(network+net::target,partner)&&engine::Resolve(b,sdk::db::CSpyNetwork,rt::CSpyNetwork_id,ref)==network&&
            diplomacy::relations::Country(b,partner)==other&&diplomacy::Known(b,c,partner);
    }
    bool Open(Ptr base,Id actor,Id id) {
        b=base;c=actor;ref=id;
        if(!b||c==InvalidId||ref==InvalidId)return false;
        world=Pointer(b+sdk::glob::g_CurrentGameState);
        idler=Pointer(b+sdk::glob::g_CurrentInGameIdler);
        owner=diplomacy::relations::Country(b,c);
        if(!world||!idler||!owner||!authority::Actor(b,c,owner)||!Read(world+rt::CGameState_date_hours,hours)||
           !Read(idler+rt::CGameIdler_is_multiplayer,paired)||paired>1||!List(owner+Networks,4096,networks)||
           std::find(networks.begin(),networks.end(),ref)==networks.end())return false;
        network=engine::Resolve(b,sdk::db::CSpyNetwork,rt::CSpyNetwork_id,ref);
        if(!network||!Is(network+net::owner,c)||!Read(network+net::target,partner)||partner==c||
           !diplomacy::Known(b,c,partner)||!List(network+Active,65536,active)||
           !List(network+net::stored_assets,65536,stored))return false;
        other=diplomacy::relations::Country(b,partner);
        return Stable();
    }
    Ptr Operation(Id id)const noexcept {
        if(std::find(active.begin(),active.end(),id)==active.end())return 0;
        const auto at=engine::Resolve(b,Operations,8,id);
        return at&&Is(at+op::spy_network,ref)?at:0;
    }
    bool Available(const Refs& ids)const {
        if(ids.empty())return true;
        // 16E623A removes the excess selections as each asset is picked.
        // This is the active define, not the vanilla value of one.
        int max{};
        if(!Read(b+AssetLimit,max)||max<0||ids.size()>static_cast<std::size_t>(max))return false;
        for(auto id:ids)if(std::find(stored.begin(),stored.end(),id)==stored.end()||
            !engine::Resolve(b,sdk::db::CEspionageAsset,rt::CEspionageAsset_id,id))return false;
        return true;
    }
};
struct Operation {
    Ptr object{},type{};
    std::string key;
    Refs assigned;
    bool accept{};
    bool Open(const Frame& f,Id id) {
        object=f.Operation(id);
        std::uint8_t flags{};
        if(!object||!Read(object+op::auto_accept,flags)||!Read(object+op::type,type)||!type||
           !List(object+op::assigned_assets,65536,assigned))return false;
        key=engine::DefinitionKey(type);
        accept=(flags&2)!=0;
        return dt::Key(key)&&f.Operation(id)==object&&Is(object+op::auto_accept,flags)&&Is(object+op::type,type);
    }
};
// Each target entry is a CEventTarget. Reject pointer-backed scopes and
// malformed references. Neither pointers nor native list indices are orders.
#pragma pack(push,1)
struct Target {
    Ptr table{};
    native_scope::Kind kind{};
    Id id{InvalidId};
    Ptr reserved{},direct{};
    Id index{InvalidId},extra{};
};
#pragma pack(pop)
static_assert(sizeof(Target)==0x2C&&offsetof(Target,direct)==0x1C&&offsetof(Target,id)==0x10);
constexpr std::array<native_scope::Kind,9> masks{native_scope::Country,native_scope::Megastructure,
    native_scope::Country,native_scope::Fleet,native_scope::Army,native_scope::PopFaction,
    native_scope::Federation,native_scope::Starbase,native_scope::SpyNetwork};
constexpr std::array targetNames{"network_target","megastructure","country","fleet","army","pop_faction",
    "federation","starbase","spy_network"};
constexpr Id MaxTargets=0x100000;
struct FixedTargets {
    Ptr table;
    Target* data;
    Id capacity,size;
    Target* original;
    std::uint8_t fixed;
};
static_assert(offsetof(FixedTargets,size)==0x14&&offsetof(FixedTargets,fixed)==0x20);
int Potential(Ptr b,Ptr def,Ptr scope)noexcept {
    const auto table=Pointer(def+0x2B0),predicate=Pointer(table+0x10);
    if(!scope||table<b+0x23fd000||table>=b+0x3300000||predicate<b+0x1000||predicate>=b+0x23fd000)return -1;
    __try {return reinterpret_cast<bool(*)(Ptr,Ptr)>(predicate)(def+0x2B0,scope)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
int Capacity(const Frame& f,Ptr def)noexcept{
    __try{return reinterpret_cast<int(*)(Ptr,Ptr)>(f.b+0x5C1A40)(def,f.other);}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
bool Populate(const Frame& f,Ptr def,FixedTargets& list)noexcept {
    bool ok=false;
    __try {
        reinterpret_cast<void(*)(Ptr,Id,Ptr,FixedTargets*)>(f.b+0x5C1B70)(def,f.ref,f.other,&list);
        ok=list.data==list.original&&list.size<=list.capacity;
        // Same fixed-array release as 254112..25411D. A capacity change
        // invalidates this observation even if a larger array was allocated.
        if(list.data!=list.original&&list.data)
            reinterpret_cast<void(*)(void*)>(f.b+0x21ECDDC)(list.data);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    return ok;
}
bool ValidTarget(Ptr b,const Target& t)noexcept{
    if(t.id==InvalidId||t.direct||t.reserved||t.table!=b+TargetTable)return false;
    __try{return reinterpret_cast<bool(*)(const Target*)>(b+0x428F70)(&t);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct Selection {
    dt::Registry db;
    Ptr type{};
    Id index{},mode{};
    std::string key;
    std::vector<Target> targets;
    int Open(const Frame& f,const dt::Registry& defs,Id i) {
        db=defs;index=i;
        type=db.At(i);
        key=db.Name(i);
        native_scope::Pair scope;
        if(!type||key.empty()||!scope.Open(f.b,{native_scope::SpyNetwork,f.ref}))return -1;
        const auto available=Potential(f.b,type,scope.Root());
        return scope.Stable()&&Read(type+0x7e0,mode)&&mode<masks.size()&&Stable()?available:-1;
    }
    bool Stable()const {
        return type&&db.Stable()&&db.At(index)==type&&db.Name(index)==key&&Is(type+0x7E0,mode);
    }
    bool Targets(const Frame& f) {
        const auto cap=Capacity(f,type);
        if(cap<0||static_cast<Id>(cap)>MaxTargets)return false;
        targets.resize((std::max)(1,cap));
        FixedTargets list{f.b+0x25C2A68,targets.data(),static_cast<Id>(cap),0,targets.data(),1};
        if(!Populate(f,type,list)||list.data!=targets.data()||list.capacity!=static_cast<Id>(cap)||
           list.size>targets.size()||!Stable()||!f.Stable())return false;
        targets.resize(list.size);
        std::set<Id> seen;
        for(const auto& t:targets)if(t.kind!=masks[mode]||!ValidTarget(f.b,t)||!seen.insert(t.id).second||
            (!mode&&t.id!=f.partner))return false;
        return true;
    }
    const Target* Find(Id id)const noexcept {
        for(const auto& t:targets)if(t.id==id)return &t;
        return nullptr;
    }
    bool Pick(const Frame& f,const Request& r) {
        dt::Registry definitions;
        Id i{};
        return f.Available(r.assets)&&definitions.Open(f.b,sdk::glob::TGameDatabase_CEspionageOperationTypeDatabase_pInstance)&&
            definitions.Resolve(r.key,i)&&Open(f,definitions,i)==1&&Targets(f)&&Find(r.target);
    }
};
