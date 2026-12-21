#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <string_view>

namespace ai_player {

nlohmann::json ColonyGovernor(std::uintptr_t base,std::uint32_t country_id,std::uint32_t id);

nlohmann::json QueryGovernment(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id,
    std::string_view method, std::uint32_t offset, std::uint32_t limit, const nlohmann::json& params = nlohmann::json::object());
nlohmann::json ExecuteGovernmentReform(std::uintptr_t base,std::uint32_t country_id,
    const nlohmann::json& params,const std::function<bool()>& live);

void DescribePairedChoices(std::uintptr_t base,std::uintptr_t country,std::uint32_t country_id,
    std::string_view method,std::uint32_t offset,std::uint32_t limit,nlohmann::json& page,const nlohmann::json& params = nlohmann::json::object());

} // namespace ai_player
