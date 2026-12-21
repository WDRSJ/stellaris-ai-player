#pragma once
#include "sdk/access.hpp"
#include <nlohmann/json.hpp>
#include <map>
#include <set>

namespace ai_player::design_quote {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;
using engine::Pointer;
using engine::Read;

// 4.6.2 stage-only quote, never instantiate a ship or resolve a design by ID.
// 18BA2D9..30D and DBD466..496 use the static null modifier for cost.
// 7E032E..369 supplies the owning country's modifier for upkeep.
struct StageUnit { Id country, reserved; Ptr stage, modifier; };
static_assert(sizeof(StageUnit)==24 && offsetof(StageUnit,stage)==sdk::rt::CShipGrowthStageEconomicUnit_stage &&
    offsetof(StageUnit,modifier)==sdk::rt::CShipGrowthStageEconomicUnit_modifier);
struct NativeRate {
    Ptr base;
    bool operator()(bool upkeep,const StageUnit& unit,Ptr resource,std::int64_t& raw) const noexcept {
        using Compute=std::int64_t*(*)(const StageUnit*,std::int64_t*,Ptr,std::int64_t,void*);
        if (!base || !unit.stage || !unit.modifier || !Pointer(unit.modifier) || !resource) return false;
        const auto target=base+(upkeep?sdk::fn::CShipGrowthStageEconomicUnit_CalcUpkeepResource:0xDE2DB0);
        if (Pointer(target)!=0x44894C20245C8948ULL) return false;
        if (upkeep) {
            if (Pointer(base+0x7E032E)!=0x41000036708D8D49ULL || Pointer(base+0x7E0369)!=0x458B480006A9C2E8ULL ||
                Pointer(base+0x84B0DB)!=0x48000000E0B38B4CULL || Pointer(base+0x84B261)!=0x64894CFFC1842AE8ULL ||
                Pointer(base+0x84B28B)!=0x8D8B48FFC18AA0E8ULL) return false;
        } else if (Pointer(base+0x18BA2D9)!=0x4801A9F8100D8B48ULL || Pointer(base+0x18BA30D)!=0xC93345FF528A9EE8ULL ||
            Pointer(base+0xDBD496)!=0x3D8B4C00025915E8ULL || Pointer(base+0xDE32E1)!=0x64894CFF68B68AE8ULL ||
            Pointer(base+0xDE330B)!=0x8D8B48FF68BD00E8ULL) return false;
        __try { return reinterpret_cast<Compute>(target)(&unit,&raw,resource,100000,nullptr)==&raw; }
        __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
};

template<class Rate>
void ReadStage(J& out,Ptr base,Id country,Ptr actor,Ptr stage,Rate rate) {
    out["cost_complete"]=false;
    out["effective_cost"]=nullptr;
    out["stage_build_cost"]=nullptr;
    out["stage_upkeep"]=nullptr;
    auto& reasons=out["cost_incomplete_reasons"]=J::array({"shipyard_and_buildable_modifiers_not_applied",
        "fleet_ship_and_script_modifiers_unverified"});
    const auto db=Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto data=Pointer(db+sdk::rt::TGameDatabase_items);
    Id count{};
    if (!db || !data || !Read(db+sdk::rt::TGameDatabase_count,count) || !count || count>256 ||
        !actor || !stage || engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country)!=actor) {
        reasons.push_back("stage_resource_catalog_or_actor_unavailable");return;
    }
    std::map<std::string,Ptr> resources;
    for (Id i=0;i<count;++i) {
        auto p=Pointer(data+i*sizeof(Ptr));
        auto key=engine::DefinitionKey(p);
        if (!p || key.empty() || !resources.emplace(key,p).second) {
            reasons.push_back("stage_resource_identity_ambiguous");return;
        }
    }
    const auto neutral=Pointer(base+sdk::glob::TPdxNullObject_CStaticModifier_pInstance);
    for (bool upkeep:{false,true}) {
        const auto modifier=upkeep?actor+0x3670:(neutral?neutral+0x78:0);
        const StageUnit unit{country,0,stage,modifier};
        auto values=J::object();
        bool ok=modifier!=0;
        for (const auto& [key,resource]:resources) {
            std::int64_t raw{};
            if (!ok || !rate(upkeep,unit,resource,raw) || raw>9007199254740991LL || raw< -9007199254740991LL) {
                ok=false;break;
            }
            if (raw) values[key]=raw/100000.0;
        }
        if (ok) out[upkeep?"stage_upkeep":"stage_build_cost"]=std::move(values);
        else reasons.push_back(upkeep?"native_stage_upkeep_unavailable":"native_stage_build_cost_unavailable");
    }
}
} // namespace ai_player::design_quote
