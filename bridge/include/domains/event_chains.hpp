#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

namespace ai_player::event_chains {
using Address=std::uintptr_t;
using Id=std::uint32_t;
using Json=nlohmann::json;

// All entry points run on the game thread with the caller's existing grant.
// Titles, counters and relations come from this country's situation log.
bool ReadArgument(const Json& args,const std::string& key,const Json& value);
Json Page(Address image,Id country,const Json& args,Id offset,Id limit,bool authorized);
Json Attention(Address image,Id country);
void LinkProject(Address image,Address actor,Address projectType,Json& row);

enum class Action : unsigned { Track, Pin };
struct Witness {
    Address game{},actor{},object{},definition{};
    Id id{UINT32_MAX},hours{};
    std::string key;
    bool pinned{},tracked{},selected{};
};
std::optional<Action> Kind(std::string_view name)noexcept;
bool Ready(Address image,Action action)noexcept;
bool Decode(Address image,Id country,Address command,Action action,Json& args);
bool Capture(Address image,Id country,Action action,const Json& args,Witness& before);
bool Prepare(Address image,Id country,Action action,const Json& args,Address& command,Json& receipt);
bool Result(Address image,Id country,Action action,const Witness& before,Json& receipt);
Json Execute(Address image,Id country,Action action,const Json& args,const std::function<bool()>& live);
}
