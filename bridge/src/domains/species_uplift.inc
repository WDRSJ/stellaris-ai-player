// Included by species_modification_receipt.inc inside empire_reforms.
// 79086F enumerates all of the actor's colonies containing this species.
// Unlike a template application, both pair.source and convert_to have the
// *same* reference until the native uplift effect creates sapient species.
namespace uplift {
namespace command=sdk::cmd::begin_uplifting_command;
constexpr Id MaxColonies=4096;
static_assert(command::country==0x20&&command::species==0x24&&command::kSize==0x28&&
    command::kVtableRva==0x25878b8&&command::kFactoryRva==0x7a1da0&&
    sdk::vt::NSpeciesModification_SSpeciesColonyPair==0x2523aa0);
bool Profile(Ptr image)noexcept{
    using engine::Pointer;
    return image&&species_scope::DetailProfile(image)&&Pointer(image+command::kVtableRva)==image+0x1cafd0&&
        Pointer(image+command::kVtableRva+0x40)==image+0x790f90&&Pointer(image+command::kVtableRva+0x48)==image+0x790720&&
        Pointer(image+command::kFactoryRva)==0x000028b928ec8348ULL&&Pointer(image+0x790f90)==0x74894808245c8948ULL&&
        m56::effects::entry(image,0x790720,0x56535508244c8948ULL)&&Pointer(image+0x791040)==0x74c0840027363be8ULL&&
        Pointer(image+0x12cacf2)==0x74c084ff4c6299e8ULL&&Pointer(image+0x790805)==0x4900002b80b18b49ULL&&
        Pointer(image+0x79086f)==0x0fc085007695cce8ULL&&Pointer(image+0xef9e40)==0x334520418b4c5340ULL&&
        Pointer(image+0xef9ea0)==0x087500000198b83bULL&&Pointer(image+0x790c07)==0xce14894824468b41ULL&&
        Pointer(image+0x790d63)==0x089d8b4810488b44ULL&&Pointer(image+0x790d6e)==0x4100002a18838b44ULL&&
        Pointer(image+0x790d97)==0x89489000174224e8ULL&&Pointer(image+0x790db2)==0x058d48ffb06c89e8ULL&&
        Pointer(image+0x904fc0)==0x4c894810245c8948ULL&&Pointer(image+0x905051)==0x8d48000001d09f89ULL&&
        Pointer(image+0x90507d)==0x8b48900000c65ee8ULL&&Pointer(image+mod::SpeciesProjectCost)==0x54894818245c8948ULL&&
        Pointer(image+0xa05d34)==0x010000053c87f641ULL&&Pointer(image+mod::ProjectAreaRva)==0xb98320ec83485340ULL&&
        Pointer(image+0x90d6c0)==0x7500000001ecb983ULL&&Pointer(image+0x90d710)==0xf60000053c80b60fULL;
}
bool IsUplift(Ptr image,Ptr instance)noexcept{
    if(!image||!instance||engine::Pointer(image+sdk::fn::CSpecialProjectInstance_IsUplift)!=0x7500000001ecb983ULL||
       engine::Pointer(image+0x90d710)!=0xf60000053c80b60fULL)return false;
    __try{return reinterpret_cast<bool(*)(Ptr)>(image+sdk::fn::CSpecialProjectInstance_IsUplift)(instance);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
Id Subject(const Json& p){
    return p.is_object()&&p.size()==3&&p.value("action","")=="begin_uplifting"&&p.contains("commit")&&p.at("commit")==true&&
        p.contains("species_id")&&mod::Ref(p.at("species_id"))?p.at("species_id").get<Id>():engine::InvalidId;
}
int Population(Ptr image,Ptr colony,Ptr species)noexcept{
    __try{return reinterpret_cast<int(*)(Ptr,Ptr)>(image+0xef9e40)(colony,species);}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
bool Price(Ptr image,Ptr actor,Ptr object,Id id,const mod::Targets& entries,std::int64_t& cost){
    // A05C78/A05C81 borrow only data and size from the pair array.
    std::vector<mod::NativePair> pairs;
    pairs.reserve(entries.size());
    for(const auto& e:entries)pairs.push_back({image+sdk::vt::NSpeciesModification_SSpeciesColonyPair,id,e.colony});
    const auto n=static_cast<Id>(pairs.size());
    struct Array {Ptr table;const mod::NativePair* data;Id capacity,count;};
    const Array view{image+0x252ac28,pairs.data(),n,n};
    return mod::Price(image,actor,object,reinterpret_cast<Ptr>(&view),cost);
}
const char* Scope(Ptr image,Ptr actor,Id c,Id id,Witness& state,Json* detail){
    if(!Profile(image)||id==engine::InvalidId||!authority::Actor(image,c,actor))return "uplift_native_scope_unavailable";
    const auto object=mod::ResolveSpecies(image,id);
    Id flags{};
    if(!object||!engine::Read(object+mod::species::sapient,flags)||(flags&1))return "resident_presapient_required";
    const auto owned=construction::OwnedColonies(image,c);
    if(!owned.readable)return "uplift_colonies_unreadable";
    state={};
    state.world=engine::Pointer(image+sdk::glob::g_CurrentGameState);
    state.actor=actor;state.country=c;state.source=id;state.destination=id;state.uplifting=true;
    if(!state.world)return "uplift_session_changed";
    for(const auto& e:owned.entries){
        const auto& p=e.target;
        if(!e.reason.empty()||p.country!=actor||p.country_id!=c)return "uplift_colony_membership_unconfirmed";
        const auto amount=Population(image,p.colony,object);
        if(amount<0)return "uplift_native_population_unavailable";
        if(!amount)continue;
        species_scope::Counts bySpecies;
        if(!species_scope::Population(image,p,bySpecies)||bySpecies[id]!=static_cast<Id>(amount))
            return "uplift_population_mismatch";
        state.targets.push_back({p.colony_id,static_cast<Id>(amount),0});
        if(state.targets.size()>MaxColonies)return "uplift_target_scope_too_large";
    }
    if(state.targets.empty())return "no_presapient_population_in_owned_colonies";
    if(detail){
        (*detail).update(species_scope::Eligibility(image,actor,object,true));
        detail->update({{"population_before",mod::Total(state.targets,true)},{"target_colony_count",state.targets.size()},
            {"all_source_colonies",true},{"project_cost_raw",nullptr},{"project_cost",nullptr}});
        Json colonies=Json::array();
        for(const auto& t:state.targets){
            if(colonies.size()>=128)break;
            colonies.push_back({{"colony_id",t.colony},{"population",t.source}});
        }
        (*detail)["targets_complete"]=colonies.size()==state.targets.size();
        (*detail)["targets"]=std::move(colonies);
        std::int64_t cost{};
        if(Price(image,actor,object,id,state.targets,cost)){
            (*detail)["project_cost_raw"]=std::to_string(cost);
            (*detail)["project_cost"]=cost/100000.0;
        }
        if(detail->at("native_valid")!=true)return detail->at("native_valid").is_null()?
            "uplift_eligibility_unavailable":"uplift_native_rejected";
    }else if(species_scope::Gate(image,actor,object,true)!=1)return "uplift_native_rejected";
    if(!mod::NextProject(actor,state.project))return "uplift_project_identity_unavailable";
    if(!authority::Actor(image,c,actor)||engine::Pointer(image+sdk::glob::g_CurrentGameState)!=state.world||
       mod::ResolveSpecies(image,id)!=object)return "uplift_actor_or_species_changed";
    return nullptr;
}
bool Make(Ptr image,Id c,Id id,Ptr& cmd)noexcept{
    if(cmd||id==engine::InvalidId)return false;
    __try{
        cmd=reinterpret_cast<Ptr(*)()>(image+command::kFactoryRva)();
        Id a{},b{};
        if(!cmd||engine::Pointer(cmd)!=image+command::kVtableRva||
           !engine::Read(cmd+command::country,a)||a!=engine::InvalidId||
           !engine::Read(cmd+command::species,b)||b!=engine::InvalidId)return false;
        *reinterpret_cast<Id*>(cmd+command::country)=c;
        *reinterpret_cast<Id*>(cmd+command::species)=id;
        return reinterpret_cast<bool(*)(Ptr,Ptr)>(image+0x790f90)(cmd,0);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
Json Quote(Ptr image,Ptr actor,Id c,Id id,bool enabled){
    Witness w;
    Json out={{"native_adapter",enabled},{"native_valid",nullptr},{"selectable",false},
        {"arguments",{{"action","begin_uplifting"},{"species_id",id}}}};
    if(const auto reason=Scope(image,actor,c,id,w,&out))out["reason"]=reason;
    else out["selectable"]=true;
    return out;
}
bool Prepare(Ptr image,Id c,const Json& p,Ptr& cmd,Json& info){
    const auto id=Subject(p);
    const auto actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,c);
    Witness w;
    info["native_valid"]=nullptr;
    if(const auto reason=Scope(image,actor,c,id,w,&info)){info["reason"]=reason;return false;}
    if(!Make(image,c,id,cmd)){info["native_valid"]=false;info["reason"]="uplift_command_unavailable_or_rejected";return false;}
    return true;
}
bool Decode(Ptr image,Id c,Ptr cmd,Json& p){
    Id owner{},target{},flags{};
    if(!Profile(image)||!cmd||engine::Pointer(cmd)!=image+command::kVtableRva||
       !engine::Read(cmd+command::country,owner)||owner!=c||!engine::Read(cmd+command::species,target))return false;
    const auto species=mod::ResolveSpecies(image,target);
    if(!species||!engine::Read(species+mod::species::sapient,flags)||(flags&1))return false;
    p={{"action","begin_uplifting"},{"species_id",target},{"commit",true}};
    return true;
}
bool Capture(Ptr image,Id c,const Json& p,Witness& w){
    const auto actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,c);
    return !Scope(image,actor,c,Subject(p),w,nullptr);
}
bool Result(Ptr image,Id c,const Json& p,Witness& w,Json& effect){
    Id status{},next{};
    if(!w.uplifting||!w.world||w.country!=c||w.source!=Subject(p)||w.targets.empty()||
       !authority::Actor(image,c,w.actor)||engine::Pointer(image+sdk::glob::g_CurrentGameState)!=w.world)return false;
    const auto found=mod::Project(w.actor,w.project);
    if(!found||!*found||!mod::MatchProject(image,*found,w,status)||status>1||!IsUplift(image,*found)||
       !engine::Read(w.actor+mod::NextProjectOffset,next)||next!=w.project+1)return false;
    w.instance=*found;
    w.ticket=projects::ObserveProject(image,w.world,w.actor,c,w.instance,w.project);
    effect.update({{"action","begin_uplifting"},{"country_id",c},{"species_id",w.source},
        {"project_id",w.project},{"project_created",true},{"project_pairs_confirmed",true},
        {"uplift_target_confirmed",true},{"project_status_raw",status},{"project_state",mod::StateName(status)},
        {"all_source_colonies",true},{"target_colony_count",w.targets.size()},{"population_before",mod::Total(w.targets,true)},
        {"completed",false},{"completion_confirmed",false},{"uplift_confirmed",false}});
    const auto species=mod::ResolveSpecies(image,w.source);
    std::int64_t cost{};
    if(species&&mod::Price(image,w.actor,species,w.instance+mod::special::species,cost))
        effect["project_cost_raw"]=std::to_string(cost);
    mod::Research(image,w,effect);
    return true;
}
} // namespace uplift

bool UpliftProject(Ptr image,Ptr actor,Id c,Ptr instance,Id project,Json& out){
    Id owner{},actual{},target{},source{};
    Json ids;
    if(!instance||!authority::Actor(image,c,actor)||!engine::Read(instance+0x18,owner)||owner!=c||
       !engine::Read(instance+mod::special::id,actual)||actual!=project||
       !engine::Read(instance+mod::special::convert_to,target)||target==engine::InvalidId||
       !mod::ReadPairs(image,instance+mod::special::species,source,ids,uplift::MaxColonies)||
       target!=source||!mod::ResolveSpecies(image,source)||!uplift::IsUplift(image,instance))return false;
    Json targets=Json::array();
    for(const auto& id:ids){if(targets.size()==32)break;targets.push_back(id);}
    out.update({{"is_uplift",true},{"uplift_species_id",target},{"uplift_target_count",ids.size()},
        {"uplift_targets",std::move(targets)},{"uplift_targets_complete",ids.size()<=32}});
    return true;
}
