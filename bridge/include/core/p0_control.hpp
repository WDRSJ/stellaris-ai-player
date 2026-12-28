#pragma once
#include "core/operations.hpp"
#include "core/game_profile.hpp"
#include "core/army_wire.hpp"
#include "core/p0_business.hpp"
#ifdef M56_PRODUCTION
namespace ai_player::m56::effects {
J templateQueueLinks(const J& receipt,const J& nativeEffect) noexcept;
void retireTemplateQueues(const J& receipt) noexcept;
}
namespace ai_player::m56::submission {
void retire(const std::string&) noexcept;
bool queueAlreadyDelivered(const J&) noexcept;
void stopCancelledQueue(const J&) noexcept;
}
#endif
#include <algorithm>
#include <array>
#include <functional>

namespace ai_player::m56::p0 {
using Time=std::uint64_t;
inline constexpr Time Lease=6500;
inline unsigned domain(std::string_view m){
    if(missions::adapter(m))return 4;
    if(m=="queue_construction"||m=="set_construction_mode"||m=="release_construction_control")return 1;
    if(m=="set_research"||m=="set_research_mode"||m=="release_research_control")return 2;
    return 0;
}
inline bool business(std::string_view m){return missions::adapter(m)||m=="queue_construction"||m=="set_research";}
inline constexpr std::array constructionGrants{"replace_district","zone","upgrade_building","replace_building","repair_building"};
inline constexpr bool fleetQueueMethod(std::string_view method){
    return method=="order_fleet_move"||method=="order_survey"||method=="order_build_outpost"||
           method=="order_colonization"||method=="order_build_special_expansion"||
           method=="order_military_action"||method=="order_army_action";
}
inline bool validGrant(const J& allowed,const J& name){
    if(!token(name)||std::count(allowed.begin(),allowed.end(),name)!=1)return false;
    const auto& key=name.get_ref<const std::string&>();
    if(business(key))return true;
    if(key=="append_fleet_orders"||key=="replace_fleet_orders")
        return std::any_of(allowed.begin(),allowed.end(),[](const J& item){
            return item=="set_domain_control"||(item.is_string()&&fleetQueueMethod(item.get_ref<const std::string&>()));
        });
    const char* parent=key=="cast_vote"?"set_domain_control":key=="build_civilian_ship"?"build_military_ship":
        key=="war_invitation"?"respond_diplomatic_offer":
        key=="research_anomaly"||key=="auto_survey"?"order_survey":
        std::find(constructionGrants.begin(),constructionGrants.end(),key)!=constructionGrants.end()?"queue_construction":nullptr;
    return parent&&std::count(allowed.begin(),allowed.end(),J(parent))==1;
}
inline J bits(unsigned mask){return {{"construction",bool(mask&1)},{"research",bool(mask&2)}};}
inline bool full(const J& j,const char* key){
    return j.contains(key)&&j.at(key).is_number_integer()&&j.at(key)>=0&&j.at(key)<UINT32_MAX;
}
inline bool equalField(const J& a,const J& b,const char* k){
    return a.contains(k)&&!a.at(k).is_null()&&b.contains(k)&&a.at(k)==b.at(k);
}
inline bool sameNativeMethod(const J& h,const J& p){
    if(equalField(h,p,"method"))return true;
    // The peer sees no source or version in a save-as-new command. It
    // correctly decodes a creation. Only the original Host recipe can
    // distinguish this from a plain create. Replace still requires update.
    return h.value("method","")=="update_ship_design"&&p.value("method","")=="create_ship_design"&&
        h.contains("design_request")&&h.at("design_request").is_object()&&
        h.at("design_request").contains("expected_version")&&
        h.at("design_request").value("revision_mode","save_as_new_design")=="save_as_new_design"&&
        h.contains("effect")&&yes(h.at("effect"),"source_preserved")&&!yes(h.at("effect"),"replaces_existing")&&
        equalField(h,p,"paired_action")&&equalField(h,p,"effect");
}
// Require two independent Execute readbacks. Storage ACKs, quotes and the
// historical experiment flags never enter this predicate.
inline J reconcile(const J& local,const J& remote,const std::string& op,const std::string& action,
                   const J& args,unsigned country,unsigned source){
    if(!local.is_array()||!remote.is_array())return nullptr;
    J matched=nullptr;
    for(auto& h:local){
        if(!h.is_object()||!yes(h,"executed")||h.value("operation_id","")!=op||
           h.value("method","")!=action||!full(h,"country_id")||h.at("country_id")!=country||
           !full(h,"source")||h.at("source")!=source||!full(h,"sequence")||h.at("sequence")==0)continue;
        for(auto& p:remote){
            if(!p.is_object()||!yes(p,"executed")||!sameNativeMethod(h,p)||!equalField(h,p,"source")||
               !equalField(h,p,"country_id")||!equalField(h,p,"sequence"))continue;
            J r={{"method",action},{"operation_id",op},{"status","completed"},{"submitted",true},
                {"country_id",country},{"host_executed",true},{"peer_executed",true},{"execution_verified",true},{"confirmation_scope","dual_command_execute"},
                {"source",source},{"sequence",h.at("sequence")},{"readback_confirmed",true},{"do_not_retry",true}};
            if(h.contains("paired_action")){
                if(!missions::effectReceipt(h,p,args,r))return nullptr;
            }else if(action=="order_military_action"){
                if(h.value("action","")!="stance"||!equalField(h,args,"action")||!equalField(h,p,"action")||
                   !equalField(h,args,"fleet_id")||!equalField(h,args,"stance"))return nullptr;
                for(auto k:{"fleet_id","stance","stance_before","stance_after"}){
                    if(!full(h,k)||!equalField(h,p,k))return nullptr;
                    r[k]=h.at(k);
                }
                if(r.at("stance_before")>2||r.at("stance_after")>2||r.at("stance_before")==r.at("stance_after")||
                   r.at("stance_after")!=r.at("stance"))return nullptr;
                r.update({{"action","stance"},{"completion_confirmed",true},{"execution_stage","dual_stance_confirmed"}});
            }else if(action=="recruit_army"){
                for(auto k:{"planet_id","colony_id","species_id","army_type","queue_id","item_id"}){
                    if(!equalField(h,p,k)||(std::string_view(k)!="army_type"&&!full(h,k)))return nullptr;
                    r[k]=h.at(k);
                }
                for(auto k:{"planet_id","species_id","army_type","build_token"})if(!equalField(h,args,k))return nullptr;
                const bool charged=yes(h,"charge_confirmed")&&yes(p,"charge_confirmed")&&equalField(h,p,"charge_raw")&&
                    h.at("charge_raw").is_object()&&!h.at("charge_raw").empty();
                r.update({{"queue_item_id",h.at("item_id")},{"build_token",args.at("build_token")},
                    {"execution_stage","dual_recruitment_queue_confirmed"},{"lifecycle_phase","queued"},
                    {"delivery_confirmed",false},{"charge_count",charged?J(1):J(nullptr)},{"charge_confirmed",charged},
                    {"charge_raw",charged?h.at("charge_raw"):J(nullptr)},{"cost_raw",h.at("cost_raw")},
                    {"charge_matches_quote",charged&&h.at("cost_raw")==h.at("charge_raw")},{"charge_pending",!charged}});
            }else if(action=="resolve_event"){
                const bool dialog=h.value("selection_kind","")=="dialog_only";
                const auto selected=dialog?"selected_dialog_option":"recorded_option";
                for(auto k:{"event_instance_id","event_definition","option_index",selected}){
                    if(!full(h,k)||!equalField(h,p,k))return nullptr;
                    r[k]=h.at(k);
                }
                for(auto k:{"selection_kind","event_effect_observed","event_after_observed","event_cleanup_observed","event_still_open"}){
                    if(!equalField(h,p,k))return nullptr;
                    r[k]=h.at(k);
                }
                const bool archived=missions::archivedEvent(action,args);
                const auto& keys=choice_receipt::schema(args);
                if(archived){
                    if(dialog||args.value(keys.stage,"")!="select"||!equalField(h,p,keys.stage)||
                       !equalField(h,args,keys.stage)||!keys.same(h,p)||!keys.same(h,args)||
                       !equalField(h,args,"archive_operation_id")||!full(h,"archive_sequence")||
                       h.at("archive_sequence")==0||h.at("archive_sequence")==h.at("sequence")||
                       !equalField(h,p,"archive_sequence")||!full(h,keys.selectionStep)||h.at(keys.selectionStep)==0||
                       !full(h,keys.selectionHours)||!equalField(h,p,keys.selectionStep)||!equalField(h,p,keys.selectionHours))return nullptr;
                    keys.copy(r,h);
                    r.update({{keys.stage,"select"},{"archive_operation_id",h.at("archive_operation_id")},
                        {"archive_sequence",h.at("archive_sequence")},{keys.selectionStep,h.at(keys.selectionStep)},
                        {keys.selectionHours,h.at(keys.selectionHours)},{keys.confirmed,true},{keys.submitted,true}});
                }else{
                    if(choice_receipt::archived(h)||choice_receipt::archived(p)||!equalField(h,args,"event_token")||
                       !full(h,"subject_id")||!equalField(h,p,"subject_id")||!equalField(h,p,"subject_kind")||
                       !h.at("subject_kind").is_string()||h.at("subject_kind")=="unresolved")return nullptr;
                    r.update({{"subject_id",h.at("subject_id")},{"subject_kind",h.at("subject_kind")}});
                    if(h.at("subject_kind")=="ship"){
                        if(!full(h,"subject_fleet_id")||!equalField(h,p,"subject_fleet_id"))return nullptr;
                        r["subject_fleet_id"]=h.at("subject_fleet_id");
                    }else if(h.contains("subject_fleet_id")||p.contains("subject_fleet_id"))return nullptr;
                    for(auto k:{"open_on_binding","dialog_history_complete"}){
                        if(!h.contains(k)||!h.at(k).is_boolean())return nullptr;
                        r[k]=h.at(k);
                    }
                }
                if(!equalField(h,args,"event_instance_id")||
                   !equalField(h,args,"option_index")||h.at(selected)!=args.at("option_index")||
                   (!dialog&&h.at("selection_kind")!="resolve")||!yes(h,"event_effect_observed")||
                   h.at("event_after_observed")!=!dialog||h.at("event_cleanup_observed")!=!dialog||
                   h.at("event_still_open")!=dialog)return nullptr;
                if(!archived)r["event_token"]=args.at("event_token");
                r.update({{"execution_stage",archived?keys.selectionExecution:dialog?"dual_dialog_effect":"dual_event_history"},
                    {"resolution_confirmed",!dialog},{"completion_confirmed",true},{"refresh_event_token",dialog}});
            }else if(missions::adapter(action)){
                if(action=="order_army_action"){
                    if(h.value("action","")!="move"||!equalField(h,args,"action")||!equalField(h,p,"action")||
                       !full(h,"army_id")||!equalField(h,args,"army_id")||
                       !equalField(h,p,"transport_manifest")||!h.at("transport_manifest").is_array()||
                       h.at("transport_manifest").empty()||h.at("transport_manifest").size()>army_receipts::Limit)return nullptr;
                    unsigned matches{};
                    std::set<unsigned> armyRefs,shipRefs;
                    for(const auto& pair:h.at("transport_manifest")){
                        if(!pair.is_array()||pair.size()!=2||!pair.at(0).is_number_unsigned()||
                           !pair.at(1).is_number_unsigned()||pair.at(0)>=UINT32_MAX||pair.at(1)>=UINT32_MAX||
                           !armyRefs.insert(pair.at(0).get<unsigned>()).second||
                           !shipRefs.insert(pair.at(1).get<unsigned>()).second)return nullptr;
                        if(pair[0]==h.at("army_id")&&pair[1]==h.at("ship_id"))++matches;
                    }
                    if(matches!=1)return nullptr;
                    r.update({{"army_id",h.at("army_id")},{"action","move"},{"scope","entire_transport_fleet"},
                        {"army_count",h.at("transport_manifest").size()},{"transport_manifest",h.at("transport_manifest")}});
                }
                for(auto k:{"fleet_id","target_system_id","native_order_id"}){
                    if(!full(h,k)||!equalField(h,p,k))return nullptr;
                    r[k]=h.at(k);
                }
                if(!equalField(h,args,"fleet_id")||!equalField(h,p,"native_order_ids")||
                   !h.at("native_order_ids").is_array()||h.at("native_order_ids").empty()||
                   h.at("native_order_ids").size()>100||!full(h,"ship_id")||
                   (args.contains("ship_id")&&!equalField(h,args,"ship_id")))return nullptr;
                if(action=="order_colonization"){
                    if(!full(h,"planet_id")||!full(h,"loaded_species_id")||
                       !equalField(h,p,"ship_id")||!equalField(h,p,"loaded_species_id")||
                       h.at("native_order_ids").size()!=1||h.at("native_order_ids")[0]!=h.at("native_order_id")||
                       !equalField(h,p,"planet_id")||!equalField(h,args,"planet_id"))return nullptr;
                    r.update({{"status","accepted"},{"readback_confirmed",false},{"dual_colonizer_payload",true},
                        {"ship_consumption_confirmed",nullptr},{"ship_contribution_confirmed",false}});
                    r["planet_id"]=h.at("planet_id");r["loaded_species_id"]=h.at("loaded_species_id");
                }else if(action=="order_survey"){
                    const bool single=args.contains("planet_id");
                    if(!equalField(h,p,"ship_id")||!equalField(h,p,"survey_orders")||
                       ((!single||args.contains("target_system_id"))&&!equalField(h,args,"target_system_id"))||
                       (single?(!full(h,"planet_id")||!equalField(h,args,"planet_id")||!equalField(h,p,"planet_id")):
                           (h.contains("planet_id")||p.contains("planet_id"))))return nullptr;
                    const auto& scans=h.at("survey_orders");
                    if(!scans.is_array()||scans.empty()||scans.size()>h.at("native_order_ids").size()||
                       (single&&scans.size()!=1))return nullptr;
                    std::set<unsigned> ids;
                    for(const auto& id:h.at("native_order_ids"))
                        if(!id.is_number_unsigned()||id>=UINT32_MAX||!ids.insert(id.get<unsigned>()).second)return nullptr;
                    std::set<std::pair<unsigned,unsigned>> holders;
                    for(const auto& scan:scans){
                        if(!scan.is_array()||scan.size()!=3||!scan[0].is_number_unsigned()||scan[0]>=UINT32_MAX||
                           !scan[1].is_number_unsigned()||scan[1]>1||!scan[2].is_number_unsigned()||scan[2]>=UINT32_MAX||
                           !ids.erase(scan[0].get<unsigned>())||
                           !holders.emplace(scan[1].get<unsigned>(),scan[2].get<unsigned>()).second||
                           (single&&(scan[1]!=0||scan[2]!=h.at("planet_id"))))return nullptr;
                    }
                    if(scans.front()[0]!=h.at("native_order_id"))return nullptr;
                    if(single)r["planet_id"]=h.at("planet_id");
                    r.update({{"status","accepted"},{"readback_confirmed",false},{"dual_survey_queue",true},
                        {"survey_scope",single?"planet":"system"},{"survey_orders",scans},{"survey_batch_count",scans.size()},
                        {"ship_contribution_confirmed",false},{"order_completion_confirmed",false}});
                }else if(!equalField(h,args,"target_system_id"))return nullptr;
                if(action=="order_fleet_move"){
                    fleet_move::Point point;
                    if(!fleet_move::Point::parse(args,point)||!point.matches(h)||!point.matches(p))return nullptr;
                    if(fleet_move::Point::supplied(h)!=fleet_move::Point::supplied(p)||
                       (fleet_move::Point::supplied(args)&&!fleet_move::Point::supplied(h)))return nullptr;
                    if(fleet_move::Point::supplied(h))point.describe(r);
                }
                if(action=="order_build_outpost"){
                    const bool star=!args.contains("planet_id")&&!args.contains("station_type");
                    if(!full(h,"planet_id")||!equalField(h,p,"planet_id")||!equalField(h,p,"type")||
                       !full(h,"station_class")||!equalField(h,p,"station_class")||
                       !full(h,"builder_ship_id")||!equalField(h,p,"builder_ship_id")||h.at("builder_ship_id")!=h.at("ship_id")||
                       std::count(h.at("native_order_ids").begin(),h.at("native_order_ids").end(),h.at("native_order_id"))!=1||
                       h.value("cost_scope","")!=(star?"native_outpost_primary_star":"native_orbital_station_holder")||!h.contains("cost_raw")||
                       !h.at("cost_raw").is_object())return nullptr;
                    if(star){
                        if(h.at("type")!="outpost"||h.at("station_class")!=10||
                           !equalField(h,p,"primary_star_id")||h.at("primary_star_id")!=h.at("planet_id"))return nullptr;
                        r["primary_star_id"]=h.at("primary_star_id");
                    }else if(!equalField(h,args,"planet_id")||!args.contains("station_type")||
                             h.at("type")!=args.at("station_type")||
                             (h.at("station_class")!=5&&h.at("station_class")!=6&&h.at("station_class")!=9))return nullptr;
                    r["station_class"]=h.at("station_class");
                    r.update({{"type",h.at("type")},{"planet_id",h.at("planet_id")},{"builder_ship_id",h.at("ship_id")},
                              {"status","accepted"},{"readback_confirmed",false},{"charge_pending",true},
                              {"native_accepted",true},{"dual_construction_queue",true}});
                }
                if(h.contains("preceding_order_ids")||p.contains("preceding_order_ids")||yes(args,"append_queue")||yes(args,"replace_current")){
                    if(!equalField(h,p,"preceding_order_ids")||!h.at("preceding_order_ids").is_array()||
                       !equalField(h,p,"replace_current")||h.at("replace_current")!=yes(args,"replace_current"))return nullptr;
                    if(!yes(args,"append_queue")&&!yes(args,"replace_current")&&!h.at("preceding_order_ids").empty())return nullptr;
                    r["preceding_order_ids"]=h.at("preceding_order_ids");
                    r["replace_current"]=yes(args,"replace_current");r["append_queue"]=yes(args,"append_queue");
                    if(action=="order_fleet_move"){
                        if(h.at("native_order_ids").size()!=1||h.at("native_order_ids")[0]!=h.at("native_order_id"))return nullptr;
                        const auto& before=h.at("preceding_order_ids");
                        const bool reused=std::find(before.begin(),before.end(),h.at("native_order_id"))!=before.end();
                        if(reused&&!yes(args,"replace_current"))return nullptr;
                        r.update({{"status","accepted"},{"readback_confirmed",false},{"dual_move_queue",true},
                            {"arrival_confirmed",false},{"retargeted_in_place",reused}});
                        if(yes(args,"append_queue"))r["queue_prefix_preserved"]=true;
                    }
                }
                for(auto k:{"cost_raw","cost_scope","charge_confirmed","ship_id","native_order_ids"})
                    if(h.contains(k))r[k]=h.at(k);
                r.update({{"native_confirmed",true},{"execution_stage","dual_queue_confirmed"},
                    {"lifecycle_phase","queued"},{"completion_confirmed",false}});
            }else if(action=="queue_construction"){
                for(auto k:{"planet_id","colony_id","construction_type","construction_key","zone_id"})
                    if(h.contains(k))r[k]=h.at(k);
                if(!full(h,"planet_id")||!equalField(h,args,"planet_id")||!full(h,"carrier_id")||!equalField(h,p,"carrier_id"))return nullptr;
                r["carrier_id"]=h.at("carrier_id");
                if(h.contains("ship_id")||p.contains("ship_id")){
                    if(!equalField(h,p,"ship_id")||h.at("ship_id")!=h.at("carrier_id"))return nullptr;
                    r["ship_id"]=h.at("ship_id");
                }
                for(auto k:{"queue_id","item_id","colony_id","construction_type"})
                    if(!equalField(h,p,k))return nullptr;
                for(auto k:{"queue_id","item_id","colony_id"})if(!full(h,k))return nullptr;
                if(!equalField(h,args,"construction_type"))return nullptr;
                const bool blocker=h.at("construction_type")=="clear_deposit_blocker";
                if(blocker){
                    if(!full(h,"deposit_id")||!equalField(h,p,"deposit_id")||!equalField(h,args,"deposit_id")||
                       (args.contains("construction_key")&&!equalField(h,args,"construction_key")))return nullptr;
                    r["deposit_id"]=h.at("deposit_id");
                }else if(!equalField(h,p,"construction_key")||!equalField(h,args,"construction_key"))return nullptr;
                if(h.at("construction_type")=="replace_district"){
                    if(!full(h,"source_district_id")||!equalField(h,p,"source_district_id")||
                       !equalField(h,p,"previous_district_key")||!args.contains("district_id")||
                       h.at("source_district_id")!=args.at("district_id")||h.at("previous_district_key")==args.at("construction_key"))return nullptr;
                    r["source_district_id"]=h.at("source_district_id");r["previous_district_key"]=h.at("previous_district_key");
                }else if(h.at("construction_type")=="zone"){
                    for(auto key:{"district_id","zone_slot_id"}){
                        if(!full(h,key)||!equalField(h,p,key))return nullptr;
                        r[key]=h.at(key);
                    }
                    if(!equalField(h,args,"zone_slot_id")||args.contains("zone_id")||args.contains("building_id"))return nullptr;
                }else if(!blocker&&h.at("construction_type")!="district"&&(!equalField(h,p,"zone_id")||!equalField(h,args,"zone_id")))return nullptr;
                r.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false},
                    {"queue_item_confirmed",true},{"queue_append_confirmed",true},{"queued_effect_verified",true},
                    {"lifecycle_phase","queued"},{"completion_confirmed",false},{"late_readback_eligible",true},
                    {"execution_stage","dual_construction_queue_confirmed"}});
                if(h.contains("cost_raw")){
                    r["cost_raw"]=h.at("cost_raw");
                    r["charge_matches_quote"]=yes(h,"charge_confirmed")&&yes(p,"charge_confirmed")&&
                        equalField(h,p,"charge_raw")&&h.at("charge_raw")==h.at("cost_raw");
                }
                if(h.at("construction_type")=="upgrade_building"||h.at("construction_type")=="replace_building"||h.at("construction_type")=="repair_building"){
                    if(!full(h,"building_id")||!equalField(h,p,"building_id")||!equalField(h,args,"building_id"))return nullptr;
                    r["building_id"]=h.at("building_id");
                }
                const bool charged=yes(h,"charge_confirmed")&&yes(p,"charge_confirmed")&&equalField(h,p,"charge_raw")&&
                    h.at("charge_raw").is_object()&&!h.at("charge_raw").empty();
                r.update({{"queue_id",h.at("queue_id")},{"queue_item_id",h.at("item_id")},{"charge_count",charged?J(1):J(nullptr)},
                    {"charge_confirmed",charged},{"charge_pending",!charged},{"charge_raw",charged?h.at("charge_raw"):J(nullptr)}});
            }else if(action=="cancel_research"){
                for(auto k:{"area","tech_key","slot","progress_raw","saved_raw","queued_raw","stored_raw",
                            "saved_after_raw","stored_after_raw","before_count","after_count","points_preserved"}){
                    if(!equalField(h,p,k))return nullptr;
                    r[k]=h.at(k);
                }
                const bool cancelOnly=args.value("action","")=="cancel";
                if(!equalField(h,args,"area")||!args.contains("expected_current_tech_key")||
                   h.at("tech_key")!=args.at("expected_current_tech_key")||
                   (cancelOnly?(!yes(h,"cancel_only")||args.contains("tech_key")||h.contains("requested_tech_key")||
                     !equalField(h,p,"start")||!equalField(h,p,"other_areas")):
                    (!h.contains("requested_tech_key")||!args.contains("tech_key")||h.at("requested_tech_key")!=args.at("tech_key")))||
                   h.at("slot")!=0||
                   h.at("before_count")!=1||h.at("after_count")!=0||!yes(h,"points_preserved")||
                   h.at("saved_after_raw")!=h.at("progress_raw")||h.at("stored_raw")!=h.at("stored_after_raw"))return nullptr;
                r["cancellation_confirmed"]=true;
                if(cancelOnly)r.update({{"cancel_only",true},{"action","cancel"},{"selection_confirmed",false},
                    {"completion_confirmed",true},{"other_areas_preserved",true},{"expected_current_tech_key",h.at("tech_key")},
                    {"execution_stage","dual_ordinary_research_cancelled"},{"final_slot_state","idle"},
                    {"completion_basis","empty_slot_and_points_preserved"}});
            }else{
                if(yes(args,"replace_current")||h.contains("points_preserved")||p.contains("points_preserved")){
                    for(auto k:{"before_count","after_count","stored_before_raw","saved_before_raw","queued_raw","points_preserved"}){
                        if(!equalField(h,p,k))return nullptr;
                        r[k]=h.at(k);
                    }
                    if(h.at("before_count")!=0||h.at("after_count")!=1||!yes(h,"points_preserved")||
                       !equalField(h,p,"stored_raw")||h.at("stored_before_raw")!=h.at("stored_raw"))return nullptr;
                }
                for(auto k:{"area","tech_key","slot","progress_raw","saved_raw","stored_raw"})if(!equalField(h,p,k))return nullptr;
                if(!equalField(h,args,"area")||!equalField(h,args,"tech_key")||h.at("slot")!=0)return nullptr;
                r.update({{"area",h.at("area")},{"tech_key",h.at("tech_key")},{"selection_confirmed",true},{"slot",h.at("slot")},{"progress_raw",h.at("progress_raw")},{"saved_raw",h.at("saved_raw")},{"stored_raw",h.at("stored_raw")}});
            }
            if(h.contains("other_areas")||p.contains("other_areas")){
                if(!equalField(h,p,"other_areas"))return nullptr;
                r["other_areas"]=h.at("other_areas");
            }
            if(!matched.is_null())return nullptr;
            matched=std::move(r);
        }
    }
    return matched;
}

// Single access under the P0 state mutex. Native hooks see an expiring mask,
// never an engine pointer, pending order or IPC-supplied actor.
struct Round {
    J frame=nullptr,remote=nullptr,localEvents=J::array();
    // A bounded, read-only audit of reconciled Execute samples. Never used as an ACK or a retry source.
    std::deque<J> proofs;
    void preserve(const J& receipt,unsigned control){
        if(!host()||!remote.is_object()||!remote.contains("events"))return;
        auto find=[&](const J& events)->J{
            for(auto& row:events)if(yes(row,"executed")&&equalField(row,receipt,"sequence")&&
                equalField(row,receipt,"source")&&equalField(row,receipt,"country_id")&&
                (equalField(row,receipt,"method")||(receipt.contains("native_design_method")&&
                 row.contains("method")&&row.at("method")==receipt.at("native_design_method"))))return row;
            return nullptr;
        };
        J proof={{"world_id",world},{"control_version",control},{"observed_turn",current()},
            {"host",find(localEvents)},{"peer",find(remote.at("events"))},{"effect",receipt}};
        army_receipts::compactProof(proof);
        if(yes(receipt,"dual_saved_layout_confirmed")||yes(receipt,"dual_template_references_confirmed")){
            auto& h=proof.at("host");
            auto& p=proof.at("peer");
            if(h.is_object()&&p.is_object()&&equalField(h,p,"effect")&&equalField(h,p,"paired_action")){
                proof["shared_native_design"]={{"effect",h.at("effect")},{"paired_action",h.at("paired_action")},
                                                {"identical_on_both_executions",true}};
                for(auto key:{"host","peer","effect"}){
                    auto& entry=proof.at(key);
                    entry.erase("effect");entry.erase("paired_action");
                    entry["native_data_source"]="shared_native_design";
                }
            }
        }
        if(proofs.size()>=32)proofs.pop_front();
        proofs.push_back(std::move(proof));
    }
    using Turn=std::array<unsigned,11>;
    std::deque<Turn> turns;
    // A Peer waiting for a switch may keep simulating during a Steam
    // interruption. Retain evicted rows only for that transition, never
    // to establish a live link. Enough for over a game year at 10 steps/day.
    std::deque<Turn> pendingWitnesses;
    bool witnessed(const J& t) const {
        if(!tick(t))return false;
        for(auto& value:t)if(!value.is_number_integer()||value<0||value>UINT32_MAX)return false;
        const auto native=t.get<Turn>();
        return std::find(turns.rbegin(),turns.rend(),native)!=turns.rend()||
               std::find(pendingWitnesses.rbegin(),pendingWitnesses.rend(),native)!=pendingWitnesses.rend();
    }
    void remember(const Turn& t,Time now){
        last=now;
        if(turns.empty()||turns.back()!=t){
            turns.push_back(t);
            if(turns.size()>256){
                if(phase==2){
                    if(pendingWitnesses.size()>=4096)pendingWitnesses.pop_front();
                    pendingWitnesses.push_back(turns.front());
                }
                turns.pop_front();
            }
        }
    }
    std::string boot,peerBoot,world,owner,holdOp,releaseOp;
    unsigned hooks{},adapters{},mask{},version{},seenVersion{},blocked{},releaseMask{};
    bool siteChoices{};
    missions::ActionProfiles profiles,grantProfiles;
    unsigned grantAdapters{};
    bool grantSiteChoices{};
    bool hasStrategyGrant() const {
        return host()&&strategic()&&!holdOp.empty()&&releaseOp.empty();
    }
    missions::ActionProfiles currentProfiles() const {
        auto result=profiles.common(remote);
        if(hasStrategyGrant())
            for(size_t i=0;i<result.words.size();++i)result.words[i]&=grantProfiles.words[i];
        return result;
    }
    bool commonSiteChoices() const {
        return siteChoices&&yes(remote,"site_choices")&&(!hasStrategyGrant()||grantSiteChoices);
    }
    Time beat{},remoteBeat{},received{},last{},peerEpoch{},lastPacket{},echoed{},firstBlockAt{};
    std::deque<Time> pulses;
    const char *pendingReason="local_frame_missing",*firstBlock="";
    J grants=nullptr;
    bool permitted(std::string_view method) const{
        return grants.is_null()||std::any_of(grants.begin(),grants.end(),[&](const J& x){return x.is_string()&&x.get_ref<const std::string&>()==method;});
    }
    bool recovering{};
    unsigned gaps{},resumes{},stalePackets{},unmatchedTurns{},invalidEchoes{};
    Time lostAt{},resumedAt{},lastSampleGap{},lastEchoAge{},lastReceiveAge{};
    bool common{},failed{},expired{},sealing{},sealed{},releaseOK{},holdOK{},present{};
    // 1 offered, 2 peer ready, 4 host waiting for Execute RETURN, 5 witnessed,
    // 6 discontinuity. Only the Host owns the daily producer. Peer mirrors
    // evidence, never writes a suppression bit into its simulation.
    unsigned phase{},effective{},releaseTurn{},applied{},released{},tailTurn{},armedAfter{};
    bool tailConfirmed{},producer{};
    Time tailProposalBeat{};
    std::deque<unsigned> tailOffers;
    J witness=nullptr;
    const char* strategyFault="";
    void revokeWrites(){recovering=false;if(!expired)notify("authority_lost");expired=true;holdOK=false;}
    void fault(const char* reason){
        if(*strategyFault)return;
        strategyFault=reason;
        if(strategic())revokeWrites();
    }
    const char* strategyReason="strategy_profile_unavailable";
    // Bounded, world-local L0 delivery. Revision is the executed native
    // step, cursor distinguishes several events at that same step.
    std::deque<J> journal;
    Time eventCursor{},floorCursor{};
    unsigned floorRevision{};
    void notify(const char* event,const std::string& op="",const std::string& result="",const J* detail=nullptr){
        if(!host()||!version||!current())return;
        if(!floorRevision)floorRevision=current();
        J item={{"event",event},{"event_cursor",++eventCursor},{"state_revision",current()},
                {"player_id",owner},{"country_id",country()},{"session_id",frame.at("session")},
                {"world_id",world},{"control_version",version}};
        if(detail&&detail->is_object()&&std::string_view(event).starts_with("attention_")){
            // The journal owns identity, cursor, operation and turn. Only
            // compact factual fields from a same-country observer reach L0.
            for(const auto& [k,v]:detail->items())
                if(v.is_primitive()&&!item.contains(k)&&k!="operation_id"&&k!="session"&&k!="hold_operation_id"&&
                   (!v.is_string()||v.get_ref<const std::string&>().size()<=256))item[k]=v;
        }
        if(!op.empty())item["operation_id"]=op;
        if(detail&&detail->is_object()&&yes(*detail,"execution_verified")&&yes(*detail,"proposal_exact")&&
           detail->value("country_id",UINT32_MAX)==country()){
            for(auto key:{"action_key","proposal_id","proposal_state","proposal_accepted","response_confirmed","effect_observed",
                          "subject_country_id","overlord_country_id","subject_integration_state","subject_integration_completed",
                          "subject_integration_started_hours_raw","subject_integration_finished_hours_raw","subject_release_confirmed",
                          "federation_id","federation_vote_state","request_followup_state","followup_proposal_id","followup_action_key",
                          "secret_fealty_active","trade_vote_state","deal_id","war_id","terms_confirmed","war_end_confirmed",
                          "completion_confirmed","completion_basis","operation_phase","do_not_retry"})
                if(detail->contains(key)&&detail->at(key).is_primitive())item[key]=detail->at(key);
        }
        if(detail&&detail->is_object()&&yes(*detail,"dual_project_observed")&&
           detail->value("country_id",UINT32_MAX)==country()){
            for(auto key:{"action","project_id","project_key","project_state","project_status_raw","project_queue_index",
                "research_area","chain_key","event_chain_id","native_research_queued","project_completion_confirmed",
                "native_project_effects_returned","completion_basis","completion_confirmed","failure_confirmed",
                "species_id","source_species_id","population_conversion_confirmed","uplift_confirmed","converted_population",
                "new_species_id","uplifter_country_id","reason","operation_phase","do_not_retry"})
                if(detail->contains(key)&&detail->at(key).is_primitive()&&
                   (!detail->at(key).is_string()||detail->at(key).get_ref<const std::string&>().size()<=192))item[key]=detail->at(key);
        }
        if(detail&&detail->is_object()&&detail->value("method","")=="resolve_event"&&
           yes(*detail,"execution_verified")&&detail->value("country_id",UINT32_MAX)==country()){
            for(auto key:{"event_instance_id","event_definition","option_index","selected_dialog_option","recorded_option",
                "subject_kind","subject_id","subject_fleet_id","selection_kind","event_effect_observed",
                "event_after_observed","event_still_open","event_cleanup_observed","refresh_event_token",
                "resolution_confirmed","completion_confirmed","site_id","astral_rift_id","site_stage","spy_stage","network_id","spy_operation_id","do_not_retry"})
                if(detail->contains(key)&&detail->at(key).is_primitive())item[key]=detail->at(key);
        }
        if(detail&&std::string_view(event)=="queue_item_cancelled"){
            for(auto key:{"queue_id","queue_item_id","cancellation_confirmed","refund_confirmed","refund_matches_debit",
                          "refund_matches_reserved","cancellation_scope","original_queue_source","original_queue_sequence"})
                if(detail->contains(key)&&detail->at(key).is_primitive())item[key]=detail->at(key);
            item["cancel_operation_id"]=detail->at("operation_id");
        }
        if(detail&&std::string_view(event)=="reinforcement_items_cancelled"){
            for(auto key:{"cancel_operation_id","fleet_id","template_id","original_queue_source","original_queue_sequence",
                          "cancelled_queue_count","remaining_queue_count","all_items_cancelled","refund_scope",
                          "newly_cancelled_queue_count","queue_item_id","queue_id","paid_design_id","paid_stage_index",
                          "reinforcement_cancellation","reinforcement_link_confirmed","refund_confirmed","refund_matches_reserved"})
                if(detail->contains(key)&&detail->at(key).is_primitive())item[key]=detail->at(key);
        }
        if(detail&&(std::string_view(event)=="construction_completed"||std::string_view(event)=="planet_decision_completed"||
                    std::string_view(event).starts_with("terraforming_"))){
            for(auto key:{"queue_id","queue_item_id","colony_id","carrier_id","planet_id","decision_key","construction_type",
                          "construction_key","deposit_id","zone_slot_id","zone_id","district_id","new_building_id",
                          "completion_confirmed","completion_basis","builder_attribution_confirmed","decision_effect_returned",
                          "planet_class","target_planet_class","link_index","refund_confirmed","refund_status","refund_matches_reserved",
                          "cancel_operation_id","cancellation_confirmed"})
                if(detail->contains(key)&&detail->at(key).is_primitive()&&
                   (!detail->at(key).is_string()||detail->at(key).get_ref<const std::string&>().size()<=192))item[key]=detail->at(key);
        }
        if(!result.empty())item["outcome"]=result;
        journal.push_back(std::move(item));
        if(journal.size()>256){
            floorRevision=journal.front().at("state_revision");floorCursor=journal.front().at("event_cursor");
            journal.pop_front();
        }
    }
    J pair() const {
        return {{"event_cursor",eventCursor},{"since_revision",journal.empty()?floorRevision:journal.back().at("state_revision").get<unsigned>()}};
    }
    J page(const J& args,Time now) const {
        const auto rev=args.value("since_revision",UINT32_MAX);
        const auto cursor=args.value("event_cursor",UINT64_MAX);
        if(!version||!floorRevision||args.value("world_id","")!=world||cursor<floorCursor||cursor>eventCursor||
           (cursor==floorCursor?rev!=floorRevision:journal.at(cursor-floorCursor-1).at("state_revision")!=rev))
            return {{"status","resync_required"},{"events",J::array()},{"confirmation_advanced",false},
                    {"reason","world_or_revision_cursor_mismatch"},{"resume_pair",pair()},{"writes_allowed",false}};
        J events=J::array();Time next=cursor;unsigned nextRev=rev;
        std::size_t bytes{};
        for(auto n=cursor-floorCursor;n<journal.size()&&events.size()<16;++n){
            const auto& e=journal.at(n);
            // The continuation must never cover an event omitted for space.
            bytes+=e.dump().size()+1;
            if(!events.empty()&&bytes>12u*1024)break;
            events.push_back(e);next=e.at("event_cursor");nextRev=e.at("state_revision");
        }
        return {{"status","ok"},{"events",std::move(events)},{"state_revision",nextRev},{"continue_from_cursor",next},
            {"has_more_events",next<eventCursor},{"event_cursor",next},{"world_id",world},
            {"writes_allowed",commonMask(now)!=0},{"wake_reason",next>cursor?"p0_change":"heartbeat"}};
    }
    bool strategic() const {return phase!=0;}
    static unsigned tick(const J& t){
        if(!t.is_array()||t.size()!=11||!t[10].is_number_integer()||t[10]<=0||t[10]>INT32_MAX)return 0;
        return t[10].get<unsigned>();
    }
    unsigned current() const {return !turns.empty()?turns.back()[10]:frame.is_object()?tick(frame.at("turn")):0;}
    J boundary() const {
        return {{"scope",strategic()?"full_strategy":"domains"},{"phase",phase},{"revoked",expired&&!recovering},{"effective_turn",effective},
            {"release_turn",releaseTurn},{"applied_turn",applied},{"released_turn",released},{"tail_turn",tailTurn},
            {"witness",witness}};
    }
    J detail() const {
        auto d=boundary();
        d["strategy_ready"]=!*strategyFault&&(hooks&flags(remote,"hooks")&7)==7;
        d["tail_confirmed"]=tailConfirmed;
        d["tail_pending"]=strategic()&&releaseOK&&!tailConfirmed;
        d["tail_window_moved"]=strategic()&&releaseOK&&!tailConfirmed&&tailWindowMoved();
        d["producer"]="host_daily";
        d["producer_verified"]=host()&&producer;
        d["native_step_source"]="HandleTurnTick.return";
        d["waiting_for"]=phase==6?"boundary_missed":phase==4?"simulation_advance":
            phase==1||phase==2||phase==5&&!releaseOK&&!holdOK?"peer_witness":
            strategic()&&releaseOK&&!tailConfirmed?"shared_execute_tail":"none";
        d["events_resumed_turn"]=released;
        d["strategy_fault"]=strategyFault;
        d["local_ready"]=hooks==7;d["peer_ready"]=flags(remote,"hooks")==7;
        d["current_turn"]=current();
        if(version&&host())d["l0_pair"]=pair();
        if(remote.is_object()&&remote.contains("boundary")){
            auto& peer=remote.at("boundary");
            d["peer_applied_turn"]=peer.value("applied_turn",0u);
            d["peer_released_turn"]=peer.value("released_turn",0u);
        }
        return d;
    }
    bool linked(Time now) const {
        return present&&common&&!failed&&received&&now>=received&&now-received<Lease&&
               now>=last&&now-last<Lease&&echoed&&now>=echoed&&now-echoed<Lease;
    }
    // Only the Execute-return callback calls this. No future tick is sent
    // over Exchange. The first contiguous actual step after ready is final.
    void onExecuteReturn(Time now){
        executedBoundary(now);
        if(holdOK&&current()%10==0)notify("simulation_day");
    }
    void executedBoundary(Time now){
        if(!host()||phase!=4)return;
        if(!linked(now)||(!version||releaseOp.empty()&&(expired||!producer||*strategyFault))){
            phase=1;armedAfter=0;return;
        }
        if(armedAfter&&current()==armedAfter)return;
        if(armedAfter&&current()>armedAfter+1){
            // Nothing switched. Keep the original operation and the current
            // mask, discard pre-gap challenges and require a fresh Peer ready
            // before arming a new contiguous boundary. In particular, never
            // strand the Host AI under an unrepeatable pending handback.
            phase=1;armedAfter=0;pulses.clear();
            notify("boundary_rearming",releaseOp.empty()?holdOp:releaseOp);
            return;
        }
        if(!armedAfter||current()!=armedAfter+1){
            phase=6;holdOK=false;pendingReason="common_turn_missed";notify("boundary_missed");return;
        }
        witness=frame.at("turn");
        if(!releaseOp.empty()){mask=0;releaseTurn=released=current();holdOK=false;}
        else{mask=7;effective=applied=current();}
        phase=5;
    }
    // Two distinct later executed steps are needed for a sealed tail.
    // Host proposes an actually observed tick. Peer must have both in its
    // own history. A timer, duplicate heartbeat or paused frame never counts.
    void resetTail(){
        tailConfirmed=false;tailTurn=0;tailProposalBeat=0;tailOffers.clear();
    }
    static constexpr size_t HistoryOnWire=12;
    unsigned peerMatchedTurn{};
    J wireHistory() const {
        // At high game speeds one machine can remain more than a wire
        // window ahead. Show the other end the two most recent local rows
        // around its last verified position, within the existing row cap.
        // Never echo peer data as proof. Only records in our own bounded
        // native Execute history are eligible, including after a reconnect.
        J rows=J::array();
        for(auto it=turns.rbegin();it!=turns.rend()&&rows.size()<HistoryOnWire;++it)
            rows.push_back(*it);
        if(!peerMatchedTurn||rows.size()<HistoryOnWire||
           peerMatchedTurn>=tick(rows[HistoryOnWire-2]))return rows;
        auto anchor=std::find_if(turns.rbegin()+HistoryOnWire-2,turns.rend(),
            [&](const Turn& row){return row[10]==peerMatchedTurn;});
        if(anchor!=turns.rend()&&anchor+1!=turns.rend()){
            rows[HistoryOnWire-2]=*anchor;
            rows[HistoryOnWire-1]=*(anchor+1);
        }
        return rows;
    }
    bool tailWindowMoved() const {
        if(!released||turns.size()<HistoryOnWire||!remote.is_object()||!remote.contains("turns"))return false;
        const auto& history=remote.at("turns");
        if(!history.is_array()||history.size()<HistoryOnWire)return false;
        for(size_t i=0;i<HistoryOnWire;++i){
            if(turns[turns.size()-1-i][10]<=released||tick(history.at(i))<=released)return false;
        }
        return true;
    }
    void observeTail(const J& other){
        const unsigned offered=other.at("boundary").at("tail_turn");
        const auto& history=other.at("turns");
        if(host()&&!tailConfirmed){
            // Lost ACKs may carry a prior proposal. Only accept one we
            // actually offered after observing two matching executed rows.
            if(offered&&std::find(tailOffers.begin(),tailOffers.end(),offered)!=tailOffers.end())
                tailTurn=offered;
            const bool missed=tailTurn&&!offered&&tailProposalBeat&&
                other.at("echo_beat")>=tailProposalBeat&&history.size()==HistoryOnWire&&
                std::all_of(history.begin(),history.end(),[&](const J& t){return tick(t)>tailTurn;});
            if(!tailTurn||missed){
                unsigned newest{};
                for(auto it=turns.rbegin();it!=turns.rend();++it){
                    const auto n=(*it)[10];
                    if(n<=released||(newest&&n>=newest)||
                       std::find(history.begin(),history.end(),J(*it))==history.end())continue;
                    if(!newest){newest=n;continue;}
                    if(newest>tailTurn){
                        tailTurn=newest;tailProposalBeat=0;
                        if(tailOffers.size()==HistoryOnWire)tailOffers.pop_front();
                        tailOffers.push_back(tailTurn);
                    }
                    break;
                }
            }
        }else if(!host()&&!tailTurn&&offered){
            bool earlier=false;
            for(const auto& t:turns){
                auto n=t[10];
                if(n>released&&n<offered)earlier=true;
                if(n==offered&&earlier){tailTurn=offered;break;}
            }
        }
        if(!tailTurn||offered!=tailTurn)return;
        if(!tailConfirmed)notify("release_tail_confirmed",releaseOp);
        tailConfirmed=true;
        if(host()?sealing:yes(other,"seal"))sealed=true;
    }
    void negotiate(const J& other,unsigned v,unsigned m,Time now){
        const auto& b=other.at("boundary");
        const unsigned start=b.at("effective_turn"),stop=b.at("release_turn"),p=b.at("phase");
        const bool releasing=(v&1u)==0;
        if(!p||p>6||v<version||!token(other.at("hold"))||!v||
           (!releasing&&(stop||other.at("release")!=""))||(releasing&&!token(other.at("release")))||
           (m!=0&&m!=7)||hooks!=7||flags(other,"hooks")!=7||!b.contains("witness"))return;
        if(!host()&&v>version){
            if(p!=1||!current()||(!releasing&&(expired||start))||
               (releasing&&version&&(version&1u)&&other.at("hold")!=holdOp))return;
            if(!releasing&&version&&(!releaseOK||sealed||v!=version+1||mask))return;
            if(!releasing){releaseOK=false;resetTail();}
            version=v;holdOp=other.at("hold");releaseOp=other.at("release");
            effective=applied=start;releaseTurn=released=0;witness=nullptr;
            pendingWitnesses.clear();
            holdOK=false;phase=2;
        }
        if(version!=v||other.at("hold")!=holdOp||other.at("release")!=releaseOp)return;
        if(host()&&phase==1&&p==2&&linked(now)&&(releasing||(!expired&&producer&&!*strategyFault))){
            armedAfter=current();phase=4;
        }
        if(!host()&&phase==2&&p==5){
            const auto& proof=b.at("witness");
            const auto at=tick(proof);
            if(!at||at!=(releasing?stop:start)||m!=(releasing?0:7)||start!=b.at("applied_turn")||
               stop!=b.at("released_turn")||(releasing&&start!=effective))return;
            // A Peer acknowledges only a real, locally executed record. A
            // later position is never an instruction to catch up a switch.
            if(!witnessed(proof)){
                if(current()>=at){phase=6;pendingWitnesses.clear();}
                return;
            }
            effective=applied=start;releaseTurn=released=stop;witness=proof;
            pendingWitnesses.clear();
            mask=m;phase=5;
        }
        if(p==6){holdOK=false;phase=6;return;}
        if(phase!=5||p!=5||mask!=m||b.at("witness")!=witness||start!=effective||stop!=releaseTurn||
           b.at("applied_turn")!=applied||b.at("released_turn")!=released)return;
        if(stop&&released==stop&&!mask){
            if(!releaseOK)notify("control_released",releaseOp);
            releaseOK=true;
            observeTail(other);
        }else if(!stop&&mask==7&&!expired&&applied==effective){
            if(!holdOK)notify("control_confirmed",holdOp);
            holdOK=true;
        }
    }
    struct Work {
        std::string id,action;
        J args,answer;
        bool entered{},done{};
        unsigned control{},cancelTurn{};
        bool replacement{},selected{},cancelOnly{};
        J cancelled=nullptr;
        Operations::SiteArchiveStamp siteArchive;
        J templateLinks=nullptr;
    };
    std::array<Work,3> orders{};
    bool host() const {return frame.is_object()&&yes(frame,"host");}
    unsigned country() const {return frame.at("ids").at(2).get<unsigned>();}
    bool live(Time now) const {
        return !expired&&linked(now);
    }
    void invalidate(){failed=true;mask=0;holdOK=false;common=false;}
    void suspend(Time now,const char* why){
        if(failed)return;
        if(common){
            ++gaps;lostAt=now;
            lastSampleGap=now-last;lastReceiveAge=now-received;lastEchoAge=now-echoed;
        }
        if(!frame.is_null()&&!*firstBlock){firstBlock=why;firstBlockAt=now;}
        pendingReason=why;
        present=false;if(!strategic())mask=0;else if(phase==4){phase=1;armedAfter=0;}holdOK=false;
        // Keep identity bindings and the remote high-water mark. Even a
        // previously unseen cached packet cannot echo a post-gap challenge.
        // The fast path keeps the most recent executed step as a typed
        // record. Preserve it for the final L0 notification before eviction.
        if(!turns.empty()&&frame.is_object())frame["turn"]=turns.back();
        pulses.clear();lastPacket=0;
        // Keep Execute history for the in-flight handback witness. Only a
        // new challenge, exact original identities and a matching native
        // record may leave this state. A fault or peer revocation is final.
        if(version){
            if(strategic()&&(!expired||recovering)&&!*strategyFault&&phase!=6){
                if(!recovering)notify("connection_paused",holdOp);
                recovering=true;expired=true;common=false;
            }else revokeWrites();
        }else{
            common=false;remote=nullptr;received=0;
        }
    }
    void check(Time now){
        if(!common||failed||expired)return;
        if(!live(now))suspend(now,version?"connection_expired":"requalification_pending");
    }
    bool sample(const J& f,Time now,bool inputReady=false){
        if(f.is_null()){suspend(now,"local_frame_missing");return false;}
        if(failed||!f.is_object()||!f.contains("ids")||f.at("ids").size()!=3||!f.contains("members")||
           f.at("members").size()!=2||!f.contains("turn")||!f["turn"].is_array()||!tick(f.at("turn"))||
           !f.at("ids").is_array()||!f["ids"][2].is_number_unsigned()||f["ids"][2]>=UINT32_MAX||
           f["ids"][0]==f["ids"][1]||f["ids"][0]==f["ids"][2]||f["ids"][1]==f["ids"][2]||
           f["members"][0]==f["members"][1]||!f.at("epoch").is_number_unsigned()||!f.at("epoch").get<Time>()){
            if(!frame.is_null())invalidate();
            return false;
        }
        if(!frame.is_null())for(auto k:{"run","host","epoch","members","ids","session"}){
            if(!equalField(frame,f,k)){invalidate();return false;}
        }
        if(!frame.is_null())for(unsigned i=4;i<10;++i)
            if(frame["turn"][i]!=f["turn"][i]){invalidate();return false;}
        if(!inputReady)check(now);
        if(frame.is_null()){
            world=f.at("run").get<std::string>()+"."+std::to_string(f.at("epoch").get<Time>());
            owner="p0-"+f.at("session").get<std::string>();
        }
        if(!present)pendingReason="peer_heartbeat_pending";
        present=true;frame=f;
        remember(f.at("turn").get<Turn>(),now);
        return true;
    }
    static unsigned flags(const J& j,const char* key){
        // All 32 adapter bits can now be active. UINT32_MAX is a valid
        // capability set, although it remains the invalid ID everywhere else.
        if(std::string_view(key)=="adapters")
            return j.contains(key)&&j.at(key).is_number_integer()&&j.at(key)>=0&&j.at(key)<=(missions::mask|3u)?j.at(key).get<unsigned>():0;
        return full(j,key)&&j.at(key)<=7u?j.at(key).get<unsigned>():0;
    }
    bool echo(const J& x,Time now){
        if(!x.contains("echo")||x.at("echo")!=boot||!x.contains("echo_beat")||!x.at("echo_beat").is_number_unsigned())return false;
        auto t=x.at("echo_beat").get<Time>();
        return t&&t>echoed&&now>=t&&now-t<Lease&&std::find(pulses.begin(),pulses.end(),t)!=pulses.end();
    }
    std::size_t eventStart{},deferredRows{},oversizeRows{};
    army_wire::Channel armyWire;
    bool ordinaryFirst{};
    void bindArmyWire(){
        // Release advances version, but does not create a new authorization.
        // A partially received original receipt may finish after handback.
        armyWire.bind(holdOp,version&&!releaseOp.empty()?version-1:version,country(),frame.at("members")[0]);
    }
    J wireEvents(){
        // Feed every eligible witness in bounded rotation. The control path
        // retains the same budget even when late delivery observers accumulate.
        constexpr std::size_t bytes=26*1024;
        auto n=localEvents.size();
        deferredRows=oversizeRows=0;
        bindArmyWire();
        for(const auto& e:localEvents)if(army_wire::large(e)&&!armyWire.offer(e))++oversizeRows;
        J batch=ordinaryFirst?J::array():armyWire.packet();
        ordinaryFirst=false;
        std::size_t used=batch.dump().size();
        const auto segments=batch.size();
        for(std::size_t i=0;i<n;++i){
            const auto pos=(eventStart+i)%n;
            const auto& e=localEvents.at(pos);
            if(army_wire::large(e))continue;
            auto size=e.dump().size()+1;
            if(size+2>bytes){++oversizeRows;continue;}
            if(batch.size()==32||used+size>bytes){
                eventStart=pos;deferredRows=n-i;
                ordinaryFirst=segments&&batch.size()==segments;
                break;
            }
            used+=size;batch.push_back(e);
        }
        return batch;
    }
    J packet(Time now,const J& counts){
        check(now);
        if(frame.is_null()||failed||!present)return nullptr;
        beat=now;
        if(host()&&tailTurn&&!tailProposalBeat)tailProposalBeat=beat;
        pulses.push_back(now);
        if(pulses.size()>64)pulses.pop_front();
        auto history=wireHistory();
        return {{"build",Build},{"profile",game_profile::kProfile},{"run",frame.at("run")},{"host",host()},
            {"members",frame.at("members")},{"ids",frame.at("ids")},{"epoch",frame.at("epoch")},{"turns",std::move(history)},
            {"boot",boot},{"beat",beat},{"echo",peerBoot},{"echo_beat",remoteBeat},{"hooks",hooks},{"adapters",adapters},
             {"version",version},{"mask",mask},{"hold",holdOp},{"release",releaseOp},{"seal",sealed},{"site_choices",siteChoices},{"action_profiles",profiles.words},
            {"interceptions",counts},{"events",wireEvents()},{"boundary",boundary()}};
    }
    void accept(const J& other,Time now){
        // A genuinely fresh, already queued echo gets a chance to qualify.
        // Never accept a pre-gap pulse after a full native stall.
        if((last&&now-last>=Lease)||(echoed&&now-echoed>=Lease&&
            (!other.is_object()||!echo(other,now))))check(now);
        struct Verify { Round& r; Time t; ~Verify(){r.check(t);} } verify{*this,now};
        if(frame.is_null()||failed||!present||!other.is_object()||other.empty())return;
        if(!peerBoot.empty()&&(!equalField(other,frame,"members")||!equalField(other,frame,"ids")||
           other.at("host")!=!host()||!equalField(other,frame,"run")||other.at("build")!=Build||
           other.at("profile")!=game_profile::kProfile)){invalidate();return;}
        if(other.value("build","")!=Build||
           other.value("profile","")!=game_profile::kProfile||!other.contains("host")||other.at("host")!=!host()||
           !equalField(other,frame,"run")||!equalField(other,frame,"members")||!equalField(other,frame,"ids")||
           !other.contains("boot")||!token(other.at("boot"))||!other.at("beat").is_number_unsigned()||
           !other.at("epoch").is_number_unsigned()||!other.at("turns").is_array()||other.at("turns").size()>12||
           !other.contains("interceptions")||!other.at("events").is_array()||other.at("events").size()>32||!full(other,"mask")||other.at("mask")>7||!other.contains("boundary")||!other.at("boundary").is_object()||
           !full(other,"version")||!missions::ActionProfiles::valid(other)||
           !other.contains("site_choices")||!other.at("site_choices").is_boolean())return;
        if(peerBoot.empty()){peerBoot=other.at("boot");peerEpoch=other.at("epoch");}
        if(other.at("boot")!=peerBoot||other.at("epoch")!=peerEpoch){invalidate();return;}
        if(other.at("beat").get<Time>()<=remoteBeat){++stalePackets;return;}
        remoteBeat=other.at("beat");
        if(!echo(other,now)){++invalidEchoes;if(!common)pendingReason="peer_echo_pending";return;}
        // A shared label is never proof. Require an identical native turn
        // serial, simulation hour and both per-human ticks in this epoch.
        unsigned match{};
        for(const auto& t:other.at("turns")){
            const auto step=tick(t);
            if(!step)continue;
            // Starting system and founder refs identify A, B and C even
            // when the sender has advanced past our last observed step.
            for(unsigned i=4;i<10;++i)if(t[i]!=frame["turn"][i]){invalidate();return;}
            // Older common history cannot overrule a conflicting observation
            // at a step that both endpoints already executed. Missing future
            // rows are normal when one player is ahead by a few ticks.
            const auto local=std::find_if(turns.rbegin(),turns.rend(),[step](const Turn& row){return row[10]==step;});
            if(local==turns.rend())continue;
            if(t!=*local){
                ++unmatchedTurns;
                suspend(now,"paired_turn_conflict");
                return;
            }
            match=(std::max)(match,step);
        }
        if(!match){++unmatchedTurns;
            if(common)suspend(now,"paired_turn_pending");
            else pendingReason="paired_turn_pending";
            return;
        }
        peerMatchedTurn=match;
        const auto v=other.at("version").get<unsigned>(),m=flags(other,"mask");
        if(v<seenVersion)return;
        // A peer can still exchange files after it lost its local frame or
        // capture. A zero mask at the current Hold version revokes our local
        // mask too. It is not an acknowledged handback (that needs a new v).
        if(!strategic()&&v==version&&version&&mask&&m!=mask){
            suspend(now,"peer_hold_lost");return;
        }
        const auto& plan=other.at("boundary");
        for(auto k:{"phase","effective_turn","release_turn","applied_turn","released_turn","tail_turn"})if(!full(plan,k)||plan.at(k)>INT32_MAX)return;
        if(plan.at("tail_turn")!=0&&(plan.at("released_turn")==0||plan.at("phase")!=5||
            plan.at("tail_turn").get<unsigned>()<plan.at("released_turn").get<unsigned>()+2))return;
        if(host()&&v>version)return;
        if(strategic()&&v==version&&plan.value("scope","")!="full_strategy")return;
        if(plan.value("scope","")!="full_strategy"&&(m>3||plan.at("phase")!=0))return;
        seenVersion=v;
        common=true;received=now;echoed=other.at("echo_beat");remote=other;
        bindArmyWire();
        remote["events"]=armyWire.accept(other.at("events"),!holdOp.empty()&&other.contains("hold")&&
            other.at("hold")==holdOp&&(v==version||(!releaseOp.empty()&&v+1==version)));
        if(plan.value("scope","")=="full_strategy"){
            if(strategic()&&yes(plan,"revoked"))revokeWrites();
            if(recovering&&v==version&&other.at("hold")==holdOp&&other.at("release")==releaseOp&&
               !*strategyFault&&hooks==7&&flags(other,"hooks")==7&&phase!=6&&plan.at("phase")!=6&&
               (!host()||producer||!releaseOp.empty())&&linked(now)&&
               (phase!=5||(m==mask&&plan.at("witness")==witness&&plan.at("applied_turn")==applied&&
                 plan.at("released_turn")==released&&plan.at("phase")==5))){
                expired=false;recovering=false;++resumes;resumedAt=now;
                notify("connection_requalified",releaseOp.empty()?holdOp:releaseOp);
            }
            negotiate(other,v,m,now);return;
        }
        if(strategic())return;
        if(!host()){
            if(v>version){
                if(m&&(expired||version||v!=1||!token(other.at("hold"))||other.at("release")!=""||(m&hooks)!=m))return;
                if(!m&&(!token(other.at("release"))||(!holdOp.empty()&&other.at("hold")!=holdOp)))return;
                holdOp=other.at("hold");releaseOp=other.at("release");
                version=v;mask=m;
            }
            if(!mask&&version&&other.at("release")==releaseOp&&yes(other,"seal"))sealed=true;
        }else if(v==version&&version&&other.at("hold")==holdOp&&other.at("release")==releaseOp&&m==mask){
            if(!releaseOp.empty()&&!mask){releaseOK=true;sealed=sealing;}
            if(mask&&!expired)holdOK=true;
        }
    }
    unsigned commonMask(Time now) const{
        if(!live(now)||!holdOK||remote.is_null()||(strategic()&&(phase!=5||!releaseOp.empty()||remote.at("boundary")!=boundary()))||remote.at("version")!=version||
           remote.at("hold")!=holdOp||remote.at("release")!=releaseOp)return 0;
        return mask&flags(remote,"mask")&hooks&flags(remote,"hooks");
    }
    bool reusable() const{
        // Let the existing handback finish its two-step tail before replacing
        // the phase-5 proof. A lost projection must not permanently consume a
        // live grant slot once both wire histories have moved past release.
        return strategic()&&releaseOK&&!blocked&&!sealed&&!sealing&&!mask&&!expired&&!failed&&
            version<INT32_MAX-1&&(!applied||tailConfirmed||tailWindowMoved());
    }
    bool supported(unsigned bit) const{
        return (adapters&bit)==bit&&(flags(remote,"adapters")&bit)==bit&&
               (!hasStrategyGrant()||(grantAdapters&bit)==bit);
    }
    bool commonAction(const missions::ActionProfiles& both,std::string_view method,const std::string& key) const{
        return (both.allows(method,key)||(method=="order_survey"&&key=="research_anomaly"&&
                both.has("research_system_anomalies")))&&supported(missions::required(method,{{"action",key}}));
    }
    // Resolve a new strategic Hold from this pair's native observers. Never
    // expand the saved grant when an adapter later appears or the link heals.
    J availableGrants() const{
        J out=J::array();
        const auto shared=hooks&flags(remote,"hooks");
        if((shared&2)&&supported(2))out.push_back("set_research");
        if((shared&1)&&supported(1)){
            out.push_back("queue_construction");
            for(auto extra:constructionGrants)out.push_back(extra);
        }
        if(!(shared&4))return out;
        const auto both=currentProfiles();
        bool append=false,replace=false;
        for(std::string_view method:missions::names){
            if(!supported(missions::adapter(method)))continue;
            const auto actions=missions::supportedActions(method);
            bool any=actions.empty()&&both.allows(method,"");
            if(any&&(method=="order_build_outpost"||method=="order_colonization"))append=replace=true;
            for(const auto& item:actions){
                const auto& key=item.get_ref<const std::string&>();
                if(!commonAction(both,method,key))continue;
                any=true;
                if((method=="order_survey"&&(key=="auto_survey"||key=="research_anomaly"))||
                   (method=="set_domain_control"&&key=="cast_vote"))out.push_back(key);
                if((method=="set_domain_control"&&missions::queuedDomainAction(key))||
                   (method=="order_fleet_move"&&key!="cancel")||
                   (method=="order_survey"&&(key=="survey"||key=="collect_data"||key=="research_anomaly"||key=="auto_survey"))||
                   (method=="order_build_special_expansion"&&key=="build")||
                   (method=="order_military_action"&&(key=="direct_attack"||key=="follow_fleet"||key=="upgrade"))||
                   (method=="order_army_action"&&(key=="land"||key=="invade")))append=replace=true;
                if(method=="order_survey"&&key=="excavate_site")append=true;
                if((method=="order_fleet_move"||method=="order_build_special_expansion")&&key=="cancel")replace=true;
            }
            if(!any)continue;
            out.push_back(std::string(method));
            if(method=="build_military_ship")out.push_back("build_civilian_ship");
            if(method=="respond_diplomatic_offer"&&both.has("war_invitation"))out.push_back("war_invitation");
        }
        if(append)out.push_back("append_fleet_orders");
        if(replace)out.push_back("replace_fleet_orders");
        return out;
    }
    // A discovery selection can omit commit. A real order still has to meet
    // the native command's confirmation and field requirements.
    const char* selectionIssue(std::string_view method,const J& args,bool submitting=false) const{
        if(!args.is_object())return nullptr;
        const auto extra=[&](std::string_view key){return !grants.is_null()&&permitted(key);};
        const bool confirmed=!submitting||yes(args,"commit");
        if(method=="queue_construction"&&args.contains("construction_type")&&args.at("construction_type").is_string()){
            for(std::string_view key:constructionGrants)
                if(args.at("construction_type").get_ref<const std::string&>()==key&&(!confirmed||!extra(key)))
                    return key=="replace_district"?"district_replacement_not_granted":key=="zone"?"zone_not_granted":"upgrade_not_granted";
        }
        if(method=="respond_diplomatic_offer"&&yes(args,"war_invitation")&&!extra("war_invitation"))return "war_invitation_not_granted";
        if(method=="build_military_ship"&&args.contains("ship_role")&&args.at("ship_role")!="military_special"&&
           (!extra("build_civilian_ship")||(args.at("ship_role")!="science"&&args.at("ship_role")!="constructor"&&
             args.at("ship_role")!="cultural_envoy")))return "civilian_ship_not_granted";
        const auto action=args.value("action","");
        if(method=="set_domain_control"&&action=="cast_vote"&&(!confirmed||!extra("cast_vote")))return "vote_not_granted";
        if(method=="order_survey"&&action=="research_anomaly"&&(!confirmed||!extra("research_anomaly")))return "anomaly_not_granted";
        if(method=="order_survey"&&action=="auto_survey"&&(!confirmed||!extra("auto_survey")))return "auto_survey_not_granted";
        if(method=="set_domain_control"&&missions::queuedDomainAction(action)){
            // Discovery may ask for just the action. A submitted native task
            // always identifies a specific queue edit, including on resume.
            const auto mode=args.find("queue_mode");
            if(!confirmed||args.contains("append_queue")||args.contains("replace_current"))return "fleet_queue_change_not_granted";
            const bool append=mode==args.end()?!submitting:*mode=="append";
            const bool replace=mode==args.end()?!submitting:*mode=="replace";
            return (append&&extra("append_fleet_orders"))||(replace&&extra("replace_fleet_orders"))?
                nullptr:"fleet_queue_change_not_granted";
        }
        if(!fleetQueueMethod(method))return nullptr;
        if((method=="order_fleet_move"||method=="order_build_special_expansion")&&action=="cancel"&&
           (!confirmed||!extra("replace_fleet_orders")))return "fleet_cancellation_requires_replace_grant";
        const bool append=yes(args,"append_queue"),replace=yes(args,"replace_current");
        if(!append&&!replace)return nullptr;
        const bool supportedMode=(method=="order_military_action"&&(action=="direct_attack"||action=="follow_fleet"||action=="upgrade"))||
            (method=="order_army_action"&&(action=="land"||action=="invade"))||
            (method=="order_survey"&&((action=="excavate_site"&&append)||action=="collect_data"||action=="research_anomaly"||action=="auto_survey"))||
            (method=="order_fleet_move"&&navigation::IsAction(action))||
            (!args.contains("action")&&method!="order_military_action"&&method!="order_army_action");
        return append==replace||!supportedMode||!extra(append?"append_fleet_orders":"replace_fleet_orders")?
            "fleet_queue_change_not_granted":nullptr;
    }
    bool archiveReady(const J& args)const {
        if(args.contains("astral_rift_id"))return currentProfiles().has("rift_event_archive");
        return choice_receipt::isSpy(args)?currentProfiles().has("spy_event_archive"):commonSiteChoices();
    }
    bool availableVariant(std::string_view method,const J& args) const {
        if(!args.is_object()||!missions::adapter(method)||
           (args.contains("action")&&!args.at("action").is_string())||!supported(missions::required(method,args)))return false;
        const auto both=currentProfiles();
        const std::string_view action=args.contains("action")?std::string_view(args.at("action").get_ref<const std::string&>()):std::string_view{};
        if((method=="create_ship_design"||method=="update_ship_design")&&args.contains("hull_key"))
            return method=="create_ship_design"&&!args.contains("base_design_id")&&
                !args.contains("expected_version")&&!args.contains("revision_mode")&&!args.contains("quote_starbase_id")&&
                both.has("create_ship_design")&&both.has("create_ship_design_from_hull");
        if(method=="respond_diplomatic_offer"){
            if(args.contains("war_invitation"))return !args.contains("federation_vote")&&yes(args,"war_invitation")&&both.has("war_invitation");
            if(args.contains("federation_vote"))return yes(args,"federation_vote")&&both.has("federation_vote");
            return both.has("diplomatic_reply");
        }
        if(method=="claim"){
            if(!args.contains("remove")||!args.at("remove").is_boolean())return false;
            return both.has(yes(args,"remove")?"claim_remove":"claim_add");
        }
        if(method=="propose_diplomatic_action"&&action.empty())return false;
        if(method=="set_domain_control"&&action=="market_trade"&&args.contains("trade_side")){
            const auto& side=args.at("trade_side");
            return (side=="buy"&&both.has("market_buy"))||(side=="sell"&&both.has("market_sell"));
        }
        // Action names share a bitset. Never borrow an observer from a
        // different method merely because its key exists in the same packet.
        const auto variants=missions::supportedActions(method);
        if(!variants.empty()){
            if(action.empty()){
                if(args.contains("action")||(method!="order_survey"&&method!="order_fleet_move"&&
                    method!="order_build_special_expansion"))return false;
            }else if(std::none_of(variants.begin(),variants.end(),[&](const J& v){
                return v.is_string()&&v.get_ref<const std::string&>()==action;
            }))return false;
        }
        if(method=="order_survey"&&action=="research_anomaly"&&args.contains("target_system_id"))
            return !args.contains("planet_id")&&both.has("research_system_anomalies");
        return both.allows(method,action);
    }
    bool grantedVariant(std::string_view method,const J& args) const{
        return permitted(method)&&!selectionIssue(method,args)&&availableVariant(method,args);
    }
    J inspect(const std::string& method,Time now,unsigned wanted=0) const{
        const unsigned baseDomain=domain(method);
        // A full_strategy query changes the scope of a control operation
        // only. Unknown keys and child permissions are never Hold methods.
        const unsigned b=wanted&&baseDomain&&!business(method)?wanted:baseDomain;
        const bool release=method.starts_with("release_");
        const auto required=b==4?missions::adapter(method):b;
        const bool impl=b&&(release||((hooks&b)==b&&(!business(method)||(adapters&required)==required)));
        const char* why=!b?"unsupported_action":!host()||failed?"original_host_required":
            release?(holdOp.empty()?"no_control_record":!releaseOp.empty()?"query_original_release":nullptr):
            b==7&&*strategyFault?strategyFault:b==7&&!(hooks&4)?strategyReason:!impl?"native_adapter_or_domain_hook_missing":!live(now)?"paired_turn_or_connection_unverified":
            (flags(remote,"hooks")&b)!=b?"peer_hook_unavailable":
            b==7&&!producer?"host_ai_gather_unavailable":b==7&&!current()?"native_step_unobserved":b==7&&!supported(3)?"both_command_paths_required":
            b==7&&releaseOK&&!tailConfirmed&&applied&&!sealing&&!sealed&&!tailWindowMoved()?"await_shared_execute_tail":
            !business(method)?(version&&!(b==7&&reusable())?"control_already_requested":nullptr):
            b==4&&(!strategic()||!holdOK||!releaseOp.empty())?"full_strategy_required":
            !permitted(method)?"outside_granted_methods":
            !supported(required)?"peer_execution_observer_unavailable":
            (commonMask(now)&b)!=b?"common_hold_unconfirmed":
            (blocked&b)?"query_original_operation":nullptr;
        J result={{"implemented",impl},{"experiment_eligible",!why},{"runtime_verified",false},
            {"production_supported",false},{"native_profile_ready",impl},{"method",method},{"build_id",Build},{"profile",game_profile::kProfile},
            {"reason",why?why:"eligible"}};
        const auto bothProfiles=currentProfiles();
        if(b==7&&!release)result["available_granted_methods"]=availableGrants();
        if(method=="create_ship_design"){
            auto& sources=result["supported_variants"]=J::array();
            if(supported(required)&&bothProfiles.has("create_ship_design")){
                sources.push_back("base_design_id");
                if(bothProfiles.has("create_ship_design_from_hull"))sources.push_back("hull_key");
            }
        }
        if(method=="resolve_event"){
            result["site_choices"]=commonSiteChoices();
            result["rift_choices"]=bothProfiles.has("rift_event_archive");
            result["spy_choices"]=bothProfiles.has("spy_event_archive");
        }
        if(method=="set_domain_control"){
            auto sides=J::array();
            if(bothProfiles.has("market_buy"))sides.push_back("buy");
            if(bothProfiles.has("market_sell"))sides.push_back("sell");
            result["supported_trade_sides"]=std::move(sides);
        }
        if(method=="claim"||method=="propose_diplomatic_action"||method=="respond_diplomatic_offer"){
            auto& options=result["supported_variants"]=J::array();
            const auto add=[&](const char* key){if(bothProfiles.has(key))options.push_back(key);};
            if(method=="claim"){add("claim_add");add("claim_remove");}
            if(method=="propose_diplomatic_action"){
                add("diplomatic_proposal");add("envoy_relation");add("trade_draft");add("trade_cancel");add("federation_law");add("federation_invite");add("federation_type");add("agreement_draft");add("defender_war_goal");add("proxy_war");
            }
            if(method=="respond_diplomatic_offer"){add("diplomatic_reply");add("federation_vote");add("war_invitation");}
        }
        auto variants=missions::supportedActions(method);
        if(!variants.empty()){
            auto actions=J::array();
            for(const auto& value:variants){
                const auto& key=value.get_ref<const std::string&>();
                const bool anomaly=method=="order_survey"&&key=="research_anomaly";
                if(anomaly)result["research_anomaly_targets"]={{"planet_id",bothProfiles.has("research_anomaly")},
                    {"target_system_id",bothProfiles.has("research_system_anomalies")}};
                if(commonAction(bothProfiles,method,key))actions.push_back(key);
            }
            result["supported_actions"]=std::move(actions);
        }
        const bool paired=required&&supported(required)&&(b!=4||
            (!variants.empty()?!result.at("supported_actions").empty():bothProfiles.allows(method,"")));
        if(business(method))result["both_observers_ready"]=paired;
        if(!why&&b==4&&!paired){
            result["experiment_eligible"]=false;
            result["reason"]="paired_variant_observer_unavailable";
        }
        if(!variants.empty()&&!grants.is_null()){
            auto& selected=result["granted_actions"]=J::array();
            if(permitted(method))for(const auto& key:result.at("supported_actions"))
                if(!selectionIssue(method,{{"action",key}}))selected.push_back(key);
            if(yes(result,"experiment_eligible")&&selected.empty())
                result.update({{"experiment_eligible",false},{"reason","outside_granted_methods"}});
        }
        return result;
    }
    J state(Time now,const J& counts,bool fullCatalog=false) const{
        if(frame.is_null())return nullptr;
        unsigned both=commonMask(now);
        J data={{"player_id",owner},{"country_id",country()},{"a",frame["ids"][0]},{"b",frame["ids"][1]},
            {"c",country()},{"world_id",world},{"role",host()?"host":"peer"},{"owner_verified",!failed&&host()},
            {"world_verified",common&&!failed},{"members_verified",!failed},{"ai_verified",!failed},
            {"authorized",host()&&live(now)&&!holdOp.empty()&&releaseOp.empty()},{"connection_verified",linked(now)},{"hooks",bits(hooks&flags(remote,"hooks"))},
            {"control_version",version},{"hold_operation_id",holdOp},{"release_operation_id",releaseOp},
            {"local_hold",bits(strategic()&&!host()?0:mask)},{"domain_hold",bits(both)},{"release_confirmed",releaseOK},
            {"interceptions",counts},{"peer_interceptions",remote.is_object()?remote.at("interceptions"):J(nullptr)},
            {"can_reacquire",reusable()&&live(now)},{"can_seal",releaseOK&&(!strategic()||tailConfirmed)},{"seal_requested",sealed},{"runtime_verified",false},{"production_supported",false},
            {"local_frame_present",present},{"last_ack_ms",received},{"echo_ms",echoed},
            {"witness_rows_deferred",deferredRows},{"witness_rows_oversize",oversizeRows},{"first_block",firstBlock},{"first_block_ms",firstBlockAt},{"granted_methods",grants},
            {"connection_recovering",recovering},{"writes_paused",version&&!both},
            {"next_action",!releaseOp.empty()?releaseOK?strategic()&&!tailConfirmed?
                (reusable()?"released_tail_unconfirmed":"wait_for_shared_execute_tail"):"released":"query_original_release":
                recovering?"wait_for_new_echo_or_release":blocked?"query_original_operation":both?"read_and_decide":"inspect_control"},
            {"link_diagnostics",{{"lease_ms",Lease},{"sample_ms",last},{"beat",beat},{"remote_beat",remoteBeat},
                {"stale_packets",stalePackets},{"unmatched_turns",unmatchedTurns},{"invalid_echoes",invalidEchoes},
                {"gaps",gaps},{"resumes",resumes},{"lost_ms",lostAt},{"resumed_ms",resumedAt},
                {"sample_age_at_loss",lastSampleGap},{"receive_age_at_loss",lastReceiveAge},{"echo_age_at_loss",lastEchoAge}}},
            {"hold_confirmed",holdOK},{"reason",failed?"identity_revoked":phase==6?"common_turn_missed":expired?"connection_expired":!live(now)?pendingReason:"qualified"}};
        data.update(detail());
        auto strategy=inspect("set_construction_mode",now,7);
        data["available_granted_methods"]=std::move(strategy.at("available_granted_methods"));
        strategy.erase("available_granted_methods");
        data["full_strategy"]=strategy;
        data["experiment_eligible"]=yes(strategy,"experiment_eligible")||(both==7&&host());
        if(*strategyFault||!(hooks&4))data["strategy_reason"]=*strategyFault?strategyFault:strategyReason;
        // Session discovery, Hold receipts, control reads and reconnect pages
        // must use the same current observers. Grants are the original scope,
        // not evidence that any particular operation is executable now.
        if(fullCatalog){
            auto& actions=data["actions"]=J::object();
            for(auto m:{"set_construction_mode","set_research_mode","queue_construction","set_research",
                        "release_construction_control","release_research_control"})actions[m]=inspect(m,now);
            for(auto m:missions::names)actions[m]=inspect(m,now);
        }else if(host()&&grants.is_array()&&!holdOp.empty()&&releaseOp.empty()){
            auto& actions=data["actions"]=J::object();
            for(const auto& grant:grants){
                const auto& method=grant.get_ref<const std::string&>();
                if(!business(method))continue; // e.g. cast_vote is a child of set_domain_control
                auto readiness=inspect(method,now);
                auto& entry=actions[method]=J::object();
                // Avoid repeating build, profile and the unfiltered action
                // list in every event poll. Retain negative eligibility when a
                // profile is lost so menus cannot treat it as an unknown route.
                for(auto key:{"experiment_eligible","reason","both_observers_ready","granted_actions",
                              "supported_variants","supported_trade_sides","site_choices","rift_choices","spy_choices",
                              "research_anomaly_targets"})
                    if(readiness.contains(key))entry[key]=std::move(readiness.at(key));
            }
        }
        return data;
    }
    void stage(Work& x){
        if(x.id.empty()||x.done||!x.entered||!remote.is_object()||failed)return;
        const bool cancelling=x.replacement&&x.cancelled.is_null();
        if(x.replacement&&!cancelling&&!x.selected)return;
        // Ordinary Execute rows must name the original control generation
        // in their enclosing packet, just like segmented witnesses. A valid
        // handback can still carry evidence of the preceding business order.
        if(recovering||remote.value("hold","")!=holdOp)return;
        const auto generation=remote.value("version",0u);
        const auto handback=remote.value("release","");
        if(generation==x.control){if(!handback.empty())return;}
        else if(releaseOp.empty()||handback!=releaseOp||generation!=x.control+1)return;
        auto r=reconcile(localEvents,remote.at("events"),x.id,(cancelling||x.cancelOnly)?"cancel_research":x.action,
                         x.args,country(),frame.at("members")[0]);
        const bool design=x.action=="create_ship_design"||x.action=="update_ship_design";
        const auto verb=x.action=="order_military_action"?x.args.value("action",""):std::string{};
        const bool regroup=verb=="merge"||verb=="split_ship"||verb=="split_template"||verb=="upgrade";
        const bool edit=x.action=="order_military_action"&&(verb=="template_add_one"||verb=="template_remove_one"||regroup);
        const bool diplomacy=x.action=="propose_diplomatic_action"||x.action=="respond_diplomatic_offer";
        const bool domestic=x.action=="set_domain_control";
        if((design||edit||diplomacy||domestic)&&r.is_null()){
            const auto type=domestic?army_wire::Stream::Domestic:diplomacy?army_wire::Stream::Diplomacy:design?army_wire::Stream::Design:army_wire::Stream::Template;
            for(const auto& row:localEvents){
                if(army_wire::stream(row)!=type||row.value("operation_id","")!=x.id||
                   !army_wire::witness(row,country(),frame.at("members")[0]))continue;
                x.answer.update({{"status","outcome_unknown"},{"submitted",true},{"execution_verified",false},
                    {"host_executed",true},{"peer_executed",nullptr},{"readback_confirmed",false},
                    {"execution_stage",domestic?"awaiting_dual_domestic_evidence":diplomacy?"awaiting_dual_diplomatic_evidence":design?"awaiting_dual_design_evidence":regroup?"awaiting_dual_fleet_evidence":"awaiting_dual_template_evidence"},
                    {"sequence",row.at("sequence")},{"completion_confirmed",false},{"do_not_retry",true}});
                x.answer.update(armyWire.progress(row.at("sequence").get<unsigned>(),type));
                break;
            }
        }
        if(x.action=="order_army_action"&&r.is_null()){
            for(const auto& row:localEvents){
                if(army_wire::stream(row)!=army_wire::Stream::Army||!army_wire::witness(row,country(),frame.at("members")[0])||
                   row.value("operation_id","")!=x.id)continue;
                // Show the caller exactly which original rows are awaiting
                // dual confirmation. No partial wire segment proves a result.
                const auto m=army_receipts::manifest(row);
                x.answer.update({{"status","outcome_unknown"},{"submitted",true},{"execution_verified",false},
                    {"host_executed",true},{"peer_executed",nullptr},{"readback_confirmed",false},
                    {"execution_stage","awaiting_dual_army_manifest"},{"sequence",row.at("sequence")},
                    {"completion_confirmed",false},{"army_count",m.rows->size()},{"unconfirmed_count",m.rows->size()},
                    {"action",x.args.at("action")},{"do_not_retry",true}});
                if(m.moving&&!x.answer.contains("transport_manifest"))x.answer["transport_manifest"]=*m.rows;
                else if(m.landing&&!x.answer.contains("effect"))x.answer["effect"]={{"armies",*m.rows}};
                else if(!m.moving&&!m.landing&&!x.answer.contains("army_ids"))x.answer["army_ids"]=*m.rows;
                x.answer.update(armyWire.progress(row.at("sequence").get<unsigned>()));
                break;
            }
        }
        if(r.is_null())return;
        if(missions::archivedEvent(x.action,x.args)){
            const auto& keys=choice_receipt::schema(x.args);
            const auto& archive=x.siteArchive;
            if(archive.hold.empty()||!full(r,"source")||r.at("source")!=archive.source)return;
            if(archive.sequence){
                if(r.value("archive_sequence",0u)!=archive.sequence||r.value("event_definition",UINT32_MAX)!=archive.definition||
                   !full(r,keys.selectionStep)||r.at(keys.selectionStep)<archive.step||
                   !full(r,keys.selectionHours)||r.at(keys.selectionHours)<archive.hours)return;
                r.update({{keys.archiveStep,archive.step},{keys.archiveHours,archive.hours}});
            }
            r.update({{keys.hold,archive.hold},{keys.basis,"original_script_index"}});
        }
        if(x.action=="order_army_action")for(const auto& row:remote.at("events")){
            if(!row.contains("army_witness_control")||!equalField(row,r,"source")||!equalField(row,r,"sequence"))continue;
            if(row.at("army_witness_control")!=x.control)return;
            r["army_witness_segments"]=r["army_segments_received"]=row.at("army_witness_segments");
            r["army_segment_conflict"]=false;
        }
        if(design||edit||diplomacy||domestic)for(const auto& row:remote.at("events")){
            const auto key=std::string(domestic?"domestic":diplomacy?"diplomacy":design?"design":"template");
            if(!row.contains(key+"_witness_control")||!equalField(row,r,"source")||!equalField(row,r,"sequence"))continue;
            if(row.at(key+"_witness_control")!=x.control)return;
            r[key+"_witness_segments"]=r[key+"_segments_received"]=row.at(key+"_witness_segments");
            r[key+"_segment_conflict"]=false;
        }
        if(verb=="template_add_one"||verb=="template_remove_one")r["action"]=verb;
#ifdef M56_PRODUCTION
        const bool directReinforcementCancel=x.action=="set_domain_control"&&x.args.value("action","")=="cancel_queue"&&
            yes(r,"reinforcement_cancellation")&&yes(r,"full_queue_transition_verified");
        if(((verb=="template_remove_one"&&yes(r,"template_paid_rows_removed"))||directReinforcementCancel)&&
           yes(r,"cancellation_confirmed")){
            // Reconciliation compared the entire native graphs. Use that
            // exact Execute row before the public receipt drops its large
            // witness. A status projection or later queue is not a source.
            for(const auto& row:localEvents){
                if(!yes(row,"executed")||row.value("operation_id","")!=x.id||!equalField(row,r,"source")||
                   !equalField(row,r,"sequence")||!equalField(row,r,"method")||!equalField(row,r,"country_id")||
                   !row.contains("effect"))continue;
                x.templateLinks=effects::templateQueueLinks(r,row.at("effect"));
                break;
            }
        }
#endif
        preserve(r,x.control);
        if(x.cancelOnly)r.update({{"native_method","cancel_research"},{"method",x.action}});
        if(cancelling){
            x.cancelled=r;x.cancelTurn=current();notify("research_cancel_confirmed",x.id);
            x.answer={{"status","pending"},{"submitted",true},{"do_not_retry",true},{"cancel_stage",r},
                {"execution_stage","waiting_for_next_turn"},{"cancellation_confirmed",true},{"readback_confirmed",false},
                {"cancel_confirmed_turn",x.cancelTurn},{"control_version",x.control}};
        }else{
            if(x.replacement){
                if(r["sequence"]==x.cancelled.at("sequence"))return;
                auto selection=r;
                r.update({{"cancel_stage",x.cancelled},{"selection_stage",selection},{"cancel_confirmed_turn",x.cancelTurn},
                    {"cancellation_confirmed",true},{"execution_stage","replacement_confirmed"}});
            }
            r["control_version"]=x.control;x.answer=r;x.done=true;
        }
    }
    void partial(Work& x,const J& rejected){
        x.answer.update({{"status","failed"},{"partial_execution",true},{"failure_stage","selection"},
            {"execution_stage","cancelled_selection_failed"},{"selection_stage",rejected},
            {"reason",rejected.value("reason","selection_rejected")},{"readback_confirmed",false}});
        x.done=true;
    }
    void sync(Operations& log){
        auto confirm=[&](const std::string& id,bool release){
            J data={{"country_id",country()},{"control_version",version},{"domain_hold",bits(mask)},
                {"release_confirmed",release},{"hold_confirmed",!release},{"readback_confirmed",true}};
            data.update(detail());log.finish(id,"completed",data);
        };
        if(holdOK&&!holdOp.empty()&&releaseOp.empty())confirm(holdOp,false);
        else if(strategic()&&!releaseOK){
            auto pending=detail();pending["control_version"]=version;
            log.finish(releaseOp.empty()?holdOp:releaseOp,"pending",pending);
        }
        if(releaseOK)confirm(releaseOp,true);
        for(auto& x:orders){
            if(x.id.empty()||x.answer.is_null())continue;
            stage(x);
            x.answer["control_version"]=x.control;
#ifdef M56_PRODUCTION
            if(x.done&&x.answer.value("action","")=="cancel_queue"&&yes(x.answer,"cancellation_confirmed")&&
               submission::queueAlreadyDelivered(x.answer))x.answer["queue_delivery_conflict"]=true;
#endif
            log.finish(x.id,x.answer.at("status").get<std::string>(),x.answer,
                       x.templateLinks.is_object()?&x.templateLinks:nullptr);
#ifdef M56_PRODUCTION
            if(x.done&&x.answer.value("action","")=="cancel_queue"&&yes(x.answer,"cancellation_confirmed")&&
               x.answer.contains("original_operation_id")&&token(x.answer.at("original_operation_id"))){
                const auto& original=x.answer.at("original_operation_id").get_ref<const std::string&>();
                if(yes(x.answer,"reinforcement_link_confirmed")){
                    effects::retireTemplateQueues(x.answer);
                    auto detail=x.answer;
                    detail.update({{"cancel_operation_id",x.id},{"fleet_id",x.answer.at("reinforcement_fleet_id")},
                        {"template_id",x.answer.at("reinforcement_template_id")},{"newly_cancelled_queue_count",1u}});
                    notify("reinforcement_items_cancelled",original,
                           yes(detail,"all_items_cancelled")?"all_paid_items_cancelled":"some_paid_items_cancelled",&detail);
                }else{
                    submission::stopCancelledQueue(x.answer);
                    notify("queue_item_cancelled",original,x.answer.value("cancellation_scope","one_queue_item"),&x.answer);
                }
            }
            if(x.done&&x.answer.value("action","")=="cancel_queue"&&yes(x.answer,"cancellation_confirmed")){
                for(auto it=proofs.rbegin();it!=proofs.rend();++it){
                    if(!it->contains("effect"))continue;
                    auto& archived=it->at("effect");
                    if(!equalField(archived,x.answer,"operation_id")||!equalField(archived,x.answer,"source")||
                       !equalField(archived,x.answer,"sequence"))continue;
                    for(const auto* key:{"original_operation_id","original_queue_source","original_queue_sequence",
                        "queue_delivery_conflict","cancellation_scope","reinforcement_link_confirmed","reinforcement_link_conflicts",
                        "all_items_cancelled","cancelled_queue_count","remaining_queue_count","refund_matches_debit"})
                        if(x.answer.contains(key))archived[key]=x.answer.at(key);
                    break;
                }
            }
            if(x.done&&x.answer.contains("template_cancelled_orders")&&yes(x.answer,"cancellation_confirmed")){
                effects::retireTemplateQueues(x.answer);
                for(const auto& link:x.answer.at("template_cancelled_orders")){
                    const auto& items=link.at("queue_item_ids");
                    J detail=link;
                    detail.update({{"cancel_operation_id",x.id},{"fleet_id",x.answer.at("fleet_id")},
                        {"template_id",x.answer.at("template_id")},{"newly_cancelled_queue_count",items.size()},
                        {"refund_scope","template_batch"}});
                    if(items.size()==1)detail["queue_item_id"]=items.front();
                    notify("reinforcement_items_cancelled",link.at("original_operation_id").get<std::string>(),
                           yes(link,"all_items_cancelled")?"all_paid_items_cancelled":"some_paid_items_cancelled",&detail);
                }
                for(auto it=proofs.rbegin();it!=proofs.rend();++it){
                    if(!it->contains("effect"))continue;
                    auto& archived=it->at("effect");
                    if(!equalField(archived,x.answer,"operation_id")||!equalField(archived,x.answer,"source")||
                       !equalField(archived,x.answer,"sequence"))continue;
                    for(const auto* key:{"template_cancelled_orders","template_linked_item_count","template_unlinked_item_count",
                                         "template_linkage_complete","template_queue_conflicts"})archived[key]=x.answer.at(key);
                    break;
                }
            }
            if(x.done)submission::retire(x.id);
#endif
            // The world ledger keeps the original receipt. Only a terminal
            // native outcome frees its in-flight slot for another order.
            if(x.done){
                notify("operation_result",x.id,x.answer.value("operation_phase","unknown"),&x.answer);
                blocked&=~domain(x.action);x=Work{};
            }
        }
    }
    J write(Operations& log,const std::string& op,const std::string& method,J params,
            Time now,std::function<bool()> open){
        auto reject=[&](std::string reason){return J{{"status","invalid_request"},{"submitted",false},{"operation_id",op},{"reason",reason}};};
        if(!host()||failed||!token(op)||!domain(method)||!yes(params,"p0")||!yes(params,"confirm")||
           !full(params,"country_id")||params.at("country_id")!=country()||params.value("expected_world_id","")!=world)return reject("scope_mismatch");
        auto expected=params.value("expected_control_version",UINT32_MAX);
        params.erase("expected_control_version");
        sync(log);
        if(auto r=log.previous(op,owner,method,params))return *r;
        if(expected!=version||!open())return reject("stale_control_or_writer");
        unsigned b=domain(method);
        const bool release=method.starts_with("release_");
        if(!business(method)){
            if(params.contains("domains")){
                if(params.at("domains")==J::array({"construction","research"})||
                   params.at("domains")==J::array({"research","construction"}))b=3;
                else if(params.at("domains")!=J::array({b==1?"construction":"research"}))return reject("invalid_domains");
            }
            if((!release&&params.value("mode","")!="manual_hold")||
               (params.contains("planet_id")&&params.at("planet_id")!="all")||
               (params.contains("area")&&params.at("area")!="all"))return reject("whole_domain_only");
            auto scope=params.value("scope","domains");
            if(scope=="full_strategy"){
                if(b!=3&&params.contains("domains"))return reject("strategy_requires_both_domains");
                b=7;
                if(!release&&!params.contains("confirmed_roster"))return reject("confirmed_roster_required");
                if(params.contains("confirmed_roster")){
                    const auto& ids=params.at("confirmed_roster");
                    if(!ids.is_object()||!full(ids,"a")||!full(ids,"b")||!full(ids,"c")||
                       J::array({ids.at("a"),ids.at("b"),ids.at("c")})!=frame["ids"])return reject("confirmed_roster_mismatch");
                }
            }else if(scope!="domains")return reject("invalid_control_scope");
            if(release&&strategic()!=(b==7))return reject("release_scope_mismatch");
            if(release&&!releaseOp.empty())return reject("query_original_release");
            if(release&&(b&releaseMask)!=releaseMask)return reject("release_owned_domains_together");
        }
        if(params.contains("granted_methods")){
            const auto& allowed=params.at("granted_methods");
            if(b!=7||business(method)||release||!allowed.is_array()||allowed.empty()||allowed.size()>64)
                return reject("invalid_granted_methods");
            for(const auto& name:allowed)if(!validGrant(allowed,name))return reject("invalid_granted_method");
        }
        if(business(method))if(const auto issue=selectionIssue(method,params,true))return reject(issue);
        auto q=inspect(method,now,b);
        if(!yes(q,"experiment_eligible"))return reject(q.at("reason"));
        J permittedSubset;
        if(b==7&&params.contains("granted_methods")){
            // Keep the original request in the ledger for idempotency. The
            // effective grant includes only available parents and children.
            const auto& common=q.at("available_granted_methods");
            J shared=J::array();
            for(const auto& method:params.at("granted_methods"))
                if(std::find(common.begin(),common.end(),method)!=common.end())shared.push_back(method);
            permittedSubset=J::array();
            for(const auto& method:shared)if(validGrant(shared,method))permittedSubset.push_back(method);
            if(permittedSubset.empty())return reject("granted_method_unavailable_on_pair");
        }
        if(b==4&&!availableVariant(method,params))return reject("paired_variant_observer_unavailable");
        if(params.contains("archive_sequence")||params.contains("archive_source"))return reject("internal_stage_only");
        if(missions::archivedEvent(method,params)){
            const auto& keys=choice_receipt::schema(params);
            const auto step=params.value(keys.stage,"");
            const bool select=step=="select";
            if((!select&&step!="archive")||!yes(params,"commit")||params.contains("event_token")||!keys.target(params)||
               !full(params,"event_instance_id")||params.at("event_instance_id")==0||params.at("event_instance_id")>INT32_MAX||
               !full(params,"option_index")||params.at("option_index")>=64||
               (select?(!params.contains("archive_operation_id")||!token(params.at("archive_operation_id"))):params.contains("archive_operation_id")))
                return reject(keys.spy?"invalid_paired_spy_event_fields":"invalid_paired_site_event_fields");
            if(!archiveReady(params))return reject(keys.spy?"paired_spy_event_observer_unavailable":"paired_site_event_observer_unavailable");
        }
        const bool cancelOnly=method=="set_research"&&params.contains("action")&&params.at("action")=="cancel";
        if(method=="set_research"&&params.contains("action")){
            if(!cancelOnly||!params.contains("area")||!params.at("area").is_string()||
               !params.contains("expected_current_tech_key")||!params.at("expected_current_tech_key").is_string()||
               params.at("expected_current_tech_key").get_ref<const std::string&>().empty()||
               params.at("expected_current_tech_key").get_ref<const std::string&>().size()>256||
               params.contains("tech_key")||params.contains("replace_current")||params.contains("cancel_confirm")||
               params.contains("force"))return reject("exact_ordinary_research_cancellation_required");
        }
        const bool replace=method=="set_research"&&yes(params,"replace_current");
        if(method=="set_research"&&params.contains("replacement_selection"))return reject("internal_stage_only");
        if(replace&&(!yes(params,"cancel_confirm")||!params.contains("expected_current_tech_key")||
           !token(params.at("expected_current_tech_key"))||!params.contains("tech_key")||
           !token(params.at("tech_key"))||params.at("expected_current_tech_key")==params.at("tech_key")))
            return reject("ordinary_replacement_confirmation_required");
        Operations::SiteArchiveStamp siteArchive;
        if(missions::archivedEvent(method,params)){
            siteArchive.hold=holdOp;
            siteArchive.source=frame.at("members").at(0).get<unsigned>();
            if(siteArchive.hold.empty()||siteArchive.source==UINT32_MAX)return reject("site_archive_binding_unavailable");
        }
        if(auto r=log.begin(op,owner,method,params,release,0,version,&siteArchive)){
            // The outer P0 response must echo this request's ID. A deduplicated
            // stage belongs to the original ID and is never this request's effect.
            if(missions::archivedEvent(method,params)&&yes(*r,"deduplicated")&&r->value("operation_id","")!=op)
                return {{"operation_id",op},{"status","unavailable_action"},{"submitted",false},{"do_not_retry",true},
                    {"reason",choice_receipt::isSpy(params)?"reconcile_original_spy_operation":"reconcile_original_site_operation"},{"original_operation_id",r->at("operation_id")}};
            return *r;
        }
        J data={{"operation_id",op},{"status","pending"},{"country_id",country()},{"submitted",false},{"do_not_retry",true}};
        if(business(method)){
            blocked|=b;
            auto& order=orders[b==4?2:b-1];
            order=Work{op,method,params,nullptr};
            order.control=version;order.replacement=replace;order.cancelOnly=cancelOnly;order.siteArchive=std::move(siteArchive);
        }else{
            if(!release&&releaseOK&&strategic()&&!tailConfirmed)
                notify("reacquired_without_tail",releaseOp,"unsealed");
            ++version;
            if(release){
                if(b==7){witness=nullptr;phase=1;armedAfter=0;}else mask=0;
                holdOK=false;releaseOp=op;sealing=yes(params,"seal_after_release");releaseOK=false;
            }else{
                if(b==7){
                    // Fix the shared action bitmap at the explicit grant.
                    // Future observations may narrow it, never enlarge it.
                    grantProfiles=profiles.common(remote);
                    grantAdapters=adapters&flags(remote,"adapters");
                    grantSiteChoices=siteChoices&&yes(remote,"site_choices");
                    releaseOp.clear();releaseOK=false;resetTail();sealing=false;
                    effective=applied=releaseTurn=released=tailTurn=armedAfter=0;
                    witness=nullptr;phase=1;
                }else mask=b;
                grants=!permittedSubset.is_null()?std::move(permittedSubset):
                    b==7?std::move(q.at("available_granted_methods")):J::array({"set_research","queue_construction"});
                releaseMask=b;holdOp=op;
            }
        }
        notify(business(method)?"operation_received":release?"release_requested":"control_requested",op);
        data["control_version"]=version;data.update(detail());
        log.finish(op,"pending",data);
        return data;
    }
    J route(Operations& ledger,const J& req,Time now,const J& counts,std::function<bool()> open,bool deferPublicPages=false){
        const auto& args=req.at("parameters");
        const auto method=req.at("method").get<std::string>();
        auto deny=[](const char* why){return J{{"status","multiplayer_unsupported"},{"reason",why},{"submitted",false}};};
        if(!host()||failed||req.at("session_id")!=frame.at("session")||req.at("player_id")!=owner||
           req.value("build_id","")!=Build||!yes(args,"p0")||!full(args,"country_id")||args.at("country_id")!=country())
            return deny("p0_scope_changed");
        check(now);
        sync(ledger);
        J data={{"status","ok"}};
        if(method=="get_control_state"){
            if(!operation_pages::valid(args))return deny("invalid_detail_receipt_offset");
            if((args.contains("army_receipt_offset")||args.contains("diplomatic_receipt_offset")||operation_pages::requested(args))&&
               (!args.contains("operation_id")||args.contains("inspect_method")||yes(args,"p0_events")))
                return deny("original_operation_id_required");
            if(yes(args,"p0_events"))data=page(args,now);
            else if(args.contains("operation_id")){
                if(!token(args.at("operation_id")))return deny("invalid_operation_id");
                const auto op=args.at("operation_id").get<std::string>();
                std::optional<std::size_t> armyOffset;
                if(args.contains("army_receipt_offset")){
                    if(!full(args,"army_receipt_offset")||args.at("army_receipt_offset")>4096)return deny("invalid_army_receipt_offset");
                    armyOffset=args.at("army_receipt_offset").get<std::size_t>();
                }
                if(args.contains("diplomatic_receipt_offset")&&(armyOffset||!full(args,"diplomatic_receipt_offset")||
                   args.at("diplomatic_receipt_offset")>diplomatic_pages::MaxOffset))return deny("invalid_diplomatic_receipt_offset");
                data.update(ledger.list(owner,op,0,armyOffset,deferPublicPages));data["operation_id"]=op;
                if(!deferPublicPages&&!operation_pages::project(data,args))data.update(operation_pages::unavailable(args));
                if(data.at("operation_count")==1){
                    const auto receipt=data.at("operations")[0];
                    data["operation"]=receipt;
                    data["operation_phase"]=receipt.at("operation_phase");
                    data["deduplicated"]=true;
                }
            }else if(args.contains("inspect_method")){
                if(!token(args.at("inspect_method")))return deny("invalid_method");
                data["inspected_action"]=inspect(args.at("inspect_method").get<std::string>(),now,args.value("scope","")=="full_strategy"?7u:0u);
            }else data.update(ledger.list(owner));
        }else{
            if(!domain(method)||!req.contains("operation_id")||!token(req.at("operation_id")))return deny("unsupported_p0_action");
            data=write(ledger,req.at("operation_id"),method,args,now,open);
    
        }
        data.update({{"p0",state(now,counts)},{"is_multiplayer",true},{"mp_supported",false},{"experiment","p0"}});
        return data;
    }
    template<typename Submit> void execute(Time now,Submit submit){
        for(auto& x:orders){
            if(x.id.empty()||x.done)continue;
            stage(x);
            if(x.done)continue;
            const auto b=domain(x.action);
            const bool sameGrant=host()&&!failed&&version==x.control&&releaseOp.empty()&&permitted(x.action)&&
                !selectionIssue(x.action,x.args,true)&&!*strategyFault;
            if(sameGrant&&recovering)continue;
            const bool authorized=sameGrant&&
                (commonMask(now)&b)==b&&(b==4?availableVariant(x.action,x.args):supported(b))&&
                (!missions::archivedEvent(x.action,x.args)||archiveReady(x.args));
            if(x.entered){
                if(!x.replacement||x.cancelled.is_null()||x.selected)continue;
                if(!authorized){
                    partial(x,{{"status","rejected"},{"submitted",false},{"reason","control_changed_after_cancel"}});
                    continue;
                }
                // The DLL owns the already-authorized continuation. A query
                // never posts commands and a lost MCP connection never retries.
                if(!current())continue;
                if(!x.cancelTurn){x.cancelTurn=current();continue;}
                if(current()<=x.cancelTurn)continue;
                x.selected=true;
                J params=x.args;params["replacement_selection"]=true;
                x.answer.update({{"status","outcome_unknown"},{"execution_stage","selection_submitted"},
                    {"selection_stage",{{"status","outcome_unknown"},{"submitted",nullptr}}}});
                auto next=submit(country(),x.id,x.action,params);
                if(next.is_object()&&next.contains("status")){
                    if(next.contains("submitted")&&next.at("submitted")==false){partial(x,next);continue;}
                    x.answer["selection_stage"]=next;
                    if(yes(next,"submitted"))x.answer["status"]="submitted";
                }
                continue;
            }
            // The writer was live at admission. A full heartbeat lapse can
            // exceed any short pipe timeout. Resume only an unposted intent
            // under the same witnessed Hold; submit rechecks native targets
            // and costs. Entered orders above are never posted a second time.
            if(!authorized){
                x.answer={{"status","rejected"},{"submitted",false},{"reason","control_changed_before_native_post"}};
                x.done=true;continue;
            }
            x.entered=true;
            x.answer={{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true}};
            auto dispatchArgs=x.args;
            if(x.siteArchive.sequence)dispatchArgs["archive_sequence"]=x.siteArchive.sequence;
            auto result=submit(country(),x.id,(x.replacement||x.cancelOnly)?"cancel_research":x.action,dispatchArgs);
            if(x.cancelOnly&&result.is_object())result.update({{"method",x.action},{"native_method","cancel_research"},
                {"action","cancel"},{"cancel_only",true},{"selection_attempted",false}});
            if(result.is_object()&&result.contains("status")){
                if(x.replacement){
                    x.answer.update({{"status",result.at("status")},{"execution_stage","cancel_submitted"},
                        {"cancel_stage",result},{"readback_confirmed",false}});
                    for(auto k:{"submitted","reason"})if(result.contains(k))x.answer[k]=result.at(k);
                }else x.answer=result;
                if(result.contains("submitted")&&result.at("submitted")==false)x.done=true;
            }
        }
    }
};
}
