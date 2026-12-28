#pragma once
#include "core/diplomatic_pages.hpp"
#include <functional>
#include <utility>

namespace ai_player::m56::operation_pages {
using Json=nlohmann::json;
inline constexpr std::size_t MaxOffset=1048576, Inline=8192;
inline bool requested(const Json& args){
    return args.contains("detail_receipt_offset")||args.contains("detail_version");
}
inline bool valid(const Json& args){
    if(!requested(args))return true;
    if(args.contains("army_receipt_offset")||args.contains("diplomatic_receipt_offset"))return false;
    const auto n=args.find("detail_receipt_offset");
    if(n==args.end()||!n->is_number_integer()||*n<0||*n>MaxOffset)return false;
    if(const auto v=args.find("detail_version");v!=args.end()){
        if(!v->is_string())return false;
        const auto& s=v->get_ref<const std::string&>();
        if(s.empty()||s.size()>20||s.find_first_not_of("0123456789")!=std::string::npos)return false;
    }
    return true;
}
// Only an already-authorized, public ledger copy enters here. Keep the
// dedicated manifest, ballot and archive protocols independent of this view.
inline bool relevant(const Json& r){
    const auto m=r.find("method");
    if(m==r.end()||!m->is_string())return false;
    for(const char* name:{"set_domain_control","create_ship_design","update_ship_design",
                          "order_survey","order_fleet_move","order_military_action","order_colonization",
                          "order_build_special_expansion","order_build_outpost","queue_construction",
                          "build_military_ship","build_colony_ship","recruit_army","embark_army",
                          "declare_war","offer_peace","set_research","claim"})
        if(*m==name)return true;
    return false;
}
inline Json header(const Json& r){
    Json h=Json::object();
    for(const char* name:{"operation_id","method","operation_phase","status","action","source","sequence",
            "country_id","control_version","execution_stage","submitted","host_executed","peer_executed",
            "execution_verified","operation_confirmed","native_confirmed","charge_confirmed","refund_confirmed",
            "readback_confirmed","completion_confirmed","completion_basis","partial_execution","last_event",
            "do_not_retry","deduplicated","reason","project_id","species_id","design_id","base_design_id",
            "new_design_id","fleet_id","planet_id","colony_id","native_order_id","queue_item_id","ship_id",
            "native_design_method","revision_mode","source_preserved","replaces_existing","dual_saved_layout_confirmed",
            "dual_source_references_confirmed","station_platform_references_preserved","design_stage_count",
            "target_design_id","refit_group_count","refit_groups_truncated","pending_physical_refit_count",
            "native_equivalent_rebindings","pending_targets_cleared","equivalent_pending_targets_retained",
            "charge_matches_queue_records","reinforcement_item_count","queued_reinforcements_remaining",
            "original_ship_count","verified_ship_count","original_ships_at_primary","original_ships_unlocated","result_ship_count","additional_ship_count",
            "vivarium_critter_id","previous_vivarium_count","vivarium_count","critter_removed",
            "reinforcement_deliveries_witnessed","reinforcement_factory_delivery_confirmed","reinforcements_joined",
            "reinforcements_ever_joined","reinforcement_target_state","reinforcement_unwitnessed_retired_items",
            "factory_ship_ids_truncated","currently_verified_ship_count",
            "reinforcement_common_fleet_id","reinforcement_common_original_hulls","reinforcement_original_hull_count",
            "reinforcements_with_original_hulls","reinforcements_in_other_fleets",
            "delivery_samples_truncated","template_target_assignments","physical_refit_confirmed","native_hull_selection_verified",
            "paid_join_raised_satisfied_quota","quota_change_ship_id","quota_change_design_id",
            "quota_change_sequence","quota_before_join","quota_after_join","prejoin_census_truncated",
            "template_id","template_paid_rows_removed","template_cancelled_item_count","template_linked_item_count",
            "template_unlinked_item_count","template_linkage_complete","template_queue_conflicts","refund_scope",
            "cancelled_queue_count","remaining_queue_count","all_items_cancelled","template_cancellation_observed",
            "prior_pair","origin_world_id","rejoin_observation",
            "same_country_order_reobserved","same_country_project_reobserved","project_state","project_status_raw",
            "days_left","days_left_raw","progress_raw","last_progress_raw","progress_needed_raw"}){
        auto v=r.find(name);
        if(v!=r.end()&&v->is_primitive()&&(!v->is_string()||v->get_ref<const std::string&>().size()<=192))h[name]=*v;
    }
    // Preserve all original rows in detail_receipt. Most small reinforcements can
    // be followed by ID in a single read, including moves after initial arrival.
    if(auto ids=r.find("factory_ship_ids");ids!=r.end()&&ids->is_array()&&ids->size()<=128)
        h["factory_ship_ids"]=*ids;
    const auto deliveries=r.find("reinforcement_deliveries");
    if(deliveries!=r.end()&&deliveries->is_array()&&!deliveries->empty()){
        Json sample=Json::array();
        for(const auto& row:*deliveries){
            if(sample.size()>=6)break;
            if(!row.is_object())continue;
            Json d=Json::object();
            for(auto key:{"queue_item_id","ship_id","current_fleet_id","factory_delivery_confirmed",
                         "ever_verified_at_target","currently_at_original_fleet","current_membership_verified","still_queued",
                         "queue_retired_without_factory_receipt","current_fleet_original_hull_count"}){
                auto v=row.find(key);
                if(v!=row.end()&&(v->is_null()||v->is_boolean()||v->is_number_integer()))d[key]=*v;
            }
            if(!d.empty())sample.push_back(std::move(d));
        }
        h["delivery_preview_truncated"]=sample.size()<deliveries->size()||(r.contains("delivery_samples_truncated")&&r["delivery_samples_truncated"]==true);
        h["delivery_preview"]=std::move(sample);
    }
    return h;
}
inline void summary(Json& r){
    if(!relevant(r)||r.dump().size()<=Inline)return;
    r=header(r);
    r["detail_receipt_offset"]=0;
    r["original_evidence_retained"]=true;
}
inline bool page(Json& r,const Json& args){
    if(!relevant(r))return !requested(args);
    if(!requested(args)&&r.dump().size()<=Inline)return true;
    auto h=header(r);
    Json body=Json::object();
    for(auto& [name,v]:r.items())if(!h.contains(name))body[name]=std::move(v);
    if(body.empty())return false;
    // The continuation token only detects changes between reads. It is
    // neither an authorization credential nor an input to the simulation.
    const auto version=std::to_string(std::hash<std::string>{}(body.dump()));
    const bool restart=args.contains("detail_version")&&args.at("detail_version")!=version;
    diplomatic_pages::Collector c;
    c.from=restart?0:args.value("detail_receipt_offset",std::size_t{});
    c.visit(body);
    if(c.from>=c.total||c.total>MaxOffset||c.rows.empty())return false;
    const auto next=c.from+c.rows.size();
    h["detail_receipt"]={{"offset",c.from},{"total",c.total},{"count",c.rows.size()},
        {"version",version},{"restarted",restart},{"has_more",next<c.total},
        {"next_offset",next<c.total?Json(next):Json(nullptr)},{"rows",std::move(c.rows)}};
    h["original_evidence_retained"]=true;
    r=std::move(h);
    return true;
}
inline bool project(Json& data,const Json& args){
    if(!valid(args)||!diplomatic_pages::project(data,args))return false;
    if(!data.contains("operations")||!data.at("operations").is_array()||data.at("operations").size()!=1)
        return !requested(args);
    auto& r=data.at("operations").at(0);
    if(!page(r,args))return false;
    if(data.contains("operation")&&r.contains("detail_receipt"))data["operation"]=r;
    return true;
}
inline Json unavailable(const Json& args){
    if(args.contains("diplomatic_receipt_offset"))return diplomatic_pages::unavailable();
    return {{"status","invalid_target"},{"reason","original_receipt_detail_unavailable"},
            {"operations",Json::array()},{"operation_count",0},{"more_operations",false}};
}
} // namespace ai_player::m56::operation_pages
