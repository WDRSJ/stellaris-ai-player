// Included beside the ordinary diplomatic proposal factory. 16CA68C uses
// the president as recipient even if the president itself is proposing.
namespace df=diplomatic_federation;
constexpr Kind Law{df::LawKey,df::LawToken};
struct LawEditor {
    df::Membership member;
    df::Laws laws;
    Address type{};
    bool permitted{};
    bool Open(const Pair& p) {
        if(!p.federationVote||!Available(p.base)||!p.Safe()||!member.Open(p.base,p.actor,p.country)||
           member.leader!=p.target||member.president!=p.other||!laws.Open(member)||
           !member.VotePermission(p.state,permitted))return false;
        type=Find(p.base,Law);
        Id flags{};
        return type&&Read(type+0x660,flags)&&!(flags&0x200000);
    }
    Result ProbeLaw(const Pair& p,Address law,bool submit,json& data,Address* detach=nullptr) const {
        data={{"country_id",p.country},{"federation_id",member.id},{"leader_country_id",member.leader},
            {"target_country_id",p.target},{"action",Law.key},{"vote_permitted_by_agreement",permitted},
            {"currently_available",false},{"native_valid",nullptr},{"quote_only",!submit},{"submitted",false},
            {"proposal_result_scope","federation_vote_initiation"},{"law_change_confirmed",nullptr},
            {"completion_confirmed",false},{"submission_supported",false},
            {"cost",nullptr},{"cost_complete",false},{"cost_scope","native_proposal_upfront_only"}};
        const auto fail=[&](const char* reason,Result result=Result::Rejected){data["reason"]=reason;return result;};
        if(!law||!laws.Option(law,data))return fail("federation_law_definition_unavailable");
        Proposal candidate{Functions(p.base)};
        if(!member.Stable()||!candidate.Prepare(p,type)||!candidate.Matches(p,type)||
           Pointer(candidate.action)!=p.base+df::LawTable||
           !FillPrivate(candidate.action+sdk::ent::CVoteForFederationLawAction::law,law))
            return fail("federation_law_factory_unavailable",Result::Unavailable);
        const auto bound=[&](){
            return member.Stable()&&candidate.Matches(p,type)&&Pointer(candidate.action+0x50)==law&&
                laws.definitions.Stable()&&laws.categories.Stable();
        };
        data.update({{"submission_supported",true},{"sp_submission_supported",true},{"mp_submission_supported",true}});
        bool possible{},valid{};
        if(!candidate.Check(possible,valid)||!bound())return fail("law_validation_unavailable",Result::Unavailable);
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
        if(data.at("active")==true)return fail("law_already_in_force");
        if(!permitted)return fail("subject_agreement_forbids_vote");
        if(!possible)return fail("federation_law_not_offered");
        if(!valid)return fail("native_law_validation_rejected");
        if(!data["cost"].is_object()||!bound())return fail("federation_law_quote_unavailable",Result::Unavailable);
        data["currently_available"]=true;
        if(!submit)return Result::Unavailable;
        bool stillPermitted{};
        df::Laws refreshed;
        if(!member.VotePermission(p.state,stillPermitted)||!stillPermitted||!refreshed.Open(member)||
           refreshed.current!=laws.current||!ControlledProposal(p.base,reinterpret_cast<Address>(candidate.command),p.country)||
           Find(p.base,Law)!=type||!bound()) {
            data["currently_available"]=false;
            return fail("federation_law_or_membership_changed");
        }
        if(p.paired) {
            if(!detach||*detach)return fail("paired_command_transport_required");
            *detach=reinterpret_cast<Address>(candidate.command);
            candidate.command=nullptr;
            return Result::Submitted;
        }
        const json request={{"target_country_id",p.target},{"action",Law.key},{"law_key",data.at("law_key")}};
        json before,effect=json::object();
        if(!CaptureVote(p.base,p.country,request,before)||!bound())return fail("federation_registration_unavailable",Result::Unavailable);
        const auto result=candidate.Run();
        if(result==Result::Submitted&&VoteResult(p.base,p.country,request,before,effect))data.update(effect);
        else {
            data["federation_vote_state"]="outcome_unknown";
            data["do_not_retry"]=true;
        }
        return result;
    }
};
Result LawDraft(Pair& p,const json& args,bool submit,json& data,Address* detach=nullptr) {
    p.federationVote=true;
    data={{"action",Law.key},{"target_country_id",p.target},{"native_valid",nullptr},{"submission_supported",false},
        {"quote_only",!submit},{"currently_available",false},{"submitted",false}};
    if(!args.is_object()||args.size()!=3||!args.contains("target_country_id")||args.at("target_country_id")!=p.target||
       !args.contains("action")||args.at("action")!=std::string(Law.key)||!args.contains("law_key")||!args.at("law_key").is_string()||
       !dt::Key(args.at("law_key").get_ref<const std::string&>())) {
        data["reason"]="federation_law_fields";return Result::Rejected;
    }
    LawEditor editor;
    if(!editor.Open(p)) {
        data["reason"]="federation_law_profile_or_president_unavailable";
        return Result::Unavailable;
    }
    Id i{};
    const auto law=editor.laws.definitions.Resolve(args.at("law_key").get_ref<const std::string&>(),i);
    return editor.ProbeLaw(p,law,submit,data,detach);
}
