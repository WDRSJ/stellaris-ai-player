#include "core/authority.hpp"
#ifdef M56_PRODUCTION
#include "core/p0_business.hpp"
#endif
#include "domains/outpost.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace ai_player::outpost {
namespace {
using space::Address;
using space::Id;
using space::SystemSnapshot;
using engine::InvalidId;
using engine::Pointer;
using engine::Read;
using engine::Resolve;
using nlohmann::json;
using fleet_native::Result;
namespace cmd = sdk::cmd::build_orbital_station_order;
namespace ent = sdk::ent;
namespace rt = sdk::rt;
namespace db = sdk::db;
namespace glob = sdk::glob;

// 4.6.2 / 9281. Class codes are command ABI discriminators, not mod keys.
// E0071A verifies the builder. D55D82..D55DBC shows the AI system command,
// including the 0xA starbase class. Other orbital stations use the same factory.
constexpr std::uint8_t Constructor = 1, Starbase = 10;
constexpr Address Controller = 0x448;
constexpr Address CheckCommand = 0xB55530, RunCommand = 0xB550C0, FreeCommand = 0x78E020;
constexpr Address GetPrice = 0xB55DF0, MainStar = 0x964D80, HolderTable = 0x2528B70;
constexpr Address AllocatorTable = 0x25366A0;
constexpr Id MaxEntries = 65536;
constexpr double Scale = 100000.0;

// As in the stack-only UI quote at 1168772..11687E4. The holder is empty for
// IsValid and Execute, and set to the primary star only for the per-body quote.
struct Command {
    Address vtable{};
    Id sender{InvalidId}, reserved{}, flags{0xffff0000}, aux{}, state{}, padding{};
    Id fleet{InvalidId}, unused{};
    Address holder_table{};
    Id kind{3}, body{InvalidId}, system{InvalidId};
    std::uint8_t type{Starbase}, queue{}, front{}, trailing{};
};
static_assert(sizeof(Command) == cmd::kSize && offsetof(Command, fleet) == cmd::fleet);
static_assert(offsetof(Command, holder_table) == cmd::deposit_holder && offsetof(Command, system) == cmd::galactic_object);
static_assert(offsetof(Command, type) == cmd::class_ && offsetof(Command, queue) == cmd::queue
              && offsetof(Command, front) == cmd::queue_to_front);

// CFixedResourceTable with caller-owned storage. DFDE90..DFDF1C initializes
// one slot per loaded resource, in database order, and passes it to E00F80.
struct FixedTable {
    struct Storage { std::int64_t* data; Id capacity, size; };
    struct Allocator { Address table; std::int64_t* data; Id capacity; };
    Storage* holder;
    Storage storage;
    Allocator* allocator;
    Allocator stack;
    FixedTable(Address base, std::int64_t* values, Id count) noexcept :
        holder(&storage), storage{values, count, count}, allocator(&stack),
        stack{base + AllocatorTable, values, count} {}
    FixedTable(const FixedTable&) = delete;
    FixedTable& operator=(const FixedTable&) = delete;
};
static_assert(offsetof(FixedTable, storage) == 8 && offsetof(FixedTable, allocator) == 0x18);
static_assert(offsetof(FixedTable, stack) == 0x20 && offsetof(FixedTable::Storage, size) == 12);
static_assert(offsetof(FixedTable::Allocator, capacity) == 16);

struct Native {
    Command* (*make)();
    bool (*validate)(const Command*, void*);
    void (*execute)(Command*);
    Address (*destroy)(Command*, unsigned);
    Address (*primary)(Address);
    void (*measure)(const Command*, FixedTable*, void*);
};

Native Functions(Address base) noexcept {
    return {reinterpret_cast<decltype(Native::make)>(base + cmd::kFactoryRva),
        reinterpret_cast<decltype(Native::validate)>(base + CheckCommand),
        reinterpret_cast<decltype(Native::execute)>(base + RunCommand),
        reinterpret_cast<decltype(Native::destroy)>(base + FreeCommand),
        reinterpret_cast<decltype(Native::primary)>(base + MainStar),
        reinterpret_cast<decltype(Native::measure)>(base + GetPrice)};
}

bool Calls(Address base, Address at, Address target) noexcept {
    std::uint8_t opcode{};
    std::int32_t delta{};
    return Read(base + at, opcode) && opcode == 0xe8 && Read(base + at + 1, delta)
        && static_cast<std::int64_t>(at + 5) + delta == static_cast<std::int64_t>(target);
}

bool Matches(Address base, const SystemSnapshot& s) noexcept {
    return s.known && s.readable && s.system && s.country && s.country_id!=InvalidId &&
        Resolve(base, db::CCountry, rt::CCountry_id, s.country_id) == s.country &&
        Resolve(base, db::CGalacticObject, rt::CGalacticObject_id, s.system_id) == s.system;
}

bool Valid(const Native& api, const Command& command, bool& result) noexcept {
    __try {
        result = api.validate(&command, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

bool Measure(const Native& api, Address base, Address system, Command command, FixedTable& out) noexcept {
    __try {
        if(command.kind==0&&command.body!=InvalidId&&command.system==InvalidId){
            api.measure(&command,&out,nullptr);
            return true;
        }
        // B55BA2..B55C6B selects the first flagged primary star, exactly as
        // E010F0 -> 964D80 does when applying the system-specific extra cost.
        const auto star = api.primary(system);
        Id id{};
        if (!star || !Read(star + rt::CPlanet_id, id) || Resolve(base, db::CPlanet, rt::CPlanet_id, id) != star)
            return false;
        // The system aggregate (B56279) discards unaffordable bodies. The UI's
        // per-holder quote (B561CE -> E00F80) works even on insufficient stock.
        // E01081 evaluates the design; E010AC adds the country's cost for this
        // system through 801DF0. No distance multipliers are duplicated here.
        command.system = InvalidId;
        command.kind = 0;
        command.body = id;
        api.measure(&command, &out, nullptr);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

struct Quote {
    json amounts = json::object();
    json raw = json::object();
    json deficit = json::object();
};

std::optional<Quote> Price(const Native& api, Address base, const SystemSnapshot& s, const Command& cmd_view) {
    const auto database = Pointer(base + glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    Id count{};
    if (!database || !Read(database + rt::TGameDatabase_count, count) || !count || count > MaxEntries)
        return {};
    const auto defs = Pointer(database + rt::TGameDatabase_items);
    if (!defs) return {};
    std::vector<std::int64_t> values(count);
    FixedTable table(base, values.data(), count);
    if (!Measure(api, base, s.system, cmd_view, table) || table.holder != &table.storage ||
        table.storage.data != values.data() || table.storage.size != count || table.storage.capacity != count ||
        Pointer(base + glob::TGameDatabase_CStrategicResourceDatabase_pInstance) != database ||
        Pointer(database + rt::TGameDatabase_items) != defs) return {};

    // 8165E9, 8E2570: the standard economy module exposes its current resource
    // storage indirectly. Report the missing delta, never infer unknown stock.
    const auto economy = Pointer(s.country + ent::CCountry::type + 0x18);
    const auto storage = economy ? Pointer(economy + 0x28) : 0;
    const auto stock = storage ? Pointer(storage) : 0;
    Id stocks{};
    bool complete = stock && Read(storage + 0xc, stocks) && stocks == count;
    Quote result;
    for (Id index = 0; index < count; ++index) {
        const auto needed = values[index];
        if (!needed) continue;
        const auto key = engine::DefinitionKey(Pointer(defs + sizeof(Address) * index));
        if (key.empty() || result.amounts.contains(key)) return {};
        result.amounts[key] = static_cast<double>(needed) / Scale;
        result.raw[key] = std::to_string(needed);
        if (!complete || needed < 0) continue;
        std::int64_t have{};
        if (!Read(stock + sizeof(have) * index, have)) complete = false;
        else if (have < needed) {
            const auto delta = static_cast<std::uint64_t>(needed) - static_cast<std::uint64_t>(have);
            result.deficit[key] = static_cast<double>(delta) / Scale;
        }
    }
    if (!complete) result.deficit = nullptr;
    return result;
}

// The cost call E00F80 reads only fleet.controller (+448) from a valid fleet.
// If the country currently has no constructor, another owned fleet may supply
// that context for a read-only price, never for validation or submission.
struct Candidates {
    std::vector<Id> constructors;
    Id price_context{InvalidId};
    bool complete{};
};

Candidates Find(Address base, Address country, Id country_id, Id requested) {
    Candidates result;
    const auto owned = country + ent::CCountryFleetsManager::owned_fleets;
    const auto rows = Pointer(owned);
    Id count{};
    if (!Read(owned + 0xc, count) || count > MaxEntries || (!rows && count)) return result;
    result.complete = true;
    for (Id i = 0; i < count; ++i) {
        Id id{}, controller{};
        if (!Read(rows + i * 0x20 + ent::CCountryFleetsManager_SOwnedFleetEntry::fleet, id)) {
            result.complete = false;
            continue;
        }
        if (id == InvalidId || (requested != InvalidId && id != requested)) continue;
        const auto fleet = Resolve(base, db::CFleet, rt::CFleet_id, id);
        std::uint8_t type{};
        if (!fleet || !Read(fleet + Controller, controller) || !Read(fleet + ent::CFleet::ship_class, type)) {
            result.complete = false;
            continue;
        }
        if (controller != country_id) continue;
        if (result.price_context == InvalidId) result.price_context = id;
        if (type == Constructor) result.constructors.push_back(id);
        if (requested != InvalidId) break;
    }
    return result;
}

void Assess(const Native& api, Address base, const SystemSnapshot& target, Id requested, json& row) {
    Id owner{};
    if (!Matches(base, target) || !Read(target.system + rt::CGalacticObject_owner, owner)) {
        row["can_build_outpost"] = nullptr;
        row["outpost_unavailable_reason"] = "unknown_system";
        return;
    }
    if (owner != InvalidId) {
        row["outpost_unavailable_reason"] = "already_owned";
        return;
    }
    const auto candidates = Find(base, target.country, target.country_id, requested);
    if (candidates.price_context == InvalidId) {
        if (!candidates.complete) row["can_build_outpost"] = nullptr;
        row["outpost_unavailable_reason"] = candidates.complete ? "no_constructor" : "fleet_readback_unavailable";
        return;
    }
    Command cmd_view;
    cmd_view.vtable = base + cmd::kVtableRva;
    cmd_view.holder_table = base + HolderTable;
    cmd_view.system = target.system_id;
    bool valid{}, checked{};
    for (const auto fleet : candidates.constructors) {
        cmd_view.fleet = fleet;
        if (!Valid(api, cmd_view, valid)) {
            row["can_build_outpost"] = nullptr;
            row["outpost_unavailable_reason"] = "native_validation_unavailable";
            return;
        }
        checked = true;
        // Scope of a system query is existential, not a choice of fleet for
        // the player. An actual order rechecks the explicitly requested fleet.
        if (valid) break;
    }
    if (checked) {
        row["outpost_probe_fleet_id"] = cmd_view.fleet;
        row["outpost_native_valid"] = valid;
    } else {
        cmd_view.fleet = candidates.price_context;
    }
    auto quote = Price(api, base, target, cmd_view);
    const bool shortfall = quote && quote->deficit.is_object() && !quote->deficit.empty();
    if (quote) {
        row["outpost_effective_cost"] = std::move(quote->amounts);
        row["cost_raw"] = std::move(quote->raw);
        row["cost_complete"] = true;
        row["outpost_resource_deficit"] = std::move(quote->deficit);
    }
    // The native predicate already invokes the country's actual affordability
    // check at DFDF8D. Do not veto native acceptance on intel, map distance,
    // stock arithmetic or modded exceptions to normal survey requirements.
    if (!checked) {
        if (!candidates.complete) row["can_build_outpost"] = nullptr;
        row["outpost_unavailable_reason"] = candidates.complete ? "no_constructor" : "fleet_readback_unavailable";
    } else if (valid) {
        row["can_build_outpost"] = true;
        row["outpost_unavailable_reason"] = nullptr;
    } else if (shortfall) row["outpost_unavailable_reason"] = "insufficient_resources";
    else if (target.survey_readable && !target.surveyed) row["outpost_unavailable_reason"] = "unsurveyed";
    else if (target.threat_readable && target.hostile) row["outpost_unavailable_reason"] = "hostile_present";
    else row["outpost_unavailable_reason"] = "native_validation_rejected";
}

bool SafeFrame(Address base, Address state, Address idler) noexcept {
    Address loading{};
    std::uint8_t busy{}, multiplayer{};
    return state && idler && state == Pointer(base + glob::g_CurrentGameState) &&
        idler == Pointer(base + glob::g_CurrentInGameIdler) &&
        Read(base + glob::s_pLoadGameProgress, loading) && !loading &&
        Read(idler + rt::CGameIdler_is_multiplayer, multiplayer) && !multiplayer &&
        Read(idler + rt::CInGameIdler_busy, busy) && !busy;
}

Result Submit(const Native& api, Address base, Id fleet, Id system, bool append) noexcept {
    const auto state = Pointer(base + glob::g_CurrentGameState);
    const auto idler = Pointer(base + glob::g_CurrentInGameIdler);
    const auto builder=Resolve(base,db::CFleet,rt::CFleet_id,fleet);
    Id payer{};
    if (!SafeFrame(base,state,idler) || !builder || !Read(builder+0x448,payer) ||
        !authority::OwnFleet(base,payer,fleet)) return Result::Unavailable;
    Command* command{};
    Result result = Result::Unavailable;
    __try {
        command = api.make();
        if (command && command->vtable == base + cmd::kVtableRva && command->kind == 3 &&
            command->body == InvalidId && command->holder_table == base + HolderTable) {
            command->fleet = fleet;
            command->system = system;
            command->type = Starbase;
            command->queue = append ? 1 : 0;
            command->front = 0;
            if (!api.validate(command, nullptr)) result = Result::Rejected;
            else if (SafeFrame(base, state, idler) && authority::OwnFleet(base,payer,fleet) &&
                command->fleet==fleet && command->system==system) {
                // B5512B/B55133 are the native clear paths when append is false.
                // Never cancel separately. The caller verifies the resulting IDs.
                result = Result::OutcomeUnknown;
                api.execute(command);
                result = Result::Submitted;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Do not retry after the engine could already have consumed resources.
    }
    __try {
        if (command && command->vtable == base + cmd::kVtableRva) api.destroy(command, 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (result == Result::Submitted) result = Result::OutcomeUnknown;
    }
    return result;
}
} // namespace

bool Available(std::uintptr_t base) noexcept {
    return Profile(base,0);
}
bool Profile(std::uintptr_t base,std::uintptr_t own_execute_bytes) noexcept {
    const auto table = base + cmd::kVtableRva;
    return base && Pointer(table) == base + FreeCommand &&
        Pointer(table + 8 * 8) == base + CheckCommand && Pointer(table + 9 * 8) == base + RunCommand &&
        Pointer(base + cmd::kFactoryRva) == 0x000040b928ec8348ULL &&
        Pointer(base + CheckCommand) == 0x5541544157565540ULL &&
        (Pointer(base + RunCommand) == 0x74894810245c8948ULL ||
         ((own_execute_bytes&0xff)==0xe9&&(own_execute_bytes>>40)==0x748948&&
           Pointer(base+RunCommand)==own_execute_bytes)
#ifdef M56_PRODUCTION
         || m56::missions::observingOutpost(base)
#endif
        ) &&
        Pointer(base + GetPrice) == 0xec81485641575540ULL &&
        Pointer(base + MainStar) == 0x4800000558818b4cULL &&
        Pointer(base + 0xE0071A) == 0x0f0100001280ba80ULL &&
        Pointer(base + 0xD55DAC) == 0x8844000a6c45c766ULL &&
        Calls(base, cmd::kFactoryRva + 9, sdk::kRvaEngineAlloc) &&
        Calls(base, 0xD55DBC, CheckCommand) && Calls(base, 0xB55C91, 0xB55CB0) &&
        Calls(base, 0xB55D5E, 0xDFDE50) && Calls(base, 0xDFDF1C, 0xE00F80) &&
        Calls(base, 0x11687E4, GetPrice) && Calls(base, 0xB5622E, 0xE00F80) &&
        Calls(base, 0xE010AC, 0x801DF0) && Calls(base, 0xE0111F, MainStar) &&
        Calls(base, 0xB5512B, 0xD88AB0) && Calls(base, 0xB55133, 0xD88DF0) &&
        Calls(base, 0xB552EF, 0x965480) && Calls(base, 0xB6EFCA, 0xD89120);
}

std::uint32_t PrimaryStar(std::uintptr_t base,std::uint32_t system_id) noexcept {
    if(!base||system_id==InvalidId||Pointer(base+MainStar)!=0x4800000558818b4cULL)return InvalidId;
    const auto system=Resolve(base,db::CGalacticObject,rt::CGalacticObject_id,system_id);
    if(!system)return InvalidId;
    __try {
        const auto star=Functions(base).primary(system);
        Id id{},origin{};
        if(star&&Read(star+rt::CPlanet_id,id)&&Resolve(base,db::CPlanet,rt::CPlanet_id,id)==star&&
           Read(star+ent::CPlanet::coordinate+ent::CCelestialCoordinate::origin,origin)&&origin==system_id)return id;
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
    return InvalidId;
}

void Describe(std::uintptr_t base, const space::SystemSnapshot& target, nlohmann::json& row, std::uint32_t fleet_id) {
    row["can_build_outpost"] = false;
    row["outpost_effective_cost"] = nullptr;
    row["cost_raw"] = nullptr;
    row["cost_complete"] = false;
    row["cost_scope"] = "native_outpost_primary_star";
    row["outpost_resource_deficit"] = nullptr;
    row["outpost_native_valid"] = nullptr;
    row["outpost_probe_fleet_id"] = nullptr;
    row["outpost_unavailable_reason"] = "outpost_profile_unavailable";
    if (Available(base)) {
        Assess(Functions(base), base, target, fleet_id, row);
        if(Matches(base,target)&&target.surveyed){
            const auto star=PrimaryStar(base,target.system_id);
            if(star!=InvalidId)row["primary_star_id"]=star;
        }
    }
    else row["can_build_outpost"] = nullptr;
}

std::uint32_t Landed(std::uintptr_t base, const space::SystemSnapshot& target) noexcept {
    Id owner{}, count{}, id{}, ship_id{}, fleet_id{}, station_owner{};
    if (!Matches(base, target) || !Read(target.system + rt::CGalacticObject_owner, owner) ||
        owner != target.country_id) return InvalidId;
    // 970D8D uses slot zero for the main station. Later slots can be rings.
    const auto list = target.system + ent::CGalacticObject::starbases;
    const auto slots = Pointer(list + rt::CPdxArray_data);
    if (!slots || !Read(list + rt::CPdxArray_count, count) || !count || count > MaxEntries ||
        !Read(slots, id)) return InvalidId;
    const auto station = Resolve(base, db::CStarbase, rt::CStarbase_id, id);
    if (!station || !Pointer(station + ent::CStarbase::level) ||
        !Read(station + ent::CStarbase::station, ship_id)) return InvalidId;
    // 970DDE -> 8B4490 -> 8B0520: resolve the finished station ship and its
    // fleet, then 44C (owning country), with DC4260's controller fallback.
    const auto ship = Resolve(base, db::CShip, rt::CShip_id, ship_id);
    if (!ship || !Read(ship + ent::CShip::fleet, fleet_id)) return InvalidId;
    const auto fleet = Resolve(base, db::CFleet, rt::CFleet_id, fleet_id);
    if (!fleet || !Read(fleet + 0x44C, station_owner)) return InvalidId;
    if (!Resolve(base, db::CCountry, rt::CCountry_id, station_owner) && !Read(fleet + Controller, station_owner))
        return InvalidId;
    return station_owner == target.country_id ? id : InvalidId;
}

fleet_native::Result Execute(std::uintptr_t base, std::uint32_t fleet_id, std::uint32_t system_id, bool append) noexcept {
    if (!Available(base)) return Result::Unavailable;
    const auto fleet = Resolve(base, db::CFleet, rt::CFleet_id, fleet_id);
    const auto system = Resolve(base, db::CGalacticObject, rt::CGalacticObject_id, system_id);
    std::uint8_t type{};
    Id owner{};
    if (!fleet || !system || !Read(fleet + ent::CFleet::ship_class, type) || type != Constructor ||
        !Read(system + rt::CGalacticObject_owner, owner) || owner != InvalidId) return Result::Rejected;
    return Submit(Functions(base), base, fleet_id, system_id, append);
}

} // namespace ai_player::outpost
#ifdef M56_PRODUCTION
#include "space_station.inc"
#endif
