// The map and the situation log use the same owned project instance. A debris
// entry alone never grants a project, nor does it imply that a given fleet fits.
json projects::SystemProjects(Ptr base,Id country,const json& params,Id hours,bool paired,bool pairedCollect){
    const auto system=params.value("system_id",InvalidId),fleet=params.value("science_fleet_id",InvalidId);
    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    const auto world=Pointer(base+sdk::glob::g_CurrentGameState);
    const auto purpose=params.value("purpose","");
    const bool debris=purpose=="debris";
    const auto offset=params.value("offset",0u),limit=params.value("limit",20u);
    const auto fail=[](const char* reason,const char* status="unavailable_action")->json{
        return {{"status",status},{"reason",reason},{"readback_complete",false},{"restart_offset",0}};
    };
    json visible=json::object();
    if(!world||!authority::Actor(base,country,actor)||!space::RouteSystem(base,country,system,&visible))
        return fail("system_not_visible");
    if(debris&&visible.at("intel")<2&&visible.at("owner_country_id")!=country)return fail("debris_intel_insufficient");
    if(fleet!=InvalidId&&!authority::OwnFleet(base,country,fleet))return fail("fleet_not_controlled");
    const bool profile=CollectProfile(base),supported=profile&&(!paired||pairedCollect);
    auto filters=params;
    for(auto key:{"offset","limit","window_id"})filters.erase(key);
    map_window::Window window{world,actor,country,filters.dump(),{}};
    const auto roster=OpenProjects(actor);
    if(!roster||roster->count>4096)return fail("country_project_list_unavailable");
    std::unordered_map<Id,Ptr> byId;
    std::unordered_map<Id,std::vector<Id>> byDebris;
    bool complete=profile;
    for(Id i=0;i<roster->count;++i){
        const auto instance=Pointer(roster->data+i*sizeof(Ptr));
        Id id{},owner{},ref{};
        if(!instance||!Read(instance+project::id,id)||id==InvalidId||!Read(instance+0x18,owner)||owner!=country||
           !Read(instance+project::debris,ref)||!byId.emplace(id,instance).second)return fail("country_project_identity_unavailable");
        if(ref!=InvalidId)byDebris[ref].push_back(id);
        if(debris||!profile)continue;
        const auto at=CollectLocation(base,instance);
        if(!at){complete=false;continue;}
        if(*at==system)window.order.push_back({id,ref,system});
    }
    if(debris){
        const auto table=engine::OpenReferenceTable(base,sdk::db::CDebris);
        if(!table.slots)return fail("debris_registry_unavailable");
        for(Id slot=0;slot<table.capacity;++slot){
            const auto object=table.At(slot);
            if(!object)continue;
            Id id{},origin{};
            std::uint8_t killed{};
            if(!Read(object+CDebris::coordinate+CCelestialCoordinate::origin,origin)||origin!=system||
               !Read(object+CDebris::killed,killed)||killed)continue;
            if(!Read(object+sdk::rt::CDebris_id,id)||id==InvalidId||(id&sdk::rt::TPdxRef_index_mask)!=slot||
               engine::Resolve(base,sdk::db::CDebris,sdk::rt::CDebris_id,id)!=object){complete=false;continue;}
            const auto matches=byDebris.find(id);
            if(matches==byDebris.end())window.order.push_back({InvalidId,id,system});
            else for(auto projectId:matches->second)window.order.push_back({projectId,id,system});
        }
    }
    const auto total=window.order.size();
    if(offset>total||!limit||limit>50)return fail("project_cursor_out_of_range","invalid_request");
    const auto test=[&](Id id,Id origin){
        json check={{"native_valid",nullptr},{"submitted",false},{"submission_supported",supported}};
        if(!profile||fleet==InvalidId)return check;
        check["fleet_id"]=fleet;
        for(Id mode:{0u,1u,2u}){
            CollectCommand command{base};
            if(!command.Prepare(fleet,id,origin,mode))continue;
            const int valid=command.Validate();
            if(valid<0)continue;
            check[mode==0?"native_valid":mode==1?"native_append_valid":"native_replace_valid"]=valid==1;
            if(mode==0&&!valid&&engine::semantic_detail::Profile(base)){
                choice_message::Buffer details(base);
                if(command.Validate(&details.data)==0){
                    auto why=details.text();
                    if(!why.empty()&&why.size()<=1024)check["native_explanation"]=std::move(why);
                }
            }
        }
        return check;
    };
    json rows=json::array();
    for(auto i=offset;i<total&&rows.size()<limit;++i){
        const auto [projectId,ref,origin]=window.order[i];
        json row={{"system_id",origin},{"source_offset",i},{"source_body_id",0},{"source_deposit_id",0},
            {"kind",debris?"debris":"special_project"}};
        if(projectId!=InvalidId){
            const auto instance=byId.at(projectId);
            auto info=ProjectRow(base,actor,country,instance,false,paired,false,pairedCollect,ProjectText::Name);
            if(!info.is_object())return fail("project_changed","resync_required");
            info.erase("submission_supported");
            row.update(info);
            if(debris)row["kind"]="debris";
            row["project_query"]={{"projects",true},{"project_id",projectId}};
            if(row.value("collect_data_available",false)){
                const auto check=test(projectId,InvalidId);
                row["collect_data_check"]=check;
                if(fleet!=InvalidId&&supported&&check.at("native_valid")==true)
                    row["collect_data_arguments"]={{"action","collect_data"},{"commit",true},
                        {"fleet_id",fleet},{"project_id",projectId}};
            }
        }
        if(ref!=InvalidId&&(visible.at("intel")>=2||visible.at("owner_country_id")==country)){
            const auto object=engine::Resolve(base,sdk::db::CDebris,sdk::rt::CDebris_id,ref);
            Id at{};
            std::uint8_t dead{};
            if(object&&Read(object+CDebris::coordinate+CCelestialCoordinate::origin,at)&&at==origin&&
               Read(object+CDebris::killed,dead)&&!dead){
                row["debris_id"]=ref;
                for(auto [field,key]:{std::pair{CDebris::country,"debris_country_id"},
                                      std::pair{CDebris::from_country,"from_country_id"}}){
                    Id actorId{};
                    if(Read(object+field,actorId)&&(actorId==country||diplomacy::Known(base,country,actorId)))row[key]=actorId;
                }
                for(auto [field,key]:{std::pair{CDebris::must_scavenge,"must_scavenge"},
                                      std::pair{CDebris::must_reanimate,"must_reanimate"},
                                      std::pair{CDebris::must_research,"must_research"}}){
                    std::uint8_t flag{};
                    if(Read(object+field,flag)&&flag<=1)row[key]=bool(flag);
                }
            }else if(debris)return fail("debris_changed","resync_required");
        }
        rows.push_back(std::move(row));
    }
    const auto again=OpenProjects(actor);
    if(!again||again->data!=roster->data||again->count!=roster->count)return fail("project_list_changed","resync_required");
    auto token=map_window::Bind(std::move(window),params.value("window_id",""));
    if(token.empty())return fail("map_window_changed","resync_required");
    auto end=offset+rows.size();
    json result={{"status","ok"},{"country_id",country},{"purpose",purpose},{"system_id",system},{"offset",offset},
        {"returned_count",rows.size()},{"total_count",total},{"next_offset",end<total?json(end):json(nullptr)},
        {"window_id",token},{"readback_complete",complete},{"values_as_of_hours",hours},
        {"window_scope","visible_system_and_country_project_identities"},{"systems",std::move(rows)}};
    if(fleet!=InvalidId){
        auto check=test(InvalidId,system);
        if(supported&&check.at("native_valid")==true)
            check["arguments"]={{"action","collect_data"},{"fleet_id",fleet},{"target_system_id",system},{"commit",true}};
        result["collect_system_check"]=std::move(check);
    }
    return result;
}
