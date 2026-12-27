#pragma once
#include <algorithm>
#include <nlohmann/json.hpp>

namespace ai_player::m56::joint {
using Json=nlohmann::json;

// The visible roster may be smaller than the invitation list. Only
// the native ballot can tell us how each invited country voted.
inline void participants(const Json& args,const Json& attackers,Json& out){
    const auto& invited=args.at("invited_attacker_ids");
    auto joined=Json::array(),missing=Json::array();
    for(const auto& id:invited)
        (std::ranges::find(attackers,id)==attackers.end()?missing:joined).push_back(id);
    out.update({{"invited_attacker_ids",invited},{"all_invited_joined",missing.empty()},
        {"joined_invited_ids",std::move(joined)},{"invited_not_observed_ids",std::move(missing)},
        {"invitation_state","war_started"}});
}
inline bool matches(const Json& args,const Json& proof){
    if(!proof.contains("joined_invited_ids")||!proof.at("joined_invited_ids").is_array())return false;
    Json canonical=Json::object();
    participants(args,proof.at("joined_invited_ids"),canonical);
    for(const auto& [key,value]:canonical.items())
        if(!proof.contains(key)||proof.at(key)!=value)return false;
    return true;
}
inline const char* ballotEnd(const Json& proof){
    if(!proof.contains("invitation_dispatch_confirmed")||proof.at("invitation_dispatch_confirmed")!=true)return nullptr;
    const auto state=proof.value("invitation_vote_state","");
    if(state=="failed")return "failed";
    if(state=="expired_without_passage")return "expired";
    return nullptr;
}
inline bool sameVote(const Json& receipt,const Json& proof){
    for(auto key:{"invitation_ballot_id","invitation_start_hours_raw","invitation_deadline_hours_raw"})
        if(!receipt.contains(key)||!proof.contains(key)||receipt.at(key)!=proof.at(key))return false;
    return proof.at("invitation_ballot_id").is_string()&&!proof.at("invitation_ballot_id").empty()&&
        proof.contains("invitation_dispatch_confirmed")&&proof.at("invitation_dispatch_confirmed")==true;
}
} // namespace ai_player::m56::joint
