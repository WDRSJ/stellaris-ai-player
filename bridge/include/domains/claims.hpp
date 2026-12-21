#pragma once
#include <cstdint>
#include <string>
#include <nlohmann/json.hpp>

namespace ai_player::claims {
// Read the local country's own stake in an already visible system.
bool OwnCount(std::uintptr_t base,std::uint32_t country,std::uint32_t system,std::int32_t& count) noexcept;
bool Available(std::uintptr_t base) noexcept;
bool Available(std::uintptr_t base,bool remove) noexcept;
// Game thread only. The caller owns binding and domain authorization.
// One native claim per command. A quote does not reserve its price.
std::string Run(std::uintptr_t base,std::uintptr_t state,std::uint32_t country,
                std::uint32_t system,bool remove,bool submit,nlohmann::json& receipt);
} // namespace ai_player::claims
