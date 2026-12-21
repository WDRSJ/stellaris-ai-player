#pragma once

#include "domains/charge_readback.hpp"
#include <cstdint>
#include <functional>
#include <optional>
#include <nlohmann/json.hpp>

namespace ai_player::relics {
struct Witness {
    std::uintptr_t world{}, owner{}, definition{}, previous{};
    charge::Snapshot funds;
    nlohmann::json quote;
    std::optional<std::int32_t> cooldown;
};
bool Profile(std::uintptr_t image) noexcept;
bool ReadArgument(const nlohmann::json& parameters, const std::string& key, const nlohmann::json& value);
nlohmann::json Read(std::uintptr_t image, std::uint32_t country, const nlohmann::json& parameters,
    std::uint32_t offset, std::uint32_t limit, bool singlePlayer, bool pairedAvailable=false);
bool PreparePaired(std::uintptr_t image, std::uint32_t country, const nlohmann::json& parameters,
    std::uintptr_t& command, nlohmann::json& failure);
bool DecodePaired(std::uintptr_t image, std::uint32_t country, std::uintptr_t command, nlohmann::json& parameters);
bool Capture(std::uintptr_t image, std::uint32_t country, const nlohmann::json& parameters, Witness& before);
bool Receipt(std::uintptr_t image, std::uint32_t country, std::uintptr_t command,
    const Witness& before, nlohmann::json& effect);
nlohmann::json Activate(std::uintptr_t image, std::uint32_t country, const nlohmann::json& parameters,
    const std::function<bool()>& stillAuthorized);
}
