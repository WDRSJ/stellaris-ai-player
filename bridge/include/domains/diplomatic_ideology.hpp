#pragma once
#include "core/authority.hpp"
#include "domains/diplomatic_terms.hpp"
#include "domains/diplomacy_read.hpp"

namespace ai_player::diplomatic_ideology {
namespace dt=diplomatic_terms;
namespace msg=sdk::ent::CMessage;
using dt::J;
using dt::Ptr;
using dt::Id;
using dt::Pointer;
using dt::Read;
using dt::Is;
inline constexpr std::string_view Key="action_invite_adopt_ideology";
inline constexpr Id Token=0x4724;
inline constexpr Ptr Table=0x25A7478;
inline bool Profile(Ptr b)noexcept{
    return b&&Pointer(b+0xAD2AE6)==0xE901AD498B058D48ULL&&Pointer(b+Table+0x10)==b+0xA510C0&&
        Pointer(b+Table+0x38)==b+0xA4F460&&Pointer(b+Table+0x48)==b+0xA51480&&
        Pointer(b+Table+0x50)==b+0xA51660&&Pointer(b+Table+0x58)==b+0xA52000&&
        Pointer(b+Table+0x148)==b+0xA535F0&&Pointer(b+Table+0x198)==b+0x1726A0;
}
inline bool Fields(Ptr b,Ptr object)noexcept{
    const auto type=Pointer(object+0x40);
    return object&&type&&Profile(b)&&Pointer(object)==b+Table&&Is(type+0x88,Token);
}
inline Id Current(Ptr b,Id actor,Ptr owner)noexcept{
    if(!authority::Actor(b,actor,owner)||Pointer(b+0x817DA0)!=0x8B4820EC83485340ULL||
       Pointer(b+0x1C9600)!=0xCCCCCCCCCCC301B0ULL)return dt::InvalidId;
    const auto module=Pointer(owner+0x2F88),table=Pointer(module);
    Id id{};
    if(!module||!table||Pointer(table+0x88)!=b+0x1C9600||Pointer(module+0x10)!=owner||
       !Read(module+0x20,id)||id==dt::InvalidId)return dt::InvalidId;
    const auto ideology=engine::Resolve(b,0x335A390,8,id);
    return ideology&&Is(ideology+0x318,std::uint8_t{})&&Is(module+0x20,id)?id:dt::InvalidId;
}
// The accepted invitation starts a scripted process. Only its sender
// receives MESSAGE_IDEOLOGY_INVITATION_ACCEPTED. Never inspect the
// recipient's private flags, projects or event queue to infer adoption.
struct Invitation {
    Id actor{dt::InvalidId},target{dt::InvalidId},ideology{dt::InvalidId},last{},date{},notification{};
    Ptr owner{},other{};
    bool Before(Ptr b,Ptr world,Id country,Id from,Id to)noexcept{
        if(country!=from||from==to||!Profile(b)||Pointer(b+0x3C3EC7)!=0x4800000288988B48ULL||
           Pointer(b+0x3C3ECE)!=0x4800000294806348ULL||Pointer(b+0x3C3F2F)!=0x808B0000016C80FFULL||
           Pointer(b+0x3C3F3B)!=0x3D80000000B08789ULL||Pointer(b+0xAB44B8)!=0x25C18B41104E8B44ULL||
           Pointer(b+0x2539F58+16)!=b+0x3BC5D0||Pointer(b+0x3BC5D0)!=0x6C894808245C8948ULL)return false;
        actor=from;target=to;owner=diplomacy::relations::Country(b,actor);other=diplomacy::relations::Country(b,target);
        ideology=Current(b,actor,owner);
        return other&&ideology!=dt::InvalidId&&Read(world+sdk::rt::CGameState_date_hours,date)&&
            Read(world+sdk::ent::CGameState::last_notification_id,last)&&last<0x7fffffffU;
    }
    bool After(Ptr b,Ptr world){
        Id end{};
        const auto marker=world+sdk::ent::CGameState::last_notification_id;
        std::vector<Ptr> messages;
        if(Current(b,actor,owner)!=ideology||diplomacy::relations::Country(b,target)!=other||
           !Is(world+sdk::rt::CGameState_date_hours,date)||!Read(marker,end)||end<=last||end>0x7fffffffU||
           !dt::Array(world+0x280,65536,messages))return false;
        for(auto object:messages){
            if(!object||Pointer(object)!=b+0x2539F58||!Is(object+msg::receiver,actor))continue;
            Id id{},who{};
            if(!Read(object+msg::notification,id)||id<=last||id>end||!Is(object+msg::date,date))continue;
            const auto type=Pointer(object+msg::type);
            if(!type||engine::DefinitionKey(type)!="MESSAGE_IDEOLOGY_INVITATION_ACCEPTED")continue;
            if(notification||!Read(object+msg::target_country,who)||(who!=dt::InvalidId&&who!=target)||
               !Is(object+msg::receiver,actor)||!Is(object+msg::notification,id)||Pointer(object+msg::type)!=type)return false;
            notification=id;
        }
        return notification&&Is(marker,end)&&Current(b,actor,owner)==ideology;
    }
    void Describe(J& out)const{
        out.update({{"effect_observed",true},{"effect_confirmed",true},{"cause_verified",true},
            {"effect_actor_id",actor},{"effect_recipient_id",target},{"ideology_id",ideology},
            {"ideology_invitation_confirmed",true},{"ideology_invitation_notification_id",notification},
            {"ideology_invitation_hours_raw",date},{"effect_source","same_response_sender_invitation_message"}});
    }
};
} // namespace ai_player::diplomatic_ideology
