// 4.6.2 constructs the cancellation from the running deal, never from
// two free-form counterparties. Only the native proposal mutates the deal.
constexpr Kind CancelTrade{dt::CancelKey,dt::CancelToken};
json CancellationMenu(const Pair& p) {
    Address data{};
    Id count{};
    if(!p.Safe()||!dt::CancelProfile(p.base)||!Find(p.base,CancelTrade)||
       !Read(p.actor+0x2BF8,data)||!Read(p.actor+0x2C04,count)||!count||!data||count>65536)return nullptr;
    Id selected=engine::InvalidId;
    for(Id i=0;i<count;++i) {
        Id id{};
        if(!Read(data+i*16+8,id))return nullptr;
        const auto deal=engine::Resolve(p.base,sdk::db::CTradeDeal,rt::CTradeDeal_id,id);
        if(dt::Giving(deal,p.country,p.target)&&dt::Deal(p.base,p.country,p.target,id)==deal) {
            selected=id;break;
        }
    }
    if(selected==engine::InvalidId||!dt::Is(p.actor+0x2BF8,data)||!dt::Is(p.actor+0x2C04,count)||!p.Safe())
        return nullptr;
    return {{"action",dt::CancelKey},{"target_country_id",p.target},{"empire_applicable",true},
        {"engine_supported",true},{"submission_supported",true},{"currently_available",nullptr},{"native_valid",nullptr},
        {"availability_state","requires_deal_id"},{"selection_view","trade_deals"},{"requires_deal_id",true},
        {"quote_example",{{"action",dt::CancelKey},{"target_country_id",p.target},{"deal_id",selected}}}};
}
Result CancelDraft(const Pair& p,const json& args,bool submit,json& data,Address* detach=nullptr) {
    const auto fail=[&](const char* why,Result r=Result::Rejected){data["reason"]=why;return r;};
    data={{"country_id",p.country},{"target_country_id",p.target},{"action",dt::CancelKey},{"quote_only",!submit},
        {"native_valid",nullptr},{"currently_available",false},{"submission_supported",false},{"submitted",false},
        {"cost",nullptr},{"cost_complete",false},{"cost_scope","native_proposal_upfront_only"},
        {"proposal_accepted",nullptr},{"completion_confirmed",false},{"deal_cancelled",nullptr}};
    if(!Available(p.base)||!dt::CancelProfile(p.base)||!p.Safe())
        return fail("cancellation_profile_or_pair_unavailable",Result::Unavailable);
    if(!args.is_object()||args.size()!=3||!args.contains("action")||args.at("action")!=std::string(dt::CancelKey)||
       !args.contains("target_country_id")||args.at("target_country_id")!=p.target||
       !args.contains("deal_id")||!args.at("deal_id").is_number_integer()||
       args.at("deal_id").get<std::uint64_t>()>=engine::InvalidId)return fail("cancellation_fields");
    const auto ref=args.at("deal_id").get<Id>();
    data["deal_id"]=ref;
    const auto at=dt::Deal(p.base,p.country,p.target,ref);
    Id date{},years{},flags{};
    if(!at||!Read(at+dt::deal::date,date)||!Read(at+dt::deal::length,years))return fail("active_bilateral_deal_required");
    const auto type=Find(p.base,CancelTrade);
    Proposal proposal{Functions(p.base)};
    if(!type||!Read(type+0x660,flags)||(flags&0x200000)||!(flags&0x100)||!proposal.Prepare(p,type,ref))
        return fail("cancellation_factory_unavailable",Result::Unavailable);
    const auto bound=[&]() {
        return proposal.Matches(p,type)&&dt::Cancellation(p.base,proposal.action,p.country,p.target,ref)&&
            dt::Deal(p.base,p.country,p.target,ref)==at&&dt::Is(at+dt::deal::date,date)&&dt::Is(at+dt::deal::length,years);
    };
    data.update({{"submission_supported",true},{"sp_submission_supported",true},{"mp_submission_supported",true},
        {"auto_accepted",true},{"deal_date_hours_raw",date},{"duration_years",years}});
    bool potential{},valid{};
    if(!bound()||!proposal.Check(potential,valid)||!bound())return fail("cancellation_validation_unavailable",Result::Unavailable);
    data["native_valid"]=valid;
    data["empire_applicable"]=potential;
    if(!potential)return fail("cancellation_not_offered");
    if(!valid&&engine::semantic_detail::Profile(p.base)) {
        choice_message::Buffer text(p.base);
        if(proposal.Explain(&text.data)&&bound()) {
            auto why=text.text();
            if(!why.empty())data["native_explanation"]=std::move(why);
        }
    }
    data["cost"]=Price(p.base,proposal);
    data["cost_complete"]=data["cost"].is_object();
    if(!valid)return fail("native_cancellation_rejected");
    if(!data["cost"].is_object())return fail("cancellation_quote_unavailable",Result::Unavailable);
    if(!ControlledProposal(p.base,reinterpret_cast<Address>(proposal.command),p.country)||
       !bound()||Find(p.base,CancelTrade)!=type)return fail("deal_or_participants_changed");
    data["currently_available"]=true;
    if(!submit)return Result::Unavailable;
    if(p.paired) {
        if(!detach||*detach)return fail("paired_command_transport_required");
        *detach=reinterpret_cast<Address>(proposal.command);
        proposal.command=nullptr;
        return Result::Submitted;
    }
    return proposal.Run();
}
