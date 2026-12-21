#pragma once
#include "domains/design_revision.hpp"
#include "core/authority.hpp"
#include <set>

namespace ai_player::design_revision {
// F775D0 takes the country's template manager. Detached templates can still
// receive native migrations, so inspecting active fleets alone is insufficient.
inline const char* Unreferenced(Ptr base,Id country,Id source) {
    const auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    if (!authority::Actor(base,country,actor)) return "design_owner_changed";
    const auto templates=actor+ent::CCountry::fleet_template_manager+0x10;
    const auto fleets=actor+ent::CCountryFleetsManager::owned_fleets;
    struct Range { Ptr data{};Id size{}; };
    auto read=[](Ptr at,Range& list) {
        return Read(at,list.data) && Read(at+12,list.size) && list.size<=65536 && (!list.size || list.data);
    };
    auto unchanged=[&](Ptr at,const Range& old) {
        Range now;
        return read(at,now) && now.data==old.data && now.size==old.size;
    };
    Range units,models;
    if (!read(fleets,units) || !read(templates,models)) return "reference_registry_unreadable";
    std::set<Id> model_ids;
    for (Id i=0;i<models.size;++i) {
        Id ref{};
        if (!Read(models.data+4*i,ref) || !model_ids.insert(ref).second) return "template_registry_unreadable";
        const auto obj=Resolve(base,db::CFleetTemplate,rt::CFleetTemplate_id,ref);
        const auto at=obj+ent::CFleetTemplate::fleet_template_design;
        Range entries;
        if (!obj || !read(at,entries) || entries.size>512) return "template_registry_unreadable";
        for(Id j=0;j<entries.size;++j) {
            Id id{};
            if (!Read(entries.data+0x560*j+ent::CFleetTemplateDesign::ship_design_implementation+
                rt::CShipDesignImplementation_design,id) || id==engine::InvalidId) return "template_registry_unreadable";
            if (id==source) return "source_used_by_fleet_template";
            Id upgrade{};
            if (!Read(entries.data+0x560*j+ent::CFleetTemplateDesign::ship_design_implementation+0x534,upgrade))
                return "template_upgrade_reference_unreadable";
            if (upgrade==source) return "source_used_by_template_upgrade";
        }
        if (!unchanged(at,entries)) return "template_registry_changed";
    }
    for (Id i=0;i<units.size;++i) {
        Id ref{},owner{},model{};
        if (!Read(units.data+0x20*i+ent::CCountryFleetsManager_SOwnedFleetEntry::fleet,ref))
            return "fleet_reference_unreadable";
        if (ref==engine::InvalidId) continue;
        const auto fleet=Resolve(base,db::CFleet,rt::CFleet_id,ref);
        if (!fleet || !Read(fleet+0x44C,owner) || owner!=country || !Read(fleet+ent::CFleet::fleet_template,model) ||
            (model!=engine::InvalidId && !model_ids.contains(model))) return "fleet_reference_unreadable";
        Range ships;
        const auto at=fleet+ent::CFleet::ships;
        if (!read(at,ships)) return "fleet_roster_unreadable";
        for (Id j=0;j<ships.size;++j) {
            Id id{},which{},parent{};
            if (!Read(ships.data+4*j,id)) return "hull_reference_unreadable";
            const auto ship=Resolve(base,db::CShip,rt::CShip_id,id);
            if (!ship || !Read(ship+ent::CShip::fleet,parent) || parent!=ref ||
                !Read(ship+ent::CShip::ship_design_implementation+rt::CShipDesignImplementation_design,which) ||
                which==engine::InvalidId) return "hull_reference_unreadable";
            if (which==source) return "source_used_by_active_ship";
            Id upgrade{};
            if(!Read(ship+ent::CShip::ship_design_implementation+0x534,upgrade))return "ship_upgrade_reference_unreadable";
            if(upgrade==source)return "source_used_by_pending_upgrade";
        }
        if (!unchanged(at,ships)) return "fleet_roster_changed";
    }
    return authority::Actor(base,country,actor) && unchanged(fleets,units) && unchanged(templates,models)
        ? nullptr : "reference_registry_changed";
}
}
