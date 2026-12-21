#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>

namespace ai_player {

nlohmann::json ReadEmpireSummary(std::uintptr_t country);
nlohmann::json ReadNavalCapacity(std::uintptr_t image,std::uintptr_t country,std::uint32_t id);
nlohmann::json ReadPlayerOverview(std::uintptr_t image,std::uintptr_t country,std::uint32_t id,bool outliner);

}
