#pragma once
#include "domains/colony_resolver.hpp"
#include "sdk/access.hpp"
#include <map>

namespace ai_player::construction {
// CColony::Write ECDA4F..ECDA96 serializes the owned CDistrict refs at
// +88/+94. The level belongs to that precise generation of a district.
struct DistrictLevels {
    using Id=std::uint32_t;
    std::map<Id,Id> by_id;
    Id total{};
    struct Gain {Id id,before,after;};
    std::optional<Gain> increase(const DistrictLevels& next) const {
        if(next.total<=total||next.total-total!=1||next.by_id.size()<by_id.size())return {};
        for(const auto& [id,_]:by_id)if(!next.by_id.contains(id))return {};
        std::optional<Gain> changed;
        for(const auto& [id,value]:next.by_id){
            auto prior=by_id.find(id);
            if(prior!=by_id.end()&&prior->second==value)continue;
            const auto old=prior!=by_id.end()?prior->second:0u;
            if(changed||value<=old||value-old!=1)return {};
            changed=Gain{id,old,value};
        }
        return changed;
    }
};
inline std::optional<DistrictLevels> ReadDistrictLevels(std::uintptr_t image,const Planet& p,std::string_view key){
    using engine::Pointer;
    using engine::Read;
    using Id=std::uint32_t;
    DistrictLevels levels;
    Id count{};
    const auto refs=Pointer(p.colony+0x88);
    if(!p.colony||key.empty()||!Read(p.colony+sdk::ent::CColony::districts,count)||count>16384||(count&&!refs))return {};
    for(Id i=0;i<count;++i){
        Id id{};
        if(!Read(refs+sizeof(Id)*i,id))return {};
        if(id==engine::InvalidId)continue;
        auto d=engine::Resolve(image,sdk::db::CDistrict,sdk::rt::CDistrict_id,id);
        if(!d||Pointer(d+0x18)!=p.colony)return {};
        auto current=engine::DefinitionKey(Pointer(d+sdk::ent::CDistrict::type));
        if(current.empty())return {};
        if(current!=key)continue;
        Id value{};
        if(!Read(d+sdk::ent::CDistrict::level,value)||value>INT32_MAX||value>UINT32_MAX-levels.total||
           !levels.by_id.emplace(id,value).second)return {};
        levels.total+=value;
    }
    Id after{};
    if(Pointer(p.colony+0x88)!=refs||!Read(p.colony+sdk::ent::CColony::districts,after)||count!=after)return {};
    return levels;
}
}
