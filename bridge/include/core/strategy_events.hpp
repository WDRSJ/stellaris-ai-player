#pragma once
#include <cstdint>
#include <nlohmann/json.hpp>

namespace ai_player::m56::strategy_events {
// legal is the size of the chooser's filtered index array, not the number
// of scripted entries. An exclusive match contributes at most one index.
inline constexpr bool defer(bool authorized,bool ordinary,int legal) noexcept {
    return authorized && ordinary && legal>1;
}
bool install(std::uintptr_t base) noexcept;
bool observe(std::uintptr_t base) noexcept;
void remove() noexcept;
nlohmann::json observations();
// Called once instead of a suppressed daily pass. A false result stops
// further orders. Never retry the whole native day on preflight failure.
bool held_daily(std::uintptr_t ai,std::uint32_t country,bool due) noexcept;
}
