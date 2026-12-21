// Native CDefensivePlatformsUpgradeDesignCommand emits one child queue
// order for each accepted target. A batch can succeed only in part. Retain
// each native ship ID/paid target, irrespective of later selection changes.
namespace platform {
using Alive=std::function<bool()>;
bool Upgrade(Ptr b,Id c,const Site& s,J& result,const Alive& live={},Ptr* paired=nullptr);
inline bool UniqueSite(Ptr b,Id c,Id id,Site& site){
    if(id==InvalidId)return false;
    bool complete{};
    auto sites=Owned(b,c,id,complete);
    if(!complete||sites.size()!=1)return false;
    site=sites.front();
    return true;
}
inline bool AddTo(J& total,const J& row){
    if(!row.is_object())return false;
    for(const auto& [key,value]:row.items()){
        auto old=std::stoll(total.value(key,"0")),cost=std::stoll(value.get<std::string>());
        if(cost<0||old<0||cost>INT64_MAX-old)return false;
        total[key]=std::to_string(old+cost);
    }
    return true;
}
inline bool Capture(Ptr b,Id c,const Site& s,J& state){
    auto queue=Queue(b,c,s.queue);
    auto attached=Roster(b,c,s.object);
    if(!queue.is_object()||!attached.is_array()||attached.empty())return false;
    J prior=J::array();
    for(const auto& row:queue.at("orders"))prior.push_back(row.at("queue_item_id"));
    state={{"starbase_id",s.id},{"queue_id",s.queue},{"prior",std::move(prior)},{"platforms",std::move(attached)}};
    return true;
}
inline bool Result(Ptr b,Id c,const J& state,const charge::Snapshot& before,J& out){
    auto id=state.value("starbase_id",InvalidId),qid=state.value("queue_id",InvalidId);
    Site s;
    if(!UniqueSite(b,c,id,s)||s.queue!=qid)return false;
    auto q=Queue(b,c,qid);
    if(!q.is_object())return false;
    J paid=J::object(),items=J::array(),prior=J::array();
    std::set<Id> seen;
    for(const auto& row:q.at("orders")){
        const auto item=row.at("queue_item_id");
        if(std::find(state.at("prior").begin(),state.at("prior").end(),item)!=state.at("prior").end()){
            prior.push_back(item);continue;
        }
        if(row.value("category","")!="platform_refit"||row.value("starbase_id",InvalidId)!=id)return false;
        const auto ship=row.value("ship_id",InvalidId),target=row.value("design_id",InvalidId);
        if(!seen.insert(ship).second||ship==InvalidId||target==InvalidId||!AddTo(paid,row.at("reserved_resources_raw")))return false;
        auto& platforms=state.at("platforms");
        auto old=std::find_if(platforms.begin(),platforms.end(),[&](const J& h){return h.at("ship_id")==ship;});
        if(old==platforms.end()||old->at("design_id")==target)return false;
        items.push_back({{"queue_item_id",item},{"ship_id",ship},{"from_design_id",old->at("design_id")},{"design_id",target}});
    }
    if(items.empty()||prior!=state.at("prior"))return false;
    const auto delta=charge::Compare(before,charge::Read(b,Pointer(b+sdk::glob::g_CurrentGameState),c),paid,true,true);
    out.update({{"queue_item_confirmed",true},{"queue_id",qid},{"starbase_id",id},{"platform_refits",items},
        {"paid_refit_count",items.size()},{"charge_raw",paid},{"stockpile_delta_raw",delta.at("stockpile_delta_raw")},
        {"charge_window","native_execute"},{"charge_confirmed",delta.at("charge_matches_quote")}});
    return true;
}
inline J Follow(Ptr b,Id c,const J& receipt,J& delivered){
    Site s;
    auto id=receipt.value("starbase_id",InvalidId);
    if(!UniqueSite(b,c,id,s)||receipt.value("queue_id",InvalidId)!=s.queue)return {};
    auto q=Queue(b,c,s.queue),attached=Roster(b,c,s.object);
    if(!q.is_object()||!attached.is_array())return {};
    if(!delivered.is_array())delivered=J::array();
    Id waiting{},installed{};
    for(const auto& item:receipt.at("platform_refits")){
        const auto queueItem=item.at("queue_item_id");
        const auto& queue=q.at("orders");
        auto current=std::find_if(queue.begin(),queue.end(),[&](const J& row){return row.at("queue_item_id")==queueItem;});
        const bool witnessed=std::find(delivered.begin(),delivered.end(),queueItem)!=delivered.end();
        if(current!=queue.end()){
            if(witnessed||!current->contains("design_id")||!current->contains("ship_id")||
               current->at("design_id")!=item.at("design_id")||current->at("ship_id")!=item.at("ship_id"))return {};
            ++waiting;continue;
        }
        if(witnessed){++installed;continue;}
        for(const auto& ship:attached)if(ship.at("ship_id")==item.at("ship_id")&&ship.at("design_id")==item.at("design_id")){
            delivered.push_back(queueItem);
            ++installed;break;
        }
    }
    const auto all=installed&&installed==receipt.at("platform_refits").size();
    return {{"waiting_refit_count",waiting},{"verified_refit_count",installed},{"starbase_id",id},
            {"unresolved_refit_count",receipt.at("platform_refits").size()-waiting-installed},
            {"platform_refit_state",waiting?"executing":all?"completed":"outcome_unknown"},
            {"physical_refit_confirmed",all},{"all_paid_platform_refits_installed",all},
            {"queue_id",s.queue},{"completion_confirmed",all}};
}
}
