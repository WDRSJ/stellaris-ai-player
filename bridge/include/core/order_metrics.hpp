#pragma once

#include <nlohmann/json.hpp>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>

namespace ai_player::order_metrics {
namespace detail {
struct Totals {
    std::uint64_t submitted{}, completed{}, interrupted{}, cancelled{}, outcome_unknown{};

    nlohmann::json Describe() const {
        using Json = nlohmann::json;
        return {{"submitted",submitted},{"completed",completed},{"interrupted",interrupted},
            {"cancelled",cancelled},{"outcome_unknown",outcome_unknown},
            {"completion_rate",submitted ? Json(static_cast<double>(completed) / static_cast<double>(submitted)) : Json(nullptr)}};
    }
};

struct Ledger {
    std::mutex lock;
    std::string session;
    std::atomic<std::uint64_t> active{};
    std::uint64_t epoch{};
    Totals process, game;
};

inline Ledger ledger;
} // namespace detail

// Session IDs include generation. Changing the observed empire or returning
// control to native AI is not a new game. Keep the last epoch across short
// periods with no binding, but do not present it as a currently active game.
inline void Bind(std::string_view session_id) {
    auto& book = detail::ledger;
    std::lock_guard guard(book.lock);
    if (session_id.empty()) {
        book.active.store(0);
        return;
    }
    if (book.session != session_id) {
        book.session.assign(session_id);
        book.game = {};
        ++book.epoch;
    }
    book.active.store(book.epoch);
}

// One stamp on the authoritative logical order, never on a copied JSON
// receipt. Call only on the order owner's thread or under its controller
// lock. Movement between fleet and planet watches preserves the stamp.
struct Stamp {
    void Submitted() {
        if (closed || submitted) return;
        Add(&detail::Totals::submitted);
        submitted = true;
    }

    // A cumulative incident count. A later positive native readback may
    // confirm submission and completion without erasing this observation.
    void Uncertain() {
        if (closed || uncertain) return;
        Add(&detail::Totals::outcome_unknown);
        uncertain = true;
    }

    void Finish(std::string_view status) {
        if (closed) return;
        if (status == "outcome_unknown") Uncertain();
        // A deferred survey may already be complete before we ever send it.
        // Never credit a preflight rejection, autonomous action or unverified
        // submission as our own completed order.
        if (submitted) {
            if (status == "completed") Add(&detail::Totals::completed);
            else if (status == "interrupted" || status == "failed") Add(&detail::Totals::interrupted);
            else if (status == "cancelled") Add(&detail::Totals::cancelled);
        }
        closed = true;
    }

private:
    std::uint64_t epoch{detail::ledger.active.load()};
    bool submitted{}, uncertain{}, closed{};

    void Add(std::uint64_t detail::Totals::* counter) const {
        auto& book = detail::ledger;
        std::lock_guard guard(book.lock);
        ++(book.process.*counter);
        if (epoch && epoch == book.epoch) ++(book.game.*counter);
    }
};

inline nlohmann::json Snapshot() {
    using Json = nlohmann::json;
    auto& book = detail::ledger;
    detail::Totals process, game;
    std::string session;
    {
        std::lock_guard guard(book.lock);
        process = book.process;
        game = book.game;
        if (book.active.load()) session = book.session;
    }
    return {{"session_id",session.empty() ? Json(nullptr) : Json(session)},
        {"process",process.Describe()},{"session",session.empty() ? Json(nullptr) : game.Describe()}};
}
} // namespace ai_player::order_metrics
