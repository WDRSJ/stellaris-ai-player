#include "core/steam_pair.hpp"
#include "core/native_steam_connection.hpp"
#include "core/game_profile.hpp"
#include "core/p0_action_profiles.hpp"
#include "core/paired_archive.hpp"
#include "core/sp_strategy.hpp"
#include "core/m56_evidence.hpp"
#include "core/m56_roster.hpp"
#include "core/p0.hpp"
#include "core/authority.hpp"
#include <windows.h>
#include <shellapi.h>
#include <objbase.h>
#include <atomic>
#include <mutex>
#include <fstream>
#include <memory>
#include <system_error>
#include <deque>
#include <condition_variable>
#include <chrono>
#include <algorithm>
#include <cstring>

// Win64 flat Steamworks v002/v009. Reuse only the initialized client of
// the current game. Never initialize or pump the game's platform callbacks.
namespace m51::observer { void rearm() noexcept; }
namespace ai_player::m56::automatic {
namespace {
using U=std::uint64_t;
using Handle=void*;
constexpr int channel=0x53415031;
struct LobbyResult { U room; unsigned permissions; bool locked; unsigned result; };
struct GameInfo { U game;unsigned address;unsigned short gamePort,queryPort;U room; };
static_assert(sizeof(GameInfo)==24&&offsetof(GameInfo,room)==16);
std::atomic<U> entered{},enters{};
std::atomic_uint lastEnterResult{};
struct Callback {
    virtual void run(void* raw){
        const auto event=static_cast<LobbyResult*>(raw);
        if(!event)return;
        lastEnterResult=event->result;
        if(event->result==1){entered.store(event->room);++enters;}
    }
    virtual void runResult(void* raw,bool failed,U){if(!failed)run(raw);}
    virtual int size(){return sizeof(LobbyResult);}
    unsigned char flags{};
    int index{};
} callback;
static_assert(sizeof(Callback)==16&&sizeof(LobbyResult)==24);
struct alignas(8) Identity {unsigned char storage[136]{};};
struct MessageHead {const char* data;int bytes;unsigned connection;Identity sender;};
static_assert(offsetof(MessageHead,sender)==16);
struct Api {
    Handle (*user)(),(*match)(),(*net)(),(*utils)();
    Handle (*friends)(),(*server)(),(*serverNet)();
    int (*serverUser)(),(*clientUser)();
    bool (*playing)(Handle,U,GameInfo*),(*online)(Handle);
    U (*serverId)(Handle);
    const char* issue="not_attempted";
    unsigned (*app)(Handle);
    U (*id)(Handle),(*owner)(Handle,U),(*member)(Handle,U,int),(*sender)(const Identity*);
    int (*count)(Handle,U),(*receive)(Handle,int,MessageHead**,int),(*send)(Handle,const Identity*,const void*,unsigned,int,int);
    void (*set)(Identity*,U),(*release)(MessageHead*),(*subscribe)(Callback*,int),(*unsub)(Callback*);
    void (*mark)(Handle,U,const char*,const char*);
    const char* (*read)(Handle,U,U,const char*);
    bool load(){
        auto lib=GetModuleHandleW(L"steam_api64.dll");
        if(!lib){issue="steam_api64_absent";return false;}
#define BIND(slot,name) if(!(slot=reinterpret_cast<decltype(slot)>(GetProcAddress(lib,"SteamAPI_" #name)))){issue="missing_" #name;return false;}
        BIND(clientUser,GetHSteamUser);
        if(clientUser()<=0){issue="steam_client_not_initialized";return false;}
        BIND(user,SteamUser_v021);BIND(match,SteamMatchmaking_v009);
        BIND(net,SteamNetworkingMessages_SteamAPI_v002);BIND(utils,SteamUtils_v010);
        BIND(app,ISteamUtils_GetAppID);BIND(id,ISteamUser_GetSteamID);BIND(online,ISteamUser_BLoggedOn);
        BIND(owner,ISteamMatchmaking_GetLobbyOwner);BIND(member,ISteamMatchmaking_GetLobbyMemberByIndex);
        BIND(count,ISteamMatchmaking_GetNumLobbyMembers);
        BIND(mark,ISteamMatchmaking_SetLobbyMemberData);BIND(read,ISteamMatchmaking_GetLobbyMemberData);
        BIND(sender,SteamNetworkingIdentity_GetSteamID64);BIND(set,SteamNetworkingIdentity_SetSteamID64);
        BIND(receive,ISteamNetworkingMessages_ReceiveMessagesOnChannel);BIND(send,ISteamNetworkingMessages_SendMessageToUser);
        BIND(release,SteamNetworkingMessage_t_Release);BIND(subscribe,RegisterCallback);BIND(unsub,UnregisterCallback);
#undef BIND
        friends=reinterpret_cast<decltype(friends)>(GetProcAddress(lib,"SteamAPI_SteamFriends_v017"));
        playing=reinterpret_cast<decltype(playing)>(GetProcAddress(lib,"SteamAPI_ISteamFriends_GetFriendGamePlayed"));
        serverUser=reinterpret_cast<decltype(serverUser)>(GetProcAddress(lib,"SteamGameServer_GetHSteamUser"));
        server=reinterpret_cast<decltype(server)>(GetProcAddress(lib,"SteamAPI_SteamGameServer_v014"));
        serverNet=reinterpret_cast<decltype(serverNet)>(GetProcAddress(lib,"SteamAPI_SteamGameServerNetworkingMessages_SteamAPI_v002"));
        serverId=reinterpret_cast<decltype(serverId)>(GetProcAddress(lib,"SteamAPI_ISteamGameServer_GetSteamID"));
        if(!utils()||!user()||!match()){issue="steam_interfaces_unavailable";return false;}
        if(app(utils())!=281990){issue="steam_app_mismatch";return false;}
        subscribe(&callback,504);issue=nullptr;return true;
    }
} api{};
std::mutex mutex;
std::atomic_bool running{};
bool registered{},buildHook{},techHook{},bound{};
session::Frame frame;
Id selected=UINT32_MAX;
U lobby{},remote{},due{},sent{},received{},lastSend{},lastSave{},lastMark{},retryApi{};
bool peerEcho{},nativeRoute{};
U routeServer{};
const char* routeName(){return nativeRoute?"native_steam_server":lobby?"steam_lobby":"none";}
U localUser{},lastHello{},helloSent{},helloReceived{},transportEpoch{};
std::string transportBoot;
bool helloFresh(U now){
    return lastHello&&now>=lastHello&&now-lastHello<p0::transport_lease_ms();
}
const char* lostQualification{};
U lastReceive{},maxReceiveGap{},firstExchange{},sendErrors{},badEnvelopes{};
U lastBeat{},lastEnvelopeBeat{},duplicateBeats{},nextArchive{};
std::array<Id,3> boundActors{};
U lastDistinctBeat{},gapSince{},latestResume{},interruptions{},reconnections{};
const char* gapReason{};
int lastSendResult{};
J telemetry(){
    const auto now=GetTickCount64();
    return {{"clock","GetTickCount64"},{"sent",sent},{"received",received},{"send_errors",sendErrors},
        {"hellos_sent",helloSent},{"hellos_received",helloReceived},
        {"last_hello_age_ms",lastHello?J(now-lastHello):J(nullptr)},
        {"last_send_result",lastSendResult},{"rejected",badEnvelopes},{"first_exchange_ms",firstExchange},
        {"last_received_ms",lastReceive},{"last_received_age_ms",lastReceive?J(now-lastReceive):J(nullptr)},
        {"max_received_gap_ms",maxReceiveGap},{"highest_incoming_beat",lastEnvelopeBeat},
        {"stale_or_duplicate_beats",duplicateBeats},{"last_output_beat",lastBeat},
        {"last_distinct_beat_ms",lastDistinctBeat},{"interrupted",gapSince!=0},
        {"fresh_transport_beat",lastDistinctBeat&&!gapSince&&now-lastDistinctBeat<p0::transport_lease_ms()},
        {"interruption_ms",gapSince},{"interruption_reason",gapReason?J(gapReason):J(nullptr)},
        {"interruptions",interruptions},{"reconnections",reconnections},{"last_reconnected_ms",latestResume},
        {"meaning","transport_only_not_native_echo"}};
}
void receivedPacket(){
    const auto now=GetTickCount64();
    if(!firstExchange)firstExchange=now;
    if(lastReceive)maxReceiveGap=(std::max)(maxReceiveGap,now-lastReceive);
    lastReceive=now;++received;
}
std::atomic_bool checkpointDue{},legacyWatch{};
std::atomic<unsigned> syncSignals{};
std::atomic<U> firstSignal{},watchStart{},firstReport{};
std::atomic_bool watchFailed{};
std::filesystem::path oosFolder;
bool oosStored{},suspended{};
J firstLocalRandomDelta;
U timeOf(FILETIME t){return (static_cast<U>(t.dwHighDateTime)<<32)|t.dwLowDateTime;}
U utcNow(){FILETIME t{};GetSystemTimeAsFileTime(&t);return timeOf(t);}
void markSignal(unsigned bit) noexcept{
    U zero=0;
    firstSignal.compare_exchange_strong(zero,GetTickCount64());
    syncSignals.fetch_or(bit);
}
J syncStatus(){
    const auto signal=syncSignals.load();
    return {{"write_blocked",signal!=0},{"native_oos_command",(signal&1u)!=0},
        {"new_report_directory",(signal&2u)!=0},{"peer_alert",(signal&4u)!=0},
        {"first_observed_ms",firstSignal.load()},{"first_report_created_filetime",firstReport.load()},
        {"directory_watch_failed",watchFailed.load()},{"native_report_content_verified",false}};
}
std::string nonce,partner,run;
U nextDiscovery{},visibleLobby{},visibleUser{},lastStatus{},discoverySerial{},lastVisibleIdentity{};
J discoveryState;
// One native server can be assigned a different ID while it starts. Track
// the continuous observation separately from the identity generation. These
// timestamps are measurements, never lease or authorization inputs.
struct LocalHost {
    U first{},ready{},confirmed{},room{};
    void observe(U now,bool local,bool starting,U current){
        if(!local||(room&&room!=current)||(ready&&starting))*this={};
        if(!local)return;
        if(!first)first=now;
        if(!starting&&!ready)ready=now;
        if(current&&!confirmed){confirmed=now;room=current;}
    }
} localHost;
void forgetDiscovery(){
    // Returning to the menu can retain Steam's last successful LobbyEnter
    // and friend presence. A later CSession must not inherit that observation.
    entered=0;lastEnterResult=0;
    if(lastVisibleIdentity)++discoverySerial;
    nextDiscovery=visibleLobby=visibleUser=lastStatus=lastVisibleIdentity=due=0;
    localHost={};discoveryState=nullptr;
}
// 4.6.2: 0x2e86c5 reads the active manager from [app+440]+18.
// 0x1c0c42b selects Steam (1) or Nakama (3). The Steam implementation's
// 0x1e59910 loads AppID/local ID, 0x1e59a60 publishes the server to
// its room and 0x1e599d0 calls LeaveLobby. Copy values only; no game
// pointer survives this read or reaches a report.
struct Backend {
    const char* name{"unverified"};
    U user{},room{},server{};
    bool hosting{},starting{};
};
bool hintAllowed(const Backend& game,U me,bool nativeSession){
    // A verified Steam context with an empty room is meaningful during both
    // startup and departure. Neither a delayed callback nor cached presence
    // can override that explicit absence or a different local account.
    return me&&nativeSession&&std::string_view(game.name)=="unverified"&&
           !game.room&&!game.hosting&&!game.starting&&(!game.user||game.user==me);
}
bool observeHost(U now,const Backend& game,U server,U room,bool owner,const J& native,J& info){
    const bool local=std::string_view(game.name)=="Steam"&&game.hosting&&
        (room?owner:bool(server))&&info.value("game_user_matches_steam",false)&&
        info.contains("signed_in")&&info.at("signed_in")==true&&
        native.value("observed",false)&&native.value("local_member",false)&&
        native.value("role","")=="Host";
    localHost.observe(now,local,game.starting,room);
    info["local_host_verified"]=local;
    info["host_stage"]=!local?"unconfirmed":room?"matchmaking_lobby":
        game.starting?"native_server_starting":"awaiting_matchmaking_lobby";
    info["local_host_first_ms"]=localHost.first?J(localHost.first):J(nullptr);
    info["native_server_ready_ms"]=localHost.ready?J(localHost.ready):J(nullptr);
    info["host_lobby_first_ms"]=localHost.confirmed?J(localHost.confirmed):J(nullptr);
    return local;
}
Backend backend(std::uintptr_t image) noexcept {
    static_assert(sdk::kExeTimestamp==0x6B12A621);
    using engine::Pointer;
    if(!image)return {};
    auto app=Pointer(image+0x339af40);
    auto mgr=app?Pointer(app+0x440):0;
    auto mm=mgr?Pointer(mgr+0x18):0;
    Id mode{},impl{},appId{};
    if(!mm||!engine::Read(mgr+0x10,mode)||!engine::Read(mm+8,impl)||mode!=impl)return {};
    const auto vt=Pointer(mm);
    if(mode==3&&vt==image+0x2799850)return {"Nakama"};
    if(mode!=1||vt!=image+0x2799b78||Pointer(vt+0x18)!=image+0x1e59a60||
       Pointer(vt+0x10)!=image+0x1e599d0||!engine::Read(mm+0x2c8,appId)||appId!=281990)return {};
    Backend out{"Steam"};
    unsigned char hosting{},starting{};
    if(!engine::Read(mm+0x1f8,out.user)||!engine::Read(mm+0x230,out.room)||
       !engine::Read(mm+0x238,out.server)||!engine::Read(mm+0x319,hosting)||
       !engine::Read(mm+0x31a,starting)||hosting>1||starting>1||Pointer(mm)!=vt||
       Pointer(mgr+0x18)!=mm||Pointer(app+0x440)!=mgr||Pointer(image+0x339af40)!=app)return {};
    if(((out.room>>52)&15u)!=8||!(out.room&(U{1}<<50)))out.room=0;
    if(((out.server>>52)&15u)!=3&&((out.server>>52)&15u)!=4)out.server=0;
    out.hosting=hosting!=0;out.starting=starting!=0;
    return out;
}
const char* reason="awaiting_native_session";
void interrupted(const char* why){
    reason=why;
    if(!bound){peerEcho=false;lastHello=0;return;}
    if(gapSince)return;
    gapSince=GetTickCount64();gapReason=why;++interruptions;
    p0::transport_gap();
    checkpointDue=true;
}
std::filesystem::path folder;
constexpr const char* key="StellarisAIPlayer_P0";
std::string fresh(){
    GUID value{};
    if(FAILED(CoCreateGuid(&value)))return {};
    std::string result;
    for(auto c:std::array<unsigned,4>{value.Data1,unsigned(value.Data2)<<16|value.Data3,
        unsigned(value.Data4[0])<<24|unsigned(value.Data4[1])<<16|unsigned(value.Data4[2])<<8|value.Data4[3],
        unsigned(value.Data4[4])<<24|unsigned(value.Data4[5])<<16|unsigned(value.Data4[6])<<8|value.Data4[7]}){
        for(int i=28;i>=0;i-=4)result+="0123456789abcdef"[(c>>i)&15];
    }
    return result;
}
std::optional<std::array<Id,3>> rosterFor(std::uintptr_t base,Id c,const session::Frame& f){
    if(!f.identified()||c==UINT32_MAX)return {};
    const auto world=engine::Pointer(base+sdk::glob::g_CurrentGameState);
    Id n{};
    if(!world||!engine::Read(world+0x24,n)||n!=2)return {};
    auto rows=engine::Pointer(world+0x18);if(!rows)return {};
    std::array<Id,3> ids{UINT32_MAX,UINT32_MAX,c};
    for(Id i=0;i<2;++i){
        const auto at=rows+i*0x68;
        Id machine{},actor{};
        if(!engine::Read(at+sdk::ent::CHuman::machine,machine)||!engine::Read(at+0x5c,actor))return {};
        ids[(machine==f.local)==f.host?0:1]=actor;
    }
    std::array<Id,2> keys{};
    auto empire=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,c);
    if(!authority::Actor(base,c,empire)||!roster(base,world,ids,nullptr,&keys)||keys[f.host?0:1]!=f.local)return {};
    std::sort(keys.begin(),keys.end());if(keys!=f.members||session::current()!=f)return {};
    return ids;
}
J view(){
    const auto now=GetTickCount64();
    const bool matched=bound?lastDistinctBeat&&now-lastDistinctBeat<p0::transport_lease_ms():helloFresh(now);
    return {{"enabled",running.load()},{"pairing_route",routeName()},{"transport","SteamNetworkingMessages002"},{"steam_ready",registered},
        {"state",reason},{"role",frame.identified()?frame.host?"Host":"Peer":"unidentified"},
        {"local_host_verified",localHost.first!=0},
        {"lobby_observed",visibleLobby!=0},{"local_discovery",discoveryState},
        {"peer_matched",peerEcho&&matched&&!gapSince},{"target_prepared",bound},
        {"native_epoch",frame.epoch},{"binding_run",bound?J(run):J(nullptr)},
        {"country_id",selected==UINT32_MAX?J(nullptr):J(selected)},{"sent",sent},{"received",received},
        {"automatic_takeover",false},{"target_disqualified",lostQualification!=nullptr},
        {"target_reason",lostQualification?J(lostQualification):J(nullptr)},{"runtime_verified",false},{"synchronization",syncStatus()},{"link",telemetry()}};
}
// Two independent products: replaceable local status, and an immutable,
// versioned pair of Execute-return proofs. Neither is Exchange segment delivery.
struct Save {
    std::string name;J doc;bool immutable;std::shared_ptr<const std::string> incoming{};
    unsigned retries{};U retryAt{};
};
std::mutex disk;
std::condition_variable wake;
std::deque<Save> updates;
bool stopping{};
HANDLE writer{};
std::atomic_uint failures{},oversizedReports{},writeRetries{};
std::atomic_uint duplicateSaves{},immutableConflicts{};
unsigned recorded{};
struct Receipt {
    J proof;bool saved{},remoteSaved{},confirmed{};
    J expected;
    archive::Transfer transfer;
    archive::Transfer projection;
    unsigned tail{};
    bool windowSaved{},windowComplete{},reportPending{},reportSaved{};
    std::size_t rowCount{};
    bool diagnosticOmission{},saveFailed{},fileConflict{};
    bool tailClosedWithoutWitness{};
    U retryAfter{};
    // Only these two local originals cannot be regenerated. The next Hold
    // replaces the native snapshot and closing the numbered window consumes it.
    std::unique_ptr<Save> releaseRetry,windowRetry;
    bool delivered() const {
        return !fileConflict&&!diagnosticOmission&&saved&&confirmed&&windowSaved&&windowComplete&&transfer.sealed&&!transfer.conflict&&
            projection.sealed&&!projection.conflict;
    }
    const char* stage() const{
        if(fileConflict)return "immutable_archive_conflict";
        if(transfer.conflict||projection.conflict)return "peer_archive_conflict";
        if(saveFailed&&(!delivered()||!reportSaved))return "archive_write_failed";
        if(diagnosticOmission)return "diagnostic_rows_omitted";
        if(!saved)return "release_confirmed_local_save_pending";
        if(!remoteSaved)return "local_saved_peer_receipt_missing";
        if(!confirmed)return "peer_receipt_save_pending";
        if(!transfer.sealed)return "peer_release_transfer_pending";
        if(tailClosedWithoutWitness)return "released_tail_not_witnessed";
        if(!tail)return "released_common_tail_missing";
        if(!windowComplete)return "local_projection_incomplete";
        if(!windowSaved)return "local_projection_save_pending";
        if(!projection.sealed)return "peer_projection_transfer_pending";
        return reportSaved?"numbered_delivery_sealed":"delivery_report_save_pending";
    }
    J delivery() const{
        return {{"delivery_scope","steam_numbered_projection"},{"sealed_delivery",delivered()&&reportSaved},
                {"stage",stage()},{"diagnostic_rows_omitted",diagnosticOmission},{"prior_write_failure",saveFailed},
                {"report_saved",reportSaved},{"tail_turn",tail},{"local_rows",rowCount},
                {"tail_closed_without_witness",tailClosedWithoutWitness},
                {"local_window_complete",windowComplete},{"local_window_saved",windowSaved},
                {"peer_window",projection.report(true)}};
    }
};
std::deque<Receipt> receipts; // disk protects saves and durable receipts
// The wire advertises four proofs per beacon, rotating over a larger queue.
// Evict acknowledged versions first. A saturated unsealed queue is disclosed
// explicitly; the immutable on-disk proof is never deleted or counted sealed.
constexpr std::size_t MaxPendingVersions=8;
std::size_t nextReceipt{},nextStream{};
unsigned evictedPending{},lastEvicted{};
J progress(){
    J summaries=J::array();
    for(const auto& r:receipts){
        summaries.push_back({{"version",r.proof.at("version")},{"stage",r.stage()},
            {"control_released",true},{"control_saved",r.saved},{"peer_receipt_archived",r.confirmed},
            {"release_retry_pending",bool(r.releaseRetry)},{"window_retry_pending",bool(r.windowRetry)},
            {"tail_turn",r.tail},{"sealed_delivery",r.delivered()&&r.reportSaved},
            {"release_bytes",r.transfer.size},{"release_offset",r.transfer.offset},
            {"projection_bytes",r.projection.size},{"projection_offset",r.projection.offset}});
    }
    return {{"versions",std::move(summaries)},{"pending_evicted",evictedPending},
            {"last_evicted_version",lastEvicted},{"continuation_scope","same_native_epoch_and_partner"}};
}
// With 32 paired order receipts and 256 journal rows the former 512 KiB
// limit could discard the *entire* handback. Keep the complete bounded ring
// (32 x both <=40K frames + effects) on disk, never in the control envelope.
// If a future schema exceeds even this budget, preserve the control witness
// and disclose the diagnostic omission both in the file and in live status.
std::string serializeEvidence(const J& doc,bool& shortened){
    constexpr std::size_t maxBytes=archive::Limit;
    auto data=doc.dump();
    if(data.size()<=maxBytes)return data;
    shortened=true;
    ++oversizedReports;
    J reduced=J::object();
    for(auto& [key,value]:doc.items()){
        if(key=="window"){
            reduced["omitted_rows"]["window"]=value.at("rows").size();
            reduced["window"]={{"complete",false},{"tail_turn",value.at("tail_turn")},
                               {"offered",value.at("offered")},{"gaps",value.at("offered")},{"rows",J::array()}};
        }else if(key=="orders"||key=="journal"){
            reduced["omitted_rows"][key]=value.size();
        }else reduced[key]=value;
    }
    reduced["evidence_error"]="diagnostic_rows_exceed_limit";
    reduced["original_bytes"]=data.size();
    data=reduced.dump();
    if(data.size()>maxBytes)return {};
    return data;
}
// Retrying an ambiguous immutable publish may find the exact same file. A
// matching name, byte count or timestamp alone is never a receipt.
bool samePublished(const std::filesystem::path& path,const std::string& data,bool& conflict){
    HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL|FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    if(file==INVALID_HANDLE_VALUE)return false;
    struct Close {HANDLE file;~Close(){CloseHandle(file);}} close{file};
    BY_HANDLE_FILE_INFORMATION info{};
    if(!GetFileInformationByHandle(file,&info))return false;
    if((info.dwFileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY))||
       info.nFileSizeHigh||info.nFileSizeLow!=data.size()){conflict=true;return false;}
    std::array<char,16384> buffer;
    for(std::size_t at=0;at<data.size();){
        auto count=static_cast<DWORD>((std::min)(buffer.size(),data.size()-at));
        DWORD n{};
        if(!ReadFile(file,buffer.data(),count,&n,nullptr)||n!=count)return false;
        if(std::memcmp(buffer.data(),data.data()+at,n)){conflict=true;return false;}
        at+=n;
    }
    ++duplicateSaves;return true;
}
bool persist(const Save& item,const std::string& data,bool& conflict){
    auto directory=item.name.starts_with("solo-")?folder.parent_path()/L"local-m56":folder;
    auto path=directory/item.name;
    for(auto p:{directory.parent_path().parent_path(),directory.parent_path(),directory}){
        if(p!=directory.parent_path().parent_path()){
            // A transient directory failure is an I/O retry, not evidence
            // that a validated remote projection conflicts with its receipt.
            std::error_code error;
            std::filesystem::create_directory(p,error);
            if(error)return false;
        }
        const auto attrs=GetFileAttributesW(p.c_str());
        if(attrs==INVALID_FILE_ATTRIBUTES||!(attrs&FILE_ATTRIBUTE_DIRECTORY)||(attrs&FILE_ATTRIBUTE_REPARSE_POINT))return false;
    }
    const auto suffix=fresh();
    if(data.empty()||suffix.empty())return false;
    auto tmp=directory/("pending-"+suffix+".tmp");
    HANDLE h=CreateFileW(tmp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(h==INVALID_HANDLE_VALUE)return false;
    DWORD n{};
    bool ok=WriteFile(h,data.data(),static_cast<DWORD>(data.size()),&n,nullptr)&&n==data.size()&&
        (!item.immutable||FlushFileBuffers(h));
    if(!CloseHandle(h))ok=false;
    if(ok&&item.immutable){
        if(MoveFileExW(tmp.c_str(),path.c_str(),MOVEFILE_WRITE_THROUGH))return true;
        DeleteFileW(tmp.c_str());
        return samePublished(path,data,conflict);
    }
    if(ok)ok=commitSnapshot(tmp,path);
    if(!ok)DeleteFileW(tmp.c_str());
    return ok;
}
// Watch only immediate directory creation times, never open or alter native
// reports. A new folder is a conservative pause signal, not OOS attribution.
void inspectReports(){
    const U start=watchStart.load();
    if(!start||oosFolder.empty()||firstReport.load())return;
    const auto attributes=GetFileAttributesW(oosFolder.c_str());
    if(attributes==INVALID_FILE_ATTRIBUTES){
        const DWORD error=GetLastError();
        watchFailed=error!=ERROR_FILE_NOT_FOUND&&error!=ERROR_PATH_NOT_FOUND;return;
    }
    if((attributes&FILE_ATTRIBUTE_REPARSE_POINT)||!(attributes&FILE_ATTRIBUTE_DIRECTORY)){watchFailed=true;return;}
    WIN32_FIND_DATAW item{};
    const auto it=FindFirstFileW((oosFolder/L"*").c_str(),&item);
    if(it==INVALID_HANDLE_VALUE){watchFailed=GetLastError()!=ERROR_FILE_NOT_FOUND;return;}
    U first=0;
    do{
        if(item.cFileName[0]==L'.'||(item.dwFileAttributes&FILE_ATTRIBUTE_REPARSE_POINT)||
           !(item.dwFileAttributes&FILE_ATTRIBUTE_DIRECTORY))continue;
        auto t=timeOf(item.ftCreationTime);
        if(t>start&&(!first||t<first))first=t;
    }while(FindNextFileW(it,&item));
    watchFailed=GetLastError()!=ERROR_NO_MORE_FILES;FindClose(it);
    if(first){
        std::lock_guard l(disk);
        if(start==watchStart.load()){firstReport=first;markSignal(2);}
    }
}
// Advisory only. Neither the DLL nor an L0 listener can infer the host's
// goal state. Keep shell calls off the render, simulator and pipe threads.
constexpr U reminderAfter=90000;
std::atomic<U> foregroundAt{},noticeShown{},noticeFailed{};
struct SoloNotice {
    NOTIFYICONDATAW icon{};
    U attempt{},shownFor{};
    void clear() noexcept {
        if(icon.hWnd)Shell_NotifyIconW(NIM_DELETE,&icon);
        icon={};shownFor=0;
    }
    ~SoloNotice(){clear();}
    static BOOL CALLBACK window(HWND h,LPARAM arg){
        DWORD id{};
        GetWindowThreadProcessId(h,&id);
        if(id!=GetCurrentProcessId()||!IsWindowVisible(h)||GetWindow(h,GW_OWNER))return TRUE;
        *reinterpret_cast<HWND*>(arg)=h;
        return FALSE;
    }
    void sample() noexcept {
        const auto at=foregroundAt.load(),now=GetTickCount64();
        if(!at||!solo::active()||now<at+reminderAfter||shownFor!=at){
            if(icon.hWnd)clear();
            if(!at||!solo::active()||now<at+reminderAfter||now<attempt+15000)return;
        }else return;
        attempt=now;
        HWND h{};
        EnumWindows(window,reinterpret_cast<LPARAM>(&h));
        if(!h||!solo::active()||foregroundAt.load()!=at)return;
        icon.cbSize=sizeof(icon);icon.hWnd=h;icon.uID=0x5341;
        icon.uFlags=NIF_ICON|NIF_INFO|NIF_TIP;
        icon.hIcon=LoadIconW(nullptr,MAKEINTRESOURCEW(32515));
        icon.dwInfoFlags=NIIF_WARNING|NIIF_NOSOUND;
        wcscpy_s(icon.szInfoTitle,L"Stellaris AI Player");
        wcscpy_s(icon.szTip,L"AI 帝国仍在接管中。请检查 DSH 目标，恢复目标或明确交还。");
        wcscpy_s(icon.szInfo,L"单人接管仍在。90 秒未见新的工具操作。请检查 DSH 目标，如已暂停，可恢复目标或发送“停止经营，立即交还给原生 AI”。");
        if(Shell_NotifyIconW(NIM_ADD,&icon)){
            shownFor=at;noticeShown=now;
        }else{icon={};noticeFailed=now;}
    }
};
DWORD WINAPI worker(void*){
    SoloNotice notice;
    U nextCheck{};
    for(;;){
        if(GetTickCount64()>=nextCheck){
            notice.sample();
            try{inspectReports();}catch(...){watchFailed=true;}
            nextCheck=GetTickCount64()+600;
        }
        Save item;
        {
            std::unique_lock l(disk);
            wake.wait_for(l,std::chrono::milliseconds(600),[]{return stopping||!updates.empty();});
            if(updates.empty()){if(stopping)return 0;continue;}
            const auto now=GetTickCount64();
            auto next=std::find_if(updates.begin(),updates.end(),[&](const auto& s){return s.retryAt<=now;});
            if(next==updates.end()){
                if(stopping)next=updates.begin();
                else {wake.wait_for(l,std::chrono::milliseconds(120));continue;}
            }
            item=std::move(*next);updates.erase(next);
        }
        try{
            std::string data;bool shortened=false,conflict=false;
            if(item.incoming){
                auto packet=J::parse(*item.incoming,[](int depth,J::parse_event_t,J&){if(depth>32)throw 1;return true;},false);
                if(packet.is_discarded()||!archive::corroborates(item.doc,packet))throw 1;
                shortened=packet.contains("omitted_rows")||packet.contains("evidence_error");
            }else data=serializeEvidence(item.doc,shortened);
            bool ok=false;
            for(unsigned attempt=0;attempt<4;++attempt){
                if(persist(item,item.incoming?*item.incoming:data,conflict)){ok=true;break;}
                if(conflict){++immutableConflicts;break;}
                if(attempt<3)Sleep(10u<<attempt);
            }
            // The worker may lose a file-replacement race with a live reader.
            // Keep immutable records through extended sharing violations without
            // sleeping in the control path or occupying the entire queue.
            if(!ok&&!conflict&&item.immutable&&item.retries<32){
                std::lock_guard l(disk);
                if(!stopping&&updates.size()<15){
                    item.retryAt=GetTickCount64()+(200ULL<<(std::min)(item.retries,4u));
                    ++item.retries;++writeRetries;updates.push_back(std::move(item));continue;
                }
            }
            if(!ok)++failures;
            if(item.immutable&&item.doc.contains("receipt")){
                std::lock_guard l(disk);
                for(auto& r:receipts)if(r.proof==item.doc.at("receipt")){
                    if(shortened)r.diagnosticOmission=true;
                    if(!ok){r.saveFailed=true;r.retryAfter=GetTickCount64()+2000;}
                    if(conflict)r.fileConflict=true;
                    if(!ok&&!conflict&&!stopping&&!item.incoming&&!data.empty()&&
                       item.doc.contains("origin")&&!r.fileConflict){
                        // A full writer queue or exhausted fast retries must not
                        // permanently strand the same-session Peer. Retain the
                        // exact document (including clock and rows), bounded by
                        // the live receipt ring, until the next disk retry.
                        auto& slot=item.doc.contains("window")?r.windowRetry:r.releaseRetry;
                        item.retryAt=GetTickCount64()+5000;
                        slot=std::make_unique<Save>(std::move(item));
                        break;
                    }
                    if(item.incoming){
                        auto& t=item.doc.contains("tail_turn")?r.projection:r.transfer;
                        if(conflict)t.conflict=true;
                        t.pending=false;t.sealed=t.ack=ok;
                    }else if(item.doc.contains("delivery_report")){
                        r.reportPending=false;r.reportSaved=ok;
                    }else if(item.doc.contains("window")){
                        r.windowSaved=ok;
                        if(shortened)r.windowComplete=false;
                        if(ok&&r.windowComplete&&item.doc.at("origin")=="Peer")r.projection.load(std::move(data));
                    }else if(item.doc.at("peer_receipt_received")==true){
                        r.confirmed=r.remoteSaved=ok;
                    }else if(ok){
                        r.saved=true;
                        if(item.doc.at("origin")=="Peer")r.transfer.load(std::move(data));
                    }
                }
            }
        }catch(...){
            ++failures;
            if(item.incoming){
                std::lock_guard l(disk);
                for(auto& r:receipts)for(auto t:{&r.transfer,&r.projection})
                    if(t->bytes==item.incoming){t->pending=false;t->conflict=true;}
            }else if(item.immutable&&item.doc.contains("receipt")){
                std::lock_guard l(disk);
                for(auto& r:receipts)if(r.proof==item.doc.at("receipt")){
                    r.saveFailed=true;r.reportPending=false;
                }
            }
        }
    }
}
bool enqueue(std::string name,J info,bool durable){
    // Called with disk held. Coalesce only replaceable summaries. Durable
    // results take priority and are never overwritten by later control cycles.
    if(!writer||stopping){++failures;return false;}
    if(!durable)for(auto& item:updates)if(item.name==name){item.doc=std::move(info);return true;}
    if(updates.size()>=16){
        auto it=std::find_if(updates.begin(),updates.end(),[](const Save& s){return !s.immutable;});
        if(!durable||it==updates.end()){++failures;return false;}
        updates.erase(it);
    }
    Save item{std::move(name),std::move(info),durable};
    if(durable)updates.push_front(std::move(item));else updates.push_back(std::move(item));
    wake.notify_one();
    return true;
}
// Preserve one release record per binding. Never infer release from teardown,
// a reset, a lost writer, an empty queue, or the first observed native call.
struct SoloHistory {
    std::string name;
    J record;
    std::shared_ptr<const solo::Binding> owner;
    U last{};
    void publish(const char* end=nullptr){
        if(!owner)return;
        const auto now=GetTickCount64();
        record["last_sample_ms"]=now;
        record["last_sample_utc_filetime"]=utcNow();
        const auto at=foregroundAt.load();
        if(at){
            record["last_foreground_tool_ms"]=at;
            record["notice_requested_ms"]=noticeShown.load();
            record["notice_failed_ms"]=noticeFailed.load();
            record["host_goal_state"]="unknown";
        }
        if(end||yes(record,"release_confirmed"))foregroundAt=0;
        if(yes(record,"release_confirmed")){
            const auto calls=owner->resumed->returns.load();
            record["native_daily_returns_after_release"]=calls;
            record["first_native_return_ms"]=owner->resumed->firstReturnMs.load();
            record["native_schedule_resumed"]=calls!=0;
        }
        if(end){record["observation_closed"]=true;record["close_reason"]=end;}
        if(enqueue(name+"-report.json",record,false))last=now;
        if(end){owner.reset();record=nullptr;name.clear();}
    }
} single;
std::string prefix(){return run+(frame.host?"-Host":"-Peer");}
J compact(const J& p){
    J result=J::object();
    for(auto k:{"build","run","host","epoch","members","ids","boot","beat","echo","echo_beat",
                "version","hold","release","mask","boundary","seal","site_choices","action_profiles"})result[k]=p.at(k);
    return result;
}
bool pairedProof(const J& snap){
    if(!yes(snap,"release_confirmed"))return false;
    const auto& a=snap.at("local");const auto& b=snap.at("remote");
    if(!a.is_object()||!b.is_object()||a.at("host")!=frame.host||b.at("host")!=!frame.host||
       a.at("build")!=Build||a.at("run")!=run||a.at("epoch")!=frame.epoch||
       a.at("ids")!=boundActors||a.at("ids").at(2)!=selected||a.at("version")!=snap.at("control_version")||
       a.at("mask")!=0||!token(a.at("hold"))||!token(a.at("release"))||a.at("hold")==a.at("release")||
       a.at("boot")!=b.at("echo")||b.at("boot")!=a.at("echo"))return false;
    auto keys=a.at("members").get<std::array<Id,2>>();
    std::sort(keys.begin(),keys.end());
    if(keys!=frame.members||snap.at("world_id")!=run+"."+std::to_string(frame.epoch)||
       !a.at("echo_beat").is_number_unsigned()||!b.at("echo_beat").is_number_unsigned()||
        a.at("echo_beat")==0||b.at("echo_beat")==0||!b.at("epoch").is_number_unsigned()||b.at("epoch")==0||
        !snap.at("control_version").get<unsigned>()||snap.at("control_version").get<unsigned>()%2)return false;
    for(auto k:{"run","build","members","ids","version","mask","hold","release"})
        if(a.at(k)!=b.at(k))return false;
    const auto& l=a.at("boundary");const auto& r=b.at("boundary");
    for(auto k:{"scope","phase","effective_turn","applied_turn","release_turn","released_turn","witness"})
        if(l.at(k)!=r.at(k))return false;
    return l.at("scope")=="full_strategy"&&l.at("phase")==5&&
        l.at("applied_turn")>0&&l.at("applied_turn")==l.at("effective_turn")&&l.at("released_turn")==l.at("release_turn")&&
        l.at("released_turn")>l.at("applied_turn")&&l.at("witness").size()==11&&
        l.at("witness").at(10)==l.at("released_turn");
}
void saveEvidence(bool ended=false){
    if(!bound||run.empty())return;
    auto s=p0::snapshot();
    if(s.empty())return;
    const auto v=s.value("control_version",0u);
    s["run"]=run;s["host"]=frame.host;s["sent"]=sent;s["received"]=received;
    s["delivery_scope"]="steam_control_only";s["sealed_delivery"]=false;
    s["target_disqualified"]=lostQualification!=nullptr;
    if(lostQualification)s["target_reason"]=lostQualification;
    s["session_ended"]=ended;s["synchronization"]=syncStatus();s["link"]=telemetry();
    if(!firstLocalRandomDelta.is_null())s["synchronization"]["first_local_random_delta"]=firstLocalRandomDelta;
    const bool tailReady=yes(s,"tail_confirmed")&&pairedProof(s);
    const bool complete=v>recorded&&(tailReady||pairedProof(s));
    J proof,archive;
    if(complete){
        const auto& a=s.at("local");const auto& b=s.at("remote");
        proof={{"run",run},{"version",v},{"hold",a.at("hold")},{"release",a.at("release")},
               {"country_id",selected},{"step",a.at("boundary").at("released_turn")},{"mask",0}};
        archive={{"build",Build},{"control_version",v},{"world_id",s.at("world_id")},{"receipt",proof},
            {"origin",frame.host?"Host":"Peer"},
            {"delivery_scope","steam_control_only"},{"sealed_delivery",false},{"peer_receipt_received",false},
            {"release_confirmed",true},{"control_released",true},{"clock_ms",s.at("clock_ms")},
            {"host",compact(frame.host?a:b)},{"peer",compact(frame.host?b:a)},
            {"synchronization",s.at("synchronization")},{"link",s.at("link")}};
        if(lostQualification)archive["target_reason"]=lostQualification;
        // Rows carry their own control_version. Keep that identity even for
        // rows from an earlier Hold in the same world. A peer may have none.
        for(auto key:{"orders","journal"})if(s.contains(key))archive[key]=s.at(key);
    }
    std::lock_guard l(disk);
    if(syncSignals.load()&&!oosStored)oosStored=enqueue(prefix()+"-sync-alert.json",s,true);
    for(auto& r:receipts)if(!r.fileConflict){
        for(auto slot:{&r.releaseRetry,&r.windowRetry}){
            if(!*slot||(!ended&&GetTickCount64()<(*slot)->retryAt)||updates.size()>=(ended?16u:14u))continue;
            (*slot)->retryAt=0;
            updates.push_back(std::move(**slot));
            slot->reset();++writeRetries;wake.notify_one();
        }
    }
    for(auto& r:receipts){
        const auto prior=r.proof.at("version").get<unsigned>();
        if(r.tail||r.tailClosedWithoutWitness||(!ended&&v<=prior)||(tailReady&&v==prior))continue;
        if(updates.size()>=16||!writer||stopping){checkpointDue=true;return;}
        // An unsealed handback cannot borrow a later Hold's tail. Keep the
        // original partial rows, close the window and start a fresh one.
        auto window=archive::numbered.close(r.proof,0);
        if(!window.is_object())continue;
        r.rowCount=window.at("rows").size();r.tailClosedWithoutWitness=true;
        window["complete"]=false;
        J doc=r.expected;
        doc.update({{"build",Build},{"origin",frame.host?"Host":"Peer"},{"control_version",prior},
            {"world_id",s.at("world_id")},{"release_confirmed",true},{"control_released",true},
            {"delivery_scope","steam_numbered_projection"},{"sealed_delivery",false},
            {"reason",ended?"session_ended_without_common_tail":"next_hold_before_common_tail"}});
        doc["window"]=std::move(window);
        enqueue(prefix()+"-v"+std::to_string(prior)+"-incomplete.json",std::move(doc),true);
    }
    if(complete){
        J expected={{"receipt",proof},{"host",archive.at("host")},{"peer",archive.at("peer")}};
        if(!enqueue(prefix()+"-v"+std::to_string(v)+".json",std::move(archive),true)){
            checkpointDue=true;return;
        }
        recorded=v;
        if(receipts.size()>=MaxPendingVersions){
            auto done=std::find_if(receipts.begin(),receipts.end(),[](const Receipt& x){
                return x.delivered()&&x.reportSaved;
            });
            if(done==receipts.end()){
                ++evictedPending;lastEvicted=receipts.front().proof.at("version").get<unsigned>();
                done=receipts.begin();
            }
            receipts.erase(done);
        }
        receipts.push_back({std::move(proof),false,false,false,std::move(expected),{}});
        checkpointDue=false;
    }
    if(v<=recorded||!yes(s,"release_confirmed"))checkpointDue=false;
    if(tailReady&&!receipts.empty()&&receipts.back().proof.at("version")==v){
        auto& r=receipts.back();
        const auto& a=s.at("local");const auto& b=s.at("remote");
        const auto tail=a.at("boundary").at("tail_turn").get<unsigned>();
        if(!r.tail&&tail&&b.at("boundary").at("tail_turn")==tail&&
           tail>=r.proof.at("step").get<U>()+2){
            if(updates.size()>=16||!writer||stopping){checkpointDue=true;return;}
            auto window=archive::numbered.close(r.proof,tail);
            if(window.is_object()){
                r.tail=tail;r.rowCount=window.at("rows").size();r.windowComplete=yes(window,"complete");
                J doc={{"build",Build},{"origin",frame.host?"Host":"Peer"},{"control_version",v},
                    {"world_id",s.at("world_id")},{"receipt",r.proof},{"release_confirmed",true},
                    {"delivery_scope","steam_numbered_projection"},{"sealed_delivery",false},
                    {"control_released",true},{"host",compact(frame.host?a:b)},{"peer",compact(frame.host?b:a)}};
                doc["window"]=std::move(window);
                enqueue(prefix()+"-v"+std::to_string(v)+"-tail.json",std::move(doc),true);
            }else checkpointDue=true;
        }
    }
    for(auto& r:receipts)if(r.delivered()&&!r.reportPending&&!r.reportSaved&&!r.fileConflict&&
                           GetTickCount64()>=r.retryAfter){
        const auto version=r.proof.at("version").get<unsigned>();
        auto name=prefix()+"-v"+std::to_string(version);
        J doc={{"build",Build},{"run",run},{"host",frame.host},{"control_version",version},
               {"delivery_report",true},{"receipt",r.proof},{"release_confirmed",true},
               {"control_released",true},{"tail_turn",r.tail},{"delivery_scope","steam_numbered_projection"},
               {"sealed_delivery",true},{"local_rows",r.rowCount},{"local_proof",name+".json"},
               {"local_projection",name+"-tail.json"},{"peer_receipt",name+"-ack.json"},
               {"peer_projection",frame.host?J(name+"-peer-tail.json"):J(nullptr)},
               {"peer_archive",frame.host?J(name+"-peer.json"):J(nullptr)},
               {"peer_release",r.transfer.report()},{"peer_window",r.projection.report(true)},{"clock_ms",GetTickCount64()}};
        r.reportPending=enqueue(name+"-report.json",std::move(doc),true);
    }
    if(ended||complete||GetTickCount64()>=lastSave+1000){
        s["archive_progress"]=progress();
        s["release_stage"]=!yes(s,"release_confirmed")?"control_release_unconfirmed":
            v>recorded?"paired_proof_pending":"release_confirmed";
        if(!receipts.empty()&&receipts.back().proof.at("version")==v){
            s["control_archive_saved"]=receipts.back().saved;
            s["peer_receipt_received"]=receipts.back().remoteSaved;
            s["peer_receipt_archived"]=receipts.back().confirmed;
            s["archive_transfer"]=receipts.back().transfer.report();
            s["numbered_delivery"]=receipts.back().delivery();
            s["release_stage"]=receipts.back().stage();
            if(frame.host&&receipts.back().transfer.sealed)
                s["peer_archive_file"]=prefix()+"-v"+std::to_string(v)+"-peer.json";
        }
        if(enqueue(prefix()+".json",std::move(s),false))lastSave=GetTickCount64();
    }
}
// Only advertise records after the worker has committed them. Retain the
// previous few versions through re-Holds and retransmit on the ordinary stream.
J acknowledgements(){
    std::lock_guard l(disk);
    J result=J::array();
    for(std::size_t i=0;i<receipts.size()&&result.size()<4;++i){
        const auto& r=receipts[nextReceipt++%receipts.size()];
        if(r.saved)result.push_back(r.proof);
    }
    return result;
}
void confirm(const J& peerReceipts){
    if(!peerReceipts.is_array()||peerReceipts.size()>4)return;
    std::lock_guard l(disk);
    for(auto& r:receipts)if(r.saved&&!r.remoteSaved&&!r.fileConflict&&GetTickCount64()>=r.retryAfter){
        for(const auto& p:peerReceipts)if(p==r.proof){
            const auto v=p.at("version").get<unsigned>();
            auto name=prefix()+"-v"+std::to_string(v);
            J ack={{"build",Build},{"run",run},{"host",frame.host},{"control_version",v},
                   {"receipt",r.proof},{"peer_receipt_received",true},{"paired_proof",name+".json"},
                   {"sealed_delivery",false},{"delivery_scope","steam_control_only"},{"clock_ms",GetTickCount64()}};
            r.remoteSaved=enqueue(name+"-ack.json",std::move(ack),true);
            break;
        }
    }
}
void reset(const session::Frame& next,bool leaving=false){
    if(leaving)forgetDiscovery();
    if(bound){
        try{saveEvidence(true);}catch(...){++failures;}
        p0::invalidate();deactivate();
    }
    if(leaving)firstLocalRandomDelta=nullptr;
    lostQualification=nullptr;
    bound=false;frame=next;selected=UINT32_MAX;recorded=0;remote=lobby=routeServer=0;nativeRoute=false;
    {
        std::lock_guard l(disk);receipts.clear();nextReceipt=nextStream=0;
        evictedPending=lastEvicted=0;
        // A transient loss of the native frame cannot clear a known fork.
        if(leaving){watchStart=0;firstReport=0;firstSignal=0;syncSignals=0;}
        oosStored=suspended=false;
        if(next.identified()&&!watchStart.load())watchStart=utcNow();
    }
    nonce.clear();partner.clear();run.clear();sent=received=lastSave=lastSend=lastMark=0;
    lastReceive=maxReceiveGap=firstExchange=sendErrors=badEnvelopes=0;lastSendResult=0;
    lastBeat=lastEnvelopeBeat=duplicateBeats=nextArchive=0;
    localUser=lastHello=helloSent=helloReceived=transportEpoch=0;transportBoot.clear();
    boundActors={};lastDistinctBeat=gapSince=latestResume=interruptions=reconnections=0;gapReason=nullptr;
    peerEcho=false;checkpointDue=false;
    reason="awaiting_native_session";
}
bool lobbyMembership(const session::Frame& f){
    auto room=visibleLobby;
    if(!room){reason="steam_lobby_enter_not_observed";return false;}
    auto mm=api.match(),u=api.user();
    if(!u||!api.online(u)){reason="steam_client_disconnected";return false;}
    if(!mm||api.count(mm,room)!=2){reason="steam_two_member_lobby_required";return false;}
    const auto local=api.id(u),a=api.member(mm,room,0),b=api.member(mm,room,1),owner=api.owner(mm,room);
    if(!local||local!=visibleUser){reason="steam_local_identity_changed";return false;}
    if(!local||!a||!b||a==b||(a!=local&&b!=local)||(owner!=a&&owner!=b)||f.host!=(local==owner)){
        reason="steam_owner_or_members_changed";return false;
    }
    const auto other=local==a?b:a;
    if(lobby&&(lobby!=room||remote!=other||localUser!=local)){
        if(bound){reason="new_lobby_requires_new_session";return false;}
        nonce.clear();partner.clear();run.clear();peerEcho=false;lastSend=lastMark=lastHello=0;
        selected=UINT32_MAX;
    }
    lobby=room;remote=other;localUser=local;
    if(nonce.empty()){
        nonce=fresh();if(nonce.empty()){reason="no_round_identifier";return false;}
    }
    const auto now=GetTickCount64();
    if(!lastMark||now>=lastMark+1500){
        auto expected=std::string(Build)+"."+nonce;
        auto localLabel=api.read(mm,room,local,key);
        if(!localLabel||localLabel!=expected)api.mark(mm,room,key,expected.c_str());
        lastMark=now;
    }
    auto text=api.read(mm,room,other,key);
    std::string label=text?text:"",prefix=std::string(Build)+".";
    if(!label.starts_with(prefix)||label.size()!=prefix.size()+32||
       label.find_first_not_of("0123456789abcdef",prefix.size())!=std::string::npos){
        reason="waiting_for_same_build";return false;
    }
    auto peer=label.substr(prefix.size());
    if(peer==nonce||(bound&&peer!=partner)){reason="peer_round_changed";return false;}
    // A lobby can survive returning to the menu. A cached label cannot bind
    // the next world: each side must first echo the other's fresh nonce.
    // Before a target is bound the other plugin may still be cycling through
    // the loading screen. Discard a prior HELLO and negotiate the new nonce.
    // After binding retain the original channel for release only.
    if(peer!=partner){peerEcho=false;lastSend=lastHello=0;}
    partner=peer;run="s"+(f.host?nonce:partner);
    return true;
}
// In 4.6.2 a hot join can resolve the game server and then leave
// matchmaking (0x1e5c623..0x1e5c68c). The two real players remain in
// CSession. Use the *existing* Steam server on Host and client on Peer.
// Never accept arbitrary incoming sessions or guess a contact from friends.
Handle connection(std::uintptr_t base,std::uintptr_t self,const session::Frame& f){
    const auto steam=api.user();
    if(!steam||!api.online(steam)){reason="steam_client_disconnected";return nullptr;}
    const auto mm=api.match();
    const int count=visibleLobby&&mm?api.count(mm,visibleLobby):0;
    if(count>2){reason="unsupported_member_count";return nullptr;}
    if(!nativeRoute&&(count==2||bound)){
        if(!lobbyMembership(f))return nullptr;
        auto net=api.net();
        if(!net)reason="steam_messaging_unavailable";
        return net;
    }
    const auto game=backend(base);
    const auto me=api.id(steam);
    if(std::string_view(game.name)!="Steam"||!me||game.user!=me){
        reason="steam_native_identity_unverified";return nullptr;
    }
    const auto other=nativeSteamRemote(base,self,f);
    if(!other||other==me){reason="awaiting_native_steam_connection";return nullptr;}
    U server=other;
    Handle net=nullptr;
    if(f.host){
        if(!game.hosting||game.starting||!api.serverUser||api.serverUser()<=0||
           !api.server||!api.serverId||!api.serverNet){
            reason="steam_game_server_not_ready";return nullptr;
        }
        auto instance=api.server();
        server=instance?api.serverId(instance):0;
        const auto type=(server>>52)&15u;
        if((type!=3&&type!=4)||(game.server&&game.server!=server)){
            reason="steam_server_identity_unverified";return nullptr;
        }
        net=api.serverNet();
    }else{
        net=api.net();
    }
    if(!net){reason="steam_native_messages_unavailable";return nullptr;}
    if(nativeRoute&&(localUser!=me||remote!=other||routeServer!=server)){
        reason="native_endpoint_changed";return nullptr;
    }
    if(!nativeRoute){
        // No partner or proof from a transient pre-game lobby can carry
        // over to the native server channel. A bound route never migrates.
        lobby=0;localUser=me;remote=other;routeServer=server;nativeRoute=true;
        nonce.clear();partner.clear();run.clear();peerEcho=false;lastSend=lastHello=0;
    }
    if(nonce.empty())nonce=fresh();
    if(nonce.empty()){reason="no_round_identifier";return nullptr;}
    return net;
}

// Without a shared lobby the first HELLO carries a challenge only. Only a
// response addressed to this generation can prove a return path. The checked
// Steam sender, role and native machine roster precede any nonce exchange.
bool handshake(const J& body,const session::Frame& f,U now){
    if(body.size()!=5||body.at("hello")!=Build||body.at("members")!=f.members||
       body.at("host")!=!f.host||!body.at("from").is_string())return false;
    const auto& peer=body.at("from").get_ref<const std::string&>();
    if(peer.size()!=32||peer==nonce||peer.find_first_not_of("0123456789abcdef")!=std::string::npos)return false;
    const bool echo=body.at("to")==nonce;
    if(!echo&&(!nativeRoute||body.at("to")!=""))return false;
    if(peer!=partner){
        if(!nativeRoute||bound||(!echo&&helloFresh(now)))return false;
        partner=peer;run="s"+(f.host?nonce:partner);peerEcho=false;lastSend=lastHello=0;
    }
    if(echo){++helloReceived;lastHello=now;peerEcho=true;}
    return true;
}
bool bindRound(std::uintptr_t base,const std::array<Id,3>& ids){
    if(bound)return boundActors==ids&&session::current()==frame;
    if(!independentAI(base,ids[2]))return false;
    J cfg={{"role",frame.host?"Host":"Peer"},{"test_run_id",run},{"scenario_id","P0"},
        {"world_generation",run},{"protocol",1},{"build",Build},{"a",ids[0]},{"b",ids[1]},{"c",ids[2]}};
    if(session::current()!=frame)return false;
    configure(cfg,frame);m51::observer::rearm();
    p0::install(base,frame.host,buildHook,techHook,localUser,remote);
    selected=ids[2];boundActors=ids;bound=true;return true;
}
// Reject malformed transport data before advancing the monotonic heartbeat.
// The P0 round still verifies the reciprocal beat, native turns and transitions.
bool controlShape(const J& packet,const std::array<Id,3>& actors){
    auto number=[](const J& v,U top=UINT32_MAX){return v.is_number_unsigned()&&v.get<U>()<=top;};
    auto tuple=[&](const J& row,std::size_t width){
        if(!row.is_array()||row.size()!=width)return false;
        for(const auto& word:row)if(!number(word))return false;
        return true;
    };
    // HELLO and its envelope identify the sorted pair. The native P0
    // frame instead uses [A, B] (Host, Peer), like rosterFor and p0Frame.
    // Reconstruct that order rather than assuming Host has the lower key.
    if(!frame.identified())return false;
    auto byRole=frame.members;
    if(byRole[frame.host?0:1]!=frame.local)std::swap(byRole[0],byRole[1]);
    if(!packet.is_object()||packet.at("run")!=run||packet.at("host")!=!frame.host||
       packet.at("members")!=byRole||packet.at("ids")!=actors||
       !tuple(packet.at("members"),2)||!tuple(packet.at("ids"),3)||
       packet.at("build")!=Build||packet.at("profile")!=game_profile::kProfile||
       !packet.at("turns").is_array()||packet.at("turns").size()>12||
       !packet.at("events").is_array()||packet.at("events").size()>32||
       !packet.at("site_choices").is_boolean()||!missions::ActionProfiles::valid(packet)||
       !packet.at("seal").is_boolean()||!packet.at("interceptions").is_object()||
       !packet.at("beat").is_number_unsigned()||!packet.at("beat").get<U>()||
       !packet.at("epoch").is_number_unsigned()||!packet.at("epoch").get<U>()||
       !packet.at("echo_beat").is_number_unsigned()||!token(packet.at("boot"))||
       !number(packet.at("hooks"),7)||!number(packet.at("adapters"))||
       !number(packet.at("version"),UINT32_MAX-1)||!number(packet.at("mask"),7))return false;
    for(const auto* keyName:{"hold","release","echo"})
        if(packet.at(keyName)!=""&&!token(packet.at(keyName)))return false;
    for(const auto& turn:packet.at("turns"))if(!tuple(turn,11))return false;
    const auto& b=packet.at("boundary");
    if(!b.is_object()||!number(b.at("phase"),6)||!b.at("revoked").is_boolean()||!b.contains("witness"))return false;
    for(const auto* field:{"effective_turn","release_turn","applied_turn","released_turn","tail_turn"})
        if(!number(b.at(field),INT32_MAX))return false;
    const auto mask=packet.at("mask").get<unsigned>(),phase=b.at("phase").get<unsigned>();
    if(!phase)return b.at("scope")=="domains"&&mask<=3&&b.at("tail_turn")==0;
    if(b.at("scope")!="full_strategy"||(mask!=0&&mask!=7)||
       (mask==7&&b.at("applied_turn")!=b.at("effective_turn")))return false;
    if(phase==5){
        const auto& witness=b.at("witness");
        const auto& end=b.at("released_turn")!=0?b.at("released_turn"):b.at("applied_turn");
        if(!tuple(witness,11)||!end.get<U>()||witness[10]!=end)return false;
    }
    return b.at("tail_turn")==0||(phase==5&&b.at("released_turn")!=0&&
        b.at("released_turn")==b.at("release_turn")&&b.at("tail_turn").get<U>()>=b.at("released_turn").get<U>()+2);
}
// Same nonces, Steam members, actors and boot only. A link recovery can
// discard queued slices and final ACKs. Resume from the corroborated prefix
// without changing the native control grant or claiming a disk write.
void resumeTransfers(){
    std::lock_guard l(disk);
    for(auto& r:receipts)if(r.saved&&!r.fileConflict){
        for(auto t:{&r.transfer,&r.projection}){
            if(!t->bytes||!t->size||t->pending||t->conflict)continue;
            if(frame.host)t->ack=t->sealed||t->offset<t->size;
            else if(!t->sealed)t->next=0; // offer() retransmits at offset
        }
    }
    nextArchive=0;
}
bool accept(std::uintptr_t base,const J& envelope){
    if(partner.empty()||run.empty()||!envelope.is_object()||envelope.size()!=10||!envelope.at("oos_alert").is_boolean()||
        !envelope.at("receipts").is_array()||envelope.at("receipts").size()>4||envelope.value("build","")!=Build||
        envelope.at("from")!=partner||envelope.at("to")!=nonce||envelope.at("host")!=!frame.host||
        envelope.at("members")!=frame.members||!envelope.at("c").is_number_unsigned()||
        envelope.at("c")>=UINT32_MAX||!envelope.contains("frame"))return false;
    Id c=envelope.at("c");if(frame.host&&c!=selected)return false;
    auto actors=rosterFor(base,c,frame);
    if(!actors||envelope.at("ids")!=*actors)return false;
    const auto& packet=envelope.at("frame");
    if(!packet.is_null()&&!controlShape(packet,*actors))return false;
    if(packet.is_object()&&transportEpoch&&
       (packet.at("epoch")!=transportEpoch||packet.at("boot")!=transportBoot)){
        interrupted("steam_peer_boot_or_epoch_changed");return false;
    }
    if(!bindRound(base,*actors))return false;
    peerEcho=true;
    if(packet.is_object()){
        auto n=packet.at("beat").get<U>();
        if(n<=lastEnvelopeBeat)++duplicateBeats;
        else{
            if(!transportEpoch){transportBoot=packet.at("boot").get<std::string>();transportEpoch=packet.at("epoch");}
            p0::inbox(packet);
            lastEnvelopeBeat=n;lastDistinctBeat=GetTickCount64();
            if(gapSince){
                resumeTransfers();
                ++reconnections;latestResume=lastDistinctBeat;gapSince=0;gapReason=nullptr;
                checkpointDue=true;
            }
        }
        if(packet.value("version",0u)>recorded&&packet.value("mask",7u)==0&&
           packet.contains("release")&&token(packet.at("release")))checkpointDue=true;
    }
    if(yes(envelope,"oos_alert")&&!writeBlocked()){markSignal(4);checkpointDue=true;}
    confirm(envelope.at("receipts"));
    return true;
}
// Service at most one chunk or ACK after control, never in lieu of control.
// Both routes share the Steam session. No reliable-stream backlog is built:
// a lost slice/ACK restarts at the first unacknowledged byte on this channel.
void transferArchive(Handle net,const Identity& recipient,U now){
    if(!bound||!peerEcho||now<nextArchive)return;
    constexpr int diagnostic=channel+1;
    nextArchive=now+100;
    for(int i=0;i<2;++i){
        MessageHead* msg{};
        if(api.receive(net,diagnostic,&msg,1)!=1||!msg)break;
        struct Release {MessageHead* msg;~Release(){api.release(msg);}} release{msg};
        if(api.sender(&msg->sender)!=remote||!msg->data||msg->bytes<4||msg->bytes>int(archive::Chunk+512))continue;
        try{
            std::string_view packet(msg->data,msg->bytes);
            auto pos=packet.find('\n');
            if(pos>511)continue;
            const auto head=J::parse(packet.substr(0,pos),[](int d,J::parse_event_t,J&){if(d>2)throw 1;return true;},false);
            const bool numbered=yes(head,"numbered");
            if(!head.is_object()||head.size()!=(numbered?8:7)||head.at("build")!=Build||head.at("from")!=partner||
               head.at("to")!=nonce||head.at("ack")!=!frame.host||
               !head.at("size").is_number_unsigned()||!head.at("offset").is_number_unsigned()||
               !head.at("version").is_number_unsigned())continue;
            auto part=packet.substr(pos+1);
            auto offset=head.at("offset").get<std::size_t>(),total=head.at("size").get<std::size_t>();
            std::lock_guard l(disk);
            for(auto& r:receipts)if(r.saved&&head.at("version")==r.proof.at("version")){
                if(numbered&&(!r.tail||!r.windowSaved||!r.windowComplete||r.diagnosticOmission))break;
                auto& t=numbered?r.projection:r.transfer;
                if(frame.host){
                    if(!t.append(offset,total,part))break;
                    if(t.ready()&&updates.size()<16&&writer&&!stopping&&!r.fileConflict&&now>=r.retryAfter){
                        auto name=prefix()+"-v"+std::to_string(r.proof.at("version").get<unsigned>())+
                            (numbered?"-peer-tail.json":"-peer.json");
                        auto expected=r.expected;
                        if(numbered)expected["tail_turn"]=r.tail;
                        updates.push_back({std::move(name),std::move(expected),true,t.bytes});
                        t.pending=true;wake.notify_one();
                    }
                }else if(part.empty())t.acknowledge(offset,total,now);
                break;
            }
        }catch(...){++badEnvelopes;}
    }
    std::string data;
    archive::Transfer* stream=nullptr;
    archive::Transfer offered;
    {
        std::lock_guard l(disk);
        const auto streams=receipts.size()*2;
        for(std::size_t i=0;i<streams;++i){
            const auto index=nextStream++%streams;
            const bool numbered=index%2!=0;
            auto& r=receipts[index/2];
            auto& t=numbered?r.projection:r.transfer;
            if(numbered&&(!r.transfer.sealed||r.transfer.conflict||!r.windowComplete||r.diagnosticOmission))continue;
            if(!r.saved||!t.size||!t.bytes||t.pending||t.conflict||(frame.host?!t.ack:!t.canSend(now)))continue;
            // Stage the cursor. A local send rejection must neither consume
            // the Host's final ACK nor admit ACKs for unsent Peer bytes.
            offered=t;
            const auto at=frame.host?t.offset:offered.offer(now);
            if(!frame.host&&at>=t.size)continue;
            J head={{"build",Build},{"from",nonce},{"to",partner},{"ack",frame.host},
                {"offset",at},{"size",t.size},{"version",r.proof.at("version")}};
            if(numbered)head["numbered"]=true;
            data=head.dump()+"\n";
            if(!frame.host)data.append(*t.bytes,at,archive::Chunk);
            else {offered.ack=false;++offered.attempts;}
            stream=&t;
            break;
        }
    }
    if(!stream)return;
    if(api.send(net,&recipient,data.data(),unsigned(data.size()),33,diagnostic)!=1){
        ++sendErrors;return;
    }
    // poll holds mutex across the Steam call, keeping the receipt alive.
    // Only commit send state. The writer owns durable/conflict flags.
    std::lock_guard l(disk);
    stream->attempts=offered.attempts;
    if(frame.host)stream->ack=false;
    else{
        stream->next=offered.next;
        stream->sentThrough=offered.sentThrough;
        stream->highWater=offered.highWater;
        stream->retransmits=offered.retransmits;
    }
}
}
bool enabled() noexcept{return running;}
void soloActivity(const J& request) noexcept {
    if(!running||!solo::active())return;
    try{
        std::lock_guard l(disk);
        if(!single.owner||single.owner!=solo::binding.load()||!solo::active()||
           !request.contains("session_id")||!request.contains("player_id")||
           request.at("session_id")!=single.record.at("session_id")||
           request.at("player_id")!=single.record.at("player_id"))return;
        foregroundAt=GetTickCount64();
    }catch(...){}
}
void soloControl(const J& receipt,Operations& operations) noexcept {
    if(!running)return;
    try{
        auto b=solo::binding.load();
        if(!b||!receipt.is_object()||receipt.at("country_id")!=b->country||
           receipt.at("status")!="ok"||!yes(receipt,"readback_confirmed")||
           receipt.at("method")!="set_empire_control_mode"||!token(receipt.at("operation_id")))return;
        auto& status=receipt.at("full_strategy");
        if(status.at("generation")!=b->epoch||status.at("country_id")!=b->country)return;
        const bool release=receipt.at("mode")=="native";
        J pending;
        if(release)pending=operations.pendingAtRelease(receipt.at("player_id").get<std::string>());
        std::lock_guard l(disk);
        if(!release){
            if(!yes(status,"active")||!yes(receipt,"native_ai_suppressed")||!solo::held(b->country))return;
            if(single.owner==b)return;
            single.publish("next_binding");
            single.owner=b;
            noticeShown=0;noticeFailed=0;foregroundAt=GetTickCount64();
            single.name="solo-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(utcNow())+"-v"+std::to_string(b->control);
            single.record={{"build",Build},{"mode","singleplayer"},{"session_id",receipt.at("session_id")},
                {"generation",b->epoch},{"country_id",b->country},{"player_id",receipt.at("player_id")},
                {"hold",receipt},{"hold_version",b->control},{"control_released",false},{"release_confirmed",false},
                {"sealed_delivery",nullptr},{"delivery_scope","local_only"},{"observation_closed",false},
                {"native_schedule_resumed",false},{"natural_decision_observed",nullptr}};
        }else{
            if(single.owner!=b||yes(single.record,"release_confirmed")||solo::active()||
               status.at("active")!=false||receipt.at("native_ai_suppressed")!=false||
               single.record.at("session_id")!=receipt.at("session_id")||
               single.record.at("player_id")!=receipt.at("player_id")||
               single.record.at("hold").at("operation_id")==receipt.at("operation_id"))return;
            single.record.update({{"release",receipt},{"release_version",b->control+1},
                {"control_released",true},{"release_confirmed",true},{"native_ai_suppressed",false},
                {"nonterminal_at_release",std::move(pending)},{"release_utc_filetime",utcNow()}});
            enqueue(single.name+"-release.json",single.record,true);
        }
        single.publish();
    }catch(...){++failures;}
}
void soloObserve(const std::string& session,const std::string& date) noexcept {
    if(!running)return;
    try{
        std::lock_guard l(disk);
        if(!single.owner)return;
        if(single.record.at("session_id")!=session){single.publish("world_changed");return;}
        if(!date.empty())single.record["last_game_date"]=date;
        if(single.owner!=solo::binding.load()){single.publish("binding_changed");return;}
        if((yes(single.record,"release_confirmed")&&!yes(single.record,"native_schedule_resumed")&&
            single.owner->resumed->returns.load())||GetTickCount64()>=single.last+10000)single.publish();
    }catch(...){++failures;}
}
void soloEnd(const char* reason) noexcept {
    try{
        std::lock_guard l(disk);
        single.publish(reason);
    }catch(...){++failures;}
}
namespace {
void sampleDiscovery(U now,const J& native,const session::Frame& active,const Backend& game){
        nextDiscovery=now+750;
        J info={{"build",Build},{"steam_ready",registered},{"native",native},
            {"game_backend",game.name},{"native_steam_lobby",game.room!=0},
            {"native_server_requested",game.hosting},{"native_server_starting",game.starting},
            {"two_member_frame",active.identified()},{"grants_control",false},
            {"enter_callbacks",enters.load()},{"last_enter_result",lastEnterResult.load()}};
        U room=0,server=0,localUserId=0;
        bool owner=false,member=false;
        int n=0;
        const char* via="none";
        const char* problem=api.issue;
        if(registered&&api.clientUser()>0){
            auto user=api.user(),mm=api.match();
            U me=user?api.id(user):0;
            info["game_user_matches_steam"]=me&&me==game.user;
            info["signed_in"]=user&&api.online?J(api.online(user)):J(nullptr);
            info["local_identity_available"]=me!=0;
            info["messages_available"]=api.net()!=nullptr;
            if(api.serverUser&&api.server&&api.serverId&&api.serverUser()>0){
                if(auto host=api.server())server=api.serverId(host);
            }
            info["game_server_id_available"]=server!=0;
            auto probe=[&](U candidate,const char* source){
                if(!candidate||!me||!mm)return;
                const auto count=api.count(mm,candidate);
                if(count<1||count>250){problem="lobby_members_unavailable";return;}
                const auto lead=api.owner(mm,candidate);
                bool includesLocal=false,includesOwner=false;
                for(int i=0;i<count;++i){
                    const auto id=api.member(mm,candidate,i);
                    if(id==me)includesLocal=true;
                    if(id&&id==lead)includesOwner=true;
                    if(includesLocal&&includesOwner)break;
                }
                if(!includesLocal||!includesOwner){problem="lobby_membership_unverified";return;}
                n=count;owner=lead==me;member=true;room=candidate;localUserId=me;via=source;problem=nullptr;
            };
            const bool connected=user&&info.at("signed_in")==true;
            if(!connected)problem="steam_client_disconnected";
            if(connected&&game.user&&game.user==me&&game.room)probe(game.room,"native_matchmaking_context");
            const bool hints=connected&&hintAllowed(game,me,active.identified());
            if(!room&&hints)
                probe(entered.load(),"LobbyEnter_t");
            // Covers late plugin startup without enumerating friends or public rooms.
            if(!room&&hints&&api.friends&&api.playing){
                GameInfo g{};auto fr=api.friends();
                if(fr&&api.playing(fr,me,&g)&&(g.game&0xffffffu)==281990)
                    probe(g.room,"GetFriendGamePlayed(self)");
            }
        }else if(registered)problem="steam_client_disconnected";
        if(!room&&!game.room&&std::string_view(game.name)!="unverified")entered=0;
        visibleLobby=room;visibleUser=localUserId;
        const bool local=observeHost(now,game,server,room,owner,native,info);
        // During the short interval between the server and lobby callbacks,
        // use the existing 250 ms sampler. Keep the ordinary slow path in
        // menus, in play and throughout a long native server startup.
        if(local&&!game.starting&&!room&&now-localHost.ready<5000)nextDiscovery=now+250;
        U identity=room?room:game.room?game.room:server;
        if(identity!=lastVisibleIdentity){lastVisibleIdentity=identity;++discoverySerial;}
        info["room_generation"]=discoverySerial;
        info["identity_source"]=room?via:server?"ISteamGameServer_GetSteamID":"none";
        info["pairing_route"]=routeName();
        info["peer_echo"]=peerEcho&&!gapSince&&(bound?lastDistinctBeat&&now>=lastDistinctBeat&&
            now-lastDistinctBeat<p0::transport_lease_ms():helloFresh(now));
        info["steam_lobby_member"]=member;
        info["requires_remote_witness"]=true;
        info["diagnostic_chunk_bytes"]=archive::Chunk;
        info["diagnostic_window_chunks"]=archive::Window;
        info["steam_lobby_count"]=room?J(n):J(nullptr);
        info["steam_lobby_role"]=room?J(owner?"Host":"Peer"):J(nullptr);
        info["phase"]=active.identified()?"paired_world_roster":
            native.value("loading",false)?"loading":native.value("multiplayer",false)?"multiplayer_idler":
            room?"steam_lobby":server?"steam_game_server":"no_confirmed_room";
        info["reason"]=std::string_view(game.name)=="Nakama"?"non_steam_backend":
            game.user&&info["game_user_matches_steam"]==false?"steam_user_mismatch":
            problem?problem:!room&&local?game.starting?"host_server_starting":"host_waiting_for_lobby":
            !room?server?"server_without_matchmaking_lobby":"no_local_steam_lobby":
            n==1?"awaiting_second_member":n!=2?"unsupported_member_count":
            !active.identified()?"awaiting_native_world":active.host!=owner?"owner_mismatch":"roster_observed";
        if(active.identified()&&nativeRoute){
            info["lobby_reason"]=info.at("reason");
            info["reason"]=reason;
        }
        bool changed=info!=discoveryState;
        if(!changed&&now-lastStatus<10000)return;
        discoveryState=info;
        info["clock_ms"]=now;info["process_id"]=GetCurrentProcessId();info["utc_filetime"]=utcNow();
        info["transport_state"]=reason;
        std::lock_guard guard(disk);
        if(changed&&(identity||game.hosting)){
            // One rolling observation per local room, retained after exiting to menu.
            std::string name="lobby-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(discoverySerial)+".json";
            enqueue(std::move(name),info,false);
        }
        if(enqueue("lobby-status.json",std::move(info),false))lastStatus=now;
}
}
void discovery() noexcept {
    if(!running)return;
    try{
        std::unique_lock lock(mutex,std::try_to_lock);
        if(!lock||!running)return;
        const U now=GetTickCount64();
        if(now<nextDiscovery)return;
        if(!registered&&now>=retryApi){registered=api.load();retryApi=now+2000;}
        const auto native=session::localObservation();
        const auto active=session::current();
        const auto game=backend(reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr)));
        sampleDiscovery(now,native,active,game);
    }catch(...){++failures;}
}
bool writeBlocked() noexcept{return syncSignals.load()!=0;}
void noteLocalRandomDelta(const J& sample) noexcept{
    // Local diagnostic only. A counter change is not a native OOS signal.
    try{
        std::lock_guard lock(mutex);
        if(!watchStart.load()||!firstLocalRandomDelta.is_null())return;
        firstLocalRandomDelta=sample;
        checkpointDue=true;
    }catch(...){}
}
void observeCommand(std::uintptr_t image,std::uintptr_t command) noexcept{
    // Current factory 0x693790 loads this exact vtable at 0x6937C0.
    // Do not inspect the native payload, alter the command or invoke Steam.
    static_assert(sdk::kExeTimestamp==0x6B12A621&&sdk::cmd::client_oos_detected::kVtableRva==0x257C588);
    if(image&&command&&watchStart.load()&&engine::Pointer(command)==image+sdk::cmd::client_oos_detected::kVtableRva)
        markSignal(1);
}
void leave() noexcept{
    try{
        std::lock_guard lock(mutex);
        if(running)reset({},true);
    }catch(...){++failures;}
}
void watchLegacy(const std::filesystem::path& path) noexcept{
    try{
        std::lock_guard lock(mutex);
        if(running||writer)return;
        folder=path/L"logs"/L"paired";
        oosFolder=path.parent_path().parent_path()/L"oos";
        stopping=false;watchStart=utcNow();legacyWatch=true;
        writer=CreateThread(nullptr,0,worker,nullptr,0,nullptr);
        if(!writer){++failures;watchFailed=true;}
    }catch(...){watchFailed=true;}
}
void enable(const std::filesystem::path& path,bool construction,bool research) noexcept{
    try{
        std::lock_guard lock(mutex);
        folder=path/L"logs"/L"paired";buildHook=construction;techHook=research;
        oosFolder=path.parent_path().parent_path()/L"oos";
        registered=api.load();running=true;
        stopping=false;
        writer=CreateThread(nullptr,0,worker,nullptr,0,nullptr);
        if(!writer)++failures;
    }catch(...){reason="automatic_start_failed";}
}
void stop() noexcept{
    try{
        std::lock_guard lock(mutex);
        soloEnd("plugin_shutdown");
        if(running.exchange(false))reset({},true);
        else if(!legacyWatch.exchange(false))return;
        watchStart=0;
        {std::lock_guard l(disk);stopping=true;}
        wake.notify_all();
        if(registered)api.unsub(&callback);
        registered=false;
        if(writer){
            if(WaitForSingleObject(writer,1500)!=WAIT_OBJECT_0)++failures;
            CloseHandle(writer);writer=nullptr;
        }
    }catch(...){}
}
void requestCheckpoint() noexcept{if(running)checkpointDue=true;}
void checkpoint() noexcept{
    if(!running||!checkpointDue)return;
    try{
        std::lock_guard lock(mutex);
        if(running&&bound&&checkpointDue)saveEvidence();
    }catch(...){++failures;}
}
J status(){
    std::lock_guard lock(mutex);auto state=view();state["report_errors"]=failures.load();
    std::lock_guard l(disk);
    auto backlog=updates.size();
    for(const auto& r:receipts)backlog+=bool(r.releaseRetry)+bool(r.windowRetry);
    state["report_backlog"]=backlog;
    state["oversized_reports"]=oversizedReports.load();
    state["durable_write_retries"]=writeRetries.load();
    state["existing_identical_archives"]=duplicateSaves.load();
    state["immutable_file_conflicts"]=immutableConflicts.load();
    state["archive_progress"]=progress();
    if(!receipts.empty()){
        const auto& entry=receipts.back();
        state["latest_release_archive"]={{"version",entry.proof.at("version")},{"saved",entry.saved},
            {"control_released",true},{"stage",entry.stage()},
            {"peer_receipt_received",entry.remoteSaved},{"peer_receipt_archived",entry.confirmed},
            {"archive_transfer",entry.transfer.report()},
            {"numbered_delivery",entry.delivery()},
            {"delivery_scope","steam_control_only"},{"sealed_delivery",false}};
    }
    return state;
}
J prepare(std::uintptr_t base,Id c){
    std::lock_guard lock(mutex);
    if(!running||!frame.host||!rosterFor(base,c,frame)||((bound||selected!=UINT32_MAX)&&selected!=c)){
        auto result=view();result["error"]="unavailable_or_target_mismatch";return result;
    }
    if(const auto issue=candidateIssue(base,c)){
        auto result=view();result["error"]=issue;return result;
    }
    selected=c;return view();
}
void poll(std::uintptr_t base,std::uintptr_t nativeSession) noexcept{
    if(!running&&!(legacyWatch&&writeBlocked()))return;
    std::lock_guard lock(mutex);
    try{
        if(legacyWatch){
            if(!suspended){p0::strategy_fault("oos_report_observed");suspended=true;}
            if(!oosStored){
                auto info=p0::snapshot();
                if(!info.empty()){
                    info["synchronization"]=syncStatus();
                    std::lock_guard l(disk);
                    oosStored=enqueue("exchange-sync-"+std::to_string(GetCurrentProcessId())+"-"+
                        std::to_string(firstSignal.load())+".json",std::move(info),true);
                }
            }
            return;
        }
        auto f=session::current();
        if(f!=frame)reset(f);
        if(!running)return;
        auto now=GetTickCount64();
        if(!registered&&now>=retryApi){registered=api.load();retryApi=now+2000;}
        if(!f.identified()||now<due)return;
        due=now+120;
        if(bound&&lastDistinctBeat&&now-lastDistinctBeat>=p0::transport_lease_ms())
            interrupted("steam_heartbeat_expired");
        if(bound&&!lostQualification){
            // An ineligible target cannot renew a grant. Keep receiving the
            // original partner's masks so Hold can still be handed back.
            if(const auto issue=candidateIssue(base,selected)){
                lostQualification=issue;checkpointDue=true;
                p0::strategy_fault("target_no_longer_independent_ai");
            }
        }
        if(bound&&writeBlocked()&&!suspended){p0::strategy_fault("oos_report_observed");suspended=true;}
        if(bound&&(checkpointDue||now>=lastSave+1000||(writeBlocked()&&!oosStored))){
            try{saveEvidence();}catch(...){++failures;}
        }
        if(!registered||api.clientUser()<=0){interrupted("steam_client_profile_unavailable");return;}
        auto net=connection(base,nativeSession,f);
        if(!net){interrupted(reason);return;}
        Identity recipient{};api.set(&recipient,remote);
        if(!bound&&!helloFresh(now))peerEcho=false;
        // Both ends open the same authenticated channel. No wildcard
        // AcceptSessionWithUser, external address or credential exchange.
        // Either side may be the first to enter. Until a target is prepared,
        // keep acknowledging HELLOs, including a Peer whose own HELLO was lost.
        if(!bound&&(!lastSend||now>=lastSend+750)){
            const auto hello=J{{"hello",Build},{"from",nonce},{"to",partner},{"members",f.members},{"host",f.host}}.dump();
            lastSendResult=api.send(net,&recipient,hello.data(),unsigned(hello.size()),33,channel);lastSend=now;
            if(lastSendResult==1)++helloSent;
            else {++sendErrors;interrupted("steam_hello_send_pending");}
        }
        for(int i=0;i<8;++i){
            MessageHead* msg=nullptr;
            if(api.receive(net,channel,&msg,1)!=1||!msg)break;
            struct Release { MessageHead* p;~Release(){api.release(p);} } release{msg};
            if(api.sender(&msg->sender)!=remote||!msg->data||msg->bytes<5||msg->bytes>40000)continue;
            try{
                auto body=J::parse(msg->data,msg->data+msg->bytes,[](int depth,J::parse_event_t,J&){if(depth>32)throw 1;return true;},false);
                if(body.is_discarded()||!body.is_object()){++badEnvelopes;continue;}
                if(body.contains("hello")){
                    if(!handshake(body,f,now))++badEnvelopes;
                    continue;
                }
                if(accept(base,body))receivedPacket();else ++badEnvelopes;
            }catch(...){++badEnvelopes;}
        }
        if(!peerEcho){reason=lastSendResult==1?"awaiting_steam_round_echo":"steam_hello_send_pending";return;}
        if(selected==UINT32_MAX){reason=f.host?"select_ai_from_roster":"waiting_for_host_selection";return;}
        auto ids=rosterFor(base,selected,f);
        if(!ids||!bindRound(base,*ids)){interrupted("actor_or_members_changed");return;}
        if(writeBlocked()&&!suspended){p0::strategy_fault("oos_report_observed");suspended=true;}
        auto outgoing=p0::outbox();
        const auto beat=outgoing.is_object()?outgoing.value("beat",U{}):U{};
        // Beacons without a native frame are still needed to negotiate the
        // target. Receipt and OOS changes must also leave during a pause.
        if(beat&&beat==lastBeat&&now<lastSend+500&&!writeBlocked()){
            transferArchive(net,recipient,now);return;
        }
        J envelope={{"build",Build},{"from",nonce},{"to",partner},{"host",frame.host},
            {"members",frame.members},{"ids",*ids},{"c",selected},{"frame",outgoing},{"receipts",acknowledgements()},{"oos_alert",writeBlocked()}};
        auto bytes=envelope.dump();
        if(bytes.size()>40000){interrupted("control_frame_too_large");return;}
        const auto result=api.send(net,&recipient,bytes.data(),unsigned(bytes.size()),33,channel);
        lastSendResult=result;
        if(result!=1){++sendErrors;interrupted("steam_send_pending");return;}
        ++sent;lastSend=now;lastBeat=beat;
        reason=gapSince?"awaiting_original_peer_heartbeat":lostQualification?"target_disqualified_release_only":
            received?"check_native_witness":"awaiting_lobby_peer";
        transferArchive(net,recipient,now);
    }catch(...){interrupted("invalid_platform_frame");}
}
}
