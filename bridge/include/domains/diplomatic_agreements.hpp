#pragma once
#include "domains/diplomatic_terms.hpp"
#include "domains/diplomatic_agreement_receipt.hpp"

namespace ai_player::diplomatic_agreements {
namespace dt=diplomatic_terms;
namespace glob=sdk::glob;
using dt::Read;
using dt::Pointer;
using dt::Ptr;
using dt::Id;
using dt::J;
using dt::InvalidId;
inline constexpr std::string_view Negotiate="action_negotiate_existing_agreement";
inline constexpr std::string_view Demand="action_demand_subjugation";
inline constexpr std::string_view Request="action_ask_to_become_subjugated";
inline constexpr Ptr NegotiateTable=0x25BB3E0,DemandTable=0x25BC6C0,RequestTable=0x25BC4E0;
inline constexpr Id NegotiateToken=0x412B,DemandToken=0x2EB2,RequestToken=0x2EB3;
inline constexpr Ptr Agreement=0x58,TermData=0xC0;
inline constexpr const char* States[]{"active","demanded","destroyed","temporary","any"};
inline constexpr const char* WarModes[]{"none","defensive","offensive","all"};
inline constexpr const char* Expansion[]{"cannot_expand","can_expand_with_tithe","can_expand"};
inline constexpr const char* Ideology[]{"ideological_ban","unified_ideology","ideological_freedom"};
inline bool Profile(Ptr b) noexcept {
    return b&&Pointer(b+0x88F7C0)==0x146E6348087E8B48ULL&&Pointer(b+0x88F858)==0x2C766348207E8B48ULL&&
        Pointer(b+0x891425)==0x2444894808478D48ULL&&Pointer(b+0x891595)==0x2444894808478D48ULL&&
        Pointer(b+0x891C80)==0x4810518B48C28B48ULL&&Pointer(b+0xC0ECE2)==0x480E8B4810718B48ULL&&
        Pointer(b+0x88FFFB)==0x833774C985184E8BULL;
}
inline Ptr Table(std::string_view key) noexcept {
    return key==Negotiate?NegotiateTable:key==Demand?DemandTable:key==Request?RequestTable:0;
}
inline std::string_view Action(Id token) noexcept {
    return token==NegotiateToken?Negotiate:token==DemandToken?Demand:token==RequestToken?Request:std::string_view{};
}
inline bool EditorProfile(Ptr b) noexcept {
    // Only these three native types own the embedded agreement. Check their
    // actual setters and validation entry points independently of the inbox.
    if(!Profile(b)||Pointer(b+NegotiateTable+0x10)!=b+0xC2AAD0||
       Pointer(b+NegotiateTable+0x38)!=b+0xA4F460||Pointer(b+NegotiateTable+0x48)!=b+0xC2D860||
       Pointer(b+NegotiateTable+0x58)!=b+0xC2D9D0||Pointer(b+NegotiateTable+0xA8)!=b+0xC2C0A0||
       Pointer(b+NegotiateTable+0xB0)!=b+0xC2AB50)return false;
    for(auto vt:{DemandTable,RequestTable}) {
        if(Pointer(b+vt+0x10)!=b+0xC2E6D0||Pointer(b+vt+0x38)!=b+0xC2E740||
           Pointer(b+vt+0x48)!=b+(vt==DemandTable?0xC2F2E0:0xC30430)||
           Pointer(b+vt+0x58)!=b+0xC2AB80||Pointer(b+vt+0xA8)!=b+0xC2AB20||
           Pointer(b+vt+0xB0)!=b+0xC2AB50)return false;
    }
    return Pointer(b+0xBFD060)==0x6C894808245C8948ULL&&Pointer(b+0x167AFAB)==0x4B8B48FF5820B0E8ULL&&
        Pointer(b+0x88F310)==0x634820EC83485340ULL&&Pointer(b+0x88F380)==0x44894C10245C8948ULL&&
        Pointer(b+0x1760A3B)==0x854D90FF12E8D0E8ULL&&Pointer(b+0x1761202)==0xC38348FF12E179E8ULL&&
        Pointer(b+0x12EDEDF)==0x74C084FF2E957CE8ULL&&Pointer(b+0x12EDE40)==0x000002339DB60F41ULL&&
        Pointer(b+0x173B9A5)==0x0FC084FEE96A56E8ULL&&Pointer(b+0x175FE06)==0x0F00000080AE394CULL&&
        Pointer(b+0x175E247)==0x008B48FEE76A44E8ULL&&Pointer(b+0x175E265)==0x388B4CFEE76CF6E8ULL&&
        Pointer(b+0x4142F3)==0x4802F82F860D8D4CULL&&Pointer(b+0x5D72E0)==0x6C894808245C8948ULL&&
        Pointer(b+0x5D2F60)==0x81485708245C8948ULL&&Pointer(b+0x5D3060)==0x74894808245C8948ULL;
}
inline bool Parties(Ptr object,Id actor,Id recipient,std::string_view key,Id& owner,Id& subject) noexcept {
    Id direction{};
    return actor!=recipient&&actor!=InvalidId&&recipient!=InvalidId&&Read(object+0x50,direction)&&
        direction<=1&&(key==Negotiate||direction==Id(key==Request))&&
        Read(object+Agreement+0x18,owner)&&Read(object+Agreement+0x1C,subject)&&
        owner==(direction?recipient:actor)&&subject==(direction?actor:recipient);
}
inline bool Name(const dt::Registry& catalog,Ptr def,std::string& out) {
    Id i{};
    if(!def||!Read(def+8,i)||catalog.At(i)!=def)return false;
    out=catalog.Name(i);
    return !out.empty();
}
struct Discrete {
    Ptr term{},value{};
    bool operator==(const Discrete&) const = default;
};
struct Resource {
    Ptr value{};
    std::int64_t ratio{};
    bool operator==(const Resource&) const = default;
};
static_assert(sizeof(Discrete)==16&&sizeof(Resource)==16);
inline bool ResourceKeys(const dt::Registry& db,Ptr value,J& keys) {
    // 88FD70..88FDD1 projects one resource term onto every strategic
    // resource it covers, in definition order.
    std::vector<Ptr> members;
    if(!dt::Array(value+0xAC8,dt::MaxSlots,members))return false;
    keys=J::array();
    for(auto member:members) {
        std::string name;
        if(!Name(db,member,name))return false;
        keys.push_back(std::move(name));
    }
    return db.Stable();
}
inline bool Terms(Ptr b,Ptr at,J& row,bool detail=true) {
    // 88F7C0/88F858 serialize (term*, value*) and (value*, fixed).
    // Positive rates are tribute paid by the subject (preset_tributary).
    // Negative rates are subsidies from the overlord (preset_bulwark).
    dt::Registry terms,values,resources,presets;
    std::vector<Discrete> discrete,recheckDiscrete;
    std::vector<Resource> rates,recheckRates;
    std::string preset;
    const auto selected=Pointer(at+0x70);
    if(!at||!Profile(b)||!terms.Open(b,glob::TGameDatabase_CAgreementTermDatabase_pInstance)||
       !values.Open(b,glob::TGameDatabase_CAgreementTermValueDatabase_pInstance)||
       !presets.Open(b,glob::TGameDatabase_CAgreementPresetDatabase_pInstance)||!Name(presets,selected,preset)||
       !dt::Array(at,dt::MaxItems,discrete)||!dt::Array(at+0x18,dt::MaxItems,rates)||
       (detail&&!rates.empty()&&!resources.Open(b)))return false;
    J clauses=J::object(),amounts=J::object(),flows=J::array();
    for(const auto& entry:discrete) {
        std::string name,value;
        if(!Name(terms,entry.term,name)||!Name(values,entry.value,value)||clauses.contains(name))return false;
        clauses[name]=std::move(value);
    }
    for(const auto& entry:rates) {
        std::string name;
        if(!Name(values,entry.value,name)||amounts.contains(name))return false;
        amounts[name]=entry.ratio;
        if(detail) {
            J keys;
            if(!ResourceKeys(resources,entry.value,keys))return false;
            flows.push_back({{"term_value",name},{"resource_keys",std::move(keys)},
                {"fraction_raw",std::to_string(entry.ratio)},{"fraction_denominator",dt::Scale},
                {"signed_percent",static_cast<double>(entry.ratio)/1000.0},
                {"payer",entry.ratio>0?"subject":entry.ratio<0?"overlord":"none"},
                {"receiver",entry.ratio>0?"overlord":entry.ratio<0?"subject":"none"}});
        }
    }
    if(!terms.Stable()||!values.Stable()||!presets.Stable()||Pointer(at+0x70)!=selected||
       !dt::Array(at,dt::MaxItems,recheckDiscrete)||!dt::Array(at+0x18,dt::MaxItems,recheckRates)||
       recheckDiscrete!=discrete||recheckRates!=rates)return false;
    row["agreement_preset"]=std::move(preset);
    row["discrete_terms"]=std::move(clauses);
    row["resource_terms_raw"]=std::move(amounts);
    if(detail) {
        row["resource_term_details"]=std::move(flows);
        row["resource_fraction_denominator"]=dt::Scale;
    }
    return true;
}
inline bool Specialization(Ptr b,Ptr agreement,Id id,J& row) {
    // C0ECE2 and 5D914F: specialist, optional conversion, level and XP.
    const auto at=agreement+sdk::ent::CAgreement::subject_specialization;
    const auto kind=Pointer(at);
    Id level{},ref{};std::int64_t experience{};std::uint8_t flags{};
    dt::Registry db;
    if(!Profile(b)||!kind||!Read(at+0x28,level)||!Read(at+0x30,experience)||
       !Read(at+8,flags)||flags>7||!Read(at+0x18,ref)||
       Pointer(b+0x5D9167)!=0x0000312ABA1EB60FULL||Pointer(b+0x5D9192)!=0x00003132BA1EB60FULL||
       Pointer(b+0x5D91BF)!=0x000033BFBA1EB60FULL||
       !db.Open(b,glob::TGameDatabase_CSpecialistSubjectTypeDatabase_pInstance))return false;
    std::string key;
    if(!Name(db,kind,key)&&!dt::Is(kind+8,InvalidId))return false;
    // 5D9167..5D91D0 stores in_progress, done and ignore as three bits.
    // BFD29B marks the private negotiation copy with ignore (bit 2).
    J detail={{"type",key.empty()?J(nullptr):J(key)},{"level",level},{"experience_raw",std::to_string(experience)},
        {"conversion_in_progress",(flags&1)!=0},{"conversion_done",(flags&2)!=0},{"conversion_ignored",(flags&4)!=0}};
    if(flags&1) {
        std::int64_t progress{};
        const auto target=Pointer(at+0x20);
        std::string name;
        if(ref!=id||!Read(at+0x10,progress)||!Name(db,target,name))return false;
        detail["conversion_target"]=std::move(name);detail["conversion_progress_raw"]=std::to_string(progress);
    }
    if(!db.Stable()||Pointer(at)!=kind||!dt::Is(at+8,flags)||!dt::Is(at+0x18,ref)||
       !dt::Is(at+0x28,level)||!dt::Is(at+0x30,experience))return false;
    row["subject_specialization"]=std::move(detail);
    return true;
}
inline bool Offer(Ptr b,Ptr object,Id actor,Id recipient,std::string_view key,J& out,bool detail=true) {
    const auto table=Table(key);
    Id owner{},subject{};
    if(!table||!object||Pointer(object)!=b+table||!dt::Is(object+0x20,actor)||!dt::Is(object+0x24,recipient)||
       !Parties(object,actor,recipient,key,owner,subject))return false;
    J draft=J::object();
    if(!Terms(b,object+TermData,draft,detail))return false;
    draft["owner_country_id"]=owner;draft["subject_country_id"]=subject;
    if(key!=Negotiate) {
        std::uint8_t present{};std::int64_t value{};
        if(!Read(object+0x1D8,present)||present>1||(present&&!Read(object+0x1E0,value)))return false;
        draft["initial_loyalty_raw"]=present?J(std::to_string(value)):J(nullptr);
    }
    out=std::move(draft);
    return true;
}
} // namespace ai_player::diplomatic_agreements
