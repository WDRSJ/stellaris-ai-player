#include "domains/designs.hpp"
#include "core/authority.hpp"
#include "domains/colonizer_build.hpp"
#include "sdk/semantics.hpp"
#include <algorithm>
#include <atomic>
#include <array>
#include <set>
#include <vector>
#ifdef M56_PRODUCTION
#include "core/sp_strategy.hpp"
#include "domains/design_pair.hpp"
#include <intrin.h>
#include <MinHook.h>
#include <mutex>
#endif

namespace ai_player::designs {
namespace {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using Json=nlohmann::json;
using namespace sdk::ent;
using engine::Read;
using engine::Pointer;
using engine::Resolve;
using engine::InvalidId;
namespace rt=sdk::rt;
namespace db=sdk::db;
constexpr auto Collection=CCountry::ship_design_collection;
constexpr auto Items=CShipDesignCollection::ship_design+rt::CPdxArray_data;
static_assert(Collection==0x1E80 && Items==0x10 && rt::CPdxArray_count+CShipDesignCollection::ship_design==0x1C);
Json Text(const std::string& key) {return key.empty()?Json(nullptr):Json(key);}
struct Array { Ptr data{};Id size{};bool operator==(const Array&) const = default; };
std::optional<Array> Open(Ptr at,Id limit) {
    Array a;
    if (!Read(at,a.data) || !Read(at+12,a.size) || a.size>limit || (a.size && !a.data)) return {};
    return a;
}
std::optional<std::vector<Id>> Registry(Ptr country, bool allowDuplicates=false) {
    auto at=country+Collection+Items;
    auto a=Open(at,65536);
    if (!a) return {};
    std::vector<Id> ids(a->size);
    if ((a->size && !engine::Copy(ids.data(),a->data,a->size*sizeof(Id))) || Open(at,65536)!=a) return {};
    // Match the native shipyard enumeration. A null TPdxRef is no
    // design; any other unresolved generation is still an error.
    std::erase(ids,InvalidId);
    std::ranges::sort(ids);
    if (!allowDuplicates && std::adjacent_find(ids.begin(),ids.end())!=ids.end()) return {};
    return ids;
}
using Table=std::map<Id,Name>;
// String() returns an empty string on read errors as well. Only an actual
// zero-length, terminated, variable-free name is a valid unnamed source.
// It can supply a layout for save-as, never a key for name-based replacement.
void ReadName(Ptr base,Ptr object,bool display,Name& n) {
    const auto name=object+CShipDesign::name;
    const auto at=name+CPersistentName::key;
    engine::PdxString raw{};
    std::uint8_t literal{};
    if (!Read(name+CPersistentName::literal,literal) || literal>1) {
        n.issue="invalid_name_type";return;
    }
    n.literal=literal!=0;
    if (!Read(at,raw) || raw.capacity<15 || raw.capacity>4096 || raw.size>raw.capacity) {
        n.issue="name_storage_unreadable";return;
    }
    if (!raw.size) {
        char end{};
        Id variables{};
        const auto text=raw.capacity==15?at:raw.heap_text;
        if (!text || !Read(text,end) || end || !Read(name+CPersistentName::variables,variables) || variables) {
            n.issue="empty_name_unverified";return;
        }
        // Keep a localized fallback, if supplied, in the additional textual
        // collision check. It never substitutes for an identity or a key.
        if (display && !literal && engine::semantic_detail::Profile(base) &&
            Pointer(base+sdk::fn::CPersistentName_BuildString)==0x83485708245C8948ULL) {
            n.display=engine::PersistentName(base,name);
            if (n.display.find('\0')!=std::string::npos) {
                n.display.clear();n.issue="name_display_unavailable";return;
            }
        }
        n.issue="missing_name_key";n.verified_empty=true;
        return;
    }
    n.key=engine::String(at);
    if (n.key.size()!=raw.size || n.key.find('\0')!=std::string::npos) {
        n.key.clear();n.issue="name_key_unreadable";return;
    }
    if (!display) return;
    if (literal) n.display=n.key;
    else if (engine::semantic_detail::Profile(base) &&
        Pointer(base+sdk::fn::CPersistentName_BuildString)==0x83485708245C8948ULL)
        n.display=engine::PersistentName(base,name);
    if (n.display.empty() || n.display.find('\0')!=std::string::npos) {
        n.display.clear();n.issue="name_display_unavailable";
    }
}
struct Scan {
    bool structural=true,conflicts=true,truncated=false;
    Json issues=Json::object(),items=Json::array();
    Id unnamed{};
    Json unnamedIds=Json::array();
    void Report(const std::string& reason,Id id=InvalidId) {
        issues[reason]=issues.value(reason,0u)+1;
        if (items.size()<16) items.push_back({{"design_id",id==InvalidId?Json(nullptr):Json(id)},{"reason",reason}});
        else truncated=true;
    }
    void Invalid(const char* reason,Id id=InvalidId) {
        structural=false;Report(reason,id);
    }
    void Explain(Json& out) const {
        out["collection_verified"]=structural;
        out["name_comparison_ready"]=structural && conflicts;
        out["readback_issues"]=issues;
        out["readback_issue_items"]=items;
        out["readback_issue_items_truncated"]=truncated;
        out["verified_empty_name_count"]=unnamed;
        out["verified_empty_name_design_ids"]=unnamedIds;
        out["verified_empty_name_ids_truncated"]=unnamed>unnamedIds.size();
    }
};
std::optional<Table> Collect(Ptr base,Id country,bool display,Scan& scan) {
    const auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    if (!authority::Actor(base,country,actor)) {scan.Invalid("actor_changed");return {};}
    auto ids=Registry(actor,true);
    if (!ids) {scan.Invalid("invalid_registry");return {};}
    Table result;
    Id previous=InvalidId;
    for (Id id:*ids) {
        if (previous==id) {scan.Invalid("duplicate_reference",id);continue;}
        previous=id;
        const auto object=Resolve(base,db::CShipDesign,rt::CShipDesign_id,id);
        Name n;
        if (!object || !Read(object+CShipDesign::ship_owner_type,n.owner_type)) {
            scan.Invalid("unresolved_design",id);continue;
        }
        ReadName(base,object,display,n);
        if(n.verified_empty){
            // The key, its terminator and the empty variable list were
            // read successfully. Preserve the native identity in all
            // rosters without labelling this as a failed memory read.
            ++scan.unnamed;
            if(scan.unnamedIds.size()<16)scan.unnamedIds.push_back(id);
        }else if (!n.issue.empty()) {
            scan.Report(n.issue,id);
            scan.conflicts=false;
        }
        result.emplace(id,std::move(n));
    }
    if (!authority::Actor(base,country,actor) || Registry(actor,true)!=ids) {
        scan.Invalid("registry_changed");return {};
    }
    return result;
}

// 4.6.2 IsValidToSaveForCountry +56F calls E8FD20 and rejects a
// negative result (SHIPDESIGNER_SAVEFAIL_POWER). This reads stage totals
// including modifiers, not a sum of the templates' base values.
bool ReadPower(Ptr base,Ptr stage,std::int64_t* value) noexcept {
    if (!stage || !base || Pointer(base+0xE8F1CF)!=0x38834800000B4CE8ULL ||
        Pointer(base+0xE8FD20)!=0x6C894810245C8948ULL ||
        Pointer(base+0x7227A8)!=0x4C000002F0B98D4CULL) return false;
    using Fn=std::int64_t* (*)(Ptr,std::int64_t*);
    __try { return reinterpret_cast<Fn>(base+0xE8FD20)(stage,value)==value; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
Json Component(Ptr base,Ptr obj,bool detail) {
    const auto key=engine::DefinitionKey(obj);
    if (key.empty()) return nullptr;
    Json row={{"component_key",key}};
    if (detail) {
        row["localized_name"]=Text(engine::Localize(base,key));
        std::int64_t power{};
        row["base_power"]=Read(obj+0x2F0,power)?Json(power/100000.0):Json(nullptr);
    }
    return row;
}

std::optional<std::map<Ptr,Ptr>> InstalledAt(const Array& parts,const Array& slots){
    if(parts.size>slots.size)return {};
    std::map<Ptr,Ptr> fitted;
    for(Id j=0;j<parts.size;++j){
        const auto item=parts.data+j*rt::CShipDesignComponent_size;
        const auto slot=Pointer(item+rt::CShipDesignComponent_slot);
        const auto part=Pointer(item+rt::CShipDesignComponent_template);
        if(!slot||!part||slot<slots.data||(slot-slots.data)%rt::CComponentSlot_size||
           (slot-slots.data)/rt::CComponentSlot_size>=slots.size||!fitted.emplace(slot,part).second)return {};
    }
    return fitted;
}

Json Stage(Ptr base,Ptr stage,bool detail,Id& budget) {
    const auto hull=Pointer(stage+rt::CShipGrowthStage_ship_size);
    const auto key=engine::DefinitionKey(hull);
    auto sections=Open(stage+rt::CShipGrowthStage_sections,256);
    auto cores=Open(stage+rt::CShipGrowthStage_components,256);
    if (!sections || !cores || key.empty() || budget<cores->size+sections->size) return nullptr;
    budget-=cores->size+sections->size;
    Json result={{"hull_key",key},{"sections",Json::array()},{"core_components",Json::array()}};
    for (Id i=0;i<cores->size;++i) {
        auto core=Component(base,Pointer(cores->data+i*sizeof(Ptr)),detail);
        if (core.is_null()) return nullptr;
        core["index"]=i;
        result["core_components"].push_back(std::move(core));
    }
    for (Id i=0;i<sections->size;++i) {
        const auto section=Pointer(sections->data+i*sizeof(Ptr));
        if (!section) return nullptr;
        const auto tmpl=Pointer(section+rt::CShipDesignSection_template);
        const auto name=engine::DefinitionKey(tmpl);
        const auto mount=engine::String(section+CShipDesignSection::slot);
        if (name.empty() || mount.empty()) return nullptr;
        const auto slots=Open(tmpl+rt::CSectionTemplate_slots,512);
        const auto parts=Open(section+rt::CShipDesignSection_components,512);
        if (!slots || !parts || parts->size>slots->size || budget<slots->size) return nullptr;
        budget-=slots->size;
        auto mounts=InstalledAt(*parts,*slots);
        if(!mounts)return nullptr;
        auto& fitted=*mounts;
        Json group={{"section_index",i},{"section_key",name},{"section_slot",mount},{"slots",Json::array()}};
        if (detail) group["localized_name"]=Text(engine::Localize(base,name));
        for (Id j=0;j<slots->size;++j) {
            const auto slot=slots->data+j*rt::CComponentSlot_size;
            const auto slotName=engine::String(slot+rt::CComponentSlot_name);
            if (slotName.empty()) return nullptr;
            Json row={{"slot_index",j},{"slot_key",slotName},{"component_key",nullptr}};
            if(detail){
                std::uint8_t size{},type{};
                if(Read(slot+rt::CComponentSlot_size_kind,size)&&Read(slot+rt::CComponentSlot_type_kind,type)){
                    row["size_kind"]=size;
                    row["type_kind"]=type;
                }
            }
            const auto it=fitted.find(slot);
            if (it!=fitted.end()) {
                auto part=Component(base,it->second,detail);
                if (part.is_null()) return nullptr;
                row.update(part);
                fitted.erase(it);
            }
            group["slots"].push_back(std::move(row));
        }
        // An installed component pointing outside its section must never
        // appear to be an empty slot in a design used for comparison.
        if (!fitted.empty()) return nullptr;
        result["sections"].push_back(std::move(group));
    }
    if (detail) {
        const auto power=Power(base,stage);
        result["net_power"]=power?Json(*power):Json(nullptr);
        result["power_sufficient"]=power?Json(*power>=0):Json(nullptr);
    }
    return result;
}
Json Describe(Ptr base,Id id,const Name& name,bool detail,bool sample) {
    const auto obj=Resolve(base,db::CShipDesign,rt::CShipDesign_id,id);
    Id owner{},flags{};
    if (!obj || !Read(obj+CShipDesign::ship_owner_type,owner) || owner || !Read(obj+0x30,flags)) return nullptr;
    const auto stages=Open(obj+rt::CShipDesign_stages,256);
    if (!stages || !stages->size) return nullptr;
    const auto hull=Pointer(stages->data+rt::CShipGrowthStage_ship_size);
    const auto key=engine::DefinitionKey(hull);
    if (key.empty()) return nullptr;
    // F387D1 bit 3 serializes auto_gen_design. F38995 bit 6 is the
    // distinct upgrade_ship_components setting, lexer token 370D.
    Json row={{"design_id",id},{"reference_generation",id>>24},{"name_key",Text(name.key)},
        {"hull_key",key},{"stage_count",stages->size},{"auto_generated",bool(flags&8)},
        {"auto_upgrade",bool(flags&64)},{"component_refresh_flagged",bool(flags&0x140)},
        {"initial_design",bool(flags&256)},{"event_design",bool(flags&128)},{"custom_design",bool(flags&1024)},{"role",Text(engine::String(obj+CShipDesign::role))}};
    if (!sample) {
        Id sizeFlags{};
        if(Read(hull+rt::CShipSize_flags,sizeFlags))row["ship_size_designable"]=bool(sizeFlags&2u);
        // The compact roster must route the same design to the same
        // construction menu as an exact read, without requesting a quote.
        std::uint8_t cls{};
        if(Read(hull+0x9f8,cls)){
            row["ship_class"]=cls;
            if(cls==7){
                row["ship_role"]="defense_platform";
                row["quote_parameters"]={{"op","military"},{"starbase_management",true},{"category","platform"},
                    {"construction_key",std::to_string(id)}};
                row["quote_required_field"]="starbase_id";
            }else if(cls==2)row["ship_role"]="colony";
            else if(colonizer_build::StandardHull(cls))row["ship_role"]=colonizer_build::OrdinaryRole(cls);
        }
        if (!name.issue.empty()&&!name.verified_empty) row["name_issue"]=name.issue;
        if (name.verified_empty) {
            row["name_state"]="verified_empty_native_name";
            row["identity_source"]="full_design_id";
            row["replace_block"]="native_name_key_required";
        }
        row["name"]=Text(name.display);
        row["localized_name"]=Text(engine::Localize(base,key));
    }
    if (detail || sample) {
        Id budget=4096;
        auto& rows=row["stages"]=Json::array();
        for (Id i=0;i<stages->size;++i) {
            auto stage=Stage(base,stages->data+i*0x110,detail,budget);
            if (stage.is_null()) return nullptr;
            stage["stage_index"]=i;
            rows.push_back(std::move(stage));
        }
    }
    return row;
}
void Quote(Ptr base,Id country,Id id,Json& row) {
    row["effective_cost"]=nullptr;
    row["cost_source"]="shipyard_and_species_query_required";
    row["cost_complete"]=false;
    row["cost_incomplete_reasons"]=Json::array({"no_exact_native_shipyard_quote"});
    if (!colonizer_build::MilitaryAvailable(base)) return;
    if(!row.contains("ship_class"))return;
    const auto cls=row.at("ship_class").get<std::uint8_t>();
    if(cls==7){
        row["cost_source"]="station_platform_quote_required";
        row["cost_incomplete_reasons"]=Json::array({"select_starbase_for_platform_quote"});
        return;
    }
    if(!colonizer_build::StandardHull(cls))return;
    const auto role=colonizer_build::OrdinaryRole(cls);
    const auto page=colonizer_build::MilitaryOptions(base,country,0,1,InvalidId,id,cls?role:"");
    if (!page.value("readback_complete",false) || !page.contains("options") || page["options"].empty()) return;
    const auto& opt=page["options"][0];
    if (!opt.contains("design_id") || opt["design_id"]!=id || !opt.contains("starbase_id") ||
        !opt.contains("effective_cost") || !opt["effective_cost"].is_object()) return;
    row["effective_cost"]=opt["effective_cost"];
    if (opt.contains("cost_raw")) row["cost_raw"]=opt.at("cost_raw");
    row["quote_starbase_id"]=opt["starbase_id"];
    row["cost_complete"]=opt.value("cost_complete",false);
    row["cost_incomplete_reasons"]=opt.value("cost_incomplete_reasons",Json::array({"unverified_quote"}));
    row["cost_scope"]="one_build_at_named_shipyard";
    if(opt.contains("resource_deficit"))row["resource_deficit"]=opt["resource_deficit"];
    if(opt.contains("queue_id"))row["quote_queue_id"]=opt.at("queue_id");
    if(opt.contains("can_build"))row["can_build_at_quote_starbase"]=opt.at("can_build");
    if(opt.contains("unavailable_reason"))row["quote_unavailable_reason"]=opt.at("unavailable_reason");
    row["cost_source"]=cls?"native_civilian_shipyard_quote_at_named_starbase":"native_military_shipyard_quote_at_named_starbase";
}

// Only an exact, complete read issues a revision. Never retain a game pointer
// or substitute a name or low reference bits for a design. Snapshots are
// process-local, scoped to this game and player, and compared structurally.
struct Version {
    Id country{};
    std::string token;
    Json content;
};
struct BuildReference { Json shape,price; ReplacementCursor cursor; };
using BuildKey=std::array<Id,4>;
struct Versions {
    std::string session,player;
    std::map<Id,Version> issued;
    std::map<BuildKey,BuildReference> quotes;
};
thread_local Versions versions;
thread_local bool checkingQuote{};
std::atomic_uint64_t sequence{};
Json Snapshot(Ptr base,Id country,Id id,bool allowReferenced=false) {
    Scan scan;
    const auto catalog=Collect(base,country,false,scan);
    if (!catalog || !scan.structural || id==InvalidId) return nullptr;
    const bool referenced=!catalog->contains(id);
    if(referenced){
        if(!allowReferenced)return nullptr;
#ifdef M56_PRODUCTION
        // Never authorize a copied design by its old ID, name or history
        // alone. Require a live direct implementation belonging to C now.
        const auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
        if(!authority::Actor(base,country,actor))return nullptr;
        if(design_pair::fleetReferences(base,actor,country,id,false).at("state")!="referenced" &&
           design_pair::fleetReferences(base,actor,country,id,true).at("state")!="referenced" &&
           design_pair::yardReferences(base,country,id).at("state")!="referenced")return nullptr;
        if(!authority::Actor(base,country,actor))return nullptr;
#else
        return nullptr;
#endif
    }
    const auto obj=Resolve(base,db::CShipDesign,rt::CShipDesign_id,id);
    if(!obj)return nullptr;
    Name name;
    if(referenced)ReadName(base,obj,false,name);
    else name=catalog->at(id);
    if(name.owner_type||(!name.issue.empty()&&!name.verified_empty))return nullptr;
    auto row=Describe(base,id,name,false,true);
    Id flags{},variables{};std::uint8_t literal{};
    if (!obj || row.is_null() || !Read(obj+0x30,flags) ||
        !Read(obj+CShipDesign::name+CPersistentName::literal,literal) || literal>1 ||
        !Read(obj+CShipDesign::name+CPersistentName::variables,variables) ||
        (name.verified_empty&&variables) || (literal!=0)!=name.literal || row.dump().size()>512*1024) return nullptr;
    // CPersistentName stores a byte, but draft readers and the paired
    // command use a JSON boolean. get<bool>() rejects numeric 0 and 1.
    row["flags"]=flags;row["literal_name"]=literal!=0;row["name_variable_count"]=variables;
    if(referenced)row["referenced_only"]=true;
    return row;
}
// A replacement must have the same complete observable layout. Reject
// variable names and specialized variants instead of matching display text.
Json BuildShape(Ptr base,Id id) {
    const auto obj=Resolve(base,db::CShipDesign,rt::CShipDesign_id,id);
    Id owner{},flags{},vars{}; std::uint8_t literal{};
    std::uint64_t tag{};
    if (!obj || !Read(obj+CShipDesign::ship_owner_type,owner) || owner ||
        !Read(obj+0x30,flags) || !Read(obj+CShipDesign::fleet_specialization_tag+16,tag) || tag ||
        !Read(obj+CShipDesign::name+CPersistentName::variables,vars) || vars ||
        !Read(obj+CShipDesign::name+CPersistentName::literal,literal) || literal>1) return nullptr;
    Name n;
    ReadName(base,obj,false,n);
    if ((!n.issue.empty()&&!n.verified_empty) || n.literal!=(literal!=0)) return nullptr;
    auto row=Describe(base,id,n,false,true);
    if (row.is_null() || row["stage_count"]!=1 || row["stages"][0]["sections"].empty() ||
        row.dump().size()>65536) return nullptr;
    row.erase("design_id"); row.erase("reference_generation");
    row["flags"]=flags;row["literal"]=literal;
    return row;
}
std::string Issue(Ptr base,Id country,Id id) {
    if (versions.session.empty() || versions.player.empty()) return {};
    auto content=Snapshot(base,country,id);
    if (content.is_null()) {versions.issued.erase(id);return {};}
    if (!versions.issued.contains(id) && versions.issued.size()>=64) versions.issued.erase(versions.issued.begin());
    auto& v=versions.issued[id];
    if (v.country!=country || v.content!=content) {
        v={country,"draft-"+std::to_string(++sequence),std::move(content)};
    }
    return v.token;
}
}
// Observe the template manager's actual (previous, successor) pair. A
// matching public name is only a candidate, never a replacement witness.
// The observer cannot submit a command, alter the parameters or hold objects.
#ifdef M56_PRODUCTION
namespace lineage {
using Migrate=void(*)(Ptr,Ptr,Ptr);
static_assert(CCountry::fleet_template_manager==0x2a40);
Migrate original{};
Ptr image{};
std::atomic_bool installed{};
std::atomic<Id> selected{InvalidId};
std::mutex mutex;
std::string scope;
std::uint64_t generation{},written{};
struct Edge{
    Id country,oldId,newId,hours,flags;
    const char* reason;
};
std::array<Edge,512> ring{};
// 7C2E23..6E schedules a refresh for an AI country on its day modulo
// 30 when bit 12 is pending. This runs outside the strategy minister.
// 7B6F85 tests auto_gen_design. Only when it is off, 7B6F96 decides
// whether 7B707F..7128 should retain a player's existing manual designs.
// Limit the override to this decision, local full control and the national
// collection. Other owners, component upgrades, post-release AI, simulation
// and the explicit "generate" command keep their own native paths.
using Manual=bool(*)(Ptr,Id);
Manual nativeManual{};
std::atomic_bool manualReady{};
std::atomic<std::uint64_t> manualVisits{},manualControl{};
bool manualCollection(Ptr actor,Id ownerType){
    const auto site=reinterpret_cast<Ptr>(_ReturnAddress())-image;
    const bool native=nativeManual(actor,ownerType);
    Id country{};
    std::uint8_t automatic{};
    if(native||site!=0x7B6F9B||ownerType||!manualReady.load()||!m56::solo::active()||
       !actor||!Read(actor+rt::CCountry_id,country)||
       !Read(actor+Collection+CShipDesignCollection::auto_gen_design,automatic)||automatic||
       !authority::Actor(image,country,actor))return native;
    const auto binding=m56::solo::binding.load();
    if(!binding||binding->base!=image||binding->country!=country||!m56::solo::held(country)||
       m56::solo::binding.load()!=binding)return native;
    if(manualControl.exchange(binding->control)!=binding->control)manualVisits=0;
    ++manualVisits;
    return true;
}
void installManual(Ptr b){
    if(Pointer(b+0x7dfde0)!=0x0f01ea8308ec8348ULL||Pointer(b+0x7dfe6a)!=0xeb000000361cb983ULL||
       Pointer(b+0x7b6f85)!=0x20788000028d56e8ULL||Pointer(b+0x7b6f96)!=0x74c08400028e45e8ULL||
       Pointer(b+0x7b707f)!=0x0000b0850fc08445ULL||Pointer(b+0x7b70c7)!=0x058b4c00029964e8ULL||
       Pointer(b+0x7b7126)!=0x0000020e840f01a8ULL||Pointer(b+0x7b6c1d)!=0xc38348007c09aee8ULL)return;
    const auto at=reinterpret_cast<void*>(b+0x7dfde0);
    if(MH_CreateHook(at,reinterpret_cast<void*>(&manualCollection),reinterpret_cast<void**>(&nativeManual))!=MH_OK)return;
    if(!nativeManual||MH_EnableHook(at)!=MH_OK){MH_RemoveHook(at);return;}
    manualReady.store(true);
}
Json mode(Ptr b,Id c,bool known,bool automatic){
    const auto lease=m56::solo::binding.load();
    const bool scoped=lease&&lease->base==b&&lease->country==c;
    const bool active=scoped&&m56::solo::held(c);
    const bool ready=manualReady.load()&&b==image;
    return {{"manual_branch_available",ready},{"scope","single_player_full_strategy_national_designs"},
        {"full_strategy_active",active},{"manual_branch_selected",known&&ready&&active&&!automatic},
        {"observed_manual_refreshes",scoped&&manualControl.load()==lease->control?manualVisits.load():0},
        {"generation_mode",!known?"unknown":automatic?"automatic_generation":ready&&active?"player_manual_retention":"native_ai_may_regenerate"},
        {"per_design_auto_upgrade_independent",true},{"post_release","native_ai_may_regenerate_even_if_auto_generate_is_off"}};
}
void onMigrate(Ptr manager,Ptr previous,Ptr next){
    const auto caller=reinterpret_cast<Ptr>(_ReturnAddress())-image;
    const auto c=selected.load();
    const char* reason=caller==0x815268?"native_component_auto_upgrade":
        caller==0xf3d220?"native_design_save":caller==0x7b6c22?"native_design_generation":nullptr;
    if(!reason||c==InvalidId||!installed.load()){original(manager,previous,next);return;}
    const auto country=Resolve(image,db::CCountry,rt::CCountry_id,c);
    const auto world=Pointer(image+sdk::glob::g_CurrentGameState);
    Edge item{c,InvalidId,InvalidId,0,0,reason};
    bool track=world&&country&&manager==country+CCountry::fleet_template_manager&&previous&&next&&
        authority::Actor(image,c,country)&&Read(previous+rt::CShipDesign_id,item.oldId)&&
        Read(next+rt::CShipDesign_id,item.newId)&&item.oldId!=item.newId&&
        Resolve(image,db::CShipDesign,rt::CShipDesign_id,item.oldId)==previous&&
        Resolve(image,db::CShipDesign,rt::CShipDesign_id,item.newId)==next&&
        Read(previous+0x30,item.flags)&&Read(world+rt::CGameState_date_hours,item.hours);
    std::uint64_t tag{};
    if(track)try{std::lock_guard guard(mutex);tag=generation;}catch(...){track=false;}
    original(manager,previous,next);
    if(track&&selected.load()==c&&Pointer(image+sdk::glob::g_CurrentGameState)==world)try{
        std::lock_guard guard(mutex);
        if(generation==tag&&!scope.empty())ring[written++%ring.size()]=item;
    }catch(...){}
}
}
bool InstallHistory(Ptr b) noexcept {
    using namespace lineage;
    if(installed.load())return b==image;
    if(!b||Pointer(b+0xf775d0)!=0x6c894810245c8948ULL||
       Pointer(b+0x814e63)!=0x0f000001403047f7ULL||
       Pointer(b+0x81519b)!=0xf88b4800727d80e8ULL||
       Pointer(b+0x815207)!=0x158b48fff3ac94e8ULL||
       Pointer(b+0x815263)!=0x8d489000762368e8ULL||
       Pointer(b+0xf3d21b)!=0x6c8b480003a3b0e8ULL)return false;
    image=b;
    const auto site=reinterpret_cast<void*>(b+0xf775d0);
    if(MH_CreateHook(site,reinterpret_cast<void*>(&onMigrate),reinterpret_cast<void**>(&original))!=MH_OK)return false;
    if(!original||MH_EnableHook(site)!=MH_OK){MH_RemoveHook(site);return false;}
    installed.store(true);
    installManual(b);
    return true;
}
void ObserveCountry(std::string_view session,Id country){
    using namespace lineage;
    std::lock_guard guard(mutex);
    if(session!=scope){scope=session;written=0;++generation;}
    selected.store(scope.empty()?InvalidId:country);
}
ReplacementCursor MarkReplacements(Ptr b,Id c){
    using namespace lineage;
    if(!installed.load()||b!=image||selected.load()!=c)return {};
    std::lock_guard guard(mutex);
    if(selected.load()!=c||scope.empty())return {};
    return {generation,written};
}
// A quote can cross several design refreshes. A physical refit may only
// follow automatic ones, never a subsequent manual change of intent.
static Id ObservedSuccessor(Ptr b,Id c,ReplacementCursor checkpoint,Id ordered,bool automaticOnly){
    using namespace lineage;
    if(!checkpoint.generation||!installed.load()||b!=image||selected.load()!=c||ordered==InvalidId)return InvalidId;
    std::lock_guard guard(mutex);
    if(selected.load()!=c||scope.empty()||checkpoint.generation!=generation||
       written<checkpoint.position||written-checkpoint.position>ring.size())return InvalidId;
    Id current=ordered;
    for(auto i=checkpoint.position;i<written;++i){
        const auto& e=ring[i%ring.size()];
        if(e.country!=c||e.oldId!=current)continue;
        if((automaticOnly&&e.reason==std::string_view("native_design_save"))||e.newId==ordered)return InvalidId;
        current=e.newId;
    }
    return current==ordered?InvalidId:current;
}
bool AutomaticSuccessor(Ptr b,Id c,ReplacementCursor checkpoint,Id ordered,Id actual){
    return actual!=InvalidId&&ObservedSuccessor(b,c,checkpoint,ordered,true)==actual;
}
Json Lineage(Ptr b,Id c,Id id){
    using namespace lineage;
    if(!installed.load()||b!=image||selected.load()!=c||!authority::Actor(b,c,Resolve(b,db::CCountry,rt::CCountry_id,c)))return nullptr;
    Json rows=Json::array();
    std::lock_guard guard(mutex);
    if(selected.load()!=c||scope.empty())return nullptr;
    Id tail=id;
    Json chain=Json::array();
    for(auto i=written>ring.size()?written-ring.size():0;i<written;++i){
        const auto& a=ring[i%ring.size()];
        if(a.country!=c)continue;
        const bool follows=id!=InvalidId&&a.oldId==tail;
        if(!follows&&id!=InvalidId&&a.oldId!=id&&a.newId!=id)continue;
        rows.push_back({{"old_design_id",a.oldId},{"new_design_id",a.newId},{"game_hours",a.hours},
            {"source_auto_upgrade",bool(a.flags&64)},{"source_secondary_refresh_flag",bool(a.flags&256)},
            {"mechanism",a.reason},{"evidence","native_template_manager_call_returned"}});
        if(follows){
            tail=a.newId;
            chain.push_back(tail);
        }
    }
    Json result={{"entries",std::move(rows)},{"history_truncated",written>ring.size()},
        {"scope","observed_in_current_world_only_not_refit_or_queue_migration"}};
    if(!chain.empty()&&tail!=id&&tail!=InvalidId){
        result["successor_chain"]=std::move(chain);
        result["observed_successor_design_id"]=tail;
    }
    return result;
}
#else
bool InstallHistory(Ptr) noexcept{return false;}
void ObserveCountry(std::string_view,Id){}
Json Lineage(Ptr,Id,Id){return nullptr;}
ReplacementCursor MarkReplacements(Ptr,Id){return {};}
static Id ObservedSuccessor(Ptr,Id,ReplacementCursor,Id,bool){return InvalidId;}
bool AutomaticSuccessor(Ptr,Id,ReplacementCursor,Id,Id){return false;}
#endif
void BindVersions(std::string_view session,std::string_view player) {
    if (versions.session!=session || versions.player!=player)
        versions={std::string(session),std::string(player),{},{}};
}
Json CheckMilitaryQuote(Ptr base,Id country,Id yard,Id id){
    struct Restore {bool old;~Restore(){checkingQuote=old;}} restore{checkingQuote};
    checkingQuote=true;
    return colonizer_build::MilitaryOptions(base,country,0,1,yard,id);
}
void RememberBuild(Ptr base,Id country,Id yard,Id species,Id id,Json& quote) {
    if(checkingQuote)return;
    if (versions.session.empty() || versions.player.empty() || !quote.contains("can_build") ||
        quote["can_build"]!=true || !quote.contains("effective_cost") || !quote["effective_cost"].is_object()) return;
    const BuildKey key={country,yard,species,id};
    auto shape=BuildShape(base,id);
    quote["tracked_design_ref"]=!shape.is_null();
    if (shape.is_null()) {versions.quotes.erase(key);return;}
    if (versions.quotes.size()>=128 && !versions.quotes.contains(key)) versions.quotes.erase(versions.quotes.begin());
    versions.quotes[key]={std::move(shape),quote.at("effective_cost"),MarkReplacements(base,country)};
}
Id ResolveBuild(Ptr base,Id country,Id yard,Id species,Id id,Json& receipt) {
    auto finish=[&](const char* state,Id resolved=InvalidId) {
        receipt.update({{"requested_design_id",id},{"resolved_design_id",resolved==InvalidId?Json(nullptr):Json(resolved)},
            {"design_ref_state",state},{"design_ref_unverified",resolved==InvalidId},
            {"automatic_rebind",resolved!=InvalidId && resolved!=id}});
        return resolved;
    };
    auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    if (!authority::Actor(base,country,actor)) return finish("design_scope_changed");
    auto ids=Registry(actor);
    if (!ids || ids->size()>4096) return finish("design_registry_unverified");
    const auto it=versions.quotes.find({country,yard,species,id});
    if (std::binary_search(ids->begin(),ids->end(),id)) {
        if (it!=versions.quotes.end() && BuildShape(base,id)!=it->second.shape) return finish("design_layout_changed");
        if(it!=versions.quotes.end())receipt["previous_effective_cost"]=it->second.price;
        return finish("current",id);
    }
    if (it==versions.quotes.end()) return finish("retired_or_not_quoted");
    Id match=InvalidId;
    const auto& target=it->second.shape;
    // A witnessed replacement takes precedence over a same-name sibling.
    // Still require the quoted layout here and the original price in SubmitOnce.
    const auto successor=ObservedSuccessor(base,country,it->second.cursor,id,false);
    if(successor!=InvalidId){
        if(!std::binary_search(ids->begin(),ids->end(),successor))return finish("successor_no_longer_current");
        auto shape=BuildShape(base,successor);
        if(shape.is_null()||!authority::Actor(base,country,actor)||Registry(actor)!=ids)
            return finish("successor_readback_incomplete");
        receipt["observed_successor_design_id"]=successor;
        if(shape!=target){
            receipt["reason"]="fresh_quote_required";
            return finish("successor_layout_changed");
        }
        receipt["previous_effective_cost"]=it->second.price;
        return finish("observed_unchanged_successor",successor);
    }
    // Empty names cannot identify a successor. Never substitute some other
    // unnamed design just because its parts happen to be the same.
    if(target.at("name_key").is_null())return finish("unnamed_successor_unverified");
    for (Id other:*ids) {
        auto obj=Resolve(base,db::CShipDesign,rt::CShipDesign_id,other);
        Id owner{};
        if (!obj || !Read(obj+CShipDesign::ship_owner_type,owner)) return finish("design_readback_incomplete");
        if (owner) continue;
        Name candidate;
        ReadName(base,obj,false,candidate);
        if(candidate.verified_empty)continue;
        if(!candidate.issue.empty()||candidate.key.empty())return finish("design_readback_incomplete");
        if(candidate.key!=target.at("name_key").get_ref<const std::string&>())continue;
        auto now=BuildShape(base,other);
        if (now.is_null()) return finish("design_readback_incomplete");
        if (now!=target) continue;
        if (match!=InvalidId) return finish("ambiguous_design_layout");
        match=other;
    }
    if (match==InvalidId) return finish("retired_or_updated");
    if (!authority::Actor(base,country,actor) || Registry(actor)!=ids) return finish("design_registry_changed");
    receipt["previous_effective_cost"]=it->second.price;
    return finish("unique_unchanged_layout",match);
}
bool MatchesVersion(Ptr base,Id country,Id id,std::string_view expected) {
    const auto it=versions.issued.find(id);
    return !expected.empty() && it!=versions.issued.end() && it->second.country==country &&
        it->second.token==expected && it->second.content==Snapshot(base,country,id);
}
std::optional<double> Power(Ptr base,Ptr stage) {
    std::int64_t value{};
    if (!ReadPower(base,stage,&value)) return {};
    return value/100000.0;
}
std::optional<Table> Names(Ptr base,Id country,Json* diagnostics) {
    Scan scan;
    auto result=Collect(base,country,true,scan);
    if (diagnostics) scan.Explain(*diagnostics);
    if (!scan.structural || !scan.conflicts) return {};
    return result;
}
bool MatchesNameStorage(Ptr object,const Name& expected) {
    if (!object) return false;
    Name current;
    ReadName(0,object,false,current);
    return (current.issue.empty()||current.verified_empty) &&
        current.verified_empty==expected.verified_empty && current.literal==expected.literal &&
        current.key==expected.key;
}
// Legacy create has no expected_version. Compare a fresh structural snapshot
// throughout the command and honour a previously issued exact read if present.
// Never manufacture a token or advance the read-side cache on a write.
Json DraftSource(Ptr base,Id country,Id id) {
    auto source=Snapshot(base,country,id,true);
    if (source.is_null() || source.at("name_variable_count")!=0) return nullptr;
    // There is no revision token for a retired object. Only the save-as
    // path can use it and compares the entire fresh snapshot on each pass.
    if(source.contains("referenced_only"))return source;
    const auto it=versions.issued.find(id);
    if (it!=versions.issued.end() && (it->second.country!=country || it->second.content!=source)) return nullptr;
    return source;
}
Json CurrentSource(Ptr base,Id country,Id id) { return Snapshot(base,country,id,true); }
Json DraftLayout(Ptr base,Ptr object) {
    if (!object) return nullptr;
    const auto array=object+rt::CShipDesign_stages;
    const auto stages=Open(array,32);
    Id owner{},variables{};
    std::uint8_t literal{};
    std::uint64_t tag_length{};
    if (!stages || !stages->size || !Read(object+CShipDesign::ship_owner_type,owner) || owner ||
        !Read(object+CShipDesign::name+CPersistentName::variables,variables) || variables ||
        !Read(object+CShipDesign::name+CPersistentName::literal,literal) || literal>1 ||
        !Read(object+CShipDesign::fleet_specialization_tag+16,tag_length) || tag_length) return nullptr;
    Json rows=Json::array();
    Id budget=4096;
    for (Id i=0;i<stages->size;++i) {
        auto stage=Stage(base,stages->data+i*0x110,false,budget);
        if (stage.is_null()) return nullptr;
        rows.push_back(std::move(stage));
    }
    if (Open(array,32)!=stages || rows.dump().size()>512*1024) return nullptr;
    return rows;
}
Json LiveLayout(Ptr base,Id id) {
    const auto obj=Resolve(base,db::CShipDesign,rt::CShipDesign_id,id);
    auto shape=DraftLayout(base,obj);
    if (!obj || Resolve(base,db::CShipDesign,rt::CShipDesign_id,id)!=obj) return nullptr;
    return shape;
}
std::optional<HullsByClass> OwnedHulls(Ptr base,Id country) {
    auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    if (!authority::Actor(base,country,actor)) return {};
    auto ids=Registry(actor,true);
    if (!ids) return {};
    std::map<std::string,std::vector<Id>> rows;
    for (auto id:*ids) {
        const auto obj=Resolve(base,db::CShipDesign,rt::CShipDesign_id,id);
        Id owner{};
        if (!obj || !Read(obj+CShipDesign::ship_owner_type,owner)) return {};
        if (owner) continue;
        const auto stage=Open(obj+rt::CShipDesign_stages,256);
        if (!stage || !stage->size) return {};
        auto key=engine::DefinitionKey(Pointer(stage->data+rt::CShipGrowthStage_ship_size));
        if (key.empty()) return {};
        auto& last=rows[key];
        if (last.empty() || last.back()!=id) last.push_back(id);
    }
    if (!authority::Actor(base,country,actor) || Registry(actor,true)!=ids) return {};
    return rows;
}
Json ReferencedDesign(Ptr base,Id country,Id id) {
    const auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    if(!authority::Actor(base,country,actor))return nullptr;
    const auto obj=Resolve(base,db::CShipDesign,rt::CShipDesign_id,id);
    Name n;
    if(!obj||!Read(obj+CShipDesign::ship_owner_type,n.owner_type)||n.owner_type)return nullptr;
    ReadName(base,obj,true,n);
    auto row=Describe(base,id,n,true,false);
    if(row.is_null()||row.dump().size()>512*1024||!authority::Actor(base,country,actor)||
       Resolve(base,db::CShipDesign,rt::CShipDesign_id,id)!=obj)return nullptr;
    row.update({{"design_version",nullptr},{"current_owned",false},{"design_state","referenced_outside_roster"},
                {"version_unavailable_reason","not_in_current_roster"},{"cost_complete",false},
                {"cost_incomplete_reasons",Json::array({"no_current_yard_design"})}});
    return row;
}
// Bound by design_pair::survey to the active empire's registry, an actual
// domestic reference or its observed replacement history before this call.
// Serve one native stage at a time even when a full expanded design exceeds
// the ordinary detail budget. Never hand out a draft token for an old ID.
Json LayoutPage(Ptr base,Id country,Id id,const Json& p,bool current){
    const auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    const auto object=Resolve(base,db::CShipDesign,rt::CShipDesign_id,id);
    const auto view=p.value("layout_view","");
    const auto offset=p.value("offset",0u),limit=std::clamp(p.value("limit",16u),1u,32u);
    const auto stageIndex=p.value("stage_index",0u),sectionIndex=p.value("section_index",InvalidId);
    auto fail=[&](const char* reason)->Json{
        return {{"design_id",id},{"layout_view",view},{"reason",reason},{"readback_complete",false},
                {"rows",Json::array()},{"next_offset",nullptr},{"has_more",false},{"offset",offset}};
    };
    Id owner{};
    if(!authority::Actor(base,country,actor)||!object||!Read(object+CShipDesign::ship_owner_type,owner)||owner)
        return fail("domestic_layout_unavailable");
    const auto stages=Open(object+rt::CShipDesign_stages,256);
    if(!stages||!stages->size||stageIndex>=stages->size)return fail("stage_unavailable");
    const auto expected=p.value("expected_version","");
    if(!expected.empty()&&(!current||!MatchesVersion(base,country,id,expected)))
        return fail("layout_version_changed");
    const auto token=current?(expected.empty()?Issue(base,country,id):expected):std::string{};
    auto rows=Json::array();
    Id count{};
    auto emit=[&](Json row){
        const auto ordinal=count++;
        if(ordinal<offset||rows.size()>=limit)return;
        row["source_offset"]=ordinal;
        rows.push_back(std::move(row));
    };
    auto result=Json{{"design_id",id},{"reference_generation",id>>24},{"stage_count",stages->size},
        {"country_id",country},{"layout_view",view},{"current_owned",current},{"design_version",Text(token)},
        {"layout_version_checked",!expected.empty()},{"offset",offset},{"limit",limit}};
    if(view=="stages"){
        count=stages->size;
        for(auto i=offset;i<count&&rows.size()<limit;++i){
            const auto at=stages->data+0x110ull*i;
            const auto key=engine::DefinitionKey(Pointer(at+rt::CShipGrowthStage_ship_size));
            const auto sections=Open(at+rt::CShipGrowthStage_sections,256);
            const auto cores=Open(at+rt::CShipGrowthStage_components,256);
            if(key.empty()||!sections||!cores)return fail("stage_header_unreadable");
            const auto power=Power(base,at);
            rows.push_back({{"source_offset",i},{"stage_index",i},{"hull_key",key},
                {"section_count",sections->size},{"core_count",cores->size},
                {"net_power",power?Json(*power):Json(nullptr)},{"power_sufficient",power?Json(*power>=0):Json(nullptr)}});
        }
    }else{
        const auto at=stages->data+0x110ull*stageIndex;
        const auto key=engine::DefinitionKey(Pointer(at+rt::CShipGrowthStage_ship_size));
        if(key.empty())return fail("stage_header_unreadable");
        result.update({{"stage_index",stageIndex},{"hull_key",key}});
        if(view=="core_components"){
            const auto cores=Open(at+rt::CShipGrowthStage_components,256);
            if(!cores)return fail("core_list_unreadable");
            for(Id i=0;i<cores->size;++i){
                auto row=Component(base,Pointer(cores->data+i*sizeof(Ptr)),true);
                if(!row.is_object())return fail("core_unreadable");
                row.update({{"index",i},{"stage_index",stageIndex}});
                emit(std::move(row));
            }
            if(cores!=Open(at+rt::CShipGrowthStage_components,256))return fail("core_list_changed");
        }else{
            const auto sections=Open(at+rt::CShipGrowthStage_sections,256);
            if(!sections||(view=="slots"&&sectionIndex>=sections->size))return fail("section_unavailable");
            for(Id i=0;i<sections->size;++i){
                if(view=="slots"&&sectionIndex!=i)continue;
                const auto section=Pointer(sections->data+i*sizeof(Ptr));
                const auto tmpl=section?Pointer(section+rt::CShipDesignSection_template):0;
                const auto mount=section?engine::String(section+CShipDesignSection::slot):std::string{};
                const auto name=engine::DefinitionKey(tmpl);
                if(!tmpl||mount.empty()||name.empty())return fail("section_unreadable");
                const auto slots=Open(tmpl+rt::CSectionTemplate_slots,512);
                const auto parts=Open(section+rt::CShipDesignSection_components,512);
                if(!slots||!parts||parts->size>slots->size)return fail("section_slots_unreadable");
                Json head={{"stage_index",stageIndex},{"section_index",i},{"section_key",name},
                    {"section_slot",mount},{"slot_count",slots->size},{"installed_count",parts->size}};
                if(view=="sections"){
                    head["localized_name"]=Text(engine::Localize(base,name));
                    emit(std::move(head));
                    continue;
                }
                result.update(head);
                auto mounts=InstalledAt(*parts,*slots);
                if(!mounts)return fail("ambiguous_component_mount");
                auto& fitted=*mounts;
                for(Id j=0;j<slots->size;++j){
                    const auto slot=slots->data+j*rt::CComponentSlot_size;
                    const auto slotName=engine::String(slot+rt::CComponentSlot_name);
                    std::uint8_t size{},type{};
                    if(slotName.empty()||!Read(slot+rt::CComponentSlot_size_kind,size)||!Read(slot+rt::CComponentSlot_type_kind,type))
                        return fail("slot_unreadable");
                    Json row={{"stage_index",stageIndex},{"section_index",i},{"slot_index",j},{"slot_key",slotName},
                        {"size_kind",size},{"type_kind",type},{"component_key",nullptr}};
                    if(auto it=fitted.find(slot);it!=fitted.end()){
                        auto component=Component(base,it->second,true);
                        if(!component.is_object())return fail("installed_component_unreadable");
                        row.update(component);
                        fitted.erase(it);
                    }
                    emit(std::move(row));
                }
                if(!fitted.empty()||parts!=Open(section+rt::CShipDesignSection_components,512)||
                   slots!=Open(tmpl+rt::CSectionTemplate_slots,512)||Pointer(sections->data+i*sizeof(Ptr))!=section)
                    return fail("component_mount_changed");
            }
            if(sections!=Open(at+rt::CShipGrowthStage_sections,256))return fail("section_list_changed");
        }
    }
    if(!authority::Actor(base,country,actor)||object!=Resolve(base,db::CShipDesign,rt::CShipDesign_id,id)||
       stages!=Open(object+rt::CShipDesign_stages,256)||(!token.empty()&&!MatchesVersion(base,country,id,token)))
        return fail("layout_changed");
    const auto next=offset+rows.size();
    result.update({{"readback_complete",true},{"total_count",count},{"returned_count",rows.size()},
        {"has_more",next<count},{"next_offset",next<count?Json(next):Json(nullptr)},{"rows",std::move(rows)}});
    return result;
}

Json List(Ptr base,Id country,const Json& params) {
    if(params.contains("layout_view"))return Json::object();
    Scan scan;
    auto catalog=Collect(base,country,true,scan);
    const auto offset=params.value("offset",0u);
    const auto limit=std::clamp(params.value("limit",8u),1u,32u);
    const bool exact=params.contains("design_id"), detail=exact || params.value("detail",false);
    const bool unrelatedEmptyName=exact&&catalog&&scan.structural&&scan.conflicts&&scan.unnamed&&
        scan.issues.empty()&&
        catalog->contains(params.at("design_id").get<Id>())&&
        catalog->at(params.at("design_id").get<Id>()).issue.empty();
    bool complete=catalog.has_value()&&scan.structural&&scan.issues.empty(),found=false;
    Id count{};std::size_t bytes{};
    Json rows=Json::array();
    if (catalog) for (const auto& [id,name]:*catalog) {
        if (name.owner_type || (exact && params["design_id"]!=id)) continue;
        found=true;
        auto summary=Describe(base,id,name,false,false);
        if (summary.is_null()) {complete=false;scan.Report("design_header_unreadable",id);continue;}
        Json matching=Json::array();
        if (params.contains("hull_key")) {
            const auto obj=Resolve(base,db::CShipDesign,rt::CShipDesign_id,id);
            const auto stages=obj?Open(obj+rt::CShipDesign_stages,256):std::nullopt;
            if(!stages){complete=false;scan.Report("stage_inventory_unreadable",id);continue;}
            for(Id i=0;i<stages->size;++i){
                const auto key=engine::DefinitionKey(Pointer(stages->data+i*0x110+rt::CShipGrowthStage_ship_size));
                if(key.empty()){complete=false;scan.Report("stage_hull_unreadable",id);break;}
                if(params.at("hull_key")==key)matching.push_back(i);
            }
            if(matching.empty())continue;
        }
        if (count++<offset || rows.size()>=limit || bytes>=512*1024) continue;
        if (detail) {
            auto full=Describe(base,id,name,true,false);
            if (!full.is_null() && full.dump().size()<=512*1024) {
                summary=std::move(full);
                if (exact) {
                    Quote(base,country,id,summary);
                    summary["design_version"]=scan.structural?Text(Issue(base,country,id)):Json(nullptr);
                    summary["version_source"]=summary["design_version"].is_null()?Json(nullptr):Json("session_layout_snapshot");
                    if (summary["design_version"].is_null()) {
                        complete=false;
                        summary["version_unavailable_reason"]=!scan.structural?"collection_unverified":
                            name.key.empty()&&!name.verified_empty?"source_name_unverified":"source_snapshot_unverified";
                    }
                }
            } else {
                summary["layout_query"]={{"design_id",id},{"layout_view","stages"}};
                summary["detail_unavailable_reason"]=full.is_null()?"loadout_readback_incomplete":"detail_size_limit";
                scan.Report(summary["detail_unavailable_reason"].get<std::string>(),id);
                complete=false;
            }
        }
        summary["current_owned"]=true;
        summary["design_state"]="current_roster";
        summary["literal_name"]=name.literal;
        bytes+=summary.dump().size();
        if(!matching.empty())summary["matching_stage_indices"]=std::move(matching);
        rows.push_back(std::move(summary));
    }
    auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    std::uint8_t automatic{};
    const bool known=catalog && authority::Actor(base,country,actor) &&
        Read(actor+Collection+CShipDesignCollection::auto_gen_design,automatic) && automatic<=1;
    const auto end=offset+rows.size();
    Json result={{"country_id",country},{"offset",offset},{"limit",limit},{"readback_complete",complete},
        {"auto_generate_designs",known?Json(automatic==1):Json(nullptr)},
#ifdef M56_PRODUCTION
        {"design_generation",lineage::mode(base,country,known,automatic!=0)},
#endif
        {"reason",!complete?Json("design_readback_incomplete"):exact&&!found?Json("design_id_not_current_or_not_owned"):Json(nullptr)},
        {"total_count",catalog?Json(count):Json(nullptr)},{"returned_count",rows.size()},
        {"has_more",end<count},{"next_offset",end<count?Json(end):Json(nullptr)},{"designs",std::move(rows)}};
    scan.Explain(result);
    result["readback_scope"]=exact?"requested_design":"filtered_collection";
    result["collection_name_issues_only_on_other_designs"]=unrelatedEmptyName;
    return result;
}

void Watch::Sample(Ptr base,Id country,const std::string& date,Json& events) {
    if (country_!=country) { *this={};country_=country; }
    Scan scan;
    auto catalog=Collect(base,country,false,scan);
    if (!catalog || !scan.structural || !scan.conflicts) return;
    std::map<Id,Json> next;
    for (const auto& [id,name]:*catalog) {
        if (name.owner_type) continue;
        auto row=Describe(base,id,name,false,true);
        if (row.is_null()) return;
        next.emplace(id,std::move(row));
    }
    auto emit=[&](const char* event,Id id) {
        versions.issued.erase(id);
        events.push_back({{"event",event},{"game_date",date},{"country_id",country},{"design_id",id},
            {"urgent",true},{"requires_fresh_design_query",true},{"replacement_design_id",nullptr}});
    };
    if (previous_) {
        for (const auto& [id,row]:*previous_) {
            auto it=next.find(id);
            if (it==next.end()) {
                emit("ship_design_retired",id);
                auto& event=events.back();
                const auto history=Lineage(base,country,id);
                if(history.is_object()&&history.contains("observed_successor_design_id")){
                    const auto target=history.at("observed_successor_design_id").get<Id>();
                    if(next.contains(target)){
                        event["replacement_design_id"]=target;
                        event["successor_chain"]=history.at("successor_chain");
                        for(const auto& edge:history.at("entries"))if(edge.at("old_design_id")==id){
                            event["replacement_evidence"]=edge;
                            break;
                        }
                    }
                }
                if(event.at("replacement_design_id").is_null()&&!row.at("name_key").is_null()){
                    Json candidates=Json::array();
                    for(const auto& [other,added]:next)if(!previous_->contains(other)&&
                        added.at("name_key")==row.at("name_key")&&added.at("hull_key")==row.at("hull_key"))
                        candidates.push_back(other);
                    if(!candidates.empty())event["unconfirmed_same_name_hull_ids"]=std::move(candidates);
                }
            }
            else if (it->second!=row) emit("ship_design_changed",id);
        }
        for (const auto& [id,row]:next) if (!previous_->contains(id)) emit("ship_design_added",id);
    }
    previous_=std::move(next);
}
} // namespace ai_player::designs
