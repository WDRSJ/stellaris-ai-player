#pragma once
#include <nlohmann/json.hpp>
#include <cstdint>
#include <string_view>

namespace ai_player::diplomatic_agreements {
// Only remove presentation fields. The pair, preset, signed resource values,
// every discrete term and optional initial loyalty belong to the proposal.
inline nlohmann::json Identity(nlohmann::json agreement) {
    agreement.erase("resource_term_details");agreement.erase("resource_fraction_denominator");
    agreement.erase("agreement_id");agreement.erase("source_changed_hours_raw");
    agreement.erase("source_specialization");agreement.erase("draft_specialization");
    return agreement;
}

} // namespace ai_player::diplomatic_agreements

namespace ai_player::diplomatic_action {
// A native proposal contains the complete contract, whereas a player can
// supply just the changes. The two peers compare the full decoded payload.
// This check binds every supplied change to that payload for the caller.
inline bool MatchAgreementRequest(const nlohmann::json& raw,const nlohmann::json& native) {
    using J=nlohmann::json;
    const auto id=[](const J& x){return x.is_number_integer()&&x>=0&&x<0xFFFFFFFFu;};
    const auto key=[](const J& x){
        if(!x.is_string())return false;
        const auto& text=x.get_ref<const std::string&>();
        return !text.empty()&&text.size()<=256&&text.find('\0')==std::string::npos;
    };
    for(const auto* p:{&raw,&native})
        if(!p->is_object()||p->size()!=3||!p->contains("action")||!key(p->at("action"))||
           !p->contains("target_country_id")||!id(p->at("target_country_id"))||
           !p->contains("agreement")||!p->at("agreement").is_object())return false;
    const auto& action=raw.at("action");
    const auto& target=raw.at("target_country_id");
    const bool existing=action=="action_negotiate_existing_agreement";
    const bool demand=action=="action_demand_subjugation";
    if((!existing&&!demand&&action!="action_ask_to_become_subjugated")||
       native.at("action")!=action||native.at("target_country_id")!=target)return false;
    const auto& draft=raw.at("agreement");
    const auto& actual=native.at("agreement");
    if(draft.size()!=std::size_t(existing)+draft.contains("agreement_preset")+
       draft.contains("discrete_terms")+draft.contains("resource_terms_raw")||
       draft.contains("agreement_id")!=existing||actual.contains("agreement_id")!=existing||
       !actual.contains("agreement_preset")||!key(actual.at("agreement_preset"))||
       !actual.contains("owner_country_id")||!id(actual.at("owner_country_id"))||
       !actual.contains("subject_country_id")||!id(actual.at("subject_country_id")))return false;
    const auto& owner=actual.at("owner_country_id");
    const auto& subject=actual.at("subject_country_id");
    if(owner==subject||(existing?(owner!=target&&subject!=target):((demand?subject:owner)!=target)))return false;
    if(existing&&(!id(draft.at("agreement_id"))||draft.at("agreement_id")!=actual.at("agreement_id")))return false;
    if(draft.contains("agreement_preset")) {
        if(!key(draft.at("agreement_preset"))||draft.at("agreement_preset")!=actual.at("agreement_preset"))return false;
    } else if(!existing)return false;
    for(const auto field:{"discrete_terms","resource_terms_raw"}) {
        if(!actual.contains(field)||!actual.at(field).is_object()||actual.at(field).size()>256)return false;
        const auto& terms=actual.at(field);
        const bool numeric=std::string_view(field)=="resource_terms_raw";
        for(const auto& [name,value]:terms.items()) {
            if(name.empty()||name.size()>256||name.find('\0')!=std::string::npos||
               (numeric?!value.is_number_integer():!key(value)))return false;
        }
        if(!draft.contains(field))continue;
        if(!draft.at(field).is_object()||draft.at(field).size()>256)return false;
        for(const auto& [name,value]:draft.at(field).items()) {
            if(!terms.contains(name)||terms.at(name)!=value)return false;
            if(numeric&&(!value.is_number_integer()||value< -100000||value>100000))return false;
        }
    }
    return true;
}
} // namespace ai_player::diplomatic_action
