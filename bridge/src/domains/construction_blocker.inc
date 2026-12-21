// Adapted from Yidhar/stellaris-mcp OutlinerManager::GetClearableBlockersJson
// and ClearBlockerJson (MIT). The owned carrier, native command and receipts
// are supplied by the local construction path.
struct Feature {
    std::string key;
    bool blocked;
    std::uintptr_t object,definition,category;
};

std::optional<Feature> ReadFeature(std::uintptr_t base,const Planet& p,std::uint32_t id) {
    const auto object=Resolve(base,sdk::db::CDeposit,rt::CDeposit_id,id);
    std::uint32_t kind{},holder{};
    std::uint8_t killed{};
    if(!object||!Read(object+ent::CDeposit::killed,killed)||killed||
       !Read(object+ent::CDeposit::deposit_holder+8,kind)||kind||
       !Read(object+ent::CDeposit::deposit_holder+12,holder)||holder!=p.carrier_id)return {};
    const auto definition=Pointer(object+ent::CDeposit::type);
    const auto category=definition?Pointer(definition+0xb8):0;
    std::uint8_t normal_terrain{};
    // The 4.6.2 planet UI tests category +9 against zero before enabling
    // clearing. The standard blocker category stores 0, ordinary terrain 0xff.
    if(!category||!Read(category+9,normal_terrain))return {};
    auto key=engine::DefinitionKey(definition);
    if(key.empty())return {};
    return Feature{std::move(key),normal_terrain==0,object,definition,category};
}

// CDepositType's planet modifier uses the same fixed-point entries and
// definition table as the ship designer. Keep unrecognized keys identifiable
// by native type and do not substitute an empty modifier for an unreadable one.
bool FeatureModifiers(std::uintptr_t base,std::uintptr_t definition,std::uint32_t start,
                      std::uint32_t limit,json& row,bool& more) {
    constexpr std::size_t Modifier=0x7e0;
    row["modifiers"]=nullptr;
    row["modifier_offset"]=start;
    const auto modifier=ReadArray(definition+Modifier,rt::CModifier_entries,rt::CModifier_entry_count,65536);
    if(!modifier)return false;
    row["modifier_count"]=modifier->count;
    const auto end=std::min(modifier->count,start+limit);
    more|=end<modifier->count;
    std::uint32_t types{};
    const auto defs=Pointer(base+sdk::glob::CModifier_Definitions);
    if(start<end&&(!defs||!Read(base+sdk::glob::CModifier_Definitions+rt::CModifierDefinitions_count,types)))return false;
    auto rows=json::array();
    for(std::uint32_t i=start;i<end;++i){
        const auto entry=modifier->data+i*rt::CModifier_entry_size;
        std::int64_t raw{};
        std::uint32_t type{};
        if(!Read(entry,raw)||!Read(entry+rt::CModifierEntry_type,type)||type>=types)return false;
        const auto key=engine::String(defs+type*rt::CModifierDefinition_size+0x10);
        rows.push_back({{"source_offset",i},{"type_id",type},{"key",key.empty()?json(nullptr):json(key)},{"value_raw",std::to_string(raw)}});
    }
    row["modifiers"]=std::move(rows);
    return true;
}

Prepared PrepareBlocker(std::uintptr_t base,const Planet& p,std::string_view key,std::uint32_t deposit) {
    if(!p.planet)return {"invalid_target","blocker_requires_a_planet_colony"};
    if(!BlockerProfile(base))return {"unavailable_action","blocker_buildable_profile_unverified"};
    const auto refs=References(p.planet,0x60,0x6c);
    if(!refs)return {"construction_data_unavailable","deposit_roster_unreadable"};
    if(std::ranges::count(*refs,deposit)!=1)return {"invalid_target","deposit_not_unique_on_owned_planet"};
    const auto feature=ReadFeature(base,p,deposit);
    if(!feature||!feature->blocked)return {"invalid_target","deposit_not_a_readable_blocker"};
    if(!key.empty()&&key!=feature->key)return {"invalid_target","blocker_definition_changed"};
    const auto queue=ReadQueue(base,p);
    if(p.queue&&!IdentifiedQueue(queue))return {"construction_data_unavailable","blocker_queue_unverified"};
    if(queue&&std::ranges::any_of(*queue,[&](const auto& item) {
        return item.type==BlockerAction&&item.deposit_id==deposit;
    }))return {"unavailable_slot","blocker_already_queued"};

    const auto resources=Definitions(base,sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance,MaxResourceDefinitions);
    auto ready=Evaluate(base,p,0,nullptr,resources,nullptr,false,InvalidId,BlockerAction,nullptr,nullptr,0,deposit);
    ready.key=feature->key;
    return ready;
}

json BlockerOptions(std::uintptr_t base,const Planet& p,std::uint32_t offset,std::uint32_t limit,
    const OptionFilters& filter) {
    if(!p.planet)return {{"reason","blocker_requires_a_planet_colony"}};
    if(!BlockerProfile(base))return {{"reason","blocker_buildable_profile_unverified"}};
    const auto refs=References(p.planet,0x60,0x6c);
    if(!refs)return {{"reason","deposit_roster_unreadable"}};
    std::string_view readback_reason;
    const auto queue=QueueItems(base,p,readback_reason);
    const bool queueKnown=IdentifiedQueue(queue);
    auto queued=filter.reserved_blockers;
    if(queue)for(const auto& item:*queue)
        if(item.type==BlockerAction)queued.insert(item.deposit_id);
    const auto resources=Definitions(base,sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance,MaxResourceDefinitions);
    const auto balances=filter.detail?charge::Read(base,Pointer(base+sdk::glob::g_CurrentGameState),p.country_id).balances:json(nullptr);
    json rows=json::array();
    std::set<std::uint32_t> seen;
    std::uint32_t matches{},unreadable{};
    limit=std::clamp(limit,1u,100u);
    CatalogScan scan(filter.deposit?0u:refs->size(),offset,limit);
    for(std::size_t i=0;i<refs->size();++i){
        if(scan.full(rows.size()))break;
        const auto id=refs->at(i);
        if(filter.deposit&&id!=*filter.deposit)continue;
        const auto unique=seen.insert(id).second;
        if(!scan.take(i))continue;
        const auto feature=ReadFeature(base,p,id);
        if(!feature||!unique){++unreadable;continue;}
        if(!feature->blocked||(!filter.key.empty()&&feature->key!=filter.key))continue;
        const bool pending=queued.contains(id);
        if((pending||!queueKnown)&&(!filter.include_queued||filter.buildable_only))continue;
        Prepared probe;
        if(filter.buildable_only){
            ++scan.checks;
            probe=Evaluate(base,p,0,nullptr,{},nullptr,true,InvalidId,BlockerAction,nullptr,nullptr,0,id);
            if(probe.status!="valid"){
                unreadable+=probe.status=="failed";
                continue;
            }
        }
        if(!scan.show(matches,rows.size()))continue;
        json row={{"construction_type",BlockerAction},{"construction_key",feature->key},
                  {"deposit_id",id},{"is_blocker",true},{"colony_id",p.colony_id},{"planet_id",p.planet_id},
                  {"queued",queueKnown||pending?json(pending):json(nullptr)}};
        if(pending||!queueKnown){
            row["can_build"]=false;
            row["native_valid"]=nullptr;
            row["reason"]=pending?"blocker_already_queued":"blocker_queue_unverified";
        }else{
            scan.checks+=2;
            const auto verdict=Evaluate(base,p,0,nullptr,resources,&row,false,InvalidId,BlockerAction,
                &balances,nullptr,0,id);
            if(verdict.status=="failed")++unreadable;
            if(filter.buildable_only&&verdict.status!="valid"){--matches;continue;}
            row["can_build"]=verdict.status=="valid";
            row["native_valid"]=verdict.status=="failed"?json(nullptr):row["can_build"];
            if(!verdict.reason.empty())row["reason"]=verdict.reason;
            row["effective_cost"]=row.value("resource_cost",json(nullptr));
            row["cost_complete"]=verdict.cost_raw.is_object();
            if(verdict.cost_raw.is_object())row["cost_raw"]=verdict.cost_raw;
            row["arguments"]={{"planet_id",p.planet_id},{"construction_type",BlockerAction},{"deposit_id",id}};
            if(!feature->key.empty())row["arguments"]["construction_key"]=feature->key;
        }
        engine::Describe(base,feature->key,row);
        scan.mark(row);
        rows.push_back(std::move(row));
    }
    const auto returned=rows.size();
    const auto end=offset+returned;
    json result={{"country_id",p.country_id},{"planet_id",p.planet_id},{"colony_id",p.colony_id},
            {"queue_id",p.queue?json(p.queue_id):json(nullptr)},{"queue_status",QueueStatus(p)},
            {"construction_queue",QueueView(queue)},{"queue_filter_complete",queueKnown},
            {"readback_complete",unreadable==0&&queueKnown},{"unreadable_deposits",unreadable},
            {"offset",offset},{"limit",limit},{"total_count",matches},{"returned_count",returned},
            {"has_more",end<matches},{"next_offset",end<matches?json(end):json(nullptr)},{"options",std::move(rows)}};
    scan.finish(result);
    if(!SameConstructionSource(base,p,queue)||References(p.planet,0x60,0x6c)!=refs)
        return {{"reason","deposit_roster_or_queue_changed"},{"readback_complete",false}};
    DescribeQueue(p,queue,result);
    return result;
}
