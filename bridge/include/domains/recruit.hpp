#pragma once
#include <nlohmann/json.hpp>
#include <cstdint>

namespace ai_player::recruit {
nlohmann::json Options(std::uintptr_t base, std::uint32_t country, const nlohmann::json& params);
nlohmann::json MultiplayerOptions(std::uintptr_t base, std::uint32_t country, const nlohmann::json& params);
}
