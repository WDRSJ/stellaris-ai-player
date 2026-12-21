#pragma once
#include "sdk/access.hpp"
#include "domains/colony_build_types.hpp"
#include "domains/colonizer_build.hpp"
#include "domains/district_replace.hpp"
#include <nlohmann/json.hpp>
#include <set>
#include <string_view>

// Passive 4.6.2 construction payloads. Keep the observer and queue readback on
// the same schema. Never pass a payload or definition pointer to the sink.
namespace m51::payload {
using Address=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;
using namespace ai_player::engine;
static_assert(sdk::kExeTimestamp==0x6B12A621);
inline constexpr Address shipTable=0x2599240;
inline const char* kind(Address base,Address table) {
    if(!table) return "unreadable";
    switch(table-base){
        case sdk::vt::CBuildableDistrict:return "district";
        case ai_player::construction::ReplaceDistrictTable:return "replace_district";
        case sdk::vt::CBuildableBuilding:return "building";
        case sdk::vt::CBuildableUpgradeBuilding:return "upgrade_building";
        case ai_player::construction::ReplaceBuilding:return "replace_building";
        case ai_player::construction::RepairBuilding:return "repair_building";
        case sdk::vt::CBuildableClearDepositBlocker:return "clear_deposit_blocker";
        case sdk::vt::CBuildableArmy:return "army";
        case sdk::vt::CBuildableZone:return "zone";
        case sdk::vt::CBuildableColonyShip:return "colony_ship";
        case shipTable:return "military_ship";
        default:return "unrecognized_buildable";
    }
}
inline bool listed(Address base,Address catalog,Address definition){
    const auto db=Pointer(base+catalog);
    Id size{};
    if(!db||!Read(db+sdk::rt::TGameDatabase_count,size)||!size||size>65536)return false;
    const auto data=Pointer(db+sdk::rt::TGameDatabase_items);
    if(!data)return false;
    Id slot{};
    if(Read(definition+8,slot)&&slot<size&&Pointer(data+slot*sizeof(Address))==definition)return true;
    for(Id i=0;i<size;++i)if(Pointer(data+i*sizeof(Address))==definition)return true;
    return false;
}
inline const char* inspect(Address base,Address action,J& fields,bool verifyCatalog){
    const auto table=Pointer(action);
    fields["build_type"]=kind(base,table);
    if(!action||!table)return "payload_unreadable";
    Id colony{},zone{},building{},species{},starbase{},deposit{};
    auto catalog=sdk::glob::TGameDatabase_CDistrictTypeDatabase_pInstance;
    switch(table-base){
        case ai_player::construction::ReplaceDistrictTable:{
            auto before=Pointer(action+0x18);
            if(!Read(action+0x10,colony)||!before||before==Pointer(action+8)||
               (verifyCatalog&&!listed(base,catalog,before)))return "district_source_unreadable";
            auto key=DefinitionKey(before);
            if(key.empty()||key.size()>256||key.find('\0')!=std::string::npos||!IsUtf8(key))return "district_source_key_unreadable";
            fields["previous_district_key"]=key;
            break;
        }
        case sdk::vt::CBuildableDistrict:
            if(!Read(action+0x10,colony))return "district_colony_unreadable";
            break;
        case sdk::vt::CBuildableBuilding:
        case sdk::vt::CBuildableUpgradeBuilding:
        case ai_player::construction::ReplaceBuilding:
        case ai_player::construction::RepairBuilding:
            // construction_native::ReadItem and BD7AC0. Keep the upgrade's
            // old reference separate from a new building on the same zone.
            if(!Read(action+0x10,colony)||!Read(action+0x14,zone)||!Read(action+0x18,building)||
               zone==InvalidId)return "building_target_unreadable";
            fields["zone_id"]=zone;
            if(table-base==sdk::vt::CBuildableBuilding&&building!=InvalidId)return "replacement_not_profiled";
            if(table-base!=sdk::vt::CBuildableBuilding){
                if(building==InvalidId)return "upgrade_target_unreadable";
                fields["building_id"]=building;
            }
            catalog=sdk::glob::TGameDatabase_CBuildingTypeDatabase_pInstance;
            break;
        case sdk::vt::CBuildableClearDepositBlocker:
            // BD40B0 serializes two full references, no definition pointer.
            if(!Read(action+8,deposit)||!Read(action+12,colony)||deposit==InvalidId||
               colony==InvalidId)return "blocker_target_unreadable";
            fields["colony"]=colony; fields["deposit_id"]=deposit;
            return nullptr;
        case sdk::vt::CBuildableArmy:
            // B206D0 and recruit.cpp. Only colony recruitment has this payer
            // and queue relationship; a starbase is a different target.
            if(!Read(action+0x10,species)||!Read(action+0x18,colony)||!Read(action+0x20,starbase))
                return "army_target_unreadable";
            if(starbase!=InvalidId)return "starbase_recruit_not_profiled";
            if(species==InvalidId)return "army_species_unreadable";
            fields["species_id"]=species;
            catalog=sdk::glob::TGameDatabase_CArmyTypeDatabase_pInstance;
            break;
        case sdk::vt::CBuildableZone:
            if(!Read(action+0x10,colony)||!Read(action+0x14,zone)||!Read(action+0x18,building)||
               zone==InvalidId||building==InvalidId)return "zone_slot_unreadable";
            fields["district_id"]=zone;fields["zone_slot_id"]=building;
            catalog=sdk::glob::TGameDatabase_CZoneTypeDatabase_pInstance;
            break;
        // colony and military ship layouts from colonizer_build::Payload
        // and MilitaryPayload. No assumption that every CBuildableShip is
        // military. Require a concrete standard starbase target.
        case shipTable:
        case sdk::vt::CBuildableColonyShip:{
            const bool colonyShip=table==base+sdk::vt::CBuildableColonyShip;
            UCHAR cls{},kind{},extended{};
            Id design{},station{};
            if(Pointer(table)!=base+(colonyShip?0xC17170:0x9D8CC0)||
               Pointer(table+9*8)!=base+0xC1D130||
               Pointer(action+8)!=base+sdk::vt::CShipDesignImplementation||
               !Read(action+8+sdk::rt::CShipDesignImplementation_ship_class,cls)||
               !Read(action+8+sdk::rt::CShipDesignImplementation_design,design)||design==InvalidId||
               !Read(action+0x540,station)||station==InvalidId||
               !Read(action+0x544,kind)||!Read(action+0x548,extended))return "ship_payload_unreadable";
            if((colonyShip?cls!=2:!ai_player::colonizer_build::StandardHull(cls))||kind!=2||extended){
                if(!colonyShip)fields["build_type"]="ship";
                return "ship_target_not_profiled";
            }
            if(!colonyShip&&cls){
                fields["build_type"]=cls==11?"military_ship":"civilian_ship";
                fields["ship_role"]=ai_player::colonizer_build::OrdinaryRole(cls);
            }
            fields["diagnostic_only"]=true;
            fields["starbase_id"]=station;
            fields["design_id"]=design;
            if(colonyShip){
                if(Pointer(action+0x560)!=base+0x2528568||
                   !Read(action+0x560+sdk::ent::SColonizationData::species,species)||
                   species==InvalidId)return "colony_ship_species_unreadable";
                fields["species_id"]=species;
            }
            return nullptr;
        }
        default:return "build_type_not_profiled";
    }
    if(colony==InvalidId)return "colony_reference_unreadable";
    const auto def=Pointer(action+8);
    if(!def||(verifyCatalog&&!listed(base,catalog,def)))return "definition_unverified";
    const auto key=DefinitionKey(def);
    if(key.empty()||key.size()>256||key.find('\0')!=std::string::npos||!IsUtf8(key))return "definition_key_unreadable";
    fields["colony"]=colony; fields["key"]=key;
    return nullptr;
}
// Only one new owned item with an exact payload is attributable. Duplicate
// keys in the pre-existing queue are allowed; a different insertion is not.
inline void reconcile(J& event) {
    auto& before=event.at("before"); auto& after=event.at("after");
    if(!before.at("valid").get<bool>()||!after.at("valid").get<bool>())return;
    const auto& old=before.at("items"); const auto& now=after.at("items");
    if(now.size()!=old.size()+1){after["reason"]="insertion_not_unique";return;}
    std::size_t next=0;
    const J* added=nullptr;
    for(const auto& item:now){
        if(next<old.size()&&item==old[next]){++next;continue;}
        if(added){after["reason"]="existing_queue_changed";return;}
        added=&item;
    }
    if(!added||next!=old.size()){after["reason"]="existing_queue_changed";return;}
    for(const auto key:{"build_type","key","colony","zone_id","district_id","previous_district_key","zone_slot_id","building_id","species_id","deposit_id","starbase_id","design_id","ship_role"}){
        if(event.contains(key)!=added->contains(key)||(event.contains(key)&&event.at(key)!=added->at(key))){
            after["reason"]="inserted_payload_mismatch";return;
        }
    }
    after["inserted_item_id"]=added->at("id");
}
}
