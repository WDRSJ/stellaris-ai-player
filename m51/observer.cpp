#include "profile.hpp"
#include "core/observer_mode.hpp"
#include "sync_guard.hpp"
#include "snapshot.hpp"
#include "observed_build.hpp"
#include "observed_command.hpp"
#include <MinHook.h>
#include <intrin.h>
#include <atomic>
#include <string>
#include <set>
#include <mutex>
#include <optional>
#include <stdexcept>

#ifndef M51_TEST_CALLBACKS
#include "core/m56_evidence.hpp"
#include "core/native_session.hpp"
#ifdef M56_PRODUCTION
#include "core/p0_submit.hpp"
#include "core/steam_pair.hpp"
#include "core/p0_effects.hpp"
#include "core/p0.hpp"
#include "core/p0_business.hpp"
#include "domains/recruit_orders.hpp"
#endif
#endif
// A shared host uses the runtime's hooks for AI posting, automation and load.
namespace m51::observer {
using namespace ai_player::engine;
using J=nlohmann::json;
Address image{};
using sync::Fault;
sync::StopLatch latch;
std::atomic<Address> game{},owner_idler{},game_idler{},session_ptr{};
std::atomic<U> last_date{};
std::atomic<U> last_tick{};
std::atomic_bool armed{};
#ifdef M51_TEST_CALLBACKS
HANDLE output=INVALID_HANDLE_VALUE;
std::mutex lock;
std::size_t total{};
constexpr std::size_t limit=32*1024*1024;
bool write_locked(const std::string& s) noexcept {
    DWORD n{};
    if(s.size()>1024*1024 || !WriteFile(output,s.data(),static_cast<DWORD>(s.size()),&n,nullptr) ||
       n!=s.size()) {
        armed=false;
        latch.trip(Fault::unavailable);
        OutputDebugStringA("M5.1 observer stopped: log I/O failure");
        return false;
    }
    total+=s.size();
    return true;
}
#endif
void stop(const char* reason,Fault cause=Fault::unavailable) noexcept {
    if(!armed.exchange(false)) return;
    latch.trip(cause);
#ifndef M51_TEST_CALLBACKS
    try{
        ai_player::m56::trace("stopped",{{"reason",reason}});
        ai_player::m56::raw({{"event","stop"},{"reason",reason}});
    }catch(...){ai_player::m56::fault();}
#else
    try {
        std::lock_guard guard(lock);
        write_locked(J{{"event","stop"},{"reason",reason}}.dump()+"\n");
    } catch(...) {OutputDebugStringA("M5.1 observer stopped");}
#endif
}
void stop(Fault why) noexcept {stop(sync::reason(why),why);}
J stats() {return metrics.values();}
void publishCounters(bool force=false) {
#ifndef M51_TEST_CALLBACKS
    static std::atomic_uint64_t last{};
    // Collapse counters without issuing a row per tick or per filtered command.
    const auto now=GetTickCount64();
    auto prior=last.load();
    if(!force&&(now<prior+1000||!last.compare_exchange_strong(prior,now)))return;
    ai_player::m56::trace("observer_stats",metrics.values());
#else
    (void)force;
#endif
}
void emit(const J& row) {
    if(row.at("event")!="tick")++metrics.raw;
#ifndef M51_TEST_CALLBACKS
    ai_player::m56::observeRow(row);
#else
    auto s=row.dump()+"\n";
    {
        std::lock_guard guard(lock);
        if(!armed) return;
        if(total+s.size()<=limit && s.size()<1024*1024) { write_locked(s); return; }
    }
    stop("trace_limit");
#endif
}
template<class T=U> T get(Address where) {
    T value{};
    if(!Read(where,value)) throw std::runtime_error("read");
    return value;
}
Address current() noexcept {
    auto idler=Pointer(image+sdk::glob::g_CurrentInGameIdler);
    Address loading{};
    std::uint8_t mp{};
    if(!idler || !Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp) || mp!=1 ||
       !Read(image+sdk::glob::s_pLoadGameProgress,loading) || loading) return 0;
    return Pointer(image+sdk::glob::g_CurrentGameState);
}
template<class F> void sample(F&& f) noexcept {
    if(!armed || latch.stopped() || !game.load()) return;
    try {
        const auto state=current();
        if(!state || state!=game.load() || Pointer(image+sdk::glob::g_CurrentIdler)!=owner_idler ||
           Pointer(image+sdk::glob::g_CurrentInGameIdler)!=game_idler ||
           get(state+sdk::rt::CGameState_date_hours)<last_date.load()) {
            stop(Fault::session_changed);return;
        }
        f();
    } catch(...) {stop("unreadable_evidence");}
}
Lane lane(U country,U peer,Lane whenPeer) {
    return country!=InvalidId&&country==peer?whenPeer:Lane::background;
}
bool allow(U country,U n=1) {
#ifndef M51_TEST_CALLBACKS
    if(country!=InvalidId&&country==ai_player::m56::targetCountry())return true;
    return metrics.reserve(GetTickCount64(),n,lane(country,ai_player::m56::peerCountry(),Lane::peerBuild));
#else
    return metrics.reserve(GetTickCount64(),n);
#endif
}
bool allowCategory(const J& value,U n=1){
#ifndef M51_TEST_CALLBACKS
    const auto actor=value.contains("fleet_id")?value.value("scope_country",InvalidId):InvalidId;
    return metrics.reserve(GetTickCount64(),n,lane(actor,ai_player::m56::peerCountry(),Lane::peerMove));
#else
    return metrics.reserve(GetTickCount64(),n);
#endif
}
std::optional<J> row(const char* event,Address cmd,bool required=false) {
    ++metrics.hits;
    if(Pointer(cmd)!=image+build::kVtableRva) return {};
    ++metrics.builds;
    U country=InvalidId,queue=InvalidId,source{},serial{};
    std::uint8_t ai{};
    std::uint16_t header{};
    const bool hasCountry=Read(cmd+build::country,country)&&country!=InvalidId;
    const U need=std::string_view(event)=="execute"?2:1;
    if(!required&&!allow(country,need))return {};
    const auto action=Pointer(cmd+0x20);
    const auto table=Pointer(action);
    J fields{{"build_type",payload::kind(image,table)}};
    auto reject=[&](const char* reason) -> std::optional<J> {
        if(std::string_view(reason).ends_with("not_profiled"))++metrics.unsupported;
        else ++metrics.unreadable;
        // Even a malformed command targeting C is only a bounded diagnostic.
#ifndef M51_TEST_CALLBACKS
        if(hasCountry&&country==ai_player::m56::targetCountry()&&!metrics.reserve(GetTickCount64(),1,Lane::background))return {};
#endif
        J d{{"event","build_diagnostic"},{"stage",event},{"reason",reason},{"build_type",fields.at("build_type")},
            {"prev_tick",last_tick.load()}};
        if(hasCountry)d["country"]=country;
        if(queue!=InvalidId)d["queue"]=queue;
        emit(d);
        return {};
    };
    if(!hasCountry||!Read(cmd+build::queue,queue)||queue==InvalidId||
       !Read(cmd+0x18,serial)||!Read(cmd+8,source)||!Read(cmd+0x16,ai)||!Read(cmd+0x12,header))
        return reject("build_header_unreadable");
    if(auto why=payload::inspect(image,action,fields,false))return reject(why);
    if(required)fields.erase("diagnostic_only");
    if(!required&&fields.contains("starbase_id")&&hasCountry){
#ifndef M51_TEST_CALLBACKS
        if(country==ai_player::m56::targetCountry()&&!metrics.reserve(GetTickCount64(),need,Lane::background))return {};
#endif
    }
    fields.update({{"event",event},{"serial",serial},{"source",source},{"ai",ai},{"header_12",header},
                   {"country",country},{"queue",queue},{"prev_tick",last_tick.load()},
                   {"date",get((required?current():game.load())+sdk::rt::CGameState_date_hours)}});
    return fields;
}
enum class Stage { broadcast, receive };
void note(Stage stage,Address cmd) noexcept {
    sample([&]{
        const auto table=Pointer(cmd);
        const auto* event=stage==Stage::broadcast?"broadcast":"receive";
        if(table==image+build::kVtableRva) {
            if(auto r=row(event,cmd)) emit(*r);
            return;
        }
        ++metrics.hits;
        const auto tick=last_tick.load();
        if(!tick)return;
        for(const auto& type:categories) if(table==image+type.table) {
            ++metrics.categories;
            if(!slots(image,image,type)){++metrics.unreadable;return;}
            auto value=categoryRow(image,cmd,type,event,tick);
            if(allowCategory(value))emit(value);
            return;
        }
    });
}

// Match only the serial session call sites. Take no ownership of a command.
// All hook wrappers forward exactly once, even if the observer is disarmed.
using One=void(*)(Address);
using Two=void(*)(Address,Address);
using Membership=void(*)(Address,U);
using Leave=U(*)(Address,U); // 1C1C889 returns EAX, consumed at 1CA6946.
using Decode=Address(*)(Address,U);
using Check=bool(*)(Address,Address);
using AutoCheck=bool(*)(Address,Address,Address,Address,Address,Address,Address,Address);
One tick{},execute{},oos{},resync{},rebuild{},new_game{},saved_game{};
Two candidate{},origin{},peerOrigin{},broadcast{};
Membership join{};
Leave leave{};
Check validate{};
Decode decode{};
AutoCheck automatic{};
#define CALLER_RVA (reinterpret_cast<Address>(_ReturnAddress())-image)
// Only called at the serial session boundary. Publish game last so AI workers
// never observe a half-initialized identity.
struct NativeStep {
    Address state{};
    U day{},sub{},hours{};
    U value() const noexcept {
        return state && sub<10 && day<=(INT32_MAX-9)/10 ? day*10+sub : 0;
    }
};
NativeStep frontier() noexcept {
    NativeStep n{current()};
    if(!n.state||!Read(n.state+sdk::rt::CGameState_elapsed_days,n.day)||
       !Read(n.state+sdk::rt::CGameState_step_in_day,n.sub)||
       !Read(n.state+sdk::rt::CGameState_date_hours,n.hours))return {};
    return n;
}
void observe_tick(Address c,NativeStep before={},NativeStep after={}) noexcept {
    try {
        const auto state=current();
        if(!game.load() && state) {
            owner_idler=Pointer(image+sdk::glob::g_CurrentIdler);
            game_idler=Pointer(image+sdk::glob::g_CurrentInGameIdler);
            if(!owner_idler || !game_idler || GetModuleHandleW(L"m51_observer.dll")) {
                stop("invalid_context_or_co_load");return;
            }
            game=state;
        }
        sample([&]{
            if(Pointer(c)!=image+sdk::cmd::tick::kVtableRva) {stop("invalid_tick");return;}
            const U serial=get(c+0x18);
            if(!serial || serial==last_tick.load()) {stop(Fault::inconsistent);return;}
            last_date=get(state+sdk::rt::CGameState_date_hours);
            last_tick=serial;
            // 4.6.2 A707F1/A70849/A708A2/A708A9 read count, data, tick and stride.
            // Command serial at +18 is not an engine tick.
#if defined(M56_PRODUCTION) && !defined(M51_TEST_CALLBACKS)
            if(before.state&&before.state==state&&after.state==state&&before.value()&&
               after.value()==before.value()+1&&after.sub&&after.hours==before.hours&&after.hours==last_date.load()){
                ai_player::m56::p0::NativeStep r{serial,after.hours,after.value()};
                U count{};auto block=Pointer(c+sdk::cmd::tick::player_ticks);
                bool complete=block&&Read(c+0x4c,count)&&count==2;
                for(U i=0;complete&&i<2;i++){
                    complete=Read(block+16*i+sdk::ent::CTurnTickCommand_CPlayerCurrentTick::player,r.members[i])&&
                        Read(block+16*i+sdk::ent::CTurnTickCommand_CPlayerCurrentTick::tick,r.progress[i])&&
                        r.progress[i]<=INT32_MAX;
                }
                if(complete&&ai_player::m56::p0::interior(image,r))return;
            }
#endif
            J players=J::array(), common=nullptr;
            U n{};
            auto table=Pointer(c+sdk::cmd::tick::player_ticks);
            if(table && Read(c+0x4c,n)&&n&&n<=256) {
                bool all=true;U first{};std::set<U> keys;
                for(U i=0;i<n;++i){
                    U player{},turn{};
                    if(!Read(table+16*i+sdk::ent::CTurnTickCommand_CPlayerCurrentTick::player,player)||
                       !Read(table+16*i+sdk::ent::CTurnTickCommand_CPlayerCurrentTick::tick,turn)||turn>0x7fffffffU){all=false;break;}
                    if(player==UINT32_MAX||!keys.insert(player).second)all=false;
                    if(!i)first=turn;
                    else if(turn!=first)all=false;
                    players.push_back({{"player",player},{"tick",turn}});
                }
                if(all && n>=2)common=first;
            }
            publishCounters();
            J row={{"event","tick"},{"serial",serial},{"date",last_date.load()},{"player_ticks",players},{"common_tick",common}};
            if(before.state){
                if(before.state!=state||after.state!=state||!before.value()||after.value()!=before.value()+1||
                   after.hours!=before.hours+(after.sub?0:24)||after.hours!=last_date.load()){
                    stop("native_step_discontinuity");return;
                }
                row.update({{"step_before",before.value()},{"step_after",after.value()},
                            {"hours_before",before.hours},{"phase","execute_return"}});
            }
            emit(row);
        });
    } catch(...) {stop("tick_read");}
}
void on_tick(Address c) {
#if defined(M56_PRODUCTION) && !defined(M51_TEST_CALLBACKS)
    // +48 returns to 1C1D66B before the session reads serial and retires c.
    // HandleTurnTick includes joins, date rollover, AI and daily/monthly work.
    const bool observe=armed && CALLER_RVA==0x1C1D66B;
    const auto before=observe?frontier():NativeStep{};
    tick(c);
    if(observe&&armed&&before.state)observe_tick(c,before,frontier());
#else
    if(armed && CALLER_RVA==0x1C1D66B) observe_tick(c);
    tick(c);
#endif
}
void candidate_sample(Address ai,Address c,Address caller) noexcept {
    if(!armed||caller<image)return;
    const auto ret=caller-image;
    if(ret==0xD00A43 || ret==0xD00A96 || ret==0xCFFE23) {
        sample([&]{
            if(auto r=row("ai_candidate",c)) {
                (*r)["return_rva"]=ret;
                (*r)["ai_country"]=get(ai+0x3A0);
                (*r)["rng_count"]=get(ai+0x49C);
                (*r)["rng_seed"]=get(ai+0x4A0);
                emit(*r);
            }
        });
    }
}
void on_candidate(Address ai,Address c) {
    candidate_sample(ai,c,reinterpret_cast<Address>(_ReturnAddress()));
    candidate(ai,c);
}
void automation_sample(Address co,Address country,Address q,Address caller,bool ok) noexcept {
    if(!armed||caller<image)return;
    const auto ret=caller-image;
    if(ret==0xFA0C10||ret==0xFA1370) sample([&]{
        ++metrics.hits;
        const auto owner=get(country+sdk::rt::CCountry_id);
        if(!allow(owner))return;
        const auto colony=get(co+sdk::rt::CColony_id),queue=get(q+sdk::rt::CConstructionQueue_id);
        const auto type=ret==0xFA0C10?"district":"building";
        if(owner==InvalidId||colony==InvalidId||queue==InvalidId){
            ++metrics.unreadable;
#ifndef M51_TEST_CALLBACKS
            if(owner!=InvalidId&&owner==ai_player::m56::targetCountry()&&!metrics.reserve(GetTickCount64(),1,Lane::background))return;
#endif
            J d={{"event","build_diagnostic"},{"stage","automation"},{"build_type",type},{"reason","automation_reference_unreadable"}};
            if(owner!=InvalidId)d["country"]=owner;
            emit(d);return;
        }
        emit({{"event","automation"},{"build_type",type},{"prev_tick",last_tick.load()},{"valid",ok},
              {"colony",colony},{"country",owner},{"queue",queue}});
    });
}
bool on_auto(Address co,Address country,Address q,Address b,Address a,Address up,Address cost,Address out) {
    const bool ok=automatic(co,country,q,b,a,up,cost,out);
    automation_sample(co,country,q,reinterpret_cast<Address>(_ReturnAddress()),ok);
    return ok;
}
template<typename Match>
void originObservationWith(Address t,Address c,const char* stage,bool peer,Match matchesPeer) {
    auto r=row(stage,c);
    if(!r){
        const auto vt=Pointer(c);
        for(std::size_t i=0;i<categories.size();++i){
            auto& item=categories[i];
            if(vt!=image+item.table||!extended(image,image,item))continue;
            ++metrics.categories;
            r=categoryRow(image,c,item,stage,last_tick.load(),true);
            if(!allowCategory(*r))return;
            if(!r->contains("source")){emit(*r);return;}
            break;
        }
    }
    if(!r)return;
    // The legacy raw build serial is an unassigned field here. Never
    // expose it as a current sequence, even if its bits are nonzero.
    (*r)["current_serial_known"]=false;
    if(peer){
        // CSession::Post assigned +08 before this transport call. The
        // caller is not necessarily a UI button. No +18 is attributed yet.
        const auto key=r->at("source").get<U>();
        const bool verified=Pointer(t)==image+0x2775870&&matchesPeer(t,key);
        (*r)["source_verified"]=verified;
        if(verified)++metrics.verified;
        else (*r)["reason"]="peer_context_unverified";
        emit(*r);return;
    }
    const auto session=Pointer(t+0x88);
    U local{};std::uint8_t host{};
    if(Pointer(t)!=image+0x2775A80||!session||Pointer(session+0x60)!=t||
       !Read(session+0x94,local)||local==InvalidId||local!=r->at("source")||
       !Read(session+0xA08,host)||host!=1) {
        (*r)["source_verified"]=false;
        (*r)["reason"]="server_context_unverified";
        emit(*r);
        stop("server_context_unverified");return;
    }
    Address first=0;
    if(!session_ptr.compare_exchange_strong(first,session)&&first!=session) {
        stop(Fault::session_changed);return;
    }
    (*r)["source_verified"]=true;
    ++metrics.verified;
    emit(*r);
}
void originObservation(Address t,Address c,const char* stage) {
    originObservationWith(t,c,stage,false,[](Address,U){return false;});
}
#ifndef M51_TEST_CALLBACKS
void on_peer_origin(Address t,Address c) {
    if(CALLER_RVA==0x1C1BE90){
#ifdef M56_PRODUCTION
        if(c)ai_player::m56::automatic::observeCommand(image,c);
#endif
        sample([&]{originObservationWith(t,c,"ui_post",true,ai_player::m56::session::peerSource);});
    }
    peerOrigin(t,c);
}
#endif
void on_origin(Address t,Address c) {
    const auto ret=CALLER_RVA;
#ifdef M56_PRODUCTION
    if(c&&(ret==0x30189D||ret==0x1C1BE90))ai_player::m56::automatic::observeCommand(image,c);
    if(ret==0x30189D)ai_player::m56::submission::origin(c);
#endif
    if(ret==0x30189D||ret==0x1C1BE90)
        sample([&]{originObservation(t,c,ret==0x30189D?"ai_drain":"ui_post");});
    origin(t,c);
}
void on_broadcast(Address t,Address c) {
    if(CALLER_RVA==0x1C1D65A) {
#ifdef M56_PRODUCTION
        if(c)ai_player::m56::automatic::observeCommand(image,c);
        ai_player::m56::submission::broadcast(c);
#endif
        note(Stage::broadcast,c);
    }
    broadcast(t,c);
}
Address on_receive(Address data,U size) {
    const auto ret=CALLER_RVA;
    auto c=decode(data,size);
    if(c && ret==0x1CACDE6) {
#ifdef M56_PRODUCTION
        ai_player::m56::automatic::observeCommand(image,c);
        ai_player::m56::submission::receive(c);
#endif
        note(Stage::receive,c);
    }
    return c;
}
bool on_validate(Address c,Address reason) {
    const auto ret=CALLER_RVA;
    bool ok=validate(c,reason);
    if(ret==0x1C1D273) sample([&]{
        if(auto r=row("validate",c)) { (*r)["valid"]=ok;emit(*r); }
    });
    return ok;
}
J inventory(const J& r) {
#ifdef M51_TEST_CALLBACKS
    return snapshot(image,r.at("country").get<U>(),r.value("colony",InvalidId),r.at("queue").get<U>(),
                    r.at("build_type")=="army",r.value("starbase_id",InvalidId));
#else
    return capture_snapshot(image,r.at("country").get<U>(),r.value("colony",InvalidId),r.at("queue").get<U>(),
                    r.at("build_type")=="army",r.value("starbase_id",InvalidId));
#endif
}
void on_execute(Address c) {
    std::optional<J> event;
    const bool serial=CALLER_RVA==0x1C1D66B;
    bool required=false;
#ifdef M56_PRODUCTION
    required=serial&&ai_player::m56::submission::expectsBuild(c);
    auto station=required?ai_player::m56::effects::beginStation(c):std::function<void()>{};
    if(station){execute(c);station();return;}
#endif
    auto before=[&]{
        event=row("execute",c,required);
        if(event) {
            auto at=GetTickCount64();(*event)["before"]=inventory(*event);
            (*event)["before"]["capture_ms"]=at;
        }
    };
    // A receipt for a submitted command does not depend on diagnostic
    // admission, trace lifetime, file quota or a prior daily projection.
    if(required){try{before();}catch(...){event.reset();}}
    else if(serial)sample(before);
    execute(c); // native slot 9 owns the buildable from here. Do not dereference c again.
    if(!event)return;
    auto after=[&]{
        auto at=GetTickCount64();(*event)["after"]=inventory(*event);
        (*event)["after"]["capture_ms"]=at;
        if(!event->at("before").at("valid").get<bool>()||!event->at("after").at("valid").get<bool>())++metrics.unreadable;
        payload::reconcile(*event);
#ifdef M56_PRODUCTION
        if(required)ai_player::m56::submission::executed(*event);
#endif
    };
    if(required){
        try{after();}catch(...){return;}
        sample([&]{emit(*event);});
    }else sample([&]{after();emit(*event);});
}
// Optional passive execution observers for the profiled subset only. Observe
// command fields before the game takes ownership, and re-resolve by ID after
// execution. A command can reorder or leave a fleet in transit. Neither an
// order snapshot nor event history constitutes a grant or completion signal.
std::array<One,entryBytes.size()> forwardExecution{};
template<std::size_t index>
void categoryExecution(Address c,bool sessionCall) {
    std::optional<J> event,before;
    if(armed&&sessionCall)sample([&]{
        ++metrics.hits;
        const auto& item=categories[index];
        if(Pointer(c)!=image+item.table||!extended(image,image,item)||!last_tick.load())return;
        ++metrics.categories;
        const auto captured=GetTickCount64();
        auto value=categoryRow(image,c,item,"execute_before",last_tick.load());
        if(!allowCategory(value,2))return;
        if(!value.contains("sequence")){emit(value);return;}
        before=value;
        (*before)["capture_ms"]=captured;
        observeResult(image,game.load(),*before);
        event=std::move(value);
    });
#ifdef M56_PRODUCTION
    ai_player::m56::missions::Ticket mission{};
    if constexpr(index==0||index==2)if(sessionCall)mission=ai_player::m56::missions::before(c);
#endif
    forwardExecution[index](c);
#ifdef M56_PRODUCTION
    if constexpr(index==0||index==2)if(mission.bit)ai_player::m56::missions::after(mission);
#endif
    if(event)sample([&]{
        (*event)["stage"]="execute_after";
        (*event)["capture_ms"]=GetTickCount64();
        observeResult(image,game.load(),*event);
        // Reserve both records before the native call. Publish together
        // after it. Neither an evidence lock nor c spans that call.
#ifndef M51_TEST_CALLBACKS
        metrics.raw+=2;
        ai_player::m56::observePair(*before,*event);
#else
        emit(*before);emit(*event);
#endif
    });
}
template<std::size_t index>
void on_category_execution(Address c) {categoryExecution<index>(c,CALLER_RVA==0x1C1D66B);}
void on_oos(Address c) { stop(Fault::oos);oos(c); }
void on_resync(Address c) { stop(Fault::resync);resync(c); }
U on_leave(Address s,U k) { if(game.load()) stop(Fault::member_removed);return leave(s,k); }
void on_join(Address s,U k) { if(game.load()) stop(Fault::member_added);join(s,k); }
void on_rebuild(Address s) { if(game.load()) stop(Fault::session_rebuild);rebuild(s); }
void on_new_game(Address s) { if(game.load()) stop(Fault::session_changed);new_game(s); }
void on_saved_game(Address s) { if(game.load()) stop(Fault::session_changed);saved_game(s); }
#undef CALLER_RVA

#ifdef M51_TEST_CALLBACKS
} // namespace m51::observer
#else
struct Hook {void* replacement;void** original;};
template<class F> Hook hook(F detour,F& trampoline){
    return {reinterpret_cast<void*>(detour),reinterpret_cast<void**>(&trampoline)};
}
bool install(bool shared) {
    const std::array hooks{
        hook(on_candidate,candidate),hook(on_auto,automatic),hook(on_origin,origin),
        hook(on_broadcast,broadcast),hook(on_receive,decode),hook(on_validate,validate),
        hook(on_execute,execute),hook(on_tick,tick),hook(on_oos,oos),hook(on_resync,resync),
        hook(on_leave,leave),hook(on_join,join),hook(on_rebuild,rebuild),
        hook(on_new_game,new_game),hook(on_saved_game,saved_game)};
    static_assert(hooks.size()==targets.size());
    if(!shared && MH_Initialize()!=MH_OK) return false;
    for(std::size_t i=0;i<hooks.size();++i) {
        if(shared && (i<2 || i>=13)) continue;
#ifdef M56_PRODUCTION
        // The P0 decision hook also samples automation, as on Host.
        if(!shared && i==1 && ai_player::m56::p0Round())continue;
#endif
        void* address=reinterpret_cast<void*>(image+targets[i]);
        if(MH_CreateHook(address,hooks[i].replacement,hooks[i].original)!=MH_OK ||
           MH_QueueEnableHook(address)!=MH_OK) {
               if(!shared)MH_Uninitialize();
               else for(std::size_t j=2;j<i;++j)MH_RemoveHook(reinterpret_cast<void*>(image+targets[j]));
               return false;
           }
    }
    if(MH_ApplyQueued()==MH_OK){
#ifdef M56_PRODUCTION
        ai_player::recruit::BindValidation(image);
        ai_player::m56::effects::bindYard(image);
#endif
        return true;
    }
    // Pinned trampolines stay valid even on a partial failure.
    for(std::size_t i=shared?2:0;i<(shared?13:targets.size());++i)
        MH_DisableHook(reinterpret_cast<void*>(image+targets[i]));
    return false;
}
void installPeerPost() {
    if(!peerPostProfile(image,image))return;
    auto entry=reinterpret_cast<void*>(image+peerPostRva);
    if(MH_CreateHook(entry,reinterpret_cast<void*>(&on_peer_origin),
                     reinterpret_cast<void**>(&peerOrigin))!=MH_OK)return;
    if(MH_EnableHook(entry)==MH_OK)metrics.peerPost=true;
    else MH_RemoveHook(entry);
}
void installCategories() {
    std::array<One,3> callbacks{&on_category_execution<0>,&on_category_execution<1>,&on_category_execution<2>};
    for(std::size_t i=0;i<callbacks.size();++i){
#ifdef M56_PRODUCTION
        // p0_business owns these two Execute sites, including the event
        // callback and movement readback. Never take either hook first.
        if(i==0||i==2)continue;
#endif
        if(!execProfile(image,image,i))continue;
        void* entry=reinterpret_cast<void*>(image+categories[i].run);
        if(MH_CreateHook(entry,reinterpret_cast<void*>(callbacks[i]),
                         reinterpret_cast<void**>(&forwardExecution[i]))!=MH_OK)continue;
        if(MH_EnableHook(entry)==MH_OK){
            metrics.hooks.fetch_or(1u<<i);
        }
        else MH_RemoveHook(entry);
    }
}
bool prepared{};
bool preflight() noexcept {
    try {
        image=reinterpret_cast<Address>(GetModuleHandleW(nullptr));
        unsigned n{};
        // Fingerprint individual native reads/writes and the Execute return
        // site, in addition to the existing command layout and PE checks.
        prepared=profile(image,image,n) && Pointer(image+0xA7089E)==0x0C034C8B40478B48ULL &&
            Pointer(image+0xA44B36)==0x8D000000C4828B41ULL &&
            Pointer(image+0x2EE34E)==0x01A1D58AE80846FFULL &&
            Pointer(image+0x2EE571)==0x4818078308668944ULL &&
            Pointer(image+0x2EE592)==0x41000000C4968944ULL &&
            Pointer(image+0x1C1D668)==0x0A00868B494850FFULL;
        return prepared;
    }catch(...){return false;}
}
void boundary() noexcept {if(game.load())stop(Fault::session_changed);}
void rearm() noexcept {
    // Called only at serial native dispatch after an independently identified
    // replacement session. Never clear an observer error in the same world.
    armed=false;game=owner_idler=game_idler=session_ptr=0;last_date=last_tick=0;
    latch.resetForWorld();armed=true;
}
DWORD init(void* handle,bool shared,bool paired) noexcept {
    try {
        auto module=static_cast<HMODULE>(handle);
        wchar_t path[MAX_PATH]{};
        const auto n=GetModuleFileNameW(module,path,MAX_PATH);
        if(!n || n>=MAX_PATH) return 1;
        std::wstring dir(path);
        dir.resize(dir.find_last_of(L"\\/")+1);
        // Separate, explicit, file-local opt-in. No inherited environment toggle.
        const DWORD marker=GetFileAttributesW((dir+L"M51-OBSERVE.enabled").c_str());
        if(!paired && (marker==INVALID_FILE_ATTRIBUTES || (marker&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)))) return 0;
        HMODULE pinned{};
        if(!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_PIN,
                               reinterpret_cast<LPCWSTR>(module),&pinned)) return 1;
        const auto log=dir+L"m51-"+std::to_wstring(GetCurrentProcessId())+L"-"+
                       std::to_wstring(GetTickCount64())+L".jsonl";
        if(!ai_player::m56::openRaw(log))return 1;
        image=reinterpret_cast<Address>(GetModuleHandleW(nullptr));
        IMAGE_DOS_HEADER dos{}; IMAGE_NT_HEADERS64 nt{};
        unsigned checks{};
        if(GetModuleHandleW(L"m51_observer.dll") || !Read(image,dos) ||
           dos.e_magic!=IMAGE_DOS_SIGNATURE || dos.e_lfanew<=0 || !Read(image+dos.e_lfanew,nt) ||
           nt.Signature!=IMAGE_NT_SIGNATURE || nt.FileHeader.Machine!=IMAGE_FILE_MACHINE_AMD64 ||
           nt.FileHeader.TimeDateStamp!=sdk::kExeTimestamp || nt.OptionalHeader.SizeOfImage!=61243392 ||
           !prepared || !install(shared)) {
            ai_player::m56::raw({{"event","stop"},{"reason","co_load_profile_or_hook_failure"}});
            return 1;
        }
        ai_player::m56::raw(J{{"event","start"},{"profile","m56-concurrent"},
                           {"plugin",ai_player::m56::Build},{"capability","M5.6"},{"protocol",1},{"pe",sdk::kExeTimestamp},
                           {"mp_supported",false}});
        if(paired){installCategories();installPeerPost();}
        armed=true;
        publishCounters(true);
        return 0;
    } catch(...) {stop("startup_failure");return 1;}
}
}
#endif
