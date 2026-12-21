// UI 16698A6 / 16698B8 filter the species-right list by Potential and Hidden.
// 1667278 / 166728E enforce the per-category date and Allow. 796F20 alone
// checks only the actor and species, so run the four UI checks on submit too.
namespace rights {
namespace spec=cmd::set_species_right_command;
namespace defaults=cmd::set_default_species_right_command;
namespace reset=cmd::reset_species_rights_command;
namespace module_fields=sdk::ent::CSpeciesRightsModule;
namespace cfg=sdk::ent::CSpeciesRightsCountryConfiguration;
struct Group{const char* name;Ptr catalog,field;Id selector;};
using namespace sdk::glob;
constexpr std::array groups{
    Group{"citizenship",TGameDatabase_CCitizenshipTypeDatabase_pInstance,cfg::citizenship,1},
    Group{"living_standard",TGameDatabase_CLivingStandardDatabase_pInstance,cfg::living_standard,0},
    Group{"military_service",TGameDatabase_CMilitaryServiceTypeDatabase_pInstance,cfg::military_service,2},
    Group{"slavery",TGameDatabase_CSlaveryTypeDatabase_pInstance,cfg::slavery,3},
    Group{"purge",TGameDatabase_CPurgeTypeDatabase_pInstance,cfg::purge,4},
    Group{"population_control",TGameDatabase_CPopulationControlDatabase_pInstance,cfg::population_control,5},
    Group{"colonization_control",TGameDatabase_CColonizationControlDatabase_pInstance,cfg::colonization_control,6},
    Group{"migration_control",TGameDatabase_CMigrationControlDatabase_pInstance,cfg::migration_control,7},
    Group{"subspecies_integration",TGameDatabase_CSubSpeciesIntegrationTypeDatabase_pInstance,cfg::subspecies_integration,8}};
bool handles(unsigned k){return k==SpeciesRight||k==DefaultSpeciesRight||k==ResetSpeciesRights||k==SpeciesDefault||k==BeginUplift;}
Kind kind(const J& p){
    const auto action=p.value("action","");
    return action=="set_species_right"?SpeciesRight:action=="set_default_species_right"?DefaultSpeciesRight:
        action=="reset_species_rights"?ResetSpeciesRights:action=="set_default_species"?SpeciesDefault:
        action=="begin_uplifting"?BeginUplift:Proposal;
}
bool ready(Kind k=SpeciesRight){
    if(k==BeginUplift)return localProfile(k)&&empire_reforms::uplift::Profile(base);
    if(k==SpeciesDefault)return localProfile(k)&&species_scope::DefaultTemplate::profile(base);
    if(!handles(k)||!localProfile(k)||Pointer(base+0x432e80)!=0x840fc98445d18b4cULL||
       Pointer(base+0x8d8990)!=0x74894810245c8948ULL||Pointer(base+0x8d8a17)!=0xe8c10000053c878bULL)return false;
    if(k==ResetSpeciesRights)return Pointer(base+reset::kVtableRva)==base+0x1cafd0&&
        Pointer(base+reset::kFactoryRva)==0x000028b928ec8348ULL&&Pointer(base+0x1665593)==0x49000003249f8941ULL&&
        Pointer(base+0x166561e)==0x41000003008f8d49ULL&&Pointer(base+0x797c41)==0x1d8b4c0005286ae8ULL&&
        Pointer(base+0x7ea4b0)==0x74894808245c8948ULL&&Pointer(base+0x797e49)==0x6c894800140c72e9ULL&&
        Pointer(base+0x8d8ac0)==0x83485708245c8948ULL&&Pointer(base+0x8d8b1d)==0xb0838d48207b8d48ULL&&
        Pointer(base+0x8d8b68)==0x48000000e8bb8d48ULL&&Pointer(base+0x8d8ea0)==0x6c894808245c8948ULL&&
        Pointer(base+0x8d9ad0)==0xb60fd18b4c10528bULL&&Pointer(base+0x8d8c79)==0x538b48ffb5a202e8ULL&&
        Pointer(base+0x8d8c8f)==0xccccccffb5ab7ce9ULL&&Pointer(base+0x433810)==0x6c894810245c8948ULL&&
        Pointer(base+0x797f43)==0xd08b4800140f58e8ULL&&Pointer(base+0x797f55)==0x558b48ffc9af26e8ULL&&
        Pointer(base+0x797f62)==0x1f0f66ffc9b8a9e8ULL;
    if(k==SpeciesRight&&(Pointer(base+spec::kVtableRva)!=base+0x796cf0||
        Pointer(base+spec::kFactoryRva)!=0xf8b920ec83485340ULL))return false;
    if(k==DefaultSpeciesRight&&(Pointer(base+defaults::kVtableRva)!=base+0x1cb260||
        Pointer(base+defaults::kFactoryRva)!=0xf0b920ec83485340ULL||Pointer(base+0x1665ccf)!=0x41000001e8808b44ULL||
        Pointer(base+0x1667252)!=0xeb000001b0888d48ULL||Pointer(base+0x16679e2)!=0xb934ebff12fa39e8ULL||
        Pointer(base+0x797485)!=0x5c8b48ffc9b9f6e8ULL||Pointer(base+0x797859)!=0x41000001b08b8d49ULL))return false;
    return
        Pointer(base+0x8d8990)==0x74894810245c8948ULL&&Pointer(base+0x4346d0)==0x74894808245c8948ULL&&
        Pointer(base+0x435050)==0x57565510245c8948ULL&&Pointer(base+0x435690)==0x57565510245c8948ULL&&
        Pointer(base+0x435ce0)==0x74894810245c8948ULL&&Pointer(base+0x1667278)==0xd8b60ffedcd453e8ULL&&
        Pointer(base+0x16698b8)==0x75c084fedcbdd3e8ULL&&
        Pointer(base+0x8d8a17)==0xe8c10000053c878bULL&&Pointer(base+0x1667cd5)==0x5582444c7ULL;
}
bool wirePreservesIntegration(Ptr payload){
    // 432866 tests former_subspecies_integration (+98), but 432877 writes
    // the *current* (+50) key as token 4472. Reading it stores that value in
    // +98 (4321ED). Reject a lossy paired payload before native dispatch.
    if(Pointer(base+0x432866)!=0x48000000988e8b48ULL||Pointer(base+0x432877)!=0x004472ba505e8b48ULL||
       Pointer(base+0x4321ed)!=0xeb00000098b78949ULL||Pointer(base+0x4317b0)!=0x74894808245c8948ULL)return false;
    const auto former=Pointer(payload+0x98),current=Pointer(payload+cfg::subspecies_integration);
    const auto empty=Pointer(base+0x3357e58); // ctor 4317FD, reader fallback 4321E6
    return former&&current&&empty&&(former==empty||former==current);
}
static_assert(cfg::subspecies_integration==0x50&&cfg::former_citizenship-cfg::citizenship==0x48&&
    cfg::former_migration_control-cfg::migration_control==0x48&&spec::species_rights==0x28);
struct Residents:species_scope::Census {
    bool open(Id c,Id only=InvalidId){
        const auto country=actor(c);
        if(!authority::Actor(base,c,country))return false;
        if(only!=InvalidId&&Read(country+CCountry::founder_species_ref,founder)&&only==founder)return true;
        if(!read(base,c,only)||!authority::Actor(base,c,country))return false;
        // A stored country configuration remains visible when its last
        // resident has left. Preserve that record without inventing a pop.
        return only==InvalidId||ids.contains(only);
    }
};
struct Choice {
    Id c{},id{},root{InvalidId};
    Ptr country{},species{},config{},def{};
    const Group* group{};
    bool independent{},linked{},isDefault{};
    Kind action()const noexcept{return isDefault?DefaultSpeciesRight:SpeciesRight;}
    bool open(Id owner,Id speciesId,bool defaultScope=false)noexcept{
        c=owner;id=speciesId;
        country=actor(owner);
        isDefault=defaultScope;
        // 1665CCF obtains the synthetic default species from the world.
        // Never substitute the local player's founder for a delegated actor.
        Id ref=id;
        if(isDefault&&(id!=InvalidId||!world()||!Read(world()+0x1e8,ref)))return false;
        species=ref==InvalidId&&isDefault?Pointer(base+TPdxNullObject_CSpecies_pInstance):
            Resolve(base,sdk::db::CSpecies,sdk::rt::CSpecies_id,ref);
        auto module=Pointer(country+sdk::rt::CCountry_species_rights_module);
        Id flags{};
        if(!authority::Actor(base,c,country)||!species||!module||Pointer(module+0x10)!=country)return false;
        if(!isDefault&&(!Read(species+CSpecies::sapient,flags)||!(flags&1)||!Read(species+CSpecies::base_ref,root)))return false;
        if(root==InvalidId||!Resolve(base,sdk::db::CSpecies,sdk::rt::CSpecies_id,root))root=id;
        linked=(flags&8)&&root!=id;
        __try{
            if(!reinterpret_cast<bool(*)(Ptr)>(Pointer(Pointer(module)+0x88))(module))return false;
            // Same effective config as the species selector. The third flag
            // distinguishes a stored record from a default for this species.
            if(isDefault){config=module+module_fields::default_;independent=true;}
            else config=reinterpret_cast<Ptr(*)(Ptr,Ptr,bool*)>(base+0x8d8990)(module,species,&independent);
            if(!config||!Pointer(config+cfg::citizenship))return false;
            for(const auto& g:groups)if(!Pointer(config+g.field)||!Pointer(config+g.field+0x48))return false;
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    Ptr current()const{return Pointer(config+group->field);}
    bool same()const{
        Choice now;
        return now.open(c,id,isDefault)&&now.species==species&&now.country==country&&now.config==config&&
            now.independent==independent&&now.linked==linked&&now.root==root;
    }
    J unlock()const{
        Id raw{};
        return group&&group->selector<8&&Read(config+0xa4+(group->field-0x10)/2,raw)?J(raw):J(nullptr);
    }
    J identity()const{
        if(isDefault)return {{"default_rights",true},{"subject_scope","empire_default_rights"}};
        auto title=engine::PersistentName(base,species+CSpecies::name);
        auto key=engine::String(species+CSpecies::name+CPersistentName::key);
        return {{"species_id",id},{"root_species_id",root},{"name",title.empty()?J(nullptr):J(title)},
            {"name_key",key.empty()?J(nullptr):J(key)},{"has_record",independent&&!linked},
            {"effective_record_stored",independent},{"inherits_parent_rights",linked},
            {"governed_by_base_species",linked?J(root):J(nullptr)}};
    }
    J summary()const{
        J selected=J::object();
        for(auto& g:groups)selected[g.name]=engine::DefinitionKey(Pointer(config+g.field));
        return selected;
    }
    J args()const{
        if(isDefault)return {{"action","set_default_species_right"},{"right_group",group->name},
            {"right_key",engine::DefinitionKey(def)},{"commit",true}};
        return {{"action","set_species_right"},{"species_id",id},{"right_group",group->name},
            {"right_key",engine::DefinitionKey(def)},{"commit",true}};
    }
    int visible()const noexcept{
        if(!def||get(def+0x78+0x628)!=group->selector)return -1;
        using Check=bool(*)(Ptr,Ptr,Ptr);
        __try{
            return reinterpret_cast<Check>(base+0x435050)(def+0x78,country,species)&&
                !reinterpret_cast<Check>(base+0x435690)(def+0x78,country,species)?1:0;
        }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    int test(bool cooldown,void* text=nullptr)const noexcept{
        __try{
            if(cooldown)return reinterpret_cast<bool(*)(Ptr,Id,void*)>(base+0x4346d0)(config,group->selector,text)?1:0;
            return reinterpret_cast<bool(*)(Ptr,Ptr,Ptr,void*)>(base+0x435ce0)(def+0x78,country,species,text)?1:0;
        }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool select(const J& p){
        const auto kind=p.value("right_group",""),key=p.value("right_key","");
        if(kind.empty()||key.empty()||key.size()>256||key.find('\0')!=key.npos||!engine::IsUtf8(key))return false;
        for(auto& g:groups)if(kind==g.name){
            group=&g;
            auto db=Pointer(base+g.catalog),list=Pointer(db+sdk::rt::TGameDatabase_items);
            Id n=get(db+sdk::rt::TGameDatabase_count);
            if(!db||!list||n>65536)return false;
            for(Id i=0;i<n;++i){
                Ptr entry=Pointer(list+i*8);
                if(!entry||engine::DefinitionKey(entry)!=key)continue;
                if(def)return false;
                def=entry;
            }
            if(Pointer(base+g.catalog)!=db||Pointer(db+sdk::rt::TGameDatabase_items)!=list||
               get(db+sdk::rt::TGameDatabase_count)!=n)return false;
        }
        return group&&def&&visible()==1;
    }
    bool eligible(J* info=nullptr)const{
        int change=test(true),allowed=test(false);
        const bool selected=current()==def;
        if(info){
            auto& out=*info;
            out.update({{"native_valid",nullptr},{"selected",selected},{"current_key",engine::DefinitionKey(current())},
                {"allow",allowed<0?J(nullptr):J(bool(allowed))},{"can_change_now",change<0?J(nullptr):J(bool(change))}});
            if(group->selector<8)out["change_unlocked_hours"]=unlock();
            if(linked)out["governed_by_base_species"]=root;
            if(selected||linked||allowed!=1||change!=1){
                out["reason"]=selected?"species_right_already_selected":linked?"inherited_from_base_species":
                    (allowed<0||change<0)?"species_right_legality_unavailable":!change?"species_right_cooldown":"species_right_requirements";
                if(!selected&&!linked&&(!change||!allowed)&&engine::semantic_detail::Profile(base)){
                    choice_message::Buffer message(base);
                    if(test(!change,&message.data)==0){
                        auto text=message.text();
                        if(!text.empty())out["native_explanation"]=std::move(text);
                    }
                }
            }
        }
        return !selected&&!linked&&change==1&&allowed==1;
    }
    bool allocate(Ptr& command)const noexcept{
        __try{
            static_assert(defaults::country==spec::country&&defaults::species_rights==spec::species_rights&&
                defaults::kSize==spec::update_date);
            command=reinterpret_cast<Ptr(*)()>(base+(isDefault?defaults::kFactoryRva:spec::kFactoryRva))();
            if(!command||Pointer(command)!=base+(isDefault?defaults::kVtableRva:spec::kVtableRva)||
               get(command+spec::country)!=InvalidId||
               (!isDefault&&*reinterpret_cast<const unsigned char*>(command+spec::update_date)!=1))return false;
            *reinterpret_cast<Id*>(command+spec::country)=c;
            if(!isDefault)*reinterpret_cast<Id*>(command+spec::species)=id;
            auto dst=command+spec::species_rights;
            // Native config copy, then the exact current and former pair used
            // in 1667BBE..1667D32. Preserve every unrelated category.
            reinterpret_cast<void(*)(Ptr,Ptr,bool,bool)>(base+0x432e80)(dst,config,true,false);
            if(group->selector!=8)*reinterpret_cast<Id*>(dst+8)=group->selector==6?5:group->selector;
            *reinterpret_cast<Ptr*>(dst+group->field+0x48)=current();
            *reinterpret_cast<Ptr*>(dst+group->field)=def;
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool build(Ptr& command,J& info,bool paired)const{
        if(!eligible(&info))return false;
        if(command||!same()||!allocate(command)){info["reason"]="species_right_payload_unavailable";return false;}
        if(paired&&!wirePreservesIntegration(command+spec::species_rights)){
            info["reason"]="species_right_former_integration_wire_mismatch";return false;
        }
        if(!exchange::validate(command,action(),info)){
            info["reason"]=info.at("native_valid").is_null()?"species_right_validation_unavailable":"species_right_native_rejected";
            return false;
        }
        return true;
    }
};
bool resolve(Id c,Id id,Choice& s){
    Residents residents;
    return id!=InvalidId&&ready()&&residents.open(c,id)&&s.open(c,id);
}
#include "p0_species_reset.inc"
#include "p0_species_default.inc"
bool prepare(Id c,const J& p,Ptr& command,J& info,bool paired=false){
    const auto k=kind(p);
    if(k==BeginUplift)return ready(k)&&empire_reforms::uplift::Prepare(base,c,p,command,info);
    if(k==SpeciesDefault)return family::prepare(c,p,command,info);
    if(k==ResetSpeciesRights)return resetting::prepare(c,p,command,info);
    const bool isDefault=k==DefaultSpeciesRight;
    Choice s;
    if(p.size()!=(isDefault?4u:5u)||!ready(k)||!yes(p,"commit")||
       !(isDefault?s.open(c,InvalidId,true):resolve(c,num(p,"species_id"),s))||!s.select(p)){
        info["reason"]="species_right_or_subject_not_visible";
        return false;
    }
    return s.build(command,info,paired);
}
bool decode(Ptr at,Record& r){
    if(r.kind==BeginUplift){
        r.method="set_domain_control";
        return ready(BeginUplift)&&empire_reforms::uplift::Decode(base,r.country,at,r.args);
    }
    if(r.kind==SpeciesDefault)return family::decode(at,r);
    if(r.kind==ResetSpeciesRights)return resetting::decode(at,r);
    const bool isDefault=r.kind==DefaultSpeciesRight;
    std::uint8_t dated{};
    Choice s;
    if(!at||(!isDefault&&r.kind!=SpeciesRight)||!ready(isDefault?DefaultSpeciesRight:SpeciesRight)||
       Pointer(at)!=base+(isDefault?defaults::kVtableRva:spec::kVtableRva)||get(at+spec::country)!=r.country)return false;
    if(isDefault){if(!s.open(r.country,InvalidId,true))return false;}
    else if(!Read(at+spec::update_date,dated)||dated!=1||!resolve(r.country,get(at+spec::species),s))return false;
    const auto payload=at+spec::species_rights;
    for(auto& g:groups){
        auto d=Pointer(payload+g.field),old=Pointer(s.config+g.field);
        if(!d||!old)return false;
        if(d!=old){
            if(s.group||Pointer(payload+g.field+0x48)!=old)return false;
            J params={{"right_group",g.name},{"right_key",engine::DefinitionKey(d)}};
            if(!s.select(params)||s.def!=d||!s.eligible())return false;
        }else if(Pointer(payload+g.field+0x48)!=Pointer(s.config+g.field+0x48))return false;
    }
    if(!s.group||!s.same())return false;
    const auto expected=s.group->selector==8?get(s.config+8):s.group->selector==6?5u:s.group->selector;
    if(expected>9||get(payload+8)!=expected)return false;
    r.method="set_domain_control";r.args=s.args();return true;
}
bool prior(Record& r,J& state){
    if(r.kind==BeginUplift)return empire_reforms::uplift::Capture(base,r.country,r.args,r.reform);
    if(r.kind==SpeciesDefault)return family::sample(r.country,r.args,state);
    if(r.kind==ResetSpeciesRights)return resetting::prior(r,state);
    Choice s;
    if(!(r.kind==DefaultSpeciesRight?s.open(r.country,InvalidId,true):resolve(r.country,num(r.args,"species_id"),s))||
       !s.select(r.args)||!s.eligible())return false;
    state=s.summary();return true;
}
bool result(Record& r,const J& before){
    if(r.kind==BeginUplift)return empire_reforms::uplift::Result(base,r.country,r.args,r.reform,r.effect);
    if(r.kind==SpeciesDefault)return family::result(r,before);
    if(r.kind==ResetSpeciesRights)return resetting::result(r,before);
    Choice s;
    if(!before.is_object()||!s.open(r.country,num(r.args,"species_id"),r.kind==DefaultSpeciesRight))return false;
    auto after=s.summary();
    const auto group=r.args.value("right_group","");
    if(group.empty()||!before.contains(group)||!after.contains(group))return false;
    J changes=J::object();
    for(auto& g:groups)if(before.at(g.name)!=after.at(g.name))changes[g.name]={{"before",before.at(g.name)},{"after",after.at(g.name)}};
    bool matched=changes.contains(group)&&after.at(group)==r.args.at("right_key");
    if(!s.same()||s.linked)return false;
    r.effect.update({{"action",r.args.at("action")},{"right_group",group},{"right_key",r.args.at("right_key")},
        {"previous_key",before.at(group)},{"current_key",after.at(group)},{"changes",changes},{"completed",matched},
        {"completion_confirmed",matched},{"effective_record_stored",s.independent}});
    if(s.isDefault)r.effect["default_rights"]=true;
    else r.effect["species_id"]=s.id;
    for(auto& g:groups)if(g.name==group){
        s.group=&g;
        if(g.selector<8)r.effect["change_unlocked_hours"]=s.unlock();
        const auto can=s.test(true);r.effect["can_change_now"]=can<0?J(nullptr):J(bool(can));
    }
    return matched;
}
J page(Id c,const J& p,bool single){
    auto fail=[](const char* why)->J{return {{"available",false},{"reason",why}};};
    for(auto& [k,v]:p.items())if(k!="offset"&&k!="limit"&&k!="rights"&&k!="species_id"&&k!="right_group"&&k!="right_key"&&
        !(k=="default_rights"&&v==true))
        return fail("invalid_species_right_query");
    const auto isDefault=yes(p,"default_rights");
    const auto id=num(p,"species_id"),offset=p.contains("offset")?num(p,"offset"):0u;
    const auto limit=p.contains("limit")?num(p,"limit"):12u;
    auto group=p.value("right_group",""),key=p.value("right_key","");
    if(!limit||limit>32||offset>1048576||(isDefault?p.contains("species_id"):
         id==InvalidId&&(p.contains("species_id")||!group.empty()||!key.empty()))||
       (p.contains("right_key")&&(key.empty()||key.size()>256||key.find('\0')!=key.npos))||
       (p.contains("right_group")&&group.empty())||
       (!group.empty()&&!std::ranges::any_of(groups,[&](const Group& g){return group==g.name;})))return fail("invalid_species_right_query");
    const auto k=isDefault?DefaultSpeciesRight:SpeciesRight;
    if(!ready(k))return fail("species_right_native_profile_unavailable");
    Residents residents;
    if(!isDefault&&!residents.open(c,id))return fail(residents.unreadable?"species_right_subject_unconfirmed":"species_not_founder_resident_or_registered");
    J rows=J::array();Id count=0,unreadable=residents.unreadable;
    J result={{"rights",true},{"country_id",c},{"available",true},{"native_adapter",single||mine(k)},
        {"offset",offset},{"limit",limit},{"subject_scope","founder_residents_and_explicit_rights"}};
    if(!isDefault&&id==InvalidId){
        for(auto subject:residents.ids){
            if(count++<offset||rows.size()>=limit)continue;
            Choice s;
            J row={{"species_id",subject},{"founder",subject==residents.founder},
                {"explicit_rights_record",residents.rightsComplete?J(residents.records.contains(subject)):J(nullptr)},
                {"population",residents.populationComplete?J(residents.totals[subject]):J(nullptr)},
                {"colony_count",residents.populationComplete?J(residents.colonies[subject]):J(nullptr)}};
            if(!s.open(c,subject)){++unreadable;row["available"]=false;}
            else{
                row.update(s.identity());
                row.update({{"available",true},{"rights",s.summary()}});
                if(!s.same())return fail("species_rights_changed_during_read");
            }
            rows.push_back(std::move(row));
        }
    }else{
        Choice s;
        if(!s.open(c,id,isDefault))return fail("species_rights_module_unavailable");
        result.update(s.identity());result["selected"]=s.summary();
        if(group.empty()&&key.empty()&&!offset)result["reset_check"]=resetting::check(c,id,single);
        for(auto& g:groups){
            if(!group.empty()&&group!=g.name)continue;
            auto db=Pointer(base+g.catalog),list=Pointer(db+sdk::rt::TGameDatabase_items);
            Id n=get(db+sdk::rt::TGameDatabase_count);
            if(!db||(n&&!list)||n>65536){++unreadable;continue;}
            s.group=&g;
            std::set<std::string> known;
            for(Id i=0;i<n;++i){
                s.def=Pointer(list+i*8);
                auto option=engine::DefinitionKey(s.def);
                if(option.empty()||option.size()>256){++unreadable;continue;}
                if(!key.empty()&&key!=option)continue;
                if(!known.insert(option).second)return fail("species_right_catalog_key_ambiguous");
                const int visibility=s.visible();
                if(visibility<0)++unreadable;
                if(visibility!=1||count++<offset||rows.size()>=limit)continue;
                auto a=s.args();a.erase("commit");
                J row=a;row["arguments"]=a;row["native_adapter"]=single||mine(k);
                auto name=engine::Localize(base,option);
                row["localized_name"]=name.empty()?J(nullptr):J(std::move(name));
                if(!key.empty()){
                    auto text=engine::Localize(base,option+"_desc");
                    if(!text.empty())row["localized_description"]=std::move(text);
                }
                exchange::Preview probe{k};
                const bool available=s.build(probe.cmd,row,!single);
                row["available"]=available;
                row["selectable"]=available;
                if(row.at("allow").is_null()||row.at("can_change_now").is_null())++unreadable;
                rows.push_back(std::move(row));
            }
            if(Pointer(base+g.catalog)!=db||Pointer(db+sdk::rt::TGameDatabase_items)!=list||
               get(db+sdk::rt::TGameDatabase_count)!=n)return fail("species_rights_catalog_changed_during_read");
        }
        if(!s.same()||result.at("selected")!=s.summary())return fail("species_rights_changed_during_read");
        if(!key.empty()&&!count)result["reason"]=unreadable?"species_right_lookup_incomplete":"species_right_not_visible";
    }
    auto end=offset+static_cast<Id>(rows.size());
    result.update({{"total_count",count},{"returned_count",rows.size()},{"unreadable",unreadable},{"has_more",end<count},
        {"readback_complete",unreadable==0},{"next_offset",end<count?J(end):J(nullptr)},{"rows",std::move(rows)}});
    return result;
}
}
