#pragma once
#include "domains/colony_resolver.hpp"
#include "sdk/access.hpp"
#include <optional>
#include <unordered_set>
#include <vector>

namespace ai_player::construction {
// BDD801 / BD0240 use two full IDs after the colony: CDistrict then
// CDistrictZoneSlot. A slot is neither its zero-based index nor the
// transient CZone which currently occupies it.
constexpr std::uintptr_t ZoneTable=0x2585780;
inline bool ZoneProfile(std::uintptr_t b){
    return engine::Pointer(b+ZoneTable)==b+0x1cb380&&engine::Pointer(b+ZoneTable+32)==b+0xbcf0d0&&
        engine::Pointer(b+ZoneTable+96)==b+0xbcfce0&&engine::Pointer(b+ZoneTable+104)==b+0xbcfff0;
}
struct ZoneSite {
    std::uint32_t district{},slot{},index{},zone{UINT32_MAX},buildings{};
    std::string districtKey,key;
    bool operator==(const ZoneSite&)const=default;
    bool SameTarget(const ZoneSite& b)const{
        return district==b.district&&slot==b.slot&&index==b.index&&districtKey==b.districtKey;
    }
};
inline std::optional<std::vector<ZoneSite>> ZoneSites(std::uintptr_t b,const Planet& p,std::uint32_t wanted=UINT32_MAX,
                                                      std::uint32_t* unreadable=nullptr){
    using namespace sdk;
    using namespace engine;
    using Id=std::uint32_t;
    std::vector<ZoneSite> result;
    if(unreadable)*unreadable=0;
    std::unordered_set<Id> seenSlots,seenZones,seenDistricts;
    if(!p.carrier||!p.colony||Resolve(b,db::CColony,rt::CColony_id,p.colony_id)!=p.colony)return {};
    Id owner{};
    if(!Read(p.carrier+ent::CColonyCarrier::colony,owner)||owner!=p.colony_id)return {};
    Id count{};
    auto districts=Pointer(p.colony+0x88);
    if(!Read(p.colony+ent::CColony::districts,count)||count>16384||(count&&!districts))return {};
    for(Id i=0;i<count;++i){
        Id id{};
        if(!Read(districts+i*4,id)){if(!unreadable)return {};++*unreadable;continue;}
        if(id==InvalidId)continue;
        if(!seenDistricts.insert(id).second)return {};
        auto d=Resolve(b,db::CDistrict,rt::CDistrict_id,id);
        Id n{};
        if(!d||Pointer(d+0x18)!=p.colony||!Read(d+ent::CDistrict::zone_slots,n)||n>16384){
            if(!unreadable)return {};
            ++*unreadable;continue;
        }
        auto slots=Pointer(d+0x30);
        if(n&&!slots){if(!unreadable)return {};++*unreadable;continue;}
        for(Id j=0;j<n;++j){
            Id sid{};
            if(!Read(slots+j*4,sid)){if(!unreadable)return {};++*unreadable;continue;}
            if(sid==InvalidId||(wanted!=InvalidId&&sid!=wanted))continue;
            if(!seenSlots.insert(sid).second||seenSlots.size()>65536)return {};
            auto s=Resolve(b,db::CDistrictZoneSlot,rt::CDistrictZoneSlot_id,sid);
            ZoneSite site{id,sid,j};
            if(!s||!Read(s+rt::CDistrictZoneSlot_zone,site.zone)){
                if(!unreadable)return {};
                ++*unreadable;continue;
            }
            site.districtKey=DefinitionKey(Pointer(d+ent::CDistrict::type));
            if(site.districtKey.empty()){if(!unreadable)return {};++*unreadable;continue;}
            if(site.zone!=InvalidId){
                if(!seenZones.insert(site.zone).second)return {};
                auto z=Resolve(b,db::CZone,rt::CZone_id,site.zone);
                if(!z||Pointer(z+0x18)!=d||!Read(z+ent::CZone::buildings+rt::CPdxArray_count,site.buildings)||site.buildings>16384){
                    if(!unreadable)return {};
                    ++*unreadable;continue;
                }
                site.key=DefinitionKey(Pointer(z+ent::CZone::type));
                if(site.key.empty()){if(!unreadable)return {};++*unreadable;continue;}
            }
            Id current{};
            if(Resolve(b,db::CDistrictZoneSlot,rt::CDistrictZoneSlot_id,sid)!=s||
               !Read(s+rt::CDistrictZoneSlot_zone,current)||current!=site.zone||
               !Read(slots+j*4,current)||current!=sid)return {};
            result.push_back(std::move(site));
        }
        Id current{};
        if(Resolve(b,db::CDistrict,rt::CDistrict_id,id)!=d||Pointer(d+0x18)!=p.colony||
           !Read(d+ent::CDistrict::zone_slots,current)||current!=n||Pointer(d+0x30)!=slots||
           !Read(districts+i*4,current)||current!=id)return {};
    }
    Id length{};
    if(!Read(p.colony+ent::CColony::districts,length)||length!=count||Pointer(p.colony+0x88)!=districts||
       !Read(p.carrier+ent::CColonyCarrier::colony,owner)||owner!=p.colony_id)return {};
    return result;
}
inline std::optional<ZoneSite> OwnedZoneSlot(std::uintptr_t b,const Planet& p,std::uint32_t slot){
    // An unrelated unreadable district cannot invalidate a fully bound
    // target. Duplicate slot IDs and a changed parent still fail closed.
    std::uint32_t skipped{};
    auto sites=ZoneSites(b,p,slot,&skipped);
    if(slot==UINT32_MAX||!sites||sites->size()!=1)return {};
    return sites->front();
}
}
