#ifdef M56_PRODUCTION
#include "core/observer_mode.hpp"
#include "core/p0.hpp"
#include "core/strategy.hpp"
#endif
#include "hooks/construction_decision.hpp"

#include "core/plugin.hpp"
#include "domains/construction_control.hpp"
#include "domains/construction_native.hpp"
#include "domains/charge_readback.hpp"
#include "sdk/access.hpp"
#include <MinHook.h>
#include <intrin.h>

#include <array>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <cstring>
#include <string_view>

namespace ai_player::construction_hooks {
namespace {

using Address = std::uintptr_t;
using Id = std::uint32_t;
using Post = bool (*)(Address country_ai, Address command);
using DailyUpdate = void (*)(Address game_state);
using AutomationCheck = bool (*)(Address colony, Address country, Address queue, Address buildable,
    Address available, Address upkeep, Address cost_out, Address upkeep_out);
namespace cmd = sdk::cmd::add_buildable_to_queue_command;

constexpr Address PostRva = 0xD00950;
constexpr Address PostWithUpkeepRva = 0xCFFC60;
constexpr Address AutomationCheckRva = 0xFA1710;
constexpr Address ConstructRva = 0xBDC150;
constexpr Address DestroyRva = 0xBDC370;
constexpr Address ValidateRva = 0xBDC3B0;
constexpr Address ExecuteWithItemIdRva = 0xBDC5B0;
constexpr Address DailyCallRva = 0x2EE7BC;
constexpr Address CountryAiCountryId = 0x3A0;

Address image{};
Post native_post{};
Post native_post_with_upkeep{};
AutomationCheck native_automation_check{};
DailyUpdate native_daily_update{};
LogicDayCallback logic_day_callback{};
std::atomic_bool active{};
thread_local Address logic_state{};
thread_local unsigned dsh_submission_depth{};

struct DshSubmission {
    DshSubmission() noexcept { ++dsh_submission_depth; }
    ~DshSubmission() { --dsh_submission_depth; }
    DshSubmission(const DshSubmission&) = delete;
    DshSubmission& operator=(const DshSubmission&) = delete;
};

std::size_t BuildableSize(Address vtable) noexcept {
    if (vtable == image + sdk::vt::CBuildableDistrict) return 0x18;
    if (vtable == image + construction::BlockerTable && construction::BlockerProfile(image)) return 0x18;
    if (vtable == image + construction::ReplaceDistrictTable && construction::ReplaceDistrictProfile(image)) return 0x28;
    if (vtable == image + construction::ZoneTable && construction::ZoneProfile(image)) return sizeof(construction::Buildable);
    if (vtable == image + sdk::vt::CBuildableBuilding ||
        !construction::BuildingAction(vtable-image).empty()) return sizeof(construction::Buildable);
    return 0;
}

bool IsNewBuilding(Address buildable) {
    Id existing{};
    return engine::Read(buildable + offsetof(construction::Buildable, building_id), existing)
        && existing == engine::InvalidId;
}

bool LiveLogicState(Address state) noexcept {
    if (!state || engine::Pointer(image + sdk::glob::g_CurrentGameState) != state) return false;
    const auto idler = engine::Pointer(image + sdk::glob::g_CurrentInGameIdler);
    Address loading{};
    std::uint8_t multiplayer{}, allow_access{};
    return idler && engine::Read(image + sdk::glob::s_pLoadGameProgress, loading) && !loading
        && engine::Read(idler + sdk::rt::CGameIdler_is_multiplayer, multiplayer) && !multiplayer
        && engine::Read(image + sdk::glob::g_AllowGlobalGameStateAccess, allow_access) && allow_access;
}

void OnNativeDailyUpdate(Address state) {
    const auto caller = reinterpret_cast<Address>(_ReturnAddress());
    native_daily_update(state);
    // Only the serial HandleTurnTick -> DailyUpdate edge, after the daily update has returned.
    if (!active.load() || !logic_day_callback || logic_state || caller != image + DailyCallRva + 5
        || !LiveLogicState(state)) return;
    logic_state = state;
    logic_day_callback(state);
    logic_state = 0;
}

// Both native AI branches take the country AI in RCX and the same queue
// command in RDX. At CDD75C the engine selects one branch before validation,
// cloning or budget reservation. No DSH command is sent through either hook.
bool Bound(Id country) noexcept {
#ifdef M56_PRODUCTION
    if(m56::p0::held(country,1))return true;
#endif
    return construction::IsBound(country);
}
bool ShouldHold(Id country,Id planet,const char* type,std::string_view origin){
#ifdef M56_PRODUCTION
    if(m56::p0::intercept(country,1))return true;
#endif
    return construction::Holds(country,planet,type,origin);
}
bool BlockCountryPost(Address ai, Address command, std::string_view source) noexcept {
    if (dsh_submission_depth || !SuppressionEnabled() || !ai || !command
        || engine::Pointer(command) != image + cmd::kVtableRva) return false;
    Id country{}, ai_country{}, queue{}, colony{};
    if (!engine::Read(command + cmd::country, country) || !Bound(country)
        || !engine::Read(ai + CountryAiCountryId, ai_country) || ai_country != country
        || !engine::Read(command + cmd::queue, queue)) return false;
    const auto buildable = engine::Pointer(command + 0x20);
    const auto vtable = engine::Pointer(buildable);
    const bool district = vtable == image + sdk::vt::CBuildableDistrict;
    if (!district && (vtable != image + sdk::vt::CBuildableBuilding || !IsNewBuilding(buildable))) return false;
    if (!engine::Read(buildable + offsetof(construction::Buildable, colony_id), colony)) return false;
    try {
        const auto entry = construction::ResolveColony(image, country, colony);
        const auto& p = entry.target;
        return entry.reason.empty() && p.queue && p.queue_id == queue
            && ShouldHold(country, p.planet_id, district ? "district" : "building", source);
    } catch (...) {
        OutputDebugStringA("Stellaris AI Player: construction post filter failed");
        return false;
    }
}

bool OnNativePost(Address ai, Address command) {
    if (BlockCountryPost(ai, command, "country_ai")) return false;
    return native_post(ai, command);
}

bool OnNativePostWithUpkeep(Address ai, Address command) {
    if (BlockCountryPost(ai, command, "country_ai_upkeep")) return false;
    return native_post_with_upkeep(ai, command);
}

bool BlockAutomation(Address caller, Address colony, Address country, Address queue, Address buildable) {
    if (dsh_submission_depth || !SuppressionEnabled()) return false;
#ifdef M56_PRODUCTION
    // Match before native spending. The full-strategy path also covers the
    // other four builders. Do not broaden a construction-only Hold.
    if (m56::strategy::available() && m56::strategy::automation_site(caller-image)) {
        Id actor{}, target{};
        if (country && colony && queue && buildable && engine::Read(country+sdk::rt::CCountry_id,actor)
            && m56::strategy::held(actor)
            && m56::strategy::autonomous_actor(image,country,actor)
            && engine::Read(colony+sdk::rt::CColony_id,target)) {
            const auto entry=construction::ResolveColony(image,actor,target);
            const auto& p=entry.target;
            if (entry.reason.empty() && p.colony==colony && p.country==country && p.queue==queue
                && m56::strategy::suppress(actor,"colony_automation")) return true;
        }
    }
#endif
    // FA1710 is shared by six native builders. These two callers copy a district or a
    // building after the AL test. A false return skips both resource subtraction loops.
    const bool district = caller == image + 0xFA0C10;
    if (!district && (caller != image + 0xFA1370 || !IsNewBuilding(buildable))) return false;
    Id country_id{}, colony_id{};
    if (!country || !colony || !queue || !engine::Read(country + sdk::rt::CCountry_id, country_id)
        || !Bound(country_id) || !engine::Read(colony + sdk::rt::CColony_id, colony_id)) return false;
    const auto entry = construction::ResolveColony(image, country_id, colony_id);
    const auto& p = entry.target;
    return entry.reason.empty() && p.colony == colony && p.country == country && p.queue == queue
        && ShouldHold(country_id, p.planet_id, district ? "district" : "building", "colony_automation");
}

__declspec(noinline) bool OnAutomationCheck(Address colony, Address country, Address queue, Address buildable,
    Address available, Address upkeep, Address cost_out, Address upkeep_out) {
    try {
        if (BlockAutomation(reinterpret_cast<Address>(_ReturnAddress()), colony, country, queue, buildable))
            return false;
    } catch (...) {
        OutputDebugStringA("Stellaris AI Player: colony automation filter failed");
    }
    const bool valid=native_automation_check(colony, country, queue, buildable, available, upkeep, cost_out, upkeep_out);
#ifdef M56_PRODUCTION
    m51::observer::automation_sample(colony,country,queue,reinterpret_cast<Address>(_ReturnAddress()),valid);
#endif
    return valid;
}

bool NativeCall(Address base, Address call, Address target) noexcept {
    std::uint8_t opcode{};
    std::int32_t displacement{};
    return engine::Read(base + call, opcode) && opcode == 0xE8
        && engine::Read(base + call + 1, displacement)
        && static_cast<std::int64_t>(call + 5) + displacement == static_cast<std::int64_t>(target);
}

bool MatchesConstruction(Address base) noexcept {
    return MatchesBuild(base)
        && engine::Pointer(base + cmd::kVtableRva + 8 * sizeof(Address)) == base + ValidateRva
        && engine::Pointer(base + cmd::kVtableRva + 9 * sizeof(Address)) == base + 0xBDC470
        && NativeCall(base, 0xBDC452, 0xBDC7E0)
        && NativeCall(base, 0xBDCA63, 0x8165E0)
        && NativeCall(base, 0xBDCAD4, 0x89E140)
        && NativeCall(base, 0xBDC479, ExecuteWithItemIdRva)
        && NativeCall(base, 0xBDC6E6, 0x89E550)
        && NativeCall(base, 0x89E6AE, 0x89F080)
        && NativeCall(base, 0x89F3E0, 0x8E1B00)
        && NativeCall(base, DailyCallRva, sdk::fn::CGameState_DailyUpdate)
        && engine::Pointer(base + sdk::vt::CBuildableDistrict) == base + 0x16D680
        && engine::Pointer(base + sdk::vt::CBuildableBuilding) == base + 0x1CB380
        && NativeCall(base, 0xCD89C9, ConstructRva)
        && NativeCall(base, 0xCD89D7, PostRva)
        && NativeCall(base, 0xCDD75E, PostRva)
        && NativeCall(base, 0xCDD765, PostWithUpkeepRva)
        && NativeCall(base, 0xCFFD25, 0xBDC7E0)
        && NativeCall(base, 0xCFFE1E, 0xC91860)
        && NativeCall(base, 0xCFFE32, 0xC8E1F0)
        && NativeCall(base, 0xCFFE6D, 0xC8D560)
        && NativeCall(base, 0xCFFE88, 0xC8D820)
        && NativeCall(base, 0xCD8A35, DestroyRva)
        && NativeCall(base, 0xFA0C0B, AutomationCheckRva)
        && NativeCall(base, 0xFA136B, AutomationCheckRva)
        && NativeCall(base, 0xFA0CCD, 0x89E550)
        && NativeCall(base, 0xFA1438, 0x89E550)
        && NativeCall(base, 0xD009F6, 0xBDC7E0)
        && NativeCall(base, 0xD00A91, 0xC91860)
        && NativeCall(base, 0xD00AA0, 0xC8E1F0)
        && NativeCall(base, 0xFA0C84, sdk::kRvaEngineAlloc);
}

struct Hook {
    Address rva;
    void* callback;
    void** original;
    bool installed{};
};
std::array hooks{
    Hook{PostWithUpkeepRva, reinterpret_cast<void*>(&OnNativePostWithUpkeep),
        reinterpret_cast<void**>(&native_post_with_upkeep)},
    Hook{PostRva, reinterpret_cast<void*>(&OnNativePost), reinterpret_cast<void**>(&native_post)},
    Hook{AutomationCheckRva, reinterpret_cast<void*>(&OnAutomationCheck), reinterpret_cast<void**>(&native_automation_check)},
    Hook{sdk::fn::CGameState_DailyUpdate, reinterpret_cast<void*>(&OnNativeDailyUpdate), reinterpret_cast<void**>(&native_daily_update)}
};

} // namespace

bool Install(Address base, LogicDayCallback on_logic_day) noexcept {
    if (active.load()) return base == image;
    if (image || !on_logic_day || !MatchesConstruction(base)) return false;
    image = base;
    logic_day_callback = on_logic_day;
    for (auto& hook : hooks) {
        void* target = reinterpret_cast<void*>(image + hook.rva);
        if (MH_CreateHook(target, hook.callback, hook.original) != MH_OK
            || MH_EnableHook(target) != MH_OK) {
            Remove();
            return false;
        }
        hook.installed = true;
    }
    active.store(true);
    return true;
}

bool Available() noexcept { return active.load(); }
// The release store to active follows successful installation of every required hook.
bool NextDayEnabled() noexcept { return Available() && logic_day_callback != nullptr; }
bool WeeklyEnabled() noexcept { return false; }
bool SuppressionEnabled() noexcept { return Available(); }

bool IsLogicTickFor(Address state) noexcept {
    return Available() && logic_state && logic_state == state && LiveLogicState(state);
}

void Remove() noexcept {
    active.store(false);
    for (auto& hook : hooks) {
        if (hook.installed) {
            // The DLL stays pinned. Keep original trampolines alive for in-flight callers.
            MH_DisableHook(reinterpret_cast<void*>(image + hook.rva));
            hook.installed = false;
        }
    }
}

namespace {

bool ValidateForExecution(void* command, engine::detail::CString& explanation, bool& valid) noexcept {
    using Validate = bool (*)(void*, engine::detail::CString*);
    __try {
        valid = reinterpret_cast<Validate>(image + ValidateRva)(command, &explanation);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

SubmitResult SubmitCommand(const construction::Planet& planet, const construction::Buildable& value,
    Id* item_id, std::string* reason, charge::ExecutionWindow* window) {
    const auto size = BuildableSize(value.vtable);
    const bool blocker = value.vtable == image + construction::BlockerTable;
    if (!size || (blocker ? !planet.planet || value.definition >> 32 != planet.colony_id ||
            static_cast<Id>(value.definition) == engine::InvalidId
        : !value.definition || value.colony_id != planet.colony_id)
        || (value.vtable == image + construction::ZoneTable && (value.zone_id == engine::InvalidId || value.building_id == engine::InvalidId))
        || (value.vtable == image + sdk::vt::CBuildableBuilding && value.building_id != engine::InvalidId)
        || (!construction::BuildingAction(value.vtable-image).empty() &&
            (value.building_id == engine::InvalidId || value.zone_id == engine::InvalidId)))
        return SubmitResult::Unavailable;
    const auto entry = construction::RevalidateColony(image, planet.country_id, planet.colony_id, planet.owned_slot);
    const auto& live = entry.target;
    if (!entry.reason.empty() || !live.queue || live.country != planet.country || live.carrier != planet.carrier
        || live.carrier_type != planet.carrier_type || live.carrier_id != planet.carrier_id || live.colony != planet.colony
        || live.queue != planet.queue || live.queue_id != planet.queue_id)
        return SubmitResult::Unavailable;

    // District deleting destructor passes 0x18 to sized delete. Building passes
    // 0x20. Give the native constructor exactly the owned object size it expects.
    using Allocate = void* (*)(std::size_t);
    using Construct = void* (*)(void*, Id, Id, void**);
    using Destroy = void (*)(void*);
    void* owned = reinterpret_cast<Allocate>(image + sdk::kRvaEngineAlloc)(size);
    if (!owned) return SubmitResult::Unavailable;
    if(size>sizeof(value))std::memset(owned,0,size);
    std::memcpy(owned, &value, (std::min)(size,sizeof(value)));
    alignas(16) std::array<std::byte, cmd::kSize> command{};
    reinterpret_cast<Construct>(image + ConstructRva)(command.data(), planet.country_id, planet.queue_id, &owned);
    struct CommandOwner {
        void* ptr;
        Destroy destroy;
        ~CommandOwner() { destroy(ptr); }
    } owner{command.data(), reinterpret_cast<Destroy>(image + DestroyRva)};
    engine::detail::CString explanation{};
    explanation.text.capacity = 15;
    struct ExplanationOwner {
        engine::detail::CString& value;
        ~ExplanationOwner() {
            if (value.text.capacity > 15) engine::detail::FreeName(image + sdk::fn::CString_Free, &value);
        }
    } explanation_owner{explanation};
    bool valid{};
    if (!ValidateForExecution(command.data(), explanation, valid)) {
        if (reason) *reason = "native_construction_validation_unreadable";
        return SubmitResult::Unavailable;
    }
    if (!valid) {
        if (reason) *reason = engine::String(reinterpret_cast<Address>(&explanation.text));
        return SubmitResult::Rejected;
    }
    // The command's slot 9 supplies a local 32-bit item ID output to BDC5B0.
    // Use that same entry with our output. It transfers ownership of the buildable
    // and calls 89E550 exactly once with the command's resolved queue and payer.
    using Execute = Id* (*)(void*, Id*);
    Id id = engine::InvalidId;
    // Keep validation, queue preparation and native destructors outside the debit window.
    const auto state = logic_state;
    if (window) window->before = charge::Read(image, state, planet.country_id);
    reinterpret_cast<Execute>(image + ExecuteWithItemIdRva)(command.data(), &id);
    if (window) {
        window->executed = true;
        window->after = charge::Read(image, state, planet.country_id);
    }
    if (id == engine::InvalidId) {
        // Execution already ran: do not retry, or adopt another order's queue item.
        if (reason) *reason = "native_outcome_unknown_invalid_queue_item_id";
        return SubmitResult::Unavailable;
    }
    if (item_id) *item_id = id;
    return SubmitResult::Submitted;
}

} // namespace

SubmitResult Submit(const construction::Planet&, const construction::Buildable&) {
    return SubmitResult::Unavailable;
}

SubmitResult SubmitOnLogicTick(const construction::Planet& planet, const construction::Buildable& value,
    Id* item_id, std::string* reason, charge::ExecutionWindow* window) {
    if (item_id) *item_id = engine::InvalidId;
    if (reason) reason->clear();
    if (!IsLogicTickFor(logic_state)) return SubmitResult::Unavailable;
    DshSubmission guard;
    return SubmitCommand(planet, value, item_id, reason, window);
}

} // namespace ai_player::construction_hooks
