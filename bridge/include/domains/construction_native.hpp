#pragma once

#include "domains/colony_resolver.hpp"
#include "domains/colony_build_types.hpp"
#include "domains/zone_order.hpp"
#include "domains/district_receipt.hpp"
#include "domains/district_replace.hpp"
#include "domains/space.hpp"

#include <nlohmann/json.hpp>

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

namespace ai_player::construction {

struct Buildable {
    std::uintptr_t vtable{}, definition{};
    std::uint32_t colony_id{}, zone_id{}, building_id{}, reserved{};
};
static_assert(sizeof(Buildable) == 0x20);

struct Prepared {
    std::string status, reason;
    Buildable value{};
    std::uint32_t zone_id{0xffffffffu}, definition_slot{UINT32_MAX};
    std::optional<std::uint32_t> zone_total;
    nlohmann::json cost_raw = nullptr;
    std::string key;
};

inline void DescribeShipPosition(std::uintptr_t base, const Planet& p, nlohmann::json& row) {
    using nlohmann::json;
    if (!p.ship) return;
    const auto pos = space::ReadShipPosition(base, p.ship);
    row["ship_id"] = p.carrier_id;
    row["fleet_id"] = pos.fleet_id == UINT32_MAX ? json(nullptr) : json(pos.fleet_id);
    row["system_id"] = pos.system_id == UINT32_MAX ? json(nullptr) : json(pos.system_id);
    row["in_ftl"] = pos.readable ? json(pos.in_ftl) : json(nullptr);
    row["is_moving"] = pos.readable ? json(pos.is_moving) : json(nullptr);
}

struct QueueItem {
    std::uint32_t item_id{}, zone_id{0xffffffffu}, colony_id{0xffffffffu}, paying_country_id{0xffffffffu};
    std::string type, key;
    std::optional<std::int64_t> progress, progress_needed;
    std::string_view readback_reason;
    std::uint32_t building_id{UINT32_MAX};
    std::uint32_t district_id{UINT32_MAX}, deposit_id{UINT32_MAX};
    std::string previous_district_key;
};

struct BuildingSnapshot {
    std::vector<std::uint32_t> ids;
    std::vector<std::uint32_t> matching_ids;
    bool all_typed{true};
    std::vector<std::uint32_t> untyped_ids;
    bool verified_null_zone_member{};
    std::uint32_t district_id{UINT32_MAX},slot_id{UINT32_MAX},slot_index{UINT32_MAX};
    std::vector<std::uint32_t> member_order;
    std::set<std::uint32_t> ruined;
    std::set<std::uint32_t> intact;
    std::uint32_t index(std::uint32_t id) const {
        for(std::uint32_t i=0;i<member_order.size();++i)if(member_order[i]==id)return i;
        return UINT32_MAX;
    }
};

std::optional<BuildingSnapshot> ReadBuildingSnapshot(std::uintptr_t base, const Planet& planet,
    std::string_view key, std::uint32_t zone_id);

std::optional<Planet> OwnedPlanet(std::uintptr_t base, std::uint32_t country_id, std::uint32_t planet_id);
struct OptionFilters {
    std::string type, key;
    std::optional<std::uint32_t> zone;
    bool buildable_only{true}, include_queued{}, include_built{true}, detail{};
    // pending claims and ambiguous submissions may not have a readable native item yet
    using Identity = std::tuple<std::string, std::string, std::uint32_t>;
    std::set<Identity> reserved;
    std::optional<std::uint32_t> building;
    std::set<std::uint32_t> reserved_buildings;
    std::optional<std::uint32_t> deposit;
    std::set<std::uint32_t> reserved_blockers;
    bool site_page{};
};
nlohmann::json Options(std::uintptr_t base, const Planet& planet, std::uint32_t offset, std::uint32_t limit,
    const OptionFilters& filter = {});
Prepared Prepare(std::uintptr_t base, const Planet& planet, std::string_view type, std::string_view key,
    std::optional<std::uint32_t> zone_id, bool force = true, std::uint32_t definition_slot = UINT32_MAX,
    std::uint32_t upgrade = UINT32_MAX, std::uint32_t deposit = UINT32_MAX);
std::optional<bool> ReadBlocker(std::uintptr_t base, const Planet& planet, std::uint32_t deposit);
nlohmann::json PlanetFeatures(std::uintptr_t base,const Planet& planet,std::uint32_t offset,std::uint32_t limit,
                             std::uint32_t deposit=UINT32_MAX,std::uint32_t modifierOffset=0);
nlohmann::json SlotPage(std::uintptr_t base,const Planet& planet,std::uint32_t district,std::uint32_t slot,
                        std::uint32_t offset,std::uint32_t limit);
nlohmann::json QueuePage(std::uintptr_t base,const Planet& planet,std::uint32_t item,
                         std::uint32_t offset,std::uint32_t limit);
std::optional<std::vector<QueueItem>> ReadQueue(std::uintptr_t base, const Planet& planet);
std::optional<std::vector<std::uint32_t>> ReadQueueIds(std::uintptr_t base, const Planet& planet);
std::optional<std::uint32_t> BuiltCount(std::uintptr_t base, const Planet& planet, std::string_view type,
    std::string_view key, std::optional<std::uint32_t> zone_id);

} // namespace ai_player::construction
