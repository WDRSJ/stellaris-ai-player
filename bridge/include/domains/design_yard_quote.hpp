#pragma once
#include "domains/design_quote.hpp"
#include "domains/designs.hpp"
#include "domains/colonizer_build.hpp"
#include "domains/charge_readback.hpp"
#include <algorithm>
#include <array>
#include <vector>

namespace ai_player::design_quote {
namespace yard {
struct Orbitable { Id station; std::uint8_t kind{2},pad[3]{},extended{},tail[7]{}; Ptr data{}; };
struct Table {
    struct Storage { std::int64_t* values; Id capacity,count; };
    struct Allocator { Ptr vft; std::int64_t* values; Id capacity; };
    Storage* holder;
    Storage storage;
    Allocator* allocator;
    Allocator stack;
    Table(Ptr b,std::int64_t* values,Id n):holder(&storage),storage{values,n,n},allocator(&stack),
        stack{b+0x25366a0,values,n} {}
    Table(const Table&)=delete;
};
static_assert(sizeof(Orbitable)==0x18 && offsetof(Orbitable,extended)==8 &&
    offsetof(Table,storage)==8 && offsetof(Table,allocator)==0x18 && offsetof(Table,stack)==0x20);
inline bool Profile(Ptr b) {
    auto calls=[&](Ptr at,Ptr target) {
        std::uint8_t op{};std::int32_t d{};
        return Read(b+at,op) && op==0xe8 && Read(b+at+1,d) && at+5+d==target;
    };
    return b && sdk::kExeTimestamp==0x6B12A621 && Pointer(b+0xC1EF00)==0x5756551024548948ULL &&
        Pointer(b+0xF5E5F0)==0x0f4420ec83485340ULL && Pointer(b+0xF5E7B0)==0xc98b4c0442b60f44ULL &&
        Pointer(b+0x4B3860)==0x48575620245c8948ULL && calls(0xc1d198,0xf5e7b0) &&
        calls(0xc1d208,0xf5e5f0) && calls(0xc1d26a,0xc1ef00) && calls(0xc1d497,0x4b3860) &&
        Pointer(b+0xC1D29B)==0x00828b4108528b4cULL && Pointer(b+0xC1D4AD)==0x0f020000012cb883ULL;
}
// C1D2AC..C1D49C applies the size-specific and general modifiers only
// for a hull with bit 14. Read the same ordered modifier cache and apply
// the engine's resource table multiplier, preserving fixed-point rounding.
inline std::optional<std::int64_t> Factor(Ptr base,Ptr modifier,Ptr hull) {
    Id flags{};
    if (!hull || !Read(hull+sdk::rt::CShipSize_flags,flags)) return {};
    if (!(flags&(1u<<14))) return 100000;
    std::int64_t size{};
    if (!Read(hull+0x6a8,size)) return {};
    Id key=0x205;
    for (const auto& [at,value]:std::array<std::pair<Ptr,Id>,4>{{
        {0x3396830,0x201},{0x3396818,0x202},{0x3396820,0x203},{0x3396810,0x204}}}) {
        std::int64_t threshold{};
        if (!Read(base+at,threshold)) return {};
        if (size>threshold) {key=value;break;}
    }
    const auto keys=Pointer(modifier+0x10),values=Pointer(modifier+0x38);
    Id n{},count{};
    if (!Read(modifier+0x1c,n) || n>65536 || (n && (!keys || !values ||
        !Read(modifier+0x44,count) || count!=n))) return {};
    std::int64_t total=100000;
    std::set<Id> seen;
    for(Id i=0;i<n;++i) {
        Id current{};
        if(!Read(keys+4*i,current)) return {};
        if(current!=key && current!=0x200) continue;
        const auto defs=Pointer(base+0x2A42D50);
        Id mode{};
        std::int64_t amount{};
        if(!defs || !seen.insert(current).second || !Read(defs+0xb0*current+0xa8,mode) ||
            !Read(values+16*i,amount)) return {};
        if (mode&32) amount=std::clamp<std::int64_t>(amount,0,100000);
        if ((amount>0 && total>INT64_MAX-amount) || (amount<0 && total<INT64_MIN-amount)) return {};
        total+=amount;
    }
    return total>=0?std::optional<std::int64_t>(total):std::nullopt;
}
struct Native {
    Ptr b;
    bool Context(Id c,Id yard,Ptr station,Ptr& modifier) const noexcept {
        Orbitable site{yard};
        Id owner=engine::InvalidId;
        __try {
            reinterpret_cast<void(*)(Ptr*,const Orbitable*)>(b+0xF5E7B0)(&modifier,&site);
            reinterpret_cast<void(*)(Id*,const Orbitable*)>(b+0xF5E5F0)(&owner,&site);
            return owner==c && modifier==station+0xA50 && Pointer(modifier);
        } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
    bool Calculate(const StageUnit& unit,Table& out,std::int64_t factor) const noexcept {
        __try {
            reinterpret_cast<void(*)(const StageUnit*,Table*,std::int64_t,void*)>(b+0xC1EF00)(&unit,&out,100000,nullptr);
            if (factor!=100000) reinterpret_cast<void(*)(Table*,std::int64_t*)>(b+0x4B3860)(&out,&factor);
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
    J Anchor(Id country,Id station,Id design) const {
        if(!Profile(b) || !colonizer_build::MilitaryAvailable(b)) return nullptr;
        auto page=designs::CheckMilitaryQuote(b,country,station,design);
        if(!page.value("readback_complete",false) || !page.contains("options") || page["options"].size()!=1) return nullptr;
        return page["options"][0];
    }
};
// CBuildableShip::CalcCost C1D130 resolves an existing ID solely to obtain
// its selected stage, hull and owner type. For a domestic ship, pass the
// isolated stage to the very same C1EF00 call. No registry insertion, no
// borrowed design ID. The full ordinary source quote must agree to the unit.
template<class Api>
void Draft(J& out,Ptr b,Id c,Ptr actor,Id source,Id yard,Ptr input,Ptr draft,const Api& api) {
    out["quote_starbase_id"]=yard;
    out["cost_complete"]=false;
    out["effective_cost"]=nullptr;
    out["cost_scope"]="native_military_new_build_stage_0";
    out["quoted_stage_index"]=0;
    auto fail=[&](const char* why){out["cost_incomplete_reasons"]=J::array({why});};
    const auto world=Pointer(b+sdk::glob::g_CurrentGameState);
    const auto station=engine::Resolve(b,sdk::db::CStarbase,sdk::rt::CStarbase_id,yard);
    const auto src=Pointer(input+sdk::rt::CShipDesign_stages),copy=Pointer(draft+sdk::rt::CShipDesign_stages);
    const auto hull=Pointer(src+sdk::rt::CShipGrowthStage_ship_size);
    Id owner{},hours{};std::uint8_t cls{};
    if(!world || !station || !src || !copy || src==copy || !hull ||
       hull!=Pointer(copy+sdk::rt::CShipGrowthStage_ship_size) || !Read(hull+0x9F8,cls) || cls ||
       !Read(draft+sdk::ent::CShipDesign::ship_owner_type,owner) || owner ||
       !Read(world+sdk::rt::CGameState_date_hours,hours) || !authority::Actor(b,c,actor))
        return fail("ordinary_military_stage_and_owned_yard_required");
    const auto anchor=api.Anchor(c,yard,source);
    Ptr modifier{};
    if (!anchor.is_object() || !anchor.value("cost_complete",false) || anchor.value("country_id",engine::InvalidId)!=c ||
        anchor.value("starbase_id",engine::InvalidId)!=yard || anchor.value("design_id",engine::InvalidId)!=source ||
        !anchor.contains("cost_raw") || !anchor.at("cost_raw").is_object() || !api.Context(c,yard,station,modifier))
        return fail("native_shipyard_reference_quote_unavailable");
    const auto factor=Factor(b,modifier,hull);
    const auto db=Pointer(b+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto defs=Pointer(db+sdk::rt::TGameDatabase_items);
    Id count{};
    if (!factor || !defs || !Read(db+sdk::rt::TGameDatabase_count,count) || !count || count>4096)
        return fail("native_modifier_or_resource_table_unavailable");
    J amounts,raw;
    for (const auto stage:{src,copy}) {
        std::vector<std::int64_t> values(count);
        Table table(b,values.data(),count);
        if (!api.Calculate(StageUnit{c,0,stage,modifier},table,*factor) || table.holder!=&table.storage ||
            table.allocator!=&table.stack || table.storage.values!=values.data() || table.storage.capacity!=count ||
            table.storage.count!=count) return fail("native_stage_cost_unavailable");
        amounts=raw=J::object();
        std::set<std::string> keys;
        for (Id i=0;i<count;++i) {
            auto key=engine::DefinitionKey(Pointer(defs+i*sizeof(Ptr)));
            if (key.empty() || !keys.insert(key).second) return fail("resource_identity_ambiguous");
            if (values[i]) {
                raw[key]=std::to_string(values[i]);
                amounts[key]=values[i]/100000.0;
            }
        }
        if (stage==src && raw!=anchor.at("cost_raw")) return fail("reference_buildable_price_disagrees");
    }
    const auto check=api.Anchor(c,yard,source);
    Ptr again{};Id current{};
    if (check!=anchor || world!=Pointer(b+sdk::glob::g_CurrentGameState) ||
        !Read(world+sdk::rt::CGameState_date_hours,current) || hours!=current ||
        station!=engine::Resolve(b,sdk::db::CStarbase,sdk::rt::CStarbase_id,yard) ||
        !api.Context(c,yard,station,again) || again!=modifier || factor!=Factor(b,modifier,hull) ||
        db!=Pointer(b+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance) ||
        defs!=Pointer(db+sdk::rt::TGameDatabase_items) || !Read(db+sdk::rt::TGameDatabase_count,current) ||
        count!=current || !authority::Actor(b,c,actor)) return fail("shipyard_quote_context_changed");
    auto stock=charge::Read(b,world,c);
    J deficit=stock.country?J::object():J(nullptr);
    if (stock.country) for (const auto& [key,v]:raw.items()) {
        if (!stock.balances.contains(key)) {deficit=nullptr;break;}
        const auto needed=std::stoll(v.get<std::string>()),have=stock.balances.at(key).get<std::int64_t>();
        if (needed>0 && have<needed)
            deficit[key]=(static_cast<std::uint64_t>(needed)-static_cast<std::uint64_t>(have))/100000.0;
    }
    out.update({{"cost_complete",true},{"cost_incomplete_reasons",J::array()},{"cost_raw",raw},
        {"effective_cost",amounts},{"resource_deficit",deficit},{"reference_quote_matches",true},
        {"cost_source","native_stage_table_at_verified_shipyard"},{"includes_growth_upgrades",false},
        {"reference_design_id",source},{"hull_cost_factor_raw",std::to_string(*factor)}});
}
} // namespace yard
} // namespace ai_player::design_quote
