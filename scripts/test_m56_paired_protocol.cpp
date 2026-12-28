// Two independent pairs of native input and Round state. Only the game and
// transport are replaced. No Stellaris process, Steam API or plugin is loaded.
#include "core/p0_control.hpp"
#include "core/strategy_events.hpp"
#include "core/paired_archive.hpp"
#include "core/paired_wire.hpp"
#include "domains/construction_upgrade.hpp"
#include "domains/force_orders.hpp"
#include "domains/reinforcement.hpp"
#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <sstream>
#include <stdexcept>
#ifdef NDEBUG
#error Release tests must keep their assertions enabled.
#endif
#ifndef M56_PRODUCTION
#error The production control and receipt paths are required.
#endif

// The native command collectors are part of the game boundary. These tests
// never cancel paid template items. If one enters a native-only path, fail.
namespace ai_player::m56::effects {
J templateQueueLinks(const J&,const J&) noexcept { std::abort(); }
void retireTemplateQueues(const J&) noexcept { std::abort(); }
}
namespace ai_player::m56::submission {
std::vector<std::string> retired;
void retire(const std::string& op) noexcept { retired.push_back(op); }
bool queueAlreadyDelivered(const J&) noexcept { std::abort(); }
void stopCancelledQueue(const J&) noexcept { std::abort(); }
}

namespace {
using namespace ai_player::m56;
using namespace ai_player::m56::p0;
using std::string;
unsigned checks{};
#define REQUIRE(expr) do { ++checks; if (!(expr)) throw std::runtime_error(std::string(__func__) + ":" + std::to_string(__LINE__) + " " #expr); } while(false)
constexpr unsigned H=7, P=8, C=2;
J events=J::array();
bool contains(const J& list,const J& value){return std::find(list.begin(),list.end(),value)!=list.end();}
J wire(const J& value){return J::parse(value.dump());}
J command(const string& method,const string& id,unsigned sequence){
    J row={{"country_id",C},{"source",H},{"method",method},{"sequence",sequence},{"stage","executed"},{"executed",true}};
    if(!id.empty())row["operation_id"]=id; // Peer never gets Host's model ID on the native command.
    return row;
}
struct Game {
    unsigned minerals=1800, district=7, charges{}, cancels{}, selections{}, shipBuilds{}, answers{};
    unsigned nextQueue=300,alloys=900;
    std::map<unsigned,unsigned> design{{31,20},{32,20},{33,20}};
    std::map<unsigned,unsigned> owner{{10,C},{11,C}};
    std::map<unsigned,string> queue;
    std::map<unsigned,std::vector<unsigned>> fleets{{10,{31,32}},{11,{33}}};
    string tech="old";
    bool eventOpen=true;
    J observeResearch(bool host,const string& id,unsigned seq,const string& method,const J& args){
        J row=command(method,host?id:"",seq);
        row.update({{"slot",0u},{"area","physics"},{"points_preserved",true},{"stored_raw",75u}});
        if(method=="cancel_research"){
            REQUIRE(args.at("expected_current_tech_key")==tech);
            ++cancels;
            row.update({{"tech_key",tech},{"saved_raw",30u},{"queued_raw",120u},{"progress_raw",150u},
                        {"before_count",1u},{"after_count",0u},{"stored_after_raw",75u},{"saved_after_raw",150u}});
            if(host)row["requested_tech_key"]=args.at("tech_key");
            tech.clear();
        }else{
            REQUIRE(tech.empty()&&yes(args,"replacement_selection"));
            ++selections;
            tech=args.at("tech_key");
            row.update({{"tech_key",tech},{"before_count",0u},{"after_count",1u},{"progress_raw",13u},
                        {"saved_raw",9u},{"saved_before_raw",9u},{"queued_raw",4u},{"stored_before_raw",75u}});
        }
        return row;
    }
    J observeDistrict(bool host,const string& id,unsigned seq){
        REQUIRE(minerals>=500);
        const auto before=minerals;
        minerals-=500;
        ++charges;
        queue.emplace(++nextQueue,"district_city");
        J row=command("queue_construction",host?id:"",seq);
        row.update({{"construction_type","district"},{"construction_key",queue.at(nextQueue)},
                    {"planet_id",13u},{"carrier_id",13u},{"colony_id",15u},{"queue_id",21u},{"item_id",nextQueue},
                    {"charge_confirmed",true},{"charge_raw",{{"minerals",std::to_string((before-minerals)*100000)}}}});
        if(host)row["cost_raw"]={{"minerals","50000000"}};
        return row;
    }
};
J districtArgs(){return {{"planet_id",13u},{"construction_type","district"},{"construction_key","district_city"}};}
J researchArgs(){return {{"area","physics"},{"tech_key","new"},{"expected_current_tech_key","old"},
                          {"replace_current",true},{"cancel_confirm",true}};}
struct Pair {
    Game left,right;
    Round h,p;
    Operations log;
    Time now=10000;
    unsigned turn=100,serial=1000,member=P;
    unsigned hostUser=41,peerUser=42;
    string session="load-A",run="match";
    std::map<string,unsigned> posts;
    const J counts={{"construction",0u},{"research",0u},{"strategy",0u}};
    Pair(){ log.bind(session); start(); }
    J frame(bool host) const{
        return {{"host",host},{"run",run},{"epoch",host?31u:42u},{"session",host?session:"peer-load"},
            {"members",{H,member}},{"ids",{0u,1u,C}},{"turn",{turn,turn*24u,turn,turn,11u,12u,13u,14u,15u,16u,turn}}};
    }
    void start(bool link=true){
        h=Round{};p=Round{};
        h.boot="h-"+run;p.boot="p-"+run;
        h.hooks=p.hooks=7;
        h.adapters=p.adapters=UINT32_MAX;
        h.siteChoices=p.siteChoices=true;
        for(const auto& name:missions::ActionProfiles::keys){ h.profiles.set(name); p.profiles.set(name); }
        h.producer=true; // native Host reports that its daily producer exists
        sample();
        if(link){ pump(4); REQUIRE(h.linked(now)&&p.linked(now)); }
    }
    void bind(){log.pairContext(session,h.world,hostUser,peerUser,h.frame,h.linked(now));}
    void sample(){
        REQUIRE(h.sample(frame(true),++now));
        REQUIRE(p.sample(frame(false),now));
    }
    void tick(unsigned n=1){
        turn+=n;
        sample();
        h.onExecuteReturn(now); p.onExecuteReturn(now);
    }
    session::Frame native(bool localHost) const{
        return {localHost,true,localHost?H:member,localHost?31u:42u,{H,member}};
    }
    const string hNonce=string(32,'a'),pNonce=string(32,'b');
    const std::array<unsigned,3> actors{0,1,C};
    void deliver(bool toHost,const J& packet){
        const auto sender=native(!toHost),receiver=native(toHost);
        const auto& from=toHost?pNonce:hNonce;
        const auto& to=toHost?hNonce:pNonce;
        auto body=wire(paired_wire::envelope(sender,from,to,actors,packet,J::array(),false));
        REQUIRE(paired_wire::addressed(body,receiver,to,from,run));
        REQUIRE(body.at("ids")==actors&&body.at("c")==C);
        REQUIRE(paired_wire::controlShape(body.at("frame"),actors,receiver,run));
        (toHost?h:p).accept(body.at("frame"),now);
    }
    void pulse(bool toHost=true,bool toPeer=true){
        now+=125;
        auto hp=wire(h.packet(now,counts)),pp=wire(p.packet(now,counts));
        if(toHost)deliver(true,pp);
        if(toPeer)deliver(false,hp);
        bind();
    }
    void pump(unsigned n){while(n--)pulse();}
    void trace(const string& phase,const string& op=""){
        auto side=[](const Round& r){
            return J{{"turn",r.current()},{"control",r.version},{"phase",r.phase},{"mask",r.mask},
                {"held",r.holdOK},{"released",r.releaseOK},{"tail",r.tailConfirmed},{"suspended",r.recovering}};
        };
        events.push_back({{"stage",phase},{"operation",op},{"host",side(h)},{"peer",side(p)}});
    }
    J request(const string& id,const string& method,J args=J::object()) const{
        J req={{"session_id",session},{"player_id",h.owner},{"build_id",Build},{"method",method}};
        args.update({{"p0",true},{"country_id",C}});
        if(method=="get_control_state"){
            if(!id.empty())args["operation_id"]=id;
        }else{
            req["operation_id"]=id;
            args.update({{"confirm",true},{"expected_world_id",h.world},{"expected_control_version",h.version}});
        }
        req["parameters"]=args;
        return req;
    }
    J send(const J& req,bool open=true){
        bind();
        auto result=h.route(log,wire(req),now,counts,[open]{return open;});
        if(req.contains("operation_id"))trace(result.value("status",""),req.at("operation_id"));
        return result;
    }
    J read(const string& id){
        auto result=send(request(id,"get_control_state"));
        REQUIRE(result.at("operation_count")==1);
        auto op=result.at("operation");
        REQUIRE(op.at("operation_id")==id);
        REQUIRE(result.at("operations").at(0)==op);
        trace(op.at("operation_phase"),id);
        if(posts.contains(id))events.back()["native_posts"]=posts.at(id);
        for(auto key:{"source","sequence","charge_count","control_version","completion_confirmed","execution_verified",
                      "country_id","submitted","do_not_retry","reason","queue_item_id","verified_ship_count"})
            if(op.contains(key))events.back()[key]=op.at(key);
        return op;
    }
    J acquire(const string& id="take",J grants=nullptr) const{
        J args={{"scope","full_strategy"},{"mode","manual_hold"},{"confirmed_roster",{{"a",0u},{"b",1u},{"c",C}}}};
        if(!grants.is_null())args["granted_methods"]=std::move(grants);
        return request(id,"set_construction_mode",args);
    }
    void hold(const string& id="take",J grants=nullptr){
        auto req=acquire(id,std::move(grants));
        REQUIRE(send(req).at("status")=="pending");
        REQUIRE(!h.commonMask(now)&&!p.commonMask(now));
        pump(4);
        REQUIRE(h.phase==4&&p.phase==2&&!h.mask&&!p.mask);
        tick();
        REQUIRE(!h.commonMask(now)&&!p.mask);
        pump(4);
        REQUIRE(h.commonMask(now)==7&&p.commonMask(now)==7);
        REQUIRE(h.applied==turn&&p.applied==turn&&h.witness==p.witness);
        REQUIRE(h.version==p.version&&h.holdOp==id&&p.holdOp==id);
        REQUIRE(yes(read(id),"hold_confirmed"));
    }
    J handback(const string& id="give",bool seal=true) const{
        return request(id,"release_construction_control",{{"scope","full_strategy"},{"seal_after_release",seal}});
    }
    void tail(bool seal){
        REQUIRE(h.releaseOK&&p.releaseOK&&!h.mask&&!p.mask&&h.released==p.released);
        REQUIRE(!h.tailConfirmed&&!p.tailConfirmed);
        tick();pump(3);
        REQUIRE(!h.tailConfirmed&&!p.tailConfirmed);
        tick();pump(5);
        REQUIRE(h.tailConfirmed&&p.tailConfirmed&&h.tailTurn==p.tailTurn&&h.tailTurn==turn);
        REQUIRE(h.sealed==seal&&p.sealed==seal);
        REQUIRE(yes(read(h.releaseOp),"release_confirmed"));
    }
    void release(const string& id="give",bool seal=true){
        REQUIRE(send(handback(id,seal)).at("status")=="pending");
        REQUIRE(!h.releaseOK&&!h.commonMask(now));
        pump(4); REQUIRE(h.phase==4&&p.phase==2);
        tick(); pump(4); tail(seal);
    }
    template<class F> void dispatch(F game){
        h.execute(now,[&](unsigned country,const string& id,const string& method,const J& args)->J{
            REQUIRE(country==C&&h.host()&&!p.host());
            ++posts[id];
            trace("native_post",id);
            auto answer=game(id,method,args);
            return answer;
        });
        h.sync(log);
    }
    void noPost(){dispatch([](const auto&,const auto&,const auto&)->J{throw std::runtime_error("unexpected native submission");});}
    void witness(J a,J b){
        REQUIRE(a.at("country_id")==C&&b.at("country_id")==C);
        h.localEvents=J::array({std::move(a)});
        p.localEvents=J::array({std::move(b)});
    }
    void publish(){
        pump(3);
        h.sync(log);
    }
    void gap(){
        now+=Lease+5;
        h.check(now);p.check(now);
        REQUIRE(!h.commonMask(now)&&!p.commonMask(now));
        trace("lease_expired");
    }
    void resume(){
        sample(); pump(5);
        REQUIRE(h.live(now)&&p.live(now));
        trace("fresh_echo");
    }
};
J posted(){return {{"status","submitted"},{"submitted",true}};}
J ambiguous(){return {{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true}};}
void handshake(){
    Pair a;
    auto hi=wire(paired_wire::hello(a.native(true),a.hNonce,""));
    auto received=paired_wire::readHello(hi,a.native(false),a.pNonce,"",true,false,false);
    REQUIRE(received&&!received->echo&&received->peer==a.hNonce);
    auto echo=wire(paired_wire::hello(a.native(false),a.pNonce,received->peer));
    received=paired_wire::readHello(echo,a.native(true),a.hNonce,"",true,false,false);
    REQUIRE(received&&received->echo&&received->peer==a.pNonce);
    for(auto field:{"hello","members","from","host","to"}){
        auto invalid=echo;
        invalid[field]="unrelated";
        REQUIRE(!paired_wire::readHello(invalid,a.native(true),a.hNonce,a.pNonce,true,true,true));
    }
    auto roster=a.h.state(a.now,a.counts,true);
    REQUIRE(yes(roster,"world_verified")&&yes(roster,"members_verified")&&yes(roster,"ai_verified"));
    REQUIRE(roster.at("a")==0&&roster.at("b")==1&&roster.at("c")==C);
    REQUIRE(!a.h.commonMask(a.now)&&!a.p.commonMask(a.now));
    REQUIRE(!yes(a.h.inspect("set_research",a.now),"experiment_eligible"));
    a.hold();
    REQUIRE(yes(a.h.inspect("set_research",a.now),"experiment_eligible"));
    REQUIRE(yes(a.h.inspect("queue_construction",a.now),"experiment_eligible"));
    auto state=a.h.state(a.now,a.counts,true),peer=a.p.state(a.now,a.counts,true);
    REQUIRE(yes(state.at("local_hold"),"construction")&&!yes(peer.at("local_hold"),"construction"));
    REQUIRE(!yes(peer,"authorized")&&yes(state,"authorized"));
    REQUIRE(state.at("actions").size()==missions::names.size()+6);
    REQUIRE(yes(state.at("actions").at("order_military_action"),"experiment_eligible"));
    auto page=a.h.pair(); page["world_id"]=a.h.world; page["p0_events"]=true;
    a.tick(8);
    REQUIRE(a.send(a.request("","get_control_state",page)).at("events").empty());
    a.tick();
    auto wake=a.send(a.request("","get_control_state",page));
    REQUIRE(wake.at("events").size()==1&&wake.at("events").front().at("country_id")==C);
    REQUIRE(wake.at("events").front().at("event")=="simulation_day"&&a.turn==110);
    page["world_id"]="another";
    auto denied=a.send(a.request("","get_control_state",page));
    REQUIRE(denied.at("events").empty()&&!yes(denied,"writes_allowed"));
    a.release();
    REQUIRE(a.posts.empty());
}

J manifest(){
    Pair a;
    J catalogue={{"build",Build},{"profile",ai_player::game_profile::kProfile},{"wire_keys",J::array()},
        {"methods",missions::names},{"action_profile_keys",missions::ActionProfiles::keys},
        {"family_bits",J::object()},{"construction_grants",constructionGrants}};
    for(const auto& name:missions::names)catalogue["family_bits"][name]=missions::adapter(name);
    auto packet=a.h.packet(++a.now,a.counts);
    for(const auto& [k,v]:packet.items())catalogue["wire_keys"].push_back(k);
    auto describe=[&](const string& label){
        for(const auto& r:{&a.h,&a.p}){
            auto status=r->state(a.now,a.counts,true);
            auto& row=catalogue[label][r->host()?"host":"peer"];
            row=J::object();
            for(auto key:{"role","authorized","domain_hold","control_version","granted_methods","available_granted_methods",
                          "experiment_eligible","can_reacquire","can_seal","actions","next_action","hold_confirmed","release_confirmed"})
                row[key]=status.at(key);
        }
    };
    describe("before");a.hold();describe("full");a.release("give",false);describe("released");
    a.hold("limited",J::array({"queue_construction","set_research"}));describe("limited");a.release("last");
    return catalogue;
}
// Historical mode accepts the read-only Host release proof on stdin. The
// archive retains the canonical native action, not the original DSH request.
// Report only method-level counts. Never print actor, user or order IDs.
J replay(const J& archive){
    const auto& host=archive.at("host");
    const auto& peer=archive.at("peer");
    REQUIRE(host.at("build")==archive.at("build")&&peer.at("build")==archive.at("build"));
    REQUIRE(host.at("ids")==peer.at("ids")&&host.at("members")==peer.at("members"));
    REQUIRE(missions::ActionProfiles::valid(host)&&missions::ActionProfiles::valid(peer));
    REQUIRE(host.at("boundary").at("witness")==peer.at("boundary").at("witness"));
    REQUIRE(yes(archive,"control_released")&&yes(archive,"release_confirmed"));
    const auto country=host.at("ids").at(2).get<unsigned>();
    const auto source=host.at("members").at(0).get<unsigned>();
    const auto& orders=archive.at("orders");
    REQUIRE(orders.is_array()&&!orders.empty()&&orders.size()<=32);
    J report={{"original_build",archive.at("build")},{"reader_build",Build},{"orders",orders.size()}};
    std::map<string,unsigned> ok,mismatch;
    unsigned rejectedMutations{};
    for(const auto& row:orders){
        auto h=row.at("host"),p=row.at("peer");
        const auto& saved=row.at("effect");
        REQUIRE(h.is_object()&&p.is_object()&&saved.is_object());
        if(row.contains("shared_native_design")){
            const auto& common=row.at("shared_native_design");
            REQUIRE(yes(common,"identical_on_both_executions"));
            for(const auto key:{"paired_action","effect"})h[key]=p[key]=common.at(key);
        }
        const auto method=h.at("method").get<string>();
        const auto id=h.at("operation_id").get<string>();
        J args=h.value("paired_action",J::object());
        if(!h.contains("paired_action")){
            for(auto key:{"area","tech_key","planet_id","construction_type","construction_key","zone_id","building_id",
                          "deposit_id","fleet_id","ship_id","target_system_id","replace_current"})
                if(h.contains(key))args[key]=h.at(key);
            if(h.contains("preceding_order_ids")&&!h.at("preceding_order_ids").empty()&&!yes(h,"replace_current"))
                args["append_queue"]=true;
        }
        if(h.contains("build_token"))args["build_token"]=h.at("build_token");
        auto result=reconcile(J::array({h}),J::array({p}),id,method,args,country,source);
        bool same=yes(result,"execution_verified");
        for(auto key:{"method","operation_id","source","sequence","country_id","status","execution_verified",
                      "host_executed","peer_executed","completion_confirmed","queue_item_id","charge_raw","tech_key"})
            if(saved.contains(key)&&(!result.contains(key)||saved.at(key)!=result.at(key)))same=false;
        if(same)++ok[method];else ++mismatch[method];
        p["sequence"]=0u;
        REQUIRE(reconcile(J::array({h}),J::array({p}),id,method,args,country,source).is_null());
        ++rejectedMutations;
    }
    report.update({{"matched",ok},{"mismatch",mismatch},{"rejected_wrong_sequence",rejectedMutations}});
    return report;
}
void discovery(){
    auto view=manifest();
    const auto& methods=view.at("full").at("host").at("actions");
    for(auto key:{"set_research","queue_construction","resolve_event","order_military_action","build_military_ship",
                  "propose_diplomatic_action","respond_diplomatic_offer","order_fleet_move","set_domain_control"}){
        REQUIRE(yes(methods.at(key),"experiment_eligible"));
        REQUIRE(!yes(view.at("before").at("host").at("actions").at(key),"experiment_eligible"));
        REQUIRE(!yes(view.at("full").at("peer").at("actions").at(key),"experiment_eligible"));
        REQUIRE(!yes(view.at("released").at("host").at("actions").at(key),"experiment_eligible"));
    }
    REQUIRE(!yes(view.at("limited").at("host").at("actions").at("resolve_event"),"experiment_eligible"));
    REQUIRE(yes(view.at("limited").at("host").at("actions").at("set_research"),"experiment_eligible"));
}
void permissions(){
    Pair a;
    auto take=a.acquire();
    REQUIRE(a.send(take,false).at("reason")=="stale_control_or_writer");
    for(auto key:{"player_id","session_id","build_id"}){
        auto wrong=take; wrong[key]="old";
        auto result=a.send(wrong);
        REQUIRE(!result.contains("p0")&&result.at("submitted")==false);
    }
    for(auto target:{0u,1u}){
        auto human=take; human["parameters"]["country_id"]=target;
        REQUIRE(a.send(human).at("reason")=="p0_scope_changed");
        human=take; human["parameters"]["confirmed_roster"]["c"]=target;
        REQUIRE(a.send(human).at("reason")=="confirmed_roster_mismatch");
    }
    auto peer=a.p.route(a.log,take,a.now,a.counts,[]{return true;});
    REQUIRE(peer.at("submitted")==false&&!peer.contains("p0"));
    REQUIRE(a.send(a.acquire("bad",J::array({"cast_vote"}))).at("reason")=="invalid_granted_method");
    REQUIRE(a.send(a.acquire("bad",J::array({"set_research","set_research"}))).at("reason")=="invalid_granted_method");
    REQUIRE(a.h.version==0&&a.p.version==0);
    a.hold("scoped",J::array({"set_research","queue_construction","set_domain_control"}));
    REQUIRE(a.send(a.request("lock","set_domain_control",{{"action","lock_bypass"},{"fleet_id",1u},
        {"bypass_id",2u},{"queue_mode","replace"},{"commit",true}})).at("reason")=="fleet_queue_change_not_granted");
    auto zone=a.request("replace","queue_construction",{{"construction_type","zone"},{"commit",true}});
    REQUIRE(a.send(zone).at("reason")=="zone_not_granted");
    REQUIRE(a.send(a.request("vote","set_domain_control",{{"action","cast_vote"},{"commit",true}})).at("reason")=="vote_not_granted");
    auto unauthorized=a.send(a.request("ship","build_military_ship"));
    REQUIRE(unauthorized.value("reason","")=="outside_granted_methods"&&unauthorized.at("submitted")==false);
    auto build=a.request("district","queue_construction",districtArgs());
    build["parameters"]["expected_control_version"]=0;
    REQUIRE(a.send(build).at("reason")=="stale_control_or_writer");
    REQUIRE(a.posts.empty());
    a.release();
    // A pair can support queued domestic missions even without any legacy
    // fleet actions. A restricted Hold must narrow modes without hiding an
    // action that can still append, or enabling a replacement on reconnect.
    Pair b;
    b.p.profiles={};
    const auto queuedActions=J::array({"lock_bypass","active_reconnaissance","assist_detection","terraform_fleet",
        "explore_astral_rift","initiate_cosmic_storm","sustain_cosmic_storm","send_gravity_snare","use_planet_killer"});
    for(const auto& key:queuedActions)b.p.profiles.set(key.get_ref<const std::string&>());
    b.pump(3);
    b.hold();
    REQUIRE(b.h.permitted("append_fleet_orders")&&b.h.permitted("replace_fleet_orders"));
    b.release("normal",false);
    b.hold("only-append",J::array({"set_domain_control","append_fleet_orders"}));
    const auto granted=b.h.inspect("set_domain_control",b.now).at("granted_actions");
    REQUIRE(std::is_permutation(granted.begin(),granted.end(),queuedActions.begin(),queuedActions.end()));
    for(const auto& action:granted){
        J args={{"action",action},{"commit",true}};
        REQUIRE(b.h.selectionIssue("set_domain_control",args,true));
        args["queue_mode"]="append";
        REQUIRE(b.h.grantedVariant("set_domain_control",args));
        args["queue_mode"]="replace";
        REQUIRE(!b.h.grantedVariant("set_domain_control",args));
    }
    b.release("done");
    Pair science;
    science.p.profiles={};
    science.p.profiles.set("auto_survey");science.pump(3);
    science.hold();
    J task={{"action","auto_survey"},{"fleet_id",0u},{"commit",true}};
    for(auto mode:{"append_queue","replace_current"}){
        auto queued=task;queued[mode]=true;
        REQUIRE(science.h.grantedVariant("order_survey",queued));
    }
    science.release("automation");
    // Live 4.6.2 accepted automation #1008 after the original queue.
    // A removal receipt needs the same typed order and untouched prefix on both peers.
    J cancelTask={{"action","cancel"},{"fleet_id",5u},{"native_order_id",1008u},{"commit",true}};
    J removed={{"method","order_fleet_move"},{"paired_action",cancelTask},
        {"effect",{{"observed",true},{"completed",true},{"readback_confirmed",true},
            {"action","cancel"},{"fleet_id",5u},{"native_order_id",1008u},{"order_token",0x4681u},
            {"cancelled_task","auto_survey"},{"automation_options",{"explore","survey"}},
            {"preceding_order_ids",{1006u,1007u,1008u}},{"queue_index",2u},{"native_order_ids",{1006u,1007u}},
            {"cancellation_confirmed",true},{"other_orders_preserved",true}}}};
    J cancellation=J::object();
    REQUIRE(missions::effectReceipt(removed,removed,cancelTask,cancellation));
    auto bad=removed;bad["effect"]["native_order_ids"]={1007u,1006u};
    REQUIRE(!missions::effectReceipt(bad,bad,cancelTask,cancellation));
    bad=removed;bad["effect"]["order_token"]=0x3334u;
    REQUIRE(!missions::effectReceipt(bad,bad,cancelTask,cancellation));
    // Legacy idle survey had no append flag. A new native order carries
    // the real queue mode, and both sides must see exactly the chosen bits.
    J observation={{"observed",true},{"completed",true},{"automation_enabled",true},{"action","auto_survey"},
        {"fleet_id",0u},{"order_token",0x4681u},{"native_order_present",true},{"native_order_id",71u},
        {"native_order_ids",J::array({71u})},{"preceding_order_ids",J::array()},{"queue_mode","append"},
        {"queue_prefix_preserved",true},{"prior_orders_replaced",false}};
    J command={{"method","order_survey"},{"paired_action",task},{"effect",observation}},verified=J::object();
    REQUIRE(missions::effectReceipt(command,command,task,verified));
    REQUIRE(verified.at("automation_options")==J::array({"survey"}));
    command["paired_action"]["append_queue"]=true;
    REQUIRE(!missions::effectReceipt(command,command,task,verified));
    command["effect"]["automation_options"]=J::array({"survey"});
    REQUIRE(missions::effectReceipt(command,command,task,verified));
    task["automation_options"]=J::array({"explore","digsites","special_projects"});
    command["paired_action"]["automation_options"]=task["automation_options"];
    REQUIRE(!missions::effectReceipt(command,command,task,verified));
    command["effect"]["automation_options"]=task["automation_options"];
    command["effect"]["preceding_order_ids"]=J::array({69u});
    REQUIRE(!missions::effectReceipt(command,command,task,verified));
    task["append_queue"]=true;
    REQUIRE(missions::effectReceipt(command,command,task,verified));
    REQUIRE(verified.at("automation_options")==task.at("automation_options"));
    // Resetting an empire default is distinct from cancelling or dispatching
    // a fleet order. Both peers must see the exact changed key list.
    J clear={{"action","set_fleet_automation"},{"automation_group",-2},{"automation_keys",J::array()},{"commit",true}};
    J before=J::array({"action","action/child"});
    J defaults={{"method","set_domain_control"},{"paired_action",clear},{"country_id",0u},{"effect",{
        {"action","set_fleet_automation"},{"country_id",0u},{"automation_group",-2},{"automation_keys",J::array()},
        {"previous_automation_keys",before},{"defaults_cleared",true},{"completion_scope","set_fleet_automation"},
        {"readback_confirmed",true},{"completion_confirmed",true},{"completed",true},{"observed",true},{"step",5u},{"hours",9u}}}};
    J result=J::object();
    REQUIRE(missions::effectReceipt(defaults,defaults,clear,result));
    REQUIRE(result.at("automation_keys")==J::array()&&result.at("previous_automation_keys")==before);
    auto stale=defaults;stale["effect"]["previous_automation_keys"]=J::array();
    REQUIRE(!missions::effectReceipt(defaults,stale,clear,result));
    REQUIRE(!missions::effectReceipt(stale,stale,clear,result));
    defaults["effect"]["defaults_cleared"]=false;
    REQUIRE(!missions::effectReceipt(defaults,defaults,clear,result));
}
void subset(){
    Pair a;
    a.p.profiles={}; a.p.profiles.set("stance");
    a.p.adapters&=~missions::adapter("build_military_ship");
    a.pump(3);
    REQUIRE(a.send(a.acquire("no-common",J::array({"build_military_ship"}))).at("submitted")==false);
    a.hold();
    auto known=a.h.inspect("order_military_action",a.now);
    REQUIRE(known.at("granted_actions")==J::array({"stance"}));
    REQUIRE(!a.h.permitted("build_military_ship"));
    auto merge=a.request("merge","order_military_action",{{"action","merge"},{"fleet_id",10u},{"other_fleet_id",11u}});
    REQUIRE(a.send(merge).at("reason")=="paired_variant_observer_unavailable");
    a.p.profiles.set("merge"); a.pump(3);
    // A new peer capability cannot enlarge a previously authorized action set.
    REQUIRE(!a.h.grantedVariant("order_military_action",merge.at("parameters")));
    REQUIRE(a.send(merge).at("submitted")==false);
    a.release("give",false); a.hold("next");
    REQUIRE(a.h.grantedVariant("order_military_action",merge.at("parameters")));
    a.release("end",false);
    a.hold("intersect",J::array({"set_research","build_military_ship","build_civilian_ship"}));
    REQUIRE(a.h.grants==J::array({"set_research"})&&!a.h.permitted("build_civilian_ship"));
    a.release("final");
}
void invalid_peer(){
    {
        Pair a;a.hold();
        auto packet=wire(a.p.packet(++a.now,a.counts));
        auto ahead=packet.at("turns").front();
        ahead[10]=a.turn+1u;ahead[8]=999u;
        packet["turns"].insert(packet["turns"].begin(),ahead);
        a.h.accept(packet,a.now);
        REQUIRE(a.h.failed&&!a.h.commonMask(a.now));
        REQUIRE(!a.send(a.request("take","get_control_state")).contains("operation"));
    }
    for(auto field:{"build","profile","ids","members","host","epoch","boot"}){
        Pair a;
        a.hold();
        auto packet=wire(a.p.packet(++a.now,a.counts));
        if(string(field)=="members"||string(field)=="ids")packet[field][1]=90u;
        else if(string(field)=="epoch")packet[field]=43u;
        else if(string(field)=="host")packet[field]=true;
        else packet[field]="other";
        a.h.accept(packet,a.now);
        REQUIRE(a.h.failed&&!a.h.commonMask(a.now));
        auto state=a.send(a.request("take","get_control_state"));
        REQUIRE(!state.contains("operation")&&!state.contains("p0"));
        a.noPost();
    }
    for(auto field:{"build","profile","action_profiles","site_choices","adapters","hooks","epoch","boundary","events","beat","hold","release","turns"}){
        Pair a; a.start(false);
        for(unsigned n=0;n<4;++n){
            auto packet=wire(a.p.packet(++a.now,a.counts));
            packet.erase(field);
            REQUIRE(!paired_wire::controlShape(packet,a.actors,a.native(true),a.run));
            a.p.accept(wire(a.h.packet(++a.now,a.counts)),a.now);
        }
        REQUIRE(!a.h.live(a.now)&&!a.h.commonMask(a.now));
        REQUIRE(a.send(a.acquire()).at("submitted")==false);
    }
}
void ordering(){
    Pair a;
    a.hold();
    auto late=wire(a.p.packet(++a.now,a.counts));
    a.pulse(); auto last=a.h.received;
    a.h.accept(late,++a.now);a.h.accept(late,++a.now);
    REQUIRE(a.h.received==last&&a.h.stalePackets==2);
    auto replay=wire(a.p.packet(++a.now,a.counts));
    replay["echo_beat"]=a.h.echoed;
    a.h.accept(replay,a.now);
    REQUIRE(a.h.received==last&&a.h.invalidEchoes>0);
    auto cached=wire(a.p.packet(++a.now,a.counts));
    a.gap();
    a.sample(); a.h.accept(cached,a.now);
    REQUIRE(!a.h.commonMask(a.now));
    a.resume();
    REQUIRE(a.h.commonMask(a.now)==7&&a.h.resumes==1&&a.p.resumes==1);
    auto obsolete=wire(a.h.packet(++a.now,a.counts));
    a.release("give",false);
    a.p.accept(obsolete,++a.now);
    REQUIRE(a.p.releaseOK&&!a.p.mask&&!a.p.commonMask(a.now));
    a.hold("again");
    REQUIRE(a.h.version==3&&a.p.version==3);
    a.p.accept(obsolete,++a.now);
    REQUIRE(a.p.version==3&&a.p.holdOp=="again");
    a.release("end");
}
void desync(){
    // Both simulations keep advancing. One endpoint consistently sees the
    // other more than a whole wire window ahead, in either role.
    for(bool hostAhead:{false,true}){
        Pair a;a.hold();
        unsigned left=a.turn,right=a.turn;
        auto advance=[&](bool host,unsigned steps){
            auto& current=host?left:right;
            auto& endpoint=host?a.h:a.p;
            while(steps--){
                a.turn=++current;
                REQUIRE(endpoint.sample(a.frame(host),++a.now));
                endpoint.onExecuteReturn(a.now);
            }
        };
        advance(hostAhead,30);
        for(unsigned pulse=0;pulse<8;++pulse){
            advance(true,4);advance(false,4);
            a.pulse();
        }
        a.trace("moving_window");
        REQUIRE(a.h.commonMask(a.now)==7&&a.p.commonMask(a.now)==7);
        REQUIRE(a.h.remote.at("turns").size()<=12&&a.p.remote.at("turns").size()<=12);
        advance(!hostAhead,30);
        a.pump(3);
        a.release();
    }
    {
        Pair a;a.hold();
        auto packet=wire(a.p.packet(++a.now,a.counts));
        auto ahead=packet.at("turns").front();
        ahead[10]=a.turn+1u;
        packet["turns"].insert(packet["turns"].begin(),ahead);
        a.h.accept(packet,a.now);
        REQUIRE(a.h.commonMask(a.now)==7);
        a.p.accept(wire(a.h.packet(++a.now,a.counts)),a.now);
        auto noOverlap=wire(a.p.packet(++a.now,a.counts));
        noOverlap["turns"]=J::array({ahead});
        a.h.accept(noOverlap,a.now);
        REQUIRE(!a.h.commonMask(a.now));
        a.noPost();a.resume();a.release();
    }
    Pair a; a.hold();
    auto before=a.h.received;
    // Alter the *latest* same-step native simulation time. An older matching
    // row in the 12-step history does not qualify the contradictory sample.
    auto corrupt=wire(a.p.packet(++a.now,a.counts));
    REQUIRE(corrupt.at("turns").size()>=2);
    corrupt["turns"][0][1]=999999u;
    a.h.accept(corrupt,a.now);
    REQUIRE(!a.h.commonMask(a.now)&&a.h.received==before);
    REQUIRE(a.send(a.request("unsafe","queue_construction",districtArgs())).at("submitted")==false);
    a.noPost();
    a.resume();
    a.release();
}
void grant_drift(){
    {
        Pair a;a.hold();
        auto packet=wire(a.p.packet(++a.now,a.counts));
        packet["release"]="unrelated-return";
        a.h.accept(packet,a.now);
        REQUIRE(!a.h.commonMask(a.now));
        REQUIRE(a.send(a.request("no-write","queue_construction",districtArgs())).at("submitted")==false);
        a.noPost();a.resume();a.release();
    }
    Pair a; a.hold();
    auto packet=wire(a.p.packet(++a.now,a.counts));
    packet["hold"]="someone-else";
    a.h.accept(packet,a.now);
    REQUIRE(!a.h.commonMask(a.now));
    REQUIRE(a.send(a.request("invalid","queue_construction",districtArgs())).at("submitted")==false);
    a.noPost();
    auto frame=a.frame(true);
    frame["turn"][4]=123456u;
    REQUIRE(!a.h.sample(frame,++a.now)&&a.h.failed);
    REQUIRE(!a.send(a.request("take","get_control_state")).contains("operation"));
}
void reloaded(){
    Pair a; a.hold();
    auto oldReq=a.request("old","queue_construction",districtArgs());
    auto oldMessage=wire(a.p.packet(++a.now,a.counts));
    a.session="load-B"; a.run="fresh"; a.log.bind(a.session);
    a.start(false);
    a.h.accept(oldMessage,++a.now);
    REQUIRE(!a.h.version&&!a.h.commonMask(a.now));
    a.pump(4);
    REQUIRE(a.send(oldReq).at("reason")=="p0_scope_changed");
    REQUIRE(a.send(a.request("take","get_control_state")).at("operation_count")==0);
    a.hold("new"); a.release();
}
void research(bool revoke){
    Pair a; a.hold();
    auto change=a.request("switch","set_research",researchArgs());
    REQUIRE(a.send(change).at("status")=="pending");
    REQUIRE(yes(a.send(change),"deduplicated"));
    auto native=[&](const string& id,const string& method,const J& args){
        REQUIRE(id=="switch");
        const unsigned seq=++a.serial;
        auto host=a.left.observeResearch(true,id,seq,method,args);
        auto peer=a.right.observeResearch(false,id,seq,method,args);
        a.witness(host,peer);
        return ambiguous();
    };
    a.dispatch(native);
    REQUIRE(a.read("switch").at("operation_phase")=="outcome_unknown");
    auto original=a.p.localEvents;
    a.p.localEvents[0]["sequence"]=700u;
    a.publish();
    REQUIRE(a.read("switch").at("operation_phase")=="outcome_unknown");
    a.p.localEvents=original; a.p.localEvents[0]["stored_after_raw"]=0;
    a.publish();
    REQUIRE(a.read("switch").at("operation_phase")=="outcome_unknown");
    a.p.localEvents=original; a.publish();
    auto cancelled=a.read("switch");
    REQUIRE(yes(cancelled.at("cancel_stage"),"execution_verified")&&!yes(cancelled,"readback_confirmed"));
    REQUIRE(cancelled.at("cancel_stage").at("tech_key")=="old"&&!yes(cancelled,"selection_confirmed"));
    a.noPost();a.gap();a.noPost();
    REQUIRE(a.posts["switch"]==1&&a.left.tech.empty()&&a.right.tech.empty());
    REQUIRE(yes(a.send(change),"deduplicated"));
    if(revoke){
        REQUIRE(a.send(a.handback()).at("status")=="pending");
        a.noPost();
        auto result=a.read("switch");
        REQUIRE(yes(result,"partial_execution")&&result.at("operation_phase")=="failed");
        REQUIRE(result.at("selection_stage").at("submitted")==false);
        a.resume();a.tick();a.pump(4);a.tail(true);
        REQUIRE(a.left.selections==0&&a.right.selections==0);
    }else{
        a.resume();a.noPost();
        a.tick();a.pump(3);
        a.dispatch(native);a.noPost();a.publish();
        auto result=a.read("switch");
        REQUIRE(result.at("operation_phase")=="completed"&&yes(result,"selection_confirmed"));
        REQUIRE(result.at("cancel_stage").at("sequence")!=result.at("selection_stage").at("sequence"));
        REQUIRE(result.at("selection_stage").at("tech_key")=="new"&&result.at("selection_stage").at("area")=="physics");
        REQUIRE(a.left.tech=="new"&&a.right.tech=="new"&&a.left.selections==1&&a.right.selections==1);
        REQUIRE(a.posts["switch"]==2);
        a.release();
    }
    REQUIRE(a.left.cancels==1&&a.right.cancels==1&&yes(a.send(change),"deduplicated"));
    REQUIRE(std::count(submission::retired.begin(),submission::retired.end(),"switch")==1);
}
void research_rejoin(){research(false);}
void research_stop(){research(true);}
void post_boundary(){
    Pair a; a.hold();
    auto id=a.request("paused","queue_construction",districtArgs());
    REQUIRE(a.send(id).at("status")=="pending");
    a.gap();a.noPost();
    REQUIRE(a.read("paused").at("submitted")==false&&a.posts.empty());
    a.resume();
    a.dispatch([&](const string& op,const string& method,const J& args){
        REQUIRE(method=="queue_construction"&&op=="paused"&&args.at("planet_id")==13u);
        const auto seq=++a.serial;
        auto host=a.left.observeDistrict(true,op,seq);
        auto peer=a.right.observeDistrict(false,op,seq);
        a.witness(host,peer);
        return ambiguous();
    });
    REQUIRE(a.read("paused").at("operation_phase")=="outcome_unknown");
    a.gap();a.noPost();
    REQUIRE(yes(a.send(id),"deduplicated"));
    auto changed=id;changed["parameters"]["planet_id"]=99u;
    REQUIRE(a.send(changed).at("reason")=="operation_id_conflict");
    a.sample();
    // Correct command tuple under an unrelated Hold must never count.
    auto foreign=wire(a.p.packet(++a.now,a.counts));
    a.p.accept(wire(a.h.packet(++a.now,a.counts)),a.now);
    foreign=wire(a.p.packet(++a.now,a.counts));
    foreign["hold"]="different";
    a.h.accept(foreign,a.now);
    REQUIRE(!yes(a.read("paused"),"execution_verified"));
    a.resume();a.noPost();a.publish();
    auto result=a.read("paused");
    REQUIRE(result.at("operation_phase")=="accepted"&&yes(result,"execution_verified"));
    REQUIRE(!yes(result,"completion_confirmed")&&result.at("charge_count")==1);
    REQUIRE(a.posts["paused"]==1&&a.left.charges==1&&a.right.charges==1);
    a.release();
}
void stop_before_post(){
    Pair a; a.hold();
    auto req=a.request("stop","queue_construction",districtArgs());
    REQUIRE(a.send(req).at("status")=="pending");
    REQUIRE(a.send(a.handback()).at("status")=="pending");
    a.noPost();
    auto result=a.read("stop");
    REQUIRE(result.at("submitted")==false&&result.at("operation_phase")=="rejected");
    REQUIRE(!yes(result,"execution_verified")&&!yes(result,"completion_confirmed"));
    a.pump(4);a.tick();a.pump(4);a.tail(true);
    REQUIRE(a.posts.empty()&&a.left.charges==0&&a.right.charges==0);
}
void interrupted_release(){
    {
        Pair a;a.hold();
        const auto req=a.handback();
        REQUIRE(a.send(req).at("status")=="pending");
        a.pump(4);a.tick();
        const auto switched=a.turn;
        REQUIRE(!a.h.mask&&a.p.phase==2&&a.h.witness==a.frame(false).at("turn"));
        a.gap();
        // Steam messaging is absent for a game month while native turns
        // keep running. Only a local copy of the original switch counts.
        for(unsigned n=0;n<300;++n)a.tick();
        REQUIRE(!a.h.releaseOK&&!a.p.releaseOK&&!a.h.commonMask(a.now));
        a.resume();
        REQUIRE(a.h.releaseOK&&a.p.releaseOK&&!a.h.mask&&!a.p.mask);
        REQUIRE(a.h.released==switched&&a.p.released==switched&&a.h.witness==a.p.witness);
        REQUIRE(yes(a.read("give"),"release_confirmed"));
    }
    {
        Pair a;a.hold();
        const auto req=a.handback();
        REQUIRE(a.send(req).at("status")=="pending");
        a.pump(4);
        REQUIRE(a.h.phase==4&&a.p.phase==2);
        // A repeated callback or a missed native step is never a handback.
        // Wait for a fresh ready exchange and the next contiguous step.
        a.tick(0);
        REQUIRE(!a.h.released&&a.h.mask==7&&a.h.phase==4);
        a.tick(2);
        REQUIRE(!a.h.released&&a.h.mask==7&&!a.h.commonMask(a.now));
        REQUIRE(yes(a.send(req),"deduplicated"));
        a.pump(4);
        REQUIRE(a.h.phase==4&&a.p.phase==2);
        a.tick();a.pump(4);
        REQUIRE(a.h.released==a.turn&&a.p.released==a.turn&&a.h.version==2);
        a.tail(true);
    }
    for(bool peerFirst:{false,true}){
        Pair a; a.hold();
        auto end=a.handback();
        REQUIRE(a.send(end).at("status")=="pending");
        a.pump(4);
        a.tick();
        // Both players have executed this tick, but the evidence travels
        // in opposite orders. No local zero mask can settle a Host receipt.
        a.pulse(peerFirst,!peerFirst);
        REQUIRE(!a.h.releaseOK&&!yes(a.read("give"),"release_confirmed"));
        REQUIRE(!a.h.commonMask(a.now));
        a.gap();
        REQUIRE(yes(a.send(end),"deduplicated"));
        REQUIRE(!a.h.releaseOK&&!a.p.tailConfirmed&&!a.h.tailConfirmed);
        a.resume();
        REQUIRE(a.h.releaseOK&&a.p.releaseOK);
        a.tail(true);
        REQUIRE(a.h.released==a.p.released&&a.h.releaseOp==a.p.releaseOp);
        REQUIRE(a.posts.empty());
    }
}
// Compile the native production ticket and construction watcher twice.
// The two observation sources below provide only external game readings.
// No receipt flags, identity matching or district deltas come from a fixture.
namespace colony {
using Id=unsigned;
constexpr Id InvalidId=UINT32_MAX;
struct Witness {Id country{},source{},sequence{};J data;};
Id number(const J& x,const char* key){
    return x.contains(key)&&x.at(key).is_number_unsigned()&&x.at(key)<InvalidId?x.at(key).get<Id>():InvalidId;
}
Id targetCountry(){return C;}
std::uintptr_t Pointer(std::uintptr_t){return 0;}
namespace engine {string DefinitionKey(std::uintptr_t){return "fixture_planet";}}
namespace construction {
using namespace ai_player::construction;
ColonyEntry RevalidateColony(Game*,Id actor,Id colony,Id){
    REQUIRE(actor==C&&colony==15);
    ColonyEntry entry;
    entry.target.country_id=actor;entry.target.colony_id=colony;
    entry.target.queue_id=21;entry.target.carrier_id=13;
    return entry;
}
std::optional<std::vector<QueueItem>> ReadQueue(Game* game,const Planet&){
    std::vector<QueueItem> queue;
    for(const auto& [item,key]:game->queue){
        QueueItem row;
        row.colony_id=15;row.item_id=item;row.type="district";row.key=key;row.paying_country_id=C;
        queue.push_back(row);
    }
    return queue;
}
std::optional<DistrictLevels> ReadDistrictLevels(Game* game,const Planet&,const string& key){
    REQUIRE(key=="district_city");
    return DistrictLevels{{{19u,game->district}},game->district};
}
// All other database reads are out of scope for a city district.
struct DistrictSource {
    Id id{},level{};string key;
    bool unchanged(Game*,const Planet&)const{std::abort();}
    bool reduced(Game*,const Planet&)const{std::abort();}
};
std::optional<DistrictSource> ReplacementSource(Game*,const Planet&,Id){std::abort();}
ColonyEntry ResolveColony(Game*,Id,Id){std::abort();}
std::optional<bool> ReadBlocker(Game*,const Planet&,Id){std::abort();}
std::optional<ZoneSite> OwnedZoneSlot(Game*,const Planet&,Id){std::abort();}
std::optional<BuildingSnapshot> ReadBuildingSnapshot(Game*,const Planet&,const string&,Id){std::abort();}
}
namespace host {
Game* base{};
constexpr bool isHost=true;
#include "../bridge/src/core/p0_build_follow.inc"
}
namespace peer {
Game* base{};
constexpr bool isHost=false;
#include "../bridge/src/core/p0_build_follow.inc"
}
void reset(Pair& a){
    host::constructionWatches.clear();peer::constructionWatches.clear();
    host::base=&a.left;peer::base=&a.right;
}
void observe(Pair& a){
    a.h.localEvents=a.p.localEvents=J::array();
    host::collectBuildEvidence(a.h.localEvents);
    peer::collectBuildEvidence(a.p.localEvents);
    a.pulse();
    peer::pairBuildEvidence(a.p.remote.at("events"),nullptr);
    host::pairBuildEvidence(a.h.remote.at("events"),nullptr);
}
J build(Pair& a){
    reset(a);
    auto req=a.request("city","queue_construction",districtArgs());
    REQUIRE(a.send(req).at("status")=="pending");
    a.dispatch([&](const string& id,const string& method,const J& args){
        REQUIRE(method=="queue_construction"&&args.at("construction_key")=="district_city");
        auto seq=++a.serial;
        auto left=a.left.observeDistrict(true,id,seq), right=a.right.observeDistrict(false,id,seq);
        host::trackConstruction({C,H,seq,left});peer::trackConstruction({C,H,seq,right});
        a.witness(left,right);
        return posted();
    });
    a.publish();
    REQUIRE(yes(a.send(req),"deduplicated"));
    auto receipt=a.read("city");
    REQUIRE(receipt.at("operation_phase")=="accepted"&&yes(receipt,"queue_item_confirmed"));
    REQUIRE(receipt.at("charge_count")==1&&yes(receipt,"charge_matches_quote")&&!yes(receipt,"completion_confirmed"));
    REQUIRE(receipt.at("charge_raw").at("minerals")=="50000000");
    REQUIRE(host::constructionWatches.size()==1&&peer::constructionWatches.size()==1);
    return receipt;
}
void settle(Pair& a,bool expected){
    auto pending=a.log.pairedColonyPoll(a.session,a.h.owner,C);
    REQUIRE(pending.size()==1);
    auto& op=pending.front();
    host::pairBuildEvidence(nullptr,&op);
    REQUIRE(a.log.finishPairedColony(a.session,a.h.owner,op)==expected);
    REQUIRE(yes(a.read("city"),"completion_confirmed")==expected);
}
}
enum class District { Rejoin, CancelOffline, Unrelated, AfterRelease };
void district(District path){
    Pair a; a.hold();
    auto record=colony::build(a);
    const auto paid=record.at("queue_item_id").get<unsigned>();
    REQUIRE(a.left.district==7&&a.right.district==7&&a.left.queue==a.right.queue);
    auto stale=a.request("other","queue_construction",districtArgs());
    if(path==District::AfterRelease){
        a.release();
        REQUIRE(a.send(stale).at("submitted")==false);
        REQUIRE(a.send(a.request("new","queue_construction",districtArgs())).at("submitted")==false);
    }else{
        a.gap();colony::reset(a);
        if(path==District::CancelOffline||path==District::Unrelated){
            REQUIRE(a.left.queue.erase(paid)==1&&a.right.queue.erase(paid)==1);
            if(path==District::Unrelated){
                a.left.queue[410]="district_city";a.right.queue[410]="district_city";
            }
        }
        a.run="join";a.member=P+1;a.start();
        REQUIRE(!a.h.version&&!a.p.version&&!a.h.mask&&!a.p.mask);
        REQUIRE(a.send(stale).at("submitted")==false);
        REQUIRE(yes(a.read("city"),"prior_pair"));
        a.hold("rejoin");
        colony::settle(a,false);
        colony::observe(a);colony::observe(a);
        REQUIRE(colony::host::constructionWatches.size()==(path==District::Rejoin?1:0));
        REQUIRE(colony::peer::constructionWatches.size()==(path==District::Rejoin?1:0));
    }
    if(path==District::Rejoin||path==District::AfterRelease){
        REQUIRE(a.left.queue.erase(paid)==1);
        ++a.left.district;
        colony::observe(a);
        colony::settle(a,false);
        REQUIRE(a.right.queue.erase(paid)==1);
        ++a.right.district;
        colony::observe(a);
        colony::settle(a,true);
        auto result=a.read("city");
        REQUIRE(result.at("queue_item_id")==paid&&result.at("sequence")==record.at("sequence"));
        REQUIRE(result.at("construction_readback").at("local").at("district_level_before")==7);
        REQUIRE(result.at("construction_readback").at("peer").at("district_level_after")==8);
        REQUIRE(!yes(result,"builder_attribution_confirmed"));
        REQUIRE(a.log.pairedColonyPoll(a.session,a.h.owner,C).empty());
    }else{
        if(path==District::Unrelated){
            REQUIRE(a.left.queue.erase(410)==1&&a.right.queue.erase(410)==1);
            ++a.left.district;++a.right.district;
        }
        colony::observe(a);colony::settle(a,false);
        auto unresolved=a.read("city");
        REQUIRE(unresolved.at("operation_phase")=="accepted"&&!yes(unresolved,"completion_confirmed"));
        REQUIRE(yes(unresolved,"do_not_retry"));
    }
    REQUIRE(a.left.minerals==1300&&a.right.minerals==1300);
    REQUIRE(a.left.charges==1&&a.right.charges==1&&a.posts["city"]==1);
    if(path!=District::AfterRelease)a.release();
    a.noPost();
    REQUIRE(a.left.district==a.right.district&&a.left.queue.empty()&&a.right.queue.empty());
    events.back().update({{"fixture_minerals_per_side",a.left.minerals},{"fixture_district",a.left.district},
                          {"native_posts",a.posts["city"]},{"item",paid}});
}
void district_rejoin(){district(District::Rejoin);}
void district_cancelled(){district(District::CancelOffline);}
void district_unrelated(){district(District::Unrelated);}
void district_handback(){district(District::AfterRelease);}
// Native postconditions see the same immutable identifiers as effects::Record.
// No game pointers are needed for these reductions.
namespace result {
using Id=std::uint32_t;
using ai_player::engine::InvalidId;
namespace force_orders=ai_player::force_orders;
enum Kind {Yard,Land,Upgrade,Merge,Split,SplitShip,Service,Reinforce,Retreat,Attack,Proposal};
struct Delivery {bool military=true;};
struct Record {
    Id country=C,source=H,serial{};
    string id,method;
    Kind kind{};
    J args,effect;
    std::optional<Delivery> ship;
    std::optional<force_orders::Order> navy;
};
Id num(const J& o,const char* key){
    auto it=o.find(key);
    return it!=o.end()&&it->is_number_integer()&&*it>=0&&*it<InvalidId?it->get<Id>():InvalidId;
}
#include "../bridge/src/core/p0_follow_receipts.inc"

template<class F>
Record order(Pair& a,Kind kind,const string& id,const string& method,const J& args,F game){
    const auto req=a.request(id,method,args);
    auto queued=a.send(req);
    REQUIRE(queued.at("status")=="pending");
    Record r;
    r.id=id;r.kind=kind;r.args=args;r.serial=++a.serial;r.method=method;
    if(kind==Yard)r.ship.emplace();
    else if(kind!=Proposal){
        r.navy.emplace();
        r.navy->country=C;
        r.navy->fleet=args.at("fleet_id");
        r.navy->action=args.at("action");
        for(const auto& [fleet,ships]:a.left.fleets){
            if(fleet!=r.navy->fleet&&(kind!=Merge||args.at("other_fleet_id")!=fleet))continue;
            REQUIRE(a.left.owner.at(fleet)==C);
            for(const auto ship:ships){
                r.navy->ships.emplace(ship,a.left.design.at(ship));
                r.navy->original_stages.emplace(ship,0u);
            }
        }
    }
    a.dispatch([&](auto& key,auto& name,auto& requested){
        REQUIRE(key==id&&name==method);
        for(const auto& [k,v]:args.items())REQUIRE(requested.at(k)==v);
        auto observe=[&](Game& g,bool host){
            J event=command(method,host?id:"",r.serial);
            event["paired_action"]=args;
            J e=game(g);
            e.update({{"observed",true},{"country_id",C},{"step",a.turn},{"hours",a.turn*24u}});
            if(!e.contains("completed"))e["completed"]=false;
            event["effect"]=std::move(e);
            return event;
        };
        auto h=observe(a.left,true),p=observe(a.right,false);
        REQUIRE(h.at("effect")==p.at("effect"));
        r.effect=h.at("effect");
        a.witness(std::move(h),std::move(p));
        return posted();
    });
    REQUIRE(a.posts[id]==1);
    auto wrong=a.p.localEvents;
    wrong.front()["effect"]["country_id"]=0u;
    REQUIRE(reconcile(a.h.localEvents,wrong,id,method,args,C,H).is_null());
    REQUIRE(!yes(a.read(id),"execution_verified"));
    a.publish();
    auto op=a.read(id);
    REQUIRE(yes(op,"execution_verified")&&op.at("country_id")==C&&op.at("sequence")==r.serial);
    REQUIRE(op.at("paired_action")==args&&forces::sameEffect(r,op.at("effect")));
    REQUIRE(a.h.proofs.back().at("peer").at("effect")==r.effect);
    a.send(req);a.noPost();REQUIRE(a.posts[id]==1);
    return r;
}
J compare(Pair& a,const Record& r,const J& host,const J& peer,bool expected){
    REQUIRE(host.is_object()&&peer.is_object());
    a.p.localEvents.front()["follow"]=peer;
    a.pump(2);
    auto op=a.read(r.id);
    REQUIRE(yes(op,"execution_verified")&&num(op,"sequence")==r.serial&&num(op,"source")==r.source);
    REQUIRE(forces::sameEffect(r,op.at("effect")));
    auto rows=a.h.remote.at("events");
    REQUIRE(rows.size()==1&&rows.front().at("follow")==peer);
    auto duplicate=rows;duplicate.push_back(rows.front());
    REQUIRE(!uniqueFollow(r,duplicate,host));
    for(auto field:{"sequence","source","country_id","effect","paired_action","method"}){
        auto wrong=rows;wrong.front()[field]=nullptr;
        REQUIRE(!uniqueFollow(r,wrong,host));
    }
    REQUIRE(compareFollow(r,op,rows,host,false)==expected);
    REQUIRE(yes(op.at("paired_effect"),"peer_confirmed")==expected);
    events.back()["peer_confirmed"]=expected;
    return op;
}
}
void shipyard(){
    for(bool segmented:{false,true}){
        Pair pair;pair.hold();
        const J draft={{"base_design_id",20u},{"expected_version","v20"},{"name","Scout II"},
                       {"revision_mode","save_as_new_design"},{"commit",true}};
        const auto req=pair.request("save-as","update_ship_design",draft);
        REQUIRE(pair.send(req).at("status")=="pending");
        pair.dispatch([&](const string& id,const string& method,const J&){
            REQUIRE(method=="update_ship_design");
            const auto sequence=++pair.serial;
            auto h=command(method,id,sequence),p=command("create_ship_design","",sequence);
            J cores=J::array({"reactor"});
            if(segmented)for(unsigned n=0;n<180;++n)cores.push_back(string(60,'x')+std::to_string(n));
            J native={{"name","Scout II"},{"literal_name",true},{"auto_upgrade",false},
                      {"layout",J::array({J::array({"corvette",cores,J::array()})})}};
            J outcome={{"observed",true},{"completed",true},{"country_id",C},{"step",pair.turn},{"hours",pair.turn*24u},
                {"revision_mode","save_as_new_design"},{"native_in_place",false},{"source_preserved",true},
                {"replaces_existing",false},{"references_preserved",true},{"other_designs_preserved",true},
                {"reference_proof_includes_upgrade_targets",true},{"station_platform_references_preserved",true},
                {"physical_refit_confirmed",false},{"design_id",21u},{"new_design_id",21u},
                {"native_design_witness",{{"schema",1},{"source",nullptr}}}};
            for(auto row:{&h,&p})row->update({{"paired_action",native},{"effect",outcome}});
            h.update({{"design_request",draft},{"source_references",{{"active_ships",3u}}}});
            REQUIRE(army_wire::large(p)==segmented);
            auto alias=p;alias["method"]=method;
            // The old collector published both aliases of one sequence.
            // Multiple matches must still be rejected, never counted twice.
            REQUIRE(reconcile(J::array({h}),J::array({p,alias}),id,method,draft,C,H).is_null());
            auto different=p;different["effect"]["new_design_id"]=22u;
            REQUIRE(reconcile(J::array({h}),J::array({different}),id,method,draft,C,H).is_null());
            pair.witness(std::move(h),std::move(p));return posted();
        });
        for(unsigned n=0;n<12&&pair.h.blocked;++n){pair.pulse();pair.noPost();}
        const auto saved=pair.read("save-as");
        REQUIRE(yes(saved,"execution_verified")&&yes(saved,"completion_confirmed")&&yes(saved,"source_preserved"));
        REQUIRE(yes(saved,"dual_saved_layout_confirmed")&&saved.at("native_design_method")=="create_ship_design");
        REQUIRE(saved.contains("detail_receipt")==segmented);
        REQUIRE(saved.at("new_design_id")==21u&&pair.posts["save-as"]==1&&!pair.h.blocked);
        REQUIRE(pair.h.proofs.back().at("peer").at("method")=="create_ship_design");
        pair.release();
    }
    Pair a;a.hold();
    const J args={{"starbase_id",50u},{"design_id",20u}};
    auto order=result::order(a,result::Yard,"build","build_military_ship",args,[](Game& g){
        REQUIRE(g.queue.emplace(++g.nextQueue,"corvette").second&&g.alloys>=100);
        g.alloys-=100;++g.charges;
        return J{{"starbase_id",50u},{"design_id",20u},{"ship_role","military"},{"queue_id",80u},
            {"queue_item_id",g.nextQueue},{"queue_item_confirmed",true},{"delivery_confirmed",false},
            {"charge_confirmed",true},{"charge_count",g.charges},{"charge_raw",{{"alloys","10000000"}}}};
    });
    auto accepted=a.read(order.id);
    REQUIRE(yes(accepted,"queue_item_confirmed")&&!yes(accepted,"completion_confirmed"));
    a.gap();
    auto arrive=[](Game& g){
        REQUIRE(g.queue.erase(301)==1);
        g.fleets[12].push_back(34);g.owner[12]=C;g.design[34]=20;
        ++g.shipBuilds;
        const auto ship=g.fleets.at(12).front();
        const bool found=g.owner.at(12)==C&&g.design.at(ship)==20;
        return J{{"country_id",C},{"queue_id",80u},{"queue_item_id",301u},{"starbase_id",50u},
            {"ship_id",ship},{"fleet_id",12u},{"design_id",g.design.at(ship)},{"ship_role","military"},
            {"delivery_confirmed",found},{"readback_confirmed",found},{"completion_confirmed",found},
            {"completion_basis","native_delivery_and_owned_ship_roster"}};
    };
    auto h=arrive(a.left),p=arrive(a.right);
    a.resume();
    for(auto k:{"country_id","queue_item_id","design_id"}){
        auto wrong=p;wrong[k]=0u;
        REQUIRE(!result::yardTerminal(order,wrong,false));
        auto unknown=result::compare(a,order,h,wrong,false);
        a.log.finishPairedYard(a.session,a.h.owner,unknown);
        REQUIRE(!yes(a.read(order.id),"completion_confirmed"));
    }
    auto verified=result::compare(a,order,h,p,true);
    REQUIRE(result::yardTerminal(order,h,false));
    result::completeYard(verified,h);
    for(int n=0;n<2;++n)a.log.finishPairedYard(a.session,a.h.owner,verified);
    auto done=a.read(order.id);
    REQUIRE(done.at("operation_phase")=="completed"&&yes(done,"completion_confirmed"));
    REQUIRE(done.at("ship_id")==34&&done.at("fleet_id")==12&&done.at("charge_count")==1);
    REQUIRE(a.left.shipBuilds==1&&a.right.shipBuilds==1&&a.left.alloys==800&&a.right.alloys==800);
    REQUIRE(a.left.fleets==a.right.fleets&&a.posts[order.id]==1);
    a.release();
}

namespace result {
namespace fc=ai_player::fleet_composition;
using Ships=force_orders::Ships;
std::optional<Ships> owned(const Game& g,Id fleet){
    if(!g.fleets.contains(fleet)||!g.owner.contains(fleet)||g.owner.at(fleet)!=C)return {};
    Ships roster;
    for(const auto ship:g.fleets.at(fleet))
        if(!g.design.contains(ship)||!roster.emplace(ship,g.design.at(ship)).second)return {};
    return roster;
}
bool capture(const Game& g,Id fleet,fc::Frame& out){
    auto roster=owned(g,fleet);
    if(!roster)return false;
    out.model=fleet+61;out.templateReadable=true;
    for(auto [ship,design]:*roster){
        out.hulls.push_back({ship,design,0,InvalidId,design});
        auto& row=out.rows[{design,0u}];
        ++row.installed;++row.effective;++row.desired;++out.desired;
    }
    return true;
}
J finish(Pair& a,const Record& r,const J& h,const J& p,bool agreement){
    auto op=compare(a,r,h,p,agreement);
    projectNavy(r,op,h,agreement);
    if(agreement&&navyTerminal(r,h))completeNavy(r,op,h);
    for(int i=0;i<2;++i){
        if(r.kind==Attack)a.log.finishPairedAttack(a.session,a.h.owner,op);
        else a.log.finishPairedNavy(a.session,a.h.owner,op);
    }
    auto stored=a.read(r.id);
    if(!agreement)REQUIRE(!yes(op,"completion_confirmed")&&!yes(stored,"completion_confirmed"));
    REQUIRE(a.posts[r.id]==1);
    a.noPost();
    return stored;
}
J refit(const Record& order,const Game& game){
    const auto& state=*order.navy;
    J value={{"country_id",C},{"action","upgrade"},{"fleet_id",state.fleet},{"construction_queue_id",70u},
             {"native_order_id",44u}};
    auto roster=owned(game,state.fleet);
    auto reader=[&](Id ship,Id design,Id& stage,Id& pending){
        stage=0;pending=InvalidId;
        return game.design.at(ship)==design;
    };
    const bool ok=roster&&force_orders::UpgradeRoster(state,*roster,true,value,reader,[](Id,Id){return false;});
    if(ok){
        auto& rows=value["native_upgrade_installed"]=J::array();
        for(auto [id,design]:*roster){
            const auto& target=state.upgrades.at(id);
            rows.push_back(J::array({design,0u,target.first,target.second}));
        }
    }
    value.update({{"completion_confirmed",ok},{"readback_confirmed",ok},{"naval_stage",ok?"completed":"outcome_unknown"}});
    return value;
}
J regroup(const Record& order,const Game& game){
    J edge={{"country_id",C},{"fleet_id",10u},{"action","merge"}};
    for(auto k:{"cancel_orders","merge_fleet_ids","merge_queue_transitions","original_ship_count",
                "original_regroup_verified","merge_queue_transition_verified"})edge[k]=order.effect.at(k);
    auto find=[&](Id ship,Id& out){
        for(const auto& [fleet,ships]:game.fleets)if(std::ranges::find(ships,ship)!=ships.end()){out=fleet;return true;}
        return false;
    };
    const bool ok=force_orders::RegroupRoster(*order.navy,edge,find,
        [&](Id id){return owned(game,id);},[&](Id id,fc::Frame& frame){return capture(game,id,frame);});
    edge.update({{"primary_fleet_retained",ok&&edge.at("result_fleet_ids").front()==10u},
        {"readback_confirmed",ok},{"completion_confirmed",ok},{"naval_stage",ok?"completed":"outcome_unknown"}});
    return edge;
}
}
void upgrade(){
    Pair a;a.hold();
    const J args={{"action","upgrade"},{"fleet_id",10u},{"construction_queue_id",70u},{"append_queue",true}};
    auto order=result::order(a,result::Upgrade,"upgrade","order_military_action",args,[](Game& g){
        J rows=J::array();
        for(auto id:g.fleets.at(10))rows.push_back(J::array({id,g.design.at(id),0u}));
        return J{{"fleet_id",10u},{"construction_queue_id",70u},{"action","upgrade"},{"native_order_id",44u},
            {"native_upgrade_witness",{{"hulls",rows}}},{"order_acceptance_confirmed",true},{"order_token",0x3a9cu},
            {"queue_mode","append"},{"preceding_order_ids",J::array()},{"native_order_ids",{44u}}};
    });
    for(auto [id,design]:order.navy->ships)order.navy->upgrades.emplace(id,std::pair{21u,0u});
    REQUIRE(result::forces::upgradeHulls(*order.navy)==order.effect.at("native_upgrade_witness"));
    REQUIRE(yes(a.read(order.id),"dual_fleet_roster_confirmed"));
    a.left.design[31]=a.right.design[31]=21;
    auto left=result::refit(order,a.left),right=result::refit(order,a.right);
    REQUIRE(left.at("verified_refit_count")==1&&!result::navyTerminal(order,left));
    REQUIRE(!yes(result::finish(a,order,left,right,true),"completion_confirmed"));
    a.left.design[32]=21;
    left=result::refit(order,a.left);
    REQUIRE(result::navyTerminal(order,left));
    auto changed=a.right;
    changed.fleets[10].back()=42; changed.design[42]=21;
    REQUIRE(!result::navyTerminal(order,result::refit(order,changed)));
    result::finish(a,order,left,right,false);
    a.right.design[32]=21;right=result::refit(order,a.right);
    auto wrong=right;wrong["native_upgrade_installed"][1][0]=22u;
    result::finish(a,order,left,wrong,false);
    auto done=result::finish(a,order,left,right,true);
    REQUIRE(yes(done,"completion_confirmed")&&done.at("verified_refit_count")==2);
    REQUIRE(yes(done.at("paired_effect").at("host"),"dual_installed_roster_confirmed"));
    REQUIRE(!done.at("paired_effect").at("host").contains("native_upgrade_installed"));
    a.release();
}
void merge(){
    Pair a;a.hold();
    const J args={{"action","merge"},{"fleet_id",10u},{"other_fleet_id",11u}};
    auto order=result::order(a,result::Merge,"merge","order_military_action",args,[](Game& g){
        J hulls=J::array(),templates=J::array(),transitions=J::array();
        for(const auto& [fleet,ships]:g.fleets){
            result::fc::Frame frame;
            REQUIRE(result::capture(g,fleet,frame));
            templates.push_back(result::fc::Summary(frame,fleet));
            for(auto ship:ships)hulls.push_back(J::array({fleet,ship,g.design.at(ship),0u}));
            transitions.push_back({{"fleet_id",fleet},{"primary",fleet==10},{"queue_transition_verified",true},
                {"prior_order_count",0u},{"already_joined",false},{"native_merge_order_id",fleet==11?J(46u):J(nullptr)}});
        }
        return J{{"action","merge"},{"fleet_id",10u},{"cancel_orders",false},{"merge_fleet_ids",{10u,11u}},
            {"merge_queue_transition_verified",true},{"primary_queue_transition_verified",true},{"original_regroup_verified",true},
            {"merge_queue_transitions",transitions},{"native_regroup_witness",{{"hulls",hulls},{"fleets",templates}}},
            {"original_fleet_templates",templates},{"original_ship_count",hulls.size()},{"naval_stage","accepted"}};
    });
    REQUIRE(!result::navyTerminal(order,result::regroup(order,a.left)));
    a.gap();
    auto join=[](Game& g){
        g.fleets[10].push_back(g.fleets.at(11).front());
        REQUIRE(g.fleets.erase(11)==1);
        g.owner.erase(11);
    };
    join(a.left);join(a.right);
    auto h=result::regroup(order,a.left),p=result::regroup(order,a.right);
    REQUIRE(h.at("verified_ship_count")==3&&h.at("result_fleet_ids")==J::array({10u}));
    a.resume();
    auto other=a.right;
    other.owner[10]=1;
    result::finish(a,order,h,result::regroup(order,other),false);
    // A reinforcement arriving during rendezvous is not a replacement for
    // a lost original. The paired receipt must agree on both observations.
    auto reinforced=a.right;
    reinforced.fleets[10].push_back(34);reinforced.design[34]=20;
    auto withExtra=result::regroup(order,reinforced);
    REQUIRE(result::navyTerminal(order,withExtra));
    REQUIRE(withExtra.at("verified_ship_count")==3&&withExtra.at("result_ship_count")==4&&
            withExtra.at("additional_ship_count")==1&&withExtra.at("original_ships_at_primary")==3);
    result::finish(a,order,h,withExtra,false);
    auto missing=reinforced;
    missing.fleets[10].erase(missing.fleets[10].begin());
    auto partial=result::regroup(order,missing);
    REQUIRE(!result::navyTerminal(order,partial)&&partial.at("original_ships_unlocated")==1);
    auto replaced=a.right;
    replaced.fleets[10].back()=34;replaced.design[34]=20;
    auto invalid=result::regroup(order,replaced);
    REQUIRE(!result::navyTerminal(order,invalid));
    REQUIRE(!yes(result::finish(a,order,invalid,invalid,true),"completion_confirmed"));
    auto done=result::finish(a,order,h,p,true);
    REQUIRE(yes(done,"completion_confirmed")&&done.at("verified_ship_count")==3&&done.at("original_ship_count")==3);
    REQUIRE(a.left.fleets==a.right.fleets&&a.left.fleets.size()==1);
    a.release();
}

namespace result {
using ai_player::reinforcement::TemplateSnapshot;
using ai_player::reinforcement::MatchesQuota;
struct Inventory {
    ai_player::reinforcement::Tracker tracker;
    TemplateSnapshot census(const Game& game,Id fleet){
        TemplateSnapshot s;
        s.model=71;s.goals[{20u,0u}]=4u;
        auto hulls=owned(game,fleet);
        REQUIRE(hulls.has_value());
        for(auto [ship,design]:*hulls)s.ships[ship]={design,0u};
        for(const auto& [id,name]:game.queue)if(name=="paid")s.queued[id]={20u,0u};
        return s;
    }
    J sample(const Game& game,Id fleet){
        std::map<Id,TemplateSnapshot> observed;
        auto all=std::make_shared<std::set<Id>>();
        for(const auto& [id,ships]:game.fleets){
            if(game.owner.at(id)!=C)continue;
            if(id==fleet)observed[id]=census(game,id);
            for(auto ship:ships)REQUIRE(all->insert(ship).second);
        }
        J rows=J::array();
        tracker.Observe(C,std::move(observed),all,rows);
        return rows;
    }
};
Record supply(Pair& a){
    return order(a,Reinforce,"supply","order_military_action",{{"action","reinforce"},{"fleet_id",10u}},[](Game& g){
        REQUIRE(g.queue.emplace(501,"paid").second&&g.queue.emplace(502,"paid").second);
        return J{{"action","reinforce"},{"fleet_id",10u},{"new_queue_items",{501u,502u}},{"template_id",71u}};
    });
}
J join(Game& game,Inventory& inv){
    REQUIRE(inv.sample(game,10).empty());
    auto start=inv.census(game,10);
    REQUIRE(MatchesQuota(start,true)&&!MatchesQuota(start,false));
    auto refit=start;refit.pendingUpgrades[31]={21u,0u};
    REQUIRE(!MatchesQuota(refit,true));
    refit.goals[{20u,0u}]=3;refit.goals[{21u,0u}]=1;
    REQUIRE(MatchesQuota(refit,true));
    auto add=[&](Id item,Id ship){
        REQUIRE(game.queue.erase(item)==1);
        game.fleets[10].push_back(ship);game.design[ship]=20;
    };
    add(501,34);
    REQUIRE(inv.sample(game,10).empty());
    add(502,35);
    auto rows=inv.sample(game,10);
    REQUIRE(rows.size()==1&&inv.sample(game,10).empty());
    auto v=rows.front();
    REQUIRE(v.at("event")=="fleet_reinforced"&&v.at("ship_ids")==J::array({34u,35u}));
    REQUIRE(v.at("queue_item_ids")==J::array({501u,502u})&&!yes(v,"individual_order_attribution"));
    REQUIRE(MatchesQuota(inv.census(game,10),false));
    v.update({{"action","reinforce"},{"naval_stage","completed"},{"completion_confirmed",true},
        {"readback_confirmed",true},{"completion_basis",v.at("evidence")}});
    return v;
}
}
void reinforce(){
    Pair a;a.hold();
    auto order=result::supply(a);
    result::Inventory left,right;
    auto h=result::join(a.left,left),p=result::join(a.right,right);
    auto bad=p;bad["template_id"]=72u;
    REQUIRE(!result::navyTerminal(order,bad));
    result::finish(a,order,h,bad,false);
    auto done=result::finish(a,order,h,p,true);
    REQUIRE(yes(done,"completion_confirmed")&&done.at("ship_ids")==J::array({34u,35u}));
    REQUIRE(done.at("individual_order_attribution")==false&&a.left.fleets==a.right.fleets);
    REQUIRE(a.left.fleets.at(10).size()==4);
    a.release();
}
void duplicate_reinforce(){
    Pair a;a.hold();
    auto order=result::supply(a);
    result::Inventory left,right;
    auto h=result::join(a.left,left),p=result::join(a.right,right);
    auto duplicate=p;duplicate["ship_ids"][1]=duplicate["ship_ids"][0];
    REQUIRE(!result::navyTerminal(order,duplicate));
    auto malformed=a.h.localEvents,bad=a.p.localEvents;
    malformed.front()["effect"]["new_queue_items"][1]=bad.front()["effect"]["new_queue_items"][1]=501u;
    REQUIRE(reconcile(malformed,bad,order.id,order.method,order.args,C,H).is_null());
    REQUIRE(!yes(result::finish(a,order,duplicate,duplicate,true),"completion_confirmed"));
    REQUIRE(yes(result::finish(a,order,h,p,true),"completion_confirmed"));
    a.release();
}
void retired_fleet(){
    Pair a;a.hold();
    auto order=result::supply(a);
    a.gap();
    auto retire=[](Game& g){
        result::Inventory inventory;
        REQUIRE(inventory.sample(g,10).empty());
        // Same slot, new generation. Transfer all originals to it before
        // delivery. It now meets quota, but is not the paid destination.
        const auto replacement=0x0100000au;
        g.fleets[replacement]=g.fleets.at(10);g.owner[replacement]=C;
        g.owner.erase(10);g.fleets.erase(10);
        g.queue.clear();
        for(auto ship:{34u,35u}){g.fleets[replacement].push_back(ship);g.design[ship]=20u;}
        REQUIRE(!result::owned(g,10));
        auto state=inventory.census(g,replacement);
        REQUIRE(result::MatchesQuota(state,false)&&inventory.sample(g,replacement).empty());
        return J{{"country_id",C},{"fleet_id",10u},{"action","reinforce"},{"template_id",71u},
            {"naval_stage","outcome_unknown"},{"reinforcement_target_state","original_fleet_reference_retired"},
            {"reinforcement_observation_ended",true},{"delivery_confirmed",false},{"queued_reinforcements_remaining",0u},
            {"reinforcement_factory_delivery_confirmed",true},{"reinforcement_common_fleet_id",replacement},
            {"reinforcement_original_hull_count",2u},{"reinforcement_common_original_hulls",2u},
            {"reinforcements_with_original_hulls",2u},{"reinforcements_in_other_fleets",2u},
            {"reinforcements_joined",0u},{"reason","original_fleet_reference_retired"}};
    };
    auto h=retire(a.left),p=retire(a.right);
    a.resume();
    auto unknown=result::finish(a,order,h,p,true);
    REQUIRE(unknown.at("operation_phase")=="outcome_unknown");
    REQUIRE(!yes(unknown,"completion_confirmed")&&yes(unknown,"do_not_retry"));
    REQUIRE(unknown.at("reason")=="original_fleet_reference_retired"&&unknown.at("reinforcement_common_fleet_id")==0x0100000au);
    REQUIRE(a.posts[order.id]==1&&a.left.fleets==a.right.fleets);
    a.release();
}

void attack_lost(){
    Pair a;a.hold();
    const J args={{"action","direct_attack"},{"fleet_id",10u},{"target_fleet_id",99u}};
    auto order=result::order(a,result::Attack,"fight","order_military_action",args,[](Game& g){
        REQUIRE(result::owned(g,10).has_value());
        return J{{"action","direct_attack"},{"fleet_id",10u},{"target_fleet_id",99u},{"native_order_id",45u},
            {"order_token",0x33a2u},{"preceding_order_ids",J::array()},{"native_order_ids",{45u}},
            {"prior_orders_preserved",true},{"attack_when_in_range",true},{"preexisting_target_contact",false}};
    });
    auto reading=[&](Game& game,bool present){
        auto& native=*order.navy;
        native.accepted=true;
        native.in_combat=true; // A separate fight, no attributed contact with 99.
        J edge={{"country_id",C},{"fleet_id",10u},{"target_fleet_id",99u},{"native_order_id",45u},
            {"action","direct_attack"},{"order_acceptance_confirmed",true},{"first_attack_attributed",nullptr},
            {"battle_won",nullptr},{"battle_result_confirmed",false},{"preexisting_target_contact",false}};
        edge["naval_stage"]=ai_player::force_orders::AttackResult(native,edge,result::owned(game,10).has_value(),
            true,present,false);
        return edge;
    };
    auto h=reading(a.left,false);
    auto p=reading(a.right,true);
    REQUIRE(h.at("naval_stage")=="outcome_unknown"&&p.at("naval_stage")=="executing");
    result::finish(a,order,h,p,false);
    p=reading(a.right,false);
    auto unknown=result::finish(a,order,h,p,true);
    REQUIRE(unknown.at("operation_phase")=="outcome_unknown"&&unknown.at("battle_won").is_null());
    REQUIRE(unknown.at("reason")=="target_no_longer_confirmed_in_current_view");
    REQUIRE(!yes(unknown,"completion_confirmed")&&!yes(unknown,"battle_result_confirmed"));
    a.release();
}
void diplomacy(){
    Pair a;a.hold();
    const J vote={{"war_invitation",true},{"proposal_id","4294967296"},{"actor_id",0u},{"accept",false}};
    REQUIRE(a.h.grantedVariant("respond_diplomatic_offer",vote));
    auto mixed=vote;mixed["federation_vote"]=true;
    REQUIRE(!a.h.grantedVariant("respond_diplomatic_offer",mixed));
    {
        Pair limited;limited.hold("reply",J::array({"respond_diplomatic_offer"}));
        REQUIRE(limited.h.grantedVariant("respond_diplomatic_offer",J::object()));
        REQUIRE(!limited.h.grantedVariant("respond_diplomatic_offer",vote));
        REQUIRE(limited.send(limited.request("denied","respond_diplomatic_offer",vote)).at("reason")=="war_invitation_not_granted");
    }
    for(bool accept:{false,true}){
        Pair v;v.hold();
        auto choice=vote;choice["accept"]=accept;
        result::order(v,result::Proposal,"respond","respond_diplomatic_offer",choice,[&](Game&){
            auto receipt=choice;
            receipt.update({{"voter_id",C},{"recipient_id",15u},{"proposal_date_hours_raw",104u},{"timeout_hours_raw",300u},
                {"recorded_vote",accept},{"war_goal","test_goal"},{"casus_belli","test_cb"},
                {"proposal_exact",true},{"vote_recorded",true},{"completed",true}});
            return receipt;
        });
        const auto op=v.read("respond");
        REQUIRE(op.at("completion_basis")=="own_war_invitation_vote_recorded"&&op.at("recorded_vote")==accept);
        REQUIRE(!op.contains("war_started")&&!op.contains("federation_vote_state"));
        auto left=v.h.localEvents,right=v.p.localEvents;
        left.front()["effect"]["recorded_vote"]=right.front()["effect"]["recorded_vote"]=!accept;
        REQUIRE(reconcile(left,right,"respond","respond_diplomatic_offer",choice,C,H).is_null());
    }
    J preview=J::object();
    std::set<std::uint32_t> visible{0u,C,15u,19u};
    ai_player::m56::joint::projection(preview,visible,{C,31u},{15u,40u},false);
    ai_player::m56::joint::projection(preview,visible,{C,0u,31u},{15u,19u,40u},true);
    REQUIRE(preview.at("automatic_attackers")==J::array({C})&&preview.at("automatic_defenders")==J::array({15u}));
    REQUIRE(preview.at("projected_attackers")==J::array({0u,C})&&preview.at("projected_defenders")==J::array({15u,19u}));
    REQUIRE(yes(preview,"war_projection_only")&&!preview.contains("war_started")&&!preview.contains("joined_invited_ids"));
    const J objective={{"target_country_id",15u},{"war_goal","test_goal"},{"casus_belli","test_cb"}};
    auto joint=objective;
    joint["invited_attacker_ids"]=J::array({0u,19u});
    auto war=result::order(a,result::Proposal,"joint","declare_war",joint,[&](Game&){
        auto pending=joint;
        pending.update({{"waiting_for","war_declaration"},{"readback_confirmed",false},{"completion_confirmed",false}});
        return pending;
    });
    auto initial=a.read(war.id);
    REQUIRE(yes(initial,"late_readback_eligible")&&!yes(initial,"readback_confirmed")&&!yes(initial,"completion_confirmed"));
    REQUIRE(initial.at("operation_phase")=="submitted"&&!initial.contains("war_id"));
    REQUIRE(a.log.pairedLongPoll(a.session,a.h.owner,C).size()==1);
    auto goal=objective;goal["actor_id"]=C;
    const J confirmed={{"attacker_war_goal",goal},{"war_id",0u},{"start_day",22u},{"war_started",true},
        {"invitation_state","war_started"},{"all_invited_joined",false},{"invited_not_observed_ids",J::array({19u})},
        {"invited_attacker_ids",joint.at("invited_attacker_ids")},{"joined_invited_ids",J::array({0u})},
        {"completion_confirmed",true},{"readback_confirmed",true}};
    auto apply=[&](const J& left,const J& right,bool expected){
        auto op=result::compare(a,war,left,right,left==right);
        if(left==right&&jointWarConfirmed(joint,left,C))updateDeclaration(op,left);
        bool changed=false;
        a.log.finishPairedDiplomacy(a.session,a.h.owner,op,changed);
        REQUIRE(changed==expected);
        REQUIRE(yes(a.read(war.id),"completion_confirmed")==expected);
    };
    auto other=confirmed;other["war_id"]=7u;
    apply(confirmed,other,false);
    other=confirmed;other["joined_invited_ids"]=J::array({0u,19u});
    apply(other,other,false);
    other=confirmed;other["attacker_war_goal"]["target_country_id"]=16u;
    apply(other,other,false);
    apply(confirmed,confirmed,true);
    REQUIRE(a.read(war.id).at("war_id")==0u&&a.read(war.id).at("joined_invited_ids")==J::array({0u}));
    REQUIRE(a.read(war.id).at("invited_not_observed_ids")==J::array({19u})&&!a.read(war.id).contains("invitation_rejected_ids"));
    REQUIRE(a.log.pairedLongPoll(a.session,a.h.owner,C).empty());
    Pair b;b.hold();
    J ballot={{"invitation_ballot_id","4294967297"},{"invitation_start_hours_raw",104u},
        {"invitation_deadline_hours_raw",305u},{"invitation_dispatch_confirmed",true},
        {"invitation_vote_state","pending"},{"invitation_state","awaiting_war"},
        {"invitation_pending_ids",joint.at("invited_attacker_ids")}};
    auto second=result::order(b,result::Proposal,"invitation","declare_war",joint,[&](Game&){
        auto pending=joint;
        pending.update(ballot);
        pending.update({{"waiting_for","war_declaration"},{"readback_confirmed",false},{"completion_confirmed",false}});
        return pending;
    });
    auto advance=[&](const J& host,const J& peer,bool expected){
        auto op=result::compare(b,second,host,peer,host==peer);
        if(host==peer)updateDeclaration(op,host);
        bool changed=false;
        b.log.finishPairedDiplomacy(b.session,b.h.owner,op,changed);
        REQUIRE(changed==expected&&!yes(b.read(second.id),"completion_confirmed"));
    };
    auto partial=ballot;
    partial.update({{"invitation_pending_ids",J::array({19u})},{"invitation_rejected_ids",J::array({0u})}});
    advance(partial,ballot,false);
    advance(partial,partial,true);
    REQUIRE(b.read(second.id).at("operation_phase")=="submitted"&&b.read(second.id).at("invitation_pending_ids")==J::array({19u}));
    advance(partial,partial,false);
    auto ended=partial;
    ended.erase("invitation_pending_ids");
    ended.update({{"invitation_vote_state","expired_without_passage"},{"invitation_state","expired"},
        {"invitation_expired_ids",J::array({19u})}});
    auto wrong=ended;wrong["invitation_ballot_id"]="8589934593";
    advance(wrong,wrong,false);
    advance(ended,ended,true);
    const auto closed=b.read(second.id);
    REQUIRE(closed.at("operation_phase")=="expired"&&!closed.contains("invitation_pending_ids")&&
            !closed.contains("waiting_for")&&!yes(closed,"war_started")&&closed.at("invitation_expired_ids")==J::array({19u}));
    REQUIRE(b.log.pairedLongPoll(b.session,b.h.owner,C).empty());
    const J send={{"target_country_id",15u},{"action","action_embassy"}};
    auto outbound=result::order(a,result::Proposal,"offer","propose_diplomatic_action",send,[](Game& g){
        REQUIRE(g.answers==0);
        return J{{"proposal",{{"proposal_exact",true},{"proposal_id","outbound"},{"proposal_actor_id",C},
            {"proposal_recipient_id",15u},{"action_key","action_embassy"},{"proposal_state","pending"},
            {"proposal_accepted",nullptr},{"effect_observed",false}}}};
    });
    const auto start=a.read(outbound.id);
    REQUIRE(start.at("proposal_state")=="pending"&&!yes(start,"completion_confirmed"));
    auto answer=[](Game& game,const J& native){
        J response=native.at("effect").at("proposal");
        REQUIRE(response.at("proposal_actor_id")==C&&response.at("proposal_recipient_id")==15u);
        ++game.answers;
        response.update({{"proposal_accepted",true},{"proposal_state","accepted"},{"effect_observed",true}});
        return response;
    };
    auto h=answer(a.left,a.h.localEvents.front());
    auto p=answer(a.right,a.p.localEvents.front());
    for(auto key:{"proposal_actor_id","proposal_recipient_id","proposal_id"}){
        auto wrong=p;wrong[key]=0u;
        auto op=result::compare(a,outbound,h,wrong,false);
        REQUIRE(!missions::reconcileProposal(send,wrong,op));
        bool changed=false;
        a.log.finishPairedDiplomacy(a.session,a.h.owner,op,changed);
        REQUIRE(!changed&&!yes(a.read(outbound.id),"completion_confirmed"));
    }
    auto op=result::compare(a,outbound,h,p,true);
    REQUIRE(missions::reconcileProposal(send,h,op));
    bool changed=false;
    a.log.finishPairedDiplomacy(a.session,a.h.owner,op,changed); REQUIRE(changed);
    a.log.finishPairedDiplomacy(a.session,a.h.owner,op,changed); REQUIRE(!changed);
    REQUIRE(yes(a.read(outbound.id),"completion_confirmed"));
    const J reply={{"proposal_id","inbound"},{"actor_id",15u},{"accept",false}};
    auto inbound=result::order(a,result::Proposal,"reply","respond_diplomatic_offer",reply,[](Game& g){
        ++g.answers;
        return J{{"completed",true},{"proposal",{{"proposal_exact",true},{"proposal_id","inbound"},
            {"proposal_actor_id",15u},{"proposal_recipient_id",C},{"action_key","action_embassy"},
            {"proposal_state","rejected"},{"proposal_accepted",false},{"response_confirmed",true},{"effect_observed",false}}}};
    });
    auto done=a.read(inbound.id);
    REQUIRE(yes(done,"response_confirmed")&&yes(done,"completion_confirmed")&&!yes(done,"proposal_accepted"));
    REQUIRE(done.at("proposal_id")=="inbound"&&a.read(outbound.id).at("proposal_id")=="outbound");
    REQUIRE(a.left.answers==2&&a.right.answers==2&&a.posts["offer"]==1&&a.posts["reply"]==1);
    a.release();
}
void event_race(){
    // anomaly.77 and preftl_espionage.1003 each have one exit plus
    // player questions. One unprompted result must still run natively.
    using strategy_events::defer;
    REQUIRE(defer(true,true,1,3)&&defer(true,true,1,2));
    REQUIRE(defer(true,true,1,0,true)&&defer(true,true,2));
    REQUIRE(!defer(true,true,1)&&!defer(true,true,0,3));
    REQUIRE(!defer(false,true,1,3)&&!defer(true,false,1,3));
    Pair a;a.hold();
    for(unsigned question:{0u,2u}){
        const string op="ask-"+std::to_string(question);
        J prompt={{"event_token","token-"+op},{"event_instance_id",123u},{"option_index",question},{"commit",true}};
        const auto ask=a.request(op,"resolve_event",prompt);
        REQUIRE(a.send(ask).at("status")=="pending");
        a.dispatch([&](const string& id,const string& method,const J& requested){
            REQUIRE(id==op&&requested.at("option_index")==question);
            const auto seq=++a.serial;
            auto respond=[&](bool host){
                J row=command(method,host?id:"",seq);
                row.update({{"event_instance_id",123u},{"event_definition",77u},{"option_index",question},
                    {"selected_dialog_option",question},{"selection_kind","dialog_only"},{"event_effect_observed",true},
                    {"event_after_observed",false},{"event_cleanup_observed",false},{"event_still_open",true},
                    {"subject_kind","planet"},{"subject_id",13u}});
                if(host)row.update({{"event_token",prompt.at("event_token")},{"open_on_binding",true},{"dialog_history_complete",true}});
                return row;
            };
            a.witness(respond(true),respond(false));
            return posted();
        });
        a.publish();
        auto answer=a.read(op);
        REQUIRE(yes(answer,"completion_confirmed")&&!yes(answer,"resolution_confirmed")&&yes(answer,"refresh_event_token"));
        REQUIRE(yes(a.send(ask),"deduplicated")&&a.posts[op]==1);
    }
    J args={{"event_token","token-owned-by-C"},{"event_instance_id",123u},{"option_index",1u},{"commit",true}};
    const auto pick=a.request("pick","resolve_event",args);
    auto competitor=pick;competitor["operation_id"]="other";competitor["parameters"]["option_index"]=0u;
    REQUIRE(a.send(pick).at("status")=="pending");
    REQUIRE(a.send(competitor).at("reason")=="query_original_operation");
    a.dispatch([&](const string& id,const string& method,const J& requested){
        auto seq=++a.serial;
        auto select=[&](Game& g,bool host){
            REQUIRE(g.eventOpen&&requested.at("option_index")==1u);
            g.eventOpen=false;++g.answers;
            J row=command(method,host?id:"",seq);
            row.update({{"event_instance_id",123u},{"event_definition",77u},{"option_index",1u},{"recorded_option",1u},
                {"selection_kind","resolve"},{"event_effect_observed",true},{"event_after_observed",true},
                {"event_cleanup_observed",true},{"event_still_open",g.eventOpen},{"subject_kind","planet"},{"subject_id",13u}});
            if(host)row.update({{"event_token",args.at("event_token")},{"open_on_binding",true},{"dialog_history_complete",true}});
            return row;
        };
        a.witness(select(a.left,true),select(a.right,false));
        return ambiguous();
    });
    auto peer=a.p.localEvents;
    a.p.localEvents.front()["recorded_option"]=0u;
    a.publish();
    REQUIRE(!yes(a.read("pick"),"resolution_confirmed"));
    REQUIRE(yes(a.send(pick),"deduplicated"));
    a.noPost();a.p.localEvents=peer;a.publish();
    auto picked=a.read("pick");
    REQUIRE(yes(picked,"resolution_confirmed")&&yes(picked,"completion_confirmed")&&picked.at("option_index")==1u);
    REQUIRE(a.send(competitor).at("status")=="pending");
    a.dispatch([&](const string& id,const string&,const J& requested){
        REQUIRE(id=="other"&&!a.left.eventOpen&&!a.right.eventOpen&&requested.at("option_index")==0u);
        return J{{"status","rejected"},{"submitted",false},{"reason","event_no_longer_open"}};
    });
    REQUIRE(a.read("other").at("operation_phase")=="rejected");
    REQUIRE(a.left.answers==1&&a.right.answers==1&&a.posts["pick"]==1);
    a.release();
}

void archive_stream(){
    Pair a;a.hold();
    archive::Capture capture;
    capture.start(a.run);
    for(unsigned i=0;i<32;++i){
        a.tick();a.pulse();
        J tick={{"step_before",a.turn-1},{"step_after",a.turn},{"simulation_hours",a.turn*24u},
            {"phase","execute_return"},{"sequence",++a.serial}};
        REQUIRE(capture.offer({{"test_run_id",a.run}},"tick",tick,nullptr,a.p.frame.at("turn"),a.now));
    }
    a.release();
    auto proof=[&](Round& side){
        J snap={{"release_confirmed",side.releaseOK},{"world_id",side.world},{"control_version",side.version},
            {"local",side.packet(++a.now,a.counts)},{"remote",side.remote}};
        REQUIRE(paired_wire::pairedProof(snap,a.native(side.host()),a.run,a.actors,C));
        auto stale=snap;stale["remote"]["boundary"]["released_turn"]=0u;
        REQUIRE(!paired_wire::pairedProof(stale,a.native(side.host()),a.run,a.actors,C));
        auto local=paired_wire::compact(snap.at("local")),remote=paired_wire::compact(snap.at("remote"));
        return J{{"receipt",paired_wire::releaseReceipt(local)},{"host",side.host()?local:remote},{"peer",side.host()?remote:local}};
    };
    auto expected=proof(a.h),saved=proof(a.p);
    expected["tail_turn"]=a.h.tailTurn;
    saved.update({{"origin","Peer"},{"world_id",a.p.world},{"build",Build},{"control_version",a.p.version},
        {"release_confirmed",a.p.releaseOK},{"control_released",a.p.mask==0u},{"window",capture.close(saved.at("receipt"),a.p.tailTurn)}});
    REQUIRE(archive::corroborates(expected,saved));
    auto reversed=saved;
    std::swap(reversed["window"]["rows"][1],reversed["window"]["rows"][2]);
    REQUIRE(!archive::corroborates(expected,reversed));
    auto gap=saved;gap["window"]["rows"].erase(0);
    REQUIRE(!archive::corroborates(expected,gap));
    auto wrong=saved;wrong["receipt"]["hold"]="new";
    REQUIRE(!archive::corroborates(expected,wrong));
    archive::Transfer tx,rx;
    REQUIRE(tx.load(saved.dump())&&tx.size>2*archive::Chunk);
    auto slice=[&](size_t pos){return tx.bytes->substr(pos,archive::Chunk);};
    auto pos=tx.offer(++a.now);
    REQUIRE(pos==0&&!tx.acknowledge(tx.size,tx.size));
    const auto second=tx.offer(++a.now);
    REQUIRE(second==archive::Chunk&&!rx.append(second,tx.size,slice(second)));
    REQUIRE(rx.append(pos,tx.size,slice(pos))&&!rx.ready());
    a.now+=751;
    REQUIRE(tx.offer(a.now)==pos&&tx.retransmits==1);
    REQUIRE(rx.append(pos,tx.size,slice(pos))&&rx.duplicate==1);
    REQUIRE(tx.acknowledge(rx.offset,tx.size,a.now));
    while(rx.offset<tx.size){
        pos=tx.offer(++a.now);
        REQUIRE(pos==rx.offset&&rx.append(pos,tx.size,slice(pos)));
        if(rx.offset<tx.size)REQUIRE(tx.acknowledge(rx.offset,tx.size,a.now));
    }
    REQUIRE(rx.ready()&&archive::corroborates(expected,J::parse(*rx.bytes)));
    // No disk writer runs here. The production receiver must withhold
    // the final ACK until the archive is durable.
    REQUIRE(!rx.ack&&!rx.sealed&&!tx.sealed&&!yes(tx.report(true),"saved_or_acknowledged"));
    auto conflict=slice(0);conflict.front()='x';
    REQUIRE(!rx.append(0,tx.size,conflict)&&rx.conflict&&!rx.ready());
    events.back().update({{"projection_bytes",tx.size},{"rows",32u},{"duplicates",rx.duplicate},
        {"skipped",rx.skipped},{"retry_windows",tx.retransmits},{"disk_acknowledged",tx.sealed}});
}

void pair_visibility(){
    Pair a;a.hold();
    auto archive=[&](bool spy,bool rift=false){
        const string id=spy?"spy":rift?"rift":"site";
        const auto& keys=spy?choice_receipt::spy:choice_receipt::site;
        J args={{keys.stage,"archive"},{"event_instance_id",111u},{"option_index",1u},{"commit",true}};
        if(spy)args.update({{"network_id",33u},{"spy_operation_id",54u}});
        else args[rift?"astral_rift_id":"site_id"]=70u;
        REQUIRE(a.send(a.request(id,"resolve_event",args)).at("status")=="pending");
        a.dispatch([&](const string& key,const string& method,const J& request){
            REQUIRE(key==id&&request.at("option_index")==1u);
            const auto seq=++a.serial;
            auto observe=[&](bool host){
                J row=command(method,host?id:"",seq);
                row["paired_action"]=args;row["paired_action"].erase("option_index");
                if(host)row["archive_option_intent"]=1u;
                J e={{keys.confirmed,true},{"completed",true},{"observed",true},{"event_instance_id",111u},
                     {"event_definition",22u},{"step",a.turn},{"hours",a.turn*24u}};
                keys.copy(e,args);row["effect"]=e;
                return row;
            };
            a.witness(observe(true),observe(false));return posted();
        });
        a.publish();
        REQUIRE(yes(a.read(id),keys.confirmed));
    };
    // Reuse the same numeric target and event to catch cross-linking a
    // rift archive into the dig ledger or its continuation.
    archive(false);archive(true);archive(false,true);
    auto inspect=[&](bool allowed){
        J spy={{"network_id",33u},{"spy_operation_id",54u},{"event_instance_id",111u}};
        J sites={{"country_id",C},{"archaeological_sites",J::array({{{"site_id",70u},
            {"pending_choices",J::array({{{"event_instance_id",111u}}})}}})}};
        J rifts={{"country_id",C},{"astral_rifts",J::array({{{"astral_rift_id",70u},
            {"pending_choices",J::array({{{"event_instance_id",111u}}})}}})}};
        auto& option=sites["archaeological_sites"][0]["pending_choices"][0];
        auto& rift=rifts["astral_rifts"][0]["pending_choices"][0];
        a.log.linkSpyChoice(spy,a.h.owner,C);
        a.log.linkSiteChoices(sites,a.h.owner,0,true);
        a.log.linkSiteChoices(rifts,a.h.owner,0,true);
        for(auto name:{"spy","site","rift"}){
            auto page=a.send(a.request(name,"get_control_state"));
            REQUIRE((page.at("operation_count")==1)==allowed);
            if(!allowed)REQUIRE(!page.contains("operation")&&page.at("operations").empty());
        }
        REQUIRE(spy.contains("archive_operation_id")==allowed&&option.contains("archive_operation_id")==allowed);
        REQUIRE(rift.contains("archive_operation_id")==allowed);
        if(allowed)REQUIRE(spy.at("archive_operation_id")=="spy"&&option.at("archive_operation_id")=="site"&&
            rift.at("archive_operation_id")=="rift");
    };
    inspect(true);
    a.release();
    a.run="same-participants";a.start();inspect(true);
    a.run="different-peer";++a.peerUser;a.start();inspect(false);
    a.hold("new-owner");
    a.release("new-return");
}

void release_capacity(){
    Pair a;a.hold();
    // Fill the real ledger at its existing boundary using non-business
    // admissions. No manufactured completion records are needed.
    for(unsigned n=1;n<16384u;++n){
        auto prior=a.log.begin("prior-"+std::to_string(n),"prior-owner","release_research_control",J::object(),true);
        if(prior)throw std::runtime_error("premature capacity limit");
    }
    auto rejected=a.send(a.request("build","queue_construction",districtArgs()));
    REQUIRE(rejected.at("reason")=="operation_capacity_reached"&&a.posts.empty());
    a.release();
    REQUIRE(!a.h.commonMask(a.now)&&!a.p.commonMask(a.now));
}

using Test=void(*)();
const std::map<string,Test> cases={
    {"discovery",discovery},
    {"permissions",permissions},
    {"subset",subset},
    {"invalid_peer",invalid_peer},
    {"ordering",ordering},
    {"desync",desync},
    {"grant_drift",grant_drift},
    {"reloaded",reloaded},
    {"research_rejoin",research_rejoin},
    {"research_stop",research_stop},
    {"post_boundary",post_boundary},
    {"stop_before_post",stop_before_post},
    {"interrupted_release",interrupted_release},
    {"district_rejoin",district_rejoin},
    {"district_cancelled",district_cancelled},
    {"district_unrelated",district_unrelated},
    {"district_handback",district_handback},
    {"shipyard",shipyard},
    {"upgrade",upgrade},
    {"merge",merge},
    {"reinforce",reinforce},
    {"duplicate_reinforce",duplicate_reinforce},
    {"retired_fleet",retired_fleet},
    {"attack_lost",attack_lost},
    {"diplomacy",diplomacy},
    {"event_race",event_race},
    {"archive_stream",archive_stream},
    {"pair_visibility",pair_visibility},
    {"release_capacity",release_capacity},
    {"handshake",handshake}
};
}
int main(int argc,char** argv)try{
    REQUIRE(argc==2);
    const string name=argv[1];
    if(name=="--catalogue"){std::cout<<manifest().dump()<<'\n';return 0;}
    if(name=="--replay"){
        const auto report=replay(J::parse(std::cin));
        std::cout<<report.dump()<<'\n';return report.at("mismatch").empty()?0:1;
    }
    auto found=cases.find(name);
    REQUIRE(found!=cases.end());
    found->second();
    REQUIRE(!events.empty()&&checks>10);
    std::cout<<J{{"id","P1_"+name},{"build",Build},{"checks",checks},{"evidence","two_rounds_offline_game_fixtures"},{"trace",events}}.dump()<<'\n';
    return 0;
}catch(const std::exception& e){
    std::cerr<<(argc>1?argv[1]:"missing case")<<" failed: "<<e.what()<<"\n"<<events.dump()<<'\n';
    return 1;
}
