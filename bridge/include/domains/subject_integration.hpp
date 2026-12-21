#pragma once
#include "domains/diplomacy_read.hpp"
#include "domains/diplomatic_terms.hpp"
#include "domains/choice_message.hpp"

namespace ai_player::subject_integration {
namespace dt=diplomatic_terms;
using dt::Ptr;
using dt::Id;
using dt::J;
using dt::Is;
using dt::Pointer;
using dt::Read;
using dt::InvalidId;
namespace nation=sdk::ent::CCountry;
inline Ptr Country(Ptr b,Id id)noexcept{return diplomacy::relations::Country(b,id);}
inline bool Link(Ptr b,Id overlord,Id subject,bool expected){
    if(overlord==subject||overlord==InvalidId||subject==InvalidId)return false;
    const auto top=Country(b,overlord),child=Country(b,subject);
    std::vector<Id> ids;
    return top&&child&&Is(child+nation::overlord,expected?overlord:InvalidId)&&
        dt::Array(top+nation::subjects,65536,ids)&&std::count(ids.begin(),ids.end(),subject)==(expected?1:0)&&
        Country(b,overlord)==top&&Country(b,subject)==child;
}
inline bool Profile(Ptr b)noexcept{
    static_assert(nation::subject_integration==0x2FAC);
    return b&&Pointer(b+0x81A906)==0x4C01D757F30D8D48ULL&&Pointer(b+0x81A917)==0x8B08588948088948ULL&&
        Pointer(b+0x81A920)==0x2F988B8D48104889ULL&&Pointer(b+0x81A923)==0x4800002F988B8D48ULL&&
        Pointer(b+0x81A92A)==0x000000001840C748ULL&&Pointer(b+0x81A935)==0x5C8B48FFA7DE46E8ULL&&
        Pointer(b+0x81A950)==0x3300002FAC818B44ULL&&Pointer(b+0x81A977)==0xC0FF0F7410523944ULL&&
        Pointer(b+0x8D2D00)==0x83485708245C8948ULL&&Pointer(b+0x8D2D3B)==0x4C117400187B8348ULL&&
        Pointer(b+0x2590100+0x10)==b+0x8D2D00;
}
struct Entry {
    Ptr object{},owner{};
    Id id{InvalidId};
    std::int64_t progress{};
    bool operator==(const Entry&)const=default;
    bool Open(Ptr b,Id overlord,Id subject){
        *this={};
        owner=Country(b,overlord);id=subject;
        if(!owner||subject==InvalidId||!Profile(b))return false;
        // 81A950 searches the overlord's array of owned pointers by the
        // subject's full country reference. Never return another item.
        std::vector<Ptr> list;
        if(!dt::Array(owner+0x2F98,65536,list))return false;
        for(const auto at:list){
            Id who{};
            if(!at||!Read(at+0x10,who))return false;
            if(who!=subject)continue;
            if(object||!Is(at,b+0x2590100)||!Is(at+8,owner)||!Read(at+0x18,progress)||progress<0)return false;
            object=at;
        }
        return Country(b,overlord)==owner&&(!object||(Is(object+8,owner)&&Is(object+0x10,subject)));
    }
};
inline bool Cost(Ptr b,Ptr owner,Ptr child,std::int64_t& needed,std::int64_t& rate)noexcept{
    if(!owner||!child||Pointer(b+0xC32364)!=0x158B48FFBE8627E8ULL||
       Pointer(b+0x81A990)!=0x74894810245C8948ULL||Pointer(b+0x81A9B6)!=0x108B48000B8CA5E8ULL||
       Pointer(b+0x8D3660)!=0x4C89481024548948ULL||Pointer(b+0x81A9FE)!=0x8B48178948D00348ULL)return false;
    __try{
        reinterpret_cast<void(*)(Ptr,Ptr,std::int64_t*,std::int64_t*)>(b+0x81A990)(owner,child,&needed,&rate);
        return needed>=0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
inline int Advancing(Ptr b,Ptr at,std::int64_t& rate,void* explanation=nullptr)noexcept{
    if(!at||Pointer(b+0x7C64C6)!=0x74C0840010DE35E8ULL||Pointer(b+0x8D4300)!=0x8B4820EC83485340ULL||
       Pointer(b+0x8D3E70)!=0x57565510245C8948ULL||Pointer(b+0x8D3ED6)!=0x0FC084FFEFFFF5E8ULL||
       Pointer(b+0x8D4270)!=0xDA8B4808245C8948ULL||Pointer(b+0x8D43AE)!=0x74C084FFFFFABDE8ULL||
       Pointer(b+0x8D43BF)!=0x058B4CFFFFFEACE8ULL||Pointer(b+0x8D43CE)!=0x74C0854D18430148ULL||
       Pointer(b+0x8D4413)!=0x448B48FFFFF248E8ULL||Pointer(b+0x8D441D)!=0x8B48107C18433948ULL)return -1;
    __try{
        if(reinterpret_cast<std::int64_t*(*)(Ptr,std::int64_t*)>(b+0x8D4270)(at,&rate)!=&rate)return -1;
        return reinterpret_cast<bool(*)(Ptr,void*)>(b+0x8D3E70)(at,explanation)?1:0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
// Read only a confirmed direct relationship. C32364 uses the active
// country's own modifiers. 164E5AA and 164E705 give the same progress
// and suspension predicate to the subject's player-facing status view.
inline J Describe(Ptr b,Id overlord,Id subject,bool ownOverlord){
    Entry entry;
    if(!Link(b,overlord,subject,true)||!entry.Open(b,overlord,subject))return nullptr;
    J out={{"active",bool(entry.object)},{"overlord_country_id",overlord},{"subject_country_id",subject}};
    if(entry.object||ownOverlord){
        std::int64_t total{},monthly{},actual{};
        const auto active=entry.object?Advancing(b,entry.object,actual):-1;
        if(entry.object){
            out["progress_raw"]=std::to_string(entry.progress);
            out["can_progress"]=active<0?J(nullptr):J(active==1);
            if(!active&&engine::semantic_detail::Profile(b)){
                choice_message::Buffer text(b);
                if(Advancing(b,entry.object,actual,&text.data)==0){
                    const auto why=text.text();
                    if(!why.empty())out["native_explanation"]=why;
                }
            }
        }
        if(Cost(b,entry.owner,Country(b,subject),total,monthly)&&(!entry.object||active<0||actual==monthly)){
            out["total_influence_raw"]=std::to_string(total);
            out["monthly_influence_raw"]=std::to_string(monthly);
            if(monthly>0&&(!entry.object||active==1)){
                const auto remaining=total>entry.progress?total-entry.progress:0;
                out["estimated_months_at_current_rate"]=remaining/monthly+(remaining%monthly!=0);
            }
        }
        out["raw_per_unit"]=100000;
    }
    Entry check;
    if(!check.Open(b,overlord,subject)||check!=entry||!Link(b,overlord,subject,true))return nullptr;
    return out;
}
} // namespace ai_player::subject_integration
