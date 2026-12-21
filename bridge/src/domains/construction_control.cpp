#include "domains/construction_control.hpp"
#include "core/order_metrics.hpp"
#include "domains/construction_native.hpp"
#include "domains/district_receipt.hpp"
#include "domains/construction_upgrade.hpp"
#include "domains/charge_readback.hpp"
#include "domains/economy_research.hpp"
#include "hooks/construction_decision.hpp"
#include "sdk/access.hpp"

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <utility>

namespace ai_player::construction {
namespace {

using Id = std::uint32_t;
using engine::InvalidId;
enum class Phase { Claimed, Posting, Done, Cancelled };
struct EntityReading {
    std::optional<Id> count;
    std::optional<BuildingSnapshot> zone;
    std::optional<Id> zone_total;
    bool zone_absent{};
    bool inconsistent_roster{};
    std::optional<DistrictLevels> districts;

    // A readable empty roster and a typed count of zero are both valid.
    bool Readable() const { return count.has_value() || zone_total.has_value(); }
};

EntityReading ReadEntities(std::uintptr_t image, const Planet& planet, std::string_view type,
    std::string_view key, std::optional<Id> zone, Id deposit=InvalidId) {
    if(type==BlockerAction){
        const auto blocker=ReadBlocker(image,planet,deposit);
        return {blocker?std::optional<Id>(*blocker?1u:0u):std::nullopt,{}};
    }
    if(type=="district"||type=="replace_district"){
        EntityReading reading;
        reading.districts=ReadDistrictLevels(image,planet,key);
        if(reading.districts&&(planet.ship||!reading.districts->by_id.empty()))reading.count=reading.districts->total;
        else if(!planet.ship){
            reading.count=BuiltCount(image,planet,type,key,zone);
            if(reading.count!=0)reading.districts.reset();
        }
        return reading;
    }
    if ((type != "building" && !EditsBuilding(type)) || !zone) return {BuiltCount(image, planet, type, key, zone), {}};
    auto snapshot = ReadBuildingSnapshot(image, planet, key, *zone);
    std::optional<Id> count, total;
    bool absent = false;
    if (snapshot && snapshot->all_typed) count = static_cast<Id>(snapshot->matching_ids.size());
    if (snapshot) total = static_cast<Id>(snapshot->ids.size());
    else if (planet.ship) {
        // M3-K01: CZone occupancy survives a missing CBuilding array, definition
        // or backlink. Recheck the exact active zone through the options reader.
        bool complete = true;
        const auto live = ActiveZones(image, planet, *zone, &complete);
        if (live && !live->empty()) {
            const auto& current = live->front();
            // The roster reader also rejects duplicate/empty member IDs and a
            // positive backlink to another zone. If the array can be copied
            // here, the failed snapshot is not evidence of a missing cache.
            // A concurrent change is just as unsuitable for count attribution.
            const auto data = engine::Pointer(current.object + sdk::ent::CZone::buildings
                + sdk::rt::CPdxArray_data);
            if (current.buildings && data) {
                std::vector<Id> members(current.buildings);
                if (engine::Copy(members.data(), data, members.size() * sizeof(Id)))
                    return {{}, {}, {}, false, true};
            }
            total = current.buildings;
        }
        absent = live && complete && live->empty();
    }
    return {count, std::move(snapshot), total, absent};
}

struct Claim {
    std::atomic<Phase> phase{Phase::Claimed};
    order_metrics::Stamp metrics;
    // Published by the claiming track with a release store to Done.
    std::string status{"failed"}, reason;
    std::set<Id> before;
    std::set<Id> competitors;
    EntityReading entities;
    bool roster_readable{};
    bool item_witnessed{};
    Id item{InvalidId}, submitted_day{InvalidId};
    Json cost_raw = nullptr, charged = Json::object();
};

struct Order {
    std::uint64_t id{};
    std::string type, key;
    std::optional<Id> zone;
    std::string status{"construction_pending"};
    bool another{};
    std::string reason;
    Id item{InvalidId}, colony{InvalidId}, queue{InvalidId}, submitted_day{InvalidId};
    Id ship_id{InvalidId};
    Id carrier_id{InvalidId};
    Id building_id{InvalidId};
    std::string planet_class;
    std::string original_observer;
    Id original_country{InvalidId};
    std::optional<DistrictLevels> districts;
    std::optional<DistrictLevels::Gain> district_gain;
    Id district_id{InvalidId}, zone_slot{InvalidId}, zone_index{InvalidId}, building_slot{InvalidId};
    bool building_key_confirmed{};
    void locate(const BuildingSnapshot& snapshot,Id id){
        building_id=id;
        district_id=snapshot.district_id;
        zone_slot=snapshot.slot_id;zone_index=snapshot.slot_index;building_slot=snapshot.index(id);
        building_key_confirmed=std::ranges::binary_search(snapshot.matching_ids,id);
    }
    std::optional<ZoneSite> zone_target;
    std::optional<DistrictSource> district_source;
    Id zone_result{InvalidId};
    Id old_building{InvalidId}, deposit{InvalidId};
    std::string old_building_key;
    std::optional<Id> built, baseline, completed_count, missing_since;
    std::optional<Id> first_failed_read, last_failed_read;
    Id failed_read_days{};
    Id progress_day{InvalidId};
    bool verified_null_zone_member{};

    bool MatchedPlanetBuilding() const {
        return ship_id == InvalidId && type == "building" && zone && observed_item && item_matched && !item_conflict;
    }
    bool ReadExpired(Id day) const {
        if (MatchedPlanetBuilding() && missing_since)
            return day > *missing_since && day - *missing_since > 14u;
        return first_failed_read && day > *first_failed_read && day - *first_failed_read > 3u;
    }
    bool ReadDue(Id day) const {
        return !last_failed_read || (day > *last_failed_read && !ReadExpired(day));
    }
    bool observed_item{}, pre_submit_roster_readable{}, item_matched{}, item_conflict{}, inconsistent_roster{};
    bool item_witnessed{}, exact_payer{}, recovered{};
    std::optional<Id> last_recovery_day;
    std::string recovery_block;
    bool Recoverable() const {
        return status == "outcome_unknown" && recovery_block.empty() && item != InvalidId &&
            !before.contains(item) && !item_conflict && !inconsistent_roster &&
            (reason == "completion_readback_unavailable" || reason == "queue_item_left_without_entity_increase" ||
             reason == "queue_attribution_baseline_unavailable" ||
             (reason == "native_outcome_unknown_invalid_queue_item_id" && item_witnessed) ||
             reason == "native_submission_exception");
    }
    bool FinalProgress() const {
        return observed_item && item_matched && exact_payer && progress && progress_needed &&
            *progress_needed > 0 && *progress >= *progress_needed;
    }
    std::optional<BuildingSnapshot> last_zone;
    std::optional<Id> zone_before, zone_after, last_total;
    std::uint64_t zone_serial{};
    bool used_zone_count{};
    std::set<Id> before;
    std::set<Id> competitors;
    bool sole_match{}, force{true};
    Id requested_day{InvalidId}, owned_slot{InvalidId}, definition_slot{InvalidId};
    std::string track;
    std::shared_ptr<Claim> claim;
    order_metrics::Stamp metrics;
    Json requested_cost = nullptr, cost_raw = nullptr, charged = Json::object();
    std::optional<std::int64_t> progress, progress_needed;
};

std::string DateForDay(Id day);

struct Diagnostics {
    std::uint64_t seen{}, blocked{}, dsh_allowed{};
    Id last_day{InvalidId};
    std::string last_type, last_result;

    void Record(Id day, std::string_view category, bool block) {
        ++seen;
        if (block) ++blocked;
        last_day = day;
        last_type = category;
        last_result = block ? "blocked" : "allowed";
    }

    Json Describe() const {
        return {{"native_build_attempts_seen", seen}, {"native_attempts_blocked", blocked},
            {"native_attempts_allowed", seen - blocked}, {"dsh_orders_allowed", dsh_allowed},
            {"last_native_attempt_date", last_day == InvalidId ? Json(nullptr) : Json(DateForDay(last_day))},
            {"last_native_attempt_type", last_type.empty() ? Json(nullptr) : Json(last_type)},
            {"last_native_attempt_result", last_result.empty() ? Json(nullptr) : Json(last_result)}};
    }
};

struct ColonyControl {
    Id last_planet_id{InvalidId};
    std::optional<std::string> mode;
    std::deque<Order> pending;
    std::deque<Order> active;
    std::deque<Order> unconfirmed;
    std::deque<Json> terminal;
    Json last;
    std::optional<bool> idle;
    Diagnostics diagnostics;
    std::map<std::string, std::uint64_t> blocked_categories;
    std::map<std::pair<std::string, std::string>, std::uint64_t> blocked_since_log;
    // Full CBuilding references include their generation. Both reconciliation
    // paths claim under control_mutex, for the lifetime of this colony scope.
    std::set<Id> claimed_buildings;
    // Simultaneous orders can see the same +1. Claim that change only once,
    // even if there is no usable building ID to add to claimed_buildings.
    struct ZoneCredit { std::uint64_t serial{}; Id total{InvalidId}; };
    std::map<Id, ZoneCredit> zone_credits;
    // Baseline for projects already in the engine queue and autonomous construction.
    std::optional<std::map<Id, Order>> observed;
};

struct Scope {
    std::uintptr_t image{}, state{}, idler{}, country{};
    Id country_id{InvalidId}, hours{};
    const PlayerManager* manager{};
    std::uint64_t lifecycle{}, generation{};
};

struct Binding : Scope {
    std::string session_id, player_id, default_mode{"native"};
    Id sampled_day{InvalidId};
    std::uint64_t revision{}, decisions{}, sequence{};
    Diagnostics diagnostics;
    std::map<Id, ColonyControl> colonies;
    std::set<Id> pending_colonies;
    std::set<std::string> shortages;
    std::set<std::string> severe_shortages;
    Json events = Json::array();
    std::shared_ptr<Json> retry = std::make_shared<Json>(Json::array());
};

std::mutex control_mutex, restore_mutex;
// The registry belongs to one generation. Only the observation pointer changes
// on observe_empire. A shared handle also distinguishes a released and rebound
// country from the old order set while an engine read runs outside the lock.
struct EmpireControlRegistry {
    std::map<Id, std::shared_ptr<Binding>> empires;
    std::shared_ptr<Binding> observed;
    std::atomic<std::shared_ptr<const std::vector<Id>>> ids;

    void PublishIds() {
        auto keys = std::make_shared<std::vector<Id>>();
        keys->reserve(empires.size());
        for (const auto& [id, control] : empires) keys->push_back(id);
        ids.store(std::move(keys));
    }

    bool Contains(const std::shared_ptr<Binding>& control) const {
        const auto found = empires.find(control->country_id);
        return found != empires.end() && found->second == control;
    }
};

EmpireControlRegistry registry;

bool Live(const Scope& b) {
    Id hours{};
    std::uintptr_t loading{};
    std::uint8_t multiplayer{};
    return b.manager && b.manager->Lifecycle() == b.lifecycle && b.state && b.idler && b.country && b.country_id != InvalidId
        && engine::Pointer(b.image + sdk::glob::g_CurrentGameState) == b.state
        && engine::Pointer(b.image + sdk::glob::g_CurrentInGameIdler) == b.idler
        && engine::Read(b.image + sdk::glob::s_pLoadGameProgress, loading) && !loading
        && engine::Read(b.idler + sdk::rt::CGameIdler_is_multiplayer, multiplayer) && !multiplayer
        && engine::Read(b.state + sdk::rt::CGameState_date_hours, hours) && hours >= b.hours
        && authority::Actor(b.image,b.country_id,b.country);
}

Json OptionalId(Id id) { return id == InvalidId ? Json(nullptr) : Json(id); }

Id GameDayFromHours(Id hours) {
    constexpr Id epoch = 0x029c55c0; // Clausewitz date epoch, 24 hours per day.
    return (hours >= epoch ? hours - epoch : hours) / 24u;
}

std::string DateForDay(Id day) {
    char date[32]{};
    std::snprintf(date, sizeof(date), "%04u.%02u.%02u", day / 360, day % 360 / 30 + 1, day % 30 + 1);
    return date;
}

Json Describe(const Order& o) {
    Json details{{"order_id", o.id}, {"queue_another",o.another},{"construction_type", o.type}, {"construction_key", o.key},
        {"zone_id", OptionalId(o.zone.value_or(InvalidId))}, {"status", o.status}, {"reason", o.reason},
        {"ship_id", OptionalId(o.ship_id)},{"carrier_id", OptionalId(o.carrier_id)},
        {"carrier_type",o.ship_id==InvalidId?"planet":"ship"},
        {"planet_class",o.planet_class.empty()?Json(nullptr):Json(o.planet_class)},
        {"building_id", OptionalId(o.building_id)}, {"queue_item_matched", o.item_matched},
        {"cost_raw", o.cost_raw}, {"cost_complete", o.cost_raw.is_object()},
        {"cost_scope", "native_buildable_order"}, {"requested_cost_raw", o.requested_cost},
        {"charge_matches_quote", o.charged.value("charge_matches_quote", Json(nullptr))},
        {"quoted_amounts_match", o.charged.value("quoted_amounts_match", Json(nullptr))},
        {"unquoted_delta_raw", o.charged.value("unquoted_delta_raw", Json(nullptr))},
        {"stockpile_delta_raw", o.charged.value("stockpile_delta_raw", Json(nullptr))},
        {"charge_window", o.charged.value("charge_window", Json(nullptr))},
        {"research_stockpile_raw", o.charged.value("research_stockpile_raw", Json(nullptr))},
        {"last_progress_raw", o.progress ? Json(std::to_string(*o.progress)) : Json(nullptr)},
        {"progress_needed_raw", o.progress_needed ? Json(std::to_string(*o.progress_needed)) : Json(nullptr)},
        {"completion_failed_read_days", o.failed_read_days},
        {"verified_null_zone_member",o.verified_null_zone_member},
        {"queue_departure_date", o.missing_since ? Json(DateForDay(*o.missing_since)) : Json(nullptr)},
        {"force", o.force}, {"execution_track", o.track.empty() ? Json(nullptr) : Json(o.track)},
        {"queue_id", OptionalId(o.queue)}, {"queue_item_id", OptionalId(o.item)}, {"colony_id", OptionalId(o.colony)},
        {"accepted_date", o.requested_day == InvalidId ? Json(nullptr) : Json(DateForDay(o.requested_day))},
        {"earliest_execution_date", o.requested_day == InvalidId ? Json(nullptr) : Json(DateForDay(o.requested_day + 1))},
        {"planned_execution_track", o.requested_day == InvalidId ? Json(nullptr) : Json("next_day")},
        {"submitted_date", o.submitted_day == InvalidId ? Json(nullptr) : Json(DateForDay(o.submitted_day))},
        {"built_count_before", OptionalId(o.used_zone_count ? o.zone_before.value_or(InvalidId) : o.baseline.value_or(InvalidId))},
        {"built_count_basis", o.type == "district" ? "district_level" : o.used_zone_count ? "zone_total" : "building_key"},
        {"buildings_in_zone_before", OptionalId(o.zone_before.value_or(InvalidId))},
        {"buildings_in_zone_after", OptionalId(o.zone_after.value_or(InvalidId))},
        {"built_count_after", OptionalId(o.completed_count.value_or(InvalidId))}, {"queue_item_observed", o.observed_item},
        {"pre_submit_queue_readable", o.pre_submit_roster_readable}};
    if(!o.original_observer.empty()&&o.original_country!=InvalidId){
        details["country_id"]=o.original_country;
        details["original_player_id"]=o.original_observer;
    }
    if(o.deposit!=InvalidId){
        details["deposit_id"]=o.deposit;
        details["built_count_basis"]="same_planet_blocker_presence";
        if(o.status=="completed"){
            details["blocker_cleared"]=true;
            details["completion_basis"]="matched_queue_item_left_and_same_planet_blocker_gone";
        }
    }
    if(o.district_source){
        const auto& source=*o.district_source;
        details.update({{"zone_id",nullptr},{"previous_district_key",source.key},{"source_district_id",source.id},
            {"source_level_before",source.level},{"built_count_basis","district_level"}});
        if(o.district_gain)details["source_level_after"]=source.level-1;
    }
    if(o.zone_target){
        const auto& s=*o.zone_target;
        details.update({{"district_id",s.district},{"district_key",s.districtKey},{"zone_slot_id",s.slot},
            {"zone_slot_index",s.index},{"previous_zone_id",OptionalId(s.zone)},{"previous_zone_key",s.key},
            {"zone_id",OptionalId(o.zone_result)},{"built_count_basis","active_zone_in_owned_slot"}});
        if(o.zone_result!=InvalidId)details["completion_basis"]="typed_zone_in_same_owned_district_slot";
    }
    if(o.district_gain){
        const auto& gain=*o.district_gain;
        details.update({{"district_id",gain.id},{"district_level_before",gain.before},{"district_level_after",gain.after},
                        {"completion_basis",o.district_source?"source_level_lost_and_replacement_level_gained":"owned_district_level_increased"}});
    }
    if(o.building_id!=InvalidId){
        details.update({{"district_id",OptionalId(o.district_id)},{"zone_slot_id",OptionalId(o.zone_slot)},
            {"zone_slot_index",OptionalId(o.zone_index)},{"building_slot_index",OptionalId(o.building_slot)},
            {"building_key_confirmed",o.building_key_confirmed},
            {"completion_basis",o.building_key_confirmed?"typed_building_in_owned_zone":"new_zone_member_and_matching_queue_item"}});
    }
    if(o.status=="completed")details["completion_confirmed"]=true;
    if (o.old_building != InvalidId) {
        details["old_building_id"] = o.old_building;
        details["old_building_key"] = o.old_building_key;
        details["new_building_id"] = OptionalId(o.building_id);
        if(o.type=="repair_building"&&o.status=="completed"){
            details["ruin_cleared"]=true;
            details["completion_basis"]="same_owned_building_ruin_cleared";
        }
        if(o.type=="replace_building"&&o.status=="completed")
            details["completion_basis"]="source_replaced_in_same_owned_slot";
    }
    if (o.status == "outcome_unknown" || o.recovered) {
        details["pre_submit_queue_ids"] = o.pre_submit_roster_readable ? Json(o.before) : Json(nullptr);
        details["queue_item_witness"] = o.item == InvalidId ? Json(nullptr) :
            Json(o.item_witnessed ? "synchronous_queue_delta_and_charge" :
                o.track == "next_day" ? "native_queue_receipt" : "unique_queue_delta");
        details["recovered_from_unknown"] = o.recovered;
        details["completion_confirmed"] = o.status == "completed";
        details["execution_stage"] = o.status == "completed" ? "entity_confirmed" :
            o.status == "queued" ? "queue_reconfirmed" : "awaiting_attribution";
        details["reconciliation_result"] = o.status == "completed" ? "executed" :
            o.status == "queued" ? "queued" : "unknown";
        if (o.status == "outcome_unknown") {
            details["do_not_retry"] = true;
            details["late_readback_eligible"] = o.Recoverable();
            if (!o.recovery_block.empty()) details["recovery_block"] = o.recovery_block;
        }
    }
    return details;
}

void Event(Binding& binding, std::string_view name, Id planet, Json details) {
    Id hours{};
    if (binding.state && engine::Read(binding.state + sdk::rt::CGameState_date_hours, hours))
        details["game_date"] = DateForDay(GameDayFromHours(hours));
    details["event"] = name;
    details["urgent"] = true;
    details["planet_id"] = OptionalId(planet);
    if (registry.observed.get() != &binding && binding.events.size() >= 128)
        binding.events.erase(binding.events.begin());
    binding.events.push_back(std::move(details));
    ++binding.revision;
}

void End(Binding& binding, ColonyControl& c, Id planet, Order& o, std::string status, std::string reason) {
    if (status == "outcome_unknown") o.metrics.Uncertain();
    else o.metrics.Finish(status);
    o.status = std::move(status);
    o.reason = std::move(reason);
    c.last = Describe(o);
    if (o.status == "cancelled")
        c.last.update({{"no_execution_confirmed",true},{"execution_stage","cancelled_before_submission"},
            {"reconciliation_result","not_executed"},{"submitted",false}});
    if (o.status == "outcome_unknown") {
        // A release transfers control. It neither cancels a native command
        // nor proves that no resources were charged.
        o.claim.reset();
        c.unconfirmed.push_back(o);
        Event(binding, "construction_outcome_unknown", planet, c.last);
        return;
    }
    if (c.terminal.size() == 128) c.terminal.pop_front();
    c.terminal.push_back(c.last);
    Event(binding, o.status == "completed" ? "construction_completed" :
        o.status == "cancelled" ? "construction_cancelled" : "construction_failed", planet, c.last);
}

void Queued(Binding& binding, ColonyControl& c, Order& o, Id planet);

void CollectResult(Binding& binding, ColonyControl& c) {
    for (auto it = c.active.begin(); it != c.active.end();) {
        auto& o = *it;
        if (!o.claim || o.claim->phase.load(std::memory_order_acquire) != Phase::Done) {
            ++it;
            continue;
        }
        auto& result = *o.claim;
        o.metrics = std::move(result.metrics);
        o.cost_raw = std::move(result.cost_raw);
        o.charged = std::move(result.charged);
        o.status = result.status;
        o.reason = result.reason;
        o.before = std::move(result.before);
        o.competitors = std::move(result.competitors);
        o.pre_submit_roster_readable = result.roster_readable;
        o.baseline = result.entities.count;
        o.built = o.baseline;
        o.last_zone = std::move(result.entities.zone);
        o.districts = std::move(result.entities.districts);
        o.verified_null_zone_member = o.last_zone && o.last_zone->verified_null_zone_member;
        o.zone_before = o.last_total = result.entities.zone_total;
        o.used_zone_count = o.ship_id != InvalidId && o.zone_before && !o.baseline;
        o.item = result.item;
        o.item_witnessed = result.item_witnessed;
        o.submitted_day = result.submitted_day;
        if (result.status != "submitted") {
            End(binding, c, c.last_planet_id, o, result.status, result.reason);
            it = c.active.erase(it);
            continue;
        }
        ++binding.diagnostics.dsh_allowed;
        ++c.diagnostics.dsh_allowed;
        o.claim.reset();
        ++binding.revision;
        if (o.track == "next_day" && o.item != InvalidId) Queued(binding, c, o, c.last_planet_id);
        ++it;
    }
}

void CancelUnposted(ColonyControl& c, Binding* notify = nullptr) {
    std::erase_if(c.active, [&](const Order& order) {
        if (!order.claim) return false;
        auto expected = Phase::Claimed;
        if (!order.claim->phase.compare_exchange_strong(expected, Phase::Cancelled)) return false;
        if (notify) {
            auto copy = order;
            End(*notify, c, c.last_planet_id, copy, "cancelled", "control_released_before_submission");
        }
        return true;
    });
}

std::optional<Id> IdField(const Json& params, const char* field, Id max = InvalidId - 1) {
    const auto it = params.find(field);
    if (it == params.end() || !it->is_number_integer()) return {};
    if (!it->is_number_unsigned() && it->get<std::int64_t>() < 0) return {};
    const auto value = it->get<std::uint64_t>();
    return value <= max ? std::optional(static_cast<Id>(value)) : std::nullopt;
}

bool Fields(const Json& params, std::initializer_list<std::string_view> allowed) {
    for (const auto& [key, value] : params.items())
        if (std::find(allowed.begin(), allowed.end(), key) == allowed.end()) return false;
    return true;
}

ColonyControl& Track(Binding& binding, const Planet& p) {
    // Mode and orders follow the full colony ref, even if its carrier changes.
    auto& c = binding.colonies[p.colony_id];
    c.last_planet_id = p.planet_id;
    return c;
}

Reply InvalidTarget(Id requested, const ColonyEntry& entry) {
    return {"invalid_target", {{"planet_id", requested}, {"colony_id", OptionalId(entry.target.colony_id)},
        {"carrier_id", OptionalId(entry.target.carrier_id)}, {"reason", entry.reason}}};
}

std::string_view Mode(Binding& binding, const ColonyControl& c) { return c.mode ? *c.mode : binding.default_mode; }

Json State(Binding& binding) {
    Json rows = Json::array();
    const auto list = OwnedColonies(binding.image, binding.country_id);
    std::map<Id, const ColonyEntry*> colonies;
    for (const auto& e : list.entries) if (e.target.colony_id != InvalidId) colonies.emplace(e.target.colony_id, &e);
    for (const auto& [id, c] : binding.colonies) colonies.try_emplace(id, nullptr);
    for (const auto& [cid, entry] : colonies) {
        const auto found = binding.colonies.find(cid);
        const ColonyControl empty{};
        const auto& c = found == binding.colonies.end() ? empty : found->second;
        const auto p = entry && entry->reason.empty() ? &entry->target : nullptr;
        Json pending = Json::array();
        for (const auto& order : c.pending) pending.push_back(Describe(order));
        Json unconfirmed = Json::array();
        for (const auto& order : c.unconfirmed) unconfirmed.push_back(Describe(order));
        Json active = Json::array();
        for (const auto& order : c.active) active.push_back(Describe(order));
        rows.push_back({{"planet_id", OptionalId(p ? p->planet_id : c.last_planet_id)}, {"colony_id", cid},
            {"carrier_type", p ? Json(p->ship ? "ship" : "planet") : Json(nullptr)},
            {"carrier_id", p ? Json(p->carrier_id) : Json(nullptr)},
            {"mode", Mode(binding, c)}, {"inherits_empire_mode", !c.mode.has_value()},
            {"owned", p ? Json(true) : (!entry && list.readable ? Json(false) : Json(nullptr))},
            {"resolution_reason", entry && !p ? Json(entry->reason) : Json(nullptr)},
            {"pending", std::move(pending)}, {"active", active.empty() ? Json(nullptr) : active.front()},
            {"active_orders", std::move(active)}, {"unconfirmed_orders", std::move(unconfirmed)},
            {"terminal_orders", c.terminal}, {"last_result", c.last},
            {"native_attempts_blocked_by_type", c.blocked_categories}});
        rows.back().update(c.diagnostics.Describe());
        if (p) DescribeShipPosition(binding.image, *p, rows.back());
    }
    Json state{{"mode", binding.default_mode}, {"planets", std::move(rows)}, {"colonies_readable", list.readable},
        {"ship_completion_verification", "implemented_pending_verification"},
        {"decision_cycles", binding.decisions}, {"supported_types", {"district", "replace_district", "zone", "building", "upgrade_building","replace_building","repair_building",BlockerAction}}};
    state.update(binding.diagnostics.Describe());
    return state;
}

Reply ChangeMode(Binding& binding, const Json& params, bool release) {
    if (!Fields(params, release ? std::initializer_list<std::string_view>{"planet_id"}
                                : std::initializer_list<std::string_view>{"planet_id", "mode"}))
        return {"invalid_request"};
    if (!release && (!params.contains("mode") || !params["mode"].is_string())) return {"invalid_request"};
    const auto mode = release ? std::string("native") : params["mode"].get<std::string>();
    if (mode != "native" && mode != "preference" && mode != "manual_hold") return {"invalid_request"};
    const auto planet = IdField(params, "planet_id");
    if (!planet && params.contains("planet_id") && params["planet_id"] != "all") return {"invalid_request"};
    const auto apply = [&](ColonyControl& c, bool inherit) {
        if (Mode(binding, c) != mode || mode == "manual_hold") c.idle.reset();
        c.mode = inherit ? std::nullopt : std::optional(mode);
        if (mode == "native") {
            for (auto& order : c.pending)
                End(binding, c, c.last_planet_id, order, "cancelled", "control_released_before_submission");
            c.pending.clear();
            CancelUnposted(c, &binding);
        }
    };
    if (planet) {
        const auto entry = ResolvePlanet(binding.image, binding.country_id, *planet);
        if (!entry.reason.empty()) return InvalidTarget(*planet, entry);
        apply(Track(binding, entry.target), false);
        if (mode == "native") binding.pending_colonies.erase(entry.target.colony_id);
    } else {
        for (auto& [id, c] : binding.colonies) apply(c, true);
        binding.default_mode = mode;
        if (mode == "native") binding.pending_colonies.clear();
    }
    Event(binding, "economic_control_changed", planet.value_or(InvalidId), {{"mode", mode}});
    return {"ok", State(binding)};
}

std::string OldBuildingKey(std::uintptr_t image, Id id) {
    const auto building = engine::Resolve(image, sdk::db::CBuilding, sdk::rt::CBuilding_id, id);
    return building ? engine::DefinitionKey(engine::Pointer(building + sdk::ent::CBuilding::type)) : std::string{};
}

Reply Enqueue(Binding& binding, const Json& params, const Planet& p) {
    if (!Fields(params, {"planet_id", "construction_type", "construction_key", "zone_id", "zone_slot_id", "district_id", "force", "building_id", "deposit_id", "commit", "queue_another"})
        || !params.contains("construction_type") || !params["construction_type"].is_string()
        || (params.contains("force") && !params["force"].is_boolean())
        || (params.contains("construction_key") && !params["construction_key"].is_string())) return {"invalid_request"};
    const auto type = params["construction_type"].get<std::string>();
    auto key = params.value("construction_key",std::string{});
    const bool zoning=type=="zone",replacing=type=="replace_district",blocker=type==BlockerAction;
    const auto deposit=IdField(params,"deposit_id").value_or(InvalidId);
    const auto zone = IdField(params, replacing?"district_id":zoning?"zone_slot_id":"zone_id");
    const bool upgrading = EditsBuilding(type);
    if(params.contains("queue_another")&&(params.at("queue_another")!=true||(type!="district"&&type!="building")))
        return {"invalid_request",{{"reason","additional_copy_requires_district_or_new_building"}}};
    const bool another=params.contains("queue_another");
    const auto previous = IdField(params, "building_id").value_or(InvalidId);
    if ((type != "district" && type != "building" && !upgrading && !zoning && !replacing && !blocker)
        || (!blocker&&key.empty()) || key.size() > 4096
        || (blocker?(deposit==InvalidId||params.contains("zone_id")):params.contains("deposit_id"))
        || (zoning?(params.contains("zone_id")||params.contains("building_id")||!params.contains("commit")||params.at("commit")!=true):params.contains("zone_slot_id"))
        || (replacing?(params.contains("zone_id")||params.contains("building_id")||!params.contains("commit")||params.at("commit")!=true):params.contains("district_id"))
        || (zoning||replacing?false:upgrading ? (previous == InvalidId || !params.contains("commit") || params.at("commit") != true)
                      : (params.contains("building_id") || params.contains("commit")))
        || key.find('\0') != key.npos || (type != "district" && !blocker && !zone)
        || (type == "district" && params.contains("zone_id"))) return {"invalid_request"};
    auto& c = Track(binding, p);
    CollectResult(binding, c);
    const auto same = [&](const Order& o) {
        return o.type==type&&(blocker?o.deposit==deposit&&(!params.contains("construction_key")||o.key==key):
            o.key==key&&o.zone==zone&&o.old_building==previous);
    };
    // Keep legacy retries idempotent. An explicit additional copy is a
    // distinct player order. The outer ledger still deduplicates its ID.
    if(!another){
        for (const auto& pending : c.pending) if (same(pending)) return {pending.status, Describe(pending)};
        for (const auto& active : c.active) if (same(active)) return {active.status, Describe(active)};
        for (const auto& old : c.unconfirmed) if (same(old)) return {old.status, Describe(old)};
    }
    if (upgrading) {
        const auto reserved = [&](const Order& o) { return o.old_building == previous; };
        if (std::ranges::any_of(c.pending, reserved) || std::ranges::any_of(c.active, reserved) ||
            std::ranges::any_of(c.unconfirmed, reserved)) return {"unavailable_slot", {{"reason","upgrade_already_reserved"}}};
    }
    std::optional<DistrictSource> src;
    if(replacing){
        src=ReplacementSource(binding.image,p,*zone);
        if(!src)return {"unavailable_slot",{{"reason","previous_district_identity_unverified"}}};
        const auto busy=[&](const Order& o){
            return (o.type=="replace_district"&&o.zone==zone)||
                ((o.type=="district"||o.type=="replace_district")&&(o.key==key||o.key==src->key));
        };
        if(std::ranges::any_of(c.pending,busy)||std::ranges::any_of(c.active,busy)||std::ranges::any_of(c.unconfirmed,busy))
            return {"unavailable_slot",{{"reason","district_change_reserved"}}};
    }
    std::optional<ZoneSite> site;
    if(zoning){
        const auto busy=[&](const Order& o){return o.type=="zone"&&o.zone==zone;};
        if(std::ranges::any_of(c.pending,busy)||std::ranges::any_of(c.active,busy)||std::ranges::any_of(c.unconfirmed,busy))
            return {"unavailable_slot",{{"reason","zone_slot_reserved"}}};
        site=OwnedZoneSlot(binding.image,p,*zone);
        if(!site)return {"unavailable_slot",{{"reason","zone_slot_not_in_owned_district"}}};
    }
    if (c.pending.size() >= 32) return {"queue_full"};
    Id hours{};
    if (!engine::Read(binding.state + sdk::rt::CGameState_date_hours, hours)) return {"not_bound"};
    const bool force = !blocker && !upgrading && !zoning && !replacing && params.value("force", true);
    const auto prepared = Prepare(binding.image, p, type, key, zone, force, InvalidId, previous,deposit);
    if(blocker&&!prepared.key.empty())key=prepared.key;
    if (prepared.status != "valid") {
        c.last = {{"order_id", nullptr}, {"construction_type", type}, {"construction_key", key},
            {"zone_id", OptionalId(zone.value_or(InvalidId))}, {"status", prepared.status}, {"reason", prepared.reason}};
        if(blocker)c.last["deposit_id"]=deposit;
        Event(binding, "construction_failed", p.planet_id, c.last);
        return {prepared.status, c.last};
    }
    const auto original = upgrading ? OldBuildingKey(binding.image, previous) : std::string{};
    if (upgrading && (original.empty() || (original == key)!=(type=="repair_building")))
        return {"construction_data_unavailable", {{"reason","upgrade_source_unverified"}}};
    if (Mode(binding, c) == "native") {
        c.mode = "preference";
        Event(binding, "economic_control_changed", p.planet_id, {{"mode", "preference"}});
    }
    auto& order = c.pending.emplace_back();
    order.id = ++binding.sequence;
    order.another=another;
    order.original_observer = binding.player_id;
    order.original_country = binding.country_id;
    order.force = force;
    order.requested_day = GameDayFromHours(hours);
    order.type = type;
    order.key = key;
    order.zone_target = std::move(site);
    order.district_source=std::move(src);
    order.old_building = previous;
    order.deposit=deposit;
    order.old_building_key = original;
    order.zone = zone;
    order.colony = p.colony_id;
    order.carrier_id = p.carrier_id;
    order.planet_class=engine::DefinitionKey(engine::Pointer(p.carrier+sdk::ent::CColonyCarrier::planet_class));
    if (p.ship) order.ship_id = p.carrier_id;
    order.owned_slot = p.owned_slot;
    order.definition_slot = prepared.definition_slot;
    order.requested_cost = order.cost_raw = prepared.cost_raw;
    binding.pending_colonies.insert(p.colony_id);
    order.queue = p.queue_id;
    ++binding.revision;
    return {order.status, Describe(order)};
}

bool Matches(Binding& binding, const QueueItem& item, const Order& order) {
    return item.type == order.type &&
        (order.deposit!=InvalidId?item.deposit_id==order.deposit:item.key==order.key) && item.colony_id == order.colony
        && (item.paying_country_id == InvalidId || item.paying_country_id == binding.country_id)
        && (!order.zone || item.zone_id == *order.zone)
        && (!order.zone_target||item.district_id==order.zone_target->district)
        && (!order.district_source||item.previous_district_key==order.district_source->key)
        && (order.old_building == InvalidId || item.building_id == order.old_building);
}

struct Submission {
    Scope scope;
    Order order;
    bool fallback;
};

// Select and remove the head under the same short lock for both tracks. Neither
// a native validator nor a command constructor is called while holding this lock.
struct BatchCursor {
    Id next{};
    bool done{};
    bool first{true};
};

std::vector<Submission> ClaimOrders(const std::shared_ptr<Binding>& owner, bool fallback, BatchCursor& cursor) {
    auto& binding = *owner;
    constexpr unsigned batch_size = 4;
    std::vector<Submission> work;
    work.reserve(batch_size);
    std::unique_lock lock(control_mutex, std::try_to_lock);
    if (!lock || !registry.Contains(owner) || !Live(binding)) {
        cursor.done = true;
        return work;
    }
    Id hours{};
    if (!engine::Read(binding.state + sdk::rt::CGameState_date_hours, hours)) {
        cursor.done = true;
        return work;
    }
    const Id today = GameDayFromHours(hours);
    if (!fallback && std::exchange(cursor.first, false)) {
        ++binding.decisions;
        ++binding.revision;
    }
    auto it = binding.pending_colonies.lower_bound(cursor.next);
    unsigned scanned = 0;
    while (it != binding.pending_colonies.end() && scanned++ < batch_size && work.size() < batch_size) {
        auto& c = binding.colonies.at(*it);
        // Another track may already be inside native code for this colony.
        const auto busy = std::ranges::any_of(c.active, [](const Order& o) {
            if (!o.claim) return false;
            const auto phase = o.claim->phase.load(std::memory_order_acquire);
            return phase == Phase::Claimed || phase == Phase::Posting;
        });
        if (!busy) {
            while (!c.pending.empty() && work.size() < batch_size && (!fallback || today > c.pending.front().requested_day)) {
                auto& o = c.pending.front();
                // Two identical posted commands cannot share an unmatched
                // queue delta. Let the first acquire a native item ID before
                // posting the next one, even when both arrived in one tick.
                if(o.another&&std::ranges::any_of(c.active,[&](const Order& prior){
                    return prior.type==o.type&&prior.key==o.key&&prior.zone==o.zone&&
                        (prior.claim||(prior.status=="submitted"&&prior.item==InvalidId));
                }))break;
                if (o.ship_id != InvalidId && o.zone) o.zone_serial = c.zone_credits[*o.zone].serial;
                o.status = "claimed_by_track";
                o.track = fallback ? "next_day" : "weekly";
                o.claim = std::make_shared<Claim>();
                o.claim->metrics = o.metrics;
                work.push_back({binding, o, fallback});
                c.active.push_back(std::move(o));
                c.pending.pop_front();
                ++binding.revision;
            }
        }
        if (c.pending.empty()) it = binding.pending_colonies.erase(it);
        else if (work.size() == batch_size && !busy) break;
        else ++it;
    }
    if (it == binding.pending_colonies.end()) cursor.done = true;
    else cursor.next = *it;
    return work;
}

// Called only in the synchronous native execution window. A matching name
// discovered on a later tick is never a substitute for this witness.
std::optional<Id> ChargedQueueDelta(const Claim& claim, const std::vector<QueueItem>& after) {
    if (!claim.roster_readable || !claim.competitors.empty() ||
        claim.charged.value("charge_window", "") != "native_execute" ||
        claim.charged.value("charge_matches_quote", Json(nullptr)) != true ||
        !claim.cost_raw.is_object() || after.size() != claim.before.size() + 1) return {};
    bool paid = false;
    for (const auto& value : claim.cost_raw) {
        if (!value.is_string()) return {};
        const auto& raw = value.get_ref<const std::string&>();
        if (raw.empty() || raw.find_first_not_of("0123456789") != raw.npos) return {};
        paid |= raw.find_first_not_of('0') != raw.npos;
    }
    if (!paid) return {};
    auto old = claim.before;
    std::optional<Id> added;
    for (const auto& row : after) {
        if (old.erase(row.item_id)) continue;
        if (row.item_id == InvalidId || added || claim.before.contains(row.item_id)) return {};
        added = row.item_id;
    }
    return old.empty() ? added : std::nullopt;
}

void Execute(const Submission& work) {
    const auto& b = work.scope;
    const auto& o = work.order;
    auto& result = *o.claim;
    auto expected = Phase::Claimed;
    if (result.phase.load() != expected) return;
    try {
        if (!Live(b)) {
            result.reason = "session_or_country_changed";
            result.phase.compare_exchange_strong(expected, Phase::Done);
            return;
        }
        const auto entry = RevalidateColony(b.image, b.country_id, o.colony, o.owned_slot);
        const auto& p = entry.target;
        if (!entry.reason.empty()) result.reason = entry.reason;
        else if (!p.queue) {
            result.status = QueueStatus(p);
            result.reason = p.queue_reason;
        } else if (p.queue_id != o.queue || p.carrier_id != o.carrier_id ||
            (p.ship ? p.carrier_id : InvalidId) != o.ship_id)
            result.reason = "target_changed";
        else {
            auto prepared = Prepare(b.image, p, o.type, o.key, o.zone, o.force, o.definition_slot, o.old_building,o.deposit);
            result.cost_raw = prepared.cost_raw;
            if (prepared.status != "valid") {
                result.status = std::move(prepared.status);
                result.reason = std::move(prepared.reason);
            } else if (o.district_source&&!o.district_source->unchanged(b.image,p)) {
                result.reason="source_district_changed";
            } else if (o.zone_target&&(prepared.value.zone_id!=o.zone_target->district||prepared.value.building_id!=o.zone_target->slot)) {
                result.reason="zone_slot_parent_changed";
            } else if (o.old_building != InvalidId && (OldBuildingKey(b.image, o.old_building) != o.old_building_key ||
                       prepared.value.building_id != o.old_building || prepared.value.zone_id != o.zone)) {
                result.reason = "upgrade_source_changed";
            } else {
                const auto queue = ReadQueue(b.image, p);
                result.roster_readable = queue.has_value();
                if (!queue && (!work.fallback || o.old_building != InvalidId)) {
                    result.reason = "queue_baseline_unreadable";
                    result.phase.compare_exchange_strong(expected, Phase::Done);
                    return;
                }
                if (queue) for (const auto& item : *queue) {
                    result.before.insert(item.item_id);
                    if (item.type == "unknown" || (o.deposit!=InvalidId?item.type==o.type&&item.colony_id==o.colony&&item.deposit_id==o.deposit:
                        item.type==o.type&&(o.zone||item.key==o.key)&&item.colony_id==o.colony&&(!o.zone||*o.zone==item.zone_id)))
                        result.competitors.insert(item.item_id);
                } else if (const auto ids = ReadQueueIds(b.image, p)) {
                    result.roster_readable = true;
                    result.before.insert(ids->begin(), ids->end());
                    // Without item metadata, each of the existing IDs could
                    // represent a competing project with the same physical target.
                    result.competitors.insert(ids->begin(), ids->end());
                }
                // Optional built counts affect completion attribution only.
                result.entities = ReadEntities(b.image, p, o.type, o.key, o.zone,o.deposit);
                // Preserve the verified preflight occupancy if the individual
                // building cache disappears between validation and capture.
                if (!result.entities.inconsistent_roster && p.ship && o.zone &&
                    *o.zone == prepared.zone_id && !result.entities.zone_total)
                    result.entities.zone_total = prepared.zone_total;
                charge::ExecutionWindow window;
                const auto before = !work.fallback ? charge::Read(b.image, b.state, b.country_id) : charge::Snapshot{};
                auto slot=o.zone_target?OwnedZoneSlot(b.image,p,o.zone_target->slot):std::nullopt;
                if(o.zone_target&&(!slot||!slot->SameTarget(*o.zone_target)||slot->zone!=o.zone_target->zone||slot->key!=o.zone_target->key))
                    result.reason="zone_slot_occupant_changed";
                else if (result.entities.inconsistent_roster)
                    result.reason = "ship_zone_roster_inconsistent";
                else if (o.old_building != InvalidId && (!result.entities.zone || !result.entities.zone->all_typed ||
                    !std::ranges::binary_search(result.entities.zone->ids, o.old_building)))
                    result.reason = "upgrade_baseline_unreadable";
                else if (!o.force && !result.entities.count && !(p.ship && result.entities.zone_total))
                    result.reason = "baseline_unreadable";
                else if (!Live(b)) result.reason = "session_or_country_changed";
                else if (result.phase.compare_exchange_strong(expected, Phase::Posting)) {
                    Id hours{};
                    if (engine::Read(b.state + sdk::rt::CGameState_date_hours, hours))
                        result.submitted_day = GameDayFromHours(hours);
                    const auto native = work.fallback ? construction_hooks::SubmitOnLogicTick(p, prepared.value, &result.item, &result.reason, &window)
                                                      : construction_hooks::Submit(p, prepared.value);
                    const bool quoted=result.cost_raw.is_object();
                    const auto price=quoted?result.cost_raw:Json::object();
                    if (work.fallback && window.executed && Live(b))
                        result.charged = charge::Compare(window.before, window.after, price, true, true);
                    else if (before.balances.is_object() && Live(b))
                        result.charged = charge::Compare(before, charge::Read(b.image, b.state, b.country_id), price, work.fallback);
                    if(!quoted&&result.charged.is_object()){
                        result.charged["charge_matches_quote"]=nullptr;
                        result.charged.erase("quoted_amounts_match");
                    }
                    if (work.fallback && ((native == construction_hooks::SubmitResult::Submitted && result.item == InvalidId)
                        || result.reason == "native_outcome_unknown_invalid_queue_item_id")) {
                        result.status = "outcome_unknown";
                        result.reason = "native_outcome_unknown_invalid_queue_item_id";
                        if (queue && Live(b)) {
                            const auto current = RevalidateColony(b.image, b.country_id, o.colony, o.owned_slot);
                            const auto& target = current.target;
                            if (current.reason.empty() && target.queue && target.queue_id == o.queue &&
                                target.colony_id == o.colony && target.carrier_id == o.carrier_id &&
                                (target.ship ? target.carrier_id : InvalidId) == o.ship_id) {
                                if (const auto after = ReadQueue(b.image, target)) {
                                    const auto delta = ChargedQueueDelta(result, *after);
                                    Id now{};
                                    if (delta && Live(b) && engine::Read(b.state + sdk::rt::CGameState_date_hours, now)
                                        && window.executed && now == window.before.hours) {
                                        result.item = *delta;
                                        result.item_witnessed = true;
                                    }
                                }
                            }
                        }
                    } else if (native == construction_hooks::SubmitResult::Submitted && work.fallback &&
                               result.before.contains(result.item)) {
                        result.status = "outcome_unknown";
                        result.reason = "native_queue_item_predates_submission";
                    } else if (native == construction_hooks::SubmitResult::Submitted) {
                        result.status = "submitted";
                    } else if (native == construction_hooks::SubmitResult::Rejected) {
                        result.submitted_day = InvalidId;
                        result.status = "engine_rejected";
                        if (result.reason.empty()) result.reason = "native_ai_budget_or_command_rejected";
                    } else {
                        result.submitted_day = InvalidId;
                        if (result.reason.empty()) result.reason = "native_submission_unavailable";
                    }
                } else return;
            }
        }
    } catch (...) {
        if (result.phase.load() == Phase::Posting) result.status = "outcome_unknown";
        result.reason = "native_submission_exception";
    }
    // Publish once on the submitting track, even if a concurrent release
    // retires the binding before the frame collects the native receipt.
    if (result.status == "submitted") result.metrics.Submitted();
    else if (result.status == "outcome_unknown") result.metrics.Uncertain();
    // A concurrent release can cancel preflight, but can never
    // put a possibly submitted native command back into the pending queue.
    expected = Phase::Claimed;
    if (!result.phase.compare_exchange_strong(expected, Phase::Done) && expected == Phase::Posting)
        result.phase.store(Phase::Done, std::memory_order_release);
}

void Queued(Binding& binding, ColonyControl& c, Order& o, Id planet) {
    o.status = "queued";
    if (c.observed) c.observed->erase(o.item);
    c.last = Describe(o);
    Event(binding, "construction_queued", planet, c.last);
    if (Mode(binding, c) == "preference" && c.pending.empty() && std::ranges::none_of(c.active, [](const Order& a) {
        return a.claim || a.status == "submitted";
    })) {
        c.mode = "native";
        Event(binding, "economic_control_changed", planet, {{"mode", "native"}});
    }
}

// Prefer a typed entity delta. When some definitions are temporarily missing,
// one additional member of this exact zone is useful even if another member
// cannot be read. Never credit an identified different key or a replaced ID.
std::optional<Id> AddedBuilding(const Order& o, const BuildingSnapshot& now) {
    if (!o.last_zone) return {};
    const auto& before = o.last_zone->ids;
    if (now.ids.size() != before.size() + 1 || !std::ranges::includes(now.ids, before)) return {};
    const auto added = std::ranges::find_if(now.ids, [&](Id id) {
        return !std::ranges::binary_search(before, id);
    });
    if (added == now.ids.end() || *added == InvalidId) return {};
    if (std::ranges::binary_search(now.matching_ids, *added)
        || (o.item_matched && std::ranges::binary_search(now.untyped_ids, *added))) return *added;
    return {};
}

// Keep the native item receipt in the active set. A duplicate MCP request
// therefore gets the same order_id and cannot reach ClaimOrders again.
void AwaitReadback(Order& o) {
    if (o.ship_id != InvalidId) {
        o.reason = "awaiting_spatial_readback";
        o.missing_since.reset();
        o.first_failed_read.reset();
    } else o.reason = "queue_readback_pending";
}

void AwaitShipReadback(ColonyControl& c) {
    for (auto& o : c.active)
        if (!o.claim && o.ship_id != InvalidId) AwaitReadback(o);
}

// A readable ID list proves membership even when an item's optional buildable
// data is absent. Absence in an unreadable list proves nothing.
bool Finished(Binding& binding, const Planet& p, ColonyControl& c, Order& o, const std::vector<QueueItem>& queue,
    const std::vector<Id>& ids, EntityReading entities, Id day) {
    const auto built = entities.count;
    if (o.claim) return false;
    if (p.queue_id != o.queue || p.colony_id != o.colony || p.carrier_id != o.carrier_id ||
        (p.ship ? p.carrier_id : InvalidId) != o.ship_id) {
        End(binding, c, p.planet_id, o, "outcome_unknown", "target_changed_after_submission");
        return true;
    }
    if (o.status == "submitted") {
        const QueueItem* found{};
        for (const auto& item : queue) {
            if (o.before.contains(item.item_id) || !Matches(binding, item, o)) continue;
            if (found) {
                End(binding, c, p.planet_id, o, "outcome_unknown", "queue_readback_ambiguous");
                return true;
            }
            found = &item;
        }
        if (!found) {
            if (day > o.submitted_day && day - o.submitted_day > 14) {
                End(binding, c, p.planet_id, o, "outcome_unknown", "queue_item_not_observed");
                return true;
            }
            return false;
        }
        o.item = found->item_id;
        Queued(binding, c, o, p.planet_id);
    }
    const auto contains = [&](Id id) { return std::ranges::find(ids, id) != ids.end(); };
    const bool competitor_left = std::ranges::any_of(o.competitors, [&](Id other) { return !contains(other); });
    if (contains(o.item)) {
        o.observed_item = true;
        o.missing_since.reset();
        o.first_failed_read.reset();
        o.last_failed_read.reset();
        // A gain already visible while this item is still queued cannot later
        // be attributed to its removal. Preserve the original baseline separately.
        if (built) o.built = *built;
        else if (o.type == "district") o.built.reset();
        if(o.type=="district")o.districts=std::move(entities.districts);
        if(o.district_source&&(!o.district_source->unchanged(binding.image,p)||!o.baseline||!built||*built!=*o.baseline))
            o.item_conflict=true;
        if (entities.zone) {
            if (!built && o.last_zone && o.last_zone->ids != entities.zone->ids) o.built.reset();
            o.verified_null_zone_member |= entities.zone->verified_null_zone_member;
            if (!p.ship) {
                o.zone_before = entities.zone_total;
                o.baseline = built;
            }
            o.last_zone = std::move(entities.zone);
        } else if (entities.zone_total) {
            // Do not compare a later typed roster to a stale earlier one.
            o.last_zone.reset();
            o.built.reset();
        }
        if (p.ship && o.zone && entities.zone_total) {
            if (!o.zone_before) o.zone_before = entities.zone_total;
            if (o.last_total != entities.zone_total) o.zone_serial = c.zone_credits[*o.zone].serial;
            o.last_total = entities.zone_total;
        }
        o.competitors.clear();
        o.exact_payer = false;
        for (const auto& other : queue) {
            if (other.item_id == o.item) {
                if (Matches(binding, other, o)) {
                    o.item_matched = true;
                    o.exact_payer = other.paying_country_id == binding.country_id;
                    o.progress_day = day;
                    o.progress = other.progress;
                    o.progress_needed = other.progress_needed;
                }
                else if (other.type != "unknown") o.item_conflict = true;
            } else if (other.type == "unknown" || Matches(binding, other, o)
                || (o.zone && other.colony_id == o.colony && other.zone_id == *o.zone)) {
                o.competitors.insert(other.item_id);
            }
        }
        if (queue.empty()) for (Id other : ids) if (other != o.item) o.competitors.insert(other);
        if (entities.Readable() || entities.inconsistent_roster)
            o.inconsistent_roster = entities.inconsistent_roster;
        if (o.inconsistent_roster) o.reason = "ship_zone_roster_inconsistent";
        else if (p.ship && !entities.Readable()) AwaitReadback(o);
        else if (o.reason == "queue_readback_pending" || o.reason == "awaiting_spatial_readback" ||
            o.reason == "awaiting_zone_publication" || o.reason == "ship_zone_roster_inconsistent")
            o.reason.clear();
        return false;
    }
    // Only a readable queue that no longer contains this ID starts the
    // post-departure grace period. Never move a submitted order back to pending.
    if (!o.missing_since) o.missing_since = day;
    if (!o.zone) {
        for (const auto& other : queue)
            if (other.type == "unknown" || (other.type==o.type&&other.colony_id==o.colony&&
                (o.deposit!=InvalidId?other.deposit_id==o.deposit:other.key==o.key)))
                o.competitors.insert(other.item_id);
        if (queue.empty()) o.competitors.insert(ids.begin(), ids.end());
    }
    const bool ship_building = p.ship && o.ship_id != InvalidId && o.type == "building" && o.zone;
    if (ship_building || o.MatchedPlanetBuilding() || o.old_building != InvalidId) {
        // A different project can join and leave during delayed entity
        // publication. Remember it even on days with no readable zone.
        for (const auto& other : queue)
            if (other.type == "unknown" || (other.colony_id == o.colony && other.zone_id == *o.zone))
                o.competitors.insert(other.item_id);
        if (queue.empty()) o.competitors.insert(ids.begin(), ids.end());
        if (entities.inconsistent_roster || o.inconsistent_roster) {
            End(binding, c, p.planet_id, o, "outcome_unknown", "ship_zone_roster_inconsistent");
            return true;
        }
    }
    if (o.last_failed_read == day) return false;
    const auto moving = [&] {
        if (!p.ship) return false;
        const auto pos = space::ReadShipPosition(binding.image, p.ship);
        return pos.in_ftl || pos.is_moving;
    };
    // Missing arrays, temporarily unresolved IDs or an in-flight ship do not
    // exhaust a retry window. A fully read stationary colony that no longer
    // owns the zone still follows the original target-loss grace period.
    if (p.ship && !entities.Readable() && ((!o.ReadExpired(day) && !entities.zone_absent) || moving())) {
        o.last_failed_read = day;
        AwaitReadback(o);
        return false;
    }
    if (o.ReadExpired(day)) {
        End(binding, c, p.planet_id, o, "outcome_unknown",
            o.first_failed_read ? "completion_readback_unavailable" : "queue_item_left_without_entity_increase");
        return true;
    }
    if (!entities.Readable()) {
        if (!o.first_failed_read) o.first_failed_read = day;
        o.last_failed_read = day;
        ++o.failed_read_days;
        o.reason = "queue_readback_pending";
        return false;
    }
    o.first_failed_read.reset();
    o.last_failed_read.reset();
    if(o.deposit!=InvalidId&&built==0&&o.built==1){
        if(!o.observed_item||!o.item_matched||!o.exact_payer||o.item_conflict||
           !o.pre_submit_roster_readable||competitor_left||queue.size()!=ids.size())
            End(binding,c,p.planet_id,o,"outcome_unknown","blocker_removed_but_clearance_order_unverified");
        else {
            o.completed_count=0;
            End(binding,c,p.planet_id,o,"completed","queue_item_left_and_blocker_removed");
        }
        return true;
    }
    const bool keyed_gain = built && o.built && *built > *o.built;
    if(o.district_source&&keyed_gain){
        auto gain=o.districts&&entities.districts?o.districts->increase(*entities.districts):std::nullopt;
        if(!gain||!o.district_source->reduced(binding.image,p)||!o.observed_item||!o.item_matched||
           !o.exact_payer||o.item_conflict||!o.pre_submit_roster_readable||competitor_left||queue.size()!=ids.size())
            End(binding,c,p.planet_id,o,"outcome_unknown","replacement_source_target_or_queue_unverified");
        else{
            o.district_gain=gain;o.completed_count=built;
            End(binding,c,p.planet_id,o,"completed","district_source_decreased_and_target_increased");
        }
        return true;
    }
    if(o.zone_target&&keyed_gain){
        const auto site=OwnedZoneSlot(binding.image,p,o.zone_target->slot);
        if(!site||!site->SameTarget(*o.zone_target)||site->zone==InvalidId||site->key!=o.key||!o.observed_item||
           !o.item_matched||!o.exact_payer||o.item_conflict||!o.pre_submit_roster_readable||competitor_left||queue.size()!=ids.size())
            End(binding,c,p.planet_id,o,"outcome_unknown","zone_district_slot_or_queue_unverified");
        else{
            o.zone_result=site->zone;o.completed_count=1;
            End(binding,c,p.planet_id,o,"completed","active_zone_changed_in_same_district_slot");
        }
        return true;
    }
    // A replacement can raise the matching count without adding a building.
    const auto added = entities.zone ? AddedBuilding(o, *entities.zone) : std::nullopt;
    if (entities.zone) o.verified_null_zone_member |= entities.zone->verified_null_zone_member;
    // The mobile carrier's occupancy counter is diagnostic only. A new
    // building must have its own full member ID in the original zone.
    const auto gain=o.districts&&entities.districts?o.districts->increase(*entities.districts):std::nullopt;
    if (ship_building && !added && o.last_total && entities.zone_total && *entities.zone_total > *o.last_total &&
        ((*entities.zone_total - *o.last_total > 1) || (entities.zone && entities.zone->all_typed &&
            (o.last_zone || entities.zone->matching_ids.empty())))) {
        // A different key, replaced member or multiple gains cannot be
        // attributed to this single queue item.
        End(binding, c, p.planet_id, o, "outcome_unknown", "ship_zone_gain_conflict");
        return true;
    }
    const auto upgrade = o.old_building != InvalidId && entities.zone && o.last_zone ?
        UpgradeResult(*o.last_zone, *entities.zone, o.old_building,o.type) : std::nullopt;
    if (o.old_building != InvalidId && upgrade) {
        if (!o.item_matched || !o.exact_payer || !o.observed_item || !o.pre_submit_roster_readable ||
            o.item_conflict || !o.competitors.empty() || queue.size() != ids.size())
            End(binding, c, p.planet_id, o, "outcome_unknown", "upgrade_order_identity_or_competition");
        else {
            o.locate(*entities.zone,*upgrade);
            o.zone_after = entities.zone_total;
            o.completed_count = built;
            o.used_zone_count = false;
            End(binding, c, p.planet_id, o, "completed", o.type=="repair_building"?"repair_item_left_and_ruin_cleared":
                o.type=="replace_building"?"replacement_item_left_and_source_replaced":*upgrade == o.old_building ?
                "upgrade_item_left_and_source_type_changed" : "upgrade_item_left_and_source_replaced");
        }
        return true;
    }
    if (o.old_building == InvalidId && (o.type == "building" ? added.has_value() : keyed_gain)) {
        if (!o.pre_submit_roster_readable && !o.observed_item)
            End(binding, c, p.planet_id, o, "outcome_unknown", "queue_attribution_baseline_unavailable");
        else if (o.item_conflict)
            End(binding, c, p.planet_id, o, "outcome_unknown", "queue_item_identity_conflict");
        else if (competitor_left) End(binding, c, p.planet_id, o, "outcome_unknown", "competing_project_left_queue");
        else if(o.type=="district"&&(p.ship||(o.districts&&entities.districts))&&!gain)
            End(binding,c,p.planet_id,o,"outcome_unknown","district_identity_or_level_conflict");
        else if (ship_building && o.zone_serial != c.zone_credits[*o.zone].serial &&
            entities.zone_total == c.zone_credits[*o.zone].total)
            End(binding, c, p.planet_id, o, "outcome_unknown", "zone_increment_already_claimed");
        else if (added && !c.claimed_buildings.insert(*added).second)
            End(binding, c, p.planet_id, o, "outcome_unknown", "building_entity_already_claimed");
        else {
            if (ship_building) {
                auto& credit = c.zone_credits[*o.zone];
                ++credit.serial;
                credit.total = *entities.zone_total;
            }
            o.zone_after = entities.zone_total;
            o.used_zone_count = !keyed_gain;
            if (added) o.locate(*entities.zone,*added);
            if(gain){o.district_gain=gain;o.baseline=o.built;}
            if (ship_building && o.last_total) o.zone_before = o.last_total;
            if (ship_building && keyed_gain) o.baseline = o.built;
            o.completed_count = o.used_zone_count ? o.zone_after : built;
            End(binding, c, p.planet_id, o, "completed", keyed_gain ?
                "queue_item_left_and_built_count_increased" : "queue_item_left_and_zone_entity_added");
        }
        return true;
    }
    if (moving()) {
        AwaitReadback(o);
        return false;
    }
    // Readable but unchanged: preserve the existing cancellation and
    // not-yet-published item checks, independently of the failed-read window.
    // A stationary ark can publish the queue removal before updating CZone.
    // Allow three full game days for the same order, never another submission.
    // Standard colonies still require the exact added ID. A confirmed
    // building order may spend D through D+14 awaiting a delayed roster.
    const auto grace = o.MatchedPlanetBuilding() || o.old_building != InvalidId ? 15u :
        !o.observed_item ? 14u : ship_building && o.item_matched ? 4u : 1u;
    if (day > *o.missing_since && day - *o.missing_since >= grace) {
        End(binding, c, p.planet_id, o, "outcome_unknown", "queue_item_left_without_entity_increase");
        return true;
    }
    o.reason = (ship_building && o.item_matched) || o.MatchedPlanetBuilding()
        ? "awaiting_zone_publication" : "queue_readback_pending";
    return false;
}

// Only a previously witnessed item in the same generation, empire, queue
// and carrier can leave the unknown set. No route here reaches ClaimOrders.
bool Recover(Binding& binding, const Planet& p, ColonyControl& c, Order& o,
    const std::vector<QueueItem>& queue, const std::vector<Id>& ids, EntityReading entities, Id day) {
    if (!o.Recoverable()) return false;
    o.last_recovery_day = day;
    const auto block = [&](std::string_view reason) {
        o.recovery_block = reason;
        if (c.last.is_object() && c.last.value("order_id", Json(nullptr)) == o.id) c.last = Describe(o);
        ++binding.revision;
        return false;
    };
    if (p.country_id != binding.country_id || p.colony_id != o.colony || p.queue_id != o.queue ||
        p.carrier_id != o.carrier_id || (p.ship ? p.carrier_id : InvalidId) != o.ship_id)
        return block("original_construction_target_changed");
    if (entities.inconsistent_roster) return block("inconsistent_entity_roster");
    if (queue.size() != ids.size()) return false;
    const QueueItem* item = nullptr;
    for (const auto& row : queue) {
        if (row.item_id == o.item) {
            if (item) return block("duplicate_queue_item_reference");
            item = &row;
        } else if (row.type == "unknown" || (row.colony_id == o.colony &&
            (o.deposit!=InvalidId?row.type==o.type&&row.deposit_id==o.deposit:
                o.zone?row.zone_id==*o.zone:row.type==o.type&&row.key==o.key)))
            o.competitors.insert(row.item_id);
    }
    if (item) {
        if (item->type == "unknown" || item->paying_country_id == InvalidId) return false;
        if (item->paying_country_id != binding.country_id || !Matches(binding, *item, o))
            return block("queue_item_identity_conflict");
        // Reappearance proves queue presence only. Require a fresh physical
        // baseline before any subsequent departure can earn credit.
        if (o.type == "building" || o.old_building != InvalidId ? !entities.zone : !entities.count) return false;
        Order live = o;
        live.recovered = true;
        live.status = "queued";
        live.reason = "native_queue_item_reconfirmed";
        live.metrics.Submitted();
        live.last_recovery_day.reset();
        Finished(binding, p, c, live, queue, ids, std::move(entities), day);
        if (c.observed) c.observed->erase(live.item);
        c.active.push_back(std::move(live));
        c.last = Describe(c.active.back());
        Event(binding, "construction_queued", p.planet_id, c.last);
        return true;
    }
    // A delayed physical delta needs the exact item at final progress.
    // Otherwise a later native AI project could be credited to a cancellation.
    if (!o.FinalProgress() || !o.competitors.empty() || !o.pre_submit_roster_readable) return false;
    if(o.deposit!=InvalidId){
        if(o.built!=1||entities.count!=0)return false;
    } else if (o.old_building != InvalidId) {
        if (!o.last_zone || !entities.zone || !UpgradeResult(*o.last_zone, *entities.zone, o.old_building,o.type)) return false;
    } else if (o.type == "building") {
        if (!o.zone || !o.last_zone || !entities.zone || !entities.zone->all_typed) return false;
        if (entities.zone->ids == o.last_zone->ids) return false;
        const auto added = AddedBuilding(o, *entities.zone);
        if (!added || !std::ranges::binary_search(entities.zone->matching_ids, *added) ||
            c.claimed_buildings.contains(*added) ||
            (p.ship && o.zone_serial != c.zone_credits[*o.zone].serial))
            return block("ambiguous_delayed_building");
    } else {
        if (!o.built || !entities.count || *entities.count == *o.built) return false;
        if (*entities.count < *o.built || *entities.count - *o.built != 1)
            return block("ambiguous_delayed_district");
    }
    Order completed = o;
    completed.recovered = true;
    completed.status = "queued";
    completed.first_failed_read.reset();
    completed.last_failed_read.reset();
    completed.missing_since = day;
    return Finished(binding, p, c, completed, queue, ids, std::move(entities), day);
}

void SampleShortages(Binding& binding) {
    const auto deficits = QueryResourceDeficits(binding.image, binding.country, binding.country_id);
    if (!deficits.is_array()) return;
    std::set<std::string> current;
    for (const auto& resource : deficits) {
        const auto& key = resource.at("resource_key").get_ref<const std::string&>();
        current.insert(key);
        const bool first = !binding.shortages.contains(key);
        const bool known = resource.at("stockpile").is_number();
        const bool severe = known && resource.at("stockpile").get<double>() <= -resource.at("monthly_net").get<double>();
        const bool crossed = severe && binding.severe_shortages.insert(key).second;
        const bool eased = known && !severe && binding.severe_shortages.erase(key) != 0;
        if (first || crossed || eased) {
            auto detail = resource;
            detail["severity"] = severe ? "severe" : known ? "deficit" : "unknown";
            Event(binding, "resource_shortage", InvalidId, std::move(detail));
        }
    }
    for (const auto& key : binding.shortages) {
        if (current.contains(key)) continue;
        binding.severe_shortages.erase(key);
        Event(binding, "resource_shortage_resolved", InvalidId, {{"resource_key", key}});
    }
    binding.shortages = std::move(current);
}

void ObserveNative(Binding& binding, const Planet& p, ColonyControl& c, const std::vector<QueueItem>& queue, const std::set<Id>& dsh_items) {
    std::map<Id, Order> next;
    for (const auto& item : queue) {
        if (item.type == "unknown" && c.observed && !dsh_items.contains(item.item_id)) {
            const auto old = c.observed->find(item.item_id);
            if (old != c.observed->end()) next.emplace(item.item_id, old->second);
            continue;
        }
        if (dsh_items.contains(item.item_id) || (item.type != "district" && item.type != "building")
            || item.colony_id != p.colony_id
            || (item.paying_country_id != InvalidId && item.paying_country_id != p.country_id)) continue;
        Order observed;
        observed.type = item.type;
        observed.key = item.key;
        if (item.type == "building") observed.zone = item.zone_id;
        observed.status = "queued";
        observed.colony = p.colony_id;
        observed.carrier_id=p.carrier_id;
        if(p.ship)observed.ship_id=p.carrier_id;
        observed.planet_class=engine::DefinitionKey(engine::Pointer(p.carrier+sdk::ent::CColonyCarrier::planet_class));
        observed.queue = p.queue_id;
        observed.item = item.item_id;
        auto entities = ReadEntities(binding.image, p, observed.type, observed.key, observed.zone);
        observed.sole_match = entities.count && std::ranges::count_if(queue,
            [&](const QueueItem& q) { return Matches(binding, q, observed); }) == 1;
        observed.built = observed.baseline = entities.count;
        observed.last_zone = std::move(entities.zone);
        observed.districts=std::move(entities.districts);
        if (observed.last_zone) observed.zone_before = static_cast<Id>(observed.last_zone->ids.size());
        if (c.observed && !c.observed->contains(item.item_id)) {
            Json details = Describe(observed);
            details["order_id"] = nullptr;
            details["source"] = "observed_queue";
            Event(binding, "construction_queued", p.planet_id, std::move(details));
        }
        next.emplace(item.item_id, std::move(observed));
    }
    if (c.observed) for (auto& [id, old] : *c.observed) {
        if (dsh_items.contains(id) || next.contains(id) || old.queue != p.queue_id || old.colony != p.colony_id) continue;
        // A missing item alone could also have been cancelled. Only announce positive completions.
        if (!old.sole_match || std::ranges::any_of(queue, [&](const QueueItem& q) { return Matches(binding, q, old); })) continue;
        const auto entities = ReadEntities(binding.image, p, old.type, old.key, old.zone);
        if (entities.count && old.built && *entities.count == *old.built + 1) {
            if (old.type == "building") {
                const auto added = entities.zone ? AddedBuilding(old, *entities.zone) : std::nullopt;
                if (!added || !c.claimed_buildings.insert(*added).second) continue;
                old.zone_after = static_cast<Id>(entities.zone->ids.size());
                old.locate(*entities.zone,*added);
            }else if(old.type=="district"&&(p.ship||(old.districts&&entities.districts))){
                if(!old.districts||!entities.districts)continue;
                old.district_gain=old.districts->increase(*entities.districts);
                if(!old.district_gain)continue;
            }
            old.completed_count = entities.count;
            old.status = "completed";
            auto details = Describe(old);
            details["order_id"] = nullptr;
            details["source"] = "observed_queue";
            Event(binding, "construction_completed", p.planet_id, std::move(details));
        }
    }
    c.observed = std::move(next);
}

void Retire(Binding& control) {
    for (auto& [id, c] : control.colonies) CancelUnposted(c);
    if (registry.observed.get() == &control) registry.observed.reset();
}

void ResetRegistry() {
    for (auto& [id, owner] : registry.empires) Retire(*owner);
    registry.empires.clear();
    registry.ids.store(nullptr);
}

} // namespace

void ClearCurrent() {
    const std::lock_guard lock(control_mutex);
    if (!registry.observed) return;
    auto owner = registry.observed;
    Retire(*owner);
    owner->pending_colonies.clear();
    owner->default_mode = "native";
    bool in_flight = false;
    for (auto& [id, c] : owner->colonies) {
        c.pending.clear();
        c.mode.reset();
        c.idle.reset();
        in_flight |= !c.active.empty() || !c.unconfirmed.empty();
    }
    // Do not restore the previous observer's delivery cursor or control.
    // Live receipts remain owned by this world and country until resolved.
    owner->events = Json::array();
    owner->retry = std::make_shared<Json>(Json::array());
    if (!in_flight) registry.empires.erase(owner->country_id);
    registry.PublishIds();
}

void Invalidate() {
    const std::lock_guard lock(control_mutex);
    ResetRegistry();
}

void SyncScope(std::uintptr_t image, const PlayerManager& players) {
    const std::lock_guard lock(control_mutex);
    const auto& session = players.CurrentSession();
    const auto& player = players.CurrentPlayer();
    const auto lifecycle = players.Lifecycle();
    const auto state = engine::Pointer(image + sdk::glob::g_CurrentGameState);
    const auto idler = engine::Pointer(image + sdk::glob::g_CurrentInGameIdler);
    if (!session || session->multiplayer || !state || !idler || players.SampledLifecycle() != lifecycle) {
        ResetRegistry();
        return;
    }
    if (!registry.empires.empty()) {
        const auto& scope = *registry.empires.begin()->second;
        if (scope.manager != &players || state != scope.state || idler != scope.idler
            || scope.lifecycle != lifecycle || session->generation != scope.generation
            || session->id != scope.session_id) ResetRegistry();
    }
    if (!player || player->country_id == InvalidId
        || player->session_generation != session->generation || player->session_id != session->id) {
        registry.observed.reset();
        return;
    }
    const auto id = player->country_id;
    const auto country = players.ResolveCountry(id);
    auto found = registry.empires.find(id);
    if (found != registry.empires.end() && (found->second->country != country || !Live(*found->second))) {
        Retire(*found->second);
        registry.empires.erase(found);
        registry.PublishIds();
        found = registry.empires.end();
    }
    if (!country) {
        registry.observed.reset();
        return;
    }
    if (found == registry.empires.end()) {
        auto control = std::make_shared<Binding>();
        control->session_id = session->id;
        control->generation = session->generation;
        control->country_id = id;
        control->country = country;
        control->manager = &players;
        control->lifecycle = lifecycle;
        control->image = image;
        control->state = state;
        control->idler = idler;
        if (!engine::Read(state + sdk::rt::CGameState_date_hours, control->hours) || !Live(*control)) {
            registry.observed.reset();
            return;
        }
        found = registry.empires.emplace(id, std::move(control)).first;
        registry.PublishIds();
    }
    registry.observed = found->second;
    registry.observed->player_id = player->player_id;
}

void OnDecision(Id country_id) {
    std::unique_lock lock(control_mutex, std::try_to_lock);
    if (!lock) return;
    const auto found = registry.empires.find(country_id);
    if (found == registry.empires.end()) return;
    const auto owner = found->second;
    lock.unlock();
    BatchCursor cursor;
    while (!cursor.done)
        for (const auto& work : ClaimOrders(owner, false, cursor)) Execute(work);
}

// Snapshot only the live orders. Reading game queues and counting completed
// entities is done after releasing the controller lock.
struct WatchedOrder {
    std::uint64_t id;
    std::string type, key;
    std::optional<Id> zone;
    bool read_due;
    bool recovery{};
    Id item{InvalidId}, deposit{InvalidId};
};
struct WatchedColony {
    Id id, slot;
    std::vector<WatchedOrder> orders;
};
Json DrainEvents(Binding& binding, std::string_view date) {
    Json result = Json::array();
    {
        std::lock_guard lock(restore_mutex);
        result.swap(*binding.retry);
    }
    for (auto& [cid, c] : binding.colonies) {
        for (const auto& [kind, attempts] : c.blocked_since_log) {
            Event(binding, "construction_native_blocked", c.last_planet_id, {{"country_id", binding.country_id},
                {"colony_id", cid}, {"construction_type", kind.first}, {"source", kind.second}, {"attempts", attempts}});
            binding.events.back()["urgent"] = false;
        }
        c.blocked_since_log.clear();
    }
    for (auto& event : binding.events) {
        if (!event.contains("game_date")) event["game_date"] = date;
        result.push_back(std::move(event));
    }
    binding.events.clear();
    return result;
}

void RestoreDailyEvents(DailyEvents&& batch) {
    std::lock_guard lock(restore_mutex);
    // Construction publication serializes Take/Restore against the frame.
    if (auto retry = batch.retry.lock()) retry->swap(batch.events);
}

// A country remains scheduled while the MCP observer is looking elsewhere.
static void ProcessOrders(const std::shared_ptr<Binding>& owner) {
    auto& binding = *owner;
    const auto id = binding.country_id;
    BatchCursor cursor;
    while (!cursor.done)
        for (const auto& work : ClaimOrders(owner, true, cursor)) Execute(work);
    std::unique_lock lock(control_mutex, std::try_to_lock);
    if (!lock || !registry.Contains(owner) || !Live(binding)) return;
    const Scope scope = binding;
    Id hours{};
    if (!engine::Read(scope.state + sdk::rt::CGameState_date_hours, hours)) return;
    const auto day = GameDayFromHours(hours);
    std::vector<WatchedColony> watched;
    for (auto& [cid, c] : binding.colonies) {
        CollectResult(binding, c);
        if (c.active.empty() && c.unconfirmed.empty()) continue;
        WatchedColony colony{cid, c.active.empty() ? c.unconfirmed.front().owned_slot : c.active.front().owned_slot, {}};
        for (const auto& o : c.active) {
            if (!o.claim) colony.orders.push_back({o.id, o.type, o.key, o.zone, o.ReadDue(day),false,InvalidId,o.deposit});
        }
        for (const auto& o : c.unconfirmed) {
            if (o.Recoverable() && o.last_recovery_day != day)
                colony.orders.push_back({o.id, o.type, o.key, o.zone, o.FinalProgress(), true, o.item,o.deposit});
        }
        if (!colony.orders.empty()) watched.push_back(std::move(colony));
    }
    lock.unlock();
    const auto same_scope = [&] {
        return registry.Contains(owner) && Live(scope);
    };
    for (const auto& colony : watched) {
        if (!Live(scope)) return;
        const auto entry = RevalidateColony(scope.image, id, colony.id, colony.slot);
        if (!entry.reason.empty() || !entry.target.queue) {
            if (lock.try_lock()) {
                if (!same_scope()) return;
                if (auto it = binding.colonies.find(colony.id); it != binding.colonies.end())
                    AwaitShipReadback(it->second);
                lock.unlock();
            }
            continue;
        }
        const auto& p = entry.target;
        auto ids = ReadQueueIds(scope.image, p);
        const auto queue = ids ? ReadQueue(scope.image, p) : std::nullopt;
        // Do not mix one queue's membership with another sample's item metadata.
        if (queue && !std::ranges::equal(*queue, *ids, {}, &QueueItem::item_id)) ids.reset();
        std::vector<EntityReading> counts;
        if (ids) for (const auto& o : colony.orders) {
            const bool read = o.read_due || (o.recovery && std::ranges::find(*ids, o.item) != ids->end());
            counts.push_back(read ? ReadEntities(scope.image, p, o.type, o.key, o.zone,o.deposit) : EntityReading{});
        }
        if (!lock.try_lock()) continue;
        if (!same_scope()) return;
        auto found = binding.colonies.find(colony.id);
        if (found != binding.colonies.end()) {
            auto& c = found->second;
            for (size_t i=0; i < colony.orders.size(); ++i) {
                if (colony.orders[i].recovery) {
                    if (!ids || !queue) continue;
                    const auto old = std::ranges::find(c.unconfirmed, colony.orders[i].id, &Order::id);
                    if (old != c.unconfirmed.end() && old->last_recovery_day != day &&
                        Recover(binding, p, c, *old, *queue, *ids, std::move(counts[i]), day)) c.unconfirmed.erase(old);
                    continue;
                }
                const auto it = std::ranges::find(c.active, colony.orders[i].id, &Order::id);
                if (it == c.active.end() || it->claim) continue;
                if (!ids) {
                    AwaitReadback(*it);
                    continue;
                }
                // Empty detail rows cannot identify a weekly order. For a daily
                // receipt the full native item ID and its target are sufficient.
                static const std::vector<QueueItem> empty;
                if (Finished(binding, p, c, *it, queue ? *queue : empty, *ids, std::move(counts[i]), day))
                    c.active.erase(it);
            }
        }
        lock.unlock();
    }
}

void OnLogicTick() {
    std::vector<std::shared_ptr<Binding>> scheduled;
    {
        std::unique_lock lock(control_mutex, std::try_to_lock);
        if (!lock || registry.empires.empty()) return;
        const auto removed = std::erase_if(registry.empires, [&](const auto& row) {
            auto& control = *row.second;
            if (!Live(control)) {
                Retire(control);
                return true;
            }
            Id hours{};
            if (engine::Read(control.state + sdk::rt::CGameState_date_hours, hours))
                control.hours = hours;
            if (!control.pending_colonies.empty() || std::ranges::any_of(control.colonies,
                    [](const auto& c) { return !c.second.active.empty() ||
                        std::ranges::any_of(c.second.unconfirmed, &Order::Recoverable); }))
                scheduled.push_back(row.second);
            return false;
        });
        if (removed) registry.PublishIds();
    }
    for (const auto& owner : scheduled) ProcessOrders(owner);
}

std::optional<DailyEvents> TakeDailyEvents() {
    std::unique_lock lock(control_mutex, std::try_to_lock);
    if (!lock || !registry.observed || !Live(*registry.observed)) return {};
    auto& binding = *registry.observed;
    Id hours{};
    if (!engine::Read(binding.state + sdk::rt::CGameState_date_hours, hours)) return {};
    DailyEvents batch{binding.session_id, binding.player_id, DateForDay(GameDayFromHours(hours)),
        binding.country_id, binding.lifecycle, Json::array(), binding.retry};
    batch.events = DrainEvents(binding, batch.game_date);
    return batch.events.empty() ? std::nullopt : std::optional(std::move(batch));
}

bool IsBound(Id country_id) noexcept {
    const auto registered = registry.ids.load();
    return registered && std::ranges::binary_search(*registered, country_id);
}

std::pair<bool,bool> DomainHold() {
    const std::lock_guard lock(control_mutex);
    if (!registry.observed || !Live(*registry.observed)) return {};
    const auto& binding = *registry.observed;
    return {binding.default_mode == "manual_hold", std::ranges::any_of(binding.colonies,
        [&](const auto& pair){ return pair.second.mode && *pair.second.mode != binding.default_mode; })};
}

bool HasManualHold() {
    const std::lock_guard lock(control_mutex);
    if (!registry.observed || !Live(*registry.observed)) return false;
    const auto& binding = *registry.observed;
    return binding.default_mode == "manual_hold" || std::ranges::any_of(binding.colonies,
        [](const auto& pair) { return pair.second.mode == "manual_hold"; });
}

bool Holds(Id country_id, Id planet_id, std::string_view category, std::string_view source) {
    const std::lock_guard lock(control_mutex);
    const auto found = registry.empires.find(country_id);
    if (found == registry.empires.end() || !Live(*found->second)) return false;
    auto& binding = *found->second;
    const auto entry = ResolvePlanet(binding.image, country_id, planet_id);
    if (!entry.reason.empty() || !entry.target.queue) return false;
    auto& c = Track(binding, entry.target);
    const bool blocked = Mode(binding, c) == "manual_hold";
    if (category.empty()) return blocked;
    Id hours{};
    const auto day = engine::Read(binding.state + sdk::rt::CGameState_date_hours, hours)
        ? GameDayFromHours(hours) : InvalidId;
    binding.diagnostics.Record(day, category, blocked);
    c.diagnostics.Record(day, category, blocked);
    if (blocked) {
        ++c.blocked_categories[std::string(category)];
        ++c.blocked_since_log[{std::string(category), std::string(source)}];
    }
    ++binding.revision;
    return blocked;
}

// Progress is sampled while the colony is observed, even after handback.
// Enrich a copy of the ledger page. Do not synthesize daily order events
// or mutate the original result used for idempotent retries.
void AttachQueueProgress(std::uint32_t country, std::string_view observer, Json& page) {
    auto rows=page.find("operations");
    if(rows==page.end() || !rows->is_array()) return;
    const std::lock_guard lock(control_mutex);
    if(!registry.observed || registry.observed->country_id!=country ||
       registry.observed->player_id!=observer || !Live(*registry.observed)) return;
    const auto& colonies=registry.observed->colonies;
    for(auto& row:*rows) {
        if(!row.is_object() || row.value("method","")!="queue_construction" ||
           row.value("status","")!="queued") continue;
        const auto colony=IdField(row,"colony_id"), item=IdField(row,"queue_item_id"), queue=IdField(row,"queue_id");
        if(!colony || !item || !queue || !row.contains("order_id"))continue;
        const auto c=colonies.find(*colony);
        if(c==colonies.end()) continue;
        for(const auto& o:c->second.active) {
            if(o.id!=row.at("order_id") || o.colony!=*colony || o.item!=*item || o.queue!=*queue ||
               !o.item_matched || o.item_conflict || o.claim || o.progress_day==InvalidId ||
               !o.progress || !o.progress_needed || o.missing_since) continue;
            const Json snapshot={{"last_progress_raw",std::to_string(*o.progress)},
                {"progress_needed_raw",std::to_string(*o.progress_needed)},{"progress_date",DateForDay(o.progress_day)}};
            row.update(snapshot);
            if(row.contains("last_readback") && row.at("last_readback").is_object())
                row["last_readback"].update(snapshot);
            break;
        }
    }
}

void OnQueueCancellation(Id country, Id item, const std::string& operation, Json& receipt) {
    if (item == InvalidId || receipt.value("action","") != "cancel_queue" ||
        !receipt.value("execution_verified",false) || !receipt.value("readback_confirmed",false) ||
        !receipt.value("full_queue_transition_verified",false) || !receipt.value("cancellation_confirmed",false) ||
        receipt.value("queue_item_id",InvalidId)!=item) return;
    // singleAction has already checked complete before/after identity and order.
    const auto& effect = receipt.at("effect");
    const auto queue = effect.at("before").at("queue_id").get<Id>();
    if (!effect.value("completed", false) || queue == InvalidId ||
        effect.at("after").at("queue_id") != queue || effect.at("after").at("item_exists") != false) return;
    const std::lock_guard lock(control_mutex);
    if (!registry.observed || registry.observed->country_id != country || !Live(*registry.observed)) return;
    auto& binding = *registry.observed;
    ColonyControl* owner = nullptr;
    auto matches = [&](const Order& o) {
        return o.queue == queue && o.item == item && !o.claim && !o.item_conflict && !o.inconsistent_roster &&
            !o.before.contains(item) && o.submitted_day != InvalidId;
    };
    for (auto& [cid,c] : binding.colonies) {
        CollectResult(binding,c);
        for (const auto& o : c.active) if (matches(o)) {
            if (owner || cid != o.colony) return;
            owner = &c;
        }
    }
    if (!owner) return; // a native AI entry has no DSH debit to reconcile
    auto& c = *owner;
    auto it = std::ranges::find_if(c.active, matches);
    auto& o = *it;
    // Keep the same Execute window and reserve-table verdict as the
    // cancellation command, independently of the original quote match.
    const auto credits=effect.value("refund_raw",Json(nullptr));
    const bool known = credits.is_object() && o.charged.contains("charge_matches_quote") &&
        o.charged.at("charge_matches_quote")==true && o.charged.contains("stockpile_delta_raw") &&
        o.charged.at("stockpile_delta_raw").is_object() && !o.charged.at("stockpile_delta_raw").empty();
    Json settlement{{"cancellation_confirmed",true},{"cancel_operation_id",operation},
        {"cancelled_order_id",o.id},{"refund_raw",credits},{"cancelled_by_operation_id",operation},
        {"cancellation_scope","one_queue_item"},{"reserved_resources_raw",effect.value("reserved_resources_raw",Json(nullptr))},
        {"refund_confirmed",effect.value("refund_confirmed",Json(nullptr))},
        {"refund_matches_reserved",effect.value("refund_matches_reserved",Json(nullptr))},
        {"refund_matches_debit",known?Json(credits==o.charged.at("stockpile_delta_raw")):Json(nullptr)},
        {"refund_step",effect.value("step",Json(nullptr))},{"queue_item_id",item},{"queue_id",queue}};
    receipt.update(settlement);
    o.metrics.Finish("cancelled");
    o.status = "cancelled";
    o.reason = "native_queue_removal_confirmed";
    c.last = Describe(o);
    c.last.update(settlement);
    c.last.update({{"submitted",true},{"completion_confirmed",false},{"do_not_retry",true},
        {"execution_stage","cancelled_after_submission"},{"reconciliation_result","cancelled"}});
    if (c.terminal.size()==128) c.terminal.pop_front();
    c.terminal.push_back(c.last);
    if (c.observed) c.observed->erase(item);
    c.active.erase(it);
    Event(binding, "construction_cancelled", c.last_planet_id, c.last);
}

Reply Dispatch(std::string_view method, const Json& params) {
    const std::lock_guard lock(control_mutex);
    if (!registry.observed || !Live(*registry.observed)) return {"not_bound"};
    auto& binding = *registry.observed;
    for (auto& [id, c] : binding.colonies) CollectResult(binding, c);
    if (method == "get_construction_control_state") {
        if (!params.empty()) return {"invalid_request"};
        return {"ok", State(binding)};
    }
    if (method == "set_construction_mode" || method == "release_construction_control")
        return ChangeMode(binding, params, method == "release_construction_control");
    const auto id = IdField(params, "planet_id");
    if (!id) return {"invalid_request"};
    const auto entry = ResolvePlanet(binding.image, binding.country_id, *id);
    if (!entry.reason.empty()) return InvalidTarget(*id, entry);
    if (method == "queue_construction") return Enqueue(binding, params, entry.target);
    if (method != "get_planet_build_options" || !Fields(params, {"planet_id", "offset", "limit",
        "construction_type", "construction_key", "zone_id", "zone_slot_id","district_id","building_id","deposit_id","buildable_only", "include_queued", "include_built", "detail","site_page"}))
        return {"invalid_request"};
    const auto offset = IdField(params, "offset");
    const auto limit = IdField(params, "limit", 100);
    if ((params.contains("offset") && !offset) || (params.contains("limit") && (!limit || !*limit)))
        return {"invalid_request"};
    OptionFilters filter;
    for (auto key : {"buildable_only","include_queued","include_built","detail","site_page"})
        if (params.contains(key) && !params.at(key).is_boolean()) return {"invalid_request"};
    for (auto key : {"construction_type","construction_key"})
        if (params.contains(key) && !params.at(key).is_string()) return {"invalid_request"};
    filter.type = params.value("construction_type", "");
    filter.key = params.value("construction_key", "");
    filter.site_page=params.value("site_page",false);
    filter.zone = IdField(params, filter.type=="replace_district"?"district_id":filter.type=="zone"?"zone_slot_id":"zone_id");
    filter.building=IdField(params,"building_id");
    filter.deposit=IdField(params,"deposit_id");
    const bool blocker=filter.type==BlockerAction;
    if ((params.contains("construction_type") && filter.type != "district" && filter.type != "building" && filter.type!="zone" && filter.type!="replace_district" && !blocker && !EditsBuilding(filter.type))
        || (filter.site_page&&(filter.zone||(!filter.type.empty()&&filter.type!="district"&&filter.type!="building")))
        || (blocker?(params.contains("zone_id")||(params.contains("deposit_id")&&!filter.deposit)):params.contains("deposit_id"))
        || (filter.type=="replace_district"?(!filter.zone||params.contains("zone_id")):params.contains("district_id"))
        || (filter.type=="zone"?(params.contains("zone_id")||(params.contains("zone_slot_id")&&!filter.zone)):params.contains("zone_slot_id"))
        || (EditsBuilding(filter.type)?(!filter.building||!filter.zone):params.contains("building_id"))
        || (params.contains("construction_key") && (filter.key.empty() || filter.key.size()>4096
            || filter.key.find('\0')!=filter.key.npos || !engine::IsUtf8(filter.key)))
        || (params.contains("zone_id") && (!filter.zone || filter.type=="district"))) return {"invalid_request"};
    // Preserve the historical no-queue diagnostic for colonies with missing carriers.

    filter.buildable_only = params.value("buildable_only", !blocker&&filter.key.empty()&&entry.target.queue!=0);
    filter.include_queued = params.value("include_queued",true);
    filter.include_built = params.value("include_built", true);
    filter.detail = params.value("detail", !filter.key.empty());
    if (const auto c=binding.colonies.find(entry.target.colony_id); c!=binding.colonies.end()) {
        auto reserve = [&](const auto& orders) {
            for (const auto& o:orders){
                filter.reserved.emplace(o.type, o.key, o.zone.value_or(InvalidId));
                if(o.old_building!=InvalidId)filter.reserved_buildings.insert(o.old_building);
                if(o.deposit!=InvalidId)filter.reserved_blockers.insert(o.deposit);
            }
        };
        reserve(c->second.pending);
        reserve(c->second.active);
        reserve(c->second.unconfirmed);
    }
    auto data = Options(binding.image, entry.target, offset.value_or(0), limit.value_or(24), filter);
    if (!data.is_object()) return {"unavailable_action"};
    if (data.contains("reason")) return {"unavailable_action", std::move(data)};
    return {"ok", std::move(data)};
}

Json Sample(bool periodic, Id day, std::string_view date) {
    const std::lock_guard lock(control_mutex);
    if (!registry.observed || !Live(*registry.observed)) return Json::array();
    auto& binding = *registry.observed;
    for (auto& [id, c] : binding.colonies) CollectResult(binding, c);
    const bool new_day = binding.sampled_day != day;
    if (new_day) {
        binding.sampled_day = day;
        engine::Read(binding.state + sdk::rt::CGameState_date_hours, binding.hours);
        SampleShortages(binding);
    }
    const bool observe = new_day || std::ranges::any_of(binding.colonies, [&](const auto& row) {
        const auto& c = row.second;
        return (periodic && !c.active.empty()) || (Mode(binding, c) == "manual_hold" && !c.idle.has_value());
    });
    const auto list = observe ? OwnedColonies(binding.image, binding.country_id) : ColonyList{};
    std::map<Id, const ColonyEntry*> current;
    for (const auto& e : list.entries) {
        current.emplace(e.target.colony_id, &e);
        if (new_day && e.reason.empty()) Track(binding, e.target);
    }
    for (auto& [cid, c] : binding.colonies) {
        if (!list.readable) {
            if (observe) AwaitShipReadback(c);
            continue;
        }
        if (!new_day && c.active.empty() && (Mode(binding, c) != "manual_hold" || c.idle.has_value())) continue;
        if (!periodic && !new_day && c.idle.has_value()) continue;
        const auto found = current.find(cid);
        if (found == current.end()) {
            if (current.contains(InvalidId)) continue;
            const auto id = c.last_planet_id;
            CancelUnposted(c);
            if (std::ranges::any_of(c.active, [](const Order& o){ return bool(o.claim); })) continue;
            for (auto& o : c.active) End(binding, c, id, o, "failed", "target_lost");
            c.active.clear();
            for (auto& order : c.pending) End(binding, c, id, order, "failed", "target_lost");
            c.pending.clear();
            binding.pending_colonies.erase(cid);
            c.mode.reset();
            c.idle.reset();
            c.observed.reset();
            continue;
        }
        if (!found->second->reason.empty()) {
            AwaitShipReadback(c);
            continue;
        }
        const auto* p = &found->second->target;
        const auto id = c.last_planet_id = p->planet_id;
        const auto queue = ReadQueue(binding.image, *p);
        if (!queue) {
            AwaitShipReadback(c);
            continue;
        }
        std::vector<Id> ids;
        ids.reserve(queue->size());
        for (const auto& item : *queue) ids.push_back(item.item_id);
        std::set<Id> dsh_items;
        const bool claiming = std::ranges::any_of(c.active, [](const Order& o){ return bool(o.claim); });
        for (auto it = c.active.begin(); it != c.active.end();) {
            auto entities = it->ReadDue(day) ? ReadEntities(binding.image, *p, it->type, it->key, it->zone,it->deposit) : EntityReading{};
            const bool finished = Finished(binding, *p, c, *it, *queue, ids, std::move(entities), day);
            if (it->item != InvalidId) dsh_items.insert(it->item);
            if (finished) it = c.active.erase(it);
            else ++it;
        }
        for (auto it = c.unconfirmed.begin(); it != c.unconfirmed.end();) {
            if (it->item != InvalidId) dsh_items.insert(it->item);
            if (!it->Recoverable() || it->last_recovery_day == day) { ++it; continue; }
            const bool read = it->FinalProgress() || std::ranges::find(ids, it->item) != ids.end();
            auto entities = read ? ReadEntities(binding.image, *p, it->type, it->key, it->zone,it->deposit) : EntityReading{};
            if (Recover(binding, *p, c, *it, *queue, ids, std::move(entities), day)) it = c.unconfirmed.erase(it);
            else ++it;
        }
        if (!claiming && (new_day || !c.observed)) ObserveNative(binding, *p, c, *queue, dsh_items);
        const bool idle = queue->empty();
        if (idle && c.idle != true && Mode(binding, c) == "manual_hold" && c.pending.empty() && c.active.empty())
            Event(binding, "construction_queue_idle", id, {{"queue_id", p->queue_id}});
        c.idle = idle;
    }
    return DrainEvents(binding, date);
}

std::uint64_t Revision() {
    const std::lock_guard lock(control_mutex);
    return registry.observed ? registry.observed->revision : 0;
}
} // namespace ai_player::construction
