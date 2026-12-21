#pragma once
#include "domains/fleet_control.hpp"
#include "domains/construction_control.hpp"
#include <array>
#include <algorithm>

namespace ai_player::actions {
// The only mutable controls are the actual domain and object controls.
// Presets are plans over those controls, never a parallel mode variable.
struct Action { const char* name; const char* domain; };
inline constexpr std::array registry{
    Action{"research_selection", "research_hold"},
    Action{"colony_construction", "construction_hold"},
    Action{"science_ship_move_survey", "exploration_hold"},
    Action{"constructor_move_outpost", "expansion_hold"},
    Action{"colonization","colonization_hold"},
    Action{"colonizer_build","colonizer_build_hold"},
    Action{"special_expansion","special_expansion_hold"},
    Action{"military","military"},
    Action{"ship_construction","ship_construction"},
    Action{"diplomacy","diplomacy"},
    Action{"army_recruitment","army_recruitment"},
    Action{"army_transport","army_transport"},
    Action{"army_combat","army_combat"},
    Action{"event_resolution","event_resolution"}
};
using Mask = std::array<bool,registry.size()>;

struct Assessment {
    std::optional<bool> applicable{true}, now;
    std::string applicability_reason, availability_reason{"not_sampled"};
    bool query_required{};
};
inline std::string_view AvailabilityState(bool supported,const Assessment& m) {
    if (!supported || m.applicable==false) return "unavailable";
    if (!m.applicable) return "unknown";
    if (m.now.has_value()) return *m.now ? "available" : "unavailable";
    return m.query_required ? "query_required" : "unknown";
}
using Metrics = std::array<Assessment, registry.size()>;
inline Mask Eligible(Mask available,const Metrics& metrics) {
    for (size_t i=0;i<available.size();++i) available[i] &= metrics[i].applicable.value_or(false);
    return available;
}
Metrics Evaluate(std::uintptr_t base,std::uint32_t country,Mask available,bool details);

struct Plan {
    Mask desired{}, apply{};
    bool reset{}, release{};
};

inline std::optional<Plan> Parse(std::string_view method, const Json& params, Mask current, Mask available) {
    Plan p{current};
    if (method == "set_domain_control") {
        if (params.size()!=2 || !params.contains("domain") || !params.contains("enabled") ||
            !params.at("enabled").is_boolean()) return {};
        for (size_t i=0;i<registry.size();++i) if (params.at("domain")==registry[i].domain) {
            p.apply[i]=true;
            p.desired[i]=params.at("enabled").get<bool>();
            return p;
        }
        return {};
    }
    if (method!="set_empire_control_mode" || !params.contains("mode") || !params.at("mode").is_string() ||
        params.size()!=1u+params.contains("managed_actions")) return {};
    if (params.at("mode")=="hybrid") {
        if (!params.contains("managed_actions")) return p;
        if (!params.at("managed_actions").is_array()) return {};
        p.desired.fill(false);
        p.apply.fill(true);
        for (const auto& name : params.at("managed_actions")) {
            const auto it = std::ranges::find_if(registry,[&](const Action& a){ return name==a.name; });
            if (it==registry.end() || p.desired[it-registry.begin()]) return {};
            p.desired[it-registry.begin()]=true;
        }
        return p;
    }
    if (params.contains("managed_actions") || (params.at("mode")!="native" && params.at("mode")!="full_control"))
        return {};
    p.reset=true;
    p.release=params.at("mode")=="native";
    p.apply.fill(true);
    p.desired=p.release ? Mask{} : available;
    return p;
}

inline Json Report(Mask held, Mask available, Json policy, bool partial,const Metrics& metrics={}) {
    Json managed=Json::array(), native=Json::array(), unsupported=Json::array();
    Json excluded=Json::array(), details=Json::object();
    const auto eligible=Eligible(available,metrics);
    bool full=true;
    for (size_t i=0;i<registry.size();++i) {
        policy[registry[i].domain]=held[i];
        const bool active=held[i] && eligible[i];
        const auto& m=metrics[i];
        const auto why=m.applicability_reason.empty() ? "empire_rules_unknown" : m.applicability_reason;
        if (!m.applicable.value_or(false))
            excluded.push_back({{"action",registry[i].name},{"reason",why},
                {"empire_applicable",m.applicable?Json(false):Json("unknown")}});
        const auto state=AvailabilityState(available[i],m);
        const bool now=state=="available";
        // A partial domain can submit actions without controlling the native AI.
        // This report never enables a hook. Parse/Apply still use the live mask.
        details[registry[i].name]={{"engine_supported",true},{"runtime_verified",available[i]},
            {"control_supported",available[i] && i!=12 && i!=13},
            {"control_mode_supported",available[i]},
            {"empire_applicable",m.applicable?Json(*m.applicable):Json("unknown")},
            {"currently_available",now},{"availability_known",now || state=="unavailable"},
            {"availability_state",state},{"currently_available_state",state},{"mp_supported",false},
            {"applicability_reason",m.applicable.value_or(false)?Json(nullptr):Json(why)},
            {"unavailable_reason",now?Json(nullptr):!available[i]?Json("runtime_profile_unverified"):
                !eligible[i]?Json(why):Json(m.availability_reason)}};
        if (!available[i]) unsupported.push_back(registry[i].name);
        if (i>=10) {
            auto& d=details[registry[i].name];
            d["managed"]=active;
            d["exclusive"]=false;
            d["native_ai_suppression"]=!active ? "none" :
                i==10 ? "local_resident_recruitment_while_own_order_queued" :
                i==11 ? "idle_transport_coordinate_move_only" : "none";
            d["native_ai_may_act"]=true;
        }
        if (eligible[i] && !active) full=false;
        (active?managed:native).push_back(registry[i].name);
    }
    for (const auto* name : {"mining_and_research_stations","leader_recruitment_assignment"}) native.push_back(name);
    for (const auto& item : policy.at("fleet_assignments"))
        if (!item.value("dsh_managed",false)) partial=true;
    const bool any=!managed.empty() || partial || !policy.at("fleet_assignments").empty() ||
                   policy.value("active_fleet_count",0u)>0;
    policy["mode"]=!any?"native":full && !partial?"full_control":"hybrid";
    policy["managed_actions"]=std::move(managed);
    policy["native_actions"]=std::move(native);
    policy["unsupported_actions_scope"]="domain_mode_unavailable_check_atomic_action";
    policy["unsupported_actions"]=std::move(unsupported);
    policy["inapplicable_actions"]=std::move(excluded);
    policy["action_capabilities"]=std::move(details);
    policy["object_overrides"]=partial;
    return policy;
}

inline Mask Current(const PlayerManager& players, const Json& policy, bool& partial) {
    const auto research = players.ResearchControl();
    const auto n = std::ranges::count_if(research,[](const auto& a){return a.value("control_mode","")=="manual_hold";});
    const auto [colony, overrides] = construction::DomainHold();
    partial = (n>0 && n!=3) || overrides;
    return {n==3,colony,policy.value("exploration_hold",false),policy.value("expansion_hold",false),
        policy.value("colonization_hold",false),policy.value("colonizer_build_hold",false),policy.value("special_expansion_hold",false),
        policy.value("military",false),policy.value("ship_construction",false),policy.value("diplomacy",false),
        policy.value("army_recruitment",false),policy.value("army_transport",false),
        policy.value("army_combat",false),policy.value("event_resolution",false)};
}

inline Json Read(const PlayerManager& players, const fleets::Control& controls, std::uint32_t country, Mask available,const Metrics& metrics={}) {
    auto policy=controls.Policy(country);
    bool partial{};
    const auto mask=Current(players,policy,partial);
    return Report(mask,available,std::move(policy),partial,metrics);
}

inline fleets::Answer Apply(PlayerManager& players, fleets::Control& controls, std::uint32_t country,
                            Mask available, std::string_view method, const Json& params,const Metrics& metrics={}) {
    bool partial{};
    const auto current=Current(players,controls.Policy(country),partial);
    const auto eligible=Eligible(available,metrics);
    auto plan=Parse(method,params,current,eligible);
    if (!plan) return {"invalid_request",{{"reason","invalid_action_selection"}}};
    const auto& p=*plan;
    for (size_t i=0;i<registry.size();++i)
        if (p.apply[i] && p.desired[i] && !eligible[i]) {
            auto result=Read(players,controls,country,available,metrics);
            result["reason"]=result.at("action_capabilities").at(registry[i].name).at("unavailable_reason");
            result["action"]=registry[i].name;
            return {"unavailable_action",std::move(result)};
        }
    // Validate all choices before any changes. Re-read actual controls even on a partial failure.
    std::string status="ok";
    if (p.apply[0]) status=players.SetResearchMode("all",p.desired[0]?"manual_hold":"native",!p.desired[0]);
    if (status=="ok" && p.apply[1] && (available[1] || current[1])) {
        status=p.desired[1] ? construction::Dispatch("set_construction_mode",{{"planet_id","all"},{"mode","manual_hold"}}).status
                            : construction::Dispatch("release_construction_control",{{"planet_id","all"}}).status;
    }
    if (status=="ok" && std::any_of(p.apply.begin()+2,p.apply.end(),[](bool v){return v;}) &&
        !controls.Domains(country,p.desired[2],p.desired[3],p.reset,p.release,p.desired[4],p.desired[5],
            p.apply[4] && !p.desired[4] && (current[4] || method=="set_domain_control"),p.desired[6],p.desired[7],p.desired[8],p.desired[9],
            {p.desired[10],p.desired[11],p.desired[12],p.desired[13]}))
        status="unavailable_action";
    auto result=Read(players,controls,country,available,metrics);
    if (method=="set_empire_control_mode") {
        result["requested_mode"]=params.at("mode");
        if (params.at("mode")=="hybrid") {
            result["effective_mode"]=result["mode"];
            result["mode"]="hybrid";
        }
    }
    return {std::move(status),std::move(result)};
}
} // namespace ai_player::actions
