#pragma once
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <nlohmann/json.hpp>

namespace ai_player::m56::army_receipts {
using Json=nlohmann::json;
inline constexpr std::size_t Limit=4096, PageSize=24;

inline const Json* array(const Json& value,const char* name){
    const auto it=value.find(name);
    return it!=value.end()&&it->is_array()?&*it:nullptr;
}
inline const Json* object(const Json& value,const char* name){
    const auto it=value.find(name);
    return it!=value.end()&&it->is_object()?&*it:nullptr;
}
inline bool has(const Json& value,const char* name,const Json& id){
    const auto ids=array(value,name);
    return ids&&std::find(ids->begin(),ids->end(),id)!=ids->end();
}
struct Manifest {
    const Json* rows{};
    bool moving{},landing{};
};
inline Manifest manifest(const Json& receipt){
    if(!receipt.is_object())return {};
    const auto native=object(receipt,"paired_action");
    if((receipt.contains("action")&&!receipt.at("action").is_string())||
       (native&&native->contains("action")&&!native->at("action").is_string()))return {};
    const auto action=receipt.value("action",native?native->value("action",""):"");
    if(action=="embark_all"){
        if(auto ids=array(receipt,"army_ids"))return {ids};
        if(native)return {array(*native,"army_ids")};
    }
    if(action=="move")return {array(receipt,"transport_manifest"),true};
    if(action=="land"||action=="invade"){
        if(auto effect=object(receipt,"effect"))return {array(*effect,"armies"),false,true};
        return {array(receipt,"army_ids"),false,true};
    }
    return {};
}
inline void eraseRows(Json& obj){
    if(!obj.is_object())return;
    for(auto k:{"army_ids","transport_assignments","unconfirmed_army_ids","rejected_army_ids",
                "transport_manifest","armies","landed_armies","attackers","not_arrived_armies",
                "absent_from_owned_armies","unverified_armies","ground_loss_armies","defending_armies"})obj.erase(k);
}
inline void strip(Json& receipt){
    eraseRows(receipt);
    for(auto group:{"paired_action","effect","last_readback"})
        if(receipt.contains(group))eraseRows(receipt[group]);
    if(auto it=receipt.find("paired_effect");it!=receipt.end()&&it->contains("host"))eraseRows((*it)["host"]);
}
// Keep one lossless copy of the already-compared native roster in the
// paired proof ring, not a separate copy for each JSON projection.
inline void compactProof(Json& proof){
    auto& receipt=proof.at("effect");
    if(receipt.value("method","")!="order_army_action")return;
    const auto m=manifest(receipt);
    if(!m.rows||m.rows->size()<=PageSize)return;
    Json shared={{"count",m.rows->size()},{"identical_on_both_executions",true}};
    if(m.moving)shared["transport_manifest"]=*m.rows;
    else if(m.landing)shared["armies"]=*m.rows;
    else{
        const auto assignments=array(receipt,"transport_assignments");
        const auto unconfirmed=array(receipt,"unconfirmed_army_ids");
        if(!assignments||!unconfirmed||assignments->size()+unconfirmed->size()!=m.rows->size())return;
        shared["transport_assignments"]=*assignments;
        shared["unconfirmed_army_ids"]=*unconfirmed;
        shared["original_order"]="ascending_full_army_id";
    }
    for(auto name:{"host","peer","effect"}){
        auto& row=proof.at(name);
        if(!row.is_object())continue;
        strip(row);
        if(row.contains("follow")){
            // A later observation is not part of the reconciled Execute.
            row.erase("follow");
            row["later_observation_excluded"]=true;
        }
        row["manifest_source"]="shared_army_manifest";
    }
    proof["shared_army_manifest"]=std::move(shared);
}
// Data inside the ledger is never paged or truncated. Only shrink copies
// at the final public boundary, after dual readbacks have used the full set.
inline void summary(Json& receipt){
    const auto m=manifest(receipt);
    if(!m.rows||m.rows->size()<=PageSize)return;
    receipt["army_count"]=m.rows->size();
    receipt["army_receipt_offset"]=0;
    strip(receipt);
}
inline const char* location(const Json& follow,const Json& id){
    if(has(follow,"ground_loss_armies",id))return "killed_in_ground_combat";
    if(has(follow,"defending_armies",id))return "defending";
    if(has(follow,"landed_armies",id))return "landed";
    if(has(follow,"attackers",id))return "attacking";
    if(has(follow,"not_arrived_armies",id))return "not_arrived";
    if(has(follow,"absent_from_owned_armies",id))return "absent_from_owned_roster";
    if(has(follow,"unverified_armies",id))return "location_unverified";
    return "unconfirmed";
}
inline bool page(Json& receipt,std::optional<std::size_t> offset){
    const auto m=manifest(receipt);
    if(!m.rows||m.rows->empty()||m.rows->size()>Limit)return !offset;
    const auto total=m.rows->size(),first=offset.value_or(0);
    if(first>=total)return false;
    receipt["army_count"]=total;
    if(!offset&&total<=PageSize)return true;
    const auto end=(std::min)(first+PageSize,total);
    const auto dual=object(receipt,"paired_effect");
    const auto host=dual?object(*dual,"host"):nullptr;
    const bool agreed=host&&dual->contains("peer_confirmed")&&dual->at("peer_confirmed")==true;
    const auto assignments=array(receipt,"transport_assignments");
    const bool unposted=receipt.contains("submitted")&&receipt.at("submitted")==false;
    Json rows=Json::array();
    for(auto index=first;index<end;++index){
        const auto& entry=m.rows->at(index);
        if(m.moving&&(!entry.is_array()||entry.size()!=2))return false;
        const auto& id=m.moving?entry.at(0):entry;
        if(!id.is_number_integer()||id<0||id>=UINT32_MAX)return false;
        Json row={{"army_id",id},{"state","unconfirmed"}};
        if(m.moving){
            row["ship_id"]=entry.at(1);
            if(receipt.contains("fleet_id"))row["fleet_id"]=receipt.at("fleet_id");
            // The Execute witness confirms a transport order, not arrival.
            if(receipt.contains("execution_verified")&&receipt.at("execution_verified")==true)
                row["state"]="transport_ordered";
        }else if(m.landing){
            if(host)row[agreed?"state":"host_observation"]=location(*host,id);
            else if(!dual&&!receipt.contains("execution_verified"))row["state"]=location(receipt,id);
        }else if(unposted){
            row["state"]=has(receipt,"rejected_army_ids",id)?"rejected":"not_submitted";
        }else if(assignments){
            for(const auto& a:*assignments)if(a.is_array()&&a.size()==3&&a.at(0)==id){
                row.update({{"state","embarked"},{"ship_id",a.at(1)},{"fleet_id",a.at(2)}});
                break;
            }
        }
        rows.push_back(std::move(row));
    }
    strip(receipt);
    receipt.erase("army_receipt_offset");
    receipt["army_receipt"]={{"offset",first},{"total",total},{"next_offset",end<total?Json(end):Json(nullptr)},
        {"rows",std::move(rows)},{"same_original_operation",true}};
    return true;
}
} // namespace ai_player::m56::army_receipts
