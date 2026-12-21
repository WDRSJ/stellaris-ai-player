#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <deque>

namespace ai_player {

class StateJournal {
public:
    void Record(nlohmann::json snapshot, bool new_scope);
    nlohmann::json Changes(std::uint64_t after) const;
    std::uint64_t Revision() const { return revision_; }

private:
    std::uint64_t revision_{};
    std::uint64_t scope_start_{};
    nlohmann::json snapshot_;
    std::deque<nlohmann::json> entries_;
};

}
