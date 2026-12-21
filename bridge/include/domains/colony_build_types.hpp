#pragma once
#include "sdk/access.hpp"
#include <string_view>
#include <cstdint>

namespace ai_player::construction {
// CBuildingType::CanDemolish is separate from the command's id-membership
// check. The button calls it with the current colony (16AB5B0). This includes
// the script block at +4C8 as well as the static can_demolish flag.
inline int CanDemolish(std::uintptr_t b,std::uintptr_t definition,std::uintptr_t colony)noexcept{
    if(!definition||!colony||engine::Pointer(b+0x4a7a80)!=0x57565510245c8948ULL||
       engine::Pointer(b+0x4a7aab)!=0xc000001a7881b60fULL||engine::Pointer(b+0x16ab5b0)!=0x3202ebfedfc4cbe8ULL)return -1;
    __try{return reinterpret_cast<bool(*)(std::uintptr_t,std::uintptr_t)>(b+0x4a7a80)(definition,colony)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
// 4.6.2 owned-building variants. Both use exactly 0x20 bytes. Their
// externally owned counterparts carry another payer and cannot stand in.
constexpr auto BlockerTable=sdk::vt::CBuildableClearDepositBlocker;
constexpr char BlockerAction[]="clear_deposit_blocker";
inline bool BlockerProfile(std::uintptr_t base) noexcept {
    // The 4.6.2 deleting destructor uses 0x18 bytes. Slots 9–11 are native
    // cost, speed and duration. Slot 16 is the clear-deposit buildable token.
    const auto table=base+BlockerTable;
    return base && engine::Pointer(table)==base+0x16d680 &&
        engine::Pointer(table+9*8)==base+0xbd3a90 &&
        engine::Pointer(table+10*8)==base+0xbd3be0 &&
        engine::Pointer(table+11*8)==base+0xbd3cc0 &&
        engine::Pointer(table+16*8)==base+0x787660;
}
constexpr std::uintptr_t ReplaceBuilding=0x2585db0; // token 3E3E, BD6D40
constexpr std::uintptr_t RepairBuilding=0x2585c50; // token 3E3C, BD6040
constexpr bool EditsBuilding(std::string_view type){
    return type=="upgrade_building"||type=="replace_building"||type=="repair_building";
}
constexpr std::string_view BuildingAction(std::uintptr_t rva){
    if(rva==sdk::vt::CBuildableUpgradeBuilding)return "upgrade_building";
    if(rva==ReplaceBuilding)return "replace_building";
    if(rva==RepairBuilding)return "repair_building";
    return {};
}
constexpr std::uintptr_t BuildingTable(std::string_view type){
    if(type=="upgrade_building")return sdk::vt::CBuildableUpgradeBuilding;
    if(type=="replace_building")return ReplaceBuilding;
    if(type=="repair_building")return RepairBuilding;
    if(type=="building")return sdk::vt::CBuildableBuilding;
    return 0;
}
}
