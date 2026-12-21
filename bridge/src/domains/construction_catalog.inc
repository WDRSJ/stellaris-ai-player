// Page large catalogs by source position before eligibility or visibility
// checks. Keep room for a probe, three potential calls and two quote checks.
struct CatalogScan {
    static constexpr std::size_t DenseLimit=2048,MaxSource=256,CheckLimit=512;
    std::size_t total,from,limit,next,checks{};
    bool sparse;
    CatalogScan(std::size_t n,std::uint32_t offset,std::uint32_t width)
        :total(n),from(offset),limit(width),next(offset),sparse(n>DenseLimit){}
    bool full(std::size_t visible)const{
        return sparse&&(next>=total||visible>=limit||next-from>=MaxSource||checks+6>CheckLimit);
    }
    bool take(std::size_t index){
        if(!sparse)return true;
        if(index<from)return false;
        next=index+1;
        return true;
    }
    bool show(std::uint32_t& matches,std::size_t visible)const{
        const auto match=matches++;
        return (sparse||match>=from)&&visible<limit;
    }
    void mark(json& row)const{if(sparse)row["source_offset"]=next-1;}
    void finish(json& page)const{
        if(!sparse)return;
        page.update({{"sparse_page",true},{"catalog_scope","source_candidates"},{"source_total_count",total},
            {"source_offset",from},{"source_end",next},{"source_scanned",next-from},
            {"source_scan_limit",MaxSource},{"validation_call_upper_bound",checks},{"validation_call_limit",CheckLimit},
            {"total_count",nullptr},{"total_entries",nullptr},{"has_more",next<total},
            {"next_offset",next<total?json(next):json(nullptr)}});
        if(from>total)page.update({{"catalog_hint","source_offset_out_of_range"},{"readback_complete",false}});
    }
};

// Same full-ID and parent checks as ReadDistrictLevels, indexed once per
// page instead of rereading every live district for each candidate key.
struct DistrictIndex {
    std::map<std::string,DistrictLevels> levels;
    std::uint64_t built{};
    std::size_t instances{};
    bool read(std::uintptr_t b,const Planet& p){
        const auto ids=References(p.colony,0x88,ent::CColony::districts);
        if(!ids)return false;
        std::unordered_set<std::uint32_t> seen;
        for(auto id:*ids){
            if(id==InvalidId)continue;
            const auto d=Resolve(b,sdk::db::CDistrict,rt::CDistrict_id,id);
            std::uint32_t value{};
            if(!d||!seen.insert(id).second||Pointer(d+0x18)!=p.colony||
               !Read(d+ent::CDistrict::level,value)||value>INT32_MAX)return false;
            const auto key=engine::DefinitionKey(Pointer(d+ent::CDistrict::type));
            if(key.empty())return false;
            auto& group=levels[key];
            if(value>UINT32_MAX-group.total||!group.by_id.emplace(id,value).second)return false;
            group.total+=value;
            built+=value;
            ++instances;
        }
        return References(p.colony,0x88,ent::CColony::districts)==ids;
    }
};

// District orders target the colony. Each building order instead targets
// one active zone, including its generation, district and slot.
json ConstructionSites(std::uintptr_t b,const Planet& p,const OptionFilters& filter,
    const std::optional<std::vector<Zone>>& zones,bool slotsComplete,
    const std::optional<std::vector<QueueItem>>& queue,bool queueKnown,std::size_t combinations,
    std::uint32_t offset,std::uint32_t limit){
    const bool district=filter.type!="building",buildings=filter.type!="district";
    const auto total=std::size_t(district)+(buildings&&zones?zones->size():0);
    const auto end=std::min(total,std::size_t(offset)+limit);
    std::uint32_t unknown{};
    json rows=json::array();
    for(std::size_t index=offset;index<end;++index){
        const bool isDistrict=district&&!index;
        const auto* kind=isDistrict?"district":"building";
        json query={{"planet_id",p.planet_id},{"construction_type",kind},{"buildable_only",filter.buildable_only},
            {"include_queued",filter.include_queued},{"include_built",filter.include_built},{"detail",filter.detail},
            {"limit",limit}};
        if(!filter.key.empty())query["construction_key"]=filter.key;
        json row={{"source_offset",index},{"planet_id",p.planet_id},{"colony_id",p.colony_id},
            {"construction_type",kind},{"site_kind",isDistrict?"colony":"zone"}};
        if(isDistrict){
            DistrictIndex existing;
            if(existing.read(b,p)){
                row["district_count"]=existing.instances;
                row["built_district_levels"]=existing.built;
            }else{
                row["district_count"]=row["built_district_levels"]=nullptr;
                ++unknown;
            }
            row["inspect_site"]={{"management",true},{"section","districts"},{"colony_id",p.colony_id}};
        }else{
            const auto& z=zones->at(index-std::size_t(district));
            const auto d=Resolve(b,sdk::db::CDistrict,rt::CDistrict_id,z.district_id);
            const auto snapshot=SnapshotAt(b,p,{z.id,z.district_id,z.slot_id,z.slot_index,z.buildings,z.object,d},"*");
            const auto capacity=MaxBuildings(b,p,z.object);
            query["zone_id"]=z.id;
            row.update({{"zone_id",z.id},{"zone_key",z.key},{"zone_slot_id",z.slot_id},{"zone_slot_index",z.slot_index},
                {"district_id",z.district_id},{"district_key",z.district_key},
                {"inspect_site",{{"management",true},{"section","buildings"},{"colony_id",p.colony_id},{"zone_id",z.id}}}});
            std::uint32_t level{};
            if(d&&Read(d+ent::CDistrict::level,level)&&level<=INT32_MAX)row["district_level"]=level;
            else {row["district_level"]=nullptr;++unknown;}
            if(!DescribeCapacity(p,z.id,z.slot_id,capacity,z.buildings,snapshot,queue,row))++unknown;
            if(!z.key.empty())row["zone_name"]=engine::Localize(b,z.key);
            if(!z.district_key.empty())row["district_name"]=engine::Localize(b,z.district_key);
        }
        row["site_query"]=std::move(query);
        rows.push_back(std::move(row));
    }
    if(buildings){
        bool complete{};
        auto latest=Zones(b,p,{},&complete,false);
        if(latest)std::ranges::sort(*latest,{},&Zone::id);
        if(latest!=zones||complete!=slotsComplete)
            return {{"reason","construction_sites_changed_during_read"},{"readback_complete",false}};
    }
    if(!SameConstructionSource(b,p,queue))return {{"reason","construction_scope_or_queue_changed"},{"readback_complete",false}};
    json result={{"country_id",p.country_id},{"planet_id",p.planet_id},{"colony_id",p.colony_id},
        {"carrier_type",p.ship?"ship":"planet"},{"carrier_id",p.carrier_id},
        {"queue_id",p.queue_id!=InvalidId?json(p.queue_id):json(nullptr)},{"queue_status",QueueStatus(p)},
        {"site_page",true},{"requires_site_filter",combinations>65536},{"catalog_hint","select_site_query"},
        {"construction_site_count",total},{"source_combination_count",combinations},
        {"options",json::array()},{"offset",offset},{"limit",limit},{"returned_count",rows.size()},
        {"total_count",total},{"total_entries",total},{"has_more",end<total},{"next_offset",end<total?json(end):json(nullptr)},
        {"queue_filter_complete",queueKnown},{"unreadable_targets",unknown},{"catalog_scope","construction_sites"},
        {"readback_complete",!unknown&&(!buildings||(zones&&slotsComplete))&&(filter.include_queued||queueKnown)},
        {"construction_sites",std::move(rows)}};
    DescribeQueue(p,queue,result);
    DescribeShipPosition(b,p,result);
    return result;
}
