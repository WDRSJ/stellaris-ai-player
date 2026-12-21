#include "context/player_context.hpp"

#include "domains/economy_research.hpp"
#include "domains/research_cancel.hpp"
#include "domains/research_points.hpp"
#include "hooks/construction_decision.hpp"
#include "hooks/research_picker.hpp"
#include "sdk/access.hpp"
#include "core/m56_roster.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <utility>
#include <vector>

namespace ai_player {

enum class ResearchMode { native, preference, manual_hold };

enum class ResearchPhase { pending, claimed_primary, claimed_tick, submitted_primary, submitted_tick,
    queued, cancelled, invalid, unconfirmed };

struct ResearchOrder {
    std::string operation;
    std::uintptr_t technology{};
    bool force{};
    std::string_view track{};
    std::atomic<ResearchPhase> phase{ResearchPhase::pending};
    struct Replacement {
        research_cancel::Single old;
        std::string old_key;
        authority::Connection writer;
        bool cancel_only{};
    };
    std::optional<Replacement> replacement;
    bool cancelOnly() const noexcept {return replacement&&replacement->cancel_only;}
};

struct ResearchControlState {
    ResearchMode control_mode = ResearchMode::preference;
    std::string pending_tech_key, current_tech_key, previous_tech_key, last_pick;
    std::string last_change_date, last_error;
    std::string_view action_state = "idle";
    bool replacement_requested = false;
    bool sampled = false;
    bool queue_readable = false;
    std::uint32_t queue_index = 0;
    bool hold_reported = false;
    std::shared_ptr<ResearchOrder> order;
    Json last_replacement=nullptr;
    bool replacement_readback_pending{};
    std::uint32_t action_day = 0;
    std::optional<std::uint32_t> technology_index;
    std::optional<std::uint32_t> completed_level;
    struct CompletionProbe {
        std::string key;
        std::uint32_t index, level, day;
    };
    std::optional<CompletionProbe> completion_probe;
};

// The AI worker only sees this binding. The frame-owned Session and PlayerContext
// can be replaced independently during a load or an observation change.
struct BoundResearch {
    std::uint32_t country_id;
    std::uintptr_t country;
    std::uintptr_t state;
    std::uintptr_t idler;
    std::uint32_t bound_hours;
    std::uint64_t lifecycle;
    std::array<ResearchControlState, 3> areas{};
    std::vector<Json> events{};
};

namespace {

namespace fields = sdk::ent::CCountry;

constexpr std::uint32_t FirstGameHour = 0x029c55c0;
constexpr std::uint32_t MaxListResults = 24;
constexpr std::uint32_t MaxListScan = 256;
constexpr std::array<std::string_view, 3> Areas{"physics", "society", "engineering"};
constexpr std::uintptr_t AreaStride = 24;
constexpr std::uint32_t MaxCards = 4096;
constexpr std::string_view BusyCancelUnavailable = "ai_empire_cancellation_unverified";

// 0x902FB5 uses the per-area card list, including always-available technologies
// added by 0x8FF5B7..0x8FF617. The global definition table is not a card list.
std::optional<std::uintptr_t> FindCandidate(std::uintptr_t status, std::uint8_t area, std::string_view key) {
    const auto alternatives = status + 0x108 + area * AreaStride;
    std::uint32_t count{};
    if (!engine::Read(alternatives + sdk::rt::CPdxArray_count, count) || count > MaxCards) return {};
    const auto data = engine::Pointer(alternatives + sdk::rt::CPdxArray_data);
    if (count && !data) return {};
    std::uintptr_t found{};
    for (std::uint32_t i = 0; i < count; ++i) {
        std::uintptr_t technology{};
        if (!engine::Read(data + i * sizeof(std::uintptr_t), technology) || !technology) return {};
        const auto candidate_key = engine::DefinitionKey(technology);
        if (candidate_key.empty()) return {};
        if (candidate_key == key) {
            if (found && found != technology) return {};
            found = technology;
        }
    }
    return found;  // Zero means a readable pool with no matching card.
}

bool InFlight(ResearchPhase phase) {
    return phase == ResearchPhase::claimed_primary || phase == ResearchPhase::claimed_tick
        || phase == ResearchPhase::submitted_primary || phase == ResearchPhase::submitted_tick;
}

std::string_view PhaseName(ResearchPhase phase) {
    switch (phase) {
    case ResearchPhase::pending: return "pending";
    case ResearchPhase::claimed_primary:
    case ResearchPhase::claimed_tick: return "claimed_by_track";
    case ResearchPhase::submitted_primary:
    case ResearchPhase::submitted_tick: return "submitted";
    case ResearchPhase::queued: return "queued";
    case ResearchPhase::cancelled: return "cancelled";
    case ResearchPhase::invalid: return "rejected";
    case ResearchPhase::unconfirmed: return "unconfirmed";
    }
    return "unconfirmed";
}

std::uintptr_t ReadLocalCountry(std::uintptr_t function) noexcept {
#if defined(M56_SESSION_FIXTURE) && !defined(M56_PRODUCTION)
    return 0; // Offline engine buffers have no callable game functions.
#else
    using GetCountry = void* (*)();
    __try {
        return reinterpret_cast<std::uintptr_t>(reinterpret_cast<GetCountry>(function)());
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
#endif
}

std::string ProcessIdentity() {
    FILETIME created{}, exited{}, kernel{}, user{};
    std::uint64_t token = GetTickCount64();
    if (GetProcessTimes(GetCurrentProcess(), &created, &exited, &kernel, &user)) {
        token = (static_cast<std::uint64_t>(created.dwHighDateTime) << 32u) | created.dwLowDateTime;
    }
    return std::to_string(GetCurrentProcessId()) + "-" + std::to_string(token);
}

std::string GameDate(std::uint32_t hours) {
    const auto days = (hours - FirstGameHour) / 24u;
    char value[32]{};
    std::snprintf(value, sizeof(value), "%04u.%02u.%02u", days / 360u,
        (days % 360u) / 30u + 1u, days % 30u + 1u);
    return value;
}

std::string CountryType(std::uintptr_t country) {
    return engine::DefinitionKey(engine::Pointer(country + fields::type));
}

std::optional<std::uint32_t> HumanCount(std::uintptr_t country) {
    // Build 0x6B12A621, OWN-03 / AI-02: count of keys in the reverse human-membership array.
    std::int32_t count = 0;
    if (!country || !engine::Read(country + 0x361C, count) || count < 0) return std::nullopt;
    return static_cast<std::uint32_t>(count);
}

Json StringOrNull(std::string value) {
    return value.empty() ? Json(nullptr) : Json(std::move(value));
}

std::string_view ModeName(ResearchMode mode) {
    switch (mode) {
    case ResearchMode::native: return "native";
    case ResearchMode::manual_hold: return "manual_hold";
    default: return "preference";
    }
}

void ResearchEvent(BoundResearch& binding, std::size_t area, std::string_view type, bool urgent,
    std::uint32_t hours, Json details = Json::object()) {
    const auto& o=binding.areas[area].order;
    if(o && !o->operation.empty() && (type=="research_action_failed" || type=="research_replaced" ||
        type=="research_preference_applied" || type=="research_replacement_readback" ||
        (type=="research_cancelled" && o->cancelOnly())))
        details["operation_id"]=o->operation;
    details["control_mode"] = ModeName(binding.areas[area].control_mode);
    details["pending_tech_key"] = StringOrNull(binding.areas[area].pending_tech_key);
    details["event"] = type;
    details["area"] = Areas[area];
    details["game_date"] = GameDate(hours);
    details["urgent"] = urgent;
    details["bound_country_id"] = binding.country_id;
    binding.events.push_back(std::move(details));
}

void FailResearch(BoundResearch& binding, std::size_t area, std::string_view state,
    std::string_view error, std::uint32_t hours) {
    auto& slot = binding.areas[area];
    auto key = std::exchange(slot.pending_tech_key, {});
    if(slot.order&&slot.order->cancelOnly())key=slot.order->replacement->old_key;
    if (slot.order && slot.order->phase.load() != ResearchPhase::invalid)
        slot.order->phase.store(ResearchPhase::unconfirmed);
    slot.action_state = state;
    slot.last_error = error;
    slot.last_change_date = GameDate(hours);
    slot.replacement_requested = false;
    ResearchEvent(binding, area, "research_action_failed", true, hours,
        {{"tech_key", StringOrNull(std::move(key))}, {"action_state", state}, {"reason", error}});
}

void ParkResearch(BoundResearch& binding,std::uint32_t hours) {
    for(std::size_t i=0;i<binding.areas.size();++i){
        auto& slot=binding.areas[i];
        slot.control_mode=ResearchMode::native;
        slot.hold_reported=false;
        if(slot.order&&slot.order->phase.load()==ResearchPhase::pending){
            if(slot.replacement_requested)slot.last_replacement["state"]="withdrawn";
            FailResearch(binding,i,"withdrawn","observation_cleared_before_submission",hours);
        }
    }
}

// The queue layout is also used by the existing research read tool. Keep this
// observation independent of that tool's progress/cost calculation.
std::optional<std::uintptr_t> CurrentTechnology(std::uintptr_t status, std::size_t area,
    std::uint32_t* index = nullptr) {
    const auto view = ReadResearchQueue(status, area, NativeInvalidResearchChoice());
    if (!view || (view->count && !IsValidResearchChoice(view->technology))) return {};
    if (index) *index = view->index;
    return view->technology;
}

// 0x8FF10A..0x8FF132 resolves the technology's index to its researched
// entry, then reads the completion level at +8. This also tracks repeatables.
std::optional<std::uint32_t> TechnologyIndex(std::uintptr_t technology) {
    std::uint32_t index{};
    if (!technology || !engine::Read(technology + 8, index) || index > 1000000u) return {};
    return index;
}

std::optional<std::uint32_t> CompletedLevel(std::uintptr_t status, std::optional<std::uint32_t> index,
    std::string_view key) {
    std::uint32_t count{};
    if (!index || !engine::Read(status + 0x44, count) || count > 1000000u) return {};
    if (*index >= count) return 0u;
    const auto lookup = engine::Pointer(status + 0x38);
    std::int32_t entry{};
    if (!lookup || !engine::Read(lookup + *index * 4, entry)) return {};
    if (entry < 0) return 0u;
    const auto completed = engine::Pointer(status + 0x20);
    std::uint32_t size{}, level{};
    std::uintptr_t entry_technology{};
    const auto address = completed + static_cast<std::uintptr_t>(entry) * 0x28;
    if (!completed || !engine::Read(status + 0x2C, size) || static_cast<std::uint32_t>(entry) >= size
        || !engine::Read(address + 0x10, entry_technology) || !entry_technology
        || engine::DefinitionKey(entry_technology) != key
        || !engine::Read(address + 8, level) || level == UINT32_MAX) return {};
    // Preserve the difference between a missing entry and a freshly inserted one.
    return level + 1;
}

Json DescribeCountry(std::uintptr_t base, std::uintptr_t country) {
    const auto name_address = country + fields::name;
    std::uint32_t founder = engine::InvalidId;
    engine::Read(country + fields::founder_species_ref, founder);
    const auto species = engine::Resolve(base, sdk::db::CSpecies, sdk::rt::CSpecies_id, founder);
    const auto government = engine::Pointer(country + fields::government);
    using namespace sdk::ent;
    // These layouts are read by upstream GovernmentManager::GetGovernmentState.
    const auto ethics = engine::DefinitionArrayKeys(country + fields::ethos + 0x10, country + fields::ethos + 0x18);
    const auto civics = government ? engine::DefinitionArrayKeys(government + 0x28, government + 0x34) : std::nullopt;

    return {
        {"name", StringOrNull(engine::PersistentName(base, name_address))},
        {"name_key", StringOrNull(engine::String(name_address + CPersistentName::key))},
        {"founder_species_id", species ? Json(founder) : Json(nullptr)},
        {"founder_species_name", species
            ? StringOrNull(engine::PersistentName(base, species + CSpecies::name)) : Json(nullptr)},
        {"government_type", government
            ? StringOrNull(engine::DefinitionKey(engine::Pointer(government + CGovernment::type))) : Json(nullptr)},
        {"authority", government
            ? StringOrNull(engine::DefinitionKey(engine::Pointer(government + CGovernment::authority))) : Json(nullptr)},
        {"ethics", ethics ? Json(*ethics) : Json(nullptr)},
        {"civics", civics ? Json(*civics) : Json(nullptr)}
    };
}

} // namespace

PlayerManager::PlayerManager(std::uintptr_t executable_base)
    : base_(executable_base), process_id_(ProcessIdentity()) {}

void PlayerManager::NotifySessionStarted() noexcept {
    std::lock_guard lock(research_mutex_);
    lifecycle_signal_.fetch_add(1, std::memory_order_release);
    native_session_signal_.fetch_add(1, std::memory_order_release);
    DisableResearchLocked();
}

void PlayerManager::RevokeObservation() {
    std::lock_guard lock(research_mutex_);
    lifecycle_signal_.fetch_add(1, std::memory_order_release);
    research_status_.store(0,std::memory_order_release);
    for(auto& [_,binding]:research_by_country_)ParkResearch(*binding,last_game_hours_);
    active_research_.reset();
    writer_.store(nullptr);
    resumable_.store(false);
    player_.reset();
}

void PlayerManager::DisableResearch() {
    std::lock_guard lock(research_mutex_);
    DisableResearchLocked();
}

void PlayerManager::DisableResearchLocked() {
    research_status_.store(0, std::memory_order_release);
    active_research_.reset();
    research_by_country_.clear();
    writer_.store(nullptr);
    resumable_.store(false);
}

std::optional<std::uint32_t> PlayerManager::LiveResearchHours(const BoundResearch& binding) const {
    // Read the live idler instead of relying on the frame's last sampled session.
    std::uintptr_t loading{};
    std::uint8_t multiplayer{};
    std::uint32_t hours{};
    if (binding.lifecycle != Lifecycle()
        || engine::Pointer(base_ + sdk::glob::g_CurrentGameState) != binding.state
        || engine::Pointer(base_ + sdk::glob::g_CurrentInGameIdler) != binding.idler
        || !engine::Read(base_ + sdk::glob::s_pLoadGameProgress, loading) || loading
        || !engine::Read(binding.idler + sdk::rt::CGameIdler_is_multiplayer, multiplayer) || multiplayer
        || !engine::Read(binding.state + sdk::rt::CGameState_date_hours, hours) || hours < binding.bound_hours) {
        return {};
    }
    const auto country = engine::Resolve(base_, sdk::db::CCountry, sdk::rt::CCountry_id, binding.country_id);
    if (binding.country_id==engine::InvalidId || !country || country != binding.country || !authority::ComputerControlled(country)) {
        return {};
    }
    return hours;
}

void PlayerManager::Refresh() {
    if (!base_) return;
    const auto native_session = native_session_signal_.load(std::memory_order_acquire);
    auto signal = lifecycle_signal_.load(std::memory_order_acquire);
    const auto state = engine::Pointer(base_ + sdk::glob::g_CurrentGameState);
    const auto idler = engine::Pointer(base_ + sdk::glob::g_CurrentInGameIdler);
    std::uintptr_t loading = 0;
    std::uint32_t hours = 0;
    std::uint8_t multiplayer = 0;
    if (!state || !idler || !engine::Read(base_ + sdk::glob::s_pLoadGameProgress, loading) || loading
        || !engine::Read(state + sdk::rt::CGameState_date_hours, hours) || hours < FirstGameHour
        || !engine::Read(idler + sdk::rt::CGameIdler_is_multiplayer, multiplayer)) {
        DisableResearch();
        session_.reset();
        player_.reset();
        order_actors_.clear();
        return;
    }

    // Losing a writer or a controlled actor revokes guards without replacing the
    // native world. Order history follows the native world and country object.
    bool revoke=Lifecycle()==UINT64_MAX;
    {
        std::lock_guard lock(research_mutex_);
        if(active_research_&&!authority::Actor(base_,active_research_->country_id,active_research_->country))revoke=true;
    }
    if (revoke) { RevokeObservation(); signal=lifecycle_signal_.load(std::memory_order_acquire); }
    if (!session_ || native_session != consumed_native_session_ || state != last_game_state_ || idler != last_idler_
        || hours < last_game_hours_ || session_->multiplayer != (multiplayer != 0)) {
        DisableResearch();
        ++generation_;
        order_actors_.clear();
        // An opaque alphabetic prefix also distinguishes a single-player
        // world from a numeric expression when a model copies the identifier.
        session_ = Session{(multiplayer ? "" : "sp-") + process_id_ + "-" + std::to_string(generation_),
                           generation_, GameDate(hours), multiplayer != 0};
        player_.reset();
    } else if ((hours - FirstGameHour) / 24u != (last_game_hours_ - FirstGameHour) / 24u) {
        session_->game_date = GameDate(hours);
    }
    std::erase_if(order_actors_, [&](const auto& item) {
        const auto country=ResolveCountry(item.first);
        return country&&country!=item.second.object;
    });
    consumed_signal_ = signal;
    consumed_native_session_ = native_session;
    last_game_state_ = state;
    last_idler_ = idler;
    last_game_hours_ = hours;

    if (player_) {
        const auto country = ResolveCountry(player_->country_id);
        if (!country || country != player_->research->country) ClearObservation();
    }
}

const std::optional<Session>& PlayerManager::CurrentSession() const {
    return session_;
}

const std::optional<PlayerContext>& PlayerManager::CurrentPlayer() const {
    return player_;
}

Json PlayerManager::BoundEmpireInfo() const {
    if (!player_) return Json::object();
    const auto country = ResolveCountry(player_->country_id);
    if (!country || country != player_->research->country) return Json::object();
    const auto humans = HumanCount(country);
    return {{"empire_type", StringOrNull(CountryType(country))},
        {"is_human_controlled", humans ? Json(*humans > 0) : Json(nullptr)}};
}

std::uintptr_t PlayerManager::ResolveCountry(std::uint32_t country_id) const {
    return session_ ? engine::Resolve(base_, sdk::db::CCountry, sdk::rt::CCountry_id, country_id) : 0;
}

std::uint32_t PlayerManager::LocalObservedCountryId() const {
    if (!session_) return engine::InvalidId;
    const auto country = ReadLocalCountry(base_ + sdk::fn::GetPlayerCountry);
    std::uint32_t id = engine::InvalidId;
    return country && engine::Read(country + sdk::rt::CCountry_id, id) && ResolveCountry(id) == country
        ? id : engine::InvalidId;
}

Json PlayerManager::ListEmpires(std::uint32_t offset, std::uint32_t limit) const {
    Json rows = Json::array();
    Json next_offset = nullptr;
    const auto table = session_ ? engine::OpenReferenceTable(base_, sdk::db::CCountry) : engine::ReferenceTable{};
    if (table.slots && offset < table.capacity) {
        const auto local_country = LocalObservedCountryId();
        const auto end = std::min(table.capacity, offset + MaxListScan);
        limit = std::clamp(limit, 1u, MaxListResults);
        auto index = offset;
        for (; index < end && rows.size() < limit; ++index) {
            const auto country = table.At(index);
            std::uint32_t id = engine::InvalidId;
            if (!country || !engine::Read(country + sdk::rt::CCountry_id, id) || id == engine::InvalidId
                || (id & sdk::rt::TPdxRef_index_mask) != index) continue;

            auto type = CountryType(country);
            auto row = DescribeCountry(base_, country);
            row["country_id"] = id;
            row["exists"] = true;
            const auto humans = HumanCount(country);
            row["controller_type"] = humans ? (*humans > 0 ? "human" : "ai") : "unknown";
            row["is_human_controlled"] = humans ? Json(*humans > 0) : Json(nullptr);
            row["human_controller_count"] = humans ? Json(*humans) : Json(nullptr);
            row["local_observed"] = id == local_country;
            row["can_observe"] = !session_->multiplayer && humans && *humans==0;
            row["empire_type"] = StringOrNull(type);
            row["country_type"] = StringOrNull(std::move(type));
            row["observed"] = player_ && player_->country_id == id;
            row["bound"] = player_ && player_->country_id == id;
            // The roster is a hint only. No writer or controller permission is issued here.
            const auto issue = m56::candidateIssue(base_, id);
            row["independent_ai_candidate"] = !issue;
            row["candidate_reason"] = issue ? issue : "independent_default_ai";
            row["takeover_allowed"] = !session_->multiplayer && !issue && player_ &&
                player_->country_id == id && Authorizes(writer_.load());
            row["takeover_preflight_required"] = true;
            if (session_->multiplayer) {
                // Preliminary roster information only. Pairing, authority,
                // command producer and bilateral witnesses are checked later.
                row["p0_candidate"] = !issue;
                row["p0_candidate_reason"] = issue ? issue : "independent_default_ai";
            }
            rows.push_back(std::move(row));
        }
        if (index < table.capacity) next_offset = index;
    }
    return {{"empires", std::move(rows)}, {"offset", offset}, {"next_offset", next_offset}, {"available", table.slots != 0}};
}

bool PlayerManager::BoundActorLive() const {
    return session_ && !session_->multiplayer && player_ && player_->research &&
        player_->session_id==session_->id && player_->session_generation==session_->generation &&
        player_->research->country_id==player_->country_id && consumed_signal_==Lifecycle() &&
        consumed_native_session_==native_session_signal_.load(std::memory_order_acquire) &&
        LiveResearchHours(*player_->research).has_value();
}

bool PlayerManager::Authorizes(const authority::Connection& writer) const {
    return authority::Live(writer) && writer_.load()==writer && BoundActorLive();
}

bool PlayerManager::ObserveAuthorized(std::uint32_t country,const authority::Connection& writer) {
    const auto current=writer_.load();
    if (!authority::Live(writer) || (current && current!=writer) || !session_ || session_->multiplayer ||
        consumed_signal_!=Lifecycle() || !Observe(country)) return false;
    writer_.store(writer);
    if (Authorizes(writer)) return true;
    RevokeObservation();
    return false;
}

bool PlayerManager::Observe(std::uint32_t country_id) {
    const auto country = ResolveCountry(country_id);
    if (!session_ || session_->multiplayer || country_id==engine::InvalidId || !authority::ComputerControlled(country)) return false;
    // Repeating a bind to the same live object preserves that binding's preferences.
    if (player_ && player_->country_id == country_id) {
        std::lock_guard lock(research_mutex_);
        if (active_research_ && active_research_->country == country && LiveResearchHours(*active_research_)) return true;
    }
    auto name = engine::PersistentName(base_, country + fields::name);
    if (name.empty()) name = engine::String(country + fields::name + sdk::ent::CPersistentName::key);
    auto binding = std::make_shared<BoundResearch>(BoundResearch{country_id, country,
        last_game_state_, last_idler_, last_game_hours_, consumed_signal_});
    std::lock_guard lock(research_mutex_);
    if (!LiveResearchHours(*binding)) return false;
    const auto cached = research_by_country_.find(country_id);
    if(cached!=research_by_country_.end()){
        const auto& retained=*cached->second;
        if(LiveResearchHours(retained))binding=cached->second;
        else if(retained.country==country&&retained.state==binding->state&&retained.idler==binding->idler){
            // An already-claimed native call can still publish its original
            // receipt. Wait for that call before copying its read-only state.
            if(std::ranges::any_of(retained.areas,[](const auto& slot){
                if(!slot.order)return false;
                const auto phase=slot.order->phase.load();
                return phase==ResearchPhase::claimed_primary||phase==ResearchPhase::claimed_tick;
            }))return false;
            binding->areas=retained.areas;
            binding->events=retained.events;
        }
    }
    // Ordinary preferences may be parked. A destructive replacement is scoped
    // to one uninterrupted observation, not just a reusable country number.
    if (active_research_ && active_research_!=binding) {
        for (std::size_t i=0;i<Areas.size();++i) {
            auto& slot=active_research_->areas[i];
            if (!slot.replacement_requested || !slot.order) continue;
            if (slot.order->phase.load()==ResearchPhase::claimed_tick) return false;
            slot.last_replacement["state"]="withdrawn";
            FailResearch(*active_research_,i,"replacement_failed","observation_changed",last_game_hours_);
        }
    }
    research_by_country_[country_id] = binding;
    const auto sequence=++binding_sequence_;
    auto& actor=order_actors_.try_emplace(country_id,OrderActor{country,sequence}).first->second;
    if(actor.object!=country)actor={country,sequence};
    player_ = PlayerContext{"observer-" + session_->id + "-" + std::to_string(country_id) + "-"
        + std::to_string(sequence), std::move(name), session_->id, country_id, session_->generation, actor.scope, binding};
    active_research_ = std::move(binding);
    research_status_.store(country + fields::tech_status, std::memory_order_release);
    return true;
}

bool PlayerManager::ClearObservation() {
    const bool had_player = player_.has_value();
    std::lock_guard lock(research_mutex_);
    research_status_.store(0, std::memory_order_release);
    if(active_research_){
        auto& binding=*active_research_;
        const auto hours=LiveResearchHours(binding);
        if(!hours)research_by_country_.erase(binding.country_id);
        else ParkResearch(binding,*hours);
    }
    writer_.store(nullptr);
    resumable_.store(false);
    active_research_.reset();
    player_.reset();
    return had_player;
}

bool PlayerManager::ResearchCancellationAvailable() const noexcept {
    return research_cancel::Profile(base_);
}

// Queue a cancellation by itself. No placeholder candidate, native picker
// preference or subsequent selection is ever created for this intent.
std::string_view PlayerManager::CancelResearch(std::string_view area,std::string_view expected,Json& result,
    const authority::Connection& writer,std::string_view operation) {
    const auto it=std::ranges::find(Areas,area);
    if(it==Areas.end()||expected.empty()||expected.size()>4096||expected.find('\0')!=expected.npos||
       !engine::IsUtf8(std::string(expected))||operation.empty())return "invalid_request";
    const auto index=static_cast<std::uint8_t>(it-Areas.begin());
    std::unique_lock lock(research_mutex_);
    if(!active_research_||!Authorizes(writer))return "not_bound";
    auto& binding=*active_research_;
    const auto hours=LiveResearchHours(binding);
    if(!hours)return "not_bound";
    auto& slot=binding.areas[index];
    result={{"area",area},{"action","cancel"},{"expected_current_tech_key",expected},{"country_id",binding.country_id},
        {"cancellation_attempted",false},{"selection_attempted",false},{"submitted",false},{"cancel_only",true}};
    const auto reject=[&](const char* why){result["reason"]=why;return std::string_view("unavailable_action");};
    if(slot.control_mode!=ResearchMode::manual_hold)return reject("manual_hold_required");
    if(!ResearchCancellationAvailable())return reject("native_cancel_profile_unavailable");
    if(slot.replacement_readback_pending)return reject("awaiting_post_cancel_readback");
    if(slot.replacement_requested||!slot.pending_tech_key.empty()||(slot.order&&InFlight(slot.order->phase.load())))
        return reject("research_order_pending");
    const auto status=binding.country+fields::tech_status;
    if(engine::Pointer(status+0x10)!=binding.country)return reject("research_owner_changed");
    const auto old=research_cancel::Only(status,index);
    if(!old)return reject("single_ordinary_technology_required");
    const auto current=engine::DefinitionKey(old->technology);
    if(current!=expected)return reject("current_technology_changed");
    const auto points=research_points::Active(status,old->item,old->technology);
    if(!points||!research_points::bank(status,index))return reject("research_points_unavailable");
    if(research_cancel::Only(status,index)!=old||!Authorizes(writer)||LiveResearchHours(binding)!=hours)
        return reject("research_scope_changed");
    auto order=std::make_shared<ResearchOrder>();
    order->operation=operation;
    order->track="next_day_cancel";
    order->replacement.emplace(*old,current,writer,true);
    slot.last_replacement={{"action","cancel"},{"cancel_only",true},{"from",current},{"tech_key",current},
        {"state","pending"},{"points_at_request",points->ToJson()},{"selection_confirmed",false}};
    slot.order=std::move(order);
    slot.replacement_requested=true;
    slot.action_state="cancellation_pending";
    slot.action_day=(*hours-FirstGameHour)/24u;
    slot.last_change_date=GameDate(*hours);
    slot.last_error.clear();
    result.update({{"tech_key",current},{"current_points",points->ToJson()},{"execution_track","next_day_cancel"},
        {"accepted",true},{"do_not_retry",true},{"slot_status",slot.action_state}});
    return "queued";
}

std::string_view PlayerManager::SetResearchPreference(std::string_view area, std::string_view key,
    bool replace, Json& result, bool force, bool confirm, const authority::Connection& writer,
    std::string_view operation, std::string_view expected_current) {
    if (confirm && !replace) return "invalid_request";
    if (!expected_current.empty() && (!confirm || expected_current==key || expected_current.size()>4096 ||
        expected_current.find('\0')!=expected_current.npos)) return "invalid_request";
    const auto it = std::ranges::find(Areas, area);
    if (it == Areas.end() || key.empty() || key.size() > 4096 || key.find('\0') != key.npos) return "invalid_request";
    std::string tech_key(key);
    if (!engine::IsUtf8(tech_key)) return "invalid_request";
    const auto index = static_cast<std::uint8_t>(it - Areas.begin());
    std::unique_lock lock(research_mutex_);
    if (!active_research_) return "not_bound";
    const auto owner = active_research_;
    auto& binding = *owner;
    const auto hours = LiveResearchHours(binding);
    if (!hours) return "not_bound";
    auto& slot = binding.areas[index];
    if (!force && slot.control_mode == ResearchMode::native) return "control_mode_native";
    const auto status = binding.country + fields::tech_status;
    if (engine::Pointer(status + 0x10) != binding.country) return "unavailable_action";
    const auto current = CurrentTechnology(status, index);
    if (!current) return "unavailable_action";
    const auto current_key = *current ? engine::DefinitionKey(*current) : std::string{};
    if (*current && current_key.empty()) return "unavailable_action";
    result = {{"area", area}, {"tech_key", key}, {"current_tech_key", StringOrNull(current_key)}, {"force", force},
        {"active_cancellation_supported", ResearchCancellationAvailable()}, {"slot_busy", *current != 0}};
    if (!expected_current.empty()) {
        result["expected_current_tech_key"]=expected_current;
        if (current_key!=expected_current) {
            result.update({{"reason","current_technology_changed"},{"submitted",false},
                {"cancellation_attempted",false},{"current_project_preserved",*current!=0}});
            return "replacement_failed";
        }
    }
    if(slot.replacement_requested&&slot.order&&slot.order->cancelOnly())return "research_submission_in_progress";
    if (current_key == key) return "already_researching";
    if (!slot.pending_tech_key.empty() && slot.order && InFlight(slot.order->phase.load()))
        return slot.pending_tech_key == key ? slot.action_state : "research_submission_in_progress";
    auto reject=[&](std::string_view reason) {
        result["reason"] = reason;
        result["cancellation_attempted"] = false;
        result["current_project_preserved"] = *current!=0;
        result["slot_status"] = *current ? "research_slot_busy":"slot_idle";
        result["pending_tech_key"] = StringOrNull(slot.pending_tech_key);
        return std::string_view("replacement_failed");
    };
    if(slot.replacement_readback_pending) {
        result["do_not_retry"]=true;
        result["last_replacement"]=slot.last_replacement;
        return reject("awaiting_post_cancel_readback");
    }
    std::optional<research_cancel::Single> old;
    if (confirm || (*current && replace)) {
        // Neither legacy replace_current (default true) nor force authorizes cancellation.
        if (!ResearchCancellationAvailable()) return reject(BusyCancelUnavailable);
        if (!confirm) return reject("cancel_confirmation_required");
        if (!Authorizes(writer)) return "not_bound";
        if (slot.control_mode!=ResearchMode::manual_hold) return reject("manual_hold_required");
        old=research_cancel::Only(status,index);
        if (!old || old->technology!=*current) return reject("single_active_technology_required");
        const auto points=research_points::Active(status,old->item,old->technology);
        if (!points) return reject("active_progress_unreadable");
        result["current_points"]=points->ToJson();
        if (!slot.pending_tech_key.empty()) {
            if (slot.order && slot.order->replacement && slot.order->phase.load()==ResearchPhase::pending &&
                slot.order->replacement->writer==writer && slot.order->replacement->old==*old &&
                slot.pending_tech_key==key && FindCandidate(status,index,key)==slot.order->technology) {
                result.update({{"deduplicated",true},{"replacement_requested",true},{"force",false},
                    {"slot_status","replacement_pending"},{"last_replacement",slot.last_replacement}});
                return slot.action_state;
            }
            return reject("research_preference_pending");
        }
        result["force"]=false;
        result["cancellation_attempted"]=false;
    } else if (slot.replacement_requested) {
        return reject("replacement_already_pending");
    }
    lock.unlock();
    const auto candidate = FindCandidate(status, index, key);
    if (!candidate) {
        result["reason"] = "research_candidate_pool_unavailable";
        return "unavailable_action";
    }
    result["in_candidate_pool"] = *candidate != 0;
    if (!*candidate || !IsValidResearchChoice(*candidate)) {
        result["requery"] = "get_research";
        result["submitted"] = false;
        result["reason"] = !*candidate ? "technology_not_in_candidate_pool" : "technology_not_resolved";
        return "invalid_technology";
    }
    if (!ResearchAreaMatches(base_, binding.country, *candidate, index)) {
        result["reason"] = "technology_area_mismatch";
        return "invalid_technology";
    }
    if (old && (!ResearchAreaMatches(base_,binding.country,*current,index) ||
        ResearchLevelCapReached(status,*candidate)!=false ||
        !research_cancel::Prerequisites(base_,binding.country,*candidate))) {
        result["reason"]="replacement_prerequisites_unverified";
        return "invalid_technology";
    }
    if (!*current && !CanQueueTechnology(base_, status, *candidate)) {
        result["native_valid"] = false;
        const auto cap = ResearchLevelCapReached(status, *candidate);
        result["reason"] = cap.value_or(false) ? "technology_level_cap_reached" : "native_research_validation_rejected";
        return "invalid_technology";
    }

    lock.lock();
    if (active_research_ != owner || !LiveResearchHours(binding)) return "not_bound";
    if(slot.replacement_requested&&slot.order&&slot.order->cancelOnly())return "research_submission_in_progress";
    if (old && (!Authorizes(writer) || slot.control_mode!=ResearchMode::manual_hold ||
        !slot.pending_tech_key.empty() || research_cancel::Only(status,index)!=old ||
        LiveResearchHours(binding)!=hours)) return reject("replacement_scope_changed");
    if (slot.order && !slot.pending_tech_key.empty() && InFlight(slot.order->phase.load()))
        return slot.pending_tech_key == key ? slot.action_state : "research_submission_in_progress";
    if (!force && slot.control_mode == ResearchMode::native) return "control_mode_native";
    if (CurrentTechnology(status, index) != current || FindCandidate(status, index, key) != candidate) {
        result["reason"] = "research_state_changed";
        return "unavailable_action";
    }
    if (slot.order && slot.order->phase.load() == ResearchPhase::pending && slot.pending_tech_key == key
        && slot.order->technology == *candidate && slot.order->force == force) return slot.action_state;
    slot.order = std::make_shared<ResearchOrder>();
    slot.order->operation=operation;
    slot.order->technology = *candidate;
    slot.order->force = force && !old;
    slot.pending_tech_key = std::move(tech_key);
    slot.replacement_requested = old.has_value();
    if (old) {
        slot.order->replacement.emplace(*old,current_key,writer);
        slot.last_replacement={{"from",current_key},{"to",key},{"state","pending"},
            {"points_at_request",result["current_points"]},
            {"cancellation_attempted",false},{"cancellation_confirmed",false},{"selection_confirmed",false}};
        result["replacement_requested"]=true;
        result["execution_track"]="next_day_replace";
    }
    slot.action_state = "preference_queued";
    slot.action_day = (*hours - FirstGameHour) / 24u;
    slot.last_change_date = GameDate(*hours);
    slot.last_error.clear();
    slot.hold_reported = false;
    result["slot_status"] = old ? "replacement_pending" : !*current ? "slot_idle" : "slot_currently_busy_will_apply_when_free";
    return slot.action_state;
}

std::string_view PlayerManager::SetResearchMode(std::string_view area, std::string_view mode, bool release) {
    if (area != "all" && std::ranges::find(Areas, area) == Areas.end()) return "invalid_request";
    ResearchMode value;
    if (mode == "native") value = ResearchMode::native;
    else if (mode == "preference") value = ResearchMode::preference;
    else if (mode == "manual_hold") value = ResearchMode::manual_hold;
    else return "invalid_request";

    std::lock_guard lock(research_mutex_);
    if (!active_research_) return "not_bound";
    auto& binding = *active_research_;
    const auto hours = LiveResearchHours(binding);
    if (!hours) return "not_bound";
    if (value == ResearchMode::manual_hold && !NativeInvalidResearchChoice()) return "unavailable_action";
    for (std::size_t i = 0; i < binding.areas.size(); ++i) {
        auto& slot = binding.areas[i];
        if (area != "all" && area != Areas[i]) continue;
        if (slot.control_mode == value && (!release || slot.pending_tech_key.empty())) continue;
        const auto previous = ModeName(slot.control_mode);
        slot.control_mode = value;
        slot.last_change_date = GameDate(*hours);
        slot.hold_reported = false;
        if (slot.replacement_requested && value!=ResearchMode::manual_hold && slot.order &&
            slot.order->phase.load()==ResearchPhase::pending) {
            slot.last_replacement["state"]="withdrawn";
            FailResearch(binding,i,"replacement_failed","manual_hold_released",*hours);
        }
        // Only a pending preference under this lock has definitely not been consumed.
        // Preserve the original operation ID until its cancellation has reached the journal.
        if (release && value==ResearchMode::native && slot.order &&
            !slot.pending_tech_key.empty() && !slot.replacement_requested &&
            slot.order->phase.load()==ResearchPhase::pending) {
            FailResearch(binding,i,"withdrawn","manual_hold_released_before_submission",*hours);
        }
        if (value == ResearchMode::native && (!slot.order || !InFlight(slot.order->phase.load()))) {
            slot.pending_tech_key.clear();
            slot.order.reset();
            slot.last_error.clear();
            slot.replacement_requested = false;
            slot.action_state = "idle";
        }
        ResearchEvent(binding, i, "research_control_changed", false, *hours,
            {{"previous_mode", previous}, {"control_mode", mode}, {"released", release}});
        if (value == ResearchMode::manual_hold && slot.sampled && slot.queue_readable && slot.current_tech_key.empty()
            && slot.pending_tech_key.empty()) {
            ResearchEvent(binding, i, "research_slot_idle", true, *hours);
        }
    }
    return "ok";
}

std::uintptr_t PlayerManager::PickResearch(std::uintptr_t status, std::uint8_t area, std::uintptr_t original) {
    if (area >= Areas.size() || status != research_status_.load(std::memory_order_acquire)) return original;
    std::lock_guard lock(research_mutex_);
    if (!active_research_ || status != active_research_->country + fields::tech_status) return original;
    auto& binding = *active_research_;
    auto& slot = binding.areas[area];
    const auto hours = LiveResearchHours(binding);
    if (!hours || engine::Pointer(status + 0x10) != binding.country) return original;

    const bool hold = slot.control_mode == ResearchMode::manual_hold;
    const bool has_choice = IsValidResearchChoice(original);
    if (slot.order && !slot.pending_tech_key.empty() && InFlight(slot.order->phase.load())) {
        const auto invalid = NativeInvalidResearchChoice();
        return invalid ? invalid : original;
    }
    if (slot.order && !slot.pending_tech_key.empty() && !slot.replacement_requested
        && (slot.order->force || hold || has_choice)) {
        const auto current = CurrentTechnology(status, area);
        if (!current || *current) return original;
        const auto candidate = FindCandidate(status, area, slot.pending_tech_key);
        if (candidate && *candidate && *candidate == slot.order->technology
            && IsValidResearchChoice(*candidate) && ResearchAreaMatches(base_, binding.country, *candidate, area)
            && CanQueueTechnology(base_, status, *candidate)) {
            auto expected = ResearchPhase::pending;
            if (!slot.order->phase.compare_exchange_strong(expected, ResearchPhase::claimed_primary))
                return original;
            slot.order->track = "native_picker";
            slot.last_pick = slot.pending_tech_key;
            slot.action_state = "waiting_for_selection";
            slot.action_day = (*hours - FirstGameHour) / 24u;
            slot.last_change_date = GameDate(*hours);
            slot.order->phase.store(ResearchPhase::submitted_primary);
            return *candidate;
        }
        if (!candidate || *candidate != slot.order->technology) {
            FailResearch(binding, area, "invalid_technology", !candidate ?
                "research_candidate_pool_unavailable" : "research_candidate_changed", *hours);
        } else if (!IsValidResearchChoice(*candidate) || has_choice) {
            FailResearch(binding, area, "invalid_technology", "technology_no_longer_queueable", *hours);
        }
    }
    if (!hold || !has_choice) return original;
    const auto invalid = NativeInvalidResearchChoice();
    if (!invalid) {
        if (slot.last_error != "native_invalid_technology_unavailable")
            FailResearch(binding, area, "replacement_failed", "native_invalid_technology_unavailable", *hours);
        return original;
    }
    if (!slot.hold_reported) {
        ResearchEvent(binding, area, "research_hold_blocked", false, *hours);
        slot.hold_reported = true;
    }
    return invalid;
}

std::uint32_t PlayerManager::GameDay() const {
    return last_game_hours_ >= FirstGameHour ? (last_game_hours_ - FirstGameHour) / 24u : 0u;
}

void PlayerManager::ProcessResearchReplacement(std::uint8_t area) {
    std::unique_lock lock(research_mutex_,std::try_to_lock);
    if (!lock || !active_research_) return;
    const auto binding=active_research_;
    auto& slot=binding->areas[area];
    const auto order=slot.order;
    const auto hours=LiveResearchHours(*binding);
    if (!hours || !slot.replacement_requested || !order || !order->replacement ||
        order->phase.load()!=ResearchPhase::pending || !construction_hooks::IsLogicTickFor(binding->state)) return;
    const auto day=(*hours-FirstGameHour)/24u;
    if (day<=slot.action_day) return;
    const bool expired=day-slot.action_day!=1;
    const auto& intent=*order->replacement;
    const auto key=slot.pending_tech_key;
    const auto status=binding->country+fields::tech_status;
    const auto target=order->technology;
    const auto old=intent.old.technology;
    const bool cancelOnly=intent.cancel_only;
    order->track=cancelOnly?"next_day_cancel":"next_day_replace";
    order->phase.store(ResearchPhase::claimed_tick);
    slot.action_state="cancelling_current";
    lock.unlock();

    // The picker can reenter during native evaluation. No mutex is held across
    // game calls. Revalidate the same live writer and the exact old item at
    // the last boundary before either irreversible step.
    auto authorized=[&] {
        std::unique_lock guard(research_mutex_,std::try_to_lock);
        return guard && active_research_==binding && slot.order==order && slot.replacement_requested &&
            slot.control_mode==ResearchMode::manual_hold && authority::Live(intent.writer) &&
            writer_.load()==intent.writer && LiveResearchHours(*binding)==hours &&
            construction_hooks::IsLogicTickFor(binding->state) && ResearchCancellationAvailable() &&
            engine::Pointer(status+0x10)==binding->country;
    };
    auto card=[&] {
        return FindCandidate(status,area,key)==target && IsValidResearchChoice(target) &&
            ResearchAreaMatches(base_,binding->country,target,area) &&
            ResearchLevelCapReached(status,target)==false &&
            research_cancel::Prerequisites(base_,binding->country,target);
    };
    auto empty=[&] {
        const auto q=ReadResearchQueue(status,area,NativeInvalidResearchChoice());
        return q && !q->count;
    };
    bool attempted=false,cancelled=false,selecting=false,unknown=false;
    std::optional<research_points::Amounts> before_points,selected_points;
    std::optional<research_points::Amount> saved_after,stored_before,stored_after,stored_final,target_saved;
    auto adjacent=[&]{
        Json rows=Json::array();
        for(unsigned i=0;i<3;++i)if(i!=area){
            auto row=research_points::researchSlot(base_,status,i);
            if(!row.is_object())return Json(nullptr);
            row["area"]=Areas[i];
            rows.push_back(std::move(row));
        }
        return rows;
    };
    Json adjacent_before,adjacent_after,adjacent_final;
    auto execute=[&]()->const char* {
        if (expired) return cancelOnly?"cancellation_window_expired":"replacement_window_expired";
        if (!authorized()) return "replacement_scope_changed";
        if (research_cancel::Only(status,area)!=intent.old || engine::DefinitionKey(old)!=intent.old_key ||
            !ResearchAreaMatches(base_,binding->country,old,area)) return "active_research_changed";
        if (!cancelOnly&&!card()) return "replacement_candidate_changed";
        if (!authorized()) return "replacement_scope_changed";
        research_cancel::Command command{base_};
        if (const auto why=command.Validate(binding->country_id,old)) return why;
        if (!authorized() || (!cancelOnly&&!card()) || !command.Matches(binding->country_id,old) ||
            research_cancel::Only(status,area)!=intent.old || !authorized()) return "replacement_scope_changed";
        before_points=research_points::Active(status,intent.old.item,old);
        stored_before=research_points::bank(status,area);
        adjacent_before=adjacent();
        if(!stored_before||!adjacent_before.is_array())return "research_snapshot_unavailable";
        if (!before_points || !authorized() || research_cancel::Only(status,area)!=intent.old)
            return "active_progress_or_scope_changed";
        attempted=true;
        if (!command.Run() || !authorized() || !empty()) {
            unknown=true;
            return "cancellation_readback_unconfirmed";
        }
        cancelled=true;
        saved_after=research_points::Saved(status,old);
        stored_after=research_points::bank(status,area);
        adjacent_after=adjacent();
        if(!saved_after||*saved_after!=before_points->total()||stored_before!=stored_after||
           adjacent_before!=adjacent_after)return "research_changed_after_cancellation";
        if(cancelOnly)return authorized()&&empty()?nullptr:"cancellation_scope_changed_after_execute";
        target_saved=research_points::Saved(status,target);
        if(!target_saved)return "target_progress_unavailable_after_cancel";
        if (!card()) return "candidate_changed_after_cancel";
        if (!authorized() || !empty() || !CanQueueTechnology(base_,status,target) ||
            FindCandidate(status,area,key)!=target || !empty() || !authorized())
            return "selection_unavailable_after_cancel";
        selecting=true;
        const auto submitted=SubmitResearchOnLogicThread(base_,status,target);
        if (submitted==ResearchSubmitResult::rejected) return "selection_rejected_after_cancel";
        if (submitted==ResearchSubmitResult::submitted && authorized()) {
            auto q=research_cancel::Only(status,area);
            if (q && q->technology==target && engine::DefinitionKey(target)==key && authorized()) {
                selected_points=research_points::Active(status,q->item,target);
                stored_final=research_points::bank(status,area);
                adjacent_final=adjacent();
                if (authorized() && research_cancel::Only(status,area)==q) return nullptr;
            }
        }
        unknown=true;
        return "selection_readback_unconfirmed";
    };
    const char* reason{};
    try { reason=execute(); }
    catch (...) {unknown=attempted;reason="replacement_evidence_unreadable";}
    // The cancellation removed the original queue item. Never put that
    // item back, refund points, or issue a compensating selection. Take a
    // new queue view even if the next native call explicitly rejected.
    std::optional<std::string> observed;
    if(cancelled && reason) try {
        if(authorized()) {
            const auto current=CurrentTechnology(status,area);
            if(current) {
                auto actual=*current?engine::DefinitionKey(*current):std::string{};
                if((!*current || !actual.empty()) && CurrentTechnology(status,area)==current && authorized())
                    observed=std::move(actual);
            }
        }
    } catch(...) {}
    lock.lock();
    if (slot.order!=order) return;
    if(cancelOnly){
        const bool complete=!reason&&attempted&&cancelled&&before_points&&saved_after&&
            *saved_after==before_points->total()&&stored_before&&stored_after==stored_before&&
            adjacent_before.is_array()&&adjacent_before==adjacent_after;
        auto& proof=slot.last_replacement;
        proof.update({{"state",complete?"cancelled":attempted?"outcome_unknown":"rejected"},
            {"country_id",binding->country_id},{"expected_current_tech_key",intent.old_key},
            {"execution_track","next_day_cancel"},{"cancellation_attempted",attempted},
            {"submitted",cancelled?Json(true):attempted?Json(nullptr):Json(false)},
            {"cancellation_confirmed",cancelled},{"readback_confirmed",complete},{"completion_confirmed",complete},
            {"selection_attempted",false},{"selection_confirmed",false},{"points_preserved",complete},
            {"other_areas_preserved",adjacent_before.is_array()&&adjacent_before==adjacent_after},
            {"points_before_cancel",before_points?before_points->ToJson():Json(nullptr)},
            {"old_saved_after_cancel_raw",saved_after?Json(*saved_after):Json(nullptr)},
            {"stored_before_raw",stored_before?Json(*stored_before):Json(nullptr)},
            {"stored_after_cancel_raw",stored_after?Json(*stored_after):Json(nullptr)},
            {"final_slot_state",complete?"idle":"unknown"},{"do_not_retry",attempted}});
        if(!complete){
            const auto why=reason?reason:"cancellation_readback_unconfirmed";
            order->phase.store(attempted?ResearchPhase::unconfirmed:ResearchPhase::invalid);
            slot.replacement_readback_pending=attempted;
            FailResearch(*binding,area,attempted?"outcome_unknown":"cancellation_failed",why,*hours);
            binding->events.back().update(proof);
            binding->events.back()["reason"]=why;
            return;
        }
        order->phase.store(ResearchPhase::cancelled);
        slot.replacement_requested=false;
        slot.action_state="cancelled";
        slot.last_change_date=GameDate(*hours);
        slot.hold_reported=false;
        ResearchEvent(*binding,area,"research_cancelled",true,*hours,proof);
        return;
    }
    const auto state=!reason?"replaced":unknown?"outcome_unknown":
        cancelled?"cancelled_selection_failed":"replacement_rejected";
    auto& receipt=slot.last_replacement;
    receipt["points_before_cancel"]=before_points?before_points->ToJson():Json(nullptr);
    receipt["old_saved_after_cancel_raw"]=saved_after?Json(*saved_after):Json(nullptr);
    receipt["old_saved_minus_active_raw"]=saved_after && before_points?
        Json(*saved_after-before_points->total()):Json(nullptr);
    receipt["points_after_selection"]=selected_points?selected_points->ToJson():Json(nullptr);
    receipt["stored_before_raw"]=stored_before?Json(*stored_before):Json(nullptr);
    receipt["stored_after_cancel_raw"]=stored_after?Json(*stored_after):Json(nullptr);
    receipt["stored_raw"]=stored_final?Json(*stored_final):Json(nullptr);
    receipt["saved_before_raw"]=target_saved?Json(*target_saved):Json(nullptr);
    receipt["other_areas"]=adjacent_before;
    receipt["other_areas_preserved"]=!reason&&adjacent_before==adjacent_after&&adjacent_before==adjacent_final;
    receipt["points_preserved"]=!reason&&target_saved&&selected_points&&selected_points->total()==*target_saved&&
        stored_before==stored_after&&stored_before==stored_final&&receipt["other_areas_preserved"]==true;
    receipt["points_readback_complete"]=stored_before&&stored_after&&stored_final&&adjacent_final.is_array()&&before_points.has_value() && (!attempted || saved_after.has_value()) &&
        (!selecting || selected_points.has_value());
    receipt.update({{"state",state},{"game_date",GameDate(*hours)},{"cancellation_attempted",attempted},
        {"cancellation_confirmed",cancelled},{"selection_attempted",selecting},{"selection_confirmed",!reason},
        {"do_not_retry",unknown || (cancelled && reason)},{"reason",reason?Json(reason):Json(nullptr)},{"mp_supported",false}});
    if(cancelled && reason) {
        slot.replacement_readback_pending=true;
        receipt.update({{"partial_execution",true},{"failure_stage","selection_after_cancel"},
            {"final_slot_state",!observed?"unknown":observed->empty()?"idle":"occupied"},
            {"final_tech_key",observed?StringOrNull(*observed):Json(nullptr)},
            {"recovery_required",true},{"recovery_action","refresh_research_before_new_decision"}});
    }
    if (cancelled) ResearchEvent(*binding,area,"research_cancelled",true,*hours,
        {{"tech_key",intent.old_key},{"requested_tech_key",key},{"replacement_state",state},
            {"points_before_cancel",receipt["points_before_cancel"]},{"old_saved_after_cancel_raw",
            receipt["old_saved_after_cancel_raw"]}});
    if (reason) {
        order->phase.store(unknown?ResearchPhase::unconfirmed:ResearchPhase::invalid);
        FailResearch(*binding,area,unknown?"outcome_unknown":"replacement_failed",reason,*hours);
        binding->events.back()["last_replacement"]=receipt;
        if(cancelled) binding->events.back().update({{"cancellation_confirmed",true},
            {"selection_confirmed",false},{"partial_execution",true},{"do_not_retry",true},
            {"recovery_required",true},{"recovery_action",receipt["recovery_action"]}});
        return;
    }
    order->phase.store(ResearchPhase::queued);
    slot.pending_tech_key.clear();
    slot.last_pick=key;
    slot.last_change_date=GameDate(*hours);
    slot.action_state="applied";
    slot.replacement_requested=false;
    ResearchEvent(*binding,area,"research_replaced",true,*hours,receipt);
}

void PlayerManager::ProcessResearchFallback() {
    for (std::uint8_t area = 0; area < Areas.size(); ++area) {
        std::unique_lock lock(research_mutex_, std::try_to_lock);
        if (!lock || !active_research_) return;
        const auto binding = active_research_;
        if (!construction_hooks::IsLogicTickFor(binding->state)) return;
        const auto hours = LiveResearchHours(*binding);
        if (!hours) return;
        const auto day = (*hours - FirstGameHour) / 24u;
        auto& slot = binding->areas[area];
        const auto order = slot.order;
        if (!order || (!slot.replacement_requested&&slot.pending_tech_key.empty()) || day <= slot.action_day
            || order->phase.load() != ResearchPhase::pending) continue;
        if (slot.replacement_requested) {
            lock.unlock();
            ProcessResearchReplacement(area);
            continue;
        }
        const auto status = binding->country + fields::tech_status;
        const auto current = CurrentTechnology(status, area);
        if (!current || engine::Pointer(status + 0x10) != binding->country) continue;
        if (*current) continue;
        const auto key = slot.pending_tech_key;
        lock.unlock();

        const auto tech = order->technology;
        const bool valid = LiveResearchHours(*binding) && construction_hooks::IsLogicTickFor(binding->state)
            && IsValidResearchChoice(tech) && engine::DefinitionKey(tech) == key
            && ResearchAreaMatches(base_, binding->country, tech, area);
        // The claim is the irrevocable submission point. A clear/release/rebind or competing
        // picker during validation wins this race. No plugin lock spans the native call.
        if (!lock.try_lock()) return;
        if (active_research_ != binding || slot.order != order || slot.pending_tech_key != key
            || !LiveResearchHours(*binding)) continue;
        if (CurrentTechnology(status, area) != std::optional<std::uintptr_t>{0}) continue;
        const auto candidate = FindCandidate(status, area, key);
        if (!candidate || *candidate != tech || !valid) {
            order->phase.store(ResearchPhase::invalid);
            FailResearch(*binding, area, "invalid_technology", !candidate ? "research_candidate_pool_unavailable"
                : *candidate != tech ? "research_candidate_changed" : "technology_no_longer_queueable", *hours);
            continue;
        }
        auto expected = ResearchPhase::pending;
        if (!order->phase.compare_exchange_strong(expected, ResearchPhase::claimed_tick)) continue;
        order->track = "next_day";
        slot.last_pick = key;
        slot.action_state = "waiting_for_selection";
        slot.action_day = day;
        slot.last_change_date = GameDate(*hours);
        lock.unlock();
        switch (SubmitResearchOnLogicThread(base_, status, tech)) {
        case ResearchSubmitResult::submitted: order->phase.store(ResearchPhase::submitted_tick); break;
        case ResearchSubmitResult::rejected: order->phase.store(ResearchPhase::invalid); break;
        case ResearchSubmitResult::unavailable: order->phase.store(ResearchPhase::unconfirmed); break;
        }
    }
}

Json PlayerManager::SampleResearchControl() {
    std::lock_guard lock(research_mutex_);
    if (!active_research_) return Json::array();
    auto& binding = *active_research_;
    const auto hours = LiveResearchHours(binding);
    if (!hours) {
        // Never label a previous day or binding as a fresh slot sample.
        for (auto& slot : binding.areas) slot.queue_readable = false;
        return Json::array();
    }
    const auto day = (*hours - FirstGameHour) / 24u;
    const auto status = binding.country + fields::tech_status;
    for (std::size_t i = 0; i < Areas.size(); ++i) {
        auto& slot = binding.areas[i];
        slot.queue_readable = false;
        const auto current = CurrentTechnology(status, i, &slot.queue_index);
        if (!current) continue;
        auto key = *current ? engine::DefinitionKey(*current) : std::string{};
        if (*current && key.empty()) continue;
        slot.queue_readable = true;
        const bool changed = slot.sampled && key != slot.current_tech_key;
        const bool became_idle = key.empty() && (changed || !slot.sampled);
        const auto index = TechnologyIndex(*current);
        const auto level = CompletedLevel(status, index, key);

        // Queue and completion table can publish in different frames. Keep one
        // short, per-area observation across the edge. Never infer a completed
        // technology just from an empty queue, cancellation or changed key.
        if (slot.completion_probe) {
            const auto& p = *slot.completion_probe;
            if (p.key == key || day < p.day || day - p.day > 1) slot.completion_probe.reset();
            else if (const auto after = CompletedLevel(status,p.index,p.key); after && *after > p.level) {
                ResearchEvent(binding,i,"research_completed",true,*hours,
                    {{"tech_key",p.key},{"native_completed_level",*after-1},{"delayed_readback",true}});
                slot.completion_probe.reset();
            }
        }
        if (slot.sampled && !slot.current_tech_key.empty() && slot.completed_level) {
            const auto observed = changed ? CompletedLevel(status, slot.technology_index, slot.current_tech_key) : level;
            if (observed && *observed > *slot.completed_level) {
                ResearchEvent(binding, i, "research_completed", true, *hours,
                    {{"tech_key", slot.current_tech_key}, {"native_completed_level", *observed - 1}});
            } else if (changed && slot.technology_index) {
                slot.completion_probe = ResearchControlState::CompletionProbe{
                    slot.current_tech_key,*slot.technology_index,*slot.completed_level,day};
            }
        }
        if (changed) {
            if (!slot.current_tech_key.empty()) slot.previous_tech_key = slot.current_tech_key;
            slot.last_change_date = GameDate(*hours);
            if (key.empty()) slot.hold_reported = false;
            ResearchEvent(binding, i, key.empty() || slot.queue_index ? "research_slot_changed" : "research_started", false, *hours,
                {{"tech_key", StringOrNull(key)}, {"previous_tech_key", StringOrNull(slot.previous_tech_key)}});
        }
        slot.current_tech_key = std::move(key);
        if (changed || index) slot.technology_index = index;
        if (changed || level) slot.completed_level = level;
        slot.sampled = true;
        if(slot.replacement_readback_pending) {
            // Emit a single independent, fresh readback. A later matching
            // selection is evidence of the slot, not proof of its producer.
            auto& r=slot.last_replacement;
            r.update({{"reconciled_slot_state",slot.current_tech_key.empty()?"idle":"occupied"},
                {"reconciled_tech_key",StringOrNull(slot.current_tech_key)},
                {"reconciled_date",GameDate(*hours)},{"automatic_resubmission",false},
                {"do_not_retry",r.at("state")=="outcome_unknown"},
                {"recovery_action",slot.current_tech_key.empty()?
                    "query_candidates_and_select_or_release_hold":"inspect_current_research"}});
            ResearchEvent(binding,i,"research_replacement_readback",true,*hours,r);
            slot.replacement_readback_pending=false;
        }
        if (became_idle) {
            ResearchEvent(binding, i, "research_slot_idle", true, *hours,
                {{"transition",changed ? "became_idle" : "initially_idle"},
                 {"pending_selection",!slot.pending_tech_key.empty()}});
        }

        const auto phase = slot.order ? slot.order->phase.load() : ResearchPhase::unconfirmed;
        if (phase == ResearchPhase::claimed_tick || phase == ResearchPhase::claimed_primary) continue;
        if (slot.replacement_requested) continue; // only the two-stage transaction can confirm this order
        if (slot.order && !slot.pending_tech_key.empty() && slot.current_tech_key == slot.pending_tech_key) {
            if (phase == ResearchPhase::pending) slot.order->track = "observed_existing";
            ResearchEvent(binding, i, "research_preference_applied", true, *hours,
                {{"tech_key", slot.pending_tech_key}, {"track", slot.order->track},
                 {"selection_attributed",phase==ResearchPhase::submitted_primary||phase==ResearchPhase::submitted_tick}});
            slot.order->phase.store(ResearchPhase::queued);
            slot.pending_tech_key.clear();
            slot.replacement_requested = false;
            slot.action_state = "applied";
            slot.last_change_date = GameDate(*hours);
        } else if (slot.action_state == "waiting_for_selection") {
            if (phase == ResearchPhase::invalid || phase == ResearchPhase::unconfirmed) {
                FailResearch(binding, i, "replacement_failed", phase == ResearchPhase::invalid
                    ? "native_research_validation_rejected" : "native_submission_unconfirmed", *hours);
            } else if (!slot.current_tech_key.empty() || day - slot.action_day >= 2) {
                FailResearch(binding, i, "replacement_failed", "selection_not_confirmed", *hours);
            }
        }
    }
    return Json(std::exchange(binding.events, {}));
}

Json PlayerManager::ResearchControl(bool slots_only) const {
    std::lock_guard lock(research_mutex_);
    Json areas = Json::object();
    if (!active_research_) return areas;
    for (std::size_t i = 0; i < Areas.size(); ++i) {
        const auto& slot = active_research_->areas[i];
        const auto activity = !slot.queue_readable ? "unknown" : slot.current_tech_key.empty() ? "idle"
            : slot.queue_index ? "queued_behind_project" : "researching";
        if (slots_only) {
            // Reuse RecordState's observation. A pending selection cannot be
            // treated as a free slot, even when native publication is delayed.
            areas[Areas[i]] = !slot.queue_readable ? "unknown" :
                slot.replacement_requested&&slot.order&&slot.order->cancelOnly()?"cancellation_pending":
                !slot.pending_tech_key.empty() ? "selection_pending" : activity;
            continue;
        }
        areas[Areas[i]] = {{"control_mode", ModeName(slot.control_mode)},
            {"current_tech_key", slot.queue_readable ? StringOrNull(slot.current_tech_key) : Json(nullptr)},
            {"queue_index", slot.queue_readable && !slot.current_tech_key.empty() ? Json(slot.queue_index) : Json(nullptr)},
            {"pending_tech_key", StringOrNull(slot.pending_tech_key)}, {"previous_tech_key", StringOrNull(slot.previous_tech_key)},
            {"replacement_requested", slot.replacement_requested&&slot.order&&!slot.order->cancelOnly()},
            {"cancellation_pending",slot.replacement_requested&&slot.order&&slot.order->cancelOnly()},
            {"last_replacement",slot.last_replacement}, {"slot_state",activity},
            {"action_state", slot.action_state=="idle" ? std::string_view(activity) : slot.action_state},
            {"submission_state", slot.order ? Json(PhaseName(slot.order->phase.load())) : Json(nullptr)},
            {"execution_track", slot.order && !slot.order->track.empty() ? Json(slot.order->track) : Json(nullptr)},
            {"force", slot.order ? Json(slot.order->force) : Json(nullptr)},
            {"last_change_date", StringOrNull(slot.last_change_date)}, {"last_error", StringOrNull(slot.last_error)},
            {"queue_observed", slot.queue_readable}};
    }
    return areas;
}

Json PlayerManager::ResearchPreferences() const {
    std::lock_guard lock(research_mutex_);
    Json result = Json::object();
    for (std::size_t i = 0; i < Areas.size(); ++i) {
        result[Areas[i]] = active_research_ ? StringOrNull(active_research_->areas[i].pending_tech_key) : Json(nullptr);
    }
    return result;
}

Json PlayerManager::ResearchReadback(const Json& research) {
    std::lock_guard lock(research_mutex_);
    if (!active_research_ || !research.is_object() || research.value("country_id", engine::InvalidId) != active_research_->country_id
        || !research.contains("areas") || !research.at("areas").is_object()) return nullptr;
    const auto hours = LiveResearchHours(*active_research_);
    if (!hours) return nullptr;
    Json areas = Json::object();
    for (std::size_t i = 0; i < Areas.size(); ++i) {
        const auto& current = research.at("areas").at(Areas[i]).at("current");
        const auto& expected = active_research_->areas[i].last_pick;
        areas[Areas[i]] = {{"current", current}, {"last_replacement_tech_key", StringOrNull(expected)},
            {"matches_last_replacement", expected.empty() ? Json(nullptr) : Json(current.is_object() && current.value("key", "") == expected)}};
    }
    return {{"event", "research_readback"}, {"game_date", GameDate(*hours)}, {"bound_country_id", active_research_->country_id},
        {"areas", std::move(areas)}};
}

} // namespace ai_player
