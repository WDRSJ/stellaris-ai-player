bool Decode(Ptr b,Ptr at,Id c,J& out) {
    Id leader{},ship{},fleet{},who{};
    if(!FleetPayload(b,at,c)||!Read(at+cmd::leader,leader)||!Read(at+cmd::location+8,ship))return false;
    const auto target=engine::Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,ship);
    if(!target||!Read(target+fs::fleet,fleet))return false;
    who=leader;
    if(leader==InvalidId&&!Read(target+fs::leader,who))return false;
    Appointment slot;
    if(!slot.Open(b,c,fleet,who,leader==InvalidId)||slot.science||slot.target.ship!=ship||
       slot.target.vessel!=target||(slot.person.field.type!=0&&slot.person.field.type!=2))return false;
    out=slot.Args();return true;
}
bool Prepare(Ptr b,Id c,const J& p,Ptr& command) {
    Appointment a;envoy::Payload order(b);J quote,decoded;
    if(command||!a.Parse(b,c,p)||!a.frame.paired||!a.Verify(order,quote,false)||
       !Decode(b,order.value,c,decoded)||decoded!=p||!a.frame.Stable(true))return false;
    command=order.value;order.value=0;
    return true;
}
bool Capture(Ptr b,Id c,const J& p,J& before) {
    Appointment a;
    if(!a.Parse(b,c,p)||!a.Prior())return false;
    before={{"request",p},{"actor",a.frame.actor},{"world",a.frame.world},{"hours",a.frame.hours},
        {"person",a.person.object},{"council",a.person.council.Snapshot()},{"field",a.person.field.Snapshot()},
        {"cooldown",a.person.cooldown},{"next_cooldown",a.remove?a.person.cooldown:a.person.reset},
        {"destination",a.target.Identity()}};
    if(a.source.id!=InvalidId)before["source"]=a.source.Identity();
    if(a.other.id!=InvalidId){
        before["other"]=a.other.object;
        before["other_council"]=a.other.council.Snapshot();
    }
    return a.frame.Stable();
}
bool Result(Ptr b,Id c,const J& p,const J& before,J& effect) {
    Frame f;
    Id who{},fleet{};
    if(!Requested(p)||!FleetProfile(b)||!f.Open(b,c)||!before.is_object()||!before.contains("request")||
       before.at("request")!=p||!Reference(p,who)||!envoy::Param(p,"fleet_id",fleet)||
       before.value("actor",Ptr{})!=f.actor||before.value("world",Ptr{})!=f.world||before.at("hours")!=f.hours)return false;
    const bool remove=p.at("action")==FleetAssignments[1];
    std::vector<Id> ids,roster;
    envoy::Person leader;
    Post target;
    if(!ReadRegistry(f.actor,ids)||!Roster(f.actor,roster)||!leader.Open(f,who,roster)||
       leader.object!=before.value("person",Ptr{})||leader.council.Snapshot()!=before.at("council")||
       leader.cooldown!=before.at("next_cooldown")||!target.Open(f,fleet,ids)||
       !target.Same(before.at("destination"))||!target.Holds(f,remove?InvalidId:who)||
       !(leader.field==(remove?envoy::Seat{}:target.Location())))return false;
    J out=p;out.erase("commit");
    if(p.contains("previous_fleet_id")){
        Id old{};Post prior;
        if(!envoy::Param(p,"previous_fleet_id",old)||!prior.Open(f,old,ids)||!prior.Same(before.at("source"))||
           !prior.Holds(f,InvalidId))return false;
        out["previous_ship_id"]=prior.ship;
        out["transfer_confirmed"]=true;
    }
    if(p.contains("replace_leader_id")){
        Id old{};envoy::Person replaced;
        if(!envoy::Param(p,"replace_leader_id",old)||old==who||!replaced.Open(f,old,roster)||
           replaced.object!=before.value("other",Ptr{})||!(replaced.field==envoy::Seat{})||
           replaced.council.Snapshot()!=before.at("other_council"))return false;
        out["replacement_confirmed"]=true;
    }
    if(!f.Stable())return false;
    out.update({{"country_id",c},{"ship_id",target.ship},{"removed",remove},{"assignment_type",leader.field.type},
        {"previous_location_type",before.at("field").at("type")},{"assignment_cooldown_before",before.at("cooldown")},
        {"assignment_cooldown",leader.cooldown},{"assignment_confirmed",true},{"completion_confirmed",true},
        {"readback_confirmed",true},{"effect_source","fleet_effective_leader_first_ship_and_leader_location"},
        {"do_not_retry",true}});
    effect=std::move(out);return true;
}
std::string Execute(Ptr b,Id c,const J& p,J& data,const std::function<bool()>& live) {
    data={{"action",p.at("action")},{"native_valid",nullptr},{"submitted",false},{"completion_confirmed",false}};
    Appointment a;envoy::Payload order(b);
    if(!live||!live()||!a.Parse(b,c,p)||a.frame.paired||!a.frame.Stable(true)){
        data["reason"]=a.science?"use_assign_scientist":"fleet_assignment_fields_or_scope_changed";
        return "unavailable_action";
    }
    if(!a.Verify(order,data,true))return "unavailable_action";
    J decoded,before;
    if(!Decode(b,order.value,c,decoded)||decoded!=p||!Capture(b,c,p,before)||
       !a.frame.Stable(true)||order.Check()!=1||!live()){
        data["reason"]="fleet_post_changed";return "unavailable_action";
    }
    data.update({{"submitted",nullptr},{"do_not_retry",true},{"reason","fleet_leader_execute_unconfirmed"}});
    if(!order.Run())return "outcome_unknown";
    data["submitted"]=true;
    J done;
    if(!live()||!a.frame.Stable(true)||!Result(b,c,p,before,done))return "outcome_unknown";
    data.erase("reason");data.erase("selectable");data.update(done);data["completed"]=true;
    return "completed";
}
