#pragma once
#include <algorithm>
#include <set>
#include <nlohmann/json.hpp>

namespace ai_player::m56::joint {
using Json=nlohmann::json;

// The preview returned by the war UI can also contain unknown third
// parties. Do not expose those IDs, placeholder rows or hidden counts.
inline void projection(Json& page,const std::set<std::uint32_t>& known,
                       const std::set<std::uint32_t>& attackers,const std::set<std::uint32_t>& defenders,
                       bool withInvitations){
    const auto visible=[&](const auto& side){
        Json out=Json::array();
        for(auto id:side)if(known.contains(id))out.push_back(id);
        return out;
    };
    page[withInvitations?"projected_attackers":"automatic_attackers"]=visible(attackers);
    page[withInvitations?"projected_defenders":"automatic_defenders"]=visible(defenders);
    page["participant_scope"]="self_and_established_communications";
    page["war_projection_only"]=true;
}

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
