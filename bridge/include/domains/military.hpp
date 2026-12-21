#pragma once

#include "domains/fleet_native.hpp"
#include "domains/fleet_merge.hpp"
#include "sdk/access.hpp"
#include <optional>
#include <cstdio>

namespace ai_player::military {
using Address = std::uintptr_t;
using Id = std::uint32_t;

// The native player command carries a signed count (token 0x0C) and
// a concrete design stage. The optional expectation is a local precondition.
enum class UpgradeMode {Idle,Append,Replace};
struct ActionOptions {
    Id amount{1},expected{UINT32_MAX},stage{UINT32_MAX};
    UpgradeMode upgrade{UpgradeMode::Idle};
    Id model{UINT32_MAX};
};
using TemplateEdit=ActionOptions;
struct Overview {
    std::vector<Id> fleets, ships, engaged, hostile_systems, threatened_owned_systems;
    bool combat_complete{}, intel_complete{};
};
std::optional<Overview> Observe(Address base, Id country);
bool Available(Address base, std::string_view action) noexcept;
nlohmann::json UpgradeSites(Address base,Id country,const nlohmann::json& params);
std::optional<bool> Legal(Address base, Address state, Id country, Id fleet,
                          std::string_view action, Id argument = UINT32_MAX,
                          nlohmann::json* diagnostic = nullptr, TemplateEdit edit = {}) noexcept;
fleet_native::Result Execute(Address base, Address state, Id country, Id fleet,
                             std::string_view action, Id argument = UINT32_MAX, TemplateEdit edit = {}) noexcept;
bool PreparePairedEdit(Address base, Id country, Id fleet, std::string_view action, Id design,
                       TemplateEdit edit, Address& command, nlohmann::json& nativeArgs);
std::optional<bool> LegalMerge(Address base, Address state, Id country, const fleet_merge::Selection&,
                               nlohmann::json* diagnostic = nullptr) noexcept;
fleet_native::Result ExecuteMerge(Address base, Address state, Id country, const fleet_merge::Selection&) noexcept;
bool PreparePairedMerge(Address base, Id country, const fleet_merge::Selection&, Address& command);
bool PreparePairedUpgrade(Address base,Id country,Id fleet,Id queue,UpgradeMode mode,Address& command);

// D7ABFD/D7BA19 bind CFleetCombatManager; E950DA/E950E6 serialize its
// combatants. F5CD97 tests this same count as part of emergency retreat.
inline std::optional<bool> InCombat(Address fleet) noexcept {
    constexpr auto opponents = 0x798 + sdk::ent::CFleetCombatManager::in_combat_with;
    Id count{};
    if (!fleet || !engine::Read(fleet+opponents+12,count) || count>65536 ||
        (count && !engine::Pointer(fleet+opponents))) return {};
    return count!=0;
}
// 4.6.2 D98E5A sets flag 5 separately from the reason (D98E63).
// F5D4CC passes reason zero for emergency FTL. Even active ships can
// retain that enum while in normal space. D98FA7 installs the schedule.
struct Absence {
    Id type{}, hours{};
    bool active{};
    bool scheduled() const noexcept {return active && hours>0x029c55c0u && hours!=UINT32_MAX;}
    std::string date() const {
        if(!scheduled())return {};
        const auto days=(hours-0x029c55c0u)/24u;
        char result[32]{};
        std::snprintf(result,sizeof result,"%04u.%02u.%02u",days/360u,days%360u/30u+1u,days%30u+1u);
        return result;
    }
};
inline std::optional<Absence> ReadAbsence(Address fleet) noexcept {
    using namespace sdk::ent;
    Id flags{},again{};
    if(!fleet || !engine::Read(fleet+TFleetFlags::mia,flags))return {};
    Absence out{};
    out.active=(flags&0x20u)!=0;
    if(out.active && (!engine::Read(fleet+CFleet::mia_type,out.type) ||
       !engine::Read(fleet+CFleet::return_date,out.hours)))return {};
    if(!engine::Read(fleet+TFleetFlags::mia,again)||((flags^again)&0x20u))return {};
    return out;
}
// 4.6.2 B5EBB0 validates fleet support; D92960 can then silently
// ignore aggressive/evasive on particular classes. Validate both predicates
// before offering the change. Native side effects on auto movement are kept.
inline bool StanceTransition(Address fleet,Id next,Id& prior) noexcept {
    Id flags{};
    std::uint8_t shipClass{};
    return fleet&&next<=2&&engine::Read(fleet+0x1268,flags)&&(flags&0x200)&&
        engine::Read(fleet+0x1280,shipClass)&&
        (next!=1||!(flags&2))&&(next!=2||shipClass!=0)&&
        engine::Read(fleet+sdk::ent::CFleet::fleet_stance,prior)&&prior<=2&&prior!=next;
}
inline bool IsMilitary(Address fleet) noexcept {
    std::uint8_t cls{};
    return fleet && engine::Read(fleet+sdk::ent::CFleet::ship_class,cls) && (cls==0 || cls==11);
}
} // namespace ai_player::military
