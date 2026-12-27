#pragma once
#include "domains/fleet_native.hpp"
#include <nlohmann/json.hpp>

namespace ai_player::war_actions {
using Id=std::uint32_t;
using Address=std::uintptr_t;
using Json=nlohmann::json;
bool Available(Address base) noexcept;
bool PeaceAvailable(Address base) noexcept;
std::string PeaceTerms(Address base,Address action,Id viewer);
inline constexpr std::string_view DefenderAction="set_defender_war_goal";
bool DefenderProfile(Address base) noexcept;
bool PrepareDefender(Address base,Id country,const Json& params,Address& command);
bool DecodeDefender(Address base,Address command,Id country,Json& params);
bool CaptureDefender(Address base,Id country,const Json& params,Json& before);
bool DefenderResult(Address base,Id country,const Json& params,const Json& before,Json& effect);
Json DefenderPage(Address base,Address state,Id country,Id target,Id offset,Id limit,Id war);
std::string SetDefender(Address base,Address state,Id country,const Json& params,Json& data);
bool DeclarationResult(Address base,Id country,const Json& p,const Json& before,Json& data);
void BeginInvitation(Address base,Id country,const Json& params,Json& before);
bool ObserveInvitation(Address base,Id country,const Json& params,Json& before,Json& data);
bool RefreshInvitation(Address base,Id country,const Json& params,const Json& receipt,Json& data);
inline constexpr Id MaxInvited=100;
bool DecodeInvited(Address base,Id country,Address action,Json& params);
Json Invitations(Address base,Address state,Id country,Id target,Id offset,Id limit,const Json& params);
inline constexpr std::string_view ProxyAction="action_start_proxy_war";
inline constexpr Id MaxProxyAttackers=32;
bool ProxyProfile(Address base) noexcept;
bool PrepareProxy(Address base,Id country,const Json& params,Address& command);
bool DecodeProxy(Address base,Address command,Id country,Json& params);
bool CaptureProxy(Address base,Id country,const Json& params,Json& before);
bool ProxyResult(Address base,Id country,const Json& params,const Json& before,Json& effect);
Json ProxyPage(Address base,Address state,Id country,Id target,Id offset,Id limit,Id attacker);
std::string ProxyDraft(Address base,Address state,Id country,const Json& params,bool submit,Json& data);
Json Options(Address base,Address state,Id country,Id target,Id offset,Id limit,Id war);
fleet_native::Result Execute(Address base,Address state,Id country,Id target,
                             std::string_view cb,std::string_view goal,Id war,std::string_view terms,
                             const char** diagnostic=nullptr,const Json* params=nullptr,Json* evidence=nullptr);
}
