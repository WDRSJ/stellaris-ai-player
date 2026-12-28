#ifdef NDEBUG
#undef NDEBUG
#endif
#ifndef M56_PRODUCTION
#define M56_PRODUCTION
#endif
#include "core/operations.hpp"
#include "core/operation_pages.hpp"
#include "core/p0_business.hpp"
#include "domains/force_orders.hpp"
#include "domains/fleet_locations.hpp"
#include "domains/joint_vote.hpp"
#include <cassert>
#include <cstdlib>
#include <cstring>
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
// Only reinforcement payloads are valid in the synthetic fixture.
namespace ai_player::colonizer_build {
bool OrdinaryPayload(Address,Address,std::uint8_t) noexcept {std::abort();}
}
// Production field checks and dual receipts against private synthetic
// objects. No engine callback or Invoke is executed by this fixture.
namespace {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
struct Data {
    std::vector<std::uint64_t> values;
    explicit Data(std::size_t bytes):values((bytes+7)/8){}
    Ptr address() const {return reinterpret_cast<Ptr>(values.data());}
    template<class T> void put(std::size_t at,T value) {
        assert(at+sizeof(T)<=values.size()*8);
        std::memcpy(reinterpret_cast<void*>(address()+at),&value,sizeof(T));
    }
};
// Reproduce the serial and proposer in independent game-state fixtures.
// A different serial or an expired native object must not match.
void jointVote(){
    namespace vote=ai_player::joint_vote;
    constexpr Ptr first=0x7cf438;
    const J terms={{"target_country_id",2u},{"war_goal","wg_test"},{"casus_belli","cb_test"},
        {"invited_attacker_ids",J::array({4u,7u})}};
    auto run=[&](Id serial,bool deadline){
        Data image(0x335b000-first),world(0x170),other(0x170),db(0x48),owner(0x1e10),wrong(0x1e10),
            proposal(0x30),action(0x90),goal(0x88),cause(0x40),refs(8),answers(0x20);
        const Ptr b=image.address()-first;
        image.put(0x7cf438-first,0x2D7F00000088B881ULL);image.put(0x7cf45f-first,0x4C000000848E8B44ULL);
        image.put(0x7cf494-first,0x8B489000001C57E8ULL);image.put(0x7d1161-first,0x8E8B0000016886FFULL);
        image.put(0x7d1177-first,0xA0AF058B304F8948ULL);image.put(0x7d1190-first,0x012847C7014847C6ULL);
        image.put(sdk::glob::g_CurrentGameState-first,world.address());image.put(sdk::db::CCountry-first,db.address());
        db.put(0x18,db.address()+0x28);db.put(0x20,1u);db.put(0x30,owner.address());
        owner.put(0x1e00,proposal.address());owner.put(0x1e0c,1u);
        world.put(0xc0,4200u);world.put(0x168,serial);
        const auto key=std::uint64_t(serial+1)<<32; // country zero
        proposal.put(8,action.address());proposal.put(0x10,4200u);proposal.put(0x20,answers.address());proposal.put(0x2c,2u);
        action.put(0,b+0x25aad00);action.put(0x24,2u);action.put(0x28,1u);action.put(0x30,key);
        action.put(0x38,4400u);action.put(0x48,std::uint8_t{1});action.put(0x50,b+0x25922c8);
        action.put(0x58,goal.address());action.put(0x78,refs.address());action.put(0x84,2u);action.put(0x88,UINT32_MAX);
        goal.put(0x80,cause.address());
        ai_player::engine::PdxString name{};name.size=7;name.capacity=15;
        std::memcpy(name.inline_text,"wg_test",7);goal.put(0x20,name);
        std::memcpy(name.inline_text,"cb_test",7);cause.put(0x20,name);
        refs.put(0,4u);refs.put(4,7u);
        answers.put(8,4u);answers.put(12,0u);answers.put(24,7u);answers.put(28,2u);
        J before,out;
        assert(vote::Begin(b,0,terms,before));
        world.put(0x168,serial+1);
        auto missed=before;
        action.put(0x30,key+(1ULL<<32));
        assert(!vote::Describe(b,0,terms,missed,out));
        action.put(0x30,key);
        assert(!vote::Describe(b,0,terms,missed,out)); // never bind on retry
        assert(vote::Describe(b,0,terms,before,out));
        assert(out.at("invitation_ballot_id")==std::to_string(key)&&out.at("invitation_pending_ids")==J::array({7u}));
        if(!deadline)answers.put(28,1u);
        vote::Tally(b,wrong.address(),proposal.address(),1,false);
        refs.put(4,8u);vote::Tally(b,owner.address(),proposal.address(),1,false);refs.put(4,7u);
        action.put(0x30,key+(1ULL<<32));vote::Tally(b,owner.address(),proposal.address(),1,false);action.put(0x30,key);
        owner.put(0x1e0c,0u);
        vote::Tally(b,owner.address(),proposal.address(),1,false);
        assert(!vote::Describe(b,0,terms,before,out)); // disappearance is not rejection
        owner.put(0x1e0c,1u);
        vote::Tally(b,owner.address(),proposal.address(),2,deadline);
        proposal.put(8,Ptr{0});
        assert(vote::Describe(b,0,terms,before,out)&&!out.contains("invitation_pending_ids"));
        assert(out.at("invitation_vote_state")== (deadline?"expired_without_passage":"failed"));
        assert(out.at(deadline?"invitation_expired_ids":"invitation_rejected_ids")==J::array({7u}));
        auto unrelated=terms;unrelated["war_goal"]="wg_other";
        assert(!vote::Describe(b,0,unrelated,before,out));
        image.put(sdk::glob::g_CurrentGameState-first,other.address());
        assert(!vote::Describe(b,0,terms,before,out));
        image.put(sdk::glob::g_CurrentGameState-first,world.address());
        vote::Clear();
        assert(!vote::Describe(b,0,terms,before,out));
        return out;
    };
    const auto host=run(33,false),peer=run(33,false),expired=run(34,true);
    assert(host==peer&&joint::sameVote(host,peer)&&!joint::sameVote(host,expired));
}
void paidHulls(){
    namespace delivery=ai_player::design_delivery;
    delivery::Batch batch;
    delivery::Ids ids;
    for(Id i=0;i<132;++i){
        ai_player::design_pair::Link link{i,0,10,UINT32_MAX,0};
        auto item=std::make_unique<delivery::Item>(link,delivery::PriorRows{});
        if(i!=1){
            item->hull=132u-i;
            ids.insert(132u-i);
        }
        batch.items.push_back(std::move(item));
    }
    J receipt=J::object();
    delivery::FactoryReferences(batch,ids,receipt);
    assert(receipt["factory_ship_ids_truncated"]==true&&receipt["factory_ship_ids"].size()==128);
    const auto kept=fields(receipt);
    const auto& pairs=kept.at("reinforcement_factory_pairs");
    assert(pairs.size()==131&&pairs.front()==J::array({0u,132u})&&
           pairs.at(1)==J::array({2u,130u})&&pairs.back()==J::array({131u,1u}));
    auto tail=kept;
    tail["method"]="order_military_action";
    assert(ai_player::m56::operation_pages::page(tail,{{"detail_receipt_offset",260}}));
    const auto& last=tail.at("detail_receipt").at("rows");
    assert(last.size()==2&&last.at(0).at("path")==J::array({"reinforcement_factory_pairs",130u,0u})&&
           last.at(0).at("value")==131u&&last.at(1).at("value")==1u);
}
void homeBase(){
    namespace home=ai_player::home_base;
    namespace forces=ai_player::force_orders;
    using Byte=std::uint8_t;
    constexpr Id model=0x2000000,port=0x1000000;
    constexpr Ptr first=0x2599190;
    Data tables(0x335b000-first),owner(0x3620),fleet(0x12a0),parent(0x450),entry(0xa0),station(0x898),ship(0x1000),row(0x560);
    const Ptr b=tables.address()-first;
    Data actors(0x48),fleets(0x48),templates(0x48),starbases(0x48),hulls(0x48);
    auto link=[&](Ptr at,Data& db,const Data& object){
        tables.put(at-first,db.address());
        db.put(0x18,db.address()+0x28);db.put(0x20,2u);db.put(0x30,object.address());
    };
    link(sdk::db::CCountry,actors,owner);link(sdk::db::CFleet,fleets,fleet);
    link(sdk::db::CFleetTemplate,templates,entry);link(sdk::db::CStarbase,starbases,station);
    link(sdk::db::CShip,hulls,ship);
    fleets.put(0x40,parent.address());
    owner.put(0x2a50,owner.address()+0x80);owner.put(0x2a5c,1u);owner.put(0x80,model);
    fleet.put(0x3d0,model);parent.put(0x30,1u);parent.put(0x320,parent.address()+0x400);parent.put(0x32c,1u);
    entry.put(8,model);entry.put(0x70,UINT32_MAX);entry.put(0x28,row.address());entry.put(0x34,1u);
    row.put(0x550,32u);row.put(0x558,3u);
    station.put(8,port);station.put(0x890,station.address());ship.put(sdk::ent::CShip::fleet,1u);
    // Another member is currently moving between rosters. Its unresolved
    // backlink must not hide a different ship with verified membership.
    {
        const auto at=sdk::ent::CFleet::ships;
        parent.put(at+12,2u);parent.put(0x404,1u);
        auto locate=[&]{return ai_player::fleet_composition::Locations(b,0,J::array({0u,1u}),0,2);};
        const auto observed=ai_player::fleet_composition::DeliveryMembers(b,0,1,{{1u,10u}});
        assert(observed&&observed->members.contains(0u)&&observed->original==UINT32_MAX);
        const auto page=locate();
        assert(page.at("page_unverified_count")==1u&&yes(page.at("rows").at(0),"membership_verified")&&
            page.at("rows").at(0).at("fleet_id")==1u&&!page.at("rows").at(1).contains("fleet_id"));
        parent.put(0x400,2u);
        assert(locate().at("page_unverified_count")==2u);
        parent.put(0x400,0u);parent.put(at+12,1u);
        parent.put(0x448,2u);
        assert(locate().at("page_unverified_count")==2u);
        parent.put(0x448,0u);
    }
    // One reinforcement reserved 75 alloys with no refund in progress.
    Data items(0x48),item(0x80),payload(0x580),resources(0x90),alloys(0x50),reserved(0x30),back(0x30);
    link(sdk::db::CConstructionQueueItem,items,item);
    tables.put(0x20,b+0xc1e450);
    tables.put(sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance-first,resources.address());
    resources.put(0x58,resources.address()+0x70);resources.put(0x64,1u);resources.put(0x70,alloys.address());
    ai_player::engine::PdxString key{};
    std::memcpy(key.inline_text,"alloys",6);key.size=6;key.capacity=15;alloys.put(0x20,key);
    for(auto holder:{&reserved,&back}){
        holder->put(0,holder->address()+0x18);holder->put(12,1u);
    }
    reserved.put(0x18,std::int64_t{7500000});
    row.put(0x10,row.address()+0x100);row.put(0x1c,1u);
    item.put(0x18,payload.address());item.put(0x20,19u);item.put(0x30,std::int64_t{1000});
    item.put(0x38,reserved.address());item.put(0x58,back.address());
    payload.put(0,b+first);payload.put(8,b+sdk::vt::CShipDesignImplementation);
    payload.put(0x538,32u);payload.put(0x53c,UINT32_MAX);payload.put(0x540,port);
    payload.put(0x544,Byte(2));payload.put(0x560,model);
    for(Byte manual:{Byte(0),Byte(1)}){
        entry.put(0x70,UINT32_MAX);entry.put(0x74,Byte(0));entry.put(0x98,manual);
        forces::Order order{"op","set_home_base",0u,0u,port};
        auto& before=order.homeBefore;
        assert(home::Inspect(b,0,0,port,before)&&before.model==model&&before.manual==manual);
        order.model=model;order.homeOrders=home::Pending(b,0,0,model);
        assert(order.homeOrders.at("desired")==3u);
        assert(order.homeOrders.at("paid").at(0).at("resources_raw").at("alloys")=="7500000");
        Data command(0x48);
        command.put(0,b+sdk::cmd::set_home_base_command::kVtableRva);
        for(auto offset:{0x20,0x24,0x28})command.put(offset,UINT32_MAX);
        assert(home::Fill(b,command.address(),0,port,before));
        assert(!home::Fill(b,command.address(),0,port,before));
        auto matches=[&]{return home::Match(b,command.address(),0,port,before);};
        assert(matches());
        for(auto offset:{0x20,0x24,0x28,0x2c,0x30,0x40}){
            auto& byte=*reinterpret_cast<Byte*>(command.address()+offset);
            byte^=1;assert(!matches());byte^=1;
        }
        auto readback=[&](bool sync=true){
            J out=J::object();
            out["naval_stage"]=forces::ObserveHome(b,order,out,sync);
            return out;
        };
        assert(!yes(readback(),"readback_confirmed"));
        entry.put(0x70,port);entry.put(0x74,Byte(2));
        auto effect=readback();
        assert(yes(effect,"readback_confirmed")&&effect["home_starbase_id"]==port);
        assert(effect.at("manual_template")==bool(manual)&&yes(effect,"queued_items_unchanged"));
        assert(!yes(readback(false),"readback_confirmed"));
        row.put(0x558,4u);assert(!yes(readback(),"readback_confirmed"));row.put(0x558,3u);
        row.put(0x1c,0u);assert(!yes(readback(),"readback_confirmed"));row.put(0x1c,1u);
        reserved.put(0x18,1u);assert(!yes(readback(),"readback_confirmed"));reserved.put(0x18,7500000u);
        item.put(0x28,1u);assert(!yes(readback(),"readback_confirmed"));item.put(0x28,0u);
        item.put(0x24,1u);assert(!yes(readback(),"readback_confirmed"));item.put(0x24,0u);
        item.put(0x20,20u);assert(!yes(readback(),"readback_confirmed"));item.put(0x20,19u);
        entry.put(0x98,Byte(!manual));assert(!yes(readback(),"readback_confirmed"));entry.put(0x98,manual);
        parent.put(0x448,1u);assert(!yes(readback(),"readback_confirmed"));parent.put(0x448,0u);
        owner.put(0x361c,1u);assert(!yes(readback(),"readback_confirmed"));owner.put(0x361c,0u);
        station.put(8,0u);assert(!yes(readback(),"readback_confirmed"));station.put(8,port);
        effect.update({{"observed",true},{"completed",true},{"step",5u},{"hours",71280000u}});
        const J request={{"action","set_home_base"},{"fleet_id",0u},{"starbase_id",port}};
        J native=request;native.update({{"template_id",model},{"manual_template",bool(manual)}});
        J host={{"country_id",0u},{"method","order_military_action"},{"paired_action",native},{"effect",effect}};
        J peer=J::parse(host.dump()),receipt=J::object();
        assert(missions::effectReceipt(host,peer,request,receipt));
        assert(yes(receipt,"completion_confirmed")&&receipt.at("home_starbase_id")==port);
        assert(receipt.at("paid_queue_count")==1u&&receipt.at("manual_template")==bool(manual));
        Operations ops;
        const std::string session="sp-1-2-1",actor="observer-"+session+"-0-1";
        ops.bind(session);
        assert(!ops.begin("home",actor,"order_military_action",request));
        receipt["submitted"]=true;
        ops.finish("home","ok",receipt);
        assert(ops.begin("home",actor,"order_military_action",request).has_value());
        auto changed=request;changed["starbase_id"]=42u;
        assert(ops.begin("home",actor,"order_military_action",changed).has_value());
        assert(ops.list(actor,"home").at("operations").at(0).at("home_starbase_id")==port);
        for(auto key:{"template_id","fleet_id","starbase_id","manual_template"}){
            auto mismatch=peer;mismatch["paired_action"][key]=11u;
            assert(!missions::effectReceipt(host,mismatch,request,receipt));
            assert(!missions::effectReceipt(mismatch,mismatch,request,receipt));
        }
        for(auto key:{"home_starbase_id","same_frame_readback","queued_items_unchanged","template_quantities_unchanged"}){
            auto mismatch=peer;mismatch["effect"][key]=false;
            assert(!missions::effectReceipt(mismatch,mismatch,request,receipt));
        }
    }
}
}
// A declaration can become visible only after the invited empires respond.
static void delayedDeclaration(){
    Operations ops;
    const std::string world="sp-42-55-3",actor="observer-"+world+"-0-1";
    ops.bind(world);
    J args={{"target_country_id",3u},{"casus_belli","cb_subjugation"},{"war_goal","wg_subjugation"},
            {"invited_attacker_ids",J::array({8u,9u})}};
    assert(!ops.begin("joint",actor,"declare_war",args));
    J sent=args;
    sent.update({{"submitted",true},{"readback_confirmed",nullptr},{"completion_confirmed",false},
                 {"readback_limit","new_war_principals_or_bound_goal_unverified"}});
    ops.finish("joint","ok",sent);
    auto state=[&]()->J{return ops.list(actor,"joint").at("operations").at(0);};
    J goal={{"actor_id",0u},{"target_country_id",3u},{"casus_belli","cb_subjugation"},{"war_goal","wg_subjugation"}};
    J edge={{"event","war_declared"},{"war_id",22u},{"our_principal",true},{"our_side","attacker"},
            {"attackers",J::array({0u,6u})},{"attacker_war_goal",goal},{"start_day",123u}};
    edge["attacker_war_goal"]["actor_id"]=6u;
    ops.event(world,actor,edge);
    assert(!yes(state(),"completion_confirmed")&&!edge.contains("operation_id"));
    edge["attacker_war_goal"]=goal;
    edge["attackers"].push_back(8u);
    ops.event(world,actor,edge);
    const auto result=state();
    assert(result.at("operation_phase")=="completed"&&yes(result,"operation_confirmed")&&yes(result,"readback_confirmed")&&
           yes(result,"completion_confirmed")&&!result.contains("readback_limit")&&result.at("war_id")==22u&&
           result.at("joined_invited_ids")==J::array({8u})&&result.at("invited_not_observed_ids")==J::array({9u})&&
           !yes(result,"all_invited_joined")&&!result.contains("invitation_rejected_ids"));
    // A rejected ballot is observable without a declaration. A stale
    // ballot must not close a fresh order for the same target.
    assert(!ops.begin("again",actor,"declare_war",args));
    J vote={{"invitation_ballot_id","4294967296"},{"invitation_start_hours_raw",104u},
        {"invitation_deadline_hours_raw",305u},{"invitation_dispatch_confirmed",true},
        {"invitation_vote_state","pending"},{"invitation_state","awaiting_war"},
        {"invitation_pending_ids",args.at("invited_attacker_ids")}};
    J next=vote;
    next.update({{"submitted",true},{"waiting_for","war_declaration"}});
    ops.finish("again","ok",next);
    std::vector<J> events;
    vote.erase("invitation_pending_ids");
    vote.update({{"invitation_vote_state","failed"},{"invitation_state","failed"},
        {"invitation_rejected_ids",J::array({8u})},{"invitation_unanswered_ids",J::array({9u})}});
    const auto observe=[&](const J&,const J&,J& proof){proof=vote;return true;};
    vote["invitation_ballot_id"]="8589934592";
    ops.refreshInvitations(world,actor,"2220.01.12",events,observe);
    assert(events.empty());
    vote["invitation_ballot_id"]="4294967296";
    ops.refreshInvitations(world,actor,"2220.01.12",events,observe);
    const auto closed=ops.list(actor,"again").at("operations").at(0);
    assert(events.size()==1u&&closed.at("operation_phase")=="failed"&&!closed.contains("waiting_for")&&
           !closed.contains("invitation_pending_ids")&&!yes(closed,"war_started")&&
           closed.at("invitation_rejected_ids")==J::array({8u})&&closed.at("invitation_unanswered_ids")==J::array({9u}));
}
static void draftFailureEvidence(){
    // A projected original order must still identify the first missing mount.
    // Index zero is a valid stage, section and slot, not an absent reference.
    const J missing={{"failed_stage_index",0},{"failed_section_index",0},{"failed_section_key","mod_section"},
        {"failed_slot_index",0},{"failed_slot_key","W1"},{"missing_slot_count",2}};
    assert(fields(missing)==missing);
    const auto power=fields({{"failed_stage_index",2},{"failed_stage_power_balance",-7.5},{"power_shortfall",7.5}});
    assert(power.at("failed_stage_index")==2&&power.at("failed_stage_power_balance")==-7.5&&power.at("power_shortfall")==7.5);
}
int main(){
    draftFailureEvidence();
    delayedDeclaration();
    jointVote();
    paidHulls();
    homeBase();
    std::cout<<"PASS home base, native payload, manual flag, reservations and dual receipt checks\n";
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
