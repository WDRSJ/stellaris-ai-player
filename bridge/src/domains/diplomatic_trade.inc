// Included in diplomatic_action.cpp's native adapter namespace.
// Only write the newly factory-allocated proposal and its privately allocated
// vectors. The game performs validation, escrow and settlement.
namespace dt=diplomatic_terms;
constexpr Kind Trade{dt::TradeKey,dt::TradeToken};

template<class T> bool FillPrivate(Address address,T value) noexcept {
    __try {
        std::memcpy(reinterpret_cast<void*>(address),&value,sizeof(T));
        return dt::Is(address,value);
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
bool TradeProfile(Address b) noexcept {
    return dt::Profile(b)&&Pointer(b+0x172655D)==0x0F0000000280BB80ULL&&
        Pointer(b+0x1726478)==0x32450000009890FFULL&&Pointer(b+0x17297E5)==0xCA3B00002AF0978BULL&&
        Pointer(b+0x164790B)==0x0FC084FF0B62E0E8ULL&&Pointer(b+0x6FDBF0)==0x8D4860EC83485540ULL;
}
using dt::BalanceMask;
bool CanGrantLoyalty(Address subject,Id overlord,Address other) noexcept {
    // 17297E2..172980D, followed by the actual cap in 6FD4F6.
    Address government{};Id bits{};
    return dt::Is(subject+sdk::ent::CCountry::overlord,overlord)&&Read(other+0x2F28,government)&&
        (!government||(Read(government+0x80,bits)&&!(bits&0x100)));
}
bool TermInt(const json& value,Id& result,Id max=0x7FFFFFFFu) {
    if(!value.is_number_integer()||value<0||value>max)return false;
    result=value.get<Id>();return true;
}
bool TradeReplacement(const Pair& p,Id id) noexcept {
    if(id==engine::InvalidId)return true;
    const auto obj=engine::Resolve(p.base,sdk::db::CTradeDeal,rt::CTradeDeal_id,id);
    return obj&&dt::Giving(obj,p.country,p.target)&&dt::Is(obj+dt::deal::killed,std::uint8_t{})&&
        engine::Resolve(p.base,sdk::db::CTradeDeal,rt::CTradeDeal_id,id)==obj;
}
#include "diplomatic_trade_clause.inc"
struct TradeEditor {
    const Pair& pair;
    const Proposal& proposal;
    dt::Registry items;
    Id years{},replacement{engine::InvalidId};
    bool periodic{};
    const char* Side(Address at,Address source,Address other,Id peer,const json& draft) {
        if(!draft.is_object()||Pointer(at)!=pair.base+dt::TradeSide)return "trade_side_shape";
        const auto giver=peer==pair.country?pair.target:pair.country;
        if(!dt::Endpoints(at,giver,peer))return "trade_pair_changed";
        if(auto failure=ChooseAssets(pair,at,giver,draft))return failure;
        // 70686F multiplies the agreed years by 360 for fleet loans;
        // 701E77 retains fleet refs in the ongoing contract.
        periodic|=draft.contains("fleet_ids");
        if(auto failure=ChooseSpecimens(pair,at,giver,draft))return failure;
        if(auto failure=ChooseActions(pair,at,giver,peer,draft,periodic))return failure;
        std::vector<std::int64_t> available;
        for(const auto& [name,value]:draft.items()) {
            if(name=="action_keys"||name=="action_value_raw"||name=="specimen_keys")continue;
            if(std::any_of(std::begin(Assets),std::end(Assets),[&](auto& asset){return name==asset.field;}))continue;
            if(name=="resources"||name=="monthly_resources") {
                const bool monthly=name=="monthly_resources";
                if(!value.is_object()||value.empty()||value.size()>items.count)return "trade_resource_map";
                if(available.empty()&&!BalanceMask(pair.base,source,available,items.count))return "trade_menu_balance_unavailable";
                Address slots{};
                if(!dt::ResourceStorage(at+(monthly?dt::side::monthly_resources:dt::side::resources),items.count,slots))
                    return "trade_resource_table_unavailable";
                for(const auto& [resource,amount]:value.items()) {
                    Id i{},units{};
                    if(!dt::Key(resource)||!TermInt(amount,units)||!units)return "trade_resource_amount";
                    const auto def=items.Resolve(resource,i);
                    if(!def||!dt::Is(def+0x280,std::uint8_t{1})||available[i]<=0)return "resource_not_in_trade_menu";
                    const auto entry=slots+sizeof(std::int64_t)*i;
                    if(!dt::Is(entry,std::int64_t{})||!FillPrivate(entry,std::int64_t(units)*dt::Scale))
                        return "trade_private_resource_slot_changed";
                }
                periodic|=monthly;
            } else if(name=="sensor_link") {
                if(!value.is_boolean()||!FillPrivate(at+dt::side::sensor_link,std::uint8_t(value.get<bool>())))
                    return "trade_sensor_link";
                periodic|=value.get<bool>();
            } else if(name=="loyalty_change") {
                Id loyalty{};
                if(!TermInt(value,loyalty)||!loyalty||!CanGrantLoyalty(source,peer,other)||
                   !FillPrivate(at+dt::side::loyalty_change,loyalty))return "trade_loyalty_unavailable";
            } else return "unsupported_trade_clause";
        }
        return nullptr;
    }
    const char* Fill(const json& trade,json& data) {
        Id low{},high{};
        if(!trade.is_object()||!trade.contains("duration_years")||
           trade.size()!=1u+trade.contains("give")+trade.contains("receive")+trade.contains("replace_deal_id")||
           !TermInt(trade.at("duration_years"),years))return "trade_fields";
        if(!dt::Limits(pair.base,low,high)||!items.Open(pair.base))return "trade_database_unavailable";
        data["min_duration_years"]=low;data["max_duration_years"]=high;
        if(years&&(years<low||years>high))return "trade_duration_outside_loaded_limits";
        if(trade.contains("replace_deal_id")&&(!TermInt(trade.at("replace_deal_id"),replacement,engine::InvalidId-1)||
            !TradeReplacement(pair,replacement)))return "trade_replacement_pair_or_state";
        auto action=proposal.action,deal=action+0x50;
        if(Pointer(action)!=pair.base+dt::TradeTable||Pointer(deal)!=pair.base+dt::TradeObject||
           !dt::Is(action+0x2A8,engine::InvalidId)||!dt::Is(deal+dt::deal::length,Id{})||
           dt::Giving(deal,pair.country,pair.target)!=deal+dt::deal::first)return "trade_factory_payload_unavailable";
        if(trade.contains("give"))if(const auto why=Side(deal+dt::deal::first,pair.actor,pair.other,pair.target,trade.at("give")))return why;
        if(trade.contains("receive"))if(const auto why=Side(deal+dt::deal::second,pair.other,pair.actor,pair.country,trade.at("receive")))return why;
        if(periodic&&!years)return "trade_duration_required";
        if(OppositeAsset(trade))return "trade_asset_on_both_sides";
        // 1642255 writes one packed DWORD and the two UI side lengths.
        if(!FillPrivate(deal+dt::deal::length,years)||!FillPrivate(deal+0x118,years)||
           !FillPrivate(deal+0x230,years)||!FillPrivate(action+0x2A8,replacement))
            return "trade_private_fields_unavailable";
        return nullptr;
    }
    bool Bound(Address type,const json& draft) const {
        json native;
        return proposal.Matches(pair,type)&&items.Stable()&&Find(pair.base,Trade)==type&&
            TradeReplacement(pair,replacement)&&dt::Offer(pair.base,proposal.action,pair.country,pair.target,native)&&
            dt::Equivalent(draft,native);
    }
};
void TradeOptions(const Pair& p,json& row) {
    Id low{},high{};
    if(!TradeProfile(p.base)||!dt::Limits(p.base,low,high))return;
    row.update({{"requires_draft","trade"},{"min_duration_years",low},{"max_duration_years",high},
        {"immediate_duration_years",0},{"submission_supported",true},{"sp_submission_supported",true},
        {"mp_submission_supported",true},{"native_valid",nullptr},{"currently_available",nullptr},
        {"availability_state","requires_draft"},{"reason","complete_bilateral_trade_required"},
        {"trade_perspective","actor"},{"cost",nullptr},{"cost_complete",false},
        {"give_loyalty_available",CanGrantLoyalty(p.actor,p.target,p.other)},
        {"receive_loyalty_available",CanGrantLoyalty(p.other,p.country,p.actor)},
        {"clause_fields",json::array({"resources","monthly_resources","sensor_link","loyalty_change"})}});
    row["trade_clause_views"]=json::array({"resources"});
    row["paired_draft_byte_limit"]=dt::MaxPairedDraftBytes;
    if(TradeArrayProfile(p.base)&&dt::SpecimenProfile(p.base)) {
        row["trade_clause_views"].push_back("specimens");
        row["clause_fields"].push_back("specimen_keys");
    }
    for(const auto& asset:Assets)if(AssetProfile(p.base,asset)) {
        row["trade_clause_views"].push_back(asset.view);
        row["clause_fields"].push_back(asset.field);
    }
    if(ActionProfile(p.base)) {
        row["trade_clause_views"].push_back("actions");
        row["clause_fields"].push_back("action_keys");
        row["clause_fields"].push_back("action_value_raw");
        row["action_value_denominator"]=dt::Scale;
    }
    dt::Registry db;
    if(!db.Open(p.base))return;
    bool complete=true;
    for(const auto& [side,who]:{std::pair{"give_resource_keys",p.actor},std::pair{"receive_resource_keys",p.other}}) {
        std::vector<std::int64_t> slots;
        if(!BalanceMask(p.base,who,slots,db.count)){complete=false;continue;}
        json keys=json::array();
        for(Id i=0;i<db.count;++i)if(slots[i]>0) {
            const auto def=db.At(i);
            std::uint8_t tradable{};
            if(!def||!Read(def+0x280,tradable)||tradable>1){complete=false;continue;}
            if(!tradable)continue;
            auto key=db.Name(i);
            if(key.empty()){complete=false;continue;}
            if(keys.size()==32){complete=false;row["resource_menu_paged"]=true;break;}
            keys.push_back(std::move(key));
        }
        row[side]=std::move(keys);
    }
    row["trade_resource_menu_complete"]=complete&&db.Stable();
}
Result TradeDraft(const Pair& p,const json& args,bool submit,json& data,Address* detach=nullptr) {
    const auto fail=[&](const char* why,Result r=Result::Rejected){
        data["reason"]=why;return r;
    };
    data={{"country_id",p.country},{"target_country_id",p.target},{"action",Trade.key},
        {"quote_only",!submit},{"native_valid",nullptr},{"submission_supported",false},
        {"currently_available",false},{"submitted",false},{"cost",nullptr},{"cost_complete",false},
        {"cost_scope","native_proposal_upfront_only"},{"trade_perspective","actor"},
        {"completion_confirmed",false},{"proposal_accepted",nullptr}};
    if(!Available(p.base)||!TradeProfile(p.base)||!p.Safe())return fail("trade_profile_or_pair_unavailable",Result::Unavailable);
    if(!args.is_object()||args.size()!=3||!args.contains("target_country_id")||args.at("target_country_id")!=p.target||
       !args.contains("action")||args.at("action")!=std::string(Trade.key)||!args.contains("trade"))return fail("trade_fields");
    const auto& trade=args.at("trade");
    const auto type=Find(p.base,Trade);
    Id flags{};
    Proposal proposal{Functions(p.base)};
    if(!type||!Read(type+0x660,flags)||(flags&0x200000)||!proposal.Prepare(p,type)||!proposal.Matches(p,type))
        return fail("trade_action_factory_unavailable",Result::Unavailable);
    // Protocol messages contain sparse terms, not the private native array.
    const bool pairedSize=args.dump().size()<=dt::MaxPairedDraftBytes;
    data["paired_draft_byte_limit"]=dt::MaxPairedDraftBytes;
    data.update({{"sp_submission_supported",true},{"mp_submission_supported",pairedSize},
        {"submission_supported",!p.paired||pairedSize},{"auto_accepted",(flags&0x100)!=0},{"trade",trade}});
    TradeEditor editor{p,proposal};
    if(const auto why=editor.Fill(trade,data))return fail(why);
    if(!editor.Bound(type,trade))return fail("empty_or_changed_trade_terms");
    bool possible{},valid{};
    if(!proposal.Check(possible,valid)||!editor.Bound(type,trade))
        return fail("trade_validation_unavailable",Result::Unavailable);
    data["empire_applicable"]=possible;
    data["native_valid"]=valid;
    if(!valid&&possible&&engine::semantic_detail::Profile(p.base)) {
        choice_message::Buffer explanation(p.base);
        if(proposal.Explain(&explanation.data)&&editor.Bound(type,trade)) {
            auto message=explanation.text();
            if(!message.empty())data["native_explanation"]=std::move(message);
        }
    }
    if(!possible)return fail("trade_action_not_offered");
    data["cost"]=Price(p.base,proposal);
    data["cost_complete"]=data["cost"].is_object();
    if(!valid)return fail("native_trade_validation_rejected");
    if(!data["cost"].is_object())return fail("trade_quote_unavailable",Result::Unavailable);
    if(!submit&&!(flags&0x100))Acceptance(p,proposal,type,data,true);
    if(p.paired&&!pairedSize)return fail("paired_trade_payload_too_large");
    if(!ControlledProposal(p.base,reinterpret_cast<Address>(proposal.command),p.country)||
       !editor.Bound(type,trade))return fail("trade_terms_or_participants_changed");
    data["currently_available"]=true;
    if(!submit)return Result::Unavailable; // no native command was submitted
    if(p.paired) {
        if(!detach||*detach)return fail("paired_command_transport_required");
        *detach=reinterpret_cast<Address>(proposal.command);
        proposal.command=nullptr;
        return Result::Submitted;
    }
    return proposal.Run();
}
