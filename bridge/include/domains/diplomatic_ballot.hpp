#pragma once
#include "domains/diplomatic_federation.hpp"
#include "domains/diplomatic_membership.hpp"
#include "domains/diplomacy_read.hpp"
#include <charconv>
#include <mutex>
#include <deque>

// Only ballots visible to an actual member in the electorate are subscribed.
// 7D1171 uses the proposing country's full reference as the low word. This
// is different from the recipient-addressed, non-voting inbox.
namespace ai_player::diplomatic_ballot {
namespace df=diplomatic_federation;
namespace dm=diplomatic_membership;
namespace dt=diplomatic_terms;
namespace action=sdk::ent::CDiplomaticAction;
using dt::Ptr;
using dt::Id;
using dt::J;
using dt::Pointer;
using dt::Read;
using dt::InvalidId;
using Key=std::uint64_t;
inline constexpr Ptr AcceptTradeTable=0x25a6a88;
inline constexpr Id AcceptTradeToken=0x474d;
inline constexpr std::string_view AcceptTradeKey="action_accept_trade_deal_vote";
inline bool TradeAction(std::string_view key)noexcept{return key==dt::TradeKey||key==AcceptTradeKey;}
// A recipient who accepts a proposal may first need an internal vote.
// 7D0043 and 7D043C construct a distinct diplomatic action addressed to
// the accepter itself. The embedded deal, copied at 7D006B/7D0464,
// retains the original two parties, without the offer's replacement field.
inline bool TradeProfile(Ptr b)noexcept{
    const auto table=b+AcceptTradeTable;
    return dt::Profile(b)&&Pointer(table+0x10)==b+0xaedf00&&Pointer(table+0x20)==b+0xaedf50&&
        Pointer(table+0x50)==b+0xaee180&&Pointer(table+0x78)==b+0xacf7f0&&
        Pointer(table+0xc0)==b+0xaeddb0&&Pointer(table+0x148)==b+0xaedf70&&
        Pointer(b+dt::TradeTable+0xc0)==b+0xaeddb0&&Pointer(b+0x7d0043)==0x4c8d480000474dbaULL&&
        Pointer(b+0x7d006b)==0x468d48002ff490e8ULL&&Pointer(b+0x7d0099)==0x74c0840031dd12e8ULL&&
        Pointer(b+0x7d00aa)==0x038b48ffffec11e8ULL&&Pointer(b+0x7d043c)==0x4c8d480000474dbaULL&&
        Pointer(b+0x7d0464)==0x20468b002ff097e8ULL&&Pointer(b+0x7d048a)==0x078b48ffffe831e8ULL&&
        Pointer(b+0xacf500)==0x4c894810245c8948ULL&&Pointer(b+0xacf552)==0x880000024883b60fULL&&
        Pointer(b+0xaeddb0)==0x8b4820ec83485340ULL&&Pointer(b+0xaeddfd)==0xfd488d000d9c4ee8ULL&&
        Pointer(b+0xbc7a50)==0x74894808245c8948ULL&&Pointer(b+0xaee180)==0x4828ec8348565540ULL&&
        Pointer(b+0x7d0479)==0x74c0840031d932e8ULL&&Pointer(b+0x7d04b4)==0x48fffffef5e901b0ULL&&
        Pointer(b+0xaedf70)==0x83485710245c8948ULL&&Pointer(b+0xaee005)==0xc18732e8504b8d48ULL;
}
inline bool TradeDetails(Ptr b,Ptr object,Id issuer,Id target,Id viewer,J& terms){
    const auto vt=Pointer(object),definition=Pointer(object+0x40);
    const bool accepting=vt==b+AcceptTradeTable;
    if(!TradeProfile(b)||!definition||(!accepting&&vt!=b+dt::TradeTable)||
       !dt::Is(definition+0x88,accepting?AcceptTradeToken:dt::TradeToken)||
       engine::DefinitionKey(definition)!=(accepting?AcceptTradeKey:dt::TradeKey)||
       !dt::Is(object+action::actor,issuer)||!dt::Is(object+action::recipient,target))return false;
    Id from=issuer,to=target;
    J trade;
    if(accepting){
        const auto deal=object+0x50;
        Id first{},second{};
        if(issuer!=target||(Pointer(deal)!=b+dt::TradeObject&&Pointer(deal)!=b+0x252d2a0)||
           !dt::Is(deal+dt::deal::killed,std::uint8_t{})||
           !Read(deal+dt::deal::first+dt::side::country,first)||
           !Read(deal+dt::deal::second+dt::side::country,second)||(first!=issuer&&second!=issuer))return false;
        from=first==issuer?second:first;
        if(!dt::Contract(b,deal,from,to,trade))return false;
    }else if(!dt::Offer(b,object,from,to,trade))return false;
    const auto other=accepting?from:to;
    if((other!=viewer&&!diplomacy::Known(b,viewer,other))||Pointer(object)!=vt||Pointer(object+0x40)!=definition)return false;
    terms={{"trade_actor_id",from},{"trade_recipient_id",to},{"trade",std::move(trade)}};
    return true;
}

inline bool Parse(const std::string& text,Id proposer,Key& key) noexcept {
    if(text.empty()||text.size()>20||text.front()=='0')return false;
    const auto end=text.data()+text.size();
    const auto parsed=std::from_chars(text.data(),end,key);
    return parsed.ec==std::errc{}&&parsed.ptr==end&&Id(key)==proposer&&Id(key>>32)!=0;
}
struct Roster {
    Ptr actor{},data{};
    Id count{};
    bool Open(Ptr country) noexcept {
        actor=country;
        return actor&&Read(actor+0x1E0C,count)&&count<=256&&Read(actor+0x1E00,data)&&(!count||data);
    }
    Ptr At(Id i) const noexcept {return i<count?data+0x30*i:0;}
    bool Stable() const noexcept {return dt::Is(actor+0x1E0C,count)&&dt::Is(actor+0x1E00,data);}
};
inline bool BallotTable(Ptr b,Ptr object)noexcept {
    const auto vt=Pointer(object);
    return b&&object&&(vt==b+df::LawTable||vt==b+df::TypeTable||vt==b+df::InviteTable||
        vt==b+dt::TradeTable||vt==b+AcceptTradeTable||
        !dm::BallotKey(b,object).empty());
}
struct Ballot {
    Ptr proposal{},object{},law{};
    Id proposer=InvalidId,target=InvalidId,deadline{},start{},choice=InvalidId;
    Key key{};
    std::string lawKey;
    std::string_view actionKey=df::LawKey;
    J federation=nullptr;
    Id affirmative{},negative{},pending{};
    bool Open(const df::Membership& m,Id issuer,Ptr at) {
        proposal=at;proposer=issuer;
        object=Pointer(at+8);
        if(!at||!BallotTable(m.base,object)||
           !dt::Is(object+action::waiting_for_vote,std::uint8_t{1})||!dt::Is(object+action::type,Id{1})||
           !dt::Is(object+action::actor,issuer)||!Read(object+action::id,key)||Id(key)!=issuer||!Id(key>>32)||
           !Read(object+action::recipient,target)||!Read(object+action::timeout,deadline)||!Read(at+0x10,start))return false;
        if(Pointer(object)==m.base+dt::TradeTable||Pointer(object)==m.base+AcceptTradeTable){
            actionKey=Pointer(object)==m.base+dt::TradeTable?dt::TradeKey:AcceptTradeKey;
            if(!TradeDetails(m.base,object,issuer,target,m.member,federation))return false;
        }else if(const auto membership=dm::BallotKey(m.base,object);!membership.empty()) {
            actionKey=membership;
            if(target==issuer||(target!=m.member&&!diplomacy::Known(m.base,m.member,target))||
               !dm::Offer(m.base,object,issuer,target,actionKey,federation,true))return false;
            bool linked{};
            const auto list=actionKey==dm::Kick?df::fed::members:df::fed::associates;
            if(!dm::Member(m.object+list,target,linked)||linked!=(actionKey!=dm::Associate))return false;
        } else if(Pointer(object)==m.base+df::InviteTable) {
            actionKey=df::InviteKey;
            if(target==issuer||!diplomacy::Known(m.base,m.member,target)||
               !df::Offer(m.base,object,issuer,target,actionKey,federation,true))return false;
        } else if(Pointer(object)==m.base+df::TypeTable) {
            actionKey=df::TypeKey;
            std::vector<Id> members;
            if(target==issuer||!dt::Array(m.object+df::fed::members,4096,members)||
               std::count(members.begin(),members.end(),target)!=1||
               !df::Offer(m.base,object,issuer,target,actionKey,federation,true))return false;
        } else {
            const auto definition=Pointer(object+0x40);
            dt::Registry db;Id i{};
            if(target!=m.leader||!Read(object+0x50,law)||!law||!definition||!dt::Is(definition+0x88,df::LawToken)||
               engine::DefinitionKey(definition)!=df::LawKey||
               !db.Open(m.base,sdk::glob::TGameDatabase_CFederationLawDatabase_pInstance)||
               !Read(law+8,i)||db.At(i)!=law)return false;
            lawKey=db.Name(i);
            if(lawKey.empty()||!db.Stable())return false;
        }
        // 3523A5 initializes each of the 16-byte votes to 2. A54B99
        // stores (1 xor input), so support=true becomes zero.
        struct Entry { Ptr table;Id voter,answer; };
        static_assert(sizeof(Entry)==16);
        std::vector<Entry> votes;
        if(!dt::Array(at+0x18,4096,votes)||votes.empty())return false;
        std::set<Id> seen;
        for(const auto& vote:votes) {
            if(vote.voter==InvalidId||vote.answer>2||!seen.insert(vote.voter).second)return false;
            if(vote.voter==m.member)choice=vote.answer;
            if(vote.answer==0)++affirmative;
            else if(vote.answer==1)++negative;
            else ++pending;
        }
        return (choice<=2||m.member==issuer)&&Pointer(at+8)==object&&dt::Is(object+action::id,key)&&m.Stable();
    }
    bool Fits(bool paired)const{
        return !paired||!TradeAction(actionKey)||federation.dump().size()<=dt::MaxPairedDraftBytes;
    }
    J Row(const df::Membership& m,bool permission) const {
        J row={{"federation_id",m.id},{"federation_vote",true},{"proposal_id",std::to_string(key)},
            {"actor_id",proposer},{"recipient_id",target},{"voter_id",m.member},{"action_key",actionKey},
            {"terms_complete",true},{"proposal_date_hours_raw",start},{"timeout_hours_raw",deadline},
            {"support_count",affirmative},{"oppose_count",negative},{"unanswered_count",pending},
            {"count_scope","countries_not_vote_weight"},{"recorded_vote",choice>=2?J(nullptr):J(choice==0)},
            {"in_electorate",choice<=2},
            {"federation_vote_state","pending"},{"vote_permitted_by_agreement",permission},
            {"can_vote",choice==2&&permission}};
        if(actionKey==df::LawKey)row.update({{"law_key",lawKey},{"law_change_confirmed",nullptr}});
        else if(TradeAction(actionKey))row.update({{"federation",federation},{"trade_perspective","actor"},
            {"trade_vote_side",actionKey==dt::TradeKey?"actor":"recipient"},{"trade_settlement_confirmed",nullptr}});
        else row.update({{"federation",federation},{"federation_change_confirmed",nullptr}});
        return row;
    }
};
inline Ptr Issuer(const df::Membership& m,Id id) {
    std::vector<Id> ids;
    if(!dt::Array(m.object+df::fed::members,4096,ids)||std::count(ids.begin(),ids.end(),id)!=1)return 0;
    const auto actor=engine::Resolve(m.base,sdk::db::CCountry,sdk::rt::CCountry_id,id);
    return actor&&dt::Is(actor+df::country::federation,m.id)?actor:0;
}
inline bool Exact(const df::Membership& m,Key id,Ballot& out) {
    Roster list;
    if(!list.Open(Issuer(m,Id(id))))return false;
    Ptr found{};
    for(Id i=0;i<list.count;++i) {
        const auto proposal=list.At(i),actionPtr=Pointer(proposal+8);
        Key other{};
        if(!actionPtr||!Read(actionPtr+action::id,other))return false;
        if(other!=id)continue;
        if(found)return false;
        found=proposal;
    }
    return found&&out.Open(m,Id(id),found)&&out.key==id&&list.Stable();
}
struct Record {
    Ptr world{};
    Key key{};
    Id member{},federation{},start{},timeout{},answer=InvalidId,result{};
    bool applied{};
    std::string law;
    Id recipient=InvalidId;
    std::string_view actionKey=df::LawKey;
    J terms=nullptr;
    bool deadlineTally{};
    bool Matches(Ptr w,Id c,Key k) const noexcept {return world==w&&member==c&&key==k;}
    bool Binds(const df::Membership& m,const Ballot& b) const {
        return m.id==federation&&b.key==key&&b.start==start&&b.deadline==timeout&&b.lawKey==law&&
            b.target==recipient&&b.actionKey==actionKey&&b.federation==terms;
    }
    bool ExactTerms(const J& expected)const {
        if(!expected.contains("recipient_id")||expected.at("recipient_id")!=recipient||
           (expected.contains("action_key")&&expected.at("action_key")!=std::string(actionKey)))return false;
        if(actionKey==df::LawKey)return !law.empty()&&expected.contains("law_key")&&expected.at("law_key")==law;
        return expected.contains("federation")&&expected.at("federation")==terms;
    }
};
inline std::mutex gate;
inline std::deque<Record> tracked;
inline void Clear() {
    std::lock_guard lock(gate);
    tracked.clear();
}
inline void Watch(Ptr world,const df::Membership& m,const Ballot& b) {
    std::lock_guard lock(gate);
    for(auto& old:tracked)if(old.Matches(world,m.member,b.key)) {
        if(old.Binds(m,b)&&!old.result)old.answer=b.choice;
        return;
    }
    if(tracked.size()>=256)tracked.pop_front();
    tracked.push_back({world,b.key,m.member,m.id,b.start,b.deadline,b.choice,0,false,b.lawKey,
        b.target,b.actionKey,b.federation});
}
inline bool Get(Ptr world,Id c,Key key,Record& result) {
    std::lock_guard lock(gate);
    for(const auto& item:tracked)if(item.Matches(world,c,key)){result=item;return true;}
    return false;
}
inline void Tally(Ptr b,Ptr owner,Ptr proposal,Id outcome,bool deadline) noexcept {
    // AFFF32 and 7C50F7 call 813B80 before detaching the action.
    // AFFF71 / 7C517A forward only result 1 to the native recipient.
    try {
        if(outcome>2)return;
        const auto actionPtr=Pointer(proposal+8),world=Pointer(b+sdk::glob::g_CurrentGameState);
        Key key{};
        if(!world||!BallotTable(b,actionPtr)||!Read(actionPtr+action::id,key)||
           !dt::Is(owner+sdk::rt::CCountry_id,Id(key)))return;
        std::lock_guard lock(gate);
        for(auto& item:tracked)if(item.world==world&&item.key==key&&!item.result) {
            const auto actor=engine::Resolve(b,sdk::db::CCountry,sdk::rt::CCountry_id,item.member);
            df::Membership m;Ballot ballot;
            if(!m.Open(b,actor,item.member)||!ballot.Open(m,Id(key),proposal)||!item.Binds(m,ballot))continue;
            item.answer=ballot.choice;item.result=outcome;item.deadlineTally=deadline;
        }
    } catch(...) {}
}
inline void Applied(Ptr b,Ptr actionPtr) noexcept {
    try {
        Key key{};
        const auto world=Pointer(b+sdk::glob::g_CurrentGameState);
        if(!world||!BallotTable(b,actionPtr)||!Read(actionPtr+action::id,key))return;
        std::lock_guard lock(gate);
        for(auto& item:tracked)if(item.world==world&&item.key==key&&item.result==1&&!item.applied) {
            df::Membership m;df::Laws laws;Id category{};
            const auto law=Pointer(actionPtr+0x50);
            const auto actor=engine::Resolve(b,sdk::db::CCountry,sdk::rt::CCountry_id,item.member);
            if(!m.Open(b,actor,item.member)||m.id!=item.federation||!dt::Is(actionPtr+action::recipient,item.recipient)||
               !dt::Is(actionPtr+action::actor,Id(key))||!dt::Is(actionPtr+action::timeout,item.timeout))continue;
            if(item.actionKey==df::TypeKey) {
                J terms;
                if(df::Offer(b,actionPtr,Id(key),item.recipient,item.actionKey,terms,true)&&terms==item.terms&&
                   df::AppliedType(m,terms))item.applied=true;
            } else if(Pointer(actionPtr)==b+df::LawTable&&m.leader==item.recipient&&laws.Open(m)&&
                laws.Identity(law,category)&&laws.Selected(category)==law&&engine::DefinitionKey(law)==item.law)item.applied=true;
        }
    } catch(...) {}
}
inline void Describe(const Record& r,J& row) {
    row["proposal_id"]=std::to_string(r.key);
    row["federation_id"]=r.federation;
    row["action_key"]=r.actionKey;
    row["recipient_id"]=r.recipient;
    row["recorded_vote"]=r.answer<2?J(r.answer==0):J(nullptr);
    row["proposal_date_hours_raw"]=r.start;
    row["timeout_hours_raw"]=r.timeout;
    row["federation_vote_state"]=r.result==1?"passed":r.result==2?(r.deadlineTally?"expired_without_passage":"failed"):"pending";
    if(r.result)row["federation_tally_source"]=r.deadlineTally?"native_deadline_tally":"native_ballot_tally";
    if(r.actionKey==df::LawKey) {
        row["law_key"]=r.law;
        row["law_change_confirmed"]=r.applied?J(true):J(nullptr);
        if(r.applied)row["law_effect_source"]="same_passed_ballot_native_delivery_and_law_map";
    } else if(TradeAction(r.actionKey)){
        row.update({{"federation",r.terms},{"trade_perspective","actor"},
            {"trade_vote_side",r.actionKey==dt::TradeKey?"actor":"recipient"},{"trade_settlement_confirmed",nullptr}});
    } else {
        row["federation"]=r.terms;
        row["federation_change_confirmed"]=r.applied?J(true):J(nullptr);
        if(r.applied&&r.actionKey==df::TypeKey&&r.terms.contains("type_key")) {
            row["federation_type"]=r.terms.at("type_key");
            row["federation_effect_source"]="same_passed_ballot_native_delivery_type_and_name";
        }
    }
}
} // namespace ai_player::diplomatic_ballot
