namespace {
bool TypeProfile(Ptr b)noexcept{
    // The definition database also contains implementation-only types.
    // Follow the category list, IsPotential, then the correct target filter
    // from the 10A3840 resolution browser.
    return Pointer(b+0x1094BC4)==0xB9022C2C1D3D8B4CULL&&Pointer(b+0x1094C5A)==0x48000000A8B78B48ULL&&
        Pointer(b+0x1094C61)==0x4C000000B4876348ULL&&Pointer(b+0x1094CA5)==0x0FC084FF489B66E8ULL&&
        Pointer(b+0x10A3C69)==0x4C000000A8A88B4CULL&&Pointer(b+0x10A3C77)==0x48000000B4806348ULL&&
        Pointer(b+0x10A3D35)==0x0FC084FF47AAD6E8ULL&&Pointer(b+0x51E810)==0x57565510245C8948ULL&&
        Pointer(b+0x51E9C0)==0x8D48F8B60F1050FFULL&&Pointer(b+0x10A3D42)==0x000001A82484F641ULL&&
        Pointer(b+0x10A3D51)==0x000001A924BC8041ULL&&Pointer(b+0x10A3D60)==0x4800000750868B49ULL&&
        Pointer(b+0x10A3D67)==0x4800001928B08B48ULL&&Pointer(b+0x10A3D6E)==0x4C00001934806348ULL&&
        Pointer(b+0x10A3DEB)==0x0FC084FF47B710E8ULL&&Pointer(b+0x10A3E01)==0x5D6348013C2444C6ULL&&
        Pointer(b+0x10A3FD3)==0x4900000350B68B49ULL&&Pointer(b+0x10A3FDA)==0x4C0000035C866349ULL&&
        Pointer(b+0x10A405C)==0x0FC084FF47B24FE8ULL&&Pointer(b+0x10A4072)==0x5D6348004C2444C6ULL&&
        Pointer(b+0x10A426C)==0x448D4C00642444C6ULL&&Pointer(b+0x51F2B0)==0x4154415756535540ULL&&
        Pointer(b+0x51F2EC)==0xC1088B00287F5FE8ULL&&Pointer(b+0x51F500)==0x57565510245C8948ULL&&
        Pointer(b+0xBA1DCE)==0x0FC084FFF8A75DE8ULL&&Pointer(b+0xB2C549)==0x480282DE40058B48ULL&&
        Pointer(b+0xB2C58C)==0x480282DC55058B48ULL;
}
int Present(Ptr b,Ptr object)noexcept{
    const auto vt=Pointer(object),fn=Pointer(vt+8);
    if(!object||vt<b+0x23FD000||vt>=b+0x3300000||fn<b+0x1000||fn>=b+0x23FD000)return -1;
    __try{return reinterpret_cast<bool(*)(Ptr)>(fn)(object)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
int VisibleType(const Frame& f,Ptr type)noexcept{
    __try{return reinterpret_cast<bool(*)(Ptr,Ptr)>(f.b+0x51E810)(type,f.actor)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
int VisibleTarget(const Frame& f,Ptr type,Ptr object,bool ideology)noexcept{
    const auto ok=Present(f.b,object+(ideology?0:0x18));
    if(ok!=1)return ok;
    __try{
        return reinterpret_cast<bool(*)(Ptr,Ptr,Ptr)>(f.b+(ideology?0x51F500:0x51F2B0))(type,f.actor,object)?1:0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
Ptr ResolveTarget(Ptr b,const Target& t)noexcept{
    if(t.id==InvalidId||t.tag>1)return 0;
    return t.tag?engine::Resolve(b,Ideologies,8,t.id):Country(b,t.id);
}
J Title(Ptr b,Ptr type){
    if(!type||Pointer(b+0x51D4C0)!=0x74894808245C8948ULL||Pointer(b+0x51D672)!=0x4820468D48304E8BULL||
       !engine::semantic_detail::Profile(b))return nullptr;
    choice_message::Buffer title(b);
    if(!engine::detail::BuildName(b+0x51D4C0,type,&title.data))return nullptr;
    auto text=title.text();
    return text.empty()?J(nullptr):J(std::move(text));
}
J TargetLabel(Ptr b,const Target& t){
    // 52294A dispatches on CResolution::actual_target. Keep the two
    // reference spaces disjoint even when both contain the same id.
    if(Pointer(b+0x52294A)!=0x44C79000609C91E8ULL||Pointer(b+0xB2C5E0)!=0x8B4820EC83485340ULL||
       Pointer(b+0xB2C63E)!=0x834800000268C281ULL||Pointer(b+0xB2C6C6)!=0x48000018C0C28148ULL)return nullptr;
    const auto ptr=ResolveTarget(b,t);
    if(!ptr)return nullptr;
    auto name=engine::String(ptr+(t.tag?0x268:0x18C0));
    return name.empty()||ResolveTarget(b,t)!=ptr?J(nullptr):J(std::move(name));
}
struct Definition {
    Ptr type{},category{};
    Id index{};
    std::uint8_t bits{},ideology{};
    std::string key,categoryKey;
    bool Targeted()const noexcept{return bits&1;}
    bool Stable()const{
        return type&&category&&Is(type+8,index)&&Is(type+0x1A8,bits)&&Is(type+0x1A9,ideology)&&
            engine::DefinitionKey(type)==key&&engine::DefinitionKey(category)==categoryKey;
    }
    bool Open(Ptr object,Ptr cat,const dt::Registry& types){
        type=object;category=cat;
        if(!type||!category||!Read(type+8,index)||types.At(index)!=type||!Read(type+0x1A8,bits)||
           !Read(type+0x1A9,ideology)||(Targeted()&&ideology>1))return false;
        key=types.Name(index);categoryKey=engine::DefinitionKey(category);
        return !key.empty()&&dt::Key(categoryKey)&&Stable();
    }
    bool Targets(const Frame& f,List& choices)const {
        if(!Targeted())return false;
        const auto owner=ideology?Pointer(f.world+0x750):f.world;
        const auto list=owner+(ideology?0x1920:0x348);
        if(!owner||!dt::Array(list,MaxRows,choices))return false;
        return (!ideology||Is(f.world+0x750,owner))&&Stable();
    }
    int Allows(const Frame& f,Target t)const{
        if(!Targeted())return t.id==InvalidId&&t.tag==0;
        if(t.id==InvalidId||t.tag!=ideology)return 0;
        const auto object=ResolveTarget(f.b,t);
        if(!object)return 0;
        const auto allowed=VisibleTarget(f,type,object,ideology!=0);
        return ResolveTarget(f.b,t)==object?allowed:-1;
    }
    J Row(Ptr b)const{
        return {{"resolution_key",key},{"localized_name",Title(b,type)},{"category_key",categoryKey},
            {"target_kind",!Targeted()?"none":ideology?"ideology":"country"},{"native_visible",true}};
    }
};
struct Catalog {
    dt::Registry types,categories;
    std::vector<Definition> items;
    std::map<std::string,std::size_t,std::less<>> byKey;
    bool complete{true};
    bool Open(const Frame& f){
        if(!TypeProfile(f.b)||!types.Open(f.b,Types)||!categories.Open(f.b,Categories))return false;
        std::set<Ptr> seen;
        for(Id i=0;i<categories.count;++i){
            const auto category=categories.At(i);
            if(!category||!Is(category+0x71,std::uint8_t{}))continue;
            std::vector<Ptr> rows;
            if(!dt::Array(category+0xA0,MaxRows,rows))return false;
            for(const auto type:rows){
                if(!type||!seen.insert(type).second)continue;
                Definition row;
                if(!row.Open(type,category,types)){complete=false;continue;}
                if(!byKey.emplace(row.key,items.size()).second||items.size()>=MaxRows)return false;
                items.push_back(std::move(row));
            }
        }
        return types.Stable()&&categories.Stable();
    }
    const Definition* Get(std::string_view name)const{
        const auto found=byKey.find(name);
        return found==byKey.end()?nullptr:&items[found->second];
    }
};
bool SelectType(const Frame& f,const Request& p,Ptr& type){
    Catalog catalog;
    if(!catalog.Open(f))return false;
    auto row=catalog.Get(p.key);
    if(!row||VisibleType(f,row->type)!=1||row->Targeted()!=(p.target.id!=InvalidId))return false;
    if(row->Targeted()){
        List offered;
        if(!row->Targets(f,offered)||std::count(offered.begin(),offered.end(),p.target.id)!=1||
           row->Allows(f,p.target)!=1)return false;
    }
    type=row->type;
    return row->Stable()&&catalog.types.Stable()&&catalog.categories.Stable();
}
}
