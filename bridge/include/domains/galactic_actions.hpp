#pragma once
#include <array>
#include <string_view>

namespace ai_player::galactic_orders {
// Position is shared with the native command table and the two-client
// capability prefix. Keep existing entries in place when adding commands.
inline constexpr std::array Actions{
    "propose_resolution",
    "support_proposed_resolution",
    "oppose_proposed_resolution",
    "remove_support_for_proposed_resolution",
    "withdraw_proposed_resolution",
    "propose_emergency_measure",
    "veto_resolution",
    "freeze_proposed_resolution",
    "end_senate_session",
    "join_community",
    "leave_community",
    "borrow_diplo_weight_for_resolution",
    "set_galactic_focus"
};
constexpr bool Recognized(std::string_view name) noexcept {
    for(const auto* action:Actions)if(name==action)return true;
    return false;
}
} // namespace ai_player::galactic_orders
