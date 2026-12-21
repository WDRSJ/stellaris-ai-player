#pragma once
#include "domains/diplomatic_terms.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/subject_integration_receipt.hpp"

namespace ai_player::diplomatic_subject {
namespace dt=diplomatic_terms;
using dt::Ptr;
using dt::Id;
using dt::J;
using dt::InvalidId;
using dt::Is;
using dt::Pointer;
using dt::Read;
namespace nation=sdk::ent::CCountry;
namespace rel=sdk::ent::CRelation;
enum class Change {Integrate,Cancel,Release,Pledge,Revoke};
struct Rule {
    std::string_view key;
    Id token;
    Ptr table,factorySite,signature,potential,possible,accept;
    Change change;
    bool reverse;
};
// The eight payloads are all two-country actions. Their tables are in
// the subject module, outside the main diplomatic table interval.
inline constexpr Rule actions[]{
    {"action_integrate_subject",0x35D5,0x25BB5C0,0xAD1F5F,0xE901AE965A058D48ULL,0xC31D70,0xC31EF0,0xC31D10,Change::Integrate,false},
    {"action_cancel_subject_integration",0x35DA,0x25BB768,0xAD2007,0xE901AE975A058D48ULL,0xC325D0,0xAE1B20,0xC324B0,Change::Cancel,false},
    {"action_release_subject",0x35BC,0x25BBE08,0xAD1F89,0xE901AE9E78058D48ULL,0xC31740,0xC31860,0xC31520,Change::Release,false},
    {"action_ask_to_be_released_subject",0x35BB,0x25BBC60,0xAD1FB3,0xE901AE9CA6058D48ULL,0xC31C10,0xC31AE0,0xC31980,Change::Release,true},
    {"action_pledge_secret_fealty",0x3B56,0x25BC158,0xAD2202,0xE901AE9F4F058D48ULL,0xC326B0,0xC32820,0xC33000,Change::Pledge,false},
    {"action_propose_secret_fealty",0x3B57,0x25BBFB0,0xAD2296,0xE901AE9D13058D48ULL,0xC33510,0xC33680,0xC33E60,Change::Pledge,true},
    {"action_break_secret_fealty",0x3B58,0x25BBAB8,0xAD226C,0xE901AE9845058D48ULL,0xC34320,0xC34490,0xC347F0,Change::Revoke,false},
    {"action_propose_to_break_secret_fealty",0x3B59,0x25BB910,0xAD2242,0xE901AE96C7058D48ULL,0xC34D50,0xC34EC0,0xC35220,Change::Revoke,true}
};
inline constexpr const Rule* Find(std::string_view key)noexcept{
    for(const auto& row:actions)if(row.key==key)return &row;
    return nullptr;
}
inline constexpr const Rule* Find(Id token)noexcept{
    for(const auto& row:actions)if(row.token==token)return &row;
    return nullptr;
}
inline bool Profile(Ptr b,const Rule& row)noexcept{
    const auto vt=b+row.table;
    return b&&Pointer(b+row.factorySite)==row.signature&&Pointer(vt+0x10)==b+0xA510C0&&
        Pointer(vt+0x38)==b+0xA4F460&&Pointer(vt+0x48)==b+row.potential&&Pointer(vt+0x50)==b+row.possible&&
        Pointer(vt+0x58)==b+0xA52000&&Pointer(vt+0x148)==b+row.accept&&Pointer(vt+0x198)==b+0x1726A0;
}
inline bool Fields(Ptr b,Ptr object,const Rule& row)noexcept{
    const auto type=Pointer(object+0x40);
    return object&&type&&Profile(b,row)&&Pointer(object)==b+row.table&&Is(type+0x88,row.token);
}
inline bool Secret(Change change)noexcept{return change==Change::Pledge||change==Change::Revoke;}
inline bool SecretStatus(Ptr b,Id from,Id to,bool& active){
    // The flag belongs to the pledging party's outgoing relation.
    // Inspect this pair only. A new pledge may replace another pledge.
    if(Pointer(b+0xC330B6)!=0xCE8B48FFB379B5E8ULL||Pointer(b+0xC33F16)!=0xCE8B48FFB36B55E8ULL||
       Pointer(b+0xC348A6)!=0xCE8B48FFB36285E8ULL||Pointer(b+0xC352D6)!=0xCE8B48FFB35855E8ULL||
       Pointer(b+0x76AAE6)!=0x3B4800000120828BULL||Pointer(b+0x76AAF1)!=0xC88B0EEB15E8BA0FULL||
       Pointer(b+0x76AB05)!=0x8349000001208289ULL||Pointer(b+0x76AB90)!=0xFFFF00000120A381ULL)return false;
    const auto owner=diplomacy::relations::Country(b,from);
    diplomacy::relations::List contacts;
    if(!owner||!contacts.Open(owner))return false;
    Ptr relation{};
    for(Id i=0;i<contacts.count;++i){
        const auto contact=contacts.At(i,from);
        if(contact.target!=to)continue;
        if(!contact.Communicated()||relation)return false;
        relation=contact.relation;
    }
    Id flags{};
    if(!relation||!contacts.Stable(owner)||!Read(relation+rel::secret_fealty,flags)||
       !Is(relation+rel::owner,from)||!Is(relation+rel::country,to))return false;
    active=(flags&0x200000)!=0;
    return true;
}
struct Transition {
    Id first{InvalidId},second{InvalidId};
    Ptr from{},to{};
    subject_integration::Entry prior;
    subject_integration::Witness witness;
    bool Before(Ptr b,Id actor,Id recipient,const Rule& rule){
        if(!Profile(b,rule))return false;
        first=rule.reverse?recipient:actor;second=rule.reverse?actor:recipient;
        from=diplomacy::relations::Country(b,first);to=diplomacy::relations::Country(b,second);
        if(!from||!to||from==to)return false;
        if(Secret(rule.change)){
            bool active{};
            return SecretStatus(b,first,second,active)&&active==(rule.change==Change::Revoke);
        }
        if(!subject_integration::Link(b,first,second,true))return false;
        if(rule.change==Change::Release)return Pointer(b+0xC3153E)==0x25C08B4124418B44ULL&&
            Pointer(b+0xC3199E)==0x25C08B4120418B44ULL&&Pointer(b+0xC3156F)==0x253D80FFBA1A3CE8ULL&&
            Pointer(b+0xC319CF)==0x058B48FFBA15DCE8ULL&&Pointer(b+0x7D2FB0)==0x38EC834856415640ULL;
        return Pointer(b+0xC31D5A)==0xCB8B48FFBE8B31E8ULL&&Pointer(b+0xC32504)==0x3300002FAC836348ULL&&
            Pointer(b+0xC32533)==0xC6FF107410483944ULL&&Pointer(b+0xC325AE)==0x8B4800002FAC8389ULL&&
            prior.Open(b,first,second)&&bool(prior.object)==(rule.change==Change::Cancel);
    }
    bool After(Ptr b,Ptr world,const Rule& rule){
        if(diplomacy::relations::Country(b,first)!=from||diplomacy::relations::Country(b,second)!=to)return false;
        if(Secret(rule.change)){
            bool active{};
            return SecretStatus(b,first,second,active)&&active==(rule.change==Change::Pledge);
        }
        if(!subject_integration::Link(b,first,second,rule.change!=Change::Release))return false;
        if(rule.change==Change::Release)return true;
        subject_integration::Entry now;
        if(!now.Open(b,first,second))return false;
        if(rule.change==Change::Cancel)return prior.object&&!now.object;
        if(!now.object||prior.object||now.progress!=0)return false;
        witness=subject_integration::Begin(b,world,first,second,now);
        return true;
    }
    void Describe(const Rule& rule,J& out)const{
        out.update({{"action_key",rule.key},{"effect_observed",true},{"effect_confirmed",true},{"cause_verified",true}});
        if(Secret(rule.change)){
            out.update({{"pledging_country_id",first},{"beneficiary_country_id",second},
                {"secret_fealty_active",rule.change==Change::Pledge},{"effect_source","same_response_secret_fealty_bit"}});
            return;
        }
        out["overlord_country_id"]=first;out["subject_country_id"]=second;
        if(rule.change==Change::Release){
            out.update({{"subject_release_confirmed",true},{"effect_source","same_response_bilateral_subject_link_removed"}});
        }else if(rule.change==Change::Cancel){
            out.update({{"subject_integration_active",false},{"subject_integration_completed",false},
                {"subject_integration_state","cancelled"},{"effect_source","same_response_subject_integration_removed"}});
        }else{
            out.update({{"integration_started",true},{"effect_source","same_response_subject_integration_created"}});
            if(witness)witness->Describe(out);
            else out.update({{"subject_integration_state","outcome_unknown"},
                {"subject_integration_active",nullptr},{"subject_integration_completed",nullptr}});
        }
    }
};
} // namespace ai_player::diplomatic_subject
