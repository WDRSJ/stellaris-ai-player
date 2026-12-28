// Pure postconditions, shared by the native game-side collector and the
// two-instance protocol regression. Keep peer identity and evidence checks
// independent of polling or the availability of a game process.
namespace forces {
bool ended(const J& v){
    auto stage=v.value("naval_stage","");
    return stage=="completed"||stage=="failed"||yes(v,"attack_native_ended");
}
J upgradeHulls(const force_orders::Order& state){
    J hulls=J::array();
    for(const auto& [ship,design]:state.ships)
        hulls.push_back(J::array({ship,design,state.original_stages.at(ship)}));
    return {{"hulls",std::move(hulls)}};
}
bool pairedNavy(const Record& r){
    return r.kind==Upgrade||r.kind==Merge||r.kind==Split||r.kind==SplitShip||r.kind==Service||
        r.kind==Reinforce||r.kind==Retreat;
}
bool sameEffect(const Record& r,const J& publicEffect){
    if(publicEffect==r.effect)return true;
    if(r.kind!=Upgrade&&r.kind!=Merge&&r.kind!=Split&&r.kind!=SplitShip)return false;
    const auto field=r.kind==Upgrade?"native_upgrade_witness":"native_regroup_witness";
    if(!r.effect.contains(field)||!publicEffect.is_object()||publicEffect.size()+1!=r.effect.size())return false;
    for(const auto& [key,value]:publicEffect.items())
        if(key==field||!r.effect.contains(key)||r.effect.at(key)!=value)return false;
    return true;
}
bool reinforcementAccounted(const Record& r,const J& v){
    if(!v.contains("ship_ids")||!v.at("ship_ids").is_array()||!r.effect.contains("new_queue_items")||
       !r.effect.at("new_queue_items").is_array()||num(v,"template_id")!=num(r.effect,"template_id"))return false;
    const auto& ordered=r.effect.at("new_queue_items");
    const auto& hulls=v.at("ship_ids");
    if(!reinforcementRefs(ordered)||ordered.empty()||!reinforcementRefs(hulls))return false;
    if(r.navy&&r.navy->supply.batch&&r.navy->supply.batch->rebindings.load()){
        const auto& batch=*r.navy->supply.batch;
        if(!yes(v,"individual_order_attribution")||!v.contains("rebound_hulls")||yes(v,"rebound_hulls_truncated")||
           num(v,"native_equivalent_rebindings")!=batch.rebindings.load()||batch.items.size()!=ordered.size())return false;
        J bindings=J::array(),delivered=J::array();
        Id total{},position{};
        for(const auto& item:batch.items){
            if(item->ambiguous.load()||ordered.at(position++)!=item->item)return false;
            if(!item->cancelled.load())delivered.push_back(item->hull.load());
            const Id count=item->rebindings.load();
            if(!count)continue;
            if(item->cancelled.load()||item->hull.load()==InvalidId||item->reboundDesign.load()==InvalidId)return false;
            bindings.push_back(J::array({item->item,item->hull.load(),item->reboundDesign.load(),count}));
            total+=count;
        }
        if(total!=batch.rebindings.load()||bindings!=v.at("rebound_hulls")||delivered!=hulls)return false;
    }else if(v.contains("rebound_hulls"))return false;
    if(!yes(v,"reinforcement_cancellation_observed"))return !hulls.empty()&&hulls.size()==ordered.size();
    if(!r.navy||!r.navy->supply.batch||!yes(v,"reinforcement_accounting_complete")||
       !yes(v,"individual_order_attribution")||!v.contains("cancelled_queue_items")||
       !v.at("cancelled_queue_items").is_array()||v.at("cancelled_queue_items").empty()||
       v.at("cancelled_queue_items").size()+hulls.size()!=ordered.size()||
       v.value("reason","")!=(hulls.empty()?"all_reinforcements_cancelled":"some_reinforcements_cancelled")||
       (!hulls.empty()&&!yes(v,"uncancelled_deliveries_confirmed"))||yes(v,"delivery_confirmed"))return false;
    J removed=J::array(),delivered=J::array(),items=J::array();
    for(const auto& item:r.navy->supply.batch->items){
        if(item->ambiguous.load())return false;
        items.push_back(item->item);
        if(item->cancelled.load()){
            if(item->hull.load()!=InvalidId)return false;
            removed.push_back(item->item);
        }else{
            if(item->hull.load()==InvalidId)return false;
            delivered.push_back(item->hull.load());
        }
    }
    return items==ordered&&removed==v.at("cancelled_queue_items")&&delivered==hulls;
}
bool navalTerminal(const Record& r,const J& v){
    if(!r.navy||!pairedNavy(r)||!ended(v)||num(v,"country_id")!=r.country||
       num(v,"fleet_id")!=num(r.args,"fleet_id")||v.value("action","")!=r.args.value("action",""))return false;
    if((r.kind==Upgrade||r.kind==Service)&&
       (num(v,"native_order_id")==InvalidId||num(v,"native_order_id")!=num(r.effect,"native_order_id")))return false;
    if(r.kind==Upgrade){
        if(num(v,"construction_queue_id")!=num(r.args,"construction_queue_id"))return false;
        if(v.at("naval_stage")=="failed")return v.value("reason","")=="native_upgrade_cancelled";
        if(!yes(v,"physical_refit_confirmed")||!yes(v,"all_upgrades_confirmed")||
           !v.contains("native_upgrade_installed")||!v.at("native_upgrade_installed").is_array()||
           v.at("native_upgrade_installed").size()!=r.navy->ships.size())return false;
    }
    if(r.kind==Merge&&(!yes(v,"original_regroup_verified")||!yes(v,"primary_fleet_retained")||
       !yes(v,"merge_queue_transition_verified")||!v.contains("merge_fleet_ids")||
       !r.effect.contains("merge_fleet_ids")||v.at("merge_fleet_ids")!=r.effect.at("merge_fleet_ids")||
       num(v,"verified_ship_count")!=r.navy->ships.size()))return false;
    if(r.kind==Reinforce){
        if(!reinforcementAccounted(r,v))return false;
        if(yes(v,"reinforcement_cancellation_observed"))return v.at("naval_stage")=="failed"&&
            !yes(v,"completion_confirmed")&&!yes(v,"readback_confirmed");
    }
    if(r.kind==Retreat&&(!yes(v,"retreated")||!yes(v,"missing_in_action")||num(v,"return_date_hours")==InvalidId))return false;
    return v.at("naval_stage")=="completed"&&yes(v,"completion_confirmed")&&yes(v,"readback_confirmed");
}
}
bool sameFollow(const Record& r,const J& e){
    if(!e.is_object()||!e.contains("follow")||!e.at("follow").is_object()||!e.contains("effect")||
       !e.contains("paired_action")||!e.contains("method")||e.at("method")!=r.method||
       num(e,"source")!=r.source||num(e,"sequence")!=r.serial||num(e,"country_id")!=r.country||
       !yes(e,"executed")||e.at("effect")!=r.effect)return false;
    auto normalized=r.args;
    if(r.kind==Land)normalized.erase("army_id");
    return normalized==e.at("paired_action");
}
bool uniqueFollow(const Record& r,const J& rows,const J& value){
    const J* match=nullptr;
    for(const auto& e:rows)if(sameFollow(r,e)){
        if(match)return false;
        match=&e.at("follow");
    }
    return match&&*match==value;
}
bool compareFollow(const Record& r,J& op,const J& remote,const J& value,bool cached){
    const bool agreed=cached||uniqueFollow(r,remote,value);
    op["paired_effect"]={{"host",value},{"peer_confirmed",agreed},{"cached_dual_terminal",cached}};
    return agreed;
}
bool yardTerminal(const Record& r,const J& v,bool building){
    if(!yes(v,"completion_confirmed")||!yes(v,"readback_confirmed")||num(v,"country_id")!=r.country||
       num(v,"queue_item_id")==InvalidId||num(v,"queue_item_id")!=num(r.effect,"queue_item_id")||
       num(v,"queue_id")==InvalidId||num(v,"queue_id")!=num(r.effect,"queue_id")||
       num(v,"starbase_id")!=num(r.args,"starbase_id"))return false;
    if(building){
        if(!v.contains("installed_key")||v.at("installed_key")!=r.args.at("construction_key")||
           J(v.value("category",""))!=r.args.at("category")||num(v,"slot_index")!=num(r.args,"slot_index"))return false;
        if(r.args.at("category")!="platform")return yes(v,"native_installation_confirmed")&&
            num(v,"installation_hours")!=InvalidId&&num(v,"installation_hours")>=num(r.effect,"hours");
        if(num(v,"design_id")!=num(r.effect,"design_id"))return false;
    }else if(!r.ship||num(v,"design_id")!=num(r.args,"design_id")||
             num(v,"species_id")!=num(r.args,"species_id")||
             (r.ship->military&&v.value("ship_role","")!=r.args.value("ship_role","military")))return false;
    return yes(v,"delivery_confirmed")&&num(v,"ship_id")!=InvalidId&&num(v,"fleet_id")!=InvalidId;
}
void completeYard(J& op,const J& value){
    op.update(fields(value));
    op.update({{"operation_phase","completed"},{"status","completed"},{"operation_confirmed",true},
        {"completion_confirmed",true},{"readback_confirmed",true},{"late_readback_eligible",false}});
    op.erase("reason");
}
void projectNavy(const Record& r,J& op,const J& value,bool agreed){
    if(forces::pairedNavy(r)){
        if(r.kind==Upgrade){
            auto& summary=op["paired_effect"]["host"];
            summary.erase("native_upgrade_installed");
            if(agreed&&forces::navalTerminal(r,value)&&yes(value,"physical_refit_confirmed"))
                summary["dual_installed_roster_confirmed"]=true;
        }
        if(agreed&&!forces::ended(value)&&num(value,"country_id")==r.country&&
           num(value,"fleet_id")==num(r.args,"fleet_id")&&value.value("action","")==r.args.value("action","")){
            for(auto k:{"upgrade_targets_readable","native_order_present","native_order_active","upgrade_order_observed",
                "upgrade_hulls","upgrade_hulls_truncated","upgrade_hull_count","matched_upgrade_hulls",
                "verified_refit_count","witnessed_upgrade_queue_items","skipped_hull_count","unchanged_skipped_hulls",
                "original_ships_at_primary","original_ships_unlocated",
                "changed_design_count","changed_stage_count","upgrade_target_source","remaining_queue_items"})
                if(value.contains(k))op[k]=value.at(k);
        }
    }
    if(agreed&&r.kind==Reinforce){
        if(Operations::retiredReinforcement(value)&&num(value,"country_id")==r.country&&
           num(value,"fleet_id")==num(r.args,"fleet_id")&&num(value,"template_id")==num(r.effect,"template_id")){
            op.update({{"status","outcome_unknown"},{"operation_phase","outcome_unknown"},{"reason",value.at("reason")},
                {"operation_confirmed",false},{"completion_confirmed",false},{"failure_confirmed",false},
                {"readback_confirmed",false},{"late_readback_eligible",false},{"do_not_retry",true}});
        }
        for(auto key:{"template_id","template_model_writes","template_paid_attachment_increments",
            "template_overwrites","template_overwrite_observer","template_overwrite_count","template_overwrite_quota_changes","template_overwrites_truncated",
            "reinforcement_factory_delivery_confirmed","reinforcement_target_state","reinforcements_ever_joined","reinforcement_observation_ended",
            "template_target_observer","template_target_assignments","native_equivalent_rebindings","template_first_design_assignments",
            "rebound_hulls","rebound_hull_columns","rebound_hulls_truncated",
            "items_with_repeated_attachment_increments","items_changed_during_payment","items_retargeted_before_attachment",
            "template_drift_observed","template_drift_scope","template_drift_truncated","reinforcements_joined",
            "queued_reinforcements_remaining","reinforcement_deliveries_witnessed","delivery_confirmed",
            "factory_ship_ids","factory_ship_ids_truncated","currently_verified_ship_count","reinforcement_factory_pairs",
            "reinforcement_common_fleet_id","reinforcement_common_original_hulls","reinforcement_original_hull_count",
            "reinforcements_with_original_hulls","reinforcements_in_other_fleets",
            "reinforcement_unwitnessed_retired_items","reinforcement_deliveries","delivery_samples_truncated"})
            if(value.contains(key))op[key]=value.at(key);
    }
    if(agreed&&r.kind==Attack&&r.args.value("action","")=="direct_attack"&&
       num(value,"fleet_id")==num(r.args,"fleet_id")&&num(value,"country_id")==r.country&&
       num(value,"native_order_id")==num(r.effect,"native_order_id")&&
       num(value,"target_fleet_id")==num(r.args,"target_fleet_id")){
        for(auto key:{"order_acceptance_confirmed","native_order_present","native_order_active","arrival_observed",
            "active_order_contact_observed","preexisting_target_contact","other_combat_contacts_observed",
            "engagement_observed","engagement_state","first_attack_attributed","first_attack_scope",
            "battle_contact","battle_result_confirmed","battle_result","battle_won","completion_basis",
            "attack_native_ended","reason"})
            if(value.contains(key))op[key]=value.at(key);
        if(value.value("naval_stage","")=="executing"&&value.contains("battle_contact")){
            op["operation_phase"]=op["status"]="executing";
            op["completion_confirmed"]=false;
        }
    }
}
bool navyTerminal(const Record& r,const J& v){
    return forces::pairedNavy(r)?forces::navalTerminal(r,v):forces::ended(v);
}
void completeNavy(const Record& r,J& op,const J& value){
    op["completion_confirmed"]=value.value("naval_stage","")=="completed";
    if(forces::pairedNavy(r)){
        const bool done=yes(value,"completion_confirmed");
        op.update(fields(op.at("paired_effect").at("host")));
        op.update({{"status",value.at("naval_stage")},{"operation_phase",value.at("naval_stage")},
            {"operation_confirmed",done},{"completion_confirmed",done},{"readback_confirmed",done},
            {"failure_confirmed",!done},{"do_not_retry",true},{"late_readback_eligible",false}});
        if(done)op.erase("reason");
    }
    if(r.kind==Attack&&r.args.value("action","")=="direct_attack"){
        op["operation_phase"]=value.at("naval_stage");
        op["status"]=value.at("naval_stage");
        const bool confirmed=yes(op,"completion_confirmed")&&yes(value,"readback_confirmed")&&
            yes(value,"active_order_contact_observed");
        op["operation_confirmed"]=op["readback_confirmed"]=confirmed;
        if(confirmed&&!value.contains("reason"))op.erase("reason");
    }
    if(r.kind==Reinforce)op["individual_order_attribution"]=yes(value,"individual_order_attribution");
}
