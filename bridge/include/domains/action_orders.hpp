#pragma once

#include "domains/space.hpp"

#include <array>

namespace ai_player::action_orders {
// E1A620 initializes this order. The command token is different (37E7).
inline constexpr std::uintptr_t MegaTable = 0x25B07D0;
inline constexpr std::uint32_t MegaToken = 0x37E6;
inline constexpr std::uintptr_t StationTable = 0x25C6950;
inline constexpr std::uintptr_t SurveyTable = 0x25C6AA8;
inline constexpr std::uint8_t OutpostClass = 10; // E007D6 selects the starbase-specific branch
inline constexpr std::uint32_t StationToken = 0x2D0F;
inline constexpr std::uint32_t SurveyToken = 0x2EE2;
inline constexpr std::uintptr_t ColonizeTable = 0x25902C0;
inline constexpr std::uintptr_t ColonizationDataTable = 0x2528568;
inline constexpr std::uint32_t ColonizeToken = sdk::cmd::colonize_planet_order::kToken;
inline constexpr std::uint8_t ColonizerClass = 2; // E015DE checks CFleet + 1280

// D94880 follows the first ship in the fleet to a real SColonizationData.
// The engine's missing-data sentinel has a different vtable. Never substitute
// a founder species or a display key when the ship has no validated payload.
inline std::uint32_t ColonizingSpecies(std::uintptr_t base, std::uintptr_t ship) noexcept {
    if (!ship) return engine::InvalidId;
    const auto data = engine::Pointer(ship + sdk::ent::CShip::colonization_data);
    std::uint32_t species{};
    if (!data || engine::Pointer(data) != base + ColonizationDataTable ||
        !engine::Read(data + sdk::ent::SColonizationData::species, species) ||
        !engine::Resolve(base, sdk::db::CSpecies, sdk::rt::CSpecies_id, species)) return engine::InvalidId;
    return species;
}

inline void ReadColonizer(std::uintptr_t base, std::uint8_t cls, space::FleetSnapshot& f) noexcept {
    f.colonizer = cls == ColonizerClass;
    f.colonizing_species_id = f.colonizer ? ColonizingSpecies(base, f.ship) : engine::InvalidId;
}

inline std::uint32_t PlanetSystem(std::uintptr_t base, std::uint32_t id) noexcept {
    const auto planet = engine::Resolve(base, sdk::db::CPlanet, sdk::rt::CPlanet_id, id);
    std::uint32_t system{};
    if (!planet || !engine::Read(planet + sdk::ent::CPlanet::coordinate +
            sdk::ent::CCelestialCoordinate::origin, system) ||
        !engine::Resolve(base, sdk::db::CGalacticObject, sdk::rt::CGalacticObject_id, system))
        return engine::InvalidId;
    return system;
}

// DFDA60 builds CBuildOrbitalStationFleetOrder from the same tagged
// CDepositHolderRef as E02930. Resolve +30/+34 with the caller's holder reader.
// Raw amounts are signed fixed point, like the engine's planetary work values.
inline bool Inspect(std::uintptr_t base, std::uintptr_t order, space::OrderSnapshot& o) noexcept {
    const auto vt = engine::Pointer(order);
    if (o.token==0x33a6 && vt==base+0x25c6c00) {
        if(!engine::Read(order+sdk::ent::CLandArmiesFleetOrder::colony,o.landing_colony_id))return false;
        o.landing=true;
        const auto c=engine::Resolve(base,sdk::db::CColony,sdk::rt::CColony_id,o.landing_colony_id);
        std::uint8_t kind{};
        std::uint32_t planet{},link{};
        if(c&&engine::Read(c+sdk::ent::CColony::carrier+4,kind)&&!kind&&
           engine::Read(c+sdk::ent::CColony::carrier,planet)){
            const auto p=engine::Resolve(base,sdk::db::CPlanet,sdk::rt::CPlanet_id,planet);
            if(p&&engine::Read(p+sdk::ent::CPlanet::colony,link)&&link==o.landing_colony_id){
                o.target_planet_id=planet;
                o.target_system_id=PlanetSystem(base,planet);
            }
        }
    } else if (o.token == sdk::cmd::research_anomaly_order::kToken && vt == base + 0x25C6D58) {
        if(!engine::Read(order+0x28,o.target_planet_id))return false;
        o.research_anomaly=true;
        o.target_system_id=PlanetSystem(base,o.target_planet_id);
        std::int64_t work{};
        if(engine::Read(order+0x30,work)&&work>=0)o.progress=work;
    } else if (o.token == MegaToken && vt == base + MegaTable) {
        using namespace sdk::ent::CBuildMegaStructureFleetOrder;
        o.mega_type = engine::Pointer(order + type);
        if (!o.mega_type || !engine::Read(order+planet,o.target_planet_id) ||
            !engine::Read(order + coordinate + sdk::ent::CCelestialCoordinate::origin,
                                          o.target_system_id)) return false;
        std::int64_t work{};
        if (engine::Read(order + progress, work) && work >= 0) o.progress = work;
    } else if (o.token == StationToken && vt == base + StationTable) {
        std::uint8_t station_class{};
        if (!engine::Read(order + 0x570, station_class)) return false;
        o.station = true;
        o.station_class = station_class;
        o.outpost = station_class == OutpostClass;

        // DFF231 advances +580, E00045 compares it to virtual slot 29.
        // 1CBE20 returns a literal via mov qword ptr [rdx], imm32. Read the
        // verified operand in place rather than guessing duration or speed.
        std::int64_t work{};
        if (engine::Read(order + 0x580, work) && work >= 0) o.progress = work;
        std::uint32_t code{};
        std::int32_t amount{};
        if (engine::Pointer(vt + 0xE8) == base + 0x1CBE20 &&
            engine::Read(base + 0x1CBE20, code) && (code & 0xFFFFFF) == 0x02C748 &&
            engine::Read(base + 0x1CBE23, amount) && amount > 0) o.work_required = amount;
    } else if (o.token == ColonizeToken && vt == base + ColonizeTable) {
        using namespace sdk::ent::CColonizePlanetFleetOrder;
        if (!engine::Read(order + planet, o.target_planet_id)) return false;
        o.colonize = true;
        o.target_system_id = PlanetSystem(base, o.target_planet_id);
        // E016A9 advances landing work in orbit. This is the fleet order's
        // progress only. The subsequent colony grows independently of the ship.
        std::int64_t work{};
        if (engine::Read(order + progress, work) && work >= 0) o.progress = work;
        constexpr std::array<std::uint8_t, 7> compare{0x48, 0x81, 0xB9, 0x88, 0, 0, 0};
        auto code = compare;
        std::int32_t amount{};
        if (engine::Pointer(vt + 22 * sizeof(std::uintptr_t)) == base + 0xE01FB0 &&
            engine::Read(base + 0xE01FB0, code) && code == compare &&
            engine::Read(base + 0xE01FB7, amount) && amount > 0) o.work_required = amount;
    } else if (o.token == SurveyToken && vt == base + SurveyTable) {
        // E02A7C initializes the individual scan to zero. E02CAD and E02D1A
        // only increase the active scan's own work. Never infer it from intel.
        std::int64_t scan{};
        if (engine::Read(order + sdk::ent::CSurveyDepositHolderFleetOrder::progress, scan) && scan >= 0)
            o.progress = scan;
    }
    return true;
}
} // namespace ai_player::action_orders
