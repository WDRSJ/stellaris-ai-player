// SetDefaultSpecies is a family-specific template designation. It does
// not change default species rights or convert a single pop. Only the
// empire tab permits it (12C9D07). IsValid checks two references and
// whether the selection changed, so it cannot stand in for that scope.
namespace family {
namespace spec=cmd::set_default_species_command;
using Selection=species_scope::DefaultTemplate;
bool sample(Id c,const J& p,J& before,J* info=nullptr){
    if(!ready(SpeciesDefault)||p.size()!=3||!yes(p,"commit")||p.value("action","")!="set_default_species"||
       !p.contains("species_id")||!p.at("species_id").is_number_integer()||p.at("species_id")<0||
       p.at("species_id")>=InvalidId)return false;
    const auto id=num(p,"species_id");
    const auto country=actor(c);
    species_scope::Browser visible;
    Selection chosen;
    if(!visible.read(base,country,c,false)||!visible.entries.contains(id)||!chosen.read(base,country,c,id)||
       chosen.family!=visible.entries.at(id).root)return false;
    before={{"species_id",id},{"base_species_id",chosen.family},
        {"previous_default_species_id",chosen.current==InvalidId?J(nullptr):J(chosen.current)}};
    if(info)info->update(before);
    if(chosen.current==id){
        if(info){(*info)["native_valid"]=false;(*info)["reason"]="already_default_species";}
        return false;
    }
    return true;
}
bool build(Id c,Id id,Ptr& command)noexcept{
    if(command||id==InvalidId)return false;
    __try{
        command=reinterpret_cast<Ptr(*)()>(base+spec::kFactoryRva)();
        if(!command||Pointer(command)!=base+spec::kVtableRva||get(command+spec::country)!=InvalidId||
           get(command+spec::species)!=InvalidId)return false;
        *reinterpret_cast<Id*>(command+spec::country)=c;
        *reinterpret_cast<Id*>(command+spec::species)=id;
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool prepare(Id c,const J& p,Ptr& command,J& info){
    J before;
    info["native_valid"]=nullptr;
    if(!sample(c,p,before,&info)){
        if(!info.contains("reason"))info["reason"]="default_template_empire_scope_unverified";
        return false;
    }
    if(!build(c,num(p,"species_id"),command)){info["reason"]="default_template_command_unavailable";return false;}
    if(!exchange::validate(command,SpeciesDefault,info)){
        info["reason"]=info.at("native_valid").is_null()?"default_template_check_unavailable":"default_template_native_rejected";
        return false;
    }
    return true;
}
bool decode(Ptr at,Record& r){
    if(!at||!ready(SpeciesDefault)||Pointer(at)!=base+spec::kVtableRva||get(at+spec::country)!=r.country)return false;
    const auto id=get(at+spec::species);
    if(id==InvalidId||!Resolve(base,sdk::db::CSpecies,sdk::rt::CSpecies_id,id))return false;
    r.method="set_domain_control";
    r.args={{"action","set_default_species"},{"species_id",id},{"commit",true}};
    // Capture immediately before Execute checks membership and snapshots
    // the previous family mapping on both peers.
    return true;
}
bool result(Record& r,const J& before){
    const auto id=num(r.args,"species_id");
    Selection observed;
    if(!before.is_object()||id==InvalidId||id!=num(before,"species_id")||
       !before.contains("previous_default_species_id")||before.at("previous_default_species_id")==id||
       !observed.read(base,actor(r.country),r.country,id)||observed.family!=num(before,"base_species_id")||
       observed.current!=id)return false;
    r.effect.update(before);
    r.effect.update({{"action","set_default_species"},{"default_species_id",id},{"default_species_confirmed",true},
        {"completed",true},{"completion_confirmed",true},{"readback_confirmed",true}});
    return true;
}
} // namespace family
