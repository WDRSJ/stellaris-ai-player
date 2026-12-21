#pragma once
#include <nlohmann/json.hpp>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ai_player::leader_orders {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;

// Dedicated command slots in the same order as the paired hook table.
// All commands carry commit:true. Preserve the complete uint32 leader ID.
// Dismiss takes leader_id. Pick adds trait_key. Auto takes autopick instead.
// ChangeTask takes leader_id and one CommunityTasks key without moving posts.
enum ActionIndex : unsigned { Dismiss, Pick, Auto, ChangeTask };
inline constexpr std::array Actions{"dismiss_leader","choose_leader_trait",
    "set_autopick_leader_traits","change_envoy_task"};
inline constexpr std::array CommunityTasks{"galactic_community","strengthen_imperial_authority",
    "undermine_imperial_authority"};
// assign_envoy takes leader_id, task, replace_leader_id iff occupied.
// A spy_network uses target_country_id. A patron_attunement uses
// patron_relation_id and slot_index. federation and CommunityTasks are local
// representations without a foreign target. recall_envoy takes leader_id.
inline constexpr std::array SharedAssignments{"assign_envoy","recall_envoy"};
// Fleet posts share the same native command. Use leader_id and fleet_id.
// A transfer adds previous_fleet_id. A replacement adds replace_leader_id.
// Vacating a fleet names its current leader and accepts neither extra field.
inline constexpr std::array FleetAssignments{"assign_fleet_leader","unassign_fleet_leader"};
inline constexpr std::array AssignmentTasks{CommunityTasks[0],"federation",CommunityTasks[1],
    CommunityTasks[2],"spy_network","patron_attunement"};
std::optional<unsigned> Kind(std::string_view action) noexcept;
bool Recruitment(Ptr base,Ptr country,std::vector<Id>& pool);
bool Profile(Ptr base,unsigned index) noexcept;
// These share CAssignLeaderCommand with conventional posts. Route before
// testing for a non-null target or reset_cooldown, both absent on recall.
bool EnvoyAction(std::string_view action) noexcept;
bool EnvoyProfile(Ptr base) noexcept;
bool SpyAssignments(Ptr base,Id actor,Id target,J& page);
bool EnvoyPayload(Ptr command) noexcept;
bool FleetAction(std::string_view action) noexcept;
bool FleetProfile(Ptr base) noexcept;
bool FleetPayload(Ptr base,Ptr command,Id country) noexcept;
bool Prepare(Ptr base,Id actor,const J& request,Ptr& command);
bool Decode(Ptr base,Ptr command,Id actor,J& request);
bool Capture(Ptr base,Id actor,const J& request,J& before);
bool Result(Ptr base,Id actor,const J& request,const J& before,J& effect);
std::string Execute(Ptr base,Id actor,const J& request,J& data,const std::function<bool()>& live);
} // namespace ai_player::leader_orders
