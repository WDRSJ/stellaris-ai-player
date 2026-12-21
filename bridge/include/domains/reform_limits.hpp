#pragma once
#include <cstddef>

namespace ai_player::reform_limits {
// The immutable receipt includes decoded arguments, before/after witnesses
// and the small transport envelope. Only receipts are segmented.
inline constexpr std::size_t DraftBytes=64*1024;
inline constexpr std::size_t WireBytes=256*1024;
inline constexpr std::size_t EvidenceBytes=WireBytes-DraftBytes-16*1024;
}
