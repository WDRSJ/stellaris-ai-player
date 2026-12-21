#pragma once

#include <array>
#include <algorithm>
#include <cstdint>
#include <optional>
#include <span>
#include <nlohmann/json.hpp>

namespace ai_player::fleet_merge {
using Id = std::uint32_t;
using Json = nlohmann::json;

struct Selection {
    std::array<Id, 32> fleets{};
    unsigned count{};
    bool cancel{};

    std::span<const Id> ids() const { return {fleets.data(), count}; }
    bool add(Id id) {
        if (id == UINT32_MAX) return false;
        if (std::ranges::find(ids(), id) != ids().end()) return true;
        if (count == fleets.size()) return false;
        fleets[count++] = id;
        return true;
    }

    Json payload() const {
        Json p = {{"action","merge"},{"fleet_id",fleets[0]}};
        if (count == 2 && !cancel) p["other_fleet_id"] = fleets[1];
        else {
            auto& ids = p["fleet_ids"] = Json::array();
            for (const auto id : this->ids()) ids.push_back(id);
            p["cancel_orders"] = cancel;
        }
        return p;
    }
};

inline std::optional<Selection> Parse(const Json& p) {
    const auto ref = [](const Json& v) -> Id {
        if (!v.is_number_integer() || v < 0 || v >= UINT32_MAX) return UINT32_MAX;
        return v.get<Id>();
    };
    if (!p.contains("fleet_id") || p.contains("fleet_ids") == p.contains("other_fleet_id") ||
        (p.contains("cancel_orders") && !p.at("cancel_orders").is_boolean())) return {};
    const auto primary = ref(p.at("fleet_id"));
    Selection result;
    result.cancel = p.value("cancel_orders", false);
    if (p.contains("fleet_ids")) {
        const auto& ids = p.at("fleet_ids");
        if (!ids.is_array() || ids.size() < 2 || ids.size() > result.fleets.size() ||
            ref(ids.front()) != primary) return {};
        for (const auto& value : ids) if (!result.add(ref(value))) return {};
    } else if (!result.add(primary) || !result.add(ref(p.at("other_fleet_id")))) return {};
    if (result.count < 2) return {};
    return result;
}
}
