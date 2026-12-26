#pragma once

#include "context/player_context.hpp"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>

namespace ai_player {

// Window-thread only. The journal publishes immutable copies to IPC waiters.
// No native command is issued and no game time/speed field is ever written.
class GameClock {
public:
    using Clock = std::chrono::steady_clock;
    static constexpr auto StallAfter = std::chrono::seconds(60);
    static constexpr auto MaxFrameGap = std::chrono::seconds(2);

    // A small read on ordinary Presents catches edges between the 250 ms samples.
    bool TransitionPending(std::uintptr_t image) const noexcept;
    void Sample(std::uintptr_t image, const PlayerManager& players, Json& events,
        Json& snapshot, Clock::time_point now = Clock::now());
    void Decorate(Json& data) const;
    // Paired event pages need a clock even though the local pause observer
    // is deliberately disabled in multiplayer. No attribution or local UI.
    static void SharedReading(std::uintptr_t image, Json& data);

private:
    Json fields_;
    std::uint64_t generation_{};
    std::uint32_t day_{}, last_day_advance_days_{};
    std::string last_day_advance_;
    Clock::time_point last_check_{}, no_progress_since_{};
    std::optional<std::int32_t> previous_speed_;
    std::int32_t raw_speed_{};
    bool initialized_{}, readable_{}, paused_{}, popup_{}, advanced_{}, stalled_{};
};

} // namespace ai_player
