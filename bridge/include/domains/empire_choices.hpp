#pragma once

#include "domains/charge_readback.hpp"
#include <functional>
#include <optional>
#include <string_view>

namespace ai_player::empire_choices {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using J=nlohmann::json;

enum class Action : unsigned { Delve, Select, Reroll, Start, Cancel };
struct Profile {
    std::string_view action;
    sdk::CmdSpec spec;
    Ptr drop,check,run,checkBytes,runBytes,makeBytes;
    std::ptrdiff_t country;
};
const Profile& Spec(Action kind) noexcept;
std::optional<Action> Kind(std::string_view value) noexcept;
bool ReadArgument(const J& params,const std::string& key,const J& value);
bool Ready(Ptr image,Action kind) noexcept;

// Kept only between the validated command's entry and return. The journal
// receives JSON facts, never these native addresses.
struct Witness {
    Ptr world{},actor{},module{},object{},definition{};
    Id hours{},ideology{UINT32_MAX},slot{UINT32_MAX},tier{},counter{},activeCount{},delveDate{};
    Id currentIdeology{UINT32_MAX};
    bool initial{},active{};
    std::string key;
    J offered,price,process;
    charge::Snapshot resources;
};
bool Decode(Ptr image,Id country,Ptr command,Action kind,J& args);
bool Capture(Ptr image,Id country,Action kind,const J& args,Witness& out,bool track=true);
bool Prepare(Ptr image,Id country,Action kind,const J& args,Ptr& command,J& receipt);
bool Result(Ptr image,Id country,Action kind,const Witness& before,J& receipt);
J Execute(Ptr image,Id country,Action kind,const J& args,const std::function<bool()>& live);
J Page(Ptr image,Id country,const J& params,Id offset,Id limit,bool submission);
J Attention(Ptr image,Id country);
}
