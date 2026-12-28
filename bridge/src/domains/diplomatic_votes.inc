// Federation ballots are not offers, ordinary diplomatic response commands
// and the Community's CCastVoteCommand cannot cast this kind of vote.
namespace {
namespace ballot=diplomatic_ballot;
namespace voteCommand=sdk::cmd::diplo_action_vote_command;
struct VoteFrame {
    df::Membership member;
    Address world{},base{},actor{};
    Id country{};
    bool permitted{},paired{};
    bool Open(Address b,Id c) {
        base=b;country=c;actor=diplomacy::relations::Country(b,c);
        world=Pointer(b+glob::g_CurrentGameState);
        if(!VoteProfile(b)||!member.Open(b,actor,c))return false;
        const auto idler=Pointer(b+glob::g_CurrentInGameIdler);
        std::uint8_t mp{};
        if(!idler||!Read(idler+rt::CGameIdler_is_multiplayer,mp)||mp>1)return false;
        paired=mp!=0;
        return Stable()&&member.VotePermission(world,permitted);
    }
    bool Stable() const noexcept {
        Pair pair{base,world,country,member.leader};
        pair.federationVote=true;pair.paired=paired;
        return member.Stable()&&pair.actor==actor&&pair.other==member.president&&pair.Safe();
    }
    bool Match(const json& p,ballot::Ballot& row) const {
        if(!p.is_object()||p.size()!=4||!p.contains("federation_vote")||p.at("federation_vote")!=true||
           !p.contains("proposal_id")||!p.at("proposal_id").is_string()||!p.contains("actor_id")||
           !p.contains("accept")||!p.at("accept").is_boolean())return false;
        Id issuer{};ballot::Key key{};
        return TermInt(p.at("actor_id"),issuer,engine::InvalidId-1)&&
            ballot::Parse(p.at("proposal_id").get_ref<const std::string&>(),issuer,key)&&
            ballot::Exact(member,key,row)&&row.choice==2&&permitted&&row.Fits(paired)&&Stable();
    }
};
struct VoteOrder {
    Address base{},command{};
    explicit VoteOrder(Address b):base(b){}
    ~VoteOrder(){Destroy();}
    void Destroy() noexcept {
        __try {
            if(command&&Pointer(command)==base+voteCommand::kVtableRva)
                reinterpret_cast<Address(*)(Address,unsigned)>(base+0x1CAF90)(command,1);
        } __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Prepare(ballot::Key key,Id voter,bool answer) noexcept {
        __try {
            command=reinterpret_cast<Address(*)()>(base+voteCommand::kFactoryRva)();
            if(!command||Pointer(command)!=base+voteCommand::kVtableRva||
               !dt::Is(command+voteCommand::id,ballot::Key{})||
               !dt::Is(command+voteCommand::voter,engine::InvalidId)||
               !dt::Is(command+voteCommand::vote,std::uint8_t{}))return false;
            return FillPrivate(command+voteCommand::id,key)&&FillPrivate(command+voteCommand::voter,voter)&&
                FillPrivate(command+voteCommand::vote,std::uint8_t(answer))&&
                reinterpret_cast<bool(*)(Address,Address)>(base+0xB000D0)(command,0);
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Run() noexcept {
        __try {reinterpret_cast<void(*)(Address)>(base+0xAFFE80)(command);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
} // namespace

bool VoteProfile(Address b) noexcept {
    const auto vt=b+voteCommand::kVtableRva;
    return df::Profile(b)&&Pointer(vt)==b+0x1CAF90&&Pointer(vt+0x40)==b+0xB000D0&&
        Pointer(vt+0x48)==b+0xAFFE80&&Pointer(b+voteCommand::kFactoryRva)==0x000030B928EC8348ULL&&
        Pointer(b+0xB000D0)==0xC0950F0020798348ULL&&m56::effects::entry(b,0xAFFE80,0x6C894810245C8948ULL)&&
        Pointer(b+0xAFFED2)==0x4800001DF8B78D4CULL&&Pointer(b+0xAFFF24)==0xC03345FFF54B67E8ULL&&
        Pointer(b+0xA54BAA)==0x10C083480C708944ULL&&Pointer(b+0x3523A5)==0x000000020C0744C7ULL&&
        Pointer(b+0x7D1190)==0x012847C7014847C6ULL&&Pointer(b+0x7D1161)==0x8E8B0000016886FFULL&&
        Pointer(b+0x7D1227)==0x40244C8D4801B041ULL&&Pointer(b+0x12B7188)==0x8B48D233012C43C6ULL;
}

#include "diplomatic_war_invitations.inc"

json VotePage(Address b,Address state,Id c,Id offset,Id limit,const json& args) {
    VoteFrame f;
    std::vector<Id> members;
    const auto deny=[](const char* reason){return json{{"available",false},{"reason",reason},{"readback_complete",false}};};
    const bool exact=args.contains("proposal_id");
    ballot::Key filter{};
    if(exact){
        if(offset||!args.at("proposal_id").is_string())return deny("invalid_federation_proposal_id");
        const auto& text=args.at("proposal_id").get_ref<const std::string&>();
        const auto end=text.data()+text.size();
        const auto result=std::from_chars(text.data(),end,filter);
        if(result.ec!=std::errc{}||result.ptr!=end||!ballot::Parse(text,Id(filter),filter))
            return deny("invalid_federation_proposal_id");
    }else if(args.contains("terms_offset"))return deny("federation_terms_require_proposal_id");
    if(!f.Open(b,c)||state!=f.world||!dt::Array(f.member.object+df::fed::members,4096,members))
        return deny("federation_electorate_unavailable");
    json rows=json::array(),history=json::array();
    Id total{},visited{};
    bool complete=true;
    std::set<ballot::Key> found;
    for(Id issuer:members) {
        if(exact&&issuer!=Id(filter))continue;
        const auto actor=diplomacy::relations::Country(b,issuer);
        ballot::Roster roster;
        if(!actor||!dt::Is(actor+df::country::federation,f.member.id)||!roster.Open(actor)) {
            complete=false;continue;
        }
        if(visited+roster.count>65536){complete=false;break;}
        visited+=roster.count;
        for(Id i=0;i<roster.count;++i) {
            const auto object=Pointer(roster.At(i)+8);
            if(!object){complete=false;continue;}
            if(!ballot::BallotTable(b,object))continue;
            if(exact&&!dt::Is(object+ballot::action::id,filter))continue;
            ballot::Ballot vote;
            if(!vote.Open(f.member,issuer,roster.At(i))||!found.insert(vote.key).second) {
                complete=false;continue;
            }
            if(total++<offset||rows.size()>=limit)continue;
            ballot::Watch(f.world,f.member,vote);
            auto row=vote.Row(f.member,f.permitted);
            const bool fits=vote.Fits(f.paired);
            row["can_vote"]=row["can_vote"]==true&&VoteProfile(b)&&fits;
            if(!fits)row["reason"]="paired_ballot_terms_too_large";
            if(!m56::diplomatic_pages::inspect(row,exact?args:json::object(),exact))
                return deny("invalid_federation_terms_page");
            rows.push_back(std::move(row));
        }
        if(!roster.Stable())return deny("federation_proposals_changed");
    }
    if(!f.Stable())return deny("federation_membership_changed");
    if(!offset&&!exact) {
        std::lock_guard lock(ballot::gate);
        for(auto i=ballot::tracked.rbegin();i!=ballot::tracked.rend()&&history.size()<16;++i) {
            if(i->world!=state||i->member!=c||i->federation!=f.member.id||!i->result)continue;
            json row={{"actor_id",Id(i->key)},{"voter_id",c}};
            ballot::Describe(*i,row);
            if(!m56::diplomatic_pages::inspect(row,json::object(),false)){complete=false;continue;}
            history.push_back(std::move(row));
        }
    }
    const auto next=offset+rows.size();
    auto page=json{{"available",true},{"section","federation_votes"},{"scope","member_laws_types_invitations_membership_and_trade"},
        {"federation_id",f.member.id},{"vote_permitted_by_agreement",f.permitted},
        {"rows",std::move(rows)},{"offset",offset},{"total_count",total},
        {"next_offset",next<total?json(next):json(nullptr)},{"readback_complete",complete}};
    if(exact)page["proposal_found"]=total==1?json(true):complete?json(false):json(nullptr);
    else page["recent_observed_results"]=std::move(history);
    return page;
}

bool CaptureVote(Address b,Id c,const json& p,json& before) {
    if(p.contains("war_invitation")){
        const auto idler=Pointer(b+glob::g_CurrentInGameIdler);
        std::uint8_t mp{};
        Invitation invite;
        if(!idler||!Read(idler+rt::CGameIdler_is_multiplayer,mp)||mp>1||
           !invite.Match(b,c,p,mp!=0)||!invite.Watch())return false;
        before=invite.Row(b,c);
        return true;
    }
    VoteFrame f;
    if(!f.Open(b,c))return false;
    if(p.contains("federation_vote")) {
        ballot::Ballot vote;
        if(!f.Match(p,vote))return false;
        ballot::Watch(f.world,f.member,vote);
        before=vote.Row(f.member,true);
        return true;
    }
    Id serial{};df::Laws laws;
    if(p.is_object()&&p.size()==3&&p.value("action","")==df::TypeKey&&p.contains("federation")) {
        const auto target=f.member.TypeTarget();
        const auto& terms=p.at("federation");
        dt::Registry types;
        Id index{};
        if(!df::Fields(terms)||target==engine::InvalidId||!p.contains("target_country_id")||
           p.at("target_country_id")!=target||c!=f.member.leader||!f.permitted||
           !Read(f.world+0x168,serial)||serial==engine::InvalidId||
           !types.Open(b,glob::TGameDatabase_CFederationTypeDatabase_pInstance))return false;
        const auto type=types.Resolve(terms.at("type_key").get_ref<const std::string&>(),index);
        const auto prior=Pointer(f.member.progression+df::prog::federation_type);
        if(!type||!prior||prior==type||!f.Stable())return false;
        before={{"federation_id",f.member.id},{"actor_id",c},{"previous_serial",serial},{"recipient_id",target},
            {"action_key",df::TypeKey},{"federation",terms},{"previous_type_key",engine::DefinitionKey(prior)}};
        return true;
    }
    if(!p.is_object()||p.size()!=3||p.value("action","")!=Law.key||!p.contains("law_key")||!p.at("law_key").is_string()||
       !p.contains("target_country_id")||p.at("target_country_id")!=f.member.leader||!f.permitted||
       !Read(f.world+0x168,serial)||serial==engine::InvalidId||!laws.Open(f.member))return false;
    Id i{};
    const auto law=laws.definitions.Resolve(p.at("law_key").get_ref<const std::string&>(),i);
    before={{"federation_id",f.member.id},{"actor_id",c},{"previous_serial",serial},{"recipient_id",f.member.leader}};
    return law&&laws.Option(law,before)&&before.at("active")==false;
}
bool VoteResult(Address b,Id c,const json& p,const json& before,json& effect) {
    if(p.contains("war_invitation"))return InvitationResult(b,c,p,before,effect);
    VoteFrame f;
    if(!before.is_object()||!f.Open(b,c)||before.value("federation_id",engine::InvalidId)!=f.member.id||
       !before.contains("recipient_id")||!before.contains("actor_id"))return false;
    const bool cast=p.contains("federation_vote");
    ballot::Key key{};
    if(cast) {
        if(!before.contains("proposal_id")||before.at("proposal_id")!=p.at("proposal_id")||
           !ballot::Parse(before.at("proposal_id").get_ref<const std::string&>(),before.at("actor_id").get<Id>(),key))return false;
    } else {
        Id serial{};
        const auto expected=before.value("previous_serial",engine::InvalidId);
        if(expected==engine::InvalidId||!Read(f.world+0x168,serial)||serial!=expected+1)return false;
        key=(ballot::Key(serial)<<32)|c;
    }
    ballot::Ballot vote;
    const bool live=ballot::Exact(f.member,key,vote);
    if(live) {
        if(vote.target!=before.at("recipient_id")||vote.proposer!=before.at("actor_id")||
           (cast&&(before.at("proposal_date_hours_raw")!=vote.start||
           before.at("timeout_hours_raw")!=vote.deadline)))return false;
        ballot::Watch(f.world,f.member,vote);
        effect=vote.Row(f.member,f.permitted);
    } else if(!cast)return false;
    ballot::Record observation;
    if(!ballot::Get(f.world,c,key,observation)||observation.federation!=f.member.id||!observation.ExactTerms(before)||
       (live&&!observation.Binds(f.member,vote))||
       (!live&&!observation.result)||!f.Stable())return false;
    if(cast) {
        const auto answer=p.at("accept").get<bool>();
        if(observation.answer!=(answer?0u:1u)||before.at("proposal_date_hours_raw")!=observation.start||
           before.at("timeout_hours_raw")!=observation.timeout)return false;
        effect["vote_recorded"]=true;effect["accept"]=answer;
    }
    ballot::Describe(observation,effect);
    effect.update({{"actor_id",Id(key)},{"recipient_id",observation.recipient},{"voter_id",c},
        {"action_key",observation.actionKey},{"proposal_exact",true},{"federation_vote",true},
        {"effect_source",live?"exact_federation_electorate":"same_ballot_native_tally"},
        {"do_not_retry",true}});
    return true;
}
bool FollowVote(Address b,Id c,const json& receipt,json& effect) {
    if(!receipt.is_object()||!receipt.contains("proposal_id")||!receipt.at("proposal_id").is_string()||
       !receipt.contains("actor_id")||!receipt.contains("recipient_id")||!receipt.contains("federation_id")||
       !receipt.contains("proposal_date_hours_raw")||!receipt.contains("timeout_hours_raw")||
       !receipt.contains("recorded_vote")||!receipt.contains("voter_id")||receipt.at("voter_id")!=c)return false;
    VoteFrame f;Id actor{};ballot::Key key{};
    if(!TermInt(receipt.at("actor_id"),actor,engine::InvalidId-1)||
       !ballot::Parse(receipt.at("proposal_id").get_ref<const std::string&>(),actor,key)||
       !f.Open(b,c)||receipt.at("federation_id")!=f.member.id)return false;
    ballot::Record record;
    if(!ballot::Get(f.world,c,key,record)||!record.ExactTerms(receipt)||record.federation!=f.member.id||
       receipt.at("proposal_date_hours_raw")!=record.start||receipt.at("timeout_hours_raw")!=record.timeout)return false;
    if(!record.result) {
        ballot::Ballot still;
        if(!ballot::Exact(f.member,key,still)||!record.Binds(f.member,still))return false;
        record.answer=still.choice;
    }
    if(!f.Stable())return false;
    json status=json::object();
    ballot::Describe(record,status);
    status["actor_id"]=actor;
    status["voter_id"]=c;
    status["federation_vote"]=true;
    status["latest_member_vote"]=status.at("recorded_vote");
    status["recorded_vote"]=receipt.at("recorded_vote");
    status["proposal_id"]=receipt.at("proposal_id");
    status["vote_observation_source"]=record.result?"same_ballot_native_tally":"same_pending_electorate";
    if(!effect.is_object())effect=json::object();
    effect.update(status);
    return true;
}
bool DecodeVote(Address b,Address command,Id country,json& p) {
    ballot::Key key{};std::uint8_t choice{};
    if(!VoteProfile(b)||Pointer(command)!=b+voteCommand::kVtableRva||
       !Read(command+voteCommand::id,key)||!Id(key>>32)||Id(key)==engine::InvalidId||
       !dt::Is(command+voteCommand::voter,country)||!Read(command+voteCommand::vote,choice)||choice>1)return false;
    joint::Record record;
    record.id=key;record.owner=diplomacy::relations::Country(b,Id(key));
    const auto at=joint::Find(b,record);
    if(!at)return false;
    const bool invitation=Pointer(Pointer(at+8))==b+0x25AAD00;
    p={{invitation?"war_invitation":"federation_vote",true},{"actor_id",Id(key)},{"proposal_id",std::to_string(key)},{"accept",choice!=0}};
    return true;
}
bool PrepareVote(Address b,Id c,const json& p,Address& command) {
    if(p.contains("war_invitation")){
        Invitation invite,check;
        VoteOrder order(b);
        if(command||!invite.Match(b,c,p,true)||!order.Prepare(invite.r.id,c,p.at("accept").get<bool>())||
           !check.Match(b,c,p,true)||check.r.world!=invite.r.world||check.r.owner!=invite.r.owner)return false;
        command=order.command;order.command=0;
        return true;
    }
    VoteFrame f;
    ballot::Ballot vote;
    if(command||!f.Open(b,c)||!f.paired||!f.Match(p,vote))return false;
    VoteOrder order(b);ballot::Ballot check;
    if(!order.Prepare(vote.key,c,p.at("accept").get<bool>())||!f.Match(p,check)||check.object!=vote.object)return false;
    command=order.command;order.command=0;
    return true;
}
std::string Vote(Address b,Id c,const json& p,json& data) {
    VoteFrame f;ballot::Ballot row;
    const bool war=p.contains("war_invitation");
    ballot::Key key{};
    if(war){
        Invitation invite;
        if(!invite.Match(b,c,p,false))return "invalid_target";
        key=invite.r.id;
    }else{
        if(!f.Open(b,c)||f.paired)return "unavailable_action";
        if(!f.Match(p,row))return "invalid_target";
        key=row.key;
    }
    VoteOrder order(b);json before,effect=json::object();
    if(!order.Prepare(key,c,p.at("accept").get<bool>())||!CaptureVote(b,c,p,before)||(!war&&!f.Stable()))
        return "unavailable_action";
    data=before;
    data.update({{"submitted",nullptr},{"vote_recorded",nullptr},{"do_not_retry",true}});
    if(!order.Run())return "outcome_unknown";
    data["submitted"]=true;
    if(!VoteResult(b,c,p,before,effect)) {
        if(!war)data["federation_vote_state"]="outcome_unknown";
        data["can_vote"]=nullptr;
        return "outcome_unknown";
    }
    data.update(effect);
    data["can_vote"]=false;
    return "ok";
}
