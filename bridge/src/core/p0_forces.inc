// Native postconditions shared with SP. No local submission or diagnosis
// based solely on the disappearance of a queue item, fleet or transport.
namespace forces {
bool orbitSource(Record& r,const Before& before){
    const auto id=num(r.args,"army_id"),planet=num(r.args,"planet_id");
    const bool retreat=r.args.value("action","")=="retreat";
    const auto roster=armies::ReadManifest(base,r.country,Ids{id});
    if(!roster||!roster->located.contains(id))return false;
    const auto& p=roster->located.at(id);
    if(p.planet!=planet||p.ship!=InvalidId||p.colony==InvalidId)return false;
    if(retreat){
        if(!p.attacker||p.combat==InvalidId||p.combat!=num(r.args,"ground_combat_id"))return false;
    }else if(p.owner!=r.country||p.controller!=r.country||p.combat!=InvalidId)return false;
    auto& w=r.garrison;
    w.state=before.state;w.hours=before.hours;w.actor=actor(r.country);
    w.planet=planet;w.colony=p.colony;w.targets={id};
    r.orbitArmy=Resolve(base,sdk::db::CArmy,sdk::rt::CArmy_id,id);
    return r.orbitArmy&&authority::Actor(base,r.country,w.actor);
}
J orbit(Record& r){
    const auto& w=r.garrison;
    Id now{};
    if(w.state!=world()||!authority::Actor(base,r.country,w.actor)||
       !Read(w.state+sdk::rt::CGameState_date_hours,now)||now<w.hours)return J::object();
    if(now-w.hours>24)return {{"observation_window_ended",true},{"completion_confirmed",false},
        {"reason","original_army_transition_window_ended"}};
    J result=J::object();
    if(r.args.value("action","")=="embark_all"){
        if(!embark::garrison::Result(base,r.country,false,w,result))return J::object();
        if(r.effect.contains("transport_assignments")){
            const auto& initial=r.effect.at("transport_assignments");
            const auto& current=result.at("transport_assignments");
            if(!std::includes(current.begin(),current.end(),initial.begin(),initial.end()))return J::object();
        }
        result["completion_confirmed"]=yes(result,"completed");
        return result;
    }
    const auto id=num(r.args,"army_id");
    const auto a=Resolve(base,sdk::db::CArmy,sdk::rt::CArmy_id,id);
    const bool retreat=r.args.value("action","")=="retreat";
    std::uint8_t alive{};
    if(!a||a!=r.orbitArmy||w.targets.size()!=1||w.targets[0]!=id||get(a+CArmy::owner)!=r.country||
       !Read(a+CArmy::alive,alive))return J::object();
    result={{"army_id",id},{"planet_id",w.planet},{"colony_id",w.colony},{"completion_confirmed",false}};
    if(retreat)result["ground_combat_id"]=r.args.at("ground_combat_id");
    std::int64_t health{};
    if(!alive&&retreat&&Read(a+CArmy::health,health)&&health==0){
        result.update({{"army_lost",true},{"loss_confirmed",true},{"retreated",false},{"outcome","army_lost"}});
        return result;
    }
    const auto roster=armies::ReadManifest(base,r.country,Ids{id});
    if(!roster||!roster->located.contains(id))return result;
    const auto& p=roster->located.at(id);
    if(p.ship==InvalidId||p.combat!=InvalidId||p.colony!=InvalidId||!authority::OwnFleet(base,r.country,p.fleet))
        return result;
    result.update({{"completed",true},{"completion_confirmed",true},{"ship_id",p.ship},{"fleet_id",p.fleet}});
    if(retreat)result.update({{"retreated",true},{"outcome","retreated_to_transport"}});
    return result;
}
bool orbitFinished(const J& value){
    return yes(value,"completion_confirmed")||yes(value,"loss_confirmed")||yes(value,"observation_window_ended");
}
bool prepare(Record& r,Id id){
    if(r.method!="order_military_action")return true;
    auto arg=num(r.args,r.kind==Attack?"target_fleet_id":r.kind==SplitShip?"ship_id":
        r.kind==Merge?"other_fleet_id":r.kind==TemplateAdd||r.kind==TemplateRemove?"design_id":"construction_queue_id");
    auto merge=r.kind==Merge?fleet_merge::Parse(r.args):std::nullopt;
    auto edit=design_template::ParseEdit(r.args);
    if((r.kind==Merge&&!merge)||!edit)return false;
    r.navy=force_orders::Military(base,r.country,id,r.args.at("action"),arg,r.id,merge?&*merge:nullptr,*edit);
    return r.navy.has_value();
}
bool watchSupply(Record& r,bool clean){
    if(!r.navy||!clean)return false;
    auto all=military::Observe(base,r.country);
    if(!all||std::count(all->fleets.begin(),all->fleets.end(),r.navy->fleet)!=1)return false;
    r.supplies=std::make_shared<reinforcement::Tracker>();
    J ignored=J::array();
    r.supplies->Sample(base,r.country,all->fleets,ignored);
    return true; // armed only, never used as evidence of fulfillment
}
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
J navy(Record& r){
    auto& state=*r.navy;
    J result=J::object(),events=J::array();
    if(r.kind==Reinforce&&r.supplies){
        auto current=queueItems(r.country,state.fleet);
        if(current&&current->empty()){
            auto f=fleet(state.fleet);
            if(f&&get(f+CFleet::incoming_merges+sdk::rt::CPdxArray_count)==0){
                if(auto all=military::Observe(base,r.country)){
                    // A completed empty queue gets exactly one comparison to the
                    // initial goal, design stages and full prior empire roster.
                    r.supplies->Sample(base,r.country,all->fleets,events);
                    r.supplies.reset();
                }
            }
        }else if(current){
            const auto& queued=r.effect.at("new_queue_items");
            for(auto id:*current)if(std::count(queued.begin(),queued.end(),J(id))!=1){
                r.supplies.reset();break;
            }
        }
    }
    const char* stage=force_orders::Navy(base,state,result,events,r.kind==TemplateAdd||r.kind==TemplateRemove);
    result["naval_stage"]=stage;
    if(pairedNavy(r)){
        result.update({{"action",state.action},{"country_id",state.country},{"fleet_id",state.fleet}});
        if(state.model!=InvalidId)result["template_id"]=state.model;
        if(ended(result)){
            const bool done=result.at("naval_stage")=="completed";
            result["completion_confirmed"]=result["readback_confirmed"]=done;
        }
        if(r.kind==Upgrade&&result.at("naval_stage")=="completed"){
            // Compare every final design and stage in original ship ID
            // order. The twelve UI samples are never the paired proof.
            J installed=J::array();
            for(const auto& hull:state.ships){
                const auto id=hull.first;
                auto ship=Resolve(base,sdk::db::CShip,sdk::rt::CShip_id,id);
                auto impl=ship+CShip::ship_design_implementation;
                const auto design=get(impl+0x530),growth=get(impl+0x52c);
                if(!ship||get(ship+CShip::fleet)!=state.fleet||design==InvalidId||growth==InvalidId||
                   !state.upgrades.contains(id))return {{"naval_stage","outcome_unknown"}};
                const auto& target=state.upgrades.at(id);
                installed.push_back(J::array({design,growth,target.first,target.second}));
            }
            result["native_upgrade_installed"]=std::move(installed);
        }
    }
    if(r.kind==Attack&&state.action=="direct_attack"){
        result.update({{"action",state.action},{"country_id",state.country},{"fleet_id",state.fleet}});
        // These are polling positions, not facts about the original
        // engagement. Keep them out of the immutable end-of-order proof.
        if(ended(result)){
            for(auto k:{"system_id","target_system_id","in_ftl","target_visible"})result.erase(k);
            if(!yes(result,"battle_result_confirmed"))result.erase("other_combat_contacts_observed");
        }
    }
    if((r.kind==TemplateAdd||r.kind==TemplateRemove)&&std::string_view(stage)=="completed")
        result["native_template_witness"]=state.templateWitness;
    if(r.kind==Reinforce&&result.contains("template_drift_details")){
        // Clients may poll on different days. Their last sampled transit or
        // first polled join is not a shared native event. Compare the actual
        // payment, factory, writer and final roster on both peers instead.
        for(auto& row:result.at("template_drift_details"))
            for(auto key:{"last_transit_design_id","desired_during_transit","queued_during_transit",
                          "design_on_first_join_read","desired_on_first_join_read","queued_on_first_join_read"})
                row.erase(key);
        result["template_drift_scope"]="paired_native_events_and_final_roster";
        auto& details=result.at("template_drift_details");
        auto& choices=result.at("template_recovery_candidates");
        while(!details.empty()&&result.dump().size()>16384){details.erase(details.end()-1);result["template_drift_truncated"]=true;}
        while(!choices.empty()&&result.dump().size()>16384){choices.erase(choices.end()-1);result["template_drift_truncated"]=true;}
    }
    if(r.kind==Reinforce&&result.contains("ship_ids")&&!reinforcementAccounted(r,result))
        return {{"naval_stage","outcome_unknown"}};
    return result;
}
J land(Record& r){
    if(!r.groundLanding||!r.effect.contains("armies"))return J::object();
    auto result=invasion::Observe(base,r.groundLanding);
    return result;
}
}
