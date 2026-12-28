// A CDeclareWarAction uses the same CDiploActionVoteCommand as the
// federation UI. Its electorate comes from the explicit attacker list,
// not federation membership, the defender or the predicted allies.
namespace {
namespace joint=joint_vote;
json OwnWarAnswer(const json& answers,Id c){
    for(auto key:{"invitation_supported_ids","invitation_rejected_ids"}){
        const auto& members=answers.at(key);
        if(std::find(members.begin(),members.end(),c)!=members.end())
            return std::string_view(key)=="invitation_supported_ids";
    }
    return nullptr;
}

struct Invitation {
    joint::Record r;
    json answers;
    bool Open(Address b,Address world,Id issuer,Address owner,Address at,Id c){
        const auto object=Pointer(at+8);
        r.world=world;r.owner=owner;
        if(!object||Pointer(object)!=b+0x25AAD00||issuer==c||
           !dt::Array(object+0x70,war_actions::MaxInvited,r.invited)||
           std::count(r.invited.begin(),r.invited.end(),c)!=1||
           !Read(object+act::id,r.id)||Id(r.id)!=issuer||!Id(r.id>>32)||
           !Read(at+0x10,r.start)||!Read(object+act::timeout,r.deadline)||
           !Read(object+act::recipient,r.target)||!diplomacy::Known(b,c,r.target))return false;
        const auto goal=Pointer(object+0x58);
        if(!goal||Pointer(object+0x50)!=b+0x25922C8)return false;
        r.goal=engine::DefinitionKey(goal);
        r.cb=engine::DefinitionKey(Pointer(goal+0x80));
        return !r.goal.empty()&&!r.cb.empty()&&joint::Observe(b,at,r,0,false,answers);
    }
    json Row(Address b,Id c) const {
        const auto own=OwnWarAnswer(answers,c);
        json visible=json::array();
        for(auto ref:r.invited)if(ref==c||diplomacy::Known(b,c,ref))visible.push_back(ref);
        return {{"war_invitation",true},{"actor_id",Id(r.id)},{"recipient_id",r.target},{"voter_id",c},
                {"proposal_id",std::to_string(r.id)},{"proposal_date_hours_raw",r.start},{"timeout_hours_raw",r.deadline},
                {"war_goal",r.goal},{"casus_belli",r.cb},{"invited_attacker_ids",std::move(visible)},
                {"participant_scope","self_and_communicated_countries"},{"can_vote",own.is_null()},{"recorded_vote",own}};
    }
    bool Match(Address b,Id c,const json& p,bool paired){
        Id issuer{};ballot::Key key{};
        if(!p.is_object()||p.size()!=4||!p.contains("war_invitation")||p.at("war_invitation")!=true||
           !p.contains("proposal_id")||!p.at("proposal_id").is_string()||!p.contains("actor_id")||
           !p.contains("accept")||!p.at("accept").is_boolean()||!VoteProfile(b)||!war_actions::Available(b)||
           !TermInt(p.at("actor_id"),issuer,engine::InvalidId-1)||
           !ballot::Parse(p.at("proposal_id").get_ref<const std::string&>(),issuer,key))return false;
        Pair pair{b,Pointer(b+glob::g_CurrentGameState),c,issuer};pair.paired=paired;
        if(!pair.Safe())return false;
        r.id=key;r.owner=pair.other;
        const auto at=joint::Find(b,r);
        return at&&Open(b,pair.state,issuer,pair.other,at,c)&&r.id==key&&
            OwnWarAnswer(answers,c).is_null()&&pair.Safe();
    }
    // The final vote can remove the ballot before Execute returns. Register
    // for the existing tally callback before sending the command.
    bool Watch() const {
        std::lock_guard lock(joint::guard);
        for(const auto& old:joint::watched)if(old.world==r.world&&old.id==r.id)
            return old.owner==r.owner&&old.start==r.start&&old.deadline==r.deadline&&old.target==r.target&&
                old.goal==r.goal&&old.cb==r.cb&&old.invited==r.invited&&old.result.is_null();
        if(joint::watched.size()>=256)joint::watched.pop_front();
        joint::watched.push_back(r);
        return true;
    }
};
bool InvitationResult(Address b,Id c,const json& p,const json& before,json& effect){
    if(!before.is_object()||!before.contains("war_invitation")||before.at("war_invitation")!=true||
       before.at("proposal_id")!=p.at("proposal_id")||before.at("actor_id")!=p.at("actor_id")||
       before.at("voter_id")!=c||!before.at("recorded_vote").is_null())return false;
    const auto world=Pointer(b+glob::g_CurrentGameState);
    const auto issuer=before.at("actor_id").get<Id>();
    const auto owner=diplomacy::relations::Country(b,issuer);
    if(!world||!owner)return false;
    std::lock_guard lock(joint::guard);
    for(const auto& r:joint::watched){
        if(r.world!=world||r.owner!=owner||Id(r.id)!=issuer||before.at("proposal_id")!=std::to_string(r.id)||
           before.at("recipient_id")!=r.target||before.at("war_goal")!=r.goal||before.at("casus_belli")!=r.cb||
           before.at("proposal_date_hours_raw")!=r.start||before.at("timeout_hours_raw")!=r.deadline)continue;
        json answers=r.result;
        if(answers.is_null()){
            const auto at=joint::Find(b,r);
            if(!at||!joint::Observe(b,at,r,0,false,answers))return false;
        }
        const auto own=OwnWarAnswer(answers,c);
        if(!own.is_boolean()||own!=p.at("accept"))return false;
        effect=before;
        effect.update({{"proposal_exact",true},{"can_vote",false},{"vote_recorded",true},{"recorded_vote",own},
            {"accept",own},{"do_not_retry",true},{"effect_source",answers.at("invitation_source")}});
        return true;
    }
    return false;
}
} // namespace

json WarInvitationPage(Address b,Address state,Id c,Id offset,Id limit,const json& args){
    const auto deny=[](const char* reason){return json{{"available",false},{"reason",reason},{"readback_complete",false}};};
    const bool exact=args.contains("proposal_id");
    ballot::Key filter{};
    if(exact){
        if(offset||!args.at("proposal_id").is_string())return deny("invalid_war_invitation_id");
        const auto& text=args.at("proposal_id").get_ref<const std::string&>();
        if(std::from_chars(text.data(),text.data()+text.size(),filter).ec!=std::errc{}||
           !ballot::Parse(text,Id(filter),filter))return deny("invalid_war_invitation_id");
    }
    const auto voter=diplomacy::relations::Country(b,c);
    diplomacy::relations::List contacts;
    if(!state||Pointer(b+glob::g_CurrentGameState)!=state||!VoteProfile(b)||!war_actions::Available(b)||!contacts.Open(voter))
        return deny("war_invitations_unavailable");
    json rows=json::array();
    Id total{};
    std::set<ballot::Key> found;
    bool complete=true;
    for(Id i=0;i<contacts.count;++i){
        const auto contact=contacts.At(i,c);
        if(!contact.Communicated()||(exact&&contact.target!=Id(filter)))continue;
        const auto owner=diplomacy::relations::Country(b,contact.target);
        ballot::Roster roster;
        if(!owner)continue;
        if(!roster.Open(owner)){complete=false;continue;}
        for(Id j=0;j<roster.count;++j){
            const auto at=roster.At(j),object=Pointer(at+8);
            if(!object||Pointer(object)!=b+0x25AAD00||(exact&&!dt::Is(object+act::id,filter)))continue;
            Invitation invite;
            if(!invite.Open(b,state,contact.target,owner,at,c))continue;
            if(!found.insert(invite.r.id).second)return deny("ambiguous_war_invitation");
            if(total++>=offset&&rows.size()<limit)rows.push_back(invite.Row(b,c));
        }
        if(!roster.Stable())return deny("war_invitations_changed");
    }
    if(!contacts.Stable(voter)||Pointer(b+glob::g_CurrentGameState)!=state||voter!=diplomacy::relations::Country(b,c))
        return deny("war_invitations_changed");
    const auto next=offset+rows.size();
    json page={{"available",true},{"section","war_invitations"},{"rows",std::move(rows)},{"offset",offset},
        {"total_count",total},{"next_offset",next<total?json(next):json(nullptr)},{"readback_complete",complete}};
    if(exact)page["proposal_found"]=total==1?json(true):complete?json(false):json(nullptr);
    return page;
}
