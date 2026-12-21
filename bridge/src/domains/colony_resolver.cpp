#include "domains/colony_resolver.hpp"
#include "sdk/access.hpp"

#include <unordered_map>
#include <unordered_set>
#include <utility>

namespace ai_player::construction {
namespace {
using Id = std::uint32_t;
using engine::InvalidId;
using engine::Read;
using engine::Resolve;
using engine::Pointer;
namespace ent = sdk::ent;
namespace rt = sdk::rt;

std::optional<std::vector<Id>> ZoneReferences(std::uintptr_t owner, std::ptrdiff_t data_offset,
    std::ptrdiff_t count_offset) {
    Id count{};
    if (!owner || !Read(owner + count_offset, count) || count > 16384) return {};
    std::vector<Id> ids(count);
    if (count && !engine::Copy(ids.data(), Pointer(owner + data_offset), count * sizeof(Id))) return {};
    return ids;
}

// Resolve only a colony reference read out of this country's ownership array.
std::string ReadCarrier(std::uintptr_t image, Planet& p) {
    p.colony = Resolve(image, sdk::db::CColony, rt::CColony_id, p.colony_id);
    if (!p.colony) return "colony_reference_unresolved";
    if (!Read(p.colony + ent::CColony::carrier, p.carrier_id)
        || !Read(p.colony + ent::CColony::carrier + sizeof(Id), p.carrier_type))
        return "colony_carrier_unreadable";
    p.planet_id = p.carrier_id;
    if (p.carrier_id == InvalidId) return "colony_carrier_reference_empty";

    // ECB417/ECB446 decode ship/planet as tags 1/0. DEB860 resolves each typed
    // reference using the complete ID at object+18 and returns the carrier subobject.
    if (p.carrier_type == 0) {
        p.planet = Resolve(image, sdk::db::CPlanet, rt::CPlanet_id, p.carrier_id);
        if (!p.planet) return "planet_carrier_reference_unresolved";
        p.carrier = p.planet + (ent::CPlanet::colony - ent::CColonyCarrier::colony);
        Id owner{};
        if (!Read(p.planet + ent::CPlanet::owner, owner)) return "planet_owner_unreadable";
        if (owner != InvalidId && owner != p.country_id) return "planet_owner_mismatch";
    } else if (p.carrier_type == 1) {
        p.ship = Resolve(image, sdk::db::CShip, rt::CShip_id, p.carrier_id);
        if (!p.ship) return "ship_carrier_reference_unresolved";
        p.carrier = p.ship + (ent::CShip::colony - ent::CColonyCarrier::colony);
    } else {
        return "unsupported_colony_carrier_type";
    }

    Id backlink{};
    if (!Read(p.carrier + ent::CColonyCarrier::colony, backlink)) return "carrier_colony_backlink_unreadable";
    if (backlink != p.colony_id) return "carrier_colony_backlink_mismatch";

    // Identity is now proved. A missing or foreign queue disables construction
    // operations while retaining colony metadata and the independently readable definitions.
    Id id{};
    if (!Read(p.carrier + ent::CColonyCarrier::build_queue, id)) {
        p.queue_reason = "carrier_build_queue_unreadable";
        return {};
    }
    if (id == InvalidId) {
        p.queue_reason = "carrier_build_queue_missing";
        return {};
    }
    p.queue_id = id;
    const auto queue = Resolve(image, sdk::db::CConstructionQueue, rt::CConstructionQueue_id, id);
    Id owner{};
    if (!queue) p.queue_reason = "build_queue_reference_unresolved";
    else if (!Read(queue + ent::CConstructionQueue::owner, owner)) p.queue_reason = "build_queue_owner_unreadable";
    else if (owner != p.country_id) p.queue_reason = "build_queue_owner_mismatch";
    else {
        p.queue = queue;
    }
    return {};
}

void AssignTargetIds(std::vector<ColonyEntry>& entries) {
    if (entries.size() <= 1) return;
    std::unordered_set<Id> occupied;
    std::unordered_map<Id, std::size_t> counts;
    for (const auto& e : entries) {
        if (e.target.carrier_id != InvalidId) occupied.insert(e.target.carrier_id);
        if (e.reason.empty()) ++counts[e.target.carrier_id];
    }
    for (auto& e : entries) {
        if (!e.reason.empty() || counts[e.target.carrier_id] < 2) continue;
        // Distinct live colonies occupy distinct 24-bit colony database slots.
        // Pick an unused generation prefix for this slot. Enumeration order does
        // not affect the result, and a real carrier handle can never be shadowed.
        const Id slot = e.target.colony_id & rt::TPdxRef_index_mask;
        const Id first_prefix = 0xffu ^ (e.target.colony_id >> 24);
        bool assigned = false;
        for (Id attempt = 0; attempt < 256; ++attempt) {
            const Id prefix = (first_prefix - attempt) & 0xffu;
            const Id alias = (prefix << 24) | slot;
            if (alias != InvalidId && !occupied.contains(alias)) {
                e.target.planet_id = alias;
                assigned = true;
                break;
            }
        }
        if (!assigned) e.reason = "colony_target_id_space_exhausted";
    }
}

} // namespace

std::optional<std::vector<ActiveZone>> ActiveZones(std::uintptr_t base, const Planet& p,
    std::optional<Id> wanted, bool* complete) {
    if(complete)*complete=false;
    if (!p.colony || !p.carrier || p.colony_id == InvalidId) return {};
    Id backlink{};
    if (!Read(p.carrier + ent::CColonyCarrier::colony, backlink) || backlink != p.colony_id ||
        Resolve(base, sdk::db::CColony, rt::CColony_id, backlink) != p.colony) return {};
    // In 4.6.2 CDistrict's array contains slot references. 4CE13E..4CE1E0
    // resolves each CDistrictZoneSlot, then the active CZone reference at +20.
    const auto districts = ZoneReferences(p.colony, 0x88, ent::CColony::districts);
    if (!districts) return {};
    if(complete)*complete=true;
    std::vector<ActiveZone> zones;
    std::unordered_set<Id> seenSlots,seenZones;
    for (const auto did : *districts) {
        if (did == InvalidId) continue;
        const auto d = Resolve(base, sdk::db::CDistrict, rt::CDistrict_id, did);
        if (!d || Pointer(d + 0x18) != p.colony) {
            if (complete) *complete = false;
            continue;
        }
        const auto slots = ZoneReferences(d, 0x30, ent::CDistrict::zone_slots);
        if (!slots) {
            if (complete) *complete = false;
            continue;
        }
        for (std::uint32_t i = 0; i < slots->size(); ++i) {
            const auto sid = (*slots)[i];
            if (sid == InvalidId) continue;
            if(!seenSlots.insert(sid).second){
                if(complete)*complete=false;
                if(wanted)return {};
                continue;
            }
            const auto slot = Resolve(base, sdk::db::CDistrictZoneSlot, rt::CDistrictZoneSlot_id, sid);
            std::uint32_t zid{}, count{};
            if (!slot || !Read(slot + rt::CDistrictZoneSlot_zone, zid)) {
                if (complete) *complete = false;
                continue;
            }
            if (zid == InvalidId || (wanted && *wanted != zid)) continue;
            if(!seenZones.insert(zid).second){
                if(complete)*complete=false;
                if(wanted)return {};
                continue;
            }
            const auto z = Resolve(base, sdk::db::CZone, rt::CZone_id, zid);
            if (!z || Pointer(z + 0x18) != d ||
                !Read(z + ent::CZone::buildings + rt::CPdxArray_count, count) || count > 16384) {
                if (complete) *complete = false;
                continue;
            }
            zones.push_back({zid, did, sid, i, count, z, d});
        }
    }
    return zones;
}

ColonyList OwnedColonies(std::uintptr_t image, Id country_id) {
    ColonyList list;
    const auto country = Resolve(image, sdk::db::CCountry, rt::CCountry_id, country_id);
    if (!country) { list.reason = "country_reference_unresolved"; return list; }
    const auto owned = country + ent::CCountry::owned_planets;
    Id count{};
    // Keep the existing control-state bound before reserving per-colony metadata.
    if (!Read(owned + rt::CPdxArray_count, count) || count > 65536) {
        list.reason = "owned_colony_count_unreadable";
        return list;
    }
    const auto data = engine::Pointer(owned + rt::CPdxArray_data);
    if (count && !data) { list.reason = "owned_colony_array_missing"; return list; }

    list.entries.reserve(count);
    std::unordered_set<Id> seen;
    for (Id slot = 0; slot < count; ++slot) {
        auto& e = list.entries.emplace_back();
        e.target.country_id = country_id;
        e.target.country = country;
        e.target.owned_slot = slot;
        if (!Read(data + slot * sizeof(Id), e.target.colony_id)) e.reason = "owned_colony_reference_unreadable";
        else if (seen.contains(e.target.colony_id)) e.reason = "duplicate_owned_colony_reference";
        else {
            e.reason = ReadCarrier(image, e.target);
            if (e.reason.empty()) seen.insert(e.target.colony_id);
        }
    }
    AssignTargetIds(list.entries);
    list.readable = true;
    return list;
}

ColonyEntry ResolvePlanet(std::uintptr_t image, Id country_id, Id planet_id) {
    auto list = OwnedColonies(image, country_id);
    ColonyEntry failure;
    failure.target.country_id = country_id;
    failure.target.planet_id = planet_id;
    failure.reason = list.readable ? "target_not_in_owned_colonies" : list.reason;
    if (planet_id == InvalidId) return failure;
    for (auto& e : list.entries) {
        if (e.reason.empty() && e.target.planet_id == planet_id) return std::move(e);
        if (e.target.carrier_id == planet_id) {
            if (e.reason.empty()) failure.reason = "ambiguous_carrier_id";
            else if (failure.reason != "ambiguous_carrier_id") failure = e;
        } else if (e.target.carrier_id == InvalidId && !e.reason.empty()
            && e.reason != "duplicate_owned_colony_reference" && failure.reason == "target_not_in_owned_colonies") {
            failure.target = e.target;
            failure.target.planet_id = planet_id;
            failure.reason = "owned_colony_list_incomplete: " + e.reason;
        }
    }
    return failure;
}

ColonyEntry ResolveColony(std::uintptr_t image, Id country_id, Id colony_id) {
    auto list = OwnedColonies(image, country_id);
    ColonyEntry failure;
    failure.target.country_id = country_id;
    failure.target.colony_id = colony_id;
    failure.reason = list.readable ? "colony_not_in_owned_colonies" : list.reason;
    for (auto& e : list.entries) {
        if (e.target.colony_id != colony_id) continue;
        if (e.reason.empty()) return std::move(e);
        failure = e;
    }
    return failure;
}

ColonyEntry RevalidateColony(std::uintptr_t image, Id country_id, Id colony_id, Id owned_slot) {
    ColonyEntry entry;
    auto& p = entry.target;
    p.country_id = country_id;
    p.colony_id = colony_id;
    p.country = Resolve(image, sdk::db::CCountry, rt::CCountry_id, country_id);
    const auto owned = p.country + ent::CCountry::owned_planets;
    Id count{};
    if (!p.country || !Read(owned + rt::CPdxArray_count, count) || count > 65536) {
        entry.reason = "owned_colony_count_unreadable";
        return entry;
    }
    const auto data = engine::Pointer(owned + rt::CPdxArray_data);
    if (!data && count) {
        entry.reason = "owned_colony_array_missing";
        return entry;
    }
    const auto matches = [&](Id slot) {
        Id live{};
        return slot < count && Read(data + slot * sizeof(Id), live) && live == colony_id;
    };
    if (!matches(owned_slot)) {
        for (owned_slot = 0; owned_slot < count && !matches(owned_slot); ++owned_slot) {}
        if (owned_slot == count) {
            entry.reason = "colony_not_in_owned_colonies";
            return entry;
        }
    }
    p.owned_slot = owned_slot;
    entry.reason = ReadCarrier(image, p);
    return entry;
}
} // namespace ai_player::construction
