#include "core/native_session.hpp"
#include "core/game_profile.hpp"
#ifdef M56_PRODUCTION
#include "core/p0.hpp"
#ifndef M56_SESSION_FIXTURE
#include "core/steam_pair.hpp"
#endif
#endif
#include "core/m56_evidence.hpp"
#include "core/authority.hpp"
#include <MinHook.h>
#include <atomic>
#include <intrin.h>

namespace ai_player::m56::session {
namespace {
using Update=std::uint64_t(*)(Ptr);
constexpr Ptr server=0x2775a80,peer=0x2775870;
constexpr std::array queries{
    "get_status","get_wars","get_armies","get_fleets","get_economy","get_species","get_research","get_planets",
    "get_government","get_traditions","get_leaders","get_diplomacy","get_galaxy","get_expansion","get_situations","get_events",
    "get_control_state","get_planet_build_options","get_ship_designs","validate_ship_design","get_star_systems","get_colonies",
        "get_army_recruit_options","get_invasion_options","get_ship_design_options","get_colonization_options","get_colony_ship_build_options","get_military_ship_build_options","get_special_expansion_options","get_diplomatic_actions","get_diplomatic_offers","get_claim","get_war_options","get_military_action"};
Ptr base{};
Update original{};
// CSession::Update calls this one-argument, void queue consumer after the
// transport poll. Its role in the session is verified independently below.
using Dispatch=void(*)(Ptr);
constexpr Ptr dispatchRva=0x1c1cf80,dispatchReturn=0x1c1c0d5;
Dispatch originalDispatch{};
std::atomic_bool dispatchInstalled{};
std::atomic<const char*> dispatchState{"not_attempted"},dispatchProfile{"not_checked"},source{"none"};
std::atomic_uint64_t dispatchCalls{},dispatchSuccess{},dispatchLast{};
std::mutex mutex;
Generation generation;
Frame published;
struct Local {
    bool host{},world{},idler{},multiplayer{},loading{},member{};
    Id machine{engine::InvalidId},count{engine::InvalidId};
    std::uint64_t observed{};
    const char* source{"none"};
};
Local localState;
// Sample transport identity before the separate two-human authorization gate.
// Never publish these fields as a Frame. In the MP lobby the game state, the
// idler or the CHuman roster may still be absent.
void observeLocal(Ptr image,Ptr self,const char* origin) noexcept {
    using namespace engine;
    if(!image||!self)return;
    auto now=GetTickCount64();
    {
        std::lock_guard lock(mutex);
        if(localState.observed&&now-localState.observed<250)return;
    }
    auto t=Pointer(self+0x60);
    std::uint8_t host{};
    Local out;
    if(!t||!Read(self+0xa08,host)||host>1||Pointer(t)!=image+(host?server:peer)||
       (host&&Pointer(t+0x88)!=self)||!Read(self+0x94,out.machine)||out.machine==InvalidId)return;
    auto state=Pointer(image+sdk::glob::g_CurrentGameState);
    auto idler=Pointer(image+sdk::glob::g_CurrentInGameIdler);
    out.host=host!=0;out.world=state!=0;out.idler=idler!=0;
    out.loading=Pointer(image+sdk::glob::s_pLoadGameProgress)!=0;
    std::uint8_t mp{};
    out.multiplayer=idler&&Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    Id count{};
    if(state&&Read(state+0x24,count)&&count<=128){
        auto rows=Pointer(state+0x18);
        out.count=count;
        if(rows)for(Id i=0;i<count;++i){
            Id key{};auto human=rows+i*0x68;
            if(Pointer(human)!=image+0x2537f30||!Read(human+sdk::ent::CHuman::machine,key))break;
            if(key==out.machine){out.member=true;break;}
        }
    }
    if(Pointer(self+0x60)!=t||Pointer(t)!=image+(host?server:peer))return;
    out.observed=now;out.source=origin;
    std::lock_guard lock(mutex);
    localState=out;
}
std::atomic_bool installed{},sampled{};
std::atomic_uint32_t nested{};
thread_local bool inside=false;
enum class Reject : unsigned { context,state,idler,mode,loading,transport,role,backlink,count,member,local,changed,none };
constexpr std::array labels{"context","state","idler","mode","loading","transport","role","backlink","count","member","local","changed","none"};
std::atomic_uint64_t callbacks{},successes{},lastCallback{};
std::array<std::atomic_uint64_t,static_cast<unsigned>(Reject::none)> refusals{};
std::atomic<Reject> lastReason{Reject::none},dispatchReason{Reject::none};
std::atomic<const char*> installState{"not_attempted"},profileResult{"not_checked"};
constexpr int notAttempted=-100;
std::atomic_int creation{notAttempted},enabling{notAttempted};
J counters(){
    const auto n=callbacks.load(),ok=successes.load();
    const auto last=static_cast<unsigned>(lastReason.load());
    auto status=[](int code){return code==notAttempted?"not_attempted":MH_StatusToString(static_cast<MH_STATUS>(code));};
    J out={{"install_state",installState.load()},{"profile_result",profileResult.load()},
        {"create_result",status(creation.load())},{"enable_result",status(enabling.load())},
        {"callback_count",n},{"inspect_success",ok},{"last_callback_ms",lastCallback.load()},
        {"session_source",source.load()},{"dispatch_install",dispatchState.load()},
        {"dispatch_profile",dispatchProfile.load()},{"dispatch_callbacks",dispatchCalls.load()},
        {"dispatch_success",dispatchSuccess.load()},{"dispatch_last_ms",dispatchLast.load()},
        {"dispatch_reason",labels[static_cast<unsigned>(dispatchReason.load())]},
        {"session_update_reentries",nested.load()},{"inspect_reason",labels[last]},
        {"callback_state",!installed?"not_installed":!n?"zero_callbacks":
            last!=static_cast<unsigned>(Reject::none)?"inspect_rejected":ok?"inspected":"pending"}};
    for(unsigned i=0;i<refusals.size();++i)out[std::string("reject_")+labels[i]]=refusals[i].load();
    return out;
}
std::optional<Identity> checked(Ptr,Ptr,Reject&) noexcept;
void publish(std::optional<Identity> value,const char* origin="none") noexcept {
    Frame f;
    {
        std::lock_guard lock(mutex);
        source=value?origin:"none";
        f=generation.observe(value);
        if(f==published)return;
        published=f;
    }
    if(f.valid)sampled=true;
    if(sampled)nativeSession(f.host,f.local,f.epoch,f.valid,f.members,origin);
}
void observeUpdate(Ptr image,Ptr self) noexcept {
    ++callbacks;lastCallback=GetTickCount64();
    observeLocal(image,self,"CSession_Update");
    Reject why=Reject::none;
    auto observed=checked(image,self,why);
    if(observed)++successes;else ++refusals[static_cast<unsigned>(why)];
    lastReason=why;
    publish(observed,"CSession_Update");
}
void observeDispatch(Ptr image,Ptr self,Ptr caller) noexcept {
    if(!image||caller!=image+dispatchReturn)return;
    ++dispatchCalls;dispatchLast=GetTickCount64();
    observeLocal(image,self,"CSession_Dispatch");
    Reject why=Reject::none;
    auto observed=checked(image,self,why);
    if(observed)++dispatchSuccess;
    dispatchReason=why;
    // Same identity reducer as update(). A second sighting cannot advance
    // the generation or restore a revoked pairing. No command is submitted.
    publish(observed,"CSession_Dispatch");
}
void dispatch(Ptr self) {
    // A nested Present can cause a second poll inside a day. Never let it
    // authorize a post while the outer native dispatch is still executing.
    static thread_local bool inDispatch=false;
    if(inDispatch||!dispatchInstalled.load(std::memory_order_acquire)||
       reinterpret_cast<Ptr>(_ReturnAddress())!=base+dispatchReturn)return originalDispatch(self);
    inDispatch=true;
    struct Reset {bool& value;~Reset(){value=false;}} reset{inDispatch};
    observeDispatch(base,self,base+dispatchReturn);
#ifdef M56_PRODUCTION
#ifndef M56_SESSION_FIXTURE
    automatic::poll(base,self);
#endif
    p0::dispatch(base);
#ifndef M56_SESSION_FIXTURE
    automatic::checkpoint();
#endif
#endif
    originalDispatch(self);
}
std::uint64_t update(Ptr self){
    if(inside){++nested;return original(self);}
    inside=true;
    // Observe only at the engine's serial update boundary, before native
    // dispatch. The original retains sole ownership of commands and ordering.
    if(installed.load(std::memory_order_acquire)){
        observeUpdate(base,self);
    }
    const auto result=original(self);
    inside=false;
    return result;
}
}
namespace {
const char* transportFailure(Ptr image) noexcept {
    using engine::Pointer;
    static_assert(sdk::kExeTimestamp==0x6B12A621 && sdk::fn::CSession_Update==0x1C1BEB0);
    if(!image)return "image_missing";
    if(Pointer(image+server+0x28)!=image+0x1ca5b10)return "server_post";
    if(Pointer(image+server+0xf0)!=image+0x1ca8d30)return "server_broadcast";
    if(Pointer(image+peer+0x30)!=image+0x1cab980)return "peer_receive";
    if(Pointer(image+peer+0xf0)!=image+0x1726a0)return "peer_dispatch";
    return nullptr;
}
const char* profileFailure(Ptr image) noexcept {
    if(auto why=transportFailure(image))return why;
    if(engine::Pointer(image+sdk::fn::CSession_Update)!=0x81485708245C8948ULL)return "update_signature";
    return nullptr;
}
const char* dispatchFailure(Ptr image) noexcept {
    if(auto why=transportFailure(image))return why;
    // 4.6.2 command-core.asm 2194-2201 and network_session.asm 3054+.
    // An incompatible dispatch entry or a changed session call site is not
    // chained. No dependency on a foreign detour or inferred session address.
    const auto exact=[image](Ptr at,std::initializer_list<unsigned char> bytes){
        unsigned char data[32]{};
        return bytes.size()<=sizeof data&&engine::Copy(data,image+at,bytes.size())&&
            std::memcmp(data,bytes.begin(),bytes.size())==0;
    };
    if(!exact(dispatchRva,{0x48,0x89,0x5c,0x24,0x20,0x55,0x56,0x57,0x41,0x54,0x41,0x55,0x41,0x56,0x41,0x57}))
        return "dispatch_signature";
    if(!exact(0x1c1c0c1,{0x48,0x8b,0x4f,0x60,0x48,0x8b,0x01,0x33,0xd2,0xff,0x50,0x30,0x48,0x8b,0xcf,
        0xe8,0xab,0x0e,0,0,0x48,0x8b,0xcf,0xe8,0xa3,0x18,0,0}))return "dispatch_caller";
    if(!exact(0x1c1cf9f,{0x4c,0x8b,0xf1})||!exact(0x1c1cfc9,{0x48,0x8b,0x59,0x60})||
        !exact(0x1c1cfe5,{0x48,0x8b,0x83,0xb0,0,0,0})||
        !exact(0x1c1d270,{0xff,0x50,0x40})||!exact(0x1c1d668,{0xff,0x50,0x48}))return "dispatch_body";
    return nullptr;
}
std::optional<Identity> checked(Ptr image,Ptr native,Reject& why) noexcept {
    using namespace engine;
    auto reject=[&](Reject value){why=value;return std::nullopt;};
    if(!image||!native)return reject(Reject::context);
    const auto state=Pointer(image+sdk::glob::g_CurrentGameState);
    const auto idler=Pointer(image+sdk::glob::g_CurrentInGameIdler);
    std::uint8_t mp{},host{};
    Ptr loading{};
    if(!state)return reject(Reject::state);
    if(!idler)return reject(Reject::idler);
    if(!Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp)||mp!=1)return reject(Reject::mode);
    if(!Read(image+sdk::glob::s_pLoadGameProgress,loading)||loading)return reject(Reject::loading);
    const auto t=Pointer(native+0x60),vt=Pointer(t);
    Frame f;
    if(!t||!vt)return reject(Reject::transport);
    if(!Read(native+0x94,f.local)||f.local==InvalidId)return reject(Reject::local);
    if(!Read(native+0xa08,host)||host>1)return reject(Reject::role);
    if(vt!=image+(host?server:peer))return reject(Reject::transport);
    // The server transport is also checked in the native AI drain. The
    // client's back pointer does not have an established layout in this build.
    if(host&&Pointer(t+0x88)!=native)return reject(Reject::backlink);
    Id count{};
    const auto rows=Pointer(state+0x18);
    if(!rows||!Read(state+0x24,count)||count!=2)return reject(Reject::count);
    for(Id i=0;i<count;i++){
        const auto h=rows+i*0x68;
        if(Pointer(h)!=image+0x2537f30||!Read(h+sdk::ent::CHuman::machine,f.members[i])||
           f.members[i]==InvalidId)return reject(Reject::member);
    }
    const auto initial=f.members;
    std::sort(f.members.begin(),f.members.end());
    if(f.members[0]==f.members[1]||!std::binary_search(f.members.begin(),f.members.end(),f.local))return reject(Reject::local);
    Id local{};std::uint8_t role{};
    if(Pointer(state+0x18)!=rows||Pointer(native+0x60)!=t||Pointer(t)!=vt||
       !Read(native+0x94,local)||local!=f.local||!Read(native+0xa08,role)||role!=host||
       !Read(state+0x24,count)||count!=2||Pointer(image+sdk::glob::g_CurrentGameState)!=state||
       Pointer(image+sdk::glob::g_CurrentInGameIdler)!=idler)return reject(Reject::changed);
    for(Id i=0;i<2;++i){
        const auto h=rows+i*0x68;
        Id key{};
        if(Pointer(h)!=image+0x2537f30||!Read(h+sdk::ent::CHuman::machine,key)||key!=initial[i])
            return reject(Reject::changed);
    }
    if((host&&Pointer(t+0x88)!=native)||!Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp)||mp!=1||
        !Read(image+sdk::glob::s_pLoadGameProgress,loading)||loading)return reject(Reject::changed);
    f.host=host==1;f.valid=true;
    return Identity{native,t,state,idler,rows,f};
}
}
#if defined(M56_SESSION_FIXTURE) && !defined(M56_PRODUCTION)
void sampleBuffer(Ptr image,Ptr self) noexcept {observeUpdate(image,self);}
void sampleDispatchBuffer(Ptr image,Ptr self,Ptr caller) noexcept {observeDispatch(image,self,caller);}
#endif
bool profile(Ptr image) noexcept {return !profileFailure(image);}
bool dispatchSupported(Ptr image) noexcept {return !dispatchFailure(image);}
std::optional<Identity> inspect(Ptr image,Ptr native) noexcept {
    Reject why=Reject::none;return checked(image,native,why);
}
namespace {
void installUpdate() noexcept {
    if(auto why=profileFailure(base)){profileResult=why;installState="profile_failed";return;}
    profileResult="ok";
    auto address=reinterpret_cast<void*>(base+sdk::fn::CSession_Update);
    creation=MH_CreateHook(address,reinterpret_cast<void*>(&update),reinterpret_cast<void**>(&original));
    if(creation!=MH_OK){installState="create_failed";return;}
    enabling=MH_EnableHook(address);
    if(enabling!=MH_OK){MH_RemoveHook(address);installState="enable_failed";return;}
    installed=true;installState="enabled";
}
void installDispatch() noexcept {
    if(auto why=dispatchFailure(base)){dispatchProfile=why;dispatchState="profile_failed";return;}
    dispatchProfile="ok";
    auto address=reinterpret_cast<void*>(base+dispatchRva);
    if(MH_CreateHook(address,reinterpret_cast<void*>(&dispatch),reinterpret_cast<void**>(&originalDispatch))!=MH_OK){
        dispatchState="create_failed";return;
    }
    if(MH_EnableHook(address)!=MH_OK){
        MH_RemoveHook(address);dispatchState="enable_failed";return;
    }
    dispatchInstalled=true;dispatchState="enabled";
}
}
bool install(bool observerReady) noexcept {
    if(installed||dispatchInstalled)return true;
    if(!observerReady){
        installState="observer_unavailable";
        dispatchState="observer_unavailable";
    }else{
        base=reinterpret_cast<Ptr>(GetModuleHandleW(nullptr));
        installUpdate();
        installDispatch();
    }
    sessionDiagnostics(&counters);
    return installed||dispatchInstalled;
}
void remove() noexcept {
    if(dispatchInstalled.exchange(false))MH_DisableHook(reinterpret_cast<void*>(base+dispatchRva));
    if(installed.exchange(false))MH_DisableHook(reinterpret_cast<void*>(base+sdk::fn::CSession_Update));
    // Keep the trampoline allocated for any callback already forwarding.
}
void revoke() noexcept {
#ifdef M56_PRODUCTION
    p0::invalidate();
#endif
    {std::lock_guard lock(mutex);localState={};}
    publish({});
}
Frame current() noexcept {std::lock_guard lock(mutex);return published;}
J localObservation(){
    Local s;
    {std::lock_guard lock(mutex);s=localState;}
    if(!s.observed||GetTickCount64()-s.observed>2000)
        return {{"observed",false},{"source","none"}};
    return {{"observed",true},{"source",s.source},{"role",s.host?"Host":"Peer"},
        {"local_machine",s.machine},{"roster_count",s.count==engine::InvalidId?J(nullptr):J(s.count)},
        {"local_member",s.member},{"world",s.world},{"idler",s.idler},
        {"multiplayer",s.multiplayer},{"loading",s.loading},{"authority",false}};
}
bool peerSource(Ptr transport,Id key) noexcept {
    std::lock_guard lock(mutex);
    return generation.peerSource(transport,key);
}
std::optional<Id> resolve(Ptr image,const Frame& f,const std::string& session) noexcept {
    if(!f.identified()||!f.host||session.empty())return {};
    auto c=pairedRead(image,session,f.epoch,f.local,f.members);
    if(!c||!authority::Actor(image,*c,engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,*c)))return {};
    // During production publishing, never consume a frame that changed
    // while the SDK actor and roster were being re-read.
    if(current()!=f)return {};
    return c;
}
bool canRead(const Frame& f,Id country,std::string_view method,bool paired){
    return f.identified()&&f.host&&country!=engine::InvalidId&&paired&&
        std::ranges::any_of(queries,[&](const char* q){return method==q;});
}
J readiness(const Frame& f,Id country,std::string_view method,bool paired){
    const bool read=std::ranges::any_of(queries,[&](const char* q){return method==q;});
    const bool eligible=canRead(f,country,method,paired);
    const char* why=!f.identified()?"native_session_unverified":!f.host?"native_host_required":
        !paired||country==engine::InvalidId?"paired_ai_authority_required":
        !read?"paired_read_only_use_separate_p0_authorization":"native_host_paired_read";
    return {{"build_id",Build},{"mode","multiplayer"},{"method",method},{"implemented",read},
        {"experiment_eligible",eligible},{"runtime_verified",false},{"production_supported",false},
        {"native_session_epoch",f.epoch},{"writes_allowed",false},{"reason",why}};
}
J report(){
    auto f=current();
    return {{"route","B"},{"build_id",Build},{"mp_supported",false},{"plugin_version",peer_compatibility::kPluginVersion},
       {"capability_version",peer_compatibility::kCapabilityVersion},{"protocol_version",1},{"exe_timestamp",game_profile::kTimestampText},
       {"host_verified",f.valid},{"is_host",f.valid?J(f.host):J(nullptr)},{"host_authorized",false},
       {"native_local_observation",localObservation()},
       {"session_diagnostic",counters()},{"qualification",qualification()},{"session_hook",installed.load()},{"dispatch_hook",dispatchInstalled.load()},{"session_update_reentries",nested.load()},
       {"native_session_epoch",f.epoch},{"native_member_count",f.valid?J(2):J(nullptr)},
       {"peer_evidence","native_membership_only"},{"connection_verified",false},{"peers_compatible",nullptr},
       {"out_of_sync",nullptr},{"world_verified",false},{"lockstep_verified",false},{"suppression_replicated",false},
       {"common_release_confirmed",nullptr},{"writes_allowed",false},
       {"reason",!f.valid?"native_session_unverified":!f.host?"native_host_required":"common_world_and_control_unverified"}};
}
}
