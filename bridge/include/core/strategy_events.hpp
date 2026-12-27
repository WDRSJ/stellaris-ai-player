#pragma once
#include "domains/event_options.hpp"
#include <cstdint>
#include <nlohmann/json.hpp>

namespace ai_player::m56::strategy_events {
// Count only the chooser's filtered indices. Dialogs need an available
// closing option. A sole fresh outcome and automatic events stay native.
inline constexpr bool defer(bool authorized,bool ordinary,unsigned outcomes,unsigned dialogs=0,bool continuing=false) noexcept {
    return authorized && ordinary && event_options::Conversation{true,continuing}.pending(outcomes,dialogs);
}
bool install(std::uintptr_t base) noexcept;
bool observe(std::uintptr_t base) noexcept;
void remove() noexcept;
nlohmann::json observations();
// Called once instead of a suppressed daily pass. A false result stops
// further orders. Never retry the whole native day on preflight failure.
bool held_daily(std::uintptr_t ai,std::uint32_t country,bool due) noexcept;
}
