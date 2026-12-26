#pragma once
#include "core/authority.hpp"
#include <nlohmann/json.hpp>

namespace ai_player::m56::solo {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using Generation=std::uint64_t;
struct Resumption {
    std::atomic<Generation> returns{},firstReturnMs{};
};
inline std::atomic<Generation> controlSequence{};

// Main-frame publisher, AI-worker readers. State and idler are identity
// stamps only. Resolve the owner from its full reference on every use.
struct Binding {
    Ptr base{},state{},idler{};
    Id country{engine::InvalidId};
    Generation epoch{};
    // Each candidate has independent counters. A worker returning from the
    // old generation cannot credit a second acquisition of the same country.
    Generation control{controlSequence.fetch_add(2)+1};
    std::shared_ptr<Resumption> resumed{std::make_shared<Resumption>()};
    bool current() const noexcept {
        Ptr loading{};
        std::uint8_t mp{};
        const auto now=engine::Pointer(base+sdk::glob::g_CurrentInGameIdler);
        return state&&idler&&now==idler&&engine::Pointer(base+sdk::glob::g_CurrentGameState)==state&&
            engine::Read(base+sdk::glob::s_pLoadGameProgress,loading)&&!loading&&
            engine::Read(now+sdk::rt::CGameIdler_is_multiplayer,mp)&&!mp&&
            authority::Actor(base,country,engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country));
    }
};
inline std::atomic<std::shared_ptr<const Binding>> binding;
inline std::atomic_bool enabled{},choicePending{};
inline std::atomic<const char*> problem{};
inline std::atomic<Generation> daily{},sent{};

inline bool active() noexcept {return enabled.load();}
inline bool held(Id id) noexcept {
    if(!active())return false;
    const auto b=binding.load();
    return b&&b->country==id&&b->current()&&enabled.load()&&binding.load()==b;
}
inline const char* fault() noexcept {return problem.load();}
inline void fail(const char* why) noexcept {
    const char* expected=nullptr;
    problem.compare_exchange_strong(expected,why);
}
inline void release() noexcept {
    // Keep the old-plan barriers until the next natural reevaluation.
    enabled=false;
    choicePending=false;
}
inline void reset() noexcept {
    release();
    binding.store(nullptr);
    problem=nullptr;
}
inline void sync(bool single,Generation epoch,Id id) noexcept {
    const auto b=binding.load();
    if(b&&(!single||epoch!=b->epoch||(enabled.load()&&id!=b->country)||!b->current()))reset();
}
const char* bindingIssue(Ptr base,Id country,Generation epoch,std::shared_ptr<const Binding>* prepared);
bool acquire(const std::shared_ptr<const Binding>& prepared) noexcept;
inline nlohmann::json status(Id id) {
    const auto b=binding.load();
    const bool own=b&&b->country==id;
    const auto why=own?fault():nullptr;
    const bool live=own&&held(id);
    return {{"scope","full_strategy"},{"owner",live?"singleplayer":"native"},{"active",live},
        {"country_id",id},{"generation",own?b->epoch:0},{"new_orders_allowed_by_strategy",live&&!why},
        {"decision_source","autonomous_daily_controller"},{"shared_monthly_input","native_passthrough"},
        {"daily_passes_suppressed",own?daily.load():0},{"event_choices_enqueued",own?sent.load():0},
        {"solo_control_version",own?b->control+(active()?0:1):0},
        {"native_daily_returns_after_release",own?b->resumed->returns.load():0},
        {"first_native_return_ms",own?b->resumed->firstReturnMs.load():0},
        {"fault",why?nlohmann::json(why):nlohmann::json(nullptr)},
        {"runtime_verified",false},{"production_supported",false}};
}
}
