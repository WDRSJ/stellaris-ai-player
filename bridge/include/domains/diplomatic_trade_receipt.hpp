#pragma once
#include "domains/diplomatic_terms.hpp"
#include <algorithm>
#include <limits>
#include <map>

// A receipt is scoped to one accepted action at AED4BA. 706740 applies
// transfers first. Only 701DC0-positive deals are registered; 701310 then
// removes their one-shot terms. Reconstruct that residual contract and
// compare both parties before attributing either kind of effect.
namespace ai_player::diplomatic_trade_receipt {
namespace dt=diplomatic_terms;
using dt::Id;
using dt::Ptr;
using dt::J;
using dt::InvalidId;
using dt::Read;
using dt::Pointer;
namespace rt=sdk::rt;
namespace ent=sdk::ent;

struct Evidence {
    bool immediate{},active{},transfers{},registeredTerms{};
};
inline bool Profile(Ptr b)noexcept {
    return dt::Profile(b)&&Pointer(b+0x706825)==0xB88E8D4D284E8D49ULL&&
        Pointer(b+0x706854)==0xE8D68B48404E8D49ULL&&Pointer(b+0x70686F)==0x68000002498E6945ULL&&
        Pointer(b+0x7068B5)==0x8E8D49FFFFE366E8ULL&&Pointer(b+0x7068D3)==0x568D49FFFFF6E8E8ULL&&
        Pointer(b+0x7068DF)==0xD78B49FFFFF6DCE8ULL&&Pointer(b+0x706900)==0xCF8B49FFFFF87BE8ULL&&
        Pointer(b+0x706917)==0x8E8D49FFFFF8F4E8ULL&&Pointer(b+0x706979)==0x0FC084FFFFB442E8ULL&&
        Pointer(b+0x706980)==0x3D80000000FD840FULL&&Pointer(b+0x701DC0)==0x66D08BC18B4CC033ULL&&
        Pointer(b+0x701E77)==0x416A75006C788341ULL&&Pointer(b+0x701EA3)==0x7400000005F0B880ULL&&
        Pointer(b+0x70131A)==0x3C5989D38B245989ULL&&Pointer(b+0x7013A2)==0x849889416C588941ULL&&
        Pointer(b+0x701413)==0x1075000005F19838ULL&&Pointer(b+0x701424)==0x4800000110988949ULL&&
        Pointer(b+0x706A52)==0x8B8D48FFFFA8B9E8ULL&&Pointer(b+0x706A5E)==0x948D48FFFFA8ADE8ULL;
}
inline bool RequiresRegistration(Ptr b,Ptr terms,bool& active)noexcept {
    __try {
        active=reinterpret_cast<bool(*)(Ptr)>(b+0x701DC0)(terms);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
inline bool Add(std::int64_t before,std::int64_t amount,std::int64_t& after)noexcept {
    if((amount>0&&before>(std::numeric_limits<std::int64_t>::max)()-amount)||
       (amount<0&&before<(std::numeric_limits<std::int64_t>::min)()-amount))return false;
    after=before+amount;
    return true;
}
inline bool Owner(Ptr b,Id id,Id who,bool leader)noexcept {
    const auto object=engine::Resolve(b,leader?sdk::db::CLeader:sdk::db::CGalacticObject,
        leader?rt::CLeader_id:rt::CGalacticObject_id,id);
    return object&&dt::Is(object+(leader?ent::CLeader::country:rt::CGalacticObject_owner),who);
}
inline bool FleetLoan(Ptr b,Ptr lender,Id fleet,Id owner,Id borrower,Id years,bool after)noexcept {
    // 7036D2, A2965A..A29687. The lender retains its owned entry. A287EE
    // changes control after the old controller has released the same fleet.
    namespace fe=ent::CCountryFleetsManager_SOwnedFleetEntry;
    const auto table=lender+ent::CCountryFleetsManager::owned_fleets;
    auto items=Pointer(table);
    const auto actual=engine::Resolve(b,sdk::db::CFleet,rt::CFleet_id,fleet);
    Id count{},hits{};
    if(!years||years>0x7FFFFFFFu/360||!actual||!items||!Read(table+12,count)||count>65536||
       !dt::Is(actual+0x448,after?borrower:owner)||
       Pointer(b+0x7036E4)!=0xC7834800325B97E8ULL||Pointer(b+0xA2965A)!=0x0C46C741145E8941ULL||
       Pointer(b+0xA2966C)!=0x08568B4110468941ULL||Pointer(b+0xA287EE)!=0x8B48000004488F89ULL)return false;
    for(Id i=0;i<count;++i) {
        const auto at=items+0x20*i;
        Id ref{};
        if(!Read(at+fe::fleet,ref))return false;
        if(ref!=fleet)continue;
        if(++hits!=1||!dt::Is(at+fe::ownership_status,Id(after?1:0)))return false;
        if(after&&(!dt::Is(at+fe::debtor,borrower)||!dt::Is(at+fe::lease_period,years*360u)))return false;
    }
    return hits==1&&dt::Is(table,items)&&dt::Is(table+12,count);
}
struct Delivery {
    Ptr base{},countries[2]{};
    Id parties[2]{},years{};
    J ongoing=J::object();
    bool immediate{},active{},canProve{true},loansOk{true};
    dt::Registry resources;
    std::int64_t loyalty[2]{};
    bool changedLoyalty[2]{};
    std::map<Id,std::int64_t> net;
    std::map<Id,std::array<std::int64_t,2>> expected;
    bool Amounts(const J& amounts,unsigned side) {
        if(!amounts.is_object()||amounts.empty())return false;
        for(const auto& [key,units]:amounts.items()) {
            Id index{};
            if(!resources.Resolve(key,index)||!units.is_number_integer()||units<=0||units>0x7FFFFFFF)return false;
            const auto amount=units.get<std::int64_t>()*dt::Scale;
            // A net delta cannot establish two opposing gross transfers.
            if(!net.emplace(index,side?amount:-amount).second)return false;
        }
        return true;
    }
    bool Economy(bool after) {
        if(net.empty())return true;
        if(!resources.Stable()||Pointer(base+0x70603C)!=0x058B4C001DBD2FE8ULL||
           Pointer(base+0x7060B4)!=0xCCCCCC001DBA47E9ULL||Pointer(base+0x8E1E1F)!=0x8B4D0000009890FFULL||
           Pointer(base+0x8E1F19)!=0x4890000000A090FFULL||Pointer(base+0x8E1BB9)!=0x8B4C0000009890FFULL||
           Pointer(base+0x8E1D0D)!=0x4890000000A090FFULL)return false;
        for(unsigned side=0;side<2;++side) {
            std::vector<std::int64_t> slots;
            if(!dt::BalanceMask(base,countries[side],slots,resources.count))return false;
            for(const auto& [index,delta]:net) {
                if(index>=slots.size())return false;
                if(after) {
                    if(!expected.contains(index)||expected.at(index)[side]!=slots[index])return false;
                } else if(!Add(slots[index],side?-delta:delta,expected[index][side]))return false;
            }
        }
        return resources.Stable();
    }
    bool Loyalty(const J& units,unsigned side,bool after) {
        constexpr auto slot=ent::CCountry::loyalty;
        const auto who=countries[side];
        if(after)return changedLoyalty[side]&&dt::Is(who+slot,loyalty[side]);
        std::int64_t prior{},low{},high{},next{};
        if(!units.is_number_integer()||units<=0||units>0x7FFFFFFF||
           Pointer(base+0x7061C6)!=0x4902C910C30D8B48ULL||Pointer(base+0x7061E0)!=0x4802C910C1153B48ULL||
           Pointer(base+0x7061F2)!=0x4100002B00888949ULL||!Read(who+slot,prior)||!Read(base+0x3397290,low)||
           !Read(base+0x33972A8,high)||low>high||!Add(prior,units.get<std::int64_t>()*dt::Scale,next))return false;
        loyalty[side]=std::clamp(next,low,high);
        // A clamped partial change is insufficient to prove full payment.
        changedLoyalty[side]=next!=prior&&next==loyalty[side];
        return changedLoyalty[side];
    }
    bool Specimens(const J& keys,unsigned side,bool after)const {
        const auto from=dt::Archive(base,countries[side]),to=dt::Archive(base,countries[1-side]);
        dt::Registry db;
        if(!from||!to||!db.Open(base,sdk::glob::TGameDatabase_CSpecimenDatabase_pInstance))return false;
        for(const auto& key:keys) {
            Id i{};
            if(!key.is_string())return false;
            const auto spec=db.Resolve(key.get_ref<const std::string&>(),i);
            bool original{},received{};
            if(!spec||!dt::HoldsSpecimen(base,from,spec,original)||!dt::HoldsSpecimen(base,to,spec,received)||
               original==after||received!=after)return false;
        }
        return db.Stable();
    }
    bool Actions(const J& side,J& kept) {
        dt::Registry db;
        if(!db.Open(base,sdk::glob::TGameDatabase_CTradableActionDatabase_pInstance))return false;
        bool negotiated{};
        auto keys=J::array();
        for(const auto& key:side.at("action_keys")) {
            if(!key.is_string())return false;
            Id i{};std::uint8_t single{},spinner{};
            const auto def=db.Resolve(key.get_ref<const std::string&>(),i);
            if(!def||!Read(def+0x5F0,single)||single>1||!Read(def+0x5F1,spinner)||spinner>1)return false;
            if(single) {
                // A scripted on_traded_effect can be arbitrary. Removing a
                // consumed clause alone cannot prove the effect succeeded.
                immediate=true;canProve=false;
            } else {keys.push_back(key);negotiated|=spinner!=0;}
        }
        if(!keys.empty())kept["action_keys"]=std::move(keys);
        if(negotiated&&side.contains("action_value_raw"))kept["action_value_raw"]=side.at("action_value_raw");
        return db.Stable();
    }
    bool Side(const J& draft,unsigned side,bool after) {
        const auto name=side?"receive":"give";
        if(!draft.contains(name))return true;
        const auto& row=draft.at(name);
        if(!row.is_object())return false;
        const auto sender=parties[side],recipient=parties[1-side];
        J kept=J::object();
        for(const auto& [key,value]:row.items()) {
            if(key=="monthly_resources"||key=="sensor_link"||key=="border_access") {
                if(!after&&value!=false)kept[key]=value;
            } else if(key=="fleet_ids") {
                if(!after)kept[key]=value;
                for(const auto& ref:value)
                    loansOk&=FleetLoan(base,countries[side],ref.get<Id>(),sender,recipient,years,after);
            } else if(key=="action_keys") {
                if(!after&&!Actions(row,kept))return false;
            } else if(key=="action_value_raw") {
                if(!row.contains("action_keys"))return false;
            } else {
                immediate=true;
                if(key=="leader_ids"||key=="system_ids") {
                    for(const auto& ref:value)canProve&=Owner(base,ref.get<Id>(),after?recipient:sender,key=="leader_ids");
                } else if(key=="resources") {
                    if(!after)canProve&=Amounts(value,side);
                } else if(key=="loyalty_change")canProve&=Loyalty(value,side,after);
                else if(key=="specimen_keys")canProve&=Specimens(value,side,after);
                else canProve=false;
            }
        }
        if(!after&&!kept.empty())ongoing[name]=std::move(kept);
        return true;
    }
    bool Start(Ptr b,Ptr deal,Id issuer,Id recipient,const J& draft) {
        base=b;parties[0]=issuer;parties[1]=recipient;
        if(!Profile(b)||!draft.is_object()||!resources.Open(b)||!RequiresRegistration(b,deal,active))return false;
        years=draft.at("duration_years").get<Id>();
        for(unsigned i=0;i<2;++i) {
            countries[i]=engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,parties[i]);
            if(!countries[i])return false;
        }
        if(!Side(draft,0,false)||!Side(draft,1,false)||active==ongoing.empty()||(!active&&!immediate))return false;
        ongoing["duration_years"]=years;
        canProve&=Economy(false);
        return true;
    }
    bool Finish(Ptr object,const J& draft,Evidence& out) {
        for(unsigned i=0;i<2;++i)
            if(countries[i]!=engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,parties[i])||!Side(draft,i,true))return false;
        if(draft.contains("replace_deal_id")) {
            const auto previous=draft.at("replace_deal_id").get<Id>();
            const auto old=engine::Resolve(base,sdk::db::CTradeDeal,rt::CTradeDeal_id,previous);
            if(old&&(!dt::Giving(old,parties[0],parties[1])||!dt::Is(old+dt::deal::killed,std::uint8_t{1})))return false;
        }
        J observed;
        out.immediate=immediate;out.active=active;
        out.transfers=immediate&&canProve&&Economy(true);
        out.registeredTerms=active&&loansOk&&object&&dt::Contract(base,object,parties[0],parties[1],observed)&&
            dt::Equivalent(ongoing,observed);
        return active||!object;
    }
};
} // namespace ai_player::diplomatic_trade_receipt
