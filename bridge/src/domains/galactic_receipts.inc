namespace {
bool OneShot(const Frame& f,const Motion& m)noexcept{
    std::uint8_t bits{};
    return PassedProfile(f.b)&&Pointer(f.b+0x345BA0)==0x0FC23AC22201B60FULL&&
        Pointer(f.b+0x6D2E0E)==0x0001A88D8D4908B2ULL&&Pointer(f.b+0x6D2E1E)==0x8D8D48D48B492275ULL&&
        Read(m.type+0x1A8,bits)&&(bits&8);
}
bool SameMotion(const J& before,const Motion& m){
    return m.object==before.at("object").get<Ptr>()&&m.type==before.at("type").get<Ptr>()&&
        before.at("key")==m.key&&before.at("sponsor")==m.sponsor&&
        before.at("target")==m.target.id&&before.at("tag")==m.target.tag;
}
bool VotesConfirmed(const Frame& f,const Request& p,const J& before,const Motion& m,J& out){
    const bool created=p.which==Propose;
    const auto vote=created?0:p.which-Support;
    Refs subjects,linked,yes,no;
    if(!Roster(f.actor+nation::subjects,subjects)||!LinkedSubjects(f.b,f.world,f.c,subjects,linked)||
       before.at("linked")!=J(linked))return false;
    if(!created){
        yes=before.at("supporters").get<Refs>();
        no=before.at("opponents").get<Refs>();
        out["previous_vote"]=Votes[yes.contains(f.c)?0:no.contains(f.c)?1:2];
    }
    if(!BallotsMatch(f.c,linked,vote,std::move(yes),std::move(no),m.supporters,m.opponents))return false;
    out.update({{"vote_recorded",true},{"vote",Votes[vote]},{"subject_rights_verified",true},
        {"linked_subject_count",linked.size()},{"linked_subject_votes_confirmed",true},{"other_ballots_preserved",true}});
    return true;
}
bool Outcome(const Frame& f,const Request& p,const J& before,const Motion& m,J& out){
    // 6D2E0E omits the persistent-list insert for one-shot resolutions.
    // Both pass paths still stamp the object and set community.last.
    if(f.last!=m.id||f.voting==m.id||f.proposed.contains(m.id)||!PassedProfile(f.b))return false;
    const bool passed=f.passed.contains(m.id),failed=f.failed.contains(m.id);
    const bool stamped=m.passed&&m.passed==f.hours&&before.at("pass_date")!=m.passed;
    if(failed){
        if(p.which==Focus||passed||stamped||before.at("pass_date")!=m.passed)return false;
        out["resolution_outcome"]="failed";
    }else{
        if(p.which==Veto||!stamped||(!passed&&!OneShot(f,m)))return false;
        out.update({{"resolution_outcome","passed"},{"pass_date_hours_raw",m.passed},{"persistent_list_entry",passed}});
    }
    if(p.which==Focus){
        out.update({{"galactic_focus_confirmed",true},{"confirmation_scope","focus_resolution_passed"}});
        return true;
    }
    out[p.which==Veto?"veto_confirmed":"session_ended"]=true;
    out["confirmation_scope"]=p.which==Veto?"veto_and_resolution_failure":"session_closed_and_outcome_recorded";
    return true;
}
void Payment(const Frame& f,const J& before,J& out){
    out["charge_matches_quote"]=nullptr;
    if(!before.contains("cost_raw"))return;
    out["cost_raw"]=before.at("cost_raw");
    if(!before.contains("balances"))return;
    const charge::Snapshot prior{f.hours,f.c,before.at("balances"),before.at("mirror")};
    const auto result=charge::Compare(prior,charge::Read(f.b,f.world,f.c),before.at("cost_raw"));
    out["charge_matches_quote"]=result.at("charge_matches_quote");
    const auto& changes=result.at("stockpile_delta_raw");
    if(changes.is_object()){
        J deltas=J::object();
        for(const auto& [name,price]:before.at("cost_raw").items())
            if(changes.contains(name))deltas[name]=changes.at(name);
        out["quoted_resource_delta_raw"]=std::move(deltas);
    }
}
}
bool Capture(Ptr b,Id c,const J& request,J& before){
    Frame f;Request p;Scope scope;
    if(!p.Parse(request)||!f.Open(b,c)||!scope.Open(f,p)||scope.Conflict(f,p))return false;
    before={{"request",request},{"country",c},{"hours",f.hours},{"world",f.world},{"community",f.community},
            {"actor",f.actor},{"paired",f.paired},{"members",f.members},{"voting",f.voting},{"proposed",f.proposed}};
    if(!Membership(p.which)){
        before["type"]=scope.type;
        if(p.which==Focus){
            before["focus_existing"]=scope.focus.existing;
            before["passed"]=f.passed;before["failed"]=f.failed;before["last"]=f.last;
        }
        if(p.which==Propose||Ballot(p.which))before["linked"]=scope.linked;
        if(p.which!=Propose){
            const auto& m=scope.law;
            before.update({{"object",m.object},{"key",m.key},{"sponsor",m.sponsor},{"target",m.target.id},
                {"tag",m.target.tag},{"supporters",m.supporters},{"opponents",m.opponents},
                {"freeze",m.freeze},{"pass_date",m.passed}});
        }
        if(p.which==Borrow){
            auto expected=scope.ledger;
            if(!expected.Apply(p))return false;
            before["used_after"]=Pledges(expected.used);
            before["available_after"]=Pledges(expected.available);
            before["spent_after"]=expected.spent;
            before["cap"]=expected.cap;
        }
    }
    if(Priced(p.which)){
        Order order(b);
        if(order.Init(f,p,scope)&&Matches(f,p,scope,order.at)){
            const auto price=Price(f,p,scope,order);
            if(price.value("available",false)){
                before["cost_raw"]=price.at("cost_raw");
                const auto balances=charge::Read(b,f.world,c);
                if(balances.hours==f.hours&&balances.country==c&&balances.balances.is_object()){
                    before["balances"]=balances.balances;before["mirror"]=balances.research_mirror;
                }
            }
        }
    }
    return f.Stable();
}
bool Result(Ptr b,Id c,const J& request,const J& before,J& effect){
    Frame f;Request p;
    if(!p.Parse(request)||!Profile(b,p.which)||!before.is_object()||!before.contains("request")||
       before.at("request")!=request||before.value("country",InvalidId)!=c||!f.Open(b,c)||
       before.value("world",Ptr{})!=f.world||before.value("actor",Ptr{})!=f.actor||
       before.value("community",Ptr{})!=f.community||before.at("hours")!=f.hours||before.at("paired")!=f.paired)return false;
    J out=request;
    out.erase("commit");out["country_id"]=c;
    if(Membership(p.which)){
        const auto old=before.at("members").get<Refs>();
        if(old.contains(c)==f.Member()||f.Member()!=(p.which==Join))return false;
        out.update({{"is_member",f.Member()},{"was_member",old.contains(c)},{"confirmation_scope","own_membership_changed"}});
    }else{
        auto pending=before.at("proposed").get<Refs>();
        Motion m;
        if(p.which==Focus){
            if(f.last==InvalidId||!m.Open(f.b,f.last)||m.key!=p.key||m.target.id!=InvalidId||
               m.type!=before.at("type").get<Ptr>())return false;
            const auto existing=before.at("focus_existing").get<Id>();
            if(existing==InvalidId){
                if(m.sponsor!=c||pending.contains(m.id)||before.at("voting")==m.id||before.at("last")==m.id||
                   before.at("passed").get<Refs>().contains(m.id)||before.at("failed").get<Refs>().contains(m.id))return false;
            }else if(m.id!=existing||!SameMotion(before,m))return false;
            if(!Outcome(f,p,before,m,out))return false;
            out.update({{"resolution_id",m.id},{"existing_motion_reused",existing!=InvalidId}});
        }else if(p.which==Propose){
            if(f.proposed.size()!=pending.size()+1||before.at("voting")!=f.voting)return false;
            Id created=InvalidId;
            for(const auto id:f.proposed)if(!pending.contains(id)){
                if(created!=InvalidId)return false;
                created=id;
            }
            if(created==InvalidId||!f.Queued(created)||!m.Open(b,created)||m.sponsor!=c||
               m.key!=p.key||m.type!=before.at("type").get<Ptr>()||m.target!=p.target||!VotesConfirmed(f,p,before,m,out))return false;
            out.update({{"resolution_id",created},{"proposal_registered",true},{"confirmation_scope","new_proposal_and_sponsor_ballots"}});
        }else{
            out["resolution_key"]=before.at("key");
            if(p.which==Withdraw){
                if(before.at("sponsor")!=c||pending.erase(p.resolution)!=1||pending!=f.proposed||
                   before.at("voting")!=f.voting||f.voting==p.resolution||f.passed.contains(p.resolution)||
                   f.failed.contains(p.resolution)||f.last==p.resolution)return false;
                out.update({{"proposal_withdrawn",true},{"confirmation_scope","own_proposal_removed_from_queue"}});
            }else if(!m.Open(b,p.resolution)||!SameMotion(before,m))return false;
            else if(Ballot(p.which)){
                if(!f.Queued(m.id)||pending!=f.proposed||before.at("voting")!=f.voting||
                   !VotesConfirmed(f,p,before,m,out))return false;
                out["confirmation_scope"]="proposed_resolution_ballots";
            }else if(p.which==Emergency){
                if(!f.Current(m.id)||before.at("voting")==m.id||!pending.contains(m.id)||f.proposed.contains(m.id))return false;
                out.update({{"emergency_session_started",true},{"confirmation_scope","selected_proposal_now_in_session"}});
            }else if(p.which==Veto||p.which==EndSession){
                if(!Outcome(f,p,before,m,out))return false;
            }else if(p.which==Freeze){
                if(!f.Queued(m.id)||pending!=f.proposed||m.freeze!=f.hours||before.at("freeze")==m.freeze)return false;
                out.update({{"freeze_date_hours_raw",m.freeze},{"confirmation_scope","proposal_freeze_date_changed"}});
            }else if(p.which==Borrow){
                Ledger actual;
                if(!f.Member()||before.at("members")!=J(f.members)||pending!=f.proposed||before.at("voting")!=f.voting||
                   !actual.Open(f,p.resolution)||before.at("used_after")!=Pledges(actual.used)||
                   before.at("available_after")!=Pledges(actual.available)||before.at("spent_after")!=actual.spent||
                   before.at("cap")!=actual.cap)return false;
                out.update({{"favors_applied",true},{"called_in_count",p.total},{"resolution_favors_used",actual.spent},
                    {"remaining_favor_capacity",actual.Remaining()},{"confirmation_scope","held_and_called_in_favors_reconciled"}});
            }else return false;
        }
        if(!out.contains("resolution_outcome"))out["resolution_outcome"]=nullptr;
        if(p.which!=Withdraw)out["result_query"]={{"method","get_diplomacy"},
            {"params",{{"resolutions",true},{"resolution_id",out.at("resolution_id")}}}};
    }
    if(Priced(p.which))Payment(f,before,out);
    if(!f.Stable())return false;
    out.update({{"completed",true},{"completion_confirmed",true},{"readback_confirmed",true}});
    effect=std::move(out);
    return true;
}
std::string Execute(Ptr b,Id c,const J& request,J& data,const std::function<bool()>& live){
    Frame f;Request p;Scope scope;
    if(!p.Parse(request))return "invalid_arguments";
    if(!live||!live()||!f.Open(b,c)||f.paired||!f.Stable(true)||!scope.Open(f,p)){
        data["reason"]="community_action_scope_unavailable";return "unavailable_action";
    }
    Order order(b);
    if(!Check(f,p,scope,order,data,true))return "unavailable_action";
    J decoded,before;
    if(!Decode(b,order.at,c,decoded)||decoded!=request||!Capture(b,c,request,before)||
       !f.Stable(true)||order.Check()!=1||!live()){
        data["reason"]="community_action_changed";return "unavailable_action";
    }
    data.update({{"submitted",nullptr},{"do_not_retry",true},{"reason","community_action_outcome_unconfirmed"}});
    if(!order.Run())return "outcome_unknown";
    data["submitted"]=true;
    J effect;
    if(!live()||!Result(b,c,request,before,effect))return "outcome_unknown";
    data.erase("reason");data.update(effect);
    return "ok";
}
