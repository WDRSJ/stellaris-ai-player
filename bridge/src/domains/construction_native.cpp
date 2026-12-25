#include "domains/construction_native.hpp"
#include "domains/district_receipt.hpp"
#include "domains/charge_readback.hpp"

#include "sdk/access.hpp"
#include "sdk/semantics.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <functional>
#include <limits>
#include <map>
#include <unordered_set>

namespace ai_player::construction {
namespace {

using json = nlohmann::json;
using engine::InvalidId;
using engine::Pointer;
using engine::Read;
using engine::Resolve;
namespace ent = sdk::ent;
namespace rt = sdk::rt;
namespace cmd = sdk::cmd::add_buildable_to_queue_command;
constexpr double FixedScale = 100000.0;
constexpr std::uint32_t MaxResourceDefinitions = 65536; // safety bound, never a resource whitelist

struct Array {
    std::uintptr_t data{};
    std::uint32_t count{};
};

std::optional<Array> ReadArray(std::uintptr_t owner, std::ptrdiff_t data_offset, std::ptrdiff_t count_offset,
    std::uint32_t maximum) {
    Array a{};
    if (!owner || !Read(owner + count_offset, a.count) || a.count > maximum) return {};
    if (a.count && (!Read(owner + data_offset, a.data) || !a.data)) return {};
    return a;
}

std::optional<Array> Definitions(std::uintptr_t base, std::uintptr_t db, std::uint32_t maximum) {
    auto a = ReadArray(Pointer(base + db), rt::TGameDatabase_items, rt::TGameDatabase_count, maximum);
    return a && a->count ? a : std::nullopt;
}

std::optional<std::vector<std::uint32_t>> References(std::uintptr_t object, std::ptrdiff_t data_offset,
    std::ptrdiff_t count_offset) {
    auto a = ReadArray(object, data_offset, count_offset, 16384);
    if (!a) return {};
    std::vector<std::uint32_t> refs(a->count);
    if (a->count && !engine::Copy(refs.data(), a->data, refs.size() * sizeof(refs.front()))) return {};
    return refs;
}

std::uintptr_t Definition(const Array& entries, std::string_view key, std::uint32_t& slot) {
    const auto lookup = [&](std::uint32_t i) -> std::uintptr_t {
        if (i >= entries.count) return 0;
        const auto def = Pointer(entries.data + i * sizeof(std::uintptr_t));
        return def && engine::DefinitionKey(def) == key ? def : 0;
    };
    if (const auto def = lookup(slot)) return def;
    for (slot = 0; slot < entries.count; ++slot) {
        if (const auto def = lookup(slot)) return def;
    }
    return 0;
}

// Every building takes a CZone reference. Verify the full reference generation and both
// parent links. This also handles an active specialization zone without selecting a new one.
struct Zone {
    std::uint32_t id{}, district_id{}, slot_id{}, slot_index{}, buildings{};
    std::uintptr_t object{};
    std::string key, district_key;
    int capacity{-1};
    bool operator==(const Zone&)const=default;
};

int MaxBuildings(std::uintptr_t base, const Planet& p, std::uintptr_t z) noexcept {
    using Fn = int (*)(std::uintptr_t, std::uintptr_t, int, std::uintptr_t);
    __try {
        return reinterpret_cast<Fn>(base + sdk::fn::CColony_CalcMaxBuildings)(p.colony, z, 0, p.country);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

std::optional<std::vector<Zone>> Zones(std::uintptr_t base, const Planet& p,
    std::optional<std::uint32_t> wanted = std::nullopt, bool* complete = nullptr,bool measureCapacity=true) {
    const auto live = ActiveZones(base, p, wanted, complete);
    if (!live) return {};
    std::vector<Zone> zones;
    zones.reserve(live->size());
    for (const auto& z : *live) {
        // Labels and native capacity are presentation-only. Snapshot reconciliation
        // uses the same ActiveZones path without calling UI or cost functions.
        zones.push_back({z.id, z.district_id, z.slot_id, z.slot_index, z.buildings, z.object,
            engine::DefinitionKey(Pointer(z.object + ent::CZone::type)),
            engine::DefinitionKey(Pointer(z.district + ent::CDistrict::type)),
            measureCapacity?MaxBuildings(base,p,z.object):-1});
    }
    return zones;
}

std::optional<Zone> GetZone(std::uintptr_t base, const Planet& p, std::uint32_t id) {
    auto zones = Zones(base, p, id);
    if (!zones || zones->empty()) return {};
    return std::move(zones->front());
}

// Read-only stack command. Factory BDE330 sets this 0x30-byte layout. The IsValid path
// BDC3B0 -> BDC7E0 reads the three payload fields without retaining or deleting them.
struct CommandProbe {
    std::uintptr_t vtable{};
    std::uint32_t invalid_id{InvalidId}, reserved1{}, flags{0xffff0000}, reserved2{};
    std::uint64_t reserved3{};
    const Buildable* buildable{};
    std::uint32_t country_id{}, queue_id{};
};
static_assert(sizeof(CommandProbe) == cmd::kSize && offsetof(CommandProbe, buildable) == 0x20);
static_assert(offsetof(CommandProbe, country_id) == cmd::country && offsetof(CommandProbe, queue_id) == cmd::queue);

// Matches the fixed-size resource table and stack allocator in BDC720. The native code
// computes the size from the same resource definition count at 0x3357AD8 -> +0x64.
struct FixedTable {
    struct Storage { std::int64_t* data{}; int capacity{}, size{}; };
    struct Allocator { std::uintptr_t vtable{}; std::int64_t* data{}; int capacity{}; };
    Storage* holder{};
    Storage storage{};
    Allocator* allocator{};
    Allocator stack_allocator{};
    std::vector<std::int64_t> values;

    FixedTable(std::uintptr_t base, std::uint32_t count) : values(count) {
        holder = &storage;
        storage = {values.data(), static_cast<int>(count), static_cast<int>(count)};
        allocator = &stack_allocator;
        stack_allocator = {base + 0x25366A0, values.data(), static_cast<int>(count)};
    }
};
static_assert(offsetof(FixedTable, holder) == 0 && offsetof(FixedTable, storage) == 8);
static_assert(offsetof(FixedTable, allocator) == 0x18 && offsetof(FixedTable, stack_allocator) == 0x20);
static_assert(offsetof(FixedTable::Storage, capacity) == 8 && offsetof(FixedTable::Storage, size) == 12);
static_assert(offsetof(FixedTable::Allocator, data) == 8 && offsetof(FixedTable::Allocator, capacity) == 16);

bool CheckCommand(std::uintptr_t base, const CommandProbe& command, engine::detail::CString* reason,
    bool& valid) noexcept {
    using Fn = bool (*)(const CommandProbe*, engine::detail::CString*);
    const auto fn = Pointer(command.vtable + 8 * sizeof(void*));
    if (fn != base + 0xBDC3B0) return false;
    __try {
        valid = reinterpret_cast<Fn>(fn)(&command, reason);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool Measure(std::uintptr_t base, const CommandProbe& command, FixedTable& out, std::int64_t& needed,
    std::int64_t& speed, const Planet* preview) noexcept {
    using Cost = void (*)(const CommandProbe*, FixedTable*);
    using MeasureValue = std::int64_t* (*)(const Buildable*, std::int64_t*, void*);
    const auto& item = *command.buildable;
    const auto speed_fn = Pointer(item.vtable + sdk::vt::CBuildableBase_CalcProgressionSpeed * sizeof(void*));
    const auto duration_fn = Pointer(item.vtable + sdk::vt::CBuildableBase_CalcProgressionTimeNeeded * sizeof(void*));
    __try {
        // BDC720 sets R8 to a native temporary resource table and R9 to null, then
        // calls buildable slot 9 with RDX=out. Slots 10/11 both return a fixed-point
        // result in the caller's int64 buffer and take an optional tooltip in R8.
        reinterpret_cast<Cost>(base + 0xBDC720)(&command, &out);
        if (!preview) return true;
        reinterpret_cast<MeasureValue>(speed_fn)(&item, &speed, nullptr);
        if (item.vtable == base + sdk::vt::CBuildableDistrict) {
            // 4.6.2: BCD2D0 calls CRandom at BCD30C to seed a temporary scope
            // even when no tooltip is requested. The host alone pages this menu.
            // BCD54A..BCD55B and BCEDBC..BCEDCC both use the same pure duration
            // calculation with the district type and the colony modifier.
            using DistrictTime = std::int64_t* (*)(std::uintptr_t, std::int64_t*, std::uintptr_t, void*);
            if (preview->colony && preview->colony_id == item.colony_id && item.definition &&
                duration_fn == base + 0xBCD2D0 && Pointer(base + 0xBCD54A) == 0x4D00000170C08149ULL &&
                Pointer(base + 0xBCD557) == 0x8FEBC0E8084E8B49ULL &&
                Pointer(base + 0x4CC120) == 0x6C894808245C8948ULL &&
                reinterpret_cast<DistrictTime>(base + 0x4CC120)(item.definition, &needed,
                    preview->colony + rt::CColony_modifier, nullptr) == &needed) return true;
            // Keep the independent native quote if the duration ABI changes.
            needed = -1;
            return true;
        }
        reinterpret_cast<MeasureValue>(duration_fn)(&item, &needed, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

Prepared Evaluate(std::uintptr_t base, const Planet& p, std::uintptr_t definition, const Zone* zone,
    const std::optional<Array>& resources, json* row, bool probe_only = false, std::uint32_t upgrade = InvalidId,
    std::string_view type = {},const json* balances=nullptr,const ZoneSite* slot=nullptr,std::uintptr_t sourceDistrict=0,
    std::uint32_t deposit=InvalidId) {
    const auto vt = base + (upgrade!=InvalidId ? BuildingTable(type) : zone ? sdk::vt::CBuildableBuilding : sdk::vt::CBuildableDistrict);
    Prepared res{"invalid_construction", {}, {vt, definition, p.colony_id, zone ? zone->id : 0,
        zone ? upgrade : 0u, 0}, zone ? zone->id : InvalidId};
    if(deposit!=InvalidId)
        res.value={base+BlockerTable,std::uintptr_t(deposit)|(std::uintptr_t(p.colony_id)<<32),0,0,0,0};
    if(slot){
        res.value={base+ZoneTable,definition,p.colony_id,slot->district,slot->slot,0};
        res.zone_id=slot->slot;
    }
    if(sourceDistrict){
        res.value={base+ReplaceDistrictTable,definition,p.colony_id,0,0,0};
        static_assert(offsetof(Buildable,building_id)==0x18);
        std::memcpy(reinterpret_cast<std::byte*>(&res.value)+0x18,&sourceDistrict,sizeof(sourceDistrict));
    }
    if (zone) res.zone_total = zone->buildings;
    if(upgrade!=InvalidId&&!EditsBuilding(type))return {"invalid_construction","invalid_building_action"};
    if (!p.queue || p.queue_id == InvalidId) {
        res.status = QueueStatus(p);
        res.reason = p.queue_reason.empty() ? "carrier_build_queue_missing" : p.queue_reason;
        return res;
    }
    CommandProbe cmd_probe;
    cmd_probe.vtable = base + cmd::kVtableRva;
    cmd_probe.buildable = &res.value;
    cmd_probe.country_id = p.country_id;
    cmd_probe.queue_id = p.queue_id;
    bool valid = false;
    if (probe_only) {
        // A strict short-circuit probe requires no tooltip or price calculation.
        if (!CheckCommand(base, cmd_probe, nullptr, valid)) res.status = "failed";
        else if (valid) res.status = "valid";
        return res;
    }
    engine::detail::CString native_reason{};
    native_reason.text.capacity = 15;
    bool checked = CheckCommand(base, cmd_probe, &native_reason, valid);
    // The tooltip path accumulates diagnostics. A positive candidate must
    // also pass the native short-circuit check (BDC7E0, R8 = nullptr) used
    // by AI submission. Keep the established execution-time gate unchanged.
    if (checked && valid) checked = CheckCommand(base, cmd_probe, nullptr, valid);
    if (checked && !valid) res.reason = engine::String(reinterpret_cast<std::uintptr_t>(&native_reason.text));
    std::erase_if(res.reason, [](unsigned char c) { return c < 32 || c == 127; });
    if (native_reason.text.capacity > 15) engine::detail::FreeName(base + sdk::fn::CString_Free, &native_reason);
    if (!checked) {
        res.status = "failed";
        res.reason = "Native construction validity check could not be read";
        return res;
    }
    if (valid) res.status = "valid";
    if (!resources) {
        if (!valid && res.reason.empty()) res.reason = "CAddBuildableToQueueCommand::IsValid rejected this candidate";
        return res;
    }

    FixedTable cost(base, resources->count);
    std::int64_t needed{}, speed{};
    const bool measured = Measure(base, cmd_probe, cost, needed, speed, row ? &p : nullptr);
    const auto balance = Pointer(p.country + ent::CCountry::type + 0x18);
    const auto holder = balance ? Pointer(balance + 0x28) : 0;
    const auto stock = holder ? Pointer(holder) : 0;
    bool shortfall = false;
    if (measured && cost.holder == &cost.storage && cost.allocator == &cost.stack_allocator &&
        cost.storage.data == cost.values.data() && cost.storage.size == static_cast<int>(resources->count) &&
        cost.storage.capacity == cost.storage.size) {
        json amounts = json::object(), raw = json::object(), gaps=json::object();
        bool covered=balances&&balances->is_object();
        bool all_keys = true;
        for (std::uint32_t i = 0; i < resources->count; ++i) {
            if (cost.values[i] == 0) continue;
            const auto definition=Pointer(resources->data+i*sizeof(void*));
            std::uint32_t index{};
            if(!definition||!Read(definition+8,index)||index!=i){all_keys=false;continue;}
            const auto key = engine::DefinitionKey(definition);
            if (key.empty() || amounts.contains(key)) all_keys = false;
            else {
                amounts[key] = cost.values[i] / FixedScale;
                raw[key] = std::to_string(cost.values[i]);
            }
            std::int64_t have{};
            if(cost.values[i]<=0)continue;
            if(balances&&balances->contains(key))have=balances->at(key).get<std::int64_t>();
            else{
                covered=false;
                if(key=="physics_research"||key=="society_research"||key=="engineering_research"||
                    !stock||!Read(stock+i*sizeof(have),have))continue;
            }
            if(have<cost.values[i]){
                shortfall=true;
                if(have<0&&cost.values[i]>INT64_MAX+have)covered=false;
                else gaps[key]=std::to_string(cost.values[i]-have);
            }
        }
        if (all_keys) res.cost_raw = std::move(raw);
        if (row) {
            if (all_keys) (*row)["resource_cost"] = std::move(amounts);
            if(all_keys&&covered){
                (*row)["stockpile_shortfall_raw"]=std::move(gaps);
                (*row)["stockpile_covers_quote"]=!shortfall;
            }
            if (needed >= 0 && speed > 0) (*row)["estimated_days"] = std::ceil(double(needed) / double(speed));
            (*row)["work_required"] = needed < 0 ? json(nullptr) : json(needed / FixedScale);
            (*row)["daily_progress"] = speed / FixedScale;
            (*row)["work_required_raw"] = needed < 0 ? json(nullptr) : json(std::to_string(needed));
            (*row)["daily_progress_raw"] = std::to_string(speed);
        }
    }
    if (!valid) {
        if (upgrade==InvalidId&&zone && zone->capacity >= 0 && zone->buildings >= static_cast<unsigned>(zone->capacity)) {
            res.status = "unavailable_slot";
        } else if (shortfall) res.status = "insufficient_resources";
        if (res.reason.empty()) res.reason = "CAddBuildableToQueueCommand::IsValid rejected this candidate";
    }
    return res;
}

std::optional<double> FreeJobs(std::uintptr_t base, std::uintptr_t colony) noexcept {
    // The 4.6.2 free_jobs script trigger (token 47E8, evaluator 1B13A00) resolves a
    // colony and calls F03EC0. This honors job limits and excludes disabled jobs.
    using Fn = const std::int64_t* (*)(std::uintptr_t, std::int64_t*);
    const auto refs = ReadArray(colony, 0x38, ent::CColony::pop_jobs, 16384);
    if (!refs) return {};
    std::int64_t amount{};
    __try {
        if (reinterpret_cast<Fn>(base + 0xF03EC0)(colony, &amount) != &amount || amount < 0) return {};
        return double(amount) / FixedScale;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return {}; }
}

std::optional<std::vector<std::uint32_t>> QueueIds(std::uintptr_t base, const Planet& p, std::string_view& reason) {
    if (!p.queue || p.queue_id == InvalidId) {
        reason = p.queue_reason;
        return {};
    }
    // BDCB3D resolves the queue by full ID, then scans its four-byte item
    // references at +0x20 with count at +0x2C. Planet and ship queues use this same database.
    const auto queue = Resolve(base, sdk::db::CConstructionQueue, rt::CConstructionQueue_id, p.queue_id);
    std::uint32_t owner{}, carrier_queue{};
    if (!queue || queue!=p.queue || !Read(queue + ent::CConstructionQueue::owner, owner) || owner != p.country_id ||
        !p.carrier || !Read(p.carrier + ent::CColonyCarrier::build_queue, carrier_queue) || carrier_queue != p.queue_id) {
        reason = "queue_reference_or_owner_changed";
        return {};
    }
    const auto ids = References(queue, ent::CConstructionQueue::items + rt::CPdxArray_data,
        ent::CConstructionQueue::items + rt::CPdxArray_count);
    if (!ids || std::ranges::find(*ids, InvalidId) != ids->end()) {
        reason = "queue_item_reference_array_unreadable";
        return {};
    }
    if (ids->size() > 1 && std::unordered_set<std::uint32_t>(ids->begin(), ids->end()).size() != ids->size()) {
        reason = "queue_item_reference_duplicate";
        return {};
    }
    return ids;
}

QueueItem ReadItem(std::uintptr_t base, std::uint32_t queue_id, std::uint32_t id) {
    QueueItem item;
    item.item_id = id;
    item.type = "unknown";
    // Queue membership is already known. Preserve it even when a transient or
    // unsupported item has no readable buildable, progress, or definition.
    const auto obj = Resolve(base, sdk::db::CConstructionQueueItem, 8, id);
    std::uint32_t backlink{};
    if (!obj || !Read(obj + ent::CConstructionQueueItem::queue, backlink) || backlink != queue_id) {
        item.readback_reason = obj ? "queue_item_backlink_mismatch" : "queue_item_reference_unresolved";
        return item;
    }
    std::int64_t value{};
    if (Read(obj + ent::CConstructionQueueItem::progress, value)) item.progress = value;
    if (Read(obj + ent::CConstructionQueueItem::progress_needed, value)) item.progress_needed = value;
    if (!Read(obj + ent::CConstructionQueueItem::paying_country, item.paying_country_id) ||
        !item.progress || !item.progress_needed) item.readback_reason = "queue_item_fields_unreadable";

    const auto action = Pointer(obj + ent::CConstructionQueueItem::back);
    const auto vt = action ? Pointer(action) : 0;
    if (!vt) {
        item.readback_reason = "queue_item_buildable_unreadable";
        return item;
    }
    if(vt==base+BlockerTable && BlockerProfile(base)){
        if(!Read(action+8,item.deposit_id)||!Read(action+12,item.colony_id)||
           item.deposit_id==InvalidId||item.colony_id==InvalidId){
            item.readback_reason="blocker_queue_target_unreadable";
            return item;
        }
        item.type=BlockerAction;
        const auto deposit=Resolve(base,sdk::db::CDeposit,rt::CDeposit_id,item.deposit_id);
        if(deposit)item.key=engine::DefinitionKey(Pointer(deposit+ent::CDeposit::type));
        return item;
    }
    const auto editing=BuildingAction(vt-base);
    if(vt==base+ReplaceDistrictTable){
        item.key=engine::DefinitionKey(Pointer(action+8));
        item.previous_district_key=engine::DefinitionKey(Pointer(action+0x18));
        if(item.key.empty()||item.previous_district_key.empty()||!Read(action+0x10,item.colony_id))
            item.readback_reason="district_queue_target_unreadable";
        else item.type="replace_district";
        return item;
    }
    if(vt==base+ZoneTable){
        item.key=engine::DefinitionKey(Pointer(action+8));
        if(item.key.empty()||!Read(action+0x10,item.colony_id)||!Read(action+0x14,item.district_id)||
           !Read(action+0x18,item.zone_id)||item.zone_id==InvalidId||item.district_id==InvalidId)
            item.readback_reason="zone_queue_target_unreadable";
        else item.type="zone";
        return item;
    }
    if(vt==base+0x2584930){
        item.key=engine::DefinitionKey(Pointer(action+8));
        item.type="decision";
        if(item.key.empty())item.readback_reason="decision_definition_unreadable";
        return item;
    }
    if (vt != base + sdk::vt::CBuildableDistrict && vt != base + sdk::vt::CBuildableBuilding && editing.empty()) {
        item.type = "other";
        return item;
    }
    const auto key = engine::DefinitionKey(Pointer(action + 8));
    if (key.empty() || !Read(action + 0x10, item.colony_id)) {
        item.readback_reason = "queue_item_definition_or_colony_unreadable";
        return item;
    }
    if (vt == base + sdk::vt::CBuildableBuilding || !editing.empty()) {
        std::uint32_t replaced{};
        if (!Read(action + 0x14, item.zone_id) || !Read(action + 0x18, replaced)) {
            item.readback_reason = "queue_item_building_target_unreadable";
            return item;
        }
        item.building_id=replaced;
        if(!editing.empty()){
            if(replaced==InvalidId){item.readback_reason="upgrade_target_unreadable";return item;}
            item.type=editing;
        }else item.type = replaced == InvalidId ? "building" : "other";
    } else item.type = "district";
    item.key = key;
    return item;
}

std::optional<std::vector<QueueItem>> QueueItems(std::uintptr_t base, const Planet& p, std::string_view& reason) {
    const auto ids = QueueIds(base, p, reason);
    if (!ids) return {};
    std::vector<QueueItem> items;
    items.reserve(ids->size());
    for (auto id : *ids){
        auto& item=items.emplace_back(ReadItem(base,p.queue_id,id));
        if(item.type=="replace_district"&&item.colony_id==p.colony_id){
            auto src=DistrictByKey(base,p,item.previous_district_key);
            if(src)item.zone_id=src->id;
            else item.readback_reason="previous_district_level_missing";
        }
    }
    if(QueueIds(base,p,reason)!=ids){reason="queue_changed_during_read";return {};}
    return items;
}

constexpr std::uint32_t QueuePreview=6;
json QueueView(const std::optional<std::vector<QueueItem>>& queue,std::uint32_t start=0,std::uint32_t limit=QueuePreview) {
    if (!queue) return nullptr;
    json result = json::array();
    for (std::size_t i=start;i<queue->size()&&i-start<limit;++i) {
        const auto& item=(*queue)[i];
        result.push_back({{"item_id", item.item_id}, {"construction_type", item.type},
            {"position",i},{"queue_item_id",item.item_id},
            {"building_id", item.building_id==InvalidId ? json(nullptr) : json(item.building_id)},
            {"construction_key", item.key.empty() ? json(nullptr) : json(item.key)},
            {"colony_id", item.colony_id == InvalidId ? json(nullptr) : json(item.colony_id)},
            {item.type=="zone"?"zone_slot_id":item.type=="replace_district"?"district_id":"zone_id", item.zone_id == InvalidId ? json(nullptr) : json(item.zone_id)},
            {"paying_country_id", item.paying_country_id == InvalidId ? json(nullptr) : json(item.paying_country_id)},
            {"work_done", item.progress ? json(*item.progress / FixedScale) : json(nullptr)},
            {"work_required", item.progress_needed ? json(*item.progress_needed / FixedScale) : json(nullptr)},
            {"readback_reason", item.readback_reason.empty() ? json(nullptr) : json(item.readback_reason)}});
        if(item.type=="replace_district")result.back()["previous_district_key"]=item.previous_district_key;
        if(item.type=="zone")result.back()["district_id"]=item.district_id;
        if(item.type==BlockerAction)result.back()["deposit_id"]=item.deposit_id;
        if(item.progress)result.back()["progress_raw"]=std::to_string(*item.progress);
        if(item.progress_needed)result.back()["progress_needed_raw"]=std::to_string(*item.progress_needed);
    }
    return result;
}
void DescribeQueue(const Planet& p,const std::optional<std::vector<QueueItem>>& queue,json& result){
    if(result.contains("construction_queue")&&result.at("construction_queue").is_array())
        for(auto& row:result["construction_queue"])row["owner_colony_id"]=p.colony_id;
    result["queue_length"]=queue?json(queue->size()):json(nullptr);
    result["queue_preview_complete"]=queue&&queue->size()<=QueuePreview;
    result["queue_page"]={{"management",true},{"section","queue"},{"colony_id",p.colony_id}};
    if(queue&&queue->size()>QueuePreview)result["queue_next_page"]={{"management",true},{"section","queue"},
        {"colony_id",p.colony_id},{"offset",QueuePreview}};
}

// Count native references separately from occupied positions. An invalid
// reference can represent a transient gap and cannot prove either occupancy
// or capacity. Project only ordinary new builds, never replacements/repairs.
bool DescribeCapacity(const Planet& p,std::uint32_t zone,std::uint32_t slot,int capacity,
                      std::uint32_t referenceCount,const std::optional<BuildingSnapshot>& buildings,
                      const std::optional<std::vector<QueueItem>>& queue,json& row){
    row["building_reference_count"]=referenceCount;
    row["buildings_in_zone"]=nullptr;
    row["max_buildings"]=capacity>=0?json(capacity):json(nullptr);
    row["free_building_slots"]=row["queued_new_buildings"]=row["estimated_free_slots_after_queue"]=nullptr;
    if(!buildings||buildings->slot_id!=slot||buildings->member_order.size()!=referenceCount)return false;
    const auto count=static_cast<std::uint32_t>(buildings->ids.size());
    row["buildings_in_zone"]=count;
    row["empty_references"]=referenceCount-count;
    row["untyped_buildings"]=buildings->untyped_ids.size();
    row["ruined_buildings"]=buildings->ruined.size();
    if(capacity<0)return false;
    row["over_capacity"]=count>static_cast<unsigned>(capacity);
    // Keep the exact count but leave derived capacity unknown across a gap.
    if(referenceCount!=count)return false;
    const auto free=std::max(0,capacity-static_cast<int>(count));
    row["free_building_slots"]=free;
    if(!queue)return true;
    bool slotChanging=false;
    unsigned additions{};
    for(const auto& item:*queue){
        if(item.type=="unknown"||item.type=="other")return true;
        if(item.colony_id!=p.colony_id)continue;
        if((item.type=="zone"&&item.zone_id==slot)||
           (item.type=="replace_district"&&(item.zone_id==InvalidId||item.zone_id==buildings->district_id)))slotChanging=true;
        if(item.type=="building"&&item.zone_id==zone&&item.building_id==InvalidId)++additions;
    }
    row["queued_new_buildings"]=additions;
    row["zone_change_queued"]=slotChanging;
    if(!slotChanging)row["estimated_free_slots_after_queue"]=std::max(0,free-static_cast<int>(additions));
    return true;
}

bool SameConstructionSource(std::uintptr_t base,const Planet& p,const std::optional<std::vector<QueueItem>>& queue){
    const auto again=RevalidateColony(base,p.country_id,p.colony_id,p.owned_slot);
    if(!again.reason.empty()||again.target.colony!=p.colony||again.target.carrier!=p.carrier||
       again.target.queue!=p.queue||again.target.queue_id!=p.queue_id)return false;
    if(!queue)return true;
    std::string_view reason;
    const auto ids=QueueIds(base,p,reason);
    return ids&&std::ranges::equal(*ids,*queue,std::equal_to<>{},std::identity{},&QueueItem::item_id);
}

// Catalog and slot pages already hold a complete colony traversal. Validate
// the selected district/slot chain directly while reading its members. The
// entire collection is checked again on return, once per page.
using BuildingIndex=std::map<std::string,std::vector<std::uint32_t>>;
bool BoundZone(std::uintptr_t base,const Planet& p,const ActiveZone& zone){
    std::uint32_t n{},id{};
    if(!zone.object||!zone.district||
       Resolve(base,sdk::db::CDistrict,rt::CDistrict_id,zone.district_id)!=zone.district||
       Pointer(zone.district+0x18)!=p.colony||
       !Read(zone.district+ent::CDistrict::zone_slots,n)||n>16384||zone.slot_index>=n)return false;
    const auto slots=Pointer(zone.district+0x30);
    const auto slot=Resolve(base,sdk::db::CDistrictZoneSlot,rt::CDistrictZoneSlot_id,zone.slot_id);
    return slot&&slots&&Read(slots+zone.slot_index*4,id)&&id==zone.slot_id&&
        Read(slot+rt::CDistrictZoneSlot_zone,id)&&id==zone.id&&
        Resolve(base,sdk::db::CZone,rt::CZone_id,zone.id)==zone.object&&
        Pointer(zone.object+0x18)==zone.district;
}
std::optional<BuildingSnapshot> SnapshotAt(std::uintptr_t base,const Planet& p,const ActiveZone& zone,
                                          std::string_view key,BuildingIndex* indexed=nullptr){
    if(!BoundZone(base,p,zone))return {};
    // Same four-byte CBuilding references as ECB193..ECB1D7. Membership
    // survives a missing type or a lagging CBuilding reference table.
    auto refs = References(zone.object, ent::CZone::buildings + rt::CPdxArray_data,
        ent::CZone::buildings + rt::CPdxArray_count);
    if (!refs || refs->size() != zone.buildings) return {};
    if (p.ship && std::ranges::find(*refs, InvalidId) != refs->end()) return {};
    BuildingSnapshot result;
    result.district_id=zone.district_id;
    result.slot_id=zone.slot_id;
    result.slot_index=zone.slot_index;
    result.member_order=*refs;
    for (std::size_t index = 0; index < refs->size(); ++index) {
        const auto id = (*refs)[index];
        if (id == InvalidId) continue;
        result.ids.push_back(id);
        const auto building = Resolve(base, sdk::db::CBuilding, rt::CBuilding_id, id);
        const auto current = building ? engine::DefinitionKey(Pointer(building + ent::CBuilding::type))
                                      : std::string{};
        std::uintptr_t parent{};
        if (building && !Read(building + 0x18, parent)) return {};
        std::uint32_t flags{};
        if(building&&Read(building+0x1a8,flags)&&!(flags&0x80000000u))
            (flags&1?result.ruined:result.intact).insert(id);
        if (parent && parent != zone.object) {
            // 4.6.2: a newly constructed CBuilding starts with a non-null
            // null-zone object (89FBAB..89FBB2). ECB0B3..ECB18D uses that
            // same sentinel when CZone resolution fails. Never accept a real
            // foreign parent. Require typed membership, full id and the exact
            // position written by ECB1D7, followed by a stable second read.
            std::uint32_t parent_id{}, position{};
            if (parent != Pointer(base + 0x3357EE8) ||
                !Read(parent + rt::CZone_id, parent_id) || parent_id != InvalidId ||
                current.empty() || !Read(building + ent::CBuilding::position, position) ||
                position != index) return {};
            result.verified_null_zone_member = true;
        }
        if (current.empty()) {
            result.all_typed = false;
            result.untyped_ids.push_back(id);
        } else {
            if(indexed)(*indexed)[current].push_back(id);
            if(current==key)result.matching_ids.push_back(id);
        }
    }
    if(!BoundZone(base,p,zone)||
       References(zone.object,ent::CZone::buildings+rt::CPdxArray_data,
            ent::CZone::buildings+rt::CPdxArray_count)!=refs)return {};
    if(indexed)for(auto& entry:*indexed)std::ranges::sort(entry.second);
    std::ranges::sort(result.ids);
    if (std::ranges::adjacent_find(result.ids) != result.ids.end()) return {};
    std::ranges::sort(result.matching_ids);
    std::ranges::sort(result.untyped_ids);
    return result;
}

std::optional<BuildingSnapshot> SlotMembers(std::uintptr_t base,const Planet& p,const ZoneSite& s){
    if(s.zone==InvalidId)return {};
    return SnapshotAt(base,p,{s.zone,s.district,s.slot,s.index,s.buildings,
        Resolve(base,sdk::db::CZone,rt::CZone_id,s.zone),
        Resolve(base,sdk::db::CDistrict,rt::CDistrict_id,s.district)},"*");
}

#include "construction_catalog.inc"
#include "construction_potential.inc"
#include "construction_zone.inc"
#include "construction_replace.inc"
#include "construction_blocker.inc"
} // namespace

#include "construction_pages.inc"

std::optional<Planet> OwnedPlanet(std::uintptr_t base, std::uint32_t country_id, std::uint32_t planet_id) {
    auto entry = ResolvePlanet(base, country_id, planet_id);
    if (!entry.reason.empty()) return {};
    return std::move(entry.target);
}

json Options(std::uintptr_t base, const Planet& p, std::uint32_t offset, std::uint32_t limit,
    const OptionFilters& filter) {
    if(filter.site_page&&(filter.zone||filter.building||filter.deposit||
       (!filter.type.empty()&&filter.type!="district"&&filter.type!="building")))
        return {{"reason","site_page_requires_unbound_district_or_building_query"}};
    if(filter.type=="replace_district")return DistrictOptions(base,p,offset,limit,filter);
    if(filter.type=="zone")return ZoneOptions(base,p,offset,limit,filter);
    if(filter.type==BlockerAction)return BlockerOptions(base,p,offset,limit,filter);
    const auto districts = Definitions(base, sdk::glob::TGameDatabase_CDistrictTypeDatabase_pInstance, 65536);
    const auto buildings = Definitions(base, sdk::glob::TGameDatabase_CBuildingTypeDatabase_pInstance, 65536);
    const auto resources = Definitions(base, sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance, MaxResourceDefinitions);
    bool slots_complete = true;
    auto zones = filter.type=="district"?std::optional<std::vector<Zone>>{}:Zones(base,p,filter.zone,&slots_complete,false);
    if (zones) std::ranges::sort(*zones, {}, &Zone::id);
    const auto district_count = districts ? districts->count : 0u;
    const auto building_count = buildings ? buildings->count : 0u;
    const std::uint64_t total = district_count + std::uint64_t(building_count) * (zones ? zones->size() : 0);
    std::string_view readback_reason;
    const auto queue = QueueItems(base, p, readback_reason);
    const auto balances=filter.detail?charge::Read(base,Pointer(base+sdk::glob::g_CurrentGameState),p.country_id).balances:json(nullptr);
    const bool edit=EditsBuilding(filter.type);
    const bool repair=filter.type=="repair_building";
    const auto source=filter.building.value_or(InvalidId);
    std::string source_key;
    bool source_queued=false;
    if(edit){
        if(!filter.zone||source==InvalidId||!zones||zones->size()!=1)return {{"reason","building_id_and_zone_id_required"}};
        const auto owned=ReadBuildingSnapshot(base,p,"*",*filter.zone);
        if(!owned||!owned->all_typed||owned->index(source)==InvalidId)return {{"reason","building_not_in_owned_zone"}};
        const auto building=Resolve(base,sdk::db::CBuilding,rt::CBuilding_id,source);
        if(!building||Pointer(building+0x18)!=zones->front().object)return {{"reason","building_parent_unverified"}};
        source_key=engine::DefinitionKey(Pointer(building+ent::CBuilding::type));
        if(filter.type=="replace_building"&&CanDemolish(base,Pointer(building+ent::CBuilding::type),p.colony)!=1)
            return {{"reason","replacement_demolition_not_permitted"}};
        if(source_key.empty())return {{"reason","building_type_unavailable"}};
        if(repair&&!owned->ruined.contains(source))return {{"reason","building_not_ruined"}};
        if(!queue)return {{"reason","queue_items_unavailable"}};
        for(const auto& item:*queue){
            if(item.type=="unknown")return {{"reason","queue_item_unverified"}};
            if(item.building_id==source)source_queued=true;
        }
    }else if(filter.building)return {{"reason","unexpected_building_id"}};
    std::set<OptionFilters::Identity> queued;
    bool queue_known = queue.has_value();
    if (queue) for (const auto& item : *queue) {
        if (item.type == "unknown") queue_known = false;
        if (item.colony_id == p.colony_id) queued.emplace(item.type, item.key, item.zone_id);
    }
    // First definition wins as in Prepare. Order by type, full zone reference, key.
    using Catalog = std::map<std::string, std::uintptr_t>;
    auto catalog = [&](const std::optional<Array>& db, bool wanted) {
        Catalog result;
        if (db && wanted) for (std::uint32_t j=0; j<db->count; ++j) {
            const auto def = Pointer(db->data + j * sizeof(void*));
            if (!def) continue;
            auto key = engine::DefinitionKey(def);
            if (!key.empty() && (filter.key.empty() || key==filter.key)) result.try_emplace(std::move(key), def);
        }
        return result;
    };
    const auto district_menu = catalog(districts, filter.type!="building" && !filter.zone);
    const auto building_menu = catalog(buildings, filter.type!="district");
    const auto combinations = district_menu.size() + building_menu.size() * (zones ? zones->size() : 0);
    limit = std::clamp(limit, 1u, 100u);
    if(filter.site_page||combinations>65536){
        auto sites=ConstructionSites(base,p,filter,zones,slots_complete,queue,queue_known,combinations,offset,limit);
        sites["district_definitions_readable"]=districts.has_value();
        sites["building_definitions_readable"]=buildings.has_value();
        if((filter.type!="building"&&!districts)||(filter.type!="district"&&!buildings))sites["readback_complete"]=false;
        return sites;
    }
    CatalogScan scan(combinations,offset,limit);
    std::uint32_t matches{}, unknown_native{}, unknown_built{},unknown_visibility{};
    std::map<std::uintptr_t,int> potentials;
    json rows = json::array();
    DistrictIndex levels;
    const bool indexed=!district_menu.empty()&&(!scan.sparse||offset<district_menu.size())&&levels.read(base,p);
    std::size_t first{};
    std::map<std::uintptr_t,int> measured;
    const auto visit = [&](const Catalog& menu, const Zone* sourceZone) {
      auto index=first;
      first+=menu.size();
      if(menu.empty()||scan.full(rows.size())||(scan.sparse&&first<=offset))return;
      Zone localZone;
      if(sourceZone)localZone=*sourceZone;
      auto* zone=sourceZone?&localZone:nullptr;
      bool read=false;
      std::optional<BuildingSnapshot> snapshot;
      BuildingIndex matching;
      const auto countBuilt=[&](const std::string& key)->std::optional<std::uint32_t>{
        if(!zone){
            if(!indexed)return {};
            const auto entry=levels.levels.find(key);
            return entry==levels.levels.end()?0u:entry->second.total;
        }
        if(!read){
            read=true;
            snapshot=SnapshotAt(base,p,{zone->id,zone->district_id,zone->slot_id,zone->slot_index,
                zone->buildings,zone->object,Resolve(base,sdk::db::CDistrict,rt::CDistrict_id,zone->district_id)},"*",&matching);
        }
        if(!snapshot||!snapshot->all_typed)return {};
        auto group=matching.find(key);
        return group==matching.end()?0u:static_cast<std::uint32_t>(group->second.size());
      };
      for (const auto& [key, definition] : menu) {
        if(scan.full(rows.size()))break;
        if(!scan.take(index++))continue;
        const std::string type = edit ? filter.type : zone ? "building" : "district";
        if(edit&&((key==source_key)!=repair))continue;
        const auto zone_id = zone ? std::optional(zone->id) : std::nullopt;
        const OptionFilters::Identity id{type, key, zone_id.value_or(InvalidId)};
        const bool reserved = edit?filter.reserved_buildings.contains(source):filter.reserved.contains(id);
        const bool in_queue = edit?source_queued:queued.contains(id);
        if (!filter.include_queued && (reserved || in_queue)) continue;
        if(filter.buildable_only&&edit&&(reserved||in_queue))continue;
        ++scan.checks;
        const auto probe = Evaluate(base,p,definition,zone,{},nullptr,true,source,type);
        if (probe.status=="failed") ++unknown_native;
        if (filter.buildable_only&&probe.status!="valid") continue;
        const char* visibility="native_command";
        if(probe.status!="valid"){
            if(repair)visibility="owned_ruin";
            else if(!edit&&in_queue)visibility="owned_queue";
            else{
                auto [it,fresh]=potentials.try_emplace(definition,-1);
                if(fresh){scan.checks+=3;it->second=DefinitionPotential(base,p,definition,zone!=nullptr);}
                if(it->second<0)++unknown_visibility;
                if(it->second!=1)continue;
                visibility="native_requirements_and_potential";
            }
        }
        std::optional<std::uint32_t> built;
        if (!filter.include_built) {
            built = countBuilt(key);
            if (!built) ++unknown_built;
            if (!built || *built) continue;
        }
        if(!scan.show(matches,rows.size()))continue;
        if (filter.include_built){built=countBuilt(key);if(!built)++unknown_built;}
        json row{{"construction_type", type}, {"construction_key", key},{"visibility_source",visibility},
            {"planet_id", p.planet_id}, {"zone_id", zone ? json(zone->id) : json(nullptr)},
            {"built_count", built ? json(*built) : json(nullptr)}, {"reserved_by_order",reserved},
            {"queued", in_queue || queue_known ? json(in_queue) : json(nullptr)},
            {"district_key", zone && !zone->district_key.empty() ? json(zone->district_key) : json(nullptr)},
            {"zone_key", zone && !zone->key.empty() ? json(zone->key) : json(nullptr)},
            {"resource_cost", nullptr}, {"estimated_days", nullptr}};
        if (zone && filter.detail) {
            row["district_id"] = zone->district_id;
            row["zone_slot_id"] = zone->slot_id;
            row["zone_slot_index"] = zone->slot_index;
            row["building_reference_count"]=zone->buildings;
        }
        if(zone){
            auto [it,fresh]=measured.try_emplace(zone->object,-1);
            if(fresh)it->second=MaxBuildings(base,p,zone->object);
            zone->capacity=it->second;
        }
        scan.checks+=2;
        auto result = Evaluate(base,p,definition,zone,resources,&row,false,source,type,filter.detail?&balances:nullptr);
        row["native_valid"]=!p.queue||result.status=="failed"?json(nullptr):json(result.status=="valid");
        if(edit){
            row["building_id"]=source;row["old_building_key"]=source_key;
            row["building_ruined"]=repair?json(true):json(nullptr);
            if(reserved||in_queue){result.status="unavailable_slot";result.reason="building_already_reserved_or_queued";}
        }
        if (filter.buildable_only && result.status!="valid") { --matches; ++unknown_native; continue; }
        row["can_build"] = result.status == "valid";
        row["status"] = result.status;
        row["reason"] = result.reason.empty() ? json(nullptr) : json(std::move(result.reason));
        if (filter.detail) engine::Describe(base, key, row);
        else {
            const auto name = engine::Localize(base, key);
            row["localized_name"] = name.empty() ? json(nullptr) : json(name);
            row["internal_key"] = key;
            row.erase("work_required");
            row.erase("daily_progress");
            row.erase("work_required_raw");
            row.erase("daily_progress_raw");
        }
        row["effective_cost"] = row["resource_cost"];
        row["cost_scope"] = "native_buildable_order";
        row["cost_complete"] = result.cost_raw.is_object();
        if (filter.detail) row["cost_raw"] = result.cost_raw;
        if (!filter.detail) row.erase("resource_cost");
        const bool checked = p.queue && p.queue_id != InvalidId && result.status != "failed";
        row["availability"] = checked ? row["can_build"] : json(nullptr);
        row["availability_state"] = !checked ? "unknown" : result.status=="valid" ? "available" : "unavailable";
        if (filter.detail) row["requirements"] = {{"native_command_valid", row["native_valid"]},
            {"queue_available", p.queue != 0 && p.queue_id != InvalidId}, {"zone_id", row["zone_id"]}};
        if (result.status != "valid")
            row["unavailable_reason"] = row["reason"].is_null() ? row["status"] : row["reason"];
        if(zone&&filter.detail){
            if(!DescribeCapacity(p,zone->id,zone->slot_id,zone->capacity,zone->buildings,snapshot,queue,row))++unknown_built;
            if(snapshot&&snapshot->all_typed){
                auto group=matching.find(key);
                row["matching_building_ids"]=group==matching.end()?json::array():json(group->second);
            }
        }else if(!zone&&filter.detail){
            if(indexed){
                row["matching_districts"]=json::array();
                if(auto group=levels.levels.find(key);group!=levels.levels.end())
                    for(const auto& [id,level]:group->second.by_id)
                        row["matching_districts"].push_back({{"district_id",id},{"level",level}});
            }
        }
        scan.mark(row);
        rows.push_back(std::move(row));
      }
    };
    visit(district_menu,nullptr);
    if(zones&&!building_menu.empty())for(const auto& z:*zones){
        if(scan.full(rows.size()))break;
        visit(building_menu,&z);
    }
    const auto next = std::uint64_t(offset) + rows.size();
    const auto free_jobs = FreeJobs(base, p.colony);
    auto queue_status = QueueStatus(p);
    if (p.queue && !queue) queue_status = "queue_readback_pending";
    if (queue && std::ranges::any_of(*queue, [](const auto& item) { return !item.readback_reason.empty(); }))
        queue_status = "queue_item_details_partial";
    json result{{"country_id", p.country_id}, {"colony_id", p.colony_id}, {"planet_id", p.planet_id},
        {"carrier_type", p.ship ? "ship" : "planet"}, {"carrier_id", p.carrier_id},
        {"queue_id", p.queue_id != InvalidId ? json(p.queue_id) : json(nullptr)}, {"queue_status", queue_status},
        {"queue_readback_reason", readback_reason.empty() ? json(nullptr) : json(readback_reason)},
        {"queue_unavailable_reason", p.queue_reason.empty() ? json(nullptr) : json(p.queue_reason)},
        {"total_entries", matches}, {"total_count",matches}, {"returned_count",rows.size()}, {"has_more", next < matches},
        {"unfiltered_entries",total}, {"limit",limit}, {"offset", offset}, {"resource_definitions_readable", resources.has_value()},
        {"buildable_only",filter.buildable_only}, {"include_queued",filter.include_queued},
        {"include_built",filter.include_built}, {"detail",filter.detail},
        {"unknown_native_count",unknown_native}, {"unknown_built_count",unknown_built}, {"queue_filter_complete",queue_known},
        {"unknown_visibility_count",unknown_visibility},
        {"readback_complete",!unknown_native && !unknown_built && !unknown_visibility && (filter.include_queued || queue_known)
            && (districts || filter.zone || filter.type=="building")
            && (filter.type=="district" || (buildings && zones && slots_complete))},
        {"district_definitions_readable", districts.has_value()}, {"building_slots_readable",filter.type=="district"?json(nullptr):json(zones&&slots_complete)},
        {"building_definitions_readable", buildings.has_value()},
        {"free_jobs", free_jobs ? json(*free_jobs) : json(nullptr)}, {"construction_queue", QueueView(queue)},
        {"next_offset", next < matches ? json(next) : json(nullptr)}, {"options", std::move(rows)}};
    if(filter.type!="district"&&zones){
        bool complete=false;
        auto latest=Zones(base,p,filter.zone,&complete,false);
        if(latest)std::ranges::sort(*latest,{},&Zone::id);
        if(latest!=zones||complete!=slots_complete)
            return {{"reason","zone_or_capacity_changed_during_read"},{"readback_complete",false}};
    }
    for(const auto& [object,capacity]:measured)if(MaxBuildings(base,p,object)!=capacity)
        return {{"reason","zone_or_capacity_changed_during_read"},{"readback_complete",false}};
    if(!SameConstructionSource(base,p,queue))return {{"reason","construction_scope_or_queue_changed"},{"readback_complete",false}};
    scan.finish(result);
    DescribeQueue(p,queue,result);
    DescribeShipPosition(base, p, result);
    return result;
}

Prepared Prepare(std::uintptr_t base, const Planet& p, std::string_view type, std::string_view key,
    std::optional<std::uint32_t> zone_id, bool, std::uint32_t definition_slot, std::uint32_t upgrade,
    std::uint32_t deposit) {
    if(type==BlockerAction&&deposit!=InvalidId&&!zone_id&&upgrade==InvalidId)
        return PrepareBlocker(base,p,key,deposit);
    if(type=="replace_district"&&zone_id&&upgrade==InvalidId)return PrepareDistrict(base,p,key,*zone_id,definition_slot);
    if(type=="zone"&&zone_id&&upgrade==InvalidId)return PrepareZone(base,p,key,*zone_id,definition_slot);
    const bool district = type == "district";
    if (EditsBuilding(type)!=(upgrade!=InvalidId)||(!district && type != "building" && !EditsBuilding(type)) || key.empty()) return {"invalid_construction", "Unknown construction type or key"};
    if (!p.queue || p.queue_id == InvalidId)
        return {std::string(QueueStatus(p)), p.queue_reason};
    if (district && zone_id) return {"invalid_construction", "A top-level district has no zone_id"};
    auto zone = zone_id ? GetZone(base, p, *zone_id) : std::nullopt;
    if (!district && !zone) return {"unavailable_slot", "Supply the full zone_id of an existing zone on this colony"};
    const auto db = Definitions(base, district ? sdk::glob::TGameDatabase_CDistrictTypeDatabase_pInstance :
        sdk::glob::TGameDatabase_CBuildingTypeDatabase_pInstance, 65536);
    const auto resources = Definitions(base, sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance, MaxResourceDefinitions);
    if (!db) return {"construction_data_unavailable", "construction_definitions_unavailable"};
    const auto def = Definition(*db, key, definition_slot);
    if (!def) return {"invalid_construction", "Construction key absent from the current type database"};
    if(upgrade!=InvalidId){
        const auto built=ReadBuildingSnapshot(base,p,key,*zone_id);
        const auto pending=ReadQueue(base,p);
        if(!built||!built->all_typed||!pending||std::count(built->ids.begin(),built->ids.end(),upgrade)!=1||
           (std::ranges::find(built->matching_ids,upgrade)!=built->matching_ids.end())!=(type=="repair_building")||
           (type=="repair_building"&&!built->ruined.contains(upgrade))||
           std::ranges::any_of(*pending,[&](const auto& item){return item.building_id==upgrade||item.type=="unknown";}))
            return {"invalid_construction","ambiguous_upgrade_or_already_queued"};
        auto building=Resolve(base,sdk::db::CBuilding,rt::CBuilding_id,upgrade);
        if(!building||Pointer(building+0x18)!=zone->object)return {"invalid_construction","building_parent_unverified"};
        if(type=="replace_building"&&CanDemolish(base,Pointer(building+ent::CBuilding::type),p.colony)!=1)
            return {"invalid_construction","replacement_demolition_not_permitted"};
    }
    auto prepared = Evaluate(base, p, def, zone ? &*zone : nullptr, resources, nullptr,false,upgrade,type);
    prepared.definition_slot = definition_slot;
    return prepared;
}

std::optional<bool> ReadBlocker(std::uintptr_t base,const Planet& p,std::uint32_t deposit) {
    if(!p.planet||deposit==InvalidId)return {};
    const auto refs=References(p.planet,0x60,0x6c);
    if(!refs)return {};
    const auto count=std::ranges::count(*refs,deposit);
    if(!count)return false;
    if(count!=1)return {};
    const auto feature=ReadFeature(base,p,deposit);
    return feature?std::optional{feature->blocked}:std::nullopt;
}

nlohmann::json PlanetFeatures(std::uintptr_t base,const Planet& p,std::uint32_t offset,std::uint32_t limit,
                             std::uint32_t deposit,std::uint32_t modifierOffset) {
    if(!p.planet)return {{"available",false},{"reason","planet_features_require_planet_carrier"}};
    const auto refs=References(p.planet,0x60,0x6c);
    if(!refs)return {{"available",false},{"reason","deposit_roster_unreadable"}};
    const bool exact=deposit!=InvalidId;
    if((exact&&offset)||(!exact&&modifierOffset)||modifierOffset>65536)
        return {{"available",false},{"reason","feature_detail_requires_one_deposit"}};
    if(exact&&std::ranges::count(*refs,deposit)!=1)
        return {{"available",false},{"reason","deposit_not_unique_on_owned_planet"}};
    const std::uint32_t modifierLimit=exact?24:6;
    const auto pageEnd=std::min<std::size_t>(refs->size(),std::size_t(offset)+limit);
    std::string_view queueReason;
    const auto queue=QueueItems(base,p,queueReason);
    const bool queueKnown=IdentifiedQueue(queue);
    std::map<std::uint32_t,std::uint32_t> clearing;
    if(queue)for(const auto& item:*queue)
        if(item.type==BlockerAction&&item.colony_id==p.colony_id)clearing.emplace(item.deposit_id,item.item_id);
    auto rows=json::array();
    std::set<std::uint32_t> seen;
    std::uint32_t blockers{},natural{},unreadable{};
    bool modifiersReadable=true;
    for(std::size_t i=0;i<refs->size();++i){
        const auto id=refs->at(i);
        auto feature=ReadFeature(base,p,id);
        if(!feature||!seen.insert(id).second){
            if(exact&&id==deposit)return {{"available",false},{"reason","deposit_identity_unreadable"}};
            ++unreadable;continue;
        }
        ++(feature->blocked?blockers:natural);
        if(exact?id!=deposit:i<offset||i>=pageEnd)continue;
        json row={{"source_offset",i},{"colony_id",p.colony_id},{"deposit_id",id},{"key",feature->key},{"planet_id",p.planet_id},
            {"category",engine::DefinitionKey(feature->category)},{"is_blocker",feature->blocked},
            {"queued",queueKnown||clearing.contains(id)?json(clearing.contains(id)):json(nullptr)}};
        bool more=false;
        bool readable=FeatureModifiers(base,feature->definition,modifierOffset,modifierLimit,row,more);
        std::uintptr_t swap{};
        if(!Read(feature->object+ent::CDeposit::swap_type,swap))readable=false;
        else if(swap){
            auto nextKey=engine::DefinitionKey(swap);
            if(!nextKey.empty()){
                json replacement={{"key",nextKey},{"source","deposit_swap_type"}};
                auto label=engine::Localize(base,nextKey);
                if(!label.empty())replacement["localized_name"]=label;
                readable&=FeatureModifiers(base,swap,modifierOffset,modifierLimit,replacement,more);
                row["replacement"]=std::move(replacement);
            }else readable=false;
        }
        // Both vectors advance by source index, even if one finishes earlier.
        row["modifiers_readable"]=readable;
        row["next_modifier_offset"]=more?json(modifierOffset+modifierLimit):json(nullptr);
        modifiersReadable&=readable;
        if(const auto it=clearing.find(id);it!=clearing.end())row["queue_item_id"]=it->second;
        if(exact)engine::Describe(base,feature->key,row);
        else {
            const auto label=engine::Localize(base,feature->key);
            if(!label.empty())row["localized_name"]=label;
        }
        rows.push_back(std::move(row));
    }
    const auto current=RevalidateColony(base,p.country_id,p.colony_id,p.owned_slot);
    const auto now=References(p.planet,0x60,0x6c);
    if(!current.reason.empty()||current.target.planet!=p.planet||!now||*now!=*refs)
        return {{"available",false},{"reason","deposit_roster_changed"}};
    const bool hasMore=!exact&&pageEnd<refs->size();
    return {{"available",true},{"section","features"},{"country_id",p.country_id},{"planet_id",p.planet_id},
        {"colony_id",p.colony_id},{"raw_scale",static_cast<int>(FixedScale)},{"returned_count",rows.size()},{"rows",std::move(rows)},
        {"total_count",exact?1:refs->size()},{"planet_deposit_count",refs->size()},{"blockers_count",blockers},{"natural_features_count",natural},
        {"offset",offset},{"limit",limit},{"unreadable_deposits",unreadable},{"readback_complete",unreadable==0&&modifiersReadable},
        {"queue_filter_complete",queueKnown},{"has_more",hasMore},{"next_offset",hasMore?json(pageEnd):json(nullptr)}};
}

std::optional<std::vector<std::uint32_t>> ReadQueueIds(std::uintptr_t base, const Planet& p) {
    std::string_view reason;
    return QueueIds(base, p, reason);
}

std::optional<std::vector<QueueItem>> ReadQueue(std::uintptr_t base, const Planet& p) {
    std::string_view reason;
    return QueueItems(base, p, reason);
}

std::optional<BuildingSnapshot> ReadBuildingSnapshot(std::uintptr_t base, const Planet& p,
    std::string_view key, std::uint32_t zone_id) {
    if (key.empty() || zone_id == InvalidId) return {};
    const auto zones = ActiveZones(base, p, zone_id);
    if (!zones || zones->empty()) return {};
    const auto& zone = zones->front();
    if(zones->size()!=1)return {};
    auto result=SnapshotAt(base,p,zone,key);
    if(!result)return {};
    const auto check=ActiveZones(base,p,zone_id);
    if(!check||check->size()!=1||check->front().object!=zone.object||
       check->front().district!=zone.district||check->front().district_id!=zone.district_id||
       check->front().slot_id!=zone.slot_id||check->front().slot_index!=zone.slot_index||
       check->front().buildings!=zone.buildings)return {};
    return result;
}

std::optional<std::uint32_t> BuiltCount(std::uintptr_t base, const Planet& p, std::string_view type,
    std::string_view key, std::optional<std::uint32_t> zone_id) {
    if(type=="zone"&&zone_id){
        auto site=OwnedZoneSlot(base,p,*zone_id);
        if(!site)return {};
        return site->key==key?1u:0u;
    }
    if (type == "district"||type=="replace_district") {
        const auto levels=ReadDistrictLevels(base,p,key);
        if(!levels)return {};
        return levels->total;
    }
    if ((type != "building" && !EditsBuilding(type)) || !zone_id) return {};
    const auto snapshot = ReadBuildingSnapshot(base, p, key, *zone_id);
    if (!snapshot || !snapshot->all_typed) return {};
    return static_cast<std::uint32_t>(snapshot->matching_ids.size());
}

} // namespace ai_player::construction
