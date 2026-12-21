// References are joined by definition identity as in 10F04C0, 10F13BF and
// 10F1650. A shared script prefix or a matching location is not a relation.
void Log::projects(){
    namespace field=ent::CSpecialProjectInstance;
    const auto at=roster.manager+log_fields::special_project;
    const auto list=Array(at);
    if(!list||Pointer(roster.image+0x10F1039)!=0x4D00000620808B4CULL||
       Pointer(roster.image+0x10F04C0)!=0x20A8394828478B48ULL)return gap("chain_projects_unavailable");
    const auto start=rows.size();
    std::set<Id> ids;
    for(Id i=0;i<list->count;++i){
        const auto slot=list->data+i*sizeof(Address),project=Pointer(slot);
        Id owner{};
        if(!project||!Read(project+0x18,owner)||owner!=roster.country){gap("chain_project_owner_unavailable");continue;}
        const auto type=Pointer(project+field::special_project);
        Address link{};
        if(!type||!Read(type+ChainOfProject,link)){gap("chain_project_type_unavailable");continue;}
        const auto chain=roster.find(link);
        if(!chain||!accepts(chain))continue;
        Id id{},status{};
        std::int32_t left{};
        if(!Read(project+field::id,id)||id==Invalid||!ids.insert(id).second||
           !Read(project+field::status,status)||status>5||!Read(project+field::days_left,left)||
           Pointer(slot)!=project||Pointer(project+field::special_project)!=type||Pointer(type+ChainOfProject)!=link){
            gap("chain_project_identity_unavailable");continue;
        }
        Json row={{"project_id",id},{"project_status_raw",status},{"days_left",left}};
        const auto key=engine::DefinitionKey(type);
        if(Key(key))row["project_key"]=key;
        add(chain,"chain_project",std::to_string(id),std::move(row));
    }
    if(Array(at)!=list){rows.resize(start);gap("chain_project_roster_changed");}
}

// 8E391E resolves the POI's interned id through the game's key table.
// Read only the country log's named entries. Do not traverse saved scopes.
std::string PointKey(Address base,std::uint16_t id){
    Id count{};
    const auto table=Pointer(base+0x2AD97B8);
    if(!table||!Read(base+0x2AD97C4,count)||count>65536||id>=count)return {};
    auto key=engine::String(table+0x30ull*id+0x10);
    return Pointer(base+0x2AD97B8)==table&&Key(key)?key:std::string{};
}
void Log::points(){
    namespace field=ent::CPointOfInterest;
    const auto at=roster.manager+log_fields::poi-12;
    const auto list=Array(at);
    if(!list||Pointer(roster.image+0x8E3900)!=0x74894808245C8948ULL||
       Pointer(roster.image+0x8E391E)!=0x3B000003F086B70FULL||
       Pointer(roster.image+0x10F1650)!=0x7418783948018B48ULL)return gap("points_of_interest_unavailable");
    const auto start=rows.size();
    std::set<Id> ids;
    for(Id i=0;i<list->count;++i){
        const auto slot=list->data+i*sizeof(Address),point=Pointer(slot);
        std::uint16_t id{};
        std::uint8_t location{},pinned{},tracked{};
        Address link{};
        if(!point||Pointer(point)!=roster.image+0x2590E88||!Read(point+field::event_chain,link)||
           !Read(point+field::id,id)||!Read(point+field::has_location,location)||location>1||
           !Read(point+0x10,pinned)||pinned>1||!Read(point+0x11,tracked)||tracked>1||!ids.insert(id).second){
            gap("point_of_interest_identity_unavailable");continue;
        }
        const auto chain=roster.find(link);
        if(!accepts(chain))continue;
        Json row={{"point_of_interest_id",id},{"has_location",location!=0},{"pinned",pinned!=0},{"tracked",tracked!=0}};
        const auto key=PointKey(roster.image,id);
        if(!key.empty())row["point_key"]=key;
        for(const auto& [name,offset]:{std::pair{"name_key",field::name},std::pair{"description_key",field::desc},
               std::pair{"category_key",field::category}}){
            const auto text=engine::String(point+offset);
            if(Key(text))row[name]=text;
        }
        if(Pointer(slot)!=point||!Same(point+field::id,id)||!Same(point+field::event_chain,link)){
            gap("point_of_interest_changed");continue;
        }
        add(chain,"point_of_interest",std::to_string(id),std::move(row));
    }
    if(Array(at)!=list){rows.resize(start);gap("point_of_interest_roster_changed");}
}

void Log::missions(){
    namespace field=ent::CMission;
    const auto at=roster.manager+log_fields::missions+sdk::rt::CPdxArray_data;
    const auto list=Array(at);
    if(!list||Pointer(roster.image+0x10F12A3)!=0x49000029F0B58B49ULL||
       Pointer(roster.image+0x10F13BF)!=0x4800000C48B88B48ULL||
       Pointer(roster.image+0x86D8E0)!=0x74894808245C8948ULL)return gap("country_missions_unavailable");
    const auto start=rows.size();
    std::set<Id> ids;
    for(Id i=0;i<list->count;++i){
        const auto slot=list->data+i*sizeof(Id);
        Id id{},status{},owner{},issuer{};
        std::uint8_t killed{};
        std::int32_t left{};
        if(!Read(slot,id)||id==Invalid||!ids.insert(id).second){gap("country_mission_reference_invalid");continue;}
        const auto instance=engine::Resolve(roster.image,sdk::db::CMission,8,id);
        if(!instance||!Read(instance+field::to_be_killed,killed)||killed>1||
           !Read(instance+field::operator_,owner)||!Read(instance+field::issuer,issuer)){
            gap("country_mission_scope_unavailable");continue;
        }
        if(killed)continue;
        if(owner!=roster.country&&issuer!=roster.country){gap("country_mission_relation_unresolved");continue;}
        const auto type=Pointer(instance+field::mission);
        Address link{};
        if(!type||!Read(type+0xC48,link)||!Read(instance+field::status,status)||!Read(instance+field::days_left,left)){
            gap("country_mission_state_unavailable");continue;
        }
        const auto chain=roster.find(link);
        if(!accepts(chain))continue;
        const auto key=engine::DefinitionKey(type);
        if(!Key(key)||!Same(slot,id)||engine::Resolve(roster.image,sdk::db::CMission,8,id)!=instance||
           Pointer(instance+field::mission)!=type||!Same(instance+field::operator_,owner)||!Same(instance+field::issuer,issuer)){
            gap("country_mission_changed");continue;
        }
        add(chain,"country_mission",std::to_string(id),{{"mission_id",id},{"mission_key",key},
            {"mission_status_raw",status},{"days_left",left},{"own_operator",owner==roster.country},
            {"own_issuer",issuer==roster.country}});
    }
    if(Array(at)!=list){rows.resize(start);gap("country_mission_roster_changed");}
}

// 10F172E uses 8E4000 to resolve a displayed point's celestial coordinate.
// Only its system origin is useful to the caller, subject to the map ACL.
bool PointLocation(Address image,Address point,Id& system)noexcept{
    if(Pointer(image+0x10F172E)!=0x40100FFF7F28CDE8ULL||Pointer(image+0x8E4000)!=0x8D485508245C8948ULL)return false;
    using Resolve=void*(*)(Address,void*);
    alignas(16) std::uint8_t coordinate[0x30]{};
    __try{
        auto data=reinterpret_cast<Resolve>(image+0x8E4000)(point,coordinate);
        const auto address=reinterpret_cast<Address>(data);
        return data==coordinate&&Pointer(address)==image+0x2534610&&
            Read(address+ent::CCelestialCoordinate::origin,system)&&system!=Invalid;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}

void Log::describe(Json& row)const{
    const auto kind=row.value("kind","");
    std::string name,description;
    if(kind=="point_of_interest"){
        name=row.value("name_key",row.value("point_key",""));
        description=row.value("description_key","");
        if(row.value("has_location",false)){
            row["system_id"]=nullptr;
            const auto at=roster.manager+log_fields::poi-12;
            const auto list=Array(at);
            const auto id=row.at("point_of_interest_id").get<std::uint16_t>();
            for(Id i=0;list&&i<list->count;++i){
                const auto slot=list->data+i*sizeof(Address),point=Pointer(slot);
                if(!point||Pointer(point)!=roster.image+0x2590E88||!Same(point+ent::CPointOfInterest::id,id))continue;
                Id system{};
                if(Same(point+ent::CPointOfInterest::has_location,std::uint8_t{1})&&PointLocation(roster.image,point,system)&&
                   Array(at)==list&&Pointer(slot)==point&&Same(point+ent::CPointOfInterest::id,id)&&
                   space::ReadSurveyState(roster.image,roster.country,system).known)row["system_id"]=system;
                break;
            }
            if(row.at("system_id").is_null())row["location_unavailable_reason"]="system_unknown_or_coordinate_unresolved";
        }
    }else if(kind=="event_chain"){
        const auto key=row.at("chain_key").get<std::string>();
        name=key+"_title";description=key+"_desc";
    }else if(kind=="event_counter"){
        name=row.value("counter_key","");
    }else{
        name=row.value("project_key",row.value("mission_key",""));
        if(!name.empty())description=name+"_desc";
    }
    const auto title=engine::Localize(roster.image,name);
    const auto details=engine::Localize(roster.image,description);
    row["localized_name"]=title.empty()?Json(nullptr):Json(title);
    row["localized_description"]=details.empty()?Json(nullptr):Json(details);
    if(title.find_first_of("[$")!=title.npos||details.find_first_of("[$")!=details.npos)
        row["unresolved_substitutions"]=true;
}
