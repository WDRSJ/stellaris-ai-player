#include "domains/colonization.hpp"
#include "domains/colony_resolver.hpp"
#include "sdk/semantics.hpp"

#include <algorithm>
#include <unordered_set>

namespace ai_player::colonization {
namespace {
using engine::InvalidId;
using engine::Pointer;
using engine::Read;
using engine::Resolve;
using nlohmann::json;
namespace db = sdk::db;
namespace ent = sdk::ent;
namespace rt = sdk::rt;

// 4.6.2 (9281). The engine owns every pointer below. Only full generation-tagged IDs
// and copied values may leave a sample taken on the main thread.
constexpr Address ListColonizerSpecies = 0x7CB890;
constexpr Address SizeCountryPotential = 0xE4A3E0;
constexpr Address CountryHasBorders = 0x800C80;
constexpr Address GameRulesInstance = 0x3357A00;
constexpr Address CountryFlags = 0x2F30;
constexpr Address DynamicSpeciesCapacity = 0x204;
constexpr Address SpeciesPermission = 0x348;
constexpr Address CarrierOffset = ent::CPlanet::colony - ent::CColonyCarrier::colony;
constexpr std::uint8_t ColonizerClass = 2, ScienceClass = 3, StarbaseClass = 10;
static_assert(CarrierOffset == 0x20);

struct Api {
    Address planet, progress, list, habitability, country_potential, has_borders;
    explicit Api(Address base) noexcept : planet(base + sdk::fn::CPlanet_CanColonize),
        progress(base + sdk::fn::CColony_CalcColonizationProgressPerc), list(base + ListColonizerSpecies),
        habitability(base + sdk::fn::NHabitability_CalcHabitability),
        country_potential(base + SizeCountryPotential), has_borders(base + CountryHasBorders) {}
};

template<typename Result, typename... Args>
bool Call(Address address, Result& result, Args... args) noexcept {
    if (!address) return false;
    __try {
        result = reinterpret_cast<Result (*)(Args...)>(address)(args...);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool Anchor(Address address, std::uint64_t bytes) noexcept {
    std::uint64_t value{};
    return Read(address, value) && value == bytes;
}

bool Calls(Address base, Address site, Address rva) noexcept {
    std::uint8_t op{};
    std::int32_t rel{};
    return Read(base + site, op) && op == 0xE8 && Read(base + site + 1, rel) &&
        static_cast<std::int64_t>(site) + 5 + rel == static_cast<std::int64_t>(rva);
}

Address Country(Address base, Id id) noexcept {
    return Resolve(base, db::CCountry, rt::CCountry_id, id);
}
Address Planet(Address base, Id id) noexcept {
    return Resolve(base, db::CPlanet, rt::CPlanet_id, id);
}
Address Species(Address base, Id id) noexcept {
    return Resolve(base, db::CSpecies, rt::CSpecies_id, id);
}

template<class T>
json Optional(const std::optional<T>& value) {
    return value ? json(*value) : json(nullptr);
}
json Text(const std::string& value) {
    return value.empty() ? json(nullptr) : json(value);
}

PlanetState Sample(const Api& api, Address base, Id country, Id planet) {
    PlanetState state;
    state.planet_id = planet;
    const auto target = Planet(base, planet);
    if (!Country(base, country) || !target ||
        !Read(target + ent::CPlanet::coordinate + ent::CCelestialCoordinate::origin, state.system_id) ||
        state.system_id == InvalidId || !Read(target + ent::CPlanet::owner, state.owner_country_id) ||
        !Read(target + ent::CPlanet::colony, state.colony_id)) {
        state.reason = "planet_readback_unavailable";
        return state;
    }
    state.owned = state.owner_country_id == country;
    if (state.colony_id == InvalidId) {
        state.readable = true;
        return state;
    }
    const auto colony = Resolve(base, db::CColony, rt::CColony_id, state.colony_id);
    Id carrier{};
    std::uint8_t kind{};
    if (!colony || !Read(colony + ent::CColony::carrier, carrier) ||
        !Read(colony + ent::CColony::carrier + sizeof(Id), kind) || kind != 0 || carrier != planet ||
        !Read(colony + ent::CColony::colonizing_species, state.species_id)) {
        state.reason = "colony_reference_unresolved";
        return state;
    }

    // The species reference is the native IsUnderColonization predicate. A stale
    // nonempty ID or 100% progress while that reference is live is never completion.
    if (state.species_id != InvalidId) {
        if (!Species(base, state.species_id)) {
            state.reason = "colonizing_species_unresolved";
            return state;
        }
        state.colonizing = true;
        std::int64_t raw{};
        std::int64_t* out{};
        if (Call(api.progress, out, colony, &raw) && out == &raw && raw >= 0 && raw != UINT32_MAX)
            state.progress = std::min(1.0, static_cast<double>(raw) / 100000.0);
        else state.reason = "colonization_progress_unavailable";
        const auto live = state.owned ? construction::ResolveColony(base, country, state.colony_id)
                                      : construction::ColonyEntry{};
        if (live.reason.empty() && live.target.colony == colony && live.target.planet == target)
            state.construction_target_id = live.target.planet_id;
    } else if (state.owner_country_id != InvalidId) {
        // A landing can populate the planet before the country's colony array or
        // build queue is visible. Use M3's own resolver, including carrier aliases.
        const auto live = construction::ResolveColony(base, state.owner_country_id, state.colony_id);
        const auto& p = live.target;
        if (!live.reason.empty() || p.colony != colony || p.planet != target ||
            p.carrier_type != 0 || p.carrier_id != planet || p.planet_id == InvalidId) {
            state.reason = "awaiting_colony_registry";
            return state;
        }
        state.progress = 1.0;
        state.established = true;
        if (state.owned) {
            state.construction_target_id = p.planet_id;
            state.m3_ready = p.queue && p.queue_id != InvalidId;
            if (!state.m3_ready) state.reason = "awaiting_colony_build_queue";
        }
    }
    state.readable = true;
    return state;
}

std::optional<std::vector<Id>> Eligible(const Api& api, Address base, Id country) {
    const auto empire = Country(base, country);
    const auto state = Pointer(base + sdk::glob::g_CurrentGameState);
    // F2AF64..F2AFA6 and B2A64A pass the game's current capacity in EDX.
    // 7CB8AA itself also allocates that many pointer slots on the game stack.
    int capacity{};
    if (!empire || !state || !Read(state + DynamicSpeciesCapacity, capacity) ||
        capacity <= 0 || capacity > 32768) return {};
    std::vector<Address> pointers(static_cast<std::size_t>(capacity));
    int count{};
    if (!Call(api.list, count, empire, capacity, pointers.data()) || count < 0 || count > capacity) return {};
    std::vector<Id> ids;
    std::unordered_set<Id> unique;
    for (int i = 0; i < count; ++i) {
        const auto species = pointers[i];
        Id id{};
        if (!species || !Read(species + rt::CSpecies_id, id) || Species(base, id) != species) return {};
        if (unique.insert(id).second) ids.push_back(id);
    }
    return ids;
}

// 7E0499 (ship class) and 7E0616 (construction type) distinguish a starter
// starbase from upgrades. The ordinary outpost path supplies type 0 at 7E0950.
std::optional<bool> OrdinaryStarbase(Address size) {
    Id count{};
    std::uint8_t flags{};
    if (!Read(size + 0x100, flags) || !Read(size + 0xE94, count) || count > 256) return {};
    if ((flags & 4u) != 0 || !count) return false;
    const auto data = Pointer(size + 0xE88);
    if (!data) return {};
    for (Id index = 0; index < count; ++index) {
        std::uint8_t value{};
        if (!Read(data + index, value)) return {};
        if (value == 0) return true;
    }
    return false;
}

Rules Evaluate(const Api& api, Address base, Id country) {
    Rules result;
    auto unknown = [&result](const char* reason) {
        if (result.colonization_reason.empty()) result.colonization_reason = reason;
        if (result.outpost_reason.empty()) result.outpost_reason = reason;
        result.science_reason = reason;
        return result;
    };
    const auto empire = Country(base, country);
    Id flags{}, type_flags{};
    if (!empire || !Read(empire + CountryFlags, flags)) return unknown("country_rules_unavailable");
    // F2ADC8 -> 62D3F0 (CanNomadSettle) is a separate action, outside M4.1c.
    if (flags & (1u << 11)) {
        result.colonization = result.outpost = false;
        result.colonization_reason = "nomadic_settlement_requires_ark";
        result.outpost_reason = "nomadic_empire_cannot_claim_systems";
    }
    const auto type = Pointer(empire + ent::CCountry::type);
    if (!type || !Read(type + 0x80, type_flags)) return unknown("country_type_unavailable");
    // 7E00A1 selects an independent source of special designs. Do not assume
    // that the ordinary shipyard and outpost paths can replace it.
    if (!result.colonization.has_value() && (type_flags & (1u << 11)))
        result.colonization_reason = result.outpost_reason = "special_buildables_unverified";

    // CCountry::HasBorders forwards to the currently loaded game rule at
    // 62D210. Even a conventional hull cannot claim a system without borders.
    if (result.outpost_reason.empty()) {
        bool allowed{};
        if (!Pointer(base + GameRulesInstance) || !Call(api.has_borders, allowed, empire))
            result.outpost_reason = "country_border_rule_unavailable";
        else if (!allowed) {
            result.outpost = false;
            result.outpost_reason = "empire_cannot_claim_systems";
        }
    }

    const auto database = Pointer(base + sdk::glob::TGameDatabase_CShipSizeDatabase_pInstance);
    Id count{};
    const auto sizes = database ? Pointer(database + rt::TGameDatabase_items) : 0;
    if (!sizes || !Read(database + rt::TGameDatabase_count, count) || !count || count > 65536)
        return unknown("ship_size_database_unavailable");
    // E8F9EE tail-calls E4A3E0, the loaded ship_size.country_potential_trigger.
    // This does not depend on owned ships, stockpiles, a shipyard or a target.
    // Some MOD triggers include temporary technology requirements. A negative
    // alone cannot prove this action permanently inapplicable.
    const bool ordinary = result.colonization_reason.empty();
    for (Id i = 0; i < count; ++i) {
        if (result.science && (!ordinary || (result.colonization && (result.outpost || !result.outpost_reason.empty())))) break;
        const auto size = Pointer(sizes + i * sizeof(Address));
        std::uint8_t role{};
        if (!size || !Read(size + 0x9F8, role)) continue;
        // Nomads may have fully functional research vessels. Science eligibility
        // never depends on which expansion path this empire follows.
        std::optional<bool>* answer{};
        if (role == ScienceClass) answer = &result.science;
        else if (ordinary && role == ColonizerClass) answer = &result.colonization;
        else if (role == StarbaseClass && result.outpost_reason.empty() && OrdinaryStarbase(size).value_or(false))
            answer = &result.outpost;
        if (!answer || answer->has_value()) continue;
        bool pass{};
        if (Call(api.country_potential, pass, size, empire) && pass) *answer = true;
    }
    if (ordinary && !result.colonization) result.colonization_reason = "colonizer_country_potential_unverified";
    if (result.outpost_reason.empty() && !result.outpost) result.outpost_reason = "outpost_country_potential_unverified";
    if (!result.science) result.science_reason = "science_ship_country_potential_unverified";
    return result;
}

std::optional<bool> Check(const Api& api, Address base, Address empire, Address planet,
                          std::string& reason) {
    reason.clear();
    bool allowed{};
    // The command's own IsValid at B56903 requests only the boolean result.
    // A second, read-only call may expose a localized explanation on rejection.
    if (!planet || !empire || !Call(api.planet, allowed, planet, empire, Address{})) {
        reason = "colonization_check_unavailable";
        return {};
    }
    if (allowed) return true;
    reason = "native_colonization_rejected";
    if (engine::semantic_detail::Profile(base)) {
        struct Message {
            Address base;
            engine::detail::CString text{};
            bool valid{};
            ~Message() {
                if (valid && text.text.capacity > 15 && text.text.heap_text > 0x10000)
                    engine::detail::FreeName(base + sdk::fn::CString_Free, &text);
            }
        } msg{base};
        msg.text.text.capacity = 15;
        bool ignored{};
        msg.valid = Call(api.planet, ignored, planet, empire, &msg.text);
        if (msg.valid) {
            const auto explanation = CleanExplanation(engine::String(reinterpret_cast<Address>(&msg.text.text)));
            if (!explanation.empty()) reason = explanation;
        }
    }
    return false;
}

json SpeciesRow(const Api& api, Address base, Address empire, Address planet, Id species_id) {
    const auto species = Species(base, species_id);
    const auto carrier = planet ? planet + CarrierOffset : 0;
    const auto klass = carrier ? Pointer(carrier + ent::CColonyCarrier::planet_class) : 0;
    const auto vtable = carrier ? Pointer(carrier) : 0;
    const auto permit = vtable ? Pointer(vtable + SpeciesPermission) : 0;
    std::optional<bool> eligible;
    std::optional<double> habitability;
    if (species && carrier && klass && empire) {
        // ListColonizerSpecies has already called CanColonizeWithSpecies (83952C).
        // B2A695 checks each survivor against this exact planet, not the capital.
        bool ok{};
        if (Call(permit, ok, carrier, species_id, Address{})) eligible = ok;
        std::int64_t raw{};
        std::int64_t* out{};
        if (Call(api.habitability, out, &raw, species, carrier, empire, klass, Address{}, Address{}) &&
            out == &raw && raw != UINT32_MAX)
            habitability = static_cast<double>(raw) / 1000.0; // same percent unit as M4.1a
    }
    const auto name = SpeciesName(base, species_id);
    json option{{"species_id", species_id}, {"localized_name", Text(name)}, {"display_name", Text(name)},
        {"effective_habitability", Optional(habitability)}, {"habitability_unit", "percent"},
        {"colonization_eligible", Optional(eligible)}, {"country_eligible", true},
        {"unavailable_reason", !eligible ? json("species_permission_unavailable") :
            !*eligible ? json("planet_species_restricted") : json(nullptr)},
        // A yard/design-specific construction quote is not a second landing fee.
        {"effective_cost", nullptr}, {"cost_unavailable_reason", "shipyard_quote_required"},
        {"cost_source", "ai_player_get_colony_ship_build_options"}};
    if (species) {
        const auto traits = species + ent::CSpecies::traits;
        const auto keys = engine::DefinitionArrayKeys(traits + rt::CTraitSet_traits_data,
            traits + rt::CTraitSet_traits_count);
        option["trait_keys"] = Optional(keys);
    }
    return option;
}

} // namespace

bool Available(Address base) noexcept {
    const Api api(base);
    return base && Anchor(api.planet, 0x74894808245C8948ULL) &&
        Anchor(api.list, 0x8D4870EC83485540ULL) && Anchor(api.habitability, 0x74894808245C8948ULL) &&
        Anchor(api.progress, 0x8B4820EC83485340ULL) &&
        Anchor(base + 0xF2A990, 0x0F00000148878B49ULL) && Anchor(base + 0xB2A695, 0xC0840000034890FFULL) &&
        Calls(base, 0xB56903, sdk::fn::CPlanet_CanColonize) &&
        Calls(base, 0xF2AFA6, ListColonizerSpecies) && Calls(base, 0x83952C, 0x62D8F0) &&
        Calls(base, 0xB2A713, sdk::fn::NHabitability_CalcHabitability) && Calls(base, 0xEE49E9, 0xF06940);
}

Rules EmpireRules(Address base, Id country) {
    Api api(base);
    if (!base || !Anchor(base + 0xF2ADC8, 0xE8C100002F30868BULL) ||
        !Anchor(base + 0x7E0499, 0x3A000009F886B60FULL) || !Anchor(base + 0x7E0616, 0x4500000E9486634CULL) ||
        !Calls(base, 0xF2ADE5, 0x62D3F0) || !Anchor(api.country_potential, 0x4856415756535540ULL))
        return {{}, {}, "empire_rules_profile_unavailable", "empire_rules_profile_unavailable",
            {}, "empire_rules_profile_unavailable"};
    // A mismatched border-rule thunk only disables the outpost assessment.
    if (!Anchor(api.has_borders, 0x6D760D8B48D18B48ULL) ||
        !Anchor(api.has_borders + 7, 0xFFE2C581E902B56DULL) || !Anchor(base + 0x62D2D3, 0x4801F4988E158D48ULL))
        api.has_borders = 0;
    return Evaluate(api, base, country);
}

PlanetState ReadPlanet(Address base, Id country, Id planet) {
    if (Available(base)) return Sample(Api(base), base, country, planet);
    PlanetState state;
    state.planet_id = planet;
    state.reason = "colonization_profile_unavailable";
    return state;
}

std::optional<bool> PlanetPotential(Address base, Id planet) {
    // F2A990..F2A9A4 tests the live planet class even for unknown MOD keys.
    const auto target = Planet(base, planet);
    const auto klass = target ? Pointer(target + ent::CPlanet::planet_class) : 0;
    std::uint8_t flags{};
    if (!klass || !Read(klass + 0x648, flags)) return {};
    return (flags & 0x80) != 0;
}

std::optional<bool> CanColonize(Address base, Id country, Id planet, std::string& reason) {
    if (!Available(base)) {
        reason = "colonization_profile_unavailable";
        return {};
    }
    return Check(Api(base), base, Country(base, country), Planet(base, planet), reason);
}

std::optional<std::vector<Id>> ListSpecies(Address base, Id country) {
    if (!Available(base)) return {};
    return Eligible(Api(base), base, country);
}

std::string SpeciesName(Address base, Id species) {
    const auto object = Species(base, species);
    if (!object || !Anchor(base + sdk::fn::CPersistentName_BuildString, 0x83485708245C8948ULL)) return {};
    return engine::PersistentName(base, object + ent::CSpecies::name);
}

void Describe(Address base, Id country, Id planet, const std::optional<std::vector<Id>>& species,
              json& row) {
    std::string why;
    const auto allowed = CanColonize(base, country, planet, why);
    const auto p = ReadPlanet(base, country, planet);
    row["can_colonize"] = Optional(allowed);
    row["availability"] = Optional(allowed);
    row["native_explanation"] = Text(why);
    row["unavailable_reason"] = allowed==false ? json(RejectionCode(why)) : Text(why);
    if (allowed==false) {
        row["blockers"].push_back({{"source","native_colonization"},{"code",RejectionCode(why)},
            {"message",Text(why)}});
    }
    row["colonization_in_progress"] = p.readable ? json(p.colonizing) : json(nullptr);
    row["colonization_progress"] = Optional(p.progress);
    row["colony_id"] = p.readable && p.colony_id != InvalidId ? json(p.colony_id) : json(nullptr);
    row["colonizing_species_id"] = p.readable && p.colonizing && p.owned ? json(p.species_id) : json(nullptr);
    if (!species || !allowed.has_value()) {
        row["species_options"] = nullptr;
        row["species_unavailable_reason"] = species ? "planet_check_unavailable" : "species_list_unavailable";
        return;
    }
    const Api api(base);
    const auto empire = Country(base, country), target = Planet(base, planet);
    auto& rows = row["species_options"] = json::array();
    for (const auto id : *species) rows.push_back(SpeciesRow(api, base, empire, target, id));
}
} // namespace ai_player::colonization
#ifdef M56_PRODUCTION
#include "colonization_observer.inc"
#endif
