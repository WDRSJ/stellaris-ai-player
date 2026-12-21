// Read occupied and empty slots independently of the buildable catalog.
// Capacity comes from the engine for this country and this zone. A null
// zone is a specialization site with no building slots to inspect yet.
json SlotPage(std::uintptr_t b,const Planet& p,std::uint32_t district,std::uint32_t slot,
              std::uint32_t offset,std::uint32_t limit){
    std::uint32_t gaps{},visible{},occupied{};
    auto sites=ZoneSites(b,p,slot,&gaps);
    const auto skipped=gaps;
    if(!sites)return {{"available",false},{"reason","owned_district_slots_unreadable_or_ambiguous"}};
    const auto queue=ReadQueue(b,p);
    const bool known=queue&&std::ranges::none_of(*queue,[](const QueueItem& item){return item.type=="unknown";});
    json rows=json::array();
    for(const auto& s:*sites){
        if(district!=InvalidId&&s.district!=district)continue;
        if(s.zone!=InvalidId)++occupied;
        if(visible++<offset||rows.size()>=limit)continue;
        json row={{"planet_id",p.planet_id},{"colony_id",p.colony_id},{"district_id",s.district},
            {"district_key",s.districtKey},{"zone_slot_id",s.slot},{"zone_slot_index",s.index},
            {"zone_id",nullptr},{"zone_key",nullptr},{"occupied",s.zone!=InvalidId},
            {"buildings_in_zone",s.zone==InvalidId?json(0):json(nullptr)},{"max_buildings",nullptr},{"free_building_slots",nullptr},
            {"queued",known?json(false):json(nullptr)}};
        if(s.zone!=InvalidId){
            const auto z=Resolve(b,sdk::db::CZone,rt::CZone_id,s.zone);
            auto capacity=z?MaxBuildings(b,p,z):-1;
            row["zone_id"]=s.zone;
            row["zone_key"]=s.key;
            auto label=engine::Localize(b,s.key);
            if(!label.empty())row["zone_name"]=std::move(label);
            auto membership=SlotMembers(b,p,s);
            if(!DescribeCapacity(p,s.zone,s.slot,capacity,s.buildings,membership,queue,row))++gaps;
        }
        if(queue)for(const auto& item:*queue){
            if(item.type!="zone"||item.zone_id!=s.slot||item.district_id!=s.district||item.colony_id!=p.colony_id)continue;
            row["queued"]=true;
            row["queue_item_id"]=item.item_id;
            row["queued_zone_key"]=item.key;
            break;
        }
        rows.push_back(std::move(row));
    }
    if(slot!=InvalidId&&visible!=1)return {{"available",false},{"reason","zone_slot_not_in_owned_district"}};
    std::uint32_t stillSkipped{};
    if(!SameConstructionSource(b,p,queue)||ZoneSites(b,p,slot,&stillSkipped)!=sites||stillSkipped!=skipped)
        return {{"available",false},{"reason","colony_scope_or_zone_changed"}};
    return {{"available",true},{"section","zones"},{"country_id",p.country_id},{"colony_id",p.colony_id},
        {"planet_id",p.planet_id},{"carrier_type",p.ship?"ship":"planet"},{"carrier_id",p.carrier_id},
        {"total_count",visible},{"occupied_slot_count",occupied},{"offset",offset},{"limit",limit},
        {"unreadable_targets",gaps},{"queue_filter_complete",known},{"readback_complete",!gaps&&known},
        {"next_offset",offset<visible&&visible-offset>limit?json(offset+limit):json(nullptr)},{"rows",std::move(rows)}};
}

json QueuePage(std::uintptr_t b,const Planet& p,std::uint32_t item,std::uint32_t offset,std::uint32_t limit){
    std::string_view why;
    const auto list=QueueItems(b,p,why);
    if(!list)return {{"available",false},{"section","queue"},{"reason",why.empty()?"colony_queue_unavailable":why}};
    auto start=offset;
    if(item!=InvalidId){
        const auto it=std::ranges::find(*list,item,&QueueItem::item_id);
        if(it==list->end())return {{"available",false},{"reason","item_not_in_owned_queue"}};
        start=static_cast<std::uint32_t>(it-list->begin());
        limit=1;
    }
    auto rows=QueueView(list,start,limit);
    std::uint32_t slots{},gaps{};
    std::uint8_t disabled{};
    const bool header=Read(p.queue+ent::CConstructionQueue::simultaneous,slots)&&
        Read(p.queue+ent::CConstructionQueue::disabled,disabled);
    for(auto& row:rows){
        const auto& order=list->at(row.at("position").get<std::size_t>());
        row.update({{"queue_id",p.queue_id},{"planet_id",p.planet_id},{"owner_colony_id",p.colony_id},
            {"in_parallel_slot",header?json(row.at("position")<slots):json(nullptr)}});
        if(!order.readback_reason.empty()||order.type=="unknown"||order.type=="other")++gaps;
        if(!order.key.empty()){
            const auto name=engine::Localize(b,order.key);
            if(!name.empty())row["localized_name"]=name;
        }
    }
    const auto now=RevalidateColony(b,p.country_id,p.colony_id,p.owned_slot);
    if(!now.reason.empty()||now.target.colony!=p.colony||now.target.carrier!=p.carrier||now.target.queue!=p.queue)
        return {{"available",false},{"reason","colony_scope_changed"}};
    const auto ids=ReadQueueIds(b,p);
    if(!ids||!std::ranges::equal(*ids,*list,std::equal_to<>{},std::identity{},&QueueItem::item_id))
        return {{"available",false},{"reason","construction_queue_changed"}};
    const auto total=item==InvalidId?list->size():1;
    return {{"available",true},{"section","queue"},{"country_id",p.country_id},{"colony_id",p.colony_id},
        {"planet_id",p.planet_id},{"carrier_type",p.ship?"ship":"planet"},{"carrier_id",p.carrier_id},
        {"queue_id",p.queue_id},{"queue_length",list->size()},{"parallel_slots",header?json(slots):json(nullptr)},
        {"disabled",header?json(bool(disabled)):json(nullptr)},{"unreadable_targets",gaps},
        {"readback_complete",header&&!gaps},{"total_count",total},{"offset",offset},{"limit",limit},
        {"next_offset",offset<total&&total-offset>limit?json(offset+limit):json(nullptr)},{"rows",std::move(rows)}};
}
