bool Decode(Ptr b,Ptr at,Id c,J& out) {
    if(b&&at&&Pointer(at)==b+sdk::cmd::assign_leader_command::kVtableRva&&
       Is(at+sdk::cmd::assign_leader_command::location,std::uint8_t{2}))return fleet_post::Decode(b,at,c,out);
    if(b&&at&&Pointer(at)==b+taskChange::kVtableRva)return community_task::Decode(b,at,c,out);
    if(b&&at&&Pointer(at)==b+sdk::cmd::assign_leader_command::kVtableRva)return envoy::Decode(b,at,c,out);
    Frame f;
    if(!at||!f.Open(b,c))return false;
    const auto vt=Pointer(at);
    for(unsigned i=0;i<layouts.size();++i){
        if(vt!=b+layouts[i].vt)continue;
        if(!Profile(b,i)||!Is(at+(i==Pick?pick::country:fire::country),c))return false;
        J p={{"action",layouts[i].name},{"commit",true}};
        if(i==Auto){
            const auto old=AutoPick(b,f.actor);
            if(!old)return false;
            p["autopick"]=!*old;
        }else{
            Id id{};
            if(!Read(at+(i==Pick?pick::leader:fire::leader),id)||id==InvalidId)return false;
            p["leader_id"]=id;
            if(i==Pick)p["trait_key"]=engine::String(at+pick::trait);
        }
        Request r;
        if(!r.Parse(p)||f.Select(r)||(i==Pick&&TraitLookup(b,at+pick::trait-0x10)!=f.trait)||!f.Stable())return false;
        out=std::move(p);
        return true;
    }
    return false;
}
bool Prepare(Ptr b,Id c,const J& p,Ptr& command) {
    if(fleet_post::Requested(p))return fleet_post::Prepare(b,c,p,command);
    if(community_task::Requested(p))return community_task::Prepare(b,c,p,command);
    if(envoy::Requested(p))return envoy::Prepare(b,c,p,command);
    Request r;Frame f;
    if(command||!r.Parse(p)||!f.Open(b,c)||!f.paired||!f.Stable(true)||f.Select(r))return false;
    Order order(b);
    J probe,decoded;
    if(!order.Probe(f,r,probe,false)||!Decode(b,order.command,c,decoded)||decoded!=p||!f.Stable(true))return false;
    command=order.command;order.command=0;
    return true;
}
bool Capture(Ptr b,Id c,const J& p,J& before) {
    if(fleet_post::Requested(p))return fleet_post::Capture(b,c,p,before);
    if(community_task::Requested(p))return community_task::Capture(b,c,p,before);
    if(envoy::Requested(p))return envoy::Capture(b,c,p,before);
    Request r;Frame f;
    if(!r.Parse(p)||!f.Open(b,c)||f.Select(r))return false;
    // Private to this synchronous Execute window. Do not forward object
    // addresses, the full balance snapshot or unrelated acquired traits.
    before={{"request",p},{"country_id",c},{"actor",f.actor},{"world",f.world},{"hours",f.hours}};
    if(r.which==Auto)before["autopick_before"]=!r.autopick;
    else {
        before["person"]=f.person;
        if(r.which==Pick){
            before["available"]=f.pool.remaining;
            before["acquired"]=std::move(f.pool.acquired);
        }else{
            before["leader_flags"]=f.flags;
            const auto quote=Price(f);
            if(quote.value("available",false)){
                before["cost_raw"]=quote.at("cost_raw");
                const auto balances=charge::Read(b,f.world,c);
                if(balances.hours==f.hours&&balances.country==c&&balances.balances.is_object()){
                    before["balances"]=balances.balances;
                    before["mirror"]=balances.research_mirror;
                }
            }
        }
    }
    return f.Stable();
}
namespace {
bool Dismissed(const Frame& f,Id who,Ptr original,J& out) {
    std::vector<Id> ids;
    if(!Roster(f.actor,ids)||std::find(ids.begin(),ids.end(),who)!=ids.end())return false;
    const auto db=engine::OpenReferenceTable(f.b,sdk::db::CLeader);
    const auto index=who&sdk::rt::TPdxRef_index_mask;
    Ptr person{};
    if(!db.slots||index>=db.capacity||!Read(db.slots+index*sdk::rt::TPdxRefDatabase_slot_size+
       sdk::rt::TPdxRefDatabase_slot_object,person))return false;
    if(person){
        Id id{};
        if(!Read(person+sdk::rt::CLeader_id,id))return false;
        if(id==who){
            std::uint16_t flags{};
            if(person!=original||!Read(person+lf::leader_flags,flags)||(flags&Departed)!=Departed)return false;
            out["effect_source"]="roster_removed_and_native_dismissal_flags";
        }else out["effect_source"]="roster_removed_and_reference_replaced";
    }else out["effect_source"]="roster_removed_and_reference_cleared";
    out["dismissed"]=true;
    out["owned_after"]=false;
    out["owned_before"]=true;
    return true;
}
void Payment(const Frame& f,const J& before,J& out) {
    out["charge_matches_quote"]=nullptr;
    if(!before.contains("cost_raw"))return;
    out["cost_raw"]=before.at("cost_raw");
    if(!before.contains("balances"))return;
    const charge::Snapshot a{f.hours,f.c,before.at("balances"),before.at("mirror")};
    const auto after=charge::Read(f.b,f.world,f.c);
    auto detail=charge::Compare(a,after,before.at("cost_raw"));
    // Only the command's fee belongs in the paired receipt. Larger changes
    // (e.g. scripted consequences) remain distinct from a matched charge.
    out["charge_matches_quote"]=detail.at("charge_matches_quote");
    if(detail.at("stockpile_delta_raw").is_object()){
        J deltas=J::object();
        for(const auto& [key,amount]:before.at("cost_raw").items())
            if(detail.at("stockpile_delta_raw").contains(key))deltas[key]=detail.at("stockpile_delta_raw").at(key);
        out["quoted_resource_delta_raw"]=std::move(deltas);
    }
}
}
bool Result(Ptr b,Id c,const J& p,const J& before,J& effect) {
    if(fleet_post::Requested(p))return fleet_post::Result(b,c,p,before,effect);
    if(community_task::Requested(p))return community_task::Result(b,c,p,before,effect);
    if(envoy::Requested(p))return envoy::Result(b,c,p,before,effect);
    Request r;Frame f;
    if(!r.Parse(p)||!f.Open(b,c)||!Profile(b,r.which)||!before.is_object()||!before.contains("request")||
       before.at("request")!=p||before.value("country_id",InvalidId)!=c||before.value("actor",Ptr{})!=f.actor||
       before.value("world",Ptr{})!=f.world||!before.contains("hours")||before.at("hours")!=f.hours)return false;
    J out=p;
    out.erase("commit");
    if(r.which==Auto){
        const auto current=AutoPick(b,f.actor);
        if(!current||*current!=r.autopick||!before.contains("autopick_before")||
           before.at("autopick_before")!=!r.autopick)return false;
        out["autopick_before"]=!r.autopick;
        out["autopick_leader_traits"]=*current;
        out["effect_source"]="same_country_autopick_bit_changed";
    }else if(r.which==Dismiss){
        const auto original=before.value("person",Ptr{});
        if(!original||(before.value("leader_flags",Id{Departed})&Departed)||
           !Dismissed(f,r.who,original,out))return false;
        Payment(f,before,out);
    }else{
        std::vector<Id> ids;
        const auto person=engine::Resolve(b,sdk::db::CLeader,sdk::rt::CLeader_id,r.who);
        Pool after;
        if(!person||person!=before.value("person",Ptr{})||!Is(person+lf::country,c)||
           !Roster(f.actor,ids)||std::find(ids.begin(),ids.end(),r.who)==ids.end()||
           !after.Open(b,person)||!after.Has(r.key)||!before.contains("available")||before.at("available")<1||
           after.remaining!=before.at("available").get<int>()-1||!before.contains("acquired"))return false;
        J removed=J::array();
        for(const auto& old:before.at("acquired")){
            if(old==r.key)return false;
            if(!after.Has(old.get_ref<const std::string&>()))removed.push_back(old);
        }
        out["trait_added"]=true;
        out["removed_trait_keys"]=std::move(removed);
        out["trait_selections_before"]=before.at("available");
        out["available_trait_selections"]=after.remaining;
        out["effect_source"]="same_hired_leader_trait_added_and_selection_spent";
    }
    if(!f.Stable())return false;
    out.update({{"country_id",c},{"completion_confirmed",true},{"readback_confirmed",true},{"do_not_retry",true}});
    effect=std::move(out);return true;
}
std::string Execute(Ptr b,Id c,const J& p,J& data,const std::function<bool()>& live) {
    if(fleet_post::Requested(p))return fleet_post::Execute(b,c,p,data,live);
    if(community_task::Requested(p))return community_task::Execute(b,c,p,data,live);
    if(envoy::Requested(p))return envoy::Execute(b,c,p,data,live);
    data={{"submitted",false},{"native_valid",nullptr},{"completion_confirmed",false}};
    Request r;Frame f;
    if(!r.Parse(p)){data["reason"]="leader_order_fields";return "invalid_request";}
    data["action"]=p.at("action");
    if(!live||!live()||!f.Open(b,c)||f.paired||!f.Stable(true)){
        data["reason"]="single_player_leader_scope_unavailable";return "unavailable_action";
    }
    if(const auto reason=f.Select(r)){data["reason"]=reason;return "unavailable_action";}
    Order order(b);
    if(!order.Probe(f,r,data,true))return "unavailable_action";
    J decoded,before;
    if(!Decode(b,order.command,c,decoded)||decoded!=p||!Capture(b,c,p,before)||!f.Stable(true)||
       order.Check()!=1||!live()){
        data["reason"]="leader_state_changed";return "unavailable_action";
    }
    data.update({{"submitted",nullptr},{"do_not_retry",true},{"reason","leader_execute_unconfirmed"}});
    if(!order.Run())return "outcome_unknown";
    data["submitted"]=true;
    J result;
    if(!live()||!f.Stable(true)||!Result(b,c,p,before,result))return "outcome_unknown";
    data.erase("reason");
    data.update(result);
    data["completed"]=true;
    return "completed";
}
