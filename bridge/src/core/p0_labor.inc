// The commands write *absolute* limits (785800/785B70) and invalidate the
// colony. Reassigning pops happens later, outside the command's execution.
namespace labor {
using Raw=std::int64_t;
constexpr std::array verbs{"set_job_limit","set_automated_job_limit","set_favorite_job"};
constexpr std::array factories{cmd::change_job_priority_command::kFactoryRva,
    cmd::change_job_automated_workforce_limit_command::kFactoryRva,cmd::set_favorite_job_command::kFactoryRva};
bool handles(unsigned k){return k>=JobLimit&&k<=FavoriteJob;}
Kind kind(const J& p){
    auto it=std::find(verbs.begin(),verbs.end(),p.value("action",""));
    return it==verbs.end()?Proposal:Kind(JobLimit+(it-verbs.begin()));
}
bool ready(unsigned k){
    return handles(k)&&localProfile(k)&&Pointer(base+layouts[k].table)==base+0x1caf90&&
           Pointer(base+factories[k-JobLimit])==0x30b928ec8348ULL;
}
struct Refs {
    Ptr header{},data{};Id count{};
    bool open(const Planet& p,bool jobs){
        header=p.colony+(jobs?0x38:CColony::pop_groups+8);
        data=Pointer(header);count=get(header+12);
        return count<=16384&&(!count||data);
    }
    bool stable()const{return header&&data==Pointer(header)&&count==get(header+12);}
    bool snapshot(std::vector<Id>& ids)const{
        ids.resize(count);
        return (!count||engine::Copy(ids.data(),data,count*sizeof(Id)))&&stable();
    }
    bool unchanged(const std::vector<Id>& ids)const{
        if(ids.size()!=count||!stable())return false;
        for(Id i=0;i<count;++i)if(get(data+4*i)!=ids[i])return false;
        return stable();
    }
    Id at(Id i)const{return i<count?get(data+i*4):InvalidId;}
};
J localized(const std::string& key){
    const auto value=engine::Localize(base,key);
    return value.empty()?J(nullptr):J(value);
}
Ptr group(const Planet& p,Id id){
    auto g=Resolve(base,sdk::db::CPopGroup,sdk::rt::CPopGroup_id,id);
    std::uint16_t flags{};
    return g&&get(g+CPopGroup::planet)==p.colony_id&&Read(g+0x188,flags)&&!(flags&1)?g:0;
}
J population(const Planet& p,Id id){
    auto g=group(p,id);
    std::uint16_t flags{};
    std::int32_t pop{},growth{},start{};
    Raw habit{};
    if(!g||!Read(g+0x188,flags)||!Read(g+CPopGroup::size,pop)||pop<0||
       !Read(g+CPopGroup::last_month_growth,growth)||!Read(g+CPopGroup::month_start_size,start))return nullptr;
    const auto key=g+CPopGroup::key;
    auto species=get(key+SPopGroupKey::species);
    auto type=Pointer(key+SPopGroupKey::category),approval=Pointer(g+CPopGroup::approval_modifier);
    auto category=engine::DefinitionKey(type);
    if(species==InvalidId||category.empty())return nullptr;
    J r={{"colony_id",p.colony_id},{"pop_group_id",id},{"species_id",species},{"category_key",category},
         {"size",pop},{"last_month_growth",growth},{"month_start_size",start},{"enslaved",bool(flags&4)},
         {"category_name",localized("pop_cat_"+category)},{"can_procreate",bool(flags&8)},
         {"can_crossbreed",bool(flags&16)},{"can_vote",bool(flags&32)},{"habitability",nullptr},
         // The 4.6.2 serializer at 73882F..73895F emits these bits in
         // token order 3F66..3F6A,4691. They are eligibility, not jobs.
         {"can_fill_drone_job",bool(flags&64)},{"can_fill_worker_job",bool(flags&128)},
         {"can_fill_specialist_job",bool(flags&256)},{"can_fill_ruler_job",bool(flags&512)},
         {"can_fill_precursor_job",bool(flags&1024)},{"can_follow_ideology",bool(flags&2048)}};
    if(Read(g+CPopGroup::habitability,habit)){
        r["habitability_raw"]=habit;
        r["habitability"]=double(habit)/exchange::unit;
    }
    // CPopGroup::Write (73868A) saves the approval modifier definition
    // under token 3E7F. This is an identifier, not a happiness percentage.
    auto modifier=engine::DefinitionKey(approval);
    r["approval_modifier_key"]=modifier.empty()?J(nullptr):J(modifier);
    if(!modifier.empty())r["approval_modifier_name"]=localized(modifier);
    std::uint16_t check{};
    if(group(p,id)!=g||Pointer(key+SPopGroupKey::category)!=type||get(key+SPopGroupKey::species)!=species||
       get(g+CPopGroup::size)!=static_cast<Id>(pop)||!Read(g+0x188,check)||check!=flags||
       Pointer(g+CPopGroup::approval_modifier)!=approval)return nullptr;
    return r;
}
struct Job {
    Ptr obj{},def{},stratum{},preferred{};
    Id id{InvalidId},colony{InvalidId},country{InvalidId};
    std::string key;
    Raw workers{},robots{},bonus{},maxWorkers{},maxRobots{},limit{},automatedLimit{},requested{};
    bool knownPreference{};
    bool favorite()const{return preferred==def;}
    // EF3AA0 toggles the job type within a single stratum. A replacement
    // implicitly clears the earlier preference in that same stratum.
    bool preference(const Planet& p){
        stratum=Pointer(def+0xb80);preferred=0;
        auto map=p.colony+0x1060;
        auto n=get(map+16);
        if(!stratum||n>16384)return false;
        if(!n)return get(map+16)==0;
        auto data=Pointer(map+8);
        auto mask=get(map+20);
        std::uint8_t pad{};
        if(!data||mask>65535||!Read(map+24,pad))return false;
        Id seen{};
        for(Id i=0;i<=mask+pad&&seen<n;++i){
            auto cell=data+i*24;
            std::uint8_t used{};
            if(!Read(cell+4,used))return false;
            if(!used)continue;
            ++seen;
            if(Pointer(cell+8)!=stratum)continue;
            if(preferred)return false;
            preferred=Pointer(cell+16);
            if(!preferred||Pointer(preferred+0xb80)!=stratum)return false;
        }
        std::uint8_t check{};
        return seen==n&&get(map+16)==n&&Pointer(map+8)==data&&get(map+20)==mask&&
               Read(map+24,check)&&pad==check;
    }
    bool load(const Planet& p,Id target,bool readPreference=true){
        id=target;country=p.country_id;colony=p.colony_id;
        obj=Resolve(base,sdk::db::CPopJob,sdk::rt::CPopJob_id,target);
        std::uint8_t killed{};
        if(!obj||get(obj+CPopJob::planet)!=colony||!Read(obj+CPopJob::killed,killed)||(killed&1))return false;
        def=Pointer(obj+CPopJob::type);key=engine::DefinitionKey(def);
        if(!def||key.empty()||!Read(obj+CPopJob::workforce,workers)||!Read(obj+CPopJob::automated_workforce,robots)||
           !Read(obj+CPopJob::max_workforce,maxWorkers)||!Read(obj+CPopJob::bonus_workforce,bonus)||
           !Read(obj+CPopJob::workforce_limit,limit)||!Read(obj+CPopJob::automated_workforce_limit,automatedLimit)||
           !Read(obj+0x120,maxRobots))return false;
        stratum=Pointer(def+0xb80);
        knownPreference=readPreference&&preference(p);
        return true;
    }
    bool currentObject()const{
        std::uint8_t killed{};
        return obj&&Resolve(base,sdk::db::CPopJob,sdk::rt::CPopJob_id,id)==obj&&
            get(obj+CPopJob::planet)==colony&&Pointer(obj+CPopJob::type)==def&&
            Read(obj+CPopJob::killed,killed)&&!(killed&1);
    }
    // The engine also allocates dormant fallback slots for other pop
    // classes. They have a -1 sentinel in both caps, no assigned groups,
    // and no live group reference. They are not vacant jobs.
    bool dormant(const Planet& p)const{
        return maxWorkers<0&&maxRobots<0&&workers<0&&robots<0&&!get(obj+0x154)&&
               !group(p,get(obj+CPopJob::pop_group));
    }
    Raw current(Kind k)const{return k==JobLimit?limit:automatedLimit;}
    Raw maximum(Kind k)const{return k==JobLimit?maxWorkers:maxRobots;}
    bool request(Kind k,const J& a){
        if(k==FavoriteJob)return knownPreference&&a.contains("favorite")&&a.at("favorite").is_boolean()&&
            a.at("favorite")!=favorite();
        if(!a.contains("workforce_limit_raw"))return false;
        auto& v=a.at("workforce_limit_raw");
        if(!v.is_number_integer()||v<0||v>9007199254740991LL)return false;
        requested=v.get<Raw>();
        return requested<=maximum(k)&&requested!=current(k);
    }
    bool bind(const Planet& p,Id target,Ptr type=0){
        Refs refs;
        if(!refs.open(p,true))return false;
        Id found=InvalidId;
        for(Id i=0;i<refs.count;++i){
            auto v=refs.at(i);
            if(v==InvalidId)continue;
            if(type){
                auto j=Resolve(base,sdk::db::CPopJob,sdk::rt::CPopJob_id,v);
                if(!j||Pointer(j+CPopJob::type)!=type)continue;
            }else if(v!=target)continue;
            if(found!=InvalidId)return false;
            found=v;
        }
        return found!=InvalidId&&load(p,found)&&!dormant(p)&&(!type||def==type)&&refs.stable()&&currentObject();
    }
    J args(Kind k)const{
        J a={{"action",verbs[k-JobLimit]},{"colony_id",colony},{"job_id",id},{"commit",true}};
        if(k==FavoriteJob)a["favorite"]=!favorite();
        else a["workforce_limit_raw"]=requested;
        return a;
    }
};
bool allocate(const Job& j,Kind k,Ptr& cmd)noexcept{
    __try{
        cmd=reinterpret_cast<Ptr(*)()>(base+factories[k-JobLimit])();
        if(!cmd||Pointer(cmd)!=base+layouts[k].table||get(cmd+32)!=InvalidId||get(cmd+36)!=InvalidId)return false;
        *reinterpret_cast<Id*>(cmd+32)=j.country;
        *reinterpret_cast<Id*>(cmd+36)=k==FavoriteJob?j.colony:j.id;
        if(k==FavoriteJob)*reinterpret_cast<Ptr*>(cmd+40)=j.def;
        else *reinterpret_cast<Raw*>(cmd+40)=j.requested;
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool validate(const Job& j,Kind k,Ptr& cmd,J& info){
    if(!ready(k)||!allocate(j,k,cmd)){info["reason"]="job_command_unavailable";return false;}
    if(exchange::validate(cmd,k,info))return true;
    info["reason"]=info.at("native_valid").is_null()?"job_validation_unavailable":"job_native_rejection";
    return false;
}
bool decode(Ptr cmd,Record& r){
    auto k=r.kind;
    if(!ready(k)||Pointer(cmd)!=base+layouts[k].table||get(cmd+32)!=r.country)return false;
    auto target=get(cmd+36),colony=target;
    if(k!=FavoriteJob){
        auto j=Resolve(base,sdk::db::CPopJob,sdk::rt::CPopJob_id,target);
        if(!j)return false;
        colony=get(j+CPopJob::planet);
    }
    auto entry=construction::ResolveColony(base,r.country,colony);
    Job j;
    if(!entry.reason.empty())return false;
    if(k==FavoriteJob){
        auto def=Pointer(cmd+40);
        if(!def||!j.bind(entry.target,InvalidId,def)||!j.knownPreference)return false;
    }else if(!j.bind(entry.target,target)||!Read(cmd+40,j.requested)||j.requested<0||j.requested>j.maximum(k)||
             j.requested==j.current(k))return false;
    r.method="set_domain_control";r.args=j.args(k);return true;
}
bool result(const Planet& p,const Job& before,Kind k,J& e){
    Job after;
    if(!after.bind(p,before.id)||before.obj!=after.obj||before.def!=after.def)return false;
    e["job_id"]=before.id;e["job_key"]=before.key;
    if(k==FavoriteJob){
        if(!before.knownPreference||!after.knownPreference||before.stratum!=after.stratum||before.favorite()==after.favorite()||
           (before.favorite()&&after.preferred))return false;
        e["favorite_before"]=before.favorite();e["favorite"]=after.favorite();
        e["previous_favorite_key"]=before.preferred?J(engine::DefinitionKey(before.preferred)):J(nullptr);
    }else{
        e["previous_workforce_limit_raw"]=before.current(k);
        e["workforce_limit_raw"]=after.current(k);
        e["limit_kind"]=k==AutomatedJobLimit?"automated":"regular";
        if(k==AutomatedJobLimit){
            e["previous_automated_workforce_limit_raw"]=before.automatedLimit;
            e["automated_workforce_limit_raw"]=after.automatedLimit;
        }
        if(before.current(k)==before.requested||after.current(k)!=before.requested)return false;
    }
    e["completed"]=true;e["confirmed_scope"]="job_setting";e["workforce_reallocation_verified"]=false;
    return true;
}
J units(Raw value){return value>=0?J(double(value)/exchange::unit):J(nullptr);}
struct Workforce {
    struct Stratum {
        Id jobs{},unknownWorkers{},unknownAutomation{};
        double workers{},bonus{},robots{};
        struct Amount {
            double sum{};
            Id known{};
            void add(Raw raw){if(raw>=0){sum+=double(raw)/exchange::unit;++known;}}
            J total(Id count)const{return known==count?J(sum):J(nullptr);}
        } capacity,automatedCapacity,limit,automatedLimit;
        void add(const Job& j){
            ++jobs;
            capacity.add(j.maxWorkers);automatedCapacity.add(j.maxRobots);
            limit.add(j.limit);automatedLimit.add(j.automatedLimit);
            if(j.workers>=0){
                workers+=double(j.workers)/exchange::unit;
                bonus+=double(j.bonus)/exchange::unit;
            }else ++unknownWorkers;
            if(j.robots>=0)robots+=double(j.robots)/exchange::unit;
            else ++unknownAutomation;
        }
        J view()const{
            return {{"job_count",jobs},{"workforce",workers},{"effective_workforce",workers+bonus},
                    {"automated_workforce",robots},{"unknown_workforce_jobs",unknownWorkers},
                    {"max_workforce",capacity.total(jobs)},{"max_automated_workforce",automatedCapacity.total(jobs)},
                    {"workforce_limit",limit.total(jobs)},{"automated_workforce_limit",automatedLimit.total(jobs)},
                    {"jobs_with_max_workforce",capacity.known},{"jobs_with_max_automated_workforce",automatedCapacity.known},
                    {"jobs_with_workforce_limit",limit.known},{"jobs_with_automated_workforce_limit",automatedLimit.known},
                    {"unknown_automation_jobs",unknownAutomation}};
        }
    } all;
    std::map<std::string,Stratum> strata;
    void add(const Job& j){
        all.add(j);
        strata[engine::DefinitionKey(j.stratum)].add(j);
    }
    J view(Id unreadable,Id from)const{
        J r=all.view(),rows=J::array();
        Id index{};
        for(const auto& [key,group]:strata){
            if(index++<from)continue;
            if(rows.size()==8)break;
            auto row=group.view();
            row["stratum_key"]=key.empty()?J(nullptr):J(key);
            rows.push_back(std::move(row));
        }
        r.update({{"scope","all_readable_active_jobs"},{"unreadable_jobs",unreadable},
                  {"strata_count",strata.size()},{"stratum_offset",from},{"more_strata",from+rows.size()<strata.size()},
                  {"next_stratum_offset",from+rows.size()<strata.size()?J(from+rows.size()):J(nullptr)},
                  {"strata",std::move(rows)}});
        return r;
    }
};
// Invert only the assignment cells on jobs belonging to this colony.
// The fallback CPopJob::pop_group field supplies no assigned amount. A
// group with no cells cannot be labelled as unemployed from this alone.
struct Assignment {
    Id groupId{};
    std::int32_t amount{};
    bool operator==(const Assignment&)const=default;
};
static_assert(sizeof(Assignment)==8);
bool assignedJobs(const Planet& p,Id id,Id from,J& populationRow){
    auto g=group(p,id);
    if(!g)return false;
    Refs jobs;
    std::vector<Id> roster;
    J rows=J::array();
    Id count{},unreadable{},budget=1024*1024;
    Raw total{};
    const bool readable=jobs.open(p,true)&&jobs.snapshot(roster);
    if(readable){
        std::set<Id> seen;
        std::vector<Assignment> cells;
        for(Id jobId:roster){
            Job job;
            if(jobId==InvalidId||!seen.insert(jobId).second||!job.load(p,jobId,false)){++unreadable;continue;}
            if(job.dormant(p))continue;
            const auto data=Pointer(job.obj+0x148);
            auto n=get(job.obj+0x154);
            if(n>16384||n>budget||(n&&!data)){++unreadable;continue;}
            budget-=n;
            cells.resize(n);
            if(n&&!engine::Copy(cells.data(),data,n*sizeof(Assignment))){++unreadable;continue;}
            Raw amount{};
            Id matches{},first{};
            bool valid=true;
            for(Id i=0;i<n;++i){
                const auto& cell=cells[i];
                if(cell.groupId!=id)continue;
                Assignment check{};
                if(cell.amount<0||!Read(data+i*sizeof(Assignment),check)||!(cell==check)){valid=false;break;}
                if(!matches)first=i;
                ++matches;
                amount+=cell.amount;
            }
            if(!valid||data!=Pointer(job.obj+0x148)||n!=get(job.obj+0x154)||!job.currentObject()){
                ++unreadable;continue;
            }
            if(!matches)continue;
            total+=amount;
            const auto index=count++;
            if(index<from||rows.size()>=16)continue;
            auto stratum=engine::DefinitionKey(job.stratum);
            rows.push_back({{"job_id",jobId},{"job_key",job.key},{"job_name",localized("job_"+job.key)},
                {"stratum_key",stratum.empty()?J(nullptr):J(stratum)},{"amount",amount},
                {"source_cell_count",matches},{"first_assignment_index",first},{"assignment_index",index}});
        }
        if(!jobs.unchanged(roster))return false;
    }
    if(group(p,id)!=g||get(g+CPopGroup::key+SPopGroupKey::species)!=populationRow.at("species_id")||
       get(g+CPopGroup::size)!=populationRow.at("size"))return false;
    auto stop=from+static_cast<Id>(rows.size());
    populationRow.update({{"assignment_scope","group_jobs"},{"assignment_offset",from},
        {"assignment_count",readable?J(count):J(nullptr)},{"assignment_page_complete",readable&&!unreadable&&from<=count},
        {"assignment_unreadable",readable?J(unreadable):J(nullptr)},{"observed_assigned_amount",readable?J(total):J(nullptr)},
        {"assigned_amount",readable&&!unreadable?J(total):J(nullptr)},{"next_assignment_offset",stop<count?J(stop):J(nullptr)},
        {"assigned_jobs",std::move(rows)}});
    if(!readable||unreadable||from>count)populationRow["assignment_reason"]=!readable?"colony_job_roster_unavailable":
        unreadable?"job_assignments_incomplete":"assignment_offset_out_of_range";
    return true;
}
J pageRow(const Planet& p,Id id,const J& query){
    Job j;
    if(!j.load(p,id))return nullptr;
    if(j.dormant(p))return nullptr;
    J a=J::array(),assigned=J::array();
    J favoriteValid=nullptr;
    auto add=[&](Kind k){
        auto args=j.args(k);args.erase("commit");
        J e={{"action",args.at("action")},{"arguments",args},{"native_valid",nullptr}};
        exchange::Preview probe{k};
        validate(j,k,probe.cmd,e);
        if(k==FavoriteJob)favoriteValid=e.at("native_valid");
        a.push_back(std::move(e));
    };
    if(j.knownPreference)add(FavoriteJob);
    for(auto k:{JobLimit,AutomatedJobLimit}){
        const auto* field=k==JobLimit?"workforce_limit_raw":"automated_workforce_limit_raw";
        if(query.contains(field)){
            auto raw=query.at(field).get<Raw>();
            j.requested=raw;
            if(raw>=0&&raw<=j.maximum(k)&&raw!=j.current(k))add(k);
            else{
                auto args=j.args(k);args.erase("commit");
                a.push_back({{"action",args.at("action")},{"arguments",args},{"native_valid",nullptr},
                    {"reason",raw==j.current(k)?"already_set":"outside_native_workforce_range"}});
            }
            continue;
        }
        for(Raw value:{Raw(0),j.maximum(k)})if(j.maximum(k)>0&&value!=j.current(k)){
            j.requested=value;
            add(k);
        }
    }
    // 919E4D iterates 8-byte rows. 919960 writes a group reference
    // followed by its signed amount. Advance by source cells, including
    // invalid ones, so one stale group cannot stall continuation.
    const auto data=Pointer(j.obj+0x148);
    auto count=get(j.obj+0x154),from=query.contains("assignment_offset")?num(query,"assignment_offset"):0;
    bool readable=count<=16384&&(!count||data);
    Id stop=readable?std::min(count,from+16):0,missing{};
    if(readable)for(Id i=from;i<stop;++i){
        Assignment entry{},check{};
        if(!Read(data+8*i,entry)||entry.amount<0){++missing;continue;}
        auto g=group(p,entry.groupId);
        if(!g){++missing;continue;}
        auto species=get(g+CPopGroup::key+SPopGroupKey::species);
        auto category=engine::DefinitionKey(Pointer(g+CPopGroup::key+SPopGroupKey::category));
        if(!Read(data+8*i,check)||!(check==entry)||group(p,entry.groupId)!=g){++missing;continue;}
        assigned.push_back({{"pop_group_id",entry.groupId},{"amount",entry.amount},{"assignment_index",i},
            {"species_id",species==InvalidId?J(nullptr):J(species)},{"category_key",category.empty()?J(nullptr):J(category)}});
    }
    if(!j.currentObject()||data!=Pointer(j.obj+0x148)||count!=get(j.obj+0x154))return nullptr;
    auto fallback=get(j.obj+CPopJob::pop_group);
    auto stratum=engine::DefinitionKey(j.stratum);
    Id flags{};
    J canPrioritize=Read(j.def+0x960,flags)?J((flags&3)==3):J(nullptr); // native 458420
    return {{"colony_id",p.colony_id},{"job_id",j.id},{"job_key",j.key},{"job_name",localized("job_"+j.key)},
        {"stratum_key",stratum.empty()?J(nullptr):J(stratum)},{"stratum_name",stratum.empty()?J(nullptr):localized("pop_cat_"+stratum)},
        {"can_prioritize",canPrioritize},{"favorite_change_native_valid",favoriteValid},
        {"pop_group_id",group(p,fallback)?J(fallback):J(nullptr)},{"raw_per_unit",exchange::unit},
        {"workforce",units(j.workers)},{"automated_workforce",units(j.robots)},
        {"workforce_raw",j.workers},{"automated_workforce_raw",j.robots},{"bonus_workforce_raw",j.bonus},
        {"effective_workforce",j.workers>=0?J((double(j.workers)+double(j.bonus))/exchange::unit):J(nullptr)},
        {"max_workforce",units(j.maxWorkers)},{"max_automated_workforce",units(j.maxRobots)},
        {"workforce_limit",units(j.limit)},{"automated_workforce_limit",units(j.automatedLimit)},
        {"bonus_workforce",double(j.bonus)/exchange::unit},{"max_workforce_raw",j.maxWorkers},
        {"max_automated_workforce_raw",j.maxRobots},{"workforce_limit_raw",j.limit},
        {"automated_workforce_limit_raw",j.automatedLimit},{"favorite",j.knownPreference?J(j.favorite()):J(nullptr)},
        {"stratum_favorite_key",j.knownPreference&&j.preferred?J(engine::DefinitionKey(j.preferred)):J(nullptr)},
        {"assignment_scope","job_group_cells"},{"assigned_groups",std::move(assigned)},{"assignment_count",readable?J(count):J(nullptr)},
        {"assignment_reason",!readable?J("job_assignments_unavailable"):from>count?J("assignment_offset_out_of_range"):
            missing?J("pop_group_assignments_incomplete"):J(nullptr)},
        {"assignment_offset",from},{"assignment_page_complete",readable&&from<=count&&!missing},
        {"assignment_unreadable",readable?J(missing):J(nullptr)},
        {"next_assignment_offset",readable&&stop<count?J(stop):J(nullptr)},{"actions",std::move(a)}};
}
}
