#pragma once

#include "core/authority.hpp"
#include <nlohmann/json.hpp>

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace ai_player {

using Json = nlohmann::json;

struct Session {
    std::string id;
    std::uint64_t generation;
    std::string game_date;
    bool multiplayer;
};

struct BoundResearch;

struct PlayerContext {
    std::string player_id;
    std::string display_name;
    std::string session_id;
    std::uint32_t country_id;
    std::uint64_t session_generation;
    std::uint64_t order_scope;
    std::shared_ptr<BoundResearch> research;
};

class PlayerManager {
public:
    explicit PlayerManager(std::uintptr_t executable_base);

    // PickResearch and the lifecycle notification may also run on engine workers.
    void NotifySessionStarted() noexcept;
    void Refresh();
    const std::optional<Session>& CurrentSession() const;
    const std::optional<PlayerContext>& CurrentPlayer() const;
    Json ListEmpires(std::uint32_t offset, std::uint32_t limit) const;
    Json BoundEmpireInfo() const;
    bool Observe(std::uint32_t country_id);
    bool ClearObservation();
    std::uintptr_t ResolveCountry(std::uint32_t country_id) const;
    std::string_view SetResearchPreference(std::string_view area, std::string_view key, bool replace, Json& result,
        bool force = true, bool cancel_confirm = false, const authority::Connection& writer = {},
        std::string_view operation = {}, std::string_view expected_current = {});
    std::string_view CancelResearch(std::string_view area,std::string_view expected,Json& result,
        const authority::Connection& writer,std::string_view operation);
    bool ResearchCancellationAvailable() const noexcept;
    void ProcessResearchFallback();
    std::string_view SetResearchMode(std::string_view area, std::string_view mode, bool release);
    std::uintptr_t PickResearch(std::uintptr_t status, std::uint8_t area, std::uintptr_t original);
    Json SampleResearchControl();
    Json ResearchControl(bool slots_only = false) const;
    std::uint32_t GameDay() const;
    std::uint64_t Lifecycle() const noexcept {
        const auto lease=writer_.load();
        if (lease && !authority::Live(lease) && !resumable_.load()) return UINT64_MAX;
        return lifecycle_signal_.load(std::memory_order_acquire);
    }
    bool Resume(const authority::Connection& writer) {
        const auto old=writer_.load();
        if(!authority::Live(writer)||!old||authority::Live(old)||!resumable_.load()||!BoundActorLive())return false;
        writer_.store(writer);
        return Authorizes(writer);
    }
    void AllowResume(bool valid) {resumable_.store(valid);}
    bool ObserveAuthorized(std::uint32_t country,const authority::Connection& writer);
    bool Authorizes(const authority::Connection& writer) const;
    bool BoundActorLive() const;
    std::uint64_t SampledLifecycle() const noexcept { return consumed_signal_; }
    Json ResearchReadback(const Json& research);
    Json ResearchPreferences() const;

private:
    std::uint32_t LocalObservedCountryId() const;
    void DisableResearch();
    void DisableResearchLocked();
    void RevokeObservation();
    void ProcessResearchReplacement(std::uint8_t area);
    std::optional<std::uint32_t> LiveResearchHours(const BoundResearch& binding) const;

    std::uintptr_t base_;
    std::string process_id_;
    std::optional<Session> session_;
    std::optional<PlayerContext> player_;
    std::atomic<authority::Connection> writer_{};
    std::atomic_bool resumable_{false};
    std::atomic<std::uint64_t> lifecycle_signal_{0};
    std::atomic<std::uint64_t> native_session_signal_{0};
    std::uint64_t consumed_signal_{};
    std::uint64_t consumed_native_session_{};
    std::uint64_t generation_{};
    std::uint64_t binding_sequence_{};
    struct OrderActor { std::uintptr_t object; std::uint64_t scope; };
    std::unordered_map<std::uint32_t, OrderActor> order_actors_;
    std::uintptr_t last_game_state_{};
    std::uintptr_t last_idler_{};
    std::uint32_t last_game_hours_{};
    mutable std::mutex research_mutex_;
    std::shared_ptr<BoundResearch> active_research_;
    std::unordered_map<std::uint32_t, std::shared_ptr<BoundResearch>> research_by_country_;
    std::atomic<std::uintptr_t> research_status_{0};
};

} // namespace ai_player
