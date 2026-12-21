int CanLeave(Ptr b,Ptr who,void* why=nullptr) noexcept {
    __try {return reinterpret_cast<bool(*)(Ptr,void*,bool)>(b+0x9A1400)(who,why,true)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
int SpyAllowed(const Frame& f,Ptr other,void* why=nullptr) noexcept {
    // The network Execute path checks this in addition to the command's
    // generic class/location test. A failing call would strand the leader.
    __try {return reinterpret_cast<bool(*)(Ptr,Ptr,void*)>(f.b+0xA80500)(f.actor,other,why)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
bool Location(Ptr b,Ptr at) noexcept {
    __try {return reinterpret_cast<bool(*)(Ptr)>(b+0xAC9E80)(at);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct Payload {
    Ptr b{},value{};
    explicit Payload(Ptr image):b(image){}
    Payload(const Payload&)=delete;
    Payload& operator=(const Payload&)=delete;
    ~Payload(){Release();}
    void Release() noexcept {
        const auto p=value;value=0;
        if(p&&Pointer(p)==b+cmd::kVtableRva){
            __try {reinterpret_cast<Ptr(*)(Ptr,unsigned)>(b+0x781640)(p,1);}
            __except(EXCEPTION_EXECUTE_HANDLER){}
        }
    }
    bool Init(Id who,const Seat& s) noexcept {
        if(value||!s.Supported()||!Supports(b,s.type))return false;
        __try {
            value=reinterpret_cast<Ptr(*)()>(b+cmd::kFactoryRva)();
            Seat initial;
            if(!value||Pointer(value)!=b+cmd::kVtableRva||!Is(value+cmd::leader,InvalidId)||
               !initial.Open(value+cmd::location)||!(initial==Seat{})||
               !Is(value+cmd::reset_cooldown,std::uint8_t{1}))return false;
            auto loc=value+cmd::location;
            std::memcpy(reinterpret_cast<void*>(value+cmd::leader),&who,sizeof(who));
            std::memcpy(reinterpret_cast<void*>(loc),&s.type,sizeof(s.type));
            std::memcpy(reinterpret_cast<void*>(loc+4),&s.task,sizeof(s.task));
            std::memcpy(reinterpret_cast<void*>(loc+8),&s.target,sizeof(s.target));
            std::memcpy(reinterpret_cast<void*>(loc+12),&s.slot,sizeof(s.slot));
            if(!s.type)*reinterpret_cast<std::uint8_t*>(value+cmd::reset_cooldown)=0;
            return EnvoyPayload(value)&&Is(value+cmd::leader,who)&&(!s.type||Location(b,loc));
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    int Check(void* why=nullptr) const noexcept {
        __try {return reinterpret_cast<bool(*)(Ptr,void*)>(b+0x1ED5A60)(value,why)?1:0;}
        __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool Run() const noexcept {
        __try {reinterpret_cast<void(*)(Ptr)>(b+0x1ED59F0)(value);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
template<class Reason> bool Gate(const Frame& f,Reason check,J& out,const char* reason,bool explain) {
    const auto ok=check(nullptr);
    if(ok==1)return true;
    out["reason"]=ok<0?"native_assignment_check_unavailable":reason;
    if(!ok&&explain&&engine::semantic_detail::Profile(f.b)){
        choice_message::Buffer why(f.b);
        if(check(&why.data)==0){
            auto text=why.text();
            if(!text.empty())out["native_explanation"]=std::move(text);
        }
    }
    return false;
}
bool Destination(const Frame& f,const J& p,Seat& seat) {
    if(!Requested(p)||!p.contains("commit")||p.at("commit")!=true)return false;
    if(p.at("action")=="recall_envoy")return p.size()==3;
    if(!p.contains("task")||!p.at("task").is_string())return false;
    for(Id task:{2u,3u,6u,7u,8u,9u}){
        if(p.at("task")!=sdk::enums::EnvoyAssignment[task])continue;
        seat.task=task;
        switch(task){
        case 8:{
            Id target{};
            seat.type=7;
            return Param(p,"target_country_id",target)&&NetworkFor(f,target,seat.target);
        }
        case 9:
            seat.type=10;
            return Param(p,"patron_relation_id",seat.target)&&Param(p,"slot_index",seat.slot)&&seat.slot<=255;
        case 3:
            seat.type=6;
            return Read(f.actor+cf::federation,seat.target)&&seat.target!=InvalidId;
        default:seat.type=5;return true;
        }
    }
    return false;
}
struct Mission {
    Frame f;
    std::vector<Id> roster;
    Person person,other;
    Target previous,destination;
    bool Open(Ptr b,Id c,Id who,const Seat& seat) {
        if(!f.Open(b,c)||!seat.Supported()||!Supports(b,seat.type)||!Roster(f.actor,roster)||
           !person.Open(f,who,roster)||!destination.Open(f,seat,roster))return false;
        if(destination.incumbent!=InvalidId&&destination.incumbent!=who&&
           !other.Open(f,destination.incumbent,roster))return false;
        return f.Stable();
    }
    J Args() const {
        const auto& s=destination.seat;
        if(!s.type)return {{"action","recall_envoy"},{"leader_id",person.id},{"commit",true}};
        J p={{"action","assign_envoy"},{"leader_id",person.id},{"task",sdk::enums::EnvoyAssignment[s.task]},{"commit",true}};
        if(s.type==7)p["target_country_id"]=destination.country;
        if(s.type==10){p["patron_relation_id"]=s.target;p["slot_index"]=s.slot;}
        if(other.id!=InvalidId)p["replace_leader_id"]=other.id;
        return p;
    }
    bool Parse(Ptr b,Id c,const J& p) {
        Id who{};Seat dest;
        return Reference(p,who)&&f.Open(b,c)&&Destination(f,p,dest)&&Open(b,c,who,dest)&&Args()==p;
    }
    const char* Before() {
        const auto& s=destination.seat;
        const auto& old=person.field;
        if(!s.type&&!old.type)return "leader_has_no_assignment";
        if(!old.Prior())return "vacate_current_field_post_first";
        if(!previous.Open(f,old,roster)||!previous.OccupiedBy(person.id))return "source_assignment_changed";
        if(!s.type)return nullptr;
        if(!(person.mask&s.RequiredClass()))return "leader_class_not_eligible";
        if(s.type==5&&s.task!=2&&!Imperium(f.b,destination.object))return "galactic_imperium_not_active";
        if(s==old)return "already_assigned";
        if(destination.incumbent==person.id)return "requires_current_assignment_change";
        if(other.id!=InvalidId){
            if(other.field.type!=s.type||other.field.target!=s.target||other.field.slot!=s.slot||
               !other.field.Prior())return "incumbent_assignment_changed";
        }
        return nullptr;
    }
    bool Verify(Payload& order,J& out,bool explain) {
        const auto& s=destination.seat;
        out.update({{"native_valid",nullptr},{"selectable",false},{"assignment_type",s.type},
            {"assignment_cooldown",person.cooldown},{"previous_location_type",person.field.type},
            {"reset_cooldown",s.type!=0},{"cooldown_after",s.type?person.reset:person.cooldown},
            {"quote_source","native_leader_class_assignment_cooldown"},{"cost_raw",nullptr}});
        if(s.type==7)out["network_id"]=s.target;
        if(s.type==6)out["federation_id"]=s.target;
        if(other.id!=InvalidId)out["incumbent_cooldown"]=other.cooldown;
        if(const auto why=Before()){out["reason"]=why;return false;}
        if(!f.Stable(true)||!order.Init(person.id,s)){
            out["reason"]="native_location_unavailable";return false;
        }
        if(other.id!=InvalidId&&!Gate(f,[&](void* text){return CanLeave(f.b,other.object,text);},
            out,"incumbent_cannot_leave",explain))return false;
        if(s.type==7){
            const auto peer=diplomacy::relations::Country(f.b,destination.country);
            if(!peer||!Gate(f,[&](void* text){return SpyAllowed(f,peer,text);},
                out,"spy_network_assignment_rejected",explain))return false;
        }
        if(!Gate(f,[&](void* text){return order.Check(text);},out,"native_assignment_rejected",explain)){
            if(out.at("reason")=="native_assignment_rejected")out["native_valid"]=false;
            return false;
        }
        if(!f.Stable(true)){out["reason"]="assignment_scope_changed";return false;}
        out["native_valid"]=true;out["selectable"]=true;return true;
    }
};
