#include "domains/system_restrictions.hpp"
#include "domains/system_restriction_action.hpp"
#include "core/p0_business.hpp"
#include "domains/empire_settings.hpp"
#include "domains/auto_research_action.hpp"
#include <array>
#include <cstring>
#include <iostream>
#include <stdexcept>

namespace {
using ai_player::space::SystemRestrictions;
using Id = std::uint32_t;
using Address = std::uintptr_t;
using J = nlohmann::json;

void check(bool result, const char* message) {
    if (!result) throw std::runtime_error(message);
}

struct Fixture {
    std::array<std::byte, 0x2C20> actor{};
    std::array<Id, 3> refs{0x1000007u, 0u, 8u};
    Fixture() {
        write(0x20, Id{17});
        write(0x2C10, reinterpret_cast<Address>(refs.data()));
        write(0x2C1C, Id{3});
    }
    template<class T> void write(std::size_t offset, T value) {
        check(offset + sizeof(value) <= actor.size(), "bad test layout");
        std::memcpy(actor.data() + offset, &value, sizeof(value));
    }
    SystemRestrictions read(Id empire = 17) const {
        return {reinterpret_cast<Address>(actor.data()), empire};
    }
};
J row(const SystemRestrictions& snapshot, Id id, bool known = true, Id empire = 17) {
    J data{{"system_id", id}, {"reachable", true}};
    snapshot.describe(data, empire, id, known);
    return data;
}
void unknown(const SystemRestrictions& snapshot) {
    check(row(snapshot, 0).at("restricted_by_empire").is_null(), "bad read reported a known answer");
}
}

namespace {
template<std::size_t N> struct Block {
    std::array<std::byte, N> data{};
    Address address() const {return reinterpret_cast<Address>(data.data());}
    template<class T> void write(std::size_t at, T value) {
        check(at + sizeof(value) <= N, "database fixture overrun");
        std::memcpy(data.data() + at, &value, sizeof(value));
    }
};
struct Database {
    Block<0x48> db;
    Database() {
        db.write(0x18, db.address() + 0x28);
        db.write(0x20, Id{2});
    }
    void add(Id slot, Address object) {db.write(0x30 + 16 * slot, object);}
};
// Exercise the same receipt storage, recent list, exact lookup and duplicate
// response used after a binding is released. Inputs come from Transition and
// the paired reconciler, not a second implementation of the setting.
void originalOrder(const J& args, const J& local, const J& dual) {
    namespace m = ai_player::m56;
    const bool system = args.at("action") == "set_system_restriction";
    const auto previous = system ? "previous_restricted" : "previous_enabled";
    const auto preserved = system ? "other_restrictions_preserved" : "other_areas_preserved";
    const auto target = system ? "system_id" : "area";
    const auto value = system ? "restricted" : "enabled";
    for (bool paired : {false,true}) {
        m::Operations ledger;
        ledger.bind("synthetic");
        const std::string actor = paired ? "p0-owner" : "solo-owner";
        const std::string id = "original", method = "set_domain_control";
        J request = args;
        if (paired) request.update({{"p0",true},{"country_id",local.at("country_id")},{"confirm",true}});
        check(!ledger.begin(id,actor,method,request), "register setting order");
        J pending{{"submitted",false}};
        ledger.finish(id,"pending",pending);
        const auto early = ledger.list(actor,id).at("operations").at(0);
        check(!early.contains(previous) && !early.contains(preserved) && !early.contains("restricted"),
              "request cannot prove a setting transition");
        J result = paired ? dual : local;
        result["submitted"] = true;
        if (paired) result["execution_verified"] = true;
        ledger.finish(id,"completed",result);
        const auto exact = ledger.list(actor,id).at("operations").at(0);
        const auto recent = ledger.list(actor).at("operations").at(0);
        const auto duplicate = ledger.previous(id,actor,method,request);
        check(duplicate && m::yes(*duplicate,"deduplicated"), "duplicate setting order");
        for (const auto key : {"action",target,value,previous,preserved,"completion_scope","completion_confirmed","readback_confirmed"}) {
            if (!exact.contains(key) || exact.at(key) != local.at(key))
                throw std::runtime_error(std::string("missing or changed setting receipt field ") + key);
            check(recent.at(key) == exact.at(key) && duplicate->at(key) == exact.at(key), "setting projections disagree");
        }
        if (paired) check(exact.at("effect") == local && exact.at("paired_action") == args, "paired setting evidence changed");
        check(ledger.list("other-owner",id).at("operation_count") == 0, "foreign setting order");
    }
}
void restrictionResults() {
    namespace action = ai_player::system_restriction;
    namespace native = sdk::cmd::toggle_restricted_system_command;
    namespace orders = ai_player::m56::missions;
    // Each side reads its own synthetic country and serialized fields. Only
    // the game-provided command bytes and external array mutation are fixtures.
    const auto execute = [&](bool restrict, bool swap) {
        Fixture game;
        Block<native::kSize> command;
        Block<16> table, system;
        const auto base = table.address() - native::kVtableRva;
        command.write(0, table.address());
        command.write(native::country, Id{17});
        command.write(native::system, Id{0});
        command.write(native::setting, std::uint8_t(restrict));
        J args;
        check(action::Decode(base,17,command.address(),args) && action::Valid(args) &&
              args == action::Arguments(0,restrict), "native setting fields");
        J malformed = args;
        malformed["system_id"] = UINT32_MAX;
        check(!action::Valid(malformed), "sentinel system");
        malformed = args; malformed["restricted"] = 1;
        check(!action::Valid(malformed), "nonboolean setting");
        malformed = args; malformed["commit"] = false;
        check(!action::Valid(malformed), "uncommitted setting");
        malformed = args; malformed["country_id"] = 17;
        check(!action::Valid(malformed), "foreign command field");
        check(!action::Decode(base,18,command.address(),malformed), "wrong country");
        command.write(native::setting, std::uint8_t{2});
        check(!action::Decode(base,17,command.address(),malformed), "invalid native bool");
        const auto state = [&](bool selected) {
            game.refs = {0x1000007u, 8u, 0u};
            if (swap) std::swap(game.refs[0],game.refs[1]);
            game.write(0x2C1C, Id(selected ? 3 : 2));
            return action::State{reinterpret_cast<Address>(game.actor.data()), system.address(), game.read()};
        };
        const auto before = state(!restrict);
        const auto after = state(restrict);
        J result = J::object();
        check(!action::Transition(17,args,before,before,result), "no setting change");
        check(!action::Transition(18,args,before,after,result), "wrong country readback");
        auto unrelated = after;
        game.refs[0] = 9;
        unrelated.restrictions = game.read();
        check(!action::Transition(17,args,before,unrelated,result), "unrelated restriction changed");
        auto changed = after;
        changed.object = table.address();
        check(!action::Transition(17,args,before,changed,result), "reused system slot");
        check(action::Transition(17,args,before,after,result), "exact restriction change");
        result.update({{"observed",true},{"step",40u},{"hours",80u}});
        return J{{"country_id",17u},{"method","set_domain_control"},{"paired_action",args},{"effect",result}};
    };
    for (bool desired : {false,true}) {
        const auto host = execute(desired,false), peer = execute(desired,true);
        auto request = action::Arguments(0,desired);
        request.update({{"country_id",17u},{"p0",true},{"confirm",true}});
        J receipt = J::object();
        check(orders::effectReceipt(host,peer,request,receipt) && receipt.at("completion_confirmed") == true &&
              receipt.at("restricted") == desired, "dual restriction evidence");
        originalOrder(host.at("paired_action"),host.at("effect"),receipt);
        auto conflict = peer;
        conflict["effect"]["restricted"] = !desired;
        check(!orders::effectReceipt(host,conflict,request,receipt), "disagreeing peer");
        for (auto key : {"previous_restricted","other_restrictions_preserved","system_id","country_id","step","hours",
                         "readback_confirmed","completion_confirmed","completion_scope"}) {
            auto damaged = peer;
            damaged.at("effect").erase(key);
            check(!orders::effectReceipt(damaged,damaged,request,receipt), "incomplete dual restriction evidence");
        }
        request["system_id"] = 0x1000000u;
        check(!orders::effectReceipt(host,peer,request,receipt), "request refers to a new generation");
    }
}
void automaticTransitions() {
    namespace ar = ai_player::auto_research;
    namespace orders = ai_player::m56::missions;
    const J legacy{{"domain","research"},{"enabled",false}};
    check(ai_player::m56::fields(legacy) == legacy, "legacy control projection changed");
    const J oldOrder{{"action","auto_research"},{"enabled",false},{"area","physics"},
        {"completion_scope","auto_research"},{"readback_confirmed",true},{"completion_confirmed",true}};
    check(ai_player::m56::fields(oldOrder) == oldOrder, "invented previous value on an old receipt");
    orders::ActionProfiles host, peer;
    constexpr auto method = "set_domain_control";
    for (auto verb : {"auto_research","set_system_restriction"}) {
        const auto adapter = orders::adapter(method);
        const auto need = orders::required(method,{{"action",verb}});
        const auto offered = orders::supportedActions(method,need);
        check(need != adapter && std::count(offered.begin(),offered.end(),verb) == 1, "missing setter profile");
        const auto incomplete = orders::supportedActions(method,adapter);
        check(std::find(incomplete.begin(),incomplete.end(),verb) == incomplete.end(), "missing domain permission");
        host.set(verb);
        check(!host.common({{"action_profiles",peer.words}}).allows(method,verb), "one-sided setter");
        peer.set(verb);
        check(host.common({{"action_profiles",peer.words}}).allows(method,verb), "shared setter");
    }
    for (std::uint8_t i = 0; i < 3; ++i) for (const bool desired : {true, false}) {
        J result = J::object(), request = ar::Arguments(i, desired);
        ar::State before{1, {true, false, true}};
        before.enabled[i] = !desired;
        auto after = before;
        after.enabled[i] = desired;
        check(ar::Transition(0, request, before, after, result) && result.at("previous_enabled") == !desired &&
            result.at("enabled") == desired && result.at("other_areas_preserved") == true, "automation readback");
        result.update({{"observed",true},{"step",40u},{"hours",80u}});
        auto side = J{{"country_id",0u},{"method",method},{"paired_action",request},{"effect",result}};
        J receipt = J::object();
        check(orders::effectReceipt(side,side,request,receipt) && receipt.at("area") == ar::Areas[i] &&
              receipt.at("enabled") == desired, "dual automation evidence");
        originalOrder(request,result,receipt);
        side["effect"]["other_areas_preserved"] = false;
        check(!orders::effectReceipt(side,side,request,receipt), "automation changed sibling");
        check(!ar::Transition(0, request, after, after, result), "unchanged automation");
        after.enabled[(i + 1) % 3] = !after.enabled[(i + 1) % 3];
        check(!ar::Transition(0, request, before, after, result), "sibling changed");
        request["enabled"] = 1;
        check(!ar::Area(request), "numeric enable");
        request = ar::Arguments(i, desired);
        request["domain"] = "research";
        check(!ar::Area(request), "legacy domain on native action");
    }
}

void empireSettings() {
    automaticTransitions();
    namespace settings = ai_player::empire_settings;
    Block<0x3620> actor;
    actor.write(0x20, Id{0});
    actor.write(0x1ab0, actor.address());
    for (unsigned i = 0; i < 8; ++i) {
        actor.write(0x1aa8, static_cast<std::uint8_t>(0xf8 | i));
        const settings::AutoResearch flags(actor.address(), 0);
        for (unsigned j = 0; j < 3; ++j)
            check(flags.enabled(j) == ((i & (1u << j)) != 0), "incorrect automation bit");
        check(!flags.enabled(3).has_value(), "invalid area");
    }
    check(!settings::AutoResearch(actor.address(),1).enabled(0), "foreign research");
    actor.write(0x1ab0, Address{0});
    check(!settings::AutoResearch(actor.address(),0).enabled(1), "status missing backlink");
    check(!settings::AutoResearch(0,0).enabled(2), "null research");

    // Real Resolve and OwnFleet, synthetic 4.6.2 reference tables.
    Block<0x3000> tables;
    const auto base = tables.address() - 0x3357ba0;
    Database actors, fleets, models, ports, hulls;
    tables.write(0x335a1e8 - 0x3357ba0, actors.db.address());
    tables.write(0, fleets.db.address());
    tables.write(0x335a290 - 0x3357ba0, models.db.address());
    tables.write(0x335a1f8 - 0x3357ba0, ports.db.address());
    tables.write(0x335a1c8 - 0x3357ba0, hulls.db.address());
    Block<0x450> fleet, parent;
    Block<0x90> model;
    Block<0x898> station;
    Block<0x1000> ship;
    actors.add(0, actor.address());
    fleets.add(0, fleet.address());
    fleets.add(1, parent.address());
    models.add(0, model.address());
    ports.add(0, station.address());
    hulls.add(0, ship.address());
    constexpr Id ref = 0x1000000;
    fleet.write(0x30, Id{0});
    fleet.write(0x3d0, ref);
    parent.write(0x30, Id{1});
    parent.write(0x320, parent.address() + 0x400);
    parent.write(0x32c, Id{1});
    model.write(0x08, ref);
    model.write(0x88, Id{0});
    model.write(0x70, ref);
    model.write(0x74, Id{2});
    station.write(0x08, ref);
    station.write(0x98, Id{0});
    station.write(0x890, station.address());
    ship.write(0x18, Id{0});
    ship.write(sdk::ent::CShip::fleet, Id{1});
    const auto home = [&]() {return settings::HomeStarbase(base, 0, 0, ref);};
    check(home() == ref, "controlled own home base");
    model.write(0x74, Id{1});
    check(home() == UINT32_MAX, "planet ID interpreted as station");
    model.write(0x74, Id{2});
    model.write(0x18, Id{2});
    check(home() == UINT32_MAX, "deleted template");
    model.write(0x18, Id{0});
    model.write(0x88, Id{1});
    check(home() == UINT32_MAX, "unrelated template");
    model.write(0x88, Id{0});
    station.write(8, Id{0});
    check(home() == UINT32_MAX, "reused starbase reference");
    station.write(8, ref);
    parent.write(0x448, Id{1});
    check(home() == UINT32_MAX, "foreign-controlled starbase");
    parent.write(0x448, Id{0});
    parent.write(0x44c, Id{1});
    check(home() == UINT32_MAX, "foreign-owned starbase");
    parent.write(0x44c, Id{0});
    parent.write(0x32c, Id{2});
    check(home() == UINT32_MAX, "duplicate station");
    parent.write(0x32c, Id{1});
    check(home() == ref, "restored ownership");
    Database cases;
    tables.write(0x335a230 - 0x3357ba0, cases.db.address());
    Block<0xf0> archive;
    Block<24> group;
    Block<4> rack, store;
    Block<0x1a8> displayed, stored;
    actor.write(0x2f78, archive.address());
    archive.write(0x28, group.address());
    archive.write(0x34, Id{1});
    group.write(8, rack.address());
    group.write(20, Id{1});
    archive.write(0x40, store.address());
    archive.write(0x4c, Id{1});
    archive.write(0xe8, Id{1});
    cases.add(0, displayed.address());
    cases.add(1, stored.address());
    rack.write(0, ref);
    store.write(0, Id{1});
    displayed.write(0x10, ref);
    displayed.write(0x19, std::uint8_t{1});
    displayed.write(0x28, Address{37});
    stored.write(0x10, Id{1});
    stored.write(0x28, Address{39});
    const auto catalog = [&]() { return settings::ArchiveIndex(base, actor.address(), 0, archive.address()); };
    auto snapshot = catalog();
    check(snapshot.automaticPurchases() == true, "auto-buy flag");
    check(snapshot.find(37) && !snapshot.find(37)->stored && snapshot.find(37)->activated &&
          snapshot.find(37)->id == ref, "displayed exhibit");
    check(snapshot.find(39) && snapshot.find(39)->stored && !snapshot.find(39)->activated &&
          snapshot.find(39)->id == 1, "stored exhibit");
    check(!snapshot.find(38), "unknown definition");
    archive.write(0xe8, Id{0});
    check(catalog().automaticPurchases() == false, "disabled auto-buy");
    archive.write(0xe8, Id{2});
    check(!catalog().automaticPurchases(), "unknown setting");
    stored.write(0x28, Address{37});
    check(!catalog().find(37), "ambiguous definition");
    stored.write(0x28, Address{39});
    stored.write(0x1a0, Id{1});
    check(!catalog().find(39), "foreign exhibit");
    stored.write(0x1a0, Id{0});
    stored.write(0x10, ref + 1);
    check(!catalog().find(39), "reused exhibit ID");
    stored.write(0x10, Id{1});
    group.write(20, Id{8193});
    check(!catalog().find(37), "oversized group");
    group.write(20, Id{1});
    actor.write(0x2f78, Address{0});
    check(!catalog().find(37), "foreign archive");
    actor.write(0x2f78, archive.address());
    actor.write(0x361c, Id{1});
    check(!catalog().find(37), "human archive");
    check(home() == UINT32_MAX, "human empire");
}
}

int main() try {
    restrictionResults();
    empireSettings();
    Fixture game;
    const auto before = game.read();
    check(row(before, 0).at("restricted_by_empire") == true, "ID zero");
    check(row(before, 0x1000007u).at("restricted_by_empire") == true, "full ID");
    check(row(before, 7).at("restricted_by_empire") == false, "reused slot");
    check(row(before, 0).at("reachable") == true, "route status changed");
    check(row(before, 0, true, 18).at("restricted_by_empire").is_null(), "wrong empire");
    unknown(game.read(18));
    unknown(SystemRestrictions{0, 17});
    J wrong{{"system_id", 8u}};
    before.describe(wrong, 17, 0, true);
    check(wrong.size() == 1, "wrong row");

    // Two worlds differ only in the hidden ID, which must never be listed.
    game.refs[2] = 9u;
    const auto after = game.read();
    check(row(before, 8, false) == row(after, 8, false) &&
          !row(before, 8, false).contains("restricted_by_empire"), "hidden ID escaped");
    check(row(before, 0) == row(after, 0) && row(before, 7) == row(after, 7), "hidden state changed visible output");
    check(row(before, 8).at("restricted_by_empire") == true &&
          row(after, 8).at("restricted_by_empire") == false, "snapshot stale or retained pointers");

    game.refs[2] = 0u;
    unknown(game.read());
    game.refs[2] = UINT32_MAX;
    unknown(game.read());
    game.write(0x2C1C, Id{65537});
    unknown(game.read());
    game.write(0x2C1C, Id{3});
    game.write(0x2C10, Address{0});
    unknown(game.read());
    game.write(0x2C10, Address{UINTPTR_MAX - 3});
    unknown(game.read());
    game.write(0x2C10, Address{0});
    game.write(0x2C1C, Id{0});
    check(row(game.read(), 0).at("restricted_by_empire") == false, "empty list");
    game.write(0x20, Id{0});
    check(row(game.read(0), 0, true, 0).at("restricted_by_empire") == false, "empire zero");
    std::cout << "system_restrictions: visible scope, restriction and automation transitions, solo and paired original orders, home station and specimens checked\n";
    return 0;
} catch (const std::exception& e) {
    std::cerr << "system_restrictions failed: " << e.what() << '\n';
    return 1;
}
