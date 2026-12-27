#include "domains/world.hpp"

#include "core/authority.hpp"
#include "core/p0_effects.hpp"
#include "domains/charge_readback.hpp"
#include "domains/choice_message.hpp"
#include "domains/economy_research.hpp"
#include "domains/empire_reforms.hpp"
#include "domains/event_chains.hpp"
#include "domains/event_source.hpp"
#include "domains/situation_log.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/map_window.hpp"
#include "domains/space.hpp"
#include "sdk/access.hpp"
#include "sdk/semantics.hpp"

#include <algorithm>
#include <array>
#include <mutex>
#include <optional>
#include <set>
#include <unordered_map>
#include <utility>
#ifdef M56_PRODUCTION
#include <intrin.h>
#include <MinHook.h>
#endif

namespace ai_player {
namespace {

using nlohmann::json;
using engine::InvalidId;
using engine::Read;
using engine::Pointer;
using namespace sdk::ent;

constexpr std::uint32_t MaxScan = 256;
constexpr std::uint32_t MaxRows = 64;
constexpr std::ptrdiff_t ArrayData = 0x8;
constexpr std::ptrdiff_t ArraySize = 0x14;
constexpr std::ptrdiff_t CompactArraySize = 0xC;

struct ArrayView {
    std::uintptr_t data{};
    std::uint32_t count{};
    bool operator==(const ArrayView&) const = default;
};

std::optional<ArrayView> OpenArray(std::uintptr_t object, std::ptrdiff_t data_offset, std::ptrdiff_t size_offset) {
    ArrayView result;
    if (object && Read(object + data_offset, result.data) && Read(object + size_offset, result.count)
        && (result.data || result.count == 0) && result.count <= 1'000'000) {
        return result;
    }
    return std::nullopt;
}

template <typename T>
json Number(std::uintptr_t address) {
    T value{};
    return Read(address, value) ? json(value) : json(nullptr);
}

json ReferenceId(std::uintptr_t address) {
    std::uint32_t id;
    return Read(address, id) && id != InvalidId ? json(id) : json(nullptr);
}

json Fixed(std::uintptr_t address) {
    std::int64_t raw;
    return Read(address, raw) ? json(raw / 100000.0) : json(nullptr);
}

std::string NameKey(std::uintptr_t object, std::ptrdiff_t name) {
    return engine::String(object + name + CPersistentName::key);
}

std::string DefinitionKeyAt(std::uintptr_t object, std::ptrdiff_t field) {
    return engine::DefinitionKey(Pointer(object + field));
}

bool TableId(std::uintptr_t object, std::ptrdiff_t id_field, std::uint32_t slot, std::uint32_t& id) {
    return object && Read(object + id_field, id) && id != InvalidId
        && (id & sdk::rt::TPdxRef_index_mask) == slot;
}

template <typename RowAt>
json Page(const char* key, std::uint32_t count, std::uint32_t offset, std::uint32_t limit, RowAt&& row_at) {
    json rows = json::array();
    std::uint32_t slot = offset;
    const auto last = offset < count ? offset + (std::min)(count - offset, MaxScan) : count;
    for (; slot < last && rows.size() < limit; ++slot) {
        auto row = row_at(slot);
        if (!row.is_null()) rows.push_back(std::move(row));
    }
    return {{key, std::move(rows)}, {"offset", offset}, {"next_offset", slot < count ? json(slot) : json(nullptr)}};
}

template <typename Result>
bool CallCountrySystem(std::uintptr_t function, std::uintptr_t country, std::uintptr_t object,
    Result& result) noexcept {
    using Fn = Result (*)(const void*, const void*);
    __try {
        result = reinterpret_cast<Fn>(function)(reinterpret_cast<const void*>(country),
            reinterpret_cast<const void*>(object));
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ReadHabitability(std::uintptr_t base, std::uintptr_t country, std::uintptr_t planet,
    std::uintptr_t species, std::uintptr_t planet_class, double& value) noexcept {
    // See upstream fleet_access.cpp. The CPlanet's colony carrier starts at the deposit-holder base.
    using Fn = std::int64_t* (*)(std::int64_t*, const void*, const void*, const void*, const void*, const void*, const void*);
    std::int64_t raw = 0;
    __try {
        reinterpret_cast<Fn>(base + sdk::fn::NHabitability_CalcHabitability)(&raw,
            reinterpret_cast<const void*>(species), reinterpret_cast<const void*>(planet + 0x20),
            reinterpret_cast<const void*>(country), reinterpret_cast<const void*>(planet_class), nullptr, nullptr);
        value = raw / 100000.0;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

class SystemVisibility {
public:
    SystemVisibility(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id)
        : base_(base), country_(country), country_id_(country_id) {}

    bool Known(std::uint32_t id, std::uintptr_t system) {
        const auto cached = known_.find(id);
        if (cached != known_.end()) return cached->second.visible;
        std::uint32_t owner = InvalidId;
        std::uint8_t level = 0;
        Read(system + sdk::rt::CGalacticObject_owner, owner);
        CallCountrySystem(base_ + sdk::fn::CCountry_GetIntelLevel, country_, system, level);
        const auto visible = owner == country_id_ || (level > 0 && level <= 4);
        known_.emplace(id, Entry{visible, level <= 4 ? level : std::uint8_t{}});
        return visible;
    }

    std::uint8_t Intel(std::uint32_t id) const {
        return known_.at(id).intel;
    }

private:
    struct Entry {
        bool visible;
        std::uint8_t intel;
    };

    std::uintptr_t base_;
    std::uintptr_t country_;
    std::uint32_t country_id_;
    std::unordered_map<std::uint32_t, Entry> known_;
};

json Galaxy(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id,
    std::uint32_t offset, std::uint32_t limit) {
    const auto table = engine::OpenReferenceTable(base, sdk::db::CGalacticObject);
    if (!table.slots) return nullptr;

    SystemVisibility visibility(base, country, country_id);
    auto result = Page("systems", table.capacity, offset, limit, [&](std::uint32_t slot) -> json {
        const auto system = table.At(slot);
        std::uint32_t id;
        if (!TableId(system, sdk::rt::CGalacticObject_id, slot, id) || !visibility.Known(id, system)) return nullptr;

        json lanes = json::array();
        // GalaxyManager identifies this as a compact array of 0x20-byte CHyperlane records.
        const auto entries = OpenArray(system + CGalacticObject::hyperlane, 0, CompactArraySize);
        bool readable=entries&&entries->count<=8192;
        std::uint32_t known_links{};
        if (readable) {
            for (std::uint32_t i = 0; i < entries->count; ++i) {
                const auto lane = entries->data + i * 0x20;
                std::uint32_t target_id;
                std::uint8_t visibility_flags;
                if (!Read(lane + CHyperlane::to, target_id) ||
                    !Read(lane + CHyperlane::hidden_in_galaxy, visibility_flags)) { readable=false;break; }
                if(target_id==InvalidId||visibility_flags!=0)continue;
                const auto target_slot = target_id & sdk::rt::TPdxRef_index_mask;
                const auto target = table.At(target_slot);
                std::uint32_t found;
                if (TableId(target, sdk::rt::CGalacticObject_id, target_slot, found) && found == target_id
                    && visibility.Known(target_id, target)) {
                    if(++known_links<=64)lanes.push_back({{"to_system_id", target_id}, {"length", Fixed(lane + CHyperlane::length)}});
                }
            }
        }

        return {{"system_id", id}, {"name", engine::PersistentName(base, system + CGalacticObject::name)},
            {"name_key", NameKey(system, CGalacticObject::name)},
            {"owner_country_id", ReferenceId(system + sdk::rt::CGalacticObject_owner)},
            {"intel", visibility.Intel(id)}, {"x", Fixed(system + CGalacticObject::coordinate + CCelestialCoordinate::x)},
            {"y", Fixed(system + CGalacticObject::coordinate + CCelestialCoordinate::y)},
            {"hyperlanes",readable?std::move(lanes):json(nullptr)},{"hyperlane_count",readable?json(known_links):json(nullptr)},
            {"next_lanes",readable&&known_links>64?json{{"system_id",id},{"lane_offset",64}}:json(nullptr)}};
    });
    result["country_id"] = country_id;
    return result;
}

json Expansion(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id,
    std::uint32_t offset, std::uint32_t limit) {
    const auto table = engine::OpenReferenceTable(base, sdk::db::CPlanet);
    std::uint32_t species_id;
    if (!table.slots || !Read(country + CCountry::founder_species_ref, species_id)) return nullptr;
    const auto species = engine::Resolve(base, sdk::db::CSpecies, sdk::rt::CSpecies_id, species_id);
    if (!species) return nullptr;

    SystemVisibility visibility(base, country, country_id);
    auto result = Page("surveyed_sites", table.capacity, offset, limit, [&](std::uint32_t slot) -> json {
        const auto planet = table.At(slot);
        std::uint32_t id, owner, colony, system_id;
        if (!TableId(planet, sdk::rt::CPlanet_id, slot, id)
            || !Read(planet + CPlanet::owner, owner) || owner != InvalidId
            || !Read(planet + CPlanet::colony, colony) || colony != InvalidId
            || !Read(planet + CPlanet::coordinate + CCelestialCoordinate::origin, system_id)) return nullptr;
        const auto system = engine::Resolve(base, sdk::db::CGalacticObject, sdk::rt::CGalacticObject_id, system_id);
        std::uint32_t system_owner;
        if (!system || !Read(system + sdk::rt::CGalacticObject_owner, system_owner)
            || (system_owner != InvalidId && system_owner != country_id)
            || !visibility.Known(system_id, system) || visibility.Intel(system_id) < 2) return nullptr;

        bool surveyed = false;
        CallCountrySystem(base + sdk::fn::CCountry_HasAutoSurveyedSystem, country, system, surveyed);
        if (!surveyed) {
            CallCountrySystem(base + sdk::fn::CCountry_HasSurveyedDepositHolder, country, planet + 0x20, surveyed);
        }
        if (!surveyed) return nullptr;
        const auto planet_class = Pointer(planet + CPlanet::planet_class);
        if (!planet_class) return nullptr;
        double habitability;
        if (!ReadHabitability(base, country, planet, species, planet_class, habitability) || habitability <= 0.0) {
            return nullptr;
        }
        return {{"planet_id", id}, {"system_id", system_id},
            {"name", engine::PersistentName(base, planet + CPlanet::name)},
            {"name_key", NameKey(planet, CPlanet::name)},
            {"planet_class", engine::DefinitionKey(planet_class)}, {"habitability_percent", habitability * 100.0},
            {"planet_size", Number<std::int32_t>(planet + CPlanet::planet_size)},
            {"system_owned", system_owner == country_id}};
    });
    result["country_id"] = country_id;
    result["species_id"] = species_id;
    return result;
}

bool IsRealObject(std::uintptr_t object) noexcept {
    // Upstream ReadAnomalies calls TPdxNullObject's validity virtual before reading the type.
    using Fn = bool (*)(void*);
    const auto table = Pointer(object);
    const auto address = table ? Pointer(table + sizeof(Fn)) : 0;
    if (!address) return false;
    __try {
        return reinterpret_cast<Fn>(address)(reinterpret_cast<void*>(object));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

// CGameState::open_player_events is global. Build the visible index before
// paginating. Neither page offsets nor journal deltas expose foreign slots.
json PlayerEvent(const event_source::Row& entry) {
    return {{"kind","open_player_event"},{"classification","open_record_only"},
        {"interactive",false},{"pending_verified",false},{"event_id",entry.id},
        {"event_instance_id",entry.id},{"country_id",entry.country},{"script_key",entry.key},
        {"subject_kind",event_source::SubjectKind(entry.subject.kind)},{"subject_id",entry.subject.id},
        {"subject_fleet_id",entry.subject.fleet==InvalidId?json(nullptr):json(entry.subject.fleet)},
        {"date_raw",entry.date},{"timed",entry.timed},
        {"previous_dialog_option",entry.dialog==InvalidId?json(nullptr):json(entry.dialog)}};
}
using Ptr = std::uintptr_t;
using Id = std::uint32_t;
namespace project = CSpecialProjectInstance;
namespace research_project = sdk::cmd::research_project_command;
constexpr Ptr ProjectValidate = 0x78B100, ProjectExecute = 0x78AE10, ProjectDestroy = 0x1CAF90;
constexpr Ptr ProjectRequiresFleet = 0x906F60, ProjectCanResearch = 0x907500, ProjectArea = 0x906E90;
constexpr std::array ProjectAreas{"physics", "society", "engineering"};

bool ProjectProfile(Ptr base) noexcept {
    static_assert(sdk::kExeTimestamp == 0x6B12A621 && CCountry::events+CCountryEventManager::special_project == 0x2990 &&
        research_project::country == 0x20 && research_project::special_project == 0x24);
    const auto table = base+research_project::kVtableRva;
    return base && Pointer(table)==base+ProjectDestroy && Pointer(table+8*sizeof(Ptr))==base+ProjectValidate &&
        Pointer(table+9*sizeof(Ptr))==base+ProjectExecute &&
        Pointer(base+research_project::kFactoryRva)==0x000030B928EC8348ULL &&
        Pointer(base+ProjectRequiresFleet)==0x8B4820EC83485340ULL &&
        Pointer(base+ProjectCanResearch)==0x83485708245C8948ULL &&
        Pointer(base+ProjectArea)==0xB98320EC83485340ULL;
}

std::optional<ArrayView> OpenProjects(Ptr country) {
    return OpenArray(country+CCountry::events+CCountryEventManager::special_project,0,CompactArraySize);
}

// A readable roster with no exact reference is distinct from an unreadable
// roster or duplicated project ID. The latter can never prove completion.
std::optional<Ptr> FindProject(Ptr country,Id id) {
    const auto rows=OpenProjects(country);
    if(!rows || rows->count>4096)return {};
    Ptr found{};
    for(Id i=0;i<rows->count;++i){
        const auto instance=Pointer(rows->data+i*sizeof(Ptr));
        Id candidate{};
        if(!instance||!Read(instance+project::id,candidate))return {};
        if(candidate!=id)continue;
        if(found)return {};
        found=instance;
    }
    const auto again=OpenProjects(country);
    if(!again||again->data!=rows->data||again->count!=rows->count)return {};
    return found;
}

std::string_view ProjectState(Id state) {
    // 0x905570 dispatches the serializer tokens. Status 0 is omitted,
    // 1 uses in_progress, 2 completed, and 4 failed on this executable.
    switch(state){
    case 0:return "available";
    case 1:return "in_progress";
    case 2:return "completed";
    case 4:return "failed";
    default:return "native_state_other";
    }
}

struct ProjectNativeInfo {
    int area{-1};
    bool needs_fleet{};
};

bool ReadProjectMode(Ptr base,Ptr instance,ProjectNativeInfo& result) noexcept {
    __try {
        result.needs_fleet=reinterpret_cast<bool(*)(Ptr)>(base+ProjectRequiresFleet)(instance);
        result.area=reinterpret_cast<std::uint8_t(*)(Ptr)>(base+ProjectArea)(instance);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int CheckProjectContext(Ptr base,Ptr instance,void* reason) noexcept {
    // The research UI checks this separately immediately before creating the
    // CResearchProjectCommand. It uses the instance's own country/context.
    __try {
        return reinterpret_cast<bool(*)(Ptr,Ptr,void*)>(base+ProjectCanResearch)(instance,0,reason)?1:0;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

struct ProjectCommand {
    Ptr base{}, object{};
    ~ProjectCommand() noexcept {
        __try {
            if(object&&Pointer(object)==base+research_project::kVtableRva)
                reinterpret_cast<Ptr(*)(Ptr,unsigned)>(base+ProjectDestroy)(object,1);
        } __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    bool Prepare(Id country,Id id) noexcept {
        __try {
            object=reinterpret_cast<Ptr(*)()>(base+research_project::kFactoryRva)();
            Id countrySlot{}, idSlot{}, count{};
            std::uint8_t create{};
            if(!object||Pointer(object)!=base+research_project::kVtableRva||
                !Read(object+0x20,countrySlot)||countrySlot!=InvalidId||
                !Read(object+0x24,idSlot)||idSlot!=0x7fffffffu||
                !Read(object+0x28,count)||count!=1||!Read(object+0x2c,create)||create!=0)return false;
            *reinterpret_cast<Id*>(object+research_project::country)=country;
            *reinterpret_cast<Id*>(object+research_project::special_project)=id;
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    int Validate() const noexcept {
        __try {
            return reinterpret_cast<bool(*)(Ptr,void*)>(base+ProjectValidate)(object,nullptr)?1:0;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
    }
    bool Run() const noexcept {
        __try {
            reinterpret_cast<void(*)(Ptr)>(base+ProjectExecute)(object);
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
};

const char* CheckNationalProject(Ptr base,Ptr instance,Id country,Id id,Id status,
    const ProjectNativeInfo& mode,ProjectCommand& command,json& row) {
    if(mode.needs_fleet)return "requires_fleet_project_order";
    if(status!=0)return "project_not_available";
    Id owner{};
    if(!Read(instance+0x18,owner)||owner!=country)return "project_country_unverified";
    const auto contextual=CheckProjectContext(base,instance,nullptr);
    if(contextual==0){
        if(engine::semantic_detail::Profile(base)){
            choice_message::Buffer message(base);
            if(CheckProjectContext(base,instance,&message.data)==0){
                auto explanation=message.text();
                if(!explanation.empty())row["native_explanation"]=std::move(explanation);
            }
        }
        return "native_project_conditions_unmet";
    }
    if(contextual<0||!command.Prepare(country,id))return "native_project_validation_unavailable";
    const auto valid=command.Validate();
    return valid>0?nullptr:valid==0?"native_research_command_rejected":"native_project_validation_unavailable";
}

json ProjectQueue(Ptr base,Ptr country,Id country_id,Id id,unsigned area){
    const auto status=country+CCountry::tech_status;
    if(area>=ProjectAreas.size()||Pointer(status+0x10)!=country)return nullptr;
    const auto queue=status+0x48+24*area;
    const auto entries=OpenArray(queue,ArrayData,ArraySize);
    if(!entries||entries->count>4096)return nullptr;
    Ptr found{};
    Id index{};
    for(Id j=0;j<entries->count;++j){
        const auto item=entries->data+0x28ull*j;
        Id candidate{};
        if(!Read(item+CTechQueueItem::special_project,candidate))return nullptr;
        if(candidate!=id)continue;
        if(found)return nullptr;
        found=item;index=j;
    }
    const auto again=OpenArray(queue,ArrayData,ArraySize);
    if(!again||again->data!=entries->data||again->count!=entries->count)return nullptr;
    json result{{"native_research_queued",bool(found)}};
    if(found){
        result["project_queue_index"]=index;
        std::int64_t progress{},cost{};
        if(ReadResearchItemAmounts(base,found,country,country_id,progress,cost)&&progress>=0&&cost>=0)
            result.update({{"last_progress_raw",progress},{"progress_needed_raw",cost}});
    }
    return result;
}

bool CollectProfile(Ptr base);
std::optional<Id> CollectLocation(Ptr base,Ptr instance) noexcept;

std::optional<std::int64_t> ProjectUpfrontCost(Ptr type) noexcept {
    std::uint8_t unity{};
    std::int64_t amount{};
    if(!type||!Read(type+0x9fa,unity)||unity!=1||!Read(type+0xb8,amount)||amount<0)return {};
    return amount;
}

enum class ProjectText { None, Name, Full };
// The loaded executable serializes the type key at +20 (905328..90533D).
// 906040 and 906440 instead build the player's localized name and description
// from the instance, including the species, debris system or original scope.
// Never call those renderers while collecting an Execute receipt.
json ProjectLabel(Ptr base,Ptr instance,bool description){
    if(!engine::semantic_detail::Profile(base)||Pointer(base+0x905339)!=0x187a834820538d48ULL||
       Pointer(base+0x906040)!=0x74894808245c8948ULL||Pointer(base+0x906068)!=0x0fc08400007653e8ULL||
       Pointer(base+0x906120)!=0x4801c8ba29058d48ULL||Pointer(base+0x906338)!=0x4801c8b7e1058d48ULL||
       Pointer(base+0x9063b9)!=0x4801c8b7780d8d48ULL||Pointer(base+0x906418)!=0xc38b48ffc2ea33e8ULL)return nullptr;
    if(description&&(Pointer(base+0x906440)!=0x57565508245c8948ULL||Pointer(base+0x906469)!=0x0fc08400007252e8ULL||
       Pointer(base+0x906518)!=0x4801c8b5d1058d48ULL||Pointer(base+0x906730)!=0x4801c8b3d1058d48ULL||
       Pointer(base+0x906a48)!=0xc38b48ffc2e583e8ULL))return nullptr;
    struct Label {
        Ptr image{};
        engine::detail::CString value{};
        bool built{};
        ~Label(){
            if(built&&value.text.capacity>15)engine::detail::FreeName(image+sdk::fn::CString_Free,&value);
        }
    } label{base};
    label.value.text.capacity=15;
    label.built=engine::detail::BuildName(base+(description?0x906440:0x906040),instance,&label.value);
    if(!label.built||label.value.text.size>(description?4096:512))return nullptr;
    auto text=engine::String(reinterpret_cast<Ptr>(&label.value.text));
    return text.empty()||text.find('\0')!=text.npos?json(nullptr):json(std::move(text));
}

json ProjectRow(Ptr base,Ptr country,Id country_id,Ptr instance,bool choices,bool paired,bool pairedNationalProject=false,
    bool pairedFleetProject=false,ProjectText text=ProjectText::None){
    Id id{},status{},owner{};
    if(!instance||!Read(instance+0x18,owner)||owner!=country_id||!Read(instance+project::id,id)||
       id==InvalidId||!Read(instance+project::status,status))return nullptr;
    const auto type=Pointer(instance+project::special_project);
    const auto key=engine::DefinitionKey(type);
    ProjectNativeInfo mode;
    const bool known=ProjectProfile(base)&&type&&ReadProjectMode(base,instance,mode);
    // 906E96 takes the species-modification research-area branch only when
    // this native source-pair array is populated. Its type key may be empty.
    Id species_pairs{};
    const bool species_known=Read(instance+project::species+ArraySize,species_pairs)&&species_pairs<=1048576;
    json row={{"kind","special_project"},{"project_id",id},{"key",key},
        {"status_raw",status},{"project_status_raw",status},{"project_state",ProjectState(status)},
        {"project_present",true},{"project_started",status==1||status==2},
        {"project_mode",!known||!species_known?"unknown":mode.needs_fleet?"fleet_project":species_pairs?"species_project":"national_research"},
        {"research_area",known&&mode.area>=0&&mode.area<3?json(ProjectAreas[mode.area]):json(nullptr)},
        {"days_left",Number<std::int32_t>(instance+project::days_left)},
        {"location_type",nullptr},{"location_id",nullptr},{"debris_id",nullptr},
        {"convert_to_species_id",ReferenceId(instance+project::convert_to)},
        {"species_source_count",species_known?json(species_pairs):json(nullptr)},
        {"submission_supported",known&&!mode.needs_fleet&&(!paired||pairedNationalProject)}};
    event_chains::LinkProject(base,country,type,row);
    empire_reforms::UpliftProject(base,country,country_id,instance,id,row);
    if(text!=ProjectText::None&&type&&species_known&&species_pairs<=4096){
        row["name"]=ProjectLabel(base,instance,false);
        if(text==ProjectText::Full)row["description"]=ProjectLabel(base,instance,true);
        if(row.at("name").is_null()&&!key.empty())row["name"]=engine::Localize(base,key);
        row["project_key"]=key;
    }
    if(known&&mode.needs_fleet&&CollectProfile(base)){
        row["collect_data_available"]=(!paired||pairedFleetProject)&&(status==0||status==1);
        const auto system=CollectLocation(base,instance);
        if(system&&*system!=InvalidId&&space::ReadSurveyState(base,country_id,*system).known){
            row["system_id"]=*system;
            row["location_type"]=Number<Id>(instance+project::coordinate+8);
            row["location_id"]=ReferenceId(instance+project::coordinate+12);
            Id debris{},origin{};
            if(Read(instance+project::debris,debris)&&debris!=InvalidId){
                const auto obj=engine::Resolve(base,sdk::db::CDebris,sdk::rt::CDebris_id,debris);
                if(obj&&Read(obj+CDebris::coordinate+CCelestialCoordinate::origin,origin)&&origin==*system)
                    row["debris_id"]=debris;
            }
        }
    }
    if(known&&!mode.needs_fleet){
        const auto upfront=ProjectUpfrontCost(type);
        if(upfront)row["project_upfront_cost"]={{"unity_raw",*upfront},{"scale",100000}};
    }
    if(known&&status==1&&!mode.needs_fleet){
        auto queue=ProjectQueue(base,country,country_id,id,mode.area);
        if(queue.is_object())row.update(queue);
    }
    if(choices){
        ProjectCommand command{base};
        const auto why=known?CheckNationalProject(base,instance,country_id,id,status,mode,command,row):"native_project_validation_unavailable";
        row["can_start"]=why?json(false):json(true);
        if(why)row["reason"]=why;
        else if(!paired||pairedNationalProject){
            auto args=json{{"action","start_special_project"},{"project_id",id},{"commit",true}};
            if(!key.empty())args["project_key"]=key;
            row["arguments"]=std::move(args);
        }
    }
    Id endId{},endOwner{},endStatus{};
    if(!Read(instance+project::id,endId)||id!=endId||!Read(instance+0x18,endOwner)||endOwner!=country_id||
       Pointer(instance+project::special_project)!=type||!Read(instance+project::status,endStatus)||endStatus!=status)return nullptr;
    return row;
}

namespace collect = sdk::cmd::collect_data_fleet_order_command;
// MIT reference: Yidhar/stellaris-mcp, GalaxyManager::CollectData. The 4.6.2
// engine queue and success boundary provide the delegated empire's receipt.
constexpr Ptr CollectValidate=0xb5def0,CollectExecute=0xb5d5d0,CollectDestroy=0x1caf90;
constexpr Ptr CollectOrderTable=0x2588860,LocateProject=0x92ef70;
constexpr Id CollectOrderToken=0x3030;
static_assert(collect::fleet==0x20&&collect::galactic_object==0x24&&collect::id==0x28&&collect::queue==0x2c);

bool CollectProfile(Ptr base) {
    const auto table=base+collect::kVtableRva;
    return ProjectProfile(base)&&Pointer(table)==base+CollectDestroy&&Pointer(table+0x40)==base+CollectValidate&&
        Pointer(table+0x48)==base+CollectExecute&&Pointer(base+collect::kFactoryRva)==0x000030b928ec8348ULL&&
        Pointer(base+CollectValidate)==0x54894808245c8948ULL&&m56::effects::entry(base,CollectExecute,0x56535508244c8948ULL)&&
        Pointer(base+0xb5d713)==0x00840fc0843850ffULL&&Pointer(base+0xb5d730)==0xeb000009fb80b60fULL&&
        Pointer(base+0xb5d74a)==0xc9840fc0842052ffULL&&Pointer(base+0xb5d766)==0x8b48d88b480852ffULL&&
        Pointer(base+LocateProject)==0x0002c9870f09f983ULL&&Pointer(base+0xe05d26)==0x89000030301841c7ULL;
}

// The native whole-system branch checks more than "requires a fleet".
// B5D713 checks the instance, B5D730 reads the definition's participation
// flag, and B5D74A validates a debris location when there is no definition.
// Exact project selections go through their own native validator.
int SystemCollectCandidate(Ptr base,Ptr instance) noexcept {
    using Valid=bool(*)(Ptr);
    __try {
        const auto check=Pointer(Pointer(instance)+0x38);
        if(!check)return -1;
        if(!reinterpret_cast<Valid>(check)(instance))return 0;
        const auto type=Pointer(instance+project::special_project);
        const auto exists=Pointer(Pointer(type)+8);
        if(!type||!exists)return -1;
        if(reinterpret_cast<Valid>(exists)(type)){
            std::uint8_t flag{};
            return Read(type+0x9fb,flag)?int(flag!=0):-1;
        }
        Id kind{},ref{};
        if(!Read(instance+project::coordinate+8,kind)||!Read(instance+project::coordinate+12,ref))return -1;
        const auto location=reinterpret_cast<Ptr(*)(Id,Id)>(base+LocateProject)(kind,ref);
        const auto valid=Pointer(Pointer(location)+0x20);
        return location&&valid?int(reinterpret_cast<Valid>(valid)(location)):-1;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

std::optional<Id> CollectLocation(Ptr base,Ptr instance) noexcept {
    Id kind{},reference{};
    if(!Read(instance+project::coordinate+8,kind)||!Read(instance+project::coordinate+12,reference))return {};
    // B5D755..B5D7F9 resolves the project coordinate through the tagged
    // native location and uses the coordinate's origin reference.
    __try {
        const auto location=reinterpret_cast<Ptr(*)(Id,Id)>(base+LocateProject)(kind,reference);
        const auto getter=Pointer(Pointer(location)+8);
        if(!location||!getter)return {};
        Id system{};
        const auto coordinate=reinterpret_cast<Ptr(*)(Ptr)>(getter)(location);
        if(!coordinate||!Read(coordinate+CCelestialCoordinate::origin,system))return {};
        return system;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return {}; }
}

struct CollectCommand {
    Ptr base{},object{};
    ~CollectCommand() noexcept {
        __try {
            if(object&&Pointer(object)==base+collect::kVtableRva)
                reinterpret_cast<Ptr(*)(Ptr,unsigned)>(base+CollectDestroy)(object,1);
        } __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    bool Prepare(Id fleet,Id id,Id system,Id mode) noexcept {
        __try {
            object=reinterpret_cast<Ptr(*)()>(base+collect::kFactoryRva)();
            if(!object||Pointer(object)!=base+collect::kVtableRva)return false;
            *reinterpret_cast<Id*>(object+collect::fleet)=fleet;
            *reinterpret_cast<Id*>(object+collect::galactic_object)=system;
            *reinterpret_cast<Id*>(object+collect::id)=id==InvalidId?0:id;
            // B5D63B checks a full native enum. Mode 2 cancels existing
            // orders, 1 appends, 0 retains the game's default insertion.
            *reinterpret_cast<Id*>(object+collect::queue)=mode;
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    int Validate(void* explanation=nullptr) const noexcept {
        __try { return reinterpret_cast<bool(*)(Ptr,void*)>(base+CollectValidate)(object,explanation)?1:0; }
        __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
    }
    bool Run() const noexcept {
        __try { reinterpret_cast<void(*)(Ptr)>(base+CollectExecute)(object); return true; }
        __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
};

struct CollectOrder { Id id{},project{}; bool active{}; };
struct CollectQueue {
    std::vector<CollectOrder> projects;
    std::set<Id> ids;
    std::vector<Id> ordered,tokens;
};

std::optional<CollectQueue> ReadCollectQueue(Ptr base,Ptr fleet){
    const auto empty=Pointer(base+0x3358200),active=Pointer(fleet+0x2c8);
    const auto queue=OpenArray(fleet,0x2d8,0x2e4);
    if(!empty||!active||!queue||queue->count>100||queue->count+(active!=empty)>100)return {};
    CollectQueue result;
    auto add=[&](Ptr object,bool current){
        Id id{},projectId{},token{};
        if(!object||object==empty||!Read(object+CFleetOrder::order_id,id)||id==InvalidId||!result.ids.insert(id).second)return false;
        if(!Read(object+0x18,token))return false;
        result.ordered.push_back(id);
        result.tokens.push_back(token);
        if(Pointer(object)!=base+CollectOrderTable)return token!=CollectOrderToken;
        if(token!=CollectOrderToken||
            !Read(object+CCollectDataFleetOrder::special_project,projectId)||projectId==InvalidId)return false;
        result.projects.push_back({id,projectId,current});
        return true;
    };
    if(active!=empty&&!add(active,true))return {};
    for(Id i=0;i<queue->count;++i)if(!add(Pointer(queue->data+i*sizeof(Ptr)),false))return {};
    const auto after=OpenArray(fleet,0x2d8,0x2e4);
    if(!after||after->count!=queue->count||after->data!=queue->data||Pointer(fleet+0x2c8)!=active)return {};
    return result;
}

Id CollectRef(const json& args,const char* field){
    const auto value=args.find(field);
    return value!=args.end()&&value->is_number_integer()&&*value>=0&&*value<InvalidId?value->get<Id>():InvalidId;
}

using CollectTarget=projects::PairedCollect::Project;
std::optional<std::vector<CollectTarget>> CollectTargets(Ptr base,Ptr actor,Id country,Id id,Id system){
    const auto projects=OpenProjects(actor);
    if(!projects||projects->count>4096)return {};
    std::vector<CollectTarget> targets;
    std::set<Id> seen;
    for(Id n=0;n<projects->count;++n){
        const auto instance=Pointer(projects->data+n*sizeof(Ptr));
        Id candidate{},owner{};
        if(!instance||!Read(instance+project::id,candidate)||candidate==InvalidId||!seen.insert(candidate).second||
            !Read(instance+0x18,owner)||owner!=country)return {};
        if(id!=InvalidId&&candidate!=id)continue;
        ProjectNativeInfo mode;
        Id status{};
        const auto type=Pointer(instance+project::special_project);
        if(!Read(instance+project::status,status))return {};
        if(status>1)continue;
        if(!type||!ReadProjectMode(base,instance,mode))return {};
        // National and species research can have coordinates in the same
        // system. Their completion can never be attributed to this fleet.
        if(!mode.needs_fleet)continue;
        if(system!=InvalidId){
            const int eligible=SystemCollectCandidate(base,instance);
            if(eligible<0)return {};
            if(!eligible)continue;
            const auto location=CollectLocation(base,instance);
            if(!location)return {};
            if(*location!=system)continue;
        }
        CollectTarget target{candidate,InvalidId,instance,type};
        if(!Read(instance+project::coordinate+8,target.locationKind)||
           !Read(instance+project::coordinate+12,target.location)||!Read(instance+project::debris,target.debris))return {};
        targets.push_back(target);
    }
    const auto after=OpenProjects(actor);
    if(!after||after->data!=projects->data||after->count!=projects->count)return {};
    return targets;
}

struct CollectEffect {
    Ptr world{},fleet{},project{},definition{};
    Id countryId{},fleetId{},projectId{},orderId{};
    std::uint64_t sequence{};
};
std::mutex collectEffectsLock;
std::array<CollectEffect,4096> collectEffects{};
std::uint64_t collectEffectIndex{};
std::uint64_t NextCollectEffect() {
    std::lock_guard lock(collectEffectsLock);
    return collectEffectIndex;
}
bool CollectEffectReturned(std::uint64_t first,Ptr world,Id country,Ptr fleet,Id fleetId,const CollectTarget& target) {
    std::lock_guard lock(collectEffectsLock);
    const auto oldest=collectEffectIndex>collectEffects.size()?collectEffectIndex-collectEffects.size():0;
    for(auto n=collectEffectIndex;n>(std::max)(first,oldest);){
        const auto& call=collectEffects[--n%collectEffects.size()];
        if(call.sequence==n&&call.world==world&&call.countryId==country&&call.fleet==fleet&&
           call.fleetId==fleetId&&call.project==target.instance&&call.projectId==target.id&&
           call.definition==target.definition&&call.orderId==target.order)return true;
    }
    return false;
}
// A terminal witness belongs to the particular project instance registered
// by the original operation. No text or native pointer crosses the wire.
struct ProjectTicket {
    std::uint64_t token{};
    Ptr image{},world{},actor{},instance{},definition{};
    Id country{},id{},terminal{};
};
std::array<ProjectTicket,1024> projectTickets{};
std::mutex projectTicketLock;
std::uint64_t projectSequence{};
#ifdef M56_PRODUCTION
constexpr Ptr CollectFinish=0xe06630,ProjectSuccess=0x909e40,ProjectFailure=0x90ace0;
using CollectCall=void(*)(Ptr,Ptr);
CollectCall originalFinish{},originalSuccess{};
Ptr collectHookBase{};
bool collectHooksInstalled{},projectSuccessInstalled{},projectFailureInstalled{};
using FailureCall=void(*)(Ptr,Id);
FailureCall originalFailure{};
thread_local CollectEffect collecting;

// 4.6.2 writes the terminal status before dispatching effects and may
// destroy the object immediately after return. Never dereference it afterwards.
ProjectTicket PendingTerminal(Ptr instance,Ptr actor,Id country,Id state) noexcept {
    Id id{},owner{},raw{};
    if(!actor||!instance||country==InvalidId||!Read(instance+0x18,owner)||owner!=country||
       !Read(instance+project::id,id)||!Read(instance+project::status,raw)||raw!=state)return {};
    const auto world=Pointer(collectHookBase+sdk::glob::g_CurrentGameState);
    const auto type=Pointer(instance+project::special_project);
    std::lock_guard lock(projectTicketLock);
    for(const auto& t:projectTickets){
        if(t.token&&!t.terminal&&t.image==collectHookBase&&t.world==world&&t.actor==actor&&
           t.instance==instance&&t.definition==type&&t.country==country&&t.id==id){
            auto pending=t;
            pending.terminal=state;
            return pending;
        }
    }
    return {};
}
void PublishTerminal(const ProjectTicket& pending) noexcept {
    if(!pending.token||Pointer(pending.image+sdk::glob::g_CurrentGameState)!=pending.world)return;
    std::lock_guard lock(projectTicketLock);
    auto& slot=projectTickets[pending.token%projectTickets.size()];
    if(slot.token==pending.token&&!slot.terminal)slot.terminal=pending.terminal;
}
void OnProjectFailure(Ptr instance,Id country) {
    ProjectTicket pending;
    if(reinterpret_cast<Ptr>(_ReturnAddress())==collectHookBase+0x8e878a)
        pending=PendingTerminal(instance,engine::Resolve(collectHookBase,sdk::db::CCountry,
            sdk::rt::CCountry_id,country),country,4);
    originalFailure(instance,country);
    PublishTerminal(pending);
}
void OnProjectSuccess(Ptr instance,Ptr actor) {
    ProjectTicket pending;
    Id owner{};
    if(reinterpret_cast<Ptr>(_ReturnAddress())==collectHookBase+0x8e6f76&&actor&&
       Read(actor+sdk::rt::CCountry_id,owner))pending=PendingTerminal(instance,actor,owner,2);
    auto call=collecting;
    bool matched=call.world&&reinterpret_cast<Ptr>(_ReturnAddress())==collectHookBase+0xe066e7;
    if(matched){
        Id owner{},id{},actorId{};
        call.definition=Pointer(instance+project::special_project);
        matched=call.definition&&Read(instance+0x18,owner)&&owner==call.countryId&&Read(instance+project::id,id)&&id==call.projectId&&
            Read(actor+sdk::rt::CCountry_id,actorId)&&actorId==owner&&
            engine::Resolve(collectHookBase,sdk::db::CCountry,sdk::rt::CCountry_id,actorId)==actor&&
            engine::Resolve(collectHookBase,sdk::db::CFleet,sdk::rt::CFleet_id,call.fleetId)==call.fleet;
    }
    if(pending.token)empire_reforms::SampleConversion(pending.image,actor,instance,pending.token,false);
    originalSuccess(instance,actor);
    if(pending.token&&Pointer(pending.image+sdk::glob::g_CurrentGameState)==pending.world)
        empire_reforms::SampleConversion(pending.image,actor,instance,pending.token,true);
    PublishTerminal(pending);
    if(!matched||Pointer(collectHookBase+sdk::glob::g_CurrentGameState)!=call.world)return;
    auto receipt=call;
    receipt.project=instance;
    std::lock_guard lock(collectEffectsLock);
    receipt.sequence=collectEffectIndex;
    collectEffects[collectEffectIndex++%collectEffects.size()]=receipt;
}

void OnCollectFinish(Ptr order,Ptr fleet) {
    const auto previous=collecting;
    CollectEffect call;
    Id token{};
    if(Pointer(order)==collectHookBase+CollectOrderTable&&Read(order+0x18,token)&&token==CollectOrderToken&&
        Read(order+CFleetOrder::order_id,call.orderId)&&call.orderId!=InvalidId&&
        Read(order+CCollectDataFleetOrder::special_project,call.projectId)&&call.projectId!=InvalidId&&
        Read(fleet+sdk::rt::CFleet_id,call.fleetId)&&call.fleetId!=InvalidId&&
        Read(fleet+0x448,call.countryId)&&call.countryId!=InvalidId){
        call.world=Pointer(collectHookBase+sdk::glob::g_CurrentGameState);
        call.fleet=fleet;
    }
    collecting=call;
    originalFinish(order,fleet);
    collecting=previous;
}
#endif

json Situations(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id,
    std::uint32_t offset, std::uint32_t limit, bool include_open_events,
    bool projects_only, Id project_id, bool check_choices, bool paired,bool pairedNationalProject,bool pairedFleetProject) {
    const auto manager = country + CCountry::events;
    const auto projects = OpenProjects(country);
    Id missedProjects{},missedAnomalies{},missedSituations{};
    const auto projectAt=[&](Id index,bool choices){
        const auto slot=projects->data+index*sizeof(Ptr),instance=Pointer(slot);
        auto row=ProjectRow(base,country,country_id,instance,choices,paired,pairedNationalProject,pairedFleetProject,ProjectText::Name);
        if(!row.is_object()||Pointer(slot)!=instance){
            ++missedProjects;return json(nullptr);
        }
        return row;
    };
    if(projects_only||project_id!=InvalidId){
        if(!projects)return nullptr;
        if(project_id!=InvalidId){
            const auto exact=FindProject(country,project_id);
            if(!exact)return nullptr;
            json items=json::array();
            if(*exact){
                auto row=ProjectRow(base,country,country_id,*exact,true,paired,pairedNationalProject,pairedFleetProject,ProjectText::Full);
                if(row.is_null())return nullptr;
                items.push_back(std::move(row));
            }
            if(FindProject(country,project_id)!=exact||OpenProjects(country)!=projects)return nullptr;
            return {{"items",std::move(items)},{"project_id",project_id},{"offset",0},{"next_offset",nullptr},
                {"project_found",*exact!=0},{"readback_complete",true},
                {"country_id",country_id},{"special_projects_available",true},{"special_project_count",projects->count}};
        }
        auto result=Page("items",projects->count,offset,limit,[&](Id i){
            return projectAt(i,true);
        });
        if(OpenProjects(country)!=projects)return nullptr;
        result.update({{"country_id",country_id},{"special_projects_available",true},{"special_project_count",projects->count},
            {"unresolved_project_rows",missedProjects},{"readback_complete",!missedProjects}});
        return result;
    }
    // The native situation log is C's own compact roster (AB7301).
    // Paging the global CSituation table leaks unrelated slot spacing.
    const auto situations = OpenArray(manager+0x48,0,CompactArraySize);
    const auto situation_count=situations?situations->count:0u;
    bool situations_readable=situations.has_value();
    const auto anomalies = OpenArray(manager + CCountryEventManager::anomalies, ArrayData, ArraySize);
    const auto events=include_open_events?(paired?event_source::ReadMultiplayer(base,country_id):
        event_source::Read(base,country_id)):std::nullopt;
    if (!situations && !projects && !anomalies && !events) return nullptr;
    std::vector<const event_source::Row*> visible;
    if(events){
        visible.reserve(events->open.size()+events->metadata.size());
        for(const auto* source:{&events->open,&events->metadata}){
            for(const auto& [id,row]:*source){
                if(row.country!=country_id||id!=row.id||!row.primary)return nullptr;
                visible.push_back(&row);
            }
        }
        std::sort(visible.begin(),visible.end(),[](const auto* a,const auto* b){return a->id<b->id;});
    }
    const auto event_count=static_cast<Id>(visible.size());
    const auto project_end = situation_count + (projects ? projects->count : 0);
    const auto scan_end = project_end + (anomalies ? anomalies->count : 0);
    SystemVisibility visibility(base,country,country_id);
    auto result = Page("items", event_count + scan_end, offset, limit, [&](std::uint32_t slot) -> json {
        if(slot<event_count){
            const auto& event=*visible[slot];
            auto row=PlayerEvent(event);
            row["pending_candidate"]=events->open.contains(event.id);
            row["attention_id"]="n-"+std::to_string(country_id)+"-event-"+std::to_string(event.id);
            return row;
        }
        slot -= event_count;
        if (slot >= project_end) {
            ++missedAnomalies;
            Id id{},system{},after{};
            const auto address=anomalies->data+(slot-project_end)*sizeof(id);
            if(!Read(address,id)||id==InvalidId)return nullptr;
            const auto planet = engine::Resolve(base, sdk::db::CPlanet, sdk::rt::CPlanet_id, id);
            const auto anomaly = planet ? Pointer(planet + CPlanet::anomaly) : 0;
            if (!IsRealObject(anomaly)) return nullptr;
            auto key = engine::DefinitionKey(anomaly);
            if(key.empty()||!Read(planet+CPlanet::coordinate+CCelestialCoordinate::origin,system)||system==InvalidId)return nullptr;
            const auto origin=engine::Resolve(base,sdk::db::CGalacticObject,sdk::rt::CGalacticObject_id,system);
            if(!origin||!visibility.Known(system,origin))return nullptr;
            json row={{"kind", "anomaly"}, {"planet_id", id}, {"key", key},
                {"planet_name", engine::PersistentName(base, planet + CPlanet::name)},
                {"planet_name_key", NameKey(planet, CPlanet::name)},
                {"system_id",system}};
            engine::Describe(base,key,row);
            if(!Read(address,after)||after!=id||Pointer(planet+CPlanet::anomaly)!=anomaly||
               !Read(planet+CPlanet::coordinate+CCelestialCoordinate::origin,after)||after!=system)return nullptr;
            --missedAnomalies;
            return row;
        }
        if(slot>=situation_count)return projectAt(slot-situation_count,check_choices);
        Id id{},after{};
        ++missedSituations;
        if(!situations||!Read(situations->data+sizeof(Id)*slot,id))return nullptr;
        auto row=situation_log::Summary(base,country_id,id,check_choices);
        if(!row.is_object()||!Read(situations->data+sizeof(Id)*slot,after)||after!=id)return nullptr;
        --missedSituations;
        return row;
    });
    result["country_id"] = country_id;
    if(situations){
        const auto after=OpenArray(manager+0x48,0,CompactArraySize);
        if(!after||after->data!=situations->data||after->count!=situations->count)return nullptr;
    }
    if(OpenProjects(country)!=projects||OpenArray(manager+CCountryEventManager::anomalies,ArrayData,ArraySize)!=anomalies)return nullptr;
    situations_readable&=!missedSituations;
    result.update({{"unresolved_project_rows",missedProjects},{"unresolved_anomaly_rows",missedAnomalies},
        {"unresolved_situation_rows",missedSituations}});
    result["situations_available"] = situations_readable;
    result["situation_count"]=situations_readable?json(situation_count):json(nullptr);
    result["readback_complete"]=situations_readable&&projects&&anomalies&&!missedProjects&&!missedAnomalies;
    result["special_projects_available"] = projects.has_value();
    result["special_project_count"] = projects ? json(projects->count) : json(nullptr);
    result["anomalies_available"] = anomalies.has_value();
    result["anomaly_count"] = anomalies ? json(anomalies->count) : json(nullptr);
    if (include_open_events) {
        result["open_player_events_available"]=events.has_value();
        result["open_player_event_count"]=events?json(event_count):json(nullptr);
        result["coverage"]="verified_primary_owned_subjects";
        result["unresolved_subject_count"]=events?json(events->unresolvedSubjects):json(nullptr);
        result["unaddressable_options_count"]=events?json(events->unaddressableOptions):json(nullptr);
        if(!events||events->unresolvedSubjects||events->unaddressableOptions)result["readback_complete"]=false;
        result["diplomatic_proposals_available"] = false;
        result["option_resolution_available"] = false;
    }
    return result;
}

} // namespace

std::uint64_t projects::ObserveProject(Ptr image,Ptr world,Ptr actor,Id country,Ptr instance,Id id) noexcept {
    Id owner{},actual{},phase{};
    if(!image||!world||!instance||id==InvalidId||Pointer(image+sdk::glob::g_CurrentGameState)!=world||
       !authority::Actor(image,country,actor)||!Read(instance+0x18,owner)||owner!=country||
       !Read(instance+project::id,actual)||actual!=id||!Read(instance+project::status,phase)||phase>1)return 0;
    const auto type=Pointer(instance+project::special_project);
    std::lock_guard lock(projectTicketLock);
    for(const auto& t:projectTickets)
        if(t.token&&!t.terminal&&t.image==image&&t.world==world&&t.actor==actor&&t.country==country&&
           t.instance==instance&&t.definition==type&&t.id==id)return t.token;
    if(!++projectSequence)++projectSequence;
    projectTickets[projectSequence%projectTickets.size()]={projectSequence,image,world,actor,instance,type,country,id,0};
    return projectSequence;
}

std::optional<Id> projects::TerminalState(Ptr image,Ptr world,Ptr actor,Id country,Ptr instance,Id id,
                                          std::uint64_t ticket) noexcept {
    if(!ticket||!world||Pointer(image+sdk::glob::g_CurrentGameState)!=world||
       !authority::Actor(image,country,actor))return {};
    std::lock_guard lock(projectTicketLock);
    const auto& t=projectTickets[ticket%projectTickets.size()];
    if(t.token==ticket&&t.image==image&&t.world==world&&t.actor==actor&&t.country==country&&
       t.instance==instance&&t.id==id&&(t.terminal==2||t.terminal==4))return t.terminal;
    return {};
}
void projects::ClearProjectObservations() noexcept {
    std::lock_guard lock(projectTicketLock);
    for(auto& t:projectTickets)t={};
}

bool projects::InstallCollectReadback(Ptr base) noexcept {
#ifdef M56_PRODUCTION
    if(!base||(collectHookBase&&base!=collectHookBase))return false;
    collectHookBase=base;
    const auto attach=[&](Ptr at,void* callback,void** original){
        const auto code=reinterpret_cast<void*>(base+at);
        if(MH_CreateHook(code,callback,original)!=MH_OK)return false;
        if(*original&&MH_EnableHook(code)==MH_OK)return true;
        MH_RemoveHook(code);
        return false;
    };
    // A signature mismatch in one observer must not disable the other.
    if(!projectSuccessInstalled&&Pointer(base+ProjectSuccess)==0x74894808245c8948ULL&&
       Pointer(base+0x8e6e40)==0x000001c82484c741ULL&&Pointer(base+0x8e6f71)==0xc0334500022ecae8ULL)
        projectSuccessInstalled=attach(ProjectSuccess,reinterpret_cast<void*>(&OnProjectSuccess),
                                       reinterpret_cast<void**>(&originalSuccess));
    if(!projectFailureInstalled&&Pointer(base+ProjectFailure)==0x57565508245c8948ULL&&
       Pointer(base+0x8e86f7)==0x8b48000001c88b89ULL&&Pointer(base+0x8e8785)==0x57634800022556e8ULL)
        projectFailureInstalled=attach(ProjectFailure,reinterpret_cast<void*>(&OnProjectFailure),
                                       reinterpret_cast<void**>(&originalFailure));
    if(!collectHooksInstalled&&projectSuccessInstalled&&CollectProfile(base)&&
       Pointer(base+CollectOrderTable+0x70)==base+CollectFinish&&Pointer(base+CollectFinish)==0x83485708245c8948ULL&&
       Pointer(base+0xe066e2)==0x5c8b48ffb03759e8ULL)
        collectHooksInstalled=attach(CollectFinish,reinterpret_cast<void*>(&OnCollectFinish),
                                     reinterpret_cast<void**>(&originalFinish));
    return collectHooksInstalled;
#else
    return false;
#endif
}

void projects::RemoveCollectReadback() noexcept {
#ifdef M56_PRODUCTION
    if(collectHooksInstalled)MH_DisableHook(reinterpret_cast<void*>(collectHookBase+CollectFinish));
    if(projectSuccessInstalled)MH_DisableHook(reinterpret_cast<void*>(collectHookBase+ProjectSuccess));
    if(projectFailureInstalled)MH_DisableHook(reinterpret_cast<void*>(collectHookBase+ProjectFailure));
    projectSuccessInstalled=projectFailureInstalled=collectHooksInstalled=false;
#endif
    ClearProjectObservations();
}

bool projects::CollectReadbackProfile(Ptr base) noexcept {
#ifdef M56_PRODUCTION
    return collectHooksInstalled&&collectHookBase==base&&CollectProfile(base);
#else
    return false;
#endif
}

namespace {
bool CollectArgs(const json& args){
    const auto id=CollectRef(args,"project_id"),system=CollectRef(args,"target_system_id");
    return args.value("action","")=="collect_data"&&CollectRef(args,"fleet_id")!=InvalidId&&
        (id==InvalidId)!=(system==InvalidId)&&args.size()==4+args.contains("append_queue")+args.contains("replace_current")&&
        args.contains("commit")&&args.at("commit")==true&&
        (!args.contains("append_queue")||args.at("append_queue").is_boolean())&&
        (!args.contains("replace_current")||args.at("replace_current").is_boolean())&&
        !(args.value("append_queue",false)&&args.value("replace_current",false))&&
        (!args.contains("project_id")||id!=InvalidId)&&(!args.contains("target_system_id")||system!=InvalidId);
}
const char* CaptureCollect(Ptr base,Id country,const json& args,projects::PairedCollect& state){
    const auto fleet=CollectRef(args,"fleet_id"),id=CollectRef(args,"project_id"),system=CollectRef(args,"target_system_id");
    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    const auto object=engine::Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,fleet);
    const auto world=Pointer(base+sdk::glob::g_CurrentGameState);
    if(!world||!object||!authority::Actor(base,country,actor)||!authority::OwnFleet(base,country,fleet))
        return "collect_data_scope_changed";
    if(system!=InvalidId&&!space::RouteSystem(base,country,system,nullptr))return "target_system_not_visible";
    auto targets=CollectTargets(base,actor,country,id,system);
    const auto orders=ReadCollectQueue(base,object);
    if(!targets||!orders)return "collect_data_source_unreadable";
    if(targets->empty())return id==InvalidId?"no_fleet_project_at_system":"active_fleet_project_not_in_bound_country";
    const Id mode=args.value("replace_current",false)?2u:args.value("append_queue",false)?1u:0u;
    if(mode!=2&&orders->ordered.size()>=100)return "native_queue_full";
    state={world,actor,object,NextCollectEffect(),country,fleet};
    state.mode=mode;state.requested=id;state.system=system;
    state.targets=std::move(*targets);
    state.candidateCount=static_cast<Id>(state.targets.size());
    state.precedingOrders=orders->ordered;
    state.precedingTokens=orders->tokens;
    return nullptr;
}
}
#include "system_projects.inc"

bool projects::CapturePairedCollect(Ptr base,Id country,const json& args,PairedCollect& state){
    return CollectReadbackProfile(base)&&CollectArgs(args)&&!CaptureCollect(base,country,args,state);
}

bool projects::PreparePairedCollect(Ptr base,Id country,const json& args,Ptr& prepared,json& canonical,json& result){
    PairedCollect state;
    if(prepared||!CapturePairedCollect(base,country,args,state))return false;
    CollectCommand object{base};
    if(!object.Prepare(state.fleet,state.requested,state.system,state.mode))return false;
    const auto valid=object.Validate();
    result["native_valid"]=valid<0?json(nullptr):json(valid==1);
    if(valid!=1){
        if(valid==0&&engine::semantic_detail::Profile(base)){
            choice_message::Buffer details(base);
            if(object.Validate(&details.data)==0){
                auto why=details.text();
                if(!why.empty())result["native_explanation"]=std::move(why);
            }
        }
        return false;
    }
    canonical=args;
    if(state.mode!=1)canonical.erase("append_queue");
    if(state.mode!=2)canonical.erase("replace_current");
    prepared=std::exchange(object.object,0);
    return true;
}

bool projects::DecodePairedCollect(Ptr base,Id country,Ptr command,json& canonical){
    Id fleet{},system{},projectId{},queue{};
    if(!CollectReadbackProfile(base)||Pointer(command)!=base+collect::kVtableRva||
        !Read(command+collect::fleet,fleet)||!Read(command+collect::galactic_object,system)||
        !Read(command+collect::id,projectId)||!Read(command+collect::queue,queue)||queue>2||
        (system!=InvalidId&&projectId!=0))return false;
    canonical={{"action","collect_data"},{"fleet_id",fleet},{"commit",true}};
    if(system==InvalidId)canonical["project_id"]=projectId;
    else canonical["target_system_id"]=system;
    if(queue==1)canonical["append_queue"]=true;
    if(queue==2)canonical["replace_current"]=true;
    PairedCollect state;
    return CapturePairedCollect(base,country,canonical,state);
}

bool projects::AcceptPairedCollect(Ptr base,PairedCollect& state,json& effect){
    if(state.accepted||Pointer(base+sdk::glob::g_CurrentGameState)!=state.world||
        !authority::Actor(base,state.country,state.actor)||!authority::OwnFleet(base,state.country,state.fleet)||
        engine::Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,state.fleet)!=state.fleetObject)return false;
    const auto after=ReadCollectQueue(base,state.fleetObject);
    if(!after)return false;
    const auto& before=state.precedingOrders;
    if(before.size()!=state.precedingTokens.size())return false;
    if(state.mode==1&&(after->ordered.size()<=before.size()||
        !std::equal(before.begin(),before.end(),after->ordered.begin())||
        !std::equal(state.precedingTokens.begin(),state.precedingTokens.end(),after->tokens.begin())))return false;
    std::set<Id> old(before.begin(),before.end());
    auto orders=json::array(),ids=json::array(),locations=json::array();
    std::vector<PairedCollect::Project> bound;
    std::set<Id> assigned;
    std::size_t kept{};
    for(std::size_t i=0;i<after->ordered.size();++i){
        const auto id=after->ordered[i];
        if(old.contains(id)){
            if(state.mode==2||kept>=before.size()||id!=before[kept]||after->tokens[i]!=state.precedingTokens[kept])return false;
            ++kept;
            continue;
        }
        const auto native=std::ranges::find(after->projects,id,&CollectOrder::id);
        if(native==after->projects.end()||!assigned.insert(native->project).second)return false;
        auto target=std::ranges::find(state.targets,native->project,&PairedCollect::Project::id);
        if(target==state.targets.end()||target->order!=InvalidId)return false;
        auto& row=bound.emplace_back(*target);
        row.order=id;row.activeSeen=native->active;
        orders.push_back(json::array({row.id,id}));
        ids.push_back(id);
        locations.push_back(json::array({row.id,row.locationKind,row.location,row.debris}));
    }
    if(bound.empty()||(state.mode!=2&&kept!=before.size())||
       (state.requested!=InvalidId&&(bound.size()!=1||bound.front().id!=state.requested)))return false;
    auto skipped=json::array();
    for(const auto& target:state.targets)if(!assigned.contains(target.id)&&skipped.size()<100)skipped.push_back(target.id);
    const auto omitted=state.candidateCount-bound.size();
    effect.update({{"fleet_id",state.fleet},{"native_order_ids",std::move(ids)},{"preceding_order_ids",before},
        {"append_queue",state.mode==1},{"replace_current",state.mode==2},{"queue_mode",state.mode},
        {"queue_prefix_preserved",state.mode==1},{"queue_limit_reached",after->ordered.size()==100},
        {"collect_scope",state.system==InvalidId?"project":"system"},{"collect_candidate_count",state.candidateCount},
        {"collect_ordered_count",bound.size()},{"unqueued_project_count",omitted},
        {"unqueued_projects_truncated",skipped.size()<omitted},{"unqueued_project_ids",std::move(skipped)},
        {"collect_data_locations",std::move(locations)},{"collect_data_orders",std::move(orders)},{"native_confirmed",true}});
    if(state.requested!=InvalidId)effect["project_id"]=state.requested;
    if(state.system!=InvalidId)effect["target_system_id"]=state.system;
    state.targets=std::move(bound);
    state.accepted=true;
    return true;
}

// Keep the peer payload bounded at the native 100-order limit. The per-row
// keys are restored for the player's original operation in DescribeCollect.
json projects::FollowPairedCollect(Ptr base,PairedCollect& state){
    if(!state.accepted||state.targets.empty()||Pointer(base+sdk::glob::g_CurrentGameState)!=state.world||
       !authority::Actor(base,state.country,state.actor))return nullptr;
    const auto fleet=engine::Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,state.fleet);
    const bool owned=fleet==state.fleetObject&&authority::OwnFleet(base,state.country,state.fleet);
    const auto orders=owned?ReadCollectQueue(base,fleet):std::optional<CollectQueue>{};
    const auto roster=OpenProjects(state.actor);
    if(!roster||roster->count>4096)return nullptr;
    std::unordered_map<Id,Ptr> index;
    for(Id n=0;n<roster->count;++n){
        const auto instance=Pointer(roster->data+n*sizeof(Ptr));
        Id id{};
        if(!instance||!Read(instance+project::id,id)||!index.emplace(id,instance).second)return nullptr;
    }
    Id pending{},effects{},objectives{};
    auto rows=json::array();
    for(auto& target:state.targets){
        const auto found=index.find(target.id);
        const bool present=found!=index.end()&&found->second==target.instance&&
            Pointer(found->second+project::special_project)==target.definition;
        Id raw=InvalidId,owner{};
        if(present&&(!Read(target.instance+project::status,raw)||!Read(target.instance+0x18,owner)||owner!=state.country))
            return nullptr;
        bool queued{},active{};
        if(orders)for(const auto& order:orders->projects)if(order.id==target.order){
            if(order.project!=target.id)return nullptr;
            queued=true;active=order.active;break;
        }
        pending+=queued;
        target.activeSeen|=active;
        if(!target.effectReturned)target.effectReturned=CollectEffectReturned(state.firstEffect,state.world,state.country,
            state.fleetObject,state.fleet,target);
        effects+=target.effectReturned;
        objectives+=target.effectReturned||raw==2;
        rows.push_back(json::array({target.id,target.order,target.effectReturned,present,
            raw==InvalidId?json(nullptr):json(raw),orders?json(queued):json(nullptr),orders?json(active):json(nullptr)}));
    }
    const auto after=OpenProjects(state.actor);
    if(!after||after->data!=roster->data||after->count!=roster->count)return nullptr;
    const bool dispatchedDone=effects==state.targets.size();
    const bool allDispatched=state.targets.size()==state.candidateCount;
    const bool completed=dispatchedDone&&allDispatched;
    const bool goal=allDispatched&&objectives==state.targets.size();
    // Absence on a single read can coincide with promotion or a status update.
    state.missing=!pending&&(orders||!owned)?state.missing+1:0;
    const auto phase=completed?"completed":pending?"executing":dispatchedDone?"effect_observed":
        state.missing<2?"outcome_unknown":goal?"effect_observed":"interrupted";
    json out={{"country_id",state.country},{"fleet_id",state.fleet},{"collect_observations",std::move(rows)},
        {"orders_present",pending},{"project_objective_met",goal},{"projects_completed",objectives},
        {"native_project_effects_returned",effects},{"collect_dispatched_complete",dispatchedDone},
        {"completion_confirmed",completed},{"collect_data_state",phase}};
    if(state.requested!=InvalidId)out["project_id"]=state.requested;
    if(state.system!=InvalidId)out["target_system_id"]=state.system;
    if(completed)out["completion_basis"]="native_project_success_from_exact_collect_data_order";
    else if(dispatchedDone)out["reason"]="additional_system_projects_not_queued_by_native_command";
    else if(!pending&&state.missing>=2)out["reason"]=goal?"project_effect_observed_without_exact_order_completion":
        "collect_data_orders_no_longer_observed";
    return out;
}

json projects::DescribeCollect(const json& compact){
    if(!compact.is_object()||!compact.contains("collect_observations"))return nullptr;
    auto result=compact;
    auto rows=json::array();
    for(const auto& r:compact.at("collect_observations")){
        if(!r.is_array()||r.size()!=7)return nullptr;
        rows.push_back({{"project_id",r[0]},{"native_order_id",r[1]},{"native_effect_returned",r[2]},
            {"project_present",r[3]},{"project_status_raw",r[4]},{"native_order_present",r[5]},
            {"native_order_active",r[6]}});
    }
    result.erase("collect_observations");
    result["collect_data_targets"]=std::move(rows);
    return result;
}

json projects::CollectWatch::Start(Ptr base,Id countryId,std::uint64_t orderScope,const std::string& operation,
    const json& args,const std::function<bool()>& live){
    auto canonical=args;
    if(canonical.contains("confirm")&&canonical.at("confirm")==true)canonical.erase("confirm");
    const auto fleet=CollectRef(canonical,"fleet_id");
    json reply={{"status","unavailable_action"},{"action","collect_data"},{"country_id",countryId},
        {"fleet_id",fleet},{"submitted",false}};
    auto reject=[&](const char* reason){reply["reason"]=reason;return reply;};
    if(!CollectArgs(canonical)){
        reply["status"]="invalid_request";
        return reject("collect_data_requires_fleet_and_exactly_one_project_or_system");
    }
    if(!CollectProfile(base))return reject("native_collect_data_profile_unavailable");
    if(!orderScope||!live())return reject("collect_data_scope_changed");
    Entry entry{orderScope,operation};
    auto& state=entry.state;
    if(auto reason=CaptureCollect(base,countryId,canonical,state))return reject(reason);
    if(state.requested!=InvalidId)reply["project_id"]=state.requested;
    if(state.system!=InvalidId)reply["target_system_id"]=state.system;
    CollectCommand command{base};
    if(!command.Prepare(fleet,state.requested,state.system,state.mode))return reject("native_collect_data_command_unavailable");
    const auto valid=command.Validate();
    if(!valid){
        if(engine::semantic_detail::Profile(base)){
            choice_message::Buffer details(base);
            if(command.Validate(&details.data)==0){
                auto why=details.text();
                if(!why.empty())reply["native_explanation"]=std::move(why);
            }
        }
        return reject("native_collect_data_rejected");
    }
    if(valid<0)return reject("native_collect_data_check_unavailable");
    const auto before=ReadCollectQueue(base,state.fleetObject);
    if(!live()||Pointer(base+sdk::glob::g_CurrentGameState)!=state.world||!before||
        before->ordered!=state.precedingOrders||before->tokens!=state.precedingTokens||
        !authority::OwnFleet(base,countryId,fleet)||
        engine::Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,fleet)!=state.fleetObject)
        return reject("collect_data_scope_changed");
    reply.update({{"status","outcome_unknown"},{"native_valid",true},{"native_confirmed",false},
        {"completion_confirmed",false},{"append_queue",state.mode==1},{"replace_current",state.mode==2},
        {"submitted",nullptr},{"do_not_retry",true},{"reason","collect_data_order_readback_pending"}});
    // Only the same native execution may supply new IDs. A later identical
    // player order must never fill an unobserved slot in this receipt.
    if(command.Run())reply["submitted"]=true;
    if(!live()||!AcceptPairedCollect(base,state,entry.receipt))return reply;
    reply.update(entry.receipt);
    reply["status"]="ok";reply.erase("reason");
    entry.last=Observe(base,entry);
    if(entry.last.is_object())reply.update(entry.last);
    entries.push_back(std::move(entry));
    return reply;
}

json projects::CollectWatch::Observe(Ptr base,Entry& entry){
    auto compact=FollowPairedCollect(base,entry.state);
    auto result=DescribeCollect(compact);
    if(!result.is_object())return nullptr;
    for(std::size_t i=0;i<entry.state.targets.size();++i){
        const auto& target=entry.state.targets[i];
        auto& row=result["collect_data_targets"][i];
        row["order_active_observed"]=target.activeSeen;
        if(target.debris!=InvalidId)row["debris_id"]=target.debris;
        if(row.at("project_present")==true){
            const auto detail=ProjectRow(base,entry.state.actor,entry.state.country,target.instance,false,false);
            if(detail.is_object())row.update(detail);
        }
    }
    return result;
}

void projects::CollectWatch::Sample(Ptr base,Id countryId,std::uint64_t orderScope,std::string_view date,json& events){
    for(auto it=entries.begin();it!=entries.end();){
        if(it->state.country!=countryId||it->orderScope!=orderScope){++it;continue;}
        auto row=Observe(base,*it);
        if(!row.is_object()){++it;continue;}
        const auto phase=row.value("collect_data_state","");
        const bool ended=phase=="completed"||phase=="effect_observed"||phase=="interrupted";
        if(row!=it->last||ended){
            it->last=row;
            row.update(it->receipt);
            row.update({{"event",ended?"collect_data_order_ended":"collect_data_progress"},
                {"action","collect_data"},{"operation_id",it->operation},{"country_id",countryId},
                {"fleet_id",it->state.fleet},{"game_date",date},{"urgent",ended}});
            events.push_back(std::move(row));
        }
        if(ended)it=entries.erase(it);
        else ++it;
    }
}

nlohmann::json ReadOpenPlayerEventState(const event_source::Page& page,std::uint32_t country_id) {
    // A partial or oversized baseline cannot prove removals. The current
    // player can still page through every verified row with get_events.
    if(page.unresolvedSubjects||page.open.size()+page.metadata.size()>512)return nullptr;
    json by_id=json::object();
    for(const auto* source:{&page.open,&page.metadata}){
        for(const auto& [id,row]:*source){
            if(row.country!=country_id||id!=row.id||!row.primary)return nullptr;
            by_id[std::to_string(id)]=PlayerEvent(row);
        }
    }
    return by_id;
}
nlohmann::json ReadOpenPlayerEventState(std::uintptr_t base,std::uint32_t country_id) {
    const auto page=event_source::Read(base,country_id);
    return page?ReadOpenPlayerEventState(*page,country_id):json(nullptr);
}
nlohmann::json QueryWorld(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id,
    std::string_view method, std::uint32_t offset, std::uint32_t limit,
    bool projects_only, std::uint32_t project_id, bool check_choices, bool paired,bool pairedNationalProject,bool pairedFleetProject) {
    std::uint32_t resolved_id;
    if (!base || !country || country_id == InvalidId || !Read(country + sdk::rt::CCountry_id, resolved_id)
        || resolved_id != country_id) return nullptr;
    limit = std::clamp(limit, 1u, MaxRows);
    if (method == "get_galaxy") return Galaxy(base, country, country_id, offset, limit);
    if (method == "get_expansion") return Expansion(base, country, country_id, offset, limit);
    if (method == "get_situations" || method == "get_events")
        return Situations(base,country,country_id,offset,limit,method=="get_events",projects_only,project_id,check_choices,
            paired,pairedNationalProject,pairedFleetProject);
    return nullptr;
}

json projects::TimedAlert(Ptr image,Ptr actor,Id country,Ptr instance,Id projectId,std::int32_t daysLeft,bool multiplayer){
    if(!instance||daysLeft<=0||!authority::Actor(image,country,actor))return nullptr;
    auto slot=FindProject(actor,projectId);
    if(!slot||*slot!=instance)return nullptr;
    // Detail only. Build the instance's actual localized text, without
    // constructing a command or estimating availability of a paired action.
    auto row=ProjectRow(image,actor,country,instance,false,multiplayer,false,false,ProjectText::Full);
    if(!row.is_object()||row.at("project_id")!=projectId||row.at("project_status_raw")!=0||
       row.at("days_left")!=daysLeft||FindProject(actor,projectId)!=slot||!authority::Actor(image,country,actor))return nullptr;
    json detail={{"project_text_available",row.contains("name")&&row.at("name").is_string()},
                 {"project_description_available",row.contains("description")&&row.at("description").is_string()}};
    for(const auto* key:{"project_mode","research_area","project_upfront_cost","system_id","location_id","location_type",
                         "debris_id","chain_key","event_chain_id","is_uplift","uplift_species_id","convert_to_species_id",
                         "species_source_count"})
        if(row.contains(key)&&!row.at(key).is_null())detail[key]=row.at(key);
    if(detail.at("project_text_available")==true)detail["localized_name"]=std::move(row.at("name"));
    if(detail.at("project_description_available")==true)detail["localized_description"]=std::move(row.at("description"));
    return detail;
}
// 78B588 validates the project in CTechnologyStatus, 78B423 removes its
// queue item. Confirm removal separately from the fate of the project.
std::optional<bool> projects::ResearchQueued(Ptr base,Id c,Id id,Ptr& instance,std::string& key) {
    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,c);
    if(!ProjectProfile(base)||!authority::Actor(base,c,actor))return {};
    if(instance){
        for(unsigned i=0;i<ProjectAreas.size();++i){
            const auto q=ProjectQueue(base,actor,c,id,i);
            if(!q.is_object())return {};
            if(q.value("native_research_queued",false))return true;
        }
        const auto item=FindProject(actor,id);
        if(!item||(*item&&*item!=instance))return {};
        return false;
    }
    const auto found=FindProject(actor,id);
    Id owner{},phase{};
    ProjectNativeInfo mode;
    if(!found||!*found||!Read(*found+0x18,owner)||owner!=c||!Read(*found+project::status,phase)||
       phase!=1||!ReadProjectMode(base,*found,mode)||mode.needs_fleet||mode.area<0)return {};
    const auto q=ProjectQueue(base,actor,c,id,mode.area);
    if(!q.is_object()||!q.value("native_research_queued",false))return {};
    instance=*found;
    key=engine::DefinitionKey(Pointer(instance+project::special_project));
    return key.empty()?std::nullopt:std::optional<bool>(true);
}

bool projects::ResearchProfile(Ptr base) noexcept {return ProjectProfile(base);}

bool projects::CapturePairedResearch(Ptr base,Id countryId,const json& args,PairedResearch& state){
    if(!ProjectProfile(base)||args.value("action","")!="start_special_project"||args.size()!=3||
        !args.contains("commit")||args.at("commit")!=true||!args.contains("project_id")||
        !args.at("project_id").is_number_integer()||args.at("project_id")<0||args.at("project_id")>=InvalidId)return false;
    const auto world=Pointer(base+sdk::glob::g_CurrentGameState);
    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,countryId);
    if(!world||!authority::Actor(base,countryId,actor))return false;
    const auto id=args.at("project_id").get<Id>();
    const auto found=FindProject(actor,id);
    Id nativeOwner{},phase{};
    ProjectNativeInfo mode;
    if(!found||!*found||!Read(*found+0x18,nativeOwner)||nativeOwner!=countryId||
        !Read(*found+project::status,phase)||phase!=0||!ReadProjectMode(base,*found,mode)||mode.needs_fleet)return false;
    const auto type=Pointer(*found+project::special_project);
    const auto upfront=ProjectUpfrontCost(type);
    state={world,actor,*found,countryId,id,engine::DefinitionKey(type),upfront?json{{"unity",std::to_string(*upfront)}}:json(nullptr)};
    state.ticket=ObserveProject(base,world,actor,countryId,*found,id);
    state.definition=type;
    return true;
}

bool projects::DecodePairedResearch(Ptr base,Id countryId,Ptr command,json& canonical){
    Id country{},id{},count{};
    std::uint8_t create{};
    if(!ProjectProfile(base)||Pointer(command)!=base+research_project::kVtableRva||
        !Read(command+research_project::country,country)||country!=countryId||
        !Read(command+research_project::special_project,id)||id==InvalidId||
        !Read(command+0x28,count)||count!=1||!Read(command+0x2c,create)||create)return false;
    canonical={{"action","start_special_project"},{"project_id",id},{"commit",true}};
    PairedResearch state;
    return CapturePairedResearch(base,countryId,canonical,state);
}

bool projects::PreparePairedResearch(Ptr base,Id countryId,const json& args,Ptr& prepared,json& canonical,json& result){
    if(prepared||args.size()!=3+args.contains("project_key"))return false;
    canonical=args;
    canonical.erase("project_key");
    PairedResearch state;
    if(!CapturePairedResearch(base,countryId,canonical,state)||
        (args.contains("project_key")&&(state.key.empty()||args.at("project_key")!=state.key)))return false;
    ProjectNativeInfo mode;
    if(!ReadProjectMode(base,state.instance,mode))return false;
    ProjectCommand command{base};
    if(auto why=CheckNationalProject(base,state.instance,countryId,state.project,0,mode,command,result)){
        result["reason"]=why;
        return false;
    }
    if(Pointer(base+sdk::glob::g_CurrentGameState)!=state.world||FindProject(state.countryObject,state.project)!=state.instance)return false;
    prepared=std::exchange(command.object,0);
    return true;
}

static json ResearchObservation(Ptr base,const projects::PairedResearch& state,bool paired){
    if(!state.world||Pointer(base+sdk::glob::g_CurrentGameState)!=state.world||
        !authority::Actor(base,state.country,state.countryObject))return nullptr;
    if(const auto terminal=projects::TerminalState(base,state.world,state.countryObject,state.country,state.instance,state.project,state.ticket))
        return {{"action","start_special_project"},{"country_id",state.country},
            {"project_id",state.project},{"project_key",state.key},{"project_status_raw",*terminal},
            {"project_state",ProjectState(*terminal)},{"completed",*terminal==2},{"project_present",nullptr},
            {"project_completion_confirmed",*terminal==2},{"failure_confirmed",*terminal==4},
            {"native_project_effects_returned",true},{"completion_basis","native_project_terminal_dispatch"}};
    const auto found=FindProject(state.countryObject,state.project);
    if(!found)return nullptr;
    if(*found!=state.instance||!state.instance||Pointer(*found+project::special_project)!=state.definition)
        return {{"action","start_special_project"},{"country_id",state.country},
        {"project_id",state.project},{"project_key",state.key},
        {"project_present",false},{"project_state","outcome_unknown"},{"completed",false},
        {"reason",*found?"project_instance_changed":"project_removed_without_terminal_status"}};
    auto row=ProjectRow(base,state.countryObject,state.country,*found,false,paired);
    if(!row.is_object()||row.value("key","")!=state.key)return nullptr;
    const auto raw=row.at("project_status_raw").get<Id>();
    json out={{"action","start_special_project"},{"country_id",state.country},
        {"project_id",state.project},{"project_key",state.key},{"project_present",true},
        {"project_state",ProjectState(raw)},{"project_status_raw",raw},{"completed",raw==2}};
    if(raw==2||raw==4)out.update({{"completion_basis","native_project_status"},{"native_project_effects_returned",false},
        {"project_completion_confirmed",raw==2},{"failure_confirmed",raw==4}});
    for(auto key:{"chain_key","event_chain_id","project_queue_index","project_mode","days_left"})
        if(row.contains(key))out[key]=row.at(key);
    if(row.contains("research_area"))out["research_area"]=row.at("research_area");
    if(row.contains("native_research_queued"))out["native_research_queued"]=row.at("native_research_queued");
    if(row.contains("last_progress_raw"))out["last_progress_raw"]=row.at("last_progress_raw");
    if(row.contains("progress_needed_raw"))out["progress_needed_raw"]=row.at("progress_needed_raw");
    if(raw!=2&&raw!=4&&(raw!=1||!row.value("native_research_queued",false))){
        out["project_state"]="outcome_unknown";
        out["reason"]=raw==1?"native_project_queue_not_reobserved":
            raw==0?"project_no_longer_in_progress":"project_terminal_status_unclassified";
    }
    return out;
}

json projects::ReadPairedResearch(Ptr base,const PairedResearch& state){
    return ResearchObservation(base,state,true);
}

json projects::Watch::Start(Ptr base,Id country_id,std::uint64_t order_scope,const std::string& operation,
    const json& args,const std::function<bool()>& live){
    const auto reject=[](const char* reason){return json{{"status","unavailable_action"},{"reason",reason},{"submitted",false}};};
    if(!args.contains("project_id")||!args.at("project_id").is_number_integer()||
       args.at("project_id").get<std::uint64_t>()>=InvalidId||
       (args.contains("project_key")&&(!args.at("project_key").is_string()||args.at("project_key").get_ref<const std::string&>().empty()||
        args.at("project_key").get_ref<const std::string&>().size()>256))||
       args.size()!=3+args.contains("project_key")+args.contains("confirm")){
        auto bad=reject("project_fields_mismatch");bad["status"]="invalid_request";return bad;
    }
    const auto id=args.at("project_id").get<Id>();
    const auto country=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country_id);
    if(!order_scope||!live()||!authority::Actor(base,country_id,country))return reject("project_scope_changed");
    if(!ProjectProfile(base))return reject("project_command_profile_unavailable");
    const auto before=FindProject(country,id);
    if(!before)return reject("project_roster_unavailable");
    if(!*before)return reject("project_not_in_bound_country");
    auto row=ProjectRow(base,country,country_id,*before,false,false);
    if(!row.is_object())return reject("project_details_unavailable");
    row.update({{"status","unavailable_action"},{"submitted",false},{"action","start_special_project"},{"country_id",country_id}});
    const auto key=row.value("key","");
    row["project_key"]=key;
    if(args.contains("project_key")&&args.at("project_key")!=key){row["reason"]="project_key_changed";return row;}
    if(const auto old=std::ranges::find_if(entries,[&](const Entry& e){
        return e.order_scope==order_scope&&e.country==country_id&&e.project==id&&e.instance==*before&&e.key==key;
    });old!=entries.end()){
        row.update({{"status","operation_pending"},{"reason","original_project_operation_pending"},
            {"original_operation_id",old->operation},{"do_not_retry",true}});
        return row;
    }
    ProjectNativeInfo mode;
    if(!ReadProjectMode(base,*before,mode)){row["reason"]="native_project_validation_unavailable";return row;}
    const auto previous=row.at("project_status_raw").get<Id>();
    ProjectCommand command{base};
    if(const auto why=CheckNationalProject(base,*before,country_id,id,previous,mode,command,row)){
        row["can_start"]=false;row["reason"]=why;return row;
    }
    row["can_start"]=true;
    if(!live()||FindProject(country,id)!=before){row["reason"]="project_scope_changed";return row;}
    row["project_before_status_raw"]=previous;
    const auto world=Pointer(base+sdk::glob::g_CurrentGameState);
    const auto upfront=ProjectUpfrontCost(Pointer(*before+project::special_project));
    const auto price=upfront?json{{"unity",std::to_string(*upfront)}}:json::object();
    const auto funds=charge::Read(base,world,country_id);
    if(!live()||FindProject(country,id)!=before)return reject("project_scope_changed");
    auto& saved=entries.emplace_back(Entry{country_id,id,previous,order_scope,*before,operation,key,{}, {}});
    saved.world=world;saved.actor=country;
    saved.definition=Pointer(*before+project::special_project);
    saved.ticket=ObserveProject(base,world,country,country_id,*before,id);
    const bool returned=command.Run();
    row.update({{"status","outcome_unknown"},{"submitted",returned?json(true):json(nullptr)},
                {"native_call_returned",returned},{"reason","project_start_readback_pending"},{"do_not_retry",true}});
    if(!live())return row;
    const auto paid=charge::Compare(funds,charge::Read(base,world,country_id),price);
    row["stockpile_delta_raw"]=paid.at("stockpile_delta_raw");
    row["charge_matches_quote"]=upfront?paid.at("charge_matches_quote"):json(nullptr);
    if(const auto terminal=TerminalState(base,world,country,country_id,*before,id,saved.ticket)){
        row.update({{"status",*terminal==2?"ok":"failed"},{"submitted",true},{"accepted",true},
            {"project_status_raw",*terminal},{"project_state",ProjectState(*terminal)},{"completion_confirmed",*terminal==2},
            {"project_completion_confirmed",*terminal==2},{"failure_confirmed",*terminal==4},
            {"native_project_effects_returned",true},{"completion_basis","native_project_terminal_dispatch"}});
        row.erase("reason");entries.pop_back();return row;
    }
    const auto after=FindProject(country,id);
    if(after!=before||Pointer(*after+project::special_project)!=saved.definition)return row;
    auto observed=ProjectRow(base,country,country_id,*after,false,false);
    if(!observed.is_object()||observed.value("key","")!=key)return row;
    row.update(observed);
    const auto state=observed.at("project_status_raw").get<Id>();
    if(state==1||state==2||state==4){
        if(state==1&&!row.value("native_research_queued",false)){
            row["reason"]="native_project_queue_not_reobserved";
            return row;
        }
        saved.emitted_phase=ProjectState(state);
        saved.last_sample=std::move(observed);
        row.erase("reason");
        row.update({{"status",state==4?"failed":"ok"},{"submitted",true},
                    {"accepted",state!=4},{"native_confirmed",state!=4},{"completion_confirmed",state==2}});
        if(state==2||state==4){
            row.update({{"completion_basis","native_project_status"},{"native_project_effects_returned",false},
                {"project_completion_confirmed",state==2},{"failure_confirmed",state==4}});
            entries.pop_back();
        }
    }
    return row;
}

json projects::Watch::Read(Ptr base,Id country_id,std::uint64_t order_scope,std::string_view operation) const {
    const auto entry=std::ranges::find_if(entries,[&](const Entry& row){
        return row.country==country_id&&row.order_scope==order_scope&&row.operation==operation;
    });
    if(entry==entries.end())return nullptr;
    const auto country=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country_id);
    if(!authority::Actor(base,country_id,country))return nullptr;
    if(country!=entry->actor||Pointer(base+sdk::glob::g_CurrentGameState)!=entry->world)return nullptr;
    return ResearchObservation(base,PairedResearch{entry->world,country,entry->instance,country_id,
        entry->project,entry->key,nullptr,entry->ticket,entry->definition},false);
}

void projects::Watch::Sample(Ptr base,Id country_id,std::uint64_t order_scope,std::string_view date,json& events){
    if(entries.empty())return;
    const auto country=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country_id);
    if(!authority::Actor(base,country_id,country))return;
    std::erase_if(entries,[&](Entry& pending){
        if(pending.country!=country_id||pending.order_scope!=order_scope)return false;
        if(country!=pending.actor||Pointer(base+sdk::glob::g_CurrentGameState)!=pending.world)return false;
        const auto terminal=TerminalState(base,pending.world,country,country_id,pending.instance,pending.project,pending.ticket);
        const auto current=FindProject(country,pending.project);
        if(!terminal&&!current)return false;
        json edge={{"country_id",country_id},{"project_id",pending.project},
            {"operation_id",pending.operation},{"project_key",pending.key},{"action","start_special_project"},
            {"project_before_status_raw",pending.previous_status},{"game_date",date},{"do_not_retry",true}};
        std::string_view phase;
        json observation;
        if(terminal){
            phase=ProjectState(*terminal);
            edge.update({{"project_status_raw",*terminal},{"project_state",phase},{"completion_confirmed",*terminal==2},
                {"project_completion_confirmed",*terminal==2},{"failure_confirmed",*terminal==4},
                {"project_present",current?json(*current==pending.instance):json(nullptr)},
                {"native_project_effects_returned",true},{"completion_basis","native_project_terminal_dispatch"}});
        }else if(*current!=pending.instance||Pointer(*current+project::special_project)!=pending.definition){
            phase="outcome_unknown";
            edge.update({{"project_present",false},{"project_state","outcome_unknown"},
                {"reason",*current?"project_instance_changed":"project_removed_without_terminal_status"}});
        }else{
            observation=ProjectRow(base,country,country_id,*current,false,false);
            if(!observation.is_object()||observation.value("key","")!=pending.key)return false;
            const auto state=observation.at("project_status_raw").get<Id>();
            if(state==0&&pending.emitted_phase.empty())return false;
            phase=ProjectState(state);
            edge.update(observation);
            if(state==2||state==4)edge.update({{"completion_basis","native_project_status"},
                {"native_project_effects_returned",false},{"project_completion_confirmed",state==2},
                {"failure_confirmed",state==4},{"completion_confirmed",state==2}});
            if(state==1&&!observation.value("native_research_queued",false)){
                phase="outcome_unknown";edge["reason"]="native_project_queue_not_reobserved";
            }
            if(state!=1&&state!=2&&state!=4){
                phase="outcome_unknown";
                edge["reason"]=state==0?"project_no_longer_in_progress":"project_terminal_status_unclassified";
            }
        }
        const bool phase_change=pending.emitted_phase!=phase;
        if(!phase_change&&pending.last_sample==observation)return false;
        pending.emitted_phase=phase;
        pending.last_sample=std::move(observation);
        edge["urgent"]=phase_change;
        if(phase=="outcome_unknown")edge["project_state"]="outcome_unknown";
        const auto suffix=phase=="in_progress"?"executing":phase;
        edge["event"]="special_project_"+std::string(suffix);
        edge["status"]=suffix;
        events.push_back(std::move(edge));
        return phase=="completed"||phase=="failed";
    });
}

} // namespace ai_player
