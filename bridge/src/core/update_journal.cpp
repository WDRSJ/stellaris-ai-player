#include "core/update_journal.hpp"

#include <algorithm>
#include <string_view>

namespace ai_player {
using nlohmann::json;
using namespace std::chrono_literals;
namespace {
bool Critical(const json& event) {
    const auto& type=event.at("event").get_ref<const std::string&>();
    constexpr std::string_view required[]={
        "research_completed","research_slot_idle","research_cancelled","research_replaced",
        "colonization_completed","army_recruited","ship_completed","colony_ship_completed",
        "survey_completed","outpost_completed","special_expansion_completed","waystation_completed",
        "collect_data_order_ended","excavation_completed","navigation_order_ended",
        "fleet_reinforced","managed_event_pending","managed_event_closed","event_choice_expired",
        "diplomatic_proposal","peace_offered","hostile_detected","system_under_attack","fleet_engaged",
        "fleet_control_lost","army_entered_combat","army_left_combat","colony_roster_removed",
        "colony_ownership_changed","colony_occupation_changed","colony_control_changed",
        "game_resumed","game_clock_stalled","severe_resource_shortage"
    };
    return std::ranges::find(required,type)!=std::end(required) || type.starts_with("war_") ||
        (event.contains("order_id") && !event.at("order_id").is_null() &&
         (type.ends_with("_completed") || type.ends_with("_cancelled") || type=="fleet_arrived" ||
          (event.contains("status") && (event.at("status")=="completed" || event.at("status")=="failed" ||
           event.at("status")=="cancelled")))) ||
        type.ends_with("_interrupted") || type.ends_with("_failed") || type.ends_with("_stalled") ||
        type.ends_with("_unconfirmed") || type.ends_with("_outcome_unknown") ||
        (event.contains("status") && (event.at("status")=="outcome_unknown" || event.at("status")=="interrupted")) ||
        (type=="resource_shortage" && event.contains("severity") && event.at("severity")=="severe") ||
        (type=="game_paused" && event.contains("pause_source") && event.at("pause_source")=="event_popup");
}
}

void UpdateJournal::RetireSessionLocked() {
    // Called after advancing the scope boundary. Move just the old identifiers
    // without allocating a new batch on a simulation worker.
    if (state_.is_null() || state_.at("session_id").is_null() || state_.at("player_id").is_null()) return;
    auto& data = state_.at("data");
    departure_.session = std::move(state_.at("session_id"));
    departure_.player = std::move(state_.at("player_id"));
    departure_.country = std::move(state_.at("country_id"));
    departure_.date = std::move(state_.at("game_date"));
    departure_.revision = std::move(state_.at("revision"));
    departure_.generation = data.contains("session_generation") ? std::move(data.at("session_generation")) : json(nullptr);
    departure_.cursor = cursor_;
}

void UpdateJournal::Invalidate(std::uint64_t lifecycle) {
    std::lock_guard lock(mutex_);
    if (lifecycle <= lifecycle_) return;
    lifecycle_ = lifecycle;
    events_.clear();
    priority_.clear();
    priority_lost_through_=0;
    floor_ = ++cursor_;
    RetireSessionLocked();
    state_ = nullptr;
    ready_.notify_all();
}

void UpdateJournal::PushLocked(json event) {
    // A receipt without an urgency hint is still a valid journal entry.
    // Keep ordinary entries readable and let Critical override the default.
    if (!event.contains("urgent") || !event.at("urgent").is_boolean())
        event["urgent"]=false;
    if (Critical(event)) {
        event["critical"]=true;
        event["urgent"]=true;
    }
    event["event_cursor"] = cursor_ + 1;
    event["state_revision"] = state_.at("revision");
    event["session_id"] = state_.at("session_id");
    event["player_id"] = state_.at("player_id");
    event["country_id"] = state_.at("country_id");
    events_.push_back(std::move(event));
    ++cursor_;
    if (events_.size() > 128) {
        floor_ = events_.front().at("event_cursor").get<std::uint64_t>();
        if (events_.front().value("critical",false)) {
            priority_.push_back(std::move(events_.front()));
            if (priority_.size()>CriticalCapacity) {
                priority_lost_through_=priority_.front().at("event_cursor").get<std::uint64_t>();
                priority_.pop_front();
            }
        }
        events_.pop_front();
    }
}

bool UpdateJournal::AppendScoped(const std::string& session, const std::string& player,
    std::uint32_t country, std::uint64_t lifecycle, const json& events) {
    // The simulation can publish between frame snapshots. Keep their revision and
    // the heartbeat clock intact; event_cursor orders both producers' events.
    std::unique_lock lock(mutex_, std::try_to_lock);
    if (!lock || lifecycle != lifecycle_ || state_.is_null() || state_.at("session_id") != session
        || state_.at("player_id") != player || state_.at("country_id") != country) return false;
    for (const auto& event : events) PushLocked(event);
    if (!events.empty()) ready_.notify_all();
    return true;
}

bool UpdateJournal::Record(json state, const json& events, std::uint32_t day, std::uint64_t lifecycle,
                           std::optional<bool> at_war, std::uint32_t tactical_days, std::uint64_t* before_events) {
    std::lock_guard lock(mutex_);
    if (lifecycle != lifecycle_) return false;
    const bool new_scope = state_.is_null() || state_["session_id"] != state["session_id"]
        || state_["player_id"] != state["player_id"];
    if (new_scope || day < last_day_) {
        events_.clear();
        priority_.clear();
        priority_lost_through_=0;
        floor_ = ++cursor_;
        if (!state_.is_null() && state_.at("session_id") != state.at("session_id")) RetireSessionLocked();
        heartbeat_day_ = day;
        wartime_=at_war;
    }
    if (at_war && wartime_!=at_war) {
        wartime_=at_war;
        heartbeat_day_=day;
    }
    last_day_ = day;
    state_ = std::move(state);
    if (before_events) *before_events = cursor_;
    bool notify = new_scope;
    for (const auto& event : events) {
        PushLocked(event);
        notify = notify || events_.back().at("urgent").get<bool>();
    }
    const auto interval=at_war.value_or(false) && tactical_days>=1 && tactical_days<=90 ? tactical_days :
                        at_war.value_or(false) ? 10u : HeartbeatDays;
    const bool heartbeat = at_war.has_value() && !state_["player_id"].is_null() && day - heartbeat_day_ >= interval;
    if (heartbeat) {
        const auto elapsed = day - heartbeat_day_;
        heartbeat_day_ += elapsed / interval * interval;
        PushLocked({{"event", *at_war?"tactical_heartbeat":"strategic_heartbeat"},{"interval_days",interval}, {"urgent", false}, {"game_date", state_.at("game_date")},
            {"elapsed_game_days", elapsed}});
    }
    if (notify || heartbeat) ready_.notify_all();
    return heartbeat;
}

std::uint64_t UpdateJournal::Cursor() const {
    std::lock_guard lock(mutex_);
    return cursor_;
}

json UpdateJournal::Wait(const json& request, std::uint64_t revision, std::uint64_t cursor,
    std::chrono::milliseconds timeout, const std::function<bool()>& connected) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    // Subscriptions may need non-urgent edges such as navigation progress.
    // Let the existing connected-check loop return newly available rows.
    // Filtering and acknowledgement remain with the scoped MCP consumer.
    const auto params = request.find("parameters");
    const bool watch = params != request.end() && params->contains("return_unread") &&
        params->at("return_unread") == true;
    std::unique_lock lock(mutex_);
    const auto start_day = last_day_;
    const auto reply = [&](std::string_view reason, json batch = json::array(), bool resync = false) {
        json result = state_.is_null()
            ? json{{"session_id", nullptr}, {"player_id", nullptr}, {"country_id", nullptr},
                {"game_date", nullptr}, {"revision", 0}, {"data", json::object()}}
            : state_;
        result["request_id"] = request.at("request_id");
        result["status"] = reason == "session_changed" ? "session_changed" : "ok";
        auto& data = result["data"];
        if (!resync) data.erase("areas");
        data["game_days_advanced"] = reason != "session_changed" && last_day_ >= start_day
            ? last_day_ - start_day : 0u;
        data["events"] = std::move(batch);
        data["event_cursor"] = cursor_;
        data["wake_reason"] = reason;
        data["since_revision"] = revision;
        data["resync_required"] = resync;
        return result;
    };
    bool first = true;
    while (true) {
        if (state_.is_null() || state_["session_id"] != request["session_id"]
            || state_["player_id"] != request["player_id"]) {
            auto final_events = json::array();
            if (cursor < departure_.cursor && departure_.session == request["session_id"]
                && departure_.player == request["player_id"]) {
                final_events.push_back({{"event", "session_changed"}, {"urgent", true},
                    {"session_id", departure_.session}, {"player_id", departure_.player},
                    {"country_id", departure_.country}, {"session_generation", departure_.generation},
                    {"game_date", departure_.date}, {"state_revision", departure_.revision},
                    {"event_cursor", departure_.cursor}});
            }
            return reply("session_changed", std::move(final_events));
        }
        if (cursor < floor_) {
            auto result=reply("resync_required",json::array(),true);
            auto& data=result["data"];
            auto rows=json::array();
            std::size_t bytes=0;
            std::uint64_t through=floor_;
            for (const auto& event:priority_) {
                const auto n=event.at("event_cursor").get<std::uint64_t>();
                if (n<=cursor) continue;
                const auto cost=event.dump(-1,' ',false,json::error_handler_t::replace).size();
                if (!rows.empty() && (bytes+cost>96*1024 || rows.size()>=64)) { through=n-1; break; }
                bytes+=cost;
                rows.push_back(event);
            }
            if (cursor<priority_lost_through_) data["critical_lost_through"]=priority_lost_through_;
            // Fence even an empty archive. A decision at the front of the
            // contiguous suffix can be evicted while the client catches up.
            if (floor_<cursor_) {
                data["recovered_critical"]=std::move(rows);
                data["recovery_through"]=through;
            }
            return result;
        }
        if (cursor > cursor_ || revision > state_["revision"].get<std::uint64_t>())
            return reply("resync_required", json::array(), true);
        auto batch = json::array();
        bool urgent = false;
        bool heartbeat = false, tactical=false;
        for (const auto& event : events_) {
            if (event.at("event_cursor").get<std::uint64_t>() <= cursor) continue;
            tactical |= event.at("event")=="tactical_heartbeat";
            heartbeat |= tactical || event.at("event") == "strategic_heartbeat";
            urgent |= event.at("urgent").get<bool>();
            batch.push_back(event);
        }
        if (urgent || heartbeat || ((first || watch) && !batch.empty())) {
            const char* reason = urgent ? "urgent_event" : heartbeat ? (tactical?"tactical_heartbeat":"strategic_heartbeat")
                : watch ? "unread_events" : "urgent_event";
            auto update = reply(reason, std::move(batch));
            if (!heartbeat && !urgent) update["data"]["wake_detail"] = "unread_events";
            return update;
        }
        first = false;
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) return reply("timeout", std::move(batch));
        ready_.wait_until(lock, std::min(deadline, now + 100ms));
        lock.unlock();
        const bool running = connected();
        lock.lock();
        // In automatic mode the pipe may suspend during a save change.
        // Prefer the scoped terminal edge when both signals arrive together.
        if (!running && !state_.is_null() && state_["session_id"] == request["session_id"]
            && state_["player_id"] == request["player_id"]) return reply("disconnected");
    }
}

} // namespace ai_player
