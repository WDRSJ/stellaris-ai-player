#pragma once

#include "core/game_profile.hpp"
#include <cstdint>
#include <span>
#include <string_view>

namespace ai_player::peer_compatibility {

// These are expected values, never defaults for a newly observed peer.
inline constexpr std::string_view kPluginVersion = "1.6.1";
inline constexpr std::string_view kCapabilityVersion = "M5-route-b-1";
inline constexpr std::uint32_t kExeTimestamp = sdk::kExeTimestamp;
inline constexpr std::uint32_t kProtocolVersion = 1;

enum class Role { unknown, host, client };
enum class Evidence { unknown, no, yes };
using Machine = std::uint32_t;

struct Peer {
    Machine machine{};
    Role role{};
    std::uint64_t epoch{};
    std::string_view plugin_version;
    std::string_view capability_version;
    std::uint32_t exe_timestamp{};
    std::uint32_t protocol_version{};
    Evidence loaded{};
    Evidence connected{};
    Evidence out_of_sync{};
    Evidence decision_service{};
};

// Offline evaluator. A future native observer must supply an authoritative
// roster independently of any peer replies. Epoch changes invalidate all
// replies and grants after a reload, migration or membership change.
struct Snapshot {
    Evidence roster_complete{};
    std::uint64_t epoch{};
    Machine local{};
    Machine host{};
    std::span<const Machine> members;
    std::span<const Peer> peers;
    std::uint32_t target_country{};
    Evidence ai_only{};
    struct Grant {
        Machine host{};
        std::uint64_t epoch{};
        std::uint32_t country{};
        Evidence authorized{};
    } grant;
};

struct Verdict {
    bool compatible{};
    bool host_authorized{};
    std::string_view reason{"peer_roster_unverified"};
    // M5 has no authenticated online source, verified command broadcast or
    // replicated suppression state. No input, even a matching sample, can
    // enable command execution.
    static constexpr bool write_allowed = false;
};

[[nodiscard]] inline constexpr Verdict Evaluate(const Snapshot& snapshot = {}) noexcept {
    constexpr auto yes = Evidence::yes;
    constexpr auto no = Evidence::no;
    const auto reject = [](std::string_view why) { return Verdict{false, false, why}; };
    if (snapshot.roster_complete != yes || !snapshot.epoch || snapshot.members.size() < 2)
        return {};
    if (snapshot.members.size() != snapshot.peers.size())
        return reject("peer_count_mismatch");

    bool saw_host = false;
    bool saw_local = false;
    for (std::size_t i = 0; i < snapshot.members.size(); ++i) {
        const auto machine = snapshot.members[i];
        if (!machine || machine == UINT32_MAX) return reject("peer_identity_invalid");
        for (auto previous : snapshot.members.first(i))
            if (machine == previous) return reject("peer_roster_duplicate");
        const Peer* peer = nullptr;
        for (const auto& candidate : snapshot.peers) {
            if (candidate.machine != machine) continue;
            if (peer) return reject("peer_reply_duplicate");
            peer = &candidate;
        }
        if (!peer) return reject("peer_missing");
        if (peer->epoch != snapshot.epoch) return reject("peer_epoch_mismatch");
        if (peer->connected != yes) return reject("peer_connection_unverified");
        if (peer->out_of_sync != no) return reject("peer_sync_unverified");
        if (peer->loaded != yes) return reject("peer_plugin_unverified");
        if (peer->plugin_version != kPluginVersion) return reject("peer_plugin_mismatch");
        if (peer->exe_timestamp != kExeTimestamp) return reject("peer_game_mismatch");
        if (peer->protocol_version != kProtocolVersion) return reject("peer_protocol_mismatch");
        if (peer->capability_version != kCapabilityVersion) return reject("peer_capability_mismatch");
        const bool host = machine == snapshot.host;
        if (peer->role != (host ? Role::host : Role::client)) return reject("peer_role_mismatch");
        if (peer->decision_service != (host ? yes : no)) return reject("peer_service_mismatch");
        saw_host |= host;
        saw_local |= machine == snapshot.local;
    }
    if (!saw_host || !saw_local) return reject("peer_role_unverified");
    if (snapshot.local != snapshot.host) return {true, false, "host_required"};
    if (snapshot.ai_only != yes || snapshot.target_country == UINT32_MAX || !snapshot.target_country)
        return {true, false, "ai_ownership_unverified"};
    const auto& grant = snapshot.grant;
    if (grant.authorized != yes || grant.host != snapshot.host || grant.epoch != snapshot.epoch
        || grant.country != snapshot.target_country)
        return {true, false, "host_grant_unverified"};
    return {true, true, "lockstep_unverified"};
}

} // namespace ai_player::peer_compatibility
