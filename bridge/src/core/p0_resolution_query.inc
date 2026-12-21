// Include after CommandOwner and civic_query. CGalacticCommunity 6CE880
// saves distinct proposed, passed and failed reference lists. "last" and
// the disappearance of an active vote do not establish its outcome.
namespace {
namespace proceedings {
struct Index {
    std::set<Id> proposed,passed,failed;
    Id voting=InvalidId,last=InvalidId;
    bool operator==(const Index&)const=default;
    bool open(Ptr p){
        return Read(p+CGalacticCommunity::voting,voting)&&Read(p+CGalacticCommunity::last,last)&&
            ballot::roster(p+CGalacticCommunity::proposed,proposed)&&
            ballot::roster(p+CGalacticCommunity::passed,passed)&&
            ballot::roster(p+CGalacticCommunity::failed,failed);
    }
    J row(Id id)const{
        bool active=id==voting,queued=proposed.contains(id),yes=passed.contains(id),no=failed.contains(id);
        bool conflict=(yes&&no)||((active||queued)&&(yes||no));
        auto obj=Resolve(base,sdk::db::CResolution,sdk::rt::CResolution_id,id);
        std::string key=obj?engine::DefinitionKey(Pointer(obj+CResolution::type)):"";
        // Never project the full vote rosters, target refs or sponsor into
        // the observer. Only community-visible counts, laws and C's vote.
        J r={{"resolution_id",id},{"resolution_key",!key.empty()&&key.size()<=256?J(key):J(nullptr)},
            {"stage",conflict?"conflicting_lists":active?"voting":queued?"proposed":yes?"passed":no?"failed":"last_only"},
            {"last",last==id},{"result_confirmed",!conflict&&(yes||no)},
            {"outcome",!conflict&&(yes||no)?J(yes?"passed":"failed"):J(nullptr)}};
        if(conflict)r["reason"]="inconsistent_resolution_lists";
        if(r.at("resolution_key")==nullptr)r["key_unavailable"]=true;
        return r;
    }
};
J preview(Id country,const ballot::State& s,Id i,bool adapter){
    J row={{"vote",ballot::choices[i]},{"resolution_id",s.resolution},{"current",i==s.value},
        {"native_valid",nullptr},{"selectable",false},{"arguments",{{"action","cast_vote"},
         {"resolution_id",s.resolution},{"vote",ballot::choices[i]}}}};
    if(i==s.value)row["reason"]="vote_already_recorded";
    else if(!s.subjectRightsKnown)row["reason"]="subject_vote_rights_unverified";
    else if(!adapter)row["reason"]="vote_adapter_unavailable";
    else{
        CommandOwner obj{0,base+layouts[Vote].table};
        if(!ballot::allocate(country,s.resolution,i,obj.cmd,false)){
            row["reason"]="vote_payload_unavailable";
            return row;
        }
        int valid=civic_query::check(obj.cmd,Vote);
        if(valid<0)row["reason"]="vote_legality_unknown";
        else{
            row["native_valid"]=bool(valid);
            row["selectable"]=bool(valid);
            if(!valid){
                row["reason"]="native_vote_rejected";
                if(engine::semantic_detail::Profile(base)){
                    choice_message::Buffer msg(base);
                    if(civic_query::check(obj.cmd,Vote,&msg.data)==0){
                        auto text=msg.text();
                        if(!text.empty())row["native_explanation"]=std::move(text);
                    }
                }
            }
        }
    }
    return row;
}
}
}
J resolutionPage(Ptr image,Id country,const J& params,bool single){
    J unavailable={{"available",false},{"readback_complete",false},{"reason","community_state_unavailable"}};
    auto scope=[&]{return image&&(single?soloFrame(image):(image==base&&country==targetCountry()))&&
                                authority::Actor(image,country,actor(country));};
    if(!scope())return unavailable;
    if(params.contains("resolution_view")){
        auto page=galactic_orders::Page(image,country,params,single);
        return scope()?page:unavailable;
    }
    auto w=world(),p=w?Pointer(w+CGameState::galactic_community):0;
    std::set<Id> members;
    if(!p||!ballot::roster(p+CGalacticCommunity::members,members))return unavailable;
    if(!members.contains(country)){
        J page={{"available",true},{"is_member",false},{"rows",J::array()},{"ballots",J::array()},
            {"total_count",0},{"next_offset",nullptr},{"readback_complete",true}};
        if(!galactic_orders::Supplement(image,country,params,single,page)||!scope())return unavailable;
        return page;
    }
    proceedings::Index before,after;
    if(!before.open(p))return unavailable;
    Id only=num(params,"resolution_id"),offset=params.value("offset",0u),limit=(std::min)(params.value("limit",20u),32u);
    std::set<Id> seen;
    std::vector<Id> ids;
    auto push=[&](Id id){
        if(id!=InvalidId&&(only==InvalidId||id==only)&&seen.insert(id).second)ids.push_back(id);
    };
    push(before.voting);push(before.last);
    for(const auto& group:{&before.proposed,&before.passed,&before.failed})
        for(auto id:*group)push(id);
    J rows=J::array(),choices=J::array();
    const auto end=(std::min)(offset+limit,static_cast<Id>(ids.size()));
    for(auto i=offset;i<end;++i)rows.push_back(before.row(ids[i]));
    J out={{"available",true},{"is_member",true},{"member_count",members.size()},
        {"proposed_count",before.proposed.size()},{"passed_count",before.passed.size()},{"failed_count",before.failed.size()},
        {"offset",offset},{"limit",limit},{"total_count",ids.size()},{"next_offset",end<ids.size()?J(end):J(nullptr)},
        {"readback_complete",true},{"rows",std::move(rows)},{"history_scope","visible_community_lists_only"}};
    if(only!=InvalidId&&ids.empty())out["reason"]="resolution_not_in_visible_lists";
    ballot::State state;
    if(before.voting==InvalidId)out["vote_reason"]="no_current_vote";
    else if(before.passed.contains(before.voting)||before.failed.contains(before.voting))out["vote_reason"]="inconsistent_resolution_lists";
    else if(!ballot::read(country,state)||state.resolution!=before.voting)out["vote_reason"]="current_vote_unavailable";
    else{
        out.update({{"current_resolution_id",state.resolution},{"current_resolution_key",state.key},
            {"current_vote",ballot::choices[state.value]},{"supporter_count",state.supporters.size()},
            {"opponent_count",state.opponents.size()}});
        out.update(state.rights());
        if(only==InvalidId||only==state.resolution){
            const bool adapter=(single||mine(Vote))&&ballot::ready();
            for(Id i=0;i<ballot::choices.size();++i)choices.push_back(proceedings::preview(country,state,i,adapter));
            ballot::State check;
            if(!ballot::read(country,check)||state.resolution!=check.resolution||state.key!=check.key||
                !state.stable(check)||state.supporters!=check.supporters||state.opponents!=check.opponents)return unavailable;
        }
    }
    out["ballots"]=std::move(choices);
    if(!galactic_orders::Supplement(image,country,params,single,out))return unavailable;
    std::set<Id> now;
    if(!scope()||world()!=w||Pointer(w+CGameState::galactic_community)!=p||
       !ballot::roster(p+CGalacticCommunity::members,now)||now!=members||!after.open(p)||before!=after)return unavailable;
    return out;
}
