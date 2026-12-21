#pragma once
#include "domains/diplomatic_terms.hpp"
#include "domains/diplomacy_read.hpp"

namespace ai_player::diplomatic_preftl {
namespace dt=diplomatic_terms;
using dt::Ptr;
using dt::Id;
using dt::J;
using dt::Pointer;
using dt::Read;
using dt::Is;
namespace rel=sdk::ent::CRelation;
namespace nation=sdk::ent::CCountry;
struct Rule {
    std::string_view key,effect;
    Id token;
    Ptr table,site,signature,accepted;
    Id mask;
    bool enable;
};
// Each native handler looks up recipient -> actor, not actor -> recipient.
// 41CC/41CD are optional. A mod must actually register the definition
// with the corresponding name and token before it can be used.
inline constexpr Rule rules[] {
    {"action_reveal_presence","acquainted",0x41C7,0x25A4FA8,0xAD284C,0xE901AD2755058D48ULL,0xAF5B10,1u<<22,true},
    {"action_societal_enlightenment","societal_enlightenment",0x41C8,0x25A4E00,0xAD2876,0xE901AD2583058D48ULL,0xAF5C00,1u<<23,true},
    {"action_stop_societal_enlightenment","societal_enlightenment",0x41C9,0x25A4C58,0xAD28A0,0xE901AD23B1058D48ULL,0xAF5F00,1u<<23,false},
    {"action_open_technological_enlightenment","open_technological_enlightenment",0x41CA,0x25A4AB0,0xAD28CA,0xE901AD21DF058D48ULL,0xAF5FF0,1u<<24,true},
    {"action_stop_open_technological_enlightenment","open_technological_enlightenment",0x41CB,0x25A6DD8,0xAD28F4,0xE901AD44DD058D48ULL,0xAF62E0,1u<<24,false},
    {"action_stratified_technological_enlightenment","stratified_technological_enlightenment",0x41CC,0x25A5648,0xAD291E,0xE901AD2D23058D48ULL,0xAF63D0,1u<<25,true},
    {"action_stop_stratified_technological_enlightenment","stratified_technological_enlightenment",0x41CD,0x25A77C8,0xAD2948,0xE901AD4E79058D48ULL,0xAF66D0,1u<<25,false},
    {"action_pre_ftl_trade","pre_ftl_trade",0x41CE,0x25A54A0,0xAD2972,0xE901AD2B27058D48ULL,0xAF67C0,1u<<26,true},
    {"action_stop_pre_ftl_trade","pre_ftl_trade",0x41CF,0x25A52F8,0xAD299C,0xE901AD2955058D48ULL,0xAF6AB0,1u<<26,false}
};
inline constexpr const Rule* Find(std::string_view key)noexcept{
    for(const auto& row:rules)if(row.key==key)return &row;
    return nullptr;
}
inline constexpr const Rule* Find(Id token)noexcept{
    for(const auto& row:rules)if(row.token==token)return &row;
    return nullptr;
}
inline constexpr std::string_view Home="action_open_pre_ftl_homeworld";
inline constexpr bool Action(std::string_view key)noexcept{return key==Home||Find(key)!=nullptr;}
bool Accessible(Ptr b,Id actor,Id target,std::string_view key)noexcept;
J Directory(Ptr b,Ptr actor,Id country,Id target,Id offset,Id limit);
inline bool LookupProfile(Ptr b)noexcept{
    return b&&Pointer(b+0xBC81B0)==0x513B48D18B4C5340ULL&&Pointer(b+0xBC81BB)==0x6C49634C60598B4CULL&&
        Pointer(b+0xBC821C)==0xC8048B4818428B49ULL&&Pointer(b+0xBC8226)==0x5B027907F3058B48ULL;
}
inline bool Profile(Ptr b,const Rule& row)noexcept{
    const auto vt=b+row.table,handler=b+row.accepted;
    return LookupProfile(b)&&Pointer(b+row.site)==row.signature&&Pointer(vt+0x10)==b+0xA510C0&&
        Pointer(vt+0x38)==b+0xA4F460&&Pointer(vt+0x48)==b+0xA51480&&Pointer(vt+0x50)==b+0xA51660&&
        Pointer(vt+0x58)==b+0xA52000&&Pointer(vt+0x148)==handler&&Pointer(vt+0x198)==b+0x1726A0&&
        Pointer(handler+0x2F)==0x44C08B4124468B44ULL&&Pointer(handler+0x67)==0x25C08B4120468B44ULL&&
        Pointer(handler+0x94)==0x4800002F508B8B48ULL&&Pointer(handler+0xB8)==0x48D78B4810498B48ULL&&
        Pointer(handler+0xBF)==0xE800003040C18148ULL&&Is(handler+0xC7,Id(0xBC81B0-row.accepted-0xCB))&&
        Is(handler+0xD5,static_cast<std::uint16_t>(row.enable?0x8881:0xA081))&&
        Is(handler+0xD7,Id(rel::has_pre_ftl_trade))&&Is(handler+0xDB,row.enable?row.mask:~row.mask);
}
inline bool Fields(Ptr b,Ptr object,const Rule& row)noexcept{
    const auto type=Pointer(object+0x40);
    return object&&type&&Profile(b,row)&&Pointer(object)==b+row.table&&Is(type+0x88,row.token);
}
// BC81B0 is the non-creating lookup. Its fallback is a shared null
// relation. Reject it and any result whose full source or target differs.
inline Ptr Lookup(Ptr b,Ptr from,Ptr to)noexcept{
    __try{
        return reinterpret_cast<Ptr(*)(Ptr,Ptr)>(b+0xBC81B0)(from+nation::relations_manager,to);
    }__except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
struct Pair {
    Id actor{dt::InvalidId},target{dt::InvalidId};
    Ptr issuer{},other{},manager{},relation{};
    Id flags{};
    bool Open(Ptr b,Id from,Id to)noexcept{
        if(!LookupProfile(b)||from==to||from==dt::InvalidId||to==dt::InvalidId)return false;
        actor=from;target=to;
        issuer=diplomacy::relations::Country(b,actor);
        other=diplomacy::relations::Country(b,target);
        if(!issuer||!other||!(manager=Pointer(other+0x2F50))||Pointer(manager+0x10)!=other||
           Pointer(other+nation::relations_manager+8)!=other)return false;
        relation=Lookup(b,other,issuer);
        return relation&&Is(relation+rel::owner,target)&&Is(relation+rel::country,actor)&&
            Read(relation+rel::has_pre_ftl_trade,flags)&&Lookup(b,other,issuer)==relation&&
            Pointer(other+0x2F50)==manager&&Pointer(manager+0x10)==other&&
            diplomacy::relations::Country(b,actor)==issuer&&diplomacy::relations::Country(b,target)==other;
    }
    bool Active(const Rule& rule)const noexcept{return (flags&rule.mask)!=0;}
    bool Changed(Ptr b,const Rule& rule)const noexcept{
        Pair after;
        return Active(rule)!=rule.enable&&after.Open(b,actor,target)&&after.issuer==issuer&&
            after.other==other&&after.manager==manager&&after.relation==relation&&after.Active(rule)==rule.enable;
    }
    void Describe(const Rule& rule,J& out)const{
        out.update({{"action_key",rule.key},{"effect_observed",true},{"effect_confirmed",true},
            {"cause_verified",true},{"pre_ftl_actor_id",actor},{"pre_ftl_country_id",target},
            {"pre_ftl_effect",rule.effect},{"pre_ftl_active_before",Active(rule)},{"pre_ftl_active",rule.enable},
            {"pre_ftl_transition_confirmed",true},{"effect_source","same_response_recipient_pre_ftl_relation"}});
    }
};
} // namespace ai_player::diplomatic_preftl
