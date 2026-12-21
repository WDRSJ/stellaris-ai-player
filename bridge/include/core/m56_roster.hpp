#pragma once
#include "sdk/access.hpp"
#include <set>
#include <optional>
#include <array>

namespace ai_player::m56 {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
// Only automatic MP selection uses this narrower predicate. Do not put it in
// roster(): a subject transition must not disconnect the handback channel.
// 4.6.2, common/country_types/00_country_types.txt defines default. The
// country serializer and government query use +2AF0 for the direct overlord
// reference. Only InvalidId denotes none; zero can be a real overlord.
inline const char* candidateIssue(Ptr image,Id id) noexcept {
    using namespace engine;
    namespace fields=sdk::ent::CCountry;
    static_assert(sdk::kExeTimestamp==0x6B12A621&&fields::type==0x2F28&&fields::overlord==0x2AF0);
    auto country=Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,id);
    Id humans{},lord{};
    if(!country||!Read(country+0x361c,humans))return "country_unverified";
    if(humans)return "human_controlled";
    const auto type=Pointer(country+fields::type);
    PdxString key{};
    if(!type||!Read(type+0x20,key)||!key.size||key.size>key.capacity)return "country_type_unverified";
    if(key.size!=7)return "non_default_country";
    char value[7]{};
    if(key.capacity<sizeof(key.inline_text))std::memcpy(value,key.inline_text,sizeof(value));
    else if(!Copy(value,key.heap_text,sizeof(value)))return "country_type_unverified";
    if(std::memcmp(value,"default",7))return "non_default_country";
    if(!Read(country+fields::overlord,lord))return "overlord_unverified";
    if(lord!=InvalidId)return "subject_country";
    if(Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,id)!=country||
       Pointer(country+fields::type)!=type||!Read(country+0x361c,humans)||humans||
       !Read(country+fields::overlord,lord)||lord!=InvalidId)return "country_changed";
    return nullptr;
}
inline bool independentAI(Ptr image,Id id) noexcept {return !candidateIssue(image,id);}
// This read grant establishes neither the server role nor submission rights.
// A and B must be the complete two-player roster. Compare both directions.
inline bool roster(Ptr image,Ptr state,const std::array<Id,3>& countries,std::set<Id>* members=nullptr,std::array<Id,2>* ownership=nullptr){
    using namespace engine;
    if(!state||!image||countries[0]==countries[1]||countries[0]==countries[2]||countries[1]==countries[2])return false;
    Id count{};auto table=Pointer(state+0x18);
    if(!table||!Read(state+0x24,count)||count!=2)return false;
    std::array<Id,2> keys{};
    for(Id i=0;i<3;++i){
        auto c=Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,countries[i]);
        Id n{};
        if(!c||!Read(c+0x361c,n)||n!=(i<2?1U:0U))return false;
        if(!n)continue;
        Id key{};
        if(!Read(Pointer(c+0x3610),key)||key==InvalidId||(i&&key==keys[0]))return false;
        keys[i]=key;
        Id matches{};
        for(Id j=0;j<2;++j){
            auto h=table+0x68*j;
            Id controller{},empire{};
            if(Pointer(h)!=image+0x2537F30||!Read(h+sdk::ent::CHuman::machine,controller)||!Read(h+0x5c,empire))return false;
            if(controller==key&&empire==countries[i])++matches;
        }
        if(matches!=1)return false;
        if(ownership)(*ownership)[i]=key;
    }
    if(Pointer(state+0x18)!=table||!Read(state+0x24,count)||count!=2||Pointer(image+sdk::glob::g_CurrentGameState)!=state)return false;
    if(members)*members={keys[0],keys[1]};
    return true;
}
}
