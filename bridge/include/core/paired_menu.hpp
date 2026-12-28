#pragma once
#include "core/p0.hpp"
#include <algorithm>
#include <map>
#include <string_view>

namespace ai_player::m56::p0 {
// One quote may describe alternatives backed by independent native commands.
// Never apply the readiness of the first row to the other alternatives.
inline void DescribeMenu(Ptr image,const std::string& session,Id country,std::string_view read,const J& filter,J& data) {
    if(!data.is_object())return;
    std::map<std::string,J> cache;
    const auto access=[&](const std::string& method,const J& p)->const J&{
        J args=J::object();
        for(auto key:{"action","remove","federation_vote","war_invitation","trade_side","append_queue","replace_current","queue_mode","ship_role"})
            if(p.contains(key))args[key]=p.at(key);
        auto [it,fresh]=cache.try_emplace(method+args.dump());
        if(fresh)it->second=inspectBusiness(image,session,country,method,args);
        return it->second;
    };
    const auto denied=[](const J& row,const char* key){return row.contains(key)&&row.at(key)==false;};
    const auto blocked=[&](const J& row){
        return denied(row,"can_submit")||denied(row,"selectable")||denied(row,"allowed")||denied(row,"native_valid");
    };
    const auto describe=[&](J& row,const std::string& method,const J& args,const char* validity,bool root=false){
        if(!row.is_object())return;
        const auto& a=access(method,args);
        const bool wire=yes(a,"implemented")&&!denied(row,"native_adapter")&&
            !denied(row,"submission_wired")&&!denied(row,"submission_supported");
        const bool allowed=wire&&yes(a,"experiment_eligible");
        // Permission to send an action never overrides a native refusal or
        // a caller's stricter binding check on this particular candidate.
        const bool refused=blocked(row);
        row.update({{"submission_method",method},{"submission_wired",wire},{"submission_supported",allowed}});
        if(refused||(!allowed&&(validity||row.contains("can_submit"))))row["can_submit"]=false;
        else if(validity){
            const auto valid=row.find(validity);
            row["can_submit"]=valid!=row.end()&&valid->is_boolean()?J(*valid):J(nullptr);
        }
        if(!allowed&&!row.contains("submission_reason"))
            row["submission_reason"]=wire?a.value("reason","submission_unavailable"):"native_submission_adapter_unavailable";
        if(root)row["submission_readiness"]=a;
    };
    const auto list=[&](J& page,const char* field,auto visit){
        auto rows=page.find(field);
        if(rows!=page.end()&&rows->is_array())for(auto& row:*rows)if(row.is_object())visit(row);
    };
    const auto cancelBuild=[&](J& row){
        if(!row.contains("cancel_arguments")||!row.at("cancel_arguments").is_object())return;
        const bool move=row.value("cancel_method","")=="order_fleet_move";
        describe(row,move?"order_fleet_move":"order_build_special_expansion",row.at("cancel_arguments"),nullptr);
    };
    const bool fleetQueue=read=="get_fleets"&&yes(filter,"queued_items");
    const bool baseQueue=read=="get_military_ship_build_options"&&yes(filter,"starbase_management")&&
        (filter.value("category","")=="build_queue"||filter.value("category","")=="shipyard_queue");
    if((read=="get_planets"&&yes(filter,"management"))||fleetQueue||baseQueue){
        bool candidate=false,supported=false,legal=false;
        const auto option=[&](J& row){
            const auto args=row.find("arguments");
            if(args==row.end()||!args->is_object()||!args->contains("action")||!args->at("action").is_string())return;
            if(denied(row,"available"))row["can_submit"]=false;
            describe(row,"set_domain_control",*args,"native_valid");
            candidate=true;
            supported|=yes(row,"submission_supported");
            legal|=yes(row,"can_submit");
        };
        list(data,"rows",[&](J& row){
            option(row);
            if(!row.contains("management_actions")){list(row,"actions",option);return;}
            J actions=J::array();
            list(row,"actions",[&](J& item){
                if(!item.contains("arguments")||!item.at("arguments").is_object()||
                   !row.contains("queue_item_id")||!item.at("arguments").contains("queue_item_id")||
                   item.at("arguments").at("queue_item_id")!=row.at("queue_item_id")){
                    item.update({{"submission_supported",false},{"can_submit",false}});return;
                }
                if(blocked(row)||denied(row,"submission_supported"))item["can_submit"]=false;
                option(item);
                if(yes(item,"can_submit"))actions.push_back(item.at("arguments").at("action"));
            });
            row["management_actions"]=std::move(actions);
            row["submission_supported"]=!row.at("management_actions").empty();
        });
        if(baseQueue)data.update({{"queue_actions_only",true},{"construction_supported",false},{"submission_supported",legal}});
        if(baseQueue||fleetQueue)data["any_submission_supported_on_page"]=legal;
        if(!candidate)return;
        if(!baseQueue&&!fleetQueue)data["any_submission_supported_on_page"]=supported;
        data["any_can_submit_on_page"]=legal;
    }else if(read=="get_fleets"&&yes(filter,"retrofit_options")){
        list(data,"rows",[&](J& row){
            if(row.contains("target_design_id"))
                describe(row,"set_domain_control",{{"action","retrofit_fleet_template"}},"selectable");
        });
    }else if(read=="get_fleets"){
        list(data,"fleets",[&](J& row){list(row,"native_orders",cancelBuild);});
        if(filter.value("list_key","")=="native_orders")list(data,"items",cancelBuild);
    }else if(read=="get_leaders"){
        auto option=[&](J& row,const char* action){
            describe(row,"set_domain_control",{{"action",action}},"native_valid");
        };
        list(data,"trait_options",[&](J& row){option(row,"choose_leader_trait");});
        list(data,"assignment_options",[&](J& row){
            const auto& args=row.contains("arguments")&&row.at("arguments").is_object()?row.at("arguments"):row;
            const auto action=args.value("action","");
            if(action=="assign_scientist"&&row.value("method","")=="order_survey")
                describe(row,"order_survey",args,"native_valid");
            else if(!action.empty())option(row,action.c_str());
        });
        list(data,"hired_leaders",[&](J& row){
            if(row.contains("dismiss_check"))option(row["dismiss_check"],"dismiss_leader");
            if(row.contains("council_vacate_check"))option(row["council_vacate_check"],"unassign_council");
            if(row.contains("field_vacate_check"))option(row["field_vacate_check"],
                row.contains("assigned_colony_id")&&!row.at("assigned_colony_id").is_null()?"unassign_governor":"unassign_general");
        });
        list(data,"non_roster_candidates",[&](J& row){
            if(row.contains("hire_check"))option(row["hire_check"],"hire_leader");
            else describe(row,"set_domain_control",{{"action","hire_leader"}},nullptr);
        });
        const auto& readiness=access("set_domain_control",{{"action","set_autopick_leader_traits"}});
        data["autopick_submission_supported"]=yes(readiness,"experiment_eligible");
    }else if(read=="get_military_action"){
        describe(data,"order_military_action",filter,"currently_available",true);
        if(filter.value("action","")=="upgrade"&&!filter.contains("construction_queue_id"))
            list(data,"rows",[&](J& row){describe(row,"order_military_action",filter,"native_valid");});
        if(data.contains("queue_modes")&&data.at("queue_modes").is_object()){
            for(auto& [mode,option]:data["queue_modes"].items()){
                J args=filter;
                args.erase("append_queue");args.erase("replace_current");
                if(mode=="append")args["append_queue"]=true;
                if(mode=="replace")args["replace_current"]=true;
                describe(option,"order_military_action",args,"available");
            }
        }
    }else if(read=="get_situations"&&yes(filter,"event_chains")){
        list(data,"event_chains",[&](J& row){
            list(row,"log_actions",[&](J& option){
                if(option.contains("action")&&option.at("action").is_string())
                    describe(option,"set_domain_control",{{"action",option.at("action")}},"native_valid");
            });
        });
    }else if(read=="get_government"&&(filter.contains("discoveries")||filter.contains("empire_choices"))){
        for(auto key:{"rows","options"})list(data,key,[&](J& row){
            if(row.contains("action")&&row.at("action").is_string())
                describe(row,"set_domain_control",{{"action",row.at("action")}},"native_valid");
        });
    }else if(read=="get_claim"){
        describe(data,"claim",{{"remove",filter.value("remove",false)}},"native_valid",true);
    }else if(read=="get_diplomatic_offers"){
        describe(data,"respond_diplomatic_offer",J::object(),nullptr,true);
        list(data,"offers",[&](J& row){describe(row,"respond_diplomatic_offer",J::object(),nullptr);});
    }else if(read=="get_diplomatic_actions"){
        if(filter.contains("attackers")||filter.contains("trade")||filter.contains("deal_id")||filter.contains("law_key")||filter.contains("agreement")||filter.contains("federation"))
            describe(data,"propose_diplomatic_action",filter,"currently_available",true);
        for(auto key:{"actions","rows"})list(data,key,[&](J& row){
            J args={{"action",row.value("action",filter.value("action",""))}};
            describe(row,"propose_diplomatic_action",args,"currently_available");
            list(row,"envoys",[&](J& item){describe(item,"propose_diplomatic_action",args,"currently_available");});
        });
    }else if(read=="get_diplomacy"&&yes(filter,"resolutions")){
        const auto choice=[&](J& option){
            const auto p=option.find("arguments");
            if(p==option.end()||!p->is_object()||!p->contains("action")||!p->at("action").is_string())return;
            describe(option,"set_domain_control",*p,"native_valid");
        };
        list(data,"ballots",[&](J& b){
            describe(b,"set_domain_control",{{"action","cast_vote"}},"native_valid");
        });
        list(data,"actions",choice);
        list(data,"rows",[&](J& row){
            choice(row);list(row,"actions",choice);
        });
    }else if(read=="get_diplomacy"&&yes(filter,"spy_networks")){
        list(data,"rows",[&](J& row){
            if(yes(filter,"operation_options")&&row.contains("arguments")&&row.at("arguments").is_object())
                describe(row,"set_domain_control",{{"action","start_spy_operation"}},"native_valid");
            list(row,"active_operations",[&](J& op){
                if(op.contains("cancel_check"))describe(op["cancel_check"],"set_domain_control",{{"action","cancel_spy_operation"}},"native_valid");
                if(op.contains("auto_accept_check"))describe(op["auto_accept_check"],"set_domain_control",{{"action","set_spy_operation_auto_accept"}},"native_valid");
            });
        });
    }else if(read=="get_diplomacy"&&(filter.value("diplomatic_view","")=="federation_votes"||
                                  filter.value("diplomatic_view","")=="war_invitations")){
        const J args={{filter.at("diplomatic_view")=="war_invitations"?"war_invitation":"federation_vote",true}};
        describe(data,"respond_diplomatic_offer",args,nullptr,true);
        list(data,"rows",[&](J& row){describe(row,"respond_diplomatic_offer",args,"can_vote");});
    }else if(read=="get_diplomacy"&&filter.value("diplomatic_view","")=="federation_laws"){
        const J args={{"action","action_vote_for_federation_law"}};
        describe(data,"propose_diplomatic_action",args,nullptr,true);
        list(data,"rows",[&](J& row){describe(row,"propose_diplomatic_action",args,"currently_available");});
    }else if(read=="get_war_options"){
        const bool defender=yes(filter,"defender_war_goals");
        const bool proxy=yes(filter,"proxy_war");
        const auto method=(defender||proxy)?"propose_diplomatic_action":filter.contains("war_id")?"offer_peace":"declare_war";
        const auto selection=proxy?J{{"action","action_start_proxy_war"}}:defender?J{{"action","set_defender_war_goal"}}:J::object();
        describe(data,method,selection,nullptr,true);
        for(auto field:{"checks","options"})list(data,field,[&](J& row){describe(row,method,selection,"native_valid");});
    }else if(read=="get_special_expansion_options"&&!filter.contains("megastructure_id")&&!yes(filter,"menu_only")){
        const bool station=filter.contains("station_type");
        const auto method=station?"order_build_outpost":"order_build_special_expansion";
        describe(data,method,filter,nullptr,true);
        const auto option=[&](J& row){
            describe(row,method,row.contains("arguments")?row.at("arguments"):filter,"currently_available");
        };
        list(data,"candidates",option);
        if(station)list(data,"options",option);
        list(data,"builders",[&](J& row){list(row,"orders",cancelBuild);});
    }else if(read=="get_military_ship_build_options"&&yes(filter,"starbase_management")){
        const auto capability=[&](const char* name){return yes(access("set_domain_control",{{"action",name}}),"experiment_eligible");};
        const auto build=capability("starbase_construction"),drop=capability("starbase_dismantle"),
            upgrade=capability("starbase_upgrade_platforms");
        data.update({{"submission_supported",build||drop||upgrade},{"construction_supported",build},
            {"dismantle_supported",drop},{"platform_upgrade_supported",upgrade}});
        list(data,"rows",[&](J& row){
            row["submission_supported"]=!blocked(row)&&!denied(row,"submission_supported")&&
                (row.contains("arguments")?build:build||drop||upgrade);
            for(auto key:{"modules","buildings"})list(row,key,[&](J& slot){
                slot["submission_supported"]=drop&&!blocked(slot)&&!denied(slot,"submission_supported");
                if(!yes(slot,"submission_supported"))slot.erase("dismantle_arguments");
            });
            if(row.contains("platform_upgrade")&&row.at("platform_upgrade").is_object()){
                auto& preview=row.at("platform_upgrade");
                preview["submission_supported"]=upgrade&&!blocked(preview)&&!denied(preview,"submission_supported");
                if(!yes(preview,"submission_supported"))preview.erase("arguments");
            }
        });
    }else if(read=="get_military_ship_build_options"||read=="get_colony_ship_build_options"||read=="get_colonization_options"){
        const auto method=read=="get_military_ship_build_options"?"build_military_ship":
            read=="get_colony_ship_build_options"?"build_colony_ship":"order_colonization";
        describe(data,method,filter,nullptr,true);
        list(data,"options",[&](J& row){
            describe(row,method,filter,read=="get_colonization_options"?"can_colonize":"can_build");
            // Planet eligibility alone says nothing about a selected colony fleet.
            if(read=="get_colonization_options"&&yes(row,"can_submit"))row["can_submit"]=nullptr;
        });
    }else if(read=="get_invasion_options"){
        bool supported=false;
        list(data,"options",[&](J& row){
            if(!row.contains("action")||!row.at("action").is_string()){
                row["can_submit"]=false;row.erase("arguments");return;
            }
            const auto action=row.value("action","");
            auto selection=filter;
            selection["action"]=action;
            describe(row,"order_army_action",selection,action=="land"?"can_land":"can_invade");
            if(!yes(row,"can_submit"))row.erase("arguments");
            supported|=yes(row,"submission_supported");
        });
        data["any_submission_supported_on_page"]=supported;
        auto land=filter,invade=filter;land["action"]="land";invade["action"]="invade";
        data["submission_supported"]=yes(access("order_army_action",land),"experiment_eligible")||
            yes(access("order_army_action",invade),"experiment_eligible");
    }else if(read=="get_economy"&&yes(filter,"market")&&filter.value("market_view","")!="history"){
        list(data,"rows",[&](J& row){
            if(row.contains("arguments"))describe(row,"set_domain_control",row.at("arguments"),"native_valid");
            row["monthly_add_supported"]=yes(access("set_domain_control",{{"action","monthly_trade_add"}}),"experiment_eligible");
        });
        list(data,"monthly_trades",[&](J& row){
            row["update_supported"]=yes(access("set_domain_control",{{"action","monthly_trade_update"}}),"experiment_eligible");
            row["remove_supported"]=yes(access("set_domain_control",{{"action","monthly_trade_remove"}}),"experiment_eligible");
            if(row.contains("proposed_update"))describe(row["proposed_update"],"set_domain_control",
                {{"action","monthly_trade_update"}},"can_update");
        });
    }else return;
    data["quote_only"]=true;
    data["submission_scope"]="separate_paired_request_rechecked_at_dispatch";
}
} // namespace ai_player::m56::p0
