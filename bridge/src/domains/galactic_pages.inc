namespace {
J Unavailable(const char* reason){
    return {{"available",false},{"readback_complete",false},{"reason",reason}};
}
struct Window {
    Id offset{},limit{20},total{};
    bool Open(const J& params){
        if(params.contains("offset")&&!Field(params,"offset",offset))return false;
        if(params.contains("limit")&&!Field(params,"limit",limit))return false;
        limit=(std::min)(limit,32u);
        return limit!=0;
    }
    bool Take(){
        const auto current=total++;
        return current>=offset&&current-offset<limit;
    }
    void Finish(J& page)const{
        page.update({{"offset",offset},{"limit",limit},{"total_count",total},
            {"next_offset",offset<total&&total-offset>limit?J(offset+limit):J(nullptr)}});
    }
};
J Inspect(const Frame& f,const Request& p,bool detail,Ptr visibleType=0){
    Scope scope;
    J row={{"action",Actions[p.which]},{"arguments",p.Args()},{"native_valid",nullptr},{"selectable",false}};
    if(!scope.Open(f,p,visibleType)){
        row["reason"]="community_action_scope_unavailable";return row;
    }
    Order order(f.b);
    Check(f,p,scope,order,row,detail);
    if(f.paired&&!m56::effects::actionProfiles().has(Actions[p.which])){
        row["selectable"]=false;
        row["local_observer_available"]=false;
        if(!row.contains("reason"))row["reason"]="local_observer_unavailable";
    }
    return row;
}
void AddAction(const Frame& f,J& rows,unsigned action,Id id=InvalidId,bool detail=true){
    Request p;p.which=action;p.resolution=id;
    rows.push_back(Inspect(f,p,detail));
}
struct Council {
    Id leader{InvalidId};
    Refs members,permanent;
    bool Open(const Frame& f){
        const auto b=f.b,at=f.community;
        return Pointer(b+0x6CE898)==0x74FF00000178B983ULL&&Pointer(b+0x6CE8EF)==0xBA00000198868D4CULL&&
            Pointer(b+0x6CE90C)==0xBA000001B0868D4CULL&&Read(at+hub::leader,leader)&&
            Roster(at+hub::council,members)&&Roster(at+hub::permanent_council,permanent);
    }
    bool Stable(const Frame& f)const{
        Council check;
        return check.Open(f)&&leader==check.leader&&members==check.members&&permanent==check.permanent;
    }
};
bool Identified(const Frame& f,Id id){
    return id!=InvalidId&&(id==f.c||diplomacy::Known(f.b,f.c,id));
}
void Overview(const Frame& f,const Council& council,J& page){
    const auto b=f.b,at=f.community;
    page.update({{"member_count",f.members.size()},{"is_member",true},{"galactic_empire",f.Empire()},
        {"is_council_member",council.members.contains(f.c)},{"permanent_seat",council.permanent.contains(f.c)},
        {"council_member_count",council.members.size()},{"is_community_leader",council.leader==f.c},
        {"current_resolution_id",Ref(f.voting)}});
    if(Identified(f,council.leader))page["community_leader_id"]=council.leader;
    if(Pointer(b+0x6CED79)==0xE8B60F0124C3B60FULL&&Pointer(b+0x6CEDB6)==0x8040EDD040EBB60FULL&&
       Pointer(b+0x6CEDF6)==0x6D7401E38002EBC0ULL){
        page["council_veto_enabled"]=(f.flags&1)!=0;
        page["council_emergency_measures_enabled"]=(f.flags&2)!=0;
    }
    std::int32_t value{},length{};
    if(Pointer(b+0x6CED40)==0x1D3B000002EC9E8BULL&&Read(at+hub::council_positions,value)&&value>=0)
        page["council_seats"]=value;
    if(f.voting!=InvalidId&&Pointer(b+0x6CF35B)==0x868B000002DC86FFULL&&
       Pointer(b+0x6CF367)==0x087C000002D8863BULL&&Read(at+hub::days,value)&&
       Read(at+hub::vote_length,length)&&value>=0&&length>=0){
        page["session_days_elapsed"]=value;
        page["session_length_days"]=length;
        page["session_days_remaining"]=(std::max)(length-value,0);
    }else if(f.voting==InvalidId&&Pointer(b+0x6CF6CF)==0xC085000002E0868BULL&&
             Read(at+hub::cooldown,value)&&value>=0)page["recess_days_remaining"]=value;
    if(Pointer(b+0x6CFEE3)==0xC085000002E4868BULL&&Read(at+hub::election,value)&&value>=0)
        page["council_election_days_remaining"]=value;
    if(council.leader!=InvalidId&&!f.Empire()&&Pointer(b+0x6D056F)==0xC085000002E8868BULL&&
       Read(at+hub::custodian_term,value))page["custodian_term_days_raw"]=value;
    if(f.Empire()&&Pointer(b+0x6CEE2A)==0xCF8B4800003EB1BAULL){
        std::int64_t authority{};
        if(Read(at+hub::imperial_authority,authority))page["imperial_authority_raw"]=std::to_string(authority);
    }
    const auto focus=Pointer(at+hub::focus);
    if(focus&&Pointer(b+0x6CE98B)==0x48000002C88E8B48ULL&&Present(b,focus)==1){
        const auto key=engine::DefinitionKey(focus);
        if(dt::Key(key))page["focus_key"]=key;
    }
    AddPower(b,f.c,page);
}
void AddFreeze(const Frame& f,const Motion& m,J& row){
    row["freeze_date_hours_raw"]=m.freeze;
    if(!m.freeze){row["frozen"]=false;return;}
    Id months{};
    if(f.hours<m.freeze||Pointer(f.b+0x6D6500)!=0x44000000C0898B44ULL||
       Pointer(f.b+0x6D651C)!=0x2B1E02C8450D056BULL||Pointer(f.b+0x6D6529)!=0x000004748F0FC085ULL||
       !Read(f.b+0x335AA30,months)||months>INT32_MAX/30)return;
    const auto days=months*30,elapsed=(f.hours-m.freeze)/24;
    row["frozen"]=days>elapsed;
    row["freeze_days_remaining"]=days>elapsed?days-elapsed:0;
}
void AddIdentity(const Frame& f,const Motion& m,J& row){
    row["localized_name"]=Title(f.b,m.type);
    if(Identified(f,m.sponsor))row["sponsor_country_id"]=m.sponsor;
    if(m.target.id==InvalidId)return;
    // An old proposal can outlive visibility of its target. Do not treat
    // its saved target ref as present-day permission to inspect it.
    bool visible=!m.target.tag&&Identified(f,m.target.id);
    if(m.target.tag&&TypeProfile(f.b)){
        const auto object=ResolveTarget(f.b,m.target);
        visible=object&&VisibleTarget(f,m.type,object,true)==1;
    }
    if(visible){
        m.target.Add(row);
        row["target_name"]=TargetLabel(f.b,m.target);
    }else row["target_visible"]=false;
}
bool Annotate(const Frame& f,J& row,bool detail){
    Id id{};Motion m;
    if(!Field(row,"resolution_id",id)||!m.Open(f.b,id)||!row.contains("resolution_key")||row.at("resolution_key")!=m.key)
        return false;
    if(detail)AddIdentity(f,m,row);
    if(row.at("stage")=="last_only"&&id==f.last&&m.passed&&m.passed<=f.hours&&OneShot(f,m)){
        row.update({{"stage","passed"},{"result_confirmed",true},{"outcome","passed"},{"persistent_list_entry",false}});
    }
    if(row.at("stage")=="passed"&&m.passed)row["pass_date_hours_raw"]=m.passed;
    if(!f.Queued(id)&&!f.Current(id))return true;
    row.update({{"own_vote",Votes[m.Vote(f.c)]},{"supporter_count",m.supporters.size()},
        {"opponent_count",m.opponents.size()},{"actions",J::array()}});
    Weight weight;
    if(weight.ReadBallots(f,m))row["weight"]=weight.Row();
    auto& actions=row["actions"];
    if(f.Queued(id)){
        AddFreeze(f,m,row);
        for(unsigned which=Support;which<=Freeze;++which){
            if(which==Withdraw&&m.sponsor!=f.c)continue;
            AddAction(f,actions,which,id,detail);
        }
    }else AddAction(f,actions,EndSession,id,detail);
    Motion after;
    return after.Open(f.b,id)&&after==m;
}
bool Members(const Frame& f,const Council& council,Window& window,J& page){
    Motion motion;
    const bool voting=f.Current(f.voting)&&motion.Open(f.b,f.voting);
    for(const auto id:f.members){
        if(!window.Take())continue;
        J row={{"council_member",council.members.contains(id)},{"permanent_seat",council.permanent.contains(id)},
            {"community_leader",council.leader==id},{"self",id==f.c}};
        if(Identified(f,id)){
            row["country_id"]=id;row["name"]=TargetLabel(f.b,Target{id,0});
            AddPower(f.b,id,row);
            if(voting)row["current_vote"]=Votes[motion.Vote(id)];
        }else row["identity_visible"]=false;
        page["rows"].push_back(std::move(row));
    }
    Motion after;
    return !voting||(after.Open(f.b,f.voting)&&after==motion);
}
bool Favors(const Frame& f,const J& params,Window& window,J& page){
    Request p;p.which=Borrow;
    if(!Field(params,"resolution_id",p.resolution))return false;
    if(!f.Queued(p.resolution)&&!f.Current(p.resolution)){
        page=Unavailable("resolution_not_open");return true;
    }
    Ledger ledger;Motion m;
    if(!ledger.Open(f,p.resolution)||!m.Open(f.b,p.resolution))return false;
    page.update({{"resolution_id",m.id},{"resolution_key",m.key},{"own_vote",Votes[m.Vote(f.c)]},
        {"favors_limit",ledger.cap},{"resolution_favors_used",ledger.spent},{"remaining_favor_capacity",ledger.Remaining()}});
    Weight weight;
    if(weight.ReadBallots(f,m))page["weight"]=weight.Row();
    if(params.contains("favors")){
        if(!Amounts(params.at("favors"),p.favors,p.total))return false;
        page["actions"].push_back(Inspect(f,p,true));
    }
    Refs ids;
    for(const auto& [id,n]:ledger.available)ids.insert(id);
    for(const auto& [id,n]:ledger.used)if(f.members.contains(id)&&Identified(f,id))ids.insert(id);
    for(const auto id:ids){
        if(!window.Take())continue;
        const auto held=ledger.available.contains(id)?ledger.available.at(id):0u;
        const auto previous=ledger.used.contains(id)?ledger.used.at(id):0u;
        J row={{"country_id",id},{"name",TargetLabel(f.b,Target{id,0})},{"available_favors",held},
            {"already_called_in",previous},{"maximum_additional",(std::min)(held,ledger.Remaining())},
            {"vote",Votes[m.Vote(id)]},{"actions",J::array()}};
        AddPower(f.b,id,row);
        if(held&&ledger.Remaining()){
            Request one;one.which=Borrow;one.resolution=p.resolution;one.total=1;one.favors.emplace(id,1);
            row["actions"].push_back(Inspect(f,one,true));
        }
        page["rows"].push_back(std::move(row));
    }
    Ledger check;Motion after;
    return check.Open(f,p.resolution)&&check==ledger&&after.Open(f.b,m.id)&&after==m;
}
#include "galactic_browser.inc"
}
J Page(Ptr b,Id c,const J& params,bool single){
    Frame f;Window window;Council council;
    if(!f.Open(b,c)||bool(f.paired)==single||!params.contains("resolution_view")||!window.Open(params))
        return Unavailable("community_state_unavailable");
    if(!f.Member())return Unavailable("community_membership_required");
    if(!council.Open(f))return Unavailable("community_council_unavailable");
    const auto& view=params.at("resolution_view");
    J page={{"available",true},{"readback_complete",true},{"resolution_view",view},
        {"rows",J::array()},{"actions",J::array()}};
    Overview(f,council,page);
    const bool ok=view=="members"?Members(f,council,window,page):view=="focus"?FocusPage(f,params,window,page):
        view=="proposals"?Proposals(f,params,window,page):view=="favors"&&Favors(f,params,window,page);
    if(!ok||!council.Stable(f)||!f.Stable())return Unavailable("community_view_unavailable");
    if(page.value("available",false))window.Finish(page);
    return page;
}
bool Supplement(Ptr b,Id c,const J& params,bool single,J& page){
    Frame f;
    if(!f.Open(b,c)||bool(f.paired)==single||page.value("is_member",false)!=f.Member())return false;
    page["actions"]=J::array();
    AddAction(f,page["actions"],f.Member()?Leave:Join);
    if(!f.Member())return f.Stable();
    Council council;
    if(council.Open(f)){
        Overview(f,council,page);
        if(!council.Stable(f))return false;
    }else page["council_details_available"]=false;
    for(auto& row:page["rows"]){
        if(!Annotate(f,row,params.contains("resolution_id"))){
            row.erase("actions");
            row["details_available"]=false;
            page["readback_complete"]=false;
        }
    }
    return f.Stable();
}
