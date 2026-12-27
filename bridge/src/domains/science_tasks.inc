// Included in space.cpp so discovery and submission use the same visible
// body list, fleet sensor filter, country identity and native order profiles.
Address VisibleRift(Address base,Id country,Id rift){
    const auto holder=ResolveHolder(base,1,rift);
    if(!holder.deposit)return 0;
    const auto system=HolderSystem(base,holder.deposit);
    const auto actor=Country(base,country),object=System(base,system);
    if(!actor||!object)return 0;
    const auto v=Visible(base,actor,country,object);
    std::vector<Body> bodies;
    const auto snapshot=ObserveSystem(base,actor,country,object,system,v,Threats{},&bodies);
    if(snapshot.survey_readable)for(const auto& body:bodies)
        if(body.kind&&body.id==rift&&body.object==holder.object&&
           (body.surveyed||v.intel>=2||v.owner==country))return body.object;
    return 0;
}

Id VisibleStorm(Address base,Id country,Id system){
    // The 4.6.2 UI constructor B68F52 reads the target planet's system
    // at +12F8, not the provisional serializer offset. EC7EF0 passes
    // the visibility roster (token 43DA) to CPdxArray writer 346ED0.
    if(Pointer(base+0xB68F5F)!=0x4B89000012F8888BULL||
       Pointer(base+0xEC7EF0)!=0xBA00000320868D4CULL)return InvalidId;
    const auto object=System(base,system);
    Id id{};
    if(!object||!Read(object+0x12F8,id)||id==InvalidId)return InvalidId;
    const auto storm=Resolve(base,db::CCosmicStorm,rt::CCosmicStorm_id,id);
    if(!storm)return InvalidId;
    const auto list=Open(storm+CCosmicStorm::visible_country_ids+rt::CPdxArray_data);
    if(list)for(Id i=0;i<list->count;++i){
        Id owner{};
        if(!Read(list->data+i*sizeof(Id),owner))return InvalidId;
        if(owner==country)return id;
    }
    return InvalidId;
}

json ScienceTasks(Address base,Id country,const json& p,Id hours){
    const bool killer=p.value("purpose","")=="planet_killer_targets";
    const char* taskFleet=killer?"fleet_id":"science_fleet_id";
    const auto system=p.value("system_id",InvalidId),fleet=p.value(taskFleet,InvalidId);
    const auto actor=Country(base,country),object=System(base,system);
    const auto world=Pointer(base+sdk::glob::g_CurrentGameState);
    const auto fail=[](const char* reason,const char* status="unavailable_action")->json{
        return {{"status",status},{"reason",reason},{"readback_complete",false},{"restart_offset",0}};
    };
    if(!world||!actor||!object||!authority::OwnFleet(base,country,fleet))return fail("fleet_or_system_unavailable");
    const auto f=ReadFleet(base,country,fleet);
    if(!f.readable||!f.controlled||!f.owned||!f.orders_readable)return fail("fleet_orders_unreadable");
    const auto v=Visible(base,actor,country,object);
    if(!v.known)return fail("system_not_visible");
    auto filters=p;
    for(auto key:{"offset","limit","window_id"})filters.erase(key);
    map_window::Window window{world,actor,country,filters.dump(),{}};
    std::vector<Body> bodies;
    const auto snapshot=ObserveSystem(base,actor,country,object,system,v,Threats{},&bodies);
    bool complete=snapshot.survey_readable;
    const auto storm=killer?InvalidId:VisibleStorm(base,country,system);
    if(!killer){
        const auto sensors=fleet_contact::Sensors(base,country);
        complete=complete&&sensors.has_value();
        if(snapshot.survey_readable)for(const auto& body:bodies)
            if(body.kind&&(body.surveyed||v.intel>=2||v.owner==country))
                window.order.push_back({fleet_tasks::Rift,body.id,InvalidId});
        if(sensors)for(auto target:*sensors){
            if(target==fleet)continue;
            const auto contact=Resolve(base,db::CFleet,rt::CFleet_id,target);
            if(contact&&ReadFleetPosition(base,contact).system_id==system)
                window.order.push_back({fleet_tasks::Snare,target,system});
        }
    }
    // Do not guess which modded planet classes count as stars. The
    // engine validates the selected task on the requested page only.
    if(snapshot.survey_readable)for(const auto& body:bodies){
        if(body.kind||(!body.surveyed&&v.intel<2&&v.owner!=country))continue;
        if(killer){window.order.push_back({fleet_tasks::Killer,body.id,InvalidId});continue;}
        if(storm!=InvalidId)window.order.push_back({fleet_tasks::Sustain,body.id,storm});
        window.order.push_back({fleet_tasks::Start,body.id,InvalidId});
    }
    const auto offset=p.value("offset",0u),limit=p.value("limit",20u);
    const auto total=static_cast<Id>(window.order.size());
    const auto end=(std::min)(offset+limit,total);
    if(offset>total)return fail("map_window_changed","resync_required");
    const bool only=p.value("available_only",false);
    json rows=json::array();
    std::optional<Id> design;
    auto probe=[&]<typename Dispatch>(Id subject,Id context){
        json args={{"action",Dispatch::Action},{"fleet_id",fleet},{Dispatch::task.target,subject},{"commit",true}};
        json row={{"system_id",system},{"fleet_id",fleet},{"action",Dispatch::Action},{Dispatch::task.target,subject}};
        if constexpr(Dispatch::Context)args[Dispatch::ContextKey]=row[Dispatch::ContextKey]=context;
        bool usable=Dispatch::Profile(base);
        Id selected=InvalidId;
        if constexpr(Dispatch::task.token==0x42f2){
            if(!design)design=fleet_tasks::SnareDesign(base,country);
            selected=*design;
            row["snare_design_id"]=Ref(selected);
            if(usable&&selected==InvalidId){row["reason"]="gravity_snare_design_unavailable";usable=false;}
        }
        if(!usable&&!row.contains("reason")){row["reason"]="command_profile_unavailable";complete=false;}
        // For 3ADD, B5F253 calls +A0, B5F26F calls +40 (1CBDB0
        // forwards to +A0). Both modes validate the same target.
        typename Dispatch::Command cmd{base};
        int verdict=-1;
        if(usable&&Dispatch::Fill(cmd,fleet,subject,1,context,selected,country))verdict=cmd.valid();
        if(usable&&verdict<0){row["reason"]="native_validation_unavailable";complete=false;}
        row["native_valid"]=verdict<0?json(nullptr):json(verdict==1);
        if(verdict==1){
            row["arguments"]=std::move(args);
            row["queue_modes"]=f.orders.size()<100?json::array({"append","replace"}):json::array({"replace"});
        }else if(!only&&verdict==0){
            design_reason::NativeText why(base);
            if(auto text=why.output()){Dispatch::Explain(base,cmd.value,text);why.report(row);}
            if(!row.contains("native_explanation"))row["reason"]="native_command_rejected";
        }
        if(!only||verdict==1)rows.push_back(std::move(row));
    };
    for(Id i=offset;i<end;++i){
        const auto [kind,target,context]=window.order[i];
        const auto previous=rows.size();
        switch(kind){
        case fleet_tasks::Rift:probe.template operator()<explore_astral_rift>(target,context);break;
        case fleet_tasks::Start:probe.template operator()<initiate_cosmic_storm>(target,context);break;
        case fleet_tasks::Sustain:probe.template operator()<sustain_cosmic_storm>(target,context);break;
        case fleet_tasks::Snare:probe.template operator()<send_gravity_snare>(target,context);break;
        case fleet_tasks::Killer:probe.template operator()<use_planet_killer>(target,context);break;
        }
        if(rows.size()!=previous)
            rows.back().update({{"source_offset",i},{"source_body_id",0},{"source_deposit_id",0}});
    }
    const auto token=map_window::Bind(std::move(window),p.value("window_id",""));
    if(token.empty())return fail("map_window_changed","resync_required");
    json result={{"status","ok"},{"purpose",p.at("purpose")},{"country_id",country},{"system_id",system},
        {taskFleet,fleet},{"window_id",token},{"offset",offset},{"total_count",total},
        {"returned_count",rows.size()},{"next_offset",end<total?json(end):json(nullptr)},
        {"readback_complete",complete},{"values_as_of_hours",hours},{"window_scope",killer?"visible_planet_killer_targets":"visible_science_targets"},
        {"systems",std::move(rows)}};
    if(killer)if(const auto weapon=fleet_tasks::PlanetKillerWeapon(base,f.fleet))
        result["planet_killer_weapon"]=engine::DefinitionKey(weapon);
    return result;
}
