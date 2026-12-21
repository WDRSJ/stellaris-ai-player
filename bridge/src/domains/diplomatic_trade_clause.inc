// The game builds these CPdxArrays in a newly allocated CTradeDealSide.
// 172F37F..172F446 stores the data pointer, capacity and count at 8/10/14,
// via its own array allocator. No country-owned list is edited here.
bool TradeArrayProfile(Address b)noexcept {
    return TradeProfile(b)&&Pointer(b+0x172F37F)==0x49000000A0C78149ULL&&
        Pointer(b+0x172F386)==0x10478B41145F6349ULL&&Pointer(b+0x172F3D3)==0x048D4C00ABDA0CE8ULL&&
        Pointer(b+0x172F3E6)==0x08578B49D82C8948ULL&&Pointer(b+0x21ECDE4)==0xCCCCCCFFFFFFB7E9ULL&&
        engine::EngineAllocatorProfile(b);
}
template<class T> bool TradeArray(Address b,Address array,const T* data,Id count)noexcept {
    if(!array||!data||!count||count>dt::MaxItems||!TradeArrayProfile(b)||
       !dt::Is(array+8,Address{})||!dt::Is(array+0x10,std::uint64_t{}))return false;
    __try {
        auto allocated=reinterpret_cast<T*(*)(std::size_t)>(b+0x21ECDE4)(count*sizeof(T));
        if(!allocated)return false;
        *reinterpret_cast<T**>(array+8)=allocated;
        *reinterpret_cast<Id*>(array+0x10)=count;
        std::memcpy(allocated,data,count*sizeof(T));
        *reinterpret_cast<Id*>(array+0x14)=count;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
#include "diplomatic_trade_assets.inc"
#include "diplomatic_trade_specimens.inc"
bool ActionProfile(Address b)noexcept {
    return TradeArrayProfile(b)&&Pointer(b+0x1728953)==0x324590FF165D18E8ULL&&
        Pointer(b+0x88E6EB)==0x0FC084FFFFE910E8ULL&&Pointer(b+0x88D000)==0x74894810245C8948ULL&&
        Pointer(b+0x88D033)==0x0269850F71613844ULL&&Pointer(b+0x88D2D0)==0x74894810245C8948ULL&&
        Pointer(b+0x88D30C)==0x0F000001E4A93944ULL&&Pointer(b+0x6FD459)==0x75C0840018FE72E8ULL&&
        Pointer(b+0x70136F)==0x75000005F0993841ULL&&Pointer(b+0x172F485)==0x7400000005F1B980ULL&&
        Pointer(b+0x172F495)==0x48000005B8858B48ULL&&Pointer(b+0x172F83B)==0x00000005F2BE8041ULL&&
        Pointer(b+0x172F9E8)==0x7E000186A0FB8148ULL&&Pointer(b+0x172FA06)==0x4800000110988948ULL&&
        Pointer(b+0x172F8C1)==0xC86348FFA23B3AE8ULL&&Pointer(b+0x172F8C9)==0x4C000186A0F96948ULL;
}
struct TradableAction {
    Address def{};
    std::uint8_t single{},negotiable{},percentage{};
    std::int64_t initial{};
    std::array<std::int64_t,4> steps{};
    bool visible{},allowed{};
    bool Check(Address b,Id giver,Id receiver,void* message=nullptr)noexcept {
        // 1728953 -> 88E6EB for potential. 6FD459 and 172D1E4 pass
        // the same ROOT and FROM by country ref to possible.
        __try {
            visible=reinterpret_cast<bool(*)(Address,Id,Id)>(b+0x88D000)(def,giver,receiver);
            allowed=visible&&reinterpret_cast<bool(*)(Address,Id,Id,void*)>(b+0x88D2D0)(def,giver,receiver,message);
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Open(Address b,Address type,Id giver,Id receiver) {
        def=type;
        if(!type||!ActionProfile(b)||!Read(type+0x5F0,single)||single>1||
           !Read(type+0x5F1,negotiable)||negotiable>1||!Read(type+0x5F2,percentage)||percentage>1||
           !Check(b,giver,receiver))return false;
        if(!negotiable||!visible)return true;
        if(!Read(type+0x5B8,initial)||initial<0||(percentage&&initial>dt::Scale))return false;
        if(percentage) {
            // 172F876..172F8BF. Combined keys fall back to the available
            // individual step, or the unmodified increment.
            for(Id i=0;i<steps.size();++i)if(!Read(type+0x5C0+8*i,steps[i]))return false;
            if(steps[0]<0)return false;
            if(steps[3]<=0)steps[3]=steps[2]>0?steps[2]:steps[1];
            for(auto& step:steps)if(step<=0)step=steps[0];
        } else {
            // 1153400 selects loaded resource increments in whole units.
            constexpr Address offsets[]{0x3396B70,0x3396B78,0x3396B68,0x3396B80};
            for(Id i=0;i<steps.size();++i) {
                std::int64_t amount{};
                if(!Read(b+offsets[i],amount)||amount<0||amount/dt::Scale>0x7FFFFFFF)return false;
                steps[i]=amount/dt::Scale*dt::Scale;
            }
        }
        return true;
    }
    bool Reachable(std::int64_t raw)const {
        if(!negotiable||raw<0)return false;
        if(raw==initial)return true;
        if(!percentage) {
            std::int64_t step{};
            for(const auto n:steps)step=std::gcd(step,n);
            return step&&((raw-initial)%step==0||raw%step==0);
        }
        if(raw>dt::Scale)return false;
        // Clamping at 0 or 100% allows a new step sequence. An arithmetic
        // multiple of the nominal step alone is neither necessary nor sufficient.
        std::vector<unsigned char> seen(dt::Scale+1,0);
        std::vector<Id> queue{static_cast<Id>(initial)};
        seen[initial]=1;
        for(std::size_t head=0;head<queue.size();++head) {
            const auto current=std::int64_t(queue[head]);
            for(const auto step:steps) {
                if(!step)continue;
                const auto add=step>=dt::Scale-current?dt::Scale:current+step;
                const auto subtract=step>=current?std::int64_t{}:current-step;
                for(const auto next:{add,subtract}) {
                    if(raw==next)return true;
                    if(!seen[next]){seen[next]=1;queue.push_back(static_cast<Id>(next));}
                }
            }
        }
        return false;
    }
    void Describe(const Pair& p,Id giver,Id recipient,json& row) {
        row.update({{"fire_and_forget",single!=0},{"duration_required",!single},{"has_negotiable_value",negotiable!=0},
            {"native_valid",allowed},{"currently_available",allowed}});
        if(negotiable) {
            auto increments=json::array();
            for(const auto n:steps)increments.push_back(std::to_string(n));
            row.update({{"action_value_denominator",dt::Scale},{"default_action_value_raw",std::to_string(initial)},
                {"action_value_is_percentage",percentage!=0},{"action_value_steps_raw",std::move(increments)},
                {"action_value_step_order",json::array({"normal","ctrl","shift","ctrl_shift"})},
                {"action_value_scope","shared_by_one_side"},{"max_action_value_raw",percentage?json("100000"):json(nullptr)}});
        }
        if(!allowed&&engine::semantic_detail::Profile(p.base)) {
            choice_message::Buffer text(p.base);
            if(Check(p.base,giver,recipient,&text.data)&&!allowed&&visible) {
                auto reason=text.text();
                if(!reason.empty())row["native_explanation"]=std::move(reason);
            }
        }
    }
};
const char* ChooseActions(const Pair& p,Address at,Id giver,Id recipient,const json& draft,bool& periodic) {
    if(!draft.contains("action_keys"))return draft.contains("action_value_raw")?"trade_action_key_required":nullptr;
    const auto& keys=draft.at("action_keys");
    if(!keys.is_array()||keys.empty()||keys.size()>dt::MaxItems)return "trade_action_keys";
    dt::Registry db;
    if(!db.Open(p.base,glob::TGameDatabase_CTradableActionDatabase_pInstance))return "trade_action_database_unavailable";
    std::int64_t raw{};
    if(draft.contains("action_value_raw")&&!dt::NegotiatedValue(draft.at("action_value_raw"),raw))
        return "invalid_trade_action_value_raw";
    bool spinner{};
    std::vector<Address> actions;
    for(const auto& key:keys) {
        Id index{};
        if(!key.is_string()||!dt::Key(key.get_ref<const std::string&>()))return "trade_action_key";
        auto def=db.Resolve(key.get_ref<const std::string&>(),index);
        if(!def||std::find(actions.begin(),actions.end(),def)!=actions.end())return "unknown_or_duplicate_trade_action";
        TradableAction option;
        if(!option.Open(p.base,def,giver,recipient)||!option.visible||!option.allowed||!p.Safe())
            return "trade_action_not_selectable";
        if(option.negotiable) {
            spinner=true;
            if(!option.Reachable(raw))return "trade_action_value_not_selectable";
        }
        periodic|=!option.single;
        actions.push_back(def);
    }
    if(!spinner&&raw)return "trade_action_has_no_spinner";
    if(!db.Stable()||!TradeArray(p.base,at+0xA0,actions.data(),static_cast<Id>(actions.size()))||
       !dt::Is(at+0x110,std::int64_t{})||!FillPrivate(at+0x110,raw))return "trade_action_private_storage_unavailable";
    return nullptr;
}
json TradeRows(const Pair& p,std::string_view side,std::string_view clause,Id offset,Id limit,bool onlyAvailable) {
    json result={{"available",false},{"action",Trade.key},{"country_id",p.country},{"target_country_id",p.target},
        {"trade_side",side},{"trade_clause",clause},{"offset",offset},{"limit",limit},{"readback_complete",false}};
    if((side!="give"&&side!="receive")||!limit||limit>32||!Available(p.base)||!TradeProfile(p.base)||!p.Safe()) {
        result["reason"]="trade_pair_or_profile_unavailable";return result;
    }
    const auto source=side=="give"?p.actor:p.other;
    const auto giver=side=="give"?p.country:p.target,recipient=side=="give"?p.target:p.country;
    const auto type=Find(p.base,Trade);
    Proposal modal{Functions(p.base)};
    bool visible{};
    if(!type||!modal.Prepare(p,type)||!modal.Matches(p,type)||!modal.Offered(visible)||!visible||
       !modal.Matches(p,type)) {
        result["reason"]="trade_action_not_offered";return result;
    }
    for(const auto& asset:Assets)if(clause==asset.view)return AssetRows(p,asset,giver,recipient,offset,limit,std::move(result));
    if(clause=="specimens")return SpecimenRows(p,giver,recipient,offset,limit,onlyAvailable,std::move(result));
    dt::Registry db;
    std::vector<std::int64_t> amounts;
    const bool resources=clause=="resources";
    if(!(resources?db.Open(p.base)&&BalanceMask(p.base,source,amounts,db.count):
         clause=="actions"&&ActionProfile(p.base)&&db.Open(p.base,glob::TGameDatabase_CTradableActionDatabase_pInstance))) {
        result["reason"]="trade_clause_menu_unavailable";return result;
    }
    const Id end=offset<db.count?offset+(std::min)(limit,db.count-offset):offset;
    auto rows=json::array();
    bool complete=true;
    for(Id i=offset;i<end;++i) {
        const auto def=db.At(i);
        const auto key=db.Name(i);
        if(!def||key.empty()){complete=false;continue;}
        json row={{"action",Trade.key},{"target_country_id",p.target},{"trade_side",side},{"trade_clause",clause},
            {"definition_index",i},{"giver_country_id",giver},{"recipient_country_id",recipient},{"quote_required",true}};
        if(resources) {
            std::uint8_t tradable{};
            if(!Read(def+0x280,tradable)||tradable>1){complete=false;continue;}
            if(!tradable||amounts[i]<=0)continue;
            row.update({{"resource_key",key},{"native_valid",true},{"currently_available",true},
                {"clause_fields",json::array({"resources","monthly_resources"})}});
        } else {
            TradableAction option;
            if(!option.Open(p.base,def,giver,recipient)){complete=false;continue;}
            if(!option.visible||(onlyAvailable&&!option.allowed))continue;
            row["action_key"]=key;
            option.Describe(p,giver,recipient,row);
        }
        auto label=engine::Localize(p.base,key);
        if(!label.empty())row["localized_name"]=std::move(label);
        rows.push_back(std::move(row));
    }
    if(!p.Safe()||!db.Stable()){result["reason"]="trade_pair_or_catalogue_changed";return result;}
    result.update({{"available",true},{"actions",std::move(rows)},{"readback_complete",complete},
        {"cursor_basis","loaded_trade_definition"},{"total_count",db.count},{"has_more",end<db.count},
        {"next_offset",end<db.count?json(end):json(nullptr)}});
    result["returned_count"]=result.at("actions").size();
    return result;
}
