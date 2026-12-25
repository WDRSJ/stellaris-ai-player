// Called without the native-history locks. Rotate a bounded number of
// pending receipts so wait/status queries can persist later dual evidence
// even when the caller does not look up one operation by ID immediately.
J pairedColonyPoll(const std::string& session,const std::string& owner,std::uint32_t country){
    std::lock_guard guard(lock);
    J rows=J::array();
    if(session.empty()||session!=world||!owner.starts_with("p0-"))return rows;
    auto n=std::min<std::size_t>(colonyFollow.size(),8);
    while(n--){
        auto id=std::move(colonyFollow.front());colonyFollow.pop_front();
        const auto found=entries.find(id);
        if(found==entries.end()||terminal(found->second.receipt))continue;
        const auto& r=found->second.receipt;
        if(r.contains("late_readback_eligible")&&r.at("late_readback_eligible")==false)continue;
        if(found->second.player==owner&&r.contains("country_id")&&r.at("country_id")==country&&visiblePair(found->second))
            rows.push_back(receiptFor(found->second,owner));
        colonyFollow.push_back(std::move(id));
    }
    return rows;
}

bool finishPairedTerraform(const std::string& session,const std::string& owner,J& op){
    if(!op.contains("operation_id")||!token(op.at("operation_id"))||!yes(op,"execution_verified")||
       !yes(op,"terraforming_started")||!op.contains("paired_effect")||!yes(op.at("paired_effect"),"peer_confirmed")||
       !op.at("paired_effect").contains("host")||!op.at("paired_effect").at("host").is_object())return false;
    const auto& proof=op.at("paired_effect").at("host");
    const auto phase=proof.value("terraforming_state","");
    if(phase!="completed"&&phase!="cancelled"&&phase!="interrupted"&&phase!="outcome_unknown"&&phase!="executing")return false;
    std::lock_guard guard(lock);
    if(session.empty()||world!=session||!owner.starts_with("p0-"))return false;
    auto i=entries.find(op.at("operation_id").get_ref<const std::string&>());
    if(i==entries.end()||i->second.player!=owner||i->second.method!="set_domain_control")return false;
    auto& r=i->second.receipt;
    if(terminal(r)||r.value("action","")!="start_terraforming"||!yes(r,"execution_verified")||
       !yes(r,"terraforming_started")||!yes(r,"host_executed")||!yes(r,"peer_executed")||
       (r.contains("late_readback_eligible")&&r.at("late_readback_eligible")==false))return false;
    for(auto k:{"method","operation_id","source","sequence","control_version","paired_action","effect"})
        if(!same(r,op,k))return false;
    for(auto k:{"country_id","planet_id","link_index","target_planet_class"})
        if(!same(r,op,k)||!same(r,proof,k))return false;
    auto result=r;
    const bool done=phase=="completed";
    if(done!=yes(proof,"completion_confirmed"))return false;
    if(phase=="executing"){
        if(!same(r,proof,"progress_needed_raw")||!proof.contains("last_progress_raw")||!same(r,proof,"planet_class"))return false;
    }else{
        if(!proof.contains("original_planet_class")||!r.at("effect").contains("planet_class")||
           proof.at("original_planet_class")!=r.at("effect").at("planet_class"))return false;
        if(done){
            if(!same(r,proof,"target_planet_class")||!proof.contains("planet_class")||
               proof.at("planet_class")!=r.at("target_planet_class")||
               proof.at("planet_class")==proof.at("original_planet_class"))return false;
            result["completion_basis"]="dual_process_exit_and_target_planet_class";
        }else if(phase=="cancelled"){
            if(!yes(proof,"cancellation_confirmed")||!fullRef(proof,"cancel_source")||!fullRef(proof,"cancel_sequence")||
               proof.at("cancel_source")!=r.at("source")||proof.at("cancel_sequence")==r.at("sequence"))return false;
            J* cancel=nullptr;
            for(const auto& key:ids){
                if(key==i->first)break;
                auto& entry=entries.at(key);
                auto& c=entry.receipt;
                if(entry.player!=owner||entry.scope!=i->second.scope||entry.method!="set_domain_control"||
                   entry.arguments.value("action","")!="cancel_terraforming"||!yes(c,"execution_verified")||
                   !yes(c,"host_executed")||!yes(c,"peer_executed")||!yes(c,"cancellation_confirmed")||
                   !yes(c,"operation_confirmed")||!yes(c,"terraforming_cancelled")||!same(c,r,"source")||
                   !same(c,r,"country_id")||!same(c,r,"planet_id")||!same(c,r,"link_index")||!same(c,r,"target_planet_class")||
                   !same(entry.arguments,i->second.arguments,"expected_world_id")||
                   !c.contains("sequence")||c.at("sequence")!=proof.at("cancel_sequence"))continue;
                if(cancel)return false;
                for(auto k:{"refund_raw","refund_confirmed","refund_status","refund_matches_reserved","reserved_resources_raw"})
                    if(!proof.contains(k)||!c.contains(k)||c.at(k)!=proof.at(k))return false;
                if(c.contains("original_operation_id")&&c.at("original_operation_id")!=i->first)return false;
                cancel=&c;
            }
            if(!cancel)return false;
            result["cancel_operation_id"]=result["cancelled_by_operation_id"]=cancel->at("operation_id");
            (*cancel)["original_operation_id"]=i->first;
            if(yes(r,"charge_matches_quote")&&r.contains("cost_raw")&&r.at("cost_raw").is_object()&&!r.at("cost_raw").empty()&&
               proof.at("refund_raw").is_object())
                (*cancel)["refund_matches_debit"]=result["refund_matches_debit"]=proof.at("refund_raw")==r.at("cost_raw");
        }else result["reason"]=phase=="interrupted"?"terraforming_process_replaced":"terraforming_process_disappeared";
    }
    result.update(fields(proof));result["paired_effect"]=op.at("paired_effect");
    result.update({{"operation_phase",phase},{"status",phase},{"lifecycle_phase",phase},{"completion_confirmed",done},
        {"operation_confirmed",done},{"readback_confirmed",done},{"late_readback_eligible",phase=="executing"},{"do_not_retry",true}});
    if(done)result.erase("reason");
    r=result;op=std::move(result);
    return true;
}

bool finishPairedColony(const std::string& session,const std::string& owner,J& op){
    if(op.is_object()&&op.value("method","")=="set_domain_control"&&op.value("action","")=="start_terraforming")
        return finishPairedTerraform(session,owner,op);
    if(!op.is_object()||!op.contains("operation_id")||!token(op.at("operation_id"))||
       !yes(op,"execution_verified")||!yes(op,"queue_item_confirmed")||!yes(op,"queued_effect_verified")||
       yes(op,"completion_confirmed")||yes(op,"cancellation_confirmed"))return false;
    const bool build=op.value("method","")=="queue_construction";
    if(!build&&(op.value("method","")!="set_domain_control"||op.value("action","")!="enact_decision"))return false;
    const auto evidence=build?"construction_readback":"paired_effect";
    const auto side=build?"local":"host";
    if(!op.contains(evidence)||!op.at(evidence).is_object())return false;
    const auto& pair=op.at(evidence);
    if(!pair.contains(side)||!pair.at(side).is_object()||
       !yes(pair,build?"same_entity_delta":"peer_confirmed"))return false;
    const auto& observed=pair.at(side);
    if(build&&(!pair.contains("peer")||pair.at("peer")!=observed))return false;
    std::lock_guard guard(lock);
    if(world!=session||session.empty()||!owner.starts_with("p0-"))return false;
    auto found=entries.find(op.at("operation_id").get_ref<const std::string&>());
    if(found==entries.end()||found->second.player!=owner)return false;
    auto& r=found->second.receipt;
    if(terminal(r)||!yes(r,"execution_verified")||!yes(r,"queue_item_confirmed")||!yes(r,"queued_effect_verified")||
       !yes(r,"host_executed")||!yes(r,"peer_executed")||yes(r,"cancellation_confirmed"))return false;
    for(auto k:{"method","operation_id","country_id","source","sequence","control_version","colony_id",
                "carrier_id","queue_id","queue_item_id"})if(!same(r,op,k))return false;
    for(auto k:{"country_id","colony_id","carrier_id","queue_id","queue_item_id"})
        if(!fullRef(observed,k)||!same(r,observed,k))return false;
    if(build){
        if(!same(r,observed,"source")||!same(r,observed,"sequence")||!same(r,observed,"construction_type")||
           !yes(observed,"entity_delta_observed")||!observed.contains("ambiguous")||observed.at("ambiguous")!=false||
           !observed.contains("item_present")||observed.at("item_present")!=false||
           !fullRef(observed,"before_count")||!fullRef(observed,"after_count"))return false;
        const auto type=r.value("construction_type","");
        const bool blocker=type=="clear_deposit_blocker";
        if(!blocker&&!same(r,observed,"construction_key"))return false;
        if(r.contains("ship_id")?!same(r,observed,"ship_id"):observed.contains("ship_id"))return false;
        if(blocker){
            if(!same(r,observed,"deposit_id")||!yes(observed,"blocker_cleared")||
               observed.at("before_count")!=1||observed.at("after_count")!=0)return false;
        }else if(type=="district"||type=="replace_district"){
            if(!fullRef(observed,"district_id")||!fullRef(observed,"district_level_before")||
               !fullRef(observed,"district_level_after")||
               observed.at("district_level_before").get<unsigned>()+1!=observed.at("district_level_after"))return false;
            if(type=="replace_district"&&(!same(r,observed,"source_district_id")||
               !same(r,observed,"previous_district_key")||!fullRef(observed,"source_level_before")||
               !fullRef(observed,"source_level_after")||
               observed.at("source_level_after").get<unsigned>()+1!=observed.at("source_level_before")))return false;
        }else if(type=="zone"){
            if(!same(r,observed,"zone_slot_id")||!same(r,observed,"district_id")||
               !fullRef(observed,"zone_id")||observed.at("before_count")!=0||observed.at("after_count")!=1)return false;
        }else{
            if(type!="building"&&type!="repair_building"&&type!="upgrade_building"&&type!="replace_building")return false;
            if(!same(r,observed,"zone_id")||!fullRef(observed,"new_building_id")||!yes(observed,"building_key_confirmed")||
               !fullRef(observed,"building_slot_index"))return false;
            if(type!="building"&&(!fullRef(r,"building_id")||!fullRef(observed,"old_building_id")||
               r.at("building_id")!=observed.at("old_building_id")))return false;
            if(type=="repair_building"&&!yes(observed,"ruin_cleared"))return false;
        }
    }else{
        if(!same(r,op,"paired_action")||!same(r,op,"effect")||!same(r,observed,"decision_key")||
           !same(r,observed,"carrier_type")||!yes(observed,"decision_effect_returned")||
           !yes(observed,"completion_confirmed")||observed.value("event","")!="planet_decision_completed"||
           observed.value("completion_basis","")!="native_decision_effect_returned")return false;
    }
    auto result=r;
    result.update(fields(observed));
    result[evidence]=pair;
    result.update({{"status","completed"},{"operation_phase","completed"},{"lifecycle_phase","completed"},
        {"operation_confirmed",true},{"readback_confirmed",true},{"completion_confirmed",true},
        {"completion_basis",build?"dual_queue_exit_and_matching_entity_delta":"native_decision_effect_returned"},
        {"downstream_result","confirmed"},{"late_readback_eligible",false},{"do_not_retry",true}});
    if(build)result["builder_attribution_confirmed"]=false;
    result["queued"]=false;
    result.erase("reason");
    r=result;
    op=std::move(result);
    return true;
}
