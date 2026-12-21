#pragma once
#include "core/sp_strategy.hpp"
#include <array>
#include <atomic>
#include <cstdint>
#include <string_view>
#include <nlohmann/json.hpp>

namespace ai_player::m56::p0 {
bool intercept(std::uint32_t country,unsigned domain) noexcept;
bool held(std::uint32_t country,unsigned domain) noexcept;
void strategy_fault(const char* reason) noexcept;
}

namespace ai_player::m56::strategy {
// Bit 4 is an independent scheduling privilege. It grants no write adapter.
inline constexpr unsigned permission=4;
inline constexpr std::array<std::string_view,11> decisions{
    "research","construction","shipbuilding","expansion","fleet","diplomacy",
    "policy","monthly","colony_automation","queued_plan","other"};
namespace detail {
enum Coverage : unsigned {
    daily=1,monthly=2,diplomacy=4,colony=8,planRefresh=16,independent=32,
    all=daily|monthly|diplomacy|colony|planRefresh|independent
};
enum class State { uninstalled, mismatch, hookFailure, bound, fixture };
inline std::atomic<State> state{State::uninstalled};
inline std::atomic<unsigned> coverage{};
inline std::array<std::atomic<std::uint64_t>,decisions.size()> hits{};
inline std::atomic<std::uint64_t> round{},pending{},world{},deferred{},refreshed{};
inline std::atomic<std::uint64_t> fleetPending{},fleetDeferred{},fleetRefreshed{};
inline std::atomic<std::uint64_t> fleetPrepared{},fleetDiscarded{},fleetPrepares{},fleetErrors{};
inline std::atomic<std::uint32_t> target{UINT32_MAX};
inline std::atomic_bool single{};
}
// Armed by the Host at the simulation boundary. A new world invalidates
// pending plans, while a handback keeps the fence until a fresh rebuild.
inline void forget() noexcept {
    detail::pending=0;
    detail::fleetPending=0;
    detail::fleetPrepared=0;
    detail::world=0;
    detail::target=UINT32_MAX;
    detail::single=false;
}
inline void begin_hold(std::uint32_t id,std::uint64_t epoch,bool single=false) noexcept {
    forget();
    if(id==UINT32_MAX||!epoch)return;
    detail::single=single;
    detail::target=id;
    detail::world=epoch;
    const auto token=++detail::round;
    detail::pending=token;
    detail::fleetPending=token;
}
bool install(std::uintptr_t image) noexcept;
bool observe(std::uintptr_t image) noexcept;
nlohmann::json observations();
void remove() noexcept;
bool automation_site(std::uintptr_t returnRva) noexcept;
bool autonomous_actor(std::uintptr_t image,std::uintptr_t actor,std::uint32_t id) noexcept;
#ifdef M56_STRATEGY_FIXTURE
// The lab supplies the actual scheduling callbacks instead of a game image.
// Never exported, never compiled in the LoadLibrary target.
inline void attach_engine_fixture() noexcept {
    detail::state.store(detail::State::fixture);
}
#endif
inline bool available() noexcept {
    const auto state=detail::state.load();
#ifdef M56_STRATEGY_FIXTURE
    if(state==detail::State::fixture)return true;
#endif
    return state==detail::State::bound&&detail::coverage.load()==detail::all;
}
inline const char* reason() noexcept {
    if(available())return "ok";
    switch(detail::state.load()){
        case detail::State::mismatch:return "strategy_profile_mismatch";
        case detail::State::hookFailure:return "strategy_hook_unavailable";
        case detail::State::bound:
            if(!(detail::coverage.load()&detail::planRefresh))return "strategy_plan_refresh_unverified";
            return "strategy_independent_paths_unverified";
        default:return "strategy_profile_unavailable";
    }
}
inline bool held(std::uint32_t country) noexcept {
    return solo::held(country)||p0::held(country,permission);
}
inline void fault(const char* reason) noexcept {
    if(detail::single.load())solo::fail(reason);
    else p0::strategy_fault(reason);
}
// Only call from a profiled autonomous generation site. Unknown labels,
// accepted commands, mandatory effects, simulation and payment never match.
inline bool suppress(std::uint32_t country,std::string_view branch) noexcept {
    if(country==UINT32_MAX||!available())return false;
    for(std::size_t n=0;n<decisions.size();++n)if(branch==decisions[n]){
        if(!solo::held(country)&&!p0::intercept(country,permission))return false;
        ++detail::hits[n];return true;
    }
    return false;
}
// The caller supplies the current, validated minister and engine methods.
// No object reference is retained across turns. Clear belongs to the private
// strategy worklist, never the accepted command list or the fleet order queue.
enum class FleetPass { weekly,prepare,evaluate };
template<class Clear,class Run>
bool dispatch_fleet(std::uint32_t country,std::uint64_t epoch,FleetPass pass,
                    bool knownProfile,Clear clear,Run run) noexcept {
    if(!available()||country==UINT32_MAX||country!=detail::target.load()||!epoch||epoch!=detail::world.load())return run();
    auto token=detail::fleetPending.load();
    const auto fail=[](const char* why) noexcept {
        ++detail::fleetErrors;
        fault(why);
        return false;
    };
    // C8255A -> D1A520 prepares common monthly inputs on BOTH peers.
    // Never suppress, mutate or replay that pass, even on a binding fault.
    if(pass==FleetPass::prepare){
        const bool released=token&&!held(country);
        const bool ok=run();
        if(!knownProfile)return fail("strategy_planner_type_unverified");
        if(!released)return ok;
        if(!ok)return fail("strategy_month_input_unverified");
        if(token==detail::fleetPending.load()&&epoch==detail::world.load()&&
           country==detail::target.load()&&!held(country)){
            detail::fleetPrepared=token;
            ++detail::fleetPrepares;
        }
        return true;
    }
    if(suppress(country,"fleet"))
        return knownProfile||fail("strategy_planner_type_unverified");
    if(!token)return run();
    if(!knownProfile)return fail("strategy_planner_type_unverified");
    const auto current=[&]{
        return token==detail::fleetPending.load()&&epoch==detail::world.load()&&
            country==detail::target.load()&&!held(country);
    };
    if(!current())return true;
    // D1A768 may bypass destruction. Clear the private list only in the
    // Host's D1AD90 evaluation, before D25F80/D264D0 can read stale plans.
    if(pass==FleetPass::weekly||detail::fleetPrepared.load()!=token){
        ++detail::fleetDeferred;
        return true;
    }
    if(!clear())return fail("strategy_plan_discard_unverified");
    if(!current())return true;
    if(!run())return fail("strategy_month_rebuild_unverified");
    if(current()&&detail::fleetPending.compare_exchange_strong(token,0))++detail::fleetRefreshed;
    return true;
}
inline nlohmann::json status(){
    const auto coverage=detail::coverage.load();
    nlohmann::json hits=nlohmann::json::object();
    for(std::size_t n=0;n<decisions.size();++n)hits[decisions[n]]=detail::hits[n].load();
    return {{"available",available()},{"reason",reason()},
        {"engine_fixture",detail::state.load()==detail::State::fixture},
        {"native_verified",detail::state.load()==detail::State::bound&&coverage==detail::all},
        {"coverage_mask",coverage},{"required_mask",static_cast<unsigned>(detail::all)},
        {"decision_owner",detail::single.load()?"singleplayer":"host"},{"shared_monthly_input","native_passthrough"},
        {"daily_bound",bool(coverage&detail::daily)},{"monthly_bound",bool(coverage&detail::monthly)},
        {"diplomacy_bound",bool(coverage&detail::diplomacy)},{"automation_bound",bool(coverage&detail::colony)},
        {"stale_plan_revalidation",bool(coverage&detail::planRefresh)},
        {"independent_paths_verified",bool(coverage&detail::independent)},
        {"construction_refresh_pending",bool(detail::pending.load())},
        {"construction_deferred",detail::deferred.load()},{"construction_refreshed",detail::refreshed.load()},
        {"fleet_refresh_pending",bool(detail::fleetPending.load())},
        {"fleet_prepares",detail::fleetPrepares.load()},{"fleet_discarded",detail::fleetDiscarded.load()},
        {"fleet_errors",detail::fleetErrors.load()},
        {"fleet_deferred",detail::fleetDeferred.load()},{"fleet_refreshed",detail::fleetRefreshed.load()},
        {"interceptions",std::move(hits)}};
}
}
