// Federation editor. The loaded list and the two script checks are the
// same for the initial invitation (5B995D/72) and the type ballot
// (16D2911/16D0066). A populated, independently validated native proposal
// is always required in addition to a selectable type.
constexpr Kind FederationKinds[]{{df::InviteKey,df::InviteToken},{df::TypeKey,df::TypeToken}};
bool TypeEligibility(const Pair& p,Address type,bool& shown,bool& valid,void* text=nullptr) noexcept {
    __try {
        shown=reinterpret_cast<bool(*)(Address,Address,Address)>(p.base+0x5B8B60)(type,p.actor,p.other);
        valid=shown&&reinterpret_cast<bool(*)(Address,Address,Address,void*)>(p.base+0x5B8DB0)(
            type,p.actor,p.other,text);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool FederationName(Address b,Address name,const char* text,std::size_t bytes) noexcept {
    namespace n=sdk::ent::CPersistentName;
    if(!df::EmptyName(name)||!bytes||bytes>128)return false;
    __try {
        reinterpret_cast<void(*)(Address,const char*,std::size_t)>(b+sdk::fn::CString_Assign)(
            name+n::key-0x10,text,bytes);
        *reinterpret_cast<std::uint8_t*>(name+n::literal)=1;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct FederationEditor {
    df::Membership member;
    dt::Registry db;
    Address definition{},current{};
    Id membership=engine::InvalidId;
    Kind kind{};
    bool ballot{},invite{},permitted{};
    bool Open(Pair& p,std::string_view key) {
        if(!df::Table(key)||!df::TypeProfile(p.base,key)||!Available(p.base)||
           !p.Safe()||p.country==p.target||!Read(p.actor+df::country::federation,membership)||
           !db.Open(p.base,glob::TGameDatabase_CFederationTypeDatabase_pInstance))return false;
        ballot=key==df::TypeKey;
        kind=FederationKinds[ballot?1:0];
        p.federationVote=ballot;
        definition=Find(p.base,kind);
        Id flags{};
        if(!definition||!Read(definition+0x660,flags)||(flags&0x200000)||(!ballot&&!(flags&1)))return false;
        if(membership==engine::InvalidId)return !ballot;
        if(!member.Open(p.base,p.actor,p.country)||member.id!=membership)return false;
        current=Pointer(member.progression+df::prog::federation_type);
        Id index{};
        if(!current||!Read(current+8,index)||db.At(index)!=current)return false;
        if(ballot)return member.TypeTarget()==p.target&&member.VotePermission(p.state,permitted);
        invite=true;
        return true;
    }
    bool Stable(const Pair& p)const {
        return p.Safe()&&db.Stable()&&dt::Is(p.actor+df::country::federation,membership)&&
            (membership==engine::InvalidId||(member.Stable()&&Pointer(member.progression+df::prog::federation_type)==current&&
             (!ballot||member.TypeTarget()==p.target)));
    }
    json Base(const Pair& p,bool submit)const {
        json row={{"action",kind.key},{"country_id",p.country},{"target_country_id",p.target},
            {"federation_id",membership==engine::InvalidId?json(nullptr):json(membership)},
            {"federation_operation",ballot?"change_type":invite?"invite_member":"establish"},
            {"name_required",!invite},{"name_max_utf8_bytes",128},{"submission_supported",true},
            {"sp_submission_supported",true},{"mp_submission_supported",true},{"engine_supported",true},
            {"currently_available",false},{"native_valid",nullptr},{"quote_only",!submit},
            {"submitted",false},{"completion_confirmed",false},{"federation_change_confirmed",nullptr},
            {"cost",nullptr},{"cost_complete",false},{"cost_scope","native_proposal_upfront_only"},
            {"proposal_result_scope",ballot?"federation_vote_initiation":"invitation_and_recipient_response"}};
        if(current)row["current_type_key"]=engine::DefinitionKey(current);
        if(ballot)row.update({{"leader_country_id",member.leader},{"vote_permitted_by_agreement",permitted}});
        return row;
    }
    bool Select(const Pair& p,Address type,json& data)const {
        Id index{};
        if(!type||!Read(type+8,index)||db.At(index)!=type||!Stable(p))return false;
        auto key=db.Name(index);
        if(!df::TypeName(key))return false;
        data["type_key"]=key;
        data["active"]=current==type;
        if(invite)return current==type;
        bool shown{},allowed{};
        if(!TypeEligibility(p,type,shown,allowed)||!Stable(p))return false;
        data.update({{"type_visible",shown},{"type_allowed",allowed},{"type_selectable",allowed&&
            (!ballot||(permitted&&p.country==member.leader&&type!=current))}});
        if(!shown)data["reason"]="federation_type_not_offered";
        else if(!allowed) {
            data["reason"]="federation_type_rejected";
            if(engine::semantic_detail::Profile(p.base)){
                choice_message::Buffer why(p.base);
                if(TypeEligibility(p,type,shown,allowed,&why.data)&&shown&&!allowed&&Stable(p)) {
                    auto reason=why.text();
                    if(!reason.empty())data["native_explanation"]=std::move(reason);
                }
            }
        } else if(ballot&&current==type)data["reason"]="federation_type_already_in_force";
        else if(ballot&&p.country!=member.leader)data["reason"]="federation_presidency_required";
        else if(ballot&&!permitted)data["reason"]="subject_agreement_forbids_vote";
        return true;
    }
    Result Probe(const Pair& p,const json& terms,bool submit,json& data,Address* detach=nullptr)const {
        data=Base(p,submit);
        const auto fail=[&](const char* why,Result status=Result::Rejected){data["reason"]=why;return status;};
        if(invite?(!terms.is_object()||!terms.empty()):!df::Fields(terms))
            return fail(invite?"existing_federation_invitation_has_no_custom_terms":"federation_type_and_literal_name_required");
        Id i{};
        const auto type=invite?current:db.Resolve(terms.at("type_key").get_ref<const std::string&>(),i);
        if(!Select(p,type,data))return fail("federation_type_unavailable");
        data["federation"]=terms;
        if(!invite&&!data.at("type_selectable").get<bool>()) {
            data["native_valid"]=false;return Result::Rejected;
        }
        Proposal candidate{Functions(p.base)};
        if(!candidate.Prepare(p,definition)||!candidate.Matches(p,definition)||
           Pointer(candidate.action)!=p.base+df::Table(kind.key)||
           !FillPrivate(candidate.action+df::TypeOffset(kind.key),type))
            return fail("federation_proposal_factory_unavailable",Result::Unavailable);
        if(!invite) {
            const auto& text=terms.at("name").get_ref<const std::string&>();
            if(!FederationName(p.base,candidate.action+0x58,text.data(),text.size()))
                return fail("federation_literal_name_unavailable",Result::Unavailable);
        }
        const auto bound=[&](){
            json actual;
            return Stable(p)&&candidate.Matches(p,definition)&&Pointer(candidate.action+df::TypeOffset(kind.key))==type&&
                df::Offer(p.base,candidate.action,p.country,p.target,kind.key,actual)&&actual==terms;
        };
        bool possible{},valid{};
        if(!bound()||!candidate.Check(possible,valid)||!bound())
            return fail("federation_validation_unavailable",Result::Unavailable);
        data["empire_applicable"]=possible;
        data["native_valid"]=valid;
        if(!valid&&possible&&engine::semantic_detail::Profile(p.base)) {
            choice_message::Buffer text(p.base);
            if(candidate.Explain(&text.data)&&bound()) {
                auto why=text.text();
                if(!why.empty())data["native_explanation"]=std::move(why);
            }
        }
        if(possible) {
            data["cost"]=Price(p.base,candidate);
            data["cost_complete"]=data["cost"].is_object();
        }
        if(!valid)return fail(possible?"federation_proposal_rejected":"federation_proposal_not_offered");
        if(!submit&&kind.key==df::InviteKey)Acceptance(p,candidate,definition,data);
        if(!bound()||!data["cost_complete"].get<bool>())return fail("federation_quote_incomplete",Result::Unavailable);
        data["currently_available"]=true;
        if(!submit)return Result::Unavailable;
        bool visible{},allowed{},permission{};
        if((!invite&&(!TypeEligibility(p,type,visible,allowed)||!visible||!allowed))||
           (ballot&&(!member.VotePermission(p.state,permission)||!permission))||
           !ControlledProposal(p.base,reinterpret_cast<Address>(candidate.command),p.country)||
           Find(p.base,kind)!=definition||!bound()) {
            data["currently_available"]=false;return fail("federation_proposal_or_membership_changed");
        }
        if(p.paired) {
            if(!detach||*detach)return fail("paired_command_transport_required");
            *detach=reinterpret_cast<Address>(candidate.command);candidate.command=nullptr;
            return Result::Submitted;
        }
        if(!ballot)return candidate.Run();
        const json request={{"action",kind.key},{"target_country_id",p.target},{"federation",terms}};
        json before,effect=json::object();
        if(!CaptureVote(p.base,p.country,request,before)||!bound())return fail("federation_registration_unavailable",Result::Unavailable);
        const auto result=candidate.Run();
        if(result==Result::Submitted&&VoteResult(p.base,p.country,request,before,effect))data.update(effect);
        else data.update({{"federation_vote_state","outcome_unknown"},{"do_not_retry",true}});
        return result;
    }
};
bool DecodeFederation(Address b,Address object,Id c,Id target,const Kind& kind,json& args) {
    json terms;
    if(!df::Offer(b,object,c,target,kind.key,terms)||Pointer(object+0x40)!=Find(b,kind))return false;
    const auto empire=diplomacy::relations::Country(b,c);
    Id fed{};
    if(!empire||!Read(empire+df::country::federation,fed))return false;
    if(fed==engine::InvalidId) {
        if(kind.key!=df::InviteKey||!df::Fields(terms))return false;
    } else {
        df::Membership member;
        if(!member.Open(b,empire,c)||member.id!=fed)return false;
        if(kind.key==df::TypeKey) {
            if(member.leader!=c||member.TypeTarget()!=target||!df::Fields(terms))return false;
        } else if(!terms.empty()||Pointer(member.progression+df::prog::federation_type)!=Pointer(object+0xB0))return false;
    }
    args={{"target_country_id",target},{"action",kind.key},{"federation",std::move(terms)}};
    return true;
}
Result FederationDraft(Pair& p,const json& args,bool submit,json& data,Address* detach=nullptr) {
    data={{"target_country_id",p.target},{"native_valid",nullptr},{"submission_supported",false},
        {"currently_available",false},{"submitted",false},{"quote_only",!submit}};
    if(!args.is_object()||args.size()!=3||!args.contains("target_country_id")||args.at("target_country_id")!=p.target||
       !args.contains("action")||!args.at("action").is_string()||!args.contains("federation")) {
        data["reason"]="federation_draft_fields";return Result::Rejected;
    }
    const auto& key=args.at("action").get_ref<const std::string&>();
    data["action"]=key;
    FederationEditor editor;
    if(!editor.Open(p,key)) {
        data["reason"]="federation_profile_or_member_pair_unavailable";
        if(editor.member.object&&editor.member.Stable()) {
            const auto target=editor.member.TypeTarget();
            if(target!=engine::InvalidId)data["type_vote_target_country_id"]=target;
        }
        return Result::Unavailable;
    }
    return editor.Probe(p,args.at("federation"),submit,data,detach);
}
bool FederationMenu(Pair p,std::string_view key,json& row) {
    FederationEditor editor;
    if(!editor.Open(p,key))return true;
    if(editor.invite) {
        editor.Probe(p,json::object(),false,row);
        if(row.contains("empire_applicable")&&row.at("empire_applicable")==false)row=nullptr;
        return true;
    }
    row=editor.Base(p,false);
    row.update({{"type_page_available",true},{"requires_federation_draft",true},{"currently_available",nullptr},
        {"reason","select_type_and_name"}});
    return editor.Stable(p);
}
