#pragma once

#include <cstdint>
#include <set>
#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

namespace ai_player::diplomatic_inbox {
using Address = std::uintptr_t;
using Id = std::uint32_t;
using Json = nlohmann::json;

bool Available(Address base) noexcept;
Json Read(Address base, Id country_id);
// Receipt identities only. No command construction or response validation.
Json Attention(Address base,Id country_id,bool multiplayer);
std::string Respond(Address base, Id country_id, Id actor_id, std::string_view proposal_id, bool accept, Json& receipt);

// Owned by the observation context. Reset on any generation/binding change.
class Tracker {
    Id owner_{UINT32_MAX};
    std::set<std::uint64_t> seen_;
public:
    void Reset() { owner_ = UINT32_MAX; seen_.clear(); }
    void Sample(Address base, Id country_id, Json& events);
};
} // namespace ai_player::diplomatic_inbox
