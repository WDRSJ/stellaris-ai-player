#pragma once

#include <nlohmann/json.hpp>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <optional>
#include <string>

namespace ai_player {

class UpdateJournal {
public:
    static constexpr std::uint32_t HeartbeatDays = 90;
    static constexpr std::size_t CriticalCapacity = 512;

    void Invalidate(std::uint64_t lifecycle);
    bool Record(nlohmann::json state, const nlohmann::json& events, std::uint32_t day,
        std::uint64_t lifecycle, std::optional<bool> at_war=false, std::uint32_t tactical_days=10,
        std::uint64_t* before_events=nullptr);
    bool AppendScoped(const std::string& session, const std::string& player, std::uint32_t country,
        std::uint64_t lifecycle, const nlohmann::json& events);
    std::uint64_t Cursor() const;
    nlohmann::json Wait(const nlohmann::json& request, std::uint64_t revision, std::uint64_t cursor,
        std::chrono::milliseconds timeout, const std::function<bool()>& connected);

private:
    void PushLocked(nlohmann::json event);
    void RetireSessionLocked();
    // Only the departed scope can consume its final edge. It cannot appear
    // in a new empire or save's event history.
    struct Departure {
        nlohmann::json session, player, country, generation, date, revision;
        std::uint64_t cursor{};
    } departure_;
    mutable std::mutex mutex_;
    std::condition_variable ready_;
    nlohmann::json state_;
    std::deque<nlohmann::json> events_;
    // Retain critical edges independently of the 128-event contiguous ring.
    // Never merge discontinuous history into the contiguous events field.
    std::deque<nlohmann::json> priority_;
    std::uint64_t priority_lost_through_{};
    std::uint64_t cursor_{};
    std::uint64_t floor_{};
    std::uint64_t lifecycle_{};
    std::uint32_t last_day_{};
    std::uint32_t heartbeat_day_{};
    std::optional<bool> wartime_;
};

} // namespace ai_player
