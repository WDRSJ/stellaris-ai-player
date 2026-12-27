#pragma once
#include "domains/space.hpp"
#include <memory>
#include <vector>

namespace ai_player::fleet_move {
struct Entry;
using Watch=std::shared_ptr<Entry>;
bool Install(std::uintptr_t image) noexcept;
void Disable() noexcept;
Watch Bind(std::uintptr_t image,std::uint32_t country,std::uint32_t fleet,std::uint32_t target,std::uint32_t native,
           Point point={}) noexcept;
nlohmann::json Describe(const Watch& watch);
// A selected movement, automation or fleet task. Paid construction uses its own refund witness.
struct Removal {
    std::uintptr_t world{};
    std::uint32_t country=UINT32_MAX,fleet=UINT32_MAX,native=UINT32_MAX,target=UINT32_MAX,index=UINT32_MAX;
    std::int64_t x{},y{};
    std::uint32_t token{},taskTarget{UINT32_MAX},taskContext{UINT32_MAX},snareDesign{UINT32_MAX};
    std::uint16_t automation{};
    const char* task{};
    bool active{};
    std::vector<std::uint32_t> prior,tokens;
    Watch watch;
};
bool SelectRemoval(std::uintptr_t image,std::uint32_t country,std::uint32_t fleet,
    std::uint32_t native,Removal& before);
bool ConfirmRemoval(std::uintptr_t image,const Removal& before,nlohmann::json& result);
}
