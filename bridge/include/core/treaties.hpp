#pragma once
#include "core/operations.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/diplomatic_preftl.hpp"
#include "domains/diplomatic_action.hpp"
#include "domains/diplomatic_receipts.hpp"
#include "domains/wars.hpp"

namespace ai_player::m56 {
// The bit positions are the bound empire's CRelation serializer view, also
// exposed by ReadDiplomacy. A flag transition does not identify who accepted
// a message, grant border access, or establish the reason for a truce.
struct Treaties {
    using Id=std::uint32_t;
    using Ptr=std::uintptr_t;
    using Probe=diplomatic_receipts::Probe;
#ifdef M56_PRODUCTION
    static bool Install(Ptr b) noexcept {return diplomatic_receipts::Install(b);}
    static void Remove() noexcept {diplomatic_receipts::Remove();}
#endif
    static Probe begin(Ptr b,Id c,std::string_view method,const J& params,
                       std::string operation,std::string player,bool paired=false) {
        namespace dr=diplomatic_receipts;
        dr::dispatch.reset();
        const bool response=method=="respond_diplomatic_offer";
        const bool peace=method=="offer_peace";
        // Federation ballots are keyed by the proposer, not the recipient.
        if(params.contains("war_invitation")||params.contains("federation_vote")||params.contains("law_key")||
           (params.contains("action")&&(params.at("action")=="action_vote_for_federation_type"||
                                        params.at("action")=="action_start_proxy_war")))return {};
        if(operation.empty() || (!response && !peace && method!="propose_diplomatic_action") ||
           params.contains("envoy_id")) return {};
        auto number=[&](const char* k)->Id {
            if(!params.contains(k)||!params.at(k).is_number_integer())return engine::InvalidId;
            auto v=params.at(k).get<std::uint64_t>();
            return v<engine::InvalidId?static_cast<Id>(v):engine::InvalidId;
        };
        auto text=[&](const char* k)->std::string {
            return params.contains(k)&&params.at(k).is_string()?params.at(k).get<std::string>():std::string{};
        };
        auto p=std::make_shared<dr::Ticket>();
        p->paired=paired;p->base=b;p->world=engine::Pointer(b+sdk::glob::g_CurrentGameState);
        p->idler=engine::Pointer(b+sdk::glob::g_CurrentInGameIdler);
        p->player=player;p->operation=operation;p->country=c;p->incoming=response;
        p->actor=response?number("actor_id"):c;p->recipient=response?c:number("target_country_id");
        if(p->actor==engine::InvalidId || p->recipient==engine::InvalidId || !p->Live() ||
           (!diplomacy::Known(b,c,response?p->actor:p->recipient)&&
            (response||peace||method!="propose_diplomatic_action"||
             !diplomatic_preftl::Accessible(b,c,p->recipient,text("action"))))) return {};
        if(response) {
            p->requested=yes(params,"accept");
            auto key=text("proposal_id");
            dr::Key value{};
            auto parsed=std::from_chars(key.data(),key.data()+key.size(),value);
            if(parsed.ec!=std::errc{} || parsed.ptr!=key.data()+key.size() || !value || Id(value)!=c) return {};
            const auto country=diplomacy::relations::Country(b,c);
            const auto object=dr::Exact(country,value);
            if(!object)return {};
            p->key=engine::DefinitionKey(engine::Pointer(object+0x40));
            if(diplomatic_membership::Find(p->key)) {
                if(diplomatic_membership::Ballot(p->key)&&
                   !diplomatic_membership::Offer(b,object,p->actor,p->recipient,p->key,p->federation,true))return {};
                if(!p->CaptureMembership()&&p->requested)return {};
            }
            if(p->key==diplomatic_terms::CancelKey&&
               (!engine::Read(object+0x50,p->cancelledDeal)||!p->ActiveCancellation(true)))return {};
            if(p->key==diplomatic_federation::InviteKey&&
               (!diplomatic_federation::Offer(b,object,p->actor,p->recipient,p->key,p->federation,true)||
                !p->CaptureFederation()))return {};
            if(p->key==diplomatic_terms::TradeKey&&
               !diplomatic_terms::Offer(b,object,p->actor,p->recipient,p->trade))return {};
            if(p->key==diplomatic_terms::TradeKey)p->CaptureTradeBallot();
            if(diplomatic_agreements::Table(p->key)) {
                if(!diplomatic_agreements::Offer(b,object,p->actor,p->recipient,p->key,p->agreement,false))return {};
                if(p->key==diplomatic_agreements::Negotiate) {
                    Ptr prior{};
                    subject_details::detail::ActivePair(b,p->agreement.at("owner_country_id").get<Id>(),
                        p->agreement.at("subject_country_id").get<Id>(),p->sourceAgreement,prior);
                }
            }
            if(p->key=="action_offer_peace" && (!engine::Read(object+0x60,p->war) ||
               !engine::Read(object+0x64,p->term))) return {};
            if(paired&&((p->trade.is_object()&&p->trade.dump().size()>diplomatic_terms::MaxPairedDraftBytes)||
                        (p->agreement.is_object()&&p->agreement.dump().size()>diplomatic_terms::MaxPairedDraftBytes)))return {};
            if(!p->Assign(object,value))return {};
            if(p->war!=engine::InvalidId && p->requested){
                p->wars=wars::Read(b,country,c);
                p->priorTruce=truce(b,c,p->actor);
            }
            if(!dr::Register(p))return {};
        } else {
            p->key=peace?"action_offer_peace":text("action");
            if(p->key=="action_sow_peace")p->stacks=params.value("stacks",1u);
            if(params.contains("favors")){
                p->favors=number("favors");
                if(!p->favors||p->favors>0x7fffffffu||params.contains("stacks")||p->key=="action_sow_peace")return {};
            }
            if(diplomatic_membership::Find(p->key)&&!p->CaptureMembership())return {};
            if(p->key==diplomatic_terms::CancelKey) {
                p->cancelledDeal=number("deal_id");
                if(!p->ActiveCancellation(true))return {};
            }
            if(diplomatic_agreements::Table(p->key)) {
                if(!params.contains("agreement")||!params.at("agreement").is_object())return {};
                const auto& contract=params.at("agreement");
                if(p->key==diplomatic_agreements::Negotiate)
                    p->sourceAgreement=contract.value("agreement_id",engine::InvalidId);
                // Paired records already hold the native command as decoded
                // on this peer. In SP the editor supplies that same snapshot
                // after private validation, before entering AFFAE0.
                if(paired)p->agreement=diplomatic_agreements::Identity(contract);
            }
            if(p->key==diplomatic_federation::InviteKey) {
                if(!params.contains("federation")||!params.at("federation").is_object())return {};
                p->federation=params.at("federation");
                if(!p->CaptureFederation())return {};
            }
            if(p->key==diplomatic_terms::TradeKey) {
                if(!params.contains("trade")||!params.at("trade").is_object())return {};
                p->trade=params.at("trade");
                p->CaptureTradeBallot();
            }
            if(peace) {
                p->war=number("war_id");
                auto term=text("peace_status");
                p->term=term=="status_quo"?0:term=="surrender"?1:term=="demand_surrender"?2:3;
            }
        }
        dr::dispatch=p;
        return p;
    }
    struct Rule {const char* on;const char* off;const char* name;Id bit;};
    static constexpr Rule rules[]{
        {"action_form_research_agreement","action_break_research_agreement","research_agreement",12},
        {"action_make_rival","action_end_rivalry","is_rival",14},
        {"action_close_borders","action_open_borders","closed_borders",15},
        {"action_form_defensive_pact","action_break_defensive_pact","defensive_pact",5},
        {"action_form_commercial_pact","action_break_commercial_pact","commercial_pact",11},
        {"action_form_non_aggression_pact","action_break_non_aggression_pact","non_aggression_pledge",10},
        {"action_guarantee_independence","action_break_guarantee","guarantee",8},
        {"action_support_independence","action_break_support","support_independence",9},
        {"action_form_migration_pact","action_break_migration_pact","migration_pact",13},
        {"action_form_waystation_pact","action_break_waystation_pact","waystation_pact",27},
        {"action_embassy","action_recall_embassy","embassy",18},
        {"action_declare_ideological_rival","action_end_ideological_rivalry","is_ideological_rival",28}
    };
    // Only bilateral flags belong in rules. Votes and subject actions have
    // proposal lifecycle evidence, but no CRelation flag as their outcome.
    static_assert([]{
        for (const auto& rule:rules) {
            unsigned on=0,off=0;
            for (const auto& kind:diplomatic_action::Supported) {
                on+=kind.key==rule.on;
                off+=kind.key==rule.off;
            }
            if(on!=1 || off!=1 || rule.bit>=32)return false;
        }
        return true;
    }());
    struct Order {
        std::string player,operation,action,field;
        Id c,target,envoy,bit;
        bool expect,before{},missing{};
        Probe proposal;
        bool canObserve() const noexcept {
            if(!proposal)return true;
            const auto result=proposal->result.load();
            return proposal->id&&(result==diplomatic_receipts::Result::Pending||result==diplomatic_receipts::Result::Accepted);
        }
    };
    std::map<std::string,Order> pending;
    static std::optional<diplomacy::relations::Contact> contact(Ptr base,Id c,Id target) {
        using namespace diplomacy::relations;
        auto country=Country(base,c);
        if(!country||!diplomacy::Known(base,c,target))return {};
        List list;if(!list.Open(country))return {};
        for(Id i=0;i<list.count;++i){
            auto row=list.At(i,c);
            if(row.target!=target)continue;
            auto again=list.At(i,c);
            if(!row.Communicated()||again.relation!=row.relation||again.flags!=row.flags||again.target!=target||
               !list.Stable(country)||Country(base,c)!=country)return {};
            return row;
        }
        return {};
    }
    static J truce(Ptr base,Id c,Id target) {
        namespace rel=sdk::ent::CRelation;
        auto row=contact(base,c,target);
        Id ref{},start{},again{};
        if(!row||!engine::Read(row->relation+rel::truce,ref))return nullptr;
        if(ref==engine::InvalidId)return {{"recorded",false}};
        auto p=engine::Resolve(base,sdk::db::CTruce,sdk::rt::CTruce_id,ref);
        if(!p||!engine::Read(p+sdk::ent::CTruce::start_date,start)||start<0x029c55c0||
           !engine::Read(row->relation+rel::truce,again)||again!=ref||
           engine::Resolve(base,sdk::db::CTruce,sdk::rt::CTruce_id,ref)!=p)return nullptr;
        return {{"recorded",true},{"truce_id",ref},{"start_day",(start-0x029c55c0)/24}};
    }
    static std::optional<bool> state(Ptr base,const Order& o){
        auto row=contact(base,o.c,o.target);if(!row)return {};
        if(o.envoy==engine::InvalidId)return bool(row->flags&(1u<<o.bit));
        auto p=diplomatic_action::OwnedEnvoy(base,o.c,o.envoy);
        const auto loc=p+sdk::ent::CLeader::location;
        std::uint8_t kind{};Id task{},target{};
        if(!p||!engine::Read(loc,kind)||!engine::Read(loc+4,task)||!engine::Read(loc+8,target)||
           diplomatic_action::OwnedEnvoy(base,o.c,o.envoy)!=p)return {};
        return kind==4&&task==o.bit&&target==o.target;
    }
    static bool tracksRelation(std::string_view action) noexcept {
        for(const auto& rule:rules)if(action==rule.on||action==rule.off)return true;
        for(const auto& task:diplomatic_action::EnvoyOnly)if(action==task.key)return true;
        return false;
    }
    static std::optional<Order> prepare(Ptr base,Id c,Id target,std::string action,Id envoy,
                                        std::string player,std::string operation){
        Order o{player,operation,action,"",c,target,envoy,0,true};
        if(envoy==engine::InvalidId){
            for(const auto& r:rules)if(action==r.on||action==r.off){
                o.field=r.name;o.bit=r.bit;o.expect=action==r.on;break;
            }
        }else for(Id i=0;i<std::size(diplomatic_action::EnvoyOnly);++i)
            if(action==diplomatic_action::EnvoyOnly[i].key){o.field="envoy_assignment";o.bit=i;break;}
        if(o.field.empty())return {};
        auto prior=state(base,o);if(!prior)return {};
        o.before=*prior;return o;
    }
    static J readback(const Order& o,std::optional<bool> now){
        J r={{"operation_id",o.operation},{"action",o.action},{"target_country_id",o.target},
            {"relation_field",o.field},{"effect_before",o.before},{"effect_after",now?J(*now):J(nullptr)},
            {"effect_observed",now&&*now==o.expect&&o.before!=o.expect},
            {"proposal_accepted",nullptr},{"cause_verified",false},{"do_not_retry",true}};
        if(o.envoy!=engine::InvalidId)r["envoy_id"]=o.envoy;
        return r;
    }
    void track(Ptr base,const Order& o,J& receipt){
        if(!o.canObserve()){
            receipt["effect_observed"]=nullptr;
            receipt["readback_limit"]="proposal_not_accepted_or_identity_lost";
            return;
        }
        auto now=state(base,o);
        auto r=readback(o,now);receipt.update(r);
        if(!yes(r,"effect_observed")&&o.before!=o.expect)pending.insert_or_assign(o.operation,o);
        if(o.before==o.expect)receipt["readback_limit"]="already_present_before_submission";
    }
    void sample(Ptr base,Id c,const std::string& player,const std::string& date,J& events){
        for(auto it=pending.begin();it!=pending.end();){
            auto& o=it->second;
            if(o.player!=player||o.c!=c){++it;continue;}
            // A later, unrelated agreement is not a late success for an
            // explicitly declined, timed out or lost proposal.
            if(!o.canObserve()){it=pending.erase(it);continue;}
            if(o.proposal&&o.proposal->result==diplomatic_receipts::Result::Pending){++it;continue;}
            auto now=state(base,o);
            if((!now&&!o.missing)||(now&&*now==o.expect)){
                auto r=readback(o,now);
                // Only the exact reply observer can set or clear that field.
                r.erase("proposal_accepted");
                r.update({{"event",now?"diplomatic_effect_observed":"diplomatic_readback_lost"},
                    {"game_date",date},{"urgent",true}});
                events.push_back(std::move(r));
                if(now){it=pending.erase(it);continue;}
            }
            o.missing=!now;++it;
        }
    }
};
}
