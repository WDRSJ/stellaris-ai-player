#ifdef M56_PRODUCTION
#include "core/observer_mode.hpp"
#include "core/sp_strategy.hpp"
#endif
#include "core/authority.hpp"
#include "domains/fleet_native.hpp"
#include "domains/choice_message.hpp"
#include "domains/army_type.hpp"

#include "core/plugin.hpp"
#include "domains/action_orders.hpp"
#include "domains/special_native.hpp"
#include "domains/special_receipt.hpp"
#include "domains/military.hpp"
#include "domains/diplomatic_action.hpp"
#include "domains/space.hpp"
#include "domains/map_window.hpp"
#include "domains/system_restrictions.hpp"
#include "domains/navigation.hpp"
#include "sdk/access.hpp"
#include <MinHook.h>
#include <intrin.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstring>

namespace ai_player::fleet_native {
namespace {

using Address = std::uintptr_t;
using Id = std::uint32_t;
using Post = void (*)(Address ai, Address owned_command);
using Destroy = Address (*)(Address command, unsigned flags);
namespace fly = sdk::cmd::fleet_fly_to_coordinates;
namespace survey_cmd = sdk::cmd::survey_planet_order;
namespace group = sdk::cmd::queue_fleets_order_command;
namespace cancel = sdk::cmd::fleet_cancel_orders;
namespace station = sdk::cmd::build_orbital_station_order;
namespace colonize_cmd = sdk::cmd::colonize_planet_order;
namespace build_cmd = sdk::cmd::add_buildable_to_queue_command;
namespace retire_fleets = sdk::cmd::disband_fleets_command;
namespace retire_ships = sdk::cmd::disband_ships_command;
namespace transfer = sdk::cmd::move_ships_to_fleet_command;
namespace event_choice = sdk::cmd::select_event_option;
namespace event_after = sdk::cmd::execute_event_after_command;

constexpr Address AiPost = 0xC91860;
constexpr Address EventPostSite = 0xCD9662;
constexpr Address AiCountryId = 0x3A0;
constexpr Address MovementCheck = 0xB532B0, MovementExecute = 0xB52DE0;
constexpr Address SurveyCheck = 0xB58610, SurveyExecute = 0xB57BB0;
constexpr Address ColonizeCheck = 0xB567F0, ColonizeExecute = 0xB564E0;

Address image{};
Post original_post{};
Locked is_locked{};
Guard guard_action{};
RunOutpost run_outpost{};
struct ExtraProfile {
    bool station{}, disband_fleet{}, disband_ship{}, reassign_ship{};
    bool colonize{}, build_colonizer{};
};
ExtraProfile extra{};
std::atomic_bool enabled{};
std::atomic<EventPost> event_post{nullptr};
static_assert(std::atomic<EventPost>::is_always_lock_free);
bool event_profile{};

bool Calls(Address base, Address site, Address target) noexcept {
    std::uint8_t op{};
    std::int32_t offset{};
    return engine::Read(base + site, op) && op == 0xE8 && engine::Read(base + site + 1, offset)
        && static_cast<std::int64_t>(site + 5) + offset == static_cast<std::int64_t>(target);
}

// Optional, independent of the fleet profile. Both native branches construct
// an AI command with human = -1, then converge on the same call to C91860.
bool CheckEventPost(Address base) noexcept {
    static_assert(event_choice::human == 0x2C && event_after::human == 0x28);
    std::uint64_t selected{}, after{};
    return engine::Read(base + 0xCD9600, selected) && selected == 0xFFFFFFFF282444C7ULL
        && engine::Read(base + 0xCD963D, after) && after == 0xFFFFFFFF202444C7ULL
        && Calls(base, 0xCD9618, 0xAAC5A0) && Calls(base, 0xCD9656, 0xAAD490)
        && Calls(base, EventPostSite, AiPost)
        && engine::Pointer(base + event_choice::kVtableRva + 0x40) == base + 0xAAD360
        && engine::Pointer(base + event_choice::kVtableRva + 0x48) == base + 0xAAC680
        && engine::Pointer(base + event_after::kVtableRva + 0x40) == base + 0xAADBB0
        && engine::Pointer(base + event_after::kVtableRva + 0x48) == base + 0xAAD520;
}

bool Compatible(Address base) noexcept {
    // Refuse a detour already present at our one hook. Never change the movement
    // manager, frame/tick or worker-dispatch entrypoints used by Performance.
    constexpr std::array<unsigned char, 15> prologue{
        0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x54, 0x24, 0x10, 0x57, 0x48, 0x83, 0xEC, 0x30};
    auto observed = prologue;
    static_assert(sdk::rt::CInGameIdler_busy == 0x5D0);
    constexpr std::array<unsigned char, 7> start{0xC6,0x80,0xD0,0x05,0,0,1};
    constexpr std::array<unsigned char, 7> stop {0xC6,0x80,0xD0,0x05,0,0,0};
    constexpr std::array<unsigned char, 7> test {0x80,0xBB,0xD0,0x05,0,0,0};
    auto flag = start;
    const auto slot = [base](Address vtable, unsigned index, Address target) {
        return engine::Pointer(base + vtable + index * sizeof(Address)) == base + target;
    };
    return MatchesBuild(base) && engine::Read(base + AiPost, observed) && observed == prologue
        && engine::Read(base + 0x2EE319, flag) && flag == start
        && engine::Read(base + 0x2EEDCD, flag) && flag == stop
        && engine::Read(base + 0x2E83CE, flag) && flag == test
        && Calls(base, 0xCD702A, SurveyCheck) && Calls(base, 0xCD704B, 0xB6C7A0)
        && Calls(base, 0xCD7056, AiPost) && Calls(base, 0xCFDFDF, AiPost)
        && Calls(base, 0xCFE0A1, AiPost) && Calls(base, 0xCD79BC, AiPost)
        && Calls(base, 0xD32673, AiPost)
        && Calls(base, 0xB5F653, 0x21D6C0) && Calls(base, 0x6100BD, 0x21D6C0)
        && slot(group::kVtableRva, 9, 0xB5F710) && slot(cancel::kVtableRva, 9, 0xB535C0)
        && slot(fly::kVtableRva, 0, 0xA2C6B0) && slot(fly::kVtableRva, 8, MovementCheck)
        && slot(fly::kVtableRva, 9, MovementExecute)
        && slot(survey_cmd::kVtableRva, 0, 0x78E020) && slot(survey_cmd::kVtableRva, 8, SurveyCheck)
        && slot(survey_cmd::kVtableRva, 9, SurveyExecute)
        && Calls(base, fly::kFactoryRva + 9, sdk::kRvaEngineAlloc)
        && Calls(base, survey_cmd::kFactoryRva + 9, sdk::kRvaEngineAlloc)
        && Calls(base, 0xB534E2, 0xD94370) && Calls(base, 0xB53018, 0xD88AB0)
        && Calls(base, 0xB53020, 0xD88DF0) && Calls(base, 0xB530D2, 0xD89120)
        && Calls(base, 0xB57C36, 0xD88AB0) && Calls(base, 0xB57C3E, 0xD88DF0)
        && Calls(base, 0xB58908, 0x9655D0) && Calls(base, 0xB6EBA6, 0xE04440)
        && Calls(base, 0xB582B4, sdk::fn::CCountry_HasAutoSurveyedSystem)
        && Calls(base, 0xB582C3, sdk::fn::CCountry_HasSurveyedDepositHolder)
        && Calls(base, 0xB5832E, 0xB575B0) && Calls(base, 0xB57B4E, 0xD89120)
        && Calls(base, 0xD8931A, 0xD88AB0);
}

// Keep the optional action profiles independent. An unavailable lifecycle
// command does not disable any other command, including M4.1a movement.
ExtraProfile CheckExtra(Address base) noexcept {
    const auto slot = [base](Address vt, unsigned n, Address fn) {
        return engine::Pointer(base + vt + n * sizeof(Address)) == base + fn;
    };
    return {
        slot(station::kVtableRva, 0, 0x78E020) && slot(station::kVtableRva, 8, 0xB55530) &&
        slot(station::kVtableRva, 9, 0xB550C0) && slot(action_orders::StationTable, 2, 0xDFDB10) &&
        slot(action_orders::StationTable, 8, 0xDFDE50) &&
        Calls(base, 0xB5512B, 0xD88AB0) && Calls(base, 0xB55133, 0xD88DF0) &&
        Calls(base, 0xB5516A, 0xDFDA60) && Calls(base, 0xB551E9, 0xD89120),
        slot(retire_fleets::kVtableRva, 0, 0x605D60) && slot(retire_fleets::kVtableRva, 9, 0xB597C0) &&
        slot(retire_fleets::kVtableRva, 12, 0x60FE50) && Calls(base, 0x60FED7, 0x21D6C0),
        slot(retire_ships::kVtableRva, 0, 0x605D60) && slot(retire_ships::kVtableRva, 9, 0xB5A5B0) &&
        slot(retire_ships::kVtableRva, 12, 0xB6C5B0) && Calls(base, 0xB6C637, 0x21D6C0) &&
        Calls(base, 0xCCE79F, 0xB6C5B0) && Calls(base, 0xCCE7AA, AiPost),
        slot(transfer::kVtableRva, 0, 0x605DD0) && slot(transfer::kVtableRva, 9, 0xB5B230) &&
        slot(transfer::kVtableRva, 12, 0x60FBF0) && Calls(base, 0x60FC84, 0x21D6C0) &&
        Calls(base, 0xCC14B3, 0x21D6C0) && Calls(base, 0xCC150B, AiPost),
        slot(colonize_cmd::kVtableRva, 0, 0x1CB2A0) && slot(colonize_cmd::kVtableRva, 8, ColonizeCheck) &&
        slot(colonize_cmd::kVtableRva, 9, ColonizeExecute) && slot(colonize_cmd::kVtableRva, 12, 0xB6C9B0) &&
        slot(action_orders::ColonizeTable, 2, 0xE01280) && slot(action_orders::ColonizeTable, 13, 0xE01560) &&
        slot(action_orders::ColonizeTable, 20, 0xE02360) && slot(action_orders::ColonizeTable, 22, 0xE01FB0) &&
        slot(action_orders::ColonizationDataTable, 2, 0xDB4E10) &&
        Calls(base, colonize_cmd::kFactoryRva + 9, sdk::kRvaEngineAlloc) &&
        Calls(base, 0xB56903, 0xF2A6D0) && Calls(base, 0xB56A32, 0xE02360) &&
        Calls(base, 0xE0256B, 0xD94880) && Calls(base, 0xE025D1, 0xB29F60) &&
        Calls(base, 0xB5654D, 0xD88AB0) && Calls(base, 0xB56555, 0xD88DF0) &&
        Calls(base, 0xB56622, 0xD89120) && Calls(base, 0xCD5B47, ColonizeCheck) &&
        Calls(base, 0xCD5B66, 0xB6C9B0) && Calls(base, 0xCD5B71, AiPost),
        slot(build_cmd::kVtableRva, 0, 0xBDC1C0) && slot(build_cmd::kVtableRva, 12, 0xBDE190) &&
        slot(sdk::vt::CBuildableColonyShip, 0, 0xC17170) && slot(action_orders::ColonizationDataTable, 2, 0xDB4E10) &&
        Calls(base, 0xCCBA13, 0xBDDD10) && Calls(base, 0xBDDDFC, 0xBB33D0) &&
        Calls(base, 0xCCBA3D, 0xCFFC60) && Calls(base, 0xCFFE1E, AiPost) && Calls(base, 0xBDE1AE, 0xBDC220)
    };
}

bool SinglePlayer(Address state) noexcept {
    Address loading{};
    std::uint8_t multiplayer{};
    const auto idler = engine::Pointer(image + sdk::glob::g_CurrentInGameIdler);
    return state && idler && engine::Pointer(image + sdk::glob::g_CurrentGameState) == state
        && engine::Read(image + sdk::glob::s_pLoadGameProgress, loading) && !loading
        && engine::Read(idler + sdk::rt::CGameIdler_is_multiplayer, multiplayer) && !multiplayer;
}

bool CanSubmit(Address state) noexcept {
    return enabled.load() && SinglePlayer(state) && FrameReady(image);
}

// Both queue wrappers carry a private CFleetOrder. Only typed payloads are
// eligible for long-lived control. Unidentified orders retain M4.1a's
// existing in-flight protection without taking over unrelated idle fleets.
enum class Intent { Other, Move, Survey, Outpost, NativeStation, Upgrade, Colonize, Special };
Intent NestedIntent(Address order) noexcept {
    if (!order) return Intent::Other;
    const auto vt = engine::Pointer(order);
    Id token{};
    if (!vt || !engine::Read(order + 0x18, token)) return Intent::Other;
    if (token == action_orders::MegaToken && vt == image + action_orders::MegaTable &&
        special_native::BuilderType(engine::Pointer(order + sdk::ent::CBuildMegaStructureFleetOrder::type)))
        return Intent::Special;
    if (token == action_orders::SurveyToken && vt == image + action_orders::SurveyTable) return Intent::Survey;
    if (extra.colonize && token == action_orders::ColonizeToken && vt == image + action_orders::ColonizeTable) {
        Id planet{};
        if (engine::Read(order + sdk::ent::CColonizePlanetFleetOrder::planet, planet) && planet != engine::InvalidId)
            return Intent::Colonize;
    }
    if (token == 0x2D0D && vt == image + 0x25B0D30) return Intent::Move;
    // DFB9CD/DFB9E0: CUpgradeDesignAtOrbitableFleetOrder. Direct upgrades
    // also pass through, even if the affected fleet currently has an order.
    if (token == 0x3A9C && vt == image + 0x25C7198) return Intent::Upgrade;
    if (extra.station && token == action_orders::StationToken && vt == image + action_orders::StationTable) {
        std::uint8_t cls{};
        if (!engine::Read(order + 0x570, cls)) return Intent::NativeStation;
        return cls == action_orders::OutpostClass ? Intent::Outpost : Intent::NativeStation;
    }
    return Intent::Other;
}

bool ProtectOrder(Id country, Id fleet, Intent intent) noexcept {
    if (fleet == engine::InvalidId) return false;
    if (guard_action && guard_action(country,fleet,AiAction::Military)) return true;
    if (intent == Intent::Upgrade) return false;
    if (is_locked(country, fleet)) return true;
    if (!guard_action) return false;
    switch (intent) {
    case Intent::Move: return guard_action(country, fleet, AiAction::Move);
    case Intent::Survey: return guard_action(country, fleet, AiAction::Survey);
    case Intent::Special: return guard_action(country, fleet, AiAction::Special);
    case Intent::Outpost: return guard_action(country, fleet, AiAction::Outpost);
    case Intent::Colonize: return guard_action(country, fleet, AiAction::Colonize);
    default: return false;
    }
}

// These command copy constructors allocate a private CPdxArray via 21D6C0.
// Compact only the known cloned payload, never the country or fleet registry.
template<class Predicate>
bool FilterBatch(Address command, Id country, Address owner_offset, Address array_offset, Predicate blocked) {
    const auto array = command + array_offset;
    Id payer{}, capacity{}, count{};
    const auto data = engine::Pointer(array + 8);
    if (!data || !engine::Read(command + owner_offset, payer)
        || payer != country || !engine::Read(array + 0x10, capacity) || !engine::Read(array + 0x14, count)
        || !count || count > capacity || count > 65536) return false;
    std::vector<Id> ids(count);
    if (!engine::Copy(ids.data(), data, count * sizeof(Id))) return false;
    const auto end = std::remove_if(ids.begin(), ids.end(), [&](Id id) {
        return id != engine::InvalidId && blocked(id);
    });
    if (end == ids.end()) return false;
    if (end == ids.begin()) return true;
    const auto kept = static_cast<Id>(end - ids.begin());
    std::memcpy(reinterpret_cast<void*>(data), ids.data(), kept * sizeof(Id));
    std::memcpy(reinterpret_cast<void*>(array + 0x14), &kept, sizeof(kept));
    return false;
}

// Only the same local, non-defensive, resident-species recruitment covered
// by the explicit order. Never filter a remote starbase, ship-carried colony,
// mixed ownership or an unreadable AI command.
bool LocalRecruitment(Address buildable,Id country,Id queue) noexcept {
    using namespace sdk::ent;
    using engine::Read;
    using engine::Resolve;
    const auto type=engine::Pointer(buildable+8);
    Id species{},colony{},yard{},planet{},ref{};
    std::uint8_t tag{},disabled{};
    if (!army_type::Verified(image) || army_type::Candidate(type)!=true ||
        !Read(buildable+0x20,yard) || yard!=engine::InvalidId || !Read(buildable+0x18,colony) ||
        !Read(buildable+0x10,species) || !Resolve(image,sdk::db::CSpecies,sdk::rt::CSpecies_id,species)) return false;
    const auto c=Resolve(image,sdk::db::CColony,sdk::rt::CColony_id,colony);
    const auto q=Resolve(image,sdk::db::CConstructionQueue,sdk::rt::CConstructionQueue_id,queue);
    if (!c || !q || !Read(c+CColony::army_build_queue,ref) || ref!=queue ||
        !Read(q+CConstructionQueue::owner,ref) || ref!=country ||
        !Read(q+CConstructionQueue::disabled,disabled) || disabled ||
        !Read(c+CColony::carrier,planet) || !Read(c+CColony::carrier+4,tag) || tag) return false;
    const auto p=Resolve(image,sdk::db::CPlanet,sdk::rt::CPlanet_id,planet);
    if (!p || !Read(p+CPlanet::owner,ref) || ref!=country ||
        !Read(p+CPlanet::controller,ref) || ref!=country ||
        !Read(p+CPlanet::colony,ref) || ref!=colony) return false;
    const auto pops=c+0x10E0;
    const auto list=engine::Pointer(pops+sdk::rt::CPdxArray_data);
    Id n{};bool found=false;
    if (!list || !Read(pops+sdk::rt::CPdxArray_count,n) || n>256) return false;
    for (Id i=0;i<n;++i) {
        Id count{},resident{};
        if (!Read(list+i*12,count) || !Read(list+i*12+8,resident) ||
            !Resolve(image,sdk::db::CSpecies,sdk::rt::CSpecies_id,resident)) return false;
        if (count && resident==species) found=true;
    }
    return found && engine::Pointer(pops+sdk::rt::CPdxArray_data)==list &&
        Read(pops+sdk::rt::CPdxArray_count,ref) && ref==n;
}

bool FilterPost(Address ai, Address command, Address vtable) {
    using namespace sdk::cmd;
    if (!ai || !command || !vtable) return false;
    const auto type = vtable - image;
    Address fleet_offset{};
    Intent intent{Intent::Other};
    switch (type) {
    case diplo_action_propose_command::kVtableRva:
    case assign_leader_command::kVtableRva:
    case add_system_claim_command::kVtableRva:
    case remove_system_claim_command::kVtableRva:
    case diplo_action_respond_command::kVtableRva:
    case switch_fleet_stance_command::kVtableRva:
    case fleet_combat_emergency_ftl_command::kVtableRva:
    case fleet_upgrade_design_command::kVtableRva:
    case split_fleet_template_command::kVtableRva:
    case reinforce_fleet_command::kVtableRva:
    case merge_fleets_command::kVtableRva:
        break;
    case build_cmd::kVtableRva:
        if (!extra.build_colonizer || !guard_action) return false;
        break;
    case group::kVtableRva:
    case cancel::kVtableRva:
    case retire_ships::kVtableRva:
    case retire_fleets::kVtableRva:
    case transfer::kVtableRva: break;
    case fleet_cancel_order::kVtableRva: fleet_offset = fleet_cancel_order::fleet; break;
    case queue_fleet_order_command::kVtableRva:
        fleet_offset = queue_fleet_order_command::fleet;
        intent = NestedIntent(engine::Pointer(command + 0x30)); // B5F13C
        break;
    case build_megastructure_command::kVtableRva:
        fleet_offset = build_megastructure_command::fleet;
        if (special_native::BuilderType(engine::Pointer(command + build_megastructure_command::type)))
            intent = Intent::Special;
        break;
    case station::kVtableRva: {
        std::uint8_t cls{};
        if (!extra.station || !engine::Read(command + station::class_, cls)) return false;
        // Idle-ship ownership never suppresses mining/research stations.
        // An active DSH task still protects its queue against replacement.
        fleet_offset = station::fleet;
        intent = cls == action_orders::OutpostClass ? Intent::Outpost : Intent::NativeStation;
        break;
    }
    case fly::kVtableRva:
    case fleet_send_to_location::kVtableRva: fleet_offset = 0x20; intent = Intent::Move; break;
    case survey_cmd::kVtableRva: fleet_offset = survey_cmd::fleet; intent = Intent::Survey; break;
    case colonize_cmd::kVtableRva: {
        Id planet{};
        if (!extra.colonize || !engine::Read(command + colonize_cmd::planet, planet)
            || planet == engine::InvalidId) return false;
        fleet_offset = colonize_cmd::fleet;
        intent = Intent::Colonize;
        break;
    }
    case queue_scripted_orders_command::kVtableRva:
    case research_anomaly_order::kVtableRva:
    case fleet_orbit_planet::kVtableRva:
    case use_bypass_command::kVtableRva:
    case follow_command::kVtableRva:
    case collect_data_fleet_order_command::kVtableRva:
    case excavate_archaeological_site_fleet_order_command::kVtableRva:
    case explore_astral_rift_fleet_order_command::kVtableRva:
        fleet_offset = 0x20;
        break;
    default: return false;
    }
    Id country{}, fleet{};
    if (!engine::Read(ai + AiCountryId, country) || country == engine::InvalidId
        || !SinglePlayer(engine::Pointer(image + sdk::glob::g_CurrentGameState))) return false;
    if (type == queue_fleet_order_command::kVtableRva && intent == Intent::Colonize) {
        Id payer{};
        if (!engine::Read(command + queue_fleet_order_command::country, payer) || payer != country) return false;
    }
    if (fleet_offset) {
        if (!engine::Read(command+fleet_offset,fleet)) return false;
        if (ProtectOrder(country,fleet,intent)) return true;
        std::uint16_t flags{};
        return type==fly::kVtableRva && guard_action && engine::Read(command+fly::queue,flags) &&
            !flags && guard_action(country,fleet,AiAction::TransportMove);
    }
    if (type == group::kVtableRva) {
        const auto nested = NestedIntent(engine::Pointer(command + 0x48)); // B5F7AC
        return FilterBatch(command, country, group::country, group::fleets,
            [&](Id id) { return ProtectOrder(country, id, nested); });
    }
    if (type == cancel::kVtableRva)
        return FilterBatch(command, country, cancel::country, cancel::fleets,
            [&](Id id) { return is_locked(country, id) || (guard_action && guard_action(country,id,AiAction::Military)); });
    // C91860 is an AI-owned posting path. Combat, script effects, player UI
    // and our own submissions bypass it. Never detour destruction or upgrades.
    if (!guard_action) return false;
    if (type==diplo_action_respond_command::kVtableRva) {
        std::uint64_t id{};
        return engine::Read(command+diplo_action_respond_command::id,id) && static_cast<Id>(id)==country &&
            guard_action(country,static_cast<Id>(id>>32),AiAction::DiplomaticResponse);
    }
    if (type==diplo_action_propose_command::kVtableRva || type==assign_leader_command::kVtableRva ||
        type==add_system_claim_command::kVtableRva || type==remove_system_claim_command::kVtableRva) {
        if (!guard_action(country,engine::InvalidId,AiAction::Diplomacy)) return false;
        if (type==add_system_claim_command::kVtableRva || type==remove_system_claim_command::kVtableRva) {
            Id payer{};
            return engine::Read(command+add_system_claim_command::country,payer) && payer==country;
        }
        if (diplomatic_action::ControlledProposal(image,command,country)) return true;
        if (type!=diplo_action_propose_command::kVtableRva) return false;
        const auto a=engine::Pointer(command+0x20);
        Id actor{},recipient{};
        return a && (engine::Pointer(a)==image+0x25AAD00 || engine::Pointer(a)==image+0x25AAB20) &&
            engine::Read(a+0x20,actor) && actor==country && engine::Read(a+0x24,recipient) &&
            recipient!=engine::InvalidId && recipient!=actor;
    }
    const auto militaryHeld=[&](Id id){return guard_action(country,id,AiAction::Military);};
    if (type==switch_fleet_stance_command::kVtableRva || type==fleet_combat_emergency_ftl_command::kVtableRva)
        return engine::Read(command+0x20,fleet) && militaryHeld(fleet);
    if (type==fleet_upgrade_design_command::kVtableRva || type==split_fleet_template_command::kVtableRva ||
        type==reinforce_fleet_command::kVtableRva || type==merge_fleets_command::kVtableRva) {
        Id payer{},object{};
        if (!engine::Read(command+0x20,payer) || payer!=country) return false;
        if (type==merge_fleets_command::kVtableRva) {
            const auto list=command+merge_fleets_command::fleets;
            const auto entries=engine::Pointer(list+sdk::rt::CPdxArray_data);
            Id count{};
            if (!entries || !engine::Read(list+sdk::rt::CPdxArray_count,count) || count<2 || count>4096) return false;
            for (Id i=0;i<count;++i)
                if (!engine::Read(entries+4*i,fleet) || !militaryHeld(fleet)) return false;
            return true;
        }
        if (!engine::Read(command+0x24,object)) return false;
        if (type==fleet_upgrade_design_command::kVtableRva) return militaryHeld(object);
        const auto t=engine::Resolve(image,sdk::db::CFleetTemplate,sdk::rt::CFleetTemplate_id,object);
        return t && engine::Read(t+sdk::ent::CFleetTemplate::fleet,fleet) && militaryHeld(fleet);
    }
    if (type == build_cmd::kVtableRva) {
        // CCBA13 -> BDDD10 supplies a CBuildableColonyShip to CFFC60.
        // Inspect only the cloned command at CFFE1E. Generic ship orders,
        // civilian stations and all other construction share the wrapper.
        Id payer{}, queue{}, species{};
        const auto buildable = engine::Pointer(command + 0x20);
        if (buildable && engine::Pointer(buildable)==image+sdk::vt::CBuildableArmy)
            return engine::Read(command+build_cmd::country,payer) && payer==country &&
                engine::Read(command+build_cmd::queue,queue) && guard_action(country,queue,AiAction::RecruitArmy) &&
                LocalRecruitment(buildable,country,queue);
        if (buildable && engine::Pointer(buildable)==image+0x2599240 &&
            engine::Pointer(buildable+8)==image+sdk::vt::CShipDesignImplementation) {
            std::uint8_t cls{},orbit{};
            Id owner{};
            if (!engine::Read(command+build_cmd::country,payer) || payer!=country ||
                !engine::Read(command+build_cmd::queue,queue) ||
                !engine::Read(buildable+8+sdk::rt::CShipDesignImplementation_ship_class,cls) || cls!=0 ||
                !engine::Read(buildable+0x544,orbit) || orbit!=2) return false;
            const auto q=engine::Resolve(image,sdk::db::CConstructionQueue,sdk::rt::CConstructionQueue_id,queue);
            return q && engine::Read(q+sdk::ent::CConstructionQueue::owner,owner) && owner==country &&
                guard_action(country,engine::InvalidId,AiAction::BuildMilitary);
        }
        const auto data = buildable + 0x560; // C1712E inline SColonizationData
        return engine::Read(command + build_cmd::country, payer) && payer == country &&
            engine::Read(command + build_cmd::queue, queue) && queue != engine::InvalidId &&
            buildable && engine::Pointer(buildable) == image + sdk::vt::CBuildableColonyShip &&
            engine::Pointer(data) == image + action_orders::ColonizationDataTable &&
            engine::Read(data + sdk::ent::SColonizationData::species, species) && species != engine::InvalidId &&
            guard_action(country, engine::InvalidId, AiAction::BuildColonizer);
    }
    if (type == retire_fleets::kVtableRva && extra.disband_fleet)
        return FilterBatch(command, country, retire_fleets::country, retire_fleets::fleet,
            [&](Id id) { return guard_action(country, id, AiAction::DisbandFleet); });
    if (type == retire_ships::kVtableRva && extra.disband_ship)
        return FilterBatch(command, country, retire_ships::country, retire_ships::ships,
            [&](Id id) { return guard_action(country, id, AiAction::DisbandShip); });
    if (type == transfer::kVtableRva && extra.reassign_ship)
        return FilterBatch(command, country, transfer::country, transfer::ships,
            [&](Id id) { return guard_action(country, id, AiAction::ReassignShip); });
    return false;
}

bool ObserveEvent(Address ai, Address command, bool choice) noexcept {
    const auto callback = event_post.load(std::memory_order_acquire);
    Id human{}, country{};
    if (!callback || !ai || !engine::Read(command + (choice ? event_choice::human : event_after::human), human)
        || human != engine::InvalidId || !SinglePlayer(engine::Pointer(image + sdk::glob::g_CurrentGameState))
        || !engine::Read(ai + AiCountryId, country) || country == engine::InvalidId) return false;
    const auto owner = engine::Resolve(image, sdk::db::CCountry, sdk::rt::CCountry_id, country);
    return authority::Actor(image, country, owner)&&callback(image, ai, command, choice);
}

void OnAiPost(Address ai, Address command) {
#ifdef M56_PRODUCTION
    m51::observer::candidate_sample(ai,command,reinterpret_cast<Address>(_ReturnAddress()));
    // Autonomous decisions were cut at their producer. Do not arbitrate
    // the surviving native obligations or DSH choices a second time.
    Id actor{};
    if(m56::solo::active()&&ai&&command&&engine::Read(ai+AiCountryId,actor)&&m56::solo::held(actor))
        return original_post(ai,command);
#endif
    if (enabled.load() && command) {
        const auto vtable = engine::Pointer(command);
        const bool choice = vtable == image + event_choice::kVtableRva;
        if (choice || vtable == image + event_after::kVtableRva) {
            const auto destroy=reinterpret_cast<Destroy>(engine::Pointer(vtable));
            if (event_profile && destroy && reinterpret_cast<Address>(_ReturnAddress()) == image + EventPostSite + 5 &&
                ObserveEvent(ai,command,choice)){
                // Same ownership contract as C918A0: dispose only this second clone.
                destroy(command,1);return;
            }
            return original_post(ai, command);
        }
        bool block{};
        try {
            block = FilterPost(ai, command, vtable);
        } catch (...) {
            // No changes have been made when allocation of a batch snapshot fails.
            block = false;
        }
        if (block) {
            // C91860 takes ownership even on rejection. Match its C918A0 branch
            // exactly: the sending worker has already relinquished this clone.
            const auto destroy = reinterpret_cast<Destroy>(engine::Pointer(vtable));
            if (destroy) {
                destroy(command, 1);
                return;
            }
        }
    }
    original_post(ai, command);
}

// B52E8C copies local XY into CMoveToSystemPointFleetOrder at +38/+40.
// The factory supplies the coordinate vtable and non-randomized defaults.
void FillMovement(Address command, Id fleet, Id system, bool survey, bool append,Id surveyPlanet,
                  fleet_move::Point point={}) noexcept {
    const auto target = survey ? survey_cmd::galactic_object : fly::target + sdk::ent::CCelestialCoordinate::origin;
    const auto queue = survey ? survey_cmd::queue : fly::queue;
    std::memcpy(reinterpret_cast<void*>(command + fly::fleet), &fleet, sizeof(fleet));
    if(survey){
        // CFleetSurveyDepositHolderCommand keeps the CMetaRef vptr intact.
        // A body and the whole-system selector are mutually exclusive.
        const Id kind=surveyPlanet==engine::InvalidId?3u:0u;
        std::memcpy(reinterpret_cast<void*>(command+survey_cmd::deposit_holder+8),&kind,sizeof(kind));
        std::memcpy(reinterpret_cast<void*>(command+survey_cmd::deposit_holder+12),&surveyPlanet,sizeof(surveyPlanet));
        if(!kind)system=engine::InvalidId;
    }else{
        std::memcpy(reinterpret_cast<void*>(command+fly::target+sdk::ent::CCelestialCoordinate::x),&point.x,sizeof(point.x));
        std::memcpy(reinterpret_cast<void*>(command+fly::target+sdk::ent::CCelestialCoordinate::y),&point.y,sizeof(point.y));
    }
    std::memcpy(reinterpret_cast<void*>(command + target), &system, sizeof(system));
    *reinterpret_cast<std::uint8_t*>(command + queue) = append ? 1 : 0;
}

// B58845 optionally creates a CString per survey candidate, B58A30 merges
// the unique lines into the supplied explanation. The null pass is cheaper.
int CheckSurvey(Id fleet, Id system, bool append, engine::detail::CString* message,Id planet=engine::InvalidId) noexcept {
    const auto vt=image+survey_cmd::kVtableRva;
    const auto destroy=reinterpret_cast<Destroy>(engine::Pointer(vt));
    if(!destroy||engine::Pointer(vt+8*8)!=image+SurveyCheck)return -1;
    Address command{};
    int result=-1;
    __try {
        command=reinterpret_cast<Address(*)()>(image+survey_cmd::kFactoryRva)();
        if(command&&engine::Pointer(command)==vt){
            FillMovement(command,fleet,system,true,append,planet);
            result=reinterpret_cast<bool(*)(Address,void*)>(image+SurveyCheck)(command,message)?1:0;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {result=-1;}
    __try {
        if(command&&engine::Pointer(command)==vt)destroy(command,1);
    } __except(EXCEPTION_EXECUTE_HANDLER) {result=-1;}
    return result;
}

// Adapted from Yidhar/stellaris-mcp GalaxyManager::FindPath (MIT). The fleet
// and each returned system are scoped to the requesting country by the caller.
namespace coord = sdk::ent::CCelestialCoordinate;
struct SurveyPath {
    alignas(16) std::byte storage[0x40]{};
    ~SurveyPath() noexcept {
        if (const auto nodes = engine::Pointer(reinterpret_cast<Address>(storage) + sdk::rt::CFleetPath_nodes)) {
            __try {
                reinterpret_cast<void(*)(Address)>(image + sdk::fn::CRT_operator_delete)(nodes);
            } __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
    }
};

bool CreateSurveyPath(void* path, Address fleet, Id from, Id to) noexcept {
    constexpr auto coordinateSize = (coord::randomized + 8) & ~7;
    alignas(8) std::byte source[coordinateSize]{}, target[coordinateSize]{};
    const auto iface = fleet + sdk::rt::CFleet_coordinate_base;
    const auto table = engine::Pointer(iface);
    if (!table) return false;
    const auto coordinate = engine::Pointer(table + sdk::vt::CFleet_GetCoordinate * sizeof(Address));
    const auto avoid = engine::Pointer(image + sdk::glob::TPdxNullObject_CGalacticObject_pInstance);
    if (!coordinate || !avoid) return false;
    __try {
        const auto live = reinterpret_cast<Address(*)(Address)>(coordinate)(iface);
        Id origin{};
        if (!engine::Copy(source, live, sizeof(source))) return false;
        std::memcpy(&origin, source + coord::origin, sizeof(origin));
        if (origin != from) return false;
        const auto coordinateTable = image + sdk::vt::CCelestialCoordinate;
        std::memcpy(target, &coordinateTable, sizeof(coordinateTable));
        std::memcpy(target + coord::origin, &to, sizeof(to));
        const Address pathTable = image + sdk::vt::CFleetPath;
        const Address nodeTable = image + sdk::vt::CPdxArray_CFleetPath_SNode;
        std::memcpy(path, &pathTable, sizeof(pathTable));
        std::memcpy(static_cast<std::byte*>(path) + 8, &nodeTable, sizeof(nodeTable));
        const auto flag = reinterpret_cast<bool(*)(Address)>(image + sdk::fn::CFleet_PathFindSettingsFlag)(fleet);
        reinterpret_cast<void(*)(void*,const void*,const void*,Address,Address,unsigned)>(
            image + sdk::fn::CFleetPath_Create)(path, source, target, avoid, fleet, flag ? 3u : 2u);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool SurveyTravelTime(const void* path, Address fleet, std::int64_t& total, std::int64_t* legs) noexcept {
    __try {
        const auto output=reinterpret_cast<std::int64_t*(*)(const void*,std::int64_t*,Address,std::int64_t*)>(
            image + sdk::fn::CFleetPath_CalcEstimatedDays)(path, &total, fleet, legs);
        return output==&total&&total>=0&&total<=9007199254740991LL;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool PathProfile(Address b) noexcept {
    // C15702 / C1572F / C1577C build a private route and time this exact
    // fleet. F516FC writes the cumulative travel time *before* each node.
    return b&&engine::Pointer(b+sdk::fn::CFleet_PathFindSettingsFlag)==0xB98320EC83485340ULL&&
        engine::Pointer(b+sdk::fn::CFleetPath_Create)==0x4C10588948C48B48ULL&&
        engine::Pointer(b+sdk::fn::CFleetPath_CalcEstimatedDays)==0x49204B894DDC8B4CULL&&
        engine::Pointer(b+sdk::fn::CRT_operator_delete)==0xCCCCCC004CEDEFE9ULL&&
        engine::Pointer(b+0xC1572F)==0x8B41900033C6CCE8ULL&&
        engine::Pointer(b+0xC1577C)==0x008B480033BE2FE8ULL;
}

Result Execute(Address state, Id country, Id fleet, Id system, bool survey, bool append,Id surveyPlanet,
               fleet_move::Point point) noexcept {
    using Factory = Address (*)();
    using Validate = bool (*)(Address, void*);
    using Run = void (*)(Address);
    static_assert(fly::fleet == survey_cmd::fleet && fly::target + sdk::ent::CCelestialCoordinate::origin == 0x48);
    const auto vtable = image + (survey ? survey_cmd::kVtableRva : fly::kVtableRva);
    const auto factory = reinterpret_cast<Factory>(image + (survey ? survey_cmd::kFactoryRva : fly::kFactoryRva));
    const auto validate = reinterpret_cast<Validate>(image + (survey ? SurveyCheck : MovementCheck));
    const auto run = reinterpret_cast<Run>(image + (survey ? SurveyExecute : MovementExecute));
    const auto destroy = reinterpret_cast<Destroy>(engine::Pointer(vtable));
    Address command{};
    Result result = Result::Unavailable;
    __try {
        command = factory();
        if (command && engine::Pointer(command) == vtable && destroy) {
            FillMovement(command,fleet,system,survey,append,surveyPlanet,point);
            // B57C43 tests the full system ID at +38. The factory leaves
            // holder kind=3/id=-1 and queue_to_front=false as at CD7009.
            if (!validate(command, nullptr)) {
                result = Result::Rejected;
            } else if (CanSubmit(state) && is_locked(country,fleet) && authority::OwnFleet(image,country,fleet)) {
                result = Result::OutcomeUnknown;
                run(command);
                result = Result::Submitted; // provisional, verify the actual queue below
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // In particular never issue a second command after a partial execution.
    }
    __try {
        if (command && destroy && engine::Pointer(command) == vtable) destroy(command, 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (result == Result::Submitted) result = Result::OutcomeUnknown;
    }
    return result;
}

struct ColonizationApi {
    Address (*create)();
    bool (*validate)(Address, void*);
    void (*execute)(Address);
    Destroy destroy;
};

struct ColonizationRequest {
    Id planet, species;
    ColonizationApi api;
};

Result ExecuteColonization(Address state, Id country, Id fleet, Id planet, bool append, const ColonizationApi& api) noexcept {
    // B6D9A0 constructs the entire native CPersistentName. The species is
    // sourced from the actual ship by E02360, never written to the command.
    const auto vtable = image + colonize_cmd::kVtableRva;
    Address command{};
    auto result = Result::Unavailable;
    if (!api.create || !api.validate || !api.execute || !api.destroy) return result;
    __try {
        command = api.create();
        if (command && engine::Pointer(command) == vtable) {
            std::memcpy(reinterpret_cast<void*>(command + colonize_cmd::fleet), &fleet, sizeof(fleet));
            std::memcpy(reinterpret_cast<void*>(command + colonize_cmd::planet), &planet, sizeof(planet));
            *reinterpret_cast<std::uint8_t*>(command + colonize_cmd::queue) = append ? 1 : 0;
            *reinterpret_cast<std::uint8_t*>(command + colonize_cmd::queue_to_front) = 0;
            // Validate before native cancellation of any existing orders.
            if (!api.validate(command, nullptr)) result = Result::Rejected;
            else if (CanSubmit(state) && is_locked(country,fleet) && authority::OwnFleet(image,country,fleet)) {
                result = Result::OutcomeUnknown;
                api.execute(command);
                result = Result::Submitted;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        // Execution may have partially succeeded. Never replay this command.
    }
    __try {
        if (command && engine::Pointer(command) == vtable) api.destroy(command, 1);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        if (result == Result::Submitted) result = Result::OutcomeUnknown;
    }
    return result;
}

bool SameFleet(const space::FleetSnapshot& value, Id country, Id fleet) noexcept {
    return value.readable && value.owned && value.controlled && value.fleet && value.country
        && value.country_id == country && value.fleet_id == fleet && value.orders_readable
        && value.order_count == value.orders.size() && value.order_count <= QueueLimit;
}

Result Receipt(const space::FleetSnapshot& before, const space::FleetSnapshot& after,
               Id system, bool survey, bool append, Id* accepted, std::vector<Id>* ids, bool* full,
               bool outpost, Id planet, const SpecialRequest* special,
               Id surveyPlanet, fleet_move::Point point) {
    const bool colonize = planet != engine::InvalidId;
    if (!SameFleet(after, before.country_id, before.fleet_id)
        || after.fleet != before.fleet || after.country != before.country) return Result::OutcomeUnknown;
    if (full) *full = after.order_count == QueueLimit;
    if (!append && before.order_count && after.orders.empty()) {
        // Active order disappearance can precede landing. Never discard the
        // before/after colony reservations on the strength of this one frame.
        if (colonize || std::ranges::any_of(before.orders,[](const auto& o){return o.colonize;}))
            return Result::OutcomeUnknown;
        return Result::CancelledWithoutReplacement;
    }

    // B52F8A can retarget an existing movement in place without changing its ID.
    // Append, in contrast, must keep the entire old prefix and introduce new IDs.
    if (append && (after.order_count < before.order_count
        || !std::equal(before.orders.begin(), before.orders.end(), after.orders.begin(),
            [](const auto& a, const auto& b) { return a.id == b.id && a.token == b.token&&
                a.target_system_id==b.target_system_id&&a.holder_kind==b.holder_kind&&a.holder_id==b.holder_id&&
                a.target_planet_id==b.target_planet_id&&a.point==b.point; }))) {
        return Result::OutcomeUnknown;
    }
    std::array<Id, QueueLimit> result{};
    Id size{};
    bool confirmed{};
    for (const auto& order : after.orders) {
        if (order.id == engine::InvalidId) return Result::OutcomeUnknown;
        const auto old = std::find_if(before.orders.begin(), before.orders.end(),
            [&](const auto& other) { return other.id == order.id; });
        if (old != before.orders.end()) {
            if (append) continue;
            if (special || survey || outpost || colonize || !order.move || !order.active || !old->move || !old->active)
                return Result::OutcomeUnknown;
        }
        const bool main = special ? order.mega_type && order.target_planet_id==special->planet &&
            engine::DefinitionKey(order.mega_type)==special->type :
            colonize ? (order.colonize && order.target_planet_id == planet) :
            outpost ? order.outpost : survey ? order.survey&&order.holder_kind<=1&&order.holder_id!=engine::InvalidId&&
                (surveyPlanet==engine::InvalidId||(!order.holder_kind&&order.holder_id==surveyPlanet)) : order.move&&order.point==point;
        const bool transit = ((survey || outpost || special) && order.jump) || ((outpost || special) && order.move);
        if (order.target_system_id != system || (!main && !transit))
            return Result::OutcomeUnknown;
        if(std::find(result.begin(),result.begin()+size,order.id)!=result.begin()+size)return Result::OutcomeUnknown;
        result[size++] = order.id;
        if ((!survey||surveyPlanet!=engine::InvalidId) && main && confirmed) return Result::OutcomeUnknown;
        confirmed |= main;
    }
    if (!confirmed) return Result::OutcomeUnknown;
    if (ids) ids->assign(result.begin(), result.begin() + size);
    if (accepted) *accepted = size;
    return Result::Submitted;
}

} // namespace

bool Install(Address base, Locked locked, Guard guard, RunOutpost outpost) noexcept {
    if (enabled.load()) return image == base && is_locked == locked && guard_action == guard && run_outpost == outpost;
    if (!locked || image || !Compatible(base)) return false;
    image = base;
    is_locked = locked;
    guard_action = guard;
    run_outpost = outpost;
    extra = CheckExtra(base);
    event_profile = CheckEventPost(base);
    auto* target = reinterpret_cast<void*>(image + AiPost);
    if (MH_CreateHook(target, reinterpret_cast<void*>(&OnAiPost), reinterpret_cast<void**>(&original_post)) != MH_OK
        || MH_EnableHook(target) != MH_OK) return false;
#ifdef M56_PRODUCTION
    special_receipt::Install(base);
#endif
    enabled.store(true);
    return true;
}

void Remove() noexcept {
    // Match the pinned bridge lifetime. A worker can still be in the trampoline.
    SetEventPost(nullptr);
#ifdef M56_PRODUCTION
    special_receipt::Remove();
#endif
    if (enabled.exchange(false)) MH_DisableHook(reinterpret_cast<void*>(image + AiPost));
}

bool Available() noexcept { return enabled.load(); }
void SetEventPost(EventPost fn) noexcept { event_post.store(fn, std::memory_order_release); }
bool EventPostAvailable() noexcept { return Available() && event_profile; }
bool DisbandFleetAvailable() noexcept { return Available() && guard_action && extra.disband_fleet; }
bool DisbandShipAvailable() noexcept { return Available() && guard_action && extra.disband_ship; }
bool ReassignShipAvailable() noexcept { return Available() && guard_action && extra.reassign_ship; }
bool OutpostAvailable() noexcept { return Available() && run_outpost && extra.station; }
bool ColonizationAvailable() noexcept { return Available() && guard_action && extra.colonize; }
bool ColonyBuildGuardAvailable() noexcept { return Available() && guard_action && extra.build_colonizer; }
bool TransportGuardAvailable() noexcept { return Available() && guard_action; }

bool FrameReady(Address base) noexcept {
    // 2EE319 sets the in-tick bit before the first optional draw. 2EEDCD
    // clears it after the last one. 2E83CE reads it for frame smoothing.
    // g_AllowGlobalGameStateAccess is scoped and can be true *inside* a tick
    // (C9A488) and false during an ordinary Present. Do not change either bit.
    const auto idler = base ? engine::Pointer(base + sdk::glob::g_CurrentInGameIdler) : 0;
    std::uint8_t busy{};
    return idler && engine::Read(idler + sdk::rt::CInGameIdler_busy, busy) && !busy;
}

nlohmann::json Route(Address base,Id country,Id fleetId,Id destination,Id offset,Id limit,const std::string& window){
    using J=nlohmann::json;
    constexpr auto none=engine::InvalidId;
    static_assert(sdk::rt::CFleetPath_node_size==0x30&&sdk::rt::CFleetPath_node_jump_method==0x28&&
        sdk::rt::CFleetPath_node_bypass==0x2C&&sdk::rt::CFleetPath_node_count==0x1C);
    const auto failed=[&](const char* why,const char* status="unavailable_action")->J{
        return {{"status",status},{"reason",why},{"reachable",nullptr},{"readback_complete",false},
            {"systems",J::array()},{"next_offset",nullptr},{"route_fleet_id",fleetId},{"to_system_id",destination}};
    };
    if(fleetId==none||destination==none||!limit||limit>100||offset>65536||(offset&&window.empty()))
        return failed("route_arguments","invalid_request");
    if(base!=image||!PathProfile(base)||!FrameReady(base))return failed("native_route_profile_or_frame_unavailable");
    const auto world=engine::Pointer(base+sdk::glob::g_CurrentGameState);
    Address load{};Id hours{};
    if(!world||!engine::Read(base+sdk::glob::s_pLoadGameProgress,load)||load||
       !engine::Read(world+sdk::rt::CGameState_date_hours,hours)||!authority::OwnFleet(base,country,fleetId)||
       !space::RouteSystem(base,country,destination,nullptr))return failed("route_fleet_or_target_unavailable");
    const auto f=space::ReadFleet(base,country,fleetId);
    if(!f.fleet||!f.readable||!f.owned||!f.controlled||!f.spatial_readable||f.in_ftl||f.system_id==none||
       !authority::Actor(base,country,f.country)||!space::RouteSystem(base,country,f.system_id,nullptr))
        return failed("fleet_position_unavailable");
    const auto stable=[&]{
        Id after{};
        if(!FrameReady(base)||world!=engine::Pointer(base+sdk::glob::g_CurrentGameState)||
           !engine::Read(base+sdk::glob::s_pLoadGameProgress,load)||load||
           !engine::Read(world+sdk::rt::CGameState_date_hours,after)||hours!=after||
           !authority::Actor(base,country,f.country)||!authority::OwnFleet(base,country,fleetId))return false;
        const auto current=space::ReadFleet(base,country,fleetId);
        return current.fleet==f.fleet&&current.spatial_readable&&!current.in_ftl&&current.system_id==f.system_id&&
            current.coordinate==f.coordinate&&current.member_ids==f.member_ids;
    };
    J result={{"status","ok"},{"route_fleet_id",fleetId},{"fleet_id",fleetId},{"fleet_role",f.role},
        {"basis","current_fleet_position"},{"from_system_id",f.system_id},{"to_system_id",destination},
        {"country_id",country},{"values_as_of_hours",hours},{"offset",offset},{"time_scale",100000},
        {"systems",J::array()},{"next_offset",nullptr},{"readback_complete",true},{"queue_included",false}};
    SurveyPath path;
    const auto storage=reinterpret_cast<Address>(path.storage);
    Id count{};
    if(f.system_id!=destination&&(!CreateSurveyPath(path.storage,f.fleet,f.system_id,destination)||
       !engine::Read(storage+sdk::rt::CFleetPath_node_count,count)||count>65535))
        return failed("native_path_unavailable");
    if(!count&&f.system_id!=destination){
        if(!stable()||offset||!window.empty())return failed("route_changed","resync_required");
        result.update({{"reachable",false},{"total_count",0},{"returned_count",0},{"has_more",false},
            {"reason","no_native_route_from_current_position"}});
        return result;
    }
    const auto nodes=engine::Pointer(storage+sdk::rt::CFleetPath_nodes);
    if(count&&!nodes)return failed("native_path_nodes_unreadable");
    map_window::Window identity{world,f.country,country,"route-"+std::to_string(fleetId)+"-"+std::to_string(destination),{}};
    identity.order.push_back({f.system_id,none,none});
    std::vector<Id> arrival{none};
    for(Id i=0;i<count;++i){
        const auto node=nodes+i*sdk::rt::CFleetPath_node_size;
        Id next{},via{},link=none;
        if(!engine::Read(node+coord::origin,next)||next==none)return failed("route_node_unavailable");
        if(next==identity.order.back()[0])continue;
        if(!space::RouteSystem(base,country,next,nullptr)||
           !engine::Read(node+sdk::rt::CFleetPath_node_jump_method,via)||
           (via==1&&!engine::Read(node+sdk::rt::CFleetPath_node_bypass,link)))
            return failed("route_details_incomplete_in_country_view");
        identity.order.push_back({next,via,link});
        arrival.push_back(i+1);
    }
    const auto total=static_cast<Id>(identity.order.size());
    if(identity.order.back()[0]!=destination)return failed("native_path_does_not_end_at_target");
    if(offset>=total)return failed("route_changed","resync_required");
    std::vector<std::int64_t> times(count+1,-1);
    std::int64_t days{};
    bool timed=!count||SurveyTravelTime(path.storage,f.fleet,days,times.data());
    times[count]=days;
    timed=timed&&times.front()==0&&std::is_sorted(times.begin(),times.end());
    const space::SystemRestrictions restrictions(f.country, country);
    auto& rows=result["systems"];
    const auto end=(std::min)(total,offset+limit);
    for(auto i=offset;i<end;++i){
        const auto [id,via,link]=identity.order[i];
        J row={{"step",i},{"arrival_days_raw",nullptr},{"arrival_days",nullptr}};
        if(!space::RouteSystem(base,country,id,&row))return failed("route_visibility_changed","resync_required");
        restrictions.describe(row, country, id, true);
        if(timed||!i){
            const auto raw=i?times[arrival[i]]:0;
            row["arrival_days_raw"]=raw;row["arrival_days"]=static_cast<double>(raw)/100000.0;
        }
        if(i){
            row["via"]=via==0?"hyperlane":via==1?"bypass":"unknown";
#ifdef M56_PRODUCTION
            if(via==1)row["bypass"]=navigation::RouteEndpoint(base,country,id,link);
#endif
        }
        rows.push_back(std::move(row));
    }
    if(!stable())return failed("route_observation_changed","resync_required");
    auto key=map_window::Bind(std::move(identity),window);
    if(key.empty())return failed("route_window_changed","resync_required");
    result.update({{"window_id",key},{"window_scope","route_systems_and_jump_methods"},
        {"reachable",true},{"total_count",total},{"returned_count",rows.size()},{"has_more",end<total},
        {"next_offset",end<total?J(end):J(nullptr)},{"jumps",total-1},{"timing_available",timed},
        {"estimated_days_raw",timed?J(days):J(nullptr)},
        {"estimated_days",timed?J(static_cast<double>(days)/100000.0):J(nullptr)}});
    return result;
}

void SurveyChecks(Address base,Id country,Id fleet,nlohmann::json& page,bool detailedRoute,bool pairedRead,Id planet){
    using J=nlohmann::json;
    if(!page.is_object()||!page.contains("systems")||!page.at("systems").is_array())return;
    const auto state=base==image&&Available()?engine::Pointer(base+sdk::glob::g_CurrentGameState):0;
    page["science_fleet_id"]=fleet;
    const auto readable=[&]{
        if(!pairedRead)return CanSubmit(state);
        Address load{};
        return state&&FrameReady(base)&&engine::Read(base+sdk::glob::s_pLoadGameProgress,load)&&!load&&
            engine::Pointer(base+sdk::glob::g_CurrentGameState)==state;
    };
    if(!readable()||!authority::OwnFleet(base,country,fleet)){
        page["survey_probe_reason"]="owned_science_fleet_or_world_unavailable";return;
    }
    const auto f=space::ReadFleet(base,country,fleet);
    if(!SameFleet(f,country,fleet)||!f.spatial_readable||!authority::Actor(base,country,f.country)){
        page["survey_probe_reason"]="fleet_readback_unavailable";return;
    }
    const bool busy=f.order_count||f.is_moving||f.in_ftl||f.evading;
    const bool queueFull=f.order_count>=QueueLimit;
    page["survey_fleet"]={{"fleet_id",fleet},{"busy",busy},{"queue_count",f.order_count},
        {"native_queue_limit",QueueLimit},{"has_scientist",f.leader_readable?J(f.scientist):J(nullptr)},
        {"can_survey",f.leader_readable?J(f.can_survey):J(nullptr)}};
    if(!f.current_activity.empty())page["survey_fleet"]["current_activity"]=f.current_activity;
    if(f.target_system_id!=engine::InvalidId)page["survey_fleet"]["target_system_id"]=f.target_system_id;
    if(f.system_id!=engine::InvalidId)page["survey_fleet"]["system_id"]=f.system_id;
    for(auto& row:page["systems"]){
        const auto id=row.value("system_id",engine::InvalidId);
        J r={{"fleet_id",fleet},{"native_valid",nullptr},{"reason",nullptr},{"submitted",false}};
        if(!f.science)r["reason"]="not_science_ship";
        else if(!f.leader_readable)r["reason"]="leader_readback_unavailable";
        else if(!f.has_leader||!f.scientist)r["reason"]="missing_scientist";
        else if(!f.can_survey)r["reason"]="cannot_survey";
        else if(id==engine::InvalidId||!row.contains("surveyed")||!row["surveyed"].is_boolean())r["reason"]="survey_state_unknown";
        else if(row["surveyed"]==true)r["reason"]="already_surveyed";
        else if(planet!=engine::InvalidId&&space::VisibleBodySystem(base,country,planet)!=id)
            r["reason"]="survey_body_not_visible_in_system";
        else if(!readable()||!authority::OwnFleet(base,country,fleet))r["reason"]="scope_changed";
        else {
            const auto check=CheckSurvey(fleet,id,false,nullptr,planet);
            if(check<0)r["reason"]="survey_check_unavailable";
            else {
                r["native_valid"]=bool(check);
                r["can_start"]=bool(check)&&!busy;
                if(!check){
                    r["reason"]="native_validation_rejected";
                    if(engine::semantic_detail::Profile(base)){
                        choice_message::Buffer message(base);
                        if(CheckSurvey(fleet,id,false,&message.data,planet)==0){
                            auto why=message.text();
                            if(!why.empty())r["native_explanation"]=std::move(why);
                        }
                    }
                }else if(busy)r["reason"]="existing_orders_or_movement";
                if(busy&&queueFull){
                    r["native_append_valid"]=false;
                    r["append_reason"]="native_queue_full";
                }else if(busy){
                    const auto append=CheckSurvey(fleet,id,true,nullptr,planet);
                    if(append>=0)r["native_append_valid"]=bool(append);
                    if(append<=0)r["append_reason"]=append<0?"survey_check_unavailable":"native_validation_rejected";
                    if(append==0&&detailedRoute&&engine::semantic_detail::Profile(base)){
                        choice_message::Buffer message(base);
                        if(CheckSurvey(fleet,id,true,&message.data,planet)==0){
                            auto why=message.text();
                            if(!why.empty())r["append_native_explanation"]=std::move(why);
                        }
                    }
                }
            }
        }
        if(planet!=engine::InvalidId)r["planet_id"]=planet;
        row["survey_check"]=std::move(r);
        if(detailedRoute&&planet==engine::InvalidId&&f.science&&f.scientist&&f.can_survey&&
           row.contains("planets")&&row.at("planets").is_array()){
            for(auto& body:row.at("planets")){
                if(!body.contains("planet_id")||!body.at("planet_id").is_number_integer()||
                   !body.contains("surveyed")||body.at("surveyed")!=false)continue;
                const auto bodyId=body.at("planet_id").get<Id>();
                if(!readable()||!authority::OwnFleet(base,country,fleet))break;
                auto check=CheckSurvey(fleet,id,false,nullptr,bodyId);
                auto& proof=body["survey_check"];
                proof={{"fleet_id",fleet},{"planet_id",bodyId},{"submitted",false},
                    {"native_valid",check<0?J(nullptr):J(bool(check))},{"can_start",check>0&&!busy}};
                if(busy){
                    const int tail=queueFull?0:CheckSurvey(fleet,id,true,nullptr,bodyId);
                    proof["native_append_valid"]=tail<0?J(nullptr):J(bool(tail));
                }
            }
        }
        if(detailedRoute&&f.science&&id!=engine::InvalidId)
        {
            auto route=Route(base,country,fleet,id,0,32,{});
            if(route.contains("next_offset")&&!route.at("next_offset").is_null())
                route["next_page"]={{"system_id",id},{"route_fleet_id",fleet},{"offset",route.at("next_offset")},
                    {"limit",32},{"window_id",route.at("window_id")}};
            row["native_route"]=std::move(route);
        }
    }
    page["survey_scope"]=pairedRead?"paired_read_native_validation_only":"native_validation_only_not_route_guarantee_or_control_grant";
}

static Result Deliver(Address state, Id country, Id fleet, Id system, bool survey, bool append,
                      Id* accepted, std::vector<Id>* accepted_ids, bool* full, bool replace, bool outpost,
                      const ColonizationRequest* colony = nullptr, const SpecialRequest* special = nullptr,
                      Id surveyPlanet=engine::InvalidId, fleet_move::Point point={}) noexcept {
    if (accepted) *accepted = 0;
    if (accepted_ids) accepted_ids->clear();
    if (full) *full = false;
    if (colony && (colony->planet == engine::InvalidId || colony->species == engine::InvalidId))
        return Result::Rejected;
    if ((outpost && !OutpostAvailable()) || !CanSubmit(state) || country == engine::InvalidId || fleet == engine::InvalidId
        || system == engine::InvalidId) return Result::Unavailable;
    bool attempted{};
    try {
        const auto target = space::ReadSystem(image, country, system);
        const auto before = space::ReadFleet(image, country, fleet);
        if (!SameFleet(before, country, fleet) || !before.spatial_readable || !target.readable || !target.known || !target.system
            || target.country != before.country || target.system_id != system || !CanSubmit(state))
            return Result::Unavailable;
        if ((append && replace) || (!append && !replace && (before.order_count || before.in_ftl
            || before.is_moving || before.evading))) return Result::Rejected;
        if (survey && (!before.leader_readable || !before.has_leader || !before.scientist || !before.can_survey
            || target.surveyed)) return Result::Rejected;
        if (survey && (!target.survey_readable || !target.total_holders)) return Result::Unavailable;
        if (surveyPlanet!=engine::InvalidId&&(!survey||space::VisibleBodySystem(image,country,surveyPlanet)!=system||
            std::ranges::find(target.unsurveyed_planets,surveyPlanet)==target.unsurveyed_planets.end()))
            return Result::Rejected;
        if (special && (!special->run || before.ship_id!=special->ship ||
#ifdef M56_PRODUCTION
                        space::NativeSpecialMission(image,country,fleet,system,special->type,special->planet)!=false ||
#endif
                        std::ranges::any_of(before.orders,[&](const auto& o){
                            return o.mega_type && o.target_system_id==system && o.target_planet_id==special->planet &&
                                engine::DefinitionKey(o.mega_type)==special->type;
                        }))) return Result::Rejected;
        if (outpost && (!before.constructor || std::ranges::any_of(before.orders,[&](const auto& o){
            return o.outpost && (o.target_system_id==system || o.target_system_id==engine::InvalidId);
        }))) return Result::Rejected;
        if (colony) {
            // E01580 explicitly requires a one-ship fleet. Recheck the full
            // bound species and planet references even for a deferred append.
            Id count{};
            // CFleet::ships points at the array's data pointer (not its vptr).
            static_assert(sdk::ent::CFleet::ships + 0xC == 0x32C);
            if (!ColonizationAvailable() || !before.ship ||
                !engine::Read(before.fleet + sdk::ent::CFleet::ships + 0xC, count) ||
                action_orders::PlanetSystem(image, colony->planet) != system) return Result::Unavailable;
            if (!before.colonizer || count != 1 || before.colonizing_species_id != colony->species)
                return Result::Rejected;
        }
        if (append && before.order_count == QueueLimit) {
            if (full) *full = true;
            return Result::Rejected;
        }
        if (append && std::ranges::any_of(before.orders, [](const auto& order) {
            return order.active && order.token == ReplacedOnAppend;
        })) return Result::Rejected;
        if (!is_locked(country, fleet) || !authority::OwnFleet(image,country,fleet)) return Result::Unavailable;
        if (accepted_ids) accepted_ids->reserve(QueueLimit);
        const auto status = special ? special->run(image,country,fleet,system,special->type,special->toward,append) :
            colony ? ExecuteColonization(state, country, fleet, colony->planet, append, colony->api) :
            outpost ? run_outpost(image, fleet, system, append) : Execute(state, country, fleet, system, survey, append,surveyPlanet,point);
        if (status != Result::Submitted) return status;
        attempted = true;
        if (!CanSubmit(state)) return Result::OutcomeUnknown;
        const auto after = space::ReadFleet(image, country, fleet);
        return Receipt(before, after, system, survey, append, accepted, accepted_ids, full, outpost,
            colony ? colony->planet : engine::InvalidId,special,surveyPlanet,point);
    } catch (...) {
        return attempted ? Result::OutcomeUnknown : Result::Unavailable;
    }
}

Result Submit(Address state, Id country, Id fleet, Id system, bool survey, bool append,
              Id* accepted, std::vector<Id>* accepted_ids, bool* full, bool replace,Id surveyPlanet,fleet_move::Point point) noexcept {
    return Deliver(state, country, fleet, system, survey, append, accepted, accepted_ids, full, replace, false,nullptr,nullptr,surveyPlanet,point);
}

Result SubmitSpecial(Address state, Id country, Id fleet, Id system, bool append, std::vector<Id>* ids,
                     bool* full, bool replace, const SpecialRequest& special) noexcept {
    return Deliver(state,country,fleet,system,false,append,nullptr,ids,full,replace,false,nullptr,&special);
}

Result SubmitOutpost(Address state, Id country, Id fleet, Id system, bool append,
                     Id* accepted, std::vector<Id>* accepted_ids, bool* full, bool replace) noexcept {
    return Deliver(state, country, fleet, system, false, append, accepted, accepted_ids, full, replace, true);
}

Result SubmitColonization(Address state, Id country, Id fleet, Id system, Id planet, Id species, bool append,
                          Id* accepted, std::vector<Id>* accepted_ids, bool* full, bool replace) noexcept {
    const ColonizationRequest colony{planet, species, {
        reinterpret_cast<decltype(ColonizationApi::create)>(image + colonize_cmd::kFactoryRva),
        reinterpret_cast<decltype(ColonizationApi::validate)>(image + ColonizeCheck),
        reinterpret_cast<decltype(ColonizationApi::execute)>(image + ColonizeExecute),
        image ? reinterpret_cast<Destroy>(engine::Pointer(image + colonize_cmd::kVtableRva)) : nullptr}};
    return Deliver(state, country, fleet, system, false, append, accepted, accepted_ids, full, replace, false, &colony);
}

} // namespace ai_player::fleet_native
