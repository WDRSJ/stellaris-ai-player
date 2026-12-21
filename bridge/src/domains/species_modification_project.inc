// Included by economy_research.cpp. A modification project carries *pairs*
// of full species and colony references. The carrier planet and the colony
// are different databases even when their low slot numbers happen to agree.
namespace modification {
namespace special=sdk::ent::CSpecialProjectInstance;
namespace groupFields=sdk::ent::CPopGroup;
using Populations=std::map<Id,std::uint64_t>;
using Targets=std::vector<reforms::Target>;
constexpr Ptr ProjectsOffset=country_fields::events+sdk::ent::CCountryEventManager::special_project;
constexpr Ptr NextProjectOffset=0x2A18,ProjectAreaRva=0x906E90;
static_assert(ProjectsOffset==0x2990&&special::id==0x1C&&special::convert_to==0x1D0&&
    special::species==0x1D8&&groupFields::key+sdk::ent::SPopGroupKey::species==0x198&&
    groupFields::size==0x3D0&&colony_fields::pop_groups==0x18);

bool ProjectProfile(Ptr image)noexcept{
    return engine::EngineAllocatorProfile(image)&&
        engine::Pointer(image+0x1EDBBEF)==0x4100002A18838B44ULL&&
        engine::Pointer(image+0x1EDBC18)==0x894890FEA293A3E8ULL&&
        engine::Pointer(image+0x1EDBC2F)==0x8B8D48FE3BBE0CE8ULL&&
        engine::Pointer(image+SpeciesProjectCost)==0x54894818245C8948ULL&&
        engine::Pointer(image+0x905E21)==0x485EEB000FFDDAE8ULL&&
        engine::Pointer(image+ProjectAreaRva)==0xB98320EC83485340ULL;
}

using species_scope::Population;

bool Resident(Ptr image,Id c,Id subject){
    const auto list=construction::OwnedColonies(image,c);
    if(!list.readable)return false;
    for(const auto& entry:list.entries){
        Populations counts;
        if(entry.reason.empty()&&Population(image,entry.target,counts)&&counts.contains(subject))return true;
    }
    return false;
}

std::uint64_t Total(const Targets& targets,bool source){
    std::uint64_t n{};
    for(const auto& t:targets)n+=source?t.source:t.destination;
    return n;
}
Json ColonyIds(const Targets& targets){
    Json ids=Json::array();
    for(const auto& t:targets)ids.push_back(t.colony);
    return ids;
}
Json PopulationRows(const Targets& before,const Targets* after=nullptr){
    Json rows=Json::array();
    for(std::size_t i=0;i<before.size();++i){
        const auto& t=before[i];
        Json row{{"colony_id",t.colony},{"source_before",t.source},{"destination_before",t.destination}};
        if(after&&i<after->size()&&(*after)[i].colony==t.colony)
            row.update({{"source_after",(*after)[i].source},{"destination_after",(*after)[i].destination}});
        rows.push_back(std::move(row));
    }
    return rows;
}

const char* Select(Ptr image,Ptr actor,Id c,Id source,Id destination,const Json& request,Targets& targets,
                   bool& all,bool follow=false){
    if(source==destination||source==engine::InvalidId||destination==engine::InvalidId)return "species_source_and_template_must_differ";
    const bool exact=request.contains("colony_ids");
    std::set<Id> wanted;
    if(exact){
        const auto& ids=request.at("colony_ids");
        if(!ids.is_array()||ids.empty()||ids.size()>MaxTargets)return "species_project_requires_1_to_256_colony_ids";
        for(const auto& v:ids)if(!Ref(v)||!wanted.insert(v.get<Id>()).second)return "species_project_invalid_or_duplicate_colony_id";
    }
    const auto list=construction::OwnedColonies(image,c);
    if(!list.readable)return "species_project_colonies_unreadable";
    std::map<Id,reforms::Target> byId;
    bool complete=true;
    for(const auto& entry:list.entries){
        const auto& p=entry.target;
        if(!entry.reason.empty()||p.country!=actor||p.country_id!=c){complete=false;continue;}
        if(follow&&exact&&!wanted.contains(p.colony_id))continue;
        Populations counts;
        if(!Population(image,p,counts)){complete=false;continue;}
        const auto from=counts[source],to=counts[destination];
        if(!follow&&!from)continue;
        if(from>INT32_MAX||to>INT32_MAX)return "species_project_population_out_of_range";
        const reforms::Target item{p.colony_id,from,to};
        if(!byId.emplace(p.colony_id,item).second)return "species_project_colony_ambiguous";
        if(!exact)targets.push_back(item);
    }
    if(!exact&&!complete)return "all_source_colonies_unconfirmed";
    if(exact)for(const auto& v:request.at("colony_ids")){
        const auto it=byId.find(v.get<Id>());
        if(it==byId.end())return follow?"species_project_population_incomplete":"selected_colony_not_owned_or_source_population_unconfirmed";
        targets.push_back(it->second);
    }
    all=!follow&&complete&&byId.size()==targets.size();
    if(targets.empty())return "no_source_population_in_owned_colonies";
    if(targets.size()>MaxTargets)return "species_project_select_up_to_256_colonies";
    if(!follow&&Total(targets,true)>INT32_MAX)return "species_project_population_out_of_range";
    if(!authority::Actor(image,c,actor))return "species_project_actor_changed";
    return nullptr;
}

bool ReadPairs(Ptr image,Ptr at,Id& source,Json& ids,Id maximum=static_cast<Id>(MaxTargets)){
    const auto rows=ReadArray(at,maximum);
    if(!rows||!rows->size)return false;
    std::set<Id> seen;
    ids=Json::array();
    for(Id i=0;i<rows->size;++i){
        NativePair pair{};
        if(!rows->Read(i,pair)||pair.table!=image+sdk::vt::NSpeciesModification_SSpeciesColonyPair||
           pair.speciesId==engine::InvalidId||pair.colony==engine::InvalidId||!seen.insert(pair.colony).second)return false;
        if(!i)source=pair.speciesId;
        else if(source!=pair.speciesId)return false;
        ids.push_back(pair.colony);
    }
    const auto after=ReadArray(at,maximum);
    return after&&after->size==rows->size&&after->data==rows->data;
}

bool Price(Ptr image,Ptr actor,Ptr target,Ptr pairs,std::int64_t& result)noexcept{
    result=INT64_MIN;
    __try {
        return reinterpret_cast<std::int64_t*(*)(std::int64_t*,Ptr,Ptr,Ptr,void*)>(image+SpeciesProjectCost)(
            &result,actor,target,pairs,nullptr)==&result&&result>=0;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
int Area(Ptr image,Ptr project)noexcept{
    __try {return reinterpret_cast<std::uint8_t(*)(Ptr)>(image+ProjectAreaRva)(project);}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}

// The event manager uses a compact array, not CPdxArray. A present optional
// containing zero means the roster was stable and the project was absent.
std::optional<Ptr> Project(Ptr actor,Id id){
    const auto list=actor+ProjectsOffset;
    Id n{},after{};
    const auto rows=engine::Pointer(list);
    if(!actor||!engine::Read(list+12,n)||n>4096||(n&&!rows))return {};
    Ptr result{};
    for(Id i=0;i<n;++i){
        const auto p=engine::Pointer(rows+i*sizeof(Ptr));
        Id candidate{};
        if(!p||!engine::Read(p+special::id,candidate))return {};
        if(candidate!=id)continue;
        if(result)return {};
        result=p;
    }
    if(engine::Pointer(list)!=rows||!engine::Read(list+12,after)||after!=n)return {};
    return result;
}
bool NextProject(Ptr actor,Id& id){
    if(!engine::Read(actor+NextProjectOffset,id)||id>=0x7FFFFFFFu)return false;
    const auto found=Project(actor,id);
    return found&&!*found;
}
bool MatchProject(Ptr image,Ptr instance,const reforms::Witness& state,Id& status){
    Id c{},id{},src{},dst{};
    Json ids;
    return instance&&(!state.instance||instance==state.instance)&&
        engine::Read(instance+0x18,c)&&c==state.country&&engine::Read(instance+special::id,id)&&id==state.project&&
        engine::Read(instance+special::convert_to,dst)&&dst==state.destination&&
        ReadPairs(image,instance+special::species,src,ids,state.uplifting?4096u:static_cast<Id>(MaxTargets))&&
        src==state.source&&ids==ColonyIds(state.targets)&&
        engine::Read(instance+special::status,status)&&status<=5;
}
const char* StateName(Id status){
    switch(status){
        case 0:return "available";
        case 1:return "in_progress";
        case 2:return "completed";
        case 4:return "failed";
        default:return "native_state_other";
    }
}
void Research(Ptr image,const reforms::Witness& state,Json& out){
    constexpr std::array names{"physics","society","engineering"};
    const auto area=Area(image,state.instance);
    if(area<0||static_cast<unsigned>(area)>=names.size())return;
    out["research_area"]=names[area];
    const auto tech=state.actor+country_fields::tech_status;
    if(engine::Pointer(tech+0x10)!=state.actor)return;
    const auto address=tech+0x48+24*area;
    const auto queue=ReadArray(address,4096);
    if(!queue)return;
    Ptr item{};
    Id slot{};
    for(Id i=0;i<queue->size;++i){
        const auto row=queue->data+0x28ull*i;
        Id ref{};
        if(!engine::Read(row+sdk::ent::CTechQueueItem::special_project,ref))return;
        if(ref!=state.project)continue;
        if(item)return;
        item=row;slot=i;
    }
    const auto after=ReadArray(address,4096);
    if(!after||queue->data!=after->data||queue->size!=after->size)return;
    out["native_research_queued"]=bool(item);
    if(!item)return;
    out["project_queue_index"]=slot;
    std::int64_t done{},cost{};
    if(ReadResearchItemAmounts(image,item,state.actor,state.country,done,cost)&&done>=0&&cost>=0)
        out.update({{"last_progress_raw",done},{"progress_needed_raw",cost}});
}
} // namespace modification
