#include "domains/economy_research.hpp"
#include "domains/empire_settings.hpp"
#include "domains/status.hpp"
#include "domains/empire_reforms.hpp"
#include "domains/reform_limits.hpp"
#include "domains/world.hpp"
#include "core/p0_effects.hpp"
#include "domains/research_points.hpp"
#include "domains/colony_resolver.hpp"
#include "domains/colony_statistics.hpp"
#include "domains/space.hpp"

#include "sdk/access.hpp"
#include "sdk/semantics.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <map>
#include <mutex>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace ai_player {
namespace {

using Json = nlohmann::json;
namespace country_fields = sdk::ent::CCountry;
namespace colony_fields = sdk::ent::CColony;
namespace planet_fields = sdk::ent::CPlanet;

constexpr std::uint32_t MaxPageSize = 100;
constexpr std::uint32_t MaxResources = 65536; // Match the bounded construction resource reader.
constexpr std::uint32_t MaxResearchCards = 4096;

struct ArrayView {
    std::uintptr_t data = 0;
    std::uint32_t size = 0;

    template<class T>
    bool Read(std::uint32_t index, T& value) const {
        return index < size && engine::Read(data + static_cast<std::uintptr_t>(index) * sizeof(T), value);
    }
};

std::optional<ArrayView> ReadArray(std::uintptr_t address, std::uint32_t maximum) {
    ArrayView view;
    if (!engine::Read(address + sdk::rt::CPdxArray_count, view.size) || view.size > maximum) return {};
    if (!view.size) return view;
    view.data = engine::Pointer(address + sdk::rt::CPdxArray_data);
    return view.data ? std::optional(view) : std::nullopt;
}

struct Page {
    std::uint32_t begin;
    std::uint32_t end;
    std::uint32_t total;

    Json Metadata() const {
        return {{"total_entries", total}, {"offset", begin},
            {"next_offset", end < total ? Json(end) : Json(nullptr)}};
    }
};

Page GetPage(std::uint32_t size, std::uint32_t offset, std::uint32_t limit) {
    return {std::min(size, offset), offset >= size ? size : offset + std::min(size - offset, limit), size};
}

template<class T>
Json Number(std::uintptr_t address) {
    T value{};
    return engine::Read(address, value) ? Json(value) : Json(nullptr);
}

Json Id(std::uintptr_t address) {
    std::uint32_t value = engine::InvalidId;
    return engine::Read(address, value) && value != engine::InvalidId ? Json(value) : Json(nullptr);
}

Json Text(std::string value) {
    return value.empty() ? Json(nullptr) : Json(std::move(value));
}

Json FixedPoint(std::uintptr_t address) {
    std::int64_t value{};
    return address && engine::Read(address, value) ? Json(value / 100000.0) : Json(nullptr);
}

using Amount = std::int64_t;
using Ptr = std::uintptr_t;
constexpr auto ResourceDatabase = sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance;

constexpr Amount ResourceScale=100000;
Json ResourceValue(std::optional<Amount> value) {
    return value ? Json(*value / static_cast<double>(ResourceScale)) : Json(nullptr);
}

std::optional<Amount> ResourceAmount(Ptr table, std::uint32_t index) {
    Amount value{};
    if (table && engine::Read(table + index * sizeof(value), value)) return value;
    return {};
}

// The upstream top-bar tooltip reads this game function with the viewing
// country. Use the authorized actor directly instead of the local dashboard.
bool NativeResourceMaximum(Ptr base, Ptr definition, Ptr country, Amount& maximum) noexcept {
    using GetMaximum = Amount* (*)(Ptr, Amount*, Ptr);
    __try {
        return reinterpret_cast<GetMaximum>(base + sdk::fn::CStrategicResource_GetMaximumForCountry)(
            definition, &maximum, country) == &maximum;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct ResourceTables {
    Ptr base{}, state{}, country{}, database{}, economy{}, income{}, expense{}, net{}, stockpile{}, mirror{};
    std::uint32_t country_id{}, hours{};
    ArrayView definitions;
    bool research_bank{};

    bool Open(Ptr image, Ptr actor, std::uint32_t id) {
        using engine::Pointer;
        base = image;
        country = actor;
        country_id = id;
        state = Pointer(base + sdk::glob::g_CurrentGameState);
        database = Pointer(base + ResourceDatabase);
        if (!state || !database || !engine::Read(state + sdk::rt::CGameState_date_hours, hours) ||
            !engine::Read(database + sdk::rt::TGameDatabase_count, definitions.size) ||
            !definitions.size || definitions.size > MaxResources) return false;
        definitions.data = Pointer(database + sdk::rt::TGameDatabase_items);
        if (!definitions.data) return false;

        economy = Pointer(country + country_fields::type + 0x18);
        if (economy) {
            const auto holder = Pointer(economy + 0x28);
            std::uint32_t count{};
            if (holder && engine::Read(holder + 12, count) && count == definitions.size)
                stockpile = Pointer(holder);
            if (!stockpile) mirror = Pointer(economy + 0x30);
            const auto vt = Pointer(economy);
            research_bank = vt && Pointer(vt + 0x98) == base + 0x8E27A0 && Pointer(vt + 0xa0) == base + 0x8E2840 &&
                Pointer(economy + 0x10) == country && Pointer(country + country_fields::tech_status + 0x10) == country;
        }
        income = Pointer(country + country_fields::budget + 0x2d8);
        expense = Pointer(country + country_fields::budget + 0x2f8);
        net = Pointer(country + country_fields::budget + 0x318);
        return stockpile || mirror || income || expense || net;
    }

    bool StillCurrent() const {
        using engine::Pointer;
        std::uint32_t current_hours{}, count{};
        return Pointer(base + sdk::glob::g_CurrentGameState) == state &&
            engine::Read(state + sdk::rt::CGameState_date_hours, current_hours) && current_hours == hours &&
            engine::Resolve(base, sdk::db::CCountry, sdk::rt::CCountry_id, country_id) == country &&
            Pointer(base + ResourceDatabase) == database &&
            Pointer(database + sdk::rt::TGameDatabase_items) == definitions.data &&
            engine::Read(database + sdk::rt::TGameDatabase_count, count) && count == definitions.size &&
            Pointer(country + country_fields::type + 0x18) == economy;
    }

    Json Row(std::uint32_t index, std::optional<Amount> monthly_net, bool include_maximum) const {
        Ptr definition{};
        std::uint32_t resource_index{};
        if (!definitions.Read(index, definition) || !definition ||
            !engine::Read(definition + 8, resource_index) || resource_index != index) return nullptr;
        auto key = engine::DefinitionKey(definition);
        if (key.empty()) return nullptr;
        const bool bank = key == "society_research" || key == "physics_research" || key == "engineering_research";
        auto amount = bank ? std::nullopt : ResourceAmount(stockpile ? stockpile : mirror, index);
        const char* source = amount ? (stockpile ? "native_balance" : "economy_mirror") : "unverified";
        if (bank && research_bank) {
            for (unsigned area = 0; area < 3; ++area) {
                if (engine::Pointer(database + 0xc0 + area * sizeof(Ptr)) != definition) continue;
                amount = research_points::bank(country + country_fields::tech_status, area);
                if (amount) source = "stored_techpoints";
                break;
            }
        }

        Json row{{"resource_key", std::move(key)}, {"stockpile", ResourceValue(amount)},
            {"stockpile_raw", amount && (bank || stockpile) ? Json(std::to_string(*amount)) : Json(nullptr)},
            {"stockpile_source", source},
            {"monthly_income", ResourceValue(ResourceAmount(income, index))},
            {"monthly_expense", ResourceValue(ResourceAmount(expense, index))},
            {"monthly_net", ResourceValue(monthly_net)}};
        if (include_maximum) row.update(ResourceStorage(base,country,definition,amount));
        return row;
    }
};

Json Economy(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id,
    std::uint32_t offset, std::uint32_t limit, bool include_capacity) {
    ResourceTables tables;
    if (!tables.Open(base, country, country_id)) return nullptr;
    const auto page = GetPage(tables.definitions.size, offset, limit);
    Json rows = Json::array();
    for (auto index = page.begin; index < page.end; ++index) {
        auto row = tables.Row(index, ResourceAmount(tables.net, index), include_capacity);
        if (row.is_object()) rows.push_back(std::move(row));
    }
    auto result = Json{{"country_id", country_id}, {"game_hours", tables.hours},
        {"population", Number<std::int32_t>(country + country_fields::num_pops)},
        {"empire_size", Number<std::int32_t>(country + country_fields::empire_size)},
        {"owned_colony_count", Number<std::uint32_t>(country + country_fields::owned_planets + sdk::rt::CPdxArray_count)},
        {"starbase_capacity", {{"used", FixedPoint(country + country_fields::starbase_capacity_used)},
                              {"capacity", FixedPoint(country + country_fields::starbase_capacity)}}},
        {"naval_capacity_used", FixedPoint(country + country_fields::used_naval_capacity)},
        {"naval_capacity",ReadNavalCapacity(base,country,country_id)},
        {"raw_scale", ResourceScale}, {"resource_rows_complete", rows.size() == page.end - page.begin},
        {"resources", std::move(rows)}, {"page", page.Metadata()}};
    if (!tables.StillCurrent()) return nullptr;
    return result;
}


Json Planets(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id,
    std::uint32_t offset, std::uint32_t limit, std::uint32_t planet = engine::InvalidId,
    std::uint32_t colony_id = engine::InvalidId) {
    auto colonies = construction::OwnedColonies(base, country_id);
    const bool exact = planet != engine::InvalidId || colony_id != engine::InvalidId;
    bool complete = colonies.readable;
    if (exact) {
        // Resolve against the whole owned roster, including carrier aliases. Never
        // use a client-supplied id to dereference an unowned planet or ship.
        if (offset || (planet != engine::InvalidId && colony_id != engine::InvalidId)) return nullptr;
        std::erase_if(colonies.entries, [&](const auto& entry) {
            if (!entry.reason.empty()) { complete = false; return true; }
            const auto& t = entry.target;
            return planet != engine::InvalidId ? t.planet_id != planet : t.colony_id != colony_id;
        });
        if (colonies.entries.size() > 1) { complete = false; colonies.entries.clear(); }
    }
    std::uint32_t capital_id = engine::InvalidId;
    const bool capital_known = engine::Read(country + country_fields::capital, capital_id);
    const auto page = GetPage(static_cast<std::uint32_t>(colonies.entries.size()), offset, limit);
    Json rows = Json::array();
    Json diagnostics = Json::array();
    if (!colonies.readable) diagnostics.push_back({{"reason", colonies.reason}, {"planet_id", nullptr}});
    for (auto index = page.begin; index < page.end; ++index) {
        const auto& entry = colonies.entries[index];
        const auto& p = entry.target;
        if (!entry.reason.empty()) {
            diagnostics.push_back({{"colony_slot", index}, {"reason", entry.reason},
                {"colony_id", p.colony_id == engine::InvalidId ? Json(nullptr) : Json(p.colony_id)},
                {"planet_id", p.carrier_id == engine::InvalidId ? Json(nullptr) : Json(p.carrier_id)},
                {"carrier_tag", p.carrier_type == 0xff ? Json(nullptr) : Json(p.carrier_type)}});
            continue;
        }
        const auto colony = p.colony;
        const auto name = p.planet ? p.planet + planet_fields::name : p.ship + sdk::ent::CShip::name;
        std::uint32_t governor = engine::InvalidId;
        const bool has_governor = engine::Read(colony + colony_fields::governor, governor)
            && engine::Resolve(base, sdk::db::CLeader, sdk::rt::CLeader_id, governor);
        rows.push_back({{"planet_id", p.planet_id}, {"colony_id", p.colony_id},
            {"carrier_type", p.ship ? "ship" : "planet"}, {"carrier_id", p.carrier_id},
            {"name", Text(engine::PersistentName(base, name))},
            {"system_id", p.planet ? Id(p.planet + planet_fields::coordinate + sdk::ent::CCelestialCoordinate::origin) : Json(nullptr)},
            {"planet_class", Text(engine::DefinitionKey(engine::Pointer(p.carrier + sdk::ent::CColonyCarrier::planet_class)))},
            {"size", Number<std::int32_t>(p.carrier + sdk::ent::CColonyCarrier::planet_size)},
            {"capital", capital_known ? Json(capital_id == p.colony_id) : Json(nullptr)},
            {"governor_id", has_governor ? Json(governor) : Json(nullptr)},
            {"designation", Text(engine::DefinitionKey(engine::Pointer(colony + colony_fields::final_designation)))},
            {"construction_queue_id", p.queue ? Json(p.queue_id) : Json(nullptr)},
            {"free_housing", FixedPoint(colony + colony_fields::free_housing)},
            {"free_amenities", FixedPoint(colony + colony_fields::free_amenities)},
            {"stability", FixedPoint(colony + colony_fields::stability)},
            {"crime", FixedPoint(colony + colony_fields::crime)},
            {"unemployed", Number<std::uint32_t>(colony + colony_fields::unemploy_pop)}});
        auto& row = rows.back();
        if (p.ship) {
            const auto position = space::ReadShipPosition(base, p.ship);
            row["ship_id"] = p.carrier_id;
            row["fleet_id"] = position.fleet_id == engine::InvalidId ? Json(nullptr) : Json(position.fleet_id);
            row["system_id"] = position.system_id == engine::InvalidId ? Json(nullptr) : Json(position.system_id);
            row["in_ftl"] = position.readable ? Json(position.in_ftl) : Json(nullptr);
            row["is_moving"] = position.readable ? Json(position.is_moving) : Json(nullptr);
            row["spatial_readback"] = position.readable && !position.in_ftl ? "available" : "awaiting_spatial_readback";
        }
        colony_statistics::Describe(base,p,exact,row);
        if (row["planet_class"].is_string()) {
            auto info = Json::object();
            engine::Describe(base, row.at("planet_class").get_ref<const std::string&>(), info);
            row["planet_class_details"] = std::move(info);
        }
    }
    Json result = {{"country_id", country_id}, {"planets", std::move(rows)}, {"page", page.Metadata()},
        {"colonies_readable", colonies.readable}, {"target_diagnostics", std::move(diagnostics)}};
    if (exact) {
        const bool found = !result.at("planets").empty();
        result["exact_filter"] = planet != engine::InvalidId ? Json{{"planet_id",planet}} : Json{{"colony_id",colony_id}};
        result["match_count"] = found || complete ? Json(found ? 1 : 0) : Json(nullptr);
        result["owned_colony_found"] = found || complete ? Json(found) : Json(nullptr);
        result["roster_readback_complete"] = found || complete;
        result["readback_complete"] = found ? result.at("planets").front().at("species_population_complete")==true : complete;
        result["count_scope"] = "owned_colonies_matching_selector";
        result["next_offset"] = nullptr;
        if (!found) result["reason"] = complete ? "not_in_owned_roster" : "owned_roster_incomplete";
    }
    return result;
}

Json ReadSpecies(std::uintptr_t base, std::uint32_t id) {
    namespace fields = sdk::ent::CSpecies;
    const auto species = engine::Resolve(base, sdk::db::CSpecies, sdk::rt::CSpecies_id, id);
    if (!species) return nullptr;
    return {{"species_id", id}, {"base_species_id", Id(species + fields::base_ref)},
        {"name", Text(engine::PersistentName(base, species + fields::name))},
        {"class_key", Text(engine::DefinitionKey(engine::Pointer(species + fields::class_)))},
        {"portrait", Text(engine::String(species + fields::portrait))}};
}

Json Species(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id,
    std::uint32_t offset, std::uint32_t limit) {
    const auto templates = ReadArray(country + country_fields::species_templates_ref, sdk::rt::TPdxRef_index_mask + 1);
    std::uint32_t founder_id = engine::InvalidId;
    if (!templates || !engine::Read(country + country_fields::founder_species_ref, founder_id)) return nullptr;

    const auto page = GetPage(templates->size, offset, limit);
    Json rows = Json::array();
    for (auto index = page.begin; index < page.end; ++index) {
        std::uint32_t id{};
        if (!templates->Read(index, id)) return nullptr;
        if (id == founder_id) continue;
        auto species = ReadSpecies(base, id);
        if (!species.is_null()) rows.push_back(std::move(species));
    }
    return {{"country_id", country_id}, {"founder_species", ReadSpecies(base, founder_id)},
        {"templates", std::move(rows)}, {"page", page.Metadata()}};
}

#include "species_modification_read.inc"
#include "species_modification_native.inc"
#include "species_modification_project.inc"
#include "species_modification_write.inc"

// The game's tech queue cost reader calls this at 0x8F8EDB with the current country,
// a technology pointer and a null tooltip buffer. No temporary queue item is required.
bool CardCost(std::uintptr_t base, std::uintptr_t tech, std::uintptr_t country, std::int64_t& amount) noexcept {
    using Cost = std::int64_t* (*)(std::uintptr_t, std::int64_t*, std::uintptr_t, void*);
    std::uint64_t prefix{};
    if (!engine::Read(base + 0x85C700, prefix) || prefix != 0x83485708245c8948ULL) return false;
    __try {
        return reinterpret_cast<Cost>(base + 0x85C700)(tech, &amount, country, nullptr) == &amount;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

// These read-only predicates distinguish unmet conditions from an occupied area.
int Predicate(std::uintptr_t address, std::uintptr_t first, std::uintptr_t second, std::uint64_t prefix) noexcept {
    using Check = bool (*)(std::uintptr_t, std::uintptr_t, void*);
    std::uint64_t found{};
    if (!engine::Read(address, found) || found != prefix) return -1;
    __try {
        return reinterpret_cast<Check>(address)(first, second, nullptr) ? 1 : 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

int TechnologyArea(std::uintptr_t base, std::uintptr_t country, std::uintptr_t technology) noexcept {
    using GetArea = std::uint8_t (*)(std::uintptr_t,std::uintptr_t);
    std::uint64_t prefix{};
    if (!engine::Read(base+0x85B820,prefix) || prefix!=0x74894808245c8948ULL) return -1;
    __try { return reinterpret_cast<GetArea>(base+0x85B820)(technology,country); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

int MatchingArea(std::uintptr_t base,std::uintptr_t country,std::uintptr_t technology,std::uint32_t area) noexcept {
    const auto which=TechnologyArea(base,country,technology);
    return which<0||which>2?-1:which==static_cast<int>(area)?1:0;
}
void DescribeTechnologyLevel(std::uintptr_t status,std::uintptr_t technology,Json& row){
    const auto level=ReadTechnologyLevel(status,technology);
    row["completed_level"]=level?Json(level->level):Json(nullptr);
    row["max_level"]=level&&level->maximum>=0?Json(level->maximum):Json(nullptr);
    row["unlimited_levels"]=level?Json(level->maximum<0):Json(nullptr);
}
Json Technology(std::uintptr_t base, std::uintptr_t country, std::uintptr_t technology, bool active,
    std::uint32_t area, bool busy) {
    auto key = engine::DefinitionKey(technology);
    if (key.empty()) return nullptr;

    // TechManager::ExtractTechTier and ExtractTechCost describe the card's base values.
    std::uint64_t raw_cost{};
    const auto cost = engine::Read(technology + 0xa0, raw_cost) ? Json(raw_cost / 50000.0) : Json(nullptr);
    Json row{{"key", key}, {"tier", Number<std::uint32_t>(technology + 0x98)}, {"base_cost", cost}};
    engine::Describe(base, key, row);
    const auto status=country+country_fields::tech_status;
    DescribeTechnologyLevel(status,technology,row);
    if (active) {
        row["research_state"] = "in_progress";
    } else {
        const auto met = Predicate(base + 0x85EC40, technology, country, 0x57565510245c8948ULL);
        const auto valid = Predicate(base + 0x8FF0C0, country + country_fields::tech_status,
            technology, 0x6c894808245c8948ULL);
        const int matching = MatchingArea(base,country,technology,area);
        const auto capped = ResearchLevelCapReached(country + country_fields::tech_status, technology);
        const auto why = ResearchBlocker(valid,met,matching,busy,capped.value_or(false));
        const bool unknown = why=="native_validation_unavailable";
        row["requirements"] = {{"native_prerequisites_met",met<0 ? Json(nullptr) : Json(met==1)},
            {"in_candidate_pool",true},{"level_cap_reached",capped ? Json(*capped) : Json(nullptr)},
            {"native_area_matches",matching<0 ? Json(nullptr) : Json(matching==1)},
            {"native_queue_valid",valid<0 ? Json(nullptr) : Json(valid==1)},{"slot_busy",busy}};
        row["availability"] = unknown ? Json(nullptr) : Json(why.empty());
        row["availability_state"] = unknown ? "unknown" : why.empty() ? "available" : "unavailable";
        if (!why.empty()) row["unavailable_reason"] = why;
        std::int64_t amount{};
        const auto saved=research_points::Saved(status,technology);
        row["saved_raw"]=saved?Json(*saved):Json(nullptr);
        if (CardCost(base, technology, country, amount)&&amount>=0) {
            row["effective_cost"] = {{"research_points", amount / 100000.0}};
            row["effective_cost_raw"]=amount;
            if(saved)row["remaining_raw"]=*saved>=amount?0:amount-*saved;
        }
    }
    return row;
}

// The 4.6.2 research window fills progress_value from these two queue-item getters.
// Progress includes points saved for this technology in addition to the queue item's own points.
bool ReadProjectAmounts(std::uintptr_t base, std::uintptr_t item, std::uintptr_t country,
    std::uint32_t country_id, std::int64_t& progress, std::int64_t& total_cost) noexcept {
    using Progress = std::int64_t* (*)(std::uintptr_t, std::int64_t*, std::uintptr_t);
    using Cost = std::int64_t* (*)(std::uintptr_t, std::int64_t*, std::uint32_t);
    // The calls at 0x10FB530 and 0x10FB53F pass the full country ID for cost and the object for progress.
    const auto get_cost = reinterpret_cast<Cost>(base + 0x8F8E00);
    const auto get_progress = reinterpret_cast<Progress>(base + 0x8F9780);
    __try {
        return get_cost(item, &total_cost, country_id) == &total_cost
            && get_progress(item, &progress, country) == &progress;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

Json Research(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id,
    std::uint32_t offset, std::uint32_t limit) {
    constexpr std::array areas{"physics", "society", "engineering"};
    constexpr std::uintptr_t AreaStride = 24;
    const auto status = country + country_fields::tech_status;
    if (engine::Pointer(status + 0x10) != country) return nullptr;
    Json result = Json::object();
    const empire_settings::AutoResearch automation(country, country_id);
    for (std::uint32_t area = 0; area < areas.size(); ++area) {
        // TechManager::GetResearchState reads queue items at +0x48 and technology pointers at +0x108.
        const auto queue = ReadResearchQueue(status, area, engine::Pointer(base + 0x3358040));
        const auto candidates = ReadArray(status + 0x108 + area * AreaStride, MaxResearchCards);
        if (!candidates) return nullptr;

        Json current = nullptr;
        bool ordinary=false, protectedPoints=false;
        bool project=queue&&queue->count&&(!queue->technology||queue->index!=0);
        if (queue && queue->technology) {
            current = Technology(base, country, queue->technology, true, area, true);
            if (current.is_object()) {
                current["queue_index"] = queue->index;
                current["slot"] = queue->index;
                std::uint32_t projectId{};
                const bool known=engine::Read(queue->item+sdk::ent::CTechQueueItem::special_project,projectId);
                project=project||(known&&projectId!=engine::InvalidId);
                current["special_project"]=known?Json(project):Json(nullptr);
                ordinary=known&&!project&&queue->count==1&&MatchingArea(base,country,queue->technology,area)==1;
                const auto points=research_points::Active(status,queue->item,queue->technology);
                std::int64_t bank{};
                if(points&&engine::Read(status+sdk::ent::CTechnologyStatus::stored_techpoints+8*area,bank)&&bank>=0){
                    protectedPoints=true;
                    current["progress_raw"]=points->total();
                    current["queued_raw"]=points->queued;
                    current["saved_raw"]=points->saved;
                    current["stored_raw"]=bank;
                }
                if (queue->index) current["research_state"] = "queued_behind_project";
                std::int64_t progress{}, total_cost{};
                const bool read = ReadProjectAmounts(base, queue->item, country, country_id, progress, total_cost);
                current["progress"] = read ? Json(progress / 100000.0) : Json(nullptr);
                current["total_cost"] = read ? Json(total_cost / 100000.0) : Json(nullptr);
                if (read) {
                    current["effective_cost"] = {{"research_points", current.at("total_cost")}};
                    current["effective_cost_raw"]=total_cost;
                    if(total_cost>=0&&progress>=0)current["remaining_raw"]=progress>=total_cost?0:total_cost-progress;
                }
            }
        }

        const auto page = GetPage(candidates->size, offset, limit);
        Json cards = Json::array();
        for (auto index = page.begin; index < page.end; ++index) {
            std::uintptr_t technology{};
            if (!candidates->Read(index, technology)) return nullptr;
            auto card = Technology(base, country, technology, false, area, current.is_object());
            if (card.is_null()) continue;
            card["source_offset"]=index;
            const auto& conditions=card.at("requirements");
            auto tri=[&](const char* field){
                const auto& value=conditions.at(field);
                return value.is_boolean()?int(value.get<bool>()):-1;
            };
            const int capped=tri("level_cap_reached");
            const auto& key=card.at("key").get_ref<const std::string&>();
            const auto why=project?std::string_view("special_project_queue"):
                ReplacementBlocker(current.is_object()?current.value("key",""):"",key,ordinary,
                    ordinary&&UniqueResearchCard(status,area,key)==technology,
                    tri("native_area_matches"),tri("native_prerequisites_met"),
                    capped<0?std::optional<bool>{}:std::optional<bool>{capped==1},protectedPoints);
            card["replacement_eligible"]=why.empty();
            card["replacement_reason"]=why.empty()?"eligible":why;
            if (!queue || (queue->count && !current.is_object())) {
                card["availability"] = nullptr;
                card["availability_state"] = "unknown";
                card["requirements"]["slot_busy"] = nullptr;
                card["unavailable_reason"] = queue && !queue->technology ?
                    "special_project_queue" : "research_queue_unavailable";
            }
            cards.push_back(std::move(card));
        }

        auto meta = page.Metadata();
        meta["total_count"] = candidates->size;
        meta["returned_count"] = cards.size();
        meta["has_more"] = page.end < page.total;
        const auto reserve=research_points::bank(status,area);
        const auto automatic = automation.enabled(area);
        result[areas[area]] = {{"queued_items", queue ? Json(queue->count) : Json(nullptr)},
            {"auto_research_enabled", automatic ? Json(*automatic) : Json(nullptr)},
            {"stored_raw",reserve?Json(*reserve):Json(nullptr)},{"point_scale",100000},
            {"slot_state",!queue ? "unknown" : !queue->count ? "idle" : !queue->technology ? "special_project" : !current.is_object() ?
                "unknown" : queue->index ? "queued_behind_project" : "researching"},
            {"ordinary_cancellation_candidate",ordinary&&protectedPoints},
            {"cancellation_blocker",!queue?"research_queue_unavailable":!queue->count?"slot_idle":
                project?"special_project_queue":queue->count!=1?"multiple_queue_items":!ordinary?"ordinary_technology_unverified":
                !protectedPoints?"research_points_unavailable":Json(nullptr)},
            {"candidate_readback_complete",cards.size()==page.end-page.begin},
            {"current", std::move(current)}, {"candidates", std::move(cards)}, {"page", std::move(meta)}};
        if(project)result[areas[area]]["replacement_reason"]="special_project_queue";
    }
    return {{"country_id", country_id}, {"areas", std::move(result)}};
}

} // namespace

nlohmann::json ResourceStorage(Ptr base,Ptr country,Ptr definition,std::optional<Amount> balance) {
    Json result={{"storage_limited",nullptr},{"stockpile_max",nullptr},{"stockpile_max_raw",nullptr}};
    Amount maximum{};
    if(!definition||!country||!NativeResourceMaximum(base,definition,country,maximum))return result;
    // 4.6.2 9B6717..9B6721 / 9B692A returns the negative no-cap sentinel
    // unchanged. Use the effective country value, including dynamic limits.
    result["storage_limited"]=maximum>=0;
    if(maximum>=0){
        result["stockpile_max"]=ResourceValue(maximum);
        result["stockpile_max_raw"]=std::to_string(maximum);
        if(balance)result["capped"]=*balance>=maximum;
    }
    return result;
}

bool ReadResearchItemAmounts(std::uintptr_t base, std::uintptr_t item, std::uintptr_t country,
    std::uint32_t country_id, std::int64_t& progress, std::int64_t& total_cost) noexcept {
    return ReadProjectAmounts(base,item,country,country_id,progress,total_cost);
}

nlohmann::json QueryResourceDeficits(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id) {
    ResourceTables tables;
    if (!tables.Open(base, country, country_id) || !tables.net) return nullptr;
    // Load the runtime net table in one bounded read. Resolve definition
    // names, amounts and incomes only for the entries actually in deficit.
    std::vector<Amount> monthly_net(tables.definitions.size);
    if (!engine::Copy(monthly_net.data(), tables.net, monthly_net.size() * sizeof(Amount))) return nullptr;
    Json deficits = Json::array();
    for (std::uint32_t index = 0; index < monthly_net.size(); ++index) {
        if (monthly_net[index] >= 0) continue;
        auto row = tables.Row(index, monthly_net[index], false);
        if (!row.is_object()) return nullptr;
        deficits.push_back(std::move(row));
    }
    return tables.StillCurrent() ? deficits : Json(nullptr);
}

#include "species_browser.inc"

nlohmann::json QuerySpeciesModification(std::uintptr_t base,std::uintptr_t country,std::uint32_t country_id,
    const nlohmann::json& parameters,std::uint32_t offset,std::uint32_t limit) {
    if(!base||!country||country_id==engine::InvalidId)return nullptr;
    if(parameters.contains("template_action"))
        return modification::Preview(base,country,country_id,parameters,offset);
    if(!parameters.contains("species_id"))
        return modification::List(base,country,country_id,parameters,offset,limit);
    return modification::Page(base,country,country_id,parameters,offset,limit);
}

nlohmann::json ExecuteDeleteSpeciesTemplate(std::uintptr_t base,std::uint32_t country_id,std::uint32_t species_id,
    const nlohmann::json& parameters,const std::function<bool()>& live){
    return modification::Delete(base,country_id,species_id,parameters,live);
}

#include "species_modification_receipt.inc"

nlohmann::json QueryOwnedColony(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id,
    std::uint32_t planet, std::uint32_t colony_id) {
    if (!base || !country || country_id == engine::InvalidId ||
        (planet == engine::InvalidId) == (colony_id == engine::InvalidId)) return nullptr;
    return Planets(base,country,country_id,0,1,planet,colony_id);
}

bool ValidResearchLedger(const nlohmann::json& p){
    if(!p.is_object()||!p.contains("research_view"))return false;
    for(const auto& [k,v]:p.items()){
        if(k=="offset"||k=="limit")continue;
        if(!v.is_string())return false;
        if(k=="research_view"){
            if(v!="completed"&&v!="queue"&&v!="saved")return false;
        }else if(k=="area"){
            if(v!="physics"&&v!="society"&&v!="engineering")return false;
        }else if(k=="tech_key"){
            const auto& key=v.get_ref<const std::string&>();
            if(key.empty()||key.size()>4096||key.find('\0')!=std::string::npos)return false;
        }else return false;
    }
    return true;
}

// Use the bound empire's level table, retained progress and actual queue.
// No entry is inferred from the global technology database or another empire.
nlohmann::json ResearchLedger(std::uintptr_t base,std::uintptr_t country,std::uint32_t country_id,
    const nlohmann::json& p,std::uint32_t offset,std::uint32_t limit){
    if(!base||!country||country_id==engine::InvalidId||!limit||!ValidResearchLedger(p))return nullptr;
    constexpr std::array areas{"physics","society","engineering"};
    const auto status=country+country_fields::tech_status;
    if(engine::Pointer(status+0x10)!=country)return nullptr;
    const auto view=p.value("research_view",""),want=p.value("area",""),key=p.value("tech_key","");
    const bool queue=view=="queue",completed=view=="completed";
    const auto sentinel=engine::Pointer(base+0x3358040);
    if(queue&&!sentinel)return nullptr;
    auto rows=Json::array(),banks=Json::object();
    std::uint32_t count{},unreadable{};
    limit=std::min(limit,MaxPageSize);
    for(unsigned a=0;a<areas.size();++a){
        if(!want.empty()&&want!=areas[a])continue;
        const auto value=research_points::bank(status,a);
        banks[areas[a]]=value?Json(*value):Json(nullptr);
    }
    for(unsigned a=0;a<(queue?3u:1u);++a){
        if(queue&&!want.empty()&&want!=areas[a])continue;
        const auto root=status+(queue?0x48+24*a:completed?0x20:0xb0);
        const auto bound=queue?MaxResearchCards:completed?1000000u:65536u;
        const auto table=ReadArray(root,bound);
        if(!table)return nullptr;
        for(std::uint32_t i=0;i<table->size;++i){
            const auto item=table->data+(queue||completed?0x28ull:16ull)*i;
            const auto tech=engine::Pointer(item+(queue?sdk::ent::CTechQueueItem::technology:completed?0x10:0));
            if(!tech){++unreadable;continue;}
            std::int32_t level{};
            std::int64_t points{};
            std::uint32_t project=engine::InvalidId;
            if(completed){
                if(!engine::Read(item+8,level)||level<0){++unreadable;continue;}
                if(!level)continue;
            }else if(queue){
                if(!engine::Read(item+sdk::ent::CTechQueueItem::special_project,project)||
                   !engine::Read(item+0x10,points)||points<0||((tech==sentinel)!=(project!=engine::InvalidId))){
                    ++unreadable;continue;
                }
            }else{
                if(!engine::Read(item+8,points)||points<0){++unreadable;continue;}
                if(!points)continue;
            }
            const bool special=queue&&project!=engine::InvalidId;
            if(!special&&tech==sentinel){++unreadable;continue;}
            std::string name;
            int area=static_cast<int>(a);
            if(!special){
                name=engine::DefinitionKey(tech);
                if(name.empty()){++unreadable;continue;}
                if(!key.empty()&&key!=name)continue;
                if(!queue){
                    area=TechnologyArea(base,country,tech);
                    if(area<0||area>=3){
                        ++unreadable;
                        if(!want.empty())continue;
                    }else if(!want.empty()&&want!=areas[area])continue;
                }
            }else if(!key.empty())continue;
            const auto cursor=count++;
            if(cursor<offset||rows.size()>=limit)continue;
            Json row={{"source_offset",cursor},{"area",area>=0&&area<3?Json(areas[area]):Json(nullptr)}};
            if(special){
                row.update({{"kind","special_project"},{"project_id",project}});
            }else{
                row.update({{"kind","technology"},{"key",name},{"tier",Number<std::uint32_t>(tech+0x98)}});
                engine::Describe(base,name,row);
                DescribeTechnologyLevel(status,tech,row);
                if(completed&&row.at("completed_level")!=level)return nullptr;
            }
            if(queue){
                std::int64_t progress{},cost{};
                const auto valid=ReadProjectAmounts(base,item,country,country_id,progress,cost)&&progress>=0&&cost>=0;
                row.update({{"slot",i},{"at_front",i==0},{"queued_raw",points},
                    {"start_hours_raw",Number<std::uint32_t>(item+sdk::ent::CTechQueueItem::date)},
                    {"progress_raw",valid?Json(progress):Json(nullptr)},{"total_cost_raw",valid?Json(cost):Json(nullptr)}});
                if(valid)row["remaining_raw"]=progress>=cost?0:cost-progress;
                if(!special){
                    const auto saved=research_points::Saved(status,tech);
                    row["saved_raw"]=saved?Json(*saved):Json(nullptr);
                }
            }else if(!completed){
                row["saved_raw"]=points;
                std::int64_t cost{};
                if(CardCost(base,tech,country,cost)&&cost>=0){
                    row["effective_cost_raw"]=cost;
                    row["remaining_raw"]=points>=cost?0:cost-points;
                }
            }
            rows.push_back(std::move(row));
        }
        const auto again=ReadArray(root,bound);
        if(!again||again->data!=table->data||again->size!=table->size)return nullptr;
    }
    if(engine::Pointer(status+0x10)!=country)return nullptr;
    const auto next=offset+rows.size();
    return {{"country_id",country_id},{"research_view",view},{"point_scale",100000},
        {"area_reserves_raw",std::move(banks)},{"offset",offset},{"limit",limit},{"total_count",count},
        {"returned_count",rows.size()},{"next_offset",next<count?Json(next):Json(nullptr)},{"has_more",next<count},
        {"readback_complete",unreadable==0},{"unreadable_entries",unreadable},{"rows",std::move(rows)}};
}

nlohmann::json QueryEconomyResearch(std::uintptr_t base, std::uintptr_t country,
    std::uint32_t country_id, std::string_view method, std::uint32_t offset, std::uint32_t limit,
    bool include_resource_capacity) {
    if (!base || !country || country_id == engine::InvalidId || !limit) return nullptr;
    limit = std::min(limit, MaxPageSize);
    if (method == "get_economy") return Economy(base, country, country_id, offset, limit, include_resource_capacity);
    if (method == "get_planets") return Planets(base, country, country_id, offset, limit);
    if (method == "get_species") return Species(base, country, country_id, offset, limit);
    if (method == "get_research") return Research(base, country, country_id, offset, limit);
    return nullptr;
}

} // namespace ai_player
