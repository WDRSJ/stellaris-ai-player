// Included by space.cpp beside Features. Search only in the selected
// country's graph. Candidate order is descriptive, with no preferred fleet,
// economic priority or valuation assigned by the bridge.
json FindSystems(Address base,Id country_id,const json& params,OutpostInspector inspect) {
    const auto fail=[](const char* why,const char* status="unavailable_action")->json{
        return {{"status",status},{"reason",why},{"systems",json::array()},{"readback_complete",false},
                {"next_offset",nullptr},{"restart_offset",0}};
    };
    const auto country=Country(base,country_id);
    const auto world=Pointer(base+sdk::glob::g_CurrentGameState);
    const auto table=engine::OpenReferenceTable(base,db::CGalacticObject);
    Id hours{};
    if(!country||!world||!table.slots||!Read(world+rt::CGameState_date_hours,hours))
        return fail("map_observation_unavailable");
    const auto purpose=params.value("purpose","");
    const bool deposits=purpose=="deposit",colony=purpose=="colonizable",bodiesOnly=purpose=="bodies";
    const bool perBody=deposits||colony||bodiesOnly;
    const auto origin=params.value("from_system_id",CapitalSystem(base,country,country_id));
    const auto exact=params.value("system_id",InvalidId);
    const auto maxJumps=params.value("max_jumps",InvalidId);
    const auto start=params.value("offset",0u),limit=params.value("limit",20u);
    const auto firstBody=params.value("body_start",0u),firstDeposit=params.value("deposit_start",0u);
    const auto resource=params.value("resource","");
    const auto constructor=params.value("constructor_fleet_id",InvalidId);
    const auto window=params.value("window_id","");
    if(!limit||limit>50||(!perBody&&purpose!="unsurveyed"&&purpose!="outpost")||
       ((start||firstBody||firstDeposit)&&window.empty()))return fail("invalid_map_parameters","invalid_request");
    GalaxyView graph{base,country,country_id};
    if(origin!=InvalidId&&!graph.Access(origin,System(base,origin)).known)return fail("map_origin_unknown");
    if(origin==InvalidId&&maxJumps!=InvalidId)return fail("no_visible_origin_for_distance");
    if(exact!=InvalidId&&!graph.Access(exact,System(base,exact)).known)return fail("map_target_unknown");
    graph.Distances(origin,maxJumps);
    auto filters=params;
    for(auto key:{"offset","limit","body_start","deposit_start","window_id"})filters.erase(key);
    filters["origin"]=Ref(origin);
    map_window::Window identity{world,country,country_id,filters.dump(),{}};
    bool complete=true;
    auto& order=identity.order;
    for(Id i=0;i<table.capacity;++i){
        const auto obj=table.At(i);
        if(!obj)continue;
        Id id{};
        if(!Read(obj+rt::CGalacticObject_id,id)){complete=false;continue;}
        if(id==InvalidId||(id&rt::TPdxRef_index_mask)!=i||(exact!=InvalidId&&id!=exact))continue;
        const auto access=graph.Access(id,obj);
        if(!access.readable){complete=false;continue;}
        if(!access.known)continue;
        const auto hop=graph.jumps.find(id);
        if(hop==graph.jumps.end()&&maxJumps!=InvalidId)continue;
        order.push_back({hop==graph.jumps.end()?InvalidId:hop->second,id,0});
    }
    if(order.size()>65536)return fail("visible_map_exceeds_window");
    std::sort(order.begin(),order.end());
    const auto count=static_cast<Id>(order.size());
    if(start>count)return fail("map_cursor_changed","resync_required");
    BodyContext context(base,country);
    std::optional<std::vector<Id>> selection;
    std::optional<bool> speciesEligible;
    if(colony){
        if(!colonization::Available(base))return fail("colonization_profile_unavailable");
        const auto species=params.value("species_id",context.species_id);
        const auto roster=colonization::ListSpecies(base,country_id);
        if(roster)speciesEligible=std::ranges::find(*roster,species)!=roster->end();
        if(species==InvalidId||(species!=context.species_id&&speciesEligible!=true))
            return fail("species_not_in_authorized_colonizer_list");
        context.species_id=species;
        context.species=Resolve(base,db::CSpecies,rt::CSpecies_id,species);
        if(!context.species)return fail("selected_species_unavailable");
        if(speciesEligible==true)selection=std::vector<Id>{species};
    }
    const Threats threats(country);
    const SystemRestrictions restrictions(country, country_id);
    auto rows=json::array();
    std::size_t bytes{};
    Id scanned{},bodyCount{},features{},unreadable{};
    Id next=InvalidId,nextBody{},nextDeposit{};
    const auto pause=[&](Id index,Id body=0,Id deposit=0){
        next=index;nextBody=body;nextDeposit=deposit;
    };
    const auto full=[&]{return rows.size()>=limit||bytes>=192*1024;};
    const auto append=[&](json row,Id index,Id body=0,Id deposit=0){
        row.update({{"source_offset",index},{"source_body_id",body},{"source_deposit_id",deposit}});
        auto size=row.dump().size();
        if(size>12000){
            // Keep all identifying keys. Heavy breakdowns can be fetched
            // separately by planet_id / system_id at this same visibility.
            for(auto field:{"timed_modifiers","effective_modifiers","permanent_modifiers","cost_raw",
                            "outpost_effective_cost","outpost_resource_deficit","species_options","native_explanation"})
                row.erase(field);
            row["detail_omitted"]=true;size=row.dump().size();
        }
        if(size>16000){
            json ids={{"detail_omitted",true},{"reason","map_row_exceeds_detail_budget"}};
            for(auto key:{"system_id","planet_id","deposit_id","source_offset","source_body_id","source_deposit_id"})
                if(row.contains(key))ids[key]=row.at(key);
            row=std::move(ids);size=row.dump().size();
        }
        bytes+=size;rows.push_back(std::move(row));
    };
    for(Id i=start;i<count&&next==InvalidId;++i){
        if(full()||scanned>=128){pause(i);break;}
        ++scanned;
        const auto distance=order[i][0],id=order[i][1];
        const auto system=System(base,id);
        if(!system)return fail("map_member_changed","resync_required");
        const auto v=Visible(base,country,country_id,system);
        if(!v.known)return fail("map_visibility_changed","resync_required");
        if(purpose=="outpost"&&v.owner!=InvalidId)continue;
        std::vector<Body> bodies;
        const auto s=ObserveSystem(base,country,country_id,system,id,v,threats,perBody?&bodies:nullptr);
        const bool explored=v.intel>=2||v.owner==country_id||s.surveyed_holders>0;
        if(!s.survey_readable){++unreadable;complete=false;}
        if(purpose=="unsurveyed"&&(s.surveyed||(!s.survey_readable&&explored)))continue;
        const auto make=[&]{
            json row={{"system_id",id},{"name",engine::PersistentName(base,system+CGalacticObject::name)},
                {"jumps",Ref(distance)},{"owner_country_id",Ref(v.owner)},{"intel",v.intel},
                {"hostile_threat",threats.readable?json(s.hostile):json(nullptr)},
                {"surveyed",!explored?json(false):s.survey_readable?json(s.surveyed):json(nullptr)}};
            restrictions.describe(row, country_id, id, v.known);
            return row;
        };
        if(!perBody){
            auto row=make();
            if(purpose=="outpost"){
                bool borders=false;
                const bool seen=graph.Edges(system,[&](Id dest,Address){
                    borders|=graph.Access(dest,System(base,dest)).owner==country_id;
                });
                row["borders_own_space"]=borders?json(true):seen?json(false):json(nullptr);
                if(inspect)inspect(base,s,row,constructor);
                else row.update({{"can_build_outpost",nullptr},{"outpost_unavailable_reason","outpost_profile_unavailable"}});
            }
            append(std::move(row),i);
            continue;
        }
        if(!s.survey_readable||!explored)continue;
        std::sort(bodies.begin(),bodies.end(),[](const Body& a,const Body& b){return a.id<b.id;});
        for(const auto& body:bodies){
            if(body.kind||(i==start&&body.id<firstBody)||(!body.surveyed&&(!bodiesOnly||(v.intel<2&&v.owner!=country_id))))continue;
            if(full()||bodyCount>=2048){pause(i,body.id);break;}
            ++bodyCount;
            Id systemId{};
            if(!Read(body.object+CPlanet::coordinate+CCelestialCoordinate::origin,systemId)||systemId!=id){
                complete=false;++unreadable;continue;
            }
            if(deposits){
                json facts=json::object();
                Features(base,body.object,body.id,facts);
                if(!facts.value("deposits_readable",false)){complete=false;++unreadable;}
                auto& list=facts["deposits"];
                std::sort(list.begin(),list.end(),[](const json& a,const json& b){return a.at("deposit_id")<b.at("deposit_id");});
                for(auto& feature:list){
                    const auto ref=feature.at("deposit_id").get<Id>();
                    if(i==start&&body.id==firstBody&&ref<firstDeposit)continue;
                    if(full()||features>=4096){pause(i,body.id,ref);break;}
                    ++features;
                    if(!resource.empty()&&(!feature.at("key").is_string()||
                       feature.at("key").get_ref<const std::string&>().find(resource)==std::string::npos))continue;
                    auto row=make();
                    row.update({{"planet_id",body.id},{"planet_name",engine::PersistentName(base,body.object+CPlanet::name)},
                        {"deposit_id",ref},{"deposit",std::move(feature)}});
                    append(std::move(row),i,body.id,ref);
                }
                if(next!=InvalidId)break;
                continue;
            }
            if(colony){
                const auto potential=colonization::PlanetPotential(base,body.id);
                if(!potential){complete=false;++unreadable;continue;}
                if(!*potential)continue;
                const auto planet=colonization::ReadPlanet(base,country_id,body.id);
                if(!planet.readable||planet.system_id!=id){complete=false;++unreadable;continue;}
                if(planet.established||planet.owner_country_id!=InvalidId)continue;
            }
            auto row=make();
            row["system_name"]=row.at("name");row["system_owner_country_id"]=row.at("owner_country_id");
            row["system_surveyed"]=row.at("surveyed");
            row.update(context.BodyRow(body));
            if(colony){
                colonization::Describe(base,country_id,body.id,selection,row);
                row["species_id"]=context.species_id;
                row["country_species_eligible"]=speciesEligible?json(*speciesEligible):json(nullptr);
                auto& options=row.at("species_options");
                const bool known=options.is_array()&&options.size()==1&&options.front().contains("colonization_eligible")&&
                    options.front().at("colonization_eligible").is_boolean();
                row["species_eligible"]=known?options.front().at("colonization_eligible"):
                    speciesEligible==false?json(false):json(nullptr);
                row["currently_available"]=row.at("species_eligible")==false||row.at("can_colonize")==false?
                    json(false):known&&row.at("can_colonize")==true?json(true):json(nullptr);
                if(row.at("currently_available").is_null())complete=false;
            }
            append(std::move(row),i,body.id);
        }
    }
    Id now{};
    if(Pointer(base+sdk::glob::g_CurrentGameState)!=world||Country(base,country_id)!=country||
       !Read(world+rt::CGameState_date_hours,now)||now!=hours)return fail("map_observation_changed","resync_required");
    auto key=map_window::Bind(std::move(identity),window);
    if(key.empty())return fail("map_window_changed","resync_required");
    json result={{"status","ok"},{"country_id",country_id},{"purpose",purpose},{"window_id",key},
        {"window_scope","known_system_ids_and_hyperlane_distances"},{"values_as_of_hours",hours},
        {"from_system_id",Ref(origin)},{"distance_unit","known_hyperlane_jumps"},{"distance_readable",graph.complete},
        {"unconnected_systems_included",maxJumps==InvalidId},{"order","jumps_then_system_then_planet_then_deposit_id"},
        {"known_system_count",count},{"source_systems_scanned",scanned},{"source_planets_scanned",bodyCount},
        {"source_deposits_scanned",features},{"unreadable_sources",unreadable},{"readback_complete",complete&&(graph.complete||maxJumps==InvalidId)},
        {"offset",start},{"body_start",firstBody},{"deposit_start",firstDeposit},{"returned_count",rows.size()},
        {"has_more",next!=InvalidId},{"total_count",nullptr},{"systems",std::move(rows)},
        {"next_offset",next!=InvalidId?json(next):json(nullptr)},{"next_body_start",nextBody},{"next_deposit_start",nextDeposit}};
    if(colony)result["species_id"]=context.species_id;
    if(deposits)result["resource_match"]="substring_of_native_deposit_key";
    return result;
}
