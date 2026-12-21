#pragma once
#include "domains/charge_readback.hpp"
#include <array>
#include <functional>
#include <optional>
#include <string_view>

namespace ai_player::discoveries {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;
enum class Action : unsigned { Astral, Artifact };
struct Profile {
    std::string_view action,view;
    sdk::CmdSpec spec;
    Ptr database,check,run,potential,calc;
    Ptr checkBytes,runBytes;
};
inline constexpr std::array profiles{
    Profile{"activate_astral_action","astral_actions",sdk::cmd::activate_astral_action_command::kSpec,
        sdk::glob::TGameDatabase_CAstralActionsDatabase_pInstance,0x79d1d0,0x79c960,0x5b4430,0x5b5cf0,
        0x8148574156415540ULL,0x5641554154415540ULL},
    Profile{"activate_artifact_action","artifact_actions",sdk::cmd::artifact_action_command::kSpec,
        sdk::glob::TGameDatabase_CArtifactActionsDatabase_pInstance,0x799ec0,0x799a70,0x5b2b70,0x523f60,
        0x5641554154415540ULL,0x5641554154415540ULL}
};
inline constexpr const Profile& Spec(Action kind) noexcept {return profiles[static_cast<unsigned>(kind)];}
inline std::optional<Action> Kind(std::string_view name) noexcept {
    for(unsigned i=0;i<profiles.size();++i)if(profiles[i].action==name)return Action(i);
    return {};
}
inline std::optional<Action> View(const J& params){
    const auto it=params.find("discoveries");
    if(it!=params.end()&&it->is_string())
        for(unsigned i=0;i<profiles.size();++i)if(it->get_ref<const std::string&>()==profiles[i].view)return Action(i);
    return {};
}
struct Usage {
    Id remaining{},until{};
    bool unlocked{},used{};
};
struct Witness {
    Ptr world{},owner{},definition{};
    Id system{engine::InvalidId},hours{};
    std::string key;
    Usage usage;
    charge::Snapshot funds;
    J price;
};
bool Ready(Ptr image,Action kind) noexcept;
bool ReadArgument(const J& parameters,const std::string& key,const J& value);
J Menu(Ptr image,Id country,bool astral);
J Page(Ptr image,Id country,const J& params,Id offset,Id limit,bool submission);
bool Decode(Ptr image,Id country,Ptr command,Action kind,J& args);
bool Capture(Ptr image,Id country,Action kind,const J& args,Witness& out);
bool Prepare(Ptr image,Id country,Action kind,const J& args,Ptr& command,J& failure);
bool Result(Ptr image,Id country,Action kind,const Witness& before,J& receipt);
J Execute(Ptr image,Id country,Action kind,const J& args,const std::function<bool()>& live);
} // namespace ai_player::discoveries
