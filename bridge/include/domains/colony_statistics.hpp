#pragma once
#include "domains/colony_resolver.hpp"
#include <nlohmann/json.hpp>

namespace ai_player::colony_statistics {
void Describe(std::uintptr_t base,const construction::Planet& colony,bool detail,nlohmann::json& row);
nlohmann::json Demographics(std::uintptr_t base,const construction::Planet& colony,bool current,
                            std::uint32_t species,std::uint32_t offset,std::uint32_t limit);
}
