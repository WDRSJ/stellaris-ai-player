#pragma once
#include "domains/diplomatic_ballot.hpp"
#include "domains/war_actions.hpp"
#include <map>

// CDeclareWarAction 7CF434..7CF494 copies its explicit attackers into
// the vote roster, adds the proposer and calls the usual 7D10F0 issuer.
// A ballot and a war are different observations. Do not infer either
// willingness or final participation from a missing offer or a timer.
namespace ai_player::joint_vote {
namespace dt=diplomatic_terms;
namespace act=sdk::ent::CDiplomaticAction;
using dt::Ptr;
using dt::Id;
using dt::J;
using dt::Pointer;
using dt::Read;
using dt::InvalidId;
using Key=diplomatic_ballot::Key;
constexpr auto Serial=sdk::ent::CGameState::last_diplo_action_id;
static_assert(Serial==0x168&&sdk::rt::CGameState_date_hours==0xC0);

struct Record {
    Ptr world{},owner{};
    Key id{};
    Id start{},deadline{},target{};
    std::string goal,cb;
    std::vector<Id> invited;
    J result;
    bool Matches(const J& p) const {
        return p.at("target_country_id")==target&&p.at("war_goal")==goal&&
            p.at("casus_belli")==cb&&p.at("invited_attacker_ids")==invited;
    }
};
inline std::mutex guard;
inline std::deque<Record> watched;
inline void Clear(){
    std::lock_guard lock(guard);
    watched.clear();
}

// Called immediately before executing this particular declaration.
// 7D1161..7D1177 combines the next global serial and full issuer ref.
// 2E3D83..2E3D8D serializes that counter as game state token 2F04.
inline bool Begin(Ptr b,Id c,const J& p,J& before) noexcept {
    try {
        if(!p.contains("invited_attacker_ids")||p.at("invited_attacker_ids").empty()||
           !b||c==InvalidId||Pointer(b+0x7CF438)!=0x2D7F00000088B881ULL||
           Pointer(b+0x7CF45F)!=0x4C000000848E8B44ULL||Pointer(b+0x7CF494)!=0x8B489000001C57E8ULL||
           Pointer(b+0x7D1161)!=0x8E8B0000016886FFULL||Pointer(b+0x7D1177)!=0xA0AF058B304F8948ULL||
           Pointer(b+0x7D1190)!=0x012847C7014847C6ULL)return false;
        const auto world=Pointer(b+sdk::glob::g_CurrentGameState);
        Id serial{},start{};
        if(!world||!Read(world+Serial,serial)||serial==InvalidId||!Read(world+sdk::rt::CGameState_date_hours,start))return false;
        before["joint_vote"]={{"expected",(Key(serial+1)<<32)|c},{"start",start}};
        return true;
    }catch(...){return false;}
}

// Only read the issuing empire's own ballot. 3523A5 initializes 2
// (unanswered) and A54B99 stores support XOR 1. Report answers for the
// requested invitees only, not any other empire's offer collection.
inline bool Observe(Ptr b,Ptr proposal,const Record& record,Id verdict,bool timeout,J& out){
    const auto object=Pointer(proposal+8);
    if(!object||Pointer(object)!=b+0x25AAD00)return false;
    const auto goal=Pointer(object+0x58);
    std::vector<Id> refs;
    struct Vote { Ptr table;Id voter,answer; };
    static_assert(sizeof(Vote)==16);
    std::vector<Vote> votes;
    if(Pointer(object+0x50)!=b+0x25922C8||
       !dt::Is(proposal+0x10,record.start)||!dt::Is(object+act::actor,Id(record.id))||
       !dt::Is(object+act::recipient,record.target)||!dt::Is(object+act::id,record.id)||
       !dt::Is(object+act::timeout,record.deadline)||!dt::Is(object+0x88,InvalidId)||
       (!verdict&&(!dt::Is(object+act::waiting_for_vote,std::uint8_t{1})||!dt::Is(object+act::type,Id{1})))||
       !goal||engine::DefinitionKey(goal)!=record.goal||engine::DefinitionKey(Pointer(goal+0x80))!=record.cb||
       !dt::Array(object+0x70,war_actions::MaxInvited,refs)||refs!=record.invited||
       !dt::Array(proposal+0x18,4096,votes)||votes.empty())return false;
    std::map<Id,Id> answers;
    for(const auto& vote:votes)
        if(vote.voter==InvalidId||vote.answer>2||!answers.emplace(vote.voter,vote.answer).second)return false;
    std::vector<Id> yes,no,waiting;
    for(auto c:refs){
        auto it=answers.find(c);
        if(it==answers.end())return false;
        (it->second==0?yes:it->second==1?no:waiting).push_back(c);
    }
    if(Pointer(proposal+8)!=object||!dt::Is(object+act::id,record.id))return false;
    out={{"invitation_ballot_id",std::to_string(record.id)},{"invitation_dispatch_confirmed",true},
         {"invitation_start_hours_raw",record.start},{"invitation_deadline_hours_raw",record.deadline},
         {"invitation_source",!verdict?"native_ballot":timeout?"native_deadline_tally":"native_ballot_tally"},
         {"invitation_vote_state",!verdict?"pending":verdict==1?"passed":timeout?"expired_without_passage":"failed"},
         {"invitation_supported_ids",yes},{"invitation_rejected_ids",no}};
    if(!verdict)out["invitation_pending_ids"]=waiting;
    else if(timeout)out["invitation_expired_ids"]=waiting;
    else if(!waiting.empty())out["invitation_unanswered_ids"]=waiting;
    return true;
}

inline Ptr Find(Ptr b,const Record& record){
    const auto owner=diplomacy::relations::Country(b,Id(record.id));
    diplomatic_ballot::Roster roster;
    if(owner!=record.owner||!roster.Open(owner))return 0;
    Ptr found{};
    for(Id i=0;i<roster.count;++i){
        const auto at=roster.At(i),object=Pointer(at+8);
        if(!object||!dt::Is(object+act::id,record.id))continue;
        if(found)return 0;
        found=at;
    }
    return roster.Stable()?found:0;
}
// Reuse the existing callback after 813B80 and before AFFF3D / 7C50FF
// detach the object. Only 1 is forwarded, 2 is a failed tally.
inline void Tally(Ptr b,Ptr owner,Ptr at,Id verdict,bool timeout) noexcept {
    try {
        if(verdict!=1&&verdict!=2)return;
        const auto object=Pointer(at+8),world=Pointer(b+sdk::glob::g_CurrentGameState);
        Key key{};
        if(!object||Pointer(object)!=b+0x25AAD00||!Read(object+act::id,key)||
           !dt::Is(owner+sdk::rt::CCountry_id,Id(key)))return;
        std::lock_guard lock(guard);
        for(auto& r:watched)if(r.world==world&&r.owner==owner&&r.id==key&&r.result.is_null()){
            J evidence;
            if(Find(b,r)==at&&Observe(b,at,r,verdict,timeout,evidence))r.result=std::move(evidence);
            return;
        }
    }catch(...){}
}

inline bool Describe(Ptr b,Id c,const J& p,const J& before,J& out) noexcept {
    try {
        if(!before.contains("joint_vote")||!before.at("joint_vote").contains("id"))return false;
        const auto& vote=before.at("joint_vote");
        const auto world=Pointer(b+sdk::glob::g_CurrentGameState);
        const auto key=vote.at("id").get<Key>();
        if(!world||Id(key)!=c)return false;
        const auto owner=diplomacy::relations::Country(b,c);
        if(!owner)return false;
        std::lock_guard lock(guard);
        for(const auto& r:watched)if(r.world==world&&r.owner==owner&&r.id==key&&vote.at("start")==r.start&&
            vote.at("deadline")==r.deadline&&r.Matches(p)){
            if(r.result.is_object()){
                if(out.is_object())out.erase("invitation_pending_ids");
                out.update(r.result);return true;
            }
            const auto at=Find(b,r);
            J evidence;
            if(!at||!Observe(b,at,r,0,false,evidence))return false;
            out.update(evidence);return true;
        }
    }catch(...){}
    return false;
}
// The first post-execute call consumes the prediction, including on
// failure. A later, even identical, order must not bind to this one.
inline bool Describe(Ptr b,Id c,const J& p,J& before,J& out) noexcept {
    try {
        if(!before.contains("joint_vote")||!before.at("joint_vote").contains("expected"))
            return Describe(b,c,p,static_cast<const J&>(before),out);
        auto vote=std::move(before.at("joint_vote"));
        before.erase("joint_vote");
        Record r;
        r.world=Pointer(b+sdk::glob::g_CurrentGameState);
        r.id=vote.at("expected").get<Key>();
        r.start=vote.at("start").get<Id>();
        if(!r.world||Id(r.id)!=c||!dt::Is(r.world+Serial,Id(r.id>>32))||
           !dt::Is(r.world+sdk::rt::CGameState_date_hours,r.start))return false;
        r.owner=diplomacy::relations::Country(b,c);
        if(!r.owner)return false;
        r.target=p.at("target_country_id").get<Id>();
        r.goal=p.at("war_goal").get<std::string>();
        r.cb=p.at("casus_belli").get<std::string>();
        r.invited=p.at("invited_attacker_ids").get<std::vector<Id>>();
        const auto at=Find(b,r);
        J evidence;
        if(!at||!Read(Pointer(at+8)+act::timeout,r.deadline)||!Observe(b,at,r,0,false,evidence))return false;
        std::lock_guard lock(guard);
        for(const auto& old:watched)if(old.world==r.world&&old.id==r.id)return false;
        before["joint_vote"]={{"id",r.id},{"start",r.start},{"deadline",r.deadline}};
        if(watched.size()>=256)watched.pop_front();
        watched.push_back(std::move(r));
        out.update(evidence);return true;
    }catch(...){return false;}
}
} // namespace ai_player::joint_vote
