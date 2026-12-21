#pragma once
#include "domains/galactic_actions.hpp"
#include <cstdint>
#include <functional>
#include <nlohmann/json.hpp>
#include <optional>
#include <set>
#include <string>

namespace ai_player::galactic_orders {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;
enum ActionIndex:unsigned { Propose,Support,Oppose,Abstain,Withdraw,Emergency,Veto,Freeze,EndSession,Join,Leave,Borrow,Focus };
std::optional<unsigned> Kind(std::string_view name)noexcept;
bool Profile(Ptr base,unsigned index)noexcept;
bool Prepare(Ptr base,Id country,const J& request,Ptr& command);
bool Decode(Ptr base,Ptr command,Id country,J& request);
bool Capture(Ptr base,Id country,const J& request,J& before);
bool Result(Ptr base,Id country,const J& request,const J& before,J& effect);
std::string Execute(Ptr base,Id country,const J& request,J& data,const std::function<bool()>& live);
// Shared by current-vote and queued-proposal commands. The native
// command itself is the only writer of any treaty-linked ballots.
bool LinkedSubjects(Ptr base,Ptr world,Id country,const std::set<Id>& subjects,std::set<Id>& linked);
bool BallotsMatch(Id country,const std::set<Id>& linked,Id choice,std::set<Id> supporters,
    std::set<Id> opponents,const std::set<Id>& supportAfter,const std::set<Id>& opposeAfter);
// Specialized pages have a rows array like the existing resolution page.
// Ordinary reads are supplemented only after ownership and list checks.
J Page(Ptr base,Id country,const J& params,bool single);
bool Supplement(Ptr base,Id country,const J& params,bool single,J& page);
} // namespace ai_player::galactic_orders
