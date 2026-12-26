#include "core/game_clock.hpp"
#include "sdk/access.hpp"

#include <utility>

namespace ai_player {
namespace {
// Verified against 4.6.2 (0x6B12A621). Speed up/down at A70ED2/A70F42
// bound the UI index to 0..4. The GAME_SPEED_ label at 118ED5E adds one.
// A4504A writes paused, A46C60 marks a popup and A450F3 clears that mark.
struct Controls {
    std::int32_t speed;
    std::uint8_t paused;
};
static_assert(sdk::rt::CInGameIdler_speed == 0x590);
static_assert(sdk::rt::CInGameIdler_speed + offsetof(Controls, paused) == sdk::rt::CInGameIdler_paused);
static_assert(sdk::rt::CInGameIdler_auto_paused_by_popup == 0x5C8);

// The game copies the pause issuer to idler+598 (A4503A). Its time UI
// compares that CString with human[i]+8 (118F223..118F24A). The payload
// begins 16 bytes into each CString. Never expose a player's account name.
bool LocalPause(std::uintptr_t state, std::uintptr_t idler) {
    std::int32_t count{};
    std::uint8_t locked{};
    if (!engine::Read(idler + 0x595, locked) || locked ||
        !engine::Read(state + 0x24, count) || count != 1) return false;
    const auto humans = engine::Pointer(state + 0x18);
    if (!humans) return false;
    const auto issuer = engine::String(idler + 0x5A8);
    return !issuer.empty() && issuer == engine::String(humans + 0x18);
}

bool ReadControls(std::uintptr_t image, std::uintptr_t& idler, Controls& result) noexcept {
    std::uintptr_t loading{};
    if (!image || !engine::Read(image + sdk::glob::s_pLoadGameProgress, loading) || loading) return false;
    idler = engine::Pointer(image + sdk::glob::g_CurrentInGameIdler);
    return idler && engine::Read(idler + sdk::rt::CInGameIdler_speed, result) && result.paused <= 1;
}
} // namespace

bool GameClock::TransitionPending(std::uintptr_t image) const noexcept {
    Controls raw{};
    std::uintptr_t idler{};
    if (!readable_ || !ReadControls(image, idler, raw)) return false;
    std::uint8_t popup{};
    return (raw.paused != 0) != paused_ || raw.speed != raw_speed_ ||
        (raw.paused && engine::Read(idler + sdk::rt::CInGameIdler_auto_paused_by_popup, popup)
            && (popup == 1) != popup_);
}

void GameClock::Decorate(Json& data) const {
    if (data.is_object() && fields_.is_object()) data.update(fields_);
}

void GameClock::SharedReading(std::uintptr_t image, Json& data) {
    Controls raw{};
    std::uintptr_t idler{};
    const bool known = ReadControls(image, idler, raw) &&
        engine::Pointer(image + sdk::glob::g_CurrentInGameIdler) == idler;
    data["clock_scope"] = "shared_game_clock";
    data["game_clock_available"] = known;
    data["is_paused"] = known ? Json(raw.paused != 0) : Json(nullptr);
    data["game_speed"] = known && raw.speed >= 0 && raw.speed <= 4 ? Json(raw.speed + 1) : Json(nullptr);
}

void GameClock::Sample(std::uintptr_t image, const PlayerManager& players, Json& events,
                       Json& snapshot, Clock::time_point now) {
    const auto& session = players.CurrentSession();
    if (!session || session->multiplayer || players.Lifecycle() != players.SampledLifecycle()) {
        *this = GameClock{};
        snapshot["game_clock"] = nullptr;
        return;
    }
    const auto today = players.GameDay();
    if (generation_ != session->generation || today < day_) {
        *this = GameClock{};
        generation_ = session->generation;
    }
    Controls raw{};
    std::uintptr_t idler{};
    std::uint8_t popup{}, busy{}, resigning{}, resigned{};
    const bool valid = ReadControls(image, idler, raw)
        && engine::Pointer(image + sdk::glob::g_CurrentGameState)
        && engine::Read(idler + sdk::rt::CInGameIdler_busy, busy)
        && engine::Read(idler + sdk::rt::CInGameIdler_resign_pending, resigning) && !resigning
        && engine::Read(idler + sdk::rt::CInGameIdler_resigned, resigned) && !resigned
        && players.Lifecycle() == players.SampledLifecycle();
    const bool gap = !readable_ || now < last_check_ || now - last_check_ > MaxFrameGap;
    last_check_ = now;
    readable_ = valid;
    if (!valid) {
        fields_ = {{"game_clock_available", false}, {"game_clock_status", "unavailable"},
            {"game_date", session->game_date}, {"session_generation", std::to_string(session->generation)},
            {"is_paused", nullptr}, {"game_speed", nullptr}, {"pause_source", "unknown"},
            {"game_clock_stalled", nullptr}, {"last_day_advance", nullptr}, {"last_day_advance_days", nullptr}};
        snapshot["game_clock"] = fields_;
        return;
    }

    const bool paused = raw.paused != 0;
    const bool source_known = paused && engine::Read(idler + sdk::rt::CInGameIdler_auto_paused_by_popup, popup) && popup <= 1;
    const bool from_popup = source_known && popup == 1;
    const bool by_player = source_known && !from_popup && !busy && LocalPause(
        engine::Pointer(image + sdk::glob::g_CurrentGameState), idler);
    // The generic setter also accepts a non-UI value. Never report it as an invented sixth speed.
    const bool speed_known = raw.speed >= 0 && raw.speed <= 4;
    const bool pause_edge = initialized_ && paused != paused_;
    const bool speed_edge = speed_known && previous_speed_ && raw.speed != *previous_speed_;
    const bool progressed = initialized_ && today > day_;
    if (progressed) {
        advanced_ = true;
        last_day_advance_days_ = today - day_;
        last_day_advance_ = session->game_date;
    }

    // Count only a continuous run of healthy, unpaused frames after the first
    // observed day change. Slowest speed, load and in-tick renders are excluded.
    if (progressed || pause_edge || speed_edge) stalled_ = false;
    if (progressed || pause_edge || speed_edge || !advanced_ || paused || busy || gap
        || !speed_known || raw.speed == 0) no_progress_since_ = now;
    const bool stall_edge = !stalled_ && now - no_progress_since_ >= StallAfter;
    if (stall_edge) stalled_ = true;

    fields_ = {{"game_clock_available", true}, {"game_date", session->game_date},
        {"session_generation", std::to_string(session->generation)}, {"is_paused", paused},
        {"game_speed", speed_known ? Json(raw.speed + 1) : Json(nullptr)},
        {"pause_source", from_popup ? "event_popup" : by_player ? "player_paused" : "unknown"},
        {"game_clock_status", paused ? "paused" : stalled_ ? "stalled" : "running"},
        {"game_clock_stalled", stalled_}, {"last_day_advance_days", last_day_advance_days_},
        {"last_day_advance", advanced_ ? Json(last_day_advance_) : Json(nullptr)}};
    if (!speed_known) fields_["game_speed_unavailable_reason"] = "non_ui_speed";
    snapshot["game_clock"] = fields_;
    const auto emit = [&](const char* name) -> Json& {
        events.push_back(fields_);
        auto& event = events.back();
        event["event"] = name;
        event["urgent"] = true;
        return event;
    };
    if (pause_edge) emit(paused ? "game_paused" : "game_resumed");
    if (initialized_ && paused_ && paused && from_popup && !popup_) emit("game_pause_source_changed");
    if (speed_edge) emit("game_speed_changed")["previous_game_speed"] = *previous_speed_ + 1;
    if (stall_edge) emit("game_clock_stalled")["stalled_seconds"] =
        std::chrono::duration_cast<std::chrono::seconds>(now - no_progress_since_).count();

    initialized_ = true;
    paused_ = paused;
    popup_ = from_popup;
    raw_speed_ = raw.speed;
    if (speed_known) previous_speed_ = raw.speed;
    day_ = today;
}

} // namespace ai_player
