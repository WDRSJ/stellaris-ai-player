#pragma once

// Native read-only player capability: espionage spy-network roster.
// Included once at global scope from the read translation unit. This fragment
// includes its own dependencies and defines no commands, callbacks or state.
#include "domains/upstream_read.hpp"
#include "domains/spy_orders.hpp"
#include "domains/spy_event.hpp"
#include "domains/wars.hpp"
#include "core/authority.hpp"
#include "sdk/access.hpp"
#include "sdk/stellaris_sdk.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstdint>
#include <set>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace ai_player::upstream_read {
namespace {

using Address = std::uintptr_t;
using Id = std::uint32_t;
using Json = nlohmann::json;
namespace ent = sdk::ent;
namespace rt = sdk::rt;
namespace db = sdk::db;

// On 4.6.2 the serializer reports these two array COUNTS as fields.
// AB4B64/6B and 6EA322/29 load data 12 bytes before each count.
constexpr auto Networks=ent::CCountry::espionage_manager+
    ent::CCountryEspionageManager::spy_networks-rt::CPdxArray_count;
constexpr auto Operations=ent::CSpyNetwork::active_operations-rt::CPdxArray_count;
static_assert(Networks==0x30C0&&Operations==0x60&&ent::CSpyNetwork::stored_assets==0x30);
constexpr Address OperationDb=0x335A110,OperationId=8;
bool SpyProfile(Address image){
    using engine::Pointer;
    return image&&Pointer(image+0xAB4B64)==0x48000030C8B08B48ULL&&
        Pointer(image+0xAB4B6B)==0x4C000030D4806348ULL&&
        Pointer(image+0x6EB143)==0x44466349387E8B49ULL&&
        Pointer(image+0x6EB1C1)==0x74466349687E8B4DULL&&
        Pointer(image+0x6EA340)==0x4802C6FDC9158B48ULL&&
        Pointer(image+0x6EA36F)==0x8B4C077408483945ULL&&
        Pointer(image+0x6EA38C)==0x8B000000AC908B41ULL&&
        Pointer(image+0x6EB216)==0x7440634868788B48ULL&&
        Pointer(image+0x6EB230)==0x4802C6F0111D8B48ULL;
}
constexpr Id MaxNetworks = 4096;
constexpr Id MaxAssetRefs = 65536;
constexpr Id MaxAssetsListed = 8;
constexpr Id MaxPageSize = 32;
constexpr std::uint64_t MaxArgumentIndex = 0x100000;
constexpr Id MaxOperationRefs = 65536;
// government.cpp Leader(): on this build CLeader's CPersistentName is at +0x38.
constexpr std::ptrdiff_t LeaderName = 0x38;

Json Reject(const char* reason) {
    return Json{{"available", false}, {"reason", reason}, {"readback_complete", false}};
}

Json Gap(const char* reference, const char* reason) {
    return Json{{"reference", reference}, {"reason", reason}};
}

Json Gap(const char* reference, Id id, const char* reason) {
    return Json{{"reference", reference}, {"id", id}, {"reason", reason}};
}

bool ValidUtf8(std::string_view s) {
    for (std::size_t i = 0; i < s.size();) {
        const auto c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) { ++i; continue; }
        std::size_t n{};
        std::uint32_t cp{};
        if ((c & 0xE0) == 0xC0) { n = 2; cp = c & 0x1Fu; }
        else if ((c & 0xF0) == 0xE0) { n = 3; cp = c & 0x0Fu; }
        else if ((c & 0xF8) == 0xF0) { n = 4; cp = c & 0x07u; }
        else return false;
        if (i + n > s.size()) return false;
        for (std::size_t k = 1; k < n; ++k) {
            const auto cc = static_cast<unsigned char>(s[i + k]);
            if ((cc & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (cc & 0x3Fu);
        }
        if ((n == 2 && cp < 0x80) || (n == 3 && cp < 0x800) || (n == 4 && cp < 0x10000) ||
            cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) return false;
        i += n;
    }
    return true;
}

Json TextOrNull(const std::string& value) {
    if (value.empty() || value.size()>384 || !ValidUtf8(value)) return nullptr;
    return value;
}

struct RefSnapshot {
    Address data{};
    Id count{};
    std::vector<Id> rows;
};

// Reads a ref_array<TPdxRef<T>> (CPdxArray: data at +0x8, count at +0x14).
// The snapshot is re-read after the copy and must be unchanged.
bool ReadRefArray(Address array, Id maximum, RefSnapshot& snapshot, std::vector<Id>& ids) {
    Id count{},capacity{};
    Address data{};
    if (!engine::Read(array + rt::CPdxArray_count, count) || count > maximum ||
        !engine::Read(array + rt::CPdxArray_data, data)||
        !engine::Read(array+0x10,capacity)||count>capacity) return false;
    if (count && !data) return false;
    ids.assign(count, 0);
    if (count && !engine::Copy(ids.data(), data, sizeof(Id) * static_cast<std::size_t>(count)))
        return false;
    Id afterCount{};
    Address afterData{};
    if (!engine::Read(array + rt::CPdxArray_count, afterCount) ||
        !engine::Read(array + rt::CPdxArray_data, afterData)) return false;
    if (afterData != data || afterCount != count) return false;
    snapshot = {data, count,ids};
    return true;
}

bool SameRefArray(Address array, const RefSnapshot& snapshot) {
    Id count{};
    Address data{};
    if(!engine::Read(array+rt::CPdxArray_data,data)||data!=snapshot.data||
       !engine::Read(array+rt::CPdxArray_count,count)||count!=snapshot.count)return false;
    std::vector<Id> rows(count);
    return !count||(engine::Copy(rows.data(),data,sizeof(Id)*count)&&rows==snapshot.rows);
}

// Expands one stored asset reference. Unresolved/mismatched identities are gaps,
// never synthesized rows.
Json ReadAsset(Address base, Id assetId, Json& gaps,bool assigned=false) {
    const auto ref=assigned?"assigned_asset":"stored_asset";
    const auto speciesRef=assigned?"assigned_asset_species":"stored_asset_species";
    const auto asset = engine::Resolve(base, db::CEspionageAsset, rt::CEspionageAsset_id, assetId);
    if (!asset) {
        gaps.push_back(Gap(ref, assetId, "unresolved_identity"));
        return nullptr;
    }
    const auto type = engine::Pointer(asset + ent::CEspionageAsset::type);
    Json row{
        {"asset_id", assetId},
        {"type_key", type ? TextOrNull(engine::DefinitionKey(type)) : Json(nullptr)},
        {"name", TextOrNull(engine::PersistentName(base, asset + ent::CEspionageAsset::name))},
    };
    Id speciesId{};
    if (!engine::Read(asset + ent::CEspionageAsset::species_ref, speciesId)) {
        row["species_id"] = nullptr;
        gaps.push_back(Gap(speciesRef, assetId, "reference_unreadable"));
    } else if(speciesId!=engine::InvalidId&&!engine::Resolve(base,db::CSpecies,rt::CSpecies_id,speciesId)){
        row["species_id"]=nullptr;
        gaps.push_back(Gap(speciesRef,assetId,"species_unresolved"));
    } else row["species_id"] = speciesId != engine::InvalidId ? Json(speciesId) : Json(nullptr);
    spy_orders::AssetType(base,type,row);
    if(engine::Resolve(base,db::CEspionageAsset,rt::CEspionageAsset_id,assetId)!=asset||
       engine::Pointer(asset+ent::CEspionageAsset::type)!=type){
        gaps.push_back(Gap(ref,assetId,"identity_changed"));return nullptr;
    }
    return row;
}

#include "spy_observation.inc"

// Builds a row only for a network already proven to resolve, match its runtime
// id and be owned by the authorized actor. References held by this network are
// the sole source of target, leader and asset names.
Json BuildRow(Address base, Id actorId, Id networkId, Address network, bool exact, Id assetOffset,
              const std::set<Id>& contacts,const OperationPage& page) {
    Json gaps = Json::array();
    Json row{{"network_id", networkId}, {"owner_country_id", actorId}};

    // Target country: a reference stored on our own network.
    Id targetId{};
    if (!engine::Read(network + ent::CSpyNetwork::target, targetId)) {
        row["target_country_id"] = nullptr;
        row["target_country_name"] = nullptr;
        gaps.push_back(Gap("target_country", "reference_unreadable"));
    } else if (targetId == engine::InvalidId) {
        row["target_country_id"] = nullptr;
        row["target_country_name"] = nullptr;
    } else if(!contacts.contains(targetId)) {
        row["target_country_id"]=nullptr;
        row["target_country_name"]=nullptr;
        gaps.push_back(Gap("target_country","communications_unconfirmed"));
    } else {
        row["target_country_id"] = targetId;
        const auto target = engine::Resolve(base, db::CCountry, rt::CCountry_id, targetId);
        if (!target) {
            row["target_country_name"] = nullptr;
            gaps.push_back(Gap("target_country", targetId, "unresolved_identity"));
        } else {
            row["target_country_name"] =
                TextOrNull(engine::PersistentName(base, target + ent::CCountry::name));
            if (row["target_country_name"].is_null())
                gaps.push_back(Gap("target_country_name", targetId, "name_unreadable"));
        }
    }

    // Assigned envoy/leader: exposed only when resolved, owned by the actor and
    // named through the locally verified persistent-name location.
    Id leaderId{};
    if (!engine::Read(network + ent::CSpyNetwork::leader, leaderId)) {
        row["leader_id"] = nullptr;
        row["leader_name"] = nullptr;
        gaps.push_back(Gap("leader", "reference_unreadable"));
    } else if (leaderId == engine::InvalidId) {
        row["leader_id"] = nullptr;
        row["leader_name"] = nullptr;
    } else {
        row["leader_id"] = leaderId;
        const auto leader = engine::Resolve(base, db::CLeader, rt::CLeader_id, leaderId);
        if (!leader) {
            row["leader_name"] = nullptr;
            gaps.push_back(Gap("leader", leaderId, "unresolved_identity"));
        } else {
            Id leaderCountry{};
            if (!engine::Read(leader + ent::CLeader::country, leaderCountry)) {
                row["leader_name"] = nullptr;
                gaps.push_back(Gap("leader", leaderId, "owner_unreadable"));
            } else if (leaderCountry != actorId) {
                row["leader_name"] = nullptr;
                gaps.push_back(Gap("leader", leaderId, "owner_mismatch"));
            } else {
                row["leader_name"] = TextOrNull(engine::PersistentName(base, leader + LeaderName));
                if (row["leader_name"].is_null())
                    gaps.push_back(Gap("leader_name", leaderId, "name_unreadable"));
            }
        }
    }

    // Stored assets: readable-empty, present, truncated and unreadable are
    // distinct states. A missing array is never reported as zero assets.
    const auto storedAt = network + ent::CSpyNetwork::stored_assets;
    RefSnapshot storedSnapshot{};
    std::vector<Id> storedRefs;
    if (!ReadRefArray(storedAt, MaxAssetRefs, storedSnapshot, storedRefs)) {
        row["stored_asset_count"] = nullptr;
        row["stored_assets_state"] = "unreadable";
        row["stored_assets"] = Json::array();
        gaps.push_back(Gap("stored_assets", "array_unreadable"));
    } else if(std::set<Id>(storedRefs.begin(),storedRefs.end()).size()!=storedRefs.size()||
        std::find(storedRefs.begin(),storedRefs.end(),engine::InvalidId)!=storedRefs.end()){
        row["stored_asset_count"]=nullptr;
        row["stored_assets_state"]="unreadable";
        row["stored_assets"]=Json::array();
        gaps.push_back(Gap("stored_assets","duplicate_or_invalid_reference"));
    } else if (storedRefs.empty()) {
        row["stored_asset_count"] = 0;
        row["stored_assets_state"] = "empty";
        row["stored_assets"] = Json::array();
    } else if(!exact||page.operation!=engine::InvalidId||page.onlyOperations){
        row["stored_asset_count"] = storedRefs.size();
        row["stored_assets_state"] = exact?"use_asset_offset":"exact_network_required";
    } else {
        const auto total = static_cast<Id>(storedRefs.size());
        const auto begin=(std::min)(total,assetOffset);
        const auto end=(std::min)(total,begin+MaxAssetsListed);
        Json assets = Json::array();
        for (Id i = begin; i < end; ++i) {
            Json asset = ReadAsset(base, storedRefs[i], gaps);
            if (!asset.is_null()) assets.push_back(std::move(asset));
        }
        row["stored_asset_count"] = total;
        row["stored_assets_state"] = "present";
        row["stored_assets"] = std::move(assets);
        row["asset_offset"]=begin;
        row["next_asset_offset"]=end<total?Json(end):Json(nullptr);
    }
    if(!row["stored_asset_count"].is_null()&&!SameRefArray(storedAt,storedSnapshot)){
            row.erase("next_asset_offset");
            row["stored_asset_count"]=nullptr;
            row["stored_assets_state"]="unreadable";
            row["stored_assets"]=Json::array();
            gaps.push_back(Gap("stored_assets", "array_changed"));
    }

    if(!OperationRows(base,actorId,networkId,network,exact,page,row,gaps,nullptr))
        return Reject("spy_network_changed_during_read");

    row["readback_complete"] = gaps.empty();
    row["reference_gaps"] = std::move(gaps);
    return row;
}

} // namespace

Json SpyAttention(Address base,Address country,Id country_id){
    if(!authority::Actor(base,country_id,country)||!SpyProfile(base))return nullptr;
    RefSnapshot snapshot;
    std::vector<Id> refs;
    const auto at=country+Networks;
    if(!ReadRefArray(at,MaxNetworks,snapshot,refs))return nullptr;
    std::sort(refs.begin(),refs.end());
    if(std::adjacent_find(refs.begin(),refs.end())!=refs.end())return nullptr;
    Json changes=Json::array();
    bool complete=true;
    for(const auto id:refs){
        const auto network=engine::Resolve(base,db::CSpyNetwork,rt::CSpyNetwork_id,id);
        if(!BoundNetwork(base,country_id,id,network)){complete=false;continue;}
        Json row=Json::object(),gaps=Json::array(),items=Json::array();
        if(!OperationRows(base,country_id,id,network,false,{},row,gaps,&items)){complete=false;continue;}
        if(!gaps.empty())complete=false;
        for(auto& item:items)changes.push_back(std::move(item));
    }
    if(!SameRefArray(at,snapshot)||!authority::Actor(base,country_id,country))return nullptr;
    return {{"country_id",country_id},{"complete",complete},{"attention",std::move(changes)}};
}

nlohmann::json SpyNetworks(std::uintptr_t base, std::uintptr_t country,
    std::uint32_t country_id, const nlohmann::json& args) {
    if (!args.is_object()) return Reject("spy_network_query_fields");
    Id offset = 0;
    Id limit = MaxPageSize;
    bool hasFilter = false;
    bool hasAssetOffset = false;
    Id assetOffset{};
    OperationPage page;
    Id wanted = 0;
    for (auto it = args.begin(); it != args.end(); ++it) {
        const auto& key = it.key();
        const auto& value = it.value();
        if (key == "offset") {
            if (!value.is_number_integer() || value < 0 || value > MaxArgumentIndex)
                return Reject("spy_network_query_fields");
            offset = value.get<Id>();
        } else if (key == "limit") {
            if (!value.is_number_integer() || value < 1 || value > MaxPageSize)
                return Reject("spy_network_query_fields");
            limit = value.get<Id>();
        } else if (key == "network_id") {
            if (!value.is_number_integer() || value < 0 || value > 0xFFFFFFFEULL)
                return Reject("spy_network_query_fields");
            wanted = value.get<Id>();
            hasFilter = true;
        } else if(key=="asset_offset"){
            if(!value.is_number_integer()||value<0||value>MaxAssetRefs)return Reject("spy_network_query_fields");
            hasAssetOffset=true;assetOffset=value.get<Id>();
            page.onlyStored=true;
        } else if(key=="operation_offset"){
            if(!value.is_number_integer()||value<0||value>MaxOperationRefs)return Reject("spy_network_query_fields");
            page.onlyOperations=true;page.offset=value.get<Id>();
        } else if(key=="spy_operation_id"){
            if(!value.is_number_integer()||value<0||value>=engine::InvalidId)return Reject("spy_network_query_fields");
            page.operation=value.get<Id>();
        } else if(key=="operation_asset_offset"){
            if(!value.is_number_integer()||value<0||value>AssetLimit)return Reject("spy_network_query_fields");
            page.assetsSpecified=true;page.assets=value.get<Id>();
        } else if(key=="operation_event_offset"){
            if(!value.is_number_integer()||value<0||value>EventLimit)return Reject("spy_network_query_fields");
            page.eventsSpecified=true;page.events=value.get<Id>();
        } else {
            return Reject("spy_network_query_fields");
        }
    }
    const bool exactOperation=page.operation!=engine::InvalidId;
    if(((hasAssetOffset||page.onlyOperations||exactOperation)&&!hasFilter)||(hasFilter&&offset)||
       ((page.assetsSpecified||page.eventsSpecified)&&!exactOperation)||(page.onlyOperations&&exactOperation)||
       (hasAssetOffset&&(page.onlyOperations||exactOperation)))return Reject("spy_network_query_fields");

    // Actor fence: same authority::Actor check used by native upgrade views.
    // It requires the runtime id to resolve to this exact CCountry and the
    // authority layer to accept the bound actor.
    if (!authority::Actor(base, country_id, country))
        return Reject("spy_network_actor_not_authorized");

    if(!SpyProfile(base))return Reject("spy_network_profile_unavailable");
    const auto networksAt=country+Networks;
    RefSnapshot snapshot{};
    std::vector<Id> refs;
    if (!ReadRefArray(networksAt, MaxNetworks, snapshot, refs))
        return Reject("spy_network_array_unreadable");

    // Only the bound country's own manager is traversed, and only networks
    // whose runtime identity and owner both confirm this actor are retained.
    std::vector<std::pair<Id, Address>> owned;
    Json unresolved = Json::array();
    Id unresolvedCount{};
    const auto gap=[&](Id id,const char* reason){
        ++unresolvedCount;
        if(unresolved.size()<24)unresolved.push_back(Json{{"network_id",id},{"reason",reason}});
    };
    std::sort(refs.begin(),refs.end());
    if(std::adjacent_find(refs.begin(),refs.end())!=refs.end())return Reject("spy_network_array_duplicate_reference");
    for (const Id ref : refs) {
        if (hasFilter && ref != wanted) continue;
        const auto network = engine::Resolve(base, db::CSpyNetwork, rt::CSpyNetwork_id, ref);
        if (!network) {
            gap(ref,"unresolved_identity");
            continue;
        }
        Id owner{};
        if (!engine::Read(network + ent::CSpyNetwork::owner, owner)) {
            gap(ref,"owner_unreadable");
            continue;
        }
        if (owner != country_id) {
            gap(ref,"owner_mismatch");
            continue;
        }
        owned.emplace_back(ref, network);
    }

    const auto total = static_cast<Id>(owned.size());
    const Id begin = (std::min)(offset, total);
    const Id end = begin + (std::min)({limit,8u,total-begin});
    Json rows = Json::array();
    bool rowsComplete = true;
    std::set<Id> contacts;
    if(begin!=end&&!wars::detail::readContacts(base,country,country_id,contacts))contacts.clear();
    for (Id i = begin; i < end; ++i) {
        Json row=BuildRow(base,country_id,owned[i].first,owned[i].second,hasFilter,assetOffset,contacts,page);
        if(!row.contains("network_id"))return row;
        if (!row.at("readback_complete").get<bool>()) rowsComplete = false;
        rows.push_back(std::move(row));
    }

    const bool arrayStable = SameRefArray(networksAt, snapshot);
    if(!arrayStable||!authority::Actor(base,country_id,country))return Reject("spy_network_array_unreadable");
    const bool complete = unresolvedCount==0 && rowsComplete;
    return Json{
        {"available", true},
        {"scope", "authorized_country_networks_only"},
        {"country_id", country_id},
        {"section", "spy_networks"},
        {"offset", begin},
        {"limit", limit},
        {"total_networks", total},
        {"network_found",hasFilter&&unresolvedCount==0?Json(!owned.empty()):Json(nullptr)},
        {"raw_scale",100000},
        {"count", static_cast<Id>(rows.size())},
        {"next_offset", end < total ? Json(end) : Json(nullptr)},
        {"rows", std::move(rows)},
        {"network_array_stable", arrayStable},
        {"readback_complete", complete},
        {"unresolved_network_ref_count", unresolvedCount},
        {"unresolved_network_refs_truncated", unresolvedCount>unresolved.size()},
        {"unresolved_network_refs", std::move(unresolved)},
        {"omitted", Json::array({"foreign_networks","operation_effect_scripts","unverified_intel_breakdown"})},
    };
}

} // namespace ai_player::upstream_read
