#pragma once
#include <nlohmann/json.hpp>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

namespace ai_player::spy_orders {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;

enum ActionIndex : unsigned { Start, Cancel, Auto };
inline constexpr std::array Actions{"start_spy_operation","cancel_spy_operation","set_spy_operation_auto_accept"};
inline constexpr Id MaxAssets=256;
std::optional<unsigned> Kind(std::string_view action) noexcept;
bool Profile(Ptr base,unsigned index) noexcept;
J Options(Ptr base,Id actor,const J& args);
// Only for an asset already listed on the actor's own network.
void AssetType(Ptr base,Ptr type,J& row);
void Controls(Ptr base,Id actor,Id network,Id operation,J& row);
bool Prepare(Ptr base,Id actor,const J& request,Ptr& command);
bool Decode(Ptr base,Ptr command,Id actor,J& request);
bool Capture(Ptr base,Id actor,const J& request,J& before);
bool Result(Ptr base,Id actor,const J& request,const J& before,J& effect);
std::string Execute(Ptr base,Id actor,const J& request,J& data,const std::function<bool()>& live);
} // namespace ai_player::spy_orders
