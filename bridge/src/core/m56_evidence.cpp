#include "core/m56_evidence.hpp"
#ifdef M56_PRODUCTION
#include "core/p0.hpp"
#include "core/steam_pair.hpp"
#include "core/paired_archive.hpp"
#endif
#include "sdk/access.hpp"
#include "core/m56_roster.hpp"
#include "core/m56_qualification.hpp"
#include <fstream>
#include <atomic>
#include <deque>
#include <cstdio>
#include <algorithm>
namespace ai_player::m56 {
namespace {
using Clock=ULONGLONG;
namespace fs=std::filesystem;
// The queue and its thread outlive engine callbacks. The DLL is pinned at
// initialization. The worker only receives owned values, never game addresses.
struct Record { J data; bool local; Clock id,queued; };
void checkpointDiagnostics(bool final) noexcept;
void sealAdmission() noexcept;
// Lock order: admission -> gate -> sink.mu. Only producers and the seal
// boundary share admission. No file write is performed under these locks.
std::mutex admission;
struct Sink {
    HANDLE wake{},thread{},shared=INVALID_HANDLE_VALUE;
    std::atomic<HANDLE> local{INVALID_HANDLE_VALUE};
    std::atomic_bool stop{},broken{},timedOut{},done{},publishFault{};
    fs::path progress,finish;
    std::mutex mu;
    std::deque<Record> pending;
    Clock offered{},inflight{},written{},projected{},rejected{},failed{},peak{},firstGap{},lastGap{},lastWritten{},localBytes{};
    Clock publishFailures{},firstPublishMs{},pendingSince{},lastPublishMs{},firstErrorMs{};
    DWORD firstPublishWin32{},firstWin32{};
    const char *firstPublishStep="",*firstError="";
    // Written only on the background thread, after the bootstrap attempt.
    Clock nextPublish{};
    unsigned retry{};
    bool unhealthy() const noexcept {return broken||publishFault;}
    static constexpr size_t capacity=2048;
#ifdef M56_SINK_TEST
    DWORD delay{};
#endif
    // Caller owns mu. Preserve the first failure even if a seal later times out.
    void problem(const char* why,DWORD error) noexcept {
        if(!*firstError){firstError=why;firstWin32=error;firstErrorMs=GetTickCount64();}
    }
    void gap(Clock id,const char* why="dropped",DWORD error=0) noexcept {
        problem(why,error);
        broken=true;
        if(!firstGap||id<firstGap)firstGap=id;
        lastGap=(std::max)(lastGap,id);
    }
    bool push(J data,bool localOnly) noexcept {
        std::lock_guard guard(mu);
        if(stop)return false; // Closed admission precedes the final drain.
        const auto n=++offered;
        if(pending.size()>=capacity){
            ++rejected;gap(n);return false;
        }
        try{
            pending.push_back({std::move(data),localOnly,n,GetTickCount64()});
            peak=(std::max)(peak,static_cast<Clock>(pending.size())+inflight);
            SetEvent(wake);
            return true;
        }catch(...){++rejected;gap(n);return false;}
    }
    void lose() noexcept {
        std::lock_guard guard(mu);
        if(!stop){++rejected;gap(++offered);SetEvent(wake);}
    }
    J stats(bool closed=false,Clock publishing=0){
        std::lock_guard guard(mu);
        closed=closed||done.load();
        const bool awaitingPublish=!publishing&&pendingSince;
        return {{"capacity",capacity},{"offered",offered},{"queued",pending.size()},{"inflight",inflight},
            {"peak",peak},{"written",written},{"projected",projected},{"dropped",rejected},
            {"write_failed",failed},{"first_gap",firstGap},{"last_gap",lastGap},
            {"gap",broken.load()},{"timed_out",timedOut.load()},{"closed",closed},
            {"complete",closed&&!unhealthy()&&!timedOut&&!awaitingPublish&&written==offered},{"pid",GetCurrentProcessId()},
            {"first_error",firstError},{"first_error_ms",firstErrorMs},{"first_win32",firstWin32},
            {"publish_failures",publishFailures},{"first_publish_step",firstPublishStep},
            {"first_publish_win32",firstPublishWin32},{"first_publish_ms",firstPublishMs},
            {"publish_pending",awaitingPublish},{"publish_recovered",publishFailures!=0&&!awaitingPublish&&!publishFault},
            {"last_publish_ms",publishing?publishing:lastPublishMs},
            {"last_write_ms",lastWritten},{"clock","GetTickCount64"}};
    }
    static bool write(HANDLE h,const std::string& bytes){
        DWORD n{};
        if(h==INVALID_HANDLE_VALUE){SetLastError(ERROR_INVALID_HANDLE);return false;}
        if(bytes.size()>1048576){SetLastError(ERROR_FILE_TOO_LARGE);return false;}
        if(!WriteFile(h,bytes.data(),static_cast<DWORD>(bytes.size()),&n,nullptr))return false;
        if(n!=bytes.size()){SetLastError(ERROR_WRITE_FAULT);return false;}
        return true;
    }
    // A publication carries the prospective successful timestamp. A reader
    // can see it only after the atomic replacement has actually committed.
    DWORD replace(const fs::path& path,bool closed,Clock at,const char*& step) noexcept {
        try {
            step="serialize";
            auto tmp=path;tmp+=L".pending";
            auto data=stats(closed,at).dump();
            step="create";
            auto h=CreateFileW(tmp.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
            if(h==INVALID_HANDLE_VALUE)return GetLastError();
            step="write";
            const DWORD error=write(h,data)?ERROR_SUCCESS:GetLastError();
            const BOOL closedHandle=CloseHandle(h);
            if(error)return error;
            step="close";
            if(!closedHandle)return GetLastError();
            step="replace";
            return commitSnapshot(tmp,path)?ERROR_SUCCESS:GetLastError();
        }catch(...){return ERROR_INVALID_DATA;}
    }
    bool publish(bool closed) noexcept {
        if(progress.empty())return true;
        const char* step{};
        const auto at=GetTickCount64();
        const DWORD error=replace(progress,closed,at,step);
        std::lock_guard guard(mu);
        if(!error){
            lastPublishMs=at;pendingSince=0;
            retry=0;nextPublish=at+1000;
            return true;
        }
        if(!publishFailures++){
            firstPublishStep=step;firstPublishWin32=error;firstPublishMs=at;
        }
        if(!pendingSince)pendingSince=at;
        if(at-pendingSince>=4000){
            publishFault=true;problem("progress_unavailable",error);
        }
        // No in-loop sleeps on a live capture. Coalesce all intervening
        // writes into the newest snapshot at the next permitted attempt.
        if(retry<4)++retry;
        nextPublish=at+(60u<<retry);
        return false;
    }
    void finalProgress() noexcept {
        // No new game callbacks or heartbeats once admission has closed.
        const auto deadline=GetTickCount64()+2000;
        for(unsigned i=0;i<=20;++i){
            if(publish(true))return;
            if(GetTickCount64()>=deadline||i==20)break;
            Sleep(100);
        }
        {
            std::lock_guard guard(mu);
            publishFault=true;problem("progress_unavailable",firstPublishWin32);
        }
        // A reader may still be denying delete on .progress.json. Exchange
        // accepts this alternate path only as a terminal failure declaration.
        try{
            auto fallback=progress;fallback.replace_extension(L".error.json");
            const char* step{};
            replace(fallback,true,0,step);
        }catch(...){}
    }
    bool persist(Record& rec) noexcept {
        try {
#ifdef M56_SINK_TEST
            if(delay)Sleep(delay);
#endif
            if(rec.local){
                for(auto stage:{"before","after"}){
                    if(!rec.data.contains(stage) || !rec.data.at(stage).contains("balances"))continue;
                    for(auto& amount:rec.data.at(stage).at("balances"))
                        if(amount.is_number_integer())amount=std::to_string(amount.get<std::int64_t>());
                }
                auto bytes=rec.data.dump()+"\n";
                if(localBytes+bytes.size()>32u*1024*1024){SetLastError(ERROR_FILE_TOO_LARGE);return false;}
                localBytes+=bytes.size();
                return write(local.load(),bytes);
            }
            auto& t=rec.data;auto& s=t.at("state");
            s["queued_ms"]=rec.queued;s["capture_seq"]=rec.id;
            s["clock_source"]="GetTickCount64";
            if(s.contains("alloys_raw")&&s.at("alloys_raw").is_number_integer())
                s["alloys_raw"]=std::to_string(s.at("alloys_raw").get<std::int64_t>());
            if(s.contains("amount_raw")&&s.at("amount_raw").is_number_integer())
                s["amount_raw"]=std::to_string(s.at("amount_raw").get<std::int64_t>());
            if(t.at("game_date").is_number_unsigned()){
                auto hours=t.at("game_date").get<Id>();
                if(hours<0x029c55c0U)t["game_date"]=nullptr;
                else {
                    auto days=(hours-0x029c55c0U)/24;
                    char stamp[32]{};
                    std::snprintf(stamp,sizeof stamp,"%04u.%02u.%02u",days/360,(days%360)/30+1,days%30+1);
                    t["game_date"]=stamp;
                }
            }
            if(t.at("command_id").is_boolean()){
                const auto key=std::to_string(s.at("source").get<Id>())+"-"+std::to_string(s.at("sequence").get<Id>());
                t["command_id"]=key;t["operation_id"]="native-"+key;
            }
            s["write_start_ms"]=GetTickCount64();
            s["previous_write_ms"]=lastWritten;
            const auto line=t.dump()+"\n";
            if(line.size()>16384){SetLastError(ERROR_FILE_TOO_LARGE);return false;}
            return write(shared,line);
        }catch(...){SetLastError(ERROR_INVALID_DATA);return false;}
    }
    void loop() noexcept {
        for(;;){
            WaitForSingleObject(wake,120);
            if(!stop&&!finish.empty()){

                const bool sealing=GetFileAttributesW(finish.c_str())!=INVALID_FILE_ATTRIBUTES;
                if(sealing)sealAdmission();
                else checkpointDiagnostics(false);
            }
            for(int i=0;i<128;i++){
                Record rec;
                {
                    std::lock_guard guard(mu);
                    if(pending.empty())break;
                    rec=std::move(pending.front());pending.pop_front();inflight=1;
                }
                bool ok=persist(rec);
                const DWORD error=ok?0:GetLastError();
                std::lock_guard guard(mu);
                inflight=0;
                if(ok){++written;if(!rec.local)++projected;lastWritten=GetTickCount64();}
                else {++failed;gap(rec.id,"write_failed",error);}
            }
            bool closed{};
            {
                std::lock_guard guard(mu);
                if(!pending.empty())SetEvent(wake);
                else closed=stop.load();
            }
            if(closed){
                for(auto h:{local.load(),shared})if(h!=INVALID_HANDLE_VALUE){
                    if(!FlushFileBuffers(h)){
                        const DWORD error=GetLastError();
                        std::lock_guard guard(mu);problem("flush_failed",error);broken=true;
                    }
                    if(!CloseHandle(h)){
                        const DWORD error=GetLastError();
                        std::lock_guard guard(mu);problem("close_failed",error);broken=true;
                    }
                }
                finalProgress();done=true;return;
            }
            if(GetTickCount64()>=nextPublish)publish(false);
        }
    }
    static DWORD WINAPI run(void* p) noexcept {static_cast<Sink*>(p)->loop();return 0;}
};
std::atomic<Sink*> target{};
Sink* ensure(const fs::path& file={}){
    if(auto sink=target.load())return sink;
    auto s=std::make_unique<Sink>();
    if(!file.empty()){
        s->progress=file;s->progress.replace_extension(L".progress.json");
        s->finish=file;s->finish.replace_extension(L".finish");
        auto fallback=s->progress;fallback.replace_extension(L".error.json");
        if(fs::exists(s->finish)||fs::exists(s->progress)||fs::exists(fallback))return nullptr;
        s->shared=CreateFileW(file.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(s->shared==INVALID_HANDLE_VALUE)return nullptr;
    }
    s->wake=CreateEventW(nullptr,FALSE,FALSE,nullptr);
    if(s->wake)s->publish(false);
    if(!s->wake||!(s->thread=CreateThread(nullptr,0,&Sink::run,s.get(),0,nullptr))){
        if(s->wake)CloseHandle(s->wake);
        if(s->shared!=INVALID_HANDLE_VALUE)CloseHandle(s->shared);
        return nullptr;
    }
    auto result=s.release();target.store(result);return result;
}
std::recursive_mutex gate;
#ifdef M56_PRODUCTION
// Own the heartbeat independently of diagnostic admission, writes and seal.
fs::path controlPath;
HANDLE controlStop{},controlThread{};
DWORD WINAPI controlLoop(void*) noexcept {
    while(WaitForSingleObject(controlStop,110)==WAIT_TIMEOUT)p0::pump(controlPath);
    return 0;
}
#endif
std::optional<std::array<Id,11>> nativeTurn;
J identity, controllers=nullptr, date=nullptr, commonTick=nullptr;
std::string localSession;
std::uint64_t generation{},memberGeneration{};
Eligibility eligibility;
TickProjection ticks;
std::atomic<Id> targetId{UINT32_MAX},peerId{UINT32_MAX};
Diagnostics sessionCounters{},observerCounters{};
Clock nextDiagnostic{}, nextCounterReport{}, projectedRecords{};
J lastDiagnostics;
bool armed{},seenRoster{},membersCurrent{};
std::array<Id,2> nativeMembers{};
std::array<Id,2> memberIds{UINT32_MAX,UINT32_MAX};
J memberTicks=J::object();
bool sessionSeen{},nativeHost{};
Id machine=UINT32_MAX;
Clock sessionEpoch{};
bool plain(const J& v){
    if(!v.is_string())return false;
    const auto& s=v.get_ref<const std::string&>();
    return !s.empty()&&s.size()<=48 && s.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")==std::string::npos;
}
J grantState(){
    J result={{"qualification_state",eligibility.name()},{"qualification_reason",eligibility.reason}};
    if(eligibility.revoked())result.update({{"revocation_reason",eligibility.reason},
        {"revoked_at_generation",eligibility.revokedGeneration},{"revoked_at_ms",eligibility.revokedAt}});
    return result;
}
J projectedTick(){
    if(!membersCurrent||!nativeTurn)return commonTick;
    return (*nativeTurn)[2]==(*nativeTurn)[3]?J((*nativeTurn)[2]):J(nullptr);
}
bool emit(const char* stage,const J& data,const J& tick=nullptr,const J& command=nullptr,const J& op=nullptr,Clock captured=0){
    if(!armed)return false;
    auto sink=target.load();
#ifdef M56_PRODUCTION
    if(!sink&&automatic::enabled())
        return archive::numbered.offer(identity,stage,data,op,tick,captured?captured:GetTickCount64());
#endif
    if(!sink||sink->stop)return false;
    if(!captured)captured=GetTickCount64();
    J state=J::object();
    for(auto k:{"qualification_state","qualification_reason","revocation_reason","revoked_at_generation","revoked_at_ms",
        "session_source","dispatch_install","dispatch_profile","dispatch_reason","dispatch_callbacks","dispatch_success","dispatch_last_ms",
        "install_state","profile_result","create_result","enable_result","callback_state","inspect_reason",
        "callback_count","inspect_success","last_callback_ms","session_update_reentries",
        "reject_context","reject_state","reject_idler","reject_mode","reject_loading","reject_transport","reject_role",
        "reject_backlink","reject_count","reject_member","reject_local","reject_changed",
        "observer_hits","build_hits","unsupported_types","read_failures","target_filtered","raw_records",
        "source_confirmed","budget_used","projected_records","peer_post_hook","category_hook_mask","category_hits","army_retreat","army_count","design_stage_count","template_drift_observed","retreated","missing_in_action","return_date_hours","mia_type",
        "diagnostic_only","scope_country","build_type","build_key","zone_id","district_id","previous_district_key","zone_slot_id","building_id","species_id","deposit_id",
        "event_instance_id","event_definition","option_index","observed_system_id","history_option","starbase_id","alloys_raw",
        "country_id","queue_id","order_id","method","status","event","planet_id","fleet_id","army_id","war_id","design_id","ship_id","system_id","queue_item_id","operation_phase","accepted","confirmed","reason","source","sequence","controller_count","simulation_hours","order_count","native_ai_suppressed","amount_raw","cost_complete",
        "request_id","action","category","observed_stage","origin","ai_flag","ai_country","colony_id","district_key","native_valid",
        "step_before","step_after","hours_before","phase","source_verified","current_serial_known","control_scope","member_change","binding_state","control_mode","authorization","target_fleet_id","native_order_id","operation_confirmed","readback_confirmed","submitted","charge_matches_quote","delivery_confirmed","completion_confirmed","war_end_confirmed","terms_confirmed","selection_confirmed","resolution_confirmed","mode","domain","enabled","dsh_managed"})
        if(data.contains(k)){
            const auto& v=data.at(k);
            if(v.is_number_integer()||v.is_boolean()||v.is_null()||token(v))state[k]=v;
        }
    state["local_generation"]=generation;
    state["membership_generation"]=memberGeneration;
    state["roster_verified"]=membersCurrent;
    state["read_revoked"]=eligibility.revoked();
    state.update(grantState());
    state["world_source"]="local_lifecycle_only";
    state["control_source"]="native_human_count";
    state["tick_source"]=tick.is_null()?"missing":"last_turn_player_ticks";
    state["record_schema"]=3;
    if(membersCurrent){
        state.update(memberTicks);
        if(nativeTurn){
            state["member_a_tick"]=(*nativeTurn)[2];
            state["member_b_tick"]=(*nativeTurn)[3];
        }
    }
    state["native_session_verified"]=sessionSeen;
    if(sessionSeen){
        state["native_local_key"]=machine;
        state["native_role"]=nativeHost?"Host":"Peer";
        state["session_epoch"]=sessionEpoch;
    }
    auto t=identity;
    t.update({{"session_id",localSession},{"pid",GetCurrentProcessId()},{"game_date",date},{"monotonic_ms",captured},
        {"controllers",controllers},{"world_verified",false},{"tick",tick},{"stage",stage},{"operation_id",op},
        {"command_id",command},{"state",std::move(state)}});
    return sink->push(std::move(t),false);
}
ReadScope scope(){
    return {generation,sessionEpoch,localSession,{identity.at("a").get<Id>(),identity.at("b").get<Id>(),identity.at("c").get<Id>()},
        memberIds,machine,nativeHost};
}
void evaluate(){
    const bool actors=controllers.is_object()&&controllers.at("a")=="human"&&controllers.at("b")=="human"&&controllers.at("c")=="ai";
    auto sorted=memberIds;std::sort(sorted.begin(),sorted.end());
    const bool matchingKeys=nativeMembers==sorted;
    if(!eligibility.evaluate(scope(),actors,membersCurrent,sessionSeen&&matchingKeys,identity.at("role")==(nativeHost?"Host":"Peer"),GetTickCount64()))return;
    emit("qualification",J::object());
    if(eligibility.phase==Eligibility::Phase::qualified){
        eligibility.activate();emit("qualification",J::object());
    }
}
// Invoked by the sink at most every five seconds and at seal. The provider
// reads only fixed-size atomic counters. No game memory is touched here.
void checkpointDiagnostics(bool final) noexcept {
    try{
        std::lock_guard guard(gate);
        auto now=GetTickCount64();
        if(!armed||(!final&&now<nextDiagnostic))return;
        if(final&&observerCounters){
            auto stats=observerCounters();stats["projected_records"]=projectedRecords;
            emit("observer_stats",stats);
        }
        if(!sessionCounters)return;
        nextDiagnostic=now+5000;
        auto stats=sessionCounters();
        stats.update(grantState());
        // The native Dispatch counters can advance hundreds of times per
        // second at a fixed turn. Their first activation matters, then only
        // a cumulative checkpoint is needed. Keep all reason and grant changes.
        auto health=stats;
        health.erase("last_callback_ms");
        health.erase("dispatch_last_ms");
        for(auto& [name,value]:health.items()){
            if(name=="callback_count"||name=="inspect_success"||name=="dispatch_callbacks"||
               name=="dispatch_success"||name=="session_update_reentries"||name.starts_with("reject_"))
                value=(value!=0);
        }
        if((final||health!=lastDiagnostics||now>=nextCounterReport)&&emit("session_diagnostic",stats)){
            lastDiagnostics=std::move(health);
            nextCounterReport=now+60000;
        }
    }catch(...){fault();}
}
void sealAdmission() noexcept {
    std::lock_guard batch(admission);
    std::lock_guard guard(gate);
    checkpointDiagnostics(true);
    if(auto sink=target.load())sink->stop=true;
}
}
Id targetCountry() noexcept {return targetId.load();}
Id peerCountry() noexcept {return peerId.load();}
J qualification(){std::lock_guard guard(gate);return grantState();}
void observerDiagnostics(Diagnostics fn) noexcept {std::lock_guard guard(gate);observerCounters=fn;}
void sessionDiagnostics(Diagnostics fn) noexcept {
    {std::lock_guard guard(gate);sessionCounters=fn;}
    checkpointDiagnostics(true);
}
void signalStop() noexcept {
#ifdef M56_PRODUCTION
    if(controlStop)SetEvent(controlStop);
#endif
    if(auto s=target.load()){s->stop=true;SetEvent(s->wake);}}
bool shutdown(DWORD ms) noexcept {
    signalStop();
#ifdef M56_PRODUCTION
    if(controlThread)WaitForSingleObject(controlThread,ms);
#endif
    auto s=target.load();if(!s)return true;
    if(WaitForSingleObject(s->thread,ms)==WAIT_OBJECT_0)return !s->unhealthy()&&!s->timedOut;
    std::lock_guard guard(s->mu);
    s->problem("shutdown_timeout",WAIT_TIMEOUT);s->timedOut=true;s->broken=true;return false;
}
bool openRaw(const fs::path& path) noexcept {
    // Paired P0 uses the compact shared projection. Nothing consumes a
    // private m51 trace in this mode, including the command witnesses.
#ifdef M56_PRODUCTION
    if(automatic::enabled())return true;
#endif
    if(p0Round())return true;
    try{
        std::lock_guard guard(gate);auto s=ensure();if(!s||s->stop)return false;
        s->local=CreateFileW(path.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        return s->local!=INVALID_HANDLE_VALUE;
    }catch(...){return false;}
}
void raw(J row) noexcept {if(auto s=target.load();s&&!s->stop&&s->local.load()!=INVALID_HANDLE_VALUE)s->push(std::move(row),true);}
void fault() noexcept {if(auto s=target.load();s&&!s->stop)s->lose();}
J statistics(){if(auto s=target.load())return s->stats();return J::object();}


void nativeSession(bool host,Id local,std::uint64_t epoch,bool valid,std::array<Id,2> members,const char* source) noexcept {
    try{
        std::lock_guard guard(gate);if(!armed)return;
        const bool verified=valid&&epoch&&local!=UINT32_MAX;
        if(sessionSeen==verified&&(!verified||(machine==local&&nativeHost==host&&sessionEpoch==epoch&&nativeMembers==members)))return;
        nativeMembers=members;machine=local;nativeHost=host;sessionEpoch=epoch;sessionSeen=verified;
        evaluate();
        emit(verified?"native_session":"session_lost",{{"origin",source}});
    }catch(...){fault();}
}
#ifdef M56_PRODUCTION
void automatic::deactivate(){
    std::lock_guard guard(gate);
    archive::numbered.start({});
    armed=false;eligibility=Eligibility{};ticks=TickProjection{};
    membersCurrent=seenRoster=sessionSeen=false;machine=targetId=peerId=UINT32_MAX;
    nativeTurn.reset();identity=controllers=date=commonTick=nullptr;
    localSession.clear();generation=memberGeneration=sessionEpoch=0;
    memberIds={UINT32_MAX,UINT32_MAX};memberTicks=J::object();
}
void automatic::configure(const J& cfg,const session::Frame& f){
    std::lock_guard guard(gate);
    automatic::deactivate();
    archive::numbered.start(cfg.at("test_run_id").get<std::string>());
    identity=cfg;targetId=cfg.at("c").get<Id>();peerId=cfg.at("b").get<Id>();
    nativeMembers=f.members;machine=f.local;nativeHost=f.host;sessionEpoch=f.epoch;
    sessionSeen=true;armed=true;
}
#endif
#ifdef M56_PRODUCTION
// Exchange starts AFTER ensure() has created the live source and progress
// files. Bind those first-run artifacts to the creating game, independently of
// the Exchange writer's PID. Never replace a prior round's marker.
static bool publishExchangeStart(const fs::path& marker,const J& run){
    FILETIME started{},ended{},kernel{},user{};
    if(!GetProcessTimes(GetCurrentProcess(),&started,&ended,&kernel,&user))return false;
    const auto born=(std::uint64_t(started.dwHighDateTime)<<32)|started.dwLowDateTime;
    const auto pid=GetCurrentProcessId();
    const auto bytes=J{{"pid",pid},{"started_filetime",born},{"run",run}}.dump();
    if(!born||bytes.size()>4096)return false;
    auto temp=marker;
    temp+=L"."+std::to_wstring(pid)+L"."+std::to_wstring(GetTickCount64())+L".pending";
    HANDLE handle=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(handle==INVALID_HANDLE_VALUE)return false;
    DWORD written{};
    const bool ok=WriteFile(handle,bytes.data(),static_cast<DWORD>(bytes.size()),&written,nullptr)&&
        written==bytes.size()&&FlushFileBuffers(handle);
    const bool closed=CloseHandle(handle)!=FALSE;
    if(ok&&closed&&MoveFileExW(temp.c_str(),marker.c_str(),MOVEFILE_WRITE_THROUGH))return true;
    DeleteFileW(temp.c_str());return false;
}
#endif
bool start(const fs::path& dir,bool peer) noexcept {
    try{
        std::lock_guard g(gate);
        auto file=dir/L"m56-run.json";
        if(target.load()||!fs::is_regular_file(file)||fs::file_size(file)>4096)return false;
        std::ifstream input(file,std::ios::binary);J cfg=J::parse(input);
        if(!cfg.is_object()||cfg.size()!=9||cfg.at("build")!=Build||cfg.at("protocol")!=1||
            cfg.at("role")!=(peer?"Peer":"Host"))return false;
        for(auto k:{"test_run_id","scenario_id","world_generation"})if(!plain(cfg.at(k)))return false;
        for(auto k:{"a","b","c"})if(!cfg.at(k).is_number_unsigned()||cfg.at(k)>=0xffffffffU)return false;
        if(cfg.at("a")==cfg.at("b")||cfg.at("a")==cfg.at("c")||cfg.at("b")==cfg.at("c"))return false;
        identity=cfg;
        auto path=dir/("m56-"+cfg.at("test_run_id").get<std::string>()+".jsonl");
#ifdef M56_PRODUCTION
        const bool unified=cfg.at("scenario_id")=="P0"&&fs::is_regular_file(dir/L"unified.json");
        auto marker=path;marker.replace_extension(L".owner-start.json");
        if(unified){
            if(fs::exists(marker))return false;
            for(auto suffix:{L".p0.in.json",L".p0.out.json",L".p0.tmp"}){
                auto other=path;other.replace_extension(suffix);
                if(fs::exists(other))return false;
            }
        }
#endif
        // Reject a prior run before opening either output. A broken capture
        // during this run must not disable the independent release channel.
        if(!ensure(path))return false;
#ifdef M56_PRODUCTION
        if(cfg.at("scenario_id")=="P0"){
            if(unified&&!publishExchangeStart(marker,cfg)){signalStop();return false;}
            controlPath=path;
            controlStop=CreateEventW(nullptr,TRUE,FALSE,nullptr);
            if(!controlStop||!(controlThread=CreateThread(nullptr,0,controlLoop,nullptr,0,nullptr))){
                signalStop();
                if(controlStop){CloseHandle(controlStop);controlStop=nullptr;}
                return false;
            }
        }
#endif
        localSession=std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64());
        targetId=identity.at("c").get<Id>();peerId=identity.at("b").get<Id>();armed=true;emit("startup",J::object());return true;
    }catch(...){signalStop();fault();return false;}
}
bool p0Round() noexcept {
    std::lock_guard guard(gate);
    return armed&&identity.contains("scenario_id")&&identity.at("scenario_id")=="P0";
}
bool captureHealthy() noexcept {
    auto s=target.load();return s&&!s->stop&&!s->unhealthy();
}
J p0Frame(const char** reason,bool releaseOnly){
    std::lock_guard guard(gate);
    auto missing=[&](const char* why)->J{if(reason)*reason=why;return nullptr;};
    if(!armed||!identity.contains("scenario_id")||identity.at("scenario_id")!="P0")return missing("local_frame_missing");
    if(eligibility.revoked())return missing("identity_revoked");
    (void)releaseOnly;
    if(!eligibility.active()||!sessionSeen||!membersCurrent)return missing("local_frame_missing");
    if(!nativeTurn)return missing("native_turn_missing");
    return {{"run",identity.at("test_run_id")},{"host",nativeHost},{"epoch",sessionEpoch},
        {"session",localSession},{"members",memberIds},{"ids",eligibility.bound.countries},{"turn",*nativeTurn}};
}
#ifdef M56_PRODUCTION
bool p0::advance(Ptr base,const p0::NativeStep& step,std::array<Id,11>& t) noexcept {
    std::lock_guard g(gate);
    if(!armed||!membersCurrent||!sessionSeen||!eligibility.active()||!nativeTurn||*nativeTurn!=t)return false;
    const auto& b=eligibility.bound;
    if(b.epoch!=sessionEpoch||b.generation!=generation||b.session!=localSession||b.host!=nativeHost||
        b.local!=machine||b.members!=memberIds)return false;
    const auto i=step.members[0]==memberIds[0]?0u:1u;
    if(step.members[i]!=memberIds[0]||step.members[1-i]!=memberIds[1])return false;
    std::array<Id,2> keys{};
    if(!roster(base,engine::Pointer(base+sdk::glob::g_CurrentGameState),b.countries,nullptr,&keys)||keys!=memberIds)return false;
    for(unsigned n=0;n<3;++n){
        const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,b.countries[n]);
        Id system{},founder{};
        if(!actor||!engine::Read(actor+sdk::ent::CCountry::starting_system,system)||
           !engine::Read(actor+sdk::ent::CCountry::founder_species_ref,founder)||
           system!=t[4+2*n]||founder!=t[5+2*n]||(n==2&&!authority::Actor(base,b.countries[n],actor)))return false;
    }
    t[0]=step.serial;t[2]=step.progress[i];t[3]=step.progress[1-i];t[10]=step.step;
    nativeTurn=t;
    return true;
}
#endif
bool capturing() noexcept {auto s=target.load();return s&&s->shared!=INVALID_HANDLE_VALUE&&!s->stop;}
void sample(std::uintptr_t base,const std::string& local,std::uint64_t epoch,const std::string& today) noexcept {
    if(!capturing()&&!p0Round())return;
    try{
        std::lock_guard g(gate);if(!armed)return;
        J actors=J::object();
        for(auto k:{"a","b","c"}){
            const auto id=identity.at(k).get<Id>();
            auto p=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,id);
            Id count{};
            if(!p||!engine::Read(p+0x361C,count)||count>256){actors=nullptr;break;}
            actors[k]=count?"human":"ai";
        }
        const bool world=epoch!=generation||(!local.empty()&&local!=localSession);
        const bool changed=world||actors!=controllers;
        if(!local.empty())localSession=local;
        if(!today.empty())date=today;
        if(!changed)return;
        controllers=actors;generation=epoch;
        // Never reuse a saved tick/roster across a change, even in preparation.
        membersCurrent=false;commonTick=nullptr;ticks.valid=false;
        evaluate();
        emit("controllers",J::object());
    }catch(...){fault();}
}
std::optional<Id> pairedRead(Ptr base,const std::string& local,std::uint64_t epoch,Id expectedLocal,std::array<Id,2> expectedMembers) noexcept {
    try{
        std::lock_guard g(gate);
        if(!armed||identity.at("role")!="Host"||
           !sessionSeen||!membersCurrent||localSession!=local||!eligibility.allows(scope()))return {};
        if(epoch&&(epoch!=sessionEpoch||expectedLocal!=machine||expectedMembers!=nativeMembers))return {};
        const auto ids=eligibility.bound.countries;
        std::array<Id,2> actual{};
        if(!roster(base,engine::Pointer(base+sdk::glob::g_CurrentGameState),ids,nullptr,&actual)
            ||actual!=memberIds||machine!=actual[0]){
            membersCurrent=false;commonTick=nullptr;evaluate();
            emit("read_revoked",{{"reason","roster_changed"}});
            return {};
        }
        return ids[2];
    }catch(...){fault();return {};}
}
void trace(const char* stage,const J& data) noexcept {
    if(!capturing()&&!p0Round())return;
    try{
        auto now=GetTickCount64();
        std::lock_guard g(gate);if(!armed)return;
        if(std::string_view(stage)=="stopped"||std::string_view(stage)=="observer_unavailable"){
            membersCurrent=false;commonTick=nullptr;
            const auto why=data.contains("reason")&&token(data.at("reason"))?data.at("reason").get<std::string>():std::string(stage);
            if(eligibility.revoke(why,generation,now))emit("qualification",J::object());
        }
        if(std::string_view(stage)=="observer_stats"){
            auto stats=data;stats["projected_records"]=projectedRecords;
            emit(stage,stats);return;
        }
        if(data.contains("country_id")&&data.at("country_id")!=identity.at("c"))return;
        emit(stage,data,nullptr,nullptr,data.contains("operation_id")&&token(data.at("operation_id"))?data.at("operation_id"):J(nullptr),now);
    }catch(...){fault();}
}
void observeRow(const J& row) noexcept {
    try{
        {
            std::lock_guard batch(admission);
            if(row.value("event","")=="tick"&&p0Round()){
                native(row);
            }else if(auto s=target.load();s&&!s->stop){native(row);raw(row);}
        }
#ifdef M56_PRODUCTION
        if(row.value("event","")=="tick")p0::boundary(reinterpret_cast<Ptr>(GetModuleHandleW(nullptr)));
#endif
    }catch(...){fault();}
}
// Capture both phases under one admission so sealing cannot split a pair.
// Any queue failure invalidates the window via Sink::gap.
void observePair(const J& before,const J& after) noexcept {
    try{
        std::lock_guard batch(admission);
        if(auto s=target.load();s&&!s->stop){
            native(before);raw(before);native(after);raw(after);
        }
    }catch(...){fault();}
}
void native(const J& row) noexcept {
    nativeFrom(reinterpret_cast<Ptr>(GetModuleHandleW(nullptr)),row);
}
void nativeFrom(Ptr base,const J& row) noexcept {
    if(!capturing()&&!p0Round())return;
    try{
        const auto now=GetTickCount64();
        const auto kind=row.value("event","");
        if(kind=="tick"){
            const auto hours=row.at("date").get<Id>();
            if(hours<0x029c55c0){fault();return;}
            if(identity.at("role")=="Peer"
#ifdef M56_PRODUCTION
                &&!automatic::enabled()
#endif
            ){
                // A Peer has no PlayerManager. Preserve its local run generation;
                // observer load/join/rebuild boundaries explicitly terminate the run.
                std::uint64_t localEpoch;
                {std::lock_guard g(gate);localEpoch=generation?generation:1;}
                sample(base,"",localEpoch,"");
            }
            std::lock_guard g(gate);date=hours;commonTick=nullptr;
            const bool prior=membersCurrent;
            membersCurrent=false;
            if(row.contains("player_ticks")&&row.at("player_ticks").is_array()&&row.at("player_ticks").size()==2){
                const std::array<Id,3> ids{identity.at("a").get<Id>(),identity.at("b").get<Id>(),identity.at("c").get<Id>()};
                std::set<Id> expected;std::map<Id,Id> actual;
                std::array<Id,2> keys{};
                for(auto& p:row.at("player_ticks"))actual.emplace(p.at("player").get<Id>(),p.at("tick").get<Id>());
                if(roster(base,engine::Pointer(base+sdk::glob::g_CurrentGameState),ids,&expected,&keys)&&actual.size()==2&&
                   actual.contains(keys[0])&&actual.contains(keys[1])){
                    if(!seenRoster||keys!=memberIds){
                        ++memberGeneration;
                    }
                    memberIds=keys;membersCurrent=seenRoster=true;
                    const Id a=actual.at(keys[0]),b=actual.at(keys[1]);
                    memberTicks={{"member_a",keys[0]},{"member_b",keys[1]},{"member_a_tick",a},{"member_b_tick",b}};
                    if(a==b&&a<=0x7fffffff&&row.at("common_tick")==a)commonTick=a;
                }
            }
            nativeTurn.reset();
            if(membersCurrent&&identity.at("scenario_id")=="P0"){
                J t=J::array({row.at("serial"),hours,memberTicks.at("member_a_tick"),memberTicks.at("member_b_tick")});
                for(auto key:{"a","b","c"}){
                    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,identity.at(key).get<Id>());
                    Id system{},founder{};
                    if(!actor||!engine::Read(actor+sdk::ent::CCountry::starting_system,system)||
                       !engine::Read(actor+sdk::ent::CCountry::founder_species_ref,founder)||
                       (system==UINT32_MAX&&founder==UINT32_MAX))break;
                    t.push_back(system);t.push_back(founder);
                }
                if(t.size()==10&&row.contains("step_after")){
                    t.push_back(row.at("step_after"));
                    nativeTurn=t.get<std::array<Id,11>>();
                }
            }
            if(prior&&!membersCurrent)++memberGeneration;
            // An omitted tick array is not evidence that a person changed
            // empires. Keep the original binding only if both directions of
            // the current engine roster still agree. No read or P0 frame is
            // allowed again until a complete new turn has been observed.
            bool missingOnly=false;
            if(!membersCurrent&&eligibility.active()&&identity.at("scenario_id")=="P0"&&
               (!row.contains("player_ticks")||row.at("player_ticks").is_null()||
                (row.at("player_ticks").is_array()&&row.at("player_ticks").size()<2))){
                std::array<Id,2> keys{};
                missingOnly=sessionSeen&&scope()==eligibility.bound&&
                    roster(base,engine::Pointer(base+sdk::glob::g_CurrentGameState),eligibility.bound.countries,nullptr,&keys)&&keys==memberIds;
            }
            if(!missingOnly)evaluate();
            if(ticks.observe(hours,membersCurrent,memberIds)){
                emit("tick",{{"simulation_hours",hours},{"sequence",row.at("serial")},{"member_change",prior!=membersCurrent},
                    {"step_before",row.value("step_before",0u)},{"step_after",row.value("step_after",0u)},
                    {"hours_before",row.value("hours_before",0u)},{"phase",row.value("phase","legacy")}},projectedTick(),nullptr,nullptr,now);
            }
            return;
        }
        std::lock_guard g(gate);
        if(kind=="command_category"){
            J d={{"event",kind},{"observed_stage",row.at("stage")},{"category",row.at("category")},{"origin",row.value("origin","vtable_only")}};
            for(auto k:{"army_id","design_id","army_retreat","army_count","design_stage_count","template_drift_observed","retreated","missing_in_action","return_date_hours","mia_type","scope_country","sequence","source","source_verified","ai_flag","current_serial_known","fleet_id","system_id","event_instance_id",
                        "event_definition","option_index","native_order_id","order_count","observed_system_id","history_option","reason"})
                if(row.contains(k))d[k]=row.at(k);
            if(emit("command_category",d,projectedTick(),nullptr,nullptr,row.value("capture_ms",now)))++projectedRecords;
            return;
        }
        // The producer applies the diagnostic budget before raw or shared enqueue.
        const bool diagnostic=yes(row,"diagnostic_only")||kind=="build_diagnostic"||!row.contains("country")||row.at("country")!=identity.at("c");
        if(!row.contains("country")&&kind!="build_diagnostic")return;
        J d={{"event",kind}};
        if(diagnostic){
            d["diagnostic_only"]=true;
            if(row.contains("country"))d["scope_country"]=row.at("country");
        }else d["country_id"]=row.at("country");
        if(row.contains("queue"))d["queue_id"]=row.at("queue");
        for(auto k:{"build_type","zone_id","district_id","previous_district_key","zone_slot_id","building_id","species_id","deposit_id","reason","starbase_id","design_id"})
            if(row.contains(k))d[k]=row.at(k);
        if(kind=="build_diagnostic"){
            if(row.contains("stage"))d["observed_stage"]=row.at("stage");
            if(emit(kind.c_str(),d,projectedTick(),nullptr,nullptr,now))++projectedRecords;
            return;
        }
        if(row.contains("valid"))d["native_valid"]=row.at("valid");
        if(row.contains("ai"))d["ai_flag"]=row.at("ai");
        if(row.contains("ai_country"))d["ai_country"]=row.at("ai_country");
        if(row.contains("colony"))d["colony_id"]=row.at("colony");
        if(row.contains("key")&&!token(row.at("key"))){
            d["reason"]="definition_key_not_projectable";
        }else if(row.contains("key")){
            d["build_key"]=row.at("key");
            if(row.value("build_type","district")=="district")d["district_key"]=row.at("key");
        }
        if(kind=="ai_drain"||kind=="ui_post"){
            d["origin"]=kind;d["source"]=row.at("source");
            d["source_verified"]=row.value("source_verified",false);
            d["current_serial_known"]=false; // before native transport allocates a sequence
        }
        J command=nullptr;
        if(kind=="execute"||kind=="validate"||kind=="receive"||kind=="broadcast"){
            auto serial=row.at("serial").get<Id>(),source=row.at("source").get<Id>();
            if(serial && serial!=0xffffffffU && source!=0xffffffffU){
                d["sequence"]=serial;d["source"]=source;d["current_serial_known"]=true;
                if(!diagnostic)command=true; // Format native identifiers on the writer only.
            }
        }
        if(kind=="execute"){
            for(auto k:{"before","after"}){
                const auto& snap=row.at(k);auto s=d;
                if(yes(snap,"valid")){
                    s["order_count"]=snap.at("items").size();if(snap.at("balances").contains("minerals"))s["amount_raw"]=snap.at("balances").at("minerals");
                    if(snap.at("balances").contains("alloys"))s["alloys_raw"]=snap.at("balances").at("alloys");
                    if(snap.contains("ship_id"))s["ship_id"]=snap.at("ship_id");
                    if(snap.contains("planet")&&snap.at("planet")!=UINT32_MAX)s["planet_id"]=snap.at("planet");
                    if(std::string_view(k)=="after"){
                        if(snap.contains("inserted_item_id"))s["queue_item_id"]=snap.at("inserted_item_id");
                        else if(!row.contains("build_type")&&row.at("before").at("items").empty()&&snap.at("items").size()==1)
                            s["queue_item_id"]=snap.at("items")[0].at("id"); // legacy district only
                        else s["reason"]="unique_insertion_unverified";
                    }
                }else s["reason"]=snap.at("reason");
                if(emit(k,s,projectedTick(),command,nullptr,snap.value("capture_ms",now)))++projectedRecords;
            }
        }else if(emit(kind.c_str(),d,projectedTick(),command,nullptr,now))++projectedRecords;
    }catch(...){fault();}
}
}

