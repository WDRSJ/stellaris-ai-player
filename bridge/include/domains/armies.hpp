#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <nlohmann/json.hpp>

namespace ai_player::armies {
nlohmann::json Summary(std::uintptr_t base,std::uint32_t country);
nlohmann::json List(std::uintptr_t base,std::uint32_t country,const nlohmann::json& params);
bool InTransport(std::uintptr_t base,std::uint32_t country,std::uint32_t army,std::uint32_t fleet);

struct Position {
    std::uint32_t planet=UINT32_MAX, colony=UINT32_MAX, carrier=UINT32_MAX;
    std::uint32_t fleet=UINT32_MAX, ship=UINT32_MAX, combat=UINT32_MAX;
    bool attacker{};
    std::uint32_t owner=UINT32_MAX, controller=UINT32_MAX;
    std::uint32_t landing_order=UINT32_MAX, landing_colony=UINT32_MAX;
    std::optional<bool> occupied_by_us;
    bool operator==(const Position&) const = default;
};
struct ManifestRead {
    std::map<std::uint32_t,Position> located;
    std::set<std::uint32_t> absent, unverified;
};
std::optional<ManifestRead> ReadManifest(std::uintptr_t base,std::uint32_t country,
    const std::set<std::uint32_t>& manifest);
std::optional<std::set<std::uint32_t>> TransportManifest(std::uintptr_t base,
    std::uint32_t country,std::uint32_t fleet);
class Watch {
    std::uint32_t country_=UINT32_MAX;
    std::optional<std::map<std::uint32_t,Position>> last_;
    bool gap_{};
public:
    void Sample(std::uintptr_t base,std::uint32_t country,const std::string& date,nlohmann::json& events);
};
} // namespace ai_player::armies
