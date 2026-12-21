// Included inside rights. The one native Reset command has two different
// scopes. An unresolved ID takes Execute's all-records branch (797E4E),
// so only the explicit all_species:true request may use the null reference.
namespace resetting {
static_assert(reset::country==0x20&&reset::species==0x24&&module_fields::default_==0x1b0&&
    module_fields::built_species==0xe8&&module_fields::primary==0x20&&cfg::species_index==0xa0);
struct Subject {
    bool all{};
    Id id{InvalidId};
    bool parse(const J& p){
        if(p.size()!=3||p.value("action","")!="reset_species_rights"||!yes(p,"commit"))return false;
        if(p.contains("all_species")){
            all=p.at("all_species")==true;
            return all&&!p.contains("species_id");
        }
        if(!p.contains("species_id")||!p.at("species_id").is_number_integer()||
           p.at("species_id")<0||p.at("species_id")>=InvalidId)return false;
        id=num(p,"species_id");
        return id!=InvalidId;
    }
    J args()const{
        J params={{"action","reset_species_rights"},{"commit",true}};
        if(all)params["all_species"]=true;
        else params["species_id"]=id;
        return params;
    }
    bool allocate(Id c,Ptr& cmd)const noexcept{
        __try{
            if(cmd||all!=(id==InvalidId))return false;
            cmd=reinterpret_cast<Ptr(*)()>(base+reset::kFactoryRva)();
            if(!cmd||Pointer(cmd)!=base+reset::kVtableRva||get(cmd+reset::country)!=InvalidId||
               get(cmd+reset::species)!=InvalidId)return false;
            *reinterpret_cast<Id*>(cmd+reset::country)=c;
            *reinterpret_cast<Id*>(cmd+reset::species)=id;
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
struct Source {
    Ptr module{},country{};
    Id founder{},built{};
    bool open(Id c)noexcept{
        country=actor(c);
        if(!authority::Actor(base,c,country)||!Read(country+CCountry::founder_species_ref,founder)||
           !Read(country+CCountry::built_species_ref,built))return false;
        module=Pointer(country+sdk::rt::CCountry_species_rights_module);
        if(!module||Pointer(module+0x10)!=country)return false;
        __try{return reinterpret_cast<bool(*)(Ptr)>(Pointer(Pointer(module)+0x88))(module);}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool cooldown(Ptr species,Id& hours)const noexcept{
        if(!species)return false;
        __try{return reinterpret_cast<Id*(*)(Ptr,Id*,Ptr)>(base+0x7ea4b0)(country,&hours,species)==&hours;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool pair(Id id,Ptr species,Ptr& current,Ptr& origin,bool all)const noexcept{
        // Single 8D8B1D/68 resets the primary or built-species slot to
        // default. Global 797F43 enumerates the separate sparse table only.
        __try{
            if(!all&&(id==founder||id==built)){
                current=module+(id==founder?module_fields::primary:module_fields::built_species);
                origin=module+module_fields::default_;
            }else{
                current=reinterpret_cast<Ptr(*)(Ptr,Ptr)>(base+0x8d9ad0)(module,species);
                if(!current||get(current+cfg::species_index)!=id)return false;
                origin=reinterpret_cast<Ptr(*)(Ptr,Ptr)>(base+0x8d8ea0)(module,species);
            }
            return current&&origin&&(origin==module+module_fields::default_||origin==module+module_fields::primary||
                origin==module+module_fields::built_species);
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    static constexpr auto size=module_fields::built_species-module_fields::primary;
    static_assert(size==0xc8&&module_fields::default_-module_fields::built_species==size);
    // Emulate the two native calls on a private, fixed-size configuration
    // of definition references and dates. 433810 revalidates linked rights
    // against scripted requirements and can replace an ineligible default.
    bool project(Ptr current,Ptr origin,void* scratch)const noexcept{
        if(!engine::Copy(scratch,current,size))return false;
        __try{
            reinterpret_cast<void(*)(void*,Ptr,bool,bool)>(base+0x432e80)(scratch,origin,false,false);
            reinterpret_cast<void(*)(void*,Ptr)>(base+0x433810)(scratch,country);
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    static J selected(Ptr record){
        J rights=J::object();
        for(const auto& g:groups){
            const auto ptr=Pointer(record+g.field);
            if(!ptr)return nullptr;
            auto key=engine::DefinitionKey(ptr);
            if(key.size()>256)return nullptr;
            rights[g.name]=std::move(key);
        }
        return rights;
    }
    bool sample(Id id,bool all,bool preview,J& value)const{
        const auto species=Resolve(base,sdk::db::CSpecies,sdk::rt::CSpecies_id,id);
        Ptr current{},origin{};
        if(!species||!pair(id,species,current,origin,all))return false;
        const auto config=selected(current);
        if(!config.is_object())return false;
        value={{"species_id",id},{"current",config},{"source",origin==module+module_fields::primary?"primary":
            origin==module+module_fields::built_species?"built_species":"default"}};
        if(preview){
            alignas(16) std::uint8_t scratch[size]{};
            if(!project(current,origin,scratch))return false;
            auto expected=selected(reinterpret_cast<Ptr>(scratch));
            if(!expected.is_object())return false;
            value["expected"]=std::move(expected);
        }
        return get(species+sdk::rt::CSpecies_id)==id&&Resolve(base,sdk::db::CSpecies,sdk::rt::CSpecies_id,id)==species;
    }
};
bool snapshot(Id c,const Subject& request,J& rows,J* details=nullptr,bool preview=true){
    Source source;
    if(!ready(ResetSpeciesRights)||!source.open(c)||request.all!=(request.id==InvalidId))return false;
    const auto species=request.all?Pointer(base+TPdxNullObject_CSpecies_pInstance):
        Resolve(base,sdk::db::CSpecies,sdk::rt::CSpecies_id,request.id);
    if(!species)return false;
    std::set<Id> targets;
    if(request.all){
        if(!species_scope::Explicit(base,source.country,targets))return false;
        if(targets.empty()){
            if(details)(*details)["reason"]="no_individual_species_rights_records";
            return false;
        }
    }else{
        Choice subject;
        if(!subject.open(c,request.id)||subject.linked||!subject.independent){
            if(details)(*details)["reason"]=subject.linked?"inherited_from_base_species":"no_individual_species_rights_record";
            return false;
        }
        targets.insert(request.id);
    }
    if(details){
        (*details)["scope"]=request.all?"all_individual_records_excluding_primary_built_and_default":"single_species_record";
        (*details)["matched_count"]=targets.size();
        Id hours{};
        if(source.cooldown(species,hours)){
            (*details)["change_unlocked_hours"]=hours;
            const auto now=get(world()+sdk::rt::CGameState_date_hours);
            if(now!=InvalidId&&hours!=InvalidId)(*details)["cooldown_remaining_hours"]=hours>now?hours-now:0;
        }
    }
    rows=J::array();
    std::size_t changed{};
    for(const auto id:targets){
        J row;
        if(!source.sample(id,request.all,preview,row))return false;
        if(preview&&row.at("current")!=row.at("expected"))++changed;
        rows.push_back(std::move(row));
    }
    if(details&&preview){
        (*details)["would_change_count"]=changed;
        if(!request.all){
            (*details)["expected_rights"]=rows.front().at("expected");
            (*details)["source"]=rows.front().at("source");
        }
    }
    if(preview&&!changed){
        if(details)(*details)["reason"]="species_rights_already_match_reset";
        return false;
    }
    return authority::Actor(base,c,source.country)&&source.module==Pointer(source.country+sdk::rt::CCountry_species_rights_module)&&
        (request.all||Resolve(base,sdk::db::CSpecies,sdk::rt::CSpecies_id,request.id)==species);
}
bool prepare(Id c,const J& p,Ptr& command,J& info){
    info["native_valid"]=nullptr;
    Subject request;J baseline;
    if(!request.parse(p)||!snapshot(c,request,baseline,&info)){
        if(!info.contains("reason"))info["reason"]="species_rights_reset_scope_unverified";
        return false;
    }
    if(!request.allocate(c,command)){info["reason"]="species_rights_reset_command_unavailable";return false;}
    const auto verdict=exchange::check(command,ResetSpeciesRights);
    info["native_valid"]=verdict<0?J(nullptr):J(verdict==1);
    if(verdict!=1){
        info["reason"]=verdict<0?"species_rights_reset_check_unavailable":
            num(info,"cooldown_remaining_hours")!=InvalidId&&num(info,"cooldown_remaining_hours")?
            "species_rights_reset_cooldown":"species_rights_reset_not_allowed";
        return false;
    }
    return true;
}
J check(Id c,Id target,bool single){
    Subject request{target==InvalidId,target};
    auto args=request.args();
    J out={{"native_adapter",single||mine(ResetSpeciesRights)}};
    exchange::Preview probe{ResetSpeciesRights};
    const bool selectable=prepare(c,args,probe.cmd,out);
    args.erase("commit");
    out["arguments"]=std::move(args);
    out["selectable"]=selectable;
    return out;
}
bool decode(Ptr command,Record& r){
    if(!ready(ResetSpeciesRights)||!command||Pointer(command)!=base+reset::kVtableRva||get(command+reset::country)!=r.country)return false;
    const auto id=get(command+reset::species);
    if(id!=InvalidId&&!Resolve(base,sdk::db::CSpecies,sdk::rt::CSpecies_id,id))return false;
    r.method="set_domain_control";
    r.args=Subject{id==InvalidId,id}.args();
    return true;
}
bool prior(Record& r,J& state){
    Subject request;
    return request.parse(r.args)&&snapshot(r.country,request,state);
}
bool result(Record& r,const J& before){
    Subject request;J after;
    if(!request.parse(r.args)||!before.is_array()||before.empty()||
       !snapshot(r.country,request,after,nullptr,false)||after.size()!=before.size())return false;
    std::size_t affected{};J changed=J::array();
    for(std::size_t i=0;i<before.size();++i){
        const auto& prior=before.at(i);const auto& observed=after.at(i);
        if(prior.at("species_id")!=observed.at("species_id")||prior.at("expected")!=observed.at("current")||
           prior.at("source")!=observed.at("source"))return false;
        if(prior.at("current")!=observed.at("current")){
            ++affected;
            if(changed.size()<32)changed.push_back(prior.at("species_id"));
        }
    }
    if(!affected)return false;
    r.effect.update({{"action","reset_species_rights"},{"matched_count",after.size()},{"changed_count",affected},
        {"completed",true},{"completion_confirmed",true},{"reset_confirmed",true}});
    if(request.all){
        r.effect.update({{"all_species",true},{"changed_species_ids",changed},{"changed_species_ids_complete",affected==changed.size()},
            {"changed_species_ids_truncated",affected>changed.size()},
            {"scope","all_individual_records_excluding_primary_built_and_default"}});
    }else r.effect.update({{"species_id",request.id},{"previous_rights",before.front().at("current")},
        {"current_rights",after.front().at("current")},{"source",before.front().at("source")}});
    return true;
}
}
