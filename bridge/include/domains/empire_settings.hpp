#pragma once

#include "core/authority.hpp"
#include <map>

namespace ai_player::empire_settings {
using Address = std::uintptr_t;
using Id = std::uint32_t;
using Byte = std::uint8_t;
namespace ent = sdk::ent;
namespace db = sdk::db;
namespace rt = sdk::rt;
using engine::Read;
using engine::Resolve;
using engine::InvalidId;

inline bool Matches(Address at, Id wanted) noexcept {
    Id actual{};
    return Read(at, actual) && actual == wanted;
}

// 4.6.2 CTechnologyStatus serializer RVA 8FA50C..8FA583 writes tokens
// 3E87, 3E88 and 3E89 from bits 0, 1 and 2 of the same byte. This flag
// records empire settings only. It does not indicate our Hold or authority.
class AutoResearch {
    Byte flags_{};
    bool known_{};
public:
    AutoResearch(Address actor, Id country) noexcept {
        constexpr auto field = ent::CCountry::tech_status;
        static_assert(field == 0x1aa0 && ent::CTechnologyStatus::auto_researching_physics == 8 &&
                      ent::CTechnologyStatus::auto_researching_society == 8 &&
                      ent::CTechnologyStatus::auto_researching_engineering == 8);
        if (!actor || country == InvalidId || actor > UINTPTR_MAX - field - 24) return;
        const auto status = actor + field;
        known_ = Matches(actor + rt::CCountry_id, country) &&
            engine::Pointer(status + 0x10) == actor &&
            Read(status + ent::CTechnologyStatus::auto_researching_physics, flags_) &&
            engine::Pointer(status + 0x10) == actor && Matches(actor + rt::CCountry_id, country);
    }
    std::optional<bool> enabled(unsigned area) const noexcept {
        if (!known_ || area >= 3) return {};
        return (flags_ & (1u << area)) != 0;
    }
};

inline bool OwnedStation(Address base, Id country, Id station) noexcept {
    const auto port = Resolve(base, db::CStarbase, rt::CStarbase_id, station);
    Id ship{}, fleet{};
    if (!port || !engine::Pointer(port + ent::CStarbase::level) ||
        !Read(port + ent::CStarbase::station, ship)) return false;
    const auto object = Resolve(base, db::CShip, rt::CShip_id, ship);
    if (!object || !Read(object + ent::CShip::fleet, fleet) ||
        !authority::OwnFleet(base, country, fleet)) return false;
    const auto owner = Resolve(base, db::CFleet, rt::CFleet_id, fleet);
    if (!owner) return false;
    const auto list = owner + ent::CFleet::ships;
    const auto refs = engine::Pointer(list);
    Id size{}, hits{};
    if (!Read(list + 12, size) || !size || size > 65536 || !refs || refs % alignof(Id) ||
        refs > UINTPTR_MAX - size * sizeof(Id)) return false;
    for (Id i = 0; i < size; ++i) {
        Id member{};
        if (!Read(refs + i * sizeof(Id), member)) return false;
        if (member == ship && ++hits > 1) return false;
    }
    return hits == 1 && engine::Pointer(list) == refs && Matches(list + 12, size) &&
        Matches(object + ent::CShip::fleet, fleet) && Matches(port + ent::CStarbase::station, ship) &&
        authority::OwnFleet(base, country, fleet);
}

// CFleetTemplate serializer F3EFE0 uses a +10h subobject. A14760 reads
// home_base +8 (full reference) and +C (kind). F60BF0 branches to the
// CStarbase database at F60CB4 for kind 2. Never expose alternate targets,
// third-party stations, or infer a home from a fleet's current coordinates.
inline Id HomeStarbase(Address base, Id country, Id fleet, Id model) noexcept {
    constexpr auto home = ent::CFleetTemplate::home_base;
    static_assert(home == 0x68 && ent::CFleetTemplate::fleet == 0x88 && db::CStarbase == 0x335a1f8);
    if (!base || country == InvalidId || model == InvalidId || !authority::OwnFleet(base, country, fleet))
        return InvalidId;
    const auto shipGroup = Resolve(base, db::CFleet, rt::CFleet_id, fleet);
    const auto entry = Resolve(base, db::CFleetTemplate, rt::CFleetTemplate_id, model);
    if (!shipGroup || !entry) return InvalidId;
    const auto linked = [&]() {
        Byte flags{}, kind{};
        return Matches(shipGroup + ent::CFleet::fleet_template, model) &&
            Matches(entry + ent::CFleetTemplate::fleet, fleet) &&
            Read(entry + ent::CFleetTemplate::killed, flags) && !(flags & 2) &&
            Read(entry + home + 12, kind) && kind == 2;
    };
    Id station{};
    if (!linked() || !Read(entry + home + 8, station) || !OwnedStation(base, country, station) ||
        !linked() || !Matches(entry + home + 8, station) ||
        Resolve(base, db::CFleetTemplate, rt::CFleetTemplate_id, model) != entry ||
        !authority::OwnFleet(base, country, fleet)) return InvalidId;
    return station;
}
// The native trade menu returns a set of definitions, not instances.
// Attach location only to a unique owned exhibit already in that menu.
// Never use the recipient's private archive to enrich a trade row.
class ArchiveIndex {
public:
    struct Exhibit {
        Id id;
        bool stored;
        bool activated;
        Id group, slot;
        Byte state;
        Address type;
    };
    const std::map<Id,Exhibit>* slots() const noexcept { return complete_ ? &slots_ : nullptr; }
private:
    std::map<Address, std::optional<Exhibit>> exhibits_;
    std::map<Id,Exhibit> slots_;
    std::optional<bool> autoBuy_;
    bool complete_{};
public:
    ArchiveIndex(Address base, Address actor, Id country, Address inventory) {
        constexpr auto storage = ent::CGrandArchiveCountryModule::storage_slots;
        constexpr auto automatic = ent::CGrandArchiveCountryModule::specimen_management_settings + 8;
        static_assert(storage == 0x40 && automatic == 0xe8 && rt::CExhibit_id == 0x10 &&
                      ent::CExhibit::owner == 0x1a0 && ent::CExhibit::activated == 0x19 &&
                      ent::CExhibit::specimen == 0x20 && db::CExhibit == 0x335a230);
        const auto current = [&]() {
            return authority::Actor(base, country, actor) && engine::Pointer(actor + 0x2f78) == inventory;
        };
        if (!inventory || inventory > UINTPTR_MAX - 0xf0 || !current()) return;
        // 87985D..87987B and 877F6A serialize token 4393 as one byte.
        Byte enabled{};
        if (Read(inventory + automatic, enabled) && enabled < 2) autoBuy_ = enabled != 0;
        unsigned remaining = 8192;
        const auto gather = [&](Address at, bool stored, Id group) {
            const auto data = engine::Pointer(at);
            Id size{};
            if (!Read(at + 12, size) || size > remaining ||
                (size && (!data || data % alignof(Id) || data > UINTPTR_MAX - sizeof(Id) * size))) return false;
            remaining -= size;
            for (Id i = 0; i < size; ++i) {
                Id id{};
                if (!Read(data + sizeof(Id) * i, id)) return false;
                if (id == InvalidId) continue;
                const auto object = Resolve(base, db::CExhibit, rt::CExhibit_id, id);
                if (!object || !Matches(object + ent::CExhibit::owner, country)) return false;
                // 6B69B2..6B6A0D and 87C17B..87C190. Empty slots have no definition.
                const auto type = engine::Pointer(object + ent::CExhibit::specimen + 8);
                Byte state{}, flag{};
                if (!Read(object + ent::CExhibit::exhibit_state, state)) return false;
                if (!Read(object + ent::CExhibit::activated, flag) || flag > 1) return false;
                Exhibit row{id, stored, flag != 0, group, i, state, type};
                if (!slots_.try_emplace(id,row).second) return false;
                if (!type) continue;
                const auto [it, unique] = exhibits_.try_emplace(type,row);
                if (!unique) it->second.reset();
            }
            return engine::Pointer(at) == data && Matches(at + 12, size);
        };
        // 87C0E5..87C136 and 87C32E..87C365 read groups of 24 bytes,
        // each with its own reference array, followed by the storage array.
        const auto groups = engine::Pointer(inventory + 0x28);
        Id count{};
        if (!Read(inventory + 0x34, count) || count > 256 ||
            (count && (!groups || groups % alignof(Address) || groups > UINTPTR_MAX - count * 0x18))) return;
        for (Id i = 0; i < count; ++i)
            if (!gather(groups + i * 0x18 + 8, false, i)) return;
        complete_ = gather(inventory + storage, true, InvalidId) && engine::Pointer(inventory + 0x28) == groups &&
            Matches(inventory + 0x34, count) && current();
    }
    std::optional<Exhibit> find(Address type) const {
        if (!complete_ || !type) return {};
        const auto item = exhibits_.find(type);
        if (item == exhibits_.end()) return {};
        return item->second;
    }
    std::optional<bool> automaticPurchases() const noexcept {return complete_ ? autoBuy_ : std::nullopt;}
};
} // namespace ai_player::empire_settings
