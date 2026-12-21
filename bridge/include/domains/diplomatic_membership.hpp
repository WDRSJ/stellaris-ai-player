#pragma once
#include "domains/diplomatic_federation.hpp"

// Listed diplomatic actions carrying only native constructor defaults. The
// association flag can be set by the engine on a reply to an earlier request,
// never by the player on an unsolicited offer.
namespace ai_player::diplomatic_membership {
namespace dt=diplomatic_terms;
namespace df=diplomatic_federation;
namespace gc=sdk::ent::CGalacticCommunity;
namespace ac=sdk::ent::CDiplomaticAction;
using dt::Ptr;
using dt::Id;
using dt::J;
using dt::Pointer;
using dt::Read;
using dt::InvalidId;
inline constexpr std::string_view Leave="action_leave_federation";
inline constexpr std::string_view Associate="action_offer_federation_association_status";
inline constexpr std::string_view Revoke="action_revoke_federation_association_status";
inline constexpr std::string_view Kick="action_kick_from_federation";
inline constexpr std::string_view Appoint="action_add_imperial_council_member";
inline constexpr std::string_view Dismiss="action_remove_imperial_council_member";
struct Definition {
    std::string_view key;
    Id token;
    Ptr table,serializer,potential,possible,accepted;
    int flag;
};
inline constexpr Definition actions[]{
    {Leave,0x2EC0,0x25A7B18,0xA510C0,0xADEF70,0xADEFA0,0xADEC00,1},
    {Associate,0x3719,0x25A8508,0xAE00E0,0xADF480,0xADF860,0xADF390,0},
    {Revoke,0x371A,0x25A8360,0xA510C0,0xAE1BA0,0xAE1B20,0xAE1890,-1},
    {Kick,0x4138,0x25A7E68,0xA510C0,0xADE530,0xADE2B0,0xADDFE0,-1},
    {Appoint,0x41C5,0x25A7128,0xA510C0,0xAF53E0,0xAF5700,0xAF48A0,0},
    {Dismiss,0x41C6,0x25A6F80,0xA510C0,0xAF53E0,0xAF5120,0xAF48A0,1}
};
inline constexpr const Definition* Find(std::string_view key) noexcept {
    for(const auto& d:actions)if(d.key==key)return &d;
    return nullptr;
}
inline constexpr bool Ballot(std::string_view key)noexcept {
    return key==Associate||key==Revoke||key==Kick;
}
inline constexpr bool Council(std::string_view key)noexcept {return key==Appoint||key==Dismiss;}
inline constexpr bool Forwarded(std::string_view key)noexcept {return key==df::InviteKey||Ballot(key);}
inline std::string_view BallotKey(Ptr b,Ptr object)noexcept {
    const auto vt=Pointer(object);
    for(const auto& d:actions)if(Ballot(d.key)&&vt==b+d.table)return d.key;
    return {};
}
inline bool Profile(Ptr b,const Definition& d)noexcept {
    const auto v=b+d.table;
    if(!b||Pointer(v+0x10)!=b+d.serializer||Pointer(v+0x38)!=b+0xA4F460||
       Pointer(v+0x48)!=b+d.potential||Pointer(v+0x50)!=b+d.possible||
       Pointer(v+0x58)!=b+0xA52000||Pointer(v+0x148)!=b+d.accepted)return false;
    if(Council(d.key))return Pointer(b+0xAD2751)==0x74DB8548005047C6ULL&&
        Pointer(b+0xAD27BD)==0x74DB8548015047C6ULL&&Pointer(b+0xAF4944)==0xE8077400507F8041ULL&&
        Pointer(b+0x6D5BB8)==0x85000001AC866348ULL;
    if(d.key==Leave)return Pointer(b+0xAD1CE6)==0xFFFE89E9015047C6ULL&&
        Pointer(b+0xADEB60)==0x4800000098908B48ULL&&Pointer(b+0xADEBC7)==0x4820468D48F08B48ULL;
    return d.key!=Associate||Pointer(b+0xAD20FF)==0xFFFA70E9005047C6ULL;
}
inline bool Fields(Ptr b,Ptr object,const Definition& d,bool incoming=false)noexcept {
    const auto type=Pointer(object+0x40);
    if(!object||!Profile(b,d)||Pointer(object)!=b+d.table||!type||!dt::Is(type+0x88,d.token))return false;
    if(d.flag<0)return true;
    std::uint8_t value{};
    return Read(object+0x50,value)&&(value==d.flag||(incoming&&d.key==Associate&&value==1));
}
inline bool Offer(Ptr b,Ptr object,Id from,Id to,std::string_view key,J& terms,bool incoming) {
    const auto d=Find(key);
    if(!d||!Ballot(key)||from==to||from==InvalidId||to==InvalidId||!Fields(b,object,*d,incoming)||
       engine::DefinitionKey(Pointer(object+0x40))!=key||!dt::Is(object+ac::actor,from)||
       !dt::Is(object+ac::recipient,to))return false;
    terms=J::object();
    if(key==Associate&&dt::Is(object+0x50,std::uint8_t{1}))terms["post_ask"]=true;
    return true;
}
inline bool ForwardTerms(Ptr b,Ptr object,Id from,Id to,std::string_view key,J& terms,bool incoming=false) {
    return key==df::InviteKey?df::Offer(b,object,from,to,key,terms,incoming):Offer(b,object,from,to,key,terms,incoming);
}
inline Ptr Country(Ptr b,Id id)noexcept {
    return engine::Resolve(b,sdk::db::CCountry,sdk::rt::CCountry_id,id);
}
// ADEA80 (1385619, player command) selects the first other member from
// +98. An arbitrary known empire must not be substituted for this recipient.
inline Id LeaveTarget(Ptr b,Ptr actor)noexcept {
    Id self{},ref{},n{},first{},other{};
    Ptr list{};
    if(!actor||!Read(actor+sdk::rt::CCountry_id,self)||!Read(actor+df::country::federation,ref)||ref==InvalidId)return InvalidId;
    const auto fed=engine::Resolve(b,sdk::db::CFederation,sdk::rt::CFederation_id,ref);
    if(!fed||!Read(fed+df::fed::members+8,list)||!list||!Read(fed+df::fed::members+20,n)||
       n<2||n>4096||!Read(list,first)||!Read(list+(self==first?4:0),other))return InvalidId;
    const auto target=Country(b,other);
    return target&&other!=self&&dt::Is(target+df::country::federation,ref)&&
        dt::Is(fed+df::fed::members+8,list)&&dt::Is(fed+df::fed::members+20,n)?other:InvalidId;
}
inline bool Member(Ptr list,Id who,bool& found) {
    std::vector<Id> entries;
    if(!dt::Array(list,4096,entries))return false;
    const auto n=std::count(entries.begin(),entries.end(),who);
    found=n==1;
    return n<=1;
}
struct Seat {
    Ptr community{};
    bool ordinary{},permanent{};
    bool Open(Ptr world,Id target) {
        // AF4933 forwards the actual recipient to 6D57C0 / 6D5B70.
        // Removal unlinks both council lists. A scripted appointment can
        // also promote a sitting member to a permanent seat.
        const auto slot=world+sdk::ent::CGameState::galactic_community;
        community=Pointer(slot);
        return community&&Member(community+gc::council,target,ordinary)&&
            Member(community+gc::permanent_council,target,permanent)&&Pointer(slot)==community;
    }
};
struct State {
    Id federation=InvalidId;
    Seat seat;
    bool before{},observed{};
    bool Capture(Ptr b,Ptr world,Id actor,Id target,std::string_view key) {
        before=false;
        if(Council(key)) {
            if(!seat.Open(world,target))return false;
            before=true;
            return true;
        }
        const auto issuer=Country(b,actor),other=Country(b,target);
        df::Membership m;
        if(!issuer||!other||!m.Open(b,issuer,actor))return false;
        if(federation!=InvalidId&&federation!=m.id)return false;
        federation=m.id;
        const bool associate=key==Associate||key==Revoke;
        const auto field=associate?df::country::associated_federation:df::country::federation;
        bool linked{};
        before=Member(m.object+(associate?df::fed::associates:df::fed::members),target,linked)&&
            linked==(key!=Associate)&&dt::Is(other+field,linked?m.id:InvalidId)&&m.Stable()&&
            (key!=Leave||LeaveTarget(b,issuer)==target);
        return before;
    }
    bool Verify(Ptr b,Ptr world,Id actor,Id target,std::string_view key) {
        if(!before)return false;
        if(Council(key)) {
            Seat after;
            if(!after.Open(world,target)||seat.community!=after.community)return false;
            const bool changed=key==Appoint?((!seat.ordinary&&after.ordinary)||(!seat.permanent&&after.permanent)):
                ((seat.ordinary||seat.permanent)&&!after.ordinary&&!after.permanent);
            if(changed)seat=after;
            return changed;
        }
        const auto removed=key==Leave?actor:target;
        const auto subject=Country(b,removed);
        const bool associate=key==Associate||key==Revoke;
        const auto field=associate?df::country::associated_federation:df::country::federation;
        if(!subject||!dt::Is(subject+field,key==Associate?federation:InvalidId))return false;
        const auto fed=engine::Resolve(b,sdk::db::CFederation,sdk::rt::CFederation_id,federation);
        bool linked{};
        if(!fed)return false; // Dissolution cannot be proven from a missing object alone.
        return Member(fed+(associate?df::fed::associates:df::fed::members),removed,linked)&&linked==(key==Associate)&&
            engine::Resolve(b,sdk::db::CFederation,sdk::rt::CFederation_id,federation)==fed;
    }
};
} // namespace ai_player::diplomatic_membership
