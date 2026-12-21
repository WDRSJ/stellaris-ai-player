// Included by economy_research.cpp in ai_player (outside the anonymous
// namespace). Shared by SP and the two independent on-execute MP observers.
namespace empire_reforms {
namespace mod=modification;
#include "species_uplift.inc"
namespace species {

bool Decode(Ptr image,Id country,Ptr command,Json& canonical){
    return mod::Canonical(image,country,command,canonical)&&
        canonical.dump(-1,' ',true).size()<=reform_limits::DraftBytes;
}

bool Prepare(Ptr image,Id c,const Json& request,Ptr& command,Json& canonical,Json& output){
    const auto kind=Kind(request.value("action",""));
    if(command||!kind||*kind>=Government)return false;
    const auto actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,c);
    mod::Command cmd(image,*kind);
    output={{"submitted",false},{"status","unavailable_action"},{"native_valid",nullptr},{"selectable",false}};
    if(const auto reason=mod::Build(image,actor,c,request,cmd,canonical,output)){
        output["reason"]=reason;return false;
    }
    // The original request may fit even when inheritance or an all-colony
    // selection expands it past the paired recorder's bounded payload.
    if(canonical.dump(-1,' ',true).size()>reform_limits::DraftBytes||
       output.dump(-1,' ',true).size()>reform_limits::EvidenceBytes){
        output.update({{"reason","species_paired_receipt_too_large"},{"selectable",false}});return false;
    }
    output["status"]="prepared";
    command=std::exchange(cmd.object,Ptr{});
    return true;
}

bool Capture(Ptr image,Id c,const Json& p,Witness& state){
    const auto kind=Kind(p.value("action",""));
    if(!kind||*kind>=Government||mod::Fields(p,*kind))return false;
    const auto id=p.at("species_id").get<Id>();
    mod::Roster roster;
    if(!roster.read(state.actor)||!roster.allows(image,c,id,*kind))return false;
    const auto target=mod::ResolveSpecies(image,id);
    if(!target)return false;
    state.destination=id;
    state.before={{"founder",roster.founder}};
    if(*kind==Apply){
        if(!mod::ProjectProfile(image)||!p.contains("source_species_id")||!p.contains("colony_ids")||
           !mod::NextProject(state.actor,state.project))return false;
        state.source=p.at("source_species_id").get<Id>();
        bool all{};
        if(mod::Select(image,state.actor,c,state.source,id,p,state.targets,all))return false;
        const auto root=mod::Root(image,target);
        if(root==engine::InvalidId||mod::Root(image,mod::ResolveSpecies(image,state.source))!=root)return false;
        state.before.update({{"all_source_colonies",all},{"base_species_id",root}});
        return true;
    }
    state.before.update({{"templates",roster.templates},{"owned",roster.owned}});
    if(*kind==Delete)return true;
    Json appearance;
    mod::Traits traits;
    const auto root=mod::Root(image,target);
    if(root==engine::InvalidId||!mod::Appearance(target,appearance)||!traits.read(target)||!p.contains("trait_keys"))
        return false;
    state.before.update({{"appearance",std::move(appearance)},{"base_species_id",root},{"trait_keys",traits.keys},
        {"preference_key",traits.preference?Text(engine::String(traits.preference+sdk::rt::CTrait_key)):Json(nullptr)}});
    return true;
}

bool Result(Ptr image,Id c,const Json& p,Witness& state,Json& effect){
    const auto kind=Kind(p.value("action",""));
    const auto& before=state.before;
    if(!kind||*kind>=Government||!before.is_object()||p.at("species_id")!=state.destination||
       state.country!=c)return false;
    effect.update({{"action",Actions[*kind]},{"species_id",state.destination}});
    if(*kind==Apply){
        Id status{},next{};
        const auto found=mod::Project(state.actor,state.project);
        if(!found||!*found||!mod::MatchProject(image,*found,state,status)||
           !engine::Read(state.actor+mod::NextProjectOffset,next)||next!=state.project+1)return false;
        state.instance=*found;
        state.ticket=projects::ObserveProject(image,state.world,state.actor,c,state.instance,state.project);
        effect.update({{"project_created",true},{"project_pairs_confirmed",true},{"project_id",state.project},
            {"project_status_raw",status},{"project_state",mod::StateName(status)},{"source_species_id",state.source},
            {"base_species_id",before.at("base_species_id")},{"target_colony_count",state.targets.size()},
            {"all_source_colonies",before.at("all_source_colonies")},{"population_before",mod::Total(state.targets,true)},
            {"destination_population_before",mod::Total(state.targets,false)},{"completed",false},{"completion_confirmed",false}});
        std::int64_t cost{};
        const auto target=mod::ResolveSpecies(image,state.destination);
        if(target&&mod::Price(image,state.actor,target,state.instance+mod::special::species,cost))
            effect["project_cost_raw"]=std::to_string(cost);
        mod::Research(image,state,effect);
        return true;
    }
    mod::Roster after;
    if(!after.read(state.actor)||after.founder!=before.at("founder"))return false;
    auto templates=before.at("templates").get<std::set<Id>>();
    auto owned=before.at("owned").get<std::set<Id>>();
    if(*kind==Delete||*kind==Update){
        if(!templates.erase(state.destination)||!owned.erase(state.destination)||
           after.templates.contains(state.destination)||after.owned.contains(state.destination))return false;
    }
    if(*kind==Delete){
        if(after.templates!=templates||after.owned!=owned)return false;
        effect.update({{"template_removed_from_empire",true},{"removed_from_owned_species",true},
            {"unrelated_templates_preserved",true},{"completed",true},{"completion_confirmed",true}});
        return true;
    }
    if(after.templates.size()!=templates.size()+1)return false;
    Id successor=engine::InvalidId;
    for(const auto id:after.templates){
        if(templates.contains(id))continue;
        if(successor!=engine::InvalidId||id==state.destination)return false;
        successor=id;
    }
    if(successor==engine::InvalidId)return false;
    templates.insert(successor);
    // An empire can already have residents of this species without having
    // saved their template. The native registrar may reuse their reference.
    owned.insert(successor);
    if(templates!=after.templates||owned!=after.owned)return false;
    const auto actual=mod::ResolveSpecies(image,successor);
    mod::Traits traits;
    Json appearance;
    const auto& original=before.at("appearance");
    if(!actual||!mod::Appearance(actual,appearance)||!traits.read(actual)||
       mod::Root(image,actual)!=before.at("base_species_id")||Json(traits.keys)!=p.at("trait_keys")||
       appearance.at("class_key")!=original.at("class_key")||appearance.at("portrait")!=original.at("portrait"))
        return false;
    if(p.contains("name")){
        if(!mod::Literal(actual,p.at("name").get_ref<const std::string&>()))return false;
    }else if(appearance.at("names")!=original.at("names"))return false;
    effect.update({{"trait_keys_before",before.at("trait_keys")},{"preference_key_before",before.at("preference_key")},
        {"base_species_id",before.at("base_species_id")},{"new_species_id",successor},
        {"template_configuration_confirmed",true},{"unrelated_templates_preserved",true},
        {"completed",true},{"completion_confirmed",true}});
    const auto& names=original.at("names");
    if(!p.contains("name")&&names.at(0).at("literal")==true&&names.at(0)==names.at(1)&&names.at(0)==names.at(2)&&
       names.at(0).at("key").get_ref<const std::string&>().size()<=mod::MaxNameBytes)
        effect["unchanged_literal_name"]=names.at(0).at("key");
    if(*kind==Update)effect["previous_template_removed"]=true;
    return true;
}
} // namespace species

namespace {
#include "species_uplift_resolution.inc"
// Native success (909E40) runs the species conversion (90EF20) before
// returning. Preserve a bounded before/after window keyed to world.cpp's
// non-reused ticket. A delayed MP read must not sample a later day's pops.
struct ConversionWindow {
    Ptr image{},world{},actor{},instance{};
    std::uint64_t ticket{};
    Id c{},project{},source{},destination{};
    mod::Targets before,after;
};
std::mutex conversionLock;
std::array<ConversionWindow,1024> conversions{};

bool Conversion(const Witness& state,Json& out,bool detail){
    if(!state.ticket)return false;
    ConversionWindow receipt;
    {
        std::lock_guard lock(conversionLock);
        const auto& w=conversions[state.ticket%conversions.size()];
        if(w.ticket!=state.ticket||w.world!=state.world||w.actor!=state.actor||w.instance!=state.instance||
           w.c!=state.country||w.project!=state.project||w.source!=state.source||w.destination!=state.destination||
           w.before.size()!=state.targets.size()||w.after.size()!=state.targets.size())return false;
        receipt=w;
    }
    bool balanced=true;
    std::uint64_t converted{};
    for(std::size_t i=0;i<state.targets.size();++i){
        const auto& a=receipt.before[i];
        const auto& b=receipt.after[i];
        if(a.colony!=state.targets[i].colony||a.colony!=b.colony)return false;
        if(a.source<b.source||a.destination>b.destination||a.source-b.source!=b.destination-a.destination)
            balanced=false;
        else converted+=a.source-b.source;
    }
    const auto remaining=mod::Total(receipt.after,true);
    out.update({{"source_population_at_resolution",mod::Total(receipt.before,true)},
        {"target_population_at_resolution",mod::Total(receipt.before,false)},
        {"source_population_after",remaining},{"target_population_after",mod::Total(receipt.after,false)},
        {"population_basis","native_project_success_entry_and_return"},{"population_readback_complete",true},
        {"population_change_observed",receipt.before!=receipt.after},
        {"population_conversion_confirmed",balanced?Json(converted>0&&!remaining):Json(nullptr)},
        {"converted_population",balanced?Json(converted):Json(nullptr)}});
    if(detail)out["resolution_populations"]=mod::PopulationRows(receipt.before,&receipt.after);
    return true;
}
} // namespace

void SampleConversion(Ptr image,Ptr actor,Ptr instance,std::uint64_t ticket,bool after) noexcept{
    try{
        if(!ticket||!image||!actor||!instance)return;
        const auto world=engine::Pointer(image+sdk::glob::g_CurrentGameState);
        if(!world)return;
        auto& slot=conversions[ticket%conversions.size()];
        ConversionWindow w;
        Json ids;
        if(!after){
            Id status{};
            if(!engine::Read(instance+0x18,w.c)||!authority::Actor(image,w.c,actor)||
               !engine::Read(instance+mod::special::id,w.project)||w.project==engine::InvalidId||
               !engine::Read(instance+mod::special::status,status)||status!=2||
               !engine::Read(instance+mod::special::convert_to,w.destination)||w.destination==engine::InvalidId||
               !mod::ReadPairs(image,instance+mod::special::species,w.source,ids,
                   static_cast<Id>(uplift::MaxColonies)))return;
            if(w.source==w.destination){
                BeginResolution(image,world,actor,instance,ticket,w.c,w.project,w.source,ids);
                return;
            }
            w.image=image;w.world=world;w.actor=actor;w.instance=instance;w.ticket=ticket;
        }else{
            // Native effect scripts may have freed this project already.
            if(FinishResolution(image,world,actor,instance,ticket))return;
            std::lock_guard lock(conversionLock);
            if(slot.ticket!=ticket||slot.image!=image||slot.world!=world||slot.actor!=actor||
               slot.instance!=instance||slot.before.empty()||!slot.after.empty())return;
            w=slot;
            ids=mod::ColonyIds(w.before);
        }
        bool ignored{};
        if(!authority::Actor(image,w.c,actor)||mod::Select(image,actor,w.c,w.source,w.destination,
            Json{{"colony_ids",std::move(ids)}},after?w.after:w.before,ignored,true)||
            engine::Pointer(image+sdk::glob::g_CurrentGameState)!=world)return;
        std::lock_guard lock(conversionLock);
        if(after?(slot.ticket!=ticket||!slot.after.empty()):slot.ticket>=ticket)return;
        slot=std::move(w);
    }catch(...){
        // The observer must never interrupt, replace, or retry the game call.
    }
}

namespace {
bool Current(Ptr image,const Witness& state){
    return state.world&&state.world==engine::Pointer(image+sdk::glob::g_CurrentGameState)&&
        authority::Actor(image,state.country,state.actor)&&state.instance&&state.project!=engine::InvalidId&&
        state.source!=engine::InvalidId&&state.destination!=engine::InvalidId&&!state.targets.empty();
}
void PopulationChange(Ptr image,const Witness& state,Json& out,bool detail){
    mod::Targets counts;
    bool unused{};
    const Json selected{{"colony_ids",mod::ColonyIds(state.targets)}};
    const auto reason=mod::Select(image,state.actor,state.country,state.source,state.destination,selected,counts,unused,true);
    out.update({{"population_readback_complete",!reason},{"population_conversion_confirmed",nullptr},
        {"source_population_before",mod::Total(state.targets,true)},{"target_population_before",mod::Total(state.targets,false)}});
    if(reason){out["population_readback_reason"]=reason;return;}
    out.update({{"source_population_after",mod::Total(counts,true)},{"target_population_after",mod::Total(counts,false)},
        {"population_change_observed",counts!=state.targets},{"population_basis","selected_colonies_at_observation"}});
    if(detail)out["target_populations"]=mod::PopulationRows(state.targets,&counts);
}

Json Observe(Ptr image,const Witness& state,bool detail){
    if(state.uplifting)return UpliftObservation(image,state,detail);
    if(!Current(image,state)||!mod::ProjectProfile(image))return nullptr;
    const auto terminal=state.ticket?projects::TerminalState(image,state.world,state.actor,state.country,
        state.instance,state.project,state.ticket):std::optional<Id>{};
    const auto found=terminal?std::optional<Ptr>{}:mod::Project(state.actor,state.project);
    if(!terminal&&!found)return nullptr;
    const bool same=found&&*found==state.instance;
    Json out{{"action",Actions[Apply]},{"country_id",state.country},{"species_id",state.destination},
        {"target_species_id",state.destination},{"source_species_id",state.source},{"project_id",state.project},
        {"project_present",found?Json(same):Json(nullptr)},{"project_created",true},{"project_instance_observed",true},
        {"source_population_before",mod::Total(state.targets,true)},{"target_population_before",mod::Total(state.targets,false)},
        {"target_colony_count",state.targets.size()},{"completion_confirmed",false},{"completed",false}};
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
                !same?"project_instance_changed":"project_pairs_or_state_unconfirmed"}});
        if(detail)PopulationChange(image,state,out,true);
        return out;
    }
    out.update({{"project_status_raw",status},{"project_state",mod::StateName(status)},
        {"species_project_state",mod::StateName(status)},{"completed",status==2},{"completion_confirmed",status==2}});
    if(status==4)out["failure_confirmed"]=true;
    const bool measured=status==2&&terminal&&Conversion(state,out,detail);
    if(!measured){
        if(detail)PopulationChange(image,state,out,true);
        else if(status==2||status==4)
            out.update({{"population_conversion_confirmed",nullptr},{"population_readback_complete",false}});
    }
    if(!Current(image,state))return nullptr;
    return out;
}
}

Json Follow(Ptr image,const Witness& state){
    return Observe(image,state,false);
}
bool Terminal(const Witness& state,const Json& v){
    if(!v.is_object()||v.value("action","")!=(state.uplifting?"begin_uplifting":Actions[Apply])||v.value("country_id",UINT32_MAX)!=state.country||
       v.value("species_id",UINT32_MAX)!=state.destination||v.value("source_species_id",UINT32_MAX)!=state.source||
       v.value("project_id",UINT32_MAX)!=state.project||!v.contains("completion_basis"))return false;
    const auto status=v.value("project_status_raw",UINT32_MAX);
    if(state.uplifting&&(!v.value("uplift_target_confirmed",false)||(status==2&&!v.value("uplift_confirmed",false))))return false;
    return (status==2&&v.value("project_state","")=="completed"&&v.value("completion_confirmed",false))||
        (status==4&&v.value("project_state","")=="failed"&&v.value("failure_confirmed",false));
}

bool Watch::CanTrack(Id c,std::uint64_t scope,std::string_view operation)const{
    if(!scope||operation.empty()||entries.size()>=4096)return false;
    return std::none_of(entries.begin(),entries.end(),[&](const Entry& e){
        return e.scope==scope&&e.state.country==c&&e.operation==operation;
    });
}
void Watch::Track(Witness&& state,std::uint64_t scope,std::string_view operation){
    auto& entry=entries.emplace_back();
    entry.state=std::move(state);
    entry.scope=scope;
    entry.operation=operation;
}
Json Watch::Read(Ptr image,Id c,std::uint64_t scope,std::string_view operation)const{
    for(const auto& entry:entries)if(entry.scope==scope&&entry.state.country==c&&entry.operation==operation)
        return Observe(image,entry.state,true);
    return nullptr;
}
void Watch::Sample(Ptr image,Id c,std::uint64_t scope,std::string_view date,Json& events){
    if(entries.empty())return;
    const auto world=engine::Pointer(image+sdk::glob::g_CurrentGameState);
    Id hours{};
    if(!world||!engine::Read(world+sdk::rt::CGameState_date_hours,hours))return;
    std::erase_if(entries,[&](Entry& entry){
        if(entry.scope!=scope||entry.state.country!=c||entry.state.world!=world)return false;
        if(entry.hours==hours&&entry.last.is_object()&&
           (!entry.state.ticket||!projects::TerminalState(image,world,entry.state.actor,c,entry.state.instance,
               entry.state.project,entry.state.ticket)))return false;
        const auto observation=Follow(image,entry.state);
        if(!observation.is_object())return false;
        entry.hours=hours;
        const auto phase=observation.value("project_state","outcome_unknown");
        const bool terminal=Terminal(entry.state,observation);
        if(entry.last==observation)return false;
        entry.last=observation;
        if(phase=="available"&&entry.phase.empty())return false;
        const auto status=terminal?phase:phase=="in_progress"?"executing":"outcome_unknown";
        auto event=observation;
        event.update({{"operation_id",entry.operation},{"event","species_project_"+status},
            {"status",status},{"game_date",date},{"do_not_retry",true},{"urgent",entry.phase!=phase}});
        if(phase=="available")event["reason"]="species_project_no_longer_in_progress";
        entry.phase=phase;
        events.push_back(std::move(event));
        return terminal;
    });
}
} // namespace empire_reforms

nlohmann::json ExecuteSpeciesTemplate(std::uintptr_t image,std::uint32_t c,std::uint32_t id,
    const nlohmann::json& args,const std::function<bool()>& live,empire_reforms::Watch* watch,
    std::uint64_t scope,std::string_view operation){
    namespace reform=empire_reforms;
    Json out{{"status","unavailable_action"},{"submitted",false},{"species_id",id},{"country_id",c},
        {"native_valid",nullptr},{"selectable",false}};
    const auto reject=[&](const char* reason){out["reason"]=reason;out["selectable"]=false;return out;};
    const auto kind=reform::Kind(args.value("action",""));
    if(!kind||*kind==reform::Delete||*kind>=reform::Government||!args.contains("species_id")||
       args.at("species_id")!=id||!live())return reject("species_template_context_unavailable");
    if(*kind==reform::Apply&&(!watch||!watch->CanTrack(c,scope,operation)))return reject("species_project_tracking_unavailable");
    const auto actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,c);
    modification::Command command(image,*kind);
    Json canonical;
    if(const auto reason=modification::Build(image,actor,c,args,command,canonical,out))return reject(reason);
    reform::Witness state;
    if(!live()||!reform::Capture(image,c,canonical,state)||state.actor!=actor)return reject("species_template_baseline_unavailable");
    if(*kind==reform::Apply&&(modification::PopulationRows(state.targets)!=out.at("target_populations")||
       (!args.contains("colony_ids")&&state.before.at("all_source_colonies")!=true)))
        return reject("species_target_population_changed");
    if(!live()||!authority::Actor(image,c,actor)||command.check()!=1)return reject("species_template_context_changed");
    // Once Execute is entered, never issue a fallback or infer failure from
    // an unreadable or delayed result, including on a native exception.
    out.update({{"status","outcome_unknown"},{"submitted",nullptr},{"selectable",false},{"do_not_retry",true},
        {"reason","species_template_native_outcome_unconfirmed"},{"completion_confirmed",false}});
    if(!command.execute())return out;
    out.update({{"submitted",true},{"native_call_returned",true}});
    Json effect=Json::object();
    if(!live()||!reform::Result(image,c,canonical,state,effect))return out;
    out.update(effect);
    out.erase("reason");
    out.update({{"native_confirmed",true},{"accepted",true}});
    if(*kind==reform::Apply){
        out.update({{"status","ok"},{"project_instance_observed",true},{"late_readback_eligible",true},
            {"target_species_id",id},{"source_population_before",modification::Total(state.targets,true)},
            {"target_population_before",modification::Total(state.targets,false)}});
        watch->Track(std::move(state),scope,operation);
    }else{
        out.update({{"status","completed"},{"template_created",*kind==reform::Create},
            {"template_changed",*kind==reform::Update}});
        out["resulting_template"]=ReadSpecies(image,effect.at("new_species_id").get<std::uint32_t>());
    }
    return out;
}
