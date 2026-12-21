#pragma once
#include "domains/wars.hpp"
#include "domains/diplomacy_read.hpp"
#include "core/operations.hpp"
#include "core/treaties.hpp"
#include "domains/diplomatic_membership.hpp"
namespace ai_player::m56 {
// The war is scoped by participant roster before submission. Retain only
// full references and scalar observations, never the CWar or offer pointers.
struct Settlement {
    using Id=std::uint32_t;
    using Ptr=std::uintptr_t;
    struct Watch {
        Id country,war,other,start;
        bool attacker;
        std::string term,operation;
        bool missing=false;
        J priorTruce=nullptr;
        std::string player;
        Treaties::Probe proposal;
    };
    std::map<std::string,Watch> pending;
    std::map<std::string,Treaties::Probe> receipts;
    std::map<std::string,std::string> followupStates;
    void clear() {
        pending.clear();receipts.clear();followupStates.clear();
        diplomatic_receipts::Clear();
    }
    static std::optional<Watch> prepare(const J& page,Id c,Id target,Id id,std::string term,std::string op){
        if(!yes(page,"wars_available"))return {};
        for(auto& row:page.at("wars")){
            if(row.at("war_id")!=id||!yes(row,"our_principal")||row.at("opposing_principal_id")!=target||
               !row.at("start_day").is_number_integer())continue;
            return Watch{c,id,target,row.at("start_day").get<Id>(),row.at("our_side")=="attacker",term,op};
        }
        return {};
    }
    static J flags(const Watch& w,bool closed,bool attackers,bool defenders,Id endDay) {
        J r={{"event","peace_settlement_readback"},{"operation_id",w.operation},{"war_id",w.war},
            {"target_country_id",w.other},{"peace_status",w.term},{"war_end_confirmed",closed},
            {"terms_confirmed",nullptr},{"proposal_accepted",nullptr},{"urgent",true}};
        r["war_start_day"]=w.start;
        r["settlement_attribution"]="not_verified";
        if(w.proposal) r.update(w.proposal->Describe());
        if(!closed||endDay<w.start||(attackers&&defenders))return r;
        r["end_day"]=endDay;r["attackers_surrendered"]=attackers;r["defenders_surrendered"]=defenders;
        if(attackers||defenders){
            const auto observed=w.attacker==attackers?"surrender":"demand_surrender";
            r["observed_terms"]=observed;r["terms_confirmed"]=w.term==observed;
        }else r["observed_terms"]="no_surrender_flag";
        return r;
    }
    static std::optional<Watch> incoming(const Treaties::Probe& p) {
        if(!p || !p->incoming || !p->requested || !p->id || p->war==engine::InvalidId || p->term>=3) return {};
        // Offer terms are serialized from the sender's point of view.
        constexpr const char* terms[]{"status_quo","demand_surrender","surrender"};
        auto watch=prepare(p->wars,p->country,p->actor,p->war,terms[p->term],p->operation);
        if(watch) {
            watch->priorTruce=p->priorTruce;watch->player=p->player;watch->proposal=p;
        }
        return watch;
    }
    void finish(Ptr base,const Treaties::Probe& p,std::optional<Watch> watch,
                std::string_view status,J& receipt,bool authorized) {
        namespace dr=diplomatic_receipts;
        dr::dispatch.reset();
        if(status!="ok" && status!="outcome_unknown"){dr::Retire(p);return;}
        if(!authorized || (p && (p->base!=base || !p->Live()))) {
            dr::Retire(p);
            if(p) receipt.update({{"proposal_state","outcome_unknown"},{"do_not_retry",true}});
            return;
        }
        if(p) {
            if(!p->id&&!p->incoming&&(diplomatic_membership::Forwarded(p->key)||p->key==diplomatic_terms::TradeKey))p->ObserveInvitationBallot();
            if(p->incoming && (!receipt.contains("proposal_id") ||
               receipt.at("proposal_id")!=std::to_string(p->id) ||
               !receipt.contains("actor_id") || receipt.at("actor_id")!=p->actor ||
               !receipt.contains("recipient_id") || receipt.at("recipient_id")!=p->recipient ||
               !receipt.contains("action_key") || receipt.at("action_key")!=p->key ||
               !receipt.contains("accept") || receipt.at("accept")!=p->requested)) p->Record(dr::Result::Ambiguous);
            if(p->incoming && p->result==dr::Result::Pending && yes(receipt,"proposal_removed")&&!p->AwaitingBallot())
                p->Record(dr::Result::Lost);
            if(p->id && dr::Register(p)) receipts.insert_or_assign(p->operation,p);
            receipt.update(p->Describe());
            if(p->TrackFollowup()&&receipts.contains(p->operation))
                followupStates.insert_or_assign(p->operation,receipt.value("subject_integration_state",receipt.value("request_followup_state","")));
            if(p->incoming && p->result==dr::Result::Accepted) watch=incoming(p);
            if(p->result==dr::Result::Rejected || p->result==dr::Result::Expired ||
               p->result==dr::Result::Ambiguous) return;
        }
        if(!watch)return;
        if(p && p->id) watch->proposal=p;
        pending.insert_or_assign(watch->operation,*watch);
        receipt.update({{"war_end_confirmed",false},{"terms_confirmed",nullptr},{"war_start_day",watch->start},
            {"truce_before",watch->priorTruce},{"settlement_attribution","not_verified"},
            {"settlement_readback","awaiting_native_war_end"}});
        if(!receipt.contains("proposal_accepted"))receipt["proposal_accepted"]=nullptr;
    }
    static std::optional<J> outcome(Ptr base,const Watch& w){
        namespace war=sdk::ent::CWar;
        if(const auto& p=w.proposal; p && p->result==diplomatic_receipts::Result::Accepted && p->id &&
           p->Live() && p->base==base && p->country==w.country && p->war==w.war && p->term<3 &&
           (p->incoming?p->actor:p->recipient)==w.other && p->operation==w.operation && p->player==w.player) {
            auto closed=p->closure.load();
            if(closed && (closed->start-0x029c55c0)/24==w.start) {
                auto r=flags(w,true,closed->attackers,closed->defenders,(closed->end-0x029c55c0)/24);
                r["settlement_attribution"]="accepted_proposal_native_war_end";
                r["settlement_time_source"]=closed->callbackClock?"native_war_end_clock":"war_end_date";
                if(!p->term && !closed->attackers && !closed->defenders) {
                    r["observed_terms"]="status_quo";
                    r["terms_confirmed"]=w.term=="status_quo";
                }
                return r;
            }
        }
        const auto p=engine::Resolve(base,sdk::db::CWar,sdk::rt::CWar_id,w.war);
        Id start{},end{};std::uint8_t closed{},a{},d{};
        if(!p||!engine::Read(p+0xc8,start)||start<0x029c55c0||(start-0x029c55c0)/24!=w.start||
           !engine::Read(p+war::end,closed)||closed>1)return {};
        if(!closed)return flags(w,false,false,false,0);
        if(!engine::Read(p+war::end_date,end)||end<start||
           !engine::Read(p+war::attackers_surrendered,a)||a>1||
           !engine::Read(p+war::defenders_surrendered,d)||d>1||
           engine::Resolve(base,sdk::db::CWar,sdk::rt::CWar_id,w.war)!=p)return {};
        return flags(w,true,a,d,(end-0x029c55c0)/24);
    }
    void sample(Ptr base,Id country,const std::string& player,const std::string& date,J& events){
        namespace dr=diplomatic_receipts;
        for(auto it=receipts.begin();it!=receipts.end();) {
            auto& p=it->second;
            if(p->country!=country || p->player!=player || !p->Live()){++it;continue;}
            if(p->result==dr::Result::Pending) {
                if(p->AwaitingBallot()){++it;continue;}
                const auto exact=p->ExactId();
                auto recipient=diplomacy::relations::Country(base,p->recipient);
                auto object=dr::Exact(recipient,exact);
                if(p->Match(object,exact,1)){++it;continue;}
                p->Record(dr::Result::Lost);
            }
            // Preserve the original response witness and emit only changes. A
            // cancelled or vanished integration must never count as annexation.
            p->SampleFollowup();
            auto edge=p->Describe();
            const bool follow=p->TrackFollowup();
            if(follow){
                auto& previous=followupStates[p->operation];
                const auto state=edge.value("subject_integration_state",edge.value("request_followup_state",""));
                if(previous==state){++it;continue;}
                previous=state;
            }else followupStates.erase(p->operation);
            edge.update({{"event","diplomatic_proposal_resolution"},{"game_date",date},{"urgent",true}});
            events.push_back(std::move(edge));
            if(follow){++it;continue;}
            if(p->result==dr::Result::Rejected || p->result==dr::Result::Expired ||
               p->result==dr::Result::Ambiguous)pending.erase(p->operation);
            else if(p->incoming && p->result==dr::Result::Accepted)
                if(auto w=incoming(p)) pending.insert_or_assign(p->operation,*w);
            dr::Retire(p);
            it=receipts.erase(it);
        }
        for(auto it=pending.begin();it!=pending.end();){
            auto& w=it->second;
            if(w.country!=country||w.player!=player){++it;continue;}
            auto r=outcome(base,w);
            if(r)w.missing=false;
            if(!r&&!w.missing){
                w.missing=true;
                events.push_back({{"event","peace_outcome_unknown"},{"status","outcome_unknown"},{"war_id",w.war},
                    {"operation_id",w.operation},{"game_date",date},{"do_not_retry",true},{"urgent",true}});
            }
            if(r&&yes(*r,"war_end_confirmed")){
                (*r)["truce_before"]=w.priorTruce;
                (*r)["truce_after"]=Treaties::truce(base,country,w.other);
                (*r)["game_date"]=date;events.push_back(*r);it=pending.erase(it);
            }else ++it;
        }
    }
};
}
