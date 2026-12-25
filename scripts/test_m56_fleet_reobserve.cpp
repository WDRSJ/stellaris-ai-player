#ifdef NDEBUG
#undef NDEBUG
#endif
#include "core/operations.hpp"
#include <cassert>
#include <iostream>
using namespace ai_player::m56;
// Replay the receipt fields relevant to the 1.5.56 hot-join failure.
static void hotJoinConstruction(){
    Operations ops;
    const std::string session="same-load",owner="p0-"+session,id="district";
    ops.bind(session);
    J frame={{"ids",{0u,16777220u,16777227u}},{"members",{1u,2u}},
             {"turn",{1u,2u,3u,4u,250u,1442840578u,276u,16777221u,323u,16777228u}}};
    ops.pairContext(session,"old",10,11,frame,true);
    J args={{"p0",true},{"expected_world_id","old"},{"country_id",16777227u},
            {"construction_type","district"},{"construction_key","district_city"}};
    assert(!ops.begin(id,owner,"queue_construction",args));
    J receipt={{"execution_verified",true},{"host_executed",true},{"peer_executed",true},
      {"queue_item_confirmed",true},{"queued_effect_verified",true},{"submitted",true},
      {"source",1u},{"sequence",6449u},{"control_version",1u},{"country_id",16777227u},
      {"colony_id",11u},{"carrier_id",173u},{"queue_id",34u},{"queue_item_id",251658256u}};
    ops.finish(id,"accepted",receipt);
    frame["members"]={1u,3u};
    ops.pairContext(session,"new",10,11,frame,true);
    J list=J::object();ops.priorPairIds(list);
    assert(list.at("prior_pair_operation_ids")==J::array({id}));
    auto pending=ops.pairedColonyPoll(session,owner,16777227u);
    assert(pending.size()==1&&yes(pending[0],"prior_pair")&&pending[0].at("origin_world_id")=="old");
    auto& op=pending[0];
    assert(!ops.finishPairedColony(session,owner,op));
    auto delta=receipt;
    delta.update({{"construction_key","district_city"},{"construction_type","district"},
        {"before_count",6u},{"after_count",7u},{"district_id",1u},{"district_level_before",6u},
        {"district_level_after",7u},{"entity_delta_observed",true},{"item_present",false},{"ambiguous",false}});
    op["construction_readback"]={{"local",delta},{"peer",nullptr},{"same_entity_delta",true}};
    assert(!ops.finishPairedColony(session,owner,op));
    op["construction_readback"]["peer"]=delta;
    assert(ops.finishPairedColony(session,owner,op));
    assert(yes(ops.list(owner,id).at("operations").at(0),"completion_confirmed"));
    args["expected_world_id"]="new";
    assert(ops.begin(id,owner,"queue_construction",args).has_value());
    ops.pairContext(session,"different",10,12,frame,true);
    assert(ops.list(owner,id).at("operations").empty());
    ops.bind("reloaded");
    assert(ops.list(owner,id).at("operations").empty());
}
int main(){
    hotJoinConstruction();
    const std::string world="sp-100-123456789012345678-4";
    const auto owner="observer-"+world+"-2-21",next="observer-"+world+"-2-34";
    for(bool merge:{true,false}){
        Operations ops;ops.bind(world);
        J req={{"action",merge?"merge":"split_template"},{"fleet_id",2802u}};
        if(merge)req["other_fleet_id"]=16779764u;
        assert(!ops.begin("op",owner,"order_military_action",req));
        J sent={{"submitted",true}};
        if(!merge)sent["template_id"]=441u;
        ops.finish("op","ok",sent);
        J edge=req;
        edge.update({{"event","military_action_outcome_unknown"},{"status","outcome_unknown"},
            {"operation_id","op"},{"country_id",2u},{"recovery_required",true},{"recovery_action","recheck"}});
        if(!merge)edge["template_id"]=441u;
        else edge.update({{"native_order_id",0u},{"cancel_orders",false},
            {"merge_fleet_ids",J::array({2802u,16779764u})}});
        ops.event(world,owner,edge);
        auto receipt=[&]{return ops.list(owner,"op").at("operations").at(0);};
        assert(receipt()["operation_phase"]=="outcome_unknown");
        J final=req;
        final.update({{"event","military_action_completed"},{"status","completed"},{"operation_id","op"},
            {"country_id",2u},{"completion_confirmed",true},{"result_fleet_ids",merge?J::array({2802u}):J::array({2802u,301u})},
            {"verified_ship_count",4u}});
        if(!merge)final["template_id"]=441u;
        else final.update({{"native_order_id",0u},{"cancel_orders",false},
            {"merge_fleet_ids",J::array({2802u,16779764u})},{"primary_fleet_retained",true},
            {"original_regroup_verified",true},{"original_ship_count",4u}});
        for(auto key:{"country_id","fleet_id","operation_id",merge?"native_order_id":"template_id",
                      merge?"merge_fleet_ids":"action"}){
            auto wrong=final;
            if(std::string_view(key)=="merge_fleet_ids")wrong[key][1]=123u;
            else if(wrong[key].is_string())wrong[key]="wrong";
            else wrong[key]=123u;
            ops.event(world,next,wrong);
            assert(receipt()["operation_phase"]=="outcome_unknown");
        }
        ops.event(world+"1",next,final);ops.event(world,"observer-"+world+"-3-34",final);
        assert(receipt()["operation_phase"]=="outcome_unknown");
        ops.event(world,next,final);
        assert(receipt()["operation_phase"]=="completed"&&receipt()["verified_ship_count"]==4);
        assert(receipt()["result_fleet_ids"]==final["result_fleet_ids"]);
        assert(receipt()["recovery_required"]==false&&!receipt().contains("recovery_action"));
        assert(ops.list(next,"op")["operation_count"]==0&&receipt()["same_country_fleet_reobserved"]==true);
    }
    std::cout<<"PASS same-country regroup recovery, wrong native ID/world/actor/target rejected, owner unchanged\n";
}
