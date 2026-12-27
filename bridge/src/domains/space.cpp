#include "domains/space.hpp"
#include "domains/mega_settings.hpp"
#include "domains/map_window.hpp"
#include "domains/system_restrictions.hpp"
#include "domains/empire_settings.hpp"
#include "domains/extra_fleet.hpp"
#include "domains/fleet_tasks.hpp"
#include "domains/fleet_automation.hpp"
#include "domains/fleet_defaults.hpp"
#include "domains/bombardment.hpp"
#include "domains/observation_mission.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/claims.hpp"
#include "domains/navigation.hpp"
#include "domains/science_identity.hpp"
#include "domains/fleet_contact.hpp"
#include "domains/fleet_composition.hpp"
#include "domains/military.hpp"
#include "domains/action_orders.hpp"
#include "domains/colonization.hpp"

#include "domains/colony_resolver.hpp"
#include "sdk/semantics.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <deque>
#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace ai_player::space {
namespace {
using nlohmann::json;
using engine::Read;
using engine::Pointer;
using engine::Resolve;
using engine::InvalidId;
using namespace sdk::ent;
namespace rt = sdk::rt;
namespace db = sdk::db;

// 4.6.2 / 9281. Array offsets here point at the DATA pointer (not the CPdxArray vptr).
constexpr Address FleetController = 0x448, ActiveOrder = 0x2C8, PendingOrders = 0x2D8;
constexpr Address SystemPlanets = 0x558, SystemStarClass = 0x4F0;
constexpr Address NullFleetOrder = 0x3358200;
constexpr Id SurveyToken = 0x2EE2, MoveToken = 0x2D0D, JumpToken = 0x3C34, EvadeToken = 0x3392;
constexpr Id MaxDetail = 64;
struct Array { Address data{}; Id count{}; };
std::optional<Array> Open(Address ptr, Id max_count = 65536) {
    Array a;
    if (!ptr || !Read(ptr, a.data) || !Read(ptr + 0xc, a.count) ||
        a.count > max_count || (!a.data && a.count)) return std::nullopt;
    return a;
}

json Ref(Id id) { return id == InvalidId ? json(nullptr) : json(id); }
json Text(const std::string& s) { return s.empty() ? json(nullptr) : json(s); }
json Fixed(Address ptr) {
    std::int64_t raw{};
    return Read(ptr, raw) ? json(raw / 100000.0) : json(nullptr);
}
template <typename T>
json Number(Address ptr) { T value{}; return Read(ptr, value) ? json(value) : json(nullptr); }

template<typename Result, typename... Args>
bool Call(Address fn, Result& result, Args... args) noexcept {
    if (!fn) return false;
    __try {
        result = reinterpret_cast<Result(*)(Args...)>(fn)(args...);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::string TokenName(Address base, Id token) {
    // CStaticLexer::RebuildLookup 1D7AB8D: 0x30-byte entries, CString payload +10.
    const auto lexer = base + sdk::glob::CStaticLexer_Instance;
    Id count{};
    const auto entries = Pointer(lexer + rt::CStaticLexer_entries);
    if (!entries || !Read(lexer + rt::CStaticLexer_built, count) || token >= count || count > 1000000) return {};
    return engine::String(entries + static_cast<Address>(token) * rt::CStaticLexer_entry_size + rt::CToken_text);
}

std::string ShipClassKey(Address base, std::uint8_t value) {
    // D7BE36 -> 3D3160 maps the ABI enum to a token. Read its checked dispatch
    // table directly; a new or unsupported variant is never mapped to the default.
    Id entry{}, token{};
    std::uint8_t opcode{};
    if (value > 0xf || !Read(base + 0x3D325C + value * 4, entry) ||
        entry < 0x3D3185 || entry > 0x3D3250 || !Read(base + entry, opcode) ||
        opcode != 0xb8 || !Read(base + entry + 1, token)) return {};
    return TokenName(base, token);
}

Address System(Address base, Id id) { return Resolve(base, db::CGalacticObject, rt::CGalacticObject_id, id); }
Address Country(Address base, Id id) { return Resolve(base, db::CCountry, rt::CCountry_id, id); }

// A slot without an object can be a stale cache. A new generation occupying
// the same slot, with a live full-ID lookup, proves the old handle expired.
bool ReusedSlot(Address base, Address database, std::ptrdiff_t field, Id previous) {
    if (previous == InvalidId) return false;
    const Id slot = previous & rt::TPdxRef_index_mask;
    const auto object = engine::OpenReferenceTable(base, database).At(slot);
    Id current{};
    return object && Read(object + field, current) && current != InvalidId && current != previous
        && (current & rt::TPdxRef_index_mask) == slot && Resolve(base, database, field, current) == object;
}

bool ShipDetached(Address base, Id fleet_id, Id ship_id) {
    if (ship_id == InvalidId) return false;
    const auto ship = Resolve(base, db::CShip, rt::CShip_id, ship_id);
    if (!ship) return ReusedSlot(base, db::CShip, rt::CShip_id, ship_id);
    Id other_id{};
    if (!Read(ship + CShip::fleet, other_id) || other_id == InvalidId || other_id == fleet_id) return false;
    const auto other = Resolve(base, db::CFleet, rt::CFleet_id, other_id);
    if (!other) return false;
    const auto members = Open(other + CFleet::ships);
    if (!members) return false;
    for (Id i = 0; i < members->count; ++i) {
        Id id{};
        if (Read(members->data + i * sizeof(Id), id) && id == ship_id) return true;
    }
    return false;
}

struct Holder {
    Address object{}, deposit{};
};

// F7F950, with the null-object path intentionally replaced by "unreadable".
Holder ResolveHolder(Address base, Id kind, Id id) {
    if (kind > 1) return {};
    const Address object = kind == 0 ? Resolve(base, db::CPlanet, rt::CPlanet_id, id)
        : Resolve(base, db::CAstralRift, rt::CAstralRift_id, id);
    if (!object) return {};
    return {object, object + (kind == 0 ? 0x20 : 0x70)};
}

Id HolderSystem(Address base, Address deposit) {
    // E0448A gets the target system through the deposit holder's virtual slot 16.
    const auto vt = Pointer(deposit);
    Address system{};
    Id id{};
    if (!vt || !Call(Pointer(vt + 0x80), system, deposit) || !system
        || !Read(system + rt::CGalacticObject_id, id) || System(base, id) != system) return InvalidId;
    return id;
}

// The ordinary scan tick checks the *ship*, even when the command accepted
// a science-class fleet. The native scripted flag takes the other branch.
bool SurveyHull(Address fleet, Address ship, Id count, bool scripted) {
    static_assert(CShip::ship_design_implementation + rt::CShipDesignImplementation_ship_class == 0x980);
    Id flags{};
    std::uint8_t role{};
    return scripted || (count==1 && Read(fleet+0x1268,flags) && (flags & 2) &&
        Read(ship+0x980,role) && role==3); // E02AD7..E02B3E
}

void ScanDetails(Address base,Address order,Address fleet,OrderSnapshot& o) {
    if (!o.active || !o.survey || o.target_system_id==InvalidId || !fleet) return;
    // E02B44..E02B8A. These are execution observations, never preconditions
    // on a distant mission. A rift and a planet can share a numeric ID.
    Id orbit{},state{};
    std::uint8_t kind{};
    if (Read(fleet+0x678,orbit) && Read(fleet+0x67C,kind) && Read(fleet+0x690,state))
        o.scan_orbit_ready=orbit==o.holder_id && kind==(o.holder_kind ? 4 : 1) && state==2;
    // E03D6D compares +38 to the result of slot 29, a pure output-buffer
    // getter (E03B90). The per-planet multiplier is native, never inferred.
    const auto fn=Pointer(base+action_orders::SurveyTable+0xE8);
    std::int64_t amount{};
    Address result{};
    if (fn==base+0xE03B90 && Pointer(fn)==0x4C02593CB1058B48ULL &&
        Call(fn,result,order,&amount,fleet) && result==reinterpret_cast<Address>(&amount) && amount>0)
        o.work_required=amount;
}

bool InspectOrder(Address base, Address order, bool active, OrderSnapshot& o) {
    const auto vt = Pointer(order);
    if (!vt || !Read(order + CFleetOrder::order_id, o.id) || !Read(order + 0x18, o.token)) return false;
    o.active = active;
    o.survey = o.token == SurveyToken && vt == base + 0x25C6AA8;
    o.move = o.token == MoveToken && vt == base + 0x25B0D30;
    if(o.token==0x4681&&vt==base+0x25C88A8&&!Read(order+CAutomateFleetOrder::settings_survey,o.automation))
        return false;
    o.jump = o.token == JumpToken && vt == base + 0x25329D8;
    if(o.token==0x33a2&&vt==base+0x25ba8a0){
        std::uint16_t flags{};
        if(!Read(order+CFollowFleetOrder::fleet,o.target_fleet_id)||
           !Read(order+CFollowFleetOrder::attack_when_in_range,flags))return false;
        o.attack=flags==1;
        o.follow=flags==0;
    }
    if (!action_orders::Inspect(base, order, o)||!fleet_tasks::Inspect(base,order,vt,o)) return false;
    if (o.survey || o.station) {
        Id kind{}, id{};
        if (!Read(order + 0x30, kind) || !Read(order + 0x34, id)) return false;
        const auto h = ResolveHolder(base, kind, id);
        if (h.deposit) o.target_system_id = HolderSystem(base, h.deposit);
        if (o.target_system_id!=InvalidId) {
            o.holder_kind=kind;
            o.holder_id=id;
        }
    } else if (o.move || o.jump) {
        Id target{};
        if (!Read(order + (o.move ? 0x50 : 0x28), target)) return false;
        if (o.move && (!Read(order+0x38,o.point.x) || !Read(order+0x40,o.point.y))) return false;
        if (System(base, target)) o.target_system_id = target;
    }
    return true;
}

void ReadOrders(Address base, FleetSnapshot& f) {
    // D89145..D8918B counts the active order plus queued pointers, capped at 100.
    const auto pending = Open(f.fleet + PendingOrders, 100);
    const auto current = Pointer(f.fleet + ActiveOrder);
    const auto empty = Pointer(base + NullFleetOrder);
    if (!pending || !current || !empty) return;
    f.orders.reserve(pending->count + 1);
    if (current != empty) {
        bool valid{};
        const auto vt = Pointer(current);
        if (!vt || !Call(Pointer(vt + 0x38), valid, current)) return;
        if (valid) {
            OrderSnapshot item;
            if (!InspectOrder(base, current, true, item)) return;
            ScanDetails(base,current,f.fleet,item);
            f.evading = item.token == EvadeToken;
            f.target_system_id = item.target_system_id;
            f.current_activity = f.evading ? "evade_hostiles" : item.survey ? "survey" :
                item.colonize ? "colonize" : item.outpost ? "build_outpost" : item.station ? "build_station" :
                item.landing ? "land_armies" : item.move ? "move" : item.jump ? "jump" : TokenName(base, item.token);
            if (f.current_activity.empty()) f.current_activity = "other_order";
            f.orders.push_back(item);
        }
    }
    for (Id i = 0; i < pending->count; ++i) {
        const auto order = Pointer(pending->data + i * sizeof(Address));
        OrderSnapshot item;
        if (!order || order == empty || !InspectOrder(base, order, false, item)) return;
        f.orders.push_back(item);
    }
    f.order_count = static_cast<Id>(f.orders.size());
    f.orders_readable = f.order_count <= 100;
    f.idle = f.orders_readable && !f.order_count && f.spatial_readable && !f.is_moving;
    Id owner{}, members{};
    f.native_queue_empty = f.idle && current==empty && !pending->count && f.colonizer &&
        Read(f.fleet+0x44C,owner) && owner==f.country_id &&
        Read(f.fleet+CFleet::ships+0xC,members) && members==1 &&
        f.member_ids.size()==1 && f.member_ids.front()==f.ship_id;
    if (f.current_activity.empty()) {
        f.current_activity = f.in_ftl ? "in_ftl" : f.is_moving ? "moving" :
            f.idle ? "idle" : f.order_count ? "queued" : "unknown";
    }
}

struct ShipIdentity {
    Id id{InvalidId}, leader{InvalidId}, design{InvalidId};
    Address ship{}, design_object{};
};

ShipIdentity ResolveShip(Address base, Id fleet_id, Id id) {
    const auto ship = Resolve(base, db::CShip, rt::CShip_id, id);
    Id backlink{};
    if (!ship || !Read(ship + CShip::fleet, backlink) || backlink != fleet_id) return {};
    ShipIdentity s{id, InvalidId, InvalidId, ship};
    Read(ship + CShip::leader, s.leader);
    if (Read(ship + CShip::ship_design_implementation + rt::CShipDesignImplementation_design, s.design))
        s.design_object = Resolve(base, db::CShipDesign, rt::CShipDesign_id, s.design);
    return s;
}

void InspectLeader(Address base, FleetSnapshot& f) {
    // E045D3 -> D94D80: the effective fleet leader, including multi-ship fleets.
    // The class flag used at E045EE is the engine capability, not a class-name list.
    Address leader{};
    if (!Call(base + 0xD94D80, leader, f.fleet) || !leader) return;
    if (leader == Pointer(base + sdk::glob::TPdxNullObject_CLeader_pInstance)) {
        f.leader_readable = true;
        return;
    }
    Id id{}, owner{}, flags{};
    const auto type = Pointer(leader + CLeader::class_);
    if (!Read(leader + rt::CLeader_id, id) || Resolve(base, db::CLeader, rt::CLeader_id, id) != leader ||
        !Read(leader + CLeader::country, owner) || owner != f.country_id || !type ||
        !Read(type + 0x1a8, flags)) return;
    f.leader_readable = f.has_leader = true;
    f.leader_id = id;
    f.scientist = (flags & (1u << 4)) != 0;
}

FleetSnapshot OwnedFleet(Address base, Address country, Id country_id, Id fleet_id, Id requested_ship,
    Address fleet, Id controller) {
    FleetSnapshot f;
    f.country = country;
    f.country_id = country_id;
    f.fleet = fleet;
    f.fleet_id = fleet_id;
    f.owned = true;
    f.controlled = controller == country_id;
    const auto ships = Open(fleet + CFleet::ships);
    std::uint8_t cls{};
    if (!ships || !ships->count || !Read(fleet + CFleet::ship_class, cls)) return f;
    // E045AC checks the scripted_survey_order capability before E045BB's science class.
    // The DSH contract still requires a scientist, even for a scripted ability.
    if (!Call(base + 0xDA3840, f.scripted_survey, fleet, Id{0x4643}) && cls != 3) return f;
    f.science = cls == 3 || f.scripted_survey;
    f.constructor = cls == 1; // E0071A tests CFleet's runtime class, independent of the hull key.
    InspectLeader(base, f);
    if (f.science) {
        const auto first=science_leader::First(base,country_id,{fleet_id});
        if (!first || (requested_ship!=InvalidId && requested_ship!=first->ship.value)) {
            f.identity_evidence=first?"science_first_ship_required":"first_ship_unresolved_refresh_fleet";
            f.leader_readable=f.has_leader=f.scientist=false;
            f.leader_id=InvalidId;
            return f;
        }
        requested_ship=first->ship.value;
        const auto who=Resolve(base,db::CLeader,rt::CLeader_id,f.leader_id);
        if (!f.leader_readable || (f.has_leader?!science_leader::Located(base,who,*first,{f.leader_id}):
            first->leader.value!=InvalidId)) {
            f.leader_readable=f.has_leader=f.scientist=false;
            f.leader_id=InvalidId;
            f.identity_evidence="leader_location_unconfirmed_refresh_fleet";
        } else f.identity_evidence=f.has_leader?"first_ship_leader_location_confirmed":"first_ship_unstaffed";
    }
    ShipIdentity chosen;
    for (Id i = 0; i < ships->count; ++i) {
        Id id{};
        if (!Read(ships->data + i * sizeof(id), id) || (requested_ship != InvalidId && id != requested_ship)) continue;
        const auto ship = ResolveShip(base, fleet_id, id);
        if (!ship.ship) continue;
        if (!chosen.ship || (f.has_leader && ship.leader == f.leader_id)) chosen = ship;
        if (requested_ship != InvalidId || !f.has_leader || ship.leader == f.leader_id) break;
    }
    if (!chosen.ship) return f;
    f.ship_id = chosen.id;
    f.ship = chosen.ship;
    action_orders::ReadColonizer(base,cls,f);
    if (f.constructor || f.science || f.colonizer) {
        for (Id i = 0; i < ships->count; ++i) {
            Id id{};
            if (Read(ships->data + i * sizeof(id), id) && ResolveShip(base, fleet_id, id).ship)
                f.member_ids.push_back(id);
        }
    }
    f.readable = true;
    f.can_survey = f.controlled && f.science && f.leader_readable && f.has_leader && f.scientist &&
        SurveyHull(fleet,chosen.ship,ships->count,f.scripted_survey);
    if (cls==0 || cls==11) f.role = "military";
    else if (f.colonizer) f.role = "colonizer";
    else if (f.constructor) f.role = "constructor";
    else if (f.science) f.role = "science";
    else {
        if (chosen.design_object) f.role = engine::String(chosen.design_object + CShipDesign::role);
        if (f.role.empty()) {
            f.role = ShipClassKey(base, cls);
            if (f.role.starts_with("shipclass_")) f.role.erase(0, 10);
        }
    }
    const auto position = ReadFleetPosition(base, fleet);
    f.system_id = position.system_id;
    f.spatial_readable = position.readable;
    f.in_ftl = position.in_ftl;
    f.is_moving = position.is_moving;
    std::int64_t x{},y{};
    if (position.readable && !position.in_ftl &&
        Read(position.coordinate+CCelestialCoordinate::x,x) && Read(position.coordinate+CCelestialCoordinate::y,y))
        f.coordinate=std::pair{x,y};
    ReadOrders(base, f);
    return f;
}

std::string ShipSize(const ShipIdentity& s) {
    if (!s.design_object) return {};
    // DF1CD2..DF1CEF selects the current growth stage, including MOD hulls.
    const auto stages = Open(s.design_object + rt::CShipDesign_stages);
    Id growth{};
    if (!stages || !stages->count || !Read(s.ship + CShip::ship_design_implementation + 0x52c, growth)) return {};
    const auto stage = stages->data + (growth < stages->count ? growth * 0x110 : 0);
    return engine::DefinitionKey(Pointer(stage + rt::CShipGrowthStage_ship_size));
}

json Travel(Address fleet, const SpatialReadback& pos) {
    if (!pos.readable) return nullptr;
    constexpr std::array names{"wind_up", "wind_down", "idle", "system", "galaxy", "jump_animation"};
    const auto manager = fleet + MovementManager;
    const auto dest = manager + CFleetMovementManager::target_coordinate;
    const auto path = manager + CFleetMovementManager::path;
    const auto data = Pointer(path + rt::CFleetPath_nodes);
    json nodes = json::array();
    if (pos.path_count && !data) nodes = nullptr;
    else for (Id i = 0; i < (std::min)(pos.path_count, MaxDetail); ++i) {
        const auto node = data + i * rt::CFleetPath_node_size;
        Id id{}, method{}, bypass{};
        if (!Read(node + CCelestialCoordinate::origin, id) || !Read(node + rt::CFleetPath_node_jump_method, method)
            || !Read(node + rt::CFleetPath_node_bypass, bypass)) { nodes = nullptr; break; }
        nodes.push_back({{"system_id", Ref(id)}, {"jump_method", method}, {"bypass_id", Ref(bypass)}});
    }
    Id target{InvalidId};
    Read(dest + CCelestialCoordinate::origin, target);
    const auto x=Fixed(pos.coordinate+CCelestialCoordinate::x), y=Fixed(pos.coordinate+CCelestialCoordinate::y);
    const auto tx=Fixed(dest+CCelestialCoordinate::x), ty=Fixed(dest+CCelestialCoordinate::y);
    json distance=nullptr;
    // Current in-system leg only. Neither galaxy coordinates nor path node
    // counts are a distance, and a finished leg can retain its old destination.
    if (pos.movement_state==3 && target!=InvalidId && target==pos.system_id &&
        x.is_number() && y.is_number() && tx.is_number() && ty.is_number())
        distance=std::hypot(x.get<double>()-tx.get<double>(),y.get<double>()-ty.get<double>());
    return {{"state", names[pos.movement_state]}, {"state_raw", pos.movement_state},
        {"distance_to_target",distance},{"distance_basis","current_leg_local_xy"},
        {"eta_days",nullptr},{"eta_unavailable_reason","native_arrival_time_unverified"},
        {"x",x},{"y",y},{"target_x",tx},{"target_y",ty},
        {"target_system_id", Ref(target)}, {"path_node_count", pos.path_count}, {"path", std::move(nodes)},
        {"path_truncated", pos.path_count > MaxDetail}, {"ftl_windup", Number<int>(manager + CFleetMovementManager::ftl_windup)},
        {"ftl_total_windup", Number<int>(manager + CFleetMovementManager::ftl_total_windup)},
        {"ftl_winddown", Number<int>(manager + CFleetMovementManager::ftl_winddown)},
        {"ftl_anim_counter", Number<int>(manager + CFleetMovementManager::ftl_anim_counter)}};
}


// Mounted components from the country's own current design growth stage.
// Return counts by actual script key, including modded equipment. Do not infer
// damage or defensive effects from localized names.
json Components(const ShipIdentity& ship) {
    if (!ship.design_object) return nullptr;
    Id growth{};
    const auto stages=Open(ship.design_object+rt::CShipDesign_stages,256);
    if (!stages || !Read(ship.ship+CShip::ship_design_implementation+0x52c,growth) ||
        growth>=stages->count) return nullptr;
    const auto stage=stages->data+growth*0x110;
    const auto sections=Open(stage+rt::CShipGrowthStage_sections,64);
    if (!sections) return nullptr;
    json counts=json::object();
    for (Id i=0;i<sections->count;++i) {
        const auto section=Pointer(sections->data+i*sizeof(Address));
        if (!section) return nullptr;
        const auto parts=Open(section+rt::CShipDesignSection_components,128);
        if (!parts) return nullptr;
        for (Id j=0;j<parts->count;++j) {
            const auto part=Pointer(parts->data+j*rt::CShipDesignComponent_size+rt::CShipDesignComponent_template);
            if (!part) continue;
            const auto key=engine::DefinitionKey(part);
            if (key.empty() || key.size()>256) return nullptr;
            counts[key]=counts.value(key,0u)+1;
            if (counts.size()>128) return nullptr;
        }
    }
    return counts;
}

json FleetRow(Address base, const FleetSnapshot& f, bool detail) {
    const auto fleet = f.fleet;
    if (!fleet) return nullptr;
    const auto ships = Open(fleet + CFleet::ships);
    if (!ships) return nullptr;
    std::uint8_t cls{};
    Id template_id{InvalidId};
    if (!Read(fleet + CFleet::ship_class, cls)) return nullptr;
    Read(fleet + CFleet::fleet_template, template_id);
    const auto name = engine::PersistentName(base, fleet + CFleet::name);
    const auto name_key = engine::String(fleet + CFleet::name + CPersistentName::key);
    const auto position = ReadFleetPosition(base, fleet);
    json ids = json::array(), details = json::array(), orders = json::array(), equipment=json::array();
    std::unordered_set<Address> described;
    std::string ship_size;
    for (Id i = 0; i < (std::min)(ships->count, MaxDetail); ++i) {
        Id id{};
        // Summary pages still need the lead hull for the localized description.
        // Skip the per-ship defense, equipment and order trees they never emit.
        if (!Read(ships->data + i * 4, id)||(!detail&&id!=f.ship_id)) continue;
        const auto ship = ResolveShip(base, f.fleet_id, id);
        if (!ship.ship) continue;
        const auto size = ShipSize(ship);
        if (id == f.ship_id) ship_size = size;
        if (!detail)break;
        ids.push_back(id);
        const auto candidate = Resolve(base, db::CLeader, rt::CLeader_id, ship.leader);
        Id owner{};
        const bool checked=!f.science || (id==f.ship_id && f.leader_readable && f.leader_id==ship.leader);
        const bool leader = checked && candidate && Read(candidate+CLeader::country,owner) && owner==f.country_id;
        details.push_back({{"ship_id", id}, {"design_id", Ref(ship.design)}, {"ship_size", Text(size)},
            {"design_role", ship.design_object ? Text(engine::String(ship.design_object + CShipDesign::role)) : json(nullptr)},
            {"leader_id", leader ? Ref(ship.leader) : json(nullptr)},
            {"has_leader", leader ? json(true) : checked && ship.leader == InvalidId ? json(false) : json(nullptr)}});
        Id pendingUpgrade{};
        if(f.owned&&f.controlled&&Read(ship.ship+CShip::ship_design_implementation+0x534,pendingUpgrade))
            details.back()["pending_upgrade_design_id"]=Ref(pendingUpgrade);
        if (military::IsMilitary(fleet)) {
            auto& entry=details.back();
            // DB58D5 and DB5CA9..DB5CF2 use a serializer subobject (+F8),
            // confirmed by DB5975 fleet (+960) and DB5A5B design (+420).
            static_assert(CShip::fleet-0x960==0xF8 && CShip::ship_design_implementation-0x420==0xF8);
            std::uint8_t repair{};
            const bool flags=Read(ship.ship+CShip::is_being_repaired,repair);
            entry["being_repaired"]=flags?json(bool(repair&1)):json(nullptr);
            entry["repair_disabled"]=flags?json(bool(repair&2)):json(nullptr);
            entry["hitpoints"]=Fixed(ship.ship+CShip::hitpoints);
            for (const auto token:{0x2CA8u,0x2CA7u}) {
                const auto name=TokenName(base,token);
                if (!name.empty()) entry["defenses"][name]=Fixed(ship.ship+CShip::hitpoints+(token==0x2CA8?8:16));
            }
            Id growth{};
            if (ship.design_object && Read(ship.ship+CShip::ship_design_implementation+0x52c,growth)) {
                entry["growth_stage"]=growth;
                if (described.insert((Address(ship.design)<<32)|growth).second)
                    equipment.push_back({{"design_id",ship.design},{"growth_stage",growth},
                        {"mounted_components",Components(ship)}});
            }
        }
    }
    if(detail)for (const auto& order : f.orders) {
        orders.push_back({{"id", Ref(order.id)}, {"active", order.active}, {"token", order.token},
            {"is_colonization",order.colonize},{"target_planet_id",Ref(order.target_planet_id)},
            {"is_outpost", order.outpost}, {"is_station", order.station},
            {"work_done", order.progress ? json(*order.progress / 100000.0) : json(nullptr)},
            {"work_required", order.work_required ? json(*order.work_required / 100000.0) : json(nullptr)},
            {"key", Text(TokenName(base, order.token))}, {"target_system_id", Ref(order.target_system_id)}});
        if(order.research_anomaly){
            orders.back()["order_action"]="research_anomaly";
            orders.back()["native_order_id"]=Ref(order.id);
        }
        if(order.move){
            orders.back()["order_action"]="move";
            order.point.describe(orders.back());
            orders.back()["native_order_id"]=Ref(order.id);
            if(f.owned&&f.controlled&&order.id!=InvalidId&&order.target_system_id!=InvalidId){
                orders.back()["cancel_method"]="order_fleet_move";
                orders.back()["cancel_arguments"]={{"action","cancel"},{"fleet_id",f.fleet_id},
                    {"native_order_id",order.id},{"commit",true}};
            }
        }
        if(order.task&&f.owned&&f.controlled)fleet_tasks::Describe(order,orders.back());
        if(order.automation&&f.owned&&f.controlled)
            orders.back().update({{"order_action","auto_survey"},{"native_order_id",order.id},
                {"automation_options",fleet_automation::Options(order.automation)}});
        if((order.task||order.automation)&&f.owned&&f.controlled&&order.id!=InvalidId){
            orders.back()["cancel_method"]="order_fleet_move";
            orders.back()["cancel_arguments"]={{"action","cancel"},{"fleet_id",f.fleet_id},
                {"native_order_id",order.id},{"commit",true}};
        }
        if(order.landing){
            orders.back()["order_action"]="land_armies";
            orders.back()["native_order_id"]=Ref(order.id);
            orders.back()["colony_id"]=Ref(order.landing_colony_id);
        }
        if (order.survey) {
            orders.back()["order_action"]="survey";
            orders.back()["native_order_id"]=Ref(order.id);
            if(order.active)orders.back()["scan_orbit_ready"]=order.scan_orbit_ready ? json(*order.scan_orbit_ready) : json(nullptr);
            orders.back()["holder_kind"]=Ref(order.holder_kind);
            orders.back()["holder_id"]=Ref(order.holder_id);
            if(!order.holder_kind)orders.back()["target_planet_id"]=Ref(order.holder_id);
        }
        if (order.mega_type) {
            orders.back()["type"]=Text(engine::DefinitionKey(order.mega_type));
            orders.back()["native_order_id"]=Ref(order.id);
            orders.back()["work_required"]=Fixed(order.mega_type+0x5b0);
            orders.back()["construction_started"]=order.progress?json(*order.progress>0):json(nullptr);
        }
        if(order.attack||order.follow){
            orders.back()["target_fleet_id"]=Ref(order.target_fleet_id);
            orders.back()["attack_when_in_range"]=order.attack;
            orders.back()["order_action"]=order.attack?"direct_attack":"follow_fleet";
        }
        if(order.station){
            orders.back()["station_class"]=order.station_class;
            orders.back()["native_order_id"]=Ref(order.id);
            const auto stationKey=ShipClassKey(base,order.station_class);
            if(stationKey.starts_with("shipclass_"))orders.back()["station_type"]=stationKey.substr(10);
            orders.back()["holder_kind"]=Ref(order.holder_kind);
            orders.back()["holder_id"]=Ref(order.holder_id);
            if(order.holder_kind==0)orders.back()["target_planet_id"]=Ref(order.holder_id);
        }
        if(f.owned&&f.controlled&&f.member_ids.size()==1&&order.id!=InvalidId&&order.target_system_id!=InvalidId&&
           (order.mega_type||(order.station&&!order.holder_kind&&order.holder_id!=InvalidId&&
              (order.station_class==5||order.station_class==6||order.station_class==9||order.outpost)))){
            orders.back()["cancel_method"]="order_build_special_expansion";
            orders.back()["cancel_arguments"]={{"action","cancel"},{"fleet_id",f.fleet_id},
                {"native_order_id",order.id},{"commit",true}};
        }
    }
    const auto current = Pointer(fleet + ActiveOrder);
    const bool survey = !f.orders.empty() && f.orders.front().active && f.orders.front().survey;
    const auto* station = !f.orders.empty() && f.orders.front().active && f.orders.front().station
        ? &f.orders.front() : nullptr;
    json row{{"country_id", f.country_id},{"colonizing_species_id",Ref(f.colonizing_species_id)},
        {"is_colonizer",f.colonizer},{"target_planet_id",!f.orders.empty() && f.orders.front().active ?
            Ref(f.orders.front().target_planet_id) : json(nullptr)},{"fleet_id", f.fleet_id}, {"ship_id", Ref(f.ship_id)}, {"name", name}, {"name_key", name_key},
        {"localized_name", Text(name)}, {"role", Text(f.role)}, {"system_id", Ref(f.system_id)},
        {"in_ftl", f.spatial_readable ? json(f.in_ftl) : json(nullptr)},
        {"is_moving", f.spatial_readable ? json(f.is_moving) : json(nullptr)},
        {"travel", Travel(fleet, position)}, {"spatial_readable", f.spatial_readable},
        {"can_construct_megastructures", [&]() -> json { std::uint8_t bits{}; return Read(fleet+0x126A,bits)?json(bool(bits&1)):json(nullptr); }()},
        {"ship_class", cls}, {"ship_class_key", Text(ShipClassKey(base, cls))},
        {"is_constructor", f.constructor}, {"building_outpost", station && station->outpost},
        {"construction_progress", station && station->progress && station->work_required && *station->work_required > 0
            ? json(double(*station->progress) / *station->work_required) : json(nullptr)},
        {"military_power", Fixed(fleet + CFleet::military_power)}, {"template_id", Ref(template_id)},
        {"ship_count", ships->count}, {"ship_ids_truncated", ships->count > MaxDetail},
        {"ship_ids", std::move(ids)}, {"ships", std::move(details)}, {"controlled", f.controlled},
        {"has_leader", f.leader_readable ? json(f.has_leader) : json(nullptr)}, {"leader_id", Ref(f.leader_id)},
        {"has_scientist", f.leader_readable ? json(f.scientist) : json(nullptr)},
        {"can_survey", f.leader_readable ? json(f.can_survey) : json(nullptr)},
        {"scripted_survey", f.scripted_survey}, {"current_activity", Text(f.current_activity)},
        {"target_system_id", Ref(f.target_system_id)}, {"orders_readable", f.orders_readable},
        {"native_orders", f.orders_readable ? std::move(orders) : json(nullptr)},
        {"native_order_count", f.orders_readable ? json(f.order_count) : json(nullptr)},
        {"survey_progress", survey && current ? Fixed(current + CSurveyDepositHolderFleetOrder::progress) : json(nullptr)},
        {"requirements", {{"survey_role", f.science}, {"scientist", f.leader_readable ? json(f.scientist) : json(nullptr)},
            {"target_checked", false}}}, {"availability", f.controlled && f.readable && f.spatial_readable && f.orders_readable}};
    if (f.owned && f.controlled) {
        row["home_starbase_id"] = Ref(empire_settings::HomeStarbase(base, f.country_id, f.fleet_id, template_id));
        extra_fleet::FleetOptions(base, f.country_id, f.fleet_id, row);
        bombardment::Describe(base,f.country_id,f.fleet_id,row);
        if(const auto weapon=fleet_tasks::PlanetKillerWeapon(base,fleet))
            row["planet_killer_weapon"]=engine::DefinitionKey(weapon);
        fleet_defaults::Describe(base,f.country,fleet,row);
        std::uint8_t classId{};
        if(Read(fleet+CFleet::ship_class,classId)&&classId==9)
            observation_mission::Describe(base,f.country_id,f.fleet_id,row);
        if (f.colonizer && f.colonizing_species_id != InvalidId && f.ship) {
            const auto data = Pointer(f.ship + CShip::colonization_data);
            if (data && Pointer(data) == base + action_orders::ColonizationDataTable) {
                const auto def = Pointer(data + SColonizationData::designation);
                const auto automatic = Pointer(base + sdk::glob::TPdxNullObject_CColonyType_pInstance);
                std::uint8_t automation{};
                if (def && automatic && Read(data + SColonizationData::automation, automation) && automation <= 1) {
                    row["pending_designation_key"] = def == automatic ? json(nullptr) : Text(engine::DefinitionKey(def));
                    row["pending_automation"] = automation != 0;
                }
            }
        }
    }
    if (f.science) {
        row["leader_identity"]=f.identity_evidence;
        row["first_ship_id"]=Ref(f.ship_id);
        if (!f.leader_readable) row["unavailable_reason"]="leader_or_ship_identity_unconfirmed";
    }
    row["stance_options"]=json::array();
    Id prior{};
    for(Id value=0;value<=2;++value)if(military::StanceTransition(fleet,value,prior)){
        row["stance"]=prior;
        row["stance_options"].push_back(value);
    }
    if (military::IsMilitary(fleet)) {
        auto combat=military::InCombat(fleet);
        row["in_combat"]=combat?json(*combat):json(nullptr);
        if (combat==true) {
            auto targets=fleet_contact::Local(base,f.country_id,f.fleet_id);
            row["combat_target_fleet_ids"]=targets?json::array():json(nullptr);
            if (targets) for (Id target:*targets) {
                if (row["combat_target_fleet_ids"].size()>=32) {
                    row["combat_targets_truncated"]=true;break;
                }
                if (fleet_contact::HostileTarget(base,f.country_id,target,fleet)) row["combat_target_fleet_ids"].push_back(target);
            }
        }
        row["stance"]=Number<Id>(fleet+CFleet::fleet_stance);
        row["equipment_by_design"]=std::move(equipment);
        row["supply_state"]=nullptr;
        row["retreat_requires_native_check"]=true;
        const auto state=military::ReadAbsence(fleet);
        row["missing_in_action"]=state?json(state->active):json(nullptr);
        if(state && state->active) {
            row["mia_type"]=state->type;
            row["current_activity"]=state->type==0?"emergency_ftl":"missing_in_action";
            row["return_date_hours"]=state->scheduled()?json(state->hours):json(nullptr);
            row["return_date"]=state->scheduled()?json(state->date()):json(nullptr);
            row["availability"]=false;
        }
    }
    if (!f.controlled) row["unavailable_reason"] = "fleet_not_controlled";
    else if (!f.readable) row["unavailable_reason"] = "ship_reference_unavailable";
    else if (row.contains("missing_in_action") && row.at("missing_in_action")==true)
        row["unavailable_reason"]="missing_in_action";
    else if (!f.spatial_readable) row["unavailable_reason"] = "awaiting_spatial_readback";
    else if (!f.orders_readable) row["unavailable_reason"] = "order_readback_unavailable";
    engine::Describe(base, ship_size.empty() ? name_key : ship_size, row);
    return row;
}

struct Visibility { Id owner{InvalidId}; std::uint8_t intel{}; bool known{}, readable{}; };
Visibility Visible(Address base, Address country, Id country_id, Address system) {
    Visibility v;
    if (!system || !Read(system + rt::CGalacticObject_owner, v.owner)) return v;
    v.readable = Call(base + sdk::fn::CCountry_GetIntelLevel, v.intel, country, system) && v.intel <= 4;
    if (!v.readable) v.intel = 0;
    v.known = v.owner == country_id || v.intel > 0;
    v.readable |= v.known;
    return v;
}

// 7B2CC5, 7BF601 and C0516A: this country's remembered hostile fleet intel.
// Never use system.fleet_presence to enumerate invisible or unregistered fleets.
struct Threats {
    bool readable{};
    std::unordered_set<Id> hostile;
    Threats()=default;
    explicit Threats(Address country) {
        const auto intel = Open(country + CCountry::intel);
        if (!intel) return;
        for (Id i = 0; i < intel->count; ++i) {
            const auto item = intel->data + i * 0x28;
            Id id{};
            const auto entries = Open(item + CGalacticObjectIntel::hostile);
            if (!entries || !Read(item + CGalacticObjectIntel::object, id)) return;
            if (entries->count && id != InvalidId) hostile.insert(id);
        }
        readable = true;
    }
};

struct Body {
    Id id{}, kind{};
    Address object{};
    bool surveyed{};
};
template<typename Predicate>
void InspectSurvey(Address base, SystemSnapshot& s, std::vector<Body>* details, Predicate&& predicate) {
    // The system command (B57CA7, B57D46, B57FBF) walks both tagged arrays.
    // Missing references, empty arrays and duplicate handles cannot prove completion.
    const auto planets = Open(s.system + SystemPlanets, 8192);
    const auto rifts = Open(s.system + CGalacticObject::astral_rifts, 8192);
    bool automatic{};
    if (!planets || !rifts || !predicate(base + sdk::fn::CCountry_HasAutoSurveyedSystem,
        automatic, s.country, s.system)) return;
    s.total_planets = planets->count;
    s.total_holders = planets->count + rifts->count;
    if (s.total_holders == 0) return;
    for (Id kind : {0u, 1u}) {
        const auto& array = kind ? *rifts : *planets;
        std::unordered_set<Id> seen;
        for (Id i = 0; i < array.count; ++i) {
            Id id{};
            if (!Read(array.data + i * sizeof(Id), id) || !seen.insert(id).second) return;
            const auto h = ResolveHolder(base, kind, id);
            if (!h.deposit || HolderSystem(base, h.deposit) != s.system_id) return;
            bool surveyed = automatic;
            if (!automatic && !predicate(base + sdk::fn::CCountry_HasSurveyedDepositHolder,
                surveyed, s.country, h.deposit)) return;
            if (surveyed) {
                ++s.surveyed_holders;
                if (!kind) {
                    ++s.surveyed_planets;
                    s.surveyed_planet_ids.push_back(id);
                }
            } else {
                s.unsurveyed_holders.emplace_back(kind,id);
                if(!kind)s.unsurveyed_planets.push_back(id);
            }
            if (details) details->push_back({id, kind, h.object, surveyed});
        }
    }
    s.survey_readable = true;
    s.surveyed = s.total_holders == s.surveyed_holders;
}

SystemSnapshot ObserveSystem(Address base, Address country, Id country_id, Address system,
    Id system_id, const Visibility& visibility, const Threats& threats, std::vector<Body>* details = nullptr) {
    SystemSnapshot s;
    s.country = country;
    s.country_id = country_id;
    s.system_id = system_id;
    s.system = system;
    s.known = visibility.known;
    s.readable = visibility.readable;
    if (s.known) {
        s.threat_readable = threats.readable;
        s.hostile = threats.readable && threats.hostile.contains(system_id);
        InspectSurvey(base, s, details, [](Address fn, bool& result, Address owner, Address object) {
            return Call(fn, result, owner, object);
        });
    }
    return s;
}

Id CapitalSystem(Address base, Address country, Id country_id) {
    Id capital{};
    if (!Read(country + CCountry::capital, capital) || capital == InvalidId) return InvalidId;
    const auto entry = construction::ResolveColony(base, country_id, capital);
    if (!entry.reason.empty()) return InvalidId;
    const auto& p = entry.target;
    if (p.ship) return ReadShipPosition(base, p.ship).system_id;
    Id id{};
    return p.planet && Read(p.planet + CPlanet::coordinate + CCelestialCoordinate::origin, id) ? id : InvalidId;
}

void ChartFeatures(Address base,Id country,Address system,Id id,const Visibility& v,json& row);
struct GalaxyView {
    Address base, country;
    Id country_id;
    std::unordered_map<Id, Visibility> knowledge;
    std::unordered_map<Id, Id> jumps;
    bool complete{true};
    std::unordered_map<Id, Id> from_owned;
    bool owned_complete{true};

    Visibility Access(Id id, Address system) {
        if (const auto found = knowledge.find(id); found != knowledge.end()) return found->second;
        const auto v = Visible(base, country, country_id, system);
        knowledge.emplace(id, v);
        return v;
    }

    template<typename Visitor>
    bool Edges(Address system, Visitor&& visit) {
        const auto lanes = Open(system + CGalacticObject::hyperlane, 8192);
        if (!lanes) return false;
        for (Id i = 0; i < lanes->count; ++i) {
            const auto edge = lanes->data + i * 0x20;
            Id id{};
            std::uint8_t hidden{};
            if (!Read(edge + CHyperlane::to, id) || !Read(edge + CHyperlane::hidden_in_galaxy, hidden)) return false;
            if (hidden || id == InvalidId) continue;
            const auto other = System(base, id);
            if (other && Access(id, other).known) visit(id, edge);
        }
        return true;
    }

    // Multi-source BFS over the same visible, non-hidden links as the capital
    // filter. This is descriptive only; eligibility and prices belong to the engine.
    template<class Table>
    void OwnedDistances(const Table& table) {
        std::deque<Id> pending;
        for (Id i = 0; i < table.capacity; ++i) {
            const auto s = table.At(i);
            Id owner{}, id{};
            if (!s || !Read(s + rt::CGalacticObject_owner, owner) || owner != country_id) continue;
            if (!Read(s + rt::CGalacticObject_id, id) || id == InvalidId ||
                (id & rt::TPdxRef_index_mask) != i) { owned_complete = false; continue; }
            if (from_owned.emplace(id, 0).second) pending.push_back(id);
        }
        while (!pending.empty()) {
            const auto id = pending.front();
            pending.pop_front();
            const auto distance = from_owned.at(id);
            const auto system = System(base, id);
            if (!system || !Edges(system, [&](Id next, Address) {
                if (from_owned.emplace(next, distance + 1).second) pending.push_back(next);
            })) owned_complete = false;
        }
    }

    void Distances(Id capital, Id max_jumps) {
        // Rebuild per request: scripted lane additions/removals take effect immediately.
        if (capital == InvalidId || !Access(capital, System(base, capital)).known) { complete = false; return; }
        std::deque<Id> pending{capital};
        jumps.emplace(capital, 0);
        while (!pending.empty()) {
            const Id here = pending.front();
            pending.pop_front();
            const auto distance = jumps.at(here);
            if (distance >= max_jumps) continue;
            if (jumps.size() > 65536) { complete = false; break; }
            const auto system = System(base, here);
            if (!system || !Edges(system, [&](Id id, Address) {
                if (jumps.emplace(id, distance + 1).second) pending.push_back(id);
            })) complete = false;
        }
    }
};


json Modifiers(Address base, Address modifier, double factor = 1.0) {
    // 2CA0C9 reads fixed point and runtime modifier type index from 16-byte entries.
    const auto entries = Open(modifier + rt::CModifier_entries, 65536);
    const auto definitions = Pointer(base + sdk::glob::CModifier_Definitions);
    Id count{};
    if (!entries || !definitions || !Read(base + sdk::glob::CModifier_Definitions +
        rt::CModifierDefinitions_count, count) || count > 1000000) return nullptr;
    json rows = json::array();
    for (Id i = 0; i < (std::min)(entries->count, MaxDetail); ++i) {
        const auto entry = entries->data + i * rt::CModifier_entry_size;
        Id type{};
        std::int64_t value{};
        if (!Read(entry + rt::CModifierEntry_type, type) || !Read(entry, value) || type >= count) return nullptr;
        const auto key = engine::String(definitions + type * rt::CModifierDefinition_size + 0x10);
        rows.push_back({{"type_id", type}, {"internal_key", Text(key)}, {"value", value / 100000.0 * factor}});
    }
    return {{"entries", std::move(rows)}, {"entry_count", entries->count},
        {"truncated", entries->count > MaxDetail}, {"scope", "direct_entries"}};
}

json TimedEffects(Address base, Address array) {
    // F2D34C -> 8883C0; 887D50 serializes definition, remaining days and scale.
    const auto items = Open(array + 8, 8192);
    if (!items) return nullptr;
    json rows = json::array();
    for (Id i = 0; i < (std::min)(items->count, MaxDetail); ++i) {
        const auto item = items->data + i * 0x28;
        const auto definition = Pointer(item + CTimedModifier::modifier);
        const auto key = engine::DefinitionKey(definition);
        std::int64_t scale{};
        if (!definition || key.empty() || !Read(item + 0x18, scale)) return nullptr;
        json row{{"key", key}, {"days", Number<int>(item + CTimedModifier::days)},
            {"multiplier", scale / 100000.0}, {"effective_modifiers", Modifiers(base, definition + 0x78, scale / 100000.0)}};
        engine::Describe(base, key, row);
        rows.push_back(std::move(row));
    }
    return {{"items", std::move(rows)}, {"count", items->count}, {"truncated", items->count > MaxDetail}};
}

struct BodyContext {
    Address base{}, country{}, species{};
    Id species_id{InvalidId};
    bool anomalies_readable{};
    std::unordered_set<Id> anomalies;
    BodyContext(Address b, Address c) : base(b), country(c) {
        if (Read(country + CCountry::founder_species_ref, species_id))
            species = Resolve(base, db::CSpecies, rt::CSpecies_id, species_id);
        const auto ids = Open(country + CCountry::events + CCountryEventManager::anomalies + 8);
        if (!ids) return;
        for (Id i = 0; i < ids->count; ++i) {
            Id id{};
            if (!Read(ids->data + i * 4, id)) return;
            if (id != InvalidId) anomalies.insert(id);
        }
        anomalies_readable = true;
    }

    json Habitability(Address planet, Address type) const {
        // Same country & species-specific routine as the expansion planner.
        std::int64_t value{};
        Address result{};
        if (species && type && Call(base + sdk::fn::NHabitability_CalcHabitability, result, &value,
            species, planet + 0x20, country, type, Address{}, Address{}) &&
            result == reinterpret_cast<Address>(&value) && value != UINT32_MAX) return value / 1000.0;
        return nullptr;
    }

    json BodyRow(const Body& body) const {
        const auto object = body.object;
        const auto type = Pointer(object + (body.kind ? CAstralRift::type : CPlanet::planet_class));
        const auto key = engine::DefinitionKey(type);
        const auto name = engine::PersistentName(base, object + (body.kind ? CAstralRift::name : CPlanet::name));
        json row{{"name", name}, {"key", Text(key)}, {"surveyed", body.surveyed}, {"availability", body.surveyed},
            {"requirements", {{"surveyed", body.surveyed}}}};
        engine::Describe(base, key, row);
        if (!body.surveyed) row["unavailable_reason"] = "survey_required";
        if (body.kind) {
            row["astral_rift_id"] = body.id;
            return row;
        }
        row["planet_id"] = body.id;
        Id owner{};
        const bool owner_known = body.surveyed && Read(object+CPlanet::owner,owner) &&
            (owner==InvalidId || Country(base,owner));
        row["owner_country_id"]=owner_known ? Ref(owner) : json(nullptr);
        row["owner_readable"]=owner_known;
        row["planet_class"] = Text(key);
        row["entity_planet_class"] = Text(engine::DefinitionKey(Pointer(object + CPlanet::entity_planet_class)));
        row["planet_size"] = Number<std::int32_t>(object + CPlanet::planet_size);
        row["effective_habitability_percent"] = body.surveyed ? Habitability(object, type) : json(nullptr);
        row["habitability_species_id"] = species ? Ref(species_id) : json(nullptr);
        row["timed_modifiers"] = body.surveyed ? TimedEffects(base, object + 0x280) : json(nullptr);
        // F20109 registers the active planet modifier node at +7D0. Do not
        // refresh it here: the game may still be updating its dependency tree.
        const auto node = object + 0x7d0;
        Id dirty{};
        if (body.surveyed && Read(node + rt::CModifierNode_dirty, dirty) && !dirty)
            row["effective_modifiers"] = Modifiers(base, node + rt::CModifierNode_modifier);
        if (body.surveyed && row["effective_modifiers"].is_null())
            row["modifier_unavailable_reason"] = "modifier_cache_unavailable";
        // The engine exposes classes and applied effects. A scripted subtype/hazard
        // taxonomy cannot be inferred from their spelling or localized text.
        row["planet_subtype"] = nullptr;
        row["hazard_classification"] = nullptr;
        row["classification_unavailable_reason"] = "no_native_subtype_or_hazard_field";
        return row;
    }
};

json SystemRow(GalaxyView& graph, const BodyContext& context, const SystemSnapshot& s,
    const Visibility& v, const std::vector<Body>& bodies) {
    const auto system = s.system;
    const auto name = engine::PersistentName(graph.base, system + CGalacticObject::name);
    const auto name_key = engine::String(system + CGalacticObject::name + CPersistentName::key);
    // 962BE6 loads the star-class pointer at +4E0 on the +10 serializer base.
    // +618 in the generated SDK belongs to a different serializer field.
    const auto key = engine::DefinitionKey(Pointer(system + SystemStarClass));
    const auto distance = graph.jumps.find(s.system_id);
    const bool explored = v.intel >= 2 || v.owner == s.country_id || s.surveyed_holders != 0;
    const bool readable = s.survey_readable && explored;
    const auto status = !explored ? "unexplored" : !readable ? "unknown" :
        s.surveyed ? "surveyed" : s.surveyed_holders ? "partially_surveyed" : "unsurveyed";
    json links = json::array(), lanes = json::array(), planets = json::array(), rifts = json::array();
    const bool edges_ok = graph.Edges(system, [&](Id id, Address edge) {
        links.push_back(id);
        lanes.push_back({{"to_system_id", id}, {"length", Fixed(edge + CHyperlane::length)}});
    });
    json anomalies = json::array();
    if (readable) for (const auto& body : bodies) {
        if (!body.kind && context.anomalies.contains(body.id)) {
            const auto def = Pointer(body.object + CPlanet::anomaly);
            const auto anomaly = engine::DefinitionKey(def);
            json row{{"planet_id", body.id}, {"key", Text(anomaly)}};
            engine::Describe(graph.base, anomaly, row);
            anomalies.push_back(std::move(row));
        }
        if (!body.surveyed && v.intel < 2 && v.owner != s.country_id) continue;
        auto& dest = body.kind ? rifts : planets;
        if (dest.size() < MaxDetail) dest.push_back(context.BodyRow(body));
    }
    const bool anomalies_ok = context.anomalies_readable && readable;
    json row{{"system_id", s.system_id}, {"name", name}, {"name_key", name_key},
        {"localized_name", Text(name)}, {"star_class", Text(key)},
        {"owner_country_id", Ref(v.owner)}, {"owned_by_empire", v.owner == s.country_id}, {"intel", v.intel},
        {"hyperlane_distance_to_owned", graph.owned_complete && graph.from_owned.contains(s.system_id)
            ? json(graph.from_owned.at(s.system_id)) : json(nullptr)},
        {"distance_from_capital", distance == graph.jumps.end() ? json(nullptr) : json(distance->second)},
        {"x", Fixed(system + CGalacticObject::coordinate + CCelestialCoordinate::x)},
        {"y", Fixed(system + CGalacticObject::coordinate + CCelestialCoordinate::y)},
        {"local_radius_raw", Number<std::int64_t>(system + 0x1220)},
        {"hyperlane_neighbors", edges_ok ? std::move(links) : json(nullptr)},
        {"hyperlanes", edges_ok ? std::move(lanes) : json(nullptr)},
        {"survey_status", status}, {"surveyed", readable ? json(s.surveyed) : !explored ? json(false) : json(nullptr)},
        {"surveyed_planets", readable ? json(s.surveyed_planets) : json(nullptr)},
        {"total_planets", readable ? json(s.total_planets) : json(nullptr)},
        {"surveyed_holders", readable ? json(s.surveyed_holders) : json(nullptr)},
        {"total_holders", readable ? json(s.total_holders) : json(nullptr)},
        {"body_details_truncated", readable && planets.size() + rifts.size() < s.total_holders},
        {"planets", readable ? std::move(planets) : json(nullptr)},
        {"astral_rifts", readable ? std::move(rifts) : json(nullptr)},
        {"has_anomaly", anomalies_ok ? json(!anomalies.empty()) : json(nullptr)},
        {"anomalies", anomalies_ok ? std::move(anomalies) : json(nullptr)},
        {"hostile_threat", s.threat_readable ? json(s.hostile) : json(nullptr)},
        {"threat_source", "country_hostile_fleet_intel"}, {"availability", readable},
        {"effective_modifiers", readable ? TimedEffects(graph.base, system + 0x730) : json(nullptr)},
        {"requirements", {{"known", true}, {"explored", explored}}}};
    if (!readable) row["unavailable_reason"] = explored ? "survey_readback_unavailable" : "insufficient_intel";
    if(readable&&row.at("astral_rifts").is_array()&&!row.at("astral_rifts").empty())
        row["has_astral_rift"]=true;
    if(const auto storm=VisibleStorm(graph.base,s.country_id,s.system_id);storm!=InvalidId)row["storm_id"]=storm;
    engine::Describe(graph.base, key, row);
    return row;
}

} // namespace

std::string OrbitalClass(Address base,std::uint8_t value){
    return ShipClassKey(base,value);
}

static std::optional<std::vector<FleetSnapshot>> Builders(Address base, Id country_id,bool special) {
    const auto country = Country(base, country_id);
    if (!country) return {};
    const auto registry = Open(country + CCountryFleetsManager::owned_fleets);
    if (!registry) return {};
    std::vector<FleetSnapshot> found;
    for (Id i = 0; i < registry->count; ++i) {
        Id id{}, controller{};
        if (!Read(registry->data + i * 0x20 + CCountryFleetsManager_SOwnedFleetEntry::fleet, id)) return {};
        const auto fleet = Resolve(base, db::CFleet, rt::CFleet_id, id);
        std::uint8_t cls{};
        if (!fleet || !Read(fleet + FleetController, controller) || controller != country_id ||
            !Read(fleet + CFleet::ship_class, cls)) continue;
        // Do not extend domain suppression to military hulls with scripted abilities.
        if (special) {
            std::uint8_t flags{};
            if (!Read(fleet+0x126A,flags) || !(flags&1)) continue;
        } else if (cls != 1 && cls != action_orders::ColonizerClass && cls != 3) continue;
        auto f = OwnedFleet(base, country, country_id, id, InvalidId, fleet, controller);
        if (f.readable && f.controlled) found.push_back(std::move(f));
    }
    return found;
}

std::optional<std::vector<FleetSnapshot>> CivilianRegistry(Address base, Id country_id) {
    return Builders(base,country_id,false);
}

// A queued order can survive a local control release, a rebind, or a load.
// Check the native registry even when there is no corresponding plugin receipt.
std::optional<bool> NativeSpecialMission(Address base,Id country,Id builder,Id system,std::string_view type,Id planet) {
    const auto owner=Country(base,country);
    if(!owner||system==InvalidId||type.empty())return {};
    const auto registry=Open(owner+CCountryFleetsManager::owned_fleets);
    const auto none=Pointer(base+NullFleetOrder);
    if(!registry||!none)return {};
    bool found{};
    for(Id i=0;i<registry->count;++i){
        Id id{};
        if(!Read(registry->data+i*0x20+CCountryFleetsManager_SOwnedFleetEntry::fleet,id))return {};
        const auto f=Resolve(base,db::CFleet,rt::CFleet_id,id);
        std::uint8_t flags{};
        if(!f||!Read(f+0x126a,flags))return {};
        if(!(flags&1))continue;
        if(id==builder){
            Id count{};
            if(found||!Read(f+CFleet::ships+12,count)||count!=1)return {};
            found=true;
        }
        const auto pending=Open(f+PendingOrders,100);
        const auto active=Pointer(f+ActiveOrder);
        if(!pending||!active)return {};
        for(Id n=0;n<=pending->count;++n){
            const auto q=n?Pointer(pending->data+8*(n-1)):active;
            if(!n&&q==none)continue;
            Id token{};
            if(!q||!Read(q+0x18,token))return {};
            if(token!=action_orders::MegaToken)continue;
            OrderSnapshot order;order.token=token;
            if(!action_orders::Inspect(base,q,order)||!order.mega_type||order.target_system_id==InvalidId)return {};
            if(order.target_system_id!=system||(planet!=InvalidId&&planet!=order.target_planet_id))continue;
            const auto key=engine::DefinitionKey(order.mega_type);
            if(key.empty())return {};
            if(key==type)return true;
        }
    }
    const auto again=Open(owner+CCountryFleetsManager::owned_fleets);
    if(!found||!again||again->data!=registry->data||again->count!=registry->count)return {};
    return false;
}

std::optional<bool> NativeColonyMission(Address base, Id country_id, Id fleet_id, Id planet_id) {
    const auto country=Country(base,country_id);
    if (!country || planet_id==InvalidId) return {};
    const auto registry=Open(country+CCountryFleetsManager::owned_fleets);
    const auto empty=Pointer(base+NullFleetOrder);
    if (!registry || !empty) return {};
    bool source_seen=false;
    std::unordered_set<Id> checked;
    for (Id i=0;i<registry->count;++i) {
        Id id{}, owner{};
        if (!Read(registry->data+i*0x20+CCountryFleetsManager_SOwnedFleetEntry::fleet,id) ||
            !checked.insert(id).second) return {};
        const auto fleet=Resolve(base,db::CFleet,rt::CFleet_id,id);
        std::uint8_t cls{};
        if (!fleet || !Read(fleet+CFleet::ship_class,cls)) return {};
        // Only class 2 can enter the native colonization command. An allied
        // controller does not make an owned ship disappear from this audit.
        if (cls!=action_orders::ColonizerClass) continue;
        if (!Read(fleet+0x44C,owner) || owner!=country_id) return {};
        source_seen|=id==fleet_id;
        FleetSnapshot view;
        view.fleet=fleet;
        ReadOrders(base,view);
        const auto current=Pointer(fleet+ActiveOrder);
        if (!view.orders_readable || !current || (current!=empty &&
            (view.orders.empty() || !view.orders.front().active))) return {};
        for (const auto& order:view.orders) {
            if (order.token!=action_orders::ColonizeToken) continue;
            if (!order.colonize || order.target_planet_id==InvalidId) return {};
            if (order.target_planet_id==planet_id) return true;
        }
    }
    const auto again=Open(country+CCountryFleetsManager::owned_fleets);
    if (!source_seen || !again || again->data!=registry->data || again->count!=registry->count) return {};
    return false;
}

std::optional<std::vector<FleetSnapshot>> SpecialBuilders(Address base, Id country_id) {
    return Builders(base,country_id,true);
}

FleetSnapshot ReadFleet(Address base, Id country_id, Id fleet_id, Id ship_id) {
    const auto country = Country(base, country_id);
    if (!country || fleet_id == InvalidId) return {};
    const auto registry = Open(country + CCountryFleetsManager::owned_fleets);
    if (!registry) return {};
    FleetSnapshot lost;
    lost.country = country;
    lost.country_id = country_id;
    lost.fleet_id = fleet_id;
    lost.ship_id = ship_id;
    lost.readable = true;
    lost.identity_evidence = "controller_changed";
    for (Id i = 0; i < registry->count; ++i) {
        Id id{};
        if (!Read(registry->data + i * 0x20 + CCountryFleetsManager_SOwnedFleetEntry::fleet, id)) return {};
        if (id != fleet_id) continue;
        const auto fleet = Resolve(base, db::CFleet, rt::CFleet_id, id);
        if (!fleet) break;
        Id controller{};
        if (!Read(fleet + FleetController, controller) || controller == InvalidId) return {};
        if (controller != country_id) return Country(base, controller) ? lost : FleetSnapshot{};
        if (ShipDetached(base, fleet_id, ship_id)) {
            lost.identity_evidence = ReusedSlot(base, db::CShip, rt::CShip_id, ship_id) ?
                "ship_reference_reused" : "ship_regrouped";
            return lost;
        }
        return OwnedFleet(base, country, country_id, id, ship_id, fleet, controller);
    }
    // An absent handle alone might be a temporarily stale registry. Report a
    // transfer only with independent evidence of another live controller.
    if (ReusedSlot(base, db::CFleet, rt::CFleet_id, fleet_id)) {
        lost.identity_evidence = "fleet_reference_reused";
        return lost;
    }
    if (ShipDetached(base, fleet_id, ship_id)) {
        lost.identity_evidence = ReusedSlot(base, db::CShip, rt::CShip_id, ship_id) ?
            "ship_reference_reused" : "ship_regrouped";
        return lost;
    }
    const auto fleet = Resolve(base, db::CFleet, rt::CFleet_id, fleet_id);
    Id controller{};
    if (fleet && Read(fleet + FleetController, controller) && controller != country_id && Country(base, controller))
        return lost;
    return {};
}

bool ReadOrderForReceipt(Address base,Address order,bool active,OrderSnapshot& out) noexcept {
    return order&&InspectOrder(base,order,active,out);
}

bool RouteSystem(Address base,Id country_id,Id system_id,json* row) {
    const auto actor=Country(base,country_id),system=System(base,system_id);
    if(!actor||!system)return false;
    const auto v=Visible(base,actor,country_id,system);
    if(!v.known)return false;
    if(row){
        const auto name=engine::PersistentName(base,system+CGalacticObject::name);
        row->update({{"system_id",system_id},{"owner_country_id",Ref(v.owner)},{"intel",v.intel}});
        if(!name.empty()&&name.size()<=512)(*row)["name"]=name;
    }
    return true;
}

SystemSnapshot ReadSurveyState(Address base, Id country_id, Id system_id) {
    const auto country=Country(base,country_id), system=System(base,system_id);
    if (!country || !system) return {};
    return ObserveSystem(base,country,country_id,system,system_id,Visible(base,country,country_id,system),Threats{});
}

SystemSnapshot ReadSystem(Address base, Id country_id, Id system_id) {
    const auto country = Country(base, country_id);
    const auto system = System(base, system_id);
    if (!country || !system) return {};
    return ObserveSystem(base, country, country_id, system, system_id, Visible(base, country, country_id, system),
        Threats(country));
}

json OwnedMegastructures(Address base, Id country_id, Id offset, Id limit) {
    // 7B3B99..7B3BB1 -> 346ED0: full references in the country's CPdxArray.
    // A script physically represented by a CShip takes the fleet route instead.
    const auto country = Country(base, country_id);
    if (!country) return nullptr;
    const auto refs = Open(country + CCountry::owned_megastructures + rt::CPdxArray_data);
    if (!refs) return nullptr;
    json rows = json::array();
    auto index = offset;
    const auto end = (std::min)(offset + limit, refs->count);
    for (; index < end; ++index) {
        Id id{}, owner{}, origin{InvalidId};
        if (!Read(refs->data + index * sizeof(Id), id)) continue;
        const auto object = Resolve(base, db::CMegaStructure, rt::CMegaStructure_id, id);
        if (!object || !Read(object + CMegaStructure::owner, owner) || owner != country_id) continue;
        const auto coordinate = object + CMegaStructure::coordinate;
        if (!Read(coordinate + CCelestialCoordinate::origin, origin) || !System(base, origin)) origin = InvalidId;
        const auto key = engine::DefinitionKey(Pointer(object + CMegaStructure::type));
        json row{{"megastructure_id", id}, {"country_id", owner}, {"system_id", Ref(origin)},
            {"name", Text(engine::PersistentName(base, object + CMegaStructure::name))},
            {"x", Fixed(coordinate + CCelestialCoordinate::x)}, {"y", Fixed(coordinate + CCelestialCoordinate::y)},
            {"in_ftl", nullptr}, {"is_moving", nullptr}, {"movement_unavailable_reason", "no_native_fleet_motion_state"},
            {"spatial_readback", origin == InvalidId ? "awaiting_spatial_readback" : "available"}};
        mega_settings::Describe(base,object,row);
        engine::Describe(base, key, row);
        rows.push_back(std::move(row));
    }
    return {{"items", std::move(rows)}, {"offset", offset}, {"total_entries", refs->count},
        {"next_offset", index < refs->count ? json(index) : json(nullptr)}};
}

// C0516A..C051CC walks remembered CFleetIntel objects with stride 0xB8.
// C04AA1 serializes the last reported power. Never resolve a hostile fleet
// through the live database, even to fill a missing or stale report.
json HostileReports(Address base,Address country,Id country_id,military::Overview* overview) {
    const auto intel=Open(country+CCountry::intel);
    if (!intel) return nullptr;
    json rows=json::array();
    std::size_t reports{};
    for (Id i=0;i<intel->count;++i) {
        const auto item=intel->data+i*0x28;
        Id id{};
        const auto entries=Open(item+CGalacticObjectIntel::hostile);
        if (!entries || !Read(item+CGalacticObjectIntel::object,id)) return nullptr;
        if (!entries->count || id==InvalidId) continue;
        const auto system=System(base,id);
        const auto view=Visible(base,country,country_id,system);
        if (!view.known) continue;
        if (overview) {
            overview->hostile_systems.push_back(id);
            continue;
        }
        if (reports>=512) continue;
        json powers=json::array();
        for (Id j=0;j<entries->count && reports<512;++j,++reports) {
            const auto report=entries->data+j*0xB8;
            const auto value=Fixed(report+CFleetIntel::military_power);
            powers.push_back(value.is_number() && value>=0?value:json(nullptr));
        }
        rows.push_back({{"system_id",id},{"reported_count",entries->count},{"reported_power",std::move(powers)}});
    }
    return {{"source","country_hostile_intel"},{"may_be_stale",true},{"systems",std::move(rows)},
        {"report_limit_reached",reports>=512}};
}

std::optional<military::Overview> ObserveMilitary(Address base,Id country_id) {
    const auto country=Country(base,country_id);
    if (!country) return {};
    const auto registry=Open(country+CCountryFleetsManager::owned_fleets);
    if (!registry) return {};
    military::Overview result;
    result.combat_complete=true;
    for (Id i=0;i<registry->count;++i) {
        Id id{}, controller{}, owner{};
        if (!Read(registry->data+i*0x20+CCountryFleetsManager_SOwnedFleetEntry::fleet,id)) return {};
        const auto fleet=Resolve(base,db::CFleet,rt::CFleet_id,id);
        if (!fleet || !Read(fleet+FleetController,controller) || !Read(fleet+0x44c,owner)) return {};
        if (controller!=country_id || owner!=country_id || !military::IsMilitary(fleet)) continue;
        const auto members=Open(fleet+CFleet::ships);
        if (!members || result.ships.size()+members->count>65536) return {};
        if (!members->count) continue;
        for (Id j=0;j<members->count;++j) {
            Id sid{}, parent{};
            if (!Read(members->data+j*4,sid)) return {};
            const auto ship=Resolve(base,db::CShip,rt::CShip_id,sid);
            if (!ship || !Read(ship+CShip::fleet,parent) || parent!=id) return {};
            result.ships.push_back(sid);
        }
        result.fleets.push_back(id);
        const auto combat=military::InCombat(fleet);
        if (!combat) result.combat_complete=false;
        else if (*combat) {
            result.engaged.push_back(id);
            // A remembered enemy sighting is not evidence of a current attack.
            // Require a live friendly participant and its current system owner.
            const auto pos=ReadFleetPosition(base,fleet);
            const auto system=System(base,pos.system_id);
            Id system_owner{};
            if (!pos.readable || pos.in_ftl || !system ||
                !Read(system+rt::CGalacticObject_owner,system_owner)) result.combat_complete=false;
            else if (system_owner==country_id && std::find(result.threatened_owned_systems.begin(),
                result.threatened_owned_systems.end(),pos.system_id)==result.threatened_owned_systems.end())
                result.threatened_owned_systems.push_back(pos.system_id);
        }
    }
    result.intel_complete=!HostileReports(base,country,country_id,&result).is_null();
    return result;
}

json QueryFleets(Address base, Id country_id, std::string_view role, Id offset, Id limit, Id only, bool detail,
                 bool composition,bool members,bool paid) {
    const auto country = Country(base, country_id);
    if (!country) return nullptr;
    if(composition)return fleet_composition::Snapshot(base,country_id,only,offset,limit,members,paid);
    if(role=="attack_targets"||role=="follow_targets"){
        const bool following=role=="follow_targets";
        auto visible=fleet_contact::Sensors(base,country_id,only);
        const bool sensorsReadable=visible.has_value();
        // The domestic roster is authoritative even when the separate
        // sensor snapshot could not be obtained on this frame.
        if(following&&!visible)visible.emplace();
        bool ownedReadable=!following;
        if(following){
            const auto owned=Open(country+CCountryFleetsManager::owned_fleets);
            if(owned){
                ownedReadable=true;
                for(Id i=0;i<owned->count;++i){
                    Id id{};
                    if(!Read(owned->data+i*0x20+CCountryFleetsManager_SOwnedFleetEntry::fleet,id)){
                        ownedReadable=false;continue;
                    }
                    if(id==InvalidId||(only!=InvalidId&&only!=id))continue;
                    if(visible&&authority::OwnFleet(base,country_id,id))visible->insert(id);
                }
            }
        }
        json rows=json::array();
        Id count{};
        if(visible)for(Id id:*visible){
            if((only!=InvalidId&&id!=only)||(following?!fleet_contact::FollowTarget(base,country_id,id):
                !fleet_contact::HostileTarget(base,country_id,id)))continue;
            if(count++<offset||rows.size()>=limit)continue;
            const auto fleet=Resolve(base,db::CFleet,rt::CFleet_id,id);
            const auto position=ReadFleetPosition(base,fleet);
            rows.push_back({{"fleet_id",id},{"target_fleet_id",id},{"currently_visible",true},
                {"target_mode",following?"follow_fleet":"direct_attack"},{"owned_target",authority::OwnFleet(base,country_id,id)},
                {"system_id",position.readable?Ref(position.system_id):json(nullptr)},
                {"in_ftl",position.readable?json(position.in_ftl):json(nullptr)}});
        }
        const auto next=std::size_t(offset)+rows.size();
        return {{"country_id",country_id},{"role",role},{"source",following?"visible_owned_and_nonhostile_contacts":"current_native_sensor_contacts"},
            {"visibility_readable",sensorsReadable},{"roster_complete",ownedReadable&&sensorsReadable},
            {"observed_count",count},{"total_count",sensorsReadable&&ownedReadable?json(count):json(nullptr)},
            {"offset",offset},{"returned_count",rows.size()},{"has_more",next<count},
            {"next_offset",next<count?json(next):json(nullptr)},{"fleets",std::move(rows)}};
    }
    const auto registry = Open(country + CCountryFleetsManager::owned_fleets);
    if (!registry) return nullptr;
    std::vector<Id> ids;
    for (Id index=0;index<registry->count;++index) {
        Id id{};
        if (Read(registry->data + index * 0x20 + CCountryFleetsManager_SOwnedFleetEntry::fleet, id)
            && id!=InvalidId && (only==InvalidId || id==only)) ids.push_back(id);
    }
    std::sort(ids.begin(),ids.end());
    ids.erase(std::unique(ids.begin(),ids.end()),ids.end());
    json rows=json::array();
    Id count=0;
    std::size_t bytes=0;
    bool full=false;
    for (auto id:ids) {
        Id controller{};
        const auto fleet=Resolve(base, db::CFleet, rt::CFleet_id, id);
        if (!fleet || !Read(fleet+FleetController,controller)) continue;
        if (role=="military" && !military::IsMilitary(fleet)) continue;
        const bool byClass=role=="civilian"||role=="transport";
        if(byClass){
            std::uint8_t cls{};
            if(!Read(fleet+CFleet::ship_class,cls)||(role=="transport"?cls!=4:cls<1||cls>4))continue;
        }
        // For unfiltered counts avoid reading all ships and native orders.
        const bool materialize=!full && count>=offset && rows.size()<limit;
        if (!materialize && (role.empty()||byClass)) { ++count; continue; }
        const auto f=OwnedFleet(base,country,country_id,id,InvalidId,fleet,controller);
        if (!role.empty()&&!byClass && f.role!=role) continue;
        ++count;
        if (!materialize) continue;
        auto row=FleetRow(base,f,detail);
        if (!row.is_object()) row={{"fleet_id",id},{"availability",false},{"unavailable_reason","fleet_readback_unavailable"}};
        if (!detail) {
            for (auto k:{"ships","ship_ids","equipment_by_design","native_orders"}) row.erase(k);
            row["detail_available"]=true;
        }
        const auto size=row.dump().size();
        if (!rows.empty() && bytes+size>1024*1024) { full=true; continue; }
        bytes+=size;
        rows.push_back(std::move(row));
    }
    const auto end=offset+rows.size();
    json page{{"country_id",country_id},{"offset",offset},{"detail",detail},{"total_count",count},
        {"returned_count",rows.size()},{"has_more",end<count},{"next_offset",end<count?json(end):json(nullptr)},
        {"fleets",std::move(rows)}};
    if (role=="military" && !offset) page["hostile_intel"]=HostileReports(base,country,country_id,nullptr);
    return page;
}

std::optional<std::vector<Id>> SpecialBodies(Address base,Id country,Id system,Id planet){
    const auto actor=Country(base,country),object=System(base,system);
    if(!actor||!object)return {};
    const auto v=Visible(base,actor,country,object);
    if(!v.known)return {};
    std::vector<Body> bodies;
    const auto seen=ObserveSystem(base,actor,country,object,system,v,Threats{},&bodies);
    if(!seen.survey_readable)return {};
    std::vector<Id> ids;
    for(const auto& body:bodies)if(!body.kind&&(body.surveyed||v.intel>=2||v.owner==country)&&
       (planet==InvalidId||planet==body.id))ids.push_back(body.id);
    return ids;
}
Id VisibleBodySystem(Address base,Id country,Id planet){
    const auto system=action_orders::PlanetSystem(base,planet);
    if(system==InvalidId)return InvalidId;
    const auto ids=SpecialBodies(base,country,system,planet);
    return ids&&ids->size()==1&&ids->front()==planet?system:InvalidId;
}

#include "science_tasks.inc"

std::optional<std::vector<VisibleDistance>> SpecialSystems(Address base,Id country,Id origin,Id only) {
    const auto actor=Country(base,country);
    const auto table=engine::OpenReferenceTable(base,db::CGalacticObject);
    if (!actor||!table.slots) return {};
    GalaxyView graph{base,actor,country};
    graph.Distances(origin,InvalidId);
    std::vector<VisibleDistance> found;
    for(Id i=0;i<table.capacity;++i){
        const auto s=table.At(i);
        Id id{};
        if(!s||!Read(s+rt::CGalacticObject_id,id)||id==InvalidId||
           (id&rt::TPdxRef_index_mask)!=i||(only!=InvalidId&&id!=only)||!graph.Access(id,s).known)continue;
        const auto it=graph.jumps.find(id);
        found.emplace_back(it==graph.jumps.end()?InvalidId:it->second,id);
    }
    std::sort(found.begin(),found.end());
    return found;
}

json QuerySystems(Address base, Id country_id, bool only_unsurveyed, std::optional<Id> max_distance_from_capital,
    Id offset, Id limit, OutpostInspector inspect, Id constructor_id, Id only, bool detail,bool navigationSupported) {
    const auto country = Country(base, country_id);
    const auto table = engine::OpenReferenceTable(base, db::CGalacticObject);
    if (!country || !table.slots) return nullptr;
    const auto capital = CapitalSystem(base, country, country_id);
    GalaxyView graph{base, country, country_id};
    graph.Distances(capital, max_distance_from_capital.value_or(InvalidId));
    graph.OwnedDistances(table);
    const Threats threats(country);
    const BodyContext context(base, country);
    json rows = json::array();
    Id count=0;
    std::size_t bytes=0;
    bool full=false;
    const SystemRestrictions restrictions(country, country_id);
    const Id start=only==InvalidId?0:static_cast<Id>(only & rt::TPdxRef_index_mask);
    const auto last=only==InvalidId?table.capacity:(std::min)(start+1,table.capacity);
    for (Id index=start; index<last; ++index) {
        const auto system = table.At(index);
        Id id{};
        if (!system || !Read(system + rt::CGalacticObject_id, id) || id == InvalidId ||
            (id & rt::TPdxRef_index_mask) != index || (max_distance_from_capital && !graph.jumps.contains(id))) continue;
        const auto v = graph.Access(id, system);
        if (!v.known || (only!=InvalidId && id!=only)) continue;
        const bool materialize=!full && count>=offset && rows.size()<limit;
        if (!materialize && !only_unsurveyed) { ++count; continue; }
        std::vector<Body> bodies;
        const auto s = ObserveSystem(base, country, country_id, system, id, v, threats, &bodies);
        if (only_unsurveyed && (s.surveyed || (!s.survey_readable && v.intel >= 2))) continue;
        ++count;
        if (!materialize) continue;
        auto row = SystemRow(graph, context, s, v, bodies);
        restrictions.describe(row, country_id, id, v.known);
#ifdef M56_PRODUCTION
        if(detail){
            ChartFeatures(base,country_id,system,id,v,row);
            row["project_query"]={{"purpose","projects"},{"system_id",id}};
            if(v.intel>=2||v.owner==country_id)row["debris_query"]={{"purpose","debris"},{"system_id",id}};
            row["bypasses"]=navigation::Bypasses(base,country_id,id);
            row["navigation_submission_supported"]=navigationSupported;
        }
#endif
        if (!detail) {
            for (auto k:{"planets","astral_rifts","hyperlanes","anomalies","effective_modifiers"}) row.erase(k);
            row["detail_available"]=true;
        }
        if (inspect && v.owner == InvalidId) inspect(base, s, row, constructor_id);
        else {
            row["can_build_outpost"] = v.owner == InvalidId ? json(nullptr) : json(false);
            row["outpost_unavailable_reason"] = v.owner == InvalidId ? "outpost_profile_unavailable" : "already_owned";
            row["outpost_effective_cost"] = nullptr;
        }
        // Reserve room below the 2 MiB pipe frame ceiling for the response envelope.
        auto size = row.dump().size();
        if (!rows.empty() && bytes + size > 1024 * 1024) { full=true; continue; }
        if (size > 1024 * 1024) {
            row["planets"] = nullptr;
            row["astral_rifts"] = nullptr;
            row["body_details_truncated"] = true;
            row["body_details_unavailable_reason"] = "response_size_limit";
        }
        bytes += size;
        rows.push_back(std::move(row));
    }
    const auto end=offset+rows.size();
    json result{{"country_id",country_id},{"offset",offset},{"detail",detail},{"total_count",count},
        {"returned_count",rows.size()},{"has_more",end<count},{"systems",std::move(rows)},
        {"next_offset",end<count?json(end):json(nullptr)}, {"capital_system_id", Ref(capital)},
        {"distance_unit", "known_hyperlane_jumps"}, {"distance_readable", graph.complete},
        {"owned_distance_readable", graph.owned_complete}};
    if (!graph.complete) result["distance_unavailable_reason"] = graph.jumps.empty()
        ? "capital_spatial_readback_unavailable" : "incomplete_hyperlane_readback";
    return result;
}

namespace {
// Planet deposit references, not the empire-wide production summary. 4D796E
// binds the blocker flag on the category, also read by the UI at 110385A.
void Features(Address base, Address planet, Id id, json& row) {
    auto& deposits=row["deposits"]=json::array();
    auto& blockers=row["blockers"]=json::array();
    const auto refs=Open(planet+0x60,8192);
    bool complete=refs.has_value();
    if (refs) for (Id i=0;i<refs->count;++i) {
        Id ref{}, kind{}, holder{};
        if (!Read(refs->data+i*sizeof(Id),ref)) {complete=false; continue;}
        const auto d=Resolve(base,db::CDeposit,rt::CDeposit_id,ref);
        if (!d || !Read(d+CDeposit::deposit_holder+8,kind) || kind ||
            !Read(d+CDeposit::deposit_holder+12,holder) || holder!=id) {complete=false; continue;}
        const auto type=Pointer(d+CDeposit::type);
        const auto category=type?Pointer(type+0xb8):0;
        std::uint8_t value{};
        const bool known=category && Read(category+9,value);
        const bool is_blocker=known && value==0;
        complete &= known;
        const auto key=engine::DefinitionKey(type);
        json feature{{"deposit_id",ref},{"key",Text(key)},{"is_blocker",known?json(is_blocker):json(nullptr)}};
        engine::Describe(base,key,feature);
        if (is_blocker) blockers.push_back(feature);
        deposits.push_back(std::move(feature));
    }
    row["deposits_readable"]=complete;
}
}

#include "map_search.inc"
#include "galaxy_chart.inc"

json QueryColonizationOptions(Address base, Id country_id, Id offset, Id limit, Id only) {
    const auto country=Country(base,country_id);
    const auto systems=engine::OpenReferenceTable(base,db::CGalacticObject);
    const auto table=engine::OpenReferenceTable(base,db::CPlanet);
    if (!country || !table.slots || !systems.slots || !colonization::Available(base)) return nullptr;
    GalaxyView graph{base,country,country_id};
    graph.OwnedDistances(systems);
    const BodyContext context(base,country);
    const auto species=colonization::ListSpecies(base,country_id);
    const auto fleets=CivilianRegistry(base,country_id);
    std::unordered_set<Id> assigned;
    bool readable=fleets.has_value();
    if (fleets) for (const auto& f : *fleets) if (f.colonizer) {
        readable &= f.orders_readable;
        for (const auto& o : f.orders) if (o.colonize) assigned.insert(o.target_planet_id);
    }
    json rows=json::array();
    const Id start=only==InvalidId ? offset : static_cast<Id>(only & rt::TPdxRef_index_mask);
    const auto last=start<table.capacity ? start+(std::min)(only==InvalidId?4096u:1u,table.capacity-start) : table.capacity;
    std::size_t bytes=0;
    Id i=start;
    for (;i<last && rows.size()<limit;++i) {
        const auto obj=table.At(i);
        Id id{},system_id{};
        if (!obj || !Read(obj+rt::CPlanet_id,id) || id==InvalidId || (id & rt::TPdxRef_index_mask)!=i ||
            (only!=InvalidId && id!=only) || !Read(obj+CPlanet::coordinate+CCelestialCoordinate::origin,system_id)) continue;
        const auto system=System(base,system_id);
        if (!system || !graph.Access(system_id,system).known) continue;
        bool surveyed{};
        if (!Call(base+sdk::fn::CCountry_HasAutoSurveyedSystem,surveyed,country,system) ||
            (!surveyed && !Call(base+sdk::fn::CCountry_HasSurveyedDepositHolder,surveyed,country,obj+0x20)) || !surveyed) continue;
        if (only==InvalidId && !assigned.contains(id) && colonization::PlanetPotential(base,id)==false) continue;
        const auto p=colonization::ReadPlanet(base,country_id,id);
        if (!p.readable || p.system_id!=system_id || (only==InvalidId && (p.established ||
            (p.owner_country_id!=InvalidId && !p.owned)))) continue;
        json row=context.BodyRow({id,0,obj,true});
        row["source_offset"]=i;
        row["localized_name"]=row.at("name");
        row["system_id"]=system_id;
        row["owner_country_id"]=Ref(p.owner_country_id);
        row["system_owner_country_id"]=Ref(graph.Access(system_id,system).owner);
        const auto dist=graph.from_owned.find(system_id);
        row["hyperlane_distance_to_owned"]=dist!=graph.from_owned.end()?json(dist->second):json(nullptr);
        row["hyperlane_reachable"]=dist!=graph.from_owned.end()?json(true):graph.owned_complete?json(false):json(nullptr);
        row["colonization_mission"]=assigned.contains(id)||p.colonizing?json(true):readable?json(false):json(nullptr);
        Features(base,obj,id,row);
        colonization::Describe(base,country_id,id,species,row);
        const auto size=row.dump().size();
        if (!rows.empty() && bytes+size>1024*1024) break;
        if (size>1400*1024) {
            row["species_options"]=nullptr;
            row["species_unavailable_reason"]="response_size_limit";
        }
        bytes+=size;
        rows.push_back(std::move(row));
    }
    return {{"country_id",country_id},{"options",std::move(rows)},{"offset",offset},
        {"next_offset",only==InvalidId && i<table.capacity?json(i):json(nullptr)},
        {"distance_unit","known_hyperlane_jumps"},{"reachability_basis","known_topology_only"},
        {"species_readable",species.has_value()}};
}
} // namespace ai_player::space

std::optional<ai_player::military::Overview> ai_player::military::Observe(Address base,Id country) {
    return space::ObserveMilitary(base,country);
}

