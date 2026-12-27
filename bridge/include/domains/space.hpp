#pragma once

#include "sdk/access.hpp"
#include "domains/move_point.hpp"

#include <nlohmann/json.hpp>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ai_player::space {

using Id = std::uint32_t;
using Address = std::uintptr_t;
// D7ABED constructs the manager at +510 (backlink at +8). The generated
// serializer guess +1080 is the *preceding* member written by D7C30A.
inline constexpr std::ptrdiff_t MovementManager = 0x510;

struct SpatialReadback {
    Id fleet_id{UINT32_MAX}, system_id{UINT32_MAX};
    bool readable{}, in_ftl{}, is_moving{};
    Address coordinate{};
    Id path_count{}, movement_state{};
};

inline Address FleetCoordinate(Address fleet) noexcept {
    using Fn = Address (*)(Address);
    const auto view = fleet + sdk::rt::CFleet_coordinate_base;
    const auto vtable = engine::Pointer(view);
    const auto fn = vtable ? engine::Pointer(vtable + sdk::vt::CFleet_GetCoordinate * sizeof(Fn)) : 0;
    if (!fn) return 0;
    __try {
        return reinterpret_cast<Fn>(fn)(view);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

// Identity must already have been validated via the country's fleet or colony registry.
inline SpatialReadback ReadFleetPosition(Address base, Address fleet) noexcept {
    using namespace sdk::ent;
    SpatialReadback r;
    if (!fleet || !engine::Read(fleet + sdk::rt::CFleet_id, r.fleet_id)) return r;
    r.coordinate = FleetCoordinate(fleet);
    const auto manager = fleet + MovementManager;
    if (engine::Pointer(manager + 8) != fleet) return r;
    const auto path = manager + CFleetMovementManager::path;
    Id origin{};
    if (!r.coordinate || !engine::Read(r.coordinate + CCelestialCoordinate::origin, origin)
        || !engine::Read(manager + CFleetMovementManager::state, r.movement_state)
        || !engine::Read(path + sdk::rt::CFleetPath_node_count, r.path_count) || r.path_count > 65536) return r;
    // F556CB maps 0..5 to wind-up, wind-down, idle, system, galaxy and FTL animation.
    if (r.movement_state > 5) return r;
    r.is_moving = r.movement_state != 2 || r.path_count != 0;
    r.in_ftl = r.movement_state == 4 || r.movement_state == 5 || (origin == UINT32_MAX && r.is_moving);
    if (!r.in_ftl && origin != UINT32_MAX && engine::Resolve(base, sdk::db::CGalacticObject,
        sdk::rt::CGalacticObject_id, origin)) r.system_id = origin;
    r.readable = r.system_id != UINT32_MAX || r.in_ftl;
    return r;
}

inline SpatialReadback ReadShipPosition(Address base, Address ship) noexcept {
    Id fleet_id{};
    if (!ship || !engine::Read(ship + sdk::ent::CShip::fleet, fleet_id)) return {};
    const auto fleet = engine::Resolve(base, sdk::db::CFleet, sdk::rt::CFleet_id, fleet_id);
    return ReadFleetPosition(base, fleet);
}

// A snapshot is valid for one game-thread callback. Only IDs can be held across callbacks.
struct OrderSnapshot {
    Id id{UINT32_MAX}, token{UINT32_MAX}, target_system_id{UINT32_MAX};
    bool survey{}, move{}, active{}, jump{};
    bool outpost{}, station{},research_anomaly{};
    std::optional<std::int64_t> progress, work_required;
    bool colonize{};
    Id target_planet_id{UINT32_MAX};
    Id target_fleet_id{UINT32_MAX};
    bool attack{},follow{};
    Address mega_type{};
    Id holder_kind{UINT32_MAX}, holder_id{UINT32_MAX};
    std::optional<bool> scan_orbit_ready;
    std::uint8_t station_class{};
    bool landing{};
    Id landing_colony_id{UINT32_MAX};
    fleet_move::Point point;
    const char* task{};
    Id task_target{UINT32_MAX};
    Id task_context{UINT32_MAX},snare_design{UINT32_MAX};
    std::uint16_t automation{};
};

// Slot-9 readback of one native order. The caller owns the object lifetime.
bool ReadOrderForReceipt(Address base,Address order,bool active,OrderSnapshot& out) noexcept;

struct FleetSnapshot {
    Address country{}, fleet{}, ship{};
    Id country_id{UINT32_MAX}, fleet_id{UINT32_MAX}, ship_id{UINT32_MAX}, leader_id{UINT32_MAX};
    Id system_id{UINT32_MAX}, target_system_id{UINT32_MAX};
    bool readable{}, owned{}, controlled{}, spatial_readable{}, in_ftl{}, is_moving{};
    bool science{}, leader_readable{}, has_leader{}, can_survey{}, evading{}, idle{}, orders_readable{};
    bool scientist{}, scripted_survey{};
    bool constructor{};
    bool colonizer{};
    Id colonizing_species_id{UINT32_MAX};
    std::string identity_evidence;
    std::vector<Id> member_ids;
    Id order_count{};
    std::vector<OrderSnapshot> orders;
    std::string role, current_activity;
    // Stronger than idle: the active pointer is the engine's null object,
    // the pending list is empty and the owner/ship backlinks were verified.
    bool native_queue_empty{};
    std::optional<std::pair<std::int64_t,std::int64_t>> coordinate;
};

struct SystemSnapshot {
    Address country{}, system{};
    Id country_id{UINT32_MAX}, system_id{UINT32_MAX}, surveyed_planets{}, total_planets{};
    Id surveyed_holders{}, total_holders{};
    bool readable{}, known{}, survey_readable{}, surveyed{}, hostile{}, threat_readable{};
    std::vector<Id> unsurveyed_planets;
    // A planet and a rift may share a numeric ID. Keep the CMetaRef tag when
    // comparing a submitted survey with later country discoveries.
    std::vector<std::pair<Id,Id>> unsurveyed_holders;
    std::vector<Id> surveyed_planet_ids;
    bool SurveyGoal(Id planet) const {
        if(!known||!readable||!survey_readable)return false;
        if(planet==UINT32_MAX)return surveyed&&total_holders&&surveyed_holders==total_holders;
        for(auto id:surveyed_planet_ids)if(id==planet)return true;
        return false;
    }
};

FleetSnapshot ReadFleet(Address base, Id country_id, Id fleet_id, Id ship_id = UINT32_MAX);
std::optional<std::vector<FleetSnapshot>> SpecialBuilders(Address base, Id country_id);
// Visible graph distance only. Treat actual path permission as a separate test.
using VisibleDistance=std::pair<Id,Id>; // jumps (InvalidId if unavailable), system
std::optional<std::vector<VisibleDistance>> SpecialSystems(Address base,Id country,Id origin,Id only);
std::optional<std::vector<Id>> SpecialBodies(Address base,Id country,Id system,Id planet=UINT32_MAX);
Id VisibleBodySystem(Address base,Id country,Id planet);
Address VisibleRift(Address base,Id country,Id rift);
Id VisibleStorm(Address base,Id country,Id system);
nlohmann::json ScienceTasks(Address base,Id country,const nlohmann::json& params,Id hours);
std::optional<std::vector<FleetSnapshot>> CivilianRegistry(Address base, Id country_id);
// Unlike the best-effort browser, this check fails closed on any incomplete
// colony fleet registry or command queue. Called before each explicit landing.
std::optional<bool> NativeSpecialMission(Address base,Id country,Id builder,Id system,std::string_view type,Id planet=UINT32_MAX);
std::optional<bool> NativeColonyMission(Address base, Id country_id, Id fleet_id, Id planet_id);
// Capability scans only need known/fully surveyed, never the full threat catalog.
SystemSnapshot ReadSurveyState(Address base, Id country_id, Id system_id);
bool RouteSystem(Address base,Id country_id,Id system_id,nlohmann::json* row);
SystemSnapshot ReadSystem(Address base, Id country_id, Id system_id);
nlohmann::json QueryColonizationOptions(Address base, Id country_id, Id offset, Id limit, Id planet=UINT32_MAX);
nlohmann::json QueryFleets(Address base, Id country_id, std::string_view role, Id offset, Id limit, Id only=UINT32_MAX,
                           bool detail=false,bool composition=false,bool members=false,bool paid=false);
inline bool CompositionFields(const nlohmann::json& p){
    for(auto k:{"composition","ship_roster","queued_items"})if(p.contains(k)&&!p.at(k).is_boolean())return false;
    if(!p.value("composition",false))return !p.contains("ship_roster")&&!p.contains("queued_items");
    return p.contains("fleet_id")&&!p.contains("role")&&!p.contains("megastructure_offset")&&
        !(p.value("ship_roster",false)&&p.value("queued_items",false));
}
nlohmann::json OwnedMegastructures(Address base, Id country_id, Id offset, Id limit);
using OutpostInspector = void (*)(Address, const SystemSnapshot&, nlohmann::json&, Id);
nlohmann::json GalaxyChart(Address base,Id country_id,const nlohmann::json& params);
nlohmann::json FindSystems(Address base,Id country_id,const nlohmann::json& params,OutpostInspector inspect);
nlohmann::json QuerySystems(Address base, Id country_id, bool only_unsurveyed,
    std::optional<Id> max_distance_from_capital, Id offset, Id limit,
    OutpostInspector inspect = nullptr, Id constructor_id = UINT32_MAX, Id only=UINT32_MAX, bool detail=false,
    bool navigationSupported=false);

} // namespace ai_player::space
