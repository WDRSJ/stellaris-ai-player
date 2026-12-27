#include "core/p0.hpp"
#include "core/game_clock.hpp"
#include "core/p0_effects.hpp"
#include "core/steam_pair.hpp"
#include "core/p0_control.hpp"
#include "core/p0_submit.hpp"
#include "domains/recruit_orders.hpp"
#include "domains/notifications.hpp"
#include "domains/spy_event.hpp"
#include "core/strategy.hpp"
#include "core/m56_roster.hpp"
#include "core/m56_evidence.hpp"
#include "core/native_session.hpp"
#include "domains/fleet_native.hpp"
#include <algorithm>
#include <string_view>
#include <utility>
#include <atomic>
#include <mutex>

namespace ai_player::m56::p0 {
namespace {
std::mutex lock;
Round round;
// Internal identity only. Steam IDs never enter public receipts or packets.
std::uint64_t hostUser{},peerUser{};
J inbound=nullptr,outbound=nullptr;
std::atomic_bool active{};
std::atomic<Ptr> base{};
std::atomic<Time> until{},epoch{},hitBuild{},hitTech{},hitStrategy{};
std::atomic_uint enabled{},permit{};

std::atomic<const char*> faultReason{nullptr};
void observeFault(){
    if(auto reason=faultReason.load())round.fault(reason);
}
std::atomic_uint32_t target{UINT32_MAX};
Time nextIO{},nextObservation{};
// I/O runs on the writer only. Expose a bounded local diagnostic and one
// projected first-fault marker per direction, never another heartbeat field.
struct Channel {
    const char* firstStep="";
    DWORD firstCode{};
    Time failures{},firstAt{},lastOK{};
    bool pending{};
    J state() const {
        return {{"first_step",firstStep},{"first_win32",firstCode},{"failures",failures},
            {"first_ms",firstAt},{"last_ok_ms",lastOK},{"pending",pending},{"recovered",failures&&!pending}};
    }
};
Channel reads,writes;
bool blockReported{};
void reportBlock(){
    if(blockReported||!*round.firstBlock)return;
    blockReported=true;
    trace("p0_first_block",{{"reason",round.firstBlock},{"sequence",round.firstBlockAt}});
}
void record(Channel& channel,const char* step,DWORD error=0){
    const auto now=GetTickCount64();
    {
        std::lock_guard guard(lock);
        channel.pending=error!=0;
        if(!error){channel.lastOK=now;return;}
        if(channel.failures++)return;
        channel.firstStep=step;channel.firstCode=error;channel.firstAt=now;
    }
    trace("p0_io_fault",{{"reason",step},{"sequence",error}});
}
J readFrame(const std::filesystem::path& file){
    HANDLE in=INVALID_HANDLE_VALUE;
    for(unsigned attempt=0;;++attempt){
        in=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,
            nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(in!=INVALID_HANDLE_VALUE||attempt>=2)break;
        const auto code=GetLastError();
        if(code!=ERROR_SHARING_VIOLATION&&code!=ERROR_LOCK_VIOLATION){SetLastError(code);break;}
        Sleep(1u<<attempt);
    }
    if(in==INVALID_HANDLE_VALUE){
        auto error=GetLastError();
        if(error!=ERROR_FILE_NOT_FOUND||reads.lastOK)record(reads,"p0_in_open",error);
        return nullptr;
    }
    char bytes[32769];DWORD n{};
    const DWORD error=ReadFile(in,bytes,sizeof bytes,&n,nullptr)?ERROR_SUCCESS:GetLastError();
    const BOOL closed=CloseHandle(in);
    if(error){record(reads,"p0_in_read",error);return nullptr;}
    if(!closed){record(reads,"p0_in_close",GetLastError());return nullptr;}
    if(!n||n>32768){record(reads,"p0_in_size",ERROR_BAD_LENGTH);return nullptr;}
    auto data=J::parse(bytes,bytes+n,nullptr,false);
    if(!data.is_object()){record(reads,"p0_in_decode",ERROR_INVALID_DATA);return nullptr;}
    record(reads,"ok");return data;
}
void writeFrame(const std::filesystem::path& finish,const J& output){
    auto bytes=output.dump();
    if(bytes.size()>32768){record(writes,"p0_out_size",ERROR_BAD_LENGTH);return;}
    auto temp=finish;temp.replace_extension(L".p0.tmp");
    auto file=finish;file.replace_extension(L".p0.out.json");
    auto h=CreateFileW(temp.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE){record(writes,"p0_out_create",GetLastError());return;}
    DWORD n{};
    const DWORD error=WriteFile(h,bytes.data(),static_cast<DWORD>(bytes.size()),&n,nullptr)?ERROR_SUCCESS:GetLastError();
    const BOOL closed=CloseHandle(h);
    if(error||n!=bytes.size()){record(writes,"p0_out_write",error?error:ERROR_WRITE_FAULT);return;}
    if(!closed){record(writes,"p0_out_close",GetLastError());return;}
    if(!commitSnapshot(temp,file)){
        record(writes,"p0_out_replace",GetLastError());return;
    }
    record(writes,"ok");
}
J counts(){return {{"construction",hitBuild.load()},{"research",hitTech.load()},{"strategy",hitStrategy.load()}};}
void publishMask(Time now){
    // The peer stores a witness, never a local AI override.
    const auto mask=(round.strategic()?round.host()&&!round.failed:round.live(now))?round.mask:0;
    if((mask&4)&&!(enabled.load()&4)){
        strategy::begin_hold(target.load(),epoch.load());
#ifdef M56_PRODUCTION
        missions::beginHold(base.load(),target.load(),epoch.load());
#endif
    }
    permit=round.host()?round.commonMask(now)&7:0;
    enabled=mask;
    until=mask?(std::min)({round.received,round.echoed,round.last})+Lease:0;
}
bool matches(Ptr image,const J& f){
    if(!f.is_object())return false;
    auto s=session::current();
    if(!s.identified()||s.epoch!=f.at("epoch")||s.host!=f.at("host"))return false;
    const auto ids=f.at("ids").get<std::array<Id,3>>();
    std::array<Id,2> keys{};
    if(!roster(image,engine::Pointer(image+sdk::glob::g_CurrentGameState),ids,nullptr,&keys)||
       keys!=f.at("members").get<std::array<Id,2>>()||keys[s.host?0:1]!=s.local)return false;
    // A paused game may reuse the last turn. Re-read the independent
    // identity fields of all three countries before trusting its binding.
    const auto& turn=f.at("turn");
    for(unsigned i=0;i<ids.size();++i){
        auto actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,ids[i]);
        Id system{},founder{};
        if(!actor||!engine::Read(actor+sdk::ent::CCountry::starting_system,system)||
           !engine::Read(actor+sdk::ent::CCountry::founder_species_ref,founder)||
           system!=turn.at(4+2*i)||founder!=turn.at(5+2*i))return false;
    }
    std::sort(keys.begin(),keys.end());
    return keys==s.members&&authority::Actor(image,ids[2],engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,ids[2]))&&
        s==session::current();
}
bool scope(Ptr image,const std::string& session){
    return !round.failed&&round.host()&&round.frame.at("session")==session&&matches(image,round.frame);
}
}
void install(Ptr image,bool host,bool construction,bool research,
             std::uint64_t localUser,std::uint64_t remoteUser) noexcept {
    try{
        if(!p0Round())return;
        std::lock_guard guard(lock);
        active=false;permit=enabled=0;faultReason=nullptr;blockReported=false;
        hitBuild=hitTech=hitStrategy=0;nextObservation=nextIO=0;
        round=Round{};outbound=inbound=nullptr;
        hostUser=host?localUser:0;peerUser=host?remoteUser:0;
#ifdef M56_PRODUCTION
        auto mask=base.load()?submission::switchRole(host):submission::install(image,host);
#else
        auto mask=submission::install(image,host);
#endif
        base=image;
        round.boot=std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64());
        round.hooks=(construction?1:0)|(research?2:0)|(strategy::available()?4:0);
        round.strategyReason=strategy::reason();
        round.adapters=mask;
#ifdef M56_PRODUCTION
        round.profiles=effects::actionProfiles();
        round.siteChoices=(mask&missions::adapter("resolve_event"))&&effects::siteChoiceReady(image);
#endif
        target=targetCountry();
        active=true;
    }catch(...){enabled=0;}
}
void inbox(const J& packet){
    std::lock_guard guard(lock);
    if(!active||!packet.is_object()||!packet.contains("beat")||!packet.at("beat").is_number_unsigned())return;
    if(packet.at("beat")<=round.remoteBeat||(inbound.is_object()&&inbound.at("beat")>=packet.at("beat")))return;
    inbound=packet;
}
J outbox(){std::lock_guard guard(lock);return active?outbound:J(nullptr);}
J snapshot(){
    std::lock_guard guard(lock);
    if(!active||!round.frame.is_object())return J::object();
    const auto now=GetTickCount64();
    return {{"build",Build},{"control_version",round.version},{"world_id",round.world},
        {"release_confirmed",round.releaseOK},{"control_released",round.releaseOK},
        {"tail_confirmed",round.tailConfirmed},{"control_sealed",round.sealed},
        {"connection_verified",round.linked(now)},{"recovering",round.recovering},
        {"identity_revoked",round.failed},{"lease_ms",Lease},{"sealed_delivery",false},{"clock_ms",now},
        {"local",outbound},{"remote",round.remote},{"journal",round.journal},{"orders",round.proofs}};
}
std::uint64_t transport_lease_ms() noexcept {return Lease;}
void transport_gap() noexcept {
    // A lobby loss is actionable before the native heartbeat times out. Do
    // not release a strategic Hold here: only Execute can witness that step.
    try{
        std::lock_guard guard(lock);
        if(!active)return;
        permit=0;
        if(round.frame.is_null()||round.failed||round.sealed)return;
        round.suspend(GetTickCount64(),"steam_transport_interrupted");
        inbound=outbound=nullptr;
        nextObservation=0;
        if(!round.strategic())enabled=0;
    }catch(...){permit=0;}
}
void invalidate() noexcept {
    permit=0;enabled=0;strategy::forget();
    if(!active)return;
    std::lock_guard guard(lock);
    if(!round.frame.is_null())round.invalidate();
}
bool held(Id country,unsigned bit) noexcept {
    const auto mask=enabled.load();
    if(country==UINT32_MAX||!(mask&bit)||country!=target.load()||(!(mask&4)&&GetTickCount64()>=until.load()))return false;
    auto s=session::current();
    const auto image=base.load();
    return s.identified()&&(!(mask&4)||s.host)&&s.epoch==epoch.load()&&authority::Actor(image,country,
        engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,country));
}
bool can_submit(Id country,unsigned bit) noexcept {
#ifdef M56_PRODUCTION
    if(automatic::writeBlocked()||(automatic::enabled()&&!independentAI(base.load(),country)))return false;
#endif
    return (bit==1||bit==2||bit==4)&&(permit.load()&bit)&&GetTickCount64()<until.load()&&
        (!(enabled.load()&4)||!faultReason.load())&&held(country,bit);
}
void strategy_fault(const char* reason) noexcept {
    if(!reason||!*reason)return;
    const char* empty=nullptr;
    faultReason.compare_exchange_strong(empty,reason);
    permit=0;
}
bool events_held(Id country) noexcept {
    return held(country,4);
}
bool intercept(Id country,unsigned bit) noexcept {
    if(!held(country,bit))return false;
    ++(bit==1?hitBuild:bit==2?hitTech:hitStrategy);
    return true;
}
// Called only by the independent control worker.
void pump(const std::filesystem::path& finish) noexcept {
    if(!active)return;
    try{
        auto now=GetTickCount64();
        if(now<nextIO)return;
        nextIO=now+220;
        auto file=finish;file.replace_extension(L".p0.in.json");
        J input=readFrame(file),output;
        {
            std::lock_guard guard(lock);
            if(input.is_object()&&!input.empty())inbound=std::move(input);
            output=outbound;
        }
        if(output.is_object())writeFrame(finish,output);
    }catch(...){/* no fresh pulse => the lease expires on both ends */}
}
// The native tick observer calls this after releasing the evidence
// admission lock on CTurnTickCommand return. No file I/O or
// command posting at this boundary.
// An interior step cannot arm or apply a Hold. Save all of them even
// when Update drains several commands. A version change, lease boundary,
// day change or unstable roster always uses the fully checked path.
bool interior(Ptr image,const NativeStep& step) noexcept {
    if(!active||step.step%10==0||faultReason.load())return false;
    try{
        std::lock_guard guard(lock);
        const auto now=GetTickCount64();
        if(round.phase==4||round.failed||!round.present||round.turns.empty()||
           round.current()+1!=step.step||round.turns.back()[1]!=step.hours||
           (round.common&&!round.expired&&!round.linked(now)))return false;
        auto t=round.turns.back();
        if(!advance(image,step,t))return false;
        round.remember(t,now);
        return true;
    }catch(...){return false;}
}
void boundary(Ptr image) noexcept {
    if(!active)return;
    try{
        std::lock_guard guard(lock);
        observeFault();
        auto f=p0Frame(nullptr,true);
        auto now=GetTickCount64();
        if(!matches(image,f)||!round.sample(f,now)){
            if(!f.is_null()){round.invalidate();enabled=0;permit=0;}
            return;
        }
        epoch=f.at("epoch").get<Time>();
        round.producer=round.host()&&submission::producerReady(image,round.country());
        round.onExecuteReturn(now);
        publishMask(now);
    }catch(...){invalidate();}
}
void dispatch(Ptr image) noexcept {
    if(!active)return;
    try{
        {
            std::lock_guard guard(lock);
            const auto t=GetTickCount64();
            if(t<nextObservation&&inbound.is_null()&&!round.blocked&&round.present)return;
            nextObservation=t+100;
        }
        const char* why="actor_check_pending";
        auto f=p0Frame(&why);
        auto now=GetTickCount64();
        std::unique_lock guard(lock);
        observeFault();
        if(!matches(image,f)){
            if(!round.strategic()||std::string_view(why)=="identity_revoked"||!f.is_null())enabled=0;
            inbound=outbound=nullptr;
            if(std::string_view(why)=="identity_revoked")round.invalidate();
            else if(!round.sealed)round.suspend(now,why);
            reportBlock();
            return;
        }
        if(!round.sample(f,now,!inbound.is_null()&&round.last&&now-round.last<Lease)){
            enabled=0;inbound=outbound=nullptr;
            return;
        }
        epoch=f.at("epoch").get<Time>();
        if(!inbound.is_null()){
            round.producer=round.host()&&submission::producerReady(image,round.country());
            auto packet=std::exchange(inbound,J(nullptr));
#ifdef M56_PRODUCTION
            const bool released=round.releaseOK,tail=round.tailConfirmed;
#endif
            round.accept(packet,now);
#ifdef M56_PRODUCTION
            if(released!=round.releaseOK||tail!=round.tailConfirmed)automatic::requestCheckpoint();
            if(round.live(now)&&round.remote.is_object()&&round.remote.at("beat")==packet.at("beat"))
            {
                if(round.host()){
                    effects::receiveFollow(round.remote.at("events"));
                    missions::receiveLandings(image,round.country(),round.remote.at("events"));
                    missions::receiveStations(image,round.country(),round.remote.at("events"));
                    missions::receiveMoves(image,round.country(),round.remote.at("events"));
                }
                if(round.host()||fleet_native::FrameReady(image))submission::followBuild(round.remote.at("events"));
            }
#endif
        }
        round.check(now);
        reportBlock();
        publishMask(now);
        if(round.host()&&fleet_native::FrameReady(image))round.execute(now,[&](Id c,const auto& op,const auto& method,const J& params)->J{
            if(!matches(image,f)||!round.live(GetTickCount64())||!can_submit(c,method=="cancel_research"?2:domain(method)))return {{"status","rejected"},{"submitted",false},{"reason","actor_or_hold_changed"}};
            return submission::submit(image,c,op,method,params);
        });
        if(now>=round.lastPacket+125||(round.releaseOK&&(!outbound.is_object()||
            outbound.at("version")!=round.version||outbound.at("mask")!=0||
            outbound.at("boundary")!=round.boundary()||outbound.at("seal")!=round.sealed))){
            round.localEvents=submission::observations();
            outbound=round.packet(now,counts());round.lastPacket=now;
        }
#ifdef M56_PRODUCTION
        // Sample in the regular game-thread pump, outside both the command
        // admission lock and CTurnTickCommand. No notification is sent on
        // the paired native command channel or treated as an execution.
        if(round.host()&&round.live(now)&&round.holdOK&&round.releaseOp.empty()&&
           !round.holdOp.empty()&&fleet_native::FrameReady(image)){
            const auto world=round.world,hold=round.holdOp;
            const auto version=round.version;
            const Id c=round.country();
            guard.unlock();
            try{
                static thread_local notifications::Tracker tracker;
                static thread_local std::string priorWorld,priorHold;
                if(world!=priorWorld||hold!=priorHold){
                    tracker.Reset();
                    priorWorld=world;priorHold=hold;
                }
                J events=J::array();
                tracker.Sample(image,c,true,events);
                if(events.empty())return;
                guard.lock();
                if(!active||!round.host()||round.world!=world||round.holdOp!=hold||round.version!=version||
                   !round.releaseOp.empty()||!round.holdOK||round.country()!=c||
                   !round.live(GetTickCount64())||!matches(image,f))return;
                for(const auto& event:events){
                    if(!event.is_object()||!event.contains("country_id")||event.at("country_id")!=c)continue;
                    const auto name=event.value("event","");
                    if(name.starts_with("attention_"))round.notify(name.c_str(),{},{},&event);
                }
            }catch(...){/* A missing observation is not a Hold failure. */}
        }
#endif
    }catch(...){invalidate();}
}
J inspectBusiness(Ptr image,const std::string& session,Id country,const std::string& method,const J& selection){
    const auto unavailable=[&](const char* why){return J{{"method",method},{"experiment_eligible",false},
        {"implemented",nullptr},{"both_observers_ready",nullptr},{"reason",why}};};
    if(!active||!fleet_native::FrameReady(image))return unavailable("paired_frame_unavailable");
    std::lock_guard guard(lock);
    if(!scope(image,session)||round.country()!=country)return unavailable("paired_actor_changed");
    auto result=round.inspect(method,GetTickCount64());
    const auto bit=domain(method);
    const bool ready=yes(result,"both_observers_ready")&&
        (bit!=4||selection.is_null()||round.availableVariant(method,selection));
    result["both_observers_ready"]=ready;
    if(yes(result,"experiment_eligible")&&!ready)
        result.update({{"experiment_eligible",false},{"reason","paired_variant_observer_unavailable"}});
    result["method_granted"]=!round.grants.is_null()&&round.permitted(method);
    if(yes(result,"experiment_eligible"))if(const auto reason=round.selectionIssue(method,selection))
        result.update({{"experiment_eligible",false},{"reason",reason}});
    if(yes(result,"experiment_eligible")&&!can_submit(country,bit)){
        result["experiment_eligible"]=false;
        result["reason"]="current_submission_permit_unavailable";
    }
    return result;
}
bool hasDomainAction(Ptr image,const std::string& session,Id country,std::string_view action){
    if(!active||!fleet_native::FrameReady(image))return false;
    std::lock_guard guard(lock);
    if(!scope(image,session)||round.country()!=country)return false;
    const auto variant=missions::domesticFlag(action);
    return variant&&round.grantedVariant("set_domain_control",{{"action",action}})&&can_submit(country,4)&&
        yes(round.inspect("set_domain_control",GetTickCount64()),"experiment_eligible");
}
bool hasExploration(Ptr image,const std::string& session,Id country,std::string_view method,std::string_view action){
    if(!active||!fleet_native::FrameReady(image))return false;
    std::lock_guard guard(lock);
    return scope(image,session)&&round.country()==country&&round.grantedVariant(method,{{"action",action}})&&can_submit(country,4)&&
        yes(round.inspect(std::string(method),GetTickCount64()),"experiment_eligible");
}
bool hasSiteChoices(Ptr image,const std::string& session,Id country,bool rift){
#ifdef M56_PRODUCTION
    if(!active||!fleet_native::FrameReady(image))return false;
    std::lock_guard guard(lock);
    return scope(image,session)&&round.country()==country&&
        (rift?round.currentProfiles().has("rift_event_archive"):round.commonSiteChoices()&&effects::siteChoiceReady(image))&&yes(round.inspect("resolve_event",GetTickCount64()),"experiment_eligible");
#else
    return false;
#endif
}
bool hasSpecialUpgrade(Ptr image,const std::string& session,Id country,std::string_view action){
    if(!active||!fleet_native::FrameReady(image))return false;
    std::lock_guard guard(lock);
    return scope(image,session)&&round.country()==country&&round.grantedVariant("order_build_special_expansion",{{"action",action}})&&can_submit(country,4)&&
        yes(round.inspect("order_build_special_expansion",GetTickCount64()),"experiment_eligible");
}
bool hasGarrisonActions(Ptr image,const std::string& session,Id country,std::string_view action){
    if(!active||!fleet_native::FrameReady(image))return false;
    std::lock_guard guard(lock);
    return scope(image,session)&&round.country()==country&&
        round.grantedVariant("order_army_action",{{"action",action}})&&can_submit(country,4)&&
        yes(round.inspect("order_army_action",GetTickCount64()),"experiment_eligible");
}
J status(Ptr image,const std::string& session){
    if(!active||!fleet_native::FrameReady(image))return nullptr;
    std::lock_guard guard(lock);
    const auto now=GetTickCount64();
    const char* why="actor_check_pending";
    observeFault();
    const bool ready=scope(image,session);
    const bool frameReady=!p0Frame(&why).is_null();
    if(!ready||!frameReady){
        if(!round.strategic()||!ready||std::string_view(why)=="identity_revoked")enabled=0;
        if(std::string_view(why)=="identity_revoked")round.invalidate();
        else if(!round.sealed&&!round.expired)round.suspend(now,why);
        if(!ready||!round.version){
            return {{"reason",round.failed?"identity_revoked":why},{"local_frame_present",false},
                {"world_verified",false},{"owner_verified",false},{"authorized",false},
                {"connection_verified",false},{"release_confirmed",false},{"domain_hold",bits(0)},
                {"input_io",reads.state()},{"output_io",writes.state()}};
        }
    }
    round.check(now);
    auto data=round.state(now,counts(),true);
    data["diagnostic_capture_healthy"]=captureHealthy();data["strategy"]=strategy::status();data["input_io"]=reads.state();data["output_io"]=writes.state();
    return data;
}
J request(Ptr image,const std::string& session,const J& req,Operations& ledger,const authority::Connection& writer){
    auto deny=[](const char* why){return J{{"status","multiplayer_unsupported"},{"reason",why},{"submitted",false}};};
    if(!active)return deny("p0_not_paired");
    const auto& args=req.at("parameters");
    const auto method=req.at("method").get<std::string>();
#ifdef M56_PRODUCTION
    if(automatic::writeBlocked()&&domain(method)&&!method.starts_with("release_"))return deny("oos_observed");
    // Snapshot a just-completed release with its own boundary before a new
    // Hold is allowed to replace that boundary. Do this outside the P0 lock.
    if(domain(method)&&!method.starts_with("release_")&&args.value("scope","")=="full_strategy")
        automatic::checkpoint();
#endif
    std::lock_guard guard(lock);
    observeFault();
    if(!scope(image,session)||req.at("session_id")!=session||req.at("player_id")!=round.owner||
       req.value("build_id","")!=Build||!yes(args,"p0")||!full(args,"country_id")||args.at("country_id")!=round.country())
        return deny("p0_scope_changed");
#ifdef M56_PRODUCTION
    if(domain(method)&&!method.starts_with("release_")&&automatic::enabled()&&!independentAI(image,round.country()))
        return deny("target_no_longer_independent_ai");
#endif
    const auto now=GetTickCount64();
    const char* why{};
    if(p0Frame(&why).is_null()){
        if(std::string_view(why)=="identity_revoked"){enabled=0;round.invalidate();return deny(why);}
        if(!round.sealed&&!round.expired)round.suspend(now,why);
    }
#ifdef M56_PRODUCTION
    // A returning Steam user can have a new machine number. Use the
    // authenticated users and the same three role-bound native actors.
    if(hostUser&&peerUser)
        ledger.pairContext(session,round.world,hostUser,peerUser,round.frame,round.linked(now));
    const auto finishProject=[&](J& op){
        if(!yes(op,"dual_project_observed")||yes(op,"completion_confirmed")||yes(op,"failure_confirmed"))return;
        const auto originalPhase=op.value("operation_phase","");
        if(originalPhase!="accepted"&&originalPhase!="submitted"&&originalPhase!="executing"&&
           originalPhase!="outcome_unknown")return;
        if(!round.host()||!round.live(now)||round.failed||!fleet_native::FrameReady(image)||
           !round.remote.is_object()||!round.remote.contains("events")){
            op["project_observation"]="live_peer_unavailable";return;
        }
        // Do not treat a previous paired_effect as a fresh observation when
        // the observer is no longer available. Stage any changes until the
        // full original Execute and project identity pass ledger validation.
        J proposal=op;
        proposal.erase("paired_effect");
        missions::followPaired(image,round.country(),proposal,round.remote.at("events"));
        if(!proposal.contains("paired_effect")){
            op["project_observation"]="live_observation_unavailable";return;
        }
        if(!yes(proposal.at("paired_effect"),"peer_confirmed")){
            op["project_observation"]="awaiting_peer";
            op["paired_effect"]=std::move(proposal.at("paired_effect"));
            return;
        }
        bool changed{};
        if(!ledger.finishPairedProject(session,round.owner,proposal,changed)){
            op["project_observation"]="dual_evidence_not_adopted";return;
        }
        op=std::move(proposal);
        if(!changed)return;
        const auto phase=op.value("operation_phase","");
        const auto event=std::string(op.value("action","")=="start_special_project"?
            "special_project_":"species_project_")+phase;
        round.notify(event.c_str(),op.at("operation_id").get_ref<const std::string&>(),phase,&op);
    };
    const auto finishDiplomacy=[&](J& op){
        bool changed{};
        ledger.finishPairedDiplomacy(session,round.owner,op,changed);
        if(!changed)return;
        if(op.value("method","")=="declare_war"){
            round.notify(yes(op,"war_started")?"war_declared":"war_invitation_updated",
                op.at("operation_id").get_ref<const std::string&>(),op.value("operation_phase","submitted"),&op);
            return;
        }
        const auto state=op.value("subject_integration_state",op.value("request_followup_state",
            op.value("proposal_state",op.value("federation_vote_state","outcome_unknown"))));
        round.notify("diplomatic_proposal_resolution",op.at("operation_id").get_ref<const std::string&>(),state,&op);
    };
    const auto finishColony=[&](J& op){
        if(!ledger.finishPairedColony(session,round.owner,op))return false;
        if(op.value("action","")=="start_terraforming"){
            const auto phase=op.value("operation_phase","");
            if(phase!="executing"){
                const auto event=std::string("terraforming_")+phase;
                round.notify(event.c_str(),op.at("operation_id").get_ref<const std::string&>(),phase,&op);
            }
            return true;
        }
        const auto event=op.value("method","")=="queue_construction"?"construction_completed":"planet_decision_completed";
        round.notify(event,op.at("operation_id").get_ref<const std::string&>(),"completed",&op);
        return true;
    };
    // Both live observers keep bounded native history. During subsequent
    // authorized calls, save any exact dual result in the world ledger
    // before returning the next journal page or admitting a repeated order.
    if(round.host()&&round.live(now)&&!round.failed&&fleet_native::FrameReady(image)&&
       round.remote.is_object()&&round.remote.contains("events")){
        auto pending=ledger.pairedColonyPoll(session,round.owner,round.country());
        for(auto& op:pending){
            if(op.value("method","")=="queue_construction")submission::followBuild(nullptr,&op);
            else missions::followPaired(image,round.country(),op,round.remote.at("events"));
            finishColony(op);
        }
        auto longOrders=ledger.pairedLongPoll(session,round.owner,round.country());
        for(auto& op:longOrders){
            if(yes(op,"dual_project_observed")){finishProject(op);continue;}
            op.erase("paired_effect");
            missions::followPaired(image,round.country(),op,round.remote.at("events"));
            finishDiplomacy(op);
        }
        auto flights=ledger.pairedFleetPoll(session,round.owner,round.country());
        for(auto& op:flights){
            missions::followPaired(image,round.country(),op,round.remote.at("events"));
            if(yes(op,"dual_move_queue"))ledger.finishPairedMove(session,round.owner,op);
            else if(yes(op,"dual_survey_queue"))ledger.finishPairedSurvey(session,round.owner,op);
            else if(yes(op,"dual_collect_queue")||yes(op,"dual_navigation_queue")||yes(op,"dual_anomaly_queue"))
                ledger.finishPairedExploration(session,round.owner,op);
            else ledger.finishPairedSite(session,round.owner,op);
        }
    }
    if(method=="get_pending_events"||method=="get_event_details"){
        round.check(now);
        J event;
        if(round.commonMask(now)!=7||!fleet_native::FrameReady(image)||!round.supported(missions::adapter("resolve_event")))
            event={{"status","unavailable_action"},{"reason","full_strategy_and_event_profile_required"}};
        else if(method=="get_event_details"&&choice_receipt::isSpy(args)){
            const auto valid=[&]{
                if(!choice_receipt::spy.target(args)||!full(args,"event_instance_id")||
                   args.at("event_instance_id")==0||args.at("event_instance_id")>INT32_MAX)return false;
                for(const auto& [key,value]:args.items()){
                    if(key=="p0"||key=="country_id"||key=="event_instance_id"||
                       key=="network_id"||key=="spy_operation_id")continue;
                    if(key=="limit"&&full(args,"limit")&&value>0&&value<=32)continue;
                    if(key=="offset"&&full(args,"offset")&&value<=16384)continue;
                    return false;
                }
                return true;
            };
            if(!valid())event={{"status","invalid_request"},{"reason","invalid_spy_event_scope"}};
            else {
                event=spy_event::Details(image,round.country(),args.at("network_id").get<Id>(),
                    args.at("spy_operation_id").get<Id>(),args.at("event_instance_id").get<Id>(),
                    args.value("offset",0u),args.value("limit",8u));
                if(!yes(event,"available")||!choice_receipt::spy.same(event,args)||
                   !equalField(event,args,"event_instance_id")){
                    event["status"]="unavailable_action";
                    event["selection_available"]=false;
                }else{
                    const bool ready=round.archiveReady(args)&&spy_event::PairedChoiceProfile(image)&&
                        yes(round.inspect("resolve_event",now),"experiment_eligible");
                    event.update({{"status","ok"},{"country_id",round.country()},{"submission_supported",ready}});
                    ledger.linkSpyChoice(event,round.owner,round.country());
                    if(!ready||yes(event,"native_archived"))event["selection_available"]=false;
                    if(yes(event,"selection_available"))event["spy_stage"]="archive";
                }
            }
        }else event=missions::queryEvent(image,round.country(),method,args);
        if(!scope(image,session))return deny("p0_scope_changed");
        event.update({{"p0",round.state(now,counts())},{"experiment","p0"},{"is_multiplayer",true},
            {"writes_allowed",false},{"mp_supported",false}});
        return event;
    }
#endif
#ifdef M56_PRODUCTION
    const bool releasedBeforeRequest=round.releaseOK;
#endif
    auto data=round.route(ledger,req,now,counts(),[writer]{return authority::Live(writer);},true);
#ifdef M56_PRODUCTION
    // Host-local readback only. The paired journal, Steam payloads and
    // deterministic command boundaries must never depend on this sample.
    if(method=="get_control_state"&&yes(args,"p0_events")&&data.value("status","")=="ok")
        GameClock::SharedReading(image,data);
    if(method=="get_control_state"&&round.linked(now)&&hostUser&&peerUser)
        ledger.priorPairIds(data);
    if(releasedBeforeRequest&&!round.releaseOK)automatic::requestCheckpoint();
    if(method=="get_control_state"&&data.contains("operation")&&data.at("operation").is_object()&&
       data.at("operation").value("operation_phase","")!="cancelled"&&fleet_native::FrameReady(image)){
        submission::followBuild(nullptr,&data["operation"]);
        missions::follow(image,round.country(),data["operation"]);
        if(!yes(data.at("operation"),"dual_project_observed")&&round.remote.is_object()&&round.remote.contains("events"))
            missions::followPaired(image,round.country(),data["operation"],round.remote.at("events"));
        if(round.remote.is_object()&&round.remote.contains("events"))
            recruit::Delivery(image,round.country(),data["operation"],round.remote.at("events"));
        auto& op=data["operation"];
        if(finishColony(op))data["operation_phase"]=op.at("operation_phase");
        if(yes(op,"dual_project_observed")){
            finishProject(op);
            data["operation_phase"]=op.at("operation_phase");
        }
        if(op.is_object()&&yes(op,"execution_verified")){
            // The immutable command receipt must never imply arrival, delivery
            // or acceptance. Propagate terms only from matching live evidence.
            op["confirmation_scope"]="dual_command_execute";
            if(op.contains("paired_effect")&&yes(op.at("paired_effect"),"peer_confirmed")){
                const auto& both=op.at("paired_effect").at("host");
                for(auto key:{"terms_confirmed","war_end_confirmed","observed_terms","response_confirmed","settlement_attribution"})
                    if(both.contains(key))op[key]=both.at(key);
            }
            op["downstream_result"]=yes(op,"completion_confirmed")?"confirmed":
                yes(op,"dual_project_observed")&&yes(op,"failure_confirmed")?"failed":
                yes(op,"dual_project_observed")&&yes(op,"project_completion_confirmed")&&
                op.value("action","")=="begin_uplifting"?"population_unconfirmed":
                (op.contains("completion_confirmed")?"pending_or_unknown":"see_action_receipt");
        }
        if(op.value("method","")=="order_army_action"||op.value("method","")=="embark_army"){
            ledger.finishPairedArmy(session,round.owner,op);
            data["operation_phase"]=op.at("operation_phase");
        }
        if(op.value("method","")=="propose_diplomatic_action"||op.value("method","")=="respond_diplomatic_offer"||
           op.value("method","")=="offer_peace"||op.value("method","")=="declare_war"){
            finishDiplomacy(op);
            if(op.contains("operation_phase"))data["operation_phase"]=op.at("operation_phase");
        }
        if(op.value("method","")=="build_military_ship"||op.value("method","")=="build_colony_ship"||
           (op.value("method","")=="set_domain_control"&&op.value("action","")=="starbase_construction")){
            ledger.finishPairedYard(session,round.owner,op);
            if(op.contains("operation_phase"))data["operation_phase"]=op.at("operation_phase");
        }
        if(op.value("method","")=="order_military_action"&&yes(op,"attack_when_in_range")){
            ledger.finishPairedAttack(session,round.owner,op);
            if(op.contains("operation_phase"))data["operation_phase"]=op.at("operation_phase");
        }else if(op.value("method","")=="order_military_action"&&op.contains("paired_effect")){
            ledger.finishPairedNavy(session,round.owner,op);
            if(op.contains("operation_phase"))data["operation_phase"]=op.at("operation_phase");
        }
        if(op.value("method","")=="order_colonization"){
            ledger.finishPairedLanding(session,round.owner,op);
            data["operation_phase"]=op.at("operation_phase");
        }
        if(yes(op,"dual_move_queue")){
            ledger.finishPairedMove(session,round.owner,op);
            if(op.contains("operation_phase"))data["operation_phase"]=op.at("operation_phase");
        }
        if(yes(op,"dual_survey_queue")){
            ledger.finishPairedSurvey(session,round.owner,op);
            if(op.contains("operation_phase"))data["operation_phase"]=op.at("operation_phase");
        }
        if(yes(op,"dual_collect_queue")||yes(op,"dual_navigation_queue")||yes(op,"dual_anomaly_queue")){
            ledger.finishPairedExploration(session,round.owner,op);
            if(op.contains("operation_phase"))data["operation_phase"]=op.at("operation_phase");
        }
        if(yes(op,"dual_construction_queue")){
            ledger.finishPairedSite(session,round.owner,op);
            if(op.contains("operation_phase"))data["operation_phase"]=op.at("operation_phase");
        }
        if(op.value("method","")=="order_build_special_expansion"&&op.contains("megastructure_id")){
            ledger.finishPairedMegastructure(session,round.owner,op);
            data["operation_phase"]=op.at("operation_phase");
        }
        if(data.contains("operations")&&data["operations"].size()==1){
            // Some follow-up readers replace the operation with the terminal
            // ledger row. Its pairing label is a view, not an execution fact.
            const auto& original=data.at("operations").at(0);
            if(yes(original,"prior_pair"))
                op.update({{"prior_pair",true},{"origin_world_id",original.at("origin_world_id")},{"do_not_retry",true}});
            data["operations"][0]=op;
        }
    }
#endif
    // The transport and landing watchers require the entire original
    // manifest. Page only the public copy, even on a paused or missing frame.
    if(method=="get_control_state"&&data.contains("operation")&&
       data.at("operation").value("method","")=="order_army_action"){
        auto& op=data["operation"];
        std::optional<std::size_t> offset;
        if(args.contains("army_receipt_offset"))offset=args.at("army_receipt_offset").get<std::size_t>();
        if(!army_receipts::page(op,offset)){
            data.erase("operation");
            data.erase("operation_phase");
            data.update({{"status","invalid_target"},{"reason","original_army_manifest_unavailable"},
                {"operations",J::array()},{"operation_count",0}});
        }else{
            data["operation_phase"]=op.at("operation_phase");
            data["operations"][0]=op;
        }
    }
    if(method=="get_control_state"&&args.contains("operation_id")&&data.value("status","")=="ok"&&
       !operation_pages::project(data,args)){
        data.erase("operation");data.erase("operation_phase");data.update(operation_pages::unavailable(args));
    }
    publishMask(now);
    if(req.contains("operation_id")&&method!="get_control_state")
        trace("p0_order",{{"operation_id",req.at("operation_id")},{"method",method},{"status",data.at("status")},{"country_id",round.country()}});
    return data;
}
}
