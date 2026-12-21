#pragma once
#include "domains/design_pair.hpp"
#include "domains/design_yard_quote.hpp"
#include <functional>
#include <cmath>

// CCreateOrUpdateShipDesignCommand replaces a roster ID. A single-player
// component edit uses the native section API directly, only for an unused
// owned design. Never rewrite design IDs or swap objects in the database.
namespace ai_player::design_component_edit {
using namespace design_pair;
inline constexpr auto Mode="native_component_edit";
inline bool Profile(Ptr b) noexcept {
    // E91B56 compares the slot keys. E91BC5..D4 selects the existing row,
    // bypassing the grow/construct path at E91B72. 11D47F4..FC is the
    // designer's setter followed by the native stage resource update.
    return b && Pointer(b+sdk::fn::CShipDesignSection_SetComponentOnSlot)==0x4856551024548948ULL &&
        Pointer(b+0xe91b56)==0x74c0850135e555e8ULL && Pointer(b+0xe91bc5)==0x48db6348a978db85ULL &&
        Pointer(b+0xe91bcc)==0x505d034805e3c148ULL && Pointer(b+0xe91bd0)==0xccccabeb505d0348ULL &&
        Pointer(b+0xe91b8b)==0x186b894810438948ULL && Pointer(b+0xe91bb5)==0x245c8b4808438948ULL &&
        Pointer(b+0x11d47f4)==0xce8b48ffcbd2c7e8ULL && Pointer(b+0x11d47fc)==0x8b8d48ffcbb3cfe8ULL &&
        Pointer(b+sdk::fn::CShipGrowthStage_UpdateResources)==0x54415718245c8948ULL &&
        Pointer(b+sdk::fn::CShipGrowthStage_IsValidToSaveForCountry)==0x74894810245c8948ULL &&
        Pointer(b+sdk::fn::CShipDesign_CalcLongName)==0x4156415756535540ULL;
}
// In addition to owned references, rule out captured hulls, loaned ships,
// other countries' registries and detached templates. No foreign data is
// returned. The scan runs only on explicit same-ID requests.
template<class Check>
inline bool Every(Ptr b,Ptr db,std::ptrdiff_t idOffset,Check inspect){
    const auto table=engine::OpenReferenceTable(b,db);
    if(!table.slots||!table.capacity||table.capacity>1048576)return false;
    for(Id i=0;i<table.capacity;++i){
        Ptr obj{};
        if(!Read(table.slots+i*rt::TPdxRefDatabase_slot_size+rt::TPdxRefDatabase_slot_object,obj))return false;
        if(!obj)continue;
        Id id{};
        if(!Read(obj+idOffset,id)||id==InvalidId||(id&rt::TPdxRef_index_mask)!=i||
           !inspect(obj,id)||table.At(i)!=obj)return false;
    }
    const auto again=engine::OpenReferenceTable(b,db);
    return table.slots==again.slots&&table.capacity==again.capacity;
}
inline const char* Isolated(Ptr b,Id country,Id source){
    auto clear=[&](Ptr unit){
        Id current{},upgrade{};
        return Read(unit+rt::CShipDesignImplementation_design,current)&&current!=source&&
            Read(unit+0x534,upgrade)&&upgrade!=source;
    };
    if(!Every(b,db::CShip,rt::CShip_id,[&](Ptr obj,Id){
        return clear(obj+ent::CShip::ship_design_implementation);
    }))return "global_ship_reference_or_unreadable";
    if(!Every(b,db::CFleetTemplate,rt::CFleetTemplate_id,[&](Ptr obj,Id){
        const auto at=obj+ent::CFleetTemplate::fleet_template_design;
        Span rows;
        if(!rows.open(at,512))return false;
        for(Id i=0;i<rows.size;++i)
            if(!clear(rows.data+0x560*i+ent::CFleetTemplateDesign::ship_design_implementation))return false;
        return rows.stable(at);
    }))return "global_template_reference_or_unreadable";
    unsigned owned=0;
    if(!Every(b,db::CCountry,rt::CCountry_id,[&](Ptr obj,Id id){
        const auto at=obj+ent::CCountry::ship_design_collection+ent::CShipDesignCollection::ship_design+rt::CPdxArray_data;
        Span rows;
        if(!rows.open(at))return false;
        for(Id i=0;i<rows.size;++i){
            Id ref{};
            if(!Read(rows.data+4*i,ref))return false;
            if(ref==source&&(id!=country||++owned!=1))return false;
        }
        return rows.stable(at);
    })||owned!=1)return "shared_design_or_unreadable";
    return nullptr;
}
// This identifies the one occupied row the setter will find. Preserve
// address, count, mount and backlink across both native recalculations.
struct Row {
    Ptr at{},data{};Id size{};
    bool operator==(const Row&)const=default;
    explicit operator bool()const{return at!=0;}
};
inline Row Occupied(Ptr section,Ptr mount,Ptr component){
    const auto at=section+rt::CShipDesignSection_components;
    Span parts;
    if(!section||!mount||!component||!parts.open(at,512))return {};
    Row found;
    for(Id n=0;n<parts.size;++n){
        const auto row=parts.data+n*rt::CShipDesignComponent_size;
        const auto slot=Pointer(row+rt::CShipDesignComponent_slot);
        if(!slot)return {};
        if(slot==mount){
            if(found||Pointer(row+rt::CShipDesignComponent_template)!=component||Pointer(row+0x18)!=section)return {};
            found={row,parts.data,parts.size};
        }
    }
    return parts.stable(at)?found:Row{};
}
struct SlotDelta {
    Id section{},slot{};
    std::string key,before,after;
};
struct Evidence {
    Id section{},slot{},yard=InvalidId;
    std::string key,before,after;
    double power{};
    J price=nullptr;
    std::vector<SlotDelta> additional;
    SlotDelta first() const {return {section,slot,key,before,after};}
    // A current source snapshot has stage indices. DraftLayout uses the
    // array position. Reconstruct the exact expected snapshot, including
    // metadata and every unrelated component, without issuing a new token.
    J Expected(const J& baseline,const J& layout)const{
        if(Invalid()||!baseline.contains("stages")||!baseline.at("stages").is_array()||
           baseline.at("stages").size()!=1||!layout.is_array()||layout.size()!=1)return nullptr;
        auto result=baseline;
        auto& stage=result.at("stages")[0];
        if(!stage.contains("stage_index")||stage.at("stage_index")!=0||!stage.contains("sections"))return nullptr;
        std::set<std::pair<Id,Id>> visited;
        auto apply=[&](const SlotDelta& d){
            if(d.before.empty()||d.after.empty()||d.before==d.after||d.key.empty()||
                !visited.emplace(d.section,d.slot).second||d.section>=stage.at("sections").size())return false;
            auto& sec=stage.at("sections")[d.section];
            if(!sec.contains("slots")||d.slot>=sec.at("slots").size())return false;
            auto& row=sec.at("slots")[d.slot];
            if(!row.contains("slot_index")||row.at("slot_index")!=d.slot||
               !row.contains("slot_key")||row.at("slot_key")!=d.key||
               !row.contains("component_key")||row.at("component_key")!=d.before)return false;
            row["component_key"]=d.after;
            return true;
        };
        if(!apply(first()))return nullptr;
        for(const auto& d:additional)if(!apply(d))return nullptr;
        auto expected=layout[0];
        if(!expected.is_object()||expected.contains("stage_index"))return nullptr;
        expected["stage_index"]=0;
        return expected==stage?result:J(nullptr);
    }
    bool Invalid()const{
        return yard==InvalidId||key.empty()||before.empty()||after.empty()||before==after||
            !price.is_object()||!std::isfinite(power)||power<0;
    }
    void Describe(J& data)const{
        data.update({{"edit_section_index",section},{"edit_slot_index",slot},{"edit_slot_key",key},
            {"before_component_key",before},{"after_component_key",after},
            {"quote_starbase_id",yard},{"changed_component_count",1+additional.size()}});
        auto& rows=data["component_changes"]=J::array();
        auto describe=[&](const SlotDelta& d){
            rows.push_back({{"section_index",d.section},{"slot_index",d.slot},{"slot_key",d.key},
                {"before_component_key",d.before},{"after_component_key",d.after}});
        };
        describe(first());
        for(const auto& d:additional)describe(d);
    }
    bool Verify(Ptr b,Id c,Id source,J& out)const{
        if(Isolated(b,c,source))return false;
        const auto obj=Resolve(b,db::CShipDesign,rt::CShipDesign_id,source);
        if(!obj||designs::Power(b,Pointer(obj+rt::CShipDesign_stages))!=power)return false;
        auto check=design_quote::yard::Native{b}.Anchor(c,yard,source);
        if(!check.is_object()||!check.value("cost_complete",false)||check.at("country_id")!=c||
           check.at("starbase_id")!=yard||check.at("design_id")!=source||check.at("cost_raw")!=price)return false;
        out.update({{"source_unreferenced",true},{"power_balance",power},{"shipyard_quote_confirmed",true},
            {"cost_complete",true},{"cost_raw",price},{"cost_scope","native_military_new_build_stage_0"}});
        return true;
    }
};
// Only the synchronous Validate callback may borrow a Prepared. The ledger
// keeps Evidence alone and can never replay the callback.
struct Prepared {
    Evidence evidence;
    std::function<bool()> ready,apply;
};
} // namespace ai_player::design_component_edit
