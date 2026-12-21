// Included in the same translation unit as the native project-success
// observer. 909E9F branches to 90E100 for uplift. Each eligible colony
// receives a species constructed from the pre-sapient at 90EC73, followed
// by a transfer at 90EC8F. The original reference need not change in place.
using ResidentsByColony=std::map<Id,species_scope::Counts>;
struct UpliftResolution {
    Ptr image{},world{},actor{},instance{};
    std::uint64_t ticket{};
    Id c{engine::InvalidId},project{engine::InvalidId},source{engine::InvalidId};
    std::vector<Id> colonies;
    ResidentsByColony previous;
    struct Transition {Id colony{},destination{};std::uint64_t converted{};};
    std::vector<Transition> changes;
    std::uint64_t sourceAtStart{},remaining{},converted{};
    bool measured{},confirmed{};
};
std::array<UpliftResolution,1024> resolutions{};
std::mutex resolutionLock;
bool ResolutionProfile(Ptr image)noexcept{
    using engine::Pointer;
    return Pointer(image+0x909e9f)==0xcb8b480000381ce8ULL&&Pointer(image+0x909eae)==0x0e01e90000424de8ULL&&
        Pointer(image+0x90e100)==0x4c894810245c8948ULL&&Pointer(image+0x90e1e5)==0x010000053c86f641ULL&&
        Pointer(image+0x90e270)==0x0fc084000f815be8ULL&&Pointer(image+0x90e294)==0x058b48ffbf0037e8ULL&&
        Pointer(image+0x90e367)==0x4801000007dc8d83ULL&&Pointer(image+0x90e54a)==0xd085892024448b41ULL&&
        Pointer(image+0x90e54f)==0x8b48000002d08589ULL&&Pointer(image+0x90ec73)==0xd88b48ff9f51b8e8ULL&&
        Pointer(image+0x90ec8f)==0xd38b48005d114ce8ULL&&Pointer(image+0x90ec9a)==0x8d4890ffeba8e1e8ULL;
}
bool Residents(Ptr image,Ptr actor,Id c,const std::vector<Id>& ids,ResidentsByColony& result){
    const std::set<Id> selected(ids.begin(),ids.end());
    if(selected.empty()||selected.size()!=ids.size())return false;
    const auto list=construction::OwnedColonies(image,c);
    if(!list.readable)return false;
    for(const auto& row:list.entries){
        const auto& p=row.target;
        if(!selected.contains(p.colony_id))continue;
        if(!row.reason.empty()||p.country!=actor||p.country_id!=c||result.contains(p.colony_id)||
           !species_scope::Population(image,p,result[p.colony_id]))return false;
    }
    return result.size()==selected.size()&&authority::Actor(image,c,actor);
}
void BeginResolution(Ptr image,Ptr world,Ptr actor,Ptr instance,std::uint64_t ticket,Id c,Id project,Id source,
                     const Json& colonies){
    if(!ResolutionProfile(image)||!uplift::IsUplift(image,instance))return;
    UpliftResolution local;
    local.image=image;local.world=world;local.actor=actor;local.instance=instance;local.ticket=ticket;
    local.c=c;local.project=project;local.source=source;local.colonies=colonies.get<std::vector<Id>>();
    if(!Residents(image,actor,c,local.colonies,local.previous))return;
    std::lock_guard lock(resolutionLock);
    auto& slot=resolutions[ticket%resolutions.size()];
    if(slot.ticket<ticket)slot=std::move(local);
}
bool FinishResolution(Ptr image,Ptr world,Ptr actor,Ptr instance,std::uint64_t ticket){
    auto& slot=resolutions[ticket%resolutions.size()];
    UpliftResolution local;
    {
        std::lock_guard lock(resolutionLock);
        if(slot.ticket!=ticket||slot.image!=image||slot.world!=world||slot.actor!=actor||slot.instance!=instance||
           slot.previous.empty()||slot.measured)return false;
        local=std::move(slot);
        slot=UpliftResolution{};
        slot.ticket=ticket;
    }
    // instance is now an identity token only. Never dereference it after
    // native script effects, even to fetch a name or project ID.
    ResidentsByColony current;
    if(!Residents(image,actor,local.c,local.colonies,current))return true;
    bool balanced=true;
    for(const auto id:local.colonies){
        auto& before=local.previous.at(id);
        auto& after=current.at(id);
        const auto had=before[local.source],left=after[local.source];
        local.sourceAtStart+=had;
        local.remaining+=left;
        before.erase(local.source);after.erase(local.source);
        // Account only for increases to a sapient species whose uplifter
        // is the authorized country. A missing source or a population loss
        // alone can never prove that uplift succeeded.
        Id successor=engine::InvalidId;
        std::uint64_t gain{};
        for(const auto& [species,amount]:after){
            const auto old=before.contains(species)?before.at(species):0;
            if(amount<=old)continue;
            const auto object=mod::ResolveSpecies(image,species);
            Id owner{},flags{};
            if(!object||!engine::Read(object+mod::species::uplifter,owner)||
               !engine::Read(object+mod::species::sapient,flags)){balanced=false;break;}
            if(owner!=local.c||!(flags&1))continue;
            if(successor!=engine::InvalidId){balanced=false;break;}
            successor=species;
            gain=amount-old;
        }
        if(left>had||had-left!=gain){balanced=false;continue;}
        if(gain){
            local.changes.push_back({id,successor,gain});
            local.converted+=gain;
        }
    }
    local.previous.clear();
    local.measured=true;
    local.confirmed=balanced&&local.sourceAtStart&&local.converted==local.sourceAtStart&&!local.remaining;
    if(engine::Pointer(image+sdk::glob::g_CurrentGameState)!=world||!authority::Actor(image,local.c,actor))return true;
    std::lock_guard lock(resolutionLock);
    if(slot.ticket==ticket)slot=std::move(local);
    return true;
}
bool DescribeResolution(Ptr image,const Witness& w,Json& out,bool detail){
    UpliftResolution sample;
    {
        std::lock_guard lock(resolutionLock);
        const auto& record=resolutions[w.ticket%resolutions.size()];
        if(!w.ticket||record.ticket!=w.ticket||!record.measured||record.actor!=w.actor||record.instance!=w.instance||
           record.world!=w.world||record.image!=image||record.source!=w.source||record.project!=w.project||
           record.c!=w.country||record.colonies.size()!=w.targets.size())return false;
        for(std::size_t i=0;i<w.targets.size();++i)if(w.targets[i].colony!=record.colonies[i])return false;
        sample=record;
    }
    out.update({{"population_basis","native_uplift_success_entry_and_return"},{"population_readback_complete",true},
        {"source_population_at_resolution",sample.sourceAtStart},{"source_population_after",sample.remaining},
        {"uplift_confirmed",sample.confirmed},{"converted_population",sample.confirmed?Json(sample.converted):Json(nullptr)},
        {"population_conversion_confirmed",sample.confirmed}});
    if(!sample.confirmed)return false;
    std::set<Id> successors;
    Json rows=Json::array();
    for(const auto& change:sample.changes){
        successors.insert(change.destination);
        if(detail&&rows.size()<128)rows.push_back({{"colony_id",change.colony},{"new_species_id",change.destination},
            {"converted_population",change.converted},{"uplifter_country_id",w.country},{"sapient",true}});
    }
    Json refs=Json::array();
    for(const auto id:successors){if(refs.size()==32)break;refs.push_back(id);}
    out.update({{"uplifted_species_ids",refs},{"uplifted_species_count",successors.size()},
        {"uplifted_species_ids_complete",refs.size()==successors.size()},{"uplifter_country_id",w.country}});
    if(successors.size()==1)out["new_species_id"]=*successors.begin();
    if(detail){
        out["resolution_populations_complete"]=rows.size()==sample.changes.size();
        out["resolution_populations"]=std::move(rows);
    }
    return true;
}
Json UpliftObservation(Ptr image,const Witness& state,bool detail){
    if(!state.uplifting||!state.world||!state.instance||state.project==engine::InvalidId||state.targets.empty()||
       state.source==engine::InvalidId||state.source!=state.destination||!authority::Actor(image,state.country,state.actor)||
       engine::Pointer(image+sdk::glob::g_CurrentGameState)!=state.world)return nullptr;
    const auto terminal=state.ticket?projects::TerminalState(image,state.world,state.actor,state.country,
        state.instance,state.project,state.ticket):std::optional<Id>{};
    const auto found=terminal?std::optional<Ptr>{}:mod::Project(state.actor,state.project);
    if(!terminal&&!found)return nullptr;
    const bool same=found&&*found==state.instance;
    Json out={{"action","begin_uplifting"},{"country_id",state.country},{"species_id",state.source},
        {"source_species_id",state.source},{"project_id",state.project},{"project_created",true},
        {"project_present",found?Json(same):Json(nullptr)},{"project_instance_observed",true},
        {"uplift_target_confirmed",true},{"all_source_colonies",true},{"target_colony_count",state.targets.size()},
        {"population_before",mod::Total(state.targets,true)},{"uplift_confirmed",false},
        {"project_completion_confirmed",false},{"completion_confirmed",false},{"completed",false}};
    Id status{};
    if(terminal&&(*terminal==2||*terminal==4)){
        status=*terminal;
        out.update({{"completion_basis","native_project_terminal_dispatch"},{"native_project_effects_returned",true}});
    }else if(same&&mod::MatchProject(image,state.instance,state,status)){
        if(status==2||status==4)out["completion_basis"]="native_project_status";
        mod::Research(image,state,out);
        out["days_left_raw"]=Number<std::int32_t>(state.instance+mod::special::days_left);
    }else{
        out.update({{"project_state","outcome_unknown"},{"species_project_state","outcome_unknown"},
            {"reason",!found||!*found?"project_removed_without_terminal_status":
                !same?"project_instance_changed":"uplift_pairs_or_state_unconfirmed"}});
        return out;
    }
    out.update({{"project_status_raw",status},{"project_state",mod::StateName(status)},
        {"species_project_state",mod::StateName(status)},{"project_completion_confirmed",status==2}});
    if(status==4)out["failure_confirmed"]=true;
    if(status==2){
        const bool confirmed=terminal&&DescribeResolution(image,state,out,detail);
        out.update({{"completion_confirmed",confirmed},{"completed",confirmed}});
        if(!confirmed)out["reason"]="uplift_project_completed_population_unconfirmed";
    }
    if(detail){
        Json rows=Json::array();
        for(const auto& target:state.targets){
            if(rows.size()==128)break;
            rows.push_back({{"colony_id",target.colony},{"population_before",target.source}});
        }
        out["targets_complete"]=rows.size()==state.targets.size();
        out["targets"]=std::move(rows);
    }
    if(!authority::Actor(image,state.country,state.actor)||
       engine::Pointer(image+sdk::glob::g_CurrentGameState)!=state.world)return nullptr;
    return out;
}
