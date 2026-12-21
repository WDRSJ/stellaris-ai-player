#include "core/state_journal.hpp"

#include <utility>

namespace ai_player {

void StateJournal::Record(nlohmann::json snapshot, bool new_scope) {
    using nlohmann::json;
    if (!new_scope && snapshot == snapshot_) return;
    if (new_scope) {
        entries_.clear();
        scope_start_ = revision_ + 1;
    }
    auto patch = json::diff(new_scope ? json(nullptr) : snapshot_, snapshot);
    entries_.push_back({{"revision", ++revision_}, {"patch", std::move(patch)}});
    if (entries_.size() > 64) entries_.pop_front();
    snapshot_ = std::move(snapshot);
}

nlohmann::json StateJournal::Changes(std::uint64_t after) const {
    using nlohmann::json;
    const auto first = entries_.empty() ? 0 : entries_.front().at("revision").get<std::uint64_t>();
    const bool lost_history = after > revision_ || after < scope_start_ || (first > 0 && after < first - 1);
    auto updates = json::array();
    if (!lost_history) {
        for (const auto& entry : entries_) {
            if (entry.at("revision").get<std::uint64_t>() > after) updates.push_back(entry);
        }
    }
    return {{"revision", revision_}, {"needs_full_snapshot", lost_history},
            {"updates", std::move(updates)}, {"snapshot", snapshot_}};
}

}
