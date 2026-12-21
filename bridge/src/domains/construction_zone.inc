// Enumerate concrete district slots, including those with no active zone.
// Never infer the slot ID from its ordinal or an existing zone reference.
bool ZoneBusy(const std::vector<QueueItem>& items,std::uint32_t slot){
    return std::ranges::any_of(items,[&](const auto& v){
        return v.type=="unknown"||(v.type=="zone"&&v.zone_id==slot);
    });
}
json ZoneOptions(std::uintptr_t b,const Planet& p,std::uint32_t offset,std::uint32_t limit,const OptionFilters& f){
    const auto db=Definitions(b,sdk::glob::TGameDatabase_CZoneTypeDatabase_pInstance,65536);
    const auto resources=Definitions(b,sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance,MaxResourceDefinitions);
    std::uint32_t skipped{};
    const auto sites=ZoneSites(b,p,f.zone.value_or(InvalidId),&skipped);
    if(!db||!sites||!ZoneProfile(b))return {{"reason","zone_definitions_or_slots_unavailable"}};
    if(f.zone&&sites->size()!=1)return {{"reason","zone_slot_not_in_owned_district"}};
    const auto queue=ReadQueue(b,p);
    const bool known=IdentifiedQueue(queue);
    std::unordered_set<std::uint32_t> queuedSlots,reservedSlots;
    if(queue)for(const auto& item:*queue)
        if(item.type=="zone"&&item.colony_id==p.colony_id)queuedSlots.insert(item.zone_id);
    for(const auto& identity:f.reserved)
        if(std::get<0>(identity)=="zone")reservedSlots.insert(std::get<2>(identity));
    const auto stable=[&]{
        std::uint32_t stillSkipped{};
        return SameConstructionSource(b,p,queue)&&ZoneSites(b,p,f.zone.value_or(InvalidId),&stillSkipped)==sites&&stillSkipped==skipped;
    };
    json options=json::array(),slots=json::array();
    limit=std::clamp(limit,1u,100u);
    std::uint32_t unreadableRosters{};
    auto describeSlot=[&](const ZoneSite& s){
        const bool busy=queuedSlots.contains(s.slot),reserved=reservedSlots.contains(s.slot);
        json inZone=0;
        if(s.zone!=InvalidId){
            const auto snapshot=SlotMembers(b,p,s);
            if(snapshot)inZone=snapshot->ids.size();
            else {inZone=nullptr;++unreadableRosters;}
        }
        return json{{"zone_slot_id",s.slot},{"zone_slot_index",s.index},{"district_id",s.district},
            {"district_key",s.districtKey},{"current_zone_id",s.zone==InvalidId?json(nullptr):json(s.zone)},
            {"current_zone_key",s.key.empty()?json(nullptr):json(s.key)},{"buildings_in_current_zone",inZone},{"building_reference_count",s.buildings},
            {"queued",known||busy?json(busy):json(nullptr)},{"reserved",reserved}};
    };
    std::map<std::string,std::uintptr_t> definitions;
    for(std::uint32_t i=0;i<db->count;++i){
        const auto definition=Pointer(db->data+i*sizeof(std::uintptr_t));
        auto key=engine::DefinitionKey(definition);
        if(!key.empty()&&(f.key.empty()||key==f.key))definitions.try_emplace(std::move(key),definition);
    }
    const auto combinationCount=sites->size()*definitions.size();
    if((!f.zone&&combinationCount>65536)||!known){
        const auto end=std::min<std::size_t>(sites->size(),std::size_t(offset)+limit);
        for(std::size_t i=offset;i<end;++i)slots.push_back(describeSlot(sites->at(i)));
        if(!stable())return {{"reason","zone_slots_changed_during_read"},{"readback_complete",false}};
        return {{"planet_id",p.planet_id},{"colony_id",p.colony_id},{"country_id",p.country_id},{"queue_id",p.queue_id},
            {"zone_slots",std::move(slots)},{"options",json::array()},{"construction_type","zone"},
            {"slot_page",true},{"requires_slot_filter",known},{"queue_filter_complete",known},{"zone_slot_count",sites->size()},{"unreadable_targets",skipped+unreadableRosters},
            {"readback_complete",known&&!skipped&&!unreadableRosters},{"catalog_hint",known?"filter_by_zone_slot_id":"queue_items_unavailable"},
            {"total_count",sites->size()},{"returned_count",offset<end?end-offset:0},{"has_more",end<sites->size()},
            {"offset",offset},{"next_offset",end<sites->size()?json(end):json(nullptr)}};
    }
    const auto balances=charge::Read(b,Pointer(b+sdk::glob::g_CurrentGameState),p.country_id).balances;
    CatalogScan scan(combinationCount,offset,limit);
    std::uint32_t count{},unknown{},unknownVisibility{};
    std::size_t first{};
    for(const auto& s:*sites){
        auto index=first;
        first+=definitions.size();
        json meta;
        const bool busy=queuedSlots.contains(s.slot),reserved=reservedSlots.contains(s.slot);
        if(slots.size()<8){meta=describeSlot(s);slots.push_back(meta);}
        if(scan.full(options.size())){if(slots.size()>=8)break;continue;}
        if(scan.sparse&&first<=offset)continue;
        if((busy||reserved)&&!f.include_queued){
            if(scan.sparse)scan.next=std::min(first,scan.from+CatalogScan::MaxSource);
            continue;
        }
        const auto slot=Resolve(b,sdk::db::CDistrictZoneSlot,rt::CDistrictZoneSlot_id,s.slot);
        const auto slotType=slot?Pointer(slot+0x18):0;
        const auto members=slotType?ReadArray(slotType,0x90,0x9C,65536):std::nullopt;
        std::unordered_set<std::uintptr_t> candidates;
        if(members)for(std::uint32_t i=0;i<members->count;++i){
            const auto item=Pointer(members->data+i*sizeof(std::uintptr_t));
            if(item)candidates.insert(item);else ++unknownVisibility;
        }
        if(!members)++unknownVisibility;
        for(const auto& [key,def]:definitions){
            if(scan.full(options.size()))break;
            if(!scan.take(index++))continue;
            if(!f.include_built&&key==s.key)continue;
            if(members&&key!=s.key&&!candidates.contains(def))continue;
            ++scan.checks;
            const auto test=Evaluate(b,p,def,nullptr,{},nullptr,true,InvalidId,"zone",nullptr,&s);
            if(test.status=="failed"){++unknown;continue;}
            if(f.buildable_only&&(test.status!="valid"||key==s.key||busy||reserved))continue;
            if(key!=s.key&&test.status!="valid"){
                if(members)scan.checks+=3;
                const int visible=members?SlotPotential(b,p.colony_id,def,slotType):-1;
                if(visible<0)++unknownVisibility;
                if(visible!=1)continue;
            }
            if(!scan.show(count,options.size()))continue;
            if(meta.is_null())meta=describeSlot(s);
            json row=meta;
            scan.checks+=2;
            scan.mark(row);
            auto result=Evaluate(b,p,def,nullptr,resources,&row,false,InvalidId,"zone",&balances,&s);
            auto available=result.status=="valid"&&key!=s.key&&!busy&&!reserved;
            if(result.status=="failed"||(f.buildable_only&&!available)){--count;++unknown;continue;}
            row["visibility_source"]=key==s.key?"owned_zone":test.status=="valid"?"native_command":"native_slot_potential";
            row.update({{"construction_type","zone"},{"construction_key",key},{"planet_id",p.planet_id},
                {"colony_id",p.colony_id},{"can_build",available},{"availability",available},
                {"availability_state",available?"available":"unavailable"},{"native_valid",result.status=="valid"},
                {"built",s.key==key},{"cost_complete",result.cost_raw.is_object()},{"cost_raw",result.cost_raw},
                {"status",available?"valid":"unavailable_slot"},{"effective_cost",row.value("resource_cost",json(nullptr))}});
            if(!available)row["reason"]=busy||reserved?"zone_slot_reserved":s.key==key?"zone_already_active":
                result.reason.empty()?"native_zone_validation_unavailable":result.reason;
            auto label=engine::Localize(b,key);
            if(!label.empty())row["localized_name"]=label;
            options.push_back(std::move(row));
        }
    }
    json result={{"planet_id",p.planet_id},{"colony_id",p.colony_id},{"country_id",p.country_id},{"queue_id",p.queue_id},
        {"carrier_id",p.carrier_id},{"carrier_type",p.ship?"ship":"planet"},{"construction_type","zone"},
        {"construction_queue",QueueView(queue)},{"zone_slots",std::move(slots)},{"zone_slot_count",sites->size()},
        {"zone_slots_truncated",sites->size()>8},{"unfiltered_entries",combinationCount},{"total_count",count},
        {"total_entries",count},{"unknown_native_count",unknown},{"unknown_visibility_count",unknownVisibility},
        {"unreadable_targets",skipped+unreadableRosters},{"queue_filter_complete",known},
        {"readback_complete",!skipped&&!unknown&&!unknownVisibility&&!unreadableRosters},{"offset",offset},{"limit",limit},
        {"returned_count",options.size()},{"options",std::move(options)},{"has_more",offset<count&&count-offset>limit},
        {"next_offset",offset<count&&count-offset>limit?json(offset+limit):json(nullptr)}};
    scan.finish(result);
    if(sites->size()>8)result["zone_slots_next_page"]={{"management",true},{"section","zones"},
        {"colony_id",p.colony_id},{"offset",8}};
    if(!stable())
        return {{"reason","zone_slots_changed_during_read"},{"readback_complete",false}};
    DescribeQueue(p,queue,result);
    DescribeShipPosition(b,p,result);
    return result;
}
Prepared PrepareZone(std::uintptr_t b,const Planet& p,std::string_view key,std::uint32_t slot,std::uint32_t index){
    auto s=OwnedZoneSlot(b,p,slot);
    if(!s||!ZoneProfile(b)||s->key==key||key.empty())return {"invalid_construction","zone_slot_or_target_invalid"};
    auto queue=ReadQueue(b,p);
    if(!queue||ZoneBusy(*queue,slot))return {"unavailable_slot","zone_slot_queued_or_unverified"};
    const auto db=Definitions(b,sdk::glob::TGameDatabase_CZoneTypeDatabase_pInstance,65536);
    const auto resources=Definitions(b,sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance,MaxResourceDefinitions);
    if(!db)return {"construction_data_unavailable","zone_definitions_unavailable"};
    const auto def=Definition(*db,key,index);
    if(!def)return {"invalid_construction","zone_definition_missing"};
    auto r=Evaluate(b,p,def,nullptr,resources,nullptr,false,InvalidId,"zone",nullptr,&*s);
    r.definition_slot=index;
    return r;
}
