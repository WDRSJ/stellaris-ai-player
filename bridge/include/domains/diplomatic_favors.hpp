#pragma once
#include "domains/diplomatic_opinion.hpp"

namespace ai_player::diplomatic_favors {
namespace dt=diplomatic_terms;
using dt::Ptr;
using dt::Id;
using dt::J;
using dt::Read;
using dt::Is;
using dt::Pointer;
inline bool Profile(Ptr b)noexcept{
    return diplomatic_preftl::LookupProfile(b)&&Pointer(b+0x12AB0AC)==0x4D00000120A88B4CULL&&
        Pointer(b+0x12AB33E)==0xC084000000E090FFULL&&Pointer(b+0x12AB390)==0x74000000361CB883ULL&&
        Pointer(b+0x12AB3B8)==0xB88B44FF52A603E8ULL&&Pointer(b+0x12AB3BD)==0x4400000108B88B44ULL&&
        Pointer(b+0x12AB4A0)==0xFF9F5578E84C518BULL&&Pointer(b+0x12AB6F7)==0x41C19C0F41C73B41ULL&&
        Pointer(b+0x12B2FBF)==0x08888BFF5229FCE8ULL&&Pointer(b+0x12B2FC4)==0x968B00000108888BULL&&
        Pointer(b+0x12B3005)==0xB0249C8D4C4C5089ULL&&Pointer(b+0xA4FFD0)==0x74894808245C8948ULL&&
        Pointer(b+0xA5121E)==0x00002B84BA4C7E8BULL&&Pointer(b+0xA536BE)==0x08888BFFD822FDE8ULL&&
        Pointer(b+0xA536C3)==0xE93B00000108888BULL&&Pointer(b+0xA536CD)==0x000001088889CD2BULL;
}
inline bool Manual(Ptr b,Ptr object)noexcept{
    if(!object||Pointer(Pointer(object)+0xE0)!=b+0xA4FFD0)return false;
    __try{return !reinterpret_cast<bool(*)(Ptr)>(b+0xA4FFD0)(object);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct Balance {
    Ptr issuer{},other{},relation{};
    Id count{};
    bool ReadPair(Ptr b,Id actor,Id target)noexcept{
        issuer=diplomacy::relations::Country(b,actor);other=diplomacy::relations::Country(b,target);
        relation=diplomatic_opinion::Relation(b,issuer,other,actor,target);
        return relation&&Read(relation+0x108,count)&&count<=0x7fffffffU;
    }
    bool Spent(Ptr b,Id actor,Id target,Id quantity)const noexcept{
        Balance current;
        return quantity&&quantity<=count&&current.ReadPair(b,actor,target)&&issuer==current.issuer&&
            other==current.other&&relation==current.relation&&current.count==count-quantity;
    }
};
// The same serialized field is used as a stack counter on other actions.
// Follow the native favor picker, including its dynamic auto-accept check.
// CA0A20 is only the display estimate and never an authorization gate.
inline bool Available(Ptr b,Ptr object,Id actor,Id target,Balance& balance)noexcept{
    namespace a=sdk::ent::CDiplomaticAction;
    const auto type=Pointer(object+0x40);
    return Profile(b)&&object&&type&&actor!=target&&Is(type+0x120,Ptr{})&&
        Is(object+a::actor,actor)&&Is(object+a::recipient,target)&&
        balance.ReadPair(b,actor,target)&&Is(balance.other+0x361C,Id{})&&Manual(b,object)&&
        Is(object+0x40,type)&&Is(balance.relation+0x108,balance.count);
}
inline bool Select(Ptr b,Ptr object,Id actor,Id target,Id count,Id& available)noexcept{
    Balance balance;
    if(!Available(b,object,actor,target,balance)||!Is(object+0x4C,Id{}))return false;
    available=balance.count;
    if(!count||count>available)return false;
    __try{
        *reinterpret_cast<Id*>(object+0x4C)=count;
        return Is(object+0x4C,count)&&Is(balance.relation+0x108,available);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
inline bool Exact(Ptr b,Ptr object,Id actor,Id target,Id requested)noexcept{
    Balance balance;
    return requested&&Available(b,object,actor,target,balance)&&requested<=balance.count&&Is(object+0x4C,requested);
}
} // namespace ai_player::diplomatic_favors
