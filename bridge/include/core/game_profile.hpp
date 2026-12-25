#pragma once

#include "sdk/stellaris_sdk.hpp"

// The protocol describes a reviewed native ABI. Launcher and peer IDs are
// maintained from this same SDK, independent of the active DLC and playset.
namespace ai_player::game_profile {
inline constexpr char kProfile[] = "4.6.2-6B12A621";
inline constexpr char kTimestampText[] = "0x6B12A621";
}
