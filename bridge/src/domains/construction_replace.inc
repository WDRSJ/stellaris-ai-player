// A replacement consumes a level, so preflight the source independently.
// BCEBE0 checks the destination only and can succeed on a protected source.
int CanRemoveSource(std::uintptr_t b,const Planet& p,std::uintptr_t source)noexcept{
    alignas(16) std::uintptr_t check[6]{b+sdk::cmd::destroy_district_command::kVtableRva,0,0,0,p.colony_id,source};
    __try{return reinterpret_cast<bool(*)(void*,void*)>(b+0x7852a0)(check,nullptr)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
bool ReplacementBusy(const std::vector<QueueItem>& items,std::string_view oldKey,std::string_view newKey){
    return std::ranges::any_of(items,[&](const auto& v){
        return v.type=="unknown"||((v.type=="district"||v.type=="replace_district")&&
            (v.key==oldKey||v.key==newKey||v.previous_district_key==oldKey||v.previous_district_key==newKey));
    });
}
json DistrictOptions(std::uintptr_t b,const Planet& p,std::uint32_t offset,std::uint32_t limit,const OptionFilters& f){
    if(!f.zone)return {{"reason","supply_owned_district_id"}};
    const auto db=Definitions(b,sdk::glob::TGameDatabase_CDistrictTypeDatabase_pInstance,65536);
    const auto resources=Definitions(b,sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance,MaxResourceDefinitions);
    auto source=ReplacementSource(b,p,*f.zone);
    if(!db||!resources||!source||!ReplaceDistrictProfile(b))return {{"reason","replacement_district_or_source_unavailable"}};
    auto def=Pointer(DistrictPointer(b,source->id)+sdk::ent::CDistrict::type);
    auto queue=ReadQueue(b,p);
    if(!IdentifiedQueue(queue))return {{"reason","queue_items_unavailable"},{"readback_complete",false}};
    const auto balances=charge::Read(b,Pointer(b+sdk::glob::g_CurrentGameState),p.country_id).balances;
    const int removable=CanRemoveSource(b,p,def);
    json options=json::array();
    std::uint32_t count{},unknown{},unknownVisibility{};
    limit=std::clamp(limit,1u,100u);
    CatalogScan scan(f.key.empty()?db->count:0u,offset,limit);
    for(std::uint32_t i=0;i<db->count;++i){
        if(scan.full(options.size()))break;
        if(!scan.take(i))continue;
        auto target=Pointer(db->data+i*sizeof(std::uintptr_t));
        auto key=engine::DefinitionKey(target);
        if(!target||key.empty()||key==source->key||(!f.key.empty()&&f.key!=key))continue;
        bool busy=ReplacementBusy(*queue,source->key,key);
        bool reserved=std::ranges::any_of(f.reserved,[&](const auto& x){
            return (std::get<0>(x)=="replace_district"&&std::get<2>(x)==source->id)||
                ((std::get<0>(x)=="district"||std::get<0>(x)=="replace_district")&&
                 (std::get<1>(x)==source->key||std::get<1>(x)==key));
        });
        if((busy||reserved)&&!f.include_queued)continue;
        ++scan.checks;
        auto test=Evaluate(b,p,target,nullptr,{},nullptr,true,InvalidId,"replace_district",nullptr,nullptr,def);
        if(test.status=="failed"){++unknown;continue;}
        if(f.buildable_only&&(test.status!="valid"||busy||reserved||removable!=1))continue;
        if(test.status!="valid"){
            scan.checks+=3;
            const auto visible=DefinitionPotential(b,p,target,false);
            if(visible<0)++unknownVisibility;
            if(visible!=1)continue;
        }
        if(!scan.show(count,options.size()))continue;
        json row=json::object();
        scan.mark(row);
        scan.checks+=2;
        auto q=Evaluate(b,p,target,nullptr,resources,&row,false,InvalidId,"replace_district",&balances,nullptr,def);
        bool allowed=removable==1&&q.status=="valid"&&!busy&&!reserved;
        if(q.status=="failed"||(f.buildable_only&&!allowed)){--count;++unknown;continue;}
        row["visibility_source"]=test.status=="valid"?"native_command":"native_requirements_and_potential";
        row["effective_cost"]=row.value("resource_cost",json(nullptr));
        auto label=engine::Localize(b,key);
        if(!label.empty())row["localized_name"]=label;
        row.update({{"planet_id",p.planet_id},{"colony_id",p.colony_id},{"district_id",source->id},
            {"previous_district_key",source->key},{"source_level",source->level},{"construction_key",key},
            {"construction_type","replace_district"},{"can_build",allowed},{"availability",allowed},{"queued",busy},
            {"availability_state",allowed?"available":"unavailable"},{"reserved",reserved},{"cost_complete",q.cost_raw.is_object()},
            {"cost_raw",q.cost_raw},{"native_valid",q.status=="valid"},{"status",allowed?"valid":"unavailable_slot"}});
        if(!allowed)row["reason"]=removable!=1?"district_source_protected":busy||reserved?"district_change_pending":q.reason;
        options.push_back(std::move(row));
    }
    json result={{"planet_id",p.planet_id},{"colony_id",p.colony_id},{"district_id",source->id},{"source_level",source->level},
        {"previous_district_key",source->key},{"source_removable",removable<0?json(nullptr):json(removable==1)},{"construction_queue",QueueView(queue)},
        {"total_count",count},{"unreadable",unknown},{"unknown_visibility_count",unknownVisibility},
        {"readback_complete",removable>=0&&!unknown&&!unknownVisibility},
        {"offset",offset},{"limit",limit},{"returned_count",options.size()},
        {"options",std::move(options)},{"has_more",offset<count&&count-offset>limit},
        {"next_offset",offset<count&&count-offset>limit?json(offset+limit):json(nullptr)}};
    scan.finish(result);
    if(removable!=1)result["source_reason"]=removable<0?"district_source_unknown":"district_source_protected";
    if(!SameConstructionSource(b,p,queue)||!source->unchanged(b,p)||
       Pointer(DistrictPointer(b,source->id)+sdk::ent::CDistrict::type)!=def)
        return {{"reason","replacement_source_or_queue_changed"},{"readback_complete",false}};
    DescribeQueue(p,queue,result);
    DescribeShipPosition(b,p,result);
    return result;
}
Prepared PrepareDistrict(std::uintptr_t b,const Planet& p,std::string_view key,std::uint32_t id,std::uint32_t index){
    auto source=ReplacementSource(b,p,id);
    if(!source||!ReplaceDistrictProfile(b)||source->key==key||key.empty())return {"invalid_construction","old_district_or_target_invalid"};
    auto def=Pointer(DistrictPointer(b,id)+sdk::ent::CDistrict::type);
    if(!def||CanRemoveSource(b,p,def)!=1)return {"unavailable_slot","district_source_protected_or_unknown"};
    auto queue=ReadQueue(b,p);
    if(!queue||ReplacementBusy(*queue,source->key,key))return {"unavailable_slot","district_target_queued_or_unverified"};
    auto db=Definitions(b,sdk::glob::TGameDatabase_CDistrictTypeDatabase_pInstance,65536);
    auto resources=Definitions(b,sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance,MaxResourceDefinitions);
    if(!db)return {"construction_data_unavailable","district_database_unavailable"};
    auto target=Definition(*db,key,index);
    if(!target)return {"invalid_construction","replacement_definition_missing"};
    auto r=Evaluate(b,p,target,nullptr,resources,nullptr,false,InvalidId,"replace_district",nullptr,nullptr,def);
    r.definition_slot=index;
    return r;
}
