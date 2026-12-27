#pragma once
#include "core/authority.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/diplomatic_terms.hpp"
#include "domains/diplomatic_trade_receipt.hpp"
#include "domains/diplomatic_ballot.hpp"
#include "domains/joint_vote.hpp"
#include "domains/diplomatic_subject.hpp"
#include "domains/diplomatic_requests.hpp"
#include "domains/diplomatic_preftl.hpp"
#include "domains/diplomatic_opinion.hpp"
#include "domains/diplomatic_ideology.hpp"
#include "domains/diplomatic_favors.hpp"
#include "domains/subject_details.hpp"
#include <atomic>
#include <charconv>
#include <memory>
#include <mutex>
#include <map>
#ifdef M56_PRODUCTION
#include <MinHook.h>
#include <intrin.h>
#endif

namespace ai_player::diplomatic_receipts {
using Id=std::uint32_t;
using Key=std::uint64_t;
using Ptr=std::uintptr_t;
using J=nlohmann::json;
using engine::Read;
using engine::Pointer;
using engine::InvalidId;
namespace action=sdk::ent::CDiplomaticAction;
namespace dm=diplomatic_membership;
namespace dq=diplomatic_requests;
inline Ptr Exact(Ptr recipient,Key key) noexcept;
enum class Result { Pending, Accepted, Rejected, Expired, Lost, Ambiguous };
inline const char* state(Result r) noexcept {
    switch(r) {
    case Result::Pending:return "pending";
    case Result::Accepted:return "accepted";
    case Result::Rejected:return "rejected";
    case Result::Expired:return "expired";
    default:return "outcome_unknown";
    }
}
// A510F0/A510F7: type 3 -> 2ED6 (accept), type 2 -> 2C46 (decline).
// Do not infer either decision from removal, the response bit or a relation.
struct Ticket {
    Ptr base{},world{},idler{};
    Id country{},actor{},recipient{},war=InvalidId,term=InvalidId,deadline{};
    std::string key,operation,player;
    Key id{};
    bool incoming{},requested{},sent{},immediate{},paired{};
    std::atomic<Result> result{Result::Pending};
    struct Closure {
        Id start{},end{};
        bool attackers{},defenders{},callbackClock{};
    };
    std::atomic<std::shared_ptr<const Closure>> closure{};
    J wars=nullptr,priorTruce=nullptr,trade=nullptr,agreement=nullptr;
    J federation=nullptr;
    Id originalFederation=InvalidId;
    std::atomic<Id> appliedFederation{InvalidId};
    std::atomic_bool beforeFederation{};
    std::atomic<std::shared_ptr<const std::string>> appliedFederationType{};
    dm::State membership;
    std::unique_ptr<diplomatic_subject::Transition> subjectBefore;
    std::atomic<std::shared_ptr<const diplomatic_subject::Transition>> subjectProof{};
    // A native ask-to-join may synchronously send a different, reverse
    // invitation. Keep both identities. A later ordinary invitation is
    // never eligible, even if it would put the actor in the same federation.
    std::unique_ptr<dq::Transition> requestBefore;
    std::atomic<std::shared_ptr<const dq::Transition>> requestProof{};
    std::unique_ptr<diplomatic_preftl::Pair> preFtlBefore;
    std::atomic<std::shared_ptr<const diplomatic_preftl::Pair>> preFtlProof{};
    Id stacks{1};
    Id favors{};
    diplomatic_favors::Balance priorFavors;
    std::atomic<Id> favorDebitFrom{InvalidId};
    std::unique_ptr<diplomatic_opinion::Transition> opinionBefore;
    std::atomic<std::shared_ptr<const diplomatic_opinion::Transition>> opinionProof{};
    std::unique_ptr<diplomatic_ideology::Invitation> ideologyBefore;
    std::atomic<std::shared_ptr<const diplomatic_ideology::Invitation>> ideologyProof{};
    std::atomic<std::shared_ptr<Ticket>> followup{};
    std::weak_ptr<Ticket> observer;
    bool postAsk{};
    bool TrackIntegration()const noexcept{
        auto proof=subjectProof.load();
        return proof&&proof->witness&&proof->witness->Tracking();
    }
    void SampleIntegration()noexcept{
        auto proof=subjectProof.load();
        if(!proof||!proof->witness)return;
        if(result!=Result::Accepted||!Live())proof->witness->Lost();
        else proof->witness->Sample();
    }
    bool TrackFollowup()const noexcept{
        if(TrackIntegration())return true;
        const auto next=followup.load();
        return result==Result::Accepted&&next&&next->result==Result::Pending;
    }
    void SampleFollowup()noexcept{
        SampleIntegration();
        const auto next=followup.load();
        if(!next||next->result!=Result::Pending)return;
        if(result!=Result::Accepted||!Live()||!next->Live()){next->Record(Result::Lost);return;}
        if(next->ballotId&&!next->recipientId.load())return;
        const auto ref=next->ExactId();
        const auto entry=Exact(dm::Country(base,actor),ref);
        if(!entry||!next->Match(entry,ref,1))next->Record(Result::Lost);
    }
    std::atomic<std::shared_ptr<const dm::Seat>> appliedSeat{};
    Id cancelledDeal=InvalidId,cancelDate{},cancelYears{};
    std::atomic_bool cancellationChecked{},cancelled{};
    // A trade may be voted on either before delivery or by the addressee
    // on accepting it. Preserve the original operation key in both cases.
    Id previousSerial=InvalidId,ballotStart{},ballotDeadline{},originalChoice=InvalidId;
    Id selfDeadline{};
    Key ballotId{};
    std::atomic<Key> recipientId{};
    std::atomic<Id> ballotOutcome{}; // 1 passed, 2 failed, 3 expired at tally
    Key ExactId() const noexcept {
        const auto delivered=recipientId.load();
        return delivered?delivered:(ballotId?ballotId:id);
    }
    Id sourceAgreement{InvalidId};
    std::atomic<Id> registered{InvalidId},appliedAgreement{InvalidId};
    std::atomic_bool tradeSettled{},dealObserved{};
    std::unique_ptr<diplomatic_trade_receipt::Delivery> tradeCapture;
    std::atomic<std::shared_ptr<const diplomatic_trade_receipt::Evidence>> tradeProof{};
    bool Live() const noexcept {
        Ptr load{};std::uint8_t mp{};
        return base && world && idler && (country==actor || country==recipient) && actor!=recipient &&
            Pointer(base+sdk::glob::g_CurrentGameState)==world &&
            Pointer(base+sdk::glob::g_CurrentInGameIdler)==idler &&
            Read(base+sdk::glob::s_pLoadGameProgress,load) && !load &&
            Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp) && mp==static_cast<std::uint8_t>(paired) &&
            authority::Actor(base,country,diplomacy::relations::Country(base,country));
    }
    bool ActiveCancellation(bool initialize)noexcept {
        namespace dt=diplomatic_terms;
        if(!Live()||key!=dt::CancelKey)return false;
        const auto at=dt::Deal(base,actor,recipient,cancelledDeal);
        if(!at)return false;
        if(initialize)return Read(at+dt::deal::date,cancelDate)&&Read(at+dt::deal::length,cancelYears);
        return dt::Is(at+dt::deal::date,cancelDate)&&dt::Is(at+dt::deal::length,cancelYears);
    }
    bool CaptureMembership() {
        if(!Live()||!dm::Find(key)||!membership.Capture(base,world,actor,recipient,key))return false;
        if(dm::Council(key))return true;
        originalFederation=membership.federation;
        if(!dm::Ballot(key))return true;
        if(!incoming)federation=J::object();
        return incoming||(Read(world+0x168,previousSerial)&&previousSerial!=InvalidId);
    }
    bool CaptureFederation() {
        namespace df=diplomatic_federation;
        if(!Live()||key!=df::InviteKey||!federation.is_object())return false;
        const auto issuer=diplomacy::relations::Country(base,actor);
        if(!issuer||!Read(issuer+df::country::federation,originalFederation))return false;
        if(incoming)return true;
        if(originalFederation==InvalidId)return df::Fields(federation);
        df::Membership member;
        return federation.empty()&&member.Open(base,issuer,actor)&&member.id==originalFederation&&
            Read(world+0x168,previousSerial)&&previousSerial!=InvalidId;
    }
    void CaptureTradeBallot()noexcept {
        namespace db=diplomatic_ballot;
        namespace df=diplomatic_federation;
        if((incoming&&!requested)||key!=diplomatic_terms::TradeKey||!trade.is_object()||
           !Live()||!db::TradeProfile(base))return;
        const auto issuer=diplomacy::relations::Country(base,country);
        Id federationId=InvalidId;
        if(issuer&&Read(issuer+df::country::federation,federationId)&&federationId!=InvalidId&&
           Read(world+0x168,previousSerial))originalFederation=federationId;
    }
    std::string_view BallotKey()const noexcept {
        return incoming&&key==diplomatic_terms::TradeKey?diplomatic_ballot::AcceptTradeKey:std::string_view(key);
    }
    bool BallotTerms(const J& terms)const {
        if(key!=diplomatic_terms::TradeKey)return terms==federation;
        if(!terms.is_object()||terms.at("trade_actor_id")!=actor||terms.at("trade_recipient_id")!=recipient)
            return false;
        auto offered=trade;
        if(incoming)offered.erase("replace_deal_id");
        return diplomatic_terms::Equivalent(offered,terms.at("trade"));
    }
    bool RequestedFavors(Ptr object)const noexcept {
        if(!favors)return true;
        const auto type=object?Pointer(object+0x40):Ptr{};
        return type&&diplomatic_terms::Is(object+0x4C,favors)&&
            diplomatic_terms::Is(type+0x120,Ptr{});
    }
    bool ObserveInvitationBallot()noexcept {
        namespace db=diplomatic_ballot;
        namespace df=diplomatic_federation;
        try {
            const bool isTrade=key==diplomatic_terms::TradeKey;
            if(ballotId||sent||result.load()!=Result::Pending||(!isTrade&&!dm::Forwarded(key))||
               (incoming?(!isTrade||!id||!requested||country!=recipient):(id||country!=actor))||
               originalFederation==InvalidId||
               previousSerial==InvalidId||!Live()||!diplomatic_terms::Is(world+0x168,previousSerial+1))return false;
            const auto expected=(Key(previousSerial+1)<<32)|country;
            df::Membership member;db::Ballot ballot;
            if(expected==id||!member.Open(base,diplomacy::relations::Country(base,country),country)||
               member.id!=originalFederation||!db::Exact(member,expected,ballot)||
               ballot.actionKey!=BallotKey()||ballot.target!=recipient||
               !RequestedFavors(ballot.object)||!BallotTerms(ballot.federation)||!member.Stable()||!Live())return false;
            db::Watch(world,member,ballot);
            db::Record record;
            if(!db::Get(world,country,expected,record)||record.result||!record.Binds(member,ballot))return false;
            if(isTrade)federation=std::move(ballot.federation);
            if(!incoming)id=expected;
            ballotId=expected;sent=true;
            ballotStart=ballot.start;ballotDeadline=ballot.deadline;originalChoice=ballot.choice;
            return true;
        }catch(...){return false;}
    }
    bool AwaitingBallot()const noexcept {
        namespace db=diplomatic_ballot;
        namespace df=diplomatic_federation;
        try {
            if(!ballotId||!id||(!incoming&&ballotId!=id)||ballotOutcome.load()||recipientId.load()||!Live())return false;
            df::Membership member;db::Ballot ballot;
            return member.Open(base,diplomacy::relations::Country(base,country),country)&&member.id==originalFederation&&
                db::Exact(member,ballotId,ballot)&&ballot.actionKey==BallotKey()&&ballot.target==recipient&&
                RequestedFavors(ballot.object)&&ballot.start==ballotStart&&
                ballot.deadline==ballotDeadline&&ballot.federation==federation;
        }catch(...){return false;}
    }
    void InvitationTally(Key expected)noexcept {
        try {
            diplomatic_ballot::Record tally;
            if(!expected||expected!=ballotId||recipientId.load()||!Live()||
               !diplomatic_ballot::Get(world,country,expected,tally)||!tally.result||
               tally.actionKey!=BallotKey()||tally.recipient!=recipient||tally.federation!=originalFederation||
               tally.terms!=federation||tally.start!=ballotStart||tally.timeout!=ballotDeadline)return;
            ballotOutcome=tally.result==1?1u:(tally.deadlineTally?3u:2u);
            if(tally.result==2)Record(tally.deadlineTally?Result::Expired:Result::Lost);
        }catch(...){}
    }
    void ReverseTally(Ptr issuer,Ptr object,Key expected,Id outcome)noexcept{
        try{
            J terms;
            Id until{};
            if(!postAsk||!expected||ballotId!=expected||Id(expected)!=actor||!Live()||!outcome||outcome>2||
               recipientId.load()||ballotOutcome.load()||result!=Result::Pending||dm::Country(base,actor)!=issuer||
               !diplomatic_terms::Is(issuer+diplomatic_federation::country::federation,originalFederation)||
               !diplomatic_terms::Is(object+action::id,expected)||!Read(object+action::timeout,until)||
               !dm::ForwardTerms(base,object,actor,recipient,key,terms,true)||terms!=federation)return;
            ballotDeadline=until;
            ballotOutcome=outcome;
            if(outcome!=1)Record(Result::Lost);
        }catch(...){}
    }
    bool Forwardable(Ptr countryPtr,Ptr object)const noexcept {
        namespace df=diplomatic_federation;
        try {
            J terms;
            return ballotId&&ballotOutcome.load()==1&&!recipientId.load()&&result.load()==Result::Pending&&Live()&&
                diplomacy::relations::Country(base,recipient)==countryPtr&&diplomatic_terms::Is(object+action::id,ballotId)&&
                RequestedFavors(object)&&diplomatic_terms::Is(object+action::timeout,ballotDeadline)&&
                (key==diplomatic_terms::TradeKey?
                    diplomatic_ballot::TradeDetails(base,object,country,recipient,country,terms):
                    dm::ForwardTerms(base,object,actor,recipient,key,terms,postAsk))&&terms==federation;
        }catch(...){return false;}
    }
    void BeforeInvitation()noexcept {
        namespace df=diplomatic_federation;
        if(favors&&country==actor&&!incoming){
            priorFavors={};
            diplomatic_favors::Balance held;
            if(Live()&&diplomatic_favors::Profile(base)&&held.ReadPair(base,actor,recipient)&&held.count>=favors)
                priorFavors=held;
        }
        if(key==diplomatic_ideology::Key){
            try{
                ideologyBefore.reset();
                auto capture=std::make_unique<diplomatic_ideology::Invitation>();
                if(Live()&&capture->Before(base,world,country,actor,recipient))ideologyBefore=std::move(capture);
            }catch(...){ideologyBefore.reset();}
            return;
        }
        if(diplomatic_opinion::Handles(key)){
            try{
                opinionBefore.reset();
                auto capture=std::make_unique<diplomatic_opinion::Transition>();
                if(Live()&&capture->Before(base,world,actor,recipient,key==diplomatic_opinion::Peace))
                    opinionBefore=std::move(capture);
            }catch(...){opinionBefore.reset();}
            return;
        }
        if(const auto rule=diplomatic_preftl::Find(key)){
            try{
                preFtlBefore.reset();
                auto capture=std::make_unique<diplomatic_preftl::Pair>();
                if(Live()&&diplomatic_preftl::Profile(base,*rule)&&capture->Open(base,actor,recipient))
                    preFtlBefore=std::move(capture);
            }catch(...){preFtlBefore.reset();}
            return;
        }
        if(const auto rule=dq::Find(key)){
            try{
                requestBefore.reset();
                auto capture=std::make_unique<dq::Transition>();
                if(Live()&&capture->Before(base,world,actor,recipient,*rule))requestBefore=std::move(capture);
            }catch(...){requestBefore.reset();}
            return;
        }
        if(const auto rule=diplomatic_subject::Find(key)){
            try{
                subjectBefore.reset();
                auto capture=std::make_unique<diplomatic_subject::Transition>();
                if(Live()&&capture->Before(base,actor,recipient,*rule))subjectBefore=std::move(capture);
            }catch(...){subjectBefore.reset();}
            return;
        }
        if(key==diplomatic_terms::CancelKey) {
            cancellationChecked=ActiveCancellation(false);
            return;
        }
        if(dm::Find(key)) {
            try {
                beforeFederation=Live()&&membership.Capture(base,world,actor,recipient,key)&&
                    membership.federation==originalFederation;
            }catch(...){beforeFederation=false;}
            return;
        }
        if(key!=df::InviteKey)return;
        const auto issuer=diplomacy::relations::Country(base,actor);
        const auto guest=diplomacy::relations::Country(base,recipient);
        beforeFederation=issuer&&guest&&Live()&&diplomatic_terms::Is(issuer+df::country::federation,originalFederation)&&
            diplomatic_terms::Is(guest+df::country::federation,InvalidId)&&
            (originalFederation!=InvalidId||!federation.empty());
    }
    void ConfirmInvitation() {
        namespace df=diplomatic_federation;
        if(!beforeFederation.exchange(false)||!Live())return;
        df::Membership issuer,guest;
        if(!issuer.Open(base,diplomacy::relations::Country(base,actor),actor)||
           !guest.Open(base,diplomacy::relations::Country(base,recipient),recipient)||
           issuer.object!=guest.object||issuer.id!=guest.id)return;
        if(originalFederation!=InvalidId) {
            if(issuer.id!=originalFederation)return;
        } else if(!df::AppliedType(issuer,federation))return;
        const auto type=Pointer(issuer.progression+df::prog::federation_type);
        auto typeKey=engine::DefinitionKey(type);
        if(df::TypeName(typeKey)&&issuer.Stable()&&guest.Stable()&&Live()) {
            appliedFederationType=std::make_shared<const std::string>(std::move(typeKey));
            appliedFederation=issuer.id;
        }
    }
    bool Match(Ptr object,Key expected,Id type) const noexcept {
        Id from{},to{},kind{},warRef{},termId{},timeout{};
        Key raw{};std::uint8_t vote{};
        // A passed acceptance vote is forwarded to the accepting country
        // itself with a new native id. Keep its clock off the original offer.
        const bool self=incoming&&ballotId&&key==diplomatic_terms::TradeKey;
        const auto limit=self?selfDeadline:deadline;
        if(self&&(!requested||ballotOutcome.load()!=1||expected==id||expected==ballotId||
                  (recipientId.load()&&expected!=recipientId.load())))return false;
        if(!object || !expected || Id(expected)!=recipient || !Live() ||
            !Read(object+action::id,raw) || raw!=expected ||
            !Read(object+action::type,kind) || kind!=type ||
            !Read(object+action::actor,from) || from!=(self?recipient:actor) ||
            !Read(object+action::recipient,to) || to!=recipient ||
            !Read(object+action::waiting_for_vote,vote) || vote ||
            !Read(object+action::timeout,timeout) || (limit && timeout!=limit)) return false;
        try {
            if(self) {
                J terms;
                return Pointer(object)==base+diplomatic_ballot::AcceptTradeTable&&
                    diplomatic_ballot::TradeDetails(base,object,recipient,recipient,country,terms)&&terms==federation;
            }
            if(key.empty() || engine::DefinitionKey(Pointer(object+0x40))!=key)return false;
            if(!RequestedFavors(object))return false;
            if(const auto d=diplomatic_subject::Find(key))return war==InvalidId&&diplomatic_subject::Fields(base,object,*d);
            if(const auto d=dq::Find(key))return war==InvalidId&&dq::Fields(base,object,*d);
            if(const auto d=diplomatic_preftl::Find(key))return war==InvalidId&&diplomatic_preftl::Fields(base,object,*d);
            if(diplomatic_opinion::Handles(key))return war==InvalidId&&
                diplomatic_opinion::Fields(base,object,key==diplomatic_opinion::Peace,stacks);
            if(key==diplomatic_ideology::Key)return war==InvalidId&&diplomatic_ideology::Fields(base,object);
            if(dm::Forwarded(key)) {
                J terms;
                return war==InvalidId&&federation.is_object()&&
                    dm::ForwardTerms(base,object,actor,recipient,key,terms,incoming||postAsk)&&terms==federation;
            }
            if(const auto d=dm::Find(key))return war==InvalidId&&dm::Fields(base,object,*d,incoming);
            if(key==diplomatic_terms::CancelKey)return war==InvalidId&&
                diplomatic_terms::Cancellation(base,object,actor,recipient,cancelledDeal);
            if(diplomatic_agreements::Table(key)) {
                J native;
                return war==InvalidId&&agreement.is_object()&&
                    diplomatic_agreements::Offer(base,object,actor,recipient,key,native,false)&&native==agreement;
            }
            if(key==diplomatic_terms::TradeKey) {
                J native;
                return war==InvalidId&&diplomatic_terms::Offer(base,object,actor,recipient,native)&&
                    diplomatic_terms::Equivalent(trade,native);
            }
        }
        catch(...) {return false;}
        if(key!="action_offer_peace") return war==InvalidId;
        return Pointer(object)==base+0x25AAB20 && Pointer(object+0x50)==base+0x25AACC8 &&
            Read(object+0x58,from) && from==actor && Read(object+0x5c,to) && to==recipient &&
            Read(object+0x60,warRef) && warRef==war && war!=InvalidId &&
            Read(object+0x64,termId) && termId==term && term<3;
    }
    bool Assign(Ptr object,Key expected,bool instant=false) noexcept {
        Id timeout{};
        if(incoming&&!id&&key==diplomatic_opinion::Peace&&
           (!Read(object+0x4C,stacks)||!stacks||stacks>0x7fffffffU))return false;
        if(!Read(object+action::timeout,timeout) || !Match(object,expected,1)) return false;
        if(ballotId) {
            if(ballotOutcome.load()!=1||expected==ballotId||recipientId.load()){result=Result::Ambiguous;return false;}
            if(incoming)selfDeadline=timeout;
            else deadline=timeout;
            immediate=instant;recipientId=expected;
            return true;
        }
        if(id && (id!=expected || deadline!=timeout)) {result=Result::Ambiguous;return false;}
        id=expected;deadline=timeout;immediate=instant;
        return true;
    }
    void Record(Result r) noexcept {
        auto old=Result::Pending;
        if(!result.compare_exchange_strong(old,r) && old!=r) result=Result::Ambiguous;
    }
    void Final(Ptr object,bool accept) noexcept {
        if(!Match(object,ExactId(),accept?3:2) || (incoming && requested!=accept)) return;
        if(accept&&favors&&!incoming&&country==actor&&priorFavors.Spent(base,actor,recipient,favors)&&Live())
            favorDebitFrom=priorFavors.count;
        if(accept&&ideologyBefore)try{
            auto proof=std::move(ideologyBefore);
            if(proof->After(base,world)&&Live())
                ideologyProof=std::shared_ptr<const diplomatic_ideology::Invitation>(std::move(proof));
        }catch(...){}
        if(accept&&opinionBefore)try{
            auto proof=std::move(opinionBefore);
            if(proof->After(base,world,key==diplomatic_opinion::Peace)&&Live())
                opinionProof=std::shared_ptr<const diplomatic_opinion::Transition>(std::move(proof));
        }catch(...){}
        if(accept&&preFtlBefore)try{
            auto proof=std::move(preFtlBefore);
            const auto rule=diplomatic_preftl::Find(key);
            if(rule&&proof->Changed(base,*rule)&&Live())
                preFtlProof=std::shared_ptr<const diplomatic_preftl::Pair>(std::move(proof));
        }catch(...){}
        if(accept&&requestBefore)try{
            auto proof=std::move(requestBefore);
            const auto rule=dq::Find(key);
            if(rule&&(dq::Reverse(key)?bool(followup.load()):proof->After(base,world,*rule))&&Live())
                requestProof=std::shared_ptr<const dq::Transition>(std::move(proof));
        }catch(...){}
        if(accept&&subjectBefore)try{
            auto proof=std::move(subjectBefore);
            const auto rule=diplomatic_subject::Find(key);
            if(rule&&proof->After(base,world,*rule)&&Live())
                subjectProof=std::shared_ptr<const diplomatic_subject::Transition>(std::move(proof));
        }catch(...){}
        if(accept&&key==diplomatic_terms::CancelKey&&cancellationChecked.exchange(false)) {
            namespace dt=diplomatic_terms;
            const auto at=dt::Deal(base,actor,recipient,cancelledDeal,true);
            if(at&&dt::Is(at+dt::deal::date,cancelDate)&&dt::Is(at+dt::deal::length,cancelYears)&&Live())
                cancelled=true;
        }
        if(accept&&dm::Find(key)&&beforeFederation.exchange(false))try {
            if(membership.Verify(base,world,actor,recipient,key)&&Live()) {
                if(dm::Council(key))appliedSeat=std::make_shared<const dm::Seat>(membership.seat);
                else appliedFederation=membership.federation;
            }
        }catch(...){}
        Record(accept?Result::Accepted:Result::Rejected);
        if(accept&&key==diplomatic_federation::InviteKey)try {ConfirmInvitation();}catch(...) {}
        // This is the original response callback after the native virtual
        // action. Do not use a later, unrelated subject relationship as proof.
        if(accept&&diplomatic_agreements::Table(key))try {
            Id owner{},subject{},ref{};
            Ptr at{};J row=J::object();
            if(!diplomatic_agreements::Parties(object,actor,recipient,key,owner,subject)||
               !subject_details::detail::ActivePair(base,owner,subject,ref,at)||
               (key==diplomatic_agreements::Negotiate&&sourceAgreement!=ref)||
               !diplomatic_agreements::Terms(base,at+sdk::ent::CAgreement::term_data,row,false))return;
            for(auto field:{"agreement_preset","discrete_terms","resource_terms_raw"})
                if(row.at(field)!=agreement.at(field))return;
            if(Live())appliedAgreement=ref;
        } catch(...) {}
    }
    bool Backlink(Id who,Id deal) const noexcept {
        // 80F120 searches country+2BF8 as 16-byte entries, ref at +8.
        Ptr data{};Id count{},hits{};
        const auto owner=diplomacy::relations::Country(base,who);
        if(!owner||!Read(owner+0x2BF8,data)||!data||!Read(owner+0x2C04,count)||count>65536)return false;
        for(Id i=0;i<count;++i) {
            Id value{};
            if(!Read(data+16*i+8,value))return false;
            if(value==deal)++hits;
        }
        return hits==1&&diplomatic_terms::Is(owner+0x2BF8,data)&&diplomatic_terms::Is(owner+0x2C04,count);
    }
    void BeforeTrade(Ptr object)noexcept {
        try {
            if(tradeCapture||tradeSettled.load()||!Match(object,ExactId(),3))return;
            auto capture=std::make_unique<diplomatic_trade_receipt::Delivery>();
            if(capture->Start(base,object+0x50,actor,recipient,trade))tradeCapture=std::move(capture);
        }catch(...) {}
    }
    void RegisterTrade(Ptr object,Id deal) noexcept {
        // At the return from 308380 the actual registry object still has
        // the one-shot terms. 701310 subsequently clears those as intended.
        if(!Match(object,ExactId(),3)||deal==InvalidId)return;
        try {
            const auto at=engine::Resolve(base,sdk::db::CTradeDeal,sdk::rt::CTradeDeal_id,deal);
            J native,original=trade;
            original.erase("replace_deal_id");
            if(!at||!diplomatic_terms::Contract(base,at,actor,recipient,native)||
               !diplomatic_terms::Equivalent(original,native))return;
            Id empty=InvalidId;
            if(!registered.compare_exchange_strong(empty,deal))Record(Result::Ambiguous);
        } catch(...) {}
    }
    void AfterTrade(Ptr object) noexcept {
        if(!Match(object,ExactId(),3))return;
        if(tradeSettled.exchange(true)) {Record(Result::Ambiguous);return;}
        const auto deal=registered.load();
        Id now{};
        const auto at=deal==InvalidId?Ptr{}:engine::Resolve(base,sdk::db::CTradeDeal,sdk::rt::CTradeDeal_id,deal);
        if(at&&diplomatic_terms::Giving(at,actor,recipient)&&Read(world+sdk::rt::CGameState_date_hours,now)&&
           diplomatic_terms::Is(at+sdk::ent::CTradeDeal::date,now)&&
           diplomatic_terms::Is(at+sdk::ent::CTradeDeal::killed,std::uint8_t{})&&
           Backlink(actor,deal)&&Backlink(recipient,deal)&&
           engine::Resolve(base,sdk::db::CTradeDeal,sdk::rt::CTradeDeal_id,deal)==at)dealObserved=true;
        if(!tradeCapture||tradeCapture->active!=dealObserved.load()||
           (!tradeCapture->active&&deal!=InvalidId))return;
        try {
            auto evidence=std::make_shared<diplomatic_trade_receipt::Evidence>();
            if(tradeCapture->Finish(at,trade,*evidence)&&Match(object,ExactId(),3))tradeProof=std::move(evidence);
        }catch(...) {}
    }
    // AD622D passes THIS accepted action's embedded terms to AFDBB0.
    // Only its AFEE65 call to CWar with the same full ref, term and active
    // start may produce an attributed terminal. Other war endings, including
    // the 9EC7F7 path, receive no proposal attribution.
    Id BeforeEnd(Ptr object,Ptr warPtr,Id termId) const noexcept {
        Id start{};std::uint8_t closed{};
        if(!id || !warPtr || key!="action_offer_peace" || !Match(object,id,3) ||
           (incoming && !requested) || term!=termId || term>=3 ||
           engine::Resolve(base,sdk::db::CWar,sdk::rt::CWar_id,war)!=warPtr ||
           !Read(warPtr+0xC8,start) || start<0x029c55c0 ||
           !Read(warPtr+sdk::ent::CWar::end,closed) || closed) return 0;
        return start;
    }
    void AfterEnd(Id start) noexcept {
        namespace cw=sdk::ent::CWar;
        if(!start || !Live())return;
        auto ptr=engine::Resolve(base,sdk::db::CWar,sdk::rt::CWar_id,war);
        Id seen{},end{};std::uint8_t closed{},a{},d{};
        if(!ptr || !Read(ptr+0xC8,seen) || start!=seen ||
           !Read(ptr+cw::end,closed) || closed!=1 ||
           !Read(ptr+cw::attackers_surrendered,a) || a>1 ||
           !Read(ptr+cw::defenders_surrendered,d) || d>1 || (a && d) ||
           engine::Resolve(base,sdk::db::CWar,sdk::rt::CWar_id,war)!=ptr)return;
        // 9EDF6B commits the closed bit synchronously, but 9ECCF0 need
        // not populate the serialized end_date before returning. Capture
        // time on that exact native edge, never on a later poll. This path
        // still requires the matching accepted offer, active->closed war,
        // unchanged start hour, full war reference and both surrender bits.
        Id now{};
        const bool hasClock=Read(world+sdk::rt::CGameState_date_hours,now) && now>=start && now<0x80000000u;
        const bool callbackClock=!Read(ptr+cw::end_date,end) || end<start || end>=0x80000000u ||
            (hasClock && end!=now);
        if(callbackClock) {
            if(!hasClock)return;
            end=now;
        }
        try {
            std::shared_ptr<const Closure> empty;
            if(!closure.compare_exchange_strong(empty,std::make_shared<Closure>(Closure{start,end,a!=0,d!=0,callbackClock})))
                Record(Result::Ambiguous);
        } catch(...) {}
    }
    void Removal(Ptr object,bool timeout) noexcept {
        Id now{};
        if(!Match(object,ExactId(),1)) return;
        // 7C4879..85 compares native date strictly greater than timeout.
        // Only the actual removal site, never a locally elapsed clock, expires it.
        if(timeout && deadline && Read(world+sdk::rt::CGameState_date_hours,now) &&
           now<0x80000000u && now>deadline) Record(Result::Expired);
        else Record(Result::Lost);
    }
    J Describe() const {
        auto r=result.load();
        const bool exact=id && r!=Result::Ambiguous;
        const bool decided=r==Result::Accepted || r==Result::Rejected;
        const char* source=!exact?"identity_unverified":decided?
            (immediate?"native_immediate_type":"native_response_type"):
            r==Result::Expired?"native_timeout_removal":r==Result::Pending?"native_inbox":"native_readback_lost";
        J out={{"operation_id",operation},{"proposal_actor_id",actor},{"proposal_recipient_id",recipient},
            {"proposal_exact",exact},{"proposal_state",exact?state(r):"outcome_unknown"},
            {"proposal_accepted",decided && exact?J(r==Result::Accepted):J(nullptr)},
            {"reply_source",source},{"do_not_retry",true}};
        if(exact) out["proposal_id"]=std::to_string(id);
        if(deadline) out["timeout_hours_raw"]=deadline;
        if(war!=InvalidId) out["war_id"]=war;
        if(favors&&exact&&!incoming){
            out["action_key"]=key;
            out["favors"]=favors;
            out["favors_debit_confirmed"]=nullptr;
            const auto prior=favorDebitFrom.load();
            if(r==Result::Accepted&&prior!=InvalidId&&prior>=favors)
                out.update({{"favors_debit_confirmed",true},{"favors_before",prior},{"favors_after",prior-favors},
                    {"favors_effect_source","same_response_issuer_favors_debited"}});
        }
        if(key==diplomatic_ideology::Key&&exact){
            out["action_key"]=key;
            out["effect_observed"]=out["ideology_invitation_confirmed"]=out["final_ideology_change_confirmed"]=nullptr;
            if(auto proof=ideologyProof.load();proof&&r==Result::Accepted)proof->Describe(out);
        }
        if(diplomatic_opinion::Handles(key)&&exact){
            out["action_key"]=key;
            if(key==diplomatic_opinion::Peace)out["stacks"]=stacks;
            out["effect_observed"]=out[key==diplomatic_opinion::Peace?"sow_peace_effect_confirmed":"insult_confirmed"]=nullptr;
            if(auto proof=opinionProof.load();proof&&r==Result::Accepted)proof->Describe(key,out);
        }
        if(const auto rule=diplomatic_preftl::Find(key);rule&&exact){
            out["action_key"]=key;
            out["effect_observed"]=out["pre_ftl_transition_confirmed"]=nullptr;
            if(auto proof=preFtlProof.load();proof&&r==Result::Accepted)proof->Describe(*rule,out);
        }
        if(const auto rule=dq::Find(key);rule&&exact){
            out["action_key"]=key;
            out["effect_observed"]=nullptr;
            if(key==dq::Empire)out["imperial_membership_confirmed"]=nullptr;
            else{
                out["federation_operation"]=rule->name;
                out["federation_change_confirmed"]=nullptr;
            }
            if(auto proof=requestProof.load();proof&&r==Result::Accepted){
                if(!dq::Reverse(key))proof->Describe(*rule,out);
                else if(auto next=followup.load();next&&next->postAsk&&next->actor==recipient&&
                        next->recipient==actor&&next->originalFederation==proof->federation&&next->key==dq::Reply(key)){
                    // A vote inside the other empire's federation is private.
                    // Only the delivered invitation is a visible proposal.
                    const auto status=next->result.load();
                    const auto delivered=next->ballotId?next->recipientId.load():next->id;
                    out["request_followup_state"]=!delivered?
                        (status==Result::Pending?"awaiting_invitation":"outcome_unknown"):state(status);
                    if(delivered&&delivered!=id&&status!=Result::Ambiguous){
                        out["followup_proposal_id"]=std::to_string(delivered);
                        out["followup_action_key"]=next->key;
                        out["followup_actor_id"]=next->actor;
                        out["followup_recipient_id"]=next->recipient;
                        if(next->deadline)out["followup_timeout_hours_raw"]=next->deadline;
                        if(status==Result::Accepted&&next->appliedFederation.load()==proof->federation)
                            proof->Describe(*rule,out);
                    }
                }
            }
        }
        if(const auto rule=diplomatic_subject::Find(key);rule&&exact){
            out["action_key"]=key;
            out["effect_observed"]=nullptr;
            if(auto proof=subjectProof.load();proof&&r==Result::Accepted)proof->Describe(*rule,out);
        }
        if(dm::Forwarded(key)&&exact&&federation.is_object()) {
            out["action_key"]=key;
            out["federation"]=federation;
            out["federation_change_confirmed"]=nullptr;
            out["federation_operation"]=key==dm::Associate?"offer_association":
                key==dm::Revoke?"revoke_association":key==dm::Kick?"kick_member":
                originalFederation==InvalidId?"establish":"invite_member";
            if(originalFederation!=InvalidId)out["source_federation_id"]=originalFederation;
            if(ballotId) {
                const auto vote=ballotOutcome.load();
                const auto external=recipientId.load();
                out["federation_vote_state"]=vote==1?"passed":vote==2?"failed":vote==3?"expired_without_passage":
                    r==Result::Pending?"pending":"outcome_unknown";
                out["proposal_date_hours_raw"]=ballotStart;
                out["timeout_hours_raw"]=ballotDeadline;
                out["recorded_vote"]=originalChoice<2?J(originalChoice==0):J(nullptr);
                if(external) {
                    out["recipient_proposal_id"]=std::to_string(external);
                    out["recipient_timeout_hours_raw"]=deadline;
                } else {
                    out["proposal_accepted"]=nullptr;
                    out["reply_source"]=vote?"native_federation_tally":"native_federation_ballot";
                    if(vote>=2)out["proposal_state"]=vote==3?"ballot_expired":"ballot_failed";
                }
            }
            const auto actual=appliedFederation.load();
            auto type=appliedFederationType.load();
            if(r==Result::Accepted&&actual!=InvalidId&&type) {
                out["federation_id"]=actual;
                out["federation_type"]=*type;
                out["member_country_ids"]=J::array({actor,recipient});
                out["federation_change_confirmed"]=true;
                out["federation_effect_source"]=originalFederation==InvalidId?
                    "same_response_both_members_type_and_name":"same_response_both_members_existing_federation";
            }
        }
        if(key==diplomatic_terms::CancelKey&&exact) {
            out["action_key"]=key;
            out["deal_id"]=cancelledDeal;
            out["deal_date_hours_raw"]=cancelDate;
            out["duration_years"]=cancelYears;
            const bool applied=r==Result::Accepted&&cancelled.load();
            out["effect_confirmed"]=out["deal_cancelled"]=applied?J(true):J(nullptr);
            if(applied)out["effect_source"]="same_response_deal_killed_and_both_country_lists_unlinked";
        }
        if(dm::Find(key)&&exact) {
            out["action_key"]=key;
            if(dm::Council(key)) {
                const auto seat=appliedSeat.load();
                const bool applied=r==Result::Accepted&&seat;
                out["effect_confirmed"]=out["imperial_council_change_confirmed"]=applied?J(true):J(nullptr);
                out["imperial_council_member"]=applied?J(seat->ordinary||seat->permanent):J(nullptr);
                out["permanent_council_member"]=applied?J(seat->permanent):J(nullptr);
                if(applied)out["effect_source"]="same_response_council_and_permanent_seats";
            }else {
                const auto actual=appliedFederation.load();
                const bool applied=r==Result::Accepted&&actual!=InvalidId&&actual==originalFederation;
                out["effect_confirmed"]=out["federation_change_confirmed"]=applied?J(true):J(nullptr);
                if(originalFederation!=InvalidId)out["federation_id"]=originalFederation;
                if(key==dm::Leave)out["federation_operation"]="leave";
                if(applied)out["federation_effect_source"]="same_response_country_and_federation_roster";
            }
        }
        if(diplomatic_agreements::Table(key)&&exact&&agreement.is_object()) {
            out["agreement_terms"]=agreement;
            if(sourceAgreement!=InvalidId)out["source_agreement_id"]=sourceAgreement;
            out["agreement_effect_observed"]=nullptr;
            const auto ref=appliedAgreement.load();
            if(r==Result::Accepted&&ref!=InvalidId) {
                out["agreement_effect_observed"]=true;
                out["active_agreement_id"]=ref;
                out["agreement_effect_source"]="same_response_active_pair_and_all_terms";
            }
        }
        if(key==diplomatic_terms::TradeKey&&exact) {
            out["action_key"]=key;
            out["trade"]=trade;
            out["trade_perspective"]="actor";
            if(ballotId) {
                const auto vote=ballotOutcome.load();
                const auto delivered=recipientId.load();
                out["trade_vote_side"]=incoming?"recipient":"actor";
                out["trade_vote_actor_id"]=country;
                out["trade_vote_recipient_id"]=recipient;
                out["trade_vote_proposal_id"]=std::to_string(ballotId);
                out["trade_vote_federation_id"]=originalFederation;
                out["trade_vote_action_key"]=BallotKey();
                out["trade_vote_date_hours_raw"]=ballotStart;
                out["trade_vote_timeout_hours_raw"]=ballotDeadline;
                out["recorded_vote"]=originalChoice<2?J(originalChoice==0):J(nullptr);
                out["trade_vote_state"]=vote==1?"passed":vote==2?"failed":vote==3?"expired_without_passage":
                    r==Result::Pending?"pending":"outcome_unknown";
                if(delivered) {
                    out["recipient_proposal_id"]=std::to_string(delivered);
                    out["recipient_timeout_hours_raw"]=incoming?selfDeadline:deadline;
                } else {
                    out["proposal_accepted"]=nullptr;
                    out["reply_source"]=vote?"native_federation_tally":"native_federation_ballot";
                    if(vote>=2)out["proposal_state"]=vote==3?"ballot_expired":"ballot_failed";
                }
            }
            out["trade_settlement_callback"]=r==Result::Accepted&&tradeSettled.load();
            out["trade_deal_registered"]=nullptr;
            if(r==Result::Accepted&&dealObserved.load()) {
                out["deal_id"]=registered.load();
                out["trade_deal_registered"]=true;
                out["trade_effect_source"]="exact_native_copy_and_both_country_lists";
            }
            out["trade_transfers_verified"]=nullptr;
            out["trade_active_terms_verified"]=nullptr;
            out["trade_has_immediate_terms"]=nullptr;
            out["trade_has_active_terms"]=nullptr;
            out["trade_registry_required"]=nullptr;
            auto proof=tradeProof.load();
            if(r==Result::Accepted&&tradeSettled.load()&&proof) {
                out["trade_has_immediate_terms"]=proof->immediate;
                out["trade_has_active_terms"]=proof->active;
                out["trade_registry_required"]=proof->active;
                if(proof->immediate&&proof->transfers)out["trade_transfers_verified"]=true;
                if(proof->active&&proof->registeredTerms)out["trade_active_terms_verified"]=true;
                if(!proof->active&&proof->transfers)out["trade_effect_source"]="same_response_immediate_transfers";
            }
        }
        if(incoming) out["response_confirmed"]=decided && exact && requested==(r==Result::Accepted);
        return out;
    }
};
using Probe=std::shared_ptr<Ticket>;
inline std::mutex registryLock;
inline std::map<Key,std::weak_ptr<Ticket>> registry;
inline thread_local std::weak_ptr<Ticket> dispatch;
inline std::atomic_bool enabled{};
inline void Clear() {
    diplomatic_ballot::Clear();
    joint_vote::Clear();
    subject_integration::Clear();
    dispatch.reset();
    std::lock_guard guard(registryLock);
    registry.clear();
}
inline bool Register(const Probe& p) {
    if(!p || !p->id) return false;
    std::lock_guard guard(registryLock);
    auto& prior=registry[p->ExactId()];
    if(auto older=prior.lock();older && older!=p) {
        // Responding to the reverse invitation creates a normal incoming
        // operation too. Observe its one native response for both receipts.
        if(older->postAsk&&p->incoming&&!p->postAsk&&older->country==p->country&&
           older->world==p->world&&older->actor==p->actor&&older->recipient==p->recipient&&
           older->key==p->key&&older->federation==p->federation&&older->deadline==p->deadline&&
           older->originalFederation==p->originalFederation&&older->result==Result::Pending)
            p->observer=older;
        else{older->Record(Result::Ambiguous);p->Record(Result::Ambiguous);return false;}
    }
    prior=p;
    return true;
}
inline Probe Bound(Key id) noexcept {
    try {
        std::lock_guard guard(registryLock);
        auto it=registry.find(id);
        if(it!=registry.end()) return it->second.lock();
    } catch(...) {}
    return {};
}
inline void Retire(const Probe& p) {
    if(!p || !p->id) return;
    if(const auto child=p->followup.load())Retire(child);
    std::lock_guard guard(registryLock);
    auto it=registry.find(p->id);
    if(it!=registry.end() && it->second.lock()==p){
        if(auto alternate=p->observer.lock();alternate&&alternate->result==Result::Pending)it->second=alternate;
        else registry.erase(it);
    }
    if(p->ballotId&&p->ballotId!=p->id) {
        auto internal=registry.find(p->ballotId);
        if(internal!=registry.end()&&internal->second.lock()==p)registry.erase(internal);
    }
    const auto forwarded=p->recipientId.load();
    if(forwarded) {
        auto destination=registry.find(forwarded);
        if(destination!=registry.end()&&destination->second.lock()==p)registry.erase(destination);
    }
}
// Re-open only an exact C-originated or C-addressed 64-bit key. No query
// of third-party offers or outgoing vote collections. Never retain the object.
inline Ptr Exact(Ptr recipient,Key key) noexcept {
    Id n{},after{};Ptr found{};
    auto list=Pointer(recipient+0x1DD0);
    if(!recipient || !list || !Read(recipient+0x1DDC,n) || n>256) return 0;
    for(Id i=0;i<n;++i) {
        auto object=Pointer(list+16*i+8);Key id{};
        if(!object || !Read(object+action::id,id)) return 0;
        if(id==key){if(found)return 0;found=object;}
    }
    return Pointer(recipient+0x1DD0)==list && Read(recipient+0x1DDC,after) && n==after?found:0;
}
inline bool Profile(Ptr b) noexcept {
    struct Site {Ptr at;Key bytes;};
    constexpr Site sites[]{
        {0x7D0AA0,0x57565510245c8948ULL},{0x7D0350,0x6c894808245c8948ULL},
        {0x7CFFB0,0x6c894808245c8948ULL},{0x7E5530,0x83485708245c8948ULL},
        {0x83EA70,0x7c894818245c8948ULL},{0x7D0F70,0x3300001ddc898b44ULL},
        {0x7D0F9B,0xc0ff0a7430503949ULL},{0x7D0B30,0x8f8b0000016887ffULL},
        {0x7D0B47,0xa6df058b304e8949ULL},{0x7D0B5D,0x486e884538468941ULL},
        {0x7D0F47,0x9c8b48fffff064e8ULL},{0x7CF4FE,0x3202eb0000159de8ULL},
        {0x7D050B,0x74c08400015020e8ULL},{0x7D012C,0x74c084000153ffe8ULL},
        {0x7C4879,0x0b888d8b4838478bULL},{0x7C4DD3,0x41ceff00079c98e8ULL},
        {0x7C482E,0x3d83480007a23de8ULL},{0x7D0017,0x48000000022843c7ULL},
        {0x7D00F2,0x48000000032843c7ULL},{0x7D0410,0x48000000022847c7ULL},
        {0x7D04D2,0x48000000032847c7ULL},{0xA510F0,0xbf13eb00002ed6bfULL},
        {0xA510F7,0xbf0ceb00002c46bfULL},{0x19870E,0x0d8d4800002ed6baULL},
        {0x1946FE,0x0d8d4800002c46baULL},{0x7D04DF,0x8d480000014890ffULL},
        {0x7D00FF,0x8d480000014890ffULL},{0xAD6210,0x8b4820ec83485340ULL},
        {0xAD6229,0x02797ee8504b8d48ULL},{0xAD622D,0x058b480002797ee8ULL},
        {0xAFDBB0,0x74894808245c8948ULL},{0xAFDBEA,0xffff25c28b10518bULL},
        {0xAFDC2C,0xf883ff418d144e8bULL},{0xAFEE5F,0x86e8ce8b4914568bULL},
        {0xAFEE65,0x9c8d4cffeede86e8ULL},{0x9ECCF0,0x5756535510245489ULL},
        {0x9ECD12,0x0f0000000138b980ULL},{0x9EDF6B,0x010000013887c641ULL}
    };
    for(auto s:sites) if(!b || Pointer(b+s.at)!=s.bytes) return false;
    return true;
}
inline Key Next(const Ticket& p,Id serial) noexcept {
    return serial==InvalidId?0:(Key(serial+1)<<32)|p.recipient;
}
inline bool Queued(Ticket& p,Ptr country,Id before) noexcept {
    Id now{};
    if(!p.Live() || !Read(p.world+0x168,now) || now!=before+1 || !now) return false;
    const auto key=Next(p,before);
    return p.Assign(Exact(country,key),key);
}
#ifdef M56_PRODUCTION
inline Ptr image{};
using Send=bool(*)(Ptr,Ptr);
using Reply=bool(*)(Ptr,Key,bool);
using Check=bool(*)(Ptr);
using Erase=Ptr(*)(Ptr,Id,Id);
inline Send send{};
inline Reply response{},instant{};
inline Check check{};
inline Erase erase{};
struct Frame {Ticket* ticket;Ptr country,object,site;bool accept;Ticket* observer{};};
inline thread_local Frame* current{};
inline thread_local Key sending{};
inline thread_local const Probe* forwarding{};
inline thread_local Frame* settling{};
inline void(*peace)(Ptr,bool){};
inline void(*endWar)(Ptr,Id){};
inline void(*applyDeal)(Ptr){};
inline Ptr(*createDeal)(Ptr,Ptr,Ptr){};
inline Id(*tally)(Ptr,Ptr,bool){};
inline Id BallotResult(Ptr issuer,Ptr ballot,bool timeout) {
    const auto site=reinterpret_cast<Ptr>(_ReturnAddress());
    const auto result=tally(issuer,ballot,timeout);
    if(enabled&&(site==image+0xAFFF37||site==image+0x7C50FC)) {
        diplomatic_ballot::Tally(image,issuer,ballot,result,site==image+0x7C50FC);
        joint_vote::Tally(image,issuer,ballot,result,site==image+0x7C50FC);
        const auto object=Pointer(ballot+8);
        Key key{};
        if(result&&object&&(Pointer(object)==image+diplomatic_federation::InviteTable||
           Pointer(object)==image+diplomatic_terms::TradeTable||Pointer(object)==image+diplomatic_ballot::AcceptTradeTable||
           !dm::BallotKey(image,object).empty())&&Read(object+action::id,key))
            if(auto ticket=Bound(key)){
                if(ticket->postAsk)ticket->ReverseTally(issuer,object,key,result);
                else ticket->InvitationTally(key);
            }
    }
    return result;
}
inline thread_local Frame* trading{};
inline void TradeSettlement(Ptr terms) {
    auto prior=trading;
    const auto site=reinterpret_cast<Ptr>(_ReturnAddress());
    trading=enabled&&current&&current->ticket&&current->accept&&terms==current->object+0x50&&
        current->ticket->key==diplomatic_terms::TradeKey&&
        site==image+(current->ticket->incoming&&current->ticket->ballotId?0xAEE00E:0xAED4BF)&&
        current->ticket->Match(current->object,current->ticket->ExactId(),3)
        ?current:nullptr;
    __try {
        if(trading)trading->ticket->BeforeTrade(trading->object);
        applyDeal(terms);
        if(trading&&trading==current)trading->ticket->AfterTrade(trading->object);
    } __finally {
        if(trading)trading->ticket->tradeCapture.reset();
        trading=prior;
    }
}
inline Ptr TradeCreated(Ptr world,Ptr output,Ptr terms) {
    const auto observe=enabled&&current&&trading==current&&current->ticket&&current->ticket->world==world&&
        terms==current->object+0x50&&reinterpret_cast<Ptr>(_ReturnAddress())==image+0x7069C9;
    const auto result=createDeal(world,output,terms);
    Id deal{};
    if(observe&&output&&result==output&&Read(output,deal))current->ticket->RegisterTrade(current->object,deal);
    return result;
}
inline void Settle(Ptr terms,bool mode) {
    auto prior=settling;
    settling=enabled && current && current->ticket && current->accept && terms==current->object+0x50 &&
        reinterpret_cast<Ptr>(_ReturnAddress())==image+0xAD6232?current:nullptr;
    __try {peace(terms,mode);}
    __finally {settling=prior;}
}
inline void EndWar(Ptr war,Id term) {
    const auto ticket=enabled && current && settling==current &&
        reinterpret_cast<Ptr>(_ReturnAddress())==image+0xAFEE6A?current->ticket:nullptr;
    const auto start=ticket?ticket->BeforeEnd(current->object,war,term):0;
    endWar(war,term);
    if(start) ticket->AfterEnd(start);
}
inline bool Original(Reply fn,Ptr country,Key key,bool accept,Frame& frame) {
    auto prior=current;current=&frame;
    __try {return fn(country,key,accept);}
    __finally {current=prior;}
}
inline bool Respond(Ptr country,Key key,bool accept) {
    auto p=enabled?Bound(key):Probe{};
    auto object=p && p->Live() && diplomacy::relations::Country(image,p->recipient)==country?Exact(country,key):0;
    Frame frame{p && p->Match(object,key,1)?p.get():nullptr,country,object,image+0x7D0510,accept};
    auto other=frame.ticket?p->observer.lock():Probe{};
    if(other&&other->postAsk&&other->Match(object,key,1))frame.observer=other.get();
    if(accept&&frame.observer)frame.observer->BeforeInvitation();
    if(accept&&frame.ticket)frame.ticket->BeforeInvitation();
    const bool success=Original(response,country,key,accept,frame);
    // 7D048A can consume this exact inbox entry by creating a new vote.
    // The old object was destroyed inside the callback. Never re-open it.
    if(success&&accept&&frame.ticket&&p->incoming&&p->key==diplomatic_terms::TradeKey&&
       p->ObserveInvitationBallot())try {
        if(!Register(p))p->Record(Result::Ambiguous);
    }catch(...){p->Record(Result::Lost);}
    return success;
}
inline bool Immediate(Ptr country,Ptr object,bool accept) {
    auto p=forwarding?*forwarding:dispatch.lock();
    bool eligible=enabled && reinterpret_cast<Ptr>(_ReturnAddress())==image+0x7D0F4C &&
        p && sending && (!p->incoming||(forwarding&&p->ballotId&&p->key==diplomatic_terms::TradeKey))&&
        p->sent && p->Assign(object,sending,true);
    Frame frame{eligible?p.get():nullptr,country,object,image+0x7D0131,accept};
    if(accept&&frame.ticket)frame.ticket->BeforeInvitation();
    return Original(instant,country,object,accept,frame);
}
inline bool CheckTerminal(Ptr country) {
    // Both call sites follow the selected virtual action and precede the
    // native destructor. No action pointer survives the enclosing callback.
    if(enabled && current && current->ticket && current->country==country &&
        current->site==reinterpret_cast<Ptr>(_ReturnAddress())){
        current->ticket->Final(current->object,current->accept);
        if(current->observer)current->observer->Final(current->object,current->accept);
    }
    return check(country);
}
inline bool WithId(Ptr country,Ptr object,Key id,const Probe* invitation=nullptr) {
    const auto prior=sending;
    const auto old=forwarding;
    sending=id;forwarding=invitation;
    __try {return send(country,object);}
    __finally {sending=prior;forwarding=old;}
}
struct ReverseFrame {const Probe* ticket;Ptr object;};
inline thread_local ReverseFrame* reversing{};
inline Send makeRequest{};
inline bool RequestCall(Ptr issuer,Ptr object,ReverseFrame& frame){
    auto prior=reversing;reversing=&frame;
    __try{return makeRequest(issuer,object);}
    __finally{reversing=prior;}
}
// The two acceptance handlers set post_ask and pass the invitation to
// 7CECC0. Capture that call only. A later unsolicited invitation, a
// coincident application and even the same pair's next ballot are distinct.
inline bool RequestSent(Ptr issuer,Ptr object){
    const auto site=reinterpret_cast<Ptr>(_ReturnAddress());
    auto original=enabled&&current&&current->accept?current->ticket:nullptr;
    Probe child;
    Id serial{};
    if(original&&original->requestBefore&&
       ((site==image+0xADAD52&&original->key==dq::Join)||(site==image+0xAE0AAD&&original->key==dq::Associate))&&
       original->requestBefore->other==issuer&&original->Match(current->object,original->ExactId(),3)&&
       !original->followup.load()&&Read(original->world+0x168,serial)&&serial!=InvalidId)try{
        J terms;
        const auto key=dq::Reply(original->key);
        if(dm::ForwardTerms(image,object,original->recipient,original->actor,key,terms,true)&&
           terms.value("post_ask",false)){
            child=std::make_shared<Ticket>();
            child->base=image;child->world=original->world;child->idler=original->idler;child->paired=original->paired;
            child->country=original->country;child->actor=original->recipient;child->recipient=original->actor;
            child->postAsk=true;child->key=key;child->federation=std::move(terms);
            child->originalFederation=original->requestBefore->federation;
        }
    }catch(...){child.reset();}
    if(!child)return makeRequest(issuer,object);
    ReverseFrame frame{&child,object};
    const bool accepted=RequestCall(issuer,object,frame);
    try{
        if(!accepted||!original->Live()||!child->Live())return accepted;
        if(!child->sent){
            // 7D1161 increments one global serial for a vote. Its low
            // half is the issuer. Do not read any foreign ballot list.
            if(!diplomatic_terms::Is(child->world+0x168,serial+1)||!tally)return accepted;
            child->id=child->ballotId=(Key(serial+1)<<32)|child->actor;
            child->sent=true;
        }
        if(child->id&&child->id!=original->id&&
           (child->result!=Result::Pending||Register(child)))original->followup=child;
    }catch(...){child->Record(Result::Lost);}
    return accepted;
}
inline bool Created(Ptr country,Ptr actionPtr) {
    const auto origin=reinterpret_cast<Ptr>(_ReturnAddress());
    if(enabled&&origin==image+0x7CF503&&reversing&&reversing->object==actionPtr){
        const auto child=*reversing->ticket;
        Id before{};
        if(child&&!child->sent&&child->Live()&&dm::Country(image,child->recipient)==country&&
           Read(child->world+0x168,before)&&before!=InvalidId){
            child->sent=true;
            const bool delivered=WithId(country,actionPtr,Next(*child,before),&child);
            if(delivered&&!child->id)Queued(*child,country,before);
            if(!delivered||!child->id)child->Record(Result::Lost);
            return delivered;
        }
    }
    if(enabled&&(origin==image+0xAFFF89||origin==image+0x7C51C5)&&
       (Pointer(actionPtr)==image+diplomatic_federation::InviteTable||
        Pointer(actionPtr)==image+diplomatic_terms::TradeTable||Pointer(actionPtr)==image+diplomatic_ballot::AcceptTradeTable||
        !dm::BallotKey(image,actionPtr).empty())) {
        Key original{};Id before{};
        auto ticket=Read(actionPtr+action::id,original)?Bound(original):Probe{};
        if(!ticket||!ticket->Forwardable(country,actionPtr)||!Read(ticket->world+0x168,before))
            return WithId(country,actionPtr,0);
        const bool delivered=WithId(country,actionPtr,Next(*ticket,before),&ticket);
        if(delivered&&!ticket->recipientId.load())Queued(*ticket,country,before);
        try {
            if(!delivered||!ticket->recipientId.load()||!Register(ticket))ticket->Record(Result::Lost);
        } catch(...) {ticket->Record(Result::Lost);}
        return delivered;
    }
    if(enabled&&(origin==image+0xAFFF89||origin==image+0x7C51C5)&&
       (Pointer(actionPtr)==image+diplomatic_federation::LawTable||
        Pointer(actionPtr)==image+diplomatic_federation::TypeTable)) {
        const bool delivered=WithId(country,actionPtr,0);
        if(delivered)diplomatic_ballot::Applied(image,actionPtr);
        return delivered;
    }
    auto p=dispatch.lock();Id serial{},actor{},to{};
    const bool within=enabled && p && !p->incoming && !p->sent && p->Live() &&
        reinterpret_cast<Ptr>(_ReturnAddress())==image+0x7CF503 &&
        Read(actionPtr+action::actor,actor) && actor==p->actor &&
        Read(actionPtr+action::recipient,to) && to==p->recipient &&
        diplomacy::relations::Country(image,to)==country && Read(p->world+0x168,serial);
    if(!within) return WithId(country,actionPtr,0);
    p->sent=true;
    const bool result=WithId(country,actionPtr,Next(*p,serial));
    if(!p->id && result) Queued(*p,country,serial);
    return result;
}
inline Ptr Removed(Ptr list,Id first,Id last) {
    const Ptr site=reinterpret_cast<Ptr>(_ReturnAddress());
    const bool timeout=site==image+0x7C4DD8;
    if(enabled && (timeout || site==image+0x7C4833) && first<256 && last==first+1) {
        auto object=Pointer(Pointer(list+8)+16*first+8);
        Key key{};
        if(object && Read(object+action::id,key)) if(auto p=Bound(key); p && p->Live() &&
            diplomacy::relations::Country(image,p->recipient)+0x1DC8==list && Exact(list-0x1DC8,key)==object)
            p->Removal(object,timeout);
    }
    return erase(list,first,last);
}
struct Hook { Ptr at;void* callback;void** previous; };
inline Hook hooks[]{
    {0x7D0AA0,reinterpret_cast<void*>(&Created),reinterpret_cast<void**>(&send)},
    {0x7D0350,reinterpret_cast<void*>(&Respond),reinterpret_cast<void**>(&response)},
    {0x7CFFB0,reinterpret_cast<void*>(&Immediate),reinterpret_cast<void**>(&instant)},
    {0x7E5530,reinterpret_cast<void*>(&CheckTerminal),reinterpret_cast<void**>(&check)},
    {0x83EA70,reinterpret_cast<void*>(&Removed),reinterpret_cast<void**>(&erase)},
    {0xAFDBB0,reinterpret_cast<void*>(&Settle),reinterpret_cast<void**>(&peace)},
    {0x9ECCF0,reinterpret_cast<void*>(&EndWar),reinterpret_cast<void**>(&endWar)}
};
inline Hook tradeHooks[]{
    {0x706740,reinterpret_cast<void*>(&TradeSettlement),reinterpret_cast<void**>(&applyDeal)},
    {0x308380,reinterpret_cast<void*>(&TradeCreated),reinterpret_cast<void**>(&createDeal)}
};
inline void Remove() noexcept {
    enabled=false;
    subject_integration::Remove();
    if(makeRequest)MH_DisableHook(reinterpret_cast<void*>(image+0x7CECC0));
    if(tally)MH_DisableHook(reinterpret_cast<void*>(image+0x813B80));
    for(auto& h:tradeHooks) if(*h.previous) MH_DisableHook(reinterpret_cast<void*>(image+h.at));
    for(auto& h:hooks) if(*h.previous) MH_DisableHook(reinterpret_cast<void*>(image+h.at));
}
inline bool Install(Ptr b) noexcept {
    if(enabled) return image==b;
    if(!Profile(b)) return false;
    image=b;
    for(auto& h:hooks) {
        auto target=reinterpret_cast<void*>(b+h.at);
        if(MH_CreateHook(target,h.callback,h.previous)!=MH_OK || MH_EnableHook(target)!=MH_OK) {
            Remove();return false;
        }
    }
    // Optional attribution never takes down existing response/peace hooks.
    if(diplomatic_terms::Profile(b)&&Pointer(b+0x706740)==0x6C894810245C8948ULL&&
       Pointer(b+0x308380)==0x28EC834857415641ULL&&Pointer(b+0xAED4B6)==0xC19281E8504B8D48ULL&&
       Pointer(b+0x7069C4)==0x24848BFFC019B7E8ULL&&Pointer(b+0x706A19)==0x854D000002508A89ULL&&
       Pointer(b+0x706A6E)==0x948D48001086ADE8ULL&&Pointer(b+0x706A7E)==0x1D8B480010869DE8ULL) {
        for(auto& h:tradeHooks) {
            auto target=reinterpret_cast<void*>(b+h.at);
            if(MH_CreateHook(target,h.callback,h.previous)!=MH_OK||MH_EnableHook(target)!=MH_OK) {
                for(auto& installed:tradeHooks)if(*installed.previous)
                    MH_DisableHook(reinterpret_cast<void*>(b+installed.at));
                break;
            }
        }
    }
    if(diplomatic_federation::Profile(b)&&Pointer(b+0x813B80)==0x5489481824448844ULL&&
       Pointer(b+0x7C50F7)==0xE08B440004EA84E8ULL&&Pointer(b+0xAFFF32)==0x85E88BFFD13C49E8ULL&&
       Pointer(b+0x7C51C0)==0x8548900000B8DBE8ULL&&Pointer(b+0xAFFF84)==0x854890FFCD0B17E8ULL) {
        auto target=reinterpret_cast<void*>(b+0x813B80);
        if(MH_CreateHook(target,reinterpret_cast<void*>(&BallotResult),reinterpret_cast<void**>(&tally))==MH_OK)
            MH_EnableHook(target);
    }
    subject_integration::Install(b);
    if(Pointer(b+0x7CECC0)==0x57565508245C8948ULL&&Pointer(b+0x7D1161)==0x8E8B0000016886FFULL&&
       Pointer(b+0x7D1177)==0xA0AF058B304F8948ULL&&Pointer(b+0x7D1190)==0x012847C7014847C6ULL&&
       Pointer(b+0x7CF413)==0x7FEB9000001CD8E8ULL&&Pointer(b+0x7CF428)==0xE901B000001CC3E8ULL&&
       Pointer(b+0x7CF494)==0x8B489000001C57E8ULL&&Pointer(b+0x7CF505)==0x0100249C8B48C032ULL){
        auto target=reinterpret_cast<void*>(b+0x7CECC0);
        if(MH_CreateHook(target,reinterpret_cast<void*>(&RequestSent),reinterpret_cast<void**>(&makeRequest))==MH_OK)
            MH_EnableHook(target);
    }
    enabled=true;
    return true;
}
#endif
}
