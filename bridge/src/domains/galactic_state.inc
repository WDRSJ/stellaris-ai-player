namespace {
bool Field(const J& p,const char* field,Id& value,Id max=InvalidId-1){
    if(!p.contains(field)||!p.at(field).is_number_integer()||p.at(field)<0||p.at(field)>max)return false;
    value=p.at(field).get<Id>();return true;
}
bool LawKey(const J& p,std::string& key){
    if(!p.contains("resolution_key")||!p.at("resolution_key").is_string())return false;
    key=p.at("resolution_key").get<std::string>();
    return !key.empty()&&key.size()<=256&&key.find('\0')==key.npos&&engine::IsUtf8(key);
}
J Ref(Id id){return id==InvalidId?J(nullptr):J(id);}
J Pledges(const Credits& amounts){
    auto rows=J::array();
    for(const auto& [id,n]:amounts)rows.push_back({{"country_id",id},{"count",n}});
    return rows;
}
bool Amounts(const J& rows,Credits& out,Id& total){
    if(!rows.is_array()||rows.empty()||rows.size()>MaxCredits)return false;
    for(const auto& item:rows){
        Id id{},count{};
        if(!item.is_object()||item.size()!=2||!Field(item,"country_id",id)||
           !Field(item,"count",count,INT32_MAX-total)||!count||!out.emplace(id,count).second)return false;
        total+=count;
    }
    return true;
}
struct Target {
    Id id{InvalidId};
    std::uint8_t tag{};
    bool Parse(const J& p){
        if(p.contains("target_country_id"))
            return !p.contains("ideology_id")&&Field(p,"target_country_id",id);
        if(p.contains("ideology_id")){tag=1;return Field(p,"ideology_id",id);}
        return true;
    }
    void Add(J& out)const{
        if(id!=InvalidId)out[tag?"ideology_id":"target_country_id"]=id;
    }
    bool Open(Ptr at){
        if(!Read(at,id)||!Read(at+4,tag))return false;
        if(id==InvalidId&&tag==0xFF)tag=0;
        return tag<2&&(id!=InvalidId||!tag);
    }
    bool operator==(const Target&)const=default;
};
struct Request {
    unsigned which{};
    Id resolution{InvalidId},total{};
    std::string key;
    Target target;
    Credits favors;
    J Args()const{
        J p={{"action",Actions[which]},{"commit",true}};
        if(which==Propose||which==Focus){p["resolution_key"]=key;if(which==Propose)target.Add(p);}
        else if(!Membership(which))p["resolution_id"]=resolution;
        if(which==Borrow)p["favors"]=Pledges(favors);
        return p;
    }
    bool Parse(const J& p){
        if(!p.is_object()||!p.contains("action")||!p.at("action").is_string())return false;
        auto action=Kind(p.at("action").get_ref<const std::string&>());
        if(!action)return false;
        which=*action;
        if(which==Propose||which==Focus){
            if(!LawKey(p,key)||(which==Propose&&!target.Parse(p)))return false;
        }else if(!Membership(which)&&!Field(p,"resolution_id",resolution))return false;
        if(which==Borrow&&(!p.contains("favors")||!Amounts(p.at("favors"),favors,total)))return false;
        return p==Args();
    }
};
bool Roster(Ptr list,Refs& out){
    List ids;
    if(!dt::Array(list,MaxRows,ids))return false;
    out=Refs(ids.begin(),ids.end());
    return out.size()==ids.size()&&!out.contains(InvalidId);
}
Ptr Country(Ptr b,Id c)noexcept{return engine::Resolve(b,db::CCountry,rt::CCountry_id,c);}
Ptr Resolution(Ptr b,Id id)noexcept{return engine::Resolve(b,db::CResolution,rt::CResolution_id,id);}
int Independent(Ptr b,Ptr manager,Ptr subject)noexcept{
    __try{
        const auto reply=reinterpret_cast<std::uint8_t(*)(Ptr,Ptr)>(b+0xA67780)(manager,subject);
        return reply>1?-1:reply;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
}
bool LinkedSubjects(Ptr b,Ptr world,Id c,const Refs& subjects,Refs& linked){
    // BA2FE6, BA3B42, BA43F2, BA4B92 and BA1B45 consult exactly this
    // agreement-manager predicate, then skip only independent subjects.
    const auto actor=Country(b,c),registry=Pointer(world+0x750);
    if(!world||!actor||!registry||!SubjectProfile(b)||!authority::Actor(b,c,actor))return false;
    Refs affected;
    for(const auto child:subjects){
        const auto who=Country(b,child);
        if(!who||child==c||!Is(who+nation::overlord,c))return false;
        const auto result=Independent(b,registry+0x9C0,who);
        if(result<0||Country(b,child)!=who||!Is(who+nation::overlord,c))return false;
        if(!result)affected.insert(child);
    }
    Refs after;
    if(!Is(b+glob::g_CurrentGameState,world)||!Is(world+0x750,registry)||Country(b,c)!=actor||
       !Roster(actor+nation::subjects,after)||subjects!=after)return false;
    linked=std::move(affected);
    return true;
}
bool BallotsMatch(Id c,const Refs& linked,Id choice,Refs supporters,Refs opponents,
    const Refs& supportAfter,const Refs& opposeAfter){
    if(choice>2||c==InvalidId||linked.contains(c))return false;
    auto apply=[&](Id id){
        supporters.erase(id);opponents.erase(id);
        if(choice==0)supporters.insert(id);
        else if(choice==1)opponents.insert(id);
    };
    apply(c);
    for(const auto id:linked)apply(id);
    return supporters==supportAfter&&opponents==opposeAfter;
}
namespace {
struct Frame {
    Ptr b{},world{},actor{},community{},idler{};
    Id c{},hours{};
    std::uint8_t paired{},flags{};
    Refs members,proposed,passed,failed;
    Id voting{InvalidId},last{InvalidId};
    bool Member()const{return members.contains(c);}
    bool Empire()const noexcept{return (flags&4)!=0;}
    bool Current(Id id)const{
        return id!=InvalidId&&voting==id&&!passed.contains(id)&&!failed.contains(id);
    }
    bool Queued(Id id)const{
        return id!=voting&&proposed.contains(id)&&!passed.contains(id)&&!failed.contains(id);
    }
    bool Stable(bool idle=false)const{
        Ptr load{};
        Refs check;
        return world&&community&&actor&&idler&&authority::Actor(b,c,actor)&&Country(b,c)==actor&&
            Is(b+glob::g_CurrentGameState,world)&&Is(world+Community,community)&&
            Is(b+glob::g_CurrentInGameIdler,idler)&&Is(idler+rt::CGameIdler_is_multiplayer,paired)&&
            Read(b+glob::s_pLoadGameProgress,load)&&!load&&Is(world+rt::CGameState_date_hours,hours)&&
            (!idle||fleet_native::FrameReady(b))&&Is(community+0x350,flags)&&
            Is(community+hub::voting,voting)&&Is(community+hub::last,last)&&
            Roster(community+hub::members,check)&&check==members&&Roster(community+hub::proposed,check)&&check==proposed&&
            Roster(community+hub::passed,check)&&check==passed&&Roster(community+hub::failed,check)&&check==failed;
    }
    bool Open(Ptr image,Id country){
        b=image;c=country;
        if(!b||c==InvalidId)return false;
        world=Pointer(b+glob::g_CurrentGameState);idler=Pointer(b+glob::g_CurrentInGameIdler);
        actor=Country(b,c);
        if(!world||!idler||!actor||!authority::Actor(b,c,actor)||!Read(world+Community,community)||!community||
           !Read(idler+rt::CGameIdler_is_multiplayer,paired)||paired>1||!Read(world+rt::CGameState_date_hours,hours)||
           !Read(community+0x350,flags)||!Read(community+hub::voting,voting)||!Read(community+hub::last,last)||
           !Roster(community+hub::members,members)||!Roster(community+hub::proposed,proposed)||
           !Roster(community+hub::passed,passed)||!Roster(community+hub::failed,failed))return false;
        return Stable();
    }
};
struct Motion {
    Ptr object{},type{};
    Id id{InvalidId},sponsor{InvalidId},freeze{},passed{};
    Target target;
    std::string key;
    Refs supporters,opponents;
    bool operator==(const Motion&)const=default;
    Id Vote(Id c)const{return supporters.contains(c)?0:opponents.contains(c)?1:2;}
    bool Open(Ptr b,Id ref){
        id=ref;object=Resolution(b,id);
        if(!object||!Read(object+law::type,type)||!type||!Read(object+law::country,sponsor)||
           !Read(object+law::freeze_date,freeze)||!Read(object+law::pass_date,passed)||
           !target.Open(object+law::actual_target)||!Roster(object+law::supporters,supporters)||
           !Roster(object+law::opponents,opponents))return false;
        for(const auto id:supporters)if(opponents.contains(id))return false;
        key=engine::DefinitionKey(type);
        return !key.empty()&&key.size()<=256&&Resolution(b,ref)==object&&Is(object+law::type,type)&&
            Is(object+law::country,sponsor)&&Is(object+law::freeze_date,freeze)&&Is(object+law::pass_date,passed);
    }
};
constexpr std::array Votes{"support","oppose","abstain"};
}
