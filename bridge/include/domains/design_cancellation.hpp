#pragma once
#include "domains/design_delivery.hpp"

// A zero-count template edit runs its own native queue cancellation loop.
// This observer never dispatches CancelQueueItem or writes resources.
namespace ai_player::design_cancellation {
using namespace design_pair;
using design_delivery::Ids;
struct Plan {
    Ptr world{};
    Id hours{InvalidId};
    charge::Snapshot funds;
    Ids retained;
    std::map<Id,std::vector<Id>> queues;
    design_delivery::ResourceTotal reserved;
    J items=J::array();
};
inline std::optional<std::vector<Id>> Entries(Ptr b,Id country,Id queue){
    const auto object=Resolve(b,db::CConstructionQueue,rt::CConstructionQueue_id,queue);
    const auto at=object+ent::CConstructionQueue::items+rt::CPdxArray_data;
    Span members;
    Id owner{};
    if(!object||!Read(object+ent::CConstructionQueue::owner,owner)||owner!=country||!members.open(at))return {};
    std::vector<Id> result;
    result.reserve(members.size);
    Ids seen;
    for(Id i=0;i<members.size;++i){
        Id id{};
        if(!Read(members.data+4*i,id)||id==InvalidId||!seen.insert(id).second)return {};
        result.push_back(id);
    }
    if(!members.stable(at)||Resolve(b,db::CConstructionQueue,rt::CConstructionQueue_id,queue)!=object)return {};
    return result;
}
inline std::optional<Plan> Before(Ptr b,Id country,Id fleet,const design_template::Quantity& q,
                                  const std::vector<Id>& ids,const J* paid=nullptr){
    if(ids.empty()||ids.size()!=q.queued||(paid&&(!paid->is_array()||paid->size()!=ids.size()))||
       !design_template::RemovalProfile(b))return {};
    Plan plan;
    plan.world=Pointer(b+sdk::glob::g_CurrentGameState);
    plan.hours=design_delivery::Hours(plan.world);
    auto modelQueue=design_delivery::Queue(b,country,fleet,q.model);
    if(!modelQueue||plan.hours==InvalidId)return {};
    plan.retained=std::move(*modelQueue);
    std::map<Id,Ids> removed;
    for(auto id:ids){
        const auto item=Resolve(b,db::CConstructionQueueItem,8,id);
        Link link{id,InvalidId,InvalidId,InvalidId,0};
        if(!item||plan.retained.erase(id)!=1||!Read(item+ent::CConstructionQueueItem::queue,link.parent)||
           !yardPayload(b,country,Pointer(item+ent::CConstructionQueueItem::back),link)||
           link.reinforcement!=q.model||link.stage!=q.stage||!reinforcementTarget(b,country,link)||
           link.reinforcementTarget!=q.design||!removed[link.parent].insert(id).second)return {};
        auto row=yardState(b,country,id,link.parent,link.which);
        if(row.is_null()||(paid&&paid->at(plan.items.size())!=row)||!plan.reserved.add(row.at("resources_raw")))return {};
        plan.items.push_back(J::array({link.parent,id,link.which,link.stage}));
    }
    for(auto& [queue,affected]:removed){
        const auto items=Entries(b,country,queue);
        if(!items)return {};
        auto& keep=plan.queues[queue];
        for(auto id:*items)if(!affected.erase(id))keep.push_back(id);
        if(!affected.empty())return {};
    }
    plan.funds=charge::Read(b,plan.world,country);
    if(plan.world!=Pointer(b+sdk::glob::g_CurrentGameState)||plan.hours!=design_delivery::Hours(plan.world))return {};
    return plan;
}
inline void Describe(const Plan& plan,J& out){
    J rows=J::array();
    for(const auto& key:plan.items){
        if(rows.size()==16)break;
        rows.push_back({{"queue_id",key.at(0)},{"queue_item_id",key.at(1)},{"paid_design_id",key.at(2)},
                        {"stage_index",key.at(3)}});
    }
    out.update({{"native_zero_removes_paid_orders",true},{"affected_queue_count",plan.queues.size()},
        {"affected_item_count",plan.items.size()},{"affected_queue_items",std::move(rows)},
        {"affected_items_truncated",plan.items.size()>16},{"reserved_resources_raw",plan.reserved.raw()},
        {"affected_items_query",{{"method","get_fleets"},{"arguments",{{"fleet_id",out.at("fleet_id")},
                                          {"composition",true},{"queued_items",true}}}}}});
}
inline void MarkCancelled(const Plan& plan,Id country,Id fleet,Id model,const std::string& operation,J& out,bool wholeRow=true){
    J links=J::array();
    std::size_t matched{};
    for(auto& slot:design_delivery::tracked){
        auto batch=slot.load().lock();
        if(!batch||batch->sealed.load()||batch->country!=country||batch->fleet!=fleet||batch->model!=model||
           batch->world!=plan.world||batch->paidHours>plan.hours)continue;
        J added=J::array();
        for(auto& item:batch->items){
            const auto entry=std::lower_bound(plan.items.begin(),plan.items.end(),item->item,
                [](const J& key,Id id){return key.at(1)<id;});
            if(entry==plan.items.end()||entry->at(1)!=item->item||entry->at(0)!=item->queue||
               entry->at(2)!=item->design||entry->at(3)!=item->stage)continue;
            if(item->claimedHull.load()!=InvalidId||item->hull.load()!=InvalidId){item->ambiguous=true;continue;}
            if(item->ambiguous.load()||item->cancelled.load())continue;
            if(!batch->localOperation.empty()){
                item->localCancellation=operation;
                added.push_back(item->item);
            }
            item->cancelledByTemplate=wholeRow;
            item->cancelled.store(true,std::memory_order_release);
        }
        if(!added.empty()){
            const bool all=std::all_of(batch->items.begin(),batch->items.end(),[](const auto& i){return i->cancelled.load();});
            matched+=added.size();
            links.push_back({{"original_operation_id",batch->localOperation},{"queue_item_ids",std::move(added)},
                {"all_items_cancelled",all}});
        }
    }
    // Paired operation IDs are host-local. Their links are reconciled from
    // the two signed-off native events on the host ledger, never serialized
    // in a shared game event.
    if(!wholeRow){
        if(links.size()==1&&matched==1)out["original_operation_id"]=links.front().at("original_operation_id");
    }else if(!links.empty()&&matched<=plan.items.size()){
        out.update({{"template_cancelled_orders",std::move(links)},{"template_linked_item_count",matched},
            {"template_unlinked_item_count",plan.items.size()-matched},{"template_linkage_complete",matched==plan.items.size()}});
    }
}
struct SingleData {
    Plan plan;
    Id country{},model{},fleet{},item{},queue{},design{},stage{};
};
using Single=std::shared_ptr<const SingleData>;
inline Single SingleBefore(Ptr b,Id country,Id queue,Id id) noexcept {
    try {
        const auto obj=Resolve(b,db::CConstructionQueueItem,8,id);
        Id payer{},parent{};
        Link link{id,queue,InvalidId,InvalidId,0};
        if(!obj||!Read(obj+ent::CConstructionQueueItem::paying_country,payer)||payer!=country||
           !Read(obj+ent::CConstructionQueueItem::queue,parent)||parent!=queue||
           !yardPayload(b,country,Pointer(obj+ent::CConstructionQueueItem::back),link)||
           link.reinforcement==InvalidId||!reinforcementTarget(b,country,link))return {};
        const auto model=Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,link.reinforcement);
        Id fleet{};
        if(!model||!Read(model+ent::CFleetTemplate::fleet,fleet)||fleet==InvalidId)return {};
        auto retained=design_delivery::Queue(b,country,fleet,link.reinforcement);
        auto remaining=Entries(b,country,queue);
        if(!retained||retained->erase(id)!=1||!remaining||std::erase(*remaining,id)!=1)return {};
        auto result=std::make_shared<SingleData>();
        result->country=country;result->model=link.reinforcement;result->fleet=fleet;
        result->item=id;result->queue=queue;result->design=link.which;result->stage=link.stage;
        auto& plan=result->plan;
        plan.world=Pointer(b+sdk::glob::g_CurrentGameState);
        plan.hours=design_delivery::Hours(plan.world);
        if(plan.hours==InvalidId)return {};
        plan.retained=std::move(*retained);plan.queues.emplace(queue,std::move(*remaining));
        plan.items.push_back(J::array({queue,id,link.which,link.stage}));
        return result;
    }catch(...){return {};}
}
inline void SingleAfter(Ptr b,const Single& before,const std::string& operation,J& out) noexcept {
    if(!before)return;
    try {
        const auto& q=*before;
        const auto& plan=q.plan;
        if(Pointer(b+sdk::glob::g_CurrentGameState)!=plan.world||design_delivery::Hours(plan.world)!=plan.hours||
           Resolve(b,db::CConstructionQueueItem,8,q.item))return;
        const auto retained=design_delivery::Queue(b,q.country,q.fleet,q.model);
        const auto rows=Entries(b,q.country,q.queue);
        if(!retained||*retained!=plan.retained||!rows||*rows!=plan.queues.at(q.queue))return;
        out.update({{"reinforcement_cancellation",true},{"reinforcement_template_id",q.model},
            {"reinforcement_fleet_id",q.fleet},{"paid_design_id",q.design},{"paid_stage_index",q.stage}});
        MarkCancelled(plan,q.country,q.fleet,q.model,operation,out,false);
    }catch(...){}
}
inline bool After(Ptr b,Id country,Id fleet,Id model,const Plan& plan,bool synchronous,const std::string& operation,J& out){
    if(plan.items.empty()||Pointer(b+sdk::glob::g_CurrentGameState)!=plan.world)return false;
    auto current=design_delivery::Queue(b,country,fleet,model);
    if(!current||*current!=plan.retained)return false;
    for(const auto& [queue,expected]:plan.queues){
        auto actual=Entries(b,country,queue);
        if(!actual||*actual!=expected)return false;
    }
    for(const auto& key:plan.items)
        if(Resolve(b,db::CConstructionQueueItem,8,key.at(1).get<Id>()))return false;
    const bool sameFrame=synchronous&&design_delivery::Hours(plan.world)==plan.hours;
    const auto reserved=plan.reserved.raw();
    out.update({{"template_paid_rows_removed",true},{"cancellation_confirmed",true},
        {"template_cancelled_item_count",plan.items.size()},{"template_cancelled_queue_count",plan.queues.size()},
        {"retained_queue_order_unchanged",true},{"reserved_resources_raw",reserved},{"refund_raw",nullptr},
        {"refund_scope","template_batch"},{"refund_matches_reserved",nullptr},{"refund_confirmed",nullptr},
        {"refund_window",sameFrame?"native_template_execution":"late_readback_unattributed"}});
    if(plan.items.size()<=128)out["template_cancelled_items"]=plan.items;
    else out["template_cancelled_items_truncated"]=true;
    if(!sameFrame)return true;
    MarkCancelled(plan,country,fleet,model,operation,out);
    const auto after=charge::Read(b,plan.world,country);
    out["stockpile_delta_raw"]=charge::Compare(plan.funds,after,J::object()).at("stockpile_delta_raw");
    const auto credits=charge::Compare(after,plan.funds,J::object()).at("stockpile_delta_raw");
    if(!credits.is_object())return true;
    for(const auto& n:credits)if(!n.is_string()||n.get_ref<const std::string&>().starts_with("-"))return true;
    out["refund_raw"]=credits;
    out["refund_matches_reserved"]=credits==reserved;
    if(!reserved.empty())out["refund_confirmed"]=credits==reserved;
    return true;
}
}
