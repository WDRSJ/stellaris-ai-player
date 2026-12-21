#pragma once
#include "domains/diplomatic_membership.hpp"

namespace ai_player::diplomatic_requests {
namespace dm=diplomatic_membership;
namespace df=diplomatic_federation;
namespace dt=diplomatic_terms;
using dt::Ptr;
using dt::Id;
using dt::J;
using dt::Read;
using dt::Pointer;
using dt::Is;
using dt::InvalidId;
inline constexpr std::string_view Join="action_ask_to_join_federation";
inline constexpr std::string_view Associate="action_ask_for_federation_association_status";
inline constexpr std::string_view Leave="action_ask_to_leave_federation";
inline constexpr std::string_view End="action_end_federation_association_status";
inline constexpr std::string_view Empire="action_ask_to_join_galactic_empire";
struct Rule {
    std::string_view key,name;
    Id token;
    Ptr table,site,signature,potential,possible,accepted;
};
inline constexpr Rule rules[] {
    {Join,"join_on_request",0x2EBF,0x25A7CC0,0xAD1C4D,0xE901AD606C058D48ULL,0xADBA30,0xADAE50,0xADAC50},
    {Associate,"associate_on_request",0x371B,0x25A5D48,0xAD21AE,0xE901AD3B93058D48ULL,0xAE1310,0xAE0AD0,0xAE09B0},
    {Leave,"leave_on_request",0x37D1,0x25A7970,0xAD215A,0xE901AD580F058D48ULL,0xAF2FE0,0xAF2FE0,0xAF2620},
    {End,"end_association",0x371C,0x25A81B8,0xAD2184,0xE901AD602D058D48ULL,0xAE2370,0xAE1B20,0xAE20E0},
    {Empire,"join_empire",0x3EC0,0x25A93F0,0xAD23F1,0xE901AD6FF8058D48ULL,0xAF4550,0xAF4410,0xAF4360}
};
inline constexpr const Rule* Find(std::string_view key)noexcept{
    for(const auto& rule:rules)if(rule.key==key)return &rule;
    return nullptr;
}
inline constexpr const Rule* Find(Id token)noexcept{
    for(const auto& rule:rules)if(rule.token==token)return &rule;
    return nullptr;
}
inline constexpr bool Reverse(std::string_view key)noexcept{return key==Join||key==Associate;}
inline constexpr std::string_view Reply(std::string_view key)noexcept{
    return key==Join?df::InviteKey:key==Associate?dm::Associate:std::string_view{};
}
inline bool Profile(Ptr b,const Rule& rule)noexcept{
    const auto v=b+rule.table;
    if(!b||Pointer(b+rule.site)!=rule.signature||Pointer(v+0x10)!=b+0xA510C0||
        Pointer(v+0x38)!=b+0xA4F460||Pointer(v+0x48)!=b+rule.potential||Pointer(v+0x50)!=b+rule.possible||
        Pointer(v+0x58)!=b+0xA52000||Pointer(v+0x148)!=b+rule.accepted||Pointer(v+0x198)!=b+0x1726A0)return false;
    if(rule.key==Join)return Pointer(b+0xADAD10)==0x74D28548015047C6ULL&&Pointer(b+0xADAD4D)==0x058B4CFFCF3F6EE8ULL;
    if(rule.key==Associate)return Pointer(b+0xAE0A6B)==0x74D28548015043C6ULL&&Pointer(b+0xAE0AA8)==0x038B48FFCEE213E8ULL;
    if(rule.key==Leave)return Pointer(b+0xAF26F3)==0xBE634CFFC1F998E8ULL;
    if(rule.key==End)return Pointer(b+0xAE21C0)==0xAB6348FFC2F41BE8ULL&&
        Pointer(b+0xAE23E6)==0x41000020BC808B44ULL&&Pointer(b+0xAE24A9)==0x3941000020B88A8BULL;
    return Pointer(b+0xAF4574)==0x040000035080F641ULL&&Pointer(b+0xAF457E)==0xEB00000178808B41ULL&&
        Pointer(b+0xAF458C)==0x00008F850F244339ULL&&Pointer(b+0xAF4375)==0x25C08B4120418B44ULL&&
        Pointer(b+0xAF43C9)==0x4801AC19C00D8D48ULL&&Pointer(b+0xAF43EF)==0x4424548840244489ULL&&
        Pointer(b+0xAF43FC)==0x8B4890000B0DEFE8ULL;
}
inline bool Fields(Ptr b,Ptr object,const Rule& rule)noexcept{
    const auto type=Pointer(object+0x40);
    return object&&type&&Profile(b,rule)&&Pointer(object)==b+rule.table&&Is(type+0x88,rule.token);
}
struct Transition {
    Id actor=InvalidId,target=InvalidId,federation=InvalidId;
    Ptr issuer{},other{},roster{};
    bool EmpireMember(Ptr world,bool expected)const{
        const auto slot=world+sdk::ent::CGameState::galactic_community;
        std::uint8_t flags{};
        bool present{};
        return roster&&Pointer(slot)==roster&&Read(roster+0x350,flags)&&(flags&4)&&
            Is(roster+dm::gc::leader,target)&&dm::Member(roster+dm::gc::members,actor,present)&&present==expected&&
            Is(roster+0x350,flags)&&Is(roster+dm::gc::leader,target)&&Pointer(slot)==roster;
    }
    bool Linked(Ptr b,std::string_view key,bool expected)const{
        const bool associate=key==Associate||key==End;
        const auto field=associate?df::country::associated_federation:df::country::federation;
        bool present{};
        return roster&&federation!=InvalidId&&Is(issuer+field,expected?federation:InvalidId)&&
            dm::Member(roster+(associate?df::fed::associates:df::fed::members),actor,present)&&present==expected&&
            engine::Resolve(b,sdk::db::CFederation,sdk::rt::CFederation_id,federation)==roster;
    }
    bool Before(Ptr b,Ptr world,Id from,Id to,const Rule& rule){
        if(!Profile(b,rule))return false;
        actor=from;target=to;issuer=dm::Country(b,actor);other=dm::Country(b,target);
        if(!issuer||!other||other==issuer)return false;
        if(rule.key==Empire){
            roster=Pointer(world+sdk::ent::CGameState::galactic_community);
            return EmpireMember(world,false);
        }
        df::Membership host;
        if(!host.Open(b,other,target))return false;
        roster=host.object;federation=host.id;
        return Linked(b,rule.key,!Reverse(rule.key))&&host.Stable();
    }
    bool After(Ptr b,Ptr world,const Rule& rule)const{
        if(dm::Country(b,actor)!=issuer||dm::Country(b,target)!=other)return false;
        if(rule.key==Empire)return EmpireMember(world,true);
        // An accepted request to join sends another invitation. The request
        // callback by itself never proves the actor acquired membership.
        return !Reverse(rule.key)&&Linked(b,rule.key,false);
    }
    void Describe(const Rule& rule,J& out)const{
        out.update({{"action_key",rule.key},{"effect_confirmed",true},{"effect_observed",true},{"cause_verified",true}});
        if(rule.key==Empire){
            out.update({{"imperial_membership_confirmed",true},{"community_member_country_id",actor},
                {"galactic_emperor_id",target},{"effect_source","same_response_imperial_member_added"}});
        }else{
            const auto source=Reverse(rule.key)?"same_request_reverse_offer_member_and_roster":"same_response_country_and_federation_roster";
            out.update({{"federation_id",federation},{"federation_operation",rule.name},{"federation_change_confirmed",true},
                {"effect_source",source},{"federation_effect_source",source}});
        }
    }
};
} // namespace ai_player::diplomatic_requests
