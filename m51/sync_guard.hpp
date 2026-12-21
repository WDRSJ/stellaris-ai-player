#pragma once

#include <atomic>
#include <cstdint>
#include <string_view>

namespace m51::sync {
using Id = std::uint32_t;

// A native fault revokes this generation permanently. No reconnect/reset API.
// A clear latch alone does not establish a positive synchronization witness.
enum class Fault {
    none, oos, resync, member_removed, member_added, session_rebuild,
    session_changed, disconnected, version_changed, inconsistent, unavailable
};
inline const char* reason(Fault fault) noexcept {
    switch (fault) {
    case Fault::oos: return "client_oos_detected";
    case Fault::resync: return "start_oos_resync";
    case Fault::member_removed: return "member_removed";
    case Fault::member_added: return "member_added";
    case Fault::session_rebuild: return "session_rebuild";
    case Fault::session_changed: return "game_or_mode_changed";
    case Fault::disconnected: return "disconnected";
    case Fault::version_changed: return "version_changed";
    case Fault::inconsistent: return "state_divergence";
    default: return "unavailable";
    }
}
class StopLatch {
    std::atomic<Fault> first{Fault::none};
public:
    bool trip(Fault why) noexcept {
        Fault expected=Fault::none;
        return first.compare_exchange_strong(expected,why==Fault::none?Fault::unavailable:why);
    }
    void resetForWorld() noexcept {first.store(Fault::none);}
    Fault fault() const noexcept { return first.load(); }
    bool stopped() const noexcept { return fault()!=Fault::none; }
};

struct Scope {
    Id epoch{}, host{}, sequence{}, tick{}, country{}, planet{}, colony{}, queue{};
    bool operator==(const Scope&) const = default;
    bool valid() const noexcept {
        return epoch && host!=UINT32_MAX && sequence==1 && tick && country && country!=UINT32_MAX
            && planet!=UINT32_MAX && colony!=UINT32_MAX && queue!=UINT32_MAX;
    }
};
constexpr auto key="district_mining";
struct Rng {
    Id count{}, seed{};
    bool operator==(const Rng&) const = default;
};

// Both sides evaluate the same ordered event in a single serial simulation
// callback. The prepare/transport wait never changes the AI policy.
struct Decision {
    Scope target;
    Id source{}, serial{};
    Rng random;
    bool operator==(const Decision&) const = default;
};
enum class Path { country_budget, country_upkeep, colony_automation, other };
class DecisionWindow {
    StopLatch& latch;
    const Decision expected;
    enum class State { waiting, controlled, released, cancelled } state=State::waiting;
    bool reject() noexcept {
        state=State::cancelled;
        latch.trip(Fault::inconsistent);
        return false;
    }
public:
    DecisionWindow(StopLatch& guard,Decision plan):latch(guard),expected(plan) {}
    DecisionWindow(const DecisionWindow&)=delete;
    bool begin(const Decision& delivered) noexcept {
        if(state!=State::waiting || latch.stopped() || !expected.target.valid()
            || !expected.serial || expected.source!=expected.target.host || delivered!=expected)
            return reject();
        state=State::controlled;
        return true;
    }
    bool blocks(Path path,const Scope& scope,std::string_view type) const noexcept {
        return state==State::controlled && !latch.stopped() && scope==expected.target && type==key &&
            (path==Path::country_budget || path==Path::country_upkeep || path==Path::colony_automation);
    }
    // This one modeled decision must consume no random numbers. Never restore a seed.
    bool release(const Decision& observed) noexcept {
        if(state!=State::controlled || latch.stopped() || observed!=expected) return reject();
        state=State::released;
        return true;
    }
    bool released() const noexcept {return state==State::released && !latch.stopped();}
};

// Facts originate at the local simulation boundary, never in the MCP request.
struct Witness {
    Scope grant{}, barrier{};
    Id local{}, owner{}, payer{}, ai_country{}, world{}, colony{}, queue{};
    bool enabled{}, roster_complete{}, native_ai_only{}, versions_match{}, all_ready{}, healthy{};
    bool matches(const Scope& requested) const noexcept {
        return requested.valid() && enabled && roster_complete && native_ai_only
            && versions_match && all_ready && healthy && grant==requested && barrier==requested
            && local==requested.host && owner==requested.country && payer==owner && ai_country==owner
            && world==requested.planet && colony==requested.colony && queue==requested.queue;
    }
    bool operator==(const Witness&) const = default;
};
}
