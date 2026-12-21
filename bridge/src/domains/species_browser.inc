// The species panel at 12C74E0 passes the selected tab, the actor, and
// the world's live species capacity into BDA7F0. In galaxy mode BDB3DD
// tests relation bit 3 before including a contacted empire's population.
// Never enumerate the global CSpecies database to answer this query.
namespace species_scope {
namespace {
namespace sf=sdk::ent::CSpecies;
namespace preferred=sdk::cmd::set_default_species_command;
static_assert(country::owned_species_refs==0x3940&&country::built_species_ref==0x1a18&&
    sf::sapient==0x53c&&sf::class_==0x18&&preferred::country==0x20&&preferred::species==0x24&&
    preferred::kSize==0x28&&preferred::kVtableRva==0x2586388);
bool ListProfile(Ptr image)noexcept{
    using engine::Pointer;
    return image&&Pointer(image+0x12c742a)==0x4a000002048a634cULL&&Pointer(image+0x12c74e0)==0x0100001708bd8341ULL&&
        Pointer(image+0x12c74f8)==0x384d8bff9132f3e8ULL&&Pointer(image+0xbda7f0)==0x54415520244c8944ULL&&
        Pointer(image+0xbda8a0)==0x2c5d8b000008abe8ULL&&Pointer(image+0xbdb3dd)==0x058b4cffbcbe6ee8ULL&&
        Pointer(image+0xbdb5dd)==0x0142000003d0868bULL&&Pointer(image+0x12c764f)==0x6b850fc0841050ffULL&&
        Pointer(image+0x12c7662)==0xf88b48ff23ca89e8ULL&&Pointer(image+0x12c78fa)==0x4900003948a78b4dULL&&
        Pointer(image+0x12c82a7)==0x840f00001a188639ULL&&Pointer(image+0x12c835f)==0xc383481274e83b48ULL&&
        Pointer(image+0x5040f0)==0x8b4820ec83485340ULL;
}
int SpeciesList(Ptr image,Ptr actor,bool galaxy,Id capacity,Ptr* objects,int* counts)noexcept{
    // r8 and the fifth argument alias in the UI. The function uses its own
    // capacity-sized stack scratch array, bound capacity before the call.
    __try{
        using Fn=int(*)(Ptr,bool,Ptr*,Id,Ptr*,int*);
        return reinterpret_cast<Fn>(image+0xbda7f0)(actor,galaxy,objects,capacity,objects,counts);
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
int AddBaseRow(Ptr object)noexcept{
    const auto cls=engine::Pointer(object+sf::class_);
    const auto check=cls?engine::Pointer(engine::Pointer(cls)+0x10):0;
    if(!check)return -1;
    __try{return reinterpret_cast<bool(*)(Ptr)>(check)(cls)?0:1;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
bool DefaultReadProfile(Ptr image)noexcept{
    return image&&engine::Pointer(image+0x7c7ec0)==0x6c894818245c8948ULL&&
        engine::Pointer(image+0x5040f0)==0x8b4820ec83485340ULL&&
        engine::Pointer(image+0x1661d39)==0x4867558d48c38b4cULL;
}
}
bool Browser::read(Ptr image,Ptr actor,Id c,bool galaxy){
    if(!ListProfile(image)||!authority::Actor(image,c,actor))return false;
    const auto state=engine::Pointer(image+sdk::glob::g_CurrentGameState);
    Id capacity{},placeholder{};
    if(!state||!engine::Read(state+0x204,capacity)||!capacity||capacity>sdk::rt::TPdxRef_index_mask+1u||
       !engine::Read(state+0x1e8,placeholder)||!engine::Read(actor+country::founder_species_ref,founder)||
       !engine::Read(actor+country::built_species_ref,built))return false;
    const auto size=(std::min)(capacity,16384u);
    std::vector<Ptr> objects(size);
    std::vector<int> counts(size);
    const auto n=SpeciesList(image,actor,galaxy,size,objects.data(),counts.data());
    if(n<0||static_cast<Id>(n)>size)return false;
    std::map<Id,Entry> found;
    const auto add=[&](Id id,Ptr object)->Entry*{
        if(!object||id==engine::InvalidId||modification::ResolveSpecies(image,id)!=object)return nullptr;
        const auto family=modification::Root(image,object);
        if(family==engine::InvalidId)return nullptr;
        auto [it,created]=found.try_emplace(id);
        if(!created&&it->second.root!=family)return nullptr;
        it->second.root=family;
        it->second.built=id==built;
        return &it->second;
    };
    const auto builtObject=modification::ResolveSpecies(image,built);
    const auto builtRoot=builtObject?modification::Root(image,builtObject):engine::InvalidId;
    bool addBuilt{};
    std::set<Id> counted;
    for(int i=0;i<n;++i){
        const auto object=objects[i];
        Id id{};
        if(!object||counts[i]<0||!engine::Read(object+sdk::rt::CSpecies_id,id)||!counted.insert(id).second)return false;
        auto row=add(id,object);
        if(!row)return false;
        row->population=static_cast<Id>(counts[i]);
        const auto include=AddBaseRow(object);
        if(include<0)return false;
        if(include&&row->root!=id){
            auto root=add(row->root,modification::ResolveSpecies(image,row->root));
            if(!root)return false;
            root->listedRoot=true;
        }
        // 12C82A7..12C8413 also displays the built template if its family
        // is present, except when the only entry is the world placeholder.
        if(id!=placeholder&&row->root==builtRoot)addBuilt=true;
    }
    if(addBuilt&&!add(built,builtObject))return false;
    const auto owned=ReadArray(actor+country::owned_species_refs,sdk::rt::TPdxRef_index_mask+1);
    const auto templates=ReadArray(actor+country::species_templates_ref,sdk::rt::TPdxRef_index_mask+1);
    if(!owned||!templates)return false;
    for(Id i=0;i<owned->size;++i){
        Id id{};
        if(!owned->Read(i,id))return false;
        auto row=add(id,modification::ResolveSpecies(image,id));
        if(!row)return false;
        row->owned=true;
    }
    for(Id i=0;i<templates->size;++i){
        Id id{};
        if(!templates->Read(i,id))return false;
        if(auto it=found.find(id);it!=found.end())it->second.isTemplate=id!=founder;
    }
    Id after{};
    if(!authority::Actor(image,c,actor)||engine::Pointer(image+sdk::glob::g_CurrentGameState)!=state||
       !engine::Read(state+0x204,after)||after!=capacity||
       !engine::Read(actor+country::founder_species_ref,after)||after!=founder||
       !engine::Read(actor+country::built_species_ref,after)||after!=built)return false;
    entries.swap(found);
    return true;
}
bool DefaultTemplate::profile(Ptr image)noexcept{
    using engine::Pointer;
    return ListProfile(image)&&DefaultReadProfile(image)&&Pointer(image+preferred::kVtableRva)==image+0x1cafd0&&
        Pointer(image+preferred::kVtableRva+0x40)==image+0x79d720&&Pointer(image+preferred::kVtableRva+0x48)==image+0x79d660&&
        Pointer(image+preferred::kFactoryRva)==0x000028b928ec8348ULL&&Pointer(image+0x79d720)==0x83485708245c8948ULL&&
        m56::effects::entry(image,0x79d660,0x7d158b4828ec8348ULL)&&Pointer(image+0x79d7cc)==0x24448b0002a6efe8ULL&&
        Pointer(image+0x79d6e4)==0x058b480002a937e8ULL&&Pointer(image+0x7c8020)==0x40ec834857565340ULL&&
        Pointer(image+0x12c9d07)==0x48c0320d7501f883ULL&&Pointer(image+0x12c9d8d)==0x8b4890ff4d398ee8ULL;
}
bool DefaultTemplate::read(Ptr image,Ptr actor,Id c,Id target)noexcept{
    if(!DefaultReadProfile(image)||!authority::Actor(image,c,actor))return false;
    object=modification::ResolveSpecies(image,target);
    if(!object||(family=modification::Root(image,object))==engine::InvalidId)return false;
    __try{
        if(reinterpret_cast<Id*(*)(Ptr,Id*,Ptr)>(image+0x7c7ec0)(actor,&current,object)!=&current)return false;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    if(current!=engine::InvalidId){
        const auto selected=modification::ResolveSpecies(image,current);
        if(!selected||modification::Root(image,selected)!=family)return false;
    }
    return modification::ResolveSpecies(image,target)==object;
}
int DefaultTemplate::check(Ptr image,Id c,Id target)noexcept{
    if(!profile(image))return -1;
    // 12C9D4A..12C9D8D is a stack-only query, no factory or queue call.
    alignas(16) std::uint8_t storage[preferred::kSize]{};
    const auto cmd=reinterpret_cast<Ptr>(storage);
    *reinterpret_cast<Ptr*>(cmd)=image+preferred::kVtableRva;
    *reinterpret_cast<Id*>(cmd+8)=engine::InvalidId;
    *reinterpret_cast<Id*>(cmd+0x10)=0xffff0000u;
    *reinterpret_cast<Id*>(cmd+preferred::country)=c;
    *reinterpret_cast<Id*>(cmd+preferred::species)=target;
    __try{return reinterpret_cast<bool(*)(Ptr,Ptr)>(image+0x79d720)(cmd,0)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
namespace {
using Card=nlohmann::json;
bool DetailProfile(Ptr image)noexcept{
    using engine::Pointer;
    return Pointer(image+0x4fd42b)==0x75010000053c87f6ULL&&Pointer(image+0x4fd460)==0x2c7401e58040edd1ULL&&
        Pointer(image+0x4fd496)==0xba2a7501a802e8c1ULL&&Pointer(image+0x4fd4c7)==0x257401e38003ebc1ULL&&
        Pointer(image+0x1661d02)==0x73e8cb8b48d78b48ULL&&Pointer(image+0x504280)==0x83485708245c8948ULL&&
        Pointer(image+0x12c9672)==0xd0b60fff73b009e8ULL&&Pointer(image+0xa04680)==0x57565508245c8948ULL&&
        Pointer(image+0x12c92db)==0x74c084ff238d00e8ULL&&Pointer(image+0x501fe0)==0x74894808245c8948ULL&&
        Pointer(image+0x62a410)==0x74894808245c8948ULL&&Pointer(image+sdk::fn::CString_Free)==0x834820ec83485340ULL;
}
int Gate(Ptr image,Ptr actor,Ptr object,bool uplift,Ptr reason=0)noexcept{
    __try{
        using Fn=bool(*)(Ptr,Ptr,Ptr);
        if(uplift)return reinterpret_cast<Fn>(image+0xa04680)(actor,object,reason)?1:0;
        return reinterpret_cast<Fn>(image+0x501fe0)(object,actor,reason)?1:0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
Card Eligibility(Ptr image,Ptr actor,Ptr object,bool uplift){
    const auto valid=Gate(image,actor,object,uplift);
    Card result={{"native_valid",valid<0?Card(nullptr):Card(valid>0)},{"native_explanation",nullptr}};
    if(valid==0){
        modification::Message reason(image);
        if(Gate(image,actor,object,uplift,reinterpret_cast<Ptr>(&reason.data))==0)result["native_explanation"]=reason.text();
    }
    return result;
}
int Integrating(Ptr image,Ptr actor,Ptr object)noexcept{
    __try{return reinterpret_cast<bool(*)(Ptr,Ptr)>(image+0x504280)(object,actor)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
bool HomeName(Ptr image,Ptr packed,Ptr surface,Ptr result)noexcept{
    if(engine::Pointer(image+0xdeb860)!=0x48c18b4828ec8348ULL||
       engine::Pointer(image+0x12c91e9)!=0xb2266ee8284d8b49ULL||
       engine::Pointer(image+0x12c91f5)!=0x24548d4870418b4cULL)return false;
    __try{
        const auto location=reinterpret_cast<Ptr(*)(Ptr)>(image+0xdeb860)(packed);
        if(!location||location!=surface)return false;
        const auto name=engine::Pointer(engine::Pointer(location)+0x70);
        return name&&reinterpret_cast<Ptr(*)(Ptr,Ptr)>(name)(location,result)==result;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
Card Home(Ptr image,Id c,Ptr object){
    // The displayed name comes from the same carrier virtual as 12C9201.
    // Supply map navigation only for a planet already visible to this actor.
    Ptr packed{};
    if(!engine::Read(object+sf::home_planet,packed))return nullptr;
    const auto kind=static_cast<std::uint8_t>(packed>>32);
    const auto id=static_cast<Id>(packed);
    if(id==engine::InvalidId||kind>1)return nullptr;
    const auto owner=kind?engine::Resolve(image,sdk::db::CShip,sdk::rt::CShip_id,id):
        engine::Resolve(image,sdk::db::CPlanet,sdk::rt::CPlanet_id,id);
    if(!owner)return nullptr;
    modification::Message label(image);
    if(!HomeName(image,packed,owner+(kind?0x40:0x20),reinterpret_cast<Ptr>(&label.data)))return nullptr;
    Card out={{"name",label.text()},{"kind",kind?"ship":"planet"}};
    if(!kind){
        const auto system=space::VisibleBodySystem(image,c,id);
        if(system!=engine::InvalidId)out.update({{"planet_id",id},{"system_id",system}});
    }
    return out;
}
void Traits(Ptr image,Ptr object,Card& detail){
    const auto set=object+sf::traits;
    Id n{};
    const auto data=engine::Pointer(set+sdk::rt::CTraitSet_traits_data);
    const bool valid=engine::Read(set+sdk::rt::CTraitSet_traits_count,n)&&n<=4096&&(!n||data);
    bool complete=valid;
    Card rows=Card::array();
    if(valid)for(Id i=0;i<n;++i){
        if(i>=128){complete=false;break;}
        const auto trait=engine::Pointer(data+sizeof(Ptr)*i);
        const auto key=trait?engine::String(trait+sdk::rt::CTrait_key):std::string{};
        if(key.empty()||key.size()>256){rows.push_back(nullptr);complete=false;continue;}
        rows.push_back({{"trait_key",key},{"name",Text(engine::Localize(image,key))}});
    }
    Id after{};
    if(!engine::Read(set+sdk::rt::CTraitSet_traits_count,after)||after!=n||
       engine::Pointer(set+sdk::rt::CTraitSet_traits_data)!=data){rows=Card::array();complete=false;}
    detail.update({{"traits",std::move(rows)},{"trait_count",valid?Card(n):Card(nullptr)},{"traits_complete",complete}});
}
Card Describe(Ptr image,Ptr actor,Id c,const Browser& page,Id id,const Browser::Entry& e,bool galaxy,bool detail,
              bool enabled,bool upliftEnabled){
    const auto object=modification::ResolveSpecies(image,id);
    auto row=ReadSpecies(image,id);
    if(!object||!row.is_object()||modification::Root(image,object)!=e.root)return nullptr;
    const auto selected=e.root;
    const bool primary=id==page.founder;
    row.update({{"base_species_id",selected},{"population",e.population},{"founder",primary},{"owned",e.owned},
        {"built_default",e.built},{"owned_template",e.isTemplate},{"original",selected==id},{"family_row",e.listedRoot}});
    DefaultTemplate current;
    const bool identified=current.read(image,actor,c,id)&&current.object==object&&current.family==selected;
    const bool preferredHere=identified&&current.current==id;
    row["default_species_id"]=identified&&current.current!=engine::InvalidId?Card(current.current):Card(nullptr);
    row["default_known"]=identified;
    row["is_default"]=identified?Card(preferredHere):Card(nullptr);
    Id flags{};
    const bool inspected=DetailProfile(image)&&engine::Read(object+sf::sapient,flags);
    if(inspected){
        const bool sapient=(flags&1)!=0;
        const auto integrating=sapient?Integrating(image,actor,object):0;
        row["sapient"]=sapient;
        row["integrating"]=integrating<0?Card(nullptr):Card(integrating==1);
        row["type"]=!sapient?"pre_sapient":integrating<0?"unknown":integrating?"integrating":primary?"founder":
            e.built?"built_default":!identified?"unknown":preferredHere?"default":selected==id?"original":"modified";
        row["can_be_modified_flag"]=(flags&4)!=0;
        row["inherits_parent_rights"]=(flags&8)!=0&&selected!=id;
    }
    if(detail){
        const auto cls=engine::DefinitionKey(engine::Pointer(object+sf::class_));
        row.update({{"class_name",Text(engine::Localize(image,cls))},{"plural",Text(engine::PersistentName(image,object+sf::plural))},
            {"adjective",Text(engine::PersistentName(image,object+sf::adjective))},
            {"name_key",Text(engine::String(object+sf::name+sdk::ent::CPersistentName::key))}});
        Traits(image,object,row);
        if(inspected){
            row["immortal"]=(flags&2)!=0;
            row["home"]=Home(image,c,object);
            if(!galaxy){
                row["extra_trait_points"]=Number<int>(object+sf::extra_trait_points);
                row["modification_check"]=Eligibility(image,actor,object,false);
                if(!(flags&1))row["uplift_check"]=empire_reforms::uplift::Quote(image,actor,c,id,upliftEnabled);
            }
        }
    }
    if(!galaxy){
        const auto ok=identified?DefaultTemplate::check(image,c,id):-1;
        row["default_check"]={{"native_valid",ok<0?Card(nullptr):Card(ok>0)},{"native_adapter",enabled},
            {"selectable",ok==1&&!preferredHere},{"arguments",{{"action","set_default_species"},{"species_id",id}}},
            {"reason",!identified?Card("current_default_unavailable"):ok<0?Card("default_template_check_unavailable"):
                preferredHere?Card("already_default_species"):ok==0?Card("default_template_native_rejected"):Card(nullptr)}};
    }
    if(modification::ResolveSpecies(image,id)!=object||modification::Root(image,object)!=selected)return nullptr;
    return row;
}
} // namespace
} // namespace species_scope

nlohmann::json QuerySpeciesBrowser(std::uintptr_t image,std::uintptr_t actor,std::uint32_t owner,
    const nlohmann::json& p,std::uint32_t offset,std::uint32_t limit,bool default_enabled,bool uplift_enabled){
    const auto reject=[](const char* reason)->Json{return {{"available",false},{"reason",reason},{"readback_complete",false}};};
    if(!p.contains("species_view")||(p.at("species_view")!="empire"&&p.at("species_view")!="galaxy")||!limit)
        return reject("invalid_species_view");
    const auto detail=p.contains("species_id"),galaxy=p.at("species_view")=="galaxy";
    for(const auto& [key,value]:p.items()){
        if(key=="species_view"||(key=="species_id"&&modification::Ref(value)))continue;
        if((key=="offset"||key=="limit")&&value.is_number_integer()&&value>=0&&value<=0x100000)continue;
        return reject("species_browser_fields_mismatch");
    }
    if(detail&&offset)return reject("species_detail_excludes_offset");
    species_scope::Browser page;
    if(!page.read(image,actor,owner,galaxy))return reject("species_tab_unavailable");
    const auto filter=detail?p.at("species_id").get<std::uint32_t>():engine::InvalidId;
    const auto total=detail?static_cast<std::uint32_t>(page.entries.count(filter)):static_cast<std::uint32_t>(page.entries.size());
    const auto window=GetPage(total,offset,(std::min)(limit,24u));
    Json rows=Json::array();
    std::uint32_t cursor{},unreadable{};
    for(const auto& [id,entry]:page.entries){
        if(detail&&id!=filter)continue;
        if(cursor++<window.begin)continue;
        if(cursor>window.end)break;
        auto row=species_scope::Describe(image,actor,owner,page,id,entry,galaxy,detail,default_enabled,uplift_enabled);
        if(!row.is_object()){++unreadable;continue;}
        rows.push_back(std::move(row));
    }
    if(!authority::Actor(image,owner,actor))return reject("species_actor_changed");
    auto out=window.Metadata();
    out.update({{"country_id",owner},{"species_view",p.at("species_view")},{"rows",std::move(rows)},{"available",true},
        {"population_scope",galaxy?"empire_and_native_visible_contacts":"empire"},{"unreadable",unreadable},
        {"readback_complete",!unreadable},{"default_template_adapter",!galaxy&&default_enabled}});
    if(detail)out["species_found"]=unreadable?Json(nullptr):Json(total==1);
    return out;
}
