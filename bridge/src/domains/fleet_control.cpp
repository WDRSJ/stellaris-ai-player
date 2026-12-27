#include "domains/fleet_control.hpp"
#include "domains/fleet_native.hpp"
#include "domains/outpost.hpp"
#include "domains/special_native.hpp"
#include "domains/military.hpp"
#include "domains/special_entity.hpp"
#include "domains/space_station.hpp"
#include "domains/action_orders.hpp"
#include "domains/charge_readback.hpp"
#include <algorithm>
#ifdef M56_PRODUCTION
#include <array>
#include <atomic>
#include <mutex>
#include <intrin.h>
#include <MinHook.h>
#include "domains/fleet_automation.hpp"
#include "move_receipt.inc"
#endif

namespace ai_player::fleets {
#ifdef M56_PRODUCTION
#include "survey_observer.inc"
#endif
namespace {
using Id = std::uint32_t;
using Result = fleet_native::Result;
constexpr Id invalid = engine::InvalidId;

Json OptionalId(Id id) { return id == invalid ? Json(nullptr) : Json(id); }

std::optional<Id> Parse(const Json& params, const char* name) {
    auto it = params.find(name);
    if (it == params.end() || !it->is_number_integer() ||
        (!it->is_number_unsigned() && it->get<std::int64_t>() < 0) || it->get<std::uint64_t>() >= invalid) return {};
    return it->get<Id>();
}

Answer Failure(std::string status, std::string reason) {
    return {std::move(status), {{"reason", std::move(reason)}}};
}

bool AppendBlocked(const space::FleetSnapshot& f) {
    return f.order_count >= fleet_native::QueueLimit || std::ranges::any_of(f.orders, [](const auto& item) {
        return item.active && item.token == fleet_native::ReplacedOnAppend;
    });
}

bool NativeOutpostConflict(const space::FleetSnapshot& f, Id target) {
    return std::ranges::any_of(f.orders,[&](const auto& o){
        return o.outpost && (o.target_system_id==target || o.target_system_id==invalid);
    });
}

Json SpecialQuote(const Json& page, const std::string& type, Id toward,Id planet=invalid) {
    if (page.contains("options")) for (const auto& row:page.at("options")) {
        if (row.at("type")!=type || !row.contains("sites") || row.at("can_afford")!=true) continue;
        for (const auto& site:row.at("sites"))
            if (site.value("toward_system_id",invalid)==toward&&site.value("planet_id",invalid)==planet&&
                site.at("native_valid")==true&&site.value("currently_available",true)){
                auto selected=row;
                selected["sites"]=Json::array({site});
                return selected;
            }
    }
    return Json::object();
}

// AI workers may inspect bounded object references, never call gameplay
// routines. Unresolved or mixed fleets retain the native decision.
bool Transport(std::uintptr_t base,Id country,Id id,bool requireIdle) noexcept {
    using namespace sdk::ent;
    using engine::Read;
    using engine::Resolve;
    const auto f=Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,id);
    if (!f || !authority::OwnFleet(base,country,id) || military::IsMilitary(f)) return false;
    if (requireIdle) {
        Id n{};
        const auto empty=engine::Pointer(base+0x3358200);
        if (!empty || engine::Pointer(f+0x2C8)!=empty || !Read(f+0x2E4,n) || n ||
            military::InCombat(f)!=false) return false;
    }
    const auto list=engine::Pointer(f+CFleet::ships);
    Id count{};
    if (!list || !Read(f+CFleet::ships+12,count) || !count || count>256) return false;
    for (Id i=0;i<count;++i) {
        Id sid{},aid{},ref{};
        std::uint8_t alive{};
        if (!Read(list+i*4,sid)) return false;
        const auto ship=Resolve(base,sdk::db::CShip,sdk::rt::CShip_id,sid);
        if (!ship || !Read(ship+CShip::fleet,ref) || ref!=id || !Read(ship+CShip::army,aid)) return false;
        const auto army=Resolve(base,sdk::db::CArmy,sdk::rt::CArmy_id,aid);
        if (!army || !Read(army+CArmy::owner,ref) || ref!=country ||
            !Read(army+CArmy::ship,ref) || ref!=sid || !Read(army+CArmy::alive,alive) || alive!=1 ||
            !Read(army+CArmy::colony,ref) || ref!=invalid ||
            !Read(army+CArmy::ground_combat,ref) || ref!=invalid) return false;
    }
    Id after{};
    return engine::Pointer(f+CFleet::ships)==list && Read(f+CFleet::ships+12,after) &&
        after==count && Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,id)==f &&
        authority::OwnFleet(base,country,id);
}

template<class T>
void Keep(std::deque<T>& rows, T value) {
    if (rows.size() >= 128) rows.pop_front();
    rows.push_back(std::move(value));
}

// Only the matching native order's own positive work signals construction.
// An inactive append can stay behind an unrelated mission for years.
template<class E,class O>
bool ObserveWork(E& empire,O& order,const space::OrderSnapshot& item,const std::string& date) {
    if(!item.mega_type&&(item.jump||item.move)&&item.target_system_id==order.target)return true;
    if(item.target_system_id!=order.target)return false;
    if(order.build_outpost){
        if(!item.station||item.outpost||item.holder_kind||item.holder_id!=order.planet)return false;
        order.required=item.work_required;
    }else if(!item.mega_type||item.target_planet_id!=order.planet||
            engine::DefinitionKey(item.mega_type)!=order.mega)return false;
    if(!item.active||!item.progress)return true;
    // Ledger-only updates are drained separately from the events that wake
    // a Goal. Publish each actual native increment once, including during
    // passive tracking. Otherwise a receipt stays at day one's progress.
    const bool changed=*item.progress>0&&order.work!=item.progress;
    order.work=item.progress;
    if(changed){
        auto edge=order.Receipt();
        if(edge.contains("native_order_id")&&edge.at("native_order_id")==item.id){
            edge.update({{"event",order.build_outpost?"outpost_station_executing":"special_expansion_executing"},{"game_date",date},
                {"status","building"},{"lifecycle_phase","executing"},{"urgent",false}});
            auto old=std::ranges::find_if(empire.receipts,[&](const Json& prior){
                return prior.contains("event")&&prior.at("event")==edge.at("event")&&prior.contains("order_id")&&
                    prior.at("order_id")==edge.at("order_id")&&prior.contains("native_order_id")&&
                    prior.at("native_order_id")==item.id;
            });
            if(old!=empire.receipts.end())*old=std::move(edge);
            else Keep(empire.receipts,std::move(edge));
            ++empire.revision;
        }
    }
    return true;
}
}

bool InstallSurveyReadback(std::uintptr_t base) noexcept {
#ifdef M56_PRODUCTION
    using namespace survey_receipt;
    if(enabled.load())return image==base;
    constexpr auto call=FinishCallReturn-5;
    std::uint8_t opcode{};
    std::int32_t relative{};
    if(!base||engine::Pointer(base+0x25C6AA8+0x70)!=base+0xE02DE0||
        !engine::Read(base+call,opcode)||opcode!=0xE8||!engine::Read(base+call+1,relative)||
        relative!=static_cast<std::int32_t>(MarkSurveyed)-static_cast<std::int32_t>(FinishCallReturn)||
        engine::Pointer(base+MarkSurveyed)!=0x74894808245C8948ULL)return false;
    image=base;
    const auto address=reinterpret_cast<void*>(base+MarkSurveyed);
    if(MH_CreateHook(address,reinterpret_cast<void*>(&OnMarkSurveyed),reinterpret_cast<void**>(&mark))!=MH_OK)return false;
    if(MH_EnableHook(address)==MH_OK){enabled.store(true);return true;}
    MH_RemoveHook(address);
#endif
    return false;
}

void DisableSurveyReadback() noexcept {
#ifdef M56_PRODUCTION
    using namespace survey_receipt;
    if(enabled.exchange(false))MH_DisableHook(reinterpret_cast<void*>(image+MarkSurveyed));
#endif
}
void ResetSurveyReadback() {
#ifdef M56_PRODUCTION
    survey_receipt::Reset();
#endif
}

bool Control::Scope::Live() const noexcept {
    Ptr loading{};
    std::uint8_t multiplayer{};
    Id now{};
    return owner && state && idler && owner->Lifecycle() == lifecycle
        && engine::Pointer(base + sdk::glob::g_CurrentGameState) == state
        && engine::Pointer(base + sdk::glob::g_CurrentInGameIdler) == idler
        && engine::Read(base + sdk::glob::s_pLoadGameProgress, loading) && !loading
        && engine::Read(idler + sdk::rt::CGameIdler_is_multiplayer, multiplayer) && !multiplayer
        && engine::Read(state + sdk::rt::CGameState_date_hours, now) && now >= hours;
}

bool Control::ValidCountry(Id id, Ptr country) const noexcept {
    return id!=engine::InvalidId && country && scope_.Live() &&
        authority::Actor(scope_.base,id,country);
}

void Control::Sync(Ptr base, const PlayerManager& players) {
    const auto& session = players.CurrentSession();
    if (!session || session->multiplayer) {
        Invalidate();
        if(scope_.generation)ResetSurveyReadback();
        countries_.clear();
        scope_ = {};
        return;
    }
    if(players.Lifecycle()!=players.SampledLifecycle()) {
        Invalidate();
        scope_.owner=nullptr;
        return;
    }
    Scope next{base, engine::Pointer(base + sdk::glob::g_CurrentGameState),
        engine::Pointer(base + sdk::glob::g_CurrentInGameIdler), session->generation,
        players.SampledLifecycle(), &players};
    if (!engine::Read(next.state + sdk::rt::CGameState_date_hours, next.hours) || !next.Live()) {
        Invalidate();
        scope_.owner = nullptr;
        return;
    }
    const bool reset = next.generation != scope_.generation || next.state != scope_.state ||
        next.idler != scope_.idler || next.hours < scope_.hours;
    const bool released=next.lifecycle!=scope_.lifecycle;
    if (reset) {
        Invalidate();
        ResetSurveyReadback();
        countries_.clear();
    } else if(released) {
        Invalidate();
        for(auto& [_,empire]:countries_)ReleaseLocal(empire);
    }
    const bool refresh = !scope_.owner || released || scope_.hours != next.hours;
    scope_ = next;
    date_ = session->game_date;
    if (refresh && !countries_.empty()) Publish();
}

void Control::Invalidate() noexcept { protection_.store(nullptr); }

void Control::Publish() {
    auto locks = std::make_shared<Protection>();
    locks->scope = scope_;
    for (auto& [country, empire] : countries_) {
        if (empire.diplomacy) {
            locks->diplomacy[country]=empire.country;
            if (!empire.offers.empty()) locks->offers[country]=empire.offers;
        }
        if (empire.military) locks->military[country]=empire.country;
        if (empire.domains.recruitment) locks->recruitment[country]=empire.country;
        if (empire.domains.transport) locks->transport[country]=empire.country;
        if (empire.shipbuilding) locks->shipbuilding[country]=empire.country;
        if (empire.special) locks->special[country]=empire.country;
        if (empire.build_hold && empire.colony_allowed) locks->build[country] = empire.country;
        auto rule = [&](Id fleet, bool science, bool constructor, bool colonizer=false) {
            auto& signal = empire.evidence[fleet];
            if (!signal) signal = std::make_shared<Evidence>();
            return Protection::Rule{empire.country,science,constructor,colonizer,signal};
        };
        for (const auto& [fleet, track] : empire.fleets) {
            if (track.queue.empty()) continue;
            locks->ids[{country, fleet}] = empire.country;
            if (!track.civilian) continue;
            const auto task = rule(fleet,false,false);
            locks->civilian[{country,fleet}] = task;
            for (const auto ship : track.members) locks->ships[{country,ship}] = task;
        }
        for (const auto& [fleet, a] : empire.assignments) {
            if (!a.managed || !(a.colonizer ? empire.colony_allowed :
                a.constructor ? empire.outpost_allowed : empire.science_allowed)) continue;
            const auto assignment = rule(fleet,a.science && !a.constructor && !a.colonizer,a.constructor,a.colonizer);
            locks->civilian[{country,fleet}] = assignment;
            for (const auto ship : a.members) locks->ships[{country,ship}] = assignment;
        }
        std::erase_if(empire.evidence,[&](const auto& pair) {return !locks->civilian.contains({country,pair.first});});
    }
    if ((locks->ids.empty() && locks->civilian.empty() && locks->build.empty() && locks->special.empty() &&
        locks->military.empty() && locks->shipbuilding.empty() && locks->diplomacy.empty() &&
        locks->recruitment.empty() && locks->transport.empty()) || !scope_.Live()) Invalidate();
    else protection_.store(std::move(locks));
}

bool Control::Locked(Id country, Id fleet) const noexcept {
    const auto snapshot = protection_.load();
    if (!snapshot) return false;
    auto found = snapshot->ids.find({country, fleet});
    return found != snapshot->ids.end() && snapshot->scope.Live()
        && authority::Actor(snapshot->scope.base,country,found->second);
}

bool Control::Guard(Id country, Id object, fleet_native::AiAction action, bool record_block) const noexcept {
    using enum fleet_native::AiAction;
    const auto locks = protection_.load();
    if (!locks || !locks->scope.Live() || !authority::ComputerControlled(engine::Resolve(
        locks->scope.base,sdk::db::CCountry,sdk::rt::CCountry_id,country))) return false;
    if (action==Diplomacy || action==DiplomaticResponse) {
        const auto it=locks->diplomacy.find(country);
        Id humans{};
        if (it==locks->diplomacy.end() || !it->second ||
            engine::Resolve(locks->scope.base,sdk::db::CCountry,sdk::rt::CCountry_id,country)!=it->second ||
            !engine::Read(it->second+0x361C,humans) || humans) return false;
        if (action==Diplomacy) return object==invalid;
        const auto inbox=locks->offers.find(country);
        return inbox!=locks->offers.end() && inbox->second.contains(object);
    }
    if (action==BuildMilitary) {
        auto it=locks->shipbuilding.find(country);
        return object==invalid && it!=locks->shipbuilding.end() &&
            engine::Resolve(locks->scope.base,sdk::db::CCountry,sdk::rt::CCountry_id,country)==it->second;
    }
    if (action==TransportMove || action==RecruitArmy) {
        const auto& held=action==TransportMove ? locks->transport : locks->recruitment;
        const auto it=held.find(country);
        const auto base=locks->scope.base;
        if (it==held.end() || !authority::Actor(base,country,it->second)) return false;
        if (action==TransportMove) return Transport(base,country,object,true);
        const auto queue=engine::Resolve(base,sdk::db::CConstructionQueue,sdk::rt::CConstructionQueue_id,object);
        Id owner{};
        return queue && engine::Read(queue+sdk::ent::CConstructionQueue::owner,owner) && owner==country;
    }
    if (auto it=locks->military.find(country);it!=locks->military.end() &&
        (action==Military || action==DisbandFleet || action==DisbandShip || action==ReassignShip)) {
        const auto base=locks->scope.base;
        Id id=object,controller{},owner{};
        if (action==DisbandShip || action==ReassignShip) {
            const auto ship=engine::Resolve(base,sdk::db::CShip,sdk::rt::CShip_id,object);
            if (!ship || !engine::Read(ship+sdk::ent::CShip::fleet,id)) id=invalid;
        }
        const auto fleet=engine::Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,id);
        if (military::IsMilitary(fleet) && engine::Read(fleet+0x448,controller) && controller==country &&
            engine::Read(fleet+0x44C,owner) && owner==country &&
            engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country)==it->second) return true;
    }
    if (action==Military) return false;
    if (action == Special) {
        const auto it=locks->special.find(country);
        return object!=invalid && it!=locks->special.end() &&
            engine::Resolve(locks->scope.base,sdk::db::CCountry,sdk::rt::CCountry_id,country)==it->second;
    }
    if (action == BuildColonizer) {
        auto it = locks->build.find(country);
        return object == invalid && it != locks->build.end() &&
            engine::Resolve(locks->scope.base, sdk::db::CCountry, sdk::rt::CCountry_id, country) == it->second;
    }
    const Protection::Rule* match{};
    if (action == DisbandShip || action == ReassignShip) {
        auto it = locks->ships.find({country, object});
        if (it != locks->ships.end()) match = &it->second;
    } else {
        const auto it = locks->civilian.find({country, object});
        if (it == locks->civilian.end()) return false;
        const auto& rule = it->second;
        // A generic constructor move may serve a mine or a research station.
        // Only suppress the verified class-10 command outside a task lock.
        if (action == DisbandFleet || (action == Colonize && rule.colonizer) || (action == Outpost && rule.constructor) ||
            ((action == Move || action == Survey) && rule.science)) match = &rule;
    }
    if (!match || engine::Resolve(locks->scope.base, sdk::db::CCountry, sdk::rt::CCountry_id, country) != match->owner)
        return false;
    if (record_block && (action == DisbandShip || action == DisbandFleet || action == ReassignShip))
        match->evidence->seen.fetch_or(action == DisbandShip ? 1u : action == DisbandFleet ? 2u : 4u);
    return true;
}

bool Control::RefreshManaged(Id country, Empire& e) {
    if (!e.expansion && !e.exploration && !e.colonization_hold && e.assignments.empty()) return false;
    const auto registry = space::CivilianRegistry(scope_.base, country);
    if (!registry) return false;
    bool changed{};
    std::map<Id, bool> seen;
    for (const auto& f : *registry) {
        if (!f.readable || !f.controlled || !f.owned || f.country != e.country) continue;
        if (auto mark=e.consumed.find(f.fleet_id);mark!=e.consumed.end()) {
            const bool other_task=std::ranges::any_of(f.orders,[&](const auto& o) {
                return o.active && (!o.colonize || o.target_planet_id!=mark->second.planet);
            });
            if (mark->second.ship==f.ship_id && !other_task && scope_.hours-mark->second.hours<=48) continue;
            e.consumed.erase(mark);
        }
        const bool domain = f.colonizer ? e.colonization_hold : f.constructor ? e.expansion : (f.science && e.exploration);
        const auto previous = e.assignments.find(f.fleet_id);
        const bool choice = previous != e.assignments.end() && previous->second.explicit_choice;
        if (!domain && !choice) continue;
        seen.emplace(f.fleet_id, true);
        const bool managed = choice ? previous->second.managed : domain;
        auto& a = e.assignments[f.fleet_id];
        if (a.members != f.member_ids || a.ship != f.ship_id || a.managed != managed ||
            a.colonizer != f.colonizer || a.constructor != f.constructor || a.science != f.science) {
            a = {f.ship_id, f.science, f.constructor, managed, choice, f.colonizer, f.member_ids};
            changed = true;
        }
    }
    for (auto it = e.assignments.begin(); it != e.assignments.end();) {
        auto& a = it->second;
        if (seen.contains(it->first)) { ++it; continue; }
        if (a.explicit_choice || (a.colonizer ? e.colonization_hold : a.constructor ? e.expansion : e.exploration)) {
            const auto f = space::ReadFleet(scope_.base, country, it->first, a.ship);
            // Empty or incomplete registries are not proof of removal.
            if (!f.readable || (f.owned && f.controlled)) { ++it; continue; }
            if (a.managed && !e.fleets.contains(it->first)) {
                Keep(e.events, Json{{"event","fleet_control_lost"}, {"urgent",true},
                    {"country_id",country}, {"fleet_id",it->first}, {"ship_id",OptionalId(a.ship)},
                    {"game_date",date_}, {"identity_evidence",f.identity_evidence}, {"cause","unknown"}});
            }
        }
        it = e.assignments.erase(it);
        changed = true;
    }
    if (changed) ++e.revision;
    return changed;
}

bool Control::Domains(Id country, bool exploration, bool expansion, bool reset, bool release, bool colonize, bool build, bool release_colonization, bool special, bool military_hold, bool shipbuilding, bool diplomacy, AdditionalDomains domains) {
    const auto owner = engine::Resolve(scope_.base, sdk::db::CCountry, sdk::rt::CCountry_id, country);
    if (!ValidCountry(country, owner) || ((exploration || expansion || colonize || special || military_hold || shipbuilding || diplomacy || domains.transport || domains.recruitment) && !fleet_native::Available()) ||
        (colonize && !fleet_native::ColonizationAvailable()) || (build && !fleet_native::ColonyBuildGuardAvailable())) return false;
    auto& e = countries_[country];
    if (e.country && e.country != owner) return false;
    e.country = owner;
    if (reset) e.assignments.clear();
    if (release_colonization) std::erase_if(e.assignments,[](const auto& pair){return pair.second.colonizer;});
    if (colonize || build) e.colony_allowed=true;
    if (expansion) e.outpost_allowed=true;
    if (exploration) e.science_allowed=true;
    e.last_rules_check=invalid;
    if (!special && e.special && !release) {
        for (auto& [id, track]:e.fleets) {
            for (auto it=track.queue.begin();it!=track.queue.end();) {
                if (it->mega.empty()||it->build_outpost) {++it;continue;}
                if (DetachSpecial(e,*it)) {it=track.queue.erase(it);continue;}
                it->status="cancelled";
                it->reason="released_to_native";
                it->metrics.Finish(it->status);
                Keep(e.terminal,it->Receipt());
                it=track.queue.erase(it);
            }
        }
        std::erase_if(e.fleets,[](const auto& p){return p.second.queue.empty();});
    }
    if (e.military && !military_hold && !release) {
        for (auto& [id,t]:e.fleets) if (!t.civilian && military::IsMilitary(
                engine::Resolve(scope_.base,sdk::db::CFleet,sdk::rt::CFleet_id,id)))
            while (!t.queue.empty()) {
                if (DetachTransit(e,t.queue.front())) t.queue.pop_front();
                else Finish(e,t,"cancelled","released_to_native");
            }
        std::erase_if(e.fleets,[](const auto& p){return p.second.queue.empty();});
    }
    if (e.domains.transport && !domains.transport && !release) {
        for (auto& [id,t]:e.fleets) if (!t.civilian && Transport(scope_.base,country,id,false))
            while (!t.queue.empty()) {
                if (DetachTransit(e,t.queue.front())) t.queue.pop_front();
                else Finish(e,t,"cancelled","released_to_native");
            }
        std::erase_if(e.fleets,[](const auto& p){return p.second.queue.empty();});
    }
    e.domains=domains;
    e.military=military_hold;
    e.diplomacy=diplomacy;
    if (!diplomacy) e.offers.clear();
    e.shipbuilding=shipbuilding;
    e.special=special;
    if (release || release_colonization) {
        // Keep a passive planet watch even if release precedes the first landing frame.
        for (auto& [id, track] : e.fleets) {
            if (!release && !std::ranges::any_of(track.queue, [](const auto& o){ return o.colonize; })) continue;
            while (!track.queue.empty()) {
                auto& o = track.queue.front();
                if (DetachSpecial(e,o) || DetachTransit(e,o)) track.queue.pop_front();
                else if (!o.colonize || o.deferred) Finish(e, track, "cancelled", "released_to_native");
                else {
                    o.read_only = true;
                    e.planets[o.planet].queue.push_back(std::move(o));
                    track.queue.pop_front();
                }
            }
        }
        std::erase_if(e.fleets, [](const auto& p){return p.second.queue.empty();});
    }
    e.colonization_hold = colonize;
    e.build_hold = build;
    e.exploration = exploration;
    e.expansion = expansion;
    std::erase_if(e.assignments, [&](const auto& pair) {
        const auto& a = pair.second;
        return !a.explicit_choice && !(a.colonizer ? colonize : a.constructor ? expansion : exploration);
    });
    RefreshManaged(country, e);
    ++e.revision;
    Publish();
    return true;
}

Answer Control::Manage(Id country, const Json& params) {
    const auto fleet = Parse(params, "fleet_id");
    if (!fleet || params.size() != 2 || !params.contains("dsh_managed") || !params.at("dsh_managed").is_boolean())
        return Failure("invalid_request","expected_fleet_and_boolean");
    if (!fleet_native::Available()) return Failure("unavailable_action","fleet_guard_unavailable");
    const auto f = space::ReadFleet(scope_.base, country, *fleet);
    if (!ValidCountry(country,f.country) || !f.readable || !f.controlled || !f.owned || f.fleet_id != *fleet ||
        (!f.constructor && !f.science && !f.colonizer)) return Failure("invalid_target","not_controlled_civilian_fleet");
    const bool enabled = params.at("dsh_managed").get<bool>();
    if (enabled && f.colonizer && (!fleet_native::ColonizationAvailable() ||
        !colonization::EmpireRules(scope_.base,country).colonization.value_or(false)))
        return Failure("unavailable_action","colonization_inapplicable_or_unknown");
    auto& e = countries_[country];
    if (e.country && e.country != f.country) return Failure("session_changed","country_changed");
    e.country = f.country;
    if (!enabled && !(f.colonizer ? e.colonization_hold : f.constructor ? e.expansion : e.exploration)) e.assignments.erase(*fleet);
    else e.assignments[*fleet] = {f.ship_id, f.science, f.constructor, enabled, true, f.colonizer, f.member_ids};
    ++e.revision;
    Publish();
    return {"ok", {{"fleet_id",*fleet},{"dsh_managed",enabled},{"dsh_locked",Locked(country,*fleet)}}};
}

void Control::PendingOffers(Id country,std::set<Id> serials) {
    bool changed=false;
    for (auto& [id,e]:countries_) {
        if (!e.diplomacy || id!=country) {
            changed|=!e.offers.empty();
            e.offers.clear();
        } else if (e.offers!=serials) {
            changed=true;
            e.offers=std::move(serials);
        }
    }
    if (changed) Publish();
}

Json Control::Policy(Id country) const {
    const auto it = countries_.find(country);
    const auto* e = it == countries_.end() || !ValidCountry(country,it->second.country) ? nullptr : &it->second;
    Json items = Json::array();
    if (e) for (const auto& [id,a] : e->assignments)
        items.push_back({{"fleet_id",id},{"ship_id",OptionalId(a.ship)},{"dsh_managed",a.managed},
            {"role",a.colonizer?"colonizer":a.constructor?"constructor":"science"},{"explicit",a.explicit_choice}});
    return {{"diplomacy",e && e->diplomacy},{"military",e && e->military},{"ship_construction",e && e->shipbuilding},{"special_expansion_hold",e && e->special},{"expansion_hold", e && e->expansion}, {"exploration_hold", e && e->exploration},
        {"colonization_hold",e && e->colonization_hold}, {"colonizer_build_hold",e && e->build_hold},
        {"army_recruitment",e && e->domains.recruitment},{"army_transport",e && e->domains.transport},
        {"army_combat",e && e->domains.combat},{"event_resolution",e && e->domains.events},
        {"fleet_assignments",std::move(items)}, {"active_fleet_count",e ? e->fleets.size() : 0},
        {"passive_planet_watch_count",e ? e->planets.size() : 0},
        {"passive_fleet_watch_count",e ? e->passive_fleet.size() : 0},
        {"passive_special_watch_count",e ? e->passive_special.size() : 0},
        {"passive_ship_build_count",e ? e->builds.size() : 0}};
}

bool Control::DetachSpecial(Empire& e, Order& o) {
    if (o.mega.empty() || o.deferred) return false;
    o.read_only=true;
    e.passive_special[o.id].queue.push_back(std::move(o));
    return true;
}

// A handback removes control immediately. Only sample native work already
// accepted. This map is never used for guards, dispatch or deferred batches.
bool Control::DetachTransit(Empire& e,Order& o) {
    if (o.colonize || !o.mega.empty() || o.deferred || !o.confirmed || o.native_ids.empty()) return false;
    o.read_only=true;
    o.stationary.reset();
    o.stalled=false;
    e.passive_fleet[o.id].queue.push_back(std::move(o));
    return true;
}
void Control::Order::SurveyBaseline(const space::SystemSnapshot& system) {
    baseline=system.surveyed_holders;
    baseline_total=system.total_holders;
    surveyed_holders=*baseline;total_holders=*baseline_total;
    surveyed_planets=system.surveyed_planets;total_planets=system.total_planets;
    survey_targets.clear();
    if(planet==invalid)survey_targets.insert(system.unsurveyed_holders.begin(),system.unsurveyed_holders.end());
    else survey_targets.emplace(0u,planet);
}
void Control::ReadSurveyWrites(const Empire&,Order& order) const {
#ifdef M56_PRODUCTION
    if(order.confirmed&&order.survey_watch)
        survey_receipt::Read(order.survey_watch,&order.surveyed_by_order,&order.scan_id);
#endif
}

bool Control::SurveyCompletedByOrder(const Order& order) {
    return order.objective_achieved&&!order.survey_targets.empty()&&
        (order.planet!=invalid||order.baseline_total==order.total_holders)&&order.surveyed_by_order==order.survey_targets;
}

void Control::ObserveTransit(Empire& e) {
    for(auto it=e.passive_fleet.begin();it!=e.passive_fleet.end();){
        auto& t=it->second;
        auto& o=t.queue.front();
        if (o.sampled_at/24==scope_.hours/24){++it;continue;}
        o.sampled_at=scope_.hours;
#ifdef M56_PRODUCTION
        if(o.move_watch){
            const auto outcome=fleet_move::Describe(o.move_watch);
            if(outcome.is_object()){
                if(outcome.at("arrival_confirmed")==true)Finish(e,t,"completed");
                else Finish(e,t,"interrupted",outcome.value("move_finish_kind","move_ended"));
                it=e.passive_fleet.erase(it);continue;
            }
        }
#endif
        if(o.survey)ReadSurveyWrites(e,o);
        if(o.build_outpost&&FinishStation(e,t)){it=e.passive_fleet.erase(it);continue;}
        if(o.survey||o.build_outpost){
            const auto sys=space::ReadSystem(scope_.base,o.country,o.target);
            if(!sys.readable||!sys.known||sys.country!=e.country||sys.system_id!=o.target){++it;continue;}
            if(o.build_outpost && OutpostDone(e,t,sys)){it=e.passive_fleet.erase(it);continue;}
            if(o.survey){
                if(!sys.survey_readable){++it;continue;}
                o.surveyed_holders=sys.surveyed_holders;o.total_holders=sys.total_holders;
                o.surveyed_planets=sys.surveyed_planets;o.total_planets=sys.total_planets;
                o.objective_achieved=sys.SurveyGoal(o.planet);
            }
        }
        const auto f=space::ReadFleet(scope_.base,o.country,o.fleet,(o.survey||o.build_outpost)?o.ship:invalid);
        if(!f.readable||!f.orders_readable||f.country!=e.country||f.fleet_id!=o.fleet||
            !f.owned||!f.controlled||((o.survey||o.build_outpost)&&f.ship_id!=o.ship)){
            if(o.survey&&SurveyCompletedByOrder(o))Finish(e,t,"completed");
            else Finish(e,t,"outcome_unknown",o.objective_achieved?"survey_objective_reached_order_completion_unattributed":
                "released_fleet_no_longer_observable");
            it=e.passive_fleet.erase(it);continue;
        }
        bool present=false, active=false, conflict=false;
        for(const auto& item:f.orders)if(o.Has(item.id)){
            if(item.target_system_id!=invalid&&item.target_system_id!=o.target)conflict=true;
            else {
                present=true;active|=item.active;
                if(o.survey&&!item.jump&&!o.OwnsScan(item))conflict=true;
                if(o.survey&&item.active&&o.OwnsScan(item)&&item.progress.value_or(0)>0)o.scan_work_observed=true;
            }
        }
        o.travelling=f.spatial_readable&&(f.in_ftl||f.is_moving);
        if(f.spatial_readable&&!f.in_ftl&&f.system_id==o.target){
            o.seen_at_target=true;
            if(!o.survey&&!o.build_outpost&&!conflict&&!present){
                Finish(e,t,"outcome_unknown","fleet_at_target_without_original_finish");
                it=e.passive_fleet.erase(it);continue;
            }
        }
        if(!present&&!conflict&&o.survey&&SurveyCompletedByOrder(o)){
            Finish(e,t,"completed");
            it=e.passive_fleet.erase(it);continue;
        }
        if(conflict||(!present&&f.spatial_readable&&!f.in_ftl)){
            Finish(e,t,"outcome_unknown",conflict?"released_order_target_changed":
                o.objective_achieved?"survey_objective_reached_order_completion_unattributed":"released_order_ended_without_objective_proof");
            it=e.passive_fleet.erase(it);continue;
        }
        o.status=!present?"awaiting_spatial_readback":active?"in_progress":"queued";
        ++it;
    }
}

void Control::ObserveSpecial(Empire& e) {
    for (auto it=e.passive_special.begin();it!=e.passive_special.end();) {
        auto& track=it->second;
        auto& o=track.queue.front();
        if(o.build_outpost&&FinishStation(e,track)){it=e.passive_special.erase(it);continue;}
        // The hook belongs to this order. Completing a similar structure,
        // changing owners or simply dropping a queue entry proves nothing.
        if (!special_receipt::HasTerminalEvidence(o.special_receipt)) {
            if(o.confirmed&&o.sampled_at/24!=scope_.hours/24){
                o.sampled_at=scope_.hours;
                const auto f=space::ReadFleet(scope_.base,o.country,o.fleet,o.ship);
                if(f.readable&&f.country==e.country&&f.owned&&f.controlled&&f.orders_readable&&
                   f.fleet_id==o.fleet&&f.ship_id==o.ship){
                    o.travelling=false;
                    o.status="awaiting_spatial_readback";
                    for(const auto& item:f.orders)if(o.Has(item.id)&&ObserveWork(e,o,item,date_)){
                        o.travelling=item.active&&f.spatial_readable&&(f.in_ftl||f.is_moving);
                        o.status=!item.active?"queued":o.work.value_or(0)>0?"building":
                            o.travelling?"in_transit":"native_accepted";
                        break;
                    }
                }
            }
            ++it;continue;
        }
        special_receipt::RefreshStation(o.special_receipt);
        const auto proof=special_receipt::Describe(o.special_receipt);
        if (!o.confirmed || !proof.contains("native_order_id") ||
            !o.Has(proof.at("native_order_id").get<Id>()) ||
            (!o.SpecialCompleted(proof) && !proof.contains("refund_step"))) {
            ++it;
            continue;
        }
        const auto f=space::ReadFleet(scope_.base,o.country,o.fleet,o.ship);
        if (!f.readable || f.country!=e.country || !f.owned || !f.controlled ||
            f.fleet_id!=o.fleet || f.ship_id!=o.ship || !f.orders_readable ||
            std::ranges::any_of(f.orders,[&](const auto& item){return o.Has(item.id);})) {
            ++it;
            continue;
        }
        if (o.SpecialCompleted(proof)) {
            o.entity=proof.at("owned_entity_id").get<Id>();
            Finish(e,track,"completed");
        } else Finish(e,track,"interrupted",proof.at("refund_confirmed")==true?
            "native_cancelled_refunded":proof.value("refund_status","")=="no_stockpile_credit"?
            "native_cancelled_no_stockpile_credit":"native_cancelled_refund_unverified");
        it=e.passive_special.erase(it);
    }
}

void Control::ReleaseLocal(Empire& e) {
    // This is also used when the country registry cannot be resolved. Read
    // nothing from the engine here and never reinstate old guards on recovery.
    e.expansion=e.exploration=e.special=e.colonization_hold=e.build_hold=false;
    e.military=e.shipbuilding=e.diplomacy=false;
    e.domains={};
    e.assignments.clear();
    e.offers.clear();
    e.evidence.clear();
    for (auto& [_,track] : e.fleets) {
        while (!track.queue.empty()) {
            auto& o=track.queue.front();
            if (DetachSpecial(e,o) || DetachTransit(e,o)) track.queue.pop_front();
            else if (!o.colonize || o.deferred) Finish(e,track,o.date.empty()?"cancelled":"outcome_unknown","released_to_native");
            else {
                o.read_only=true;
                e.planets[o.planet].queue.push_back(std::move(o));
                track.queue.pop_front();
            }
        }
    }
    e.fleets.clear();
    for (auto& [_,watch]:e.planets)
        for (auto& o:watch.queue) o.empty_since.reset();
    ++e.revision;
}

void Control::Clear(Id country) {
    // Unbinding must not erase the same-session payment/landing ledger. Drop
    // every guard, keep pending launches and passive planet watches. Only a
    // verified session change retires unresolved receipts.
    if (!countries_.contains(country)) return;
    Invalidate();
    ReleaseLocal(countries_.at(country));
    Publish();
}

bool Control::Order::SpecialCompleted(const Json& proof) const {
    if(build_outpost&&(!proof.value("native_station_link_confirmed",false)||
       !proof.value("native_station_holder_verified",false)||
       !proof.value("native_station_create_returned",false)||proof.value("station_ship_id",invalid)==invalid||
       proof.value("station_fleet_id",invalid)==invalid||proof.value("owner_country_id",invalid)!=country))return false;
    return (!mega.empty()||build_outpost) && confirmed && proof.contains("native_order_id") &&
        Has(proof.at("native_order_id").get<Id>()) && proof.value("completion_confirmed",false) &&
        proof.value("builder_attribution_confirmed",false) &&
        (proof.value("charge_confirmed",false)||proof.value("zero_cost_confirmed",false)) &&
        proof.contains("owned_entity_id") && proof.at("owned_entity_id")!=invalid &&
        proof.contains("native_cost_raw") && proof.at("native_cost_raw").is_object() &&
        proof.contains("debit_raw") && proof.at("native_cost_raw")==proof.at("debit_raw") &&
        quote.contains("cost_raw") && quote.at("cost_raw").is_object() &&
        (proof.at("native_cost_raw")==quote.at("cost_raw") ||
         (build_outpost&&proof.value("entity_kind","")==(mega.empty()?"starbase":"orbital_station_fleet"))) &&
        !proof.contains("refund_step");
}

bool Control::Order::Has(Id native) const {
    return native != invalid && std::ranges::find(native_ids, native) != native_ids.end();
}

Json Control::Order::Receipt() const {
    Json row{{"order_id", id}, {"country_id", country}, {"fleet_id", fleet}, {"ship_id", OptionalId(ship)},
        {"target_system_id", target}, {"action", Action()}, {"status", status},
        {"reason", reason.empty() ? Json(nullptr) : Json(reason)}, {"accepted_date", accepted},
        {"submitted_date", date.empty() ? Json(nullptr) : Json(date)}, {"pending_append", deferred},
        {"execution_track", "main_thread"}, {"native_order_ids", native_ids}, {"native_confirmed", confirmed},
        {"append_queue", append}, {"replace_current", replace}};
    if(survey||(!build_outpost&&!colonize&&mega.empty()))row["preceding_order_ids"]=preceding_ids;
    if(!survey&&!build_outpost&&!colonize&&mega.empty()){
        point.describe(row);
        if(confirmed&&native_ids.size()==1){
            row["native_order_id"]=native_ids.front();
            row["retargeted_in_place"]=replace&&retargetable_move==native_ids.front();
            if(append)row["queue_prefix_preserved"]=true;
        }
        row["arrival_confirmed"]=false;
#ifdef M56_PRODUCTION
        row["move_observer_bound"]=bool(move_watch);
        if(auto observation=fleet_move::Describe(move_watch);observation.is_object()){
            row.update(observation);
            if(row.at("arrival_confirmed")==true)row["completion_basis"]="native_system_point_finish_at_destination";
        }
#endif
        if(seen_at_target)row["target_system_seen"]=true;
    }
    const bool terminal=status=="completed" || status=="interrupted" || status=="cancelled";
    const bool unknown=status=="outcome_unknown" || (!confirmed && !deferred && !terminal);
    row["lifecycle_phase"]=terminal ? status : deferred ? "pending_submit" : unknown ? "outcome_unknown" :
        stalled ? "stalled" : status=="blocked" ? "blocked" :
        (survey || build_outpost || !mega.empty()) && status=="queued" ? "native_accepted" : travelling ? "in_transit" :
        status=="awaiting_spatial_readback" ? "outcome_unknown" : !confirmed ? "submitted" :
        (survey || build_outpost || !mega.empty()) && !work.value_or(0) ? "native_accepted" :
        status=="submitted" || status=="queued" ? "native_accepted" : "executing";
    row["do_not_retry"]=!terminal;
    if (read_only && !colonize && mega.empty()) {
        row["read_only"]=true;
        row["passive_after_release"]=true;
        row["native_cancellation_confirmed"]=false;
        if(status=="completed"&&!row.contains("completion_basis")) row["completion_basis"]=survey?"country_surveyed_all_holders":
            build_outpost?"owned_completed_starbase":"fleet_at_target";
    }
    if (reason=="released_to_native") {
        row["tracking_released"]=true;
        row["native_cancellation_confirmed"]=false;
        row["do_not_retry"]=!date.empty();
        if (!date.empty()) row["lifecycle_phase"]="outcome_unknown";
    }
    if (stationary) row["observed_stationary_days"]=(sampled_at-stationary_since)/24;
    if (reason=="native_order_ended_ship_intact") {
        row["dedup_released"]=true;
        row["explicit_resubmission_required"]=true;
        row["completion_basis"]="empty_native_queue_intact_ship_no_colony";
    }
    if (colonize) {
        row["original_fleet_id"]=fleet;
        row["original_ship_id"]=ship;
        row["planet_id"]=planet;
        row["colony_id"]=OptionalId(colony);
        row["construction_target_id"]=OptionalId(construction_target);
        row["species_id"]=OptionalId(landed ? actual_species : species);
        row["loaded_species_id"]=OptionalId(species);
        row["colonization_progress"]=progress ? Json(*progress) : Json(nullptr);
        row["tracking_anchor"]=landed || read_only ? "planet" : "fleet";
        row["read_only"]=read_only;
        row["landing_order_id"]=OptionalId(landing_order);
        row["landing_work_observed"]=landing_work;
        row["planet_colonizing_observed"]=colonizing_observed;
        row["landing_identity_conflict"]=landing_identity_conflict;
        row["landing_species_observed"]=landing_species_observed;
        const auto proof=colonization::landing::Read(landing_watch);
        const bool direct=proof&&!landing_identity_conflict&&Has(proof->order)&&proof->ship==ship&&
            proof->species==species&&proof->planet==planet&&(colony==invalid||proof->colony==colony);
        row["landing_observer_bound"]=bool(landing_watch);
        row["landing_correlation"]=landing_work&&landing_species_observed&&!landing_identity_conflict;
        row["native_landing_confirmed"]=row["ship_contribution_confirmed"]=direct;
        row["ship_consumption_confirmed"]=nullptr;
        if(direct)row.update(colonization::landing::Describe(landing_watch));
        if (observed_other_colony!=invalid) row["observed_other_colony_id"]=observed_other_colony;
        if (objective_achieved) {
            row["completion_basis"]="owned_established_colony_m3_ready";
            row["strategic_goal_achieved"]=true;
            row["order_completion_confirmed"]=status=="completed"?Json(true):Json(nullptr);
            row["owner_country_id"]=country;
        }
    }
    if (reason == "fleet_control_lost") {
        row["cause"] = "unknown";
        row["identity_evidence"] = identity_evidence.empty() ? "unknown" : identity_evidence;
    }
    if (!mega.empty()) {
        if(build_outpost){
            row["action"]="build_orbital_station";
            row["work_required"]=required?Json(*required/100000.0):Json(nullptr);
            row["charge_pending"]=confirmed;
        }
        row["preceding_order_ids"]=preceding_ids;
        row["construction_started"]=work?Json(*work>0):Json(nullptr);
        if(quote.contains("work_required"))row["work_required"]=quote.at("work_required");
        if (read_only) {
            row["read_only"]=true;
            row["management_released"]=true;
            row["tracking_anchor"]="native_special_receipt";
        }
        row["type"]=mega;
        if(planet!=invalid)row["planet_id"]=planet;
        else row["toward_system_id"]=toward;
        row["quote"]=quote;
        for (const char* key:{"cost_scope","cost_raw","cost_complete","charge_window",
                             "stockpile_delta_raw","charge_matches_quote","requested_cost_raw"})
            if (quote.contains(key)) row[key]=quote.at(key);
        row["work_done"]=work?Json(*work/100000.0):Json(nullptr);
        const auto evidence=special_receipt::Describe(special_receipt);
        if (evidence.contains("native_order_id") && Has(evidence.at("native_order_id").get<Id>())) {
            row.update(evidence);
            if(status=="cancelled"&&evidence.contains("refund_step"))row["cancellation_confirmed"]=true;
            if(evidence.contains("native_finish_step")){
                row["construction_started"]=true;
                if(evidence.contains("work_raw"))row["work_done"]=std::stoll(evidence.at("work_raw").get_ref<const std::string&>())/100000.0;
            }
            row["completion_confirmed"]=status=="completed" && SpecialCompleted(evidence);
            if (row.contains("native_cost_raw") && row.at("native_cost_raw").is_object() &&
                row.contains("cost_raw") && row.at("cost_raw").is_object())
                row["charge_matches_quote"]=row.at("charge_confirmed")==true||row.value("zero_cost_confirmed",false) ?
                    Json(row.at("native_cost_raw")==row.at("cost_raw")):Json(nullptr);
        } else {
            row["builder_attribution_confirmed"]=false;
            row["charge_confirmed"]=false;
            row["completion_confirmed"]=false;
            row["receipt_status"]="native_order_unverified";
        }
        if (status=="completed") {
            row[build_outpost?"station_fleet_id":mega=="waystation_megastructure"?"starbase_id":"megastructure_id"]=entity;
            if(build_outpost&&row.contains("required_work_raw"))
                row["work_required"]=std::stoll(row.at("required_work_raw").get_ref<const std::string&>())/100000.0;
            row["completion_basis"]="native_builder_order_finish_and_owned_entity";
            row["owner_country_id"]=country;
        }
    }
    if (build_outpost&&mega.empty()) {
        row.update(quote);
        row["preceding_order_ids"]=preceding_ids;
#ifdef M56_PRODUCTION
        auto proof=special_receipt::Describe(special_receipt);
        const bool bound=proof.contains("native_order_id")&&Has(proof.at("native_order_id").get<Id>())&&
            proof.value("station_class",0u)==action_orders::OutpostClass&&proof.value("type","")=="outpost"&&
            proof.value("builder_fleet_id",invalid)==fleet&&proof.value("builder_ship_id",invalid)==ship&&
            proof.value("target_system_id",invalid)==target;
        row["builder_observer_bound"]=bound;
        row["charge_pending"]=confirmed;
        if(bound){
            row.update(proof);
            if(proof.contains("refund_step")&&status=="cancelled")row["cancellation_confirmed"]=true;
            if(proof.contains("native_cost_raw")&&quote.contains("cost_raw")&&
               (proof.value("charge_confirmed",false)||proof.value("zero_cost_confirmed",false)))
                row["charge_matches_quote"]=proof.at("native_cost_raw")==quote.at("cost_raw");
            if(proof.contains("debit_raw"))row["stockpile_delta_raw"]=proof.at("debit_raw");
        }
        const bool completed=bound&&status=="completed"&&SpecialCompleted(proof)&&
            starbase!=invalid&&proof.value("starbase_id",invalid)==starbase;
        row["completion_confirmed"]=row["order_completion_confirmed"]=completed;
        row["builder_attribution_confirmed"]=bound&&proof.value("builder_attribution_confirmed",false);
        row["strategic_goal_achieved"]=starbase!=invalid;
        if(completed)row["completion_basis"]="native_builder_order_finish_and_owned_starbase";
#endif
        row["starbase_id"] = OptionalId(starbase);
        row["work_done"] = work ? Json(*work / 100000.0) : Json(nullptr);
        row["work_required"] = required ? Json(*required / 100000.0) : Json(nullptr);
        row["construction_progress"] = work && required && *required > 0 ? Json(double(*work) / *required) : Json(nullptr);
        if (status == "completed") {
            if(!row.contains("completion_basis"))row["completion_basis"] = "finished_starbase_and_system_ownership";
            row["owner_country_id"] = country;
        }
    }
    if (survey && status!="completed") {
        row["surveyed_holders"]=total_holders ? Json(surveyed_holders) : Json(nullptr);
        row["total_holders"]=total_holders ? Json(total_holders) : Json(nullptr);
        row["active_scan_work"]=work ? Json(*work/100000.0) : Json(nullptr);
        row["active_scan_required"]=required ? Json(*required/100000.0) : Json(nullptr);
        row["active_scan_order_id"]=OptionalId(active_scan);
        row["holder_kind"]=OptionalId(holder_kind);
        row["holder_id"]=OptionalId(holder_id);
        row["scan_orbit_ready"]=scan_orbit_ready ? Json(*scan_orbit_ready) : Json(nullptr);
    }
    if(survey){
#ifdef M56_PRODUCTION
        if(auto proof=survey_receipt::Read(survey_watch);proof.is_object())row.update(proof);
#endif
        row["survey_scope"]=planet==invalid?"system":"planet";
        if(planet!=invalid)row["planet_id"]=planet;
        row["survey_target_count"]=survey_targets.size();
        row["survey_native_holder_count"]=surveyed_by_order.size();
        row["survey_observer_bound"]=bool(survey_watch);
        row["scan_work_observed"]=scan_work_observed;
        row["ship_contribution_confirmed"]=!surveyed_by_order.empty();
        row["confirmed_scan_order_id"]=OptionalId(scan_id);
        row["ship_seen_at_target"]=seen_at_target;
        row["strategic_goal_achieved"]=objective_achieved;
        row["order_completion_confirmed"]=false;
    }
    if (survey && objective_achieved) {
        const bool witnessed=SurveyCompletedByOrder(*this)&&status=="completed";
        row["completion_basis"]=witnessed?"native_scan_commits_and_country_surveyed":
            (planet==invalid?"country_system_surveyed":"country_planet_surveyed");
        row["order_completion_confirmed"]=witnessed;
        row["surveyed_planets"] = surveyed_planets;
        row["total_planets"] = total_planets;
        row["surveyed_holders"] = surveyed_holders;
        row["total_holders"] = total_holders;
    }
    return row;
}

const Control::Order* Control::Current(const space::FleetSnapshot& f, const Track& track) {
    // Promotion can occur between samples. A pending predecessor may still need
    // its final survey readback when the next native ID is already active.
    for (const auto& native : f.orders) {
        if (!native.active) continue;
        for (const auto& order : track.queue)
            if (order.Has(native.id) && (native.target_system_id == invalid || native.target_system_id == order.target))
                return &order;
        return nullptr;
    }
    return !track.queue.empty() && (!f.orders_readable || !f.order_count) ? &track.queue.front() : nullptr;
}

Json Control::Summary(const space::FleetSnapshot& f, const Order* active) {
    Id planet=active?active->planet:invalid;
    if (!active) for (const auto& item : f.orders) if (item.active) planet=item.target_planet_id;
    return {{"target_planet_id",OptionalId(planet)},{"current_activity", active ? active->Action() : f.current_activity},
        {"target_system_id", active ? Json(active->target) : OptionalId(f.target_system_id)},
        {"owner", active ? "dsh" : "native"}, {"order_id", active ? Json(active->id) : Json(nullptr)}};
}

void Control::Finish(Empire& empire, Track& track, std::string_view status, std::string_view reason) {
    auto& order = track.queue.front();
    if(order.survey)ReadSurveyWrites(empire,order);
    order.metrics.Finish(status);
    order.status = status;
    order.reason = reason;
    order.deferred = false;
    auto receipt = order.Receipt();
    receipt["game_date"] = date_;
    Keep(empire.terminal, Json(receipt));
    if (status != "cancelled" && status != "outcome_unknown") {
        const bool done = status == "completed";
        receipt["event"] = order.build_outpost&&!order.mega.empty() ? (done?"outpost_station_completed":"outpost_station_interrupted")
                            : !order.mega.empty() ? (!done ? "special_expansion_interrupted" :
                            order.mega=="waystation_megastructure" ? "waystation_completed":"special_expansion_completed")
                            : order.colonize ? (done ? "colonization_completed" : "colonization_interrupted")
                            : order.build_outpost ? (done ? "outpost_completed" : "outpost_interrupted")
                            : order.survey ? (done ? "survey_completed" : "survey_interrupted")
                                         : (done ? "fleet_arrived" : "fleet_move_interrupted");
        receipt["urgent"] = true;
        Keep(empire.events, std::move(receipt));
    } else {
        receipt["event"]=status=="cancelled"?"fleet_order_cancelled":"fleet_order_outcome_unknown";
        Keep(empire.receipts,std::move(receipt));
    }
    ++empire.revision;
    track.queue.pop_front();
}

Result Control::Submit(Order& o) {
    Id count{};
    if (!o.mega.empty() || o.build_outpost) {
        const auto price=o.quote.value("cost_raw",Json(nullptr));
        const auto before=price.is_object()?charge::Read(scope_.base,scope_.state,o.country):charge::Snapshot{};
        if (!scope_.Live()) return Result::Unavailable;
        if(!o.mega.empty()){
#ifdef M56_PRODUCTION
            if(o.build_outpost){
                o.special_receipt=special_receipt::ArmStation(scope_.base,o.country,o.fleet,o.ship,o.target,
                    o.planet,o.mega,o.quote.at("station_class").get<Id>());
                if(!o.special_receipt||!Locked(o.country,o.fleet)||!scope_.Live())return Result::Unavailable;
                special_receipt::Capture capture(o.special_receipt);
                const auto status=outpost::orbital::Submit(scope_.base,o.country,o.fleet,o.ship,o.target,o.planet,
                    o.append,o.replace,o.quote,o.native_ids,o.full);
                if(status==Result::Submitted&&std::ranges::none_of(o.native_ids,[&](Id id){
                    return special_receipt::Matches(o.special_receipt,id);}))return Result::OutcomeUnknown;
                return status;
            }
#endif
            o.special_receipt=special_receipt::Arm(scope_.base,o.country,o.fleet,o.ship,o.target,o.mega);
            if(!o.special_receipt)return Result::Unavailable;
        }
#ifdef M56_PRODUCTION
        if(o.build_outpost&&o.mega.empty()){
            const auto star=outpost::PrimaryStar(scope_.base,o.target);
            if(star==invalid||!Locked(o.country,o.fleet)||!scope_.Live())return Result::Unavailable;
            o.special_receipt=special_receipt::ArmStation(scope_.base,o.country,o.fleet,o.ship,o.target,
                star,"outpost",action_orders::OutpostClass);
            if(!o.special_receipt)return Result::Unavailable;
            o.quote["primary_star_id"]=star;
            special_receipt::Capture capture(o.special_receipt);
            const auto status=fleet_native::SubmitOutpost(scope_.state,o.country,o.fleet,o.target,o.append,&count,
                &o.native_ids,&o.full,o.replace);
            if(status==Result::Submitted&&std::ranges::none_of(o.native_ids,[&](Id id){
                return special_receipt::Matches(o.special_receipt,id);}))return Result::OutcomeUnknown;
            return status;
        }
#endif
        special_receipt::Capture capture(o.special_receipt);
        auto run=special_native::Execute;
#ifdef M56_PRODUCTION
        if(o.planet!=invalid)run=special_native::ExecuteBody;
#endif
        const auto status=!o.mega.empty()?fleet_native::SubmitSpecial(scope_.state,o.country,o.fleet,o.target,o.append,
            &o.native_ids,&o.full,o.replace,{o.mega,o.planet==invalid?o.toward:o.planet,o.ship,run,o.planet})
            :fleet_native::SubmitOutpost(scope_.state,o.country,o.fleet,o.target,o.append,&count,&o.native_ids,&o.full,o.replace);
        try {
            const auto after=before.balances.is_object() && scope_.Live()?charge::Read(scope_.base,scope_.state,o.country):charge::Snapshot{};
            o.quote.update(charge::Compare(before,after,price));
        } catch (...) { /* The native result still owns this operation if diagnostic capture fails. */ }
        return status;
    }
    if (o.colonize) {
        const auto result=fleet_native::SubmitColonization(scope_.state,o.country,o.fleet,
            o.target,o.planet,o.species,o.append,&count,&o.native_ids,&o.full,o.replace);
        if(result==Result::Submitted)BindLanding(o);
        return result;
    }
    if(!o.survey){
        const auto object=engine::Resolve(scope_.base,sdk::db::CFleet,sdk::rt::CFleet_id,o.fleet);
        Id next{};
        if(!object||!engine::Read(object+sdk::ent::CFleet::order_id,next))return Result::Unavailable;
        o.next_move_id=next==invalid?0:next;
    }
    const auto movement=fleet_native::Submit(scope_.state, o.country, o.fleet, o.target, o.survey, o.append,
        &count, &o.native_ids, &o.full, o.replace,o.survey?o.planet:invalid,o.point);
#ifdef M56_PRODUCTION
    if(o.survey&&movement==Result::Submitted)
        o.survey_watch=survey_receipt::Bind(scope_.base,o.country,o.fleet,o.ship,o.target,o.planet,o.native_ids);
    if(!o.survey&&movement==Result::Submitted&&o.native_ids.size()==1)
        o.move_watch=fleet_move::Bind(scope_.base,o.country,o.fleet,o.target,o.native_ids.front(),o.point);
#endif
    return movement;
}

bool Control::FinishStation(Empire& e,Track& track){
#ifdef M56_PRODUCTION
    auto& o=track.queue.front();
    if(!o.build_outpost||!o.confirmed||o.deferred||!special_receipt::HasTerminalEvidence(o.special_receipt))return false;
    special_receipt::RefreshStation(o.special_receipt);
    const auto proof=special_receipt::Describe(o.special_receipt);
    if(!o.Has(proof.value("native_order_id",invalid))||proof.value("builder_fleet_id",invalid)!=o.fleet||
       proof.value("builder_ship_id",invalid)!=o.ship||proof.value("target_system_id",invalid)!=o.target||
       proof.value("type","")!=(o.mega.empty()?"outpost":o.mega)||
       (!o.mega.empty()&&proof.value("planet_id",invalid)!=o.planet))return false;
    // The factory and the native finish call have already verified the
    // original builder. It may be destroyed, reassigned or enter FTL
    // before the next passive sample. Never credit a replacement builder.
    if(o.SpecialCompleted(proof)){
        o.entity=proof.at("owned_entity_id").get<Id>();
        if(o.mega.empty()){
            if(proof.value("starbase_id",invalid)!=o.entity||proof.value("entity_kind","")!="starbase")return false;
            o.starbase=o.entity;
        }
        Finish(e,track,"completed");return true;
    }
    if(!proof.value("native_order_removed",false))return false;
    if(proof.value("native_station_finish_without_creation",false)){
        Finish(e,track,"interrupted","native_station_finished_without_creation");return true;
    }
    if(proof.contains("refund_step")){
        Finish(e,track,"interrupted",proof.at("refund_confirmed")==true?"native_cancelled_refunded":
            proof.value("refund_status","")=="no_stockpile_credit"?"native_cancelled_no_stockpile_credit":
            "native_cancelled_refund_unverified");
        return true;
    }
#else
    (void)e;(void)track;
#endif
    return false;
}
bool Control::OutpostDone(Empire& e, Track& track, const space::SystemSnapshot& system) {
    auto& o = track.queue.front();
    if (!system.readable || !system.known || system.country != e.country || system.system_id != o.target) return false;
    const auto starbase = outpost::Landed(scope_.base, system);
    if (starbase == invalid) return false;
    o.starbase = starbase;
#ifdef M56_PRODUCTION
    special_receipt::RefreshStation(o.special_receipt);
    const auto proof=special_receipt::Describe(o.special_receipt);
    if(!o.SpecialCompleted(proof)||proof.value("starbase_id",invalid)!=starbase||
       proof.value("builder_ship_id",invalid)!=o.ship||proof.value("builder_fleet_id",invalid)!=o.fleet||
       proof.value("owner_country_id",invalid)!=o.country||proof.value("entity_kind","")!="starbase"){
        // The empire can acquire this system through another ship or a transfer.
        // Report the objective independently of the submitted order's receipt.
        Finish(e,track,"interrupted","owned_starbase_without_exact_builder_finish_and_payment");
        return true;
    }
#endif
    Finish(e,track,"completed");
    return true;
}

#ifdef M56_PRODUCTION
Answer Control::CancelMove(Id country,Id fleet,Id native){
    if(!scope_.Live()||!fleet_native::Available()||!special_native::QueueCancellationProfile(scope_.base))
        return Failure("unavailable_action","fleet_cancellation_profile_unavailable");
    fleet_move::Removal before;
    if(!fleet_move::SelectRemoval(scope_.base,country,fleet,native,before)||!scope_.Live())
        return Failure("invalid_target","unique_movement_or_task_order_required");
    const auto result=special_native::CancelMove(scope_.base,country,fleet,native);
    if(result==Result::Rejected)return Failure("invalid_fleet_order","native_validation_rejected");
    if(result==Result::Unavailable)return Failure("unavailable_action","fleet_cancellation_profile_unavailable");
    Json data={{"country_id",country},{"fleet_id",fleet},{"action","cancel"},{"native_order_id",native},
        {"preceding_order_ids",before.prior},{"submitted",result==Result::Submitted?Json(true):Json(nullptr)},
        {"do_not_retry",true},{"readback_confirmed",false}};
    if(result!=Result::Submitted||!scope_.Live()||!fleet_move::ConfirmRemoval(scope_.base,before,data)){
        data["reason"]="single_order_removal_not_verified";return {"outcome_unknown",std::move(data)};
    }
    if(before.automation||before.task)return {"ok",std::move(data)};
    if(auto e=countries_.find(country);e!=countries_.end()){
        auto& empire=e->second;
        // Handback moves submitted orders to passive_fleet, keyed by the
        // original plugin order. A confirmed native cancellation can arrive
        // while paused, before the next daily movement sample.
        auto cut=[&](Track& tracked,bool passive){
            auto& queue=tracked.queue;
            for(auto it=queue.begin();it!=queue.end();++it){
                if(it->fleet!=fleet||it->country!=country||it->survey||it->build_outpost||it->colonize||
                   !it->mega.empty()||it->target!=before.target||it->native_ids.size()!=1||!it->Has(native)||
                   (passive&&!it->move_watch)||(it->move_watch&&it->move_watch!=before.watch))continue;
                data["cancelled_order_id"]=it->id;
                Track removed;removed.queue.push_back(std::move(*it));queue.erase(it);
                Finish(empire,removed,"cancelled","native_single_order_cancelled");
                return true;
            }
            return false;
        };
        auto track=empire.fleets.find(fleet);
        if(track!=empire.fleets.end()&&cut(track->second,false)){
            if(track->second.queue.empty())empire.fleets.erase(track);
            Publish();
        }else if(before.watch){
            for(auto it=empire.passive_fleet.begin();it!=empire.passive_fleet.end();++it){
                if(!cut(it->second,true))continue;
                if(it->second.queue.empty())empire.passive_fleet.erase(it);
                Publish();break;
            }
        }
    }
    return {"ok",std::move(data)};
}
Answer Control::CancelSpecial(Id country,Id fleet,Id native){
    if(!scope_.Live()||!fleet_native::Available()||!special_receipt::Ready(scope_.base))
        return Failure("unavailable_action","special_cancellation_observer_unavailable");
    const auto before=space::ReadFleet(scope_.base,country,fleet);
    if(!before.readable||!before.owned||!before.controlled||!ValidCountry(country,before.country)||
       !before.orders_readable||before.order_count!=before.orders.size()||before.fleet_id!=fleet)
        return Failure("invalid_target","controlled_builder_queue_required");
    const space::OrderSnapshot* order{};
    std::vector<Id> prior,expected;
    for(const auto& item:before.orders){
        if(item.id==invalid||std::ranges::find(prior,item.id)!=prior.end())return Failure("invalid_target","ambiguous_builder_queue");
        prior.push_back(item.id);
        if(item.id!=native){expected.push_back(item.id);continue;}
        if(order||(!item.mega_type&&(!item.station||item.holder_kind)))
            return Failure("invalid_target","not_unique_special_order");
        order=&item;
    }
    if(!order)return {"invalid_target",{{"reason","special_order_not_on_builder"},{"native_order_ids",prior}}};
    auto watch=special_receipt::WatchExisting(scope_.base,country,fleet,before.ship_id,*order);
    if(!watch||!scope_.Live())return Failure("unavailable_action","special_refund_watch_unavailable");
    const auto result=special_native::Cancel(scope_.base,country,fleet,native);
    if(result==Result::Rejected)return Failure("invalid_fleet_order","native_validation_rejected");
    if(result==Result::Unavailable)return Failure("unavailable_action","single_fleet_cancel_profile_unavailable");
    special_receipt::RefreshStation(watch);
    auto data=special_receipt::Describe(watch);
    data.update({{"country_id",country},{"fleet_id",fleet},{"action","cancel"},
        {"target_system_id",order->target_system_id},{"preceding_order_ids",prior},{"do_not_retry",true},
        {"cancelled_native_order_id",native},{"submitted",result==Result::Submitted?Json(true):Json(nullptr)}});
    if(!scope_.Live())return {"outcome_unknown",std::move(data)};
    const auto after=space::ReadFleet(scope_.base,country,fleet,before.ship_id);
    if(!after.readable||!after.orders_readable||after.order_count!=after.orders.size()||
       after.country!=before.country||after.fleet!=before.fleet||!after.controlled||!after.owned)
        return {"outcome_unknown",std::move(data)};
    std::vector<Id> remain;
    for(const auto& item:after.orders)remain.push_back(item.id);
    data["native_order_ids"]=remain;
    const bool gone=std::ranges::find(remain,native)==remain.end();
    data["other_orders_preserved"]=remain==expected;
    data["cancellation_confirmed"]=gone&&data.contains("refund_step");
    if(!gone||!data.contains("refund_step")){
        data["reason"]="native_cancellation_not_confirmed";return {"outcome_unknown",std::move(data)};
    }
    // A targeted cancellation can remove the middle of an append queue.
    // Finalize only the matching receipt, leaving all other watches intact.
    if(auto e=countries_.find(country);e!=countries_.end()){
        auto cut=[&](Track& tracked){
            for(auto it=tracked.queue.begin();it!=tracked.queue.end();++it){
                if(it->special_receipt!=watch||!it->Has(native))continue;
                data["cancelled_order_id"]=it->id;
                Track removed;
                removed.queue.push_back(std::move(*it));
                tracked.queue.erase(it);
                Finish(e->second,removed,"cancelled","native_single_order_cancelled");
                return true;
            }
            return false;
        };
        auto& empire=e->second;
        if(auto track=empire.fleets.find(fleet);track!=empire.fleets.end()&&cut(track->second)&&track->second.queue.empty())
            empire.fleets.erase(track);
        for(auto it=empire.passive_special.begin();it!=empire.passive_special.end();++it)
            if(cut(it->second)){empire.passive_special.erase(it);break;}
        Publish();
    }
    data["readback_confirmed"]=remain==expected;
    if(remain!=expected){data["reason"]="other_queue_changes";return {"outcome_unknown",std::move(data)};}
    return {"ok",std::move(data)};
}
#endif
Answer Control::Dispatch(Id country, bool survey, const Json& params, bool build_outpost, bool colonize, bool special) {
    const auto fleet = Parse(params, "fleet_id"), planet=Parse(params,"planet_id"), ship=Parse(params,"ship_id");
#ifdef M56_PRODUCTION
    if((special||(!survey&&!build_outpost&&!colonize))&&params.contains("action")){
        const auto native=Parse(params,"native_order_id");
        if(!fleet||!native||params.at("action")!="cancel"||!params.contains("commit")||
           params.at("commit")!=true||params.size()!=4||survey||build_outpost||colonize)
            return Failure("invalid_request","explicit_single_native_order_required");
        return special?CancelSpecial(country,*fleet,*native):CancelMove(country,*fleet,*native);
    }
#endif
    auto target = Parse(params, "target_system_id");
    fleet_move::Point point;
    const bool coordinates=fleet_move::Point::supplied(params);
    if(coordinates&&(survey||build_outpost||colonize||special||!fleet_move::Point::parse(params,point)))
        return Failure("invalid_request","invalid_local_coordinates");
    if(survey&&params.contains("planet_id")){
        if(!planet||(params.contains("target_system_id")&&!target))return Failure("invalid_request","invalid_survey_target");
        if(!scope_.Live())return Failure("session_changed","stale_session");
        auto system=space::VisibleBodySystem(scope_.base,country,*planet);
        if(system==invalid||(target&&*target!=system))return Failure("invalid_request","survey_body_not_visible_in_system");
        target=system;
    }
    const auto toward=Parse(params,"toward_system_id");
    std::string type;
    const bool station=build_outpost&&params.contains("station_type");
    if(station){
        if(!planet||special||survey||colonize||!params.at("station_type").is_string()||
           (params.at("station_type")!="mining_station"&&params.at("station_type")!="research_station"&&
            params.at("station_type")!="observation_station"))return Failure("invalid_request","invalid_orbital_station_parameters");
        type=params.at("station_type");
    }
    if (special) {
        if (survey || colonize || build_outpost || ship || toward.has_value()==planet.has_value() || !params.contains("type") ||
            !params.at("type").is_string()) return Failure("invalid_request","invalid_special_parameters");
        type=params.at("type");
        if (type.empty() || type.size()>4096 || type.find(char(0))!=std::string::npos)
            return Failure("invalid_request","invalid_type");
    }
    if (!fleet || (colonize ? !planet || ship || survey || build_outpost : !target) || (params.contains("ship_id") && !ship)
        || (params.contains("append_queue") && !params.at("append_queue").is_boolean())
        || (params.contains("replace_current") && !params.at("replace_current").is_boolean())
        || params.size() != 2u + (coordinates?2u:0u) + (special||station?2u:0u) + (survey&&planet&&params.contains("target_system_id")) +
            params.contains("ship_id") + params.contains("append_queue") + params.contains("replace_current"))
        return Failure("invalid_request", "invalid_fleet_parameters");
    const bool append = params.value("append_queue", false), replace = params.value("replace_current", false);
    if (append && replace) return Failure("invalid_request", "mutually_exclusive_queue_modes");
    if (!scope_.Live()) return Failure("session_changed", "stale_session");
    if (!fleet_native::Available()) return Failure("unavailable_action", "fleet_command_profile_unavailable");
    if (build_outpost && (survey || !fleet_native::OutpostAvailable() || !outpost::Available(scope_.base)))
        return Failure("unavailable_action", "outpost_profile_unavailable");
    if (colonize && (!fleet_native::ColonizationAvailable() || !colonization::Available(scope_.base)))
        return Failure("unavailable_action","colonization_profile_unavailable");
    const auto known = countries_.find(country);
    if (known != countries_.end() && !ValidCountry(country, known->second.country))
        return Failure("invalid_target", "country_changed");
    const Track empty{};
    const auto& existing = known != countries_.end() && known->second.fleets.contains(*fleet)
        ? known->second.fleets.at(*fleet) : empty;
    const auto f = space::ReadFleet(scope_.base, country, *fleet, ship.value_or(invalid));
    // Both active and released orders reserve their planet. A request with
    // replace_current cannot turn uncertain landing evidence into a second
    // submission. Redirecting a *live* order requires its actual native ID.
    if (known!=countries_.end()) {
        const auto check=[&](const Order& o) -> std::optional<Answer> {
            if (!o.colonize) return {};
            if (colonize && o.planet==*planet) {
                auto row=o.Receipt();
                if (o.fleet!=*fleet) return Answer{"colonization_already_pending",std::move(row)};
                if (append) return Failure("colonizer_committed","colonization_consumes_ship");
                row["deduplicated"]=true;
                return Answer{o.status=="outcome_unknown" || (!o.deferred && !o.confirmed) ?
                    "outcome_unknown":"ok",std::move(row)};
            }
            if (o.fleet!=*fleet && f.ship_id!=invalid && f.ship_id==o.ship && !o.landed)
                return Failure("colonizer_committed","ship_reassigned_with_pending_mission");
            if (o.fleet!=*fleet || o.deferred || o.landed) return {};
            if (append) return Failure("colonizer_committed","colonization_consumes_ship");
            if (!replace) return o.read_only ? std::optional<Answer>(Failure("fleet_busy","passive_colonization_pending")) : std::nullopt;
            const auto prior=colonization::ReadPlanet(scope_.base,country,o.planet);
            if (!o.confirmed || o.landing_work || !prior.readable || prior.system_id!=o.target ||
                prior.owner_country_id!=invalid || prior.colony_id!=invalid || prior.colonizing || prior.established ||
                !f.orders_readable || !f.owned || !f.controlled || !f.colonizer ||
                f.ship_id!=o.ship || f.colonizing_species_id!=o.species ||
                !std::ranges::any_of(f.orders,[&](const auto& item) {
                    return o.Has(item.id) && item.colonize && item.target_planet_id==o.planet &&
                        item.target_system_id==o.target && item.progress==0;
                })) return Failure("colonizer_committed","landing_or_readback_pending");
            return {};
        };
        for (const auto* tracks : {&known->second.fleets,&known->second.planets})
            for (const auto& [_,track] : *tracks) for (const auto& o : track.queue)
                if (auto result=check(o)) return std::move(*result);
    }
    if (append && (std::ranges::any_of(existing.queue,[](const auto& o){return o.colonize;}) ||
                   std::ranges::any_of(f.orders,[](const auto& o){return o.colonize;})))
        return Failure("colonizer_committed","colonization_consumes_ship");
    const auto* active = Current(f, existing);
    const auto* previous = append && !existing.queue.empty() ? &existing.queue.back() : active;
    if (special && known!=countries_.end()) for (const auto& [id,t]:known->second.passive_special)
        for (const auto& o:t.queue) if (o.mega==type && o.target==*target && o.planet==planet.value_or(invalid))
            return {"special_expansion_pending",o.Receipt()};
    if (special && known!=countries_.end()) for (const auto& [id,t]:known->second.fleets)
        for (const auto& o:t.queue) if (o.mega==type && o.target==*target && o.planet==planet.value_or(invalid)) {
            if (o.fleet!=*fleet || o.toward!=toward.value_or(invalid)||o.planet!=planet.value_or(invalid))
                return {"special_expansion_pending",o.Receipt()};
            auto data=o.Receipt(); data["deduplicated"]=true;
            return {o.confirmed || o.deferred?"ok":"outcome_unknown",std::move(data)};
        }
    if (!replace && previous && previous->mega.empty() && !special && !station && previous->survey == survey && previous->build_outpost == build_outpost &&
        previous->colonize == colonize && (colonize ? previous->planet==*planet : previous->target == *target) &&
        (!survey||previous->planet==planet.value_or(invalid))&&
        (!ship || previous->ship == *ship) && (!f.readable || (f.owned && f.controlled))) {
        auto data = previous->Receipt();
        data["deduplicated"] = true;
        return {previous->confirmed || previous->deferred ? "ok" : "outcome_unknown", std::move(data)};
    }
    if (survey && !f.readable && f.science && !f.identity_evidence.empty())
        return Failure("unavailable_action",f.identity_evidence);
    if (!f.readable || !f.owned || !f.controlled || !ValidCountry(country, f.country)
        || f.fleet_id != *fleet || (ship && *ship != f.ship_id)) return Failure("invalid_target", "fleet_not_controlled");
    if (build_outpost && !f.constructor) return Failure("invalid_target","not_constructor");
    if (survey) {
        if (!f.science) return Failure("invalid_target", "not_science_ship");
        if (!f.leader_readable) return Failure("unavailable_action", "leader_readback_unavailable");
        if (!f.has_leader || !f.scientist) return Failure("missing_scientist", "missing_scientist");
        if (!f.can_survey) return Failure("unavailable_action", "cannot_survey");
    }
    if (!append && !replace && (!existing.queue.empty() || f.order_count || f.is_moving || f.in_ftl || f.evading)) {
        return {"fleet_busy", {{"current_task", Summary(f, active)}, {"fleet_id", *fleet}}};
    }
    if (!f.orders_readable || !f.spatial_readable)
        return Failure("unavailable_action", "awaiting_spatial_readback");
    if (append && existing.queue.size() >= 128) return Failure("fleet_queue_full", "dsh_queue_limit");
    const bool defer_append = append && (AppendBlocked(f) || std::ranges::any_of(existing.queue,
        [](const auto& item) { return item.full || !item.confirmed; }));
    if(station&&defer_append)return Failure("fleet_busy","native_queue_cannot_preserve_tail");
    if (colonize || (build_outpost&&!station)) {
        const auto rules=colonization::EmpireRules(scope_.base,country);
        if (build_outpost && !rules.outpost.value_or(false)) return Failure("unavailable_action",rules.outpost_reason);
        if (colonize && !rules.colonization.value_or(false)) return Failure("unavailable_action",rules.colonization_reason);
    }
    if (colonize) {
        if (!f.colonizer || f.colonizing_species_id==invalid) return Failure("invalid_target","invalid_colonizer_or_species");
        const auto occupied=space::NativeColonyMission(scope_.base,country,*fleet,*planet);
        if (!occupied) return Failure("unavailable_action","colonizer_registry_incomplete");
        if (*occupied) return Failure("colonization_already_pending","native_order_already_present");
        const auto p=colonization::ReadPlanet(scope_.base,country,*planet);
        if (!p.readable || p.system_id==invalid) return Failure("invalid_target","planet_unresolved");
        if (p.colonizing || p.established) return Failure("invalid_target","already_colonized_or_in_progress");
        target=p.system_id;
    }
    const auto system = space::ReadSystem(scope_.base, country, *target);
    if (!system.readable || !system.known || system.country != f.country || system.system_id != *target)
        return Failure("invalid_target", "unknown_system");
    if (survey && (!system.survey_readable || !system.total_holders))
        return Failure("unavailable_action","survey_holder_readback_unavailable");
    if (survey && system.SurveyGoal(planet.value_or(invalid)))return Failure("already_surveyed", "already_surveyed");
    if(survey&&planet&&std::ranges::find(system.unsurveyed_planets,*planet)==system.unsurveyed_planets.end())
        return Failure("unavailable_action","survey_planet_not_in_system");
    if (colonize) {
        std::string reason;
        const auto legal=colonization::CanColonize(scope_.base,country,*planet,reason);
        if (!legal) return Failure("unavailable_action",reason);
        if (!*legal) return {"invalid_colonization",{{"reason",colonization::RejectionCode(reason)},
            {"native_explanation",reason}}};
    }
    Json quote = Json::object();
    if (special) {
        if(!special_receipt::Ready(scope_.base))
            return Failure("unavailable_action","special_payment_or_completion_observer_unavailable");
        const auto mission=space::NativeSpecialMission(scope_.base,country,*fleet,*target,type,planet.value_or(invalid));
        if(!mission)return Failure("unavailable_action","special_builder_or_queue_unverified");
        if(*mission)return Failure("special_expansion_pending","native_order_already_present");
        const auto prior=special_entity::Find(scope_.base,system,type,planet.value_or(invalid));
        if (!prior) return Failure("unavailable_action","entity_registry_unreadable");
        if (*prior!=invalid) return Failure("invalid_target","matching_entity_already_exists");
        const auto page=
#ifdef M56_PRODUCTION
            planet?special_native::BodyOptions(scope_.base,country,*fleet,*target,append,*planet):
#endif
            special_native::Options(scope_.base,country,*fleet,*target,append);
        quote=SpecialQuote(page,type,toward.value_or(invalid),planet.value_or(invalid));
        if (quote.empty()) return {"unavailable_action",page};
    }
    if(station){
#ifdef M56_PRODUCTION
        quote=outpost::orbital::Site(scope_.base,country,*fleet,*target,*planet,type,append,replace);
        if(!quote.value("currently_available",false))return {"unavailable_action",std::move(quote)};
#else
        return Failure("unavailable_action","station_profile_unavailable");
#endif
    }else if (build_outpost) {
        if (known != countries_.end()) for (const auto& [other, queue] : known->second.fleets) {
            for (const auto& o : queue.queue) if (o.build_outpost && o.target == *target) {
                auto row = o.Receipt();
                row["reason"] = "outpost_already_pending";
                return {"outpost_already_pending",std::move(row)};
            }
        }
        // A native project can survive a release/rebind. Its cost and order
        // cannot be inferred from the local ledger or charged a second time.
        if (NativeOutpostConflict(f,*target))
            return Failure("outpost_already_pending","native_outpost_present_or_unresolved");
        outpost::Describe(scope_.base, system, quote, *fleet);
        if (!quote.contains("can_build_outpost") || quote["can_build_outpost"] != true) {
            const auto why = quote.contains("outpost_unavailable_reason") && quote.at("outpost_unavailable_reason").is_string() ?
                quote.at("outpost_unavailable_reason").get<std::string>() : "outpost_validation_unavailable";
            quote["reason"] = why;
            quote["fleet_id"] = *fleet;
            quote["target_system_id"] = *target;
            return {why == "insufficient_resources" ? why : "invalid_outpost",std::move(quote)};
        }
    }
    if (!coordinates && !survey && !build_outpost && !colonize && !special && f.system_id == *target && !f.in_ftl && !f.is_moving && !f.order_count && existing.queue.empty())
        return Failure("already_at_target", "already_at_target");

    auto& empire = countries_[country];
    empire.country = f.country;
    auto& track = empire.fleets[*fleet];
    track.civilian = special || f.science || f.constructor || f.colonizer;
    track.members = f.member_ids.empty() ? std::vector<Id>{f.ship_id} : f.member_ids;
    auto& order = track.queue.emplace_back();
    order.id = ++sequence_;
    order.country = country;
    order.fleet = *fleet;
    order.ship = f.ship_id;
    order.target = *target;
    order.point = point;
    order.survey = survey;
    if(survey)order.planet=planet.value_or(invalid);
    order.build_outpost = build_outpost;
    if (special||station) {order.mega=type;order.toward=toward.value_or(invalid);order.planet=planet.value_or(invalid);}
    order.colonize = colonize;
    if (colonize) {
        order.planet=*planet;
        order.species=f.colonizing_species_id;
    }
    order.quote = std::move(quote);
    order.append = append;
    order.replace = replace;
    order.accepted = date_;
    order.started = !append || (f.order_count == 0 && !f.is_moving);
    order.seen_at_target = f.system_id == *target && !f.in_ftl;
    for (const auto& item : f.orders) {
        order.preceding_ids.push_back(item.id);
        if (replace && !survey && !build_outpost && !colonize && !special && item.active && item.move && item.target_system_id != invalid &&
            (item.target_system_id != *target || item.point != point)) order.retargetable_move = item.id;
    }
    if(survey&&system.survey_readable)order.SurveyBaseline(system);
    // Publish before entering the engine. There is no control mutex around submission.
    Publish();
    if (defer_append) {
        order.status = colonize ? "pending_submit" : "pending_append";
        order.reason = "waiting_for_safe_tail_insertion";
        order.deferred = true;
        order.started = false;
        ++empire.revision;
        return {"ok", order.Receipt()};
    }
    order.date = date_;
    const auto result = ValidCountry(country, f.country) ? Submit(order) : Result::Unavailable;
    if (result == Result::Submitted || result == Result::CancelledWithoutReplacement) {
        if (replace) CancelReleased(empire,*fleet);
        if (replace) while (track.queue.size() > 1) Finish(empire, track, "cancelled", "replaced_by_new_order");
    }
    if (result != Result::Submitted && result != Result::OutcomeUnknown) {
        track.queue.pop_back();
        if (track.queue.empty()) empire.fleets.erase(*fleet);
        Publish();
        if (result == Result::CancelledWithoutReplacement)
            return Failure("replacement_failed", "native_queue_cancelled_without_replacement");
#ifdef M56_PRODUCTION
        if(survey&&result==Result::Rejected){
            auto rejected=Failure("invalid_fleet_order","native_validation_rejected");
            Json page={{"systems",Json::array({Json{{"system_id",*target},{"surveyed",system.surveyed}}})}};
            fleet_native::SurveyChecks(scope_.base,country,*fleet,page,false,false,planet.value_or(invalid));
            auto& row=page.at("systems").at(0);
            if(row.contains("survey_check")){
                const auto& probe=row.at("survey_check");
                rejected.data["survey_check"]=probe;
                if(!append&&probe.contains("native_explanation"))rejected.data["native_explanation"]=probe.at("native_explanation");
            }
            if(page.contains("survey_fleet"))rejected.data["survey_fleet"]=page.at("survey_fleet");
            rejected.data["target_system_id"]=*target;
            rejected.data["submitted"]=false;
            return rejected;
        }
#endif
        return result == Result::Unavailable ? Failure("unavailable_action", "fleet_command_unavailable")
            : Failure("invalid_fleet_order", "native_validation_rejected");
    }
    order.confirmed = result == Result::Submitted;
    if (order.confirmed) order.metrics.Submitted();
    else order.metrics.Uncertain();
    order.status = colonize ? (order.confirmed?"queued":"outcome_unknown") : !order.confirmed ? "awaiting_spatial_readback" : order.started ? "submitted" : "queued";
    if (!order.confirmed) order.reason = "native_submission_unconfirmed";
    ++empire.revision;
    return {order.confirmed ? "ok" : "outcome_unknown", order.Receipt()};
}

void Control::CancelReleased(Empire& e,Id fleet) {
    for (auto it=e.planets.begin();it!=e.planets.end();) {
        auto& t=it->second;
        if (!t.queue.empty() && !t.queue.front().landed && t.queue.front().fleet==fleet)
            Finish(e,t,"cancelled","replaced_by_new_order");
        if (t.queue.empty()) it=e.planets.erase(it);
        else ++it;
    }
}

void Control::BindLanding(Order& o) {
    if(!o.colonize||o.deferred||o.landing_watch||o.native_ids.size()!=1)return;
    o.landing_watch=colonization::landing::Arm(scope_.base,o.country,o.fleet,o.ship,o.species,
        o.target,o.planet,o.native_ids.front());
}
bool Control::ObserveLandingResult(Order& o) {
    if(!o.colonize||!o.confirmed||o.deferred||o.landing_identity_conflict)return false;
    const auto proof=colonization::landing::Read(o.landing_watch);
    if(!proof)return false;
    if(!o.Has(proof->order)||proof->ship!=o.ship||proof->planet!=o.planet||proof->species!=o.species||
       (o.colony!=invalid&&o.colony!=proof->colony)||(o.landing_order!=invalid&&o.landing_order!=proof->order)){
        o.landing_identity_conflict=true;
        return false;
    }
    o.landing_work=true;o.landing_order=proof->order;
    o.landing_species_observed|=proof->speciesObserved;
    if(proof->speciesObserved)o.actual_species=proof->species;
    o.colony=proof->colony;
    return true;
}
void Control::ObserveLandingOrder(Order& o,const space::FleetSnapshot& f) {
    if (!o.colonize || !o.confirmed || o.deferred || !f.readable || !f.owned || !f.controlled ||
        f.country_id!=o.country || f.fleet_id!=o.fleet || f.ship_id!=o.ship || !f.colonizer ||
        f.colonizing_species_id!=o.species || !f.orders_readable || f.order_count!=f.orders.size()) return;
    for(const auto& item:f.orders){
        const bool sameTarget=item.colonize&&item.target_planet_id==o.planet&&item.target_system_id==o.target;
        if(o.Has(item.id)&&!sameTarget){o.landing_identity_conflict=true;continue;}
        if(!sameTarget||!item.active||!f.spatial_readable||f.in_ftl||f.system_id!=o.target)continue;
        if(!o.Has(item.id)||(o.landing_order!=invalid&&o.landing_order!=item.id)){
            o.landing_identity_conflict=true;
        }else if(item.progress.value_or(0)>0){
            o.landing_order=item.id;
            o.landing_work=true;
        }
    }
}

bool Control::ColonyEnded(Order& o,const space::FleetSnapshot& f,const colonization::PlanetState& p) {
    // Positive evidence on both sides of the handoff. Mere queue invisibility,
    // age or an idle flag cannot retire a charge. Failing a single check drops
    // the first sample, including after explicit release to native control.
    if (!o.confirmed || o.native_ids.empty() || o.deferred || o.landed || o.landing_work ||
        !p.readable || p.planet_id!=o.planet || p.system_id!=o.target || p.owned ||
        p.owner_country_id!=invalid || p.colony_id!=invalid || p.colonizing || p.established ||
        !f.readable || !f.owned || !f.controlled || f.country_id!=o.country || f.fleet_id!=o.fleet ||
        !f.colonizer || f.ship_id!=o.ship || f.colonizing_species_id!=o.species ||
        !f.native_queue_empty || !f.orders_readable || f.order_count || !f.orders.empty() ||
        !f.idle || f.is_moving || f.in_ftl || f.evading || !f.spatial_readable || f.system_id==invalid ||
        !ValidCountry(o.country,f.country)) {
        o.empty_since.reset();
        return false;
    }
    if (!o.empty_since) o.empty_since=scope_.hours;
    return scope_.hours-*o.empty_since>=24;
}

bool Control::CheckProgress(Empire& e,Order& o,const space::FleetSnapshot& f,const space::SystemSnapshot& s) {
    const auto active=std::ranges::find_if(f.orders,[](const auto& item){return item.active;});
    const bool own=active!=f.orders.end() && o.Has(active->id) && active->target_system_id==o.target &&
        (o.survey ? active->survey : active->outpost);
    const bool displaced=active!=f.orders.end() && !o.Has(active->id) && !active->move && !active->jump &&
        !active->survey && !active->outpost && f.current_activity=="return_fleet_order";
    const bool readable=s.readable && s.known && s.country==e.country && s.system_id==o.target && s.survey_readable;
    if (o.survey && readable) {
        o.surveyed_holders=s.surveyed_holders;
        o.total_holders=s.total_holders;
    }
    if (o.survey) {
        o.work=own ? active->progress : std::nullopt;
        o.required=own ? active->work_required : std::nullopt;
        o.active_scan=own ? active->id : invalid;
        o.holder_kind=own ? active->holder_kind : invalid;
        o.holder_id=own ? active->holder_id : invalid;
        o.scan_orbit_ready=own ? active->scan_orbit_ready : std::nullopt;
    }
    if (!o.started || !f.spatial_readable || o.travelling || f.evading || !f.coordinate || f.system_id==invalid ||
        f.order_count!=f.orders.size() || (o.survey && (!readable || !f.leader_readable || !f.scientist)) ||
        (!displaced && (!own || f.system_id!=o.target || !active->progress))) {
        o.stationary.reset();
        o.stalled=false;
        return false;
    }
    const Order::Observation current{f.system_id,active->id,active->token,f.order_count,
        o.surveyed_holders,o.total_holders,f.coordinate->first,f.coordinate->second,active->progress.value_or(-1)};
    // Require a sequence of simulation samples. A long gap, travel, progress,
    // a promoted scan or a changed holder denominator starts a new window.
    if (o.stationary!=current || scope_.hours-o.sampled_at>48) {
        o.stationary=current;
        o.stationary_since=scope_.hours;
        o.stalled=false;
    }
    o.sampled_at=scope_.hours;
    if (scope_.hours-o.stationary_since<90*24) return false;
    if (!o.stalled) {
        o.stalled=true;
        o.status="stalled";
        o.reason=displaced ? "return_active_task_not_observed" :
            o.survey && o.scan_orbit_ready==false ? "scan_target_orbit_not_ready" : "stationary_without_observed_progress";
        auto event=o.Receipt();
        event.update({{"event",o.survey?"survey_stalled":"outpost_stalled"},{"urgent",true},
                      {"game_date",date_},{"current_activity",f.current_activity},{"active_native_id",active->id}});
        Keep(e.events,std::move(event));
        ++e.revision;
    }
    return true;
}

void Control::Step(Empire& empire, Track& track) {
    auto& pending = track.queue;
    // A replacement with an uncertain result quarantines all preceding receipts.
    // Only a verified new native queue can retire the old orders as cancelled.
    const auto replacement = std::find_if(pending.rbegin(), pending.rend(),
        [](const Order& order) { return order.replace && !order.confirmed; });
    auto& probe = replacement == pending.rend() ? pending.front() : *replacement;
    const auto f = space::ReadFleet(scope_.base, probe.country, probe.fleet, (!probe.mega.empty() || probe.survey || probe.build_outpost || probe.colonize) ? probe.ship : invalid);
    const auto change = [&](Order& order, std::string_view status, std::string_view reason) {
        if (status == "outcome_unknown" || reason == "native_submission_unconfirmed") order.metrics.Uncertain();
        if (order.status != status || order.reason != reason) {
            order.status = status;
            order.reason = reason;
            ++empire.revision;
        }
    };
    const auto defer = [&](Order& order, std::string_view reason = "awaiting_spatial_readback") {
        order.stationary.reset();
        order.stalled=false;
        change(order, "awaiting_spatial_readback", reason);
    };
    probe.travelling=f.spatial_readable && (f.in_ftl || f.is_moving);
#ifdef M56_PRODUCTION
    if(probe.move_watch&& &probe==&pending.front()){
        if(auto proof=fleet_move::Describe(probe.move_watch);proof.is_object()){
            if(proof.at("arrival_confirmed")==true)return Finish(empire,track,"completed");
            return Finish(empire,track,"interrupted",proof.value("move_finish_kind","move_ended"));
        }
    }
#endif
    if(probe.build_outpost&& &probe==&pending.front()&&FinishStation(empire,track))return;
    if ((!probe.mega.empty()||probe.build_outpost) && &probe==&pending.front() && !probe.deferred && probe.confirmed &&
        f.orders_readable && !std::ranges::any_of(f.orders,[&](const auto& o){return probe.Has(o.id);})) {
        special_receipt::RefreshStation(probe.special_receipt);
        const auto proof=special_receipt::Describe(probe.special_receipt);
        if(proof.contains("native_order_id")&&probe.Has(proof.at("native_order_id").get<Id>())){
            if(!probe.mega.empty()&&probe.SpecialCompleted(proof)){
                probe.entity=proof.at("owned_entity_id").get<Id>();
                return Finish(empire,track,"completed");
            }
            if(proof.contains("refund_step"))
                return Finish(empire,track,"interrupted",proof.at("refund_confirmed")==true?
                    "native_cancelled_refunded":proof.value("refund_status","")=="no_stockpile_credit"?
                    "native_cancelled_no_stockpile_credit":"native_cancelled_refund_unverified");
        }
    }
    if (probe.build_outpost && probe.mega.empty() && &probe == &pending.front() && !probe.deferred &&
        OutpostDone(empire, track, space::ReadSystem(scope_.base,probe.country,probe.target))) return;
    // A queued colonization can consume the ship before the preceding
    // movement receipt has been sampled. Keep the planetary objective alive.
    if (&probe==&pending.front() && !probe.colonize && pending.size()>1 &&
        pending.back().colonize && !pending.back().deferred && (!f.readable || !f.owned || !f.controlled)) {
        const auto& last=pending.back();
        const auto p=colonization::ReadPlanet(scope_.base,last.country,last.planet);
        if (!p.readable || !p.owned || (!p.colonizing && !p.established))
            return change(pending.back(),"outcome_unknown","awaiting_planet_handoff");
        while (pending.size()>1) Finish(empire,track,"outcome_unknown","predecessor_readback_unavailable");
        return Step(empire,track);
    }
    if (probe.colonize && &probe == &pending.front()) {
        const bool direct=ObserveLandingResult(probe);
        auto p=colonization::ReadPlanet(scope_.base,probe.country,probe.planet);
        if (ColonyEnded(probe,f,p)) return Finish(empire,track,"interrupted","native_order_ended_ship_intact");
        if (p.readable && p.planet_id==probe.planet && p.system_id==probe.target && p.owned &&
            (p.colonizing || p.established)) {
            if (probe.deferred) {
                probe.observed_other_colony=p.colony_id;
                return Finish(empire,track,"interrupted","colony_appeared_before_submission");
            }
            // This may be the only frame with both the active original queue
            // entry and its native colony progress. Observe before moving the receipt.
            if(p.colonizing) ObserveLandingOrder(probe,f);
            auto& watch=empire.planets[probe.planet];
            if(direct&&p.colony_id==probe.colony&&!probe.landing_identity_conflict&&
               colonization::landing::Read(probe.landing_watch)->consumed){
                empire.assignments.erase(probe.fleet);
                empire.consumed[probe.fleet]={probe.ship,probe.planet,scope_.hours};
            }
            probe.read_only=true;
            probe.travelling=false;
            probe.deferred=false;
            watch.queue.push_back(std::move(probe));
            pending.pop_front();
            ++empire.revision;
            return;
        }
        if (p.readable && p.owner_country_id!=invalid && !p.owned && (p.colonizing || p.established))
            return Finish(empire,track,"interrupted","planet_claimed_by_other_empire");
        if (!probe.deferred && (!f.readable || !f.owned || !f.controlled)) {
            // The ship registry may roll over one frame before the colony exists.
            return change(probe,"outcome_unknown","awaiting_planet_handoff");
        }
    }
    if (!f.readable || f.country != empire.country || f.fleet_id != probe.fleet) return defer(probe);
    if (!f.owned || !f.controlled) {
        empire.assignments.erase(probe.fleet);
        while (!pending.empty()) {
            pending.front().identity_evidence = f.identity_evidence;
            Finish(empire, track, "interrupted", "fleet_control_lost");
        }
        return;
    }
    if (probe.deferred) {
        const auto system = space::ReadSystem(scope_.base, probe.country, probe.target);
        if (!system.readable || !system.known || system.country != empire.country ||
            system.system_id != probe.target || (probe.survey && !system.survey_readable)) return defer(probe);
        if (probe.survey && system.SurveyGoal(probe.planet)) {
            probe.surveyed_planets = system.surveyed_planets;
            probe.total_planets = system.total_planets;
            probe.surveyed_holders = system.surveyed_holders;
            probe.total_holders = system.total_holders;
            probe.objective_achieved=true;
            return Finish(empire, track, "cancelled", "target_surveyed_before_submission");
        }
        if (!f.orders_readable || !f.spatial_readable || f.in_ftl) return defer(probe);
        if (probe.colonize) {
            if (!f.colonizer || f.colonizing_species_id!=probe.species)
                return Finish(empire,track,"interrupted","colonizer_identity_changed");
            if (std::ranges::any_of(f.orders,[](const auto& o){return o.colonize;}))
                return Finish(empire,track,"interrupted","colonizer_committed");
            const auto occupied=space::NativeColonyMission(scope_.base,probe.country,probe.fleet,probe.planet);
            if (!occupied) return change(probe,"pending_submit","colonizer_registry_incomplete");
            if (*occupied) return Finish(empire,track,"interrupted","native_order_already_present");
            std::string why;
            const auto legal=colonization::CanColonize(scope_.base,probe.country,probe.planet,why);
            if (!legal) return change(probe,"pending_submit",why);
            if (!*legal) return Finish(empire,track,"interrupted",colonization::RejectionCode(why));
        }
        if (AppendBlocked(f)) return change(probe, probe.colonize ? "pending_submit" : "pending_append", "waiting_for_safe_tail_insertion");
        if (probe.survey && !f.leader_readable) return defer(probe, "leader_readback_unavailable");
        if (probe.survey && (!f.has_leader || !f.scientist || !f.can_survey))
            return Finish(empire, track, "interrupted", "scientist_departed");
        const auto requested=probe.quote.value("cost_raw",Json(nullptr));
        if (!probe.mega.empty()) {
            const auto entity=special_entity::Find(scope_.base,system,probe.mega,probe.planet);
            if (!entity) return defer(probe,"entity_registry_unreadable");
            if (*entity!=invalid) return Finish(empire,track,"interrupted","matching_entity_already_exists");
            auto page=
#ifdef M56_PRODUCTION
                probe.planet!=invalid?special_native::BodyOptions(scope_.base,probe.country,probe.fleet,probe.target,probe.append,probe.planet):
#endif
                special_native::Options(scope_.base,probe.country,probe.fleet,probe.target,probe.append);
            auto fresh=SpecialQuote(page,probe.mega,probe.toward,probe.planet);
            if (fresh.empty()) return Finish(empire,track,"interrupted","special_site_or_price_no_longer_valid");
            probe.quote=std::move(fresh);
        }
        if (probe.build_outpost) {
            if (!f.constructor) return Finish(empire,track,"interrupted","not_constructor");
            if (NativeOutpostConflict(f,probe.target))
                return Finish(empire,track,"interrupted","native_outpost_present_or_unresolved");
            Json fresh=Json::object();
            outpost::Describe(scope_.base, system, fresh, probe.fleet);
            if (!fresh.contains("can_build_outpost") || fresh["can_build_outpost"].is_null())
                return defer(probe, "outpost_validation_unavailable");
            probe.quote=std::move(fresh);
            if (probe.quote["can_build_outpost"] != true) {
                const auto reason = probe.quote["outpost_unavailable_reason"].is_string() ?
                    probe.quote["outpost_unavailable_reason"].get<std::string>() : "deferred_append_rejected";
                return Finish(empire,track,"interrupted",reason);
            }
        }
        if (requested.is_object() && requested!=probe.quote.value("cost_raw",Json(nullptr))) {
            probe.quote["requested_cost_raw"]=requested;
            return Finish(empire,track,"interrupted","deferred_quote_changed_or_unreadable");
        }
        if (!ValidCountry(probe.country, empire.country)) return;
        probe.preceding_ids.clear();
        for (const auto& item : f.orders) probe.preceding_ids.push_back(item.id);
        probe.baseline = system.surveyed_holders;
        probe.baseline_total = system.total_holders;
        if(probe.survey&&system.survey_readable)probe.SurveyBaseline(system);
        probe.started = !f.order_count && !f.is_moving;
        probe.date = date_;
        // The sole claim point. An uncertain result can never re-enter this branch.
        probe.deferred = false;
        const auto result = Submit(probe);
        ++empire.revision;
        if (result == Result::OutcomeUnknown) return defer(probe, "native_submission_unconfirmed");
        if (result != Result::Submitted) {
            probe.date.clear();
            return Finish(empire, track, "interrupted", "deferred_append_rejected");
        }
        probe.confirmed = true;
        probe.metrics.Submitted();
        if(!probe.mega.empty()){
            auto edge=probe.Receipt();
            edge.update({{"event","special_expansion_accepted"},{"game_date",date_},
                {"status","accepted"},{"lifecycle_phase","native_accepted"},{"urgent",false}});
            Keep(empire.receipts,std::move(edge));
        }
        return change(probe, probe.colonize ? "queued" : probe.started ? "submitted" : "queued", {});
    }
    if (!probe.confirmed) {
        if (!f.orders_readable) return defer(probe, "native_submission_unconfirmed");
        std::vector<Id> verified;
        const auto retargeted = [&](const space::OrderSnapshot& item) {
            return probe.retargetable_move == item.id && item.active && item.move && item.target_system_id == probe.target &&
                item.point==probe.point;
        };
        for (const auto& item : f.orders) {
            if(probe.build_outpost&&!probe.mega.empty()){
#ifdef M56_PRODUCTION
                if(item.station&&!item.outpost&&item.holder_kind==0&&item.holder_id==probe.planet&&
                   item.target_system_id==probe.target&&special_receipt::Matches(probe.special_receipt,item.id))
                    verified.push_back(item.id);
#endif
                continue;
            }
            if (item.target_system_id == probe.target && (!probe.mega.empty() ? item.mega_type && item.target_planet_id==probe.planet&&engine::DefinitionKey(item.mega_type)==probe.mega : probe.colonize ? item.colonize && item.target_planet_id==probe.planet : probe.build_outpost ? item.outpost : probe.survey ? probe.OwnsScan(item) : item.move && item.point==probe.point)
                && (retargeted(item) || std::ranges::find(probe.preceding_ids, item.id) == probe.preceding_ids.end()))
                verified.push_back(item.id);
        }
        if (verified.empty()) return defer(probe, "native_submission_unconfirmed");
        if(probe.survey){
            const auto prefix=probe.append&&!probe.survey_continuation?probe.preceding_ids.size():0;
            if((probe.planet!=invalid&&verified.size()!=1)||prefix>=f.orders.size()||
               (prefix&&!std::equal(probe.preceding_ids.begin(),probe.preceding_ids.end(),f.orders.begin(),
                    [](Id id,const auto& row){return id==row.id;})))return defer(probe,"native_survey_queue_unconfirmed");
            verified.clear();
            for(auto i=prefix;i<f.orders.size();++i){
                const auto& row=f.orders[i];
                if((!row.jump&&!probe.OwnsScan(row))||row.target_system_id!=probe.target||
                   std::ranges::find(probe.preceding_ids,row.id)!=probe.preceding_ids.end())
                    return defer(probe,"native_survey_queue_unconfirmed");
                verified.push_back(row.id);
            }
#ifdef M56_PRODUCTION
            probe.survey_watch=survey_receipt::Bind(scope_.base,probe.country,probe.fleet,probe.ship,probe.target,probe.planet,verified);
#endif
        }
        if(!probe.survey&&!probe.colonize&&!probe.build_outpost&&probe.mega.empty()){
            const auto prefix=probe.append?probe.preceding_ids.size():0;
            if(verified.size()!=1||f.orders.size()!=prefix+1||f.orders.back().id!=verified.front()||
               (!retargeted(f.orders.back())&&probe.next_move_id!=verified.front())||
               (probe.append&&!std::equal(probe.preceding_ids.begin(),probe.preceding_ids.end(),f.orders.begin(),
                    [](Id id,const auto& order){return id==order.id;})))return defer(probe,"native_move_queue_unconfirmed");
#ifdef M56_PRODUCTION
            probe.move_watch=fleet_move::Bind(scope_.base,probe.country,probe.fleet,probe.target,verified.front(),probe.point);
#endif
        }
        if (probe.replace) {
            if (std::ranges::any_of(f.orders, [&](const auto& item) {
                return !retargeted(item) && std::ranges::find(probe.preceding_ids, item.id) != probe.preceding_ids.end();
            })) return defer(probe, "native_replacement_unconfirmed");
            CancelReleased(empire,probe.fleet);
            while (&pending.front() != &probe) Finish(empire, track, "cancelled", "replaced_by_new_order");
        }
        probe.native_ids = std::move(verified);
        probe.confirmed = true;
        if(probe.colonize)BindLanding(probe);
        probe.metrics.Submitted();
        probe.full = f.order_count == fleet_native::QueueLimit;
        auto edge=probe.Receipt();
        edge.update({{"event","fleet_order_reconfirmed"},{"status","accepted"},{"lifecycle_phase","native_accepted"},
            {"game_date",date_},{"urgent",false},{"recovered_from_unknown",true}});
        edge.erase("reason");
        Keep(empire.receipts,std::move(edge));
        ++empire.revision;
    }
    auto& order = pending.front();
    if (!f.orders_readable) return defer(order);
    ObserveLandingOrder(order,f);
    bool present{}, active{};
    for (const auto& item : f.orders) {
        if (!order.Has(item.id)) continue;
        if(order.survey&&!item.jump&&!order.OwnsScan(item))
            return change(order,"outcome_unknown","native_survey_holder_changed");
        if(!order.mega.empty()&&(f.ship_id!=order.ship||!ObserveWork(empire,order,item,date_)))
            return change(order,"outcome_unknown","native_order_identity_conflict");
        if (order.colonize && (!item.colonize || item.target_planet_id!=order.planet ||
            item.target_system_id!=order.target)) {
            order.landing_identity_conflict=true;
            return change(order,"outcome_unknown","native_order_identity_conflict");
        }
        if ((item.target_system_id != invalid && item.target_system_id != order.target) ||
            (!order.survey && !order.build_outpost && !order.colonize && order.mega.empty() &&
                (!item.move || item.point != order.point))) {
            if (f.in_ftl || !f.spatial_readable) return defer(order);
            return Finish(empire, track, "interrupted", "native_queue_changed");
        }
        present = true;
        active |= item.active;
        if (item.active && item.target_system_id == order.target && f.ship_id == order.ship) {
            if(order.survey&&order.OwnsScan(item)&&item.progress.value_or(0)>0)order.scan_work_observed=true;
            if (order.build_outpost && item.outpost) {
                if (item.progress) order.work = item.progress;
                if (item.work_required) order.required = item.work_required;
            }
        }
    }
    if (active || (!present && !std::ranges::any_of(f.orders, [&](const auto& item) {
        return std::ranges::find(order.preceding_ids, item.id) != order.preceding_ids.end();
    }))) order.started = true;
    // The requested objective is country knowledge. It may be achieved by a
    // different ship before ours arrives. Position is not proof of contribution.
    space::SystemSnapshot target;
    if (order.survey) {
        ReadSurveyWrites(empire,order);
        order.seen_at_target |= f.spatial_readable && !f.in_ftl && f.system_id == order.target;
        target = space::ReadSystem(scope_.base, order.country, order.target);
        if (target.readable && target.known && target.country == empire.country &&
            target.system_id == order.target && target.SurveyGoal(order.planet)) {
            order.surveyed_planets = target.surveyed_planets;
            order.total_planets = target.total_planets;
            order.surveyed_holders = target.surveyed_holders;
            order.total_holders = target.total_holders;
            order.objective_achieved=true;
            if(present)return change(order,"in_progress","survey_objective_reached_native_order_still_present");
            if(SurveyCompletedByOrder(order))return Finish(empire,track,"completed");
            return Finish(empire,track,"outcome_unknown","survey_objective_reached_order_completion_unattributed");
        }
    }
    if (order.survey || (order.build_outpost&&order.mega.empty())) {
        // Native promotion can put a return order in front of a confirmed
        // mission. A still-queued order has not been displaced or executed.
        if (present && !active && !f.evading) {
            order.started=false;
            order.travelling=false;
            CheckProgress(empire,order,f,target);
            return change(order,"queued",f.current_activity=="return_fleet_order" ?
                "waiting_behind_native_return" : "waiting_for_native_activation");
        }
        if (CheckProgress(empire,order,f,target)) return;
        if (order.started && !order.travelling && !f.evading && f.current_activity=="return_fleet_order")
            return change(order,"blocked","return_active_task_not_observed");
        if (order.survey && active && !order.travelling && !f.evading && f.has_leader && f.scientist &&
            f.system_id==order.target && order.scan_orbit_ready==false)
            return change(order,"blocked","scan_target_orbit_not_ready");
    }
    if(!order.mega.empty()&&present&&!active){
        order.started=order.travelling=false;
        return change(order,"queued","waiting_for_native_activation");
    }
    if (!order.started && !f.evading) return change(order, "queued", {});
    if(!order.mega.empty()&&f.evading&&present)return change(order,"blocked","hostile_evasion");
    if (order.colonize && f.evading) return change(order,"blocked","hostile_evasion");
    if (f.evading) return Finish(empire, track, "interrupted", "hostile_evasion");
    if (order.survey && f.leader_readable && (!f.has_leader || !f.scientist))
        return Finish(empire, track, "interrupted", "scientist_departed");
    if (order.colonize) {
        if (present || f.in_ftl || f.is_moving) return change(order,order.travelling?"in_transit":"in_progress",{});
        return change(order,"outcome_unknown","awaiting_planet_handoff");
    }
    if (!f.spatial_readable || f.in_ftl || f.system_id == invalid) return defer(order);
    if (!order.mega.empty()) {
        if (present) return change(order,order.work.value_or(0)>0?"building":"in_progress",{});
        return change(order,"outcome_unknown","native_builder_finish_unverified");
    }
    if (order.build_outpost) {
        if (present) return change(order, order.work.value_or(0) > 0 ? "building" : "in_progress", {});
        // Queue removal, arrival, and 100% work alone cannot confirm an outpost.
        if (!f.order_count || f.target_system_id == invalid) return defer(order,"awaiting_outpost_readback");
    } else if (!order.survey) {
        if(f.system_id==order.target){
            order.seen_at_target=true;
            if(!present)return Finish(empire,track,"outcome_unknown","fleet_at_target_without_original_finish");
        }
    } else {
        if (!target.readable || !target.known || target.country != empire.country
            || target.system_id != order.target || !target.survey_readable) return defer(order);
        // Only a confirmed native queue at its actual capacity may require another batch.
        // Require an observed gain with an unchanged denominator and an empty live queue.
        if (order.planet==invalid && order.full && !present && !f.order_count && !f.is_moving && order.baseline
            && order.baseline_total == target.total_holders && target.surveyed_holders > *order.baseline
            && f.system_id == order.target && f.can_survey && f.scientist && f.leader_readable
            && ValidCountry(order.country, empire.country)) {
            order.full = false;
            order.baseline = target.surveyed_holders;
            order.preceding_ids = order.native_ids;
            order.survey_continuation=true;
            order.survey_watch.reset();
            Id count{};
            const auto result = fleet_native::Submit(scope_.state, order.country, order.fleet,
                order.target, true, false, &count, &order.native_ids, &order.full, false);
            if (result == Result::OutcomeUnknown) {
                order.confirmed = false;
                return defer(order, "native_submission_unconfirmed");
            }
            if (result != Result::Submitted) return Finish(empire, track, "interrupted", "next_batch_rejected");
#ifdef M56_PRODUCTION
            order.survey_watch=survey_receipt::Bind(scope_.base,order.country,order.fleet,order.ship,order.target,order.planet,order.native_ids);
#endif
            ++empire.revision;
            return change(order, "submitted", {});
        }
    }
    if (present) return change(order, "in_progress", {});
    if (f.target_system_id != invalid && f.target_system_id != order.target &&
        std::ranges::any_of(f.orders, [&](const auto& item) {
            return item.active && !std::ranges::any_of(pending, [&](const Order& other) { return other.Has(item.id); });
        })) return Finish(empire, track, "interrupted", "native_queue_changed");
    if (f.is_moving) return change(order, "in_progress", {});
    if (order.survey && !f.leader_readable) return defer(order);
    // Loss of the last native member may precede the simulation's spatial or survey
    // cache publication. Never infer cancellation from an idle frame or elapsed days.
    if (!f.order_count || f.target_system_id == invalid) return defer(order);
    if (f.target_system_id != order.target) Finish(empire, track, "interrupted", "native_queue_changed");
    else defer(order);
}

void Control::Settle(Empire& e, Track& watch, const colonization::PlanetState& p) {
    auto& o=watch.queue.front();
    const bool direct=ObserveLandingResult(o);
    if (!o.landed && ColonyEnded(o,space::ReadFleet(scope_.base,o.country,o.fleet,o.ship),p))
        return Finish(e,watch,"interrupted","native_order_ended_ship_intact");
    if (!p.readable || p.planet_id!=o.planet || p.system_id!=o.target) return;
    if (!p.owned || (!p.colonizing && !p.established)) {
        if (p.owner_country_id!=invalid && p.owner_country_id!=o.country && (p.colonizing || p.established))
            return Finish(e,watch,"interrupted","planet_claimed_by_other_empire");
        if (o.landed && o.status!="outcome_unknown") {
            o.status="outcome_unknown";
            o.reason="awaiting_colony_readback";
            ++e.revision;
        }
        return;
    }
    if (p.colony_id==invalid) return;
    if (o.colony!=invalid && o.colony!=p.colony_id) {
        o.landing_identity_conflict=true;
        o.observed_other_colony=p.colony_id;
        return Finish(e,watch,"outcome_unknown","original_colony_reference_replaced");
    }
    const bool first=!o.landed;
    o.landed=true;
    const bool firstColonizing=p.colonizing&&!o.colonizing_observed;
    o.colonizing_observed|=p.colonizing;
    o.travelling=false;
    o.colony=p.colony_id;
    if (p.colonizing && p.species_id!=invalid) {
        o.actual_species=p.species_id;
        if(p.species_id!=o.species) o.landing_identity_conflict=true;
        else if(o.landing_work && o.landing_order!=invalid) o.landing_species_observed=true;
    }
    o.construction_target=p.construction_target_id;
    if (first || firstColonizing || o.progress!=p.progress || o.status!="colonizing") ++e.revision;
    o.status="colonizing";
    o.reason.clear();
    o.progress=p.progress;
    if (firstColonizing) {
        auto event=o.Receipt();
        event.update({{"event","colonization_started"},{"urgent",false},{"game_date",date_}});
        Keep(e.events,std::move(event));
    }
    if (p.established && !p.colonizing && p.m3_ready && o.construction_target!=invalid) {
        o.progress=1.0;
        o.objective_achieved=true;
        if (!o.idle_covered) e.initial_idle[o.construction_target]=scope_.hours;
        const bool contributed=direct&&!o.landing_identity_conflict&&p.colony_id==o.colony;
        Finish(e,watch,contributed?"completed":"outcome_unknown",contributed?"":"colony_established_order_completion_unattributed");
    }
}

bool Control::CoverIdle(Id country,const Json& event) {
    if (event.value("event","")!="construction_queue_idle" || !countries_.contains(country)) return false;
    auto& e=countries_.at(country);
    const auto id=Parse(event,"planet_id");
    if (!id) return false;
    if (const auto it=e.initial_idle.find(*id);it!=e.initial_idle.end()) {
        const bool fresh=scope_.hours-it->second<=48;
        e.initial_idle.erase(it);
        return fresh;
    }
    for (auto& [planet,track] : e.planets)
        if (!track.queue.empty() && track.queue.front().construction_target==*id) {
            track.queue.front().idle_covered=true;
            return true;
        }
    return false;
}

Answer Control::Build(Id country,const Json& params,bool military,const std::string& operation,std::uint64_t scope) {
    const auto yard=Parse(params,"starbase_id"), design=Parse(params,"design_id"), species=Parse(params,"species_id");
    const auto has_token=params.contains("build_token"), has_role=params.contains("ship_role");
    if (has_role && (!military||!params.at("ship_role").is_string()||params.at("ship_role")==""||
        !colonizer_build::StandardHull(colonizer_build::OrdinaryClass(params.at("ship_role").get_ref<const std::string&>()))))
        return Failure("invalid_request","invalid_ship_role");
    const auto role=params.value("ship_role","");
    const auto cls=colonizer_build::OrdinaryClass(role);
    if (!yard || !design || (military ? params.contains("species_id") : !species) ||
        params.size() != (military ? 2u : 3u) + has_token + has_role)
        return Failure("invalid_request","missing_build_parameters");
    std::string token;
    if (has_token) {
        if (!params["build_token"].is_string()) return Failure("invalid_request","invalid_build_token");
        token=params["build_token"].get<std::string>();
        if (token.empty() || token.size()>64 ||
            token.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_.-")!=std::string::npos)
            return Failure("invalid_request","invalid_build_token");
    }
    const auto owner=engine::Resolve(scope_.base,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    if (!ValidCountry(country,owner) || !(military ? colonizer_build::MilitaryAvailable(scope_.base) :
        colonizer_build::Available(scope_.base)))
        return Failure("unavailable_action",military ? "military_ship_build_unavailable" : "colony_ship_build_unavailable");
    auto& e=countries_[country];
    if (e.country && e.country!=owner) return Failure("session_changed","country_changed");
    e.country=owner;
    const auto repeat=[](Json data) -> Answer {
        data["deduplicated"]=true;
        return {data.value("status","")=="outcome_unknown"?"outcome_unknown":"ok",std::move(data)};
    };
    // A token identifies a single explicit order, never an entire yard. Keep
    // its small tombstone after the bounded terminal receipt log rolls over.
    if (has_token) {
        if (const auto saved=e.build_tokens.find(token); saved!=e.build_tokens.end()) {
            const auto& prior=saved->second;
            if (prior.yard!=*yard || prior.design!=*design || prior.species!=species.value_or(invalid) || prior.ordinaryClass!=cls)
                return Failure("invalid_request","build_token_conflict");
            if (const auto it=e.builds.find(prior.order); it!=e.builds.end()) return repeat(it->second.receipt);
            for (const auto& row:e.terminal) if (row.contains("build_token") && row["build_token"]==token)
                return repeat(row);
            return repeat({{"order_id",prior.order},{"build_token",token},{"country_id",country},
                {"status",prior.unresolved?"outcome_unknown":prior.cancelled?"cancelled":prior.interrupted?"interrupted":"completed"},
                {"do_not_retry",true},{"receipt_expired",true}});
        }
    } else {
        for (const auto& [_,task]:e.builds)
            if (task.engine.starbase==*yard && task.engine.design==*design &&
                task.engine.species==species.value_or(invalid) && task.engine.ordinaryClass==cls) {
                // Compare the effective native design too. A current ref may
                // differ from the stale requested ref after a legal rebind.
                if(!task.token.empty())
                    return Failure("invalid_request","pending_ship_build_requires_original_token");
                return repeat(task.receipt);
            }
    }
    std::optional<std::vector<Id>> eligible;
    if (!military) {
        const auto rules=colonization::EmpireRules(scope_.base,country);
        if (!rules.colonization.value_or(false)) return Failure("unavailable_action",rules.colonization_reason);
        eligible=colonization::ListSpecies(scope_.base,country);
        if (!eligible) return Failure("unavailable_action","species_list_unavailable");
    }
    if (!ValidCountry(country,owner)) return Failure("session_changed","country_changed");
    const auto order_id=++sequence_;
    auto& task=e.builds.try_emplace(order_id).first->second;
    task.token=token;task.operation=operation;task.scope=scope;
    if (has_token) e.build_tokens.emplace(token,BuildToken{order_id,*yard,*design,species.value_or(invalid),cls});
    auto& data=task.receipt;
    if (has_token) data["build_token"]=token;
    if (has_role) data["ship_role"]=role;
    const auto result=military ? colonizer_build::SubmitMilitary(scope_.base,country,*yard,*design,task.engine,data,role)
        : colonizer_build::Submit(scope_.base,country,*eligible,*yard,*design,*species,task.engine,data);
    if (result!="ok" && result!="outcome_unknown") {
        auto failure=std::move(data);
        e.builds.erase(order_id);
        if (has_token) e.build_tokens.erase(token);
        return {result,std::move(failure)};
    }
    if (result=="ok" || task.engine.observed) task.metrics.Submitted();
    if (result=="outcome_unknown") task.metrics.Uncertain();
    if (has_token) data["build_token"]=token;
    data.update({{"order_id",order_id},{"country_id",country},{"action",military?"build_military_ship":"build_colony_ship"},
        {"accepted_date",date_},{"status",result=="ok"?"queued":"outcome_unknown"}});
    ++e.revision;
    return {result,data};
}

// Release the exact launch watch after a verified cancellation. Neither a
// missing order nor a later ship of the same design identifies this item.
void Control::CancelBuild(Id country,std::uint64_t scope,Id item,const std::string& cancellation,Json& result){
    if(!scope||item==invalid||cancellation.empty()||!result.contains("effect")||
       result.value("action","")!="cancel_queue"||!result.value("execution_verified",false)||
       !result.value("cancellation_confirmed",false)||!result.value("full_queue_transition_verified",false))return;
    const auto& effect=result.at("effect");
    if(!effect.value("completed",false)||!effect.contains("before")||!effect.contains("after"))return;
    const auto& before=effect.at("before");
    const auto& after=effect.at("after");
    const auto queue=before.value("queue_id",invalid);
    if(queue==invalid||after.value("queue_id",invalid)!=queue||!before.value("item_exists",false)||
       after.value("item_exists",true)||before.value("queue_item_id",invalid)!=item||after.value("queue_item_id",invalid)!=item||
       result.value("queue_item_id",invalid)!=item)return;
    const auto it=countries_.find(country);
    if(it==countries_.end()||!ValidCountry(country,it->second.country))return;
    auto& e=it->second;
    auto original=e.builds.end();
    for(auto p=e.builds.begin();p!=e.builds.end();++p){
        const auto& task=p->second;
        const auto& o=task.engine;
        if(o.country!=country||o.item!=item||o.queue!=queue||o.conflict||!o.observed||!o.submitted||
           o.ship!=invalid||colonizer_build::Launched(o.launch)||task.operation.empty()||task.scope!=scope||task.operation==cancellation)continue;
        if(original!=e.builds.end())return;
        original=p;
    }
    if(original==e.builds.end())return;
    auto& task=original->second;
    auto row=task.receipt;
    if(row.value("queue_id",invalid)!=queue||row.value("queue_item_id",invalid)!=item)return;
    result["original_operation_id"]=task.operation;
    row.update({{"status","cancelled"},{"operation_id",task.operation},{"cancel_operation_id",cancellation},
        {"country_id",country},{"game_date",date_},{"urgent",true},{"delivery_confirmed",false},
        {"completion_confirmed",false},{"cancellation_confirmed",true},{"do_not_retry",true},
        {"readback_confirmed",false},{"event",task.engine.military?"ship_cancelled":"colony_ship_cancelled"}});
    row.erase("reason");
    for(auto k:{"refund_confirmed","refund_matches_reserved","refund_raw","refund_step"})
        if(result.contains(k))row[k]=result.at(k);
    if(!task.token.empty())e.build_tokens.at(task.token).cancelled=true;
    task.metrics.Finish("cancelled");
    Keep(e.terminal,Json(row));Keep(e.events,std::move(row));
    e.builds.erase(original);++e.revision;
}

void Control::ReconcileBuilds(Empire& e) {
    for (auto it=e.builds.begin();it!=e.builds.end();) {
        auto& task=it->second;
        auto& row=task.receipt;
        Json update=Json::object();
        auto state=colonizer_build::Reconcile(scope_.base,task.engine,update);
        // This deadline is only for a previously seen item absent from a
        // fully readable queue. A long build, pause or failed read cannot
        // time out. Losing the witness does not imply a cancellation.
        if(state=="queued"||state=="completed")task.missingSince=invalid;
        if(state=="outcome_unknown"&&update.value("queue_item_missing",false)&&
           !colonizer_build::Launched(task.engine.launch)&&scope_.hours!=invalid){
            if(task.missingSince==invalid||task.missingSince>scope_.hours)task.missingSince=scope_.hours;
            if(scope_.hours-task.missingSince>=24){
                row.update(update);
                row.update({{"status","outcome_unknown"},{"reason","item_gone_without_native_delivery_or_cancellation"},
                    {"missing_since_hours",task.missingSince},{"delivery_observation_ended",true},{"game_date",date_},
                    {"delivery_confirmed",false},{"completion_confirmed",false},{"readback_confirmed",false},
                    {"urgent",true},{"do_not_retry",true}});
                if(!task.token.empty())e.build_tokens.at(task.token).unresolved=true;
                task.metrics.Finish("outcome_unknown");
                Keep(e.terminal,Json(row));
                if(!task.operation.empty())row["operation_id"]=task.operation;
                row["event"]=task.engine.military?"ship_outcome_unknown":"colony_ship_outcome_unknown";
                Keep(e.events,std::move(row));
                it=e.builds.erase(it);++e.revision;
                continue;
            }
        }
        // A transient read failure is not a receipt. Until a native queue
        // witness or final delivery arrives, keep the previous uncertainty
        // and its reason on token replay, snapshots and the operation ledger.
        if(state=="awaiting_readback" && row.value("status","")=="outcome_unknown") {
            ++it;
            continue;
        }
        if (state=="completed" && (task.engine.ship==invalid || task.engine.fleet==invalid ||
            !e.delivered_ships.insert(task.engine.ship).second)) {
            state="outcome_unknown";
            update={{"reason","delivery_identity_conflict"},{"delivery_confirmed",false}};
        }
        if (task.engine.observed || state=="queued" || state=="completed") task.metrics.Submitted();
        if (state=="outcome_unknown") task.metrics.Uncertain();
        if (state=="completed") row.erase("reason");
        if (update.is_object()) row.update(update);
        const auto prior=row.value("status","");
        if (prior!=state) ++e.revision;
        row["status"]=state;
        if(prior!=state && (state=="outcome_unknown" || (state=="queued"&&task.engine.observed))) {
            auto edge=row;
            if(!task.operation.empty())edge["operation_id"]=task.operation;
            const bool queued=state=="queued";
            edge.update({{"event",std::string(task.engine.military?"ship_":"colony_ship_")+state},
                {"game_date",date_},{"accepted",queued?Json(true):Json(nullptr)},
                {"delivery_confirmed",false},{"urgent",!queued},{"do_not_retry",true}});
            Keep(e.receipts,std::move(edge));
        }
        if (state!="completed" && state!="interrupted") { ++it; continue; }
        task.metrics.Finish(state);
        row["game_date"]=date_;
        row["fleet_id"]=OptionalId(task.engine.fleet);
        row["ship_id"]=OptionalId(task.engine.ship);
        Keep(e.terminal,Json(row));
        if (!task.token.empty()) e.build_tokens.at(task.token).interrupted=state=="interrupted";
        if(!task.operation.empty())row["operation_id"]=task.operation;
        row["urgent"]=true;
        row["event"]=task.engine.military ? (state=="completed"?"ship_completed":"ship_interrupted") :
            (state=="completed"?"colony_ship_completed":"colony_ship_interrupted");
        Keep(e.events,std::move(row));
        it=e.builds.erase(it);
    }
}

void Control::Reconcile() {
    if (!scope_.Live()) return;
    bool changed{};
    for (auto it = countries_.begin(); it != countries_.end();) {
        auto& empire = it->second;
        if (!ValidCountry(it->first, empire.country)) {
            if (!scope_.Live()) return;
            // Losing authority suspends all writes. It does not prove that
            // the previous submitted order or token has ceased to exist.
            if (!empire.fleets.empty() || !empire.assignments.empty() || empire.military || empire.shipbuilding ||
                empire.diplomacy || empire.domains.Any() || empire.expansion || empire.exploration || empire.special ||
                empire.colonization_hold || empire.build_hold) {
                Invalidate();
                ReleaseLocal(empire);
                changed=true;
            } else {
                for (auto& [_,watch]:empire.planets)
                    for (auto& o:watch.queue) o.empty_since.reset();
            }
            ++it;
            continue;
        }
        for (auto q = empire.fleets.begin(); q != empire.fleets.end();) {
            auto& track = q->second;
            if (!track.queue.empty()) Step(empire, track);
            if (track.queue.empty()) {
                q = empire.fleets.erase(q);
                changed = true;
            } else ++q;
        }
        for (auto w=empire.planets.begin();w!=empire.planets.end();) {
            auto& watch=w->second;
            Settle(empire,watch,colonization::ReadPlanet(scope_.base,it->first,w->first));
            if (watch.queue.empty()) w=empire.planets.erase(w);
            else ++w;
        }
        std::erase_if(empire.consumed,[&](const auto& entry){return scope_.hours-entry.second.hours>48;});
        std::erase_if(empire.initial_idle,[&](const auto& entry){return scope_.hours-entry.second>48;});
        ObserveTransit(empire);
        ObserveSpecial(empire);
        ReconcileBuilds(empire);
        if ((empire.colonization_hold || empire.build_hold || empire.expansion || empire.exploration) &&
            empire.last_rules_check!=scope_.hours/24) {
            empire.last_rules_check=scope_.hours/24;
            const auto rules=colonization::EmpireRules(scope_.base,it->first);
            // Suspend guards on unknown evidence without erasing the user's intent.
            auto refresh=[&](bool& flag,std::optional<bool> result) {
                if (flag!=result.value_or(false)) {flag=!flag;changed=true;++empire.revision;}
            };
            refresh(empire.colony_allowed,rules.colonization);
            refresh(empire.outpost_allowed,rules.outpost);
            refresh(empire.science_allowed,rules.science);
            if (rules.colonization==false && (empire.colonization_hold || empire.build_hold)) {
                empire.colonization_hold=empire.build_hold=false;
                std::erase_if(empire.assignments,[](const auto& a){return a.second.colonizer;});
                changed=true;
                ++empire.revision;
            }
            if (empire.expansion && rules.outpost==false) {
                empire.expansion=false;
                std::erase_if(empire.assignments,[](const auto& a){return a.second.constructor;});
                changed=true;
                ++empire.revision;
            }
        }
        for (auto& [fleet, signal] : empire.evidence) {
            const auto bits = signal->seen.load() & ~signal->published;
            if (!bits) continue;
            for (const auto bit : {1u,2u,4u}) if (bits & bit) {
                Keep(empire.events, Json{{"event","fleet_lifecycle_blocked"},{"urgent",false},
                    {"fleet_id",fleet},{"country_id",it->first},{"game_date",date_},{"source","native_ai"},
                    {"action",bit==1?"disband_ship":bit==2?"disband_fleet":"reassign_ship"}});
            }
            signal->published |= bits;
            ++empire.revision;
        }
        if (RefreshManaged(it->first, empire)) changed = true;
        ++it;
    }
    if (changed) Publish();
}

// Confirmation of a previously uncertain native queue and replacement
// cancellation are ledger transitions. They do not wake an idle Goal.
Json Control::DrainReceipts(Id country) {
    Json out=Json::array();
    auto it=countries_.find(country);
    if(it!=countries_.end() && ValidCountry(country,it->second.country)){
        auto& q=it->second.receipts;
        while(!q.empty()){out.push_back(std::move(q.front()));q.pop_front();}
    }
    return out;
}
Json Control::Drain(Id country) {
    Json events = Json::array();
    if (auto it = countries_.find(country); it != countries_.end() && ValidCountry(country, it->second.country)) {
        auto& pending = it->second.events;
        while (!pending.empty()) {
            events.push_back(std::move(pending.front()));
            pending.pop_front();
        }
    }
    return events;
}

void Control::Describe(Id country, Json& page) const {
    const auto it = countries_.find(country);
    const auto* empire = it != countries_.end() && ValidCountry(country, it->second.country) ? &it->second : nullptr;
    if (page.contains("fleets")) for (auto& row : page.at("fleets")) {
        const auto fleet = row.at("fleet_id").get<Id>();
        const auto* track = empire && empire->fleets.contains(fleet) ? &empire->fleets.at(fleet) : nullptr;
        row["dsh_locked"] = track && !track->queue.empty();
        const auto* a = empire && empire->assignments.contains(fleet) ? &empire->assignments.at(fleet) : nullptr;
        const bool held=empire && empire->military && row.value("role","")=="military";
        row["dsh_managed"] = held || (a && a->managed);
        row["management_source"] = held?"domain":!a ? "native" : a->explicit_choice ? "fleet_override" : "domain";
        row["dsh_orders"] = Json::array();
        if (track) for (const auto& order : track->queue) row["dsh_orders"].push_back(order.Receipt());
        if (empire) for (const auto& [_,watch]:empire->passive_fleet)
            for (const auto& order:watch.queue) if (row.at("fleet_id")==order.fleet)
                row["passive_fleet_orders"].push_back(order.Receipt());
        if (empire) for (const auto& [_,watch]:empire->passive_special)
            for (const auto& order:watch.queue) if (row.at("fleet_id")==order.fleet)
                row["passive_special_orders"].push_back(order.Receipt());
    }
    auto& colony_orders=page["colonization_orders"]=Json::array();
    auto& build_orders=page["colony_ship_orders"]=Json::array();
    auto& military_orders=page["military_ship_orders"]=Json::array();
    if (empire) {
        auto add=[&](const auto& entries) {
            for (const auto& [_,t] : entries) for (const auto& o : t.queue) if (o.colonize) {
                colony_orders.push_back(o.Receipt());
                if (page.contains("options")) for (auto& row : page.at("options"))
                    if (row.contains("planet_id") && row.at("planet_id")==o.planet) {
                        row["colonization_mission"]=true;
                        row["order_id"]=o.id;
                    }
            }
        };
        add(empire->fleets);
        add(empire->planets);
        for (const auto& [_,b] : empire->builds)
            (b.engine.military ? military_orders : build_orders).push_back(b.receipt);
    }
    page["terminal_orders"] = empire ? Json(empire->terminal) : Json::array();
    page["fleet_revision"] = Revision(country);
}

std::uint64_t Control::Revision(Id country) const {
    const auto it = countries_.find(country);
    return it == countries_.end() ? 0 : it->second.revision;
}
} // namespace ai_player::fleets
