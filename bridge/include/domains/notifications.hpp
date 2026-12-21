#pragma once
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <nlohmann/json.hpp>

namespace ai_player::notifications {
using Json=nlohmann::json;
using Address=std::uintptr_t;
using Id=std::uint32_t;

// Game-thread only. The caller verifies the live SP or paired grant first.
// Only the explicit read path renders text. Never click or acknowledge a UI
// element, switch a player context, or use the local human's banner state.
Json Read(Address image,Id country,bool multiplayer,const Json& args);

class Tracker {
    struct Previous {
        std::map<std::string,Json> rows;
        std::string state;
        std::uint64_t sampled{};
        bool initialized{};
    };
    Id country_{UINT32_MAX},hours_{};
    Address game_{},actor_{};
    bool paired_{};
    std::uint64_t sampled_{};
    unsigned next_{};
    std::map<std::string,Previous> previous_;
    // Changes only. The caller's stream keeps its own acknowledgement cursor.
    // Never retain pointers, localized descriptions or interaction payloads.
    std::deque<Json> pending_;
public:
    void Reset() noexcept;
    // Adds compact changes to the caller's stream. The stream owns cursor
    // delivery and acknowledgement. A failed scan never closes a prior item.
    void Sample(Address image,Id country,bool multiplayer,Json& events) noexcept;
};
}
