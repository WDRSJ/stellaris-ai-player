#pragma once

#include "domains/fleet_native.hpp"
#include "domains/space.hpp"

namespace ai_player::outpost {

// All calls run on the existing session-checked main-thread fleet path. No
// pointers are retained across calls. A missing cost/deficit is null, not zero.
bool Available(std::uintptr_t base) noexcept;
// Only for the observer installer's second pass, before its capability is published.
bool Profile(std::uintptr_t base,std::uintptr_t own_execute_bytes) noexcept;
std::uint32_t PrimaryStar(std::uintptr_t base,std::uint32_t system_id) noexcept;
void Describe(std::uintptr_t base, const space::SystemSnapshot& target, nlohmann::json& row,
              std::uint32_t fleet_id = UINT32_MAX);
std::uint32_t Landed(std::uintptr_t base, const space::SystemSnapshot& target) noexcept;

// Called by fleet_native only after queue mode, controller, session, ownership
// and lock revalidation. Submitted must still be verified against native IDs.
fleet_native::Result Execute(std::uintptr_t base, std::uint32_t fleet_id,
                             std::uint32_t system_id, bool append) noexcept;

} // namespace ai_player::outpost
