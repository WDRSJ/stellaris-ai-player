// The two Imperium buttons at 109CA90/109CAA0 pass task 6/7. Pressing
// the current one again restores normal representation (task 2). The native
// command changes only +114, without displacing the officer or resetting time.
namespace community_task {
using envoy::Seat;
constexpr std::array<Id,3> choices{2,6,7};
static_assert(sizeof(Seat)==0x10&&offsetof(Seat,task)==4&&offsetof(Seat,target)==8&&offsetof(Seat,slot)==12);
static_assert(std::string_view(sdk::enums::EnvoyAssignment[2])==CommunityTasks[0]&&
    std::string_view(sdk::enums::EnvoyAssignment[6])==CommunityTasks[1]&&
    std::string_view(sdk::enums::EnvoyAssignment[7])==CommunityTasks[2]);
bool Requested(const J& p) {
    return p.is_object()&&p.contains("action")&&p.at("action")==Actions[ChangeTask];
}
bool Official(Ptr b,Ptr gc,Id c,Id who) noexcept {
    Id found=InvalidId;
    __try {
        return reinterpret_cast<Id*(*)(Ptr,Id*,Id)>(b+0x6D86B0)(gc,&found,c)==&found&&found==who;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
int Allowed(Ptr b,const Seat& destination,Ptr leader,void* why) noexcept {
    __try {
        return reinterpret_cast<bool(*)(const Seat*,Ptr,void*)>(b+0xACABA0)(&destination,leader,why)?1:0;
    } __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
J Args(Id id,Id task) {
    return {{"action",Actions[ChangeTask]},{"commit",true},{"leader_id",id},{"task",sdk::enums::EnvoyAssignment[task]}};
}
struct Selection {
    Frame f;
    envoy::Person official;
    envoy::Target current;
    Seat requested;
    bool Open(Ptr b,Id c,const J& p,bool after=false) {
        Id id{};
        std::vector<Id> roster;
        if(!Requested(p)||!Profile(b,ChangeTask)||!Reference(p,id)||!f.Open(b,c)||!Roster(f.actor,roster)||
           !official.Open(f,id,roster)||official.field.type!=5||!current.Open(f,official.field,roster)||
           current.incumbent!=id||!Official(b,current.object,c,id))return false;
        for(auto task:choices)if(p==Args(id,task)){
            requested={5,task};
            return (requested==official.field)==after&&f.Stable();
        }
        return false;
    }
    bool Make(Order& order) const noexcept {
        if(order.command||order.b!=f.b)return false;
        order.which=ChangeTask;
        __try {
            const auto command=reinterpret_cast<Ptr(*)()>(f.b+taskChange::kFactoryRva)();
            order.command=command;
            if(!command||Pointer(command)!=f.b+taskChange::kVtableRva||!Is(command+taskChange::leader,InvalidId)||
               !Is(command+taskChange::occupation,envoy::noTask))return false;
            std::memcpy(reinterpret_cast<void*>(command+taskChange::leader),&official.id,sizeof(Id));
            std::memcpy(reinterpret_cast<void*>(command+taskChange::occupation),&requested.task,sizeof(Id));
            return Is(command+taskChange::leader,official.id)&&Is(command+taskChange::occupation,requested.task);
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Probe(Order& order,J& row,bool explain) const {
        row.update({{"native_valid",nullptr},{"selectable",false},{"assignment_type",5},
            {"previous_task",sdk::enums::EnvoyAssignment[official.field.task]},
            {"assignment_cooldown",official.cooldown},{"reset_cooldown",false},{"cooldown_after",official.cooldown},
            {"quote_source","native_current_emissary_occupation"},{"cost_raw",nullptr}});
        if(!f.Stable(true)||!Make(order)){row["reason"]="native_occupation_unavailable";return false;}
        if(requested.task!=2&&!envoy::Imperium(f.b,current.object)){
            row["reason"]="galactic_imperium_not_active";return false;
        }
        // The dedicated command only checks the enum. Also run the game's
        // task-specific authority rules, including the two scripted vetoes.
        if(!envoy::Gate(f,[&](void* why){return Allowed(f.b,requested,official.object,why);},
            row,"imperial_authority_task_not_allowed",explain))return false;
        if(!envoy::Gate(f,[&](void* why){return order.Check(why);},row,"native_occupation_rejected",explain)){
            if(row.at("reason")=="native_occupation_rejected")row["native_valid"]=false;
            return false;
        }
        if(!f.Stable(true))return false;
        row["native_valid"]=true;row["selectable"]=true;
        return true;
    }
};
bool Decode(Ptr b,Ptr at,Id c,J& out) {
    Id who{},task{};
    if(!at||Pointer(at)!=b+taskChange::kVtableRva||!Read(at+taskChange::leader,who)||
       !Read(at+taskChange::occupation,task)||std::find(choices.begin(),choices.end(),task)==choices.end())return false;
    auto p=Args(who,task);
    Selection s;
    if(!s.Open(b,c,p))return false;
    out=std::move(p);return true;
}
bool Prepare(Ptr b,Id c,const J& p,Ptr& command) {
    Selection s;Order order(b);J probe,decoded;
    if(command||!s.Open(b,c,p)||!s.f.paired||!s.Probe(order,probe,false)||
       !Decode(b,order.command,c,decoded)||decoded!=p||!s.f.Stable(true))return false;
    command=order.command;order.command=0;
    return true;
}
bool Capture(Ptr b,Id c,const J& p,J& before) {
    Selection s;
    if(!s.Open(b,c,p))return false;
    before={{"request",p},{"hours",s.f.hours},{"actor",s.f.actor},{"world",s.f.world},{"community",s.current.object},
        {"leader",s.official.object},{"council",s.official.council.Snapshot()},
        {"old_task",s.official.field.task},{"cooldown",s.official.cooldown}};
    return s.f.Stable();
}
bool Result(Ptr b,Id c,const J& p,const J& before,J& effect) {
    Selection s;
    if(!s.Open(b,c,p,true)||!before.is_object()||!before.contains("request")||before.at("request")!=p||
       before.value("actor",Ptr{})!=s.f.actor||before.value("world",Ptr{})!=s.f.world||before.at("hours")!=s.f.hours||
       before.value("community",Ptr{})!=s.current.object||before.value("leader",Ptr{})!=s.official.object||
       before.at("council")!=s.official.council.Snapshot()||before.at("cooldown")!=s.official.cooldown)return false;
    const auto old=before.value("old_task",InvalidId);
    if(old==s.official.field.task||std::find(choices.begin(),choices.end(),old)==choices.end()||!s.f.Stable())return false;
    effect=p;effect.erase("commit");
    effect.update({{"country_id",c},{"assignment_type",5},{"previous_location_type",5},{"task_changed",true},
        {"previous_task",sdk::enums::EnvoyAssignment[old]},{"assignment_cooldown",s.official.cooldown},
        {"assignment_confirmed",true},{"completion_confirmed",true},{"readback_confirmed",true},
        {"effect_source","same_community_emissary_new_occupation"},{"do_not_retry",true}});
    return true;
}
std::string Execute(Ptr b,Id c,const J& p,J& data,const std::function<bool()>& live) {
    data={{"action",Actions[ChangeTask]},{"native_valid",nullptr},{"submitted",false},{"completion_confirmed",false}};
    Selection s;Order order(b);
    if(!live||!live()||!s.Open(b,c,p)||s.f.paired||!s.f.Stable(true)){
        data["reason"]="current_emissary_or_task_changed";return "unavailable_action";
    }
    if(!s.Probe(order,data,true))return "unavailable_action";
    J decoded,before;
    if(!Decode(b,order.command,c,decoded)||decoded!=p||!Capture(b,c,p,before)||
       !s.f.Stable(true)||order.Check()!=1||!live()){
        data["reason"]="community_occupation_changed";return "unavailable_action";
    }
    data.update({{"submitted",nullptr},{"do_not_retry",true},{"reason","occupation_execute_unconfirmed"}});
    if(!order.Run())return "outcome_unknown";
    data["submitted"]=true;
    J result;
    if(!live()||!s.f.Stable(true)||!Result(b,c,p,before,result))return "outcome_unknown";
    data.erase("reason");data.erase("selectable");data.update(result);data["completed"]=true;
    return "completed";
}
} // namespace community_task
