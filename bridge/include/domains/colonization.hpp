#pragma once

#include <nlohmann/json.hpp>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace ai_player::colonization {
using Address = std::uintptr_t;
using Id = std::uint32_t;

inline std::string CleanExplanation(const std::string& raw) {
    std::string text;
    bool marker=false;
    for (std::size_t i=0;i<raw.size();++i) {
        const auto c=static_cast<unsigned char>(raw[i]);
        if (c==0x13) { marker=!marker; continue; }
        if (c==0x11 && i+1<raw.size() && static_cast<unsigned char>(raw[i+1])<128) { ++i; continue; }
        if (!marker && c>=32 && c!=127) text+=raw[i];
    }
    return text;
}

inline std::string RejectionCode(const std::string& explanation) {
    // Do not infer the reason from system ownership. Native exceptions exist.
    if (explanation.find("只能殖民我方边界内的行星")!=std::string::npos ||
        explanation.find("只能殖民我方邊界內的行星")!=std::string::npos ||
        explanation.find("only colonize planets within our borders")!=std::string::npos)
        return "need_owned_system";
    return "native_colonization_rejected";
}

struct Rules {
    std::optional<bool> colonization, outpost;
    std::string colonization_reason, outpost_reason;
    std::optional<bool> science;
    std::string science_reason;
};

struct PlanetState {
    bool readable{}, owned{}, colonizing{}, established{}, m3_ready{};
    Id planet_id{UINT32_MAX}, system_id{UINT32_MAX}, owner_country_id{UINT32_MAX},
        colony_id{UINT32_MAX}, species_id{UINT32_MAX}, construction_target_id{UINT32_MAX};
    std::optional<double> progress; // fraction, 0..1
    std::string reason;
};

namespace landing {
struct Entry;
using Watch=std::shared_ptr<Entry>;
struct Evidence {
    Id order{UINT32_MAX},planet{UINT32_MAX},colony{UINT32_MAX},ship{UINT32_MAX},species{UINT32_MAX},hours{UINT32_MAX};
    std::int64_t work{};
    bool consumed{},speciesObserved{};
};
#ifdef M56_PRODUCTION
bool Install(Address base) noexcept;
void Disable() noexcept;
bool Ready(Address base) noexcept;
bool First(Address base,Id country,Id fleet,Id& ship,Id& species) noexcept;
Watch Arm(Address base,Id country,Id fleet,Id ship,Id species,Id system,Id planet,Id native) noexcept;
std::optional<Evidence> Read(const Watch& watch) noexcept;
nlohmann::json Describe(const Watch& watch,bool includeSettlement=false);
#else
inline bool Ready(Address) noexcept {return false;}
inline Watch Arm(Address,Id,Id,Id,Id,Id,Id,Id) noexcept {return {};}
inline std::optional<Evidence> Read(const Watch&) noexcept {return {};}
inline nlohmann::json Describe(const Watch&,bool=false){return nullptr;}
#endif
}

bool Available(Address base) noexcept;
Rules EmpireRules(Address base, Id country);
PlanetState ReadPlanet(Address base, Id country, Id planet);
std::optional<bool> PlanetPotential(Address base, Id planet);
std::optional<bool> CanColonize(Address base, Id country, Id planet, std::string& reason);
std::optional<std::vector<Id>> ListSpecies(Address base, Id country);
std::string SpeciesName(Address base, Id species);
void Describe(Address base, Id country, Id planet, const std::optional<std::vector<Id>>& species,
              nlohmann::json& row);
} // namespace ai_player::colonization
