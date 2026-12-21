#pragma once
#include "domains/space.hpp"
#include <memory>
#include <vector>

namespace ai_player::fleet_move {
struct Entry;
using Watch=std::shared_ptr<Entry>;
bool Install(std::uintptr_t image) noexcept;
void Disable() noexcept;
Watch Bind(std::uintptr_t image,std::uint32_t country,std::uint32_t fleet,std::uint32_t target,std::uint32_t native) noexcept;
nlohmann::json Describe(const Watch& watch);
// One selected CMoveToSystemPointFleetOrder in the owned native queue.
struct Removal {
    std::uintptr_t world{};
    std::uint32_t country=UINT32_MAX,fleet=UINT32_MAX,native=UINT32_MAX,target=UINT32_MAX,index=UINT32_MAX;
    std::int64_t x{},y{};
    bool active{};
    std::vector<std::uint32_t> prior,tokens;
    Watch watch;
};
bool SelectRemoval(std::uintptr_t image,std::uint32_t country,std::uint32_t fleet,
    std::uint32_t native,Removal& before);
bool ConfirmRemoval(std::uintptr_t image,const Removal& before,nlohmann::json& result);
}
