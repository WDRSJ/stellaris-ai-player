#pragma once
#include "domains/native_setting.hpp"
#include "domains/space.hpp"
#include "domains/system_restrictions.hpp"

namespace ai_player::system_restriction {
using Id = std::uint32_t;
using Ptr = std::uintptr_t;
using J = nlohmann::json;
namespace cmd = sdk::cmd::toggle_restricted_system_command;
inline constexpr char Action[] = "set_system_restriction";

// Windows 4.6.2. The writer/reader at 794820/7948B0 use the two full
// references and a one-byte desired value. The true branch at 794686 adds a
// missing reference to country+2C08. The false branch calls 823620 to remove
// that reference. Neither branch charges a resource or issues fleet orders.
static_assert(sdk::kExeTimestamp == 0x6B12A621 && cmd::kSize == 0x30 &&
    cmd::country == 0x20 && cmd::system == 0x24 && cmd::setting == 0x28);
inline constexpr Ptr Destroy = 0x1CAF90, Check = 0x794770, Run = 0x794630;
inline constexpr Ptr RunBytes = 0xAD058B4C28EC8348ULL;
inline bool Profile(Ptr base) noexcept {
    using engine::Pointer;
    const auto table = base + cmd::kVtableRva;
    return base && Pointer(table) == base + Destroy && Pointer(table + 0x40) == base + Check &&
        Pointer(table + 0x48) == base + Run && Pointer(table + 0x50) == base + 0x1F9940 &&
        Pointer(table + 0xA0) == base + 0x794820 && Pointer(table + 0xA8) == base + 0x7948B0 &&
        Pointer(base + 0x1F9940) == 0xCCCCC300003BC3B8ULL &&
        Pointer(base + cmd::kFactoryRva) == 0x000030B928EC8348ULL &&
        Pointer(base + Destroy) == 0x8D4820EC83485340ULL && Pointer(base + Check) == 0x8B4820EC83485340ULL &&
        Pointer(base + 0x794675) == 0x180D8B4C00287A80ULL && Pointer(base + 0x794713) == 0xE800002C08888D49ULL &&
        Pointer(base + 0x82366C) == 0xE800002C08C18148ULL && m56::effects::entry(base, Run, RunBytes);
}

inline J Arguments(Id system, bool desired) {
    return {{"action",Action},{"system_id",system},{"restricted",desired},{"commit",true}};
}
inline bool Valid(const J& args) {
    const auto system = args.find("system_id");
    return args.is_object() && args.size() == 4 && args.contains("action") && args.at("action") == Action &&
        system != args.end() && system->is_number_integer() && *system >= 0 && *system < engine::InvalidId &&
        args.contains("restricted") && args.at("restricted").is_boolean() &&
        args.contains("commit") && args.at("commit") == true;
}
struct State {
    Ptr actor, object;
    space::SystemRestrictions restrictions;
};
inline std::optional<State> Current(Ptr base, Id country, Id system) {
    if (!space::RouteSystem(base, country, system, nullptr)) return {};
    const auto actor = engine::Resolve(base, sdk::db::CCountry, sdk::rt::CCountry_id, country);
    const auto object = engine::Resolve(base, sdk::db::CGalacticObject, sdk::rt::CGalacticObject_id, system);
    if (!actor || !object) return {};
    State view{actor, object, {actor, country}};
    if (!view.restrictions.selected(country, system).has_value()) return {};
    return view;
}
inline bool Decode(Ptr base, Id country, Ptr command, J& args) {
    Id owner{}, system{};
    std::uint8_t value{};
    if (!command || country == engine::InvalidId || engine::Pointer(command) != base + cmd::kVtableRva ||
        !engine::Read(command + cmd::country, owner) || owner != country ||
        !engine::Read(command + cmd::system, system) || system == engine::InvalidId ||
        !engine::Read(command + cmd::setting, value) || value > 1) return false;
    args = Arguments(system, value != 0);
    return true;
}

struct Command : native_setting::Command<cmd::kVtableRva,cmd::kFactoryRva,Destroy,Check,Run> {
    using native_setting::Command<cmd::kVtableRva,cmd::kFactoryRva,Destroy,Check,Run>::Command;
    bool make(Id country, Id system, bool desired) noexcept {
        if (!allocate()) return false;
        __try {
            std::uint64_t empty{};
            std::uint8_t initial{};
            if (!value || engine::Pointer(value) != base + cmd::kVtableRva ||
                !engine::Read(value + cmd::country, empty) || empty != UINT64_MAX ||
                !engine::Read(value + cmd::setting, initial) || initial) return false;
            *reinterpret_cast<Id*>(value + cmd::country) = country;
            *reinterpret_cast<Id*>(value + cmd::system) = system;
            *reinterpret_cast<std::uint8_t*>(value + cmd::setting) = desired;
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
};
inline std::optional<State> Capture(Ptr base, Id country, const J& args) {
    if (!Valid(args) || !Profile(base)) return {};
    const auto system = args.at("system_id").get<Id>();
    auto state = Current(base, country, system);
    if (!state || state->restrictions.selected(country, system) != !args.at("restricted").get<bool>()) return {};
    return state;
}
inline bool Prepare(Ptr base, Id country, const J& args, Ptr& command, J& out) {
    if (command || !Valid(args) || !Profile(base)) return false;
    const auto system = args.at("system_id").get<Id>();
    const auto desired = args.at("restricted").get<bool>();
    const auto view = Current(base, country, system);
    if (!view) { out["reason"] = "system_restriction_unavailable"; return false; }
    if (view->restrictions.selected(country, system) == desired) {
        out["reason"] = "already_selected";
        return false;
    }
    Command probe{base};
    J decoded;
    if (!probe.make(country, system, desired) || !Decode(base, country, probe.value, decoded) || decoded != args) return false;
    if (const auto result = probe.valid(); result != 1) {
        out["reason"] = result == 0 ? "native_system_restriction_rejected" : "native_validation_unavailable";
        return false;
    }
    command = std::exchange(probe.value, 0);
    return true;
}
// Check only a requested visible system. Never construct commands for an
// entire galaxy listing. Validation does not submit a command.
inline void Describe(Ptr base, Id country, Id system, J& page, bool authorized) {
    if (!page.contains("systems") || !page.at("systems").is_array()) return;
    for (auto& row : page.at("systems")) {
        if (!row.contains("system_id") || row.at("system_id") != system ||
            !row.contains("restricted_by_empire") || !row.at("restricted_by_empire").is_boolean()) continue;
        auto& check = row["restriction_check"];
        check = {{"action",Action},{"native_valid",nullptr},{"submission_supported",false}};
        if (!Profile(base)) return;
        Command probe{base};
        const auto args = Arguments(system, !row.at("restricted_by_empire").get<bool>());
        if (Prepare(base, country, args, probe.value, check)) {
            check.update({{"native_valid",true},{"cost_raw",J::object()},{"submission_supported",authorized}});
            if (authorized) check["arguments"] = args;
        } else if (check.value("reason","") == "native_system_restriction_rejected") check["native_valid"] = false;
        return;
    }
}
inline bool Transition(Id country, const J& args, const State& before, const State& after, J& out) {
    if (!Valid(args) || !before.actor || before.actor != after.actor || !before.object || before.object != after.object)
        return false;
    const auto system = args.at("system_id").get<Id>();
    const auto desired = args.at("restricted").get<bool>();
    if (!before.restrictions.changedOnly(after.restrictions, country, system, desired)) return false;
    out.update({{"country_id",country},{"action",Action},{"system_id",system},{"previous_restricted",!desired},
        {"restricted",desired},{"other_restrictions_preserved",true},{"completion_scope","system_restriction"},
        {"readback_confirmed",true},{"completion_confirmed",true},{"completed",true}});
    return true;
}
inline bool Result(Ptr base, Id country, const J& args, const State& before, J& out) {
    const auto after = Current(base, country, args.at("system_id").get<Id>());
    return after && Transition(country, args, before, *after, out);
}
inline std::string Execute(Ptr base, Id country, const J& args, J& out, const std::function<bool()>& live) {
    if (!Valid(args)) { out = {{"submitted",false}}; return "invalid_request"; }
    return native_setting::Execute<Command>(base, country, args, out, live, Prepare, Capture, Result);
}
} // namespace ai_player::system_restriction
