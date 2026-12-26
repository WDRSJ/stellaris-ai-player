#pragma once
#include "domains/native_setting.hpp"
#include "domains/empire_settings.hpp"

namespace ai_player::auto_research {
using Id = std::uint32_t;
using Ptr = std::uintptr_t;
using Byte = std::uint8_t;
using J = nlohmann::json;
namespace cmd = sdk::cmd::auto_research_technology_command;
inline constexpr char Action[] = "auto_research";
inline constexpr std::array<const char*,3> Areas{"physics","society","engineering"};

// Windows 4.6.2. Factory 7A1640 initializes (invalid country, area 3, false).
// Execute 78A3C0..78A416 dispatches on area 0/1/2, changing only bit 0/1/2
// in CTechnologyStatus. This preference neither chooses a tech nor releases Hold.
static_assert(sdk::kExeTimestamp == 0x6B12A621 && cmd::kSize == 0x28 &&
    cmd::country == 0x20 && cmd::tech_area == 0x24 && cmd::set_enabled == 0x25);
inline constexpr Ptr Destroy = 0x1CAFD0, Check = 0x78A5B0, Run = 0x78A380;
inline constexpr Ptr RunBytes = 0x4C02BCFE61158B48ULL;
inline bool Profile(Ptr base) noexcept {
    using engine::Pointer;
    const auto table = base + cmd::kVtableRva;
    return base && Pointer(table) == base + Destroy && Pointer(table + 0x40) == base + Check &&
        Pointer(table + 0x48) == base + Run && Pointer(table + 0x50) == base + 0x79FFE0 &&
        Pointer(table + 0xA0) == base + 0x78A420 && Pointer(table + 0xA8) == base + 0x78A4F0 &&
        Pointer(base + 0x79FFE0) == 0xCCCCC300003E86B8ULL &&
        Pointer(base + cmd::kFactoryRva) == 0x000028B928EC8348ULL &&
        Pointer(base + Destroy) == 0x8D4820EC83485340ULL && Pointer(base + Check) == 0x2D158B4828EC8348ULL &&
        Pointer(base + 0x78A3DD) == 0xC30400001AA88A80ULL && m56::effects::entry(base, Run, RunBytes);
}

inline J Arguments(Byte area, bool desired) {
    return {{"action",Action},{"area",Areas.at(area)},{"enabled",desired},{"commit",true}};
}
inline std::optional<Byte> Area(const J& args) {
    if (!args.is_object() || args.size() != 4 || !args.contains("action") || args.at("action") != Action ||
        !args.contains("area") || !args.contains("enabled") || !args.at("enabled").is_boolean() ||
        !args.contains("commit") || args.at("commit") != true) return {};
    for (Byte area = 0; area < Areas.size(); ++area)
        if (args.at("area") == Areas[area]) return area;
    return {};
}
struct State {
    Ptr actor;
    std::array<bool,3> enabled;
};
inline std::optional<State> Current(Ptr base, Id country) {
    const auto actor = engine::Resolve(base, sdk::db::CCountry, sdk::rt::CCountry_id, country);
    const empire_settings::AutoResearch settings(actor, country);
    State state{actor, {}};
    for (Byte i = 0; i < Areas.size(); ++i) {
        const auto value = settings.enabled(i);
        if (!value) return {};
        state.enabled[i] = *value;
    }
    return state;
}
inline bool Decode(Ptr base, Id country, Ptr command, J& args) {
    Id owner{};
    Byte area{}, desired{};
    if (!command || country == engine::InvalidId || engine::Pointer(command) != base + cmd::kVtableRva ||
        !engine::Read(command + cmd::country, owner) || owner != country ||
        !engine::Read(command + cmd::tech_area, area) || area >= Areas.size() ||
        !engine::Read(command + cmd::set_enabled, desired) || desired > 1) return false;
    args = Arguments(area, desired != 0);
    return true;
}
using Command = native_setting::Command<cmd::kVtableRva,cmd::kFactoryRva,Destroy,Check,Run>;
inline bool Make(Command& probe, Id country, Byte area, bool desired) noexcept {
    if (!probe.allocate()) return false;
    __try {
        Id empty{};
        std::uint16_t setting{};
        if (!engine::Read(probe.value + cmd::country, empty) || empty != engine::InvalidId ||
            !engine::Read(probe.value + cmd::tech_area, setting) || setting != 3) return false;
        *reinterpret_cast<Id*>(probe.value + cmd::country) = country;
        *reinterpret_cast<Byte*>(probe.value + cmd::tech_area) = area;
        *reinterpret_cast<Byte*>(probe.value + cmd::set_enabled) = desired;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
inline std::optional<State> Capture(Ptr base, Id country, const J& args) {
    const auto area = Area(args);
    if (!area || !Profile(base)) return {};
    const auto state = Current(base, country);
    if (!state || state->enabled[*area] == args.at("enabled").get<bool>()) return {};
    return state;
}
inline bool Prepare(Ptr base, Id country, const J& args, Ptr& command, J& out) {
    const auto area = Area(args);
    if (command || !area || !Profile(base)) return false;
    const auto view = Current(base, country);
    if (!view) { out["reason"] = "auto_research_unavailable"; return false; }
    const bool desired = args.at("enabled").get<bool>();
    if (view->enabled[*area] == desired) { out["reason"] = "already_selected"; return false; }
    Command probe{base};
    J decoded;
    if (!Make(probe, country, *area, desired) || !Decode(base, country, probe.value, decoded) || decoded != args) return false;
    if (const auto result = probe.valid(); result != 1) {
        out["reason"] = result == 0 ? "native_auto_research_rejected" : "native_validation_unavailable";
        return false;
    }
    command = std::exchange(probe.value, 0);
    return true;
}
inline bool Transition(Id country, const J& args, const State& before, const State& after, J& out) {
    const auto area = Area(args);
    if (!area || !before.actor || before.actor != after.actor || country == engine::InvalidId) return false;
    const bool desired = args.at("enabled").get<bool>();
    auto expected = before.enabled;
    if (expected[*area] == desired) return false;
    expected[*area] = desired;
    if (expected != after.enabled) return false;
    out.update({{"country_id",country},{"action",Action},{"area",Areas[*area]},{"previous_enabled",!desired},
        {"enabled",desired},{"other_areas_preserved",true},{"completion_scope",Action},
        {"readback_confirmed",true},{"completion_confirmed",true},{"completed",true}});
    return true;
}
inline bool Result(Ptr base, Id country, const J& args, const State& before, J& out) {
    const auto after = Current(base, country);
    return after && Transition(country, args, before, *after, out);
}
inline std::string Execute(Ptr base, Id country, const J& args, J& out, const std::function<bool()>& live) {
    if (!Area(args)) { out = {{"submitted",false}}; return "invalid_request"; }
    return native_setting::Execute<Command>(base, country, args, out, live, Prepare, Capture, Result);
}
} // namespace ai_player::auto_research
