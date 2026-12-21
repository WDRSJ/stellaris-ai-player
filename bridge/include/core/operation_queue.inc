// Called with the world ledger locked *after* both execution graphs agree.
// A queue ID or an item ID by itself is insufficient: IDs are recycled and
// two unrelated queues can have orders for the same design.
void pairQueueCancellation(const std::string& id,Entry& cancel,J& answer){
    auto& proof=cancel.receipt;
    if(world.empty()||!yes(proof,"host_executed")||!yes(proof,"peer_executed")||
       !yes(proof,"full_queue_transition_verified")||!fullRef(proof,"queue_id")||
       !fullRef(proof,"queue_item_id")||!fullRef(proof,"country_id")||!fullRef(proof,"source")||
       !fullRef(proof,"sequence")||!same(proof,cancel.arguments,"queue_item_id"))return;
    Entry* original=nullptr;
    bool earlier=false,batch=false;
    for(const auto& key:ids){
        if(key==id){earlier=true;continue;}
        auto& entry=entries.at(key);
        auto& r=entry.receipt;
        if(!earlier||entry.player!=cancel.player||entry.scope!=cancel.scope||
           !same(entry.arguments,cancel.arguments,"expected_world_id")||
           !same(r,proof,"country_id")||!same(r,proof,"source")||!same(r,proof,"queue_id")||
           !fullRef(r,"sequence")||same(r,proof,"sequence")||!yes(r,"host_executed")||!yes(r,"peer_executed")||
           !yes(r,"execution_verified")||yes(r,"completion_confirmed")||yes(r,"delivery_confirmed")||
           r.value("operation_phase","")=="cancelled")continue;
        const auto action=entry.arguments.value("action","");
        const bool platforms=entry.method=="set_domain_control"&&action=="starbase_upgrade_platforms";
        if(platforms){
            if(!r.contains("platform_refits")||!r.at("platform_refits").is_array())continue;
            unsigned n{};
            for(const auto& target:r.at("platform_refits"))n+=same(target,proof,"queue_item_id");
            if(n>1)return;
            if(!n)continue;
        }else{
            if(!same(r,proof,"queue_item_id"))continue;
            if(entry.method!="queue_construction"&&entry.method!="recruit_army"&&
               entry.method!="build_military_ship"&&entry.method!="build_colony_ship"&&
               !(entry.method=="set_domain_control"&&(action=="starbase_construction"||action=="enact_decision")))continue;
        }
        if(original)return;
        original=&entry;batch=platforms;
    }
    if(!original)return; // native/player-built item or no unambiguous prior receipt
    auto& prior=original->receipt;
    if(!prior.contains("operation_id")||!token(prior.at("operation_id")))return;
    J link={{"original_operation_id",prior.at("operation_id")},{"original_queue_source",prior.at("source")},
            {"original_queue_sequence",prior.at("sequence")},{"cancellation_scope",batch?"one_platform_refit":"one_queue_item"}};
    J edge={{"cancel_operation_id",id},{"cancelled_by_operation_id",id},{"cancellation_confirmed",true},
            {"cancellation_scope",link.at("cancellation_scope")}};
    for(auto k:{"refund_raw","refund_confirmed","refund_matches_reserved","reserved_resources_raw"})
        if(proof.contains(k))edge[k]=proof.at(k);
    if(!batch&&yes(prior,"charge_confirmed")&&prior.contains("charge_raw")&&prior.at("charge_raw").is_object()&&
       !prior.at("charge_raw").empty()&&proof.contains("refund_raw")&&proof.at("refund_raw").is_object()){
        link["refund_matches_debit"]=edge["refund_matches_debit"]=prior.at("charge_raw")==proof.at("refund_raw");
        link["charge_raw"]=prior.at("charge_raw");
    }
    bool all=true;
    if(batch){
        unsigned removed{};
        auto& refs=prior.at("platform_refits");
        for(auto& ref:refs){
            if(same(ref,proof,"queue_item_id")){
                if(yes(ref,"cancellation_confirmed"))return;
                ref.update(edge);
            }
            removed+=yes(ref,"cancellation_confirmed");
        }
        all=removed==refs.size();
        prior["cancelled_queue_count"]=removed;
        prior["remaining_queue_count"]=refs.size()-removed;
        prior["partial_execution"]=!all;
        prior["all_paid_platform_refits_installed"]=false;
        if(all)prior["cancellation_confirmed"]=true;
    }else prior.update(edge);
    // Retain the original immutable Execute effect, including its debit.
    // Only its downstream production was cancelled.
    if(all)prior.update({{"status","cancelled"},{"operation_phase","cancelled"},{"lifecycle_phase","cancelled"},
        {"operation_confirmed",false},{"delivery_confirmed",false},{"completion_confirmed",false},
        {"readback_confirmed",false},{"do_not_retry",true},{"queued_effect_verified",true},
        {"late_readback_eligible",false},{"queued",false},{"downstream_result","cancelled"}});
    proof.update(link);answer.update(link);
}

// A row edit can cancel items from several paid reinforcement commands. The
// factory watch contributes the original operation id and execution tuple,
// never a price. Keep one native refund on the edit even when all items have
// an originating order. No split of a stockpile delta can prove per-hull cost.
void pairTemplateCancellation(const std::string& id,Entry& cancel,J& answer,const J* links){
    auto& proof=cancel.receipt;
    if(world.empty()||!yes(answer,"host_executed")||!yes(answer,"peer_executed")||
       !fullRef(answer,"country_id")||!fullRef(answer,"source")||!fullRef(answer,"sequence"))return;
    const bool direct=yes(answer,"reinforcement_cancellation");
    const auto* fleet=direct?"reinforcement_fleet_id":"fleet_id";
    const auto* model=direct?"reinforcement_template_id":"template_id";
    if(!fullRef(answer,fleet)||!fullRef(answer,model))return;
    if(direct){
        if(cancel.method!="set_domain_control"||cancel.arguments.value("action","")!="cancel_queue"||
           !yes(answer,"full_queue_transition_verified")||!fullRef(answer,"queue_id")||!fullRef(answer,"queue_item_id")||
           !fullRef(answer,"paid_design_id")||!fullRef(answer,"paid_stage_index")||answer.at("paid_stage_index")>=32||
           !same(answer,cancel.arguments,"queue_item_id")||answer.value("refund_scope","")!="single_queue_item")return;
        proof["reinforcement_link_confirmed"]=answer["reinforcement_link_confirmed"]=false;
    }else if(!yes(answer,"dual_template_references_confirmed")||!fullRef(answer,"template_cancelled_item_count")||
             !same(answer,cancel.arguments,"fleet_id")||!same(answer,cancel.arguments,"design_id")||
             answer.value("desired_after",1u)!=0||answer.value("refund_scope","")!="template_batch")return;
    const auto total=direct?1u:answer.at("template_cancelled_item_count").get<unsigned>();
    if(!total||total>4096)return;
    for(const char* field:{"reserved_resources_raw","stockpile_delta_raw","refund_raw","refund_scope",
                           "refund_window","refund_confirmed","refund_matches_reserved"})
        if(answer.contains(field))proof[field]=answer.at(field);
    J summary={{"template_cancelled_orders",J::array()},{"template_linked_item_count",0u},
               {"template_unlinked_item_count",total},{"template_linkage_complete",false},
               {"template_queue_conflicts",nullptr}};
    if(!links||!links->is_object()||!fullRef(*links,"count")||links->at("count")!=total||
       !links->contains("matches")||!links->at("matches").is_array()||links->at("matches").size()>total||
       !fullRef(*links,"conflicts")){
        if(!direct){proof.update(summary);answer.update(summary);}
        return;
    }
    summary["template_queue_conflicts"]=links->at("conflicts");
    if(direct){
        proof["reinforcement_link_conflicts"]=answer["reinforcement_link_conflicts"]=links->at("conflicts");
        if(links->at("conflicts")!=0)return;
    }
    std::map<std::string,std::vector<const J*>> grouped;
    std::set<unsigned> distinct;
    for(const auto& match:links->at("matches")){
        if(!match.is_array()||match.size()!=4||!token(match[0])||!match[3].is_array()||match[3].size()!=4)return;
        for(const auto& word:match[3])if(!word.is_number_unsigned()||word>=UINT32_MAX)return;
        if(direct&&match[3]!=J::array({answer.at("queue_id"),answer.at("queue_item_id"),
                                       answer.at("paid_design_id"),answer.at("paid_stage_index")}))return;
        if(!distinct.insert(match[3][1].get<unsigned>()).second)return;
        grouped[match[0].get<std::string>()].push_back(&match);
    }
    unsigned linked{};
    bool earlier=false;
    for(const auto& key:ids){
        if(key==id){earlier=true;continue;}
        if(!earlier)continue;
        const auto found=grouped.find(key);
        if(found==grouped.end())continue;
        auto& entry=entries.at(key);
        auto& prior=entry.receipt;
        if(entry.player!=cancel.player||entry.scope!=cancel.scope||entry.method!="order_military_action"||
           entry.arguments.value("action","")!="reinforce"||!same(entry.arguments,cancel.arguments,"expected_world_id")||
           !same(prior,answer,"country_id")||!same(prior,answer,"source")||
           !fullRef(prior,"fleet_id")||prior.at("fleet_id")!=answer.at(fleet)||
           !fullRef(prior,"template_id")||prior.at("template_id")!=answer.at(model)||
           !fullRef(prior,"sequence")||same(prior,answer,"sequence")||
           !yes(prior,"host_executed")||!yes(prior,"peer_executed")||!yes(prior,"execution_verified")||
           yes(prior,"completion_confirmed")||yes(prior,"delivery_confirmed")||!prior.contains("effect"))continue;
        if(terminal(prior)&&!(prior.value("operation_phase","")=="failed"&&
           prior.contains("reason")&&(prior.at("reason")=="some_reinforcements_cancelled"||
                                      prior.at("reason")=="all_reinforcements_cancelled")))continue;
        const auto& initial=prior.at("effect");
        if(!same(initial,prior,"fleet_id")||!same(initial,prior,"template_id")||
           !initial.contains("new_queue_items")||!initial.contains("reinforcement_queues"))continue;
        const auto& paid=initial.at("reinforcement_queues");
        const auto& ordered=initial.at("new_queue_items");
        if(!paid.is_array()||!ordered.is_array()||paid.size()!=ordered.size()||paid.empty()||paid.size()>128)continue;
        std::map<unsigned,const J*> original;
        for(std::size_t i=0;i<paid.size();++i){
            const auto& tuple=paid.at(i);
            if(!tuple.is_array()||tuple.size()!=4||!tuple[1].is_number_unsigned()||tuple[1]>=UINT32_MAX||
               ordered.at(i)!=tuple[1]||!original.emplace(tuple[1].get<unsigned>(),&tuple).second)break;
        }
        if(original.size()!=ordered.size())continue;
        std::set<unsigned> cancelled,attributed;
        if(prior.contains("cancelled_queue_items"))for(const auto& item:prior.at("cancelled_queue_items"))
            if(item.is_number_unsigned()&&item<UINT32_MAX&&original.contains(item.get<unsigned>()))cancelled.insert(item.get<unsigned>());
        for(auto name:{"template_cancellations","queue_cancellations"})
            if(prior.contains(name))for(const auto& batch:prior.at(name))
                for(const auto& item:batch.at("queue_item_ids"))attributed.insert(item.get<unsigned>());
        J added=J::array();
        for(const auto* match:found->second){
            const auto& tuple=match->at(3);
            const auto item=tuple.at(1).get<unsigned>();
            if(match->at(1)!=prior.at("source")||match->at(2)!=prior.at("sequence")||
               !original.contains(item)||*original.at(item)!=tuple||attributed.contains(item))continue;
            bool delivered=false;
            if(prior.contains("reinforcement_deliveries"))for(const auto& sample:prior.at("reinforcement_deliveries"))
                if(fullRef(sample,"queue_item_id")&&sample.at("queue_item_id")==item&&fullRef(sample,"ship_id"))delivered=true;
            if(delivered)continue;
            cancelled.insert(item);added.push_back(item);
        }
        if(added.empty())continue;
        const bool all=cancelled.size()==ordered.size();
        if(all&&((prior.contains("ship_ids")&&!prior.at("ship_ids").empty())||yes(prior,"uncancelled_deliveries_confirmed")||
                 fullRef(prior,"ship_id")||prior.value("reinforcement_deliveries_witnessed",0u)))continue;
        prior[direct?"queue_cancellations":"template_cancellations"].push_back({
            {"cancel_operation_id",id},{"queue_item_ids",added},{"refund_scope",answer.at("refund_scope")}});
        prior[direct?"direct_queue_cancellation_observed":"template_cancellation_observed"]=true;
        prior.update({{"cancelled_queue_items",cancelled},{"cancelled_queue_count",cancelled.size()},
                      {"remaining_queue_count",ordered.size()-cancelled.size()},{"all_items_cancelled",all},
                      {"reinforcement_cancellation_observed",true},{"partial_execution",!all},{"do_not_retry",true}});
        if(all){
            prior.update({{"status","cancelled"},{"operation_phase","cancelled"},{"lifecycle_phase","cancelled"},
                          {"operation_confirmed",false},{"delivery_confirmed",false},{"completion_confirmed",false},
                          {"readback_confirmed",false},{"queued_effect_verified",true},{"cancellation_confirmed",true},
                          {"late_readback_eligible",false},{"queued",false},{"downstream_result","cancelled"}});
            prior["failure_confirmed"]=false;
        }
        if(direct){
            J single={{"original_operation_id",key},{"original_queue_source",prior.at("source")},
                {"original_queue_sequence",prior.at("sequence")},{"all_items_cancelled",all},
                {"cancelled_queue_count",cancelled.size()},{"remaining_queue_count",ordered.size()-cancelled.size()},
                {"reinforcement_link_confirmed",true},{"cancellation_scope","one_reinforcement_queue_item"}};
            proof.update(single);answer.update(single);
            return;
        }
        summary["template_cancelled_orders"].push_back({{"original_operation_id",key},
            {"original_queue_source",prior.at("source")},{"original_queue_sequence",prior.at("sequence")},
            {"queue_item_ids",added},{"all_items_cancelled",all},{"cancelled_queue_count",cancelled.size()},
            {"remaining_queue_count",ordered.size()-cancelled.size()}});
        linked+=static_cast<unsigned>(added.size());
    }
    if(direct)return;
    summary["template_linked_item_count"]=linked;
    summary["template_unlinked_item_count"]=total-linked;
    summary["template_linkage_complete"]=linked==total;
    proof.update(summary);answer.update(summary);
}
