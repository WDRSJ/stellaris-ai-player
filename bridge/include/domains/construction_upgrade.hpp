#pragma once
#include "domains/construction_native.hpp"
#include <algorithm>

namespace ai_player::construction {
// Both a retagged building and one-for-one replacement are possible. Require
// every other full building ID and every previous matching ID to survive.
inline std::optional<std::uint32_t> UpgradeResult(const BuildingSnapshot& before,
    const BuildingSnapshot& after, std::uint32_t old, std::string_view type="upgrade_building") {
    if(type=="repair_building"){
        // BD56EA removes bit 0 from this precise building. A same-key
        // replacement elsewhere, or simply leaving the queue, proves nothing.
        if(old==UINT32_MAX||!before.all_typed||!after.all_typed||!before.ruined.contains(old)||
           !after.intact.contains(old)||before.member_order!=after.member_order||before.matching_ids!=after.matching_ids||
           !std::ranges::binary_search(after.matching_ids,old))return {};
        return old;
    }
    if (old == UINT32_MAX || !before.all_typed || !after.all_typed ||
        before.ids.size() != after.ids.size() ||
        after.matching_ids.size() != before.matching_ids.size() + 1 ||
        !std::ranges::binary_search(before.ids, old) ||
        std::ranges::binary_search(before.matching_ids, old) ||
        !std::ranges::includes(after.matching_ids, before.matching_ids)) return {};
    const auto found = std::ranges::find_if(after.matching_ids, [&](auto id) {
        return !std::ranges::binary_search(before.matching_ids, id);
    });
    if (found == after.matching_ids.end() || *found == UINT32_MAX ||
        !std::ranges::binary_search(after.ids, *found)) return {};
    if(type=="replace_building"&&(before.index(old)==UINT32_MAX||before.index(old)!=after.index(*found)))return {};
    if (*found == old) return before.ids == after.ids ? std::optional(old) : std::nullopt;
    if (std::ranges::binary_search(before.ids, *found) ||
        std::ranges::binary_search(after.ids, old)) return {};
    for (auto id : before.ids)
        if (id != old && !std::ranges::binary_search(after.ids, id)) return {};
    return *found;
}
}
