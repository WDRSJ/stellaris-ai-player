#include "core/authority.hpp"
#include "domains/charge_readback.hpp"
#include "domains/colonizer_build.hpp"
#include "domains/action_orders.hpp"
#include "domains/designs.hpp"
#include "domains/design_reason.hpp"
#include "domains/starbase_queues.hpp"
#ifdef M56_PRODUCTION
#include "domains/design_delivery.hpp"
#include "domains/starbase.hpp"
#endif
#include "domains/colonization.hpp"
#include "sdk/semantics.hpp"

#include <MinHook.h>
#include <intrin.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <set>
#include <cstddef>
#include <utility>

namespace ai_player::colonizer_build {

struct Launch {
    const Id country, queue, starbase, design, species;
    const bool military;
    const std::uint8_t ordinaryClass;
    bool paired{};
    std::atomic<Id> item{UINT32_MAX};
    std::atomic<Id> ship{UINT32_MAX};
    std::atomic<bool> ambiguous{};
    explicit Launch(const Order& o) noexcept : country(o.country), queue(o.queue),
        starbase(o.starbase), design(o.design), species(o.species), military(o.military),ordinaryClass(o.ordinaryClass) {}
};

namespace {
using engine::InvalidId;
using engine::Pointer;
using engine::Read;
using engine::Resolve;
namespace cmd = sdk::cmd::add_buildable_to_queue_command;
namespace db = sdk::db;
namespace ent = sdk::ent;
namespace rt = sdk::rt;
namespace fn = sdk::fn;
namespace glob = sdk::glob;
namespace qi = sdk::ent::CConstructionQueueItem;
namespace cq = sdk::ent::CConstructionQueue;

constexpr Address Check = 0xBDC3B0, Execute = 0xBDC5B0, Cost = 0xBDC720;
constexpr Address Daily = 0xC1D6C0, Required = 0xC1DD70;
constexpr Address DestroyImpl = 0x1CA820, DestroyCmd = 0xBDC1C0;
constexpr Address Delivery = 0xDCA7A0, DeliveryCaller = 0xC174F2;
constexpr Address ShipDelivery = 0xC126C0, ShipCaller = 0xC16186;
constexpr Address BuildableShip = 0x2599240;
constexpr std::uint8_t Military = 0; // 3D325C[0] -> 3D3250, shipclass_military.
constexpr Address DataOffset = 0x560;
constexpr Id MaxEntries = 65536;
constexpr double Scale = 100000.0;
constexpr std::uint8_t StarbaseTarget = 2;
constexpr auto Colonizer = action_orders::ColonizerClass;

bool Calls(Address base, Address at, Address target) noexcept {
    std::uint8_t op{};
    std::int32_t displacement{};
    return Read(base + at, op) && op == 0xE8 && Read(base + at + 1, displacement) &&
        static_cast<std::int64_t>(at + 5) + displacement == static_cast<std::int64_t>(target);
}

std::atomic<Address> pairedCheck{};
struct Frame {
    Address base{}, state{}, idler{};
    bool paired{};
    explicit Frame(Address image) noexcept : base(image), state(Pointer(image + glob::g_CurrentGameState)),
        idler(Pointer(image + glob::g_CurrentInGameIdler)) {}
    bool SinglePlayer() const noexcept {
        Address loading{};
        std::uint8_t multiplayer{};
        return base && state && idler && state == Pointer(base + glob::g_CurrentGameState)
            && idler == Pointer(base + glob::g_CurrentInGameIdler)
            && Read(base + glob::s_pLoadGameProgress, loading) && !loading
            && Read(idler + rt::CGameIdler_is_multiplayer, multiplayer) && multiplayer==std::uint8_t(paired);
    }
    bool Safe() const noexcept {
        std::uint8_t busy{};
        return SinglePlayer() && Read(idler + rt::CInGameIdler_busy, busy) && !busy;
    }
};

// 4.6.2 / 9281. BDDDFC builds the payload, BDDE07..BDDE40 initializes
// the stack command and transfers sole ownership of that payload to it.
struct Orbitable {
    Id starbase{};
    std::uint8_t kind{StarbaseTarget}, unused[3]{}, extended{}, padding[7]{};
    Address data{};
};
struct Data {
    Address vtable{}, designation{};
    Id species{InvalidId};
    std::uint8_t automation{}, pad[3]{};
};
struct Command {
    Address vtable{};
    Id sender{InvalidId}, reserved{}, flags{0xFFFF0000}, aux{}, state{}, pad{};
    Address buildable{};
    Id country{InvalidId}, queue{InvalidId};
};
static_assert(sizeof(Orbitable) == 0x18 && offsetof(Orbitable, extended) == 8);
static_assert(sizeof(Data) == 0x18 && offsetof(Data, species) == ent::SColonizationData::species &&
    offsetof(Data, automation) == ent::SColonizationData::automation);
static_assert(sizeof(Command) == cmd::kSize && offsetof(Command, buildable) == 0x20 &&
    offsetof(Command, country) == cmd::country && offsetof(Command, queue) == cmd::queue);

// BDC78C..BDC7BB, CFixedResourceTable backed by caller-owned storage.
struct Table {
    struct Storage { std::int64_t* values; Id capacity, count; };
    struct Allocator { Address table; std::int64_t* values; Id capacity; };
    Storage* holder;
    Storage storage;
    Allocator* allocator;
    Allocator stack;
    Table(Address base, std::int64_t* values, Id n) noexcept :
        holder(&storage), storage{values, n, n}, allocator(&stack), stack{base + 0x25366A0, values, n} {}
    Table(const Table&) = delete;
};
static_assert(offsetof(Table, storage) == 8 && offsetof(Table, allocator) == 0x18 &&
    offsetof(Table, stack) == 0x20 && offsetof(Table::Storage, count) == 12);

struct Api {
    Id* (*queue)(Address, Id*);
    Address (*init)(Address, Id, int);
    Address (*destroy_impl)(Address, unsigned);
    Address* (*create)(Address*, const Orbitable*, Address, const Data*);
    Address (*destroy)(Command*, unsigned);
    bool (*valid)(const Command*, void*);
    void (*cost)(const Command*, Table*);
    std::int64_t* (*daily)(Address, std::int64_t*, void*);
    std::int64_t* (*required)(Address, std::int64_t*, void*);
    Id* (*execute)(Command*, Id*);
    Address* (*create_ship)(Address*, const Orbitable*, Address){};
};
Api Functions(Address base) noexcept {
    return {reinterpret_cast<decltype(Api::queue)>(base + fn::CStarbase_GetShipsBuildQueueRef),
        reinterpret_cast<decltype(Api::init)>(base + fn::CShipDesignImplementation_Ctor),
        reinterpret_cast<decltype(Api::destroy_impl)>(base + DestroyImpl),
        reinterpret_cast<decltype(Api::create)>(base + fn::NConstruction_CreateColonyShipBuildable),
        reinterpret_cast<decltype(Api::destroy)>(base + DestroyCmd),
        reinterpret_cast<decltype(Api::valid)>(base + Check),
        reinterpret_cast<decltype(Api::cost)>(base + Cost),
        reinterpret_cast<decltype(Api::daily)>(base + Daily),
        reinterpret_cast<decltype(Api::required)>(base + Required),
        reinterpret_cast<decltype(Api::execute)>(base + Execute),
        reinterpret_cast<decltype(Api::create_ship)>(base + fn::NConstruction_CreateShipBuildable)};
}

template<class T>
bool Is(Address location, T value) noexcept {
    T actual{};
    return Read(location, actual) && actual == value;
}

bool Contains(const std::vector<Id>& values, Id id) {
    return std::find(values.begin(), values.end(), id) != values.end();
}

bool ReadIds(Address list, std::vector<Id>& ids) {
    const auto data = Pointer(list + rt::CPdxArray_data);
    Id count{};
    if (!Read(list + rt::CPdxArray_count, count) || count > MaxEntries || (!data && count)) return false;
    ids.resize(count);
    for (Id i = 0; i < count; ++i)
        if (!Read(data + i * sizeof(Id), ids[i])) return false;
    return Pointer(list + rt::CPdxArray_data) == data && Is(list + rt::CPdxArray_count, count);
}

struct Yard { Id starbase, system, queue, slots, length, stationIndex{};bool carrier{}; };

Id QueueId(const Api& api, Address station) noexcept {
    Id id{InvalidId};
    __try {
        return api.queue(station, &id) == &id ? id : InvalidId;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return InvalidId; }
}

Address OwnedQueue(Address base, Id country, Id id) noexcept {
    const auto queue = Resolve(base, db::CConstructionQueue, rt::CConstructionQueue_id, id);
    return queue && Is(queue + cq::owner, country) ? queue : 0;
}

struct Catalog {
    std::vector<Yard> yards;
    std::vector<Id> designs, species;
    bool incomplete{};
    std::uint64_t Size() const noexcept {
        return static_cast<std::uint64_t>(yards.size()) * designs.size() * species.size();
    }
};

Catalog Enumerate(const Api& api, Address base, Id country, const std::vector<Id>& eligible,
                  Id station_id, Id design_id, Id species_id, bool military = false,std::uint8_t cls=Military,
                  Id system_id=InvalidId) {
    Catalog c;
    const auto empire = Resolve(base, db::CCountry, rt::CCountry_id, country);
    const auto systems = engine::OpenReferenceTable(base, db::CGalacticObject);
    std::vector<Id> designs;
    if (!empire || !systems.slots || systems.capacity > MaxEntries ||
        !ReadIds(empire + ent::CCountry::ship_design_collection + ent::CShipDesignCollection::ship_design, designs)) {
        c.incomplete = true;
        return c;
    }
    // The ordinary ship factory has no SColonizationData argument. Use a
    // single empty entry internally so the catalog still pages by yard/design.
    if (military) c.species.push_back(InvalidId);
    else for (auto id : eligible) {
        if (id == InvalidId || (species_id != InvalidId && id != species_id)) continue;
        if (!Resolve(base, db::CSpecies, rt::CSpecies_id, id)) c.incomplete = true;
        else if (!Contains(c.species, id)) c.species.push_back(id);
    }
    for (auto id : designs) {
        if (id == InvalidId || (design_id != InvalidId && id != design_id)) continue;
        const auto design = Resolve(base, db::CShipDesign, rt::CShipDesign_id, id);
        const auto stage = design ? Pointer(design + rt::CShipDesign_stages) : 0;
        const auto hull = stage ? Pointer(stage + rt::CShipGrowthStage_ship_size) : 0;
        // DF1F65 copies the hull class into the actual implementation. We
        // check that implementation again before allowing the colony factory.
        std::uint8_t type{};
        // BB30A7..BB30C1 chooses another payload for federation/community
        // ownership. Such designs must not confer domestic shipyard authority.
        Id owner_type{};
        if (military && (!design || !Read(design + ent::CShipDesign::ship_owner_type, owner_type))) {
            c.incomplete = true;
            continue;
        }
        if (military && owner_type) continue;
        if (!hull || !Read(hull + 0x9F8, type)) c.incomplete = true;
        else if (type == (military ? cls : Colonizer) && !Contains(c.designs, id)) c.designs.push_back(id);
    }
    std::set<Id> visited;
    for (Id i = 0; i < systems.capacity; ++i) {
        const auto system = systems.At(i);
        Id sid{};
        if (!system || !Is(system + rt::CGalacticObject_owner, country) ||
            !Read(system + rt::CGalacticObject_id, sid) || (sid & rt::TPdxRef_index_mask) != i||
            (system_id!=InvalidId&&system_id!=sid))continue;
        // 970D8D: slot zero is the primary station. An orbital ring or
        // another station can have a different usable native shipyard.
        const auto list = system + ent::CGalacticObject::starbases;
        std::vector<Id> stations;
        if(!ReadIds(list,stations)||stations.size()>4096){c.incomplete=true;continue;}
        for(Id j=0;j<stations.size();++j){
            const auto id=stations[j];
            if(id==InvalidId||(station_id!=InvalidId&&station_id!=id))continue;
            const auto station=Resolve(base,db::CStarbase,rt::CStarbase_id,id);
            starbase::Queues queues;
            if(!visited.insert(id).second||!starbase::EffectiveQueues(base,station,queues)||
               QueueId(api,station)!=queues.ships){c.incomplete=true;continue;}
            if(queues.ships==InvalidId)continue;
            const auto queue=OwnedQueue(base,country,queues.ships);
            if(!queue)continue;
            std::int32_t slots{};
            Id length{};
            std::uint8_t disabled{};
            if(!Read(queue+cq::disabled,disabled)||!Read(queue+cq::simultaneous,slots)||
               !Read(queue+cq::items+rt::CPdxArray_count,length)||length>MaxEntries){
                c.incomplete=true;continue;
            }
            if(disabled||slots<=0)continue;
            c.yards.push_back({id,sid,queues.ships,static_cast<Id>(slots),length,j,queues.shipBased});
        }
        if(!Is(system+rt::CGalacticObject_owner,country)||Resolve(base,db::CGalacticObject,rt::CGalacticObject_id,sid)!=system){
            c.incomplete=true;c.yards.clear();return c;
        }
    }
    return c;
}

bool Payload(Address base, Address action, Id station, Id design, Id species,std::uint8_t cls=Military) noexcept {
    if (species==InvalidId&&cls==7)
        return Pointer(action)==base+0x2599030&&Pointer(action+8)==base+sdk::vt::CShipDesignImplementation&&
            Is(action+8+rt::CShipDesignImplementation_ship_class,cls)&&Is(action+8+rt::CShipDesignImplementation_design,design)&&
            Is(action+0x540,station);
    if (species == InvalidId)
        return OrdinaryPayload(base, action,cls) &&
            Is(action + 8 + rt::CShipDesignImplementation_design, design) && Is(action + 0x540, station);
    return action && Pointer(action) == base + sdk::vt::CBuildableColonyShip &&
        Pointer(action + 8) == base + sdk::vt::CShipDesignImplementation &&
        Is(action + 8 + rt::CShipDesignImplementation_ship_class, Colonizer) &&
        Is(action + 8 + rt::CShipDesignImplementation_design, design) &&
        Is(action + 0x540, station) && Is(action + 0x544, StarbaseTarget) &&
        Pointer(action + DataOffset) == base + action_orders::ColonizationDataTable &&
        Is(action + DataOffset + ent::SColonizationData::species, species);
}

// Keep native calls in trivial stack frames for SEH. The implementation is a
// temporary copy. The command owns the separately allocated game buildable
// until BDC5B0 moves it into the construction queue and nulls command +20.
bool Make(const Api& api, Address base, Id station, Id design, Id species, Command& cmd_view,std::uint8_t cls=Military) noexcept {
    alignas(16) std::byte scratch[rt::CShipDesignImplementation_size]{};
    const auto impl = reinterpret_cast<Address>(scratch);
    const Orbitable target{station};
    const Data data{base + action_orders::ColonizationDataTable,
        Pointer(base + glob::TPdxNullObject_CColonyType_pInstance), species};
    const bool military = species == InvalidId;
    if (military ? !api.create_ship : !data.designation) return false;
    bool initialized{}, made{};
    __try {
        initialized = api.init(impl, design, 0) == impl && Pointer(impl) == base + sdk::vt::CShipDesignImplementation;
        if (initialized && Is(impl + rt::CShipDesignImplementation_design, design) &&
            Is(impl + rt::CShipDesignImplementation_ship_class, military ? cls : Colonizer)) {
            const auto out = military ? api.create_ship(&cmd_view.buildable, &target, impl)
                                      : api.create(&cmd_view.buildable, &target, impl, &data);
            made = out == &cmd_view.buildable &&
                Payload(base, cmd_view.buildable, station, design, species,cls);
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) { made = false; }
    __try {
        if (initialized) api.destroy_impl(impl, 0);
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    return made;
}

struct Probe {
    const Api& api;
    Command command;
    Probe(const Api& functions, Address base, Id country, Id queue) : api(functions) {
        command.vtable = base + cmd::kVtableRva;
        command.country = country;
        command.queue = queue;
    }
    Probe(const Probe&) = delete;
    ~Probe() {
        __try {
            if (command.buildable) api.destroy(&command, 0);
        } __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    std::optional<bool> Valid(void* text=nullptr) const noexcept {
        __try { return api.valid(&command, text); }
        __except (EXCEPTION_EXECUTE_HANDLER) { return {}; }
    }
    bool Measure(Table& cost, std::int64_t& daily, std::int64_t& required, Table* credit=nullptr) const noexcept {
        __try {
            // BDC720 returns only the first amount. Queue construction
            // (89F0B1..89F0C5) retains both sides of a component exchange.
            if(credit){
                const auto exchange=Pointer(Pointer(command.buildable)+0x48);
                reinterpret_cast<void(*)(Address,Table*,Table*,void*)>(exchange)(command.buildable,&cost,credit,nullptr);
            }else api.cost(&command, &cost);
            return api.daily(command.buildable, &daily, nullptr) == &daily &&
                api.required(command.buildable, &required, nullptr) == &required;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    bool ExecuteOnce(Id& id) noexcept {
        __try { return api.execute(&command, &id) == &id && !command.buildable && id != InvalidId; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
};

bool Quote(Address base, Id country, const Probe& probe, Json& row, bool platformRefit=false) {
    const auto database = Pointer(base + glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    Id n{};
    if (!database || !Read(database + rt::TGameDatabase_count, n) || !n || n > MaxEntries) return false;
    const auto defs = Pointer(database + rt::TGameDatabase_items);
    const auto empire = Resolve(base, db::CCountry, rt::CCountry_id, country);
    if (!defs || !empire) return false;
    std::vector<std::int64_t> amounts(n);
    Table table(base, amounts.data(), n);
    std::vector<std::int64_t> offset(platformRefit?n:0);
    Table credit(base,offset.data(),platformRefit?n:0);
    if(platformRefit&&(Pointer(probe.command.buildable)!=base+0x2598ed0||Pointer(base+0x2598ed0+0x48)!=base+0xc1bd10||
        Pointer(base+0x89f0c5)!=0x8a09358b484850ffULL||Pointer(base+0x89f1d6)!=0x8b48c0ff49012948ULL||
        Pointer(base+0x89f2f6)!=0x8b48c0ff49012948ULL||!Is(base+0x277cc68,std::int64_t{-100000})))return false;
    std::int64_t daily{}, required{};
    if (!probe.Measure(table, daily, required,platformRefit?&credit:nullptr) || table.holder != &table.storage || table.allocator != &table.stack ||
        table.storage.values != amounts.data() || table.storage.count != n || table.storage.capacity != n ||
        Pointer(base + glob::TGameDatabase_CStrategicResourceDatabase_pInstance) != database ||
        Pointer(database + rt::TGameDatabase_items) != defs || !Is(database + rt::TGameDatabase_count, n)) return false;
    const auto economy = Pointer(empire + ent::CCountry::type + 0x18);
    const auto storage = economy ? Pointer(economy + 0x28) : 0;
    const auto stock = storage ? Pointer(storage) : 0;
    bool known = stock && Is(storage + 0xc, n);
    Json cost = Json::object(), missing = Json::object(), raw=Json::object();
    Json effective=nullptr;
    if(platformRefit){
        if(credit.holder!=&credit.storage||credit.allocator!=&credit.stack||credit.storage.values!=offset.data()||
           credit.storage.count!=n||credit.storage.capacity!=n)return false;
        row["component_cost_raw"]=Json::object();
        row["component_credit_raw"]=Json::object();
        row["projected_queue_back_raw"]=Json::object();
    }
    std::set<std::string> seen;
    for (Id i = 0; i < n; ++i) {
        const auto key = engine::DefinitionKey(Pointer(defs + i * sizeof(Address)));
        if (key.empty() || !seen.insert(key).second) return false;
        if(platformRefit){
            // 89F1C0..89F216 and 89F2E0..89F336 subtract in both
            // directions, clamp positives to zero and negate. Do this
            // independently per child and resource before aggregation.
            if(amounts[i]<0||offset[i]<0)return false;
            if(amounts[i])row["component_cost_raw"][key]=std::to_string(amounts[i]);
            if(offset[i])row["component_credit_raw"][key]=std::to_string(offset[i]);
            if(offset[i]>amounts[i])row["projected_queue_back_raw"][key]=std::to_string(offset[i]-amounts[i]);
            amounts[i]=amounts[i]>offset[i]?amounts[i]-offset[i]:0;
        }
        if (!amounts[i]) continue;
        raw[key]=std::to_string(amounts[i]);
        cost[key] = static_cast<double>(amounts[i]) / Scale;
        if (!known || amounts[i] < 0) continue;
        std::int64_t available{};
        // Keep ordinary yard enumeration cheap. Only research-priced designs
        // need a projected bank read for their deficit calculation.
        if (key=="physics_research" || key=="society_research" || key=="engineering_research") {
            if (effective.is_null()) effective=charge::Read(base,Pointer(base+glob::g_CurrentGameState),country).balances;
            if (!effective.contains(key)) { known=false; continue; }
            available=effective.at(key).get<std::int64_t>();
        } else if (!Read(stock + i * sizeof(available), available)) { known=false; continue; }
        if (available < amounts[i]) {
            const auto diff = static_cast<std::uint64_t>(amounts[i]) - static_cast<std::uint64_t>(available);
            missing[key] = static_cast<double>(diff) / Scale;
        }
    }
    row["effective_cost"] = std::move(cost);
    row["cost_scope"]="native_single_ship_at_specified_yard";
    row["cost_complete"]=seen.size()==n;
    row["cost_raw"]=std::move(raw);
    row["cost_incomplete_reasons"]=Json::array();
    row["resource_deficit"] = known ? std::move(missing) : Json(nullptr);
    row["daily_progress"] = static_cast<double>(daily) / Scale;
    row["work_required"] = static_cast<double>(required) / Scale;
    if (required >= 0 && daily > 0)
        row["estimated_days"] = std::ceil(static_cast<double>(required) / static_cast<double>(daily));
    return true;
}

std::string Assess(Address base, Id country, const Yard& yard, Id design_id, Id species,
                   Probe& probe, Json& row,std::uint8_t cls=Military) {
    const auto design = Resolve(base, db::CShipDesign, rt::CShipDesign_id, design_id);
    const auto stage = design ? Pointer(design + rt::CShipDesign_stages) : 0;
    const auto hull = stage ? Pointer(stage + rt::CShipGrowthStage_ship_size) : 0;
    const bool military = species == InvalidId;
    const auto species_name = military ? std::string{} : colonization::SpeciesName(base, species);
    row.update({{"country_id", country}, {"starbase_id", yard.starbase}, {"system_id", yard.system},
        {"queue_id", yard.queue}, {"shipyard_slots", yard.slots}, {"queue_length", yard.length},
        {"design_id", design_id}, {"species_id", species}, {"estimated_days", nullptr},
        {"species_name", species_name.empty() ? Json(nullptr) : Json(species_name)},
        {"can_build", nullptr}, {"resource_deficit", nullptr}, {"effective_cost", nullptr}});
    row["cost_complete"]=false;
    row["cost_incomplete_reasons"]=Json::array({"native_buildable_quote_missing"});
    row["role"] = military ? OrdinaryRole(cls) : "colonizer";
    row["system_station_index"]=yard.stationIndex;
    row["queue_source"]=yard.carrier?"station_ship":"starbase_shipyard";
    if (military) {
        row.erase("species_id");
        row.erase("species_name");
        row["ship_class"] = cls;
        const auto role = design ? engine::String(design + ent::CShipDesign::role) : std::string{};
        row["design_role"] = role.empty() ? Json(nullptr) : Json(role);
    }
    engine::Describe(base, hull ? engine::DefinitionKey(hull) : "", row);
    if (design && engine::semantic_detail::Profile(base)) {
        const auto name = engine::PersistentName(base, design + ent::CShipDesign::name);
        if (!name.empty()) row["display_name"] = name;
    }
    auto finish = [&](const char* status, std::optional<bool> can_build) {
        row["can_build"] = can_build ? Json(*can_build) : Json(nullptr);
        row["availability"] = row["can_build"];
        row["requirements"] = {{"native_command_valid", row["can_build"]}};
        if (!military) row["requirements"]["eligible_species"] = true;
        row["unavailable_reason"] = can_build.value_or(false) ? Json(nullptr) : Json(status);
        return std::string(status);
    };
    if (!hull || !Make(probe.api, base, yard.starbase, design_id, species, probe.command,cls))
        return finish("unavailable_action", {});
    const auto valid = probe.Valid();
    const auto measured = Quote(base, country, probe, row);
    if (!valid) return finish("unavailable_action", {});
    if (!*valid) {
        design_reason::NativeText why(base);
        if(auto* text=why.output();text&&probe.Valid(text)==false)why.report(row);
        return finish(measured&&!row["resource_deficit"].empty()?"insufficient_resources":"invalid_construction",false);
    }
    if(!measured)return finish("unavailable_action",{});
    return finish("ok", true);
}

Address Item(Address base, Id id) noexcept {
    return Resolve(base, db::CConstructionQueueItem, 8, id);
}

template<typename T>
bool Matches(Address base, const T& order, Address item) noexcept {
    return item && Is(item + qi::queue, order.queue) && Is(item + qi::paying_country, order.country) &&
        Payload(base, Pointer(item + qi::back), order.starbase, order.design, order.species,order.ordinaryClass);
}

// Read-only observer. Keep full IDs in plugin memory, never CShip / command
// pointers. When the order is discarded its weak registration expires too.
using SetData = void (*)(Address, Address);
std::atomic<SetData> original{};
std::atomic<Address> installed{};
std::atomic<bool> enabled{};
using CreateShip = Address (*)(Address, Address, Address);
std::atomic<CreateShip> original_ship{};
std::atomic<bool> ship_enabled{};
std::array<std::atomic<std::weak_ptr<Launch>>,512> deliveries{};
std::atomic_size_t deliveryCount{};

bool Watch(const std::shared_ptr<Launch>& record) noexcept {
    for (size_t i=0;i<deliveries.size();++i) {
        auto& slot=deliveries[i];
        auto prior = slot.load();
        if (prior.expired() && slot.compare_exchange_strong(prior, std::weak_ptr<Launch>{record})){
            auto limit=deliveryCount.load();
            while(limit<=i&&!deliveryCount.compare_exchange_weak(limit,i+1)){}
            return true;
        }
    }
    return false;
}

void Observe(Address base, Address caller, Address ship, Address data) noexcept {
    if (!base || caller != base + DeliveryCaller + 5 || !ship || data < DataOffset) return;
    Frame frame(base);
    frame.paired=Is(frame.idler+rt::CGameIdler_is_multiplayer,std::uint8_t{1});
    // Delivery itself runs inside the tick (2EE319..2EEDCD). The external
    // no-busy gate applies to probes / commands, not this read-only callback.
    if (!frame.SinglePlayer()) return;
    Id id{};
    if (!Read(ship + rt::CShip_id, id) || Resolve(base, db::CShip, rt::CShip_id, id) != ship) return;
    const auto species = action_orders::ColonizingSpecies(base, ship);
    if (species == InvalidId) return;
    const auto end=deliveryCount.load();
    for (size_t i=0;i<end;++i) {
        const auto watch = deliveries[i].load().lock();
        if (!watch || watch->paired!=frame.paired || watch->military || watch->species != species) continue;
        const auto id_item = watch->item.load();
        if (id_item == InvalidId) continue;
        const auto item = Item(base, id_item);
        if (!item || Pointer(item + qi::back) != data - DataOffset || !Matches(base, *watch, item)) continue;
        Id expected = InvalidId;
        if (!watch->ship.compare_exchange_strong(expected, id) && expected != id) watch->ambiguous = true;
    }
}

// C174DF creates CShip, C174F2 assigns this buildable's own SColonizationData,
// then C175AB attaches it to its fleet. Never infer the fleet inside the hook.
void OnDelivery(Address ship, Address data) {
    const auto caller = reinterpret_cast<Address>(_ReturnAddress());
    original.load()(ship, data);
    if (enabled.load()) Observe(installed.load(), caller, ship, data);
}

// C16087 passes &CBuildableShip::implementation in RDX to C126C0.
// Observe only this caller. C174DF (colony), C150AD (reinforcement) and
// non-country factories also use C126C0 but must never satisfy these orders.
void ObserveShip(Address base, Address caller, Address country, Address impl, Address ship) noexcept {
    Frame frame(base);
    frame.paired=Is(frame.idler+rt::CGameIdler_is_multiplayer,std::uint8_t{1});
    const bool platform=caller==base+0xc18c16;
    if (!base || (!platform&&caller != base + ShipCaller + 5) || !ship || impl < 8 || !frame.SinglePlayer()) return;
    Id id{}, owner{};
    if (!Read(ship + rt::CShip_id, id) || Resolve(base, db::CShip, rt::CShip_id, id) != ship ||
        !Read(country + rt::CCountry_id, owner) || Resolve(base, db::CCountry, rt::CCountry_id, owner) != country) return;
    const auto end=deliveryCount.load();
    for (size_t i=0;i<end;++i) {
        const auto watch = deliveries[i].load().lock();
        if (!watch || watch->paired!=frame.paired || !watch->military || watch->country != owner ||
            platform!=(watch->ordinaryClass==7)) continue;
        const auto item = Item(base, watch->item.load());
        if (!item || Pointer(item + qi::back) != impl - 8 || !Matches(base, *watch, item)) continue;
        Id expected = InvalidId;
        if (!watch->ship.compare_exchange_strong(expected, id) && expected != id) watch->ambiguous = true;
    }
}

Address OnShipDelivery(Address country, Address impl, Address orbitable) {
    const auto caller = reinterpret_cast<Address>(_ReturnAddress());
    const auto ship = original_ship.load()(country, impl, orbitable);
    if (ship_enabled.load()){
        const auto image=installed.load();
#ifdef M56_PRODUCTION
        if(caller==image+0xC150B2)design_delivery::Observe(image,caller,country,impl,ship);
        else
#endif
            ObserveShip(image,caller,country,impl,ship);
    }
    return ship;
}

#ifdef M56_PRODUCTION
using TemplateAttach=void(*)(Address,Address,Address);
std::atomic<TemplateAttach> original_template_attach{};
std::atomic_bool template_attach_enabled{};
constexpr Address TemplateAttachRva=0xF7A6F0;
constexpr Address PresentRva=0xD78C80,GoalRva=0xF40B40,JoinRva=0xD85BD0,MergeRva=0xDA2D90;
using PresentShips=Id(*)(Address,Address,std::uint8_t);
using DesiredShips=Id(*)(Address,Address);
using JoinShip=std::uint8_t(*)(Address,Address,std::uint8_t,Id);
using MergeShips=void(*)(Address,Address);
std::atomic<PresentShips> original_present{};
std::atomic<DesiredShips> original_goal{};
std::atomic<JoinShip> original_join{};
std::atomic<MergeShips> original_merge{};
std::atomic_bool present_enabled{},goal_enabled{};
void RunShipMerge(Address from,Address into,design_delivery::MergeScope* sample){
    const auto previous=design_delivery::mergeScope;
    const auto comparison=design_delivery::merging;
    design_delivery::mergeScope=sample;
    design_delivery::merging={};
    __try {original_merge.load()(from,into);}
    __finally {design_delivery::mergeScope=previous;design_delivery::merging=comparison;}
}
void OnShipMerge(Address from,Address into){
    auto sample=design_delivery::BeforeMerge(installed.load(),from,into);
    RunShipMerge(from,into,sample.source==InvalidId?nullptr:&sample);
}
// Read native return values at the two merge call sites. Do not replay
// either lookup, modify the game's branch or synthesize an extra order.
Id OnPresentShips(Address members,Address impl,std::uint8_t include){
    const auto caller=reinterpret_cast<Address>(_ReturnAddress());
    const auto result=original_present.load()(members,impl,include);
    if(caller==installed.load()+0xDA30BE&&design_delivery::comparisonObserver.load())
        design_delivery::MergeCount(members,impl,include,result);
    return result;
}
Id OnDesiredShips(Address model,Address impl){
    const auto caller=reinterpret_cast<Address>(_ReturnAddress());
    const auto result=original_goal.load()(model,impl);
    if(caller==installed.load()+0xDA30D7&&design_delivery::comparisonObserver.load())
        design_delivery::MergeGoal(model,impl,result);
    return result;
}
std::uint8_t RunShipJoin(Address fleet,Address ship,std::uint8_t flags,Id mode,design_delivery::JoinTrace* sample){
    const auto previous=design_delivery::joining;
    design_delivery::joining=sample;
    std::uint8_t result{};
    __try {result=original_join.load()(fleet,ship,flags,mode);}
    __finally {design_delivery::joining=previous;}
    return result;
}
std::uint8_t OnShipJoin(Address fleet,Address ship,std::uint8_t flags,Id mode){
    using Source=design_delivery::JoinSource;
    const auto image=installed.load();
    const auto caller=reinterpret_cast<Address>(_ReturnAddress())-image;
    Source source=Source::Other;
    if(design_delivery::joinObserver.load()){
        switch(caller){
        case 0xDA3100:source=Source::Merge;break;
        case 0xC151BB:source=Source::Delivery;break;
        case 0xC15E04:source=Source::DirectDelivery;break;
        case 0xB652D7:source=Source::Surplus;break;
        case 0xB5929B:source=Source::Split;break;
        case 0xB5B73D:source=Source::Transfer;break;
        }
    }
    if(source==Source::Other&&!design_delivery::joining)return original_join.load()(fleet,ship,flags,mode);
    auto sample=design_delivery::BeforeJoin(image,source,fleet,ship,flags,mode);
    const auto result=RunShipJoin(fleet,ship,flags,mode,sample.item?&sample:nullptr);
    if(sample.item)design_delivery::AfterJoin(image,sample,result);
    return result;
}
template<class Fn>
bool InstallQuantityReader(Address target,Fn detour,std::atomic<Fn>& originalFn) noexcept {
    void* next{};
    auto* entry=reinterpret_cast<void*>(target);
    if(MH_CreateHook(entry,reinterpret_cast<void*>(detour),&next)!=MH_OK||!next)return false;
    originalFn.store(reinterpret_cast<Fn>(next));
    return MH_EnableHook(entry)==MH_OK;
}
using TargetAssignment=Address(*)(Address,Id);
std::atomic<TargetAssignment> original_target{};
Address OnTargetAssignment(Address impl,Id requested){
    const auto image=installed.load();
    const auto caller=reinterpret_cast<Address>(_ReturnAddress());
    auto sample=design_delivery::BeforeTarget(image,caller,impl,requested);
    const auto result=original_target.load()(impl,requested);
    if(sample.world)design_delivery::AfterTarget(image,impl,sample);
    return result;
}
using TemplateAdd=Address(*)(Address,Address,Id);
using TemplateRemove=Address(*)(Address,Address);
using TemplateOverwrite=Address(*)(Address);
constexpr Address TemplateOverwriteRva=0xB65340;
std::atomic<TemplateOverwrite> original_template_overwrite{};
Address OnTemplateOverwrite(Address command){
    const auto image=installed.load();
    std::vector<design_delivery::Overwrite> samples;
    if(design_delivery::overwriteObserver.load()){
        try {design_delivery::BeforeOverwrite(image,command,samples);}catch(...){samples.clear();}
    }
    const auto result=original_template_overwrite.load()(command);
    if(!samples.empty())try {design_delivery::AfterOverwrite(image,samples);}catch(...){}
    return result;
}
constexpr Address TemplateAddRva=0xF3F5A0,TemplateRemoveRva=0xF3FDE0;
std::atomic<TemplateAdd> original_template_add{};
std::atomic<TemplateRemove> original_template_remove{};
// Keep the caller's return register intact. IsValid and Execute remain
// entirely native, including every iteration of a player's multi-edit.
Address OnTemplateAdd(Address model,Address impl,Id amount){
    const auto image=installed.load();
    const auto sample=design_delivery::addObserver.load()?design_delivery::BeforeWrite(
        image,reinterpret_cast<Address>(_ReturnAddress()),model,impl,amount,true):design_delivery::Write{};
    const auto result=original_template_add.load()(model,impl,amount);
    design_delivery::AfterWrite(image,sample);
    return result;
}
Address OnTemplateRemove(Address model,Address impl){
    const auto image=installed.load();
    const auto sample=design_delivery::removeObserver.load()?design_delivery::BeforeWrite(
        image,reinterpret_cast<Address>(_ReturnAddress()),model,impl,1,false):design_delivery::Write{};
    const auto result=original_template_remove.load()(model,impl);
    design_delivery::AfterWrite(image,sample);
    return result;
}
void RunTemplateAttach(Address manager,Address fleet,Address ship,const design_delivery::NativeAttach* sample){
    const auto previous=design_delivery::edge;
    design_delivery::edge=sample;
    __try {original_template_attach.load()(manager,fleet,ship);}
    __finally {design_delivery::edge=previous;}
}
void OnTemplateAttach(Address manager,Address fleet,Address ship) {
    const auto caller=reinterpret_cast<Address>(_ReturnAddress());
    const auto image=installed.load();
    design_delivery::NativeAttach sample;
    if(template_attach_enabled.load()&&caller==image+0xD86468){
        try {sample=design_delivery::BeforeNativeAttach(image,manager,fleet,ship);}catch(...){}
    }
    RunTemplateAttach(manager,fleet,ship,sample.item?&sample:nullptr);
    if(sample.item)try {design_delivery::AfterNativeAttach(image,sample);}catch(...){}
}
#endif

struct Hull { Id ship, fleet; };
std::optional<std::vector<Hull>> Roster(Address base, const Order& order) {
    const auto country = Resolve(base, db::CCountry, rt::CCountry_id, order.country);
    if (!country) return {};
    const auto owned = country + ent::CCountryFleetsManager::owned_fleets;
    const auto rows = Pointer(owned);
    Id n{};
    if (!Read(owned + 0xc, n) || n > MaxEntries || (!rows && n)) return {};
    std::vector<Hull> result;
    for (Id i = 0; i < n; ++i) {
        Id fleet_id{}, controller{};
        if (!Read(rows + i * 0x20 + ent::CCountryFleetsManager_SOwnedFleetEntry::fleet, fleet_id)) return {};
        if (fleet_id == InvalidId) continue;
        const auto fleet = Resolve(base, db::CFleet, rt::CFleet_id, fleet_id);
        std::uint8_t type{};
        if (!fleet || !Read(fleet + 0x448, controller) || !Read(fleet + ent::CFleet::ship_class, type)) return {};
        if (controller != order.country || type != (order.military ? order.ordinaryClass : Colonizer) ||
            !Is(fleet + 0x44c, order.country)) continue;
        const auto ids = Pointer(fleet + ent::CFleet::ships);
        Id count{};
        if (!Read(fleet + ent::CFleet::ships + 0xc, count) || count > MaxEntries || (!ids && count)) return {};
        for (Id j = 0; j < count; ++j) {
            Id id{};
            if (!Read(ids + j * sizeof(Id), id)) return {};
            const auto ship = Resolve(base, db::CShip, rt::CShip_id, id);
            if (!ship || !Is(ship + ent::CShip::fleet, fleet_id)) return {};
            if (!Is(ship + ent::CShip::ship_design_implementation + rt::CShipDesignImplementation_design,
                    order.design)) continue;
            if (order.military) {
                if (!Is(ship + ent::CShip::ship_design_implementation + rt::CShipDesignImplementation_ship_class,
                    order.ordinaryClass)) continue;
            } else if (action_orders::ColonizingSpecies(base, ship) != order.species) continue;
            result.push_back({id, fleet_id});
        }
        if(!Is(fleet+ent::CFleet::ships+0xc,count)||Pointer(fleet+ent::CFleet::ships)!=ids||
           !Is(fleet+0x448,order.country)||!Is(fleet+0x44c,order.country))return {};
    }
    if (!Is(owned + 0xc, n) || Pointer(owned) != rows) return {};
    return result;
}

std::string Recheck(Address base, Order& order, Json& receipt) {
    if (!order.submitted || order.item == InvalidId || Contains(order.previous_items, order.item) || order.conflict)
        return "outcome_unknown";
    const auto queue = OwnedQueue(base, order.country, order.queue);
    std::vector<Id> ids;
    const bool queueReadable=queue&&ReadIds(queue+cq::items,ids);
    // A station can change its effective queue after the ship was launched.
    // Only the original full item callback can bridge that transition.
    if (!queueReadable&&(!order.launch||order.launch->ship.load()==InvalidId))return "awaiting_readback";
    const auto item = Item(base, order.item);
    if (queueReadable&&Contains(ids, order.item)) {
        receipt["queue_item_missing"]=false;
        if (!item) return "awaiting_readback";
        if (!Matches(base, order, item)) {
            order.conflict = true;
            receipt["reason"] = "queue_item_identity_conflict";
            return "outcome_unknown";
        }
        order.observed = true;
        receipt["queue_item_id"] = order.item;
        receipt["reason"] = nullptr;
        std::int64_t done{}, needed{};
        if (Read(item + qi::progress, done) && Read(item + qi::progress_needed, needed) &&
            done >= 0 && needed > 0) {
            receipt["work_done"] = static_cast<double>(done) / Scale;
            receipt["work_required"] = static_cast<double>(needed) / Scale;
            receipt["progress_raw"]=std::to_string(done);
            receipt["progress_needed_raw"]=std::to_string(needed);
            receipt["progress"] = std::min(1.0, static_cast<double>(done) / static_cast<double>(needed));
        }
        return "queued";
    }
    if (item) return "awaiting_readback";
    if(queueReadable&&order.observed)receipt["queue_item_missing"]=true;
    // Disappearance, a matching ship in this system, or a corrected fleet
    // count cannot prove delivery. Another yard, an event or cancellation can
    // produce exactly those changes. Require the native completion callback.
    // A failed first queue read must not suppress a later exact native birth.
    // The two delivery observers store the ship only while the full item id,
    // queue, payer and buildable pointer still resolve to this watch.
    if (!order.launch || order.launch->ambiguous.load() || order.launch->item.load()!=order.item ||
        order.launch->country!=order.country||order.launch->queue!=order.queue||
        order.launch->starbase!=order.starbase||order.launch->design!=order.design||
        order.launch->species!=order.species||order.launch->military!=order.military||order.launch->ordinaryClass!=order.ordinaryClass)
        return "outcome_unknown";
    const auto launched = order.launch->ship.load();
    if (launched == InvalidId || Contains(order.previous_ships, launched)) {
        receipt["reason"] = "delivery_identity_unconfirmed";
        return "outcome_unknown";
    }
    const auto roster = Roster(base, order);
    if (!roster) return "awaiting_readback";
    for (const auto& hull : *roster) {
        if (hull.ship != launched) continue;
        if(order.launch->ambiguous.load()||order.launch->ship.load()!=launched)return "outcome_unknown";
        if (!order.observed) {
            receipt["queue_item_witness"]="matched_native_delivery_callback";
            receipt["recovered_from_unknown"]=true;
        }
        receipt["queue_item_id"]=order.item;
        receipt["completion_basis"]="native_delivery_and_owned_ship_roster";
        order.ship = hull.ship;
        order.fleet = hull.fleet;
        receipt["ship_id"] = order.ship;
        receipt["fleet_id"] = order.fleet;
        receipt["delivery_confirmed"] = true;
        receipt["completion_confirmed"]=receipt["readback_confirmed"]=true;
        receipt["progress"] = 1.0;
        receipt["reason"] = nullptr;
        order.launch.reset();
        return "completed";
    }
    return "awaiting_readback";
}

// Build the game's owning command. Only the payload, allocated by the
// native buildable factory, moves out of Probe. Its SP header never leaves.
bool Detach(Address base,Probe& probe,Address& command) noexcept {
    __try{
        command=reinterpret_cast<Address(*)()>(base+cmd::kFactoryRva)();
        auto out=reinterpret_cast<Command*>(command);
        if(!out||out->vtable!=base+cmd::kVtableRva||out->sender!=InvalidId||out->buildable||
           out->country!=InvalidId||out->queue!=InvalidId||out->state)return false;
        out->country=probe.command.country;out->queue=probe.command.queue;
        out->buildable=probe.command.buildable;probe.command.buildable=0;
        return probe.api.valid(out,nullptr);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
std::string SubmitOnce(const Api& api, const Frame& frame, Id country, const std::vector<Id>& eligible,
                       Id starbase, Id design, Id species, Order& order, Json& receipt, bool military = false,Address* paired=nullptr,std::uint8_t cls=Military) {
    if(frame.paired!=(paired!=nullptr)||(military?!StandardHull(cls):cls!=0))return "unavailable_action";
    if (order.submitted) return "outcome_unknown";
    if (starbase == InvalidId || design == InvalidId || (species == InvalidId) != military) return "invalid_request";
    if (!military && !Contains(eligible, species)) return "invalid_species";
    const auto observer = military ? MilitaryDeliveryAvailable : DeliveryHookAvailable;
    const auto base = frame.base;
    const auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    if (!authority::Actor(base,country,actor)) return "unavailable_action";
    const auto requested=design;
    const bool tracked=receipt.contains("build_token");
    if (tracked) {
        design=designs::ResolveBuild(base,country,starbase,species,requested,receipt);
        if (design==InvalidId) return "invalid_target";
    }
    const auto catalog = Enumerate(api, base, country, eligible, starbase, design, species, military,cls);
    if (catalog.Size() != 1) {
        const bool missing=catalog.designs.empty();
        receipt.update({{"design_ref_state",catalog.incomplete?"readback_incomplete":
            missing?"not_current_or_wrong_class":"current"},{"design_ref_unverified",missing},
            {"requested_design_id",requested},{"automatic_rebind",false},
            {"reason",catalog.incomplete?"readback_incomplete":missing?"design_not_current_or_wrong_class":
             catalog.yards.empty()?"shipyard_unavailable":"yard_or_species_ambiguous"}});
        return catalog.incomplete ? "unavailable_action" : "invalid_target";
    }
    const auto& yard = catalog.yards.front();
    Probe probe(api, base, country, yard.queue);
    const auto status = Assess(base, country, yard, design, species, probe, receipt,cls);
    if (status != "ok") return status;
    if (receipt.contains("previous_effective_cost")) {
        if (receipt.at("previous_effective_cost")!=receipt.at("effective_cost")) {
            receipt.update({{"automatic_rebind",false},{"design_ref_state","shipyard_price_changed"},
                {"design_ref_unverified",true},{"reason","fresh_quote_required"}});
            return "invalid_target";
        }
        Json again=Json::object();
        if (designs::ResolveBuild(base,country,starbase,species,requested,again)!=design)
            return "unavailable_action";
    }
    Order pending;
    pending.country = country;
    pending.starbase = starbase;
    pending.design = design;
    pending.species = species;
    pending.military = military;pending.ordinaryClass=cls;
    pending.queue = yard.queue;
    pending.system = yard.system;
    const auto station = Resolve(base, db::CStarbase, rt::CStarbase_id, starbase);
    const auto queue = OwnedQueue(base, country, yard.queue);
    const auto roster = Roster(base, pending);
    if (!station || !queue || !roster || QueueId(api, station) != yard.queue ||
        !ReadIds(queue + cq::items, pending.previous_items)) return "unavailable_action";
    for (const auto& hull : *roster) pending.previous_ships.push_back(hull.ship);
    // Reserve before executing anything irreversible. If no watch is available
    // callers may still inspect prices but cannot create an untrackable order.
    pending.launch = std::make_shared<Launch>(pending);
    if (!observer() || !Watch(pending.launch)) {
        receipt["reason"] = "delivery_observer_unavailable";
        return "unavailable_action";
    }
    const auto valid = probe.Valid();
    const auto system = Resolve(base, db::CGalacticObject, rt::CGalacticObject_id, yard.system);
    const auto design_object = Resolve(base, db::CShipDesign, rt::CShipDesign_id, design);
    if (!valid || !frame.Safe() || !authority::Actor(base,country,actor) || !observer() || OwnedQueue(base, country, yard.queue) != queue ||
        !system || !Is(system + rt::CGalacticObject_owner, country) ||
        !design_object || (military && !Is(design_object + ent::CShipDesign::ship_owner_type, Id{})) ||
        Resolve(base, db::CStarbase, rt::CStarbase_id, starbase) != station || QueueId(api, station) != yard.queue ||
        !Payload(base, probe.command.buildable, starbase, design, species,cls)) return "unavailable_action";
    if (!*valid) return "invalid_construction";
    Json finalQuote=Json::object();
    if(!Quote(base,country,probe,finalQuote)||finalQuote.at("cost_raw")!=receipt.at("cost_raw")||
       !frame.Safe()||!authority::Actor(base,country,actor)||!probe.Valid().value_or(false)){
        receipt["reason"]="final_build_quote_or_legality_changed";
        return "unavailable_action";
    }
    if(paired){
        if(*paired||pending.previous_items.size()>=4096||!receipt.at("cost_raw").is_object()||
           !receipt.at("resource_deficit").is_object()||!receipt.at("resource_deficit").empty()||
           !Detach(base,probe,*paired))return "unavailable_action";
        return "prepared";
    }
    const auto before=charge::Read(base,frame.state,country);
    if (!frame.Safe() || !authority::Actor(base,country,actor)) return "unavailable_action";
    order = std::move(pending);
    order.submitted = true; // no retries, including exception or uncertain native return
    const auto confirmed = probe.ExecuteOnce(order.item);
    order.launch->item.store(order.item);
    const auto after=frame.Safe() && authority::Actor(base,country,actor)
        ? charge::Read(base,frame.state,country) : charge::Snapshot{};
    receipt.update(charge::Compare(before,after,receipt.at("cost_raw"),true,true));
    if (!confirmed) {
        receipt["reason"] = "native_enqueue_unconfirmed";
        return "outcome_unknown";
    }
    receipt["queue_item_id"] = order.item;
    receipt["delivery_observer"] = static_cast<bool>(order.launch);
    if (!frame.Safe() || Recheck(base, order, receipt) != "queued") return "outcome_unknown";
    receipt["queue_item_confirmed"]=true;
#ifdef M56_PRODUCTION
    const auto paid=ai_player::starbase::Reserved(base,Item(base,order.item));
    const auto debit=charge::Compare(before,after,paid,true,true);
    const bool matched=debit.at("charge_matches_quote")==true;
    receipt.update({{"reserved_resources_raw",paid},{"charge_confirmed",matched},
                    {"charge_raw",matched?paid:Json(nullptr)},{"charge_count",matched?Json(paid.empty()?0:1):Json(nullptr)}});
#endif
    return "ok";
}

} // namespace

bool Available(Address base) noexcept {
    if (!base) return false;
    const auto command = base + cmd::kVtableRva;
    const auto payload = base + sdk::vt::CBuildableColonyShip;
    return Pointer(command) == base + DestroyCmd &&
        Pointer(command + 8 * 8) == base + Check && Pointer(command + 9 * 8) == base + 0xBDC470 &&
        Pointer(base + sdk::vt::CShipDesignImplementation) == base + DestroyImpl &&
        Pointer(base + DestroyImpl) == 0x83485708245c8948ULL &&
        Pointer(base + DestroyCmd) == 0x83485708245c8948ULL &&
        Pointer(payload) == base + 0xC17170 && Pointer(payload + 4 * 8) == base + 0xC17410 &&
        Pointer(payload + 9 * 8) == base + 0xC1D130 &&
        Pointer(payload + 10 * 8) == base + Daily && Pointer(payload + 11 * 8) == base + Required &&
        (Pointer(base + Check) == 0x8d4860ec83485540ULL ||
         (pairedCheck.load()&&Pointer(base+Check)==pairedCheck.load())) &&
        Pointer(base + 0xC1D130) == 0x54894818245c8948ULL &&
        Pointer(base + Daily) == 0x548948182444894cULL &&
        Pointer(base + Required) == 0x74894810245c8948ULL &&
        Pointer(base + fn::CShipDesignImplementation_Ctor) == 0x74894810245c8948ULL &&
        Pointer(base + fn::CStarbase_GetShipsBuildQueueRef) == 0x74894808245c8948ULL &&
        Pointer(base + fn::NConstruction_CreateColonyShipBuildable) == 0x4c894810245c8948ULL &&
        Pointer(base + 0xDF1F65) == 0x000009f885b60f41ULL &&
        Pointer(base + Execute) == 0x57565520245c8948ULL &&
        Pointer(base + Cost) == 0x8d4860ec83485540ULL &&
        Calls(base, 0xDF4DC2, 0xDF1C90) && Calls(base, 0xBDDDFC, fn::NConstruction_CreateColonyShipBuildable) &&
        Calls(base, 0xBB3456, 0xC170E0) && Calls(base, 0xC17118, 0xC1E380) &&
        Pointer(base + 0xC17140) == 0x000570838910478bULL &&
        Calls(base, 0x89E6AE, 0x89F080) && Calls(base, 0x89F3E0, 0x8E1B00) &&
        Calls(base, 0xBDC452, 0xBDC7E0) && Calls(base, 0xBDC479, Execute) && Calls(base, 0xBDC6E6, 0x89E550);
}

bool DeliveryHookAvailable() noexcept { return enabled.load(); }

bool MilitaryDeliveryAvailable() noexcept { return ship_enabled.load(); }

bool MilitaryPayload(Address base, Address buildable) noexcept {
    return OrdinaryPayload(base,buildable,Military);
}
bool OrdinaryPayload(Address base,Address buildable,std::uint8_t cls) noexcept {
    // 4.6.2 E0071A and E045BB test the constructor and scientist
    // runtime classes. No name or localized label confers this authority.
    if(!StandardHull(cls))return false;
    // D7BE36 -> 3D325C enum/token table; the exact lexer registrations
    // at 1AB39D and 1BE4B1 name military_special and cultural_envoy.
    if((cls==11&&(!Is(base+0x3d325c+11*4,Id{0x3d31f3})||!Is(base+0x3d31f4,Id{0x3adc})||
                 !Is(base+0x1ab3a5,Id{0x3adc})))||
       (cls==14&&(!Is(base+0x3d325c+14*4,Id{0x3d3214})||!Is(base+0x3d3215,Id{0x4710})||
                 !Is(base+0x1be4b9,Id{0x4710}))))return false;
    Id design{}, station{};
    return buildable && Pointer(buildable) == base + BuildableShip &&
        Pointer(buildable + 8) == base + sdk::vt::CShipDesignImplementation &&
        Is(buildable + 8 + rt::CShipDesignImplementation_ship_class, cls) &&
        Read(buildable + 8 + rt::CShipDesignImplementation_design, design) && design != InvalidId &&
        Read(buildable + 0x540, station) && station != InvalidId && Is(buildable + 0x544, StarbaseTarget) &&
        Is(buildable + 0x548, std::uint8_t{});
}

bool MilitaryAvailable(Address base) noexcept {
    const auto payload = base + BuildableShip;
    return Available(base) && Pointer(payload) == base + 0x9D8CC0 &&
        Pointer(payload + 4 * 8) == base + 0xC16070 && Pointer(payload + 9 * 8) == base + 0xC1D130 &&
        Pointer(payload + 10 * 8) == base + Daily && Pointer(payload + 11 * 8) == base + Required &&
        Is(base + 0x3D325C, Id{0x3D3250}) && Pointer(base + 0x3D3250) == 0xc4834800002ddfb8ULL &&
        Pointer(base + fn::NConstruction_CreateShipBuildable) == 0x74894808245c8948ULL &&
        Calls(base, 0xBB31D6, 0xBB3470) && Pointer(base + 0xBB31DB) == 0x49019e605e058d48ULL &&
        Calls(base, 0xCCBFFE, fn::NConstruction_CreateShipBuildable) &&
        Pointer(base + 0xCCC02D) == 0x4c018eb7cc358d4cULL && Calls(base, 0xCCC06E, 0xCFFC60) &&
        Pointer(base + 0xC16087) == 0xd05d894808598d48ULL &&
        Pointer(base + 0xC16180) == 0x35e8ce8b48d38b48ULL &&
        Calls(base, ShipCaller, ShipDelivery) && Pointer(base + 0xC1618B) == 0xc6c8458948c08b4cULL;
}

static bool MilitaryDeliveryProfile(Address base) noexcept {
    return MilitaryAvailable(base) && Pointer(base + ShipDelivery) == 0x6c894808245c8948ULL &&
        Pointer(base + ShipDelivery + 8) == 0x8348564157561824ULL;
}

static bool DeliveryProfile(Address base) noexcept {
    // Both completion branches call item.back->slot[4](item, ...) before
    // A16210 retires that exact queue item. Cancellation lacks this callback.
    return Available(base) && Calls(base, 0xA157CE, 0x89F500) && Calls(base, 0xA157D9, 0xA16210) &&
        Calls(base, 0xA15805, 0x89F500) && Calls(base, 0xA15810, 0xA16210) &&
        Pointer(base + 0x89F511) == 0x48d78b4818498b48ULL &&
        Pointer(base + 0x89F516) == 0x2050ff018b48d78bULL &&
        Calls(base, DeliveryCaller, Delivery) && Calls(base, 0xC174DF, 0xC126C0) &&
        Calls(base, 0xC175AB, 0xD85BD0) && Pointer(base + 0xC174E8) == 0x4800000560968d48ULL &&
        Pointer(base + Delivery) == 0x83485708245c8948ULL &&
        Pointer(base + Delivery + 8) == 0x58fa2f058b4c20ecULL &&
        Pointer(base + 0xDCA84A) == 0x4800000b20838948ULL;
}

bool Install(Address base) noexcept {
    if (installed.load()) return installed.load() == base && DeliveryHookAvailable();
    // Install only on the untouched function. Do not chain over another plugin.
    if (!DeliveryProfile(base)) return false;
    auto* target = reinterpret_cast<void*>(base + Delivery);
    void* next{};
    if (MH_CreateHook(target, reinterpret_cast<void*>(OnDelivery), &next) != MH_OK || !next) return false;
    original.store(reinterpret_cast<SetData>(next));
    installed.store(base);
    if (MH_EnableHook(target) != MH_OK) return false;
    enabled.store(true);
    // An incompatible ordinary-ship factory must leave colonial delivery intact.
    if (MilitaryDeliveryProfile(base)) {
        auto* ships = reinterpret_cast<void*>(base + ShipDelivery);
        next = nullptr;
        if (MH_CreateHook(ships, reinterpret_cast<void*>(OnShipDelivery), &next) == MH_OK && next) {
            original_ship.store(reinterpret_cast<CreateShip>(next));
            if (MH_EnableHook(ships) == MH_OK) ship_enabled.store(true);
        }
    }
#ifdef M56_PRODUCTION
    if(design_delivery::TargetProfile(base)&&Pointer(base+design_delivery::TargetRva)==design_delivery::TargetOriginal&&
       Pointer(base+0xc1520a)==0x4900000518b38d4cULL&&Pointer(base+0xc15325)==0x05a8858b483850ffULL&&
       InstallQuantityReader(base+design_delivery::TargetRva,OnTargetAssignment,original_target)){
        const auto patch=Pointer(base+design_delivery::TargetRva);
        if((patch&255)==0xe9){
            design_delivery::targetPatch.store(patch);
            design_delivery::targetBase.store(base);
        }else MH_DisableHook(reinterpret_cast<void*>(base+design_delivery::TargetRva));
    }
    if(ship_enabled.load()&&Pointer(base+TemplateAttachRva)==0x6c894808245c8948ULL&&
       Pointer(base+0xD86463)==0xd58b48001f4288e8ULL&&Pointer(base+0xF7A7DF)==0x1fde9fffc4dbce8ULL&&
       Pointer(base+0xF7A735)==0x838b44fffc45c6e8ULL&&Pointer(base+0xF7A7D1)==0x8d4800000001b841ULL&&
       Pointer(base+0xF3F5DA)==0x14eb00000558b089ULL&&
       Pointer(base+0xF3F5EF)==0x480000055801b401ULL){
        auto* attach=reinterpret_cast<void*>(base+TemplateAttachRva);
        next=nullptr;
        if(MH_CreateHook(attach,reinterpret_cast<void*>(OnTemplateAttach),&next)==MH_OK&&next){
            original_template_attach.store(reinterpret_cast<TemplateAttach>(next));
            if(MH_EnableHook(attach)==MH_OK){
                template_attach_enabled.store(true);
                design_delivery::attachObserver.store(true);
            }
        }
    }
    // A missing optional observer must not disable ship creation, colony
    // delivery, template editing or the independent attachment envelope.
    if(ship_enabled.load()&&Pointer(base+TemplateAddRva)==0x6c894808245c8948ULL&&
       Pointer(base+0xB6544B)==0xc38348003da150e8ULL&&Pointer(base+0xF3F5DA)==0x14eb00000558b089ULL&&
       Pointer(base+0xF3F5C1)==0xfff883000021aae8ULL&&Pointer(base+0xF3F5EF)==0x480000055801b401ULL&&
       Pointer(base+0xF3F63E)==0x4800000090870148ULL&&Pointer(base+0xF7A7DF)==0x1fde9fffc4dbce8ULL&&
       Pointer(base+0x1EE323D)==0x3bc6ffff05c35ee8ULL){
        auto* add=reinterpret_cast<void*>(base+TemplateAddRva);
        next=nullptr;
        if(MH_CreateHook(add,reinterpret_cast<void*>(OnTemplateAdd),&next)==MH_OK&&next){
            original_template_add.store(reinterpret_cast<TemplateAdd>(next));
            if(MH_EnableHook(add)==MH_OK)design_delivery::addObserver.store(true);
        }
    }
    if(design_delivery::addObserver.load()&&
       Pointer(base+sdk::cmd::overwrite_fleet_template_command::kVtableRva+0x48)==base+TemplateOverwriteRva&&
       Pointer(base+TemplateOverwriteRva)==0x74894808245c8948ULL&&Pointer(base+0xB6538C)==0x6c477be8204f8d48ULL&&
       Pointer(base+0xB653E0)==0x4800000320988b48ULL&&Pointer(base+0xB6543B)==0x4100000518c28148ULL&&
       Pointer(base+0xB6544B)==0xc38348003da150e8ULL)
        design_delivery::overwriteObserver.store(InstallQuantityReader(base+TemplateOverwriteRva,
            OnTemplateOverwrite,original_template_overwrite));
    if(ship_enabled.load()&&Pointer(base+TemplateRemoveRva)==0x6c894810245c8948ULL&&
       Pointer(base+0xF3FDFF)==0xe863480000196ce8ULL&&Pointer(base+0xF3FE1F)==0x8b48000005588fffULL&&
       Pointer(base+0xF3FE5A)==0x8300000090932948ULL&&Pointer(base+0x1EE3657)==0x3bc6ffff05c784e8ULL){
        auto* remove=reinterpret_cast<void*>(base+TemplateRemoveRva);
        next=nullptr;
        if(MH_CreateHook(remove,reinterpret_cast<void*>(OnTemplateRemove),&next)==MH_OK&&next){
            original_template_remove.store(reinterpret_cast<TemplateRemove>(next));
            if(MH_EnableHook(remove)==MH_OK)design_delivery::removeObserver.store(true);
        }
    }
    if(ship_enabled.load()&&Pointer(base+JoinRva)==0x4155531824448844ULL&&
       Pointer(base+0xDA30FB)==0x24b48bfffe2ad0e8ULL&&Pointer(base+0xD86451)==0x8f8d48127402c3f6ULL&&
       Pointer(base+0xD86463)==0xd58b48001f4288e8ULL&&Pointer(base+0xF3ED00)==0x83485708245c8948ULL&&
       Pointer(base+0xC151B6)==0x078b4900170a15e8ULL&&Pointer(base+0xC15DFF)==0x450deb0016fdcce8ULL&&
       Pointer(base+0xB652D2)==0x48c5ff002208f9e8ULL&&Pointer(base+0xB59296)==0x8b8d480022c935e8ULL&&
       Pointer(base+0xB5B738)==0x4c08eb0022a493e8ULL){
        design_delivery::joinObserver.store(InstallQuantityReader(base+JoinRva,OnShipJoin,original_join));
    }
    if(design_delivery::joinObserver.load()&&Pointer(base+PresentRva)==0x4918438845dc8b4cULL&&
       Pointer(base+GoalRva)==0x8b4820ec83485340ULL&&Pointer(base+0xD78DF3)==0x4c8b482475ef3b44ULL&&
       Pointer(base+0xF40B64)==0x480000055802848bULL&&Pointer(base+0xF3E6E9)==0x052c878b20750b39ULL&&
       Pointer(base+0xF3E6F3)==0x12750000054c8639ULL&&Pointer(base+0xDA30B9)==0x48d88bfffd5bc2e8ULL&&
       Pointer(base+0xDA30D2)==0xc032450019da69e8ULL&&Pointer(base+0xDA30DC)==0x0f410ceb01b3047dULL&&
       Pointer(base+0xDA30E2)==0x75e48445dcb60f41ULL){
        present_enabled.store(InstallQuantityReader(base+PresentRva,OnPresentShips,original_present));
        if(present_enabled.load())goal_enabled.store(InstallQuantityReader(base+GoalRva,OnDesiredShips,original_goal));
        if(present_enabled.load()&&goal_enabled.load())design_delivery::comparisonObserver.store(true);
        else if(present_enabled.exchange(false))MH_DisableHook(reinterpret_cast<void*>(base+PresentRva));
    }
    if(design_delivery::comparisonObserver.load()&&Pointer(base+MergeRva)==0x57565508245c8948ULL&&
       Pointer(base+0xDA2EEC)==0x4101e3801858b60fULL&&Pointer(base+0xDA2F60)==0x5d158b48e3b60f44ULL&&
       Pointer(base+0xDA3093)==0x0fc084fffe33f8e8ULL&&Pointer(base+0xDA30EB)==0x4438247c8b02b041ULL&&
       Pointer(base+0xE0BD77)==0x00fae9fff97014e8ULL&&Pointer(base+0xDD01C1)==0xb96bebfffd2bcae8ULL){
        design_delivery::mergeObserver.store(InstallQuantityReader(base+MergeRva,OnShipMerge,original_merge));
    }
#endif
    return true;
}

void Remove() noexcept {
#ifdef M56_PRODUCTION
    if(auto base=design_delivery::targetBase.exchange(0)){
        MH_DisableHook(reinterpret_cast<void*>(base+design_delivery::TargetRva));
        design_delivery::targetPatch.store(0);
    }
    if(design_delivery::mergeObserver.exchange(false))MH_DisableHook(reinterpret_cast<void*>(installed.load()+MergeRva));
    design_delivery::comparisonObserver.store(false);
    if(goal_enabled.exchange(false))MH_DisableHook(reinterpret_cast<void*>(installed.load()+GoalRva));
    if(present_enabled.exchange(false))MH_DisableHook(reinterpret_cast<void*>(installed.load()+PresentRva));
    if(design_delivery::joinObserver.exchange(false))MH_DisableHook(reinterpret_cast<void*>(installed.load()+JoinRva));
    if(design_delivery::overwriteObserver.exchange(false))MH_DisableHook(reinterpret_cast<void*>(installed.load()+TemplateOverwriteRva));
    if(design_delivery::removeObserver.exchange(false))MH_DisableHook(reinterpret_cast<void*>(installed.load()+TemplateRemoveRva));
    if(design_delivery::addObserver.exchange(false))MH_DisableHook(reinterpret_cast<void*>(installed.load()+TemplateAddRva));
    design_delivery::attachObserver.store(false);
    if(template_attach_enabled.exchange(false))MH_DisableHook(reinterpret_cast<void*>(installed.load()+TemplateAttachRva));
#endif
    if (ship_enabled.exchange(false)) MH_DisableHook(reinterpret_cast<void*>(installed.load() + ShipDelivery));
    if (enabled.exchange(false)) MH_DisableHook(reinterpret_cast<void*>(installed.load() + Delivery));
    // The shared hook owner pins trampolines until all detours have returned.
}

static Json BuildOptions(Address base, Id country, const std::vector<Id>& species, Id offset, Id limit,
                         Id starbase, Id design, Id only_species, bool military,std::uint8_t cls=Military,Id system=InvalidId) {
    Json result{{"options", Json::array()}, {"offset", offset}, {"next_offset", nullptr},
        {"total", nullptr}, {"readback_complete", false},
        {"delivery_observer", military ? MilitaryDeliveryAvailable() : DeliveryHookAvailable()}};
    Frame frame(base);
    frame.paired=Is(frame.idler+rt::CGameIdler_is_multiplayer,std::uint8_t{1});
    if(system!=InvalidId)result["system_id"]=system;
    if ((military?!StandardHull(cls):cls!=0)||!(military ? MilitaryAvailable(base) : Available(base)) || !frame.Safe()) {
        result["unavailable_reason"] = "unavailable_action";
        return result;
    }
    if (!military) {
        const auto rules = colonization::EmpireRules(base, country);
        result["empire_applicable"] = rules.colonization ? Json(*rules.colonization) : Json(nullptr);
        if (!rules.colonization.value_or(false)) {
            result["unavailable_reason"] = rules.colonization_reason;
            result["readback_complete"] = rules.colonization.has_value();
            if (rules.colonization.has_value()) result["total"] = 0;
            return result;
        }
    }
    const auto api = Functions(base);
    const auto c = Enumerate(api, base, country, species, starbase, design, only_species, military,cls,system);
    result["total"] = c.Size();
    result["shipyard_count"] = c.yards.size();
    result["design_count"] = c.designs.size();
    if (!military) result["species_count"] = c.species.size();
    result["readback_complete"] = !c.incomplete;
    if (!c.Size()) {
        result["unavailable_reason"] = c.incomplete ? "readback_incomplete" : c.yards.empty() ?
            "no_shipyard" : military ? (cls?"no_matching_ship_role_design":"no_military_ship_design") :
            c.designs.empty() ? "no_colony_ship_design" : "no_eligible_species";
        return result;
    }
    const auto end = std::min<std::uint64_t>(c.Size(), static_cast<std::uint64_t>(offset) + std::clamp(limit, 1u, 128u));
    for (std::uint64_t i = offset; i < end; ++i) {
        if (!frame.Safe()) { result["readback_complete"] = false; break; }
        const auto& yard = c.yards[i / c.species.size() / c.designs.size()];
        Probe probe(api, base, country, yard.queue);
        Json row = Json::object();
        if (Assess(base, country, yard, c.designs[(i / c.species.size()) % c.designs.size()],
            c.species[i % c.species.size()], probe, row,cls) == "unavailable_action") result["readback_complete"] = false;
        if (!c.incomplete && frame.Safe())
            designs::RememberBuild(base,country,yard.starbase,c.species[i % c.species.size()],
                c.designs[(i / c.species.size()) % c.designs.size()],row);
        result["options"].push_back(std::move(row));
    }
    const auto consumed = static_cast<std::uint64_t>(offset) + result["options"].size();
    if (consumed < c.Size() && consumed <= UINT32_MAX) result["next_offset"] = consumed;
    return result;
}

Json Options(Address base, Id country, const std::vector<Id>& species, Id offset, Id limit,
             Id starbase, Id design, Id only_species,Id system) {
    return BuildOptions(base, country, species, offset, limit, starbase, design, only_species, false,Military,system);
}

Json MilitaryOptions(Address base, Id country, Id offset, Id limit, Id starbase, Id design,std::string_view role,Id system) {
    return BuildOptions(base, country, {}, offset, limit, starbase, design, InvalidId, true,OrdinaryClass(role),system);
}

static std::optional<bool> CanBuildAny(Address base, Id country, const std::vector<Id>& species, bool military) {
    const Frame frame(base);
    if (!(military ? MilitaryAvailable(base) : Available(base)) || !frame.Safe()) return {};
    const auto api = Functions(base);
    const auto c = Enumerate(api, base, country, species, InvalidId, InvalidId, InvalidId, military);
    bool incomplete = c.incomplete;
    Id checked{};
    for (const auto& yard : c.yards) for (auto design : c.designs) for (auto candidate : c.species) {
        if (checked++ >= 16 || !frame.Safe()) return {};
        Probe probe(api, base, country, yard.queue);
        if (!Make(api, base, yard.starbase, design, candidate, probe.command)) { incomplete = true; continue; }
        const auto valid = probe.Valid();
        if (!valid) incomplete = true;
        else if (*valid) {
            Json row = Json::object();
            if (Quote(base, country, probe, row)) return true;
            incomplete = true;
        }
    }
    if (incomplete) return {};
    return false;
}

std::optional<bool> CanBuild(Address base, Id country, const std::vector<Id>& species) {
    return CanBuildAny(base, country, species, false);
}

std::optional<bool> CanBuildMilitary(Address base, Id country) {
    return CanBuildAny(base, country, {}, true);
}

std::string SubmitMilitary(Address base, Id country, Id starbase, Id design, Order& order, Json& receipt, std::string_view role) {
    const Frame frame(base);
    if (!MilitaryAvailable(base) || !frame.Safe()) return "unavailable_action";
    try {
        return SubmitOnce(Functions(base), frame, country, {}, starbase, design, InvalidId, order, receipt, true, nullptr, OrdinaryClass(role));
    } catch (...) {
        return order.submitted ? "outcome_unknown" : "unavailable_action";
    }
}

std::string Submit(Address base, Id country, const std::vector<Id>& species,
                   Id starbase, Id design, Id species_id, Order& order, Json& receipt) {
    const Frame frame(base);
    if (!Available(base) || !frame.Safe()) return "unavailable_action";
    try {
        return SubmitOnce(Functions(base), frame, country, species, starbase, design, species_id, order, receipt);
    } catch (...) {
        return order.submitted ? "outcome_unknown" : "unavailable_action";
    }
}

std::string Reconcile(Address base, Order& order, Json& receipt) {
    if (!Frame(base).Safe()) return "awaiting_readback";
    if (order.ship != InvalidId && order.fleet != InvalidId) return "completed";
    return Recheck(base, order, receipt);
}

void BindPairedValidation(Address image) noexcept{
    auto entry=Pointer(image+Check);
    if((entry&255)==0xe9&&(entry>>48)==0x8d48)pairedCheck.store(entry);
}
bool PreparePaired(Address b,Id c,Id station,Id design,Id species,Address& command,Json& quote,std::string_view role){
    Frame frame(b);frame.paired=true;
    bool military=species==InvalidId;
    auto cls=OrdinaryClass(role);
    if((cls&&!military)||cls==255)return false;
    if(command||!frame.Safe()||!(military?MilitaryAvailable(b):Available(b)))return false;
    std::vector<Id> eligible;
    if(!military){
        if(!colonization::EmpireRules(b,c).colonization.value_or(false))return false;
        auto list=colonization::ListSpecies(b,c);
        if(!list)return false;
        eligible=*list;
    }
    Order pending;
    quote=Json::object();
    return SubmitOnce(Functions(b),frame,c,eligible,station,design,species,pending,quote,military,&command,cls)=="prepared";
}
bool MatchPaired(Address b,Address payload,Id station,Id design,Id species,std::uint8_t cls) noexcept{
    return Payload(b,payload,station,design,species,cls);
}
bool Launched(const std::shared_ptr<Launch>& ticket) noexcept{
    return ticket&&(ticket->ship.load()!=InvalidId||ticket->ambiguous.load());
}
bool WatchPaired(Address b,Order& o){
    if(!b||!o.submitted||o.item==InvalidId||!Matches(b,o,Item(b,o.item)))return false;
    o.launch=std::make_shared<Launch>(o);
    o.launch->paired=true;o.launch->item.store(o.item);o.observed=true;
    return Watch(o.launch);
}
Json ReadPaired(Address b,Order& o){
    Json data={{"country_id",o.country},{"starbase_id",o.starbase},{"design_id",o.design},
               {"queue_id",o.queue},{"queue_item_id",o.item},{"delivery_confirmed",false},
               {"completion_confirmed",false},{"readback_confirmed",false}};
    if(!o.military)data["species_id"]=o.species;
    else data["ship_role"]=OrdinaryRole(o.ordinaryClass);
    Json live=Json::object();
    const auto stage=o.ship!=InvalidId&&o.fleet!=InvalidId?std::string("completed"):Recheck(b,o,live);
    if(stage=="completed"){
        data.update({{"delivery_confirmed",true},
              {"completion_confirmed",true},{"readback_confirmed",true},
              {"ship_id",o.ship},{"fleet_id",o.fleet},{"completion_basis","native_delivery_and_owned_ship_roster"}});
    }else data.update(live);
    data["stage"]=stage;
    return data;
}
} // namespace ai_player::colonizer_build

#ifdef M56_PRODUCTION
#include "starbase.inc"
#endif
