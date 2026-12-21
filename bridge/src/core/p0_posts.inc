// CAssignLeaderCommand::IsValid dispatches through AC9E80 + ACA1AC.
// Entries 1, 3 and 9 resolve full CColony, CArmy and CCouncilPosition
// references. ACb385 writes council_location independently of location.
namespace posts {
struct Role {const char* name;const char* key;std::uint8_t type;bool remove=false;};
constexpr std::array roles{
    Role{"assign_governor","colony_id",1},Role{"assign_general","army_id",3},Role{"assign_council","position_id",9},
    Role{"unassign_governor","colony_id",1,true},Role{"unassign_general","army_id",3,true},Role{"unassign_council","position_id",9,true},
    Role{"assign_first_contact","first_contact_id",8}
};
constexpr Id firstContactKind=5;
static_assert(std::string_view(sdk::enums::EnvoyAssignment[firstContactKind])=="first_contact");
const Role* role(std::string_view action){
    for(const auto& r:roles)if(r.name==action)return &r;
    return nullptr;
}
bool ready(){
    static_assert(CLeader::location==0x110 && CLeader::council_location==0x120 &&
        sdk::db::CColony==0x335a388 && sdk::db::CArmy==0x335a1d8 && sdk::db::CCouncilPosition==0x335a150);
    return localProfile(Assign)&&science_leader::Profile(base)&&
        Pointer(base+0x1ed5b01)==0x74c084febf437ae8ULL&&Pointer(base+0x1ed5a49)==0xc48348febf53c2e8ULL&&
        Pointer(base+0x1ed5b64)==0x75c084febf5037e8ULL&&Pointer(base+0xac9e9b)==0xaca1ac80948b41ULL&&
        get(base+0xaca1ac)==0xac9ea8&&Pointer(base+0xac9ea8)==0x48028904d9058b48ULL&&
        get(base+0xaca1b4)==0xac9f35&&Pointer(base+0xac9f35)==0x480289029c058b48ULL&&
        get(base+0xaca1cc)==0xaca0d4&&Pointer(base+0xaca0d4)==0x4802890075058b48ULL&&
        Pointer(base+0xacb385)==0x480000012087110fULL&&Pointer(base+0xacb3d7)==0x450000011087110fULL;
}
bool target(Id c,const Role& role,Id id,Id& holder){
    std::uint8_t flag{};
    switch(role.type){
    case 1:{
        const auto cl=Resolve(base,sdk::db::CColony,sdk::rt::CColony_id,id);
        if(!cl||!Read(cl+CColony::carrier+4,flag)||flag)return false;
        const auto body=Resolve(base,sdk::db::CPlanet,sdk::rt::CPlanet_id,get(cl+CColony::carrier));
        return body&&get(body+CPlanet::owner)==c&&get(body+CPlanet::colony)==id&&Read(cl+CColony::governor,holder);
    }
    case 3:{
        const auto army=Resolve(base,sdk::db::CArmy,sdk::rt::CArmy_id,id);
        return army&&get(army+CArmy::owner)==c&&Read(army+CArmy::alive,flag)&&flag==1&&
            Read(army+CArmy::leader,holder);
    }
    case 9:{
        const auto seat=Resolve(base,sdk::db::CCouncilPosition,sdk::rt::CCouncilPosition_id,id);
        return seat&&get(seat+CCouncilPosition::country)==c&&Pointer(seat+CCouncilPosition::type)&&
            Read(seat+CCouncilPosition::leader,holder);
    }
    default:return false;
    }
}
// 133AA2F, 133AD4A and 14CE517 use the native null leader with
// a concrete location to vacate a post. Never use the human actor to
// infer which seat, country or officer the order is meant to replace.
bool canLeave(Ptr who,bool field,void* explanation=nullptr) noexcept{
    if(!who||Pointer(base+0x9a1400)!=0x74894810245c8948ULL||
       Pointer(base+0x1ed5add)!=0x0fc084feacb91ee8ULL)return false;
    __try{return reinterpret_cast<bool(*)(Ptr,void*,bool)>(base+0x9a1400)(who,explanation,field);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool displacementProfile(){
    return Pointer(base+0xacb2aa)==0xc0334500000de1e8ULL&&Pointer(base+0xacb37c)==0x100f41fffffa8fe8ULL&&
        Pointer(base+0xacb43e)==0xe90000012086110fULL&&Pointer(base+0xacb579)==0xeb0000011086110fULL&&
        Pointer(base+0x133aa2f)==0x8b0201d44a058b48ULL&&Pointer(base+0x133ad5b)==0x410000011083100fULL&&
        Pointer(base+0x14ce581)==0x410000012082100fULL&&Pointer(base+0x14ce58d)==0x49d233013442c641ULL&&
        Pointer(base+0x1ed5a33)==0x4101482446158b48ULL&&Pointer(base+0x3357e80)&&get(Pointer(base+0x3357e80)+0x20)==InvalidId;
}
struct Link{
    Ptr leader{};
    Id id{},kind{},location{},other{};
    std::uint8_t type{},otherType{};
    std::int32_t cooldown{};
    bool read(Id c,Id who,bool council){
        domestic::Choice roster;
        if(who==InvalidId||!domestic::leader(c,J{{"leader_id",who}},roster)||roster.state.at("matches")!=1)return false;
        id=who;leader=Resolve(base,sdk::db::CLeader,sdk::rt::CLeader_id,who);
        const auto at=leader+(council?CLeader::council_location:CLeader::location);
        const auto alt=leader+(council?CLeader::location:CLeader::council_location);
        return leader&&Read(at,type)&&Read(at+4,kind)&&Read(at+8,location)&&Read(alt,otherType)&&Read(alt+8,other)&&
            Read(leader+CLeader::cooldown,cooldown)&&(!type||(science_leader::DefaultKind(base)==kind&&!get(at+12)));
    }
    bool matches(Id expected,Id targetId)const{return type==expected&&(!type||location==targetId);}
    J otherPost()const{return {{"type",otherType},{"id",otherType?J(other):J(nullptr)}};}
};
const Role* occupiedType(Id type){
    for(const auto& slot:roles)if(!slot.remove&&slot.type==type)return &slot;
    return nullptr;
}
// Missing source or holder means vacant. Optional IDs are preconditions,
// never authorization to move an unknown or newly assigned leader.
bool state(Id c,const J& p,J& out,bool after,const char** failure=nullptr){
    auto reject=[&](const char* why){if(failure)*failure=why;return false;};
    const auto* r=role(p.value("action",""));
    const auto who=num(p,"leader_id"),dest=r?num(p,r->key):InvalidId;
    if(r&&r->type==8){
        if(p.size()!=4||!yes(p,"commit")||!authority::Actor(base,c,actor(c)))return reject("first_contact_scope_changed");
        const auto contact=first_contact::ResolveOwned(base,c,dest);
        const auto leader=diplomatic_action::OwnedEnvoy(base,c,who);
        domestic::Choice owned;
        Id holder{},kind{},target{};std::uint8_t type{};
        if(!contact||!leader||!domestic::leader(c,p,owned)||owned.state.at("matches")!=1||
           !Read(contact+first_contact::fields::leader,holder)||!Read(leader+CLeader::location,type)||
           !Read(leader+CLeader::location+4,kind)||!Read(leader+CLeader::location+8,target))
            return reject("first_contact_or_envoy_not_available");
        const bool matched=holder==who&&type==8&&kind==firstContactKind&&target==dest;
        if(matched!=after)return reject(after?"native_assignment_readback_pending":"already_assigned_to_contact");
        out={{"first_contact_id",dest},{"leader_id",who},{"assigned_envoy_id",holder==InvalidId?J(nullptr):J(holder)},
             {"location_type",type},{"location_target",type?J(target):J(nullptr)}};
        return true;
    }
    const auto old=num(p,"replace_leader_id"),src=num(p,"previous_location_id"),srcType=num(p,"previous_location_type");
    const bool move=src!=InvalidId,replace=old!=InvalidId,council=r&&r->type==9;
    if(!r||who==InvalidId||dest==InvalidId||!yes(p,"commit")||!authority::Actor(base,c,actor(c))||
       (srcType!=InvalidId)!=move||p.size()!=4u+2u*move+replace||old==who||(r->remove&&(move||replace)))return false;
    if((move||replace||r->remove)&&!displacementProfile())return reject("assignment_profile_unavailable");
    Id holder{};Link leader{},prior{};
    if(!target(c,*r,dest,holder)||!leader.read(c,who,council))return false;
    const auto expected=after?(r->remove?InvalidId:who):(r->remove?who:old);
    if(holder!=expected)return reject("appointment_holder_changed");
    const bool assigned=r->remove?!after:after;
    if(!leader.matches(assigned?r->type:(move?srcType:0u),assigned?dest:src))
        return reject("leader_current_post_changed");
    const Id ruler=get(actor(c)+CCountry::ruler);
    if((move||r->remove)&&who==ruler)return reject("ruler_post_protected");
    if(move){
        const auto* source=occupiedType(srcType);Id from{};
        if(!source||(srcType==9)!=council||(src==dest&&srcType==r->type)||!target(c,*source,src,from)||
            from!=(after?InvalidId:who))return reject("previous_post_changed");
    }
    if(replace&&(!prior.read(c,old,council)||!prior.matches(after?0:r->type,dest)||old==ruler))
        return reject("previous_holder_unavailable");
    if(!after&&(replace||r->remove)){
        const auto& leaving=replace?prior:leader;
        if(!canLeave(leaving.leader,!council))return reject(leaving.cooldown>0?"incumbent_assignment_cooldown":"native_incumbent_assignment_rejected");
    }
    out={{"owner",c},{"leader_id",who},{r->key,dest},{"location_type",leader.type},
        {"location_target",leader.type?J(leader.location):J(nullptr)},{"holder_id",holder==InvalidId?J(nullptr):J(holder)},
        {"location_field",council?"council_location":"location"},{"other_post",leader.otherPost()},
        {"assignment_cooldown",leader.cooldown}};
    if(move)out.update({{"previous_location_id",src},{"previous_location_type",srcType},{"previous_holder_id",after?J(nullptr):J(who)}});
    if(replace)out.update({{"replaced_leader_id",old},{"replaced_other_post",prior.otherPost()},
        {"replaced_assignment_cooldown",prior.cooldown},{"replaced_location_type",prior.type},
        {"replaced_location_target",after?J(nullptr):J(prior.location)}});
    return true;
}
bool decode(Ptr at,Record& r){
    std::uint8_t type{},cooldown{};
    if(!at||r.kind!=Assign||!ready()||Pointer(at)!=base+layouts[Assign].table||!Read(at+0x24,type)||
       !Read(at+0x34,cooldown)||cooldown!=1||get(at+0x30))return false;
    const auto id=get(at+0x20),dest=get(at+0x2c);
    if(type==8){
        if(get(at+0x28)!=firstContactKind)return false;
        J args={{"action","assign_first_contact"},{"leader_id",id},{"first_contact_id",dest},{"commit",true}},before;
        if(!state(r.country,args,before,false))return false;
        r.method="set_domain_control";r.args=std::move(args);
        return true;
    }
    if(science_leader::DefaultKind(base)!=get(at+0x28))return false;
    for(const auto& slot:roles)if(type==slot.type&&slot.remove==(id==InvalidId)){
        Id holder{};
        if(!target(r.country,slot,dest,holder))return false;
        J args={{"action",slot.name},{"leader_id",slot.remove?holder:id},{slot.key,dest},{"commit",true}},snapshot;
        if(!slot.remove){
            Link link{};
            if(!link.read(r.country,id,type==9))return false;
            if(holder!=InvalidId)args["replace_leader_id"]=holder;
            if(link.type){args["previous_location_type"]=link.type;args["previous_location_id"]=link.location;}
        }
        if(!state(r.country,args,snapshot,false))return false;
        r.method="set_domain_control";r.args=std::move(args);
        return true;
    }
    return false;
}
bool allocate(Ptr& out,Id leader,std::uint8_t type,Id target,Id defaultKind) noexcept{
    using namespace science_leader;
    __try{
        auto cmd=reinterpret_cast<decltype(Native::make)>(base+sdk::cmd::assign_leader_command::kFactoryRva)();
        out=reinterpret_cast<Ptr>(cmd);
        if(!cmd||cmd->vft!=base+layouts[Assign].table||Id(cmd->header[0])!=InvalidId||
           cmd->leader!=InvalidId||cmd->location||cmd->kind!=defaultKind||cmd->target!=InvalidId||cmd->aux||cmd->reset!=1)return false;
        cmd->leader=leader;cmd->location=type;cmd->target=target;
        if(type==8)cmd->kind=firstContactKind;
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool prepare(Id c,const J& p,Ptr& out,const char** failure=nullptr){
    auto reject=[&](const char* reason){if(failure)*failure=reason;return false;};
    const auto* r=role(p.value("action",""));
    J before;
    const auto kind=science_leader::DefaultKind(base);
    if(out||!r||!ready()||!kind)return reject("assignment_profile_unavailable");
    if(!state(c,p,before,false,failure))return failure&&*failure?false:reject("appointment_scope_or_vacancy_changed");
    const auto id=num(p,"leader_id");
    if(!allocate(out,r->remove?InvalidId:id,r->type,num(p,r->key),*kind))return reject("assignment_command_unavailable");
    if(!domestic::valid(out,Assign)){
        // The game's verdict is final. Explain known blockers only after
        // rejection. A council appointment uses separate rules.
        const auto leader=Resolve(base,sdk::db::CLeader,sdk::rt::CLeader_id,id);
        if(leader && r->type!=9 && r->type!=8 && !r->remove){
            std::uint8_t flags{};
            std::int32_t cooldown{};
            Id mask{};
            const auto cls=Pointer(leader+CLeader::class_);
            if(Read(leader+0xB80,flags)&&!(flags&0x80))return reject("leader_field_assignment_disabled");
            if(Read(leader+CLeader::cooldown,cooldown)&&cooldown>0)return reject("leader_assignment_cooldown");
            if(cls && Read(cls+0x1A8,mask) && !(mask&(r->type==1?0x800u:2u)))
                return reject("leader_class_ineligible");
            if(get(actor(c)+CCountry::ruler)==id)return reject("native_assignment_rejected_for_ruler");
        }
        return reject("native_assignment_rejected");
    }
    Record decoded{c,InvalidId,0,out,Assign};
    if(!decode(out,decoded)||decoded.args!=p)return reject("appointment_payload_changed");
    return true;
}
bool result(Record& r,const J& before){
    J after;
    if(!state(r.country,r.args,after,true))return false;
    if(r.args.value("action","")=="assign_first_contact"){
        r.effect.update({{"before",before},{"after",after},{"assignment_confirmed",true},{"completed",true}});
        return true;
    }
    if(before.at("other_post")!=after.at("other_post")||
       (before.contains("replaced_other_post")&&before.at("replaced_other_post")!=after.at("replaced_other_post")))return false;
    r.effect.update({{"before",before},{"after",after},{"assignment_confirmed",true},{"completed",true},
        {"post_vacated",after.at("holder_id").is_null()},{"other_post_preserved",true},
        {"prior_post_cleared",after.contains("previous_holder_id")},{"incumbent_released",after.contains("replaced_leader_id")}});
    return true;
}
}
