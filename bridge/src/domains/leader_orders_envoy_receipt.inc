bool Decode(Ptr b,Ptr at,Id c,J& out) {
    Seat s;Id who{};
    if(!at||Pointer(at)!=b+cmd::kVtableRva||!EnvoyPayload(at)||!s.Open(at+cmd::location)||
       !Read(at+cmd::leader,who)||who==InvalidId)return false;
    Mission m;
    if(!m.Open(b,c,who,s)||m.Before()||!m.f.Stable())return false;
    out=m.Args();return true;
}
bool Prepare(Ptr b,Id c,const J& p,Ptr& command) {
    Mission m;Payload order(b);
    J probe,decoded;
    if(command||!m.Parse(b,c,p)||!m.f.paired||!m.Verify(order,probe,false)||
       !Decode(b,order.value,c,decoded)||decoded!=p||!m.f.Stable(true))return false;
    command=order.value;order.value=0;
    return true;
}
bool Capture(Ptr b,Id c,const J& p,J& before) {
    Mission m;
    if(!m.Parse(b,c,p)||m.Before()||!m.f.Stable())return false;
    const auto& s=m.destination.seat;
    before={{"request",p},{"country",c},{"actor",m.f.actor},{"world",m.f.world},{"hours",m.f.hours},
        {"person",m.person.object},{"previous",m.person.field.Snapshot()},{"council",m.person.council.Snapshot()},
        {"destination",s.Snapshot()},{"object",m.destination.object},{"source",m.previous.object},
        {"cooldown",m.person.cooldown},{"next_cooldown",s.type?m.person.reset:m.person.cooldown}};
    if(m.other.id!=InvalidId){
        before["other"]=m.other.object;
        before["other_council"]=m.other.council.Snapshot();
    }
    return true;
}
bool Released(const Frame& f,const Seat& src,Ptr old,Id who,const std::vector<Id>& roster) {
    if(!src.type||src.type==4)return true; // bilateral diplomacy exposes only our officer's own location
    Target previous;
    if(!previous.Open(f,src,roster)||previous.object!=old||previous.incumbent==who)return false;
    return !previous.list||Matches(previous.list,who,false);
}
bool Result(Ptr b,Id c,const J& p,const J& before,J& effect) {
    Frame f;Id who{};Seat src,s;
    if(!f.Open(b,c)||!before.is_object()||!before.contains("request")||before.at("request")!=p||!Reference(p,who)||
       before.value("actor",Ptr{})!=f.actor||before.value("country",InvalidId)!=c||before.value("world",Ptr{})!=f.world||
       before.at("hours")!=f.hours||!src.Restore(before.at("previous"))||!s.Restore(before.at("destination"))||
       !s.Supported()||!Supports(b,s.type)||s==src)return false;
    std::vector<Id> roster;
    Person person;
    Target now;
    if(!Roster(f.actor,roster)||!person.Open(f,who,roster)||person.object!=before.value("person",Ptr{})||
       !(person.field==s)||person.council.Snapshot()!=before.at("council")||
       !now.Open(f,s,roster)||now.object!=before.value("object",Ptr{})||!now.OccupiedBy(who)||
       !Released(f,src,before.value("source",Ptr{}),who,roster)||person.cooldown!=before.at("next_cooldown"))return false;
    J out=p;
    out.erase("commit");
    if(p.contains("replace_leader_id")){
        Person replaced;
        Id id{};
        if(!Param(p,"replace_leader_id",id)||id==who||!replaced.Open(f,id,roster)||
           replaced.object!=before.value("other",Ptr{})||!(replaced.field==Seat{})||
           replaced.council.Snapshot()!=before.at("other_council")||(now.list&&!Matches(now.list,id,false)))return false;
        out["replacement_confirmed"]=true;
    }
    if(s.type==7){
        if(now.country!=p.at("target_country_id"))return false;
        out["network_id"]=s.target;
    }
    if(s.type==6)out["federation_id"]=s.target;
    if(!s.type)out["recalled"]=true;
    if(!f.Stable())return false;
    out.update({{"country_id",c},{"previous_location_type",src.type},{"assignment_type",s.type},
        {"assignment_cooldown_before",before.at("cooldown")},{"assignment_cooldown",person.cooldown},
        {"assignment_confirmed",true},{"completion_confirmed",true},{"readback_confirmed",true},
        {"effect_source",s.type?"leader_location_and_target_post":"leader_recalled_and_previous_post_released"},
        {"do_not_retry",true}});
    effect=std::move(out);return true;
}
std::string Execute(Ptr b,Id c,const J& p,J& data,const std::function<bool()>& live) {
    data={{"action",p.at("action")},{"native_valid",nullptr},{"submitted",false},{"completion_confirmed",false}};
    Mission m;Payload order(b);
    if(!live||!live()||!m.Parse(b,c,p)||m.f.paired||!m.f.Stable(true)){
        data["reason"]="envoy_assignment_fields_or_scope_changed";return "unavailable_action";
    }
    if(!m.Verify(order,data,true))return "unavailable_action";
    J decoded,before;
    if(!Decode(b,order.value,c,decoded)||decoded!=p||!Capture(b,c,p,before)||
       !m.f.Stable(true)||order.Check()!=1||!live()){
        data["reason"]="envoy_assignment_changed";return "unavailable_action";
    }
    data.update({{"submitted",nullptr},{"do_not_retry",true},{"reason","envoy_execute_unconfirmed"}});
    if(!order.Run())return "outcome_unknown";
    data["submitted"]=true;
    J done;
    if(!live()||!m.f.Stable(true)||!Result(b,c,p,before,done))return "outcome_unknown";
    data.erase("reason");data.erase("selectable");
    data.update(done);
    data["completed"]=true;
    return "completed";
}
