namespace platform {
namespace batch=sdk::cmd::defensive_platforms_upgrade_design;
struct Command {
    Ptr b{},object{};
    ~Command(){
        __try{if(object)reinterpret_cast<Ptr(*)(Ptr,unsigned)>(b+0x1cafd0)(object,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool make(Id c,Id id)noexcept{
        const auto vt=b+batch::kVtableRva;
        if(Pointer(vt)!=b+0x1cafd0||Pointer(vt+0x40)!=b+0x1ed45b0||Pointer(vt+0x48)!=b+0x1ed4350||
           Pointer(b+0x1ed45b0)!=0x5541544157565540ULL||Pointer(b+0xdcf5d0)!=0xec83485756555340ULL||
           Pointer(b+0xdd0b70)!=0x83485708245c8948ULL||Pointer(b+0x8bb060)!=0x57565508245c8948ULL||
           Pointer(b+Refitting+0x50)!=b+0xc1a560||Pointer(b+Refitting+0x58)!=b+0xc1be80)return false;
        __try{
            object=reinterpret_cast<Ptr(*)()>(b+batch::kFactoryRva)();
            if(!object||Pointer(object)!=vt||!cb::Is(object+batch::country,InvalidId)||
               !cb::Is(object+batch::starbase,InvalidId))return false;
            *reinterpret_cast<Id*>(object+batch::country)=c;
            *reinterpret_cast<Id*>(object+batch::starbase)=id;
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    std::optional<bool> valid(void* reason)const noexcept{
        __try{return reinterpret_cast<bool(*)(Ptr,void*)>(b+0x1ed45b0)(object,reason);}
        __except(EXCEPTION_EXECUTE_HANDLER){return {};}
    }
    bool execute()const noexcept{
        __try{reinterpret_cast<void(*)(Ptr)>(b+0x1ed4350)(object);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    // 1ED5491 filters ships, 1ED44C9 chooses each target. Only the actual
    // native batch is allowed to select, validate and submit its child orders.
    bool preview(Ptr s,Ptr hull,Id& target)const noexcept{
        __try{
            if(!reinterpret_cast<bool(*)(Ptr)>(b+0xdd0b70)(hull)||
                reinterpret_cast<bool(*)(Ptr,Ptr)>(b+0x8bb060)(s,hull))return true;
            return reinterpret_cast<Id*(*)(Ptr,Id*)>(b+0xdcf5d0)(hull,&target)==&target&&target!=InvalidId;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
bool Upgrade(Ptr b,Id c,const Site& s,J& result,const Alive& live,Ptr* paired){
    cb::Frame frame(b);
    std::uint8_t mp{};
    if(!Read(frame.idler+rt::CGameIdler_is_multiplayer,mp)||mp>1||(live&&bool(mp)!=bool(paired))||(paired&&*paired))return false;
    frame.paired=bool(mp);
    auto safe=[&]{
        return frame.Safe()&&authority::Actor(b,c,s.owner)&&Resolve(b,db::CStarbase,rt::CStarbase_id,s.id)==s.object&&
            cb::Is(Resolve(b,db::CGalacticObject,rt::CGalacticObject_id,s.system)+rt::CGalacticObject_owner,c)&&(!live||live());
    };
    if(!safe()||!cb::Available(b))return false;
    Command batchOrder{b};
    if(!batchOrder.make(c,s.id))return false;
    result.update({{"starbase_id",s.id},{"action","starbase_upgrade_platforms"},{"country_id",c},
                   {"currently_available",false},{"completion_confirmed",false}});
    design_reason::NativeText why(b);
    auto valid=batchOrder.valid(why.output());
    if(!valid)return false;
    result["native_valid"]=*valid;
    if(!*valid){why.report(result);result["reason"]="native_platform_upgrade_rejected";return false;}
    J state;
    if(!Capture(b,c,s,state))return false;
    auto api=cb::Functions(b);
    api.daily=reinterpret_cast<decltype(api.daily)>(b+0xc1a560);
    api.required=reinterpret_cast<decltype(api.required)>(b+0xc1be80);
    J total=J::object(),back=J::object(),targets=J::array();
    bool quoted=true;
    for(auto& hull:state.at("platforms")){
        auto ship=hull.at("ship_id").get<Id>();
        auto obj=Resolve(b,db::CShip,rt::CShip_id,ship);
        Id design=InvalidId;
        if(!obj||!batchOrder.preview(s.object,obj,design))return false;
        if(design==InvalidId)continue;
        if(hull.at("design_id")==design)return false;
        // A borrowed preview value has the 18h-byte layout used at
        // 1ED44DF..1ED4530. Never submit or destroy this temporary value.
        struct Child {Ptr table;Id design,station,ship,pad;};
        Child preview{b+Refitting,design,s.id,ship,0};
        cb::Probe probe(api,b,c,s.queue);
        probe.command.buildable=reinterpret_cast<Ptr>(&preview);
        struct Borrowed{cb::Command& cmd;~Borrowed(){cmd.buildable=0;}} clear{probe.command};
        J line={{"ship_id",ship},{"from_design_id",hull.at("design_id")},{"design_id",design}};
        auto allowed=probe.Valid();
        if(!cb::Quote(b,c,probe,line,true)||!AddTo(total,line.at("cost_raw"))||
           !AddTo(back,line.at("projected_queue_back_raw"))){
            quoted=false;
            line["cost_raw"]=nullptr;
            line["projected_queue_back_raw"]=nullptr;
        }
        line["native_valid"]=allowed?J(*allowed):J(nullptr);line["cost_scope"]="individual_platform_refit";
        targets.push_back(std::move(line));
    }
    result["upgrade_preview"]=targets;
    result["expected_refit_count"]=targets.size();
    result["cost_raw"]=quoted?total:J(nullptr);
    result["cost_scope"]="station_platform_refits";
    result["cost_basis"]="sum_of_per_platform_native_net_reservations";
    result["projected_queue_back_raw"]=quoted?std::move(back):J(nullptr);
    result["queue_id"]=s.queue;
    if(targets.empty()){result["reason"]="no_native_platform_upgrade_target";return false;}
    if(paired&&targets.size()>64){result["reason"]="paired_receipt_target_limit";return false;}
    result["currently_available"]=true;
    if(!live){
        result["arguments"]={{"action","starbase_upgrade_platforms"},{"starbase_id",s.id},{"commit",true},{"confirm",true}};
        return true;
    }
    if(!safe()||!batchOrder.valid(nullptr).value_or(false))return false;
    if(paired){
        *paired=std::exchange(batchOrder.object,0);
        result["status"]="prepared";return true;
    }
    auto funds=charge::Read(b,frame.state,c);
    if(!safe())return false;
    result.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true}});
    if(!batchOrder.execute()||!safe()||!Result(b,c,state,funds,result))return false;
    auto& paid=result.at("platform_refits");
    result["charge_matches_quote"]=quoted?J(result.at("charge_confirmed")==true&&result.at("charge_raw")==total):J(nullptr);
    result["partial_execution"]=targets.size()!=paid.size()||!std::ranges::all_of(targets,[&](const J& candidate){
        return std::ranges::any_of(paid,[&](const J& item){return item.at("ship_id")==candidate.at("ship_id")&&
            item.at("design_id")==candidate.at("design_id");});
    });
    result.update({{"status","ok"},{"submitted",true},{"execution_verified",true},{"native_accepted",true},
                   {"queue_item_confirmed",true},{"readback_confirmed",false}});
    return true;
}
}
