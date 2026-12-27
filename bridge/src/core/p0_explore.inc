// Discovery commands are native, per-fleet orders. The country automation
// default is never changed. All writes below target fresh, unposted objects.
namespace explore {
namespace anomaly=cmd::research_anomaly_order;
namespace all=cmd::research_anomalies;
namespace queued=cmd::queue_fleet_order_command;
static_assert(anomaly::fleet==all::fleet&&anomaly::planet==all::system&&anomaly::queue==all::queue);
bool research(Kind k){return k==Anomaly||k==SystemAnomaly;}
constexpr Id survey=0x4681;
constexpr Ptr surveyTable=0x25C88A8,anomalyTable=0x25C6D58;
constexpr Ptr finishRva=0xE05620;
using Finish=void(*)(Ptr,Ptr);
Finish originalFinish{};
Ptr watchImage{},installedBytes{};
struct Trace {
    Ptr session{};
    Id country{InvalidId},fleetId{InvalidId},ship{InvalidId},planet{InvalidId},order{InvalidId};
    Id finishedHours{InvalidId};
    unsigned absent{};
    J proof;
    std::map<Id,std::string> candidates;
    std::vector<std::shared_ptr<Trace>> orders;
};
std::mutex watchLock;
std::vector<std::weak_ptr<Trace>> watched;
struct Single {
    std::uint64_t scope{};
    std::string operation;
    std::shared_ptr<Trace> trace;
    J last;
};
std::deque<Single> singles;
bool watching(){
    return base&&base==watchImage&&installedBytes&&Pointer(base+finishRva)==installedBytes&&
        Pointer(base+anomalyTable+0x70)==base+finishRva;
}
bool ready(bool targeted,bool system=false){
    // 13A61FF validates the UI's CQueueFleetOrderCommand. DF7267 calls the
    // 4681 constructor. E104DA shifts settings by one to write settings_survey.
    // B58C87 stores the target planet at +28. +30 is cleared, not the target.
    // B67860 returns the game's filtered candidate list. Both forms queue
    // the same 2D19 planet orders but their command payloads are distinct.
    if(system)return targeted&&localProfile(SystemAnomaly)&&watching()&&
        Pointer(base+all::kVtableRva)==base+0x1caf90&&
        Pointer(base+all::kFactoryRva)==0x000030b928ec8348ULL&&
        Pointer(base+0xb6e549)==0x48d2330167e852e8ULL&&
        Pointer(base+0xb67691)==0x8d48207502287d83ULL&&
        Pointer(base+0xb676bf)==0x3345900000019ce8ULL&&
        Pointer(base+0xb677eb)==0xc700002d191840c7ULL&&
        Pointer(base+0xb67800)==0x4c3078894c284889ULL&&
        Pointer(base+0xb67815)==0xc7ff4800221906e8ULL&&
        Pointer(base+0xb67bd0)==0x74894808245c8948ULL&&
        Pointer(base+0xb67e74)==0x7d8390fffff9e7e8ULL;
    if(targeted)return localProfile(Anomaly)&&watching()&&
        Pointer(base+0xb58aeb)==0x8b48217502287e83ULL&&
        Pointer(base+0xb58b54)==0x24748b4800287e83ULL&&
        Pointer(base+0xb58c75)==0xc700002d191840c7ULL&&
        Pointer(base+anomaly::kVtableRva)==base+0x1caf90&&
        Pointer(base+anomaly::kFactoryRva)==0x000030b928ec8348ULL&&
        Pointer(base+0xb6db89)==0x48d2330167f212e8ULL&&
        Pointer(base+0xb58df0)==0x74894808245c8948ULL&&
        Pointer(base+0xb58c4b)==0x4801a6e106058d4cULL&&
        Pointer(base+0xb58c87)==0x00894cc933284889ULL&&
        Pointer(base+0xb58c9b)==0x7c8b4800230480e8ULL&&
        Pointer(base+0xb58f14)==0x0fc084002ac1d7e8ULL;
    return localProfile(Service)&&
        Pointer(base+0x13A61FF)==0x74c084ff7b8f7ce8ULL&&
        Pointer(base+0xDF6B60)==0x83485718245c8948ULL&&
        Pointer(base+0xDF7267)==0x81d18b00018fd4e9ULL&&
        Pointer(base+0xE10288)==0xc7000046811841c7ULL&&
        Pointer(base+0xE104DA)==0x40efd040707db60fULL&&
        Pointer(base+0xE104E5)==0xcb8b480000307abaULL&&
        Pointer(base+surveyTable+16)==base+0xE102C0&&
        Pointer(base+queued::kVtableRva)==base+0xb5efe0&&
        Pointer(base+0xb5f180)==0x74894808245c8948ULL&&
        Pointer(base+0xb5f16d)==0x5c8b4800229faee8ULL;
}
std::uint16_t automatic(Ptr order){
    std::uint16_t settings{};
    return order&&Pointer(order)==base+surveyTable&&get(order+0x18)==survey&&
        Read(order+CAutomateFleetOrder::settings_survey,settings)&&!(settings&~fleet_automation::All)&&
        get(order+0x3c)==0&&get(order+0x54)==0&&get(order+0x6c)==0?settings:0;
}
std::optional<std::string> known(Id c,Id planet){
    const Ptr a=actor(c);
    if(!authority::Actor(base,c,a)||planet==InvalidId)return {};
    design_pair::Span ids;
    auto field=a+CCountry::events+CCountryEventManager::anomalies+8;
    if(!ids.open(field))return {};
    unsigned matches{};
    for(Id i=0;i<ids.size;++i){
        Id ref{};
        if(!Read(ids.data+i*4,ref))return {};
        matches+=ref==planet;
    }
    if(!ids.stable(field)||matches>1)return {};
    if(!matches)return std::string();
    auto obj=Resolve(base,sdk::db::CPlanet,sdk::rt::CPlanet_id,planet);
    if(!obj)return {};
    auto type=engine::DefinitionKey(Pointer(obj+CPlanet::anomaly));
    if(type.empty()||type.size()>256)return {};
    return type;
}
std::map<Id,std::string> knownSystem(Id c,Id system){
    std::map<Id,std::string> choices;
    const Ptr a=actor(c);
    if(!authority::Actor(base,c,a)||system==InvalidId||!space::RouteSystem(base,c,system,nullptr))return {};
    const auto field=a+CCountry::events+CCountryEventManager::anomalies+8;
    design_pair::Span ids;
    if(!ids.open(field))return {};
    for(Id i=0;i<ids.size;++i){
        Id id{};
        if(!Read(ids.data+i*4,id)||id==InvalidId)return {};
        if(action_orders::PlanetSystem(base,id)!=system)continue;
        const auto obj=Resolve(base,sdk::db::CPlanet,sdk::rt::CPlanet_id,id);
        if(!obj)return {};
        const auto key=engine::DefinitionKey(Pointer(obj+CPlanet::anomaly));
        if(key.empty()||key.size()>256||!choices.emplace(id,key).second)return {};
    }
    if(!ids.stable(field))return {};
    return choices;
}

// E05620 is CResearchAnomalyFleetOrder::OnFinish. The event returns at
// E057CD, then E05820 clears the exact planet's anomaly with the engine's
// null definition. A disappeared order or a missing journal row proves neither.
void onFinish(Ptr order,Ptr nativeFleet) noexcept {
    std::shared_ptr<Trace> trace;
    Ptr planet{};
    Id hours{InvalidId};
    try{
        const auto image=watchImage;
        if(image&&base==image&&Pointer(nativeFleet+0x2c8)==order&&
           Pointer(order)==image+anomalyTable&&get(order+0x18)==anomaly::kToken){
            const auto f=get(nativeFleet+sdk::rt::CFleet_id),n=get(order+CFleetOrder::order_id);
            const auto p=get(order+0x28);
            {
                std::lock_guard lock(watchLock);
                for(const auto& weak:watched)if(auto t=weak.lock();t&&t->session==world()&&
                    t->fleetId==f&&t->order==n&&t->planet==p&&t->finishedHours==InvalidId){
                    if(trace){trace.reset();break;}
                    trace=std::move(t);
                }
            }
            if(trace&&nativeFleet==fleet(f)&&get(nativeFleet+0x32c)==1&&
               get(Pointer(nativeFleet+0x320))==trace->ship&&authority::OwnFleet(image,trace->country,f)&&
               known(trace->country,p)==trace->proof.value("anomaly_key","")&&
               Read(trace->session+sdk::rt::CGameState_date_hours,hours))
                planet=Resolve(image,sdk::db::CPlanet,sdk::rt::CPlanet_id,p);
        }
    }catch(...){planet=0;}
    originalFinish(order,nativeFleet);
    try{
        const auto cleared=Pointer(watchImage+0x33586C0);
        if(!planet||!trace||!cleared||world()!=trace->session||
           Resolve(watchImage,sdk::db::CPlanet,sdk::rt::CPlanet_id,trace->planet)!=planet||
           Pointer(planet+CPlanet::anomaly)!=cleared)return;
        std::lock_guard lock(watchLock);
        trace->finishedHours=hours;
    }catch(...){}
}
bool install(Ptr image) noexcept {
    if(watchImage)return watchImage==image&&installedBytes&&Pointer(image+finishRva)==installedBytes;
    if(!image||Pointer(image+anomalyTable+0x70)!=image+finishRva||
       Pointer(image+finishRva)!=0x83485620246c8948ULL||
       Pointer(image+0xe057c8)!=0x158b48ffb1f0f3e8ULL||
       Pointer(image+0xe05819)!=0xe802552ea0158b48ULL||
       Pointer(image+0xe05820)!=0x158b480013083be8ULL)return false;
    auto at=reinterpret_cast<void*>(image+finishRva);
    if(MH_CreateHook(at,reinterpret_cast<void*>(&onFinish),reinterpret_cast<void**>(&originalFinish))!=MH_OK)return false;
    watchImage=image;
    if(MH_EnableHook(at)!=MH_OK){watchImage=0;MH_RemoveHook(at);return false;}
    installedBytes=Pointer(image+finishRva);
    return installedBytes!=0;
}
bool science(Id c,Id id,bool queued=false){
    auto v=space::ReadFleet(base,c,id);
    return v.readable&&v.owned&&v.controlled&&v.science&&v.leader_readable&&v.has_leader&&
        v.scientist&&v.ship_id!=InvalidId&&!v.evading&&v.orders_readable&&
        (queued||(!v.in_ftl&&v.idle&&!v.order_count))&&authority::OwnFleet(base,c,id);
}
bool automatable(Id c,Id id,std::uint16_t settings,bool queued){
    if(!settings)return false;
    const auto v=space::ReadFleet(base,c,id);
    if(!v.readable||!v.owned||!v.controlled||v.ship_id==InvalidId||v.evading||!v.orders_readable||
       (!queued&&(v.in_ftl||!v.idle||v.order_count))||!authority::OwnFleet(base,c,id))return false;
    if(fleet_defaults::Operation::Profile(base)){
        const auto group=fleet_defaults::GroupOf(base,v.fleet);
        if(group< -2||group>255)return false;
        const auto available=fleet_defaults::Builtins(base,v.country,v.fleet,group)|
            (v.scripted_survey?fleet_automation::Survey:0);
        if(settings&~available)return false;
        if(group!=3&&!(settings&~fleet_automation::Construction))return true;
        return v.science&&v.leader_readable&&v.has_leader&&v.scientist;
    }
    if(v.constructor&&!(settings&~fleet_automation::Construction))return true;
    return !(settings&~fleet_automation::Science)&&v.science&&v.leader_readable&&v.has_leader&&v.scientist;
}
bool decode(Ptr command,Record& r){
    const bool targeted=research(r.kind);
    auto f=get(command+(targeted?anomaly::fleet:queued::fleet));
    if(!authority::OwnFleet(base,r.country,f))return false;
    r.method="order_survey";
    r.args={{"fleet_id",f},{"commit",true},{"action",targeted?"research_anomaly":"auto_survey"}};
    if(targeted){
        auto p=get(command+anomaly::planet);
        const auto mode=get(command+anomaly::queue);
        if(p==InvalidId||(mode!=1&&mode!=2))return false;
        r.args[r.kind==SystemAnomaly?"target_system_id":"planet_id"]=p;
        r.args[mode==1?"append_queue":"replace_current"]=true;
        return true;
    }
    const auto mode=get(command+queued::queue);
    const auto settings=automatic(Pointer(command+0x30));
    if(get(command+queued::country)!=r.country||(mode!=1&&mode!=2)||!settings)return false;
    if(settings!=fleet_automation::Survey)r.args["automation_options"]=fleet_automation::Options(settings);
    r.args[mode==1?"append_queue":"replace_current"]=true;
    return true;
}
bool make(Id c,Id f,Id p,bool targeted,Ptr& command,Id mode=1,bool system=false,
          std::uint16_t settings=fleet_automation::Survey) noexcept {
    __try{
        auto vt=base+(system?all::kVtableRva:targeted?anomaly::kVtableRva:queued::kVtableRva);
        auto factory=base+(system?all::kFactoryRva:targeted?anomaly::kFactoryRva:queued::kFactoryRva);
        command=reinterpret_cast<Ptr(*)()>(factory)();
        if(!command||Pointer(command)!=vt)return false;
        auto args=reinterpret_cast<Id*>(command+0x20);
        if(targeted){
            if(args[0]!=InvalidId||args[1]!=InvalidId||args[2]!=(system?3u:2u))return false;
            args[0]=f;args[1]=p;args[2]=mode;
        }else{
            const Ptr empty=Pointer(base+0x3358200);
            if(!empty||args[0]!=2||args[1]!=InvalidId||args[2]!=InvalidId||Pointer(command+0x30)!=empty)return false;
            auto order=reinterpret_cast<Ptr(*)(Id)>(base+0xDF6B60)(survey);
            if(!order||order==empty)return false;
            *reinterpret_cast<Ptr*>(command+0x30)=order;
            if(Pointer(order)!=base+surveyTable||Pointer(order+8)!=empty||get(order+0x18)!=survey)return false;
            auto opts=reinterpret_cast<std::uint16_t*>(order+CAutomateFleetOrder::settings_survey);
            if(*opts)return false;
            // UI 13A60AB copies the selected word to a fresh 4681 order.
            // B5F0EA handles replace mode before B5F16D enqueues it.
            *opts=settings;
            if(!settings||automatic(order)!=settings)return false;
            args[0]=mode;args[1]=c;args[2]=f;
        }
        return reinterpret_cast<bool(*)(Ptr,void*)>(Pointer(vt+64))(command,nullptr);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool prepare(Id c,J& args,bool targeted,Ptr& command){
    const bool system=args.contains("target_system_id");
    const auto f=num(args,"fleet_id"),p=num(args,system?"target_system_id":"planet_id");
    const bool append=yes(args,"append_queue"),replace=yes(args,"replace_current");
    if((append&&replace)||(!targeted&&(system||args.contains("planet_id")))||
       (targeted&&(system==args.contains("planet_id")||args.contains("automation_options")))||
       !ready(targeted,system))return false;
    const auto settings=fleet_automation::Mask(args);
    auto eligible=[&]{return targeted?science(c,f,append||replace):automatable(c,f,settings,append||replace);};
    if(!eligible())return false;
    if(targeted){
        if(system?knownSystem(c,p).empty():known(c,p).value_or("").empty())return false;
    }else{
        if(settings==fleet_automation::Survey)args.erase("automation_options");
        else args["automation_options"]=fleet_automation::Options(settings);
    }
    args.erase("append_queue");args.erase("replace_current");
    args[replace?"replace_current":"append_queue"]=true;
    return make(c,f,p,targeted,command,replace?2:1,system,settings)&&eligible();
}
bool is(const Record& r){return research(r.kind)||(r.kind==Service&&r.method=="order_survey");}
bool capture(Record& r,Id& next,std::string& type){
    const auto id=num(r.args,"fleet_id");
    const bool targeted=research(r.kind);
    if(!ready(targeted,r.kind==SystemAnomaly)||!(targeted?science(r.country,id,true):
        automatable(r.country,id,fleet_automation::Mask(r.args),true)))return false;
    const auto v=space::ReadFleet(base,r.country,id);
    if(!v.orders_readable||!v.fleet||v.ship_id==InvalidId||!Read(v.fleet+CFleet::order_id,next))return false;
    if(next==InvalidId)next=0;
    r.previousOrders=J::array();
    const auto p=num(r.args,"planet_id");
    if(r.kind==Anomaly)type=known(r.country,p).value_or("");
    if((r.kind==Anomaly&&type.empty())||yes(r.args,"replace_current")==yes(r.args,"append_queue")||
       (yes(r.args,"append_queue")&&v.order_count>=100))return false;
    for(const auto& o:v.orders){
        if(o.id==InvalidId||o.id==next||
           std::find(r.previousOrders.begin(),r.previousOrders.end(),o.id)!=r.previousOrders.end())return false;
        r.previousOrders.push_back(o.id);
    }
    if(!targeted)return true;
    r.discovery=std::make_shared<Trace>(Trace{world(),r.country,id,v.ship_id,p});
    if(r.kind==SystemAnomaly){
        r.discovery->candidates=knownSystem(r.country,num(r.args,"target_system_id"));
        if(r.discovery->candidates.empty())return false;
    }
    return true;
}
bool result(Record& r,Id first,const std::string& type){
    const auto idFleet=num(r.args,"fleet_id");
    const auto v=space::ReadFleet(base,r.country,idFleet);
    if(!v.owned||!v.controlled||!v.orders_readable||!r.previousOrders.is_array())return false;
    auto f=fleet(idFleet),empty=Pointer(base+0x3358200),active=Pointer(f+0x2c8);
    auto pending=Pointer(f+0x2d8);
    auto count=get(f+0x2e4);
    const bool running=active!=empty;
    const bool replace=yes(r.args,"replace_current");
    const Id prefix=replace?0:static_cast<Id>(r.previousOrders.size());
    if(!f||!empty||!active||count>100||(count&&!pending)||count+running<=prefix||count+running!=v.order_count)return false;
    J ids=J::array(),targets=J::array();
    std::set<Id> selected;
    for(Id i=0;i<count+running;++i){
        Ptr order=running&&!i?active:Pointer(pending+8*(i-running));
        auto id=get(order+CFleetOrder::order_id);
        if(!order||id==InvalidId||v.orders[i].id!=id)return false;
        if(i<prefix){
            if(r.previousOrders[i]!=id)return false;
            continue;
        }
        if((i==prefix&&id!=first)||std::find(ids.begin(),ids.end(),id)!=ids.end()||
           std::find(r.previousOrders.begin(),r.previousOrders.end(),id)!=r.previousOrders.end())return false;
        ids.push_back(id);
        if(r.kind==SystemAnomaly){
            auto& trace=r.discovery;
            const auto& row=v.orders[i];
            if(!trace||trace->ship!=v.ship_id)return false;
            if(!row.research_anomaly){
                if(!row.jump&&!row.move)return false;
                continue;
            }
            const auto planet=row.target_planet_id;
            const auto key=trace->candidates.find(planet);
            if(key==trace->candidates.end()||row.target_system_id!=num(r.args,"target_system_id")||
               !selected.insert(planet).second||Pointer(order)!=base+anomalyTable||get(order+0x28)!=planet||
               known(r.country,planet)!=key->second)return false;
            auto work=std::make_shared<Trace>(Trace{trace->session,r.country,idFleet,v.ship_id,planet,id});
            work->proof={{"anomaly_key",key->second}};
            targets.push_back(J::array({id,planet}));
            trace->orders.push_back(std::move(work));
            continue;
        }
        if(i+1!=count+running){
            space::OrderSnapshot transit;
            if(r.kind!=Anomaly||!space::ReadOrderForReceipt(base,order,running&&!i,transit)||
               (!transit.jump&&!transit.move))return false;
            continue;
        }
        if(r.kind==Anomaly){
            auto target=num(r.args,"planet_id");
            if(!r.discovery||r.discovery->ship!=v.ship_id||type.empty()||
               Pointer(order)!=base+anomalyTable||get(order+0x18)!=anomaly::kToken||
               get(order+0x28)!=target||known(r.country,target)!=type)return false;
            r.effect.update({{"anomaly_key",type},{"planet_id",target},{"ship_id",v.ship_id}});
        }else{
            const auto settings=automatic(order);
            if(!settings||settings!=fleet_automation::Mask(r.args))return false;
        }
        J receipt={{"native_order_id",id},{"native_order_ids",ids},{"order_token",get(order+0x18)},
            {"fleet_id",idFleet},{"country_id",r.country},{"action",r.args.at("action")},
            {"preceding_order_ids",r.previousOrders},{"queue_mode",replace?"replace":"append"},
            {"queue_prefix_preserved",!replace},{"prior_orders_replaced",replace&&!r.previousOrders.empty()},
            {"native_order_active",running&&!i},{"native_order_present",true},{"automation_enabled",r.kind==Service}};
        if(r.kind==Anomaly){
            receipt.update({{"planet_id",num(r.args,"planet_id")},{"ship_id",v.ship_id},{"anomaly_key",type}});
            receipt["anomaly_scope"]="planet";
            r.discovery->order=id;
            r.discovery->proof=receipt;
            std::lock_guard lock(watchLock);
            std::erase_if(watched,[](const auto& item){return item.expired();});
            watched.emplace_back(r.discovery);
        }
        r.effect.update(receipt);
        if(r.kind==Service){
            r.effect["automation_options"]=fleet_automation::Options(fleet_automation::Mask(r.args));
            r.effect["completed"]=true; // Dispatch only. Future automated work is not complete.
        }
        return true;
    }
    if(r.kind!=SystemAnomaly||targets.empty()||!r.discovery||
       !v.orders.back().research_anomaly||r.discovery->orders.size()!=targets.size())return false;
    auto& trace=*r.discovery;
    auto skipped=J::array();
    for(const auto& [planet,key]:trace.candidates)
        if(!selected.contains(planet)&&skipped.size()<100)skipped.push_back(planet);
    trace.order=trace.orders.front()->order;
    const auto omitted=trace.candidates.size()-targets.size();
    trace.proof={{"anomaly_scope","system"},{"country_id",r.country},{"fleet_id",idFleet},{"ship_id",v.ship_id},
        {"action","research_anomaly"},{"target_system_id",num(r.args,"target_system_id")},
        {"native_order_id",trace.order},{"native_order_ids",std::move(ids)},{"order_token",anomaly::kToken},
        {"preceding_order_ids",r.previousOrders},{"queue_mode",replace?"replace":"append"},
        {"queue_prefix_preserved",!replace},{"prior_orders_replaced",replace&&!r.previousOrders.empty()},
        {"native_order_present",true},{"native_order_active",v.orders.front().id==trace.order&&v.orders.front().active},
        {"automation_enabled",false},{"known_anomaly_count",trace.candidates.size()},
        {"anomaly_ordered_count",targets.size()},{"unqueued_anomaly_count",omitted},
        {"unqueued_anomalies_truncated",omitted>skipped.size()},{"unqueued_anomaly_planet_ids",std::move(skipped)},
        {"anomaly_orders",std::move(targets)}};
    trace.candidates.clear();
    r.effect.update(trace.proof);
    std::lock_guard lock(watchLock);
    std::erase_if(watched,[](const auto& item){return item.expired();});
    for(auto& work:trace.orders)watched.emplace_back(work);
    return true;
}
J observeSystem(Trace& trace){
    auto out=trace.proof;
    J returned=J::array();
    std::set<Id> finished;
    Id latest{};
    {
        std::lock_guard lock(watchLock);
        for(const auto& item:trace.orders)if(item->finishedHours!=InvalidId){
            finished.insert(item->order);
            latest=std::max(latest,item->finishedHours);
            returned.push_back(J::array({item->order,item->planet,item->finishedHours}));
        }
    }
    out["anomaly_finishes"]=std::move(returned);
    out["anomaly_finished_count"]=finished.size();
    const bool dispatched=finished.size()==trace.orders.size();
    const bool complete=dispatched&&num(out,"unqueued_anomaly_count")==0;
    out.update({{"completion_confirmed",complete},{"anomaly_finish_returned",dispatched},{"anomaly_cleared",dispatched}});
    if(dispatched){
        out.erase("native_order_active");out.erase("native_order_present");
        out["anomaly_finish_hours"]=latest;
        out["anomaly_state"]=complete?"completed":"effect_observed";
        if(complete)out["completion_basis"]="native_anomaly_finish_and_definition_cleared";
        else out["reason"]="some_known_anomalies_not_queued_by_native_command";
        return out;
    }
    const auto v=space::ReadFleet(base,trace.country,trace.fleetId);
    if(!v.readable||!v.controlled||!v.owned||!v.orders_readable||v.ship_id!=trace.ship)return nullptr;
    Id count{};
    for(const auto& item:trace.orders)if(!finished.contains(item->order)){
        for(const auto& row:v.orders)if(row.id==item->order){
            if(!row.research_anomaly||row.target_planet_id!=item->planet)return nullptr;
            ++count;
            if(row.active){
                out["active_anomaly_planet_id"]=item->planet;
                if(row.progress)out["last_progress_raw"]=*row.progress;
            }
        }
    }
    trace.absent=count?0:trace.absent+1;
    out.update({{"anomaly_orders_present",count},{"native_order_present",count>0},
        {"native_order_active",out.contains("active_anomaly_planet_id")},
        {"anomaly_state",count?"executing":trace.absent<2?"outcome_unknown":finished.empty()?"interrupted":"effect_observed"}});
    return out;
}
J observe(const std::shared_ptr<Trace>& trace){
    if(!trace||trace->session!=world()||!trace->proof.is_object())return nullptr;
    if(!trace->orders.empty())return observeSystem(*trace);
    auto out=trace->proof;
    Id hours{};
    {std::lock_guard lock(watchLock);hours=trace->finishedHours;}
    if(hours!=InvalidId){
        out.erase("native_order_active");out.erase("native_order_present");
        out.update({{"anomaly_state","completed"},{"completion_confirmed",true},{"anomaly_finish_returned",true},
            {"anomaly_cleared",true},{"anomaly_finish_hours",hours},{"completion_basis","native_anomaly_finish_and_definition_cleared"}});
        return out;
    }
    const auto v=space::ReadFleet(base,trace->country,trace->fleetId);
    if(!v.readable||!v.controlled||!v.owned||!v.orders_readable||v.ship_id!=trace->ship)return nullptr;
    bool present=false;
    out["native_order_active"]=false;
    for(const auto& order:v.orders)if(order.id==trace->order){
        if(!order.research_anomaly||order.target_planet_id!=trace->planet)return nullptr;
        present=true;
        out["native_order_active"]=order.active;
        if(order.progress)out["last_progress_raw"]=*order.progress;
    }
    auto type=known(trace->country,trace->planet);
    const bool listed=type&&J(*type)==trace->proof.at("anomaly_key");
    if(type)out["anomaly_still_listed"]=listed;
    trace->absent=present?0:trace->absent+1;
    out.update({{"native_order_present",present},{"completion_confirmed",false},{"anomaly_finish_returned",false},
        {"anomaly_state",present?"executing":trace->absent<2?"outcome_unknown":
            listed?"interrupted":"effect_observed"}});
    if(!present&&!type)out["anomaly_state"]="outcome_unknown";
    return out;
}
bool ended(const J& value){
    if(!value.is_object())return false;
    const auto state=value.value("anomaly_state","");
    return state=="completed"||state=="interrupted"||state=="effect_observed";
}
J later(Record& r){
    auto out=observe(r.discovery);
    if(ended(out))r.localTerminal=out;
    return out;
}
}
