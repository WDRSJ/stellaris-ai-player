#pragma once
#include <cstddef>

// Used on both sides of the transport, including the standalone relay which
// does not link the game SDK. Sizes refer to compact UTF-8 JSON.
namespace ai_player::diplomatic_terms {
inline constexpr std::size_t MaxPairedDraftBytes=65536;
// An event may contain the original request, its native proposal and a later
// observation. ASCII escaping may triple the size of UTF-8 scalar values.
inline constexpr std::size_t MaxWireBytes=12*MaxPairedDraftBytes;
} // namespace ai_player::diplomatic_terms
