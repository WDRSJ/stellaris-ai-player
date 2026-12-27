#pragma once

#include "domains/empire_settings.hpp"
#include "domains/native_setting.hpp"
#include "domains/design_reason.hpp"
#include <array>

namespace ai_player::extra_fleet {
using Ptr = std::uintptr_t;
using Id = std::uint32_t;
using Byte = std::uint8_t;
using J = nlohmann::json;
using engine::InvalidId;
using engine::Pointer;
using engine::Read;
using engine::Resolve;
using empire_settings::Matches;
namespace ent = sdk::ent;
namespace db = sdk::db;
namespace rt = sdk::rt;
namespace down = sdk::cmd::downgrade_starbase_command;
namespace scrap = sdk::cmd::dismantle_starbase_command;
namespace retire = sdk::cmd::disband_fleets_command;
namespace evade = sdk::cmd::set_force_evasive_pathfinding_command;
namespace rally = sdk::cmd::rally_troops_command;
namespace cloak = sdk::cmd::activate_cloaking;
namespace uncloak = sdk::cmd::deactivate_cloaking;
namespace growth = sdk::cmd::switch_space_fauna_growth_stance_command;

// 4.6.2. Keep the native command as the only writer. One action = one
// command, including CDisbandFleetsCommand with a singleton TPdxRef array.
enum Kind : unsigned { Downgrade, Dismantle, Disband, Evasive, Rally, Cloak, Uncloak, Growth };
struct Layout {
    const char* action;
    sdk::CmdSpec spec;
    Ptr check, run, runBytes, token, writer, reader, checkBytes;
};
inline constexpr Layout layouts[]{
    {"downgrade_starbase",down::kSpec,0x1ED3870,0x1ED3800,0x8B4820EC83485340ULL,
        0xCFE770,0x1ED3750,0x1ED37C0,0x74894808245C8948ULL},
    {"dismantle_starbase",scrap::kSpec,0x1ED3DC0,0x1ED3D50,0x8B4820EC83485340ULL,
        0x1ED5350,0x1ED3750,0x1ED37C0,0x74894808245C8948ULL},
    {"disband_fleet",retire::kSpec,0xB5A070,0xB597C0,0x56535508244C8948ULL,
        0x60FEF0,0xB5A160,0xB5A1B0,0x6C894808245C8948ULL},
    {"set_force_evasive_pathfinding",evade::kSpec,0xB63260,0xB69F60,0x4C027EDC39158B48ULL,
        0xB6B150,0xB69FC0,0xB6A030,0x48027F4939158B48ULL},
    {"toggle_fleet_rally_troops",rally::kSpec,0xB63260,0xB632B0,0x8B4820EC83485340ULL,
        0xB6CE70,0xB54D50,0xB54D90,0x48027F4939158B48ULL},
    {"activate_cloaking",cloak::kSpec,0xB66C10,0xB66450,0x74894808245C8948ULL,
        0xB6B720,0xB54D50,0xB54D90,0x8B4820EC83485340ULL},
    {"deactivate_cloaking",uncloak::kSpec,0xB674D0,0xB66CE0,0x74894810245C8948ULL,
        0xB6B690,0xB67580,0xB675F0,0x8B4820EC83485340ULL},
    {"set_space_fauna_growth_stance",growth::kSpec,0xB5EDB0,0xB5ED50,0x48027F8E49058B4CULL,
        0xB6C2F0,0xB5EEF0,0xB5EF80,0x8B4820EC83485340ULL}
};
static_assert(sdk::kExeTimestamp == 0x6B12A621 && down::starbase == 0x20 && down::actor == 0x24 &&
    scrap::starbase == down::starbase && scrap::actor == down::actor &&
    retire::fleet == 0x20 && retire::country == 0x38 && retire::kSize == 0x40 &&
    evade::fleet == 0x20 && evade::value == 0x24 && rally::fleet == evade::fleet &&
    cloak::fleet == 0x20 && uncloak::fleet == 0x20 && uncloak::forced == 0x28 &&
    growth::fleet == 0x20 && growth::stance == 0x24 && ent::CFleet::space_fauna_growth_stance == 0x464 &&
    ent::CStarbase::station == 0x98 && ent::CStarbase::level == 0x890 &&
    ent::CGalacticObject::starbases == 0x628 && ent::TFleetFlags::killed == 0x1268 &&
    ent::TFleetFlags::force_evasive_pathfinding == 0x1268 && ent::TFleetFlags::rally_troops == 0x1268);
inline constexpr Id Killed = 1u << 21, Avoid = 1u << 12, Gather = 1u << 8;
inline constexpr Id Cloaked = 1u << 13, Cooldown = 1u << 14;
inline constexpr Ptr Insert = 0x21D6C0, RefArray = 0x24E8370;
inline constexpr Ptr ShipSystem = 0xAC8; // CStarbase::GetSystem 8B43BC..8B4403

struct Snapshot {
    Id id{InvalidId}, system{InvalidId};
    Ptr actor{}, object{}, level{};
    bool enabled{};
    bool cooldown{};
    Id stance{};
};

// Dismantling an outpost may also remove sovereignty. Check the very same
// system before/after: 8BBB15 clears the first slot, 8BBB2B erases others.
inline std::optional<bool> Listed(Ptr base, Id system, Id station, Id owner = InvalidId) noexcept {
    const auto object = Resolve(base, db::CGalacticObject, rt::CGalacticObject_id, system);
    if (!object || (owner != InvalidId && !Matches(object + rt::CGalacticObject_owner,owner))) return {};
    const auto list = object + ent::CGalacticObject::starbases;
    Id count{};
    Ptr data{};
    if (!Read(list + rt::CPdxArray_count,count) || count > 4096 ||
        !Read(list + rt::CPdxArray_data,data) || (count && !data)) return {};
    bool found = false;
    for (Id i = 0; i < count; ++i) {
        Id ref{};
        if (!Read(data + sizeof(Id) * i,ref)) return {};
        if (ref == station) found = true;
    }
    if (!Matches(list + rt::CPdxArray_count,count) || data != Pointer(list + rt::CPdxArray_data)) return {};
    return found;
}

// DA37C0 dispatches to 81FDA0 on a country without human players. A stored
// rally bit alone is not evidence the game would honour the setting.
inline std::optional<bool> RallyAvailable(Ptr base, Ptr actor) noexcept {
    if (!actor || Pointer(base + 0x81FDA0) != 0x3D8020EC83485740ULL) return {};
    __try { return reinterpret_cast<bool(*)(Ptr)>(base + 0x81FDA0)(actor); }
    __except (EXCEPTION_EXECUTE_HANDLER) { return {}; }
}
// B66C10 checks the DLC and equipment. The executor additionally refuses
// cooldown or combat (D9F539..D9F58D), before D9F720 changes bit 13.
inline bool CanCloak(Ptr fleet) noexcept {
    const auto battle = Pointer(fleet+0x810);
    Id active{}, engagements{};
    return battle && Read(battle+0x32C,active) && (!active || (Read(fleet+0x7B4,engagements) && !engagements));
}
inline std::optional<Snapshot> Current(Kind kind, Ptr base, Id country, Id id) {
    Snapshot s;
    s.id = id;
    s.actor = Resolve(base, db::CCountry, rt::CCountry_id,country);
    if (!authority::Actor(base,country,s.actor)) return {};
    if (kind == Downgrade || kind == Dismantle) {
        s.object = Resolve(base,db::CStarbase,rt::CStarbase_id,id);
        Id ship{};
        if (!s.object || !empire_settings::OwnedStation(base,country,id) ||
            !Read(s.object + ent::CStarbase::station,ship)) return {};
        const auto vessel = Resolve(base,db::CShip,rt::CShip_id,ship);
        if (!vessel || !Read(vessel + ShipSystem,s.system) || Listed(base,s.system,id,country) != true) return {};
        s.level = Pointer(s.object + ent::CStarbase::level);
        if (!s.level) return {};
    } else {
        s.object = Resolve(base,db::CFleet,rt::CFleet_id,id);
        Id flags{};
        if (!s.object || !authority::OwnFleet(base,country,id) ||
            !Read(s.object + ent::TFleetFlags::killed,flags) || (flags & Killed)) return {};
        if (kind == Rally && RallyAvailable(base,s.actor) != true) return {};
        s.enabled = (flags & (kind == Rally ? Gather : kind == Evasive ? Avoid : Cloaked)) != 0;
        s.cooldown = (flags & Cooldown) != 0;
        if (kind == Growth && (!Read(s.object+ent::CFleet::space_fauna_growth_stance,s.stance) || s.stance>1)) return {};
    }
    return s;
}

// D98150..D9821D retires the ships and queues the fleet for cleanup. The
// reference can be readable for the rest of this step. A failed memory
// read cannot stand in for a confirmed removal.
inline bool Retired(Ptr base, const Snapshot& s) noexcept {
    const auto table = engine::OpenReferenceTable(base,db::CFleet);
    const auto index = s.id & rt::TPdxRef_index_mask;
    Ptr object{};
    if (!table.slots || index >= table.capacity ||
        !Read(table.slots + Ptr(index) * rt::TPdxRefDatabase_slot_size + rt::TPdxRefDatabase_slot_object,object)) return false;
    if (!object) return true;
    Id id{}, flags{};
    if (!Read(object + rt::CFleet_id,id)) return false;
    if (id != s.id) return true;
    return object == s.object && Read(object + ent::TFleetFlags::killed,flags) && (flags & Killed);
}

template<Kind K>
struct Operation {
    inline static constexpr Layout layout = layouts[K];
    inline static constexpr bool Station = K == Downgrade || K == Dismantle;
    inline static constexpr bool Setting = K == Rally || K == Evasive;
    inline static constexpr auto Action = layout.action;
    inline static constexpr auto Key = Station ? "starbase_id" : "fleet_id";
    inline static constexpr Ptr Check = layout.check, Run = layout.run, RunBytes = layout.runBytes;
    inline static constexpr Ptr Destroy = K == Disband ? 0x605D60 : K == Uncloak ? 0x1CAF90 : 0x1CAFD0;
    struct cmd { static constexpr Ptr kVtableRva = layout.spec.vtable_rva; };
    using Command = native_setting::Command<cmd::kVtableRva,layout.spec.factory_rva,Destroy,Check,Run>;
    using State = Snapshot;

    static bool Profile(Ptr base) noexcept {
        const Ptr table = base + cmd::kVtableRva;
        if (!base || Pointer(table) != base + Destroy || Pointer(table+0x40) != base + Check ||
            Pointer(table+0x48) != base + Run || Pointer(table+0x50) != base + layout.token ||
            Pointer(table+0xA0) != base + layout.writer || Pointer(table+0xA8) != base + layout.reader ||
            Pointer(base+layout.token) != (0xCCCCC300000000B8ULL | (Ptr(layout.spec.token) << 8)) ||
            Pointer(base+layout.spec.factory_rva) != (0xB928EC8348ULL | (Ptr(layout.spec.size)<<40)) ||
            Pointer(base+Destroy) != (K == Disband ? 0x83485708245C8948ULL : 0x8D4820EC83485340ULL) ||
            Pointer(base+Check) != layout.checkBytes || !m56::effects::entry(base,Run,RunBytes)) return false;
        if constexpr (Station) {
            if (Pointer(base+0x8B43FC) != 0x4100000AC8808B44ULL) return false;
            if constexpr (K == Downgrade) return Pointer(base+0x1ED3858) == 0xC48348FE9E79A3E9ULL &&
                Pointer(base+0x8BB284) == 0x4400000890AF8B48ULL;
            return Pointer(base+0x1ED3DA8) == 0xC48348FE9E7D03E9ULL &&
                Pointer(base+0x8BBB15) == 0x13EBFFFFFFFF01C7ULL;
        }
        if constexpr (K == Disband) return Pointer(base+Insert) == 0x6C894818245C8948ULL &&
            Pointer(base+0x60FED7) == 0x38478BFFC0D7E4E8ULL && Pointer(base+0xB59E42) == 0x158B480023E309E8ULL &&
            Pointer(base+0xD98210) == 0x12688F8915E9BA0FULL;
        if constexpr (K == Rally) return Pointer(base+0xB632F6) == 0xBAC933002404C5E8ULL &&
            Pointer(base+0xB63307) == 0xFEFF00001268A381ULL && Pointer(base+0xDA3821) == 0xE8C100001268838BULL;
        if constexpr (K == Cloak) return Pointer(base+0xB664B7) == 0x158B4800239074E8ULL &&
            Pointer(base+0xD9F576) == 0x8300000810838B48ULL && Pointer(base+0xD9F759) == 0x89C1330000200025ULL;
        if constexpr (K == Uncloak) return Pointer(base+0xB66D47) == 0x8085882440B60F41ULL &&
            Pointer(base+0xD9F614) == 0x4000000012688F81ULL && Pointer(base+0xD9F759) == 0x89C1330000200025ULL;
        if constexpr (K == Growth) return Pointer(base+0xB5EDA2) == 0x4648889244A8BULL &&
            Pointer(base+0x11622C9) == 0xC6FF00000464B08BULL && Pointer(base+0x11622D1) == 0x077D80000001E681ULL;
        return Pointer(base+0xB69FAD) == 0x6882310000100025ULL;
    }

    static Id Target(const J& args) {
        if (!args.is_object() || args.size() != (Setting || K == Growth ? 4u : 3u) ||
            !args.contains("action") || args.at("action") != Action ||
            !args.contains("commit") || args.at("commit") != true ||
            !args.contains(Key) || !args.at(Key).is_number_integer() ||
            (Setting && (!args.contains("enabled") || !args.at("enabled").is_boolean()))) return InvalidId;
        // The player control at 11622C9 cycles through exactly 0 and 1.
        if constexpr (K == Growth)
            if (!args.contains("stance") || !args.at("stance").is_number_integer() ||
                args.at("stance").get<std::uint64_t>() > 1) return InvalidId;
        const auto raw = args.at(Key).get<std::uint64_t>();
        return raw < InvalidId ? static_cast<Id>(raw) : InvalidId;
    }
    static bool Fill(Command& owner, Id country, Id id, bool desired) noexcept {
        if (!owner.allocate()) return false;
        const auto at = owner.value;
        __try {
            if constexpr (K == Disband) {
                const auto array = at + retire::fleet;
                if (!Matches(at+retire::country,InvalidId) || Pointer(array) != owner.base+RefArray ||
                    Pointer(array+8) || Pointer(array+0x10)) return false;
                // Same array inserter as the native copy constructor at 60FED7.
                reinterpret_cast<void(*)(Ptr,Id,const Id*,Id)>(owner.base+Insert)(array,0,&id,1);
                *reinterpret_cast<Id*>(at+retire::country) = country;
            } else {
                if (!Matches(at+0x20,InvalidId)) return false;
                *reinterpret_cast<Id*>(at+0x20) = id;
                if constexpr (Station) {
                    if (!Matches(at+down::actor,InvalidId)) return false;
                    *reinterpret_cast<Id*>(at+down::actor) = country;
                }
                if constexpr (K == Evasive) *reinterpret_cast<Byte*>(at+evade::value) = desired;
                if constexpr (K == Growth) *reinterpret_cast<Id*>(at+growth::stance) = desired;
            }
            return true;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    static bool Decode(Ptr base, Id country, Ptr command, J& args) {
        if (!command || country == InvalidId || Pointer(command) != base+cmd::kVtableRva) return false;
        Id id{};
        if constexpr (K == Disband) {
            const auto array = command + retire::fleet;
            if (!Matches(command+retire::country,country) || Pointer(array) != base+RefArray ||
                !Matches(array+rt::CPdxArray_count,1) || !Read(Pointer(array+rt::CPdxArray_data),id)) return false;
        } else {
            if (!Read(command+0x20,id) || (Station && !Matches(command+down::actor,country))) return false;
        }
        const auto before = Current(K,base,country,id);
        if (!before) return false;
        args = {{"action",Action},{Key,id},{"commit",true}};
        if constexpr (K == Evasive) {
            Byte value{};
            if (!Read(command+evade::value,value) || value>1) return false;
            args["enabled"] = value != 0;
        }
        if constexpr (K == Rally) args["enabled"] = !before->enabled;
        if constexpr (K == Growth) {
            Id stance{};
            if (!Read(command+growth::stance,stance) || stance>1) return false;
            args["stance"] = stance;
        }
        // Forced decloaking carries an optional country. The UI submits
        // no forced actor (117F484, 18E4941); reject that separate path.
        if constexpr (K == Uncloak) {
            Byte forced{};
            if (!Read(command+0x24,forced) || forced) return false;
        }
        return true;
    }
    static const char* Unavailable(const State& state,const J& args) {
        if constexpr (K == Growth) return args.at("stance") == state.stance ? "already_selected" : nullptr;
        if constexpr (Setting) return args.at("enabled") == state.enabled ? "already_selected" : nullptr;
        if constexpr (K == Cloak || K == Uncloak) {
            if ((K == Cloak) == state.enabled) return "already_selected";
            if (K == Cloak && state.cooldown) return "cloaking_cooldown";
            if (K == Cloak && !CanCloak(state.object)) return "cloaking_combat_or_unavailable";
        }
        return nullptr;
    }
    static std::optional<State> Capture(Ptr base, Id country, const J& args) {
        const auto id = Target(args);
        if (id == InvalidId || !Profile(base)) return {};
        const auto state = Current(K,base,country,id);
        if (!state || Unavailable(*state,args)) return {};
        return state;
    }
    static void Explain(Ptr base, Ptr probe, void* why) noexcept {
        __try { reinterpret_cast<bool(*)(Ptr,void*)>(base+Check)(probe,why); }
        __except (EXCEPTION_EXECUTE_HANDLER) {}
    }
    static bool Prepare(Ptr base, Id country, const J& args, Ptr& command, J& out) {
        const auto id = Target(args);
        if (command || id == InvalidId || !Profile(base)) return false;
        const auto before = Current(K,base,country,id);
        if (!before) { out["reason"] = "target_or_native_setting_unavailable"; return false; }
        const bool desired = K == Growth ? args.at("stance") == 1 : Setting && args.at("enabled").get<bool>();
        if (const auto reason = Unavailable(*before,args)) { out["reason"] = reason; return false; }
        Command probe{base};
        J decoded;
        if (!Fill(probe,country,id,desired) || !Decode(base,country,probe.value,decoded) || decoded != args) return false;
        if (const auto valid = probe.valid(); valid != 1) {
            if (valid == 0) {
                design_reason::NativeText why(base);
                if (auto text = why.output()) { Explain(base,probe.value,text); why.report(out); }
            }
            out["reason"] = valid == 0 ? "native_command_rejected" : "native_validation_unavailable";
            return false;
        }
        command = std::exchange(probe.value,0);
        return true;
    }
    static bool Result(Ptr base, Id country, const J& args, const State& before, J& out) {
        if (before.id == InvalidId || before.id != Target(args) || !before.object ||
            !authority::Actor(base,country,before.actor)) return false;
        if constexpr (K == Dismantle) {
            if (Listed(base,before.system,before.id) != false) return false;
            out.update({{"system_id",before.system},{"previous_level",engine::DefinitionKey(before.level)},{"starbase_removed",true}});
        } else if constexpr (K == Disband) {
            if (!Retired(base,before)) return false;
            out.update({{"fleet_removed",true},{"fleet_retired",true}});
        } else {
            const auto after = Current(K,base,country,before.id);
            if (!after || before.object != after->object) return false;
            if constexpr (K == Downgrade) {
                if (before.system != after->system || before.level == after->level) return false;
                out.update({{"previous_level",engine::DefinitionKey(before.level)},
                    {"current_level",engine::DefinitionKey(after->level)},{"downgraded",true}});
            } else if constexpr (K == Growth) {
                if (before.stance == after->stance || args.at("stance") != after->stance) return false;
                out.update({{"previous_stance",before.stance},{"stance",after->stance}});
            } else if constexpr (K == Cloak || K == Uncloak) {
                if (before.enabled == after->enabled || after->enabled != (K == Cloak) ||
                    (K == Uncloak && !after->cooldown)) return false;
                out.update({{"previous_cloaked",before.enabled},{"is_cloaked",after->enabled},
                    {"cloaking_cooldown",after->cooldown}});
            } else {
                if (before.enabled == after->enabled || args.at("enabled") != after->enabled) return false;
                out.update({{"previous_enabled",before.enabled},{"enabled",after->enabled}});
            }
        }
        out.update({{"country_id",country},{"action",Action},{Key,before.id},{"completion_scope",Action},
            {"readback_confirmed",true},{"completion_confirmed",true},{"completed",true}});
        return true;
    }
    static std::string Execute(Ptr base, Id country, const J& args, J& out, const std::function<bool()>& live) {
        if (Target(args) == InvalidId) { out = {{"submitted",false}}; return "invalid_request"; }
        return native_setting::Execute<Command>(base,country,args,out,live,Prepare,Capture,Result);
    }
};
} // namespace ai_player::extra_fleet

namespace ai_player {
using downgrade_starbase = extra_fleet::Operation<extra_fleet::Downgrade>;
using dismantle_starbase = extra_fleet::Operation<extra_fleet::Dismantle>;
using disband_fleet = extra_fleet::Operation<extra_fleet::Disband>;
using set_force_evasive_pathfinding = extra_fleet::Operation<extra_fleet::Evasive>;
using toggle_fleet_rally_troops = extra_fleet::Operation<extra_fleet::Rally>;
using activate_cloaking = extra_fleet::Operation<extra_fleet::Cloak>;
using deactivate_cloaking = extra_fleet::Operation<extra_fleet::Uncloak>;
using set_space_fauna_growth_stance = extra_fleet::Operation<extra_fleet::Growth>;
}

namespace ai_player::extra_fleet {
// Avoid allocating a command for every fleet on every page. The disband
// validator runs the same predicate once per member at B5A11E. No side
// effects or allocations from formatting rejection strings in read paths.
inline bool Idle(Ptr base) noexcept {
    const auto idler = Pointer(base + sdk::glob::g_CurrentInGameIdler);
    Byte busy{};
    return idler && Read(idler + rt::CInGameIdler_busy,busy) && !busy;
}
inline int CanRetire(Ptr base, Ptr fleet, Ptr actor) noexcept {
    if (Pointer(base+0xB5A11E) != 0x75C084002323ADE8ULL ||
        Pointer(base+0xD8C4D0) != 0x74894808245C8948ULL) return -1;
    __try { return reinterpret_cast<bool(*)(Ptr,Ptr,void*)>(base+0xD8C4D0)(fleet,actor,nullptr) ? 1 : 0; }
    __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
template<class Op>
inline int NativeOption(Ptr base, Id country, Id id) {
    if (!Op::Profile(base)) return -1;
    typename Op::Command probe{base};
    return Op::Fill(probe,country,id,false) ? probe.valid() : -1;
}
inline void FleetOptions(Ptr base, Id country, Id id, J& row) {
    const auto fleet = Resolve(base,db::CFleet,rt::CFleet_id,id);
    Id flags{};
    if (!fleet || !Read(fleet+ent::TFleetFlags::killed,flags) || (flags&Killed) ||
        !authority::OwnFleet(base,country,id)) return;
    if (set_force_evasive_pathfinding::Profile(base)) row["force_evasive_pathfinding"] = (flags&Avoid) != 0;
    if (!Idle(base)) return;
    const auto actor = Resolve(base,db::CCountry,rt::CCountry_id,country);
    if (!actor) return;
    if (toggle_fleet_rally_troops::Profile(base)) {
        if (auto valid = RallyAvailable(base,actor)) {
            row["rally_troops_available"] = *valid;
            row["rally_troops"] = *valid && (flags&Gather);
        }
    }
    if (disband_fleet::Profile(base)) {
        const int valid = CanRetire(base,fleet,actor);
        if (valid >= 0) row["can_disband_fleet"] = valid == 1;
    }
    if (activate_cloaking::Profile(base) && deactivate_cloaking::Profile(base)) {
        const bool active = (flags & Cloaked) != 0;
        row["is_cloaked"] = active;
        row["cloaking_cooldown"] = (flags & Cooldown) != 0;
        const int valid = active ? NativeOption<deactivate_cloaking>(base,country,id) :
            (flags & Cooldown) || !CanCloak(fleet) ? 0 : NativeOption<activate_cloaking>(base,country,id);
        if (valid >= 0) {
            row["can_activate_cloaking"] = !active && valid == 1;
            row["can_deactivate_cloaking"] = active && valid == 1;
        }
    }
    Id stance{};
    if (NativeOption<set_space_fauna_growth_stance>(base,country,id) == 1 &&
        Read(fleet+ent::CFleet::space_fauna_growth_stance,stance) && stance <= 1)
        row["space_fauna_growth_stance"] = stance;
}
inline void StationOptions(Ptr base,Id country,Id id,J& row) {
    if (!Idle(base) || !empire_settings::OwnedStation(base,country,id)) return;
    const auto reduce = NativeOption<downgrade_starbase>(base,country,id);
    const auto remove = NativeOption<dismantle_starbase>(base,country,id);
    if (reduce>=0) row["can_downgrade_starbase"] = reduce == 1;
    if (remove>=0) row["can_dismantle_starbase"] = remove == 1;
}
}
