#pragma once
#include "domains/space.hpp"

namespace ai_player::special_entity {
// nullopt = registry unreadable. InvalidId = no such owned entity. A waystation
// replaces the transient megastructure. Never require territorial ownership.
inline std::optional<std::uint32_t> Find(std::uintptr_t base, const space::SystemSnapshot& target,
                                        std::string_view type,std::uint32_t planet=UINT32_MAX) {
    using namespace engine;
    using namespace sdk;
    if (!target.readable || !target.known || !target.country || !target.system ||
        Resolve(base,db::CCountry,rt::CCountry_id,target.country_id)!=target.country ||
        Resolve(base,db::CGalacticObject,rt::CGalacticObject_id,target.system_id)!=target.system) return {};
    const bool station = type=="waystation_megastructure";
    const auto list = station ? target.system + ent::CGalacticObject::starbases :
                                 target.country + ent::CCountry::owned_megastructures;
    const auto data = Pointer(list + rt::CPdxArray_data);
    std::uint32_t count{}, found=InvalidId;
    if (!Read(list+rt::CPdxArray_count,count) || count>16384 || (count && !data)) return {};
    for (std::uint32_t i=0;i<count;++i) {
        std::uint32_t id{},owner{},system{};
        if (!Read(data+4*i,id)) return {};
        if (id==InvalidId) continue;
        if (station) {
            const auto sb=Resolve(base,db::CStarbase,rt::CStarbase_id,id);
            if (!sb) return {};
            const auto level=DefinitionKey(Pointer(sb+ent::CStarbase::level));
            if (level.empty()) return {};
            if (!level.starts_with("starbase_level_waystation_")) continue;
            std::uint32_t ship{},fleet{};
            if (!Read(sb+ent::CStarbase::station,ship)) return {};
            const auto s=Resolve(base,db::CShip,rt::CShip_id,ship);
            if (!s || !Read(s+ent::CShip::fleet,fleet)) return {};
            const auto f=Resolve(base,db::CFleet,rt::CFleet_id,fleet);
            if (!f || !Read(f+0x44C,owner)) return {};
        } else {
            const auto obj=Resolve(base,db::CMegaStructure,rt::CMegaStructure_id,id);
            if (!obj || !Read(obj+ent::CMegaStructure::owner,owner) ||
                !Read(obj+ent::CMegaStructure::coordinate+ent::CCelestialCoordinate::origin,system)) return {};
            if (system!=target.system_id) continue;
            if(planet!=InvalidId){
                std::uint32_t body{};
                if(!Read(obj+ent::CMegaStructure::planet,body))return {};
                if(body!=planet)continue;
            }
            const auto key=DefinitionKey(Pointer(obj+ent::CMegaStructure::type));
            if (key.empty()) return {};
            if (key!=type) continue;
        }
        if (owner!=target.country_id) continue;
        if (found!=InvalidId) return {};
        found=id;
    }
    return found;
}
}
