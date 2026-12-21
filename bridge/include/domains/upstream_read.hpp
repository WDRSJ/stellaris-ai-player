#pragma once

#include <cstdint>
#include <nlohmann/json.hpp>

namespace ai_player::upstream_read {

// Native, read-only espionage roster for the bound country. No command object
// is built, no game function is called for a write, and no clock/alert channel
// is involved. The implementation is included once in the read translation
// unit (global scope).
//
// Integration contract:
//   base       = module base address passed to existing read handlers
//   country    = already resolved CCountry pointer for the bound actor
//   country_id = runtime id of that bound actor (observer-... empire in SP)
//   args       = {"offset"?: 0..1048576, "limit"?: 1..32, "network_id"?: u32,
//                 "asset_offset"?: 0..65536 (exact network only),
//                 "operation_offset"?: 0..65536 (exact network only),
//                 "spy_operation_id"?: u32 (exact network only),
//                 "operation_asset_offset"?: 0..65536 (exact operation),
//                 "operation_event_offset"?: 0..4096 (exact operation)}
//
// Actor fence: authority::Actor(base, country_id, country) must accept the
// triple. Only country->espionage_manager->spy_networks is iterated. A network
// is exposed only after its runtime id resolves in db::CSpyNetwork, its stored
// id matches, and its owner equals country_id. Target and personnel names are
// read only from references held by those owned networks; no other country's
// espionage manager is opened.
//
// Request failures return {"available":false,"reason":...,"readback_complete":false}:
//   "spy_network_query_fields"     malformed/unknown argument or out-of-range value
//   "spy_network_actor_not_authorized" actor pointer/id/authority rejected
//   "spy_network_array_unreadable" the country's spy_networks array could not
//                                  be read consistently (distinct from a valid empty array)
//
// Success returns:
//   available:true, scope:"authorized_country_networks_only", country_id,
//   section:"spy_networks", offset, limit, total_networks, count, next_offset,
//   rows[], readback_complete:bool,
//   unresolved_network_ref_count:int, unresolved_network_refs[{network_id,reason}],
//   omitted:[...capabilities not exposed by the current native ABI...]
// Each row:
//   network_id, owner_country_id, target_country_id|null, target_country_name|null,
//   leader_id|null, leader_name|null,
//   stored_asset_count|null, stored_assets_state:"empty"|"present"|"exact_network_required"|"unreadable",
//   stored_assets[{asset_id,type_key|null,name|null,species_id|null}],
//   asset_offset/next_asset_offset for a nonempty exact network page,
//   active_operation_count|null, active_operations[] on an exact network,
//   assigned_assets[] and visible pending_events[] on an exact operation,
//   network_level, power_raw, committed_power_raw, remaining_power_raw,
//   reference_gaps[{reference,id?,reason}],
//   readback_complete:bool.
//
// Empty vs unreadable: a readable empty asset array reports
// stored_asset_count:0, stored_assets_state:"empty", stored_assets:[]. An
// unreadable array reports stored_asset_count:null,
// stored_assets_state:"unreadable" and a "stored_assets"/"array_unreadable"
// gap. Unknown identities (network, target, leader, asset references that do
// not resolve, have mismatched runtime ids, or violate ownership) are never
// synthesized as names or zero counts; they are reported in
// unresolved_network_refs or reference_gaps with the offending id.
//
// readback_complete covers this response only: stable network-array snapshot,
// no unresolved network ref in the requested set, and every returned row
// without reference gaps. Paged-out rows and assets are not read for that response.
//
// Both operation and asset arrays require a stable second read and full
// generation-bearing identity. No target's espionage manager is inspected.
// Missing foreign intel is never synthesized from the global databases.
// The attention path retains no names, effects, descriptions or native pointers.
nlohmann::json SpyAttention(std::uintptr_t base,std::uintptr_t country,std::uint32_t country_id);
nlohmann::json SpyNetworks(std::uintptr_t base, std::uintptr_t country,
    std::uint32_t country_id, const nlohmann::json& args);

} // namespace ai_player::upstream_read
