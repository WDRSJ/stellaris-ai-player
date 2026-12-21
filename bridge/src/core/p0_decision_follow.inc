// BuildableDecision slot 4 (BD09C0) unconditionally runs this decision's
// script at BD0E1A. Removal from the queue alone never proves execution.
namespace decisions {
struct Order {
    Ptr state{},who{},action{},definition{};
    Id country{},colony{},carrier{},type{},queue{},item{};
    bool applied{},cancelled{};
    std::string key,operation,player,cancelOperation;
    std::int64_t last{-1};
    J debit=nullptr,settlement=nullptr;
};
std::mutex mutex;
std::map<Id,Order> orders;
using Finish=void(*)(Ptr);
Finish finish{};
bool same(const Order& v,Ptr action){
    return action&&v.action==action&&v.state==world()&&actor(v.country)==v.who&&
        Pointer(action)==base+0x2584930&&Pointer(action+8)==v.definition&&
        get(action+0x10)==v.carrier&&(get(action+0x14)&255)==v.type;
}
void onFinish(Ptr action){
    Id item=InvalidId;
    {
        std::lock_guard lock(mutex);
        for(auto& [id,v]:orders)if(!v.applied&&!v.cancelled&&same(v,action)){
            auto x=Resolve(base,sdk::db::CConstructionQueueItem,8,id);
            if(x&&Pointer(x+CConstructionQueueItem::back)==action&&get(x+CConstructionQueueItem::paying_country)==v.country&&
               get(x+CConstructionQueueItem::queue)==v.queue)item=id;
            break;
        }
    }
    finish(action);
    if(item!=InvalidId){
        std::lock_guard lock(mutex);
        auto it=orders.find(item);
        if(it!=orders.end()&&it->second.action==action&&it->second.state==world())it->second.applied=true;
    }
}
bool install(){
    static std::once_flag once;
    static bool ok{};
    std::call_once(once,[]{
        if(Pointer(base+0x2584930+0x20)!=base+0xbd09c0||Pointer(base+0xbd09c0)!=0x74894810245c8948ULL||
            Pointer(base+0xbd0e09)!=0x48000008d08d8d49ULL||Pointer(base+0xbd0e1a)!=0x904d8d48905050ffULL)return;
        auto at=reinterpret_cast<void*>(base+0xbd09c0);
        if(MH_CreateHook(at,reinterpret_cast<void*>(onFinish),reinterpret_cast<void**>(&finish))!=MH_OK)return;
        if(MH_EnableHook(at)==MH_OK)ok=true;
        else MH_RemoveHook(at);
    });
    return ok;
}
void watch(const Planet& p,Id id,Ptr action,std::string_view key){
    std::lock_guard lock(mutex);
    orders[id]={world(),p.country,action,Pointer(action+8),p.country_id,p.colony_id,
        p.carrier_id,p.carrier_type,p.queue_id,id,false,false,std::string(key)};
}
void control(Id c,std::string_view player,std::string_view op,const J& request,J& data){
    auto action=request.value("action","");
    auto accepted=action=="enact_decision"&&yes(data,"queue_append_confirmed");
    if(!accepted&&(action!="cancel_queue"||!yes(data,"readback_confirmed")||!yes(data,"execution_verified")||
        !yes(data,"cancellation_confirmed")||!yes(data,"full_queue_transition_verified")||data.contains("original_operation_id")))return;
    auto id=num(accepted?data:request,"queue_item_id");
    std::lock_guard lock(mutex);
    auto it=orders.find(id);
    if(it==orders.end())return;
    auto& v=it->second;
    if(v.country!=c||v.who!=actor(c)||v.state!=world()||v.queue!=num(data,"queue_id")||
       v.item!=num(data,"queue_item_id")||op.empty())return;
    if(accepted&&num(data,"colony_id")==v.colony&&num(data,"queue_id")==v.queue&&request.value("decision_key","")==v.key){
        v.operation=op;v.player=player;
        if(yes(data,"charge_confirmed")&&data.contains("charge_raw")&&data.at("charge_raw").is_object())v.debit=data.at("charge_raw");
    }else if(!accepted&&!v.applied&&!v.cancelled&&!v.operation.empty()&&!v.player.empty()){
        v.cancelled=true;v.cancelOperation=op;
        v.settlement={{"cancel_operation_id",v.cancelOperation},{"cancelled_by_operation_id",v.cancelOperation},
            {"original_operation_id",v.operation},{"cancellation_scope","one_queue_item"},{"refund_matches_debit",nullptr}};
        for(auto field:{"refund_raw","refund_matches_reserved","refund_confirmed","reserved_resources_raw"})
            if(data.contains(field))v.settlement[field]=data.at(field);
        if(!v.debit.empty()&&data.contains("refund_raw")&&data.at("refund_raw").is_object())
            v.settlement["refund_matches_debit"]=data.at("refund_raw")==v.debit;
        data.update(v.settlement);
    }
}
J read(Order& v,bool changed){
    J e={{"queue_id",v.queue},{"queue_item_id",v.item},{"colony_id",v.colony},{"decision_key",v.key},{"country_id",v.country},
         {"carrier_id",v.carrier},{"carrier_type",v.type}};
    if(v.cancelled){
        e.update({{"event","planet_decision_cancelled"},{"cancellation_confirmed",true},{"cancel_operation_id",v.cancelOperation}});
        if(v.settlement.is_object())e.update(v.settlement);
    }else if(v.applied){
        e.update({{"event","planet_decision_completed"},{"completion_confirmed",true},{"decision_effect_returned",true},
            {"completion_basis","native_decision_effect_returned"}});
    }else{
        auto item=Resolve(base,sdk::db::CConstructionQueueItem,8,v.item);
        if(!item||!same(v,Pointer(item+CConstructionQueueItem::back))||get(item+CConstructionQueueItem::queue)!=v.queue||
           get(item+CConstructionQueueItem::paying_country)!=v.country){
            e.update({{"event","planet_decision_unconfirmed"},{"reason","decision_left_queue_without_effect_witness"}});
        }else{
            std::int64_t work{},needed{};
            if(!Read(item+CConstructionQueueItem::progress,work)||!Read(item+CConstructionQueueItem::progress_needed,needed)||
               (changed&&work==v.last))return nullptr;
            v.last=work;
            e.update({{"event","planet_decision_progress"},{"last_progress_raw",std::to_string(work)},{"progress_needed_raw",std::to_string(needed)}});
        }
    }
    return e;
}
void events(Id c,std::string_view player,std::string_view date,J& events){
    std::lock_guard lock(mutex);
    for(auto it=orders.begin();it!=orders.end();){
        auto& v=it->second;
        if(v.country!=c||v.operation.empty()||v.player.empty()||player.empty()||v.state!=world()||actor(c)!=v.who){++it;continue;}
        auto e=read(v,true);
        if(e.empty()){++it;continue;}
        e.update({{"operation_id",v.operation},{"game_date",date},{"original_player_id",v.player}});
        bool terminal=e.at("event")!="planet_decision_progress";
        events.push_back(std::move(e));
        if(terminal)it=orders.erase(it);else ++it;
    }
}
J paired(const Record& r){
    std::lock_guard lock(mutex);
    auto it=orders.find(num(r.effect,"queue_item_id"));
    if(it==orders.end())return nullptr;
    auto& v=it->second;
    if(v.state!=world()||v.country!=r.country||v.who!=actor(r.country)||v.queue!=num(r.effect,"queue_id")||
       v.carrier!=num(r.effect,"carrier_id")||v.type!=num(r.effect,"carrier_type")||
       v.colony!=num(r.args,"colony_id")||v.key!=r.args.value("decision_key",""))return nullptr;
    return read(v,false);
}
// A paired history slot no longer has a way to exchange late evidence
// after eviction. Release only its own unbound decision ticket. SP tickets
// keep their original operation until the event consumer settles them.
void discard(const Record& r){
    if(r.kind!=EnactDecision||!yes(r.effect,"queue_append_confirmed"))return;
    std::lock_guard lock(mutex);
    auto it=orders.find(num(r.effect,"queue_item_id"));
    if(it==orders.end())return;
    const auto& v=it->second;
    if(v.operation.empty()&&v.player.empty()&&v.country==r.country&&v.queue==num(r.effect,"queue_id")&&
       v.colony==num(r.args,"colony_id")&&v.key==r.args.value("decision_key",""))orders.erase(it);
}
}
