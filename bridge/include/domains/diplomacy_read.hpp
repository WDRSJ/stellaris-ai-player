#pragma once

#include "sdk/access.hpp"

namespace ai_player::diplomacy {
namespace relations {
using Address = std::uintptr_t;
using Id = std::uint32_t;
namespace field = sdk::ent::CRelation;

inline Address Country(Address base, Id id) noexcept {
    return engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,id);
}

struct Contact {
    Address relation{};
    Id target{engine::InvalidId};
    std::uint32_t flags{};
    bool Communicated() const noexcept { return (flags & 8) != 0; } // 717476..717492, token 3417
    bool FirstContact() const noexcept { return (flags & 0x10000) != 0; } // 716CDD..716CED, token 2E18
};

struct List {
    Address data{};
    Id count{};

    bool Open(Address country) noexcept {
        // CCountryRelationsManager::Serialize BC7DB4 and BC7DD0. +20 is
        // capacity. Its unused entries do not constitute valid contacts.
        const auto manager = country + sdk::ent::CCountry::relations_manager;
        return country && engine::Read(manager+0x24,count) && count <= 65536 &&
            engine::Read(manager+0x18,data) && (!count || data);
    }

    bool Stable(Address country) const noexcept {
        List after;
        return after.Open(country) && after.count==count && after.data==data;
    }

    // Slots can be empty. Validate only the owner's view of the relation,
    // never inspecting another empire's foreign affairs or intel manager.
    Contact At(Id index, Id owner) const noexcept {
        if (index>=count) return {};
        auto rel=engine::Pointer(data+index*sizeof(Address));
        Id from{}, target{}, flags{};
        if (!rel || !engine::Read(rel+field::owner,from) || from!=owner ||
            !engine::Read(rel+field::country,target) || target==engine::InvalidId || target==owner ||
            !engine::Read(rel+field::communications,flags)) return {};
        return {rel,target,flags};
    }
};
} // namespace relations

// Required in addition to the native action validator for operations on
// known empires. No name, type, numeric slot or first-contact shortcut.
inline bool Known(std::uintptr_t base, std::uint32_t country_id, std::uint32_t target_id) noexcept {
    if (country_id==target_id || target_id==engine::InvalidId) return false;
    const auto country=relations::Country(base,country_id);
    relations::List contacts;
    if (!contacts.Open(country)) return false;
    auto found=contacts.count;
    for (std::uint32_t i=0;i<contacts.count;++i) {
        const auto row=contacts.At(i,country_id);
        if (row.target!=target_id) continue;
        if (!row.Communicated() || found!=contacts.count) return false;
        found=i;
    }
    if (found==contacts.count || !contacts.Stable(country)) return false;
    const auto check=contacts.At(found,country_id);
    return check.target==target_id && check.Communicated() &&
        relations::Country(base,country_id)==country && relations::Country(base,target_id);
}
} // namespace ai_player::diplomacy
