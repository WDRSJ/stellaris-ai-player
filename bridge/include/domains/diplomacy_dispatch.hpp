#pragma once
#include "domains/claims.hpp"
#include "core/diplomatic_pages.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/diplomatic_action.hpp"
#include "domains/diplomatic_inbox.hpp"
#include "domains/war_actions.hpp"
#include "domains/wars.hpp"
#include "domains/fleet_control.hpp"
#include <charconv>

namespace ai_player::diplomacy {
using Id=std::uint32_t;
using Address=std::uintptr_t;
inline std::set<Id> Respondable(const Json& box,Id c) {
    std::set<Id> serials;
    if (!box.value("readback_complete",false)) return serials;
    for (const auto& row:box.at("offers")) {
        if (row.at("waiting_for_vote")!=false || row.at("recipient_id")!=c ||
            (row.at("can_accept")!=true && row.at("can_reject")!=true)) continue;
        const auto& raw=row.at("proposal_id").get_ref<const std::string&>();
        std::uint64_t id{};
        const auto end=raw.data()+raw.size();
        const auto parsed=std::from_chars(raw.data(),end,id);
        if (parsed.ec==std::errc{} && parsed.ptr==end && static_cast<Id>(id)==c)
            serials.insert(static_cast<Id>(id>>32));
    }
    return serials;
}

inline fleets::Answer Dispatch(Address base,Address state,Id c,std::string_view method,const Json& p) {
    using engine::InvalidId;
    auto number=[&](const char* key,Id max=0xfffffffeu)->std::optional<Id> {
        auto it=p.find(key);
        if (it==p.end() || !it->is_number_integer()) return {};
        const auto value=it->get<std::uint64_t>();
        if (value>max) return {};
        return static_cast<Id>(value);
    };
    auto token=[&](const char* key)->std::string_view {
        auto it=p.find(key);
        if (it==p.end() || !it->is_string()) return {};
        const auto& s=it->get_ref<const std::string&>();
        const auto bound=std::string_view(key)=="war_goal"||std::string_view(key)=="casus_belli"?4096u:256u;
        return s.size()<=bound && s.find('\0')==std::string::npos ? std::string_view(s) : std::string_view{};
    };
    const fleets::Answer bad{"invalid_request"};
    const auto owner=relations::Country(base,c);
    Id humans{};
    if (c==InvalidId || !owner || !state || !engine::Read(owner+0x361C,humans) || humans)
        return {"invalid_target"};
    Json data=Json::object();
    if (method=="get_diplomatic_offers") {
        const auto actor=number("actor_id"),from=number("offset",0x100000),limit=number("limit",32);
        const auto proposal=token("proposal_id");
        const auto terms=number("terms_offset",m56::diplomatic_pages::MaxOffset);
        if(p.size()!=actor.has_value()+from.has_value()+limit.has_value()+terms.has_value()+!proposal.empty()||
           limit==0||(terms&&(proposal.empty()||from.value_or(0))))return bad;
        if(!proposal.empty()){
            std::uint64_t id{};
            const auto end=proposal.data()+proposal.size();
            const auto parsed=std::from_chars(proposal.data(),end,id);
            if(proposal.front()=='0'||parsed.ec!=std::errc{}||parsed.ptr!=end||!id)return bad;
        }
        if (!diplomatic_inbox::Available(base)) return {"unavailable_action"};
        auto inbox=diplomatic_inbox::Read(base,c);
        if(!inbox.value("readback_complete",false)&&!inbox.value("inbox_stable",false))
            return {"ok",std::move(inbox)};
        const auto start=from.value_or(0),size=limit.value_or(32);
        auto selected=Json::array();
        Id count{};
        for(auto& row:inbox.at("offers")){
            if((actor&&row.at("actor_id")!=*actor)||(!proposal.empty()&&row.at("proposal_id").get_ref<const std::string&>()!=proposal))continue;
            if(count++<start||selected.size()>=size)continue;
            const auto& key=row.at("action_key").get_ref<const std::string&>();
            if(!proposal.empty()&&key==diplomatic_terms::TradeKey&&
               row.at("waiting_for_vote")==false&&row.contains("trade")) {
                auto counter=diplomatic_terms::CounterDraft(row.at("trade"),row.at("actor_id").get<Id>());
                row["counter_offer_scope"]="new_proposal_original_requires_separate_response";
                row["counter_offer_requires_native_quote"]=true;
                if(counter.is_null())row["counter_offer_reason"]="incomplete_or_non_editable_clauses";
                row["counter_offer_arguments"]=std::move(counter);
            }
            for(const auto& entry:diplomatic_action::Supported)if(key==entry.key){
                row["terms_scope"]="bilateral_action_and_endpoints";
                row["terms_complete"]=true;
                break;
            }
            if(!m56::diplomatic_pages::inspect(row,p,!proposal.empty()))
                return {"invalid_target",{{"reason","offer_terms_unavailable_or_offset_changed"}}};
            selected.push_back(std::move(row));
        }
        if(!proposal.empty()&&count>1)return {"invalid_target",{{"reason","ambiguous_offer_identity"}}};
        if(terms&&count!=1)return {"invalid_target",{{"reason","offer_no_longer_visible"}}};
        const auto next=start+selected.size();
        inbox.update({{"offset",start},{"returned_count",selected.size()},{"total_count",count},{"has_more",next<count},
            {"next_offset",next<count?Json(next):Json(nullptr)},{"offset_scope","visible_matching_incoming_offers"}});
        inbox["offers"]=std::move(selected);
        return {"ok",std::move(inbox)};
    }
    if (method=="respond_diplomatic_offer") {
        if(p.contains("federation_vote")||p.contains("war_invitation")) {
            const auto status=diplomatic_action::Vote(base,c,p,data);
            return {status,std::move(data)};
        }
        const auto actor=number("actor_id");
        const auto id=token("proposal_id");
        if (p.size()!=3 || !actor || id.empty() || !p.contains("accept") || !p.at("accept").is_boolean()) return bad;
        const auto status=diplomatic_inbox::Respond(base,c,*actor,id,p.at("accept").get<bool>(),data);
        return {status,std::move(data)};
    }
    if (method=="get_claim" || method=="claim") {
        const auto system=number("system_id");
        if (!system || p.size()!=1u+p.contains("remove") ||
            (p.contains("remove") && !p.at("remove").is_boolean())) return bad;
        const auto status=claims::Run(base,state,c,*system,p.value("remove",false),method=="claim",data);
        return {status,std::move(data)};
    }
    const auto t=number("target_country_id");
    if (!t) return bad;
    const bool law=token("action")==diplomatic_federation::LawKey;
    const auto key=token("action");
    const auto observing=(method=="get_diplomatic_actions"||method=="propose_diplomatic_action")&&
        diplomatic_preftl::Accessible(base,c,*t,key.empty()&&method=="get_diplomatic_actions"?diplomatic_preftl::Home:key);
    if (!Known(base,c,*t)&&!(law&&*t==c)&&!observing) {
        if (method=="get_war_options" || method=="offer_peace")
            return {"invalid_target",{{"reason","diplomatic_pair_unavailable"},{"candidate_state","readback_incomplete"},
                {"readback_complete",false},{"currently_available",nullptr}}};
        return {"invalid_target"};
    }
    const auto war=number("war_id");
    if (p.contains("war_id") && !war) return bad;
    if(p.contains("attackers")) {
        const bool quote=method=="get_diplomatic_actions";
        if((!quote&&method!="propose_diplomatic_action")||token("action")!=war_actions::ProxyAction||
           p.size()!=3||!p.at("attackers").is_array()||p.at("attackers").empty()||
           p.at("attackers").size()>war_actions::MaxProxyAttackers)return bad;
        auto status=war_actions::ProxyDraft(base,state,c,p,!quote,data);
        return {std::move(status),std::move(data)};
    }
    if(p.contains("trade")||p.contains("law_key")||p.contains("agreement")||p.contains("federation")||
       p.contains("deal_id")||p.contains("stacks")||p.contains("favors")) {
        const bool quote=method=="get_diplomatic_actions";
        const auto terms=number("terms_offset",m56::diplomatic_pages::MaxOffset);
        if((!quote&&method!="propose_diplomatic_action")||p.size()!=3u+terms.has_value()||
           (terms&&(!quote||(!p.contains("trade")&&!p.contains("agreement")))))return bad;
        if(p.contains("favors")){
            const auto count=number("favors",0x7fffffffu);
            if(!count||!*count||token("action").empty()||token("action")==diplomatic_opinion::Peace)return bad;
        }else if(p.contains("stacks")){
            const auto count=number("stacks",0x7fffffffu);
            if(!count||!*count||token("action")!=diplomatic_opinion::Peace)return bad;
        } else if(law) {
            if(token("law_key").empty())return bad;
        } else if(token("action")==diplomatic_terms::CancelKey) {
            if(!number("deal_id"))return bad;
        } else if(diplomatic_federation::Table(token("action"))) {
            if(!p.contains("federation")||!p.at("federation").is_object())return bad;
        } else if(diplomatic_agreements::Table(token("action"))) {
            if(!p.contains("agreement")||!p.at("agreement").is_object())return bad;
        } else if(token("action")!=diplomatic_terms::TradeKey||!p.contains("trade")||!p.at("trade").is_object())return bad;
        using enum fleet_native::Result;
        auto draft=p;
        draft.erase("terms_offset");
        const auto outcome=diplomatic_action::Draft(base,state,c,*t,draft,!quote,data);
        if(quote){
            if(!m56::diplomatic_pages::inspect(data,p,true))
                return {"invalid_target",{{"reason","draft_terms_unavailable_or_offset_changed"}}};
            return {"ok",std::move(data)};
        }
        data["submitted"]=outcome==Submitted?Json(true):outcome==OutcomeUnknown?Json(nullptr):Json(false);
        if(outcome==OutcomeUnknown)data["do_not_retry"]=true;
        return {outcome==Submitted?"ok":outcome==Rejected?"invalid_target":
            outcome==Unavailable?"unavailable_action":"outcome_unknown",std::move(data)};
    }
    if (method=="get_diplomatic_actions") {
        const auto from=number("offset",0x100000),limit=number("limit",32);
        const auto action=token("action");
        if(p.contains("trade_clause")||p.contains("trade_side")) {
            const auto side=token("trade_side"),clause=token("trade_clause");
            if(action!=diplomatic_terms::TradeKey||(side!="give"&&side!="receive")||clause.empty()||
               (p.contains("offset")&&!from)||(p.contains("limit")&&(!limit||!*limit))||
               (p.contains("available_only")&&!p.at("available_only").is_boolean())||
               p.size()!=4u+from.has_value()+limit.has_value()+p.contains("available_only"))return bad;
            auto page=diplomatic_action::TradePage(base,state,c,*t,side,clause,from.value_or(0),limit.value_or(8),
                p.value("available_only",false));
            return {page.value("available",false)?"ok":"unavailable_action",std::move(page)};
        }
        if ((p.contains("offset") && !from) || (p.contains("limit") && (!limit || !*limit)) ||
            (p.contains("action") && action.empty()) ||
            (p.contains("available_only") && !p.at("available_only").is_boolean()) ||
            p.size()!=1u+from.has_value()+limit.has_value()+p.contains("action")+p.contains("available_only")) return bad;
        if(diplomatic_federation::Table(action)) {
            auto page=diplomatic_action::TypePage(base,state,c,*t,action,from.value_or(0),limit.value_or(8),
                p.value("available_only",false));
            return {page.value("available",false)?"ok":"unavailable_action",std::move(page)};
        }
        if(law) {
            auto laws=diplomatic_action::LawPage(base,state,c,from.value_or(0),limit.value_or(8));
            if(!laws.value("available",false)||!laws.contains("leader_country_id")||
               laws.at("leader_country_id")!=*t)return {"unavailable_action",{{"reason","federation_president_required"}}};
            auto rows=Json::array();
            for(auto& row:laws.at("rows"))if(!p.value("available_only",false)||row.at("currently_available")==true)
                rows.push_back(std::move(row));
            laws.erase("rows");
            laws["returned_count"]=rows.size();laws["actions"]=std::move(rows);
            laws["has_more"]=!laws.at("next_offset").is_null();
            return {"ok",std::move(laws)};
        }
        data=diplomatic_action::Options(base,state,c,*t,action);
        if (!data.contains("actions")) return {"unavailable_action",std::move(data)};
        auto rows=Json::array();
        Id count{};
        const auto start=from.value_or(0),size=limit.value_or(8);
        for (auto& row:data.at("actions")) {
            if ((!action.empty() && row.at("action").get_ref<const std::string&>()!=action) ||
                (p.value("available_only",false) && row.at("currently_available")!=true)) continue;
            if (count++>=start && rows.size()<size) rows.push_back(std::move(row));
        }
        const auto next=start+rows.size();
        data["returned_count"]=rows.size();
        data["total_count"]=count;
        data["offset"]=start;
        data["limit"]=size;
        data["has_more"]=next<count;
        data["next_offset"]=next<count?Json(next):Json(nullptr);
        data["actions"]=std::move(rows);
        return {"ok",std::move(data)};
    }
    if (method=="get_war_options") {
        const auto from=number("offset",0x100000),limit=number("limit",32);
        if(p.contains("war_goal")||p.contains("casus_belli")||p.contains("invited_attacker_ids")){
            const bool quote=p.contains("invited_attacker_ids");
            if(token("war_goal").empty()||token("casus_belli").empty()||(p.contains("offset")&&!from)||
               (quote&&from.value_or(0))||(p.contains("limit")&&(!limit||!*limit))||
               p.size()!=3u+quote+from.has_value()+limit.has_value())return bad;
            return {"ok",war_actions::Invitations(base,state,c,*t,from.value_or(0),limit.value_or(8),p)};
        }
        if(p.contains("proxy_war")||p.contains("attacker_country_id")) {
            const auto attacker=number("attacker_country_id");
            if(!p.contains("proxy_war")||p.at("proxy_war")!=true||(p.contains("attacker_country_id")&&!attacker)||
               (p.contains("offset")&&!from)||(p.contains("limit")&&(!limit||!*limit))||
               p.size()!=2u+from.has_value()+limit.has_value()+attacker.has_value())return bad;
            return {"ok",war_actions::ProxyPage(base,state,c,*t,from.value_or(0),limit.value_or(8),
                attacker.value_or(InvalidId))};
        }
        const bool defender=p.contains("defender_war_goals");
        if ((p.contains("offset") && !from) || (p.contains("limit") && (!limit || !*limit)) ||
            (defender&&(!war||p.at("defender_war_goals")!=true))||
            p.size()!=1u+from.has_value()+limit.has_value()+war.has_value()+defender) return bad;
        if(defender)return {"ok",war_actions::DefenderPage(base,state,c,*t,from.value_or(0),limit.value_or(8),*war)};
        if (!war_actions::Available(base)) return {"unavailable_action",{{"reason","war_profile_unavailable"},
            {"candidate_state","readback_incomplete"},{"readback_complete",false},{"currently_available",nullptr}}};
        return {"ok",war_actions::Options(base,state,c,*t,from.value_or(0),limit.value_or(8),war.value_or(InvalidId))};
    }
    using enum fleet_native::Result;
    auto outcome=Unavailable;
    const char* diagnostic{};
    data["target_country_id"]=*t;
    data["completion_confirmed"]=false;
    if (method=="propose_diplomatic_action") {
        const auto action=token("action");
        if(action=="action_open_pre_ftl_homeworld"){
            if(p.size()!=2)return bad;
            data.update({{"action",action},{"submitted",false},{"submission_supported",false},
                {"reason","native_navigation_only"},{"review_method","get_diplomatic_actions"},{"review_arguments",p}});
            auto menu=diplomatic_action::Options(base,state,c,*t,action);
            if(menu.contains("actions")&&menu.at("actions").size()==1)data["navigation_target"]=menu.at("actions").at(0);
            return {"unavailable_action",std::move(data)};
        }
        if(action==war_actions::DefenderAction) {
            if(!war||p.size()!=5||token("casus_belli").empty()||token("war_goal").empty())return bad;
            auto status=war_actions::SetDefender(base,state,c,p,data);
            return {std::move(status),std::move(data)};
        }
        const auto envoy=number("envoy_id");
        const bool needs=action=="action_improve_relation" || action=="action_harm_relation";
        if (action.empty() || p.size()!=2u+needs || envoy.has_value()!=needs) return bad;
        data["action"]=action;
        if (envoy) data["envoy_id"]=*envoy;
        outcome=diplomatic_action::Execute(base,state,c,*t,action,envoy.value_or(InvalidId));
        if(outcome==Rejected||outcome==Unavailable){
            const auto menu=diplomatic_action::Options(base,state,c,*t,action);
            if(menu.contains("actions")&&menu.at("actions").size()==1){
                const auto& check=menu.at("actions").at(0);
                data["choice_recheck"]=check;
                if(check.contains("native_explanation"))data["native_explanation"]=check.at("native_explanation");
            }
        }
    } else if (method=="declare_war") {
        const auto cb=token("casus_belli"),goal=token("war_goal");
        if (p.size()!=3u+p.contains("invited_attacker_ids") || cb.empty() || goal.empty()) return bad;
        data["casus_belli"]=cb;
        data["war_goal"]=goal;
        if(p.contains("invited_attacker_ids"))data["invited_attacker_ids"]=p.at("invited_attacker_ids");
        auto before=wars::Read(base,owner,c);
        war_actions::BeginInvitation(base,c,p,before);
        outcome=war_actions::Execute(base,state,c,*t,cb,goal,InvalidId,{},&diagnostic,&p,&data);
        if(outcome==Submitted||outcome==OutcomeUnknown) {
            war_actions::ObserveInvitation(base,c,p,before,data);
            data["do_not_retry"]=true;
            if(!war_actions::DeclarationResult(base,c,p,before,data)) {
                data["readback_confirmed"]=nullptr;
                data["readback_limit"]="new_war_principals_or_bound_goal_unverified";
                if(p.contains("invited_attacker_ids"))data["waiting_for"]="war_declaration";
            }
        }
    } else if (method=="offer_peace") {
        const auto term=token("peace_status");
        if (p.size()!=3 || !war || (term!="status_quo" && term!="surrender" && term!="demand_surrender")) return bad;
        data["war_id"]=*war;
        data["peace_status"]=term;
        outcome=war_actions::Execute(base,state,c,*t,{},{},*war,term,&diagnostic);
    } else return bad;
    data["submitted"]=outcome==Submitted?Json(true):outcome==OutcomeUnknown?Json(nullptr):Json(false);
    if (outcome==Rejected) data["reason"]="selection_or_native_validation_rejected";
    if (outcome==Unavailable) data["reason"]="diplomatic_validation_unavailable";
    if (diagnostic && (outcome==Rejected || outcome==Unavailable)) data["validation_reason"]=diagnostic;
    if (outcome==OutcomeUnknown) data["do_not_retry"]=true;
    return {outcome==Submitted?"ok":outcome==Rejected?"invalid_target":
        outcome==Unavailable?"unavailable_action":"outcome_unknown",std::move(data)};
}
}
