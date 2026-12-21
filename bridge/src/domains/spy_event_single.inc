// Included by spy_event.inc. A logged operation chapter may still own a
// pending player choice. Only continue that original order, once.
void Watch::Continuation(J& details,std::uint64_t orderScope)const {
    if(!orderScope||!details.value("native_archived",false))return;
    for(const auto& saved:selections){
        const auto& p=saved.original;
        if(saved.scope!=orderScope||p.country!=details.at("country_id")||p.network!=details.at("network_id")||
           p.operation!=details.at("spy_operation_id")||p.event!=details.at("event_instance_id")||
           p.definitionId!=details.at("event_definition"))continue;
        const bool resume=saved.confirmed&&!saved.attempted;
        details.update({{"spy_archive_confirmed",saved.confirmed},{"spy_selection_can_continue",resume},
            {"archive_operation_id",saved.archivedBy},{"archived_option_index",saved.option},
            {"selection_available",resume&&details.value("choice_profile_ready",false)}});
        for(auto& row:details.at("options")){
            const bool same=row.at("option_index")==saved.option;
            row["continuation_available"]=same&&details.at("selection_available")==true&&row.at("allowed")==true;
        }
        return;
    }
}

J Watch::ResolveChoice(Ptr b,Id c,std::uint64_t orderScope,const std::string& orderId,
    const J& args,const std::function<bool()>& live) {
    ChoiceArgs p;
    J result={{"country_id",c},{"status","unavailable_action"},{"submitted",false},{"mp_supported",false}};
    auto reject=[&](const char* reason){result["reason"]=reason;return result;};
    if(!p.Parse(args,Stage::Single)||orderId.empty()){
        result["status"]="invalid_request";
        return reject("spy_choice_requires_network_operation_instance_option_and_commit");
    }
    result.update({{"network_id",p.network},{"spy_operation_id",p.operation},{"event_instance_id",p.event},
        {"option_index",p.option},{"selection_kind","resolve"}});
    Frame frame;
    if(!orderScope||!live||!live()||!frame.Open(b,c,p.network)||frame.paired)return reject("spy_choice_scope_changed");
    if(!PairedChoiceProfile(b))return reject("native_spy_choice_profile_unavailable");
    auto saved=std::find_if(selections.begin(),selections.end(),[&](const auto& state){
        const auto& original=state.original;
        return state.scope==orderScope&&original.country==c&&original.network==p.network&&
            original.operation==p.operation&&original.event==p.event;
    });
    const bool resuming=saved!=selections.end();
    if(resuming){
        result.update({{"spy_archive_confirmed",saved->confirmed},{"archive_operation_id",saved->archivedBy}});
        if(saved->option!=p.option)return reject("spy_choice_option_cannot_change_after_archive_attempt");
        if(saved->archivedBy!=orderId)return reject("spy_choice_continuation_requires_original_operation_id");
        if(!saved->confirmed||saved->attempted){
            result.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true}});
            return reject("reconcile_original_spy_choice_operation");
        }
    }
    auto row=Find(b,c,p.network,p.operation,p.event);
    if(!row||row->expired!=resuming||(resuming&&!row->Matches(saved->original,false)))
        return reject("spy_choice_not_pending_for_bound_country");
    result["event_definition"]=row->definitionId;
    auto answer=Answer(b);
    auto log=Archive(b);
    if(!ReadyAnswer(b,answer,*row,p.option))return reject("native_spy_selection_rejected");
    std::optional<std::string> text;
    if(!resuming){
        text=event_options::SpyArchiveText(b,row->definition,row->Scope(),p.option);
        if(!text||!Log(log,*row,*text))return reject("native_spy_archive_rejected");
    }
    if(!live()||!frame.Stable(true)||Find(b,c,p.network,p.operation,p.event)!=row||
       !archive_choice::SelectionHistory(row->world,p.event,p.option,false))return reject("spy_choice_scope_changed");
    if(!resuming){
        if(selections.size()>=4096)return reject("spy_choice_receipt_capacity_reached");
        selections.push_back({row->Proof(std::move(*text)),orderId,orderScope,p.option});
        saved=std::prev(selections.end());
        const bool returned=log.Run();
        auto archived=Find(b,c,p.network,p.operation,p.event);
        saved->confirmed=returned&&archived&&archived->Matches(saved->original,true);
        result.update({{"spy_archive_confirmed",saved->confirmed},{"archive_operation_id",orderId}});
        if(!saved->confirmed){
            result.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true},
                {"archive_native_call_returned",returned}});
            return reject("spy_archive_effect_not_confirmed");
        }
        row=archived;
    }
    if(!live()||!frame.Stable(true)||Find(b,c,p.network,p.operation,p.event)!=row||
       !row->Matches(saved->original,false)||!SameScope(b,answer.value+choose::scope,row->Scope())||
       !event_options::SpyLegal(b,row->definition,row->Scope(),p.option)||!answer.Valid()||
       !archive_choice::SelectionHistory(row->world,p.event,p.option,false)){
        result.update({{"status","partial_success"},{"partial_execution",true},{"submitted",true},{"accepted",true},
            {"spy_selection_submitted",false},{"spy_selection_can_continue",true}});
        return reject("spy_archived_selection_not_submitted");
    }
    saved->attempted=true;
    const auto before=event_execution::current;
    event_execution::current={{answer.value,row->world,row->definition,p.event,row->definitionId,p.option}};
    const bool ran=answer.Run();
    const auto observed=event_execution::current;
    event_execution::current=before;
    const bool complete=ran&&observed.complete(false)&&Pointer(b+sdk::glob::g_CurrentGameState)==row->world&&
        archive_choice::SelectionHistory(row->world,p.event,p.option);
    result.update({{"status",complete?"ok":"outcome_unknown"},{"submitted",ran?J(true):J(nullptr)},
        {"partial_execution",!complete},{"do_not_retry",true},{"selection_confirmed",complete},
        {"spy_selection_submitted",ran?J(true):J(nullptr)},{"spy_selection_can_continue",false},
        {"event_effect_observed",bool(observed.seen&event_execution::Effect)},
        {"event_after_observed",bool(observed.seen&event_execution::After)},
        {"duplicate_native_path_observed",bool(observed.duplicate)}});
    if(complete)selections.erase(saved);
    else result["reason"]="spy_selection_effect_readback_incomplete";
    return result;
}
