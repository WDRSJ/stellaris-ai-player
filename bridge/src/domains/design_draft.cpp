#include "domains/design_draft.hpp"
#include "domains/design_commit.hpp"
#include "domains/design_blank.hpp"
#include "domains/design_catalog.hpp"
#include "domains/designs.hpp"
#include "domains/design_quote.hpp"
#include "domains/design_yard_quote.hpp"
#include "domains/design_revision.hpp"
#include "domains/design_usage.hpp"
#include "domains/design_reason.hpp"
#include "core/authority.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <set>

namespace ai_player::design_draft {
namespace {
using Json=nlohmann::json;
using Id=std::uint32_t;
using Byte=std::uint8_t;
using Ptr=std::uintptr_t;
using Pos=std::pair<Id,Id>;
namespace edit=design_component_edit;
using engine::Read;
using engine::Pointer;
using engine::InvalidId;
namespace rt=sdk::rt;
namespace ent=sdk::ent;
namespace fn=sdk::fn;
namespace cmd=sdk::cmd::create_or_update_ship_design;
static_assert(sdk::kExeTimestamp==0x6B12A621 && cmd::kSize==0x238 && cmd::design==0x20);
struct Recipe {
    Id source=InvalidId;
    std::string hull;
    Id stage_index{};
    std::string name;
    std::string version;
    bool replace{},migrate{},inplace{};
    Id yard=InvalidId;
    std::optional<bool> automatic;
    std::map<Id,std::string> sections;
    std::map<Pos,std::string> slots;
    std::set<std::string> cores;
    std::vector<Recipe> additional;
};
bool Text(const Json& j,size_t cap) {
    if (!j.is_string()) return false;
    auto& s=j.get_ref<const std::string&>();
    return !s.empty() && s.size()<=cap && engine::IsUtf8(s) && s.front()!=' ' && s.back()!=' ' &&
        std::none_of(s.begin(),s.end(),[](unsigned char c){return c<32 || c==127;});
}
bool Index(const Json& j,const char* key,Id cap) {
    return j.contains(key) && j[key].is_number_integer() && j[key].get<std::uint64_t>()<cap;
}
bool Parse(const Json& j,Recipe& r) {
    r=Recipe{};
    if (!j.is_object() || j.contains("hull_key")==j.contains("base_design_id") ||
        !j.contains("name") || !Text(j["name"],96)) return false;
    if(j.contains("hull_key")){
        if(!Text(j["hull_key"],4096)||j.contains("expected_version")||j.contains("revision_mode")||
           j.contains("quote_starbase_id"))return false;
        r.hull=j["hull_key"].get<std::string>();
    }else{
        if(!Index(j,"base_design_id",InvalidId))return false;
        r.source=j["base_design_id"].get<Id>();
    }
    r.name=j["name"].get<std::string>();
    for (const auto& [k,v]:j.items()) {
        if (k=="base_design_id" || k=="hull_key" || k=="name") continue;
        if (k=="stage_index" && Index(j,"stage_index",32)) {r.stage_index=v.get<Id>();continue;}
        if (k=="expected_version" && Text(v,96)) {r.version=v.get<std::string>();continue;}
        if (k=="revision_mode" && (v=="native_replace" || v=="save_as_new_design" || v==design_migration::Mode || v==edit::Mode)) {
            r.migrate=v==design_migration::Mode;
            r.inplace=v==edit::Mode;
            r.replace=r.inplace||r.migrate||v=="native_replace";continue;
        }
        if (k=="auto_upgrade"&&v.is_boolean()){r.automatic=v.get<bool>();continue;}
        if (k=="quote_starbase_id" && Index(j,"quote_starbase_id",InvalidId)) {r.yard=v.get<Id>();continue;}
        if (!v.is_array()) return false;
        if(k=="additional_stages"&&!v.empty()&&v.size()<=31){
            std::set<Id> indices;
            for(const auto& item:v){
                if(!item.is_object()||!Index(item,"stage_index",32)||!indices.insert(item.at("stage_index").get<Id>()).second)
                    return false;
                for(const auto& field:item.items())if(field.key()!="stage_index"&&field.key()!="slots"&&
                    field.key()!="sections"&&field.key()!="core_components")return false;
                auto stage=item;
                if(!r.hull.empty())stage["hull_key"]=r.hull;
                else stage["base_design_id"]=r.source;
                stage["name"]=r.name;
                Recipe part;
                if(!Parse(stage,part)||(part.sections.empty()&&part.slots.empty()&&part.cores.empty()))return false;
                r.additional.push_back(std::move(part));
            }
        }else if (k=="sections" && v.size()<=256) {
            for (const auto& s:v) {
                if (s.size()!=2 || !Index(s,"section_index",256) || !s.contains("section_key") ||
                    !Text(s["section_key"],4096) || !r.sections.emplace(s["section_index"].get<Id>(),
                        s["section_key"].get<std::string>()).second) return false;
            }
        } else if (k=="slots" && v.size()<=512) {
            for (const auto& s:v) {
                if (s.size()!=3 || !Index(s,"section_index",256) || !Index(s,"slot_index",512) ||
                    !s.contains("component_key") || (!s["component_key"].is_null()&&!Text(s["component_key"],4096)) ||
                    !r.slots.emplace(Pos{s["section_index"].get<Id>(),s["slot_index"].get<Id>()},
                        s["component_key"].is_null()?std::string{}:s["component_key"].get<std::string>()).second) return false;
            }
        } else if (k=="core_components" && v.size()<=256) {
            for (const auto& c:v) if (!Text(c,4096) || !r.cores.insert(c.get<std::string>()).second) return false;
        } else return false;
    }
    if(std::ranges::any_of(r.additional,[&](const auto& part){return part.stage_index==r.stage_index;}))return false;
    if(r.inplace && (!r.additional.empty()||r.automatic.has_value() || r.stage_index || r.yard==InvalidId || r.slots.empty() || std::ranges::any_of(r.slots,[](const auto& item){return item.second.empty();}) || !r.sections.empty() || !r.cores.empty()))return false;
    return !r.replace || !r.version.empty();
}
bool Solo(Ptr b,bool paired=false) {
    auto idler=Pointer(b+sdk::glob::g_CurrentInGameIdler);
    Byte mp{},busy{}; Ptr loading{};
    return idler && Read(idler+rt::CGameIdler_is_multiplayer,mp) && mp==Byte(paired) &&
        Read(idler+rt::CInGameIdler_busy,busy) && !busy &&
        Read(b+sdk::glob::s_pLoadGameProgress,loading) && !loading;
}
const char* Inspect(Ptr b) noexcept {
    const auto vt=b+cmd::kVtableRva;
    if (!(b && Pointer(vt)==b+0xD38670 && Pointer(vt+8*8)==b+0x1ECF870 && Pointer(vt+9*8)==b+0x1ECF220 &&
        Pointer(b+fn::CCreateOrUpdateShipDesignCommand_CtorCountry)==0x74894810245C8948ULL &&
        Pointer(b+0xF38320)==0x83485308244C8948ULL)) return "design_command_profile";
    if (!(Pointer(b+0x723A90)==0x44894C08245C8948ULL &&
        Pointer(b+fn::CComponentTemplate_CanBeBuiltBy)==0x74894810245C8948ULL &&
        Pointer(b+fn::CShipDesignSection_SetComponentOnSlot)==0x4856551024548948ULL)) return "design_component_profile";
    if (!(Pointer(b+fn::CShipGrowthStage_UpdateResources)==0x54415718245C8948ULL &&
        Pointer(b+fn::CShipGrowthStage_IsValidToSaveForCountry)==0x74894810245C8948ULL &&
        Pointer(b+fn::CShipDesign_CalcLongName)==0x4156415756535540ULL)) return "design_stage_profile";
        // Verify the CString operation we invoke. Do not call the process
        // allocator directly or own the string's capacity/free policy.
    if (!(Pointer(b+fn::CString_Assign)==0x6C894810245C8948ULL &&
        Pointer(b+0x174314)==0x798D481028798348ULL &&
        Pointer(b+0x1743C1)==0xC38B4850246C8B48ULL)) return "design_name_assignment_profile";
    return nullptr;
}
template<class T> bool Put(Ptr destination,const T& value) {
    return engine::Copy(reinterpret_cast<void*>(destination),reinterpret_cast<Ptr>(&value),sizeof(value));
}
struct Native {
    Ptr b;
    std::optional<double> Power(Ptr stage) const {return designs::Power(b,stage);}
    const char* Revision(Id country,const Recipe& r) const {
        return design_migration::Revision(b,country,r.source,r.version,r.replace,nullptr,r.inplace,r.migrate);
    }
    std::optional<bool> SectionAllowed(Ptr tmpl,Ptr actor) const noexcept {
        if (Pointer(b+0x11F0F25)!=0x850000025C866349ULL || Pointer(b+0x11F0F48)!=0x4811743001443945ULL ||
            Pointer(b+0x11F0F72)!=0x0F00000230868B49ULL || Pointer(b+0x11F0FD4)!=0x0FC084FF544897E8ULL ||
            Pointer(b+0x735870)!=0x74894808245C8948ULL) return {};
        __try {return reinterpret_cast<bool(*)(Ptr,Ptr)>(b+0x735870)(tmpl,actor);}
        __except(EXCEPTION_EXECUTE_HANDLER) {return {};}
    }
    bool ResetSection(Ptr section,Ptr tmpl,Id count) const noexcept {
        // Change the isolated section only. Preserve its mount and ownership.
        // 11D3495..A6 removes a component range with the native destructor.
        // 11EDF50 installs the template pointer and starts with no components.
        if (Pointer(b+0x11EDF50)!=0x55058D48405E8948ULL || Pointer(b+0x11EDF62)!=0x587E894C507E894CULL ||
            Pointer(b+0x11D34A2)!=0x410565E848498D49ULL || Pointer(b+0x5E3A10)!=0x7C894818245C8948ULL) return false;
        __try {
            if (count && reinterpret_cast<Id(*)(Ptr,Id,Id)>(b+0x5E3A10)(section+0x48,0,count)!=count) return false;
            Id left{};
            return Read(section+rt::CShipDesignSection_component_count,left) && !left &&
                Put(section+rt::CShipDesignSection_template,tmpl);
        } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
    void Quote(Json& out,Id country,Ptr actor,Ptr stage) const {
        design_quote::ReadStage(out,b,country,actor,stage,design_quote::NativeRate{b});
    }
    bool Ctor(Ptr obj,Ptr source,Id country) const noexcept {
        __try { return reinterpret_cast<Ptr(*)(Ptr,Ptr,Id)>(b+fn::CCreateOrUpdateShipDesignCommand_CtorCountry)(obj,source,country)==obj; }
        __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
    void Drop(Ptr obj) const noexcept {
        // Stack storage. Scalar deleting destructor flag 0 only destroys its contents.
        __try { reinterpret_cast<Ptr(*)(Ptr,unsigned)>(b+0xD38670)(obj,0); }
        __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    bool Assign(Ptr str,const char* text,size_t n) const noexcept {
        using AssignString=Ptr(*)(Ptr,const char*,size_t);
        __try {return reinterpret_cast<AssignString>(b+fn::CString_Assign)(str,text,n)==str;}
        __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
    std::optional<bool> Allowed(Ptr comp,Ptr stage,Ptr actor,Ptr slot) const noexcept {
        // FAE0E2..F3 passes country to the lower check. Avoid FAE090's local player lookup.
        __try {
            return reinterpret_cast<bool(*)(Ptr,Ptr,Id)>(b+fn::CComponentTemplate_CanBeBuiltBy)(comp,actor,0) &&
                reinterpret_cast<bool(*)(Ptr,Ptr,Ptr,Ptr,void*)>(b+0x723A90)(comp,stage,actor,slot,nullptr);
        } __except(EXCEPTION_EXECUTE_HANDLER) {return {};}
    }
    // Request a tooltip only after a negative result. 723BC6..723BE6
    // reads the optional CString in argument 5. Never recompute the design
    // name or resource arrays while formatting the reason.
    void Explain(Ptr obj,Ptr stage,Ptr actor,Ptr comp,Ptr slot,void* reason,bool& countryDenied) const noexcept {
        if(!reason)return;
        __try {
            if(comp){
                if(!reinterpret_cast<bool(*)(Ptr,Ptr,Id)>(b+fn::CComponentTemplate_CanBeBuiltBy)(comp,actor,0)){
                    countryDenied=true;
                    return;
                }
                reinterpret_cast<bool(*)(Ptr,Ptr,Ptr,Ptr,void*)>(b+0x723A90)(comp,stage,actor,slot,reason);
            }else if(stage){
                reinterpret_cast<bool(*)(Ptr,Id,Ptr,void*)>(b+fn::CShipGrowthStage_IsValidToSaveForCountry)(stage,0,actor,reason);
            }else reinterpret_cast<bool(*)(Ptr,void*)>(b+0x1ECF870)(obj,reason);
        } __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    bool Install(Ptr sec,Ptr comp,Ptr slot) const noexcept {
        __try {reinterpret_cast<void(*)(Ptr,Ptr,Ptr)>(b+fn::CShipDesignSection_SetComponentOnSlot)(sec,comp,slot);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
    bool Save(Ptr copy,Ptr stage,Ptr actor,bool& valid) const noexcept {
        __try {
            reinterpret_cast<void(*)(Ptr)>(b+fn::CShipDesign_CalcLongName)(copy);
            reinterpret_cast<void(*)(Ptr)>(b+fn::CShipGrowthStage_UpdateResources)(stage);
            valid=reinterpret_cast<bool(*)(Ptr,Id,Ptr,void*)>(b+fn::CShipGrowthStage_IsValidToSaveForCountry)(stage,0,actor,nullptr);
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
    bool Check(Ptr obj,bool& valid) const noexcept {
        __try {valid=reinterpret_cast<bool(*)(Ptr,void*)>(b+0x1ECF870)(obj,nullptr);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
};
template<class Api>
bool Rename(Api& api,Ptr source,Ptr copy,const designs::Name& expected,const std::string& text) {
    constexpr auto key=ent::CShipDesign::name+ent::CPersistentName::key;
    engine::PdxString old{},s{};
    Id variables{};
    if (!Read(copy+ent::CShipDesign::name+ent::CPersistentName::variables,variables) || variables ||
        !Read(source+key,old) || !Read(copy+key,s) || s.capacity<15 || s.size>s.capacity || s.capacity>4096 ||
        (s.capacity>15 && (!s.heap_text || (old.capacity>15 && old.heap_text==s.heap_text)))) return false;
    static_assert(ent::CPersistentName::key-rt::CString_text==8);
    return source!=copy && designs::MatchesNameStorage(source,expected) && designs::MatchesNameStorage(copy,expected) &&
        api.Assign(copy+key-rt::CString_text,text.c_str(),text.size()) &&
        engine::String(copy+key)==text && designs::MatchesNameStorage(source,expected) &&
        Put(copy+ent::CShipDesign::name+ent::CPersistentName::literal,Byte{1});
}
struct Array {
    Ptr data{}; Id n{};
    bool Open(Ptr at,Id cap) {
        return Read(at,data) && Read(at+12,n) && n<=cap && (!n || data);
    }
};
bool Fits(Ptr slot,Ptr component) {
    Byte s{},t{},cs{},ct{};
    return Read(slot+rt::CComponentSlot_size_kind,s) && Read(slot+rt::CComponentSlot_type_kind,t) &&
        Read(component+rt::CComponentTemplate_size_kind,cs) && Read(component+rt::CComponentTemplate_type_kind,ct) &&
        (s==rt::kComponentSizeAny || s==cs) && (t==rt::kComponentTypeAny || t==ct);
}
struct Layout {
    Ptr stage{},hull{},cores{};
    std::map<Ptr,Ptr> core_at;
    std::map<Pos,Ptr> slots,installed;
    std::map<Ptr,Ptr> required;
    std::vector<Ptr> sections,templates;
    std::set<Ptr> storage;
    bool Open(Ptr design,const std::set<Ptr>& known,Id index=0) {
        Array stages,secs,core;
        if (!stages.Open(design+rt::CShipDesign_stages,32) || index>=stages.n) return false;
        stage=stages.data+index*0x110;
        hull=Pointer(stage+rt::CShipGrowthStage_ship_size);
        std::uint64_t flags{};
        if (!hull || !Read(hull+rt::CShipSize_flags,flags) || !(flags&2) ||
            !secs.Open(stage+rt::CShipGrowthStage_sections,256) || !secs.n ||
            !core.Open(stage+rt::CShipGrowthStage_components,256)) return false;
        storage={stage,secs.data}; cores=core.data;
        if (cores) storage.insert(cores);
        // UpdateResources (E8FBE2..FD00) rewrites these four scratch arrays.
        for (auto offset:{0xB0,0xC8,0xE0,0xF8}) {
            Array resources;
            if (!resources.Open(stage+offset,65536)) return false;
            if (resources.data && !storage.insert(resources.data).second) return false;
        }
        for (Id i=0;i<core.n;++i) {
            Ptr at=cores+i*8,c=Pointer(at),set=Pointer(c+rt::CComponentTemplate_component_set);
            if (!known.contains(c) || !set || !required.emplace(set,c).second) return false;
            core_at.emplace(set,at);
        }
        for (Id i=0;i<secs.n;++i) {
            Ptr sec=Pointer(secs.data+i*8),tmpl=Pointer(sec+rt::CShipDesignSection_template);
            Array mounts,parts;
            if (!sec || !tmpl || !storage.insert(sec).second || !mounts.Open(tmpl+rt::CSectionTemplate_slots,512) ||
                !parts.Open(sec+rt::CShipDesignSection_components,mounts.n) ||
                (parts.data && !storage.insert(parts.data).second)) return false;
            sections.push_back(sec); templates.push_back(tmpl);
            for (Id j=0;j<mounts.n;++j) slots[{i,j}]=mounts.data+j*rt::CComponentSlot_size;
            for (Id j=0;j<parts.n;++j) {
                Ptr row=parts.data+j*rt::CShipDesignComponent_size;
                Ptr slot=Pointer(row+rt::CShipDesignComponent_slot),c=Pointer(row+rt::CShipDesignComponent_template);
                Ptr delta=slot-mounts.data;
                if (!slot || delta%rt::CComponentSlot_size || delta/rt::CComponentSlot_size>=mounts.n ||
                    !known.contains(c) || !Fits(slot,c) ||
                    !installed.emplace(Pos{i,Id(delta/rt::CComponentSlot_size)},c).second) return false;
            }
        }
        return true;
    }
    bool Same(const Layout& o) const {
        return hull==o.hull && templates==o.templates && slots==o.slots && installed==o.installed && required==o.required;
    }
};
// Same mount ID, corresponding mount string, eligible hull and native country
// condition as the 4.6.2 section picker. Reject ambiguous modded templates.
Ptr Section(Ptr b,Ptr section,Ptr hull,const std::string& key) {
    const auto db=Pointer(b+sdk::glob::TGameDatabase_CShipDesignTemplatesDatabase_pInstance);
    Array definitions,sizes;
    Ptr selected{};
    if (!db || !definitions.Open(db+0x20,65536)) return 0;
    for (Id i=0;i<definitions.n;++i) {
        const auto t=Pointer(definitions.data+i*sizeof(Ptr));
        if (!t) return 0;
        if (engine::DefinitionKey(t)!=key) continue;
        if (selected && selected!=t) return 0;
        selected=t;
    }
    Byte wildcard{};
    if (!selected ||
        !sizes.Open(selected+0x230,4096) || !Read(selected+0x240,wildcard) || wildcard>1) return 0;
    bool fits=wildcard!=0;
    for (Id j=0;j<sizes.n;++j) fits|=Pointer(sizes.data+j*sizeof(Ptr))==hull;
    return fits&&design_blank::FitsMount(section,selected)?selected:0;
}
template<class Api>
const char* ChangeSections(Ptr b,Ptr actor,Layout& plan,const Recipe& r,Api& api,Json& out,size_t& changes) {
    for (const auto& [index,key]:r.sections) {
        auto failure=[&](const char* why){
            out.update({{"failed_section_index",index},{"failed_section_key",key}});
            return why;
        };
        if (index>=plan.sections.size()) return failure("invalid_section_index");
        const auto sec=plan.sections[index];
        const auto tmpl=Section(b,sec,plan.hull,key);
        Array slots,parts;
        if (!tmpl) return failure("section_not_allowed");
        // A complete loadout can include the current template. Preserve its
        // installed components and apply the requested slot edits normally.
        if (tmpl==plan.templates[index]) continue;
        const std::optional<bool> allowed=api.SectionAllowed(tmpl,actor);
        if (!allowed || !slots.Open(tmpl+rt::CSectionTemplate_slots,512) ||
            !parts.Open(sec+rt::CShipDesignSection_components,512)) return failure("section_check_unavailable");
        if (!*allowed) return failure("section_not_allowed");
        std::set<std::string> keys;
        Id missing{};
        for (Id i=0;i<slots.n;++i) {
            const auto name=engine::String(slots.data+i*rt::CComponentSlot_size+rt::CComponentSlot_name);
            if (name.empty() || !keys.insert(name).second) return failure("section_slot_identity_unavailable");
            if (!r.slots.contains({index,i})) {
                if (!missing) out.update({{"failed_slot_index",i},{"failed_slot_key",name}});
                ++missing;
            }
        }
        if (missing) {
            out["missing_slot_count"]=missing;
            return failure("complete_section_loadout_required");
        }
        if (!api.ResetSection(sec,tmpl,parts.n)) return failure("section_install_failed");
        ++changes;
        plan.templates[index]=tmpl;
        std::erase_if(plan.slots,[index](const auto& row){return row.first.first==index;});
        std::erase_if(plan.installed,[index](const auto& row){return row.first.first==index;});
        for (Id i=0;i<slots.n;++i) plan.slots[{index,i}]=slots.data+i*rt::CComponentSlot_size;
    }
    return nullptr;
}
template<class Api>
Json Run(Ptr b,Id country,const Recipe& r,const Callback& commit,Api& api,bool paired=false) {
    Json out={{"base_design_id",r.source},{"name",r.name},{"valid",false},{"submitted",false},{"mp_supported",false},
        {"cost_complete",false},{"cost_incomplete_reasons",Json::array({"draft_not_validated"})},
        {"stage_build_cost",nullptr},{"stage_upkeep",nullptr},
        {"native_stage_valid",nullptr},{"native_command_valid",nullptr},{"power_balance",nullptr},{"effective_cost",nullptr}};
    auto fail=[&](const char* reason,const char* status="unavailable_action"){
        out["reason"]=reason;out["status"]=status;return std::move(out);
    };
    auto preview=[&](Json stages,const char* origin){
        for(Id i=0;i<stages.size();++i)stages.at(i)["stage_index"]=i;
        out["draft_stages"]=std::move(stages);
        out["draft_stages_source"]=origin;
    };
    auto actor=engine::Resolve(b,sdk::db::CCountry,rt::CCountry_id,country);
    const bool fresh=!r.hull.empty();
    auto source=fresh?Ptr{}:engine::Resolve(b,sdk::db::CShipDesign,rt::CShipDesign_id,r.source);
    design_blank::Draft blank;
    design_catalog::HullAccess access;
    if(fresh)out.update({{"base_design_id",nullptr},{"hull_key",r.hull},{"draft_source","native_hull_designer"}});
    if (!Solo(b,paired) || !authority::Actor(b,country,actor)) return fail(paired?"paired_ai_required":"single_player_ai_required");
    if(r.inplace && (paired || !edit::Profile(b)))return fail(paired?"component_edit_single_player_only":"component_edit_profile");
    const auto names=designs::Names(b,country,&out);
    if (!names) return fail(out.at("collection_verified")==true?"name_comparison_unverified":"collection_unverified");
    const bool referenced=!fresh&&!names->contains(r.source);
    if (!fresh&&(!source || (referenced?(r.replace||!r.version.empty()):names->at(r.source).owner_type!=0)))
        return fail("own_design_required","invalid_target");
    Json baseline;
    if(fresh){
        access=design_blank::Lookup(b,country,r.hull);
        if(!access.object)return fail("unknown_or_ambiguous_hull","invalid_target");
        if(!access.known)return fail("native_hull_eligibility_unavailable");
        out.update({{"country_unlocked",access.unlocked},{"country_hull_requirements_met",access.eligible},
            {"designer_selectable",access.selectable}});
        if(!access.selectable)return fail(!access.designable?"ship_size_not_designable":
            !access.unlocked?"hull_technology_required":!access.eligible?"country_hull_requirements_rejected":
            "not_a_standalone_designer_hull","invalid_target");
        if(auto why=blank.Prepare(b,actor,country,access.object))return fail(why);
        source=blank.address();
        baseline=designs::DraftLayout(b,source);
        if(!baseline.is_array()||baseline.empty()||baseline[0].at("hull_key")!=r.hull)
            return fail("native_hull_draft_unreadable");
        preview(baseline,"native_initial_layout");
    }else baseline=designs::DraftSource(b,country,r.source);
    if (baseline.is_null()||baseline.contains("referenced_only")!=referenced)
        return referenced?fail("own_design_required","invalid_target"):fail("design_source_version_unverified");
    designs::Name sourceName;
    if(fresh){
        Byte literal{};
        if(!Read(source+ent::CShipDesign::name+ent::CPersistentName::literal,literal)||literal>1)
            return fail("new_hull_name_kind_unreadable");
        sourceName.literal=literal!=0;
        sourceName.verified_empty=true;
    }else if(referenced){
        sourceName.literal=baseline.at("literal_name").get<bool>();
        sourceName.verified_empty=baseline.at("name_key").is_null();
        if(!sourceName.verified_empty)sourceName.key=baseline.at("name_key").get<std::string>();
        out["draft_source"]="owned_implementation_outside_current_roster";
    }else sourceName=names->at(r.source);
    if (sourceName.key.empty()) {
        if (!sourceName.verified_empty) return fail("source_name_unverified");
        if (r.replace) return fail("native_name_key_required","invalid_target");
        out["source_name_kind"]="verified_empty_native_name";
    }
    if (!r.version.empty()) {
        if (auto reason=api.Revision(country,r)) return fail(reason);
        out["expected_version"]=r.version;
        out["revision_mode"]=r.inplace?edit::Mode:r.migrate?design_migration::Mode:r.replace?"native_replace":"save_as_new_design";
        out["replaces_existing"]=r.replace&&!r.inplace;
        out["native_in_place"]=false;
        out["shipyard_state"]=r.inplace?"owned_queues_checked_no_source_or_pending_upgrade":
            r.replace?"retain_original_direct_orders_on_old_design":"owned_shipyard_references_checked";
    }
    if (r.replace) {
        const auto& entry=names->at(r.source);
        if(entry.key!=r.name){
            out["required_name_key"]=entry.key;
            return fail("source_name_key_required","invalid_target");
        }
        if(r.inplace&&(!entry.literal||baseline.value("auto_generated",true)))
            return fail("component_edit_requires_manual_literal_source","invalid_target");
        // 1ECFE06..23 rejects replacing an automatically generated design
        // while auto-generation is on. Never bypass it via ignore_auto_gen.
        if(baseline.value("auto_generated",true)){
            Byte automatic{};
            if(!Read(actor+ent::CCountry::ship_design_collection+ent::CShipDesignCollection::auto_gen_design,
                     automatic)||automatic>1)return fail("auto_generation_setting_unreadable");
            if(automatic)return fail("generated_source_requires_auto_generation_off");
            out["source_auto_generated"]=true;
        }
        out["source_name_kind"]=entry.literal?"literal":"localization_key";
        if(r.migrate){
            design_migration::Snapshot refs;
            if(auto reason=design_migration::Validate(b,country,r.source,refs))return fail(reason);
            auto pending=Json::array();
            std::size_t paid{};
            for(const auto& project:refs.projects)if(project.contains("refit_ship_id")){
                if(paid++<8)pending.push_back(project);
            }
            if(paid){
                out["shipyard_state"]="active_refits_target_this_design";
                out["pending_refit_count"]=paid;
                out["pending_refits"]=std::move(pending);
                out["pending_refits_truncated"]=paid>8;
            }
            out["reference_scope"]="independent_yard_items_linked_template_and_upgrade_targets";
        }else{
            if (auto reason=design_revision::Unreferenced(b,country,r.source)) return fail(reason);
            out["reference_scope"]="independent_yard_items_no_active_hull_or_template";
        }
    }
    for (auto& [id,n]:*names) if ((!r.replace || id!=r.source) && (n.key==r.name || n.display==r.name))
        return fail("name_conflict","invalid_target");
    auto catalog=design_catalog::ComponentsByKey(b);
    std::set<Ptr> known;
    for (const auto& [k,c]:catalog) if(c) known.insert(c);
    if (known.empty()) return fail("component_catalog_unavailable");
    Layout original,plan;
    Array stages;
    if(!stages.Open(source+rt::CShipDesign_stages,32) || r.stage_index>=stages.n)
        return fail("invalid_stage_index_or_count","invalid_target");
    out["stage_index"]=r.stage_index;out["stage_count"]=stages.n;
    for(const auto& part:r.additional)if(part.stage_index>=stages.n){
        out["failed_stage_index"]=part.stage_index;
        return fail("invalid_stage_index_or_count","invalid_target");
    }
    const auto selectedHull=Pointer(stages.data+0x110*r.stage_index+rt::CShipGrowthStage_ship_size);
    Id sizeFlags{};
    if(selectedHull&&Read(selectedHull+rt::CShipSize_flags,sizeFlags)&&!(sizeFlags&2)){
        out["failed_stage_index"]=r.stage_index;
        out["ship_size_designable"]=false;
        return fail("ship_size_not_designable","invalid_target");
    }
    if (!original.Open(source,known,r.stage_index)) return fail("unsupported_source_layout");
    if(r.inplace){
        if(stages.n!=1||r.slots.empty()||std::ranges::any_of(r.slots,[&](const auto& s){return !original.installed.contains(s.first);}))
            return fail("occupied_slots_in_single_stage_required","invalid_target");
        if(auto why=edit::Isolated(b,country,r.source))return fail(why);
        out["reference_scope"]="exclusive_roster_no_hull_template_upgrade_or_owned_yard_reference";
    }
    alignas(16) std::array<std::byte,cmd::kSize> storage{};
    const Ptr obj=reinterpret_cast<Ptr>(storage.data()),copy=obj+cmd::design;
    if (!api.Ctor(obj,source,country)) return fail("copy_failed");
    struct Guard { Api& api; Ptr obj; ~Guard() noexcept {api.Drop(obj);} } guard{api,obj};
    Id owner{},alliance{},type{};
    if (Pointer(obj)!=b+cmd::kVtableRva || !Read(obj+0x228,owner) || owner!=country ||
        !Read(obj+cmd::alliance,alliance) || alliance!=InvalidId || !Read(obj+cmd::ship_owner_type,type) || type ||
        !plan.Open(copy,known,r.stage_index) || !original.Same(plan)) return fail("copy_unverified");
    Array copied;
    if(!copied.Open(copy+rt::CShipDesign_stages,32)||copied.n!=stages.n)return fail("copy_stage_count_changed");
    std::set<Ptr> all;
    std::vector<Layout> siblings(stages.n);
    for(Id i=0;i<stages.n;++i){
        Layout src;
        auto& dst=siblings[i];
        if(!src.Open(source,known,i)||!dst.Open(copy,known,i)||!src.Same(dst))return fail("copy_stage_mismatch");
        for(const auto& group:{&src.storage,&dst.storage})
            for(auto p:*group)if(!all.insert(p).second)return fail("shared_storage");
    }
    if (!Put(copy+rt::CShipDesign_id,InvalidId))return fail("new_design_id_unavailable");
    if(r.replace&&!names->at(r.source).literal){
        // Keep the native command copy's CPersistentName intact. Comparing a
        // translated display string would produce different names per client.
        Byte literal{};Id variables{};
        if(!Read(copy+ent::CShipDesign::name+ent::CPersistentName::literal,literal)||literal||
           !Read(copy+ent::CShipDesign::name+ent::CPersistentName::variables,variables)||variables||
           engine::String(copy+ent::CShipDesign::name+ent::CPersistentName::key)!=r.name)
            return fail("source_localization_key_changed");
    }else if(!Rename(api,source,copy,sourceName,r.name))return fail("new_name_unavailable");

    // F38995 serializes bit 6 as upgrade_ship_components. 814E63 also
    // considers bit 8, which is not the user switch. Only mutate the
    // command's private design. Never patch a shared live ship definition.
    const bool settingChange=!fresh&&r.automatic&&baseline.at("auto_upgrade")!=*r.automatic;
    if(r.automatic){
        Id flags{};
        if(!Read(copy+0x30,flags)||Pointer(b+0xf38995)!=0x06ebc1d88b30468bULL||
           !Put(copy+0x30,Id((flags&~64u)|(*r.automatic?64u:0u))))return fail("design_upgrade_setting_unavailable");
        out["auto_upgrade"]=*r.automatic;
        out["secondary_refresh_flag"]=bool(flags&256);
    }
    auto identify=[&](const Layout& layout,Pos pos,const std::string& key){
        out.update({{"failed_section_index",pos.first},{"failed_slot_index",pos.second}});
        if(!key.empty())out["failed_component_key"]=key;
        if(auto it=layout.slots.find(pos);it!=layout.slots.end()){
            auto name=engine::String(it->second+rt::CComponentSlot_name);
            if(!name.empty())out["failed_slot_key"]=std::move(name);
        }
    };
    size_t sectionChanges{};
    auto applyStage=[&](Layout& destination,const Recipe& part)->const char*{
        if (auto reason=ChangeSections(b,actor,destination,part,api,out,sectionChanges))
            return reason;
        std::set<Ptr> changed_sets;
        for (auto& key:part.cores) {
            const Ptr c=catalog[key],set=Pointer(c+rt::CComponentTemplate_component_set);
            if (!c || !destination.core_at.contains(set) || !changed_sets.insert(set).second){
                out["failed_component_key"]=key;
                return "invalid_core_set";
            }
            if (!Put(destination.core_at.at(set),c)) return "core_install_failed";
            destination.required.at(set)=c;
        }
        // Explicit null clears a component in the private draft. Use the same
        // native range removal as the section picker, then rebuild the remaining
        // slots by mount, never by the unordered component array position.
        std::set<Id> rebuild;
        for(const auto& [pos,key]:part.slots)if(key.empty()){
            if(!destination.slots.contains(pos)){identify(destination,pos,key);return "invalid_slot_index";}
            // An empty slot in a full draft needs no native removal.
            if(destination.installed.erase(pos))rebuild.insert(pos.first);
        }
        for(auto index:rebuild){
            const auto sec=destination.sections.at(index);
            Array parts;
            if(!parts.Open(sec+rt::CShipDesignSection_components,512)||
                !api.ResetSection(sec,destination.templates.at(index),parts.n))return "component_removal_failed";
            for(const auto& [pos,c]:destination.installed)if(pos.first==index&&!part.slots.contains(pos))
                if(!api.Install(sec,c,destination.slots.at(pos)))return "slot_restore_failed";
            std::erase_if(destination.installed,[&](const auto& item){return item.first.first==index&&part.slots.contains(item.first);});
        }
        for (const auto& [pos,key]:part.slots) {
            if(key.empty())continue;
            const Ptr c=catalog[key];
            if (!c || !destination.slots.contains(pos) || !Fits(destination.slots.at(pos),c)){
                identify(destination,pos,key);
                return "invalid_slot_component";
            }
            if (destination.installed[pos]!=c) {
                if (!api.Install(destination.sections.at(pos.first),c,destination.slots.at(pos))) return "slot_install_failed";
                destination.installed[pos]=c;
            }
        }
        return nullptr;
    };
    auto badStage=[&](Id index,const char* reason){
        out["failed_stage_index"]=index;
        const std::string_view why=reason;
        const bool unavailable=why.ends_with("_unavailable")||why.ends_with("_failed");
        return fail(reason,unavailable?"unavailable_action":"invalid_target");
    };
    if(auto reason=applyStage(plan,r))return badStage(r.stage_index,reason);
    std::set<Id> edited;
    if(!original.Same(plan))edited.insert(r.stage_index);
    for(const auto& part:r.additional){
        auto& sibling=siblings[part.stage_index];
        const auto previous=sibling;
        if(auto reason=applyStage(sibling,part))return badStage(part.stage_index,reason);
        Layout observed;
        if(!observed.Open(copy,known,part.stage_index)||!observed.Same(sibling)||observed.stage!=sibling.stage)
            return badStage(part.stage_index,"loadout_mismatch");
        if(!sibling.Same(previous))edited.insert(part.stage_index);
    }
    if(edited.empty()&&r.replace&&!settingChange){
        return fail("unchanged_loadout","invalid_target");
    }
    // An unchanged draft is a valid save-as candidate. Native validation
    // and the roster's collision check still reject a destructive save.
    if(edited.empty()&&!r.replace&&!fresh)out["copied_layout_unchanged"]=true;
    out["changed_stage_indices"]=edited;
    Layout actual;
    if (!actual.Open(copy,known,r.stage_index) || !actual.Same(plan) || actual.stage!=plan.stage) return fail("loadout_mismatch");
    auto explain=[&](Ptr stage,Ptr component=0,Ptr slot=0){
        out["failure_stage"]=component?"native_component_check":stage?"native_stage_validation":"native_command_validation";
        if constexpr(std::is_same_v<Api,Native>){
            design_reason::NativeText text(b);
            bool countryDenied{};
            api.Explain(obj,stage,actor,component,slot,text.output(),countryDenied);
            if(countryDenied)out["component_buildable_by_country"]=false;
            text.report(out);
        }
    };
    auto components=[&](const Layout& layout,bool sibling)->const char*{
        for(const auto& [set,c]:layout.required){
            const std::optional<bool> allowed=api.Allowed(c,layout.stage,actor,0);
            if(allowed==true)continue;
            out["failed_component_key"]=engine::DefinitionKey(c);
            if(!allowed)return "core_check_unavailable";
            explain(layout.stage,c);
            return sibling?"sibling_core_not_allowed":"core_not_allowed";
        }
        for(const auto& [pos,c]:layout.installed){
            const auto slot=layout.slots.at(pos);
            const std::optional<bool> allowed=api.Allowed(c,layout.stage,actor,slot);
            if(allowed==true)continue;
            identify(layout,pos,engine::DefinitionKey(c));
            if(!allowed)return "component_check_unavailable";
            explain(layout.stage,c,slot);
            return sibling?"sibling_component_not_allowed":"component_not_allowed";
        }
        return nullptr;
    };
    out["failed_stage_index"]=r.stage_index;
    if(auto why=components(actual,false))return fail(why);
    bool valid{};
    if (!api.Save(copy,actual.stage,actor,valid)) return fail("stage_check_unavailable");
    out["native_stage_valid"]=valid;
    const auto power=api.Power(actual.stage);
    if (!power || !std::isfinite(*power)) return fail("power_unavailable");
    out["power_balance"]=*power;
    out["core_attributes"]={{"hull_key",engine::DefinitionKey(actual.hull)},{"section_count",actual.sections.size()},
        {"installed_components",actual.installed.size()},{"required_components",actual.required.size()},
        {"power_sufficient",*power>=0}};
    out["changed_section_count"]=sectionChanges;
    if(!valid)explain(actual.stage);
    if (*power<0){
        out["power_shortfall"]=-*power;
        return fail("insufficient_power");
    }
    if (!valid) return fail("stage_invalid");
    Json checked=Json::array(),modified=Json::array();
    for(Id i=0;i<stages.n;++i){
        auto& other=siblings[i];
        if(i==r.stage_index)continue;
        out["failed_stage_index"]=i;
        bool ok{};
        if(auto why=components(other,true))return fail(why);
        if(!api.Save(copy,other.stage,actor,ok))return fail("sibling_stage_check_unavailable");
        if(!ok)explain(other.stage);
        const auto balance=api.Power(other.stage);
        if(balance&&std::isfinite(*balance)){
            if(!ok||*balance<0)out["failed_stage_power_balance"]=*balance;
            if(*balance<0)out["power_shortfall"]=-*balance;
        }
        if(!ok)return fail("sibling_stage_invalid");
        if(!balance||!std::isfinite(*balance)||*balance<0)return fail("sibling_power_unverified");
        Json quote=Json::object();api.Quote(quote,country,actor,other.stage);
        quote.update({{"stage_index",i},{"power_balance",*balance}});
        (edited.contains(i)?modified:checked).push_back(std::move(quote));
    }
    out.erase("failed_stage_index");
    out["unchanged_stages"]=std::move(checked);
    if(!modified.empty())out["modified_additional_stages"]=std::move(modified);
    if (!api.Check(obj,valid)) return fail("command_check_unavailable");
    out["native_command_valid"]=valid;
    if (!valid){
        explain(0);
        if(out.contains("pending_refit_count")){
            out["read_references"]={{"method","get_ship_designs"},{"params",{{"design_id",r.source},{"detail",true},{"reference_limit",64}}}};
            out["queued_orders_modified"]=false;
            out["revision_retry_condition"]="recheck_targets_after_pending_refits_leave_the_queue_and_refresh_expected_version";
            out["alternate_revision"]={{"method","validate_ship_design"},{"revision_mode","save_as_new_design"},
                {"requires_distinct_name",true},{"migrates_existing_references",false},{"automatic_resubmission",false}};
        }
        return fail("command_invalid");
    }
    api.Quote(out,country,actor,actual.stage);
    if (r.yard!=InvalidId)
        design_quote::yard::Draft(out,b,country,actor,r.source,r.yard,source,copy,design_quote::yard::Native{b});
    Id id{};
    Layout check,final_plan;
    if(fresh){
        const auto now=design_blank::Lookup(b,country,r.hull);
        if(!now.selectable||now.object!=access.object||designs::DraftLayout(b,source)!=baseline)
            return fail("native_hull_source_changed");
        auto fitted=designs::DraftLayout(b,copy);
        if(!fitted.is_array())return fail("native_hull_loadout_unreadable");
        preview(std::move(fitted),"native_checked_draft");
    }
    if (!Solo(b,paired) || !authority::Actor(b,country,actor) ||
        (!fresh&&(engine::Resolve(b,sdk::db::CShipDesign,rt::CShipDesign_id,r.source)!=source ||
        designs::DraftSource(b,country,r.source)!=baseline)) ||
        !check.Open(source,known,r.stage_index) || !original.Same(check) || !final_plan.Open(copy,known,r.stage_index) ||
        !actual.Same(final_plan) || final_plan.stage!=actual.stage ||
        !Read(copy+rt::CShipDesign_id,id) || id!=InvalidId ||
        engine::String(copy+ent::CShipDesign::name+ent::CPersistentName::key)!=r.name)
        return fail("source_or_command_changed");
    Array final_stages;
    if(!final_stages.Open(copy+rt::CShipDesign_stages,32)||final_stages.n!=stages.n || final_stages.data!=copied.data)
        return fail("stage_array_changed");
    for(Id i=0;i<stages.n;++i)if(i!=r.stage_index){
        Layout now;
        if(!now.Open(copy,known,i)||!now.Same(siblings[i]))return fail("sibling_stage_changed");
    }
    if(r.automatic&&design_commit::Upgrade(copy)!=r.automatic)return fail("draft_upgrade_setting_changed");
    if (!commit) return fail("conflict_check_required");
    if (!r.version.empty()) if (auto reason=api.Revision(country,r)) return fail(reason);
    edit::Prepared prepared;
    if(r.inplace){
        if(!out.value("cost_complete",false)||!out.value("reference_quote_matches",false)||
           !out.contains("cost_raw")||!out.at("cost_raw").is_object())
            return fail("component_edit_needs_exact_yard_quote");
        struct Change {Ptr section,mount,old,replacement;edit::Row row;};
        std::vector<Change> changes;
        auto& e=prepared.evidence;
        e.yard=r.yard;e.price=out.at("cost_raw");e.power=*power;
        std::set<Id> sectionsChecked;
        for(const auto& [pos,wanted]:r.slots){
            const auto mount=check.slots.at(pos),section=check.sections.at(pos.first);
            const auto old=check.installed.at(pos),replacement=final_plan.installed.at(pos);
            if(!old||!replacement||old==replacement||mount!=final_plan.slots.at(pos)||
               section!=original.sections.at(pos.first)||check.stage!=original.stage)
                return fail("component_slot_unchanged_or_moved");
            if(sectionsChecked.insert(pos.first).second){
                std::set<std::string> keys;
                for(const auto& [index,slot]:check.slots)if(index.first==pos.first){
                    auto key=engine::String(slot+rt::CComponentSlot_name);
                    if(key.empty()||!keys.insert(key).second)return fail("ambiguous_component_slot");
                }
            }
            const auto row=edit::Occupied(section,mount,old);
            if(!row)return fail("occupied_slot_backlink_unverified");
            edit::SlotDelta delta{pos.first,pos.second,engine::String(mount+rt::CComponentSlot_name),
                engine::DefinitionKey(old),engine::DefinitionKey(replacement)};
            if(delta.after!=wanted)return fail("component_key_changed");
            if(changes.empty()){
                e.section=delta.section;e.slot=delta.slot;e.key=delta.key;e.before=delta.before;e.after=delta.after;
            }else e.additional.push_back(std::move(delta));
            changes.push_back({section,mount,old,replacement,row});
        }
        if(e.Expected(baseline,designs::DraftLayout(b,copy)).is_null())return fail("nonlocal_component_change");
        e.Describe(out);
        out["same_id_requested"]=true;
        prepared.ready=[&,changes]() {
            if(!Solo(b)||!edit::Profile(b)||edit::Isolated(b,country,r.source))return false;
            for(const auto& x:changes)if(edit::Occupied(x.section,x.mount,x.old)!=x.row)return false;
            return true;
        };
        prepared.apply=[&,changes]() {
            // All mounts must already exist. The in-place setter therefore
            // cannot resize storage, insert a slot or change a paid design.
            for(const auto& x:changes)
                if(edit::Occupied(x.section,x.mount,x.old)!=x.row||!api.Install(x.section,x.replacement,x.mount)||
                   edit::Occupied(x.section,x.mount,x.replacement)!=x.row)return false;
            bool stageOK{};
            if(!api.Save(source,check.stage,actor,stageOK)||!stageOK||api.Power(check.stage)!=power)return false;
            Layout saved;
            if(!saved.Open(source,known)||saved.stage!=check.stage||saved.sections!=check.sections||
               !saved.Same(final_plan))return false;
            for(const auto& x:changes)if(edit::Occupied(x.section,x.mount,x.replacement)!=x.row)return false;
            return true;
        };
    }
    Json unknown={{"status","outcome_unknown"},{"reason","commit_result_unavailable"},{"valid",false},
        {"submitted",nullptr},{"do_not_retry",true},{"cost_complete",false}};
    try {
        auto receipt=commit(obj,r.inplace?&prepared:nullptr);
        if (!receipt.is_object() || !receipt.contains("status") || !receipt.contains("valid")) return unknown;
        try {out.update(receipt);return out;} catch (...) {return receipt;}
    } catch (...) {return unknown;}
}
}
const char* ProfileFailure(Ptr b) noexcept {return Inspect(b);}
bool Available(Ptr b) noexcept {return !Inspect(b);}
Json Validate(Ptr b,Id country,const Json& params,const Callback& commit) {
    Recipe r;
    if (!Parse(params,r)) return {{"status","invalid_request"},{"reason","invalid_draft"},{"valid",false},
        {"cost_complete",false},{"cost_incomplete_reasons",Json::array({"invalid_draft"})}};
    if (auto issue=Inspect(b)) return {{"status","unavailable_action"},{"profile_failure",issue},{"submitted",false},{"reason","native_profile_unverified"},{"valid",false},
        {"cost_complete",false},{"cost_incomplete_reasons",Json::array({"native_profile_unverified"})}};
    Native api{b};
    return Run(b,country,r,commit,api);
}

#ifdef M56_PRODUCTION
bool CloneProfile(Ptr b) noexcept {
    // Virtual Clone (slot 12) allocates 0x238 in engine storage, constructs
    // the embedded CShipDesign via F38320 and copies all five trailing fields.
    return b && !Inspect(b) && design_commit::Profile(b) && Pointer(b+cmd::kVtableRva+0x60)==b+0xD37EF0 &&
        Pointer(b+0xD37EF0)==0x83485710245c8948ULL && Pointer(b+0xD37EFD)==0x4e99e800000238b9ULL &&
        Pointer(b+0xD37F63)==0x28838b002003b8e8ULL;
}
static Ptr CopyForCollector(Ptr b,Ptr source) noexcept {
    __try {return reinterpret_cast<Ptr(*)(Ptr)>(b+0xD37EF0)(source);}
    __except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
static Json Paired(Ptr b,Id country,Json args,Ptr* destination) {
    Recipe r;
    if(destination){
        if(*destination || !args.contains("commit") || args.at("commit")!=true)
            return design_commit::reject("explicit_commit_required","invalid_request");
        args.erase("commit");
    }
    if(!Parse(args,r))return design_commit::reject("invalid_draft","invalid_request");
    if(r.inplace)return design_commit::reject("component_edit_single_player_only","invalid_request");
    if(!CloneProfile(b))return design_commit::reject("design_clone_unavailable");
    Native api{b};
    const Ptr actor=engine::Resolve(b,sdk::db::CCountry,rt::CCountry_id,country);
    auto guard=[&]{return Solo(b,true)&&authority::Actor(b,country,actor)&&CloneProfile(b);};
    auto check=[&](Ptr object,const edit::Prepared*){
        // The single-player ledger is not used for execution or deduplication.
        // Its read-only branch checks conflict predicates on every owned entry.
        design_commit::Ledger verifier;
        const char* mode=r.migrate?design_migration::Mode:r.replace?"native_replace":"save_as_new_design";
        auto verdict=verifier.Inspect(b,country,object,r.source,r.name,false,guard,r.version,{},mode,{},nullptr,nullptr,0,r.hull);
        if(!destination||!verdict.value("valid",false))return verdict;
        if(!guard())return design_commit::reject("paired_design_scope_changed");
        *destination=CopyForCollector(b,object);
        bool valid{};
        if(!*destination || *destination==object || Pointer(*destination)!=b+cmd::kVtableRva){
            *destination=0;
            return design_commit::reject("native_design_clone_failed");
        }
        const Ptr original=object+cmd::design,copy=*destination+cmd::design;
        if(Pointer(original+rt::CShipDesign_stages)==Pointer(copy+rt::CShipDesign_stages)||
           designs::DraftLayout(b,original)!=designs::DraftLayout(b,copy)||
           design_commit::Upgrade(original)!=design_commit::Upgrade(copy)||
           !api.Check(*destination,valid)||!valid||!guard())
            return design_commit::reject("native_design_clone_unverified");
        return verifier.Inspect(b,country,*destination,r.source,r.name,false,guard,r.version,{},mode,{},nullptr,nullptr,0,r.hull);
    };
    auto result=Run(b,country,r,check,api,true);
    result.erase("mp_supported");
    result["scope"]="paired_host_draft";
    return result;
}
Json ValidatePaired(Ptr b,Id country,const Json& params){return Paired(b,country,params,nullptr);}
Json PreparePaired(Ptr b,Id country,const Json& params,Ptr& command){return Paired(b,country,params,&command);}
#endif

} // namespace ai_player::design_draft

