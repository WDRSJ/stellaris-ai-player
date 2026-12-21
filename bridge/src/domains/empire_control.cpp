#include "domains/empire_control.hpp"
#include "domains/outpost.hpp"
#include "domains/special_native.hpp"
#include "domains/military.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/diplomatic_action.hpp"
#include "domains/diplomatic_inbox.hpp"
#include "domains/colony_resolver.hpp"
#include "domains/economy_research.hpp"

namespace ai_player::actions {
namespace {
using Id=std::uint32_t;
using Address=std::uintptr_t;
using engine::InvalidId;
void Availability(Assessment& m, std::optional<bool> available, std::string reason, bool query=false) {
    m.now=available;
    m.query_required=query;
    m.availability_reason=available.value_or(false)?"":std::move(reason);
}
// A bounded search may prove a positive. Exhaustion of the sampling budget
// without a witness never proves that the empire has no valid targets.
void Domestic(Address base,Address owner,Id country,Mask allowed,Metrics& m) {
    if (allowed[0]) {
        const auto tech=QueryEconomyResearch(base,owner,country,"get_research",0,100);
        if (tech.is_object() && tech.contains("areas")) {
            bool open=false, legal=false, incomplete=false;
            for (const auto& area : tech.at("areas")) {
                if (area.at("queued_items")!=0) continue;
                open=true;
                incomplete |= !area.at("page").at("next_offset").is_null()
                    || !area.value("candidate_readback_complete",false);
                for (const auto& c : area.at("candidates")) {
                    incomplete |= c.at("availability").is_null();
                    legal |= c.at("availability")==true;
                }
            }
            if (legal) Availability(m[0],true,{});
            else if (!open) Availability(m[0],false,"research_slots_busy");
            else if (incomplete) Availability(m[0],{},"research_readback_incomplete");
            else Availability(m[0],{},"no_open_research_choice",true);
        }
    }
    if (!allowed[1]) return;
    const auto colonies=construction::OwnedColonies(base,country);
    if (!colonies.readable) return Availability(m[1],{},"colony_registry_unavailable");
    Availability(m[1],false,"no_colony_queue");
    for (const auto& e : colonies.entries) {
        if (!e.reason.empty()) { Availability(m[1],{},"colony_readback_incomplete"); continue; }
        // Never expand an entire MOD catalog on a control-state heartbeat.
        if (e.target.queue) return Availability(m[1],{},"query_planet_build_options",true);
    }
}
void Civilian(Address base,Id country,Mask allowed,Metrics& m) {
    const auto list=space::CivilianRegistry(base,country);
    if (!list) {
        for (int i:{2,3,4}) Availability(m[i],{},"fleet_registry_unavailable");
        return;
    }
    Id science=InvalidId,constructor=InvalidId;
    bool ship=false, scientist=false;
    std::vector<Id> payloads;
    for (const auto& f:*list) {
        if (!f.controlled || !f.owned || !f.readable) continue;
        ship|=f.science;
        scientist|=f.can_survey;
        if (!f.orders_readable || !f.spatial_readable || f.order_count || f.is_moving || f.in_ftl) continue;
        if (f.colonizer && f.colonizing_species_id!=InvalidId && f.member_ids.size()==1)
            payloads.push_back(f.colonizing_species_id);
        else if (f.constructor) constructor=f.fleet_id;
        else if (f.can_survey) science=f.fleet_id;
    }
    Availability(m[2],false,!ship?"missing_science_ship":!scientist?"missing_scientist":"science_ship_busy");
    Availability(m[3],false,"no_idle_constructor");
    Availability(m[4],false,"no_idle_colonizer_with_species");
    const bool survey=allowed[2] && science!=InvalidId, expand=allowed[3] && constructor!=InvalidId;
    if (survey || expand) {
        const auto table=engine::OpenReferenceTable(base,sdk::db::CGalacticObject);
        bool complete=table.slots!=0;
        unsigned samples{}, probes{};
        std::string reason="no_surveyed_unowned_system";
        for (Id i=0;i<table.capacity;++i) {
            Id id{},owner{};
            const auto sys=table.At(i);
            if (!sys || !engine::Read(sys+sdk::rt::CGalacticObject_id,id) || id==InvalidId ||
                (id & sdk::rt::TPdxRef_index_mask)!=i || !engine::Read(sys+sdk::rt::CGalacticObject_owner,owner)) continue;
            if (++samples>2048) {complete=false;break;}
            const auto s=space::ReadSurveyState(base,country,id);
            if (!s.readable || !s.known || !s.survey_readable) continue;
            if (survey && !s.surveyed) Availability(m[2],true,{});
            if (expand && !m[3].now.value_or(false) && s.surveyed && owner==InvalidId) {
                if (++probes>12) {complete=false;break;}
                Json quote=Json::object();
                outpost::Describe(base,s,quote,constructor);
                if (quote["can_build_outpost"]==true) Availability(m[3],true,{});
                else if (quote["outpost_unavailable_reason"].is_string()) reason=quote["outpost_unavailable_reason"];
            }
            if ((!survey || *m[2].now) && (!expand || *m[3].now)) break;
        }
        if (survey && !*m[2].now) Availability(m[2],complete?std::optional(false):std::nullopt,"no_observed_survey_target");
        if (expand && !*m[3].now) Availability(m[3],complete?std::optional(false):std::nullopt,reason);
    }
    if (allowed[4] && !payloads.empty()) {
        const auto page=space::QueryColonizationOptions(base,country,0,8);
        if (!page.is_object()) return Availability(m[4],{},"planet_registry_unavailable");
        Availability(m[4],page.at("next_offset").is_null()?std::optional(false):std::nullopt,"no_observed_colonization_target");
        for (const auto& row:page.at("options")) {
            if (row.at("can_colonize")!=true || row.at("colonization_mission")!=false) continue;
            if (!row.at("species_options").is_array()) {
                Availability(m[4],{},"species_eligibility_unavailable");
                continue;
            }
            for (const auto& s:row.at("species_options"))
                if (s.at("colonization_eligible")==true && std::ranges::find(payloads,s.at("species_id").get<Id>())!=payloads.end())
                    return Availability(m[4],true,{});
            Availability(m[4],{},"no_observed_eligible_payload");
        }
    }
}
}
Metrics Evaluate(Address base,Id country,Mask available,bool details) {
    Metrics m{};
    const auto rules=colonization::EmpireRules(base,country);
    m[2].applicable=rules.science;
    m[2].applicability_reason=rules.science_reason;
    m[3].applicable=rules.outpost;
    m[3].applicability_reason=rules.outpost_reason;
    m[4].applicable=m[5].applicable=rules.colonization;
    m[4].applicability_reason=m[5].applicability_reason=rules.colonization_reason;
    const auto owner=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    // The legacy control domains operate on the country's research manager
    // and typed colony registry. No stockpile, open slot or idle queue is required.
    if (!owner || !construction::OwnedColonies(base,country).readable) {
        m[1].applicable.reset();
        m[1].applicability_reason="colony_registry_unavailable";
    }
    if (!owner || QueryEconomyResearch(base,owner,country,"get_research",0,1).is_null()) {
        m[0].applicable.reset();
        m[0].applicability_reason="research_registry_unavailable";
    }
    // Menu potential provides a positive witness even with an empty treasury.
    // Missing builders or a bounded scan cannot exclude an entire civilization.
    auto& special=m[6];
    special.applicable.reset();
    special.applicability_reason="special_builder_potential_unknown";
    if (owner && available[6]) {
        const auto builders=space::SpecialBuilders(base,country);
        unsigned probed{};
        if (builders) for (const auto& b:*builders) {
            if (++probed>16) break;
            if (special_native::Applicable(base,country,b.fleet_id)!=true) continue;
            special.applicable=true;
            if (!details) break;
            if (!b.idle || b.system_id==InvalidId) continue;
            const auto page=special_native::Options(base,country,b.fleet_id,b.system_id);
            if (page.is_object() && page.contains("currently_available") && page.at("currently_available")==true) {
                Availability(special,true,{});
                break;
            }
            Availability(special,{},"check_specific_system_and_direction",true);
        }
    }
    m[7].applicable.reset();
    m[7].applicability_reason="military_fleet_registry_unknown";
    m[8].applicable.reset();
    m[8].applicability_reason="no_observed_military_shipyard_design";
    if (owner && available[7]) if (auto v=military::Observe(base,country)) {
        if (!v->fleets.empty()) {
            m[7].applicable=true;
            Availability(m[7],{},"query_action_and_target",true);
        } else m[7].applicability_reason="no_observed_military_fleet";
    }
    if (owner && available[8]) {
        const auto q=colonizer_build::MilitaryOptions(base,country,0,1);
        if (q.contains("options") && !q.at("options").empty()) {
            m[8].applicable=true;
            if (details) Availability(m[8],colonizer_build::CanBuildMilitary(base,country),"no_affordable_military_design");
        }
    }
    auto& dip=m[9];
    dip.applicable.reset();
    dip.applicability_reason="no_verified_diplomatic_contact";
    diplomacy::relations::List contacts;
    if (owner && available[9] && contacts.Open(owner)) {
        unsigned examined{};
        for (Id i=0;i<contacts.count && examined<2;++i) {
            const auto row=contacts.At(i,country);
            if (!row.Communicated() || !diplomacy::Known(base,country,row.target)) continue;
            ++examined;
            dip.applicable=true;
            Availability(dip,{},"query_specific_diplomatic_action",true);
            if (!details) break;
            const auto menu=diplomatic_action::Options(base,engine::Pointer(base+sdk::glob::g_CurrentGameState),country,row.target);
            if (!menu.contains("actions")) continue;
            for (const auto& item:menu.at("actions")) if (
                item.contains("currently_available") && item.at("currently_available")==true) {
                Availability(dip,true,{});
                break;
            }
            if (dip.now.value_or(false)) break;
        }
        if (details && !dip.now.value_or(false)) {
            const auto box=diplomatic_inbox::Read(base,country);
            for (const auto& offer:box.at("offers")) {
                if (offer.at("can_accept")==true || offer.at("can_reject")==true) {
                    dip.applicable=true;
                    Availability(dip,true,{});
                    break;
                }
            }
        }
    }
    for (size_t i=10;i<registry.size();++i) {
        if (!owner) {
            m[i].applicable.reset();
            m[i].applicability_reason="country_unavailable";
        }
        Availability(m[i],{},i==10?"query_resident_and_army_type":i==11?"query_army_transport":
            i==12?"query_army_and_combat_target":"query_managed_event",true);
    }
    if (!details || !owner) return m;
    const auto allowed=Eligible(available,m);
    Domestic(base,owner,country,allowed,m);
    Civilian(base,country,allowed,m);
    if (allowed[5]) {
        const auto eligible=colonization::ListSpecies(base,country);
        if (!eligible) Availability(m[5],{},"species_list_unavailable");
        else if (eligible->empty()) Availability(m[5],false,"no_eligible_species");
        else {
            const auto ok=colonizer_build::CanBuild(base,country,*eligible);
            Availability(m[5],ok,ok?"no_affordable_shipyard_design":"shipyard_readback_incomplete");
        }
    }
    return m;
}
} // namespace ai_player::actions
