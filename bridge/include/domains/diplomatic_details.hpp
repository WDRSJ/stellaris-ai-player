#pragma once
#include <cstdint>
#include <nlohmann/json.hpp>

namespace ai_player::diplomatic_details {
nlohmann::json Read(std::uintptr_t base,std::uintptr_t actor,std::uint32_t country,const nlohmann::json& args);
}
