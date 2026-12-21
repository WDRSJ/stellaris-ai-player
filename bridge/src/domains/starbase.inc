// This translation unit shares the shipyard's CAddBuildableToQueue command,
// quote table, stock readback and ownership-transfer code. The native station
// constructors choose the queue, including the special ship-based queue.
namespace ai_player::starbase {
namespace cb=colonizer_build;
#include "starbase_installation.inc"
#include "starbase_platform.inc"
#include "starbase_refits.inc"
namespace remove_cmd=sdk::cmd::dismantle_starbase_component_command;
namespace {
bool Construct(Ptr b,cb::Command* cmd,Id c,Ptr station,Ptr def,Id slot,bool module,bool level)noexcept{
    const auto at=b+(level?0xbddae0:module?0xbdd880:0xbdd9b0);
    if(Pointer(at)!=0x6c894810245c8948ULL||
       Pointer(b+(level?0xbddb90:module?0xbdd95a:0xbdda8a))!=
       (level?0x48019554010d8d48ULL:module?0x48019555870d8d48ULL:0x48019553a70d8d48ULL))return false;
    __try{
        if(level)return reinterpret_cast<cb::Command*(*)(cb::Command*,Id,Ptr,Ptr)>(at)(cmd,c,station,def)==cmd;
        return reinterpret_cast<cb::Command*(*)(cb::Command*,Id,Ptr,Ptr,Id)>(at)(cmd,c,station,def,slot)==cmd;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void Explain(const cb::Probe& probe,void* text)noexcept{
    __try{if(text)probe.api.valid(&probe.command,text);}
    __except(EXCEPTION_EXECUTE_HANDLER){}
}
// The paired sender takes ownership of the factory command when detached.
// Only fields of this private transient command are initialized here.
struct Removal {
    Ptr b{},obj{};
    ~Removal(){
        __try{if(obj)reinterpret_cast<Ptr(*)(Ptr,unsigned)>(b+0x1caf90)(obj,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool make(Id id,Id slot,bool module)noexcept{
        auto table=b+remove_cmd::kVtableRva;
        if(Pointer(table)!=b+0x1caf90||Pointer(table+0x40)!=b+0x1ed4010||Pointer(table+0x48)!=b+0x1ed3f60)return false;
        __try{
            obj=reinterpret_cast<Ptr(*)()>(b+remove_cmd::kFactoryRva)();
            if(!obj||Pointer(obj)!=table||!cb::Is(obj+0x20,InvalidId)||!cb::Is(obj+0x24,Id{15})||!cb::Is(obj+0x28,InvalidId))return false;
            *reinterpret_cast<Id*>(obj+0x20)=id;
            *reinterpret_cast<Id*>(obj+0x24)=module?9:10;
            *reinterpret_cast<Id*>(obj+0x28)=slot;
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    std::optional<bool> valid(void* reason)const noexcept{
        __try{return reinterpret_cast<bool(*)(Ptr,void*)>(b+0x1ed4010)(obj,reason);}
        __except(EXCEPTION_EXECUTE_HANDLER){return {};}
    }
    bool execute()const noexcept{
        __try{reinterpret_cast<void(*)(Ptr)>(b+0x1ed3f60)(obj);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
}
bool Native(Ptr b,Id c,const Site& s,Ptr def,const J& args,J& out,const Alive& live,Ptr* paired){
    cb::Frame frame(b);
    std::uint8_t mp{};
    if(!Read(frame.idler+rt::CGameIdler_is_multiplayer,mp)||mp>1||(live&&bool(mp)!=bool(paired))||(paired&&*paired))return false;
    frame.paired=bool(mp);
    auto safe=[&]{
        Queues queues;
        return frame.Safe()&&authority::Actor(b,c,s.owner)&&Resolve(b,db::CStarbase,rt::CStarbase_id,s.id)==s.object&&
            EffectiveQueues(b,s.object,queues)&&queues.construction==s.queue&&
            cb::Is(Resolve(b,db::CGalacticObject,rt::CGalacticObject_id,s.system)+rt::CGalacticObject_owner,c)&&(!live||live());
    };
    if(!safe()||!def||!cb::Available(b))return false;
    const auto slot=args.value("slot_index",InvalidId);
    const bool module=args.at("category")=="module",level=args.at("category")=="upgrade";
    if(args.at("action")=="starbase_dismantle"){
        if(!live||level||Current(b,s,args)!=args.at("construction_key")){
            out["reason"]="installed_component_changed";return false;
        }
        Removal removal{b};
        if(!removal.make(s.id,slot,module))return false;
        design_reason::NativeText why(b);
        auto valid=removal.valid(why.output());
        if(!valid)return false;
        out["native_valid"]=*valid;
        if(!*valid){why.report(out);out["reason"]="native_dismantle_rejected";return false;}
        if(!safe()||Current(b,s,args)!=args.at("construction_key")||!removal.valid(nullptr).value_or(false))return false;
        if(paired){*paired=std::exchange(removal.obj,0);out["status"]="prepared";return true;}
        out.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true}});
        if(!removal.execute()||!safe())return false;
        auto now=Slots(b,s,module);
        if(!now.is_array()||(slot<now.size()&&now.at(slot).at("occupied")==true))return false;
        out.update({{"status","ok"},{"submitted",true},{"execution_confirmed",true},{"completion_confirmed",true},
                    {"installed_key",nullptr},{"readback_confirmed",true}});
        return true;
    }
    if(level&&NextLevel(s)!=def)return false;
    auto api=cb::Functions(b);
    cb::Probe probe(api,b,c,s.queue);
    auto& cmd=probe.command;
    J detail=J::object();
    const bool defense=args.at("category")=="platform";
    if(defense){
        if(auto failure=platform::Construct(b,api,cmd,s,def)){out["reason"]=failure;return false;}
        out["delivery_observer_available"]=cb::MilitaryDeliveryAvailable();
    }else if(!Construct(b,&cmd,c,s.object,def,slot,module,level)){out["reason"]="station_constructor_unavailable";return false;}
    if(cmd.vtable!=b+sdk::cmd::add_buildable_to_queue_command::kVtableRva||cmd.country!=c){
        out["reason"]="station_order_scope_changed";return false;
    }
    if(!Payload(b,cmd.buildable,detail)){out["reason"]="station_payload_unreadable";return false;}
    if(!Matches(detail,args)){out["reason"]="station_payload_mismatch";return false;}
    if(cmd.queue!=s.queue||!cb::OwnedQueue(b,c,cmd.queue)){out["reason"]="station_queue_unavailable";return false;}
    out["queue_id"]=cmd.queue;
    out["queue_source"]=s.carrierQueue?"station_ship":"starbase";
    out["system_station_index"]=s.position;
    auto table=Pointer(cmd.buildable);
    auto daily=Pointer(table+0x50),required=Pointer(table+0x58);
    if(daily!=b+(defense?0xc19710:level?0x9dd690:module?0x9dc360:0x9da920)||required!=b+(defense?0xc198d0:level?0x9dd870:module?0x9dc540:0x9dab00))return false;
    api.daily=reinterpret_cast<decltype(api.daily)>(daily);api.required=reinterpret_cast<decltype(api.required)>(required);
    const auto valid=probe.Valid();
    if(!valid)return false;
    out["native_valid"]=*valid;
    out["currently_available"]=false;
    if(!*valid){
        design_reason::NativeText why(b);Explain(probe,why.output());why.report(out);
        out["reason"]="native_station_construction_rejected";
        if(live)out["status"]="invalid_construction";
    }
    const bool quoted=cb::Quote(b,c,probe,out);
    if(!quoted)out["cost_raw"]=nullptr;
    out["cost_scope"]="native_station_construction";
    if(!*valid)return false;
    if(defense&&!cb::MilitaryDeliveryAvailable()){out["reason"]="platform_delivery_observer_unavailable";return false;}
    if(Current(b,s,args)==args.at("construction_key")){out["reason"]="already_installed";return false;}
    out["currently_available"]=true;
    if(!live)return true;
    auto q=Queue(b,c,cmd.queue);
    if(!q.is_object()||q.at("orders").size()>=4096||!safe())return false;
    J finalQuote=J::object();
    if(quoted&&(!cb::Quote(b,c,probe,finalQuote)||finalQuote.at("cost_raw")!=out.at("cost_raw"))){
        out["reason"]="station_quote_changed";return false;
    }
    if(!safe()||!probe.Valid().value_or(false))return false;
    if(paired){
        if(!cb::Detach(b,probe,*paired))return false;
        out["status"]="prepared";
        return true;
    }
    auto before=charge::Read(b,frame.state,c);
    if(!safe())return false;
    out.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true},{"completion_confirmed",false}});
    Id item=InvalidId;
    if(!probe.ExecuteOnce(item)||!safe())return false;
    const auto after=charge::Read(b,frame.state,c);
    out.update(charge::Compare(before,after,quoted?out.at("cost_raw"):J::object(),true,true));
    if(!quoted){
        out["charge_matches_quote"]=nullptr;
        out.erase("quoted_amounts_match");
    }
    const auto now=Queue(b,c,cmd.queue);
    if(!now.is_object()||now.at("orders").size()!=q.at("orders").size()+1)return false;
    size_t prior{};
    for(const auto& line:now.at("orders")){
        if(line.at("queue_item_id")==item)continue;
        if(prior>=q.at("orders").size()||line.at("queue_item_id")!=q.at("orders").at(prior++).at("queue_item_id"))return false;
    }
    if(prior!=q.at("orders").size())return false;
    for(const auto& order:now.at("orders"))if(order.at("queue_item_id")==item&&Matches(order,args)){
        out.update(order);
        const auto& reserved=order.at("reserved_resources_raw");
        out["charge_confirmed"]=reserved.is_object()&&
            charge::Compare(before,after,reserved,true,true).at("charge_matches_quote")==true;
        out["charge_raw"]=out.at("charge_confirmed")==true?reserved:J(nullptr);
        out.update({{"status","ok"},{"submitted",true},{"execution_confirmed",true},{"native_accepted",true},
                    {"queue_item_confirmed",true},{"readback_confirmed",false}});
        return true;
    }
    return false;
}
} // namespace ai_player::starbase
