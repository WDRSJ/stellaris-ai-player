// CMoveToSystemPointFleetOrder slot 14 is called by both the regular
// completion path (D81821 verifies slot 22 first) and D88AB0 cancellation.
// Bind only the original top-level system-point order. Its movement child
// and passive observations of the fleet in the target system are insufficient.
namespace ai_player::fleet_move {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using engine::Pointer;
using engine::Read;
struct Entry {
    Ptr world{},object{},order{};
    Id country{},fleet{},target{},native{},hours{},step{};
    Point point;
    std::int64_t x{},y{};
    bool observed{},arrived{},replaced{},cancelled{};
};
namespace {
constexpr Ptr Table=0x25b0d30,Finish=0xdfa290,NormalReturn=0xd8183b,CancelReturn=0xd88c1c;
std::mutex gate;
std::array<std::weak_ptr<Entry>,256> watches;
std::atomic<Ptr> active{};
using Handler=Ptr(*)(Ptr,Ptr);
Handler original{};
Ptr patch{};
bool Identical(Ptr b,Ptr order,Id native,Id system,Point point) noexcept{
    Id id{},token{},target{};
    std::int64_t x{},y{};
    return order&&Pointer(order)==b+Table&&Read(order+sdk::ent::CFleetOrder::order_id,id)&&id==native&&
        Read(order+0x18,token)&&token==0x2d0d&&Read(order+0x50,target)&&target==system&&
        Read(order+0x38,x)&&x==point.x&&Read(order+0x40,y)&&y==point.y;
}
bool Clock(Ptr world,Id& hours,Id& step) noexcept{
    Id day{},sub{};
    if(!world||!Read(world+sdk::rt::CGameState_date_hours,hours)||!Read(world+0xc4,day)||
       !Read(world+8,sub)||sub>=10||day>(UINT32_MAX-sub)/10)return false;
    step=day*10+sub;return true;
}
Ptr OnFinish(Ptr order,Ptr fleet){
    const auto b=active.load(),caller=reinterpret_cast<Ptr>(_ReturnAddress());
    if(!b||(caller!=b+NormalReturn&&caller!=b+CancelReturn)||Pointer(fleet+0x2c8)!=order||Pointer(order)!=b+Table)
        return original(order,fleet);
    Watch selected;
    try{
        std::lock_guard lock(gate);
        for(const auto& weak:watches)if(auto w=weak.lock();w&&w->object==fleet&&w->order==order&&!w->observed&&
           w->world==Pointer(b+sdk::glob::g_CurrentGameState)&&Identical(b,order,w->native,w->target,w->point)){
            if(selected){selected.reset();break;}
            selected=std::move(w);
        }
    }catch(...){selected.reset();}
    Id hours{},step{};
    if(!selected||!Clock(selected->world,hours,step)||!authority::OwnFleet(b,selected->country,selected->fleet)||
       engine::Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,selected->fleet)!=fleet)return original(order,fleet);
    const auto position=space::ReadFleetPosition(b,fleet);
    std::int64_t x{},y{};
    // DFA090 can also return true for an unreachable destination.
    // Accept only the observed same-system, local one-unit radius.
    const bool arrived=caller==b+NormalReturn&&position.readable&&!position.in_ftl&&position.system_id==selected->target&&
        Read(position.coordinate+sdk::ent::CCelestialCoordinate::x,x)&&Read(position.coordinate+sdk::ent::CCelestialCoordinate::y,y)&&
        selected->point.reached(x,y);
    const auto result=original(order,fleet);
    Id now{},after{};
    if(active.load()==b&&Pointer(b+sdk::glob::g_CurrentGameState)==selected->world&&
       Clock(selected->world,now,after)&&now==hours&&after==step){
        std::lock_guard lock(gate);
        if(!selected->observed){
            selected->hours=hours;selected->step=step;selected->arrived=arrived;
            selected->cancelled=caller==b+CancelReturn;selected->x=x;selected->y=y;selected->observed=true;
        }
    }
    return result;
}
}
bool Install(Ptr b) noexcept {
    if(!b||original)return b&&active.load()==b;
    std::int32_t rel{};
    if(Pointer(b+Table+0x70)!=b+Finish||Pointer(b+Table+0xb0)!=b+0xdfa090||
       Pointer(b+Finish)!=0xe9000005108a8d48ULL||!Read(b+Finish+8,rel)||Finish+12+rel!=0xf5c5e0||
       (Pointer(b+NormalReturn-3)&0xffffff)!=0x7050ff||(Pointer(b+CancelReturn-3)&0xffffff)!=0x7050ff)return false;
    auto target=reinterpret_cast<void*>(b+Finish);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&OnFinish),reinterpret_cast<void**>(&original))!=MH_OK||!original)return false;
    if(MH_EnableHook(target)!=MH_OK)return false;
    patch=Pointer(b+Finish);
    if((patch&255)!=0xe9){MH_DisableHook(target);return false;}
    active.store(b);return true;
}
void Disable() noexcept{
    if(auto b=active.exchange(0))MH_DisableHook(reinterpret_cast<void*>(b+Finish));
}
Watch Bind(Ptr b,Id country,Id fleet,Id target,Id native,Point point) noexcept try{
    if(!b||active.load()!=b||Pointer(b+Finish)!=patch||native==UINT32_MAX||target==UINT32_MAX||
       !authority::OwnFleet(b,country,fleet))return {};
    const auto object=engine::Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,fleet);
    const auto world=Pointer(b+sdk::glob::g_CurrentGameState);
    if(!object||!world)return {};
    const auto current=Pointer(object+0x2c8),queued=Pointer(object+0x2d8);
    Id count{};
    if(!current||!Read(object+0x2e4,count)||count>fleet_native::QueueLimit||(count&&!queued))return {};
    Ptr match{};
    for(Id i=0;i<=count;++i){
        const auto item=i?Pointer(queued+(i-1)*8):current;
        if(!Identical(b,item,native,target,point))continue;
        if(match)return {};
        match=item;
    }
    if(!match||Pointer(object+0x2c8)!=current||Pointer(object+0x2d8)!=queued)return {};
    auto next=std::make_shared<Entry>();
    next->country=country;next->fleet=fleet;next->object=object;next->world=world;
    next->order=match;next->native=native;next->target=target;
    next->point=point;
    std::lock_guard lock(gate);
    std::weak_ptr<Entry>* slot{};
    for(auto& weak:watches){
        const auto old=weak.lock();
        if(!old||old->observed){if(!slot)slot=&weak;continue;}
        if(old->world!=world){slot=&weak;continue;}
        if(old->order!=match||old->object!=object||old->native!=native)continue;
        if(old->target==target&&old->country==country&&old->fleet==fleet&&old->point==point)return old;
        old->observed=old->replaced=true;Clock(world,old->hours,old->step);slot=&weak;
    }
    if(!slot)return {};
    *slot=next;return next;
}catch(...){return {};}
nlohmann::json Describe(const Watch& w){
    std::lock_guard lock(gate);
    if(!w||!w->observed)return nullptr;
    nlohmann::json proof{{"country_id",w->country},{"fleet_id",w->fleet},{"target_system_id",w->target},
        {"native_order_id",w->native},{"move_finish_step",w->step},{"move_finish_hours",w->hours},
        {"move_finish_kind",w->arrived?"destination_reached":w->replaced?"retargeted":w->cancelled?"cancelled":"ended_away_from_target"},
        {"arrival_confirmed",w->arrived},{"completion_confirmed",w->arrived}};
    w->point.describe(proof);
    if(w->arrived)proof["arrival_position_raw"]={{"x",std::to_string(w->x)},{"y",std::to_string(w->y)},{"origin",w->target}};
    return proof;
}
bool SelectRemoval(Ptr b,Id country,Id fleet,Id native,Removal& before){
    if(!b||native==UINT32_MAX||!authority::OwnFleet(b,country,fleet))return false;
    const auto snap=space::ReadFleet(b,country,fleet);
    if(!snap.owned||!snap.controlled||!snap.readable||!snap.orders_readable||snap.order_count!=snap.orders.size()||
       !snap.order_count||snap.order_count>fleet_native::QueueLimit)return false;
    Removal selected;
    selected.world=Pointer(b+sdk::glob::g_CurrentGameState);
    selected.fleet=fleet;selected.country=country;selected.native=native;
    const auto head=Pointer(snap.fleet+0x2c8),pending=Pointer(snap.fleet+0x2d8);
    const auto start=snap.orders.front().active?1u:0u;
    Id count{};
    if(!selected.world||!head||!Read(snap.fleet+0x2e4,count)||count!=snap.order_count-start||(count&&!pending))return false;
    for(Id i=0;i<snap.order_count;++i){
        const auto& row=snap.orders[i];
        if(row.id==UINT32_MAX||std::find(selected.prior.begin(),selected.prior.end(),row.id)!=selected.prior.end())return false;
        selected.prior.push_back(row.id);selected.tokens.push_back(row.token);
        if(row.id!=native)continue;
        if(row.active!=(i<start))return false;
        const auto item=row.active?head:Pointer(pending+(i-start)*8);
        selected.token=row.token;
        if(row.task||row.automation){
            space::OrderSnapshot check;
            if(!space::ReadOrderForReceipt(b,item,row.active,check)||check.id!=native||check.token!=row.token||
               check.automation!=row.automation||check.task!=row.task||check.task_target!=row.task_target||
               check.task_context!=row.task_context||check.snare_design!=row.snare_design||
               (row.task&&row.task_target==UINT32_MAX)||(row.automation&~fleet_automation::All))return false;
            selected.index=i;selected.active=row.active;selected.automation=row.automation;
            selected.task=row.task;selected.taskTarget=row.task_target;
            selected.taskContext=row.task_context;selected.snareDesign=row.snare_design;
            continue;
        }
        if(!row.move||row.target_system_id==UINT32_MAX)return false;
        Id ref{},target{};
        if(!item||Pointer(item)!=b+Table||!Read(item+sdk::ent::CFleetOrder::order_id,ref)||ref!=native||
           !Read(item+0x50,target)||target!=row.target_system_id||!Read(item+0x38,selected.x)||!Read(item+0x40,selected.y))return false;
        selected.index=i;selected.target=target;selected.active=row.active;
    }
    if(selected.index==UINT32_MAX)return false;
    if(before.world&&(before.world!=selected.world||before.country!=country||before.fleet!=fleet||before.native!=native||
       before.token!=selected.token||before.taskTarget!=selected.taskTarget||before.automation!=selected.automation||
       before.taskContext!=selected.taskContext||before.snareDesign!=selected.snareDesign||
       before.target!=selected.target||before.x!=selected.x||before.y!=selected.y))return false;
    if(!selected.task&&!selected.automation)selected.watch=Bind(b,country,fleet,selected.target,native,{selected.x,selected.y});
    if(before.watch&&before.watch!=selected.watch)return false;
    before=std::move(selected);
    return true;
}
bool ConfirmRemoval(Ptr b,const Removal& before,nlohmann::json& result){
    if(!before.world||before.world!=Pointer(b+sdk::glob::g_CurrentGameState)||before.index>=before.prior.size()||
       before.prior.size()!=before.tokens.size()||!authority::OwnFleet(b,before.country,before.fleet))return false;
    const auto after=space::ReadFleet(b,before.country,before.fleet);
    if(!after.owned||!after.controlled||!after.readable||!after.orders_readable||
       after.order_count!=after.orders.size()||after.orders.size()+1!=before.prior.size())return false;
    std::vector<Id> remaining;
    for(Id i=0;i<after.order_count;++i){
        const auto& row=after.orders[i];
        const auto original=i+(i>=before.index);
        if(row.id!=before.prior[original]||row.token!=before.tokens[original]||row.id==before.native)return false;
        remaining.push_back(row.id);
    }
    // A queued order is deleted through slot 10 (D88DB2), without the
    // slot-14 finish of an active move. Only an exact post-Execute partition
    // can settle that original pending watch.
    if(const auto& watch=before.watch){
        std::lock_guard lock(gate);
        if(watch->observed&&!watch->cancelled)return false;
        if(!watch->observed){
            if(!Clock(before.world,watch->hours,watch->step))return false;
            watch->observed=true;watch->cancelled=true;
        }
    }
    result.update({{"action","cancel"},{"fleet_id",before.fleet},{"country_id",before.country},
        {"native_order_id",before.native},{"cancelled_native_order_id",before.native},
        {"order_token",before.token},{"queue_index",before.index},{"cancelled_active_order",before.active},
        {"preceding_order_ids",before.prior},{"native_order_ids",remaining},{"other_orders_preserved",true},
        {"cancellation_confirmed",true},{"completed",true},{"completion_confirmed",true},{"readback_confirmed",true}});
    if(before.automation)result.update({{"cancelled_task","auto_survey"},{"automation_options",fleet_automation::Options(before.automation)}});
    else if(before.task){
        result.update({{"cancelled_task",before.task},{"effective_target_id",before.taskTarget}});
        if(before.token==0x43ec)result["storm_id"]=before.taskContext;
        if(before.token==0x42f2)result.update({{"system_id",before.taskContext},{"snare_design_id",before.snareDesign}});
    }
    else result.update({{"target_system_id",before.target},
        {"position_raw",{{"x",std::to_string(before.x)},{"y",std::to_string(before.y)},{"origin",before.target}}}});
    return true;
}
}
