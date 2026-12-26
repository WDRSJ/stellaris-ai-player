// Read the active country's map. Only disclosed non-hidden hyperlanes
// participate in counts, radius selection and continuation identity.
namespace {
constexpr std::array ChartIntel{"none","low","medium","high","full"};

struct ChartFleets {
    std::unordered_map<Id,std::vector<Id>> bySystem;
    bool complete{};
    ChartFleets(Address base,Address country,Id c) {
        const auto list=Open(country+CCountryFleetsManager::owned_fleets);
        if(!list)return;
        std::unordered_set<Id> seen;
        for(Id i=0;i<list->count;++i){
            Id id{},owner{},controller{};
            if(!Read(list->data+i*0x20+CCountryFleetsManager_SOwnedFleetEntry::fleet,id))return;
            if(id==InvalidId)continue;
            const auto fleet=Resolve(base,db::CFleet,rt::CFleet_id,id);
            if(!fleet||!Read(fleet+0x44c,owner)||!Read(fleet+FleetController,controller)||!seen.insert(id).second)return;
            if(owner!=c||controller!=c)continue;
            const auto position=ReadFleetPosition(base,fleet);
            if(!position.readable||position.in_ftl||position.system_id==InvalidId)continue;
            bySystem[position.system_id].push_back(id);
        }
        const auto after=Open(country+CCountryFleetsManager::owned_fleets);
        complete=after&&after->data==list->data&&after->count==list->count;
    }
};

void ChartFeatures(Address base,Id country,Address system,Id id,const Visibility& v,json& row) {
    const auto refs=[&](Address member,Address dbRva,Address idField,const char* field,const char* count){
        const auto slot=system+member+rt::CPdxArray_data;
        const auto list=Open(slot,8192);
        row[field]=nullptr;
        row[count]=nullptr;
        if(!list)return;
        json ids=json::array();
        std::unordered_set<Id> seen;
        for(Id i=0;i<list->count;++i){
            Id entry{};
            if(!Read(list->data+i*4,entry))return;
            if(entry==InvalidId)continue;
            if(!seen.insert(entry).second||!Resolve(base,dbRva,idField,entry))return;
            if(ids.size()<MaxDetail)ids.push_back(entry);
        }
        const auto after=Open(slot,8192);
        if(!after||after->data!=list->data||after->count!=list->count)return;
        row[count]=seen.size();
        row[field]=std::move(ids);
        if(seen.size()>MaxDetail)row["feature_ids_truncated"]=true;
    };
    refs(CGalacticObject::starbases,db::CStarbase,rt::CStarbase_id,"starbase_ids","starbase_count");
    if(v.intel>=2||v.owner==country){
        refs(CGalacticObject::megastructures,db::CMegaStructure,rt::CMegaStructure_id,"megastructure_ids","megastructure_count");
        refs(CGalacticObject::bypasses,db::CBypass,rt::CBypass_id,"bypass_ids","bypass_count");
    }
#ifdef M56_PRODUCTION
    std::int32_t ownClaims{};
    row["player_claims"]=claims::OwnCount(base,country,id,ownClaims)?json(ownClaims):json(nullptr);
#endif
}
}

json GalaxyChart(Address base,Id country_id,const json& params){
    const bool overview=params.value("overview",false);
    const auto fail=[&](const char* why,const char* status="unavailable_action")->json{
        return {{"status",status},{"reason",why},{"readback_complete",false},{"restart_offset",0},{"next_offset",nullptr}};
    };
    const auto country=Country(base,country_id);
    const auto world=Pointer(base+sdk::glob::g_CurrentGameState);
    const auto table=engine::OpenReferenceTable(base,db::CGalacticObject);
    Id hours{};
    if(!country||!world||!table.slots||!Read(world+rt::CGameState_date_hours,hours))return fail("galaxy_unavailable");
    const auto cap=CapitalSystem(base,country,country_id);
    const auto exact=params.value("system_id",InvalidId);
    const bool region=params.contains("jumps")||params.contains("center_system_id");
    const auto origin=region?params.value("center_system_id",cap):InvalidId;
    const auto radius=params.value("jumps",3u);
    const auto start=params.value("offset",0u),limit=params.value("limit",20u);
    const auto laneStart=params.value("lane_offset",0u);
    const auto window=params.value("window_id","");
    GalaxyView graph{base,country,country_id};
    if(region){
        if(origin==InvalidId||!graph.Access(origin,System(base,origin)).known)return fail("unknown_center_system","invalid_target");
        graph.Distances(origin,radius);
        if(!graph.complete)return fail("visible_hyperlane_readback_incomplete");
    }
    if(exact!=InvalidId&&!graph.Access(exact,System(base,exact)).known)return fail("unknown_system","invalid_target");
    auto filters=params;
    for(auto k:{"offset","limit","window_id","lane_offset"})filters.erase(k);
    filters["view"]=overview?"country_overview":"visible_system_map";
    if(region)filters["origin"]=origin;
    map_window::Window identity{world,country,country_id,filters.dump(),{}};
    std::vector<map_window::Member> order;
    bool complete=true;
    std::array<Id,5> intel{};
    std::unordered_map<Id,Id> counts;
    std::unordered_set<std::uint64_t> pairs;
    Id owned{},frontier{},surveyed{},unsurveyed{},unreadable{};
    const BodyContext context(base,country);
    for(Id i=0;i<table.capacity;++i){
        if(exact!=InvalidId&&i!=(exact&rt::TPdxRef_index_mask))continue;
        const auto sys=table.At(i);
        if(!sys)continue;
        Id id{};
        if(!Read(sys+rt::CGalacticObject_id,id)){complete=false;continue;}
        if(id==InvalidId||(id&rt::TPdxRef_index_mask)!=i||(exact!=InvalidId&&id!=exact)||
           (region&&!graph.jumps.contains(id)))continue;
        const auto v=graph.Access(id,sys);
        if(!v.readable)complete=false;
        if(!v.known)continue;
        ++intel[v.intel];
        if(v.owner==country_id)++owned;
        else if(v.owner!=InvalidId)++counts[v.owner];
        order.push_back({region?graph.jumps.at(id):0u,id,v.owner});
        bool neighbor=false;
        const bool edges=graph.Edges(sys,[&](Id other,Address){
            if(graph.knowledge.at(other).owner==country_id)neighbor=true;
            if(overview)pairs.insert((std::uint64_t((std::min)(id,other))<<32)|(std::max)(id,other));
            if(identity.order.size()<=65536)identity.order.push_back({id,other,InvalidId});
        });
        if(!edges)complete=false;
        if(v.owner==InvalidId&&neighbor)++frontier;
        if(overview){
            const auto s=ObserveSystem(base,country,country_id,sys,id,v,Threats{});
            if(!s.survey_readable)++unreadable;
            else if(s.surveyed)++surveyed;
            else ++unsurveyed;
        }
    }
    std::sort(order.begin(),order.end());
    identity.order.insert(identity.order.end(),order.begin(),order.end());
    const auto knownName=[&](Id id)->json{
        const auto c=Country(base,id);
        return c&&(id==country_id||diplomacy::Known(base,country_id,id))?
            Text(engine::PersistentName(base,c+CCountry::name)):json(nullptr);
    };
    json result{{"status","ok"},{"country_id",country_id},{"overview",overview},{"map",!overview},
        {"offset",start},{"limit",limit},{"values_as_of_hours",hours},{"capital_system_id",Ref(cap)},
        {"system_count",order.size()},{"visibility_scope","known_systems_only"},
        {"window_scope","visible_system_order_ownership_and_hyperlane_endpoints"}};
    json rows=json::array();
    std::size_t count=order.size();
    if(overview){
        std::vector<Id> owners;
        for(const auto& [id,n]:counts)if(n&&diplomacy::Known(base,country_id,id))owners.push_back(id);
        std::sort(owners.begin(),owners.end());
        for(const auto id:owners)identity.order.push_back({InvalidId,id,counts.at(id)});
        count=owners.size();
        for(std::size_t i=start;i<count&&rows.size()<limit;++i){
            const auto id=owners[i];
            rows.push_back({{"source_offset",i},{"country_id",id},{"name",knownName(id)},{"known_systems",counts.at(id)}});
        }
        const auto capital=cap==InvalidId?0:System(base,cap);
        result.update({{"owned_systems",owned},{"unclaimed_frontier_systems",frontier},
            {"capital_system",capital?Text(engine::PersistentName(base,capital+CGalacticObject::name)):json(nullptr)},
            {"visible_hyperlanes",pairs.size()},{"surveyed_systems",surveyed},{"unsurveyed_systems",unsurveyed},
            {"survey_unknown_systems",unreadable},{"known_empire_scope","contacted_owners_on_visible_map"},
            {"unresearched_anomalies",context.anomalies_readable?json(context.anomalies.size()):json(nullptr)}});
        for(std::size_t i=0;i<intel.size();++i)result["intel"][ChartIntel[i]]=intel[i];
        complete=complete&&!unreadable&&context.anomalies_readable;
    }else{
        if(region)result.update({{"center_system_id",origin},{"jumps",radius},{"distance_unit","known_hyperlane_jumps"}});
        const ChartFleets ownedFleets(base,country,country_id);
        const SystemRestrictions restrictions(country, country_id);
        const Threats threats(country);
        for(std::size_t i=start;i<count&&rows.size()<limit;++i){
            const auto [distance,id,owner]=order[i];
            const auto sys=System(base,id);
            if(!sys)return fail("galaxy_changed","resync_required");
            const auto v=Visible(base,country,country_id,sys);
            if(!v.known||v.owner!=owner)return fail("visible_owner_changed","resync_required");
            std::vector<Body> bodies;
            const auto s=ObserveSystem(base,country,country_id,sys,id,v,threats,&bodies);
            json row={{"source_offset",i},{"system_id",id},{"name",Text(engine::PersistentName(base,sys+CGalacticObject::name))},
                {"name_key",Text(engine::String(sys+CGalacticObject::name+CPersistentName::key))},
                {"x",Fixed(sys+CGalacticObject::coordinate+CCelestialCoordinate::x)},
                {"y",Fixed(sys+CGalacticObject::coordinate+CCelestialCoordinate::y)},
                {"owner_country_id",Ref(owner)},{"owner_name",owner==InvalidId?json(nullptr):knownName(owner)},
                {"intel",v.intel},{"intel_name",ChartIntel[v.intel]},{"surveyed",s.survey_readable?json(s.surveyed):json(nullptr)},
                {"hostile_threat",s.threat_readable?json(s.hostile):json(nullptr)}};
            restrictions.describe(row, country_id, id, v.known);
            if(region)row["distance_from_center"]=distance;
            if(!s.survey_readable)complete=false;
            bool colony=false,anomaly=false,coloniesReadable=s.survey_readable&&(v.intel>=2||owner==country_id);
            for(const auto& b:bodies)if(!b.kind){
                if(context.anomalies.contains(b.id))anomaly=true;
                Id ref{};
                if(coloniesReadable){
                    if(!Read(b.object+CPlanet::colony,ref))coloniesReadable=false;
                    else if(ref!=InvalidId)colony=true;
                }
            }
            row["has_colony"]=coloniesReadable?json(colony):json(nullptr);
            row["has_anomaly"]=s.survey_readable&&context.anomalies_readable?json(anomaly):json(nullptr);
            const auto here=ownedFleets.bySystem.find(id);
            row["own_fleet_count"]=ownedFleets.complete?json(here==ownedFleets.bySystem.end()?0:here->second.size()):json(nullptr);
            if(here!=ownedFleets.bySystem.end()&&ownedFleets.complete){
                const auto& f=here->second;
                row["own_fleet_ids"]=std::vector<Id>(f.begin(),f.begin()+(std::min<std::size_t>)(f.size(),MaxDetail));
                row["fleet_ids_truncated"]=f.size()>MaxDetail;
            }
            ChartFeatures(base,country_id,sys,id,v,row);
            Id n{};
            json lanes=json::array();
            if(!graph.Edges(sys,[&](Id other,Address edge){
                if(n++>=laneStart&&lanes.size()<MaxDetail)
                    lanes.push_back({{"to_system_id",other},{"length",Fixed(edge+CHyperlane::length)}});
            })){
                row["hyperlanes"]=nullptr;complete=false;
            }else{
                if(laneStart>n)return fail("lane_offset_out_of_range","invalid_request");
                row.update({{"hyperlane_count",n},{"lane_offset",laneStart},{"hyperlanes",std::move(lanes)}});
                if(laneStart+MaxDetail<n)row["next_lanes"]={{"system_id",id},{"lane_offset",laneStart+MaxDetail}};
            }
            rows.push_back(std::move(row));
        }
    }
    Id now{};
    if(Pointer(base+sdk::glob::g_CurrentGameState)!=world||Country(base,country_id)!=country||
       !Read(world+rt::CGameState_date_hours,now)||now!=hours)return fail("galaxy_changed","resync_required");
    const auto token=map_window::Bind(std::move(identity),window);
    if(token.empty())return fail(window.empty()?"map_window_too_large":"visible_map_changed","resync_required");
    if(start>count)return fail("map_offset_out_of_range","invalid_request");
    const auto end=start+rows.size();
    result.update({{"window_id",token},{"total_count",count},{"returned_count",rows.size()},
        {"readback_complete",complete},{"has_more",end<count},{"next_offset",end<count?json(end):json(nullptr)}});
    result[overview?"known_empires":"systems"]=std::move(rows);
    return result;
}
