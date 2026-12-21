// Yidhar/stellaris-mcp's MIT-licensed OutlinerManager uses these same native
// army-reference array commands. Resolve current full references for this country.
namespace ai_player::embark::garrison {
namespace {
namespace dis=sdk::cmd::disband_army_command;
constexpr Ptr DisbandDestroy=0x1ee1180, DisbandValidate=0x1ee1a90, DisbandExecute=0x1ee11f0, Reserve=0x28d7f0;

Id Number(const Json& p,const char* key){
    const auto it=p.find(key);
    return it!=p.end()&&it->is_number_integer()&&*it>=0&&*it<InvalidId?it->get<Id>():InvalidId;
}

struct OwnedCommand {
    Ptr b{},value{};
    bool disband{};
    ~OwnedCommand(){
        if(!value)return;
        __try { reinterpret_cast<void(*)(Ptr,unsigned)>(b+(disband?DisbandDestroy:Dtor))(value,1); }
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Build(const std::vector<Ptr>& armies,Id single) noexcept {
        __try {
            if(disband){
                value=reinterpret_cast<Ptr(*)()>(b+dis::kFactoryRva)();
                if(!value||Pointer(value)!=b+dis::kVtableRva||Pointer(value+0x20)!=b+RefArray)return false;
                reinterpret_cast<void(*)(Ptr,Id)>(b+Reserve)(value+0x20,1);
                const auto item=Pointer(value+0x28);
                if(!item||!Is(value+0x30,Id{1})||!Is(value+0x34,Id{}))return false;
                *reinterpret_cast<Id*>(item)=single;
                *reinterpret_cast<Id*>(value+0x34)=1;
            }else{
                const auto storage=reinterpret_cast<Ptr(*)(std::size_t)>(b+sdk::kRvaEngineAlloc)(mv::kSize);
                if(!storage)return false;
                const auto count=static_cast<int>(armies.size());
                if(reinterpret_cast<Ptr(*)(Ptr,const Ptr*,int)>(b+Ctor)(storage,armies.data(),count)!=storage)return false;
                value=storage;
            }
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){ return false; }
    }
    int Validate()const noexcept {
        __try { return reinterpret_cast<bool(*)(Ptr,void*)>(b+(disband?DisbandValidate:Valid))(value,nullptr)?1:0; }
        __except(EXCEPTION_EXECUTE_HANDLER){ return -1; }
    }
    bool Run()const noexcept {
        __try { reinterpret_cast<void(*)(Ptr)>(b+(disband?DisbandExecute:Execute))(value);return true; }
        __except(EXCEPTION_EXECUTE_HANDLER){ return false; }
    }
};

bool Current(Ptr b,Id country,const Witness& w){
    return w.state&&Pointer(b+glob::g_CurrentGameState)==w.state&&
        authority::Actor(b,country,w.actor)&&Resolve(b,db::CPlanet,rt::CPlanet_id,w.planet)==w.planet_object&&
        Resolve(b,db::CColony,rt::CColony_id,w.colony)==w.colony_object&&
        Is(w.planet_object+CPlanet::colony,w.colony)&&Is(w.planet_object+CPlanet::owner,country)&&
        Is(w.planet_object+CPlanet::controller,country)&&Is(w.colony_object+CColony::carrier,w.planet)&&
        Is(w.colony_object+CColony::carrier+4,Byte{});
}

std::optional<Witness> Planet(Ptr b,Id country,Id planet){
    Witness w;
    w.state=Pointer(b+glob::g_CurrentGameState);
    w.actor=Resolve(b,db::CCountry,rt::CCountry_id,country);
    w.planet=planet;
    w.planet_object=Resolve(b,db::CPlanet,rt::CPlanet_id,planet);
    if(!w.planet_object||!Read(w.planet_object+CPlanet::colony,w.colony))return {};
    w.colony_object=Resolve(b,db::CColony,rt::CColony_id,w.colony);
    if(!w.colony_object||!Current(b,country,w)||!Is(w.colony_object+CColony::ground_combat,InvalidId)||
       !Read(w.state+rt::CGameState_date_hours,w.hours))return {};
    const auto planets=Members(w.actor+CCountry::owned_planets);
    const auto army=Members(w.colony_object+CColony::army),owned=Members(w.actor+CCountry::owned_armies);
    if(!planets||!std::ranges::binary_search(*planets,w.colony)||!army||!owned)return {};
    w.before=*army;
    w.owned=*owned;
    return w;
}

Ptr Eligible(Ptr b,Id country,const Witness& w,Id id,bool disband){
    if(!std::ranges::binary_search(w.owned,id)||!std::ranges::binary_search(w.before,id))return 0;
    const auto army=Resolve(b,db::CArmy,rt::CArmy_id,id);
    std::int64_t health{};
    if(!army||!Is(army+CArmy::owner,country)||!Is(army+CArmy::colony,w.colony)||
       !Is(army+CArmy::ship,InvalidId)||!Is(army+CArmy::ground_combat,InvalidId)||
       !Is(army+CArmy::alive,Byte{1})||!Read(army+CArmy::health,health)||health<=0)return 0;
    if(disband)return army;
    const auto type=Pointer(army+CArmy::type);
    return type&&Is(type+army_type::Occupation,Byte{})&&Is(type+army_type::Defense,Byte{})&&
        Is(army+CArmy::retreat_date,Id{})&&Is(army+CArmy::disengaged,Byte{})?army:0;
}

std::optional<Ids> CommandIds(Ptr b,Ptr command,bool disband){
    if(!command||Pointer(command)!=b+(disband?dis::kVtableRva:mv::kVtableRva)||
       Pointer(command+0x20)!=b+RefArray||(!disband&&!Is(command+mv::retreat,Byte{})))return {};
    const auto refs=Members(command+0x20);
    if(!refs||refs->empty()||(disband&&refs->size()!=1))return {};
    return refs;
}

Json Arguments(Id planet,const Ids& ids,bool disband){
    Json result={{"action",disband?"disband":"embark_all"},{"planet_id",planet},{"commit",true}};
    if(disband)result["army_id"]=ids.front();
    else result["army_ids"]=ids;
    return result;
}

// 1EE26DD checks each reference with this predicate and returns at the first
// refusal. A rejected batch does not imply that every member was ineligible.
int MemberValid(Ptr b,Ptr army) noexcept {
    __try {return reinterpret_cast<bool(*)(Ptr)>(b+0x8F3120)(army)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}

Json Refusal(Ptr b,const Witness& w,const Ids& ids,const std::vector<Ptr>& objects){
    Json rejected=Json::array();
    bool complete=true;
    for(std::size_t i=0;i<ids.size();++i){
        const auto allowed=MemberValid(b,objects[i]);
        if(allowed==0)rejected.push_back(ids[i]);
        if(allowed<0)complete=false;
    }
    auto result=Deny("native_army_command_rejected");
    result.update({{"action","embark_all"},{"planet_id",w.planet},{"colony_id",w.colony},
        {"army_ids",ids},{"army_count",ids.size()},{"native_valid",false},{"embarked_count",0},
        {"rejected_count",rejected.size()},{"member_validation_complete",complete},
        {"rejected_army_ids",std::move(rejected)}});
    return result;
}
}

bool DisbandProfile(Ptr b) noexcept {
    const auto table=b+dis::kVtableRva;
    return b&&Pointer(table)==b+DisbandDestroy&&Pointer(table+0x40)==b+DisbandValidate&&Pointer(table+0x48)==b+DisbandExecute&&
        Pointer(b+dis::kFactoryRva)==0x38b928ec8348ULL&&Pointer(b+Reserve)==0x8348571024748948ULL&&
        Pointer(b+DisbandValidate)==0xc3c0950f00347983ULL&&m56::effects::entry(b,DisbandExecute,0x4154415756535540ULL);
}

bool Decode(Ptr b,Id country,Ptr command,bool disband,Json& args){
    const auto ids=CommandIds(b,command,disband);
    if(!ids)return false;
    const auto first=Resolve(b,db::CArmy,rt::CArmy_id,ids->front());
    Id colonyId{},planet{};
    if(!first||!Read(first+CArmy::colony,colonyId))return false;
    const auto colony=Resolve(b,db::CColony,rt::CColony_id,colonyId);
    if(!colony||!Is(colony+CColony::carrier+4,Byte{})||!Read(colony+CColony::carrier,planet))return false;
    args=Arguments(planet,*ids,disband);
    Witness witness;
    return Capture(b,country,args,witness);
}

bool Capture(Ptr b,Id country,const Json& args,Witness& witness){
    const bool disband=args.value("action","")=="disband";
    auto before=Planet(b,country,Number(args,"planet_id"));
    if(!before)return false;
    if(disband){
        const auto id=Number(args,"army_id");
        if(!Eligible(b,country,*before,id,true))return false;
        before->targets.push_back(id);
    }else{
        if(args.value("action","")!="embark_all"||!args.contains("army_ids")||!args.at("army_ids").is_array()||
           args.at("army_ids").empty()||args.at("army_ids").size()>SoloManifestLimit)return false;
        for(const auto& row:args.at("army_ids")){
            if(!row.is_number_integer()||row<0||row>=InvalidId)return false;
            const auto id=row.get<Id>();
            const auto army=Eligible(b,country,*before,id,false);
            if(!army)return false;
            before->targets.push_back(id);
            before->target_objects.push_back(army);
        }
        if(!std::ranges::is_sorted(before->targets)||std::ranges::adjacent_find(before->targets)!=before->targets.end())return false;
    }
    witness=std::move(*before);
    return true;
}

Json Prepare(Ptr b,Id country,const Json& p,Ptr& command,Json& normalized,bool paired){
    const bool disband=p.value("action","")=="disband";
    if(command||(!disband&&p.value("action","")!="embark_all")||p.value("commit",false)!=true||p.size()!=(disband?4u:3u)||
       (disband?!DisbandProfile(b):!Profile(b)))return Deny("native_army_command_profile_or_fields_unavailable");
    auto before=Planet(b,country,Number(p,"planet_id"));
    if(!before)return Deny("owned_planet_garrison_unavailable","invalid_target");
    Ids ids;
    std::vector<Ptr> objects;
    if(disband){
        const auto id=Number(p,"army_id");
        const auto army=Eligible(b,country,*before,id,true);
        if(!army)return Deny("owned_ground_army_required","invalid_target");
        ids.push_back(id);
        objects.push_back(army);
    }else for(Id id:before->before){
        const auto army=Eligible(b,country,*before,id,false);
        if(army){ids.push_back(id);objects.push_back(army);}
    }
    if(ids.empty())return Deny("no_embarkable_ground_armies");
    const auto limit=paired?PairedManifestLimit:SoloManifestLimit;
    if(ids.size()>limit){
        auto denied=Deny("army_manifest_exceeds_verified_batch_capacity");
        denied.update({{"army_count",ids.size()},{"manifest_limit",limit},{"submitted",false}});
        return denied;
    }
    OwnedCommand native{b,0,disband};
    if(!native.Build(objects,ids.front())||CommandIds(b,native.value,disband)!=std::optional{ids})
        return Deny("army_command_references_unavailable");
    const auto valid=native.Validate();
    if(!disband&&valid==0)return Refusal(b,*before,ids,objects);
    if(valid!=1)return Deny(valid==0?"native_army_command_rejected":"native_army_validation_unavailable");
    normalized=Arguments(before->planet,ids,disband);
    command=native.value;
    native.value=0;
    return {{"status","prepared"},{"planet_id",before->planet},{"colony_id",before->colony},{"army_count",ids.size()}};
}

Json FollowDisband(Ptr b,Id country,const Witness& w){
    if(!Current(b,country,w)||w.targets.size()!=1)return nullptr;
    const auto id=w.targets.front();
    const auto owns=Members(w.actor+CCountry::owned_armies),stationed=Members(w.colony_object+CColony::army);
    if(!owns||!stationed)return nullptr;
    const bool removed=!std::ranges::binary_search(*owns,id)&&!std::ranges::binary_search(*stationed,id);
    if(removed)return {{"disband_applied",true},{"army_removed",true},{"completion_confirmed",true},{"army_id",id}};
    const auto army=Resolve(b,db::CArmy,rt::CArmy_id,id);
    if(!army||!Is(army+CArmy::owner,country)||!Is(army+CArmy::health,std::int64_t{}))return nullptr;
    return {{"disband_applied",true},{"army_removed",false},{"completion_confirmed",false},{"army_id",id}};
}

bool Result(Ptr b,Id country,bool disband,const Witness& w,Json& effect){
    if(!Current(b,country,w))return false;
    effect.update({{"planet_id",w.planet},{"colony_id",w.colony}});
    if(disband){
        const auto after=FollowDisband(b,country,w);
        if(!after.is_object())return false;
        effect.update(after);
        effect["completed"]=after.at("completion_confirmed");
        return true;
    }
    const auto remaining=Members(w.colony_object+CColony::army);
    const auto owned=Members(w.actor+CCountry::owned_armies);
    if(!remaining||!owned||*owned!=w.owned||w.targets.empty()||w.target_objects.size()!=w.targets.size())return false;
    // Check all non-targets exactly, but a temporarily detached target may
    // still lack its ship backlink. Keep the confirmed siblings in that case.
    Ids outsideBefore,outsideAfter;
    std::ranges::set_difference(w.before,w.targets,std::back_inserter(outsideBefore));
    std::ranges::set_difference(*remaining,w.targets,std::back_inserter(outsideAfter));
    if(outsideBefore!=outsideAfter)return false;
    // Resolve each fleet roster once, even for a many-thousand-army batch.
    const std::set<Id> manifest(w.targets.begin(),w.targets.end());
    if(manifest.size()!=w.targets.size())return false;
    const auto roster=armies::ReadManifest(b,country,manifest);
    if(!roster||!roster->absent.empty())return false;
    Json embarked=Json::array(),unconfirmed=Json::array();
    for(std::size_t index=0;index<w.targets.size();++index){
        const Id id=w.targets[index];
        const auto it=roster->located.find(id);
        if(it!=roster->located.end()&&it->second.ship!=InvalidId&&
           Resolve(b,db::CArmy,rt::CArmy_id,id)==w.target_objects[index]&&
           !std::ranges::binary_search(*remaining,id)&&authority::OwnFleet(b,country,it->second.fleet)){
            embarked.push_back(Json::array({id,it->second.ship,it->second.fleet}));
        }else unconfirmed.push_back(id);
    }
    if(!Current(b,country,w)||Members(w.colony_object+CColony::army)!=remaining)return false;
    effect.update({{"army_ids",w.targets},{"transport_assignments",std::move(embarked)},{"unconfirmed_army_ids",unconfirmed},
        {"army_count",w.targets.size()},{"unconfirmed_count",unconfirmed.size()},{"rejected_count",0},
        {"embarked_count",w.targets.size()-unconfirmed.size()},
        {"partial_execution",unconfirmed.size()==w.targets.size()?Json(nullptr):Json(!unconfirmed.empty())},
        {"completed",unconfirmed.empty()}});
    return true;
}

Json Options(Ptr b,Id country,Id planet,Id army,bool submit,bool paired){
    const auto w=Planet(b,country,planet);
    if(!w)return {{"available",false},{"reason","owned_idle_planet_garrison_unavailable"}};
    auto options=Json::array();
    if(Profile(b)){
        const Json args={{"action","embark_all"},{"planet_id",planet},{"commit",true}};
        OwnedCommand command{b};
        Json normalized;
        auto preview=Prepare(b,country,args,command.value,normalized,paired);
        // The full rejected roster belongs to an original operation only.
        preview.erase("army_ids");
        preview.erase("rejected_army_ids");
        preview.update({{"action","embark_all"},{"planet_id",planet},{"native_valid",command.value!=0}});
        if(submit&&command.value)preview["arguments"]=args;
        options.push_back(std::move(preview));
    }
    if(army!=InvalidId&&DisbandProfile(b)&&Eligible(b,country,*w,army,true)){
        const Json args={{"action","disband"},{"planet_id",planet},{"army_id",army},{"commit",true}};
        OwnedCommand command{b,0,true};
        Json normalized;
        auto preview=Prepare(b,country,args,command.value,normalized);
        preview.update({{"action","disband"},{"planet_id",planet},{"army_id",army},{"native_valid",command.value!=0}});
        if(submit&&command.value)preview["arguments"]=args;
        options.push_back(std::move(preview));
    }
    return {{"available",true},{"planet_id",planet},{"colony_id",w->colony},{"options",std::move(options)}};
}

Json Watch::Submit(Ptr b,Id country,std::uint64_t scope,std::string_view operation,const Json& p,const Guard& live){
    const bool disband=p.value("action","")=="disband";
    if(!scope||operation.empty()||!live())return Deny("army_command_authority_unavailable");
    const auto world=Pointer(b+glob::g_CurrentGameState);
    if(!world)return Deny("army_command_world_unavailable");
    std::erase_if(pending_,[&](const Pending& order){return order.witness.state!=world;});
    if(pending_.size()>=128)return Deny("army_readback_capacity_reached");
    OwnedCommand cmd{b,0,disband};
    Json args;
    auto result=Prepare(b,country,p,cmd.value,args);
    if(!cmd.value)return result;
    Witness before;
    if(!Capture(b,country,args,before)||!live()||cmd.Validate()!=1||!live())return Deny("army_command_targets_changed");
    // Store the original full references before Execute. A failed first
    // read, including a partially updated colony array, must keep this order.
    pending_.push_back({scope,std::string(operation),std::move(before),disband});
    auto& order=pending_.back();
    const auto& witness=order.witness;
    result.update({{"status","outcome_unknown"},{"country_id",country},{"action",p.at("action")},
        {"submitted",true},{"do_not_retry",true},{"completion_confirmed",false},{"readback_confirmed",false},
        {"late_readback_eligible",true},{"observation_window_ended",false}});
    if(!disband)result.update({{"army_ids",witness.targets},{"unconfirmed_army_ids",witness.targets},
        {"unconfirmed_count",witness.targets.size()},{"embarked_count",0},{"transport_assignments",Json::array()}});
    if(!live()||!Current(b,country,witness)||!Is(world+rt::CGameState_date_hours,witness.hours)){
        pending_.pop_back();
        return Deny("army_command_authority_changed");
    }
    result["native_call_returned"]=cmd.Run();
    if(!live()||!Result(b,country,disband,witness,result)){result["reason"]="army_command_effect_unconfirmed";return result;}
    const bool done=result.at("completed")==true;
    if(!disband&&result.at("transport_assignments").size()>m56::army_receipts::PageSize){
        if(publications_.size()>=8)publications_.erase(publications_.begin());
        publications_.push_back({scope,order.operation,witness.planet,witness.colony,result.at("transport_assignments")});
    }
    if(!disband&&!done){
        order.assignments=result.at("transport_assignments");
        result["reason"]="embark_batch_not_fully_verified";
        return result;
    }
    result.update({{"status",done?"completed":"accepted"},{"completion_confirmed",done},
        {"readback_confirmed",done},{"native_accepted",true},{"late_readback_eligible",!done}});
    if(done)pending_.pop_back();
    return result;
}

void Watch::Sample(Ptr b,Id country,std::uint64_t scope,std::string_view date,Json& events){
    // A known bulk order should not evict hundreds of unrelated L0 events.
    // Collapse only exact, gap-free transitions into the original receipt.
    // Keep every unrelated or incomplete observation intact.
    for(const auto& publication:publications_){
        if(!scope||scope!=publication.scope||!events.is_array())continue;
        auto& rows=events.get_ref<Json::array_t&>();
        const auto& assignments=publication.assignments;
        const auto count=std::erase_if(rows,[&](const Json& row){
            if(row.value("event","")!="army_embarked"||row.value("sampling_gap",true)||
               Number(row,"country_id")!=country||!row.contains("previous")||!row.contains("current"))return false;
            const auto& before=row.at("previous");
            const auto& now=row.at("current");
            if(Number(before,"planet_id")!=publication.planet||Number(before,"colony_id")!=publication.colony)
                return false;
            const auto id=Number(row,"army_id");
            const auto it=std::lower_bound(assignments.begin(),assignments.end(),id,
                [](const Json& triple,Id target){return triple.at(0)<target;});
            return it!=assignments.end()&&it->at(0)==id&&it->at(1)==Number(now,"ship_id")&&
                it->at(2)==Number(now,"fleet_id");
        });
        if(count)events.push_back({{"event","army_batch_embarked"},{"urgent",true},{"country_id",country},
            {"operation_id",publication.operation},{"game_date",date},{"action","embark_all"},
            {"planet_id",publication.planet},{"colony_id",publication.colony},{"observed_transitions",count},
            {"army_receipt_offset",0},{"sampling_gap",false}});
    }
    publications_.clear();
    std::erase_if(pending_,[&](Pending& order){
        if(!scope||order.scope!=scope)return false;
        // Business calls RecordState before Operations::finish. Let that
        // publication finish before sending an edge against this operation.
        if(order.skip_publication_frame){order.skip_publication_frame=false;return false;}
        if(!order.disband){
            const auto& w=order.witness;
            Id now{};
            const bool sameWorld=Current(b,country,w)&&Read(w.state+rt::CGameState_date_hours,now);
            // Execute is synchronous. Never attribute a later unrelated
            // embarkation days after these exact references were sampled.
            const bool tooLate=sameWorld&&(now<w.hours||now-w.hours>24);
            const bool expired=++order.samples>=16||tooLate;
            Json after=Json::object();
            const bool readable=sameWorld&&!tooLate&&Result(b,country,false,w,after)&&
                Is(w.state+rt::CGameState_date_hours,now);
            // Never add together different snapshots. All previously
            // observed army, ship and fleet triples must still match.
            const bool coherent=readable&&std::includes(
                after.at("transport_assignments").begin(),after.at("transport_assignments").end(),
                order.assignments.begin(),order.assignments.end());
            const bool done=coherent&&after.at("completed")==true;
            const bool changed=coherent&&after.at("transport_assignments").size()>order.assignments.size();
            if(!changed&&!expired)return false;
            if(!coherent)after={{"army_ids",w.targets},{"colony_id",w.colony},{"planet_id",w.planet},
                {"army_count",w.targets.size()},{"embarked_count",order.assignments.size()},
                {"unconfirmed_count",w.targets.size()-order.assignments.size()}};
            else order.assignments=after.at("transport_assignments");
            after.update({{"operation_id",order.operation},{"country_id",country},{"game_date",date},
                {"method","order_army_action"},{"action","embark_all"},{"submitted",true},{"do_not_retry",true},
                {"event",done?"army_action_embark_all_completed":expired?"army_action_embark_all_outcome_unknown":"army_action_embark_all_progress"},
                {"status",done?"completed":"outcome_unknown"},{"urgent",done||expired},
                {"completion_confirmed",done},{"readback_confirmed",done},{"late_readback_eligible",!done&&!expired},
                {"observation_window_ended",!done&&expired}});
            if(done)after["completion_basis"]="original_armies_and_transport_backlinks";
            else after["reason"]=expired?"embark_batch_readback_window_ended":"embark_batch_not_fully_verified";
            events.push_back(std::move(after));
            return done||expired;
        }
        auto after=FollowDisband(b,country,order.witness);
        if(!after.is_object()||after.at("completion_confirmed")!=true)return false;
        after.update({{"operation_id",order.operation},{"country_id",country},{"planet_id",order.witness.planet},
            {"event","army_disband_completed"},{"status","completed"},{"game_date",date},{"urgent",true},
            {"action","disband"},{"method","order_army_action"},{"submitted",true},
            {"readback_confirmed",true},{"late_readback_eligible",false}});
        events.push_back(std::move(after));
        return true;
    });
}
} // namespace ai_player::embark::garrison
