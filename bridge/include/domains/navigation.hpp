#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <nlohmann/json.hpp>

namespace ai_player::navigation {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using Json=nlohmann::json;

inline bool IsAction(std::string_view action) noexcept {
    return action=="orbit_planet"||action=="use_bypass"||action=="explore_bypass";
}
Json Bypasses(Ptr image,Id country,Id system);
Json RouteEndpoint(Ptr image,Id country,Id system,Id bypassId);
Ptr KnownBypassObject(Ptr image,Id country,Id bypassId);
bool InstallReadback(Ptr image) noexcept;
void RemoveReadback() noexcept;

struct Trace {
    Ptr world{},fleetObject{},subjectObject{},destinationObject{};
    Id country{},fleet{},subject{},destination{UINT32_MAX},system{UINT32_MAX},order{UINT32_MAX};
    Id sourceSystem{UINT32_MAX};
    std::uint64_t firstWitness{};
    std::optional<bool> sourceUsable,sourceActive;
    std::string action;
    std::vector<Id> precedingOrders;
    std::vector<Id> precedingTokens,acceptedOrders;
    Id mode{};
    mutable unsigned absentSamples{};
};
bool Profile(Ptr image) noexcept;
bool ReadbackProfile(Ptr image) noexcept;
bool Prepare(Ptr image,Id country,const Json& args,Ptr& command,Json& canonical,Json& result);
bool Decode(Ptr image,Id country,Ptr command,Json& canonical);
bool Capture(Ptr image,Id country,const Json& canonical,Trace& trace);
bool Accept(Ptr image,Trace& trace,Json& result);
Json Observe(Ptr image,const Trace& trace);

class Watch {
public:
    Json Start(Ptr image,Id country,std::uint64_t scope,const std::string& operation,const Json& args,
        const std::function<bool()>& live);
    void Sample(Ptr image,Id country,std::uint64_t scope,std::string_view date,Json& events);
private:
    struct Entry {std::uint64_t scope;std::string operation;Trace trace;Json last;unsigned gone{};};
    std::vector<Entry> entries;
};
}
