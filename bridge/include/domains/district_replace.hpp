#pragma once
#include "domains/district_receipt.hpp"

namespace ai_player::construction {
// BB2FC9 allocates 0x28 bytes. The logical payload ends at +0x20, with
// two definition pointers and the full colony ref. The player selects
// a concrete owned district and the engine serializes its definition.
constexpr std::uintptr_t ReplaceDistrictTable=0x25856d0;
inline bool ReplaceDistrictProfile(std::uintptr_t b){
    using engine::Pointer;
    return Pointer(b+ReplaceDistrictTable)==b+0x175f20&&Pointer(b+ReplaceDistrictTable+32)==b+0xbcd8f0&&
        Pointer(b+ReplaceDistrictTable+96)==b+0xbcebe0&&Pointer(b+ReplaceDistrictTable+104)==b+0xbcec60&&
        Pointer(b+sdk::cmd::destroy_district_command::kVtableRva+64)==b+0x7852a0;
}
struct DistrictSource {
    using Id=std::uint32_t;
    Id id{},level{};
    std::string key;
    bool unchanged(std::uintptr_t base,const Planet& p)const{
        auto current=ReadDistrictLevels(base,p,key);
        return current&&current->by_id.size()==1&&current->by_id.contains(id)&&current->total==level;
    }
    bool reduced(std::uintptr_t base,const Planet& p)const{
        auto current=ReadDistrictLevels(base,p,key);
        return level&&current&&current->total==level-1&&
            ((current->by_id.size()==1&&current->by_id.contains(id))||(level==1&&current->by_id.empty()));
    }
};
inline std::optional<DistrictSource> DistrictByKey(std::uintptr_t b,const Planet& p,std::string_view key){
    auto d=ReadDistrictLevels(b,p,key);
    if(!d||!d->total||d->by_id.size()!=1)return {};
    return DistrictSource{d->by_id.begin()->first,d->total,std::string(key)};
}
inline std::uintptr_t DistrictPointer(std::uintptr_t image,std::uint32_t id){
    return engine::Resolve(image,sdk::db::CDistrict,sdk::rt::CDistrict_id,id);
}
inline std::optional<DistrictSource> ReplacementSource(std::uintptr_t b,const Planet& p,std::uint32_t id){
    auto d=DistrictPointer(b,id);
    if(!d||engine::Pointer(d+0x18)!=p.colony)return {};
    auto source=DistrictByKey(b,p,engine::DefinitionKey(engine::Pointer(d+sdk::ent::CDistrict::type)));
    if(!source||source->id!=id)return {};
    return source;
}
}
