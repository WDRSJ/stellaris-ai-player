#pragma once

#include "context/player_context.hpp"
#include <memory>

namespace ai_player::construction {

struct Reply {
    std::string status;
    Json data = Json::object();
};

// Called from the frame thread after Refresh. The AI callbacks use their own binding.
void SyncScope(std::uintptr_t image, const PlayerManager& players);
void Invalidate();
void ClearCurrent();
// Consume the witnessed, synchronous queue removal before the next sample.
void OnQueueCancellation(std::uint32_t country, std::uint32_t item, const std::string& operation, Json& receipt);
Json Sample(bool periodic, std::uint32_t day, std::string_view date);
std::uint64_t Revision();
void AttachQueueProgress(std::uint32_t country, std::string_view observer, Json& page);
Reply Dispatch(std::string_view method, const Json& parameters);

struct DailyEvents {
    std::string session_id, player_id, game_date;
    std::uint32_t country_id{};
    std::uint64_t lifecycle{};
    Json events;
    // A retry belongs to this country in this generation, even if the MCP
    // observer changes. Expiration discards it on release or session reset.
    std::weak_ptr<Json> retry;
};
void OnLogicTick();
std::optional<DailyEvents> TakeDailyEvents();
void RestoreDailyEvents(DailyEvents&& batch);
void OnDecision(std::uint32_t country_id);
bool IsBound(std::uint32_t country_id) noexcept;
bool HasManualHold();
std::pair<bool,bool> DomainHold();
bool Holds(std::uint32_t country_id, std::uint32_t planet_id,
    std::string_view category = {}, std::string_view source = {});

} // namespace ai_player::construction
