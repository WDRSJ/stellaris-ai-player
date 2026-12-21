// 1469D0D..1469D38 and 8DDE7B read the bound country's recruitment
// module, including external candidates. CanHireLeader alone tests only
// training and affordability, so it cannot establish pool membership.
bool Recruitment(Ptr b,Ptr country,std::vector<Id>& pool){
    static_assert(cf::type+0x20==0x2f48);
    if(!country||Pointer(b+0x1469d0d)!=0x4800002f48888b48ULL||Pointer(b+0x1469d38)!=0x8b4c90ff474103e8ULL||
       Pointer(b+0x8dde7b)!=0x3441634828718b48ULL||Pointer(b+0x8ddebd)!=0x3d8b480774205f39ULL)return false;
    const auto module=Pointer(country+cf::type+0x20);
    if(!module||module==Pointer(b+0x3358d50))return false;
    const auto data=Pointer(module+0x28);
    Id count{};
    if(!Read(module+0x34,count)||count>65536||(count&&!data))return false;
    pool.resize(count);
    if((count&&!engine::Copy(pool.data(),data,sizeof(Id)*count))||
       !Is(country+cf::type+0x20,module)||!Is(module+0x28,data)||!Is(module+0x34,count))return false;
    std::set<Id> unique;
    for(const auto id:pool)if(id==InvalidId||!unique.insert(id).second)return false;
    return true;
}
namespace {
struct Capacity {int slots{},used{};std::int64_t experience{},cost{};};
// 110B343 and 110B568 are the per-class tooltip values. An empire can
// go over capacity. The UI reports two multipliers, never a hard gate.
bool ReadCapacity(Ptr b,Ptr actor,Ptr cls,Capacity& output)noexcept{
    if(!cls||!actor||Pointer(b+0x110b343)!=0x8df88bff706ed8e8ULL||Pointer(b+0x110b568)!=0x85c72bff7130a3e8ULL||
       Pointer(b+0x110b608)!=0x86a0baff713283e8ULL||Pointer(b+0x110b634)!=0x108b48ff7130b7e8ULL||
       Pointer(b+0x812220)!=0x57565508245c8948ULL||Pointer(b+0x81e610)!=0x6c894808245c8948ULL||
       Pointer(b+0x81e890)!=0x4856415756555340ULL||Pointer(b+0x81e6f0)!=0x57565518245c8948ULL)return false;
    __try{
        output.slots=reinterpret_cast<int(*)(Ptr,Ptr,void*)>(b+0x812220)(actor,cls,nullptr);
        output.used=reinterpret_cast<int(*)(Ptr,Ptr)>(b+0x81e610)(actor,cls);
        output.experience=100000;
        output.cost=100000;
        if(output.slots<0||output.used<0)return false;
        if(output.used<=output.slots)return true;
        using Measure=std::int64_t*(*)(Ptr,std::int64_t*,Ptr);
        return reinterpret_cast<Measure>(b+0x81e890)(actor,&output.experience,cls)==&output.experience&&
               reinterpret_cast<Measure>(b+0x81e6f0)(actor,&output.cost,cls)==&output.cost;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
J RecruitmentInfo(Ptr b,Id c,Ptr actor,const std::vector<Id>& hired,const std::vector<Id>& pool,Id now){
    J result={{"pool_count",pool.size()},{"hired_count",hired.size()},{"class_capacity",J::array()}};
    // 817F79 computes the next refresh from absolute day and the gameplay
    // define. The displayed day is the following boundary when modulo is zero.
    std::int32_t period{};
    if(Pointer(b+0x817ed1)==0xb8fd63aa408b8d41ULL&&Pointer(b+0x817f79)==0x4102b42c94058b44ULL&&
       Pointer(b+0x817f80)==0x8d43c22b44f8f741ULL&&Read(b+0x335ac14,period)&&period>0&&now>=0x29c55c0&&now!=InvalidId){
        const auto left=period-((now-0x29c55c0)/24u)%period;
        result["refresh_interval_days"]=period;
        result["days_until_refresh"]=left;
        result["next_refresh_hours_raw"]=std::uint64_t(now)+std::uint64_t(left)*24;
    }
    if(!authority::Actor(b,c,actor)||!fleet_native::FrameReady(b))return result;
    std::set<Ptr> classes;
    bool covered=true;
    Id pending{};
    for(const auto* ids:{&hired,&pool})for(auto id:*ids){
        const auto person=engine::Resolve(b,sdk::db::CLeader,sdk::rt::CLeader_id,id);
        if(!person){covered=false;continue;}
        if(ids==&hired){
            std::int32_t points{};
            if(!Is(person+lf::country,c)||!Read(person+lf::available_trait_selections,points)||points<0){covered=false;continue;}
            if(points)++pending;
        }
        const auto cls=Pointer(person+lf::class_);
        if(!classes.insert(cls).second)continue;
        const auto name=engine::DefinitionKey(cls);
        Capacity cap;
        if(name.empty()||!ReadCapacity(b,actor,cls,cap)){covered=false;continue;}
        J row={{"class_key",name},{"capacity",cap.slots},{"used",cap.used},
            {"over_capacity",std::max(0,cap.used-cap.slots)},{"experience_multiplier_raw",std::to_string(cap.experience)},
            {"cost_multiplier_raw",std::to_string(cap.cost)},{"raw_per_unit",100000}};
        auto label=engine::Localize(b,name);
        if(!label.empty())row["localized_name"]=std::move(label);
        result["class_capacity"].push_back(std::move(row));
    }
    result["class_scope"]="hired_and_recruitment_pool";
    result["summary_complete"]=covered;
    result["leaders_with_unspent_points"]=covered?J(pending):J(nullptr);
    result["has_unspent_trait_points"]=pending?J(true):covered?J(false):J(nullptr);
    return result;
}
// Restrict candidates to the information in the recruitment card. External
// pool entries must never expose another country's appointments or choices.
J RecruitmentCard(Ptr b,Id c,Id id,Id now,bool detail){
    const auto person=engine::Resolve(b,sdk::db::CLeader,sdk::rt::CLeader_id,id);
    std::uint16_t flags{};
    Id owner{},age{},date{},species{},level{};
    if(!person||!Read(person+lf::country,owner)||!Read(person+lf::leader_flags,flags)||
       Pointer(b+0x146bc1c)!=0x6600000b8083b70fULL||Pointer(b+0x805132)!=0x6600000b8082b70fULL||
       (owner!=c&&!(flags&0x400)))return nullptr;
    J row={{"leader_id",id},{"hired",false},{"external_pool",bool(flags&0x400)},{"in_training",bool(flags&0x800)}};
    auto label=engine::PersistentName(b,person+0x38);
    auto key=engine::String(person+0x38+sdk::ent::CPersistentName::key);
    if(!label.empty())row["name"]=std::move(label);
    if(!key.empty())row["name_key"]=std::move(key);
    for(auto [field,name]:{std::pair{lf::class_,"class"},std::pair{lf::ethic,"ethic"},std::pair{lf::tier,"tier"},std::pair{lf::job,"background_job"}}){
        auto value=engine::DefinitionKey(Pointer(person+field));
        if(value.empty())continue;
        auto text=engine::Localize(b,value);
        row[std::string(name)+"_key"]=value;
        if(!text.empty())row[std::string(name)+"_name"]=std::move(text);
    }
    if(!row.contains("class_key"))return nullptr;
    if(Read(person+lf::age,age)&&age<INT32_MAX&&Read(person+lf::date,date)&&date&&date<=now)
        row["age"]=age+(now-date)/8640;
    if(Read(person+lf::level,level)&&level<INT32_MAX)row["level"]=level;
    if(Read(person+lf::species,species)&&species!=InvalidId)row["species_id"]=species;
    Pool traits;
    if(traits.Open(b,person)){
        row["trait_keys"]=traits.acquired;
        if(detail){
            J list=J::array();
            for(const auto& trait:traits.acquired){
                J value={{"trait_key",trait}};
                engine::Describe(b,trait,value);
                list.push_back(std::move(value));
            }
            row["traits"]=std::move(list);
        }
    }
    return row;
}
}
