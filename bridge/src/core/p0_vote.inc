// CCastVoteCommand in profile 9281. BA2F7D invokes 5215E0; enum 0 adds
// to supporters, 1 to opponents, 2 removes from both. BA2FF9 may cast
// linked subject votes. Require this exact native treaty outcome and
// preservation of all ballots outside the affected group.
namespace ballot {
namespace vote=cmd::cast_vote_command;
constexpr std::array choices{"support","oppose","abstain"};
static_assert(vote::kSize==0x30&&vote::force_valid_vote_command==0x2c);
bool ready(){
    return localProfile(Vote)&&Pointer(base+vote::kVtableRva)==base+0x1caf90&&
        Pointer(base+vote::kFactoryRva)==0x000030b928ec8348ULL&&
        Pointer(base+0xba8b69)==0x48d23301644232e8ULL&&
        Pointer(base+0xba3020)==0x74894808245c8948ULL&&
        Pointer(base+0xba335c)==0x01b004742c673845ULL&&
        Pointer(base+0xba2f7d)==0xbb8b48ff97e65ee8ULL&&
        Pointer(base+0xba2ff9)==0xc78348ff97e5e2e8ULL&&
        Pointer(base+0x5215f5)==0xe883411e74c08545ULL&&
        Pointer(base+0x52160a)==0xe80ceb00000221e8ULL&&
        Pointer(base+0x521611)==0xe805eb0000015ae8ULL&&
        Pointer(base+0x521618)==0x4b8b4400000093e8ULL&&
        Pointer(base+0x52174f)==0xe1b9b8e8384f8d48ULL&&
        Pointer(base+0x52180f)==0xe1b8f8e8504f8d48ULL&&
        Pointer(base+0x521880)==0x476348ffd7ef6be8ULL&&
        Pointer(base+0xba30f2)==0x4500000550808b48ULL;
}
struct State {
    Ptr state{},community{},object{},type{};
    Id hours{};
    Id resolution=InvalidId,value=2;
    std::string key;
    std::set<Id> supporters,opponents;
    // BA2FE6 checks exactly the same agreement predicate as BA15B4.
    // Only a true return skips casting a second ballot at BA2FF9.
    std::set<Id> subjects,linked;
    bool subjectRightsKnown{};
    bool stable(const State& o)const{
        return state==o.state&&community==o.community&&object==o.object&&type==o.type&&hours==o.hours&&
            subjects==o.subjects&&linked==o.linked&&subjectRightsKnown==o.subjectRightsKnown;
    }
    J rights()const{
        return {{"subject_count",subjects.size()},{"subject_votes_excluded",subjectRightsKnown?J(linked.empty()):J(nullptr)},
            {"linked_subject_count",subjectRightsKnown?J(linked.size()):J(nullptr)},
            {"subject_rights_verified",subjectRightsKnown}};
    }
};
bool roster(Ptr field,std::set<Id>& values){
    design_pair::Span rows;
    if(!rows.open(field+8,8192))return false;
    for(Id i=0;i<rows.size;++i){
        auto id=get(rows.data+4*i);
        if(id==InvalidId||!values.insert(id).second)return false;
    }
    return rows.stable(field+8);
}
bool checkSubjects(Ptr w,Id c,State& s){
    if(s.subjects.empty())return true;
    return ready()&&Pointer(base+0xba2ef9)==0x4800000750b88b4cULL&&Pointer(base+0xba2f82)==0x4800002b38bb8b48ULL&&
        Pointer(base+0xba2fdf)==0xe8000009c08f8d49ULL&&Pointer(base+0xba2fe6)==0x75c084ffec4795e8ULL&&
        Pointer(base+0xba2feb)==0x28458b440f75c084ULL&&
        galactic_orders::LinkedSubjects(base,w,c,s.subjects,s.linked);
}
bool read(Id c,State& state){
    auto w=world(),community=Pointer(w+CGameState::galactic_community);
    auto country=actor(c);
    std::set<Id> members,subjects;
    if(!w||!community||!authority::Actor(base,c,country)||
       !roster(community+CGalacticCommunity::members,members)||!members.contains(c)||
       !roster(country+CCountry::subjects,subjects))return false;
    state.subjects=std::move(subjects);
    auto field=community+CGalacticCommunity::voting;
    state.resolution=get(field);
    auto resolution=Resolve(base,sdk::db::CResolution,sdk::rt::CResolution_id,state.resolution);
    if(!resolution||state.resolution==InvalidId||
       !roster(resolution+CResolution::supporters,state.supporters)||
       !roster(resolution+CResolution::opponents,state.opponents))return false;
    for(auto id:state.supporters)if(state.opponents.contains(id))return false;
    state.subjectRightsKnown=checkSubjects(w,c,state);
    state.value=state.supporters.contains(c)?0:state.opponents.contains(c)?1:2;
    state.state=w;state.community=community;state.object=resolution;state.type=Pointer(resolution+CResolution::type);
    if(!Read(w+sdk::rt::CGameState_date_hours,state.hours))return false;
    state.key=engine::DefinitionKey(state.type);
    return !state.key.empty()&&state.key.size()<=256&&world()==w&&
        Pointer(w+CGameState::galactic_community)==community&&get(field)==state.resolution&&
        Resolve(base,sdk::db::CResolution,sdk::rt::CResolution_id,state.resolution)==resolution;
}
Id choice(const J& p){
    if(!p.contains("vote"))return InvalidId;
    for(Id i=0;i<choices.size();++i)if(p.at("vote")==choices[i])return i;
    return InvalidId;
}
bool prior(Id c,const J& p,State& before){
    auto value=choice(p);
    return ready()&&yes(p,"commit")&&value<=2&&read(c,before)&&before.subjectRightsKnown&&
        before.resolution==num(p,"resolution_id")&&before.value!=value;
}
bool decode(Ptr cmd,Record& r){
    auto v=get(cmd+vote::vote),resolution=get(cmd+vote::resolution);
    std::uint8_t force{};
    if(!ready()||get(cmd+vote::country)!=r.country||resolution==InvalidId||v>2||
       !Read(cmd+vote::force_valid_vote_command,force)||force)return false;
    r.method="set_domain_control";
    r.args={{"action","cast_vote"},{"commit",true},{"resolution_id",resolution},{"vote",choices[v]}};
    return true;
}
bool allocate(Id c,Id resolution,Id value,Ptr& out,bool validate=true)noexcept{
    __try{
        out=reinterpret_cast<Ptr(*)()>(base+vote::kFactoryRva)();
        if(!out||Pointer(out)!=base+vote::kVtableRva)return false;
        auto args=reinterpret_cast<Id*>(out+vote::resolution);
        if(args[0]!=InvalidId||args[1]!=InvalidId||args[2]!=2||
           *reinterpret_cast<const std::uint8_t*>(out+vote::force_valid_vote_command))return false;
        args[0]=resolution;args[1]=c;args[2]=value;
        return !validate||reinterpret_cast<bool(*)(Ptr,void*)>(base+layouts[Vote].check)(out,nullptr);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool prepare(Id c,const J& p,Ptr& out){
    State state;
    return prior(c,p,state)&&allocate(c,state.resolution,choice(p),out);
}
bool result(Record& r,const State& before){
    State after;
    if(!read(r.country,after)||!after.subjectRightsKnown||!before.stable(after)||after.resolution!=before.resolution||
       after.key!=before.key||after.value!=choice(r.args))return false;
    if(!galactic_orders::BallotsMatch(r.country,before.linked,after.value,before.supporters,before.opponents,
        after.supporters,after.opponents))return false;
    r.effect.update(after.rights());
    r.effect.update({{"resolution_id",after.resolution},{"resolution_key",before.key},
        {"previous_vote",choices[before.value]},{"vote",choices[after.value]},
        {"other_ballots_preserved",true},{"vote_recorded",true},{"completed",true},
        {"linked_subject_votes_confirmed",true},{"readback_confirmed",true},
        {"confirmation_scope",after.linked.empty()?"country_ballot_only":"country_and_bound_subject_ballots"},
        {"resolution_outcome",nullptr},
        {"result_query",{{"method","get_diplomacy"},{"params",{{"resolutions",true},{"resolution_id",after.resolution}}}}}});
    return true;
}
}
