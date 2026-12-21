#pragma once
#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>
#include <vector>
#include <nlohmann/json.hpp>

namespace ai_player::fleet_group {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using Json=nlohmann::json;
inline constexpr unsigned MaxFleets=32;
inline bool Handles(std::string_view action) {
    return action=="clear_orders"||action=="go_mia";
}

// A single native selection is ordered. Duplicates cannot be silently folded,
// since the receipt names one result for each submitted full object ID.
struct Selection {
    bool mia{};
    std::vector<Id> ids;
    bool add(Id id) {
        if(id==UINT32_MAX||ids.size()>=MaxFleets||std::ranges::find(ids,id)!=ids.end())return false;
        ids.push_back(id);
        return true;
    }
    Json payload() const {
        Json p={{"fleet_id",ids.front()},{"action",mia?"go_mia":"clear_orders"}};
        if(ids.size()>1)p["fleet_ids"]=ids;
        if(mia)p["mia_type"]="return_home";
        return p;
    }
};
inline std::optional<Selection> Parse(const Json& p) {
    if(!p.is_object()||!p.contains("action")||!p.at("action").is_string()||
       !Handles(p.at("action").get_ref<const std::string&>())||!p.contains("fleet_id"))return {};
    const auto id=[](const Json& v){
        return v.is_number_integer()&&v>=0&&v<UINT32_MAX?v.get<Id>():UINT32_MAX;
    };
    Selection s;
    s.mia=p.at("action")=="go_mia";
    if(p.size()!=2u+unsigned(s.mia)+unsigned(p.contains("fleet_ids"))||
       (s.mia&&(!p.contains("mia_type")||p.at("mia_type")!="return_home")))return {};
    if(p.contains("fleet_ids")){
        const auto& list=p.at("fleet_ids");
        if(!list.is_array()||list.empty()||list.size()>MaxFleets||list.front()!=p.at("fleet_id"))return {};
        for(const auto& v:list)if(!s.add(id(v)))return {};
    }else if(!s.add(id(p.at("fleet_id"))))return {};
    return s;
}
struct Member {
    Id id{};
    Ptr fleet{};
    bool eligible{},wasMissing{};
    std::vector<Id> orders;
    bool operator==(const Member&) const=default;
};
using Witness=std::vector<Member>;
bool Profile(Ptr base,bool mia) noexcept;
bool Decode(Ptr base,Id country,Ptr command,bool mia,Json& p);
bool Capture(Ptr base,Id country,const Json& p,Witness& before);
bool Result(Ptr base,Id country,const Json& p,const Witness& before,Json& e);
Json Dispatch(Ptr base,Id country,const Json& p,bool submit,const std::function<bool()>& live,Ptr* detach=nullptr);

inline bool Reconcile(const Json& requested,const Json& paired,const Json& e,Json& out) {
    const auto s=Parse(requested);
    if(!s||s->payload()!=paired||!e.contains("fleet_results")||!e.at("fleet_results").is_array()||
       e.at("fleet_results").size()!=s->ids.size()||!e.contains("completed")||
       !e.contains("step")||!e.contains("hours")||!e.contains("confirmed_count"))return false;
    unsigned confirmed{},index{};
    for(const auto& row:e.at("fleet_results")){
        if(!row.is_object()||!row.contains("fleet_id")||row.at("fleet_id")!=s->ids[index++]||
           !row.contains("native_eligible")||!row.at("native_eligible").is_boolean()||
           !row.contains("confirmed")||!row.at("confirmed").is_boolean())return false;
        if(row.at("confirmed")==false)continue;
        if(row.at("native_eligible")!=true)return false;
        if(s->mia){
            if(!row.contains("missing_before")||row.at("missing_before")!=false||
               !row.contains("missing_after")||row.at("missing_after")!=true||
               !row.contains("mia_type_raw")||row.at("mia_type_raw")!=1||
               !row.contains("return_hours_raw")||!row.at("return_hours_raw").is_number_integer()||
               row.at("return_hours_raw")<=0x029c55c0u||row.at("return_hours_raw")>=UINT32_MAX)return false;
        }else if(!row.contains("order_ids_before")||!row.at("order_ids_before").is_array()||
                 row.at("order_ids_before").empty()||!row.contains("queue_empty_after")||row.at("queue_empty_after")!=true)
            return false;
        ++confirmed;
    }
    const bool all=confirmed==s->ids.size();
    if(e.at("completed")!=all||e.at("confirmed_count")!=confirmed)return false;
    out.update({{"paired_action",paired},{"effect",e},{"fleet_id",s->ids.front()},{"confirmed_count",confirmed},
        {"completion_confirmed",all},{"readback_confirmed",all},{"native_accepted",true},
        {"execution_stage","dual_native_effect"},{"status",all?"completed":"outcome_unknown"},
        {"completion_basis",s->mia?"mia_started_and_return_scheduled":"native_queue_cleared"}});
    if(s->mia)out["arrival_observed"]=nullptr;
    if(!all)out.update({{"reason","fleet_group_not_fully_observed"},{"do_not_retry",true}});
    return true;
}
} // namespace ai_player::fleet_group
