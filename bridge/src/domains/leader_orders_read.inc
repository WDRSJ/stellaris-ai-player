namespace {
constexpr std::array posts{"unassigned","governor","ship","army","empire","galactic_community","federation",
    "spy_network","first_contact","council","shroud","ideology"};
void Posting(Ptr b,Id c,Id id,Ptr person,J& row) {
    std::uint8_t type{};
    Id task{},target{};
    const auto at=person+lf::location;
    if(!Read(at,type)||!Read(at+4,task)||!Read(at+8,target))return;
    row["assignment_type"]=type<posts.size()?posts[type]:"unknown";
    Id mask{};
    const auto cls=Pointer(person+lf::class_);
    if(cls&&Read(cls+0x1A8,mask)){
        row["is_envoy"]=(mask&0x2000)!=0;
        row["class_can_represent_community"]=(mask&0x20000)!=0;
        row["class_can_represent_federation"]=(mask&0x10000)!=0;
    }
    row["is_councilor"]=row.at("is_ruler")==true||!row.at("assigned_position_id").is_null()
        ?J(true):row.at("is_ruler").is_null()||row.at("council_post_vacant").is_null()?J(nullptr):J(false);
    if((type==4||type==5||type==6||type==7||type==8||type==10||type==11)&&task<std::size(sdk::enums::EnvoyAssignment))
        row["assigned_envoy_task"]=sdk::enums::EnvoyAssignment[task];
    if(target!=InvalidId){
        if(type==4&&diplomacy::Known(b,c,target))row["assigned_country_id"]=target;
        if(type==7)row["assigned_spy_network_id"]=target;
        if(type==8)row["assigned_first_contact_id"]=target;
        if(type==6)row["assigned_federation_id"]=target;
        if(type==10&&task==9){
            Id index{};
            if(Read(at+12,index)&&index<=255){
                row["patron_relation_id"]=target;
                row["slot_index"]=index;
            }
        }
    }
    if(type==1&&!row.at("assigned_colony_id").is_null())
        row["field_vacate_arguments"]={{"action","unassign_governor"},{"leader_id",id},{"colony_id",target},{"commit",true}};
    if(type==3&&!row.at("assigned_army_id").is_null())
        row["field_vacate_arguments"]={{"action","unassign_general"},{"leader_id",id},{"army_id",target},{"commit",true}};
    if(!row.at("assigned_position_id").is_null())
        row["council_vacate_arguments"]={{"action","unassign_council"},{"leader_id",id},
            {"position_id",row.at("assigned_position_id")},{"commit",true}};
}
void Describe(Ptr b,Id c,Id id,Ptr person,J& row) {
    std::int64_t xp{};
    std::int32_t bonus{};
    Id hire{};
    const auto tier=engine::DefinitionKey(Pointer(person+lf::tier));
    row["tier_key"]=tier.empty()?J(nullptr):J(tier);
    row["recruitment_date_hours"]=Read(person+lf::recruitment_date,hire)&&hire&&hire!=InvalidId?J(hire):J(nullptr);
    row["bonus_skill_level"]=Read(person+lf::bonus_skill_level,bonus)?J(bonus):J(nullptr);
    row["experience_raw"]=Pointer(b+0x98FF17)==0xBA000000F0868B4CULL&&Read(person+0xF0,xp)
        ?J(std::to_string(xp)):J(nullptr);
    if(row.at("experience_raw").is_string())row["experience"]=xp/100000.0;
    Posting(b,c,id,person,row);
    Pool pool;
    const bool known=pool.Open(b,person);
    row["trait_pool_complete"]=known;
    row["trait_keys"]=known?J(pool.acquired):J(nullptr);
    row["available_trait_selections"]=known?J(pool.remaining):J(nullptr);
    row["offered_trait_count"]=known?J(pool.choices.size()):J(nullptr);
    row["has_unspent_trait_points"]=known?J(pool.remaining>0&&!pool.choices.empty()):J(nullptr);
}
void DismissCheck(Ptr b,Id c,Id who,J& row,bool quote) {
    Frame f;
    Request r;r.which=Dismiss;r.who=who;
    J result={{"action",layouts[Dismiss].name},{"leader_id",who},{"native_valid",nullptr},{"selectable",false}};
    if(!f.Open(b,c)||!f.Stable(true))result["reason"]="leader_check_unavailable";
    else if(const auto why=f.Select(r))result["reason"]=why;
    else {
        Order order(b);
        result["selectable"]=order.Probe(f,r,result,quote);
        if(quote)result["quote"]=Price(f);
    }
    row["dismiss_check"]=std::move(result);
}
bool Options(Ptr b,Id c,Id who,Ptr person,Id offset,Id limit,J& page) {
    Pool pool;
    if(!pool.Open(b,person)||!Is(person+lf::country,c))return false;
    const auto count=static_cast<Id>(pool.choices.size());
    const auto begin=(std::min)(offset,count),end=(std::min)(begin+limit,count);
    page["trait_option_count"]=count;
    page["next_offset"]=end<count?J(end):J(nullptr);
    page["available_trait_selections"]=pool.remaining;
    J traits=J::array();
    for(const auto& key:pool.acquired){
        J info={{"trait_key",key}};
        const auto localized=engine::Localize(b,key);
        if(!localized.empty())info["name"]=localized;
        traits.push_back(std::move(info));
    }
    page["traits"]=std::move(traits);
    J choices=J::array();
    for(auto i=begin;i<end;++i){
        const auto& option=pool.choices[i];
        J candidate={{"action",layouts[Pick].name},{"leader_id",who},{"trait_key",option.key},
            {"pool",option.sources==3?"both":option.sources==2?"upgrade":"trait"},
            {"native_valid",nullptr},{"selectable",false}};
        const auto name=engine::Localize(b,option.key);
        if(!name.empty())candidate["name"]=name;
        auto description=engine::Localize(b,option.key+"_desc");
        if(!description.empty())candidate["localized_description"]=std::move(description);
        Frame f;
        Request r;r.which=Pick;r.who=who;r.key=option.key;
        if(!f.Open(b,c)||!f.Stable(true))candidate["reason"]="leader_check_unavailable";
        else if(const auto why=f.Select(r))candidate["reason"]=why;
        else if(f.person==person&&f.pool==pool&&f.trait==option.definition){
            Order order(b);
            candidate["selectable"]=order.Probe(f,r,candidate,true);
        }else return false;
        choices.push_back(std::move(candidate));
    }
    Pool after;
    if(engine::Resolve(b,sdk::db::CLeader,sdk::rt::CLeader_id,who)!=person||!Is(person+lf::country,c)||
       !after.Open(b,person)||!(after==pool))return false;
    page["trait_options"]=std::move(choices);
    return true;
}
} // namespace
