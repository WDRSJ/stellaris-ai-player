// SP exact reads can occur between an engine callback and the next journal
// sample. Expose the observed phase with its source, without advancing the
// journal or letting the read itself retire the watch.
static bool projectSnapshot(J& receipt,const J& observed,bool journal=false){
    if(!observed.is_object()||!receipt.is_object()||yes(receipt,"dual_project_observed")||
       receipt.value("method","")!="set_domain_control"||(!journal&&terminal(receipt))||
       !same(receipt,observed,"action")||!same(receipt,observed,"country_id")||
       !same(receipt,observed,"project_id")||!fullRef(observed,"project_id"))return false;
    const auto action=observed.value("action","");
    const bool uplift=action=="begin_uplifting",national=action=="start_special_project";
    if(national){
        if(!same(receipt,observed,"project_key"))return false;
    }else if(uplift||action=="apply_species_template"){
        if(!same(receipt,observed,"species_id")||!same(receipt,observed,"target_colony_count")||
           !yes(observed,"project_instance_observed"))return false;
        if(uplift){
            if(!yes(receipt,"uplift_target_confirmed")||!yes(observed,"uplift_target_confirmed")||
               !observed.contains("source_species_id")||observed.at("source_species_id")!=receipt.at("species_id"))return false;
        }else if(!same(receipt,observed,"source_species_id"))return false;
    }else return false;
    const auto state=observed.value("project_state","");
    const auto status=[&](unsigned code){return fullRef(observed,"project_status_raw")&&observed.at("project_status_raw")==code;};
    const bool ended=state=="completed"&&status(2);
    const bool failed=state=="failed"&&status(4)&&yes(observed,"failure_confirmed");
    const bool executing=state=="in_progress"&&status(1)&&(!national||yes(observed,"native_research_queued"));
    const bool available=state=="available"&&status(0)&&!national;
    const bool awaiting=ended&&uplift&&!yes(observed,"uplift_confirmed");
    if(!ended&&!failed&&!executing&&!available&&state!="outcome_unknown")return false;
    if(yes(receipt,"project_completion_confirmed")&&!ended)return false;
    if((ended||failed)&&!observed.contains("completion_basis"))return false;
    const bool completed=ended&&!awaiting;
    if(uplift&&completed&&(!yes(observed,"completion_confirmed")||!yes(observed,"population_conversion_confirmed")||
       !yes(observed,"native_project_effects_returned")||!observed.contains("uplifter_country_id")||
       observed.at("uplifter_country_id")!=receipt.at("country_id")))return false;
    const bool ready=available&&!journal&&receipt.value("operation_phase","")=="accepted";
    const auto phase=completed?"completed":failed?"failed":executing?"executing":ready?"accepted":"outcome_unknown";
    if(!journal)receipt["project_ledger_phase"]=receipt.value("operation_phase","");
    for(auto key:{"native_research_queued","project_queue_index","days_left","days_left_raw","project_status_raw",
                  "last_progress_raw","progress_needed_raw","project_present"})receipt.erase(key);
    receipt.update(fields(observed));
    receipt.update({{"project_observation",journal?"native_journal":"live_snapshot"},{"status",phase},{"operation_phase",phase},
        {"project_completion_confirmed",ended},{"completion_confirmed",completed},{"operation_confirmed",completed},
        {"readback_confirmed",completed},{"failure_confirmed",failed},{"do_not_retry",true},
        {"late_readback_eligible",!completed&&!failed},{"downstream_result",completed?"confirmed":failed?"failed":
            awaiting?"population_unconfirmed":"pending_or_unknown"}});
    if(failed)receipt["reason"]="native_project_failed";
    else if(available&&!ready)receipt["reason"]="species_project_no_longer_in_progress";
    else if(completed||executing||ready)receipt.erase("reason");
    return true;
}

// Called on a country-filtered page. A species conversion and the command
// which starts its research are separate operations on the same project.
void linkProjects(J& page,const std::string& actor,std::uint64_t scope,bool paired){
    if(actor.empty()||!fullRef(page,"country_id")||!page.contains("items")||!page.at("items").is_array())return;
    std::map<std::uint32_t,J*> visible;
    for(auto& row:page.at("items")){
        if(!row.is_object()||row.value("kind","")!="special_project"||!fullRef(row,"project_id"))continue;
        auto [slot,added]=visible.emplace(row.at("project_id").get<std::uint32_t>(),&row);
        if(!added)slot->second=nullptr;
    }
    if(visible.empty())return;
    std::lock_guard guard(lock);
    for(auto it=ids.rbegin();it!=ids.rend();++it){
        const auto& e=entries.at(*it);
        const auto& r=e.receipt;
        if(e.method!="set_domain_control"||!owns(e,actor,scope)||yes(e.arguments,"p0")!=paired||
           !same(r,page,"country_id")||!fullRef(r,"project_id")||definitelyUnposted(r))continue;
        auto target=visible.find(r.at("project_id").get<std::uint32_t>());
        if(target==visible.end()||!target->second)continue;
        auto& row=*target->second;
        const auto action=e.arguments.value("action","");
        const bool research=action=="start_special_project";
        if(research){
            if(!same(e.arguments,r,"project_id")||!r.contains("project_key")||
               !row.contains("key")||row.at("key")!=r.at("project_key"))continue;
        }else if(action=="begin_uplifting"){
            if(!yes(r,"project_created")||!yes(r,"uplift_target_confirmed")||!yes(row,"is_uplift")||
               !row.contains("uplift_species_id")||!fullRef(r,"species_id")||r.at("species_id")!=row.at("uplift_species_id"))continue;
        }else if(action=="apply_species_template"){
            if(!yes(r,"project_created")||!yes(r,"project_pairs_confirmed")||!row.contains("convert_to_species_id")||
               !fullRef(r,"species_id")||r.at("species_id")!=row.at("convert_to_species_id"))continue;
        }else continue;
        const char* name=research?"project_operation_id":"species_operation_id";
        if(row.contains(name))continue;
        row[name]=*it;
        row[research?"project_operation_phase":"species_operation_phase"]=r.value("operation_phase","outcome_unknown");
        if(e.player!=actor)row["same_country_project_reobserved"]=true;
    }
}

// Reconcile a small rotating set during ordinary authorized requests. The
// caller drops this mutex before reading either game's live observer.
// Long-running native callbacks share one rotating budget, including
// diplomatic follow-ups whose immediate response is already known.
J pairedLongPoll(const std::string& session,const std::string& owner,std::uint32_t country){
    J rows=J::array();
    std::lock_guard guard(lock);
    if(session.empty()||world!=session||!owner.starts_with("p0-"))return rows;
    auto n=(std::min<std::size_t>)(longFollow.size(),4);
    while(n--){
        auto id=std::move(longFollow.front());longFollow.pop_front();
        const auto it=entries.find(id);
        if(it==entries.end())continue;
        const auto& r=it->second.receipt;
        if(yes(r,"dual_project_observed")?terminal(r):!observingDiplomacy(r))continue;
        if(it->second.player==owner&&visiblePair(it->second)&&r.contains("country_id")&&
           r.at("country_id")==country)rows.push_back(r);
        longFollow.push_back(std::move(id));
    }
    return rows;
}

// Preserve the original Execute evidence and attach a downstream readback
// only after both observers agree on the same project, scope and result.
// A valid same-phase refresh differs from a rejected witness. Only a
// phase change belongs in the journal. Never publish a rejected witness.
bool finishPairedProject(const std::string& session,const std::string& owner,J& op,bool& changed){
    changed=false;
    if(!op.is_object()||!yes(op,"dual_project_observed")||!yes(op,"execution_verified")||
       !op.contains("operation_id")||!token(op.at("operation_id"))||!op.contains("paired_effect"))return false;
    const auto& pair=op.at("paired_effect");
    if(!yes(pair,"peer_confirmed")||!pair.contains("host")||!pair.at("host").is_object())return false;
    const auto& observed=pair.at("host");
    std::lock_guard guard(lock);
    if(session.empty()||world!=session||!owner.starts_with("p0-"))return false;
    const auto it=entries.find(op.at("operation_id").get_ref<const std::string&>());
    if(it==entries.end()||it->second.player!=owner||it->second.method!="set_domain_control")return false;
    const auto& request=it->second.arguments;
    auto& r=it->second.receipt;
    if(terminal(r)||!yes(r,"dual_project_observed")||!yes(r,"execution_verified")||
       !yes(r,"host_executed")||!yes(r,"peer_executed")||!same(request,r,"action")||!fullRef(r,"project_id"))return false;
    for(auto k:{"method","operation_id","country_id","source","sequence","control_version","paired_action","effect","action","project_id"})
        if(!same(r,op,k))return false;
    for(auto k:{"project_id","country_id","action"})if(!same(r,observed,k))return false;
    const auto action=request.value("action","");
    const bool uplift=action=="begin_uplifting";
    if(action=="start_special_project"){
        if(!same(request,r,"project_id")||!same(r,observed,"project_key")||!yes(r.at("effect"),"native_research_queued"))return false;
    }else if(action=="apply_species_template"||uplift){
        if(!yes(r,"project_created")||!same(request,r,"species_id")||!same(r,observed,"species_id")||
           !same(r,observed,"target_colony_count")||!yes(observed,"project_instance_observed"))return false;
        if(uplift){
            if(!yes(r,"uplift_target_confirmed")||!yes(observed,"uplift_target_confirmed")||
               !observed.contains("source_species_id")||observed.at("source_species_id")!=r.at("species_id"))return false;
        }else if(!same(r,observed,"source_species_id")||!yes(r,"project_pairs_confirmed"))return false;
    }else return false;
    const auto project=observed.value("project_state","");
    const auto live=[&](unsigned id){return fullRef(observed,"project_status_raw")&&observed.at("project_status_raw")==id;};
    const bool ended=project=="completed"&&live(2);
    const bool failed=project=="failed"&&live(4)&&yes(observed,"failure_confirmed");
    const bool awaiting=ended&&uplift&&!yes(observed,"uplift_confirmed");
    const bool unknown=project=="outcome_unknown"||awaiting;
    const bool started=project=="in_progress"&&live(1);
    const bool created=project=="available"&&live(0)&&action!="start_special_project";
    if(!(ended||failed||unknown||started||created))return false;
    // An unverified later poll cannot undo a previously proven terminal
    // project while the conversion itself is still pending.
    if(yes(r,"project_completion_confirmed")&&!ended)return false;
    if(ended||failed){
        const auto basis=observed.value("completion_basis","");
        if(basis!="native_project_status"&&basis!="native_project_terminal_dispatch")return false;
        if(yes(observed,"native_project_effects_returned")!=(basis=="native_project_terminal_dispatch"))return false;
    }
    if(ended&&uplift&&!yes(observed,"project_completion_confirmed"))return false;
    if(ended&&uplift&&!awaiting){
        if(!yes(observed,"population_conversion_confirmed")||!yes(observed,"native_project_effects_returned")||
           !observed.contains("converted_population")||!observed.at("converted_population").is_number_integer()||
           observed.at("converted_population")<=0||!observed.contains("uplifter_country_id")||
           observed.at("uplifter_country_id")!=r.at("country_id")||!observed.contains("uplifted_species_ids")||
           !observed.at("uplifted_species_ids").is_array()||observed.at("uplifted_species_ids").empty()||
           observed.at("uplifted_species_ids").size()>32||!fullRef(observed,"uplifted_species_count")||
           observed.at("uplifted_species_count")<observed.at("uplifted_species_ids").size())return false;
        std::set<std::uint32_t> idsSeen;
        for(const auto& id:observed.at("uplifted_species_ids"))
            if(!id.is_number_integer()||id<0||id>=UINT32_MAX||!idsSeen.emplace(id.get<std::uint32_t>()).second)return false;
        if(yes(observed,"uplifted_species_ids_complete")!=(idsSeen.size()==observed.at("uplifted_species_count").get<std::uint32_t>()))
            return false;
    }
    const bool completed=ended&&!awaiting;
    if(yes(observed,"completed")!=completed||yes(op,"completion_confirmed")!=completed||
       yes(op,"operation_confirmed")!=completed||yes(op,"failure_confirmed")!=failed)return false;
    const char* phase=completed?"completed":failed?"failed":unknown?"outcome_unknown":started?"executing":"accepted";
    if(op.value("operation_phase","")!=phase)return false;
    changed=r.value("operation_phase","")!=phase||yes(r,"project_completion_confirmed")!=ended;
    J result=r;
    for(auto key:{"native_research_queued","project_queue_index","days_left","days_left_raw","project_status_raw",
                  "last_progress_raw","progress_needed_raw","project_present"})result.erase(key);
    result.update(fields(observed));result["paired_effect"]=pair;
    result.update({{"operation_phase",phase},{"status",phase},{"project_completion_confirmed",ended},
        {"completion_confirmed",completed},{"operation_confirmed",completed},{"readback_confirmed",completed},
        {"failure_confirmed",failed},{"late_readback_eligible",!completed&&!failed},{"do_not_retry",true},
        {"project_observation","dual_confirmed"},
        {"downstream_result",completed?"confirmed":failed?"failed":awaiting?"population_unconfirmed":"pending_or_unknown"},
        {"execution_stage",completed||failed?"dual_project_terminal":awaiting?"dual_project_population_unverified":
            unknown?"dual_project_readback_gap":"dual_project_observation"}});
    if(failed)result["reason"]="native_project_failed";
    else if(!unknown)result.erase("reason");
    if(!unknown&&r.value("operation_phase","")=="outcome_unknown")result["recovered_from_unknown"]=true;
    r=std::move(result);
    op=r;
    return true;
}
