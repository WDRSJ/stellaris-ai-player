#pragma once
#include "domains/diplomatic_preftl.hpp"

namespace ai_player::diplomatic_opinion {
namespace dt=diplomatic_terms;
namespace rel=sdk::ent::CRelation;
using dt::Ptr;
using dt::Id;
using dt::J;
using dt::Is;
using dt::Pointer;
using dt::Read;
inline constexpr std::string_view Insult="action_insult";
inline constexpr std::string_view Peace="action_sow_peace";
inline constexpr Ptr PeaceTable=0x25A63E8,InsultTable=0x25A5EF0;
inline constexpr Id PeaceToken=0x33B9,InsultToken=0x33BC;
inline constexpr bool Handles(std::string_view action)noexcept{return action==Peace||action==Insult;}
inline constexpr bool Handles(Id token)noexcept{return token==PeaceToken||token==InsultToken;}
inline bool Profile(Ptr b,bool peace)noexcept{
    const auto table=b+(peace?PeaceTable:InsultTable);
    if(!diplomatic_preftl::LookupProfile(b)||Pointer(table+0x10)!=b+0xA510C0||
       Pointer(table+0x38)!=b+0xA4F460||Pointer(table+0x48)!=b+0xA51480||
       Pointer(table+0x50)!=b+(peace?0xA51660:0xAF08B0)||Pointer(table+0x58)!=b+0xA52000||
       Pointer(table+0x148)!=b+(peace?0xAF3380:0xAF0570)||Pointer(table+0x198)!=b+(peace?0xAF33B0:0x1726A0))
        return false;
    if(!peace)return Pointer(b+0xAD1EC8)==0xE901AD4021058D48ULL&&Pointer(b+0xAF0570)==0x74894808245C8948ULL&&
        Pointer(b+0xAF0742)==0x45C28B4120578B44ULL&&Pointer(b+0xAF077A)==0x25C28B4124578B44ULL&&
        Pointer(b+0xAF07AA)==0x0D8B48FFCE18B1E8ULL&&Pointer(b+0xAF07B6)==0x8889000000C0898BULL&&
        Pointer(b+0xAF07BC)==0x8B48000001488889ULL&&Pointer(b+0xAF09EC)==0x9D0D8B000D77BFE8ULL&&
        Pointer(b+0xAF09FA)==0x0C8D00000148808BULL;
    return Pointer(b+0xAD1D6F)==0x4801AD4672058D48ULL&&Pointer(b+0xAD1D8B)==0xE9000000014C47C7ULL&&
        Pointer(b+0xA5121E)==0x00002B84BA4C7E8BULL&&Pointer(b+0xAF3380)==0x7EC085454C418B44ULL&&
        Pointer(b+0xAF338D)==0x8B00000120908B48ULL&&Pointer(b+0xAF3394)==0x037EC03B4438428BULL&&
        Pointer(b+0xAF339F)==0xCCCCC3FFF6024CE9ULL&&Pointer(b+0xA536DB)==0x74000001209E3948ULL&&
        Pointer(b+0xA536E4)==0x6AFA0D8B4C4C5F8BULL&&Pointer(b+0xAF37DA)==0x908D8D484C5E6349ULL&&
        Pointer(b+0x12B2F5C)==0x4800000120818B48ULL&&Pointer(b+0x12B2F68)==0x0D8B485DEB38488BULL&&
        Pointer(b+0x12B2FE8)==0x07008E89127ED13BULL&&Pointer(b+0x12B3005)==0xB0249C8D4C4C5089ULL&&
        Pointer(b+0x4EE6C0)==0x74894808245C8948ULL&&Pointer(b+0x4EE825)==0x75CE3B48384E8B48ULL&&
        Pointer(b+0x4EE864)==0xE4854D003A3C87E8ULL&&Pointer(b+0x4EE8C8)==0x48018B48704F8D49ULL&&
        Pointer(b+0x4EE8D2)==0x8548F8B60F1050FFULL&&Pointer(b+0x12AB20C)==0x48C9334501478D45ULL&&
        Pointer(b+0x12AB21D)==0x7D3B45FF24349EE8ULL&&Pointer(b+0x12AB222)==0xC084087D387D3B45ULL;
}
inline bool Limits(Ptr type,Id& max)noexcept{
    const auto stack=Pointer(type+0x120);
    return type&&stack&&Read(stack+0x38,max)&&max&&max<=0x7fffffffU&&Pointer(type+0x120)==stack;
}
inline bool Fields(Ptr b,Ptr object,bool peace,Id expected=0)noexcept{
    const auto type=Pointer(object+0x40);
    if(!object||!type||!Profile(b,peace)||Pointer(object)!=b+(peace?PeaceTable:InsultTable)||
       !Is(type+0x88,peace?PeaceToken:InsultToken))return false;
    if(!peace)return true;
    Id count{},maximum{};
    return Limits(type,maximum)&&Read(object+0x4C,count)&&count&&count<=maximum&&(!expected||count==expected);
}
// A relation is resolved only for the original diplomatic pair. No foreign
// opinion list is returned, only the named modifier added by this action.
inline Ptr Relation(Ptr b,Ptr source,Ptr target,Id from,Id to)noexcept{
    if(!source||!target||source==target||!diplomatic_preftl::LookupProfile(b)||
       !Is(source+sdk::rt::CCountry_id,from)||!Is(target+sdk::rt::CCountry_id,to)||
       Pointer(source+sdk::ent::CCountry::relations_manager+8)!=source)return 0;
    const auto at=diplomatic_preftl::Lookup(b,source,target);
    return at&&Is(at+rel::owner,from)&&Is(at+rel::country,to)?at:0;
}
struct Opinion {
    Ptr type{},entry{};
    std::int64_t value{};
    bool ReadPeace(Ptr b,Ptr relation){
        if(!relation||Pointer(b+0x717ADB)!=0x48257ED28524558BULL||Pointer(b+0x717AF3)!=0x00F3840F08703948ULL||
           Pointer(b+0x717B74)!=0xFFFFB84108778948ULL||Pointer(b+0x717CB8)!=0x49D1034810488B49ULL||
           Pointer(b+0x717D53)!=0xC7185F8910578948ULL)return false;
        dt::Registry types;
        Id index{},n{};
        if(!types.Open(b,sdk::glob::TGameDatabase_COpinionModifierDatabase_pInstance)||
           !(type=types.Resolve("sow_peace_stack_opinion_modifier",index))||
           !Read(relation+0x24,n)||n>65536)return false;
        const auto list=Pointer(relation+0x18);
        if(n&&!list)return false;
        for(Id i=0;i<n;++i){
            const auto row=Pointer(list+i*sizeof(Ptr));
            Ptr definition{};
            if(!row||!Read(row+8,definition)||!definition)return false;
            if(definition!=type)continue;
            if(entry||!Read(row+0x10,value))return false;
            entry=row;
        }
        return types.Stable()&&types.At(index)==type&&Pointer(relation+0x18)==list&&Is(relation+0x24,n)&&
            (!entry||(Pointer(entry+8)==type&&Is(entry+0x10,value)));
    }
};
struct Transition {
    Ptr issuer{},other{},relation{};
    Id actor{dt::InvalidId},target{dt::InvalidId},date{},previous{};
    Opinion opinion;
    std::int64_t after{};
    Ptr Resolve(Ptr b,bool peace)const noexcept{
        return peace?Relation(b,other,issuer,target,actor):Relation(b,issuer,other,actor,target);
    }
    bool Before(Ptr b,Ptr world,Id from,Id to,bool peace){
        actor=from;target=to;
        issuer=diplomacy::relations::Country(b,actor);other=diplomacy::relations::Country(b,target);
        if(!Profile(b,peace)||!Read(world+sdk::rt::CGameState_date_hours,date)||
           !(relation=Resolve(b,peace)))return false;
        return peace?opinion.ReadPeace(b,relation):Read(relation+0x148,previous)&&previous!=date;
    }
    bool After(Ptr b,Ptr world,bool peace){
        if(!Is(world+sdk::rt::CGameState_date_hours,date)||diplomacy::relations::Country(b,actor)!=issuer||
           diplomacy::relations::Country(b,target)!=other||Resolve(b,peace)!=relation)return false;
        if(!peace)return Is(relation+0x148,date);
        Opinion now;
        if(!now.ReadPeace(b,relation)||now.type!=opinion.type||!now.entry||now.value==opinion.value||
           (opinion.entry&&opinion.entry!=now.entry))return false;
        after=now.value;
        return true;
    }
    void Describe(std::string_view key,J& out)const{
        out.update({{"action_key",key},{"effect_observed",true},{"effect_confirmed",true},
            {"cause_verified",true},{"effect_actor_id",actor},{"effect_recipient_id",target}});
        if(key==Peace)out.update({{"sow_peace_effect_confirmed",true},{"sow_peace_hours_raw",date},
            {"opinion_modifier_key","sow_peace_stack_opinion_modifier"},
            {"opinion_modifier_before_raw",std::to_string(opinion.value)},
            {"opinion_modifier_after_raw",std::to_string(after)},
            {"effect_source","same_response_sow_peace_opinion_modifier"}});
        else out.update({{"insult_confirmed",true},{"insult_hours_raw",date},
            {"previous_insult_hours_raw",previous},{"effect_source","same_response_insult_cooldown_date"}});
    }
};
} // namespace ai_player::diplomatic_opinion
