#pragma once
#include "domains/subject_integration.hpp"

#include "core/authority.hpp"
#include "domains/diplomatic_agreements.hpp"
#include "sdk/access.hpp"
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ai_player::subject_details {
namespace detail {
using Ptr = std::uintptr_t;
using Id = std::uint32_t;
using J = nlohmann::json;
using engine::InvalidId;
using engine::Read;
using engine::Resolve;
namespace db = sdk::db;
namespace rt = sdk::rt;
namespace ent = sdk::ent;
namespace country = ent::CCountry;
namespace agreement = ent::CAgreement;

// Static 1.0 ABI (exe image base 0x140000000), not a runtime compatibility probe.
// Agreement manager chain, found at callers 0x1409E59E3, 0x14076DDCD and
// 0x140802219:
//   [[[base + g_CurrentGameState] + 0x750] + 0x9C0] -> CAgreementManager
// The manager's native u32 id array has data at +0x40 and count at +0x4C.
// CAgreement is a TPdxRef database (RVA 0x335A0E8; 16-byte slots, object id at
// +8, index mask 0xFFFFFF); engine::Resolve checks the stored id.
inline constexpr Ptr kAgreementDatabaseRva = 0x335A0E8;
inline constexpr std::ptrdiff_t kAgreementIdOffset = 0x8;
inline constexpr std::ptrdiff_t kGameStateToAgreementOwner = 0x750;
inline constexpr std::ptrdiff_t kOwnerToAgreementManager = 0x9C0;
inline constexpr std::ptrdiff_t kManagerIdsData = 0x40;
inline constexpr std::ptrdiff_t kManagerIdsCount = 0x4C;
inline constexpr std::size_t kMaxAgreementRefs = 65536;
inline constexpr std::size_t kMaxCountryRefs = 4096;
inline constexpr std::size_t kMaxPresetLength = 384;

// CAgreement::term_data is embedded inline at object+0x68. These offsets are
// relative to that base and were read from CAgreement::CSerializer (0x14088FF90),
// CAgreementTermData::CSerializer (0x14088F4D0) and the CAgreementManager
// status/date methods. The local SDK's CAgreementTermData_CSerializer namespace
// records serializer meta-pointer positions (all 0x30), not these member offsets.
inline constexpr std::ptrdiff_t kTermPresetPointer = 0x70;
inline constexpr std::ptrdiff_t kTermJoinsOverlordWars = 0x78;
inline constexpr std::ptrdiff_t kTermCallsOverlordToWar = 0x7C;
inline constexpr std::ptrdiff_t kTermSubjectExpansionType = 0x80;
inline constexpr std::ptrdiff_t kTermSubjectIdeologicalType = 0x84;
inline constexpr std::ptrdiff_t kTermCanSubjectBeIntegrated = 0x88;
inline constexpr std::ptrdiff_t kTermCanSubjectDoDiplomacy = 0x89;
inline constexpr std::ptrdiff_t kTermCanSubjectVote = 0x8A;
inline constexpr std::ptrdiff_t kTermHasCooldown = 0x8B;
inline constexpr std::ptrdiff_t kTermHasAccess = 0x8C;
inline constexpr std::ptrdiff_t kTermHasSensors = 0x8D;
inline constexpr std::ptrdiff_t kTermForcedLoyaltyPresent = 0x90;
inline constexpr std::ptrdiff_t kTermForcedLoyaltyValue = 0x98;

struct Relationship {
    Id overlord{InvalidId};
    std::uint32_t subject_date{};
    std::int64_t loyalty{};
};

struct SubjectRef {
    Id id{};
    Ptr object{};
    Relationship relationship{};
};

struct AgreementIndex {
    Ptr state{};
    Ptr owner{};
    Ptr manager{};
    Ptr ids{};
    Id count{};
    bool readable{};
};

struct EligibleAgreement {
    Id id{};
    Ptr object{};
    Id owner{};
    Id target{};
    Id subject{};
    bool actor_is_owner{};
    Id active_status{};
};

struct RowRead {
    J row;
    const char* gap{};
};

inline J Deny(const char* reason) {
    return J{{"available", false}, {"reason", reason}, {"readback_complete", false}};
}

inline J CountryName(Ptr base, Ptr object) {
    auto name = engine::PersistentName(base, object + country::name);
    return !name.empty() && name.size() <= 384 && engine::IsUtf8(name) ? J(std::move(name)) : J(nullptr);
}

inline bool ReadRelationship(Ptr object, Relationship& result) {
    Relationship value{};
    if (!Read(object + country::overlord, value.overlord) ||
        !Read(object + country::subject_date, value.subject_date) ||
        !Read(object + country::loyalty, value.loyalty)) {
        return false;
    }
    result = value;
    return true;
}

inline bool SameRelationship(const Relationship& a, const Relationship& b) {
    return a.overlord == b.overlord && a.subject_date == b.subject_date && a.loyalty == b.loyalty;
}

// Copies a native inline CPdxArray<u32> (the array base is country+field),
// bounded before allocation. A readable empty array is not an error, but its
// data pointer slot must still be readable, matching the existing read helpers.
inline bool ReadRawIdArray(Ptr country_object, std::ptrdiff_t field, std::size_t cap,
    std::vector<Id>& values, Id& native_count) {
    const auto array = country_object + field;
    Ptr data{};
    Ptr data_after{};
    Id count{};
    Id count_after{};
    if (!Read(array + rt::CPdxArray_count, count) || count > cap) return false;
    if (!Read(array + rt::CPdxArray_data, data) || (count != 0 && !data)) return false;
    values.resize(count);
    if (count != 0 && !engine::Copy(values.data(), data, static_cast<std::size_t>(count) * sizeof(Id))) {
        return false;
    }
    if (!Read(array + rt::CPdxArray_count, count_after) || !Read(array + rt::CPdxArray_data, data_after) ||
        count_after != count || data_after != data) {
        return false;
    }
    native_count = count;
    return true;
}

inline bool ReadAgreementIndex(Ptr base, AgreementIndex& result) {
    if (!base) return false;
    const auto state = engine::Pointer(base + sdk::glob::g_CurrentGameState);
    if (!state) return false;
    const auto owner = engine::Pointer(state + kGameStateToAgreementOwner);
    if (!owner) return false;
    const auto manager = owner + kOwnerToAgreementManager;
    Ptr ids{};
    Id count{};
    if (!Read(manager + kManagerIdsData, ids) || !Read(manager + kManagerIdsCount, count) ||
        count > kMaxAgreementRefs || (count != 0 && !ids)) {
        return false;
    }
    result = AgreementIndex{state, owner, manager, ids, count, true};
    return true;
}

inline bool SameAgreementIndex(const AgreementIndex& a, const AgreementIndex& b) {
    return a.readable && b.readable && a.state == b.state && a.owner == b.owner &&
        a.manager == b.manager && a.ids == b.ids && a.count == b.count;
}

// BFD13E..BFD213 resolves the first active contract between the participants,
// in either direction. A negotiation must identify exactly that contract,
// with full generation bits and the same reciprocal subject relationship.
inline bool ActivePair(Ptr base,Id owner,Id subject,Id& result,Ptr& object) {
    namespace dt=diplomatic_terms;
    if(owner==subject||owner==InvalidId||subject==InvalidId)return false;
    const auto a=Resolve(base,db::CCountry,rt::CCountry_id,owner);
    const auto b=Resolve(base,db::CCountry,rt::CCountry_id,subject);
    std::vector<Id> ids,members;
    AgreementIndex index,stable;
    if(!a||!b||!dt::Is(b+country::overlord,owner)||
       !dt::Array(a+country::subjects,kMaxCountryRefs,members)||
       std::count(members.begin(),members.end(),subject)!=1||!ReadAgreementIndex(base,index))return false;
    ids.resize(index.count);
    if(ids.empty()||!engine::Copy(ids.data(),index.ids,ids.size()*sizeof(Id)))return false;
    Ptr selected{};Id full=InvalidId;
    for(auto id:ids) {
        if(id==InvalidId)continue;
        const auto at=Resolve(base,kAgreementDatabaseRva,kAgreementIdOffset,id);
        Id first{},second{},status{};
        if(!at)continue;
        if(!Read(at+agreement::active_status,status))return false;
        if(status)continue;
        if(!Read(at+agreement::owner,first)||!Read(at+agreement::target,second))return false;
        if(first==subject&&second==owner)return false;
        if(first!=owner||second!=subject)continue;
        if(selected)return false;
        selected=at;full=id;
    }
    if(!selected||!ReadAgreementIndex(base,stable)||!SameAgreementIndex(index,stable)||
       Resolve(base,kAgreementDatabaseRva,kAgreementIdOffset,full)!=selected||
       !dt::Is(selected+agreement::active_status,Id{})||!dt::Is(selected+agreement::owner,owner)||
       !dt::Is(selected+agreement::target,subject)||!dt::Is(b+country::overlord,owner)||
       !dt::Array(a+country::subjects,kMaxCountryRefs,members)||
       std::count(members.begin(),members.end(),subject)!=1)return false;
    result=full;object=selected;
    return true;
}

inline RowRead ReadAgreementRow(Ptr base, const EligibleAgreement& e) {
    auto failed = [&](const char* reason) {
        J row = {
            {"agreement_id", e.id},
            {"owner_country_id", e.owner},
            {"target_country_id", e.target},
            {"actor_is_owner", e.actor_is_owner},
            {"subject_country_id", e.subject},
            {"readback_complete", false}
        };
        return RowRead{std::move(row), reason};
    };

    if (Resolve(base, kAgreementDatabaseRva, kAgreementIdOffset, e.id) != e.object) {
        return failed("agreement_reference_changed");
    }
    Id owner{};
    Id target{};
    Id status{};
    if (!Read(e.object + agreement::owner, owner) || !Read(e.object + agreement::target, target)) {
        return failed("agreement_party_unreadable");
    }
    if (owner != e.owner || target != e.target) return failed("agreement_party_changed");
    if (!Read(e.object + agreement::active_status, status)) return failed("agreement_status_unreadable");
    if (status != e.active_status) return failed("agreement_status_changed");

    const auto terms = e.object + agreement::term_data;
    Id date_added{};
    Id date_changed{};
    Id joins_overlord_wars{};
    Id calls_overlord_to_war{};
    Id subject_expansion_type{};
    Id subject_ideological_type{};
    if (!Read(e.object + agreement::date_added, date_added) ||
        !Read(e.object + agreement::date_changed, date_changed) ||
        !Read(terms + kTermJoinsOverlordWars, joins_overlord_wars) ||
        !Read(terms + kTermCallsOverlordToWar, calls_overlord_to_war) ||
        !Read(terms + kTermSubjectExpansionType, subject_expansion_type) ||
        !Read(terms + kTermSubjectIdeologicalType, subject_ideological_type)) {
        return failed("agreement_term_codes_unreadable");
    }

    std::uint8_t flags[6]{};
    const std::ptrdiff_t flag_fields[6] = {
        kTermCanSubjectBeIntegrated, kTermCanSubjectDoDiplomacy, kTermCanSubjectVote,
        kTermHasCooldown, kTermHasAccess, kTermHasSensors
    };
    for (int i = 0; i < 6; ++i) {
        std::uint8_t value{};
        if (!Read(terms + flag_fields[i], value) || value > 1) return failed("agreement_term_flag_unreadable");
        flags[i] = value;
    }

    // The native serializer writes the preset token from a named object pointer
    // at terms+0x70 and then its PdxString at object+0x20. No pointer-validity
    // virtual call is made here; a null pointer, unreadable/empty string or
    // out-of-bound text is reported as an incomplete row, never a default name.
    Ptr preset_object{};
    if (!Read(terms + kTermPresetPointer, preset_object) || !preset_object) {
        return failed("agreement_preset_unreadable");
    }
    const auto preset = engine::String(preset_object + 0x20);
    if (preset.empty() || preset.size() > kMaxPresetLength || !engine::IsUtf8(preset)) {
        return failed("agreement_preset_unreadable");
    }

    std::uint8_t forced_present{};
    std::int64_t forced_value{};
    if (!Read(terms + kTermForcedLoyaltyPresent, forced_present) || forced_present > 1) {
        return failed("forced_initial_loyalty_unreadable");
    }
    if (forced_present != 0 && !Read(terms + kTermForcedLoyaltyValue, forced_value)) {
        return failed("forced_initial_loyalty_unreadable");
    }

    // Recheck the identity/status used to authorize this row and the preset
    // reference after reading the terms. A changed row is incomplete rather
    // than a blend of two native states.
    if (Resolve(base, kAgreementDatabaseRva, kAgreementIdOffset, e.id) != e.object) {
        return failed("agreement_reference_changed");
    }
    if (!Read(e.object + agreement::owner, owner) || !Read(e.object + agreement::target, target) ||
        owner != e.owner || target != e.target) {
        return failed("agreement_party_changed");
    }
    if (!Read(e.object + agreement::active_status, status) || status != e.active_status) {
        return failed("agreement_status_changed");
    }
    Ptr preset_after{};
    if (!Read(terms + kTermPresetPointer, preset_after) || preset_after != preset_object ||
        engine::String(preset_after + 0x20) != preset) {
        return failed("agreement_preset_changed");
    }

    J row = {
        {"agreement_id", e.id},
        {"owner_country_id", e.owner},
        {"target_country_id", e.target},
        {"actor_is_owner", e.actor_is_owner},
        {"subject_country_id", e.subject},
        {"active_status_raw", status},
        {"active_status_is_zero", status == 0},
        {"date_added_raw", date_added},
        {"date_changed_raw", date_changed},
        {"agreement_preset", preset},
        {"joins_overlord_wars_raw", joins_overlord_wars},
        {"calls_overlord_to_war_raw", calls_overlord_to_war},
        {"subject_expansion_type_raw", subject_expansion_type},
        {"subject_ideological_type_raw", subject_ideological_type},
        {"can_subject_be_integrated", flags[0] != 0},
        {"can_subject_do_diplomacy", flags[1] != 0},
        {"can_subject_vote", flags[2] != 0},
        {"has_cooldown_on_first_renegotiation", flags[3] != 0},
        {"has_access", flags[4] != 0},
        {"has_sensors", flags[5] != 0},
        {"has_forced_initial_loyalty", forced_present != 0},
        {"forced_initial_loyalty_raw", forced_present != 0 ? J(std::to_string(forced_value)) : J(nullptr)},
        {"readback_complete", true}
    };
    namespace da=diplomatic_agreements;
    const bool codes=status<std::size(da::States)&&joins_overlord_wars<std::size(da::WarModes)&&
        calls_overlord_to_war<std::size(da::WarModes)&&subject_expansion_type<std::size(da::Expansion)&&
        subject_ideological_type<std::size(da::Ideology);
    if(codes) {
        row["active_status"]=da::States[status];
        row["joins_overlord_wars"]=da::WarModes[joins_overlord_wars];
        row["calls_overlord_to_war"]=da::WarModes[calls_overlord_to_war];
        row["subject_expansion_type"]=da::Expansion[subject_expansion_type];
        row["subject_ideological_type"]=da::Ideology[subject_ideological_type];
    }
    const bool table=da::Terms(base,terms,row);
    const bool specialization=da::Specialization(base,e.object,e.id,row);
    row["terms_complete"]=codes&&table;
    row["specialization_complete"]=specialization;
    if(Resolve(base,kAgreementDatabaseRva,kAgreementIdOffset,e.id)!=e.object||
       !diplomatic_terms::Is(e.object+agreement::owner,owner)||!diplomatic_terms::Is(e.object+agreement::target,target)||
       !diplomatic_terms::Is(e.object+agreement::active_status,status)||!diplomatic_terms::Is(e.object+agreement::date_changed,date_changed)||
       engine::Pointer(terms+kTermPresetPointer)!=preset_object)return failed("agreement_changed_during_term_read");
    if(!codes||!table||!specialization) {
        row["readback_complete"]=false;
        return RowRead{std::move(row),!codes?"unrecognized_agreement_codes":
            !table?"agreement_terms_unavailable":"subject_specialization_unavailable"};
    }
    return RowRead{std::move(row), nullptr};
}
} // namespace detail

// Only the actor and reciprocally verified direct relationships are visible.
// Roster and agreements use separate, bounded, dense cursors. Never expose
// unrelated manager slots, ids or counts through diagnostics.
inline nlohmann::json Read(std::uintptr_t base, std::uintptr_t actor,
    std::uint32_t country_id, const nlohmann::json& args, bool agreements = true) {
    using namespace detail;
    if (!args.is_object()) return Deny("subject_view_fields");
    Id offset = 0;
    Id limit = 16;
    for (const auto& [key, value] : args.items()) {
        if (!value.is_number_integer() || value < 0) return Deny("subject_view_fields");
        if (key == "offset" && value <= 1048576) {
            offset = value.get<Id>();
        } else if (key == "limit" && value >= 1 && value <= 32) {
            limit = value.get<Id>();
        } else {
            return Deny("subject_view_fields");
        }
    }
    if (!authority::Actor(base, country_id, actor)) return Deny("subject_actor_not_authorized");

    Relationship self_relationship{};
    if (!ReadRelationship(actor, self_relationship)) return Deny("subject_relationship_unreadable");

    std::vector<Id> raw_subjects;
    Id subject_ref_count{};
    if (!ReadRawIdArray(actor, country::subjects, kMaxCountryRefs, raw_subjects, subject_ref_count)) {
        return Deny("subject_roster_unreadable");
    }

    J gaps = J::array();
    const auto add_gap = [&](const char* reference, const char* reason, const J& id_value) {
        if (gaps.size() >= 8) return;
        J gap = {{"reference", reference}, {"reason", reason}};
        if (!id_value.is_null()) gap["id"] = id_value;
        gaps.push_back(std::move(gap));
    };

    bool complete = true;
    std::vector<SubjectRef> subjects;
    std::map<Id, const SubjectRef*> subject_by_id;
    std::set<Id> seen_subjects;
    for (const auto id : raw_subjects) {
        if (id == InvalidId) {
            complete = false;
            add_gap("country_subjects", "invalid_reference", J(nullptr));
            continue;
        }
        if (id == country_id) {
            complete = false;
            add_gap("country_subjects", "self_reference", J(id));
            continue;
        }
        if (!seen_subjects.insert(id).second) {
            complete = false;
            add_gap("country_subjects", "duplicate_reference", J(id));
            continue;
        }
        const auto object = Resolve(base, db::CCountry, rt::CCountry_id, id);
        if (!object) {
            complete = false;
            add_gap("country_subjects", "country_unresolved", J(id));
            continue;
        }
        Relationship relationship{};
        if (!ReadRelationship(object, relationship)) {
            complete = false;
            add_gap("country_subjects", "relationship_unreadable", J(id));
            continue;
        }
        if (relationship.overlord != country_id) {
            complete = false;
            add_gap("country_subjects", "overlord_mismatch", J(id));
            continue;
        }
        subjects.push_back(SubjectRef{id, object, relationship});
    }
    for (const auto& subject : subjects) subject_by_id.emplace(subject.id, &subject);

    // For the junior partner, require the actor's own overlord ref AND
    // membership in that country's subjects. Do not publish the other members.
    const auto leader = self_relationship.overlord;
    const auto leaderContainsActor = [&](Ptr object) {
        std::vector<Id> refs;
        Id count{};
        return object && leader != country_id && subject_by_id.find(leader) == subject_by_id.end() &&
            ReadRawIdArray(object, country::subjects, kMaxCountryRefs, refs, count) &&
            std::count(refs.begin(), refs.end(), country_id) == 1;
    };
    Ptr overlord{};
    if (leader != InvalidId) {
        const auto object = Resolve(base, db::CCountry, rt::CCountry_id, leader);
        if (leaderContainsActor(object)) overlord = object;
        else {
            complete = false;
            add_gap("own_overlord", "reciprocal_subject_link_unverified", J(nullptr));
        }
    }

    AgreementIndex index{};
    const bool index_readable = ReadAgreementIndex(base, index);
    if (!index_readable) {
        if (agreements) return Deny("subject_contract_manager_unreadable");
        complete = false;
        add_gap("agreement_index", "manager_unreadable", J(nullptr));
    }
    std::vector<Id> agreement_ids(index.count);
    if (index.count != 0 &&
        !engine::Copy(agreement_ids.data(), index.ids, static_cast<std::size_t>(index.count) * sizeof(Id))) {
        return Deny("subject_agreement_index_unreadable");
    }
    AgreementIndex index_after_copy{};
    if (index_readable && (!ReadAgreementIndex(base, index_after_copy) || !SameAgreementIndex(index, index_after_copy))) {
        return Deny("subject_agreement_index_unreadable");
    }

    std::vector<EligibleAgreement> eligible;
    std::set<Id> seen_eligible;
    std::uint64_t unclassified = 0;
    std::uint64_t duplicate_eligible = 0;
    for (const auto id : agreement_ids) {
        if (id == InvalidId) {
            ++unclassified;
            complete = false;
            continue;
        }
        const auto object = Resolve(base, kAgreementDatabaseRva, kAgreementIdOffset, id);
        if (!object) {
            ++unclassified;
            complete = false;
            continue;
        }
        Id owner{};
        Id target{};
        if (!engine::Read(object + agreement::owner, owner) || !engine::Read(object + agreement::target, target)) {
            ++unclassified;
            complete = false;
            continue;
        }
        const bool actor_owner = owner == country_id;
        const bool actor_target = target == country_id;
        if (actor_owner == actor_target) continue;
        const auto other = actor_owner ? target : owner;
        if (other == InvalidId || other == country_id) continue;
        const auto subject_it = subject_by_id.find(other);
        const bool is_overlord = overlord && other == leader;
        if (!is_overlord && subject_it == subject_by_id.end()) continue;
        const auto partner = is_overlord ? overlord : subject_it->second->object;
        if (Resolve(base, db::CCountry, rt::CCountry_id, other) != partner) {
            ++unclassified;
            complete = false;
            continue;
        }
        Id active_status{};
        if (!engine::Read(object + agreement::active_status, active_status)) {
            ++unclassified;
            complete = false;
            continue;
        }
        if (!seen_eligible.insert(id).second) {
            ++duplicate_eligible;
            complete = false;
            add_gap("agreement_index", "duplicate_eligible_reference", J(id));
            continue;
        }
        eligible.push_back(EligibleAgreement{id, object, owner, target, is_overlord ? country_id : other, actor_owner, active_status});
    }
    if (unclassified != 0) {
        J gap = {{"reference", "agreement_index"}, {"reason", "unclassified_reference"}};
        // An unreadable manager slot may belong to an unrelated empire.
        gaps.push_back(std::move(gap));
    }
    std::sort(eligible.begin(), eligible.end(),
        [](const EligibleAgreement& a, const EligibleAgreement& b) { return a.id < b.id; });

    std::map<Id, std::pair<std::uint64_t, std::uint64_t>> agreement_totals;
    for (const auto& entry : eligible) {
        auto& [total, active] = agreement_totals[entry.subject];
        ++total;
        if (entry.active_status == 0) ++active;
    }

    const auto total = static_cast<std::uint64_t>(agreements ? eligible.size() : subjects.size());
    const auto begin = (std::min)(static_cast<std::uint64_t>(offset), total);
    const auto end = (std::min)(total, begin + static_cast<std::uint64_t>(limit));
    J rows = J::array();
    bool page_complete = true;
    for (auto i = begin; agreements && i < end; ++i) {
        const auto& entry = eligible[static_cast<std::size_t>(i)];
        auto result = ReadAgreementRow(base, entry);
        result.row["actor_role"] = entry.subject == country_id ? "subject" : "overlord";
        result.row["overlord_country_id"] = entry.subject == country_id ? leader : country_id;
        if (result.gap) {
            page_complete = false;
            complete = false;
            add_gap("agreement", result.gap, J(eligible[static_cast<std::size_t>(i)].id));
        }
        rows.push_back(std::move(result.row));
    }

    // Stability checks after reading the page. A changed native object makes
    // this response incomplete instead of claiming it is a single snapshot.
    Relationship self_after{};
    if (!ReadRelationship(actor, self_after) || !SameRelationship(self_after, self_relationship)) {
        return Deny("subject_actor_relationship_changed");
    }
    if (overlord && (Resolve(base, db::CCountry, rt::CCountry_id, leader) != overlord ||
        !leaderContainsActor(overlord))) return Deny("subject_overlord_relationship_changed");
    for (const auto& subject : subjects) {
        Relationship after{};
        if (Resolve(base, db::CCountry, rt::CCountry_id, subject.id) != subject.object ||
            !ReadRelationship(subject.object, after) ||
            !SameRelationship(after, subject.relationship)) {
            return Deny("subject_relationship_changed");
        }
    }
    std::vector<Id> raw_subjects_after;
    Id subject_ref_count_after{};
    if (!ReadRawIdArray(actor, country::subjects, kMaxCountryRefs, raw_subjects_after, subject_ref_count_after) ||
        subject_ref_count_after != subject_ref_count || raw_subjects_after != raw_subjects) {
        return Deny("subject_roster_changed");
    }
    AgreementIndex index_final{};
    if (index_readable && (!ReadAgreementIndex(base, index_final) ||
        !SameAgreementIndex(index_after_copy, index_final))) return Deny("subject_agreement_index_changed");
    if (index_readable && index.count) {
        std::vector<Id> again(index.count);
        if (!engine::Copy(again.data(), index.ids, again.size() * sizeof(Id)) || again != agreement_ids)
            return Deny("subject_agreement_index_changed");
    }
    if (!authority::Actor(base, country_id, actor)) return Deny("subject_actor_not_authorized");

    const bool counts_readable = index_readable && !unclassified && !duplicate_eligible;
    for (auto i = begin; !agreements && i < end; ++i) {
        const auto& subject = subjects[static_cast<std::size_t>(i)];
        std::uint64_t total_agreements = 0;
        std::uint64_t active_agreements = 0;
        if (const auto counts = agreement_totals.find(subject.id); counts != agreement_totals.end()) {
            total_agreements = counts->second.first;
            active_agreements = counts->second.second;
        }
        rows.push_back({
            {"country_id", subject.id},
            {"name", CountryName(base, subject.object)},
            {"relationship", "direct_subject"},
            {"overlord_country_id", country_id},
            {"subject_date_raw", subject.relationship.subject_date},
            {"integration",subject_integration::Describe(base,country_id,subject.id,true)},
            {"loyalty_raw", std::to_string(subject.relationship.loyalty)},
            {"loyalty",static_cast<double>(subject.relationship.loyalty)/diplomatic_terms::Scale},
            {"agreements_total", counts_readable ? J(total_agreements) : J(nullptr)},
            {"active_agreements_total", counts_readable ? J(active_agreements) : J(nullptr)}
        });
    }
    J self = {
        {"country_id", country_id},
        {"name", CountryName(base, actor)},
        {"overlord_country_id", self_relationship.overlord == InvalidId ? J(nullptr) : J(self_relationship.overlord)},
        {"subject_date_raw", self_relationship.subject_date},
        {"loyalty_raw", std::to_string(self_relationship.loyalty)},
        {"loyalty",static_cast<double>(self_relationship.loyalty)/diplomatic_terms::Scale},
        {"overlord_verified", leader == InvalidId ? J(nullptr) : J(overlord != 0)},
        {"overlord_name", overlord ? CountryName(base, overlord) : J(nullptr)},
        {"direct_subject_ref_count", subject_ref_count},
        {"direct_subject_count", static_cast<std::uint64_t>(subjects.size())}
    };
    if(overlord&&leader!=InvalidId)self["integration"]=subject_integration::Describe(base,leader,country_id,false);
    J omitted = J::array({
        "localized_agreement_status_and_enum_names",
        "date_unit_conversion",
        "third_party_agreements",
        "agreement_flags_and_variables"
    });
    return J{
        {"available", true},
        {"section", agreements ? "subject_agreements" : "subjects"},
        {"scope", "authorized_country_and_reciprocal_direct_relations"},
        {"country_id", country_id},
        {"self", std::move(self)},
        {"total_count", total},
        {"count_scope", "verified_rows"},
        {"agreement_count", counts_readable ? J(eligible.size()) : J(nullptr)},
        {"offset", offset},
        {"limit", limit},
        {"row_count", static_cast<std::uint64_t>(rows.size())},
        {"next_offset", end < total ? J(end) : J(nullptr)},
        {"rows", std::move(rows)},
        {"page_complete", page_complete},
        {"readback_complete", complete},
        {"duplicate_eligible_agreement_ref_count", duplicate_eligible},
        {"reference_gaps", std::move(gaps)},
        {"omitted", std::move(omitted)}
    };
}
} // namespace ai_player::subject_details
