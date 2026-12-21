#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ai_player::construction {

// planet_id is the tool-facing target. A colony ship keeps its native carrier
// ID unless two owned carriers share it. Exactly one of planet and ship is set.
struct Planet {
    std::uint32_t country_id{UINT32_MAX}, planet_id{UINT32_MAX}, colony_id{UINT32_MAX}, queue_id{UINT32_MAX};
    std::uintptr_t country{}, planet{}, colony{}, queue{};
    std::uintptr_t ship{}, carrier{}; // carrier is the common CColonyCarrier subobject
    std::uint32_t carrier_id{UINT32_MAX};
    std::uint8_t carrier_type{0xff};
    std::string queue_reason;
    std::uint32_t owned_slot{UINT32_MAX};
};

struct ColonyEntry {
    Planet target;
    std::string reason;
};

// Valid for one engine sample only. CZone's occupancy is independent of
// whether CBuilding references and their individual definitions are readable.
struct ActiveZone {
    std::uint32_t id{}, district_id{}, slot_id{}, slot_index{}, buildings{};
    std::uintptr_t object{}, district{};
};

std::optional<std::vector<ActiveZone>> ActiveZones(std::uintptr_t image, const Planet& p,
    std::optional<std::uint32_t> wanted = {}, bool* complete = nullptr);

inline std::string_view QueueStatus(const Planet& p) noexcept {
    if (p.queue) return "available";
    return p.queue_reason == "carrier_build_queue_missing" ? "no_construction_queue" : "queue_resolution_failed";
}

struct ColonyList {
    bool readable{};
    std::string reason;
    std::vector<ColonyEntry> entries; // one per source slot, including unreadable references
};

ColonyList OwnedColonies(std::uintptr_t image, std::uint32_t country_id);
ColonyEntry ResolvePlanet(std::uintptr_t image, std::uint32_t country_id, std::uint32_t planet_id);
ColonyEntry ResolveColony(std::uintptr_t image, std::uint32_t country_id, std::uint32_t colony_id);

// Validate an already-selected full colony ID for a write. The cached slot is
// only a hint. The live ownership array and the typed carrier are both checked.
ColonyEntry RevalidateColony(std::uintptr_t image, std::uint32_t country_id, std::uint32_t colony_id,
    std::uint32_t owned_slot);

} // namespace ai_player::construction
