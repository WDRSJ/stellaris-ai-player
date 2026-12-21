#include "domains/situation_log.hpp"
#include "core/authority.hpp"
#include "core/native_event_scope.hpp"
#include "domains/colony_resolver.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/space.hpp"
#include "sdk/semantics.hpp"
#include <algorithm>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace ai_player::situation_log {
namespace {
using engine::Read;
using engine::Pointer;
namespace field=sdk::ent::CSituation;
constexpr auto Invalid=engine::InvalidId;
struct Span {
    Address data{};
    Id capacity{},count{};
    bool operator==(const Span&)const=default;
};
std::optional<Span> Open(Address at,Id max=65536)noexcept{
    Span span{};
    if(!Read(at,span)||span.count>span.capacity||span.count>max||(span.count&&!span.data))return {};
    return span;
}
template<class T> bool Same(Address at,T value)noexcept{
    T observed{};
    return Read(at,observed)&&observed==value;
}
bool Key(const std::string& key){return !key.empty()&&key.size()<=256&&key.find('\0')==key.npos;}
Json Localized(Address image,const std::string& key){
    auto text=engine::Localize(image,key);
    return text.empty()?Json(nullptr):Json(std::move(text));
}

// The UI at 1541D34..1541D64 first filters the entire definition list by
// potential. 6C44D6 repeats that check before 5431B0 checks allow. Exposing
// the unfiltered approach_keys would disclose later, still-hidden branches.
int Potential(Address image,Address approach,Address scope)noexcept{
    if(!scope||!approach||Pointer(image+0x1541D21)!=0x2444892000000028ULL||
       Pointer(image+0x1541D34)!=0x4800000A10BE8B48ULL||Pointer(image+0x1541D5B)!=0x74C084FF0011F0E8ULL||
       Pointer(image+0x6C44D6)!=0x75C084FFE7EA75E8ULL||Pointer(image+0x542F50)!=0x4154415756555340ULL)return -1;
    __try{return reinterpret_cast<bool(*)(Address,Address)>(image+0x542F50)(approach,scope)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}

// 6C7850, 6C78BA and 6C8D7B use the *instance* boundaries. Do not assume
// an endpoint of 100 or infer a completion date from last month's delta.
bool Stages(Address image,Address instance,Address type,std::int32_t stage,Json& out){
    if(Pointer(image+0x6C7853)!=0x8500000594896348ULL||Pointer(image+0x6C78BA)!=0xD2854DF8C0548B4EULL||
       Pointer(image+0x6C8D7B)!=0x8D2B4D08C84C8B4CULL||Pointer(image+0x6C46E8)!=0x187D0000068C823BULL)return false;
    const auto bounds=Open(instance+0x588,4096),types=Open(type+0x680,4096);
    if(!bounds||!types||bounds->count!=types->count||stage< -1||
       (stage>=0&&static_cast<Id>(stage)>=bounds->count))return false;
    std::int64_t last{},prior{},current{};
    const auto read=[&](Id i,std::int64_t& value){
        return i<bounds->count&&Read(bounds->data+0x10ull*i+8,value);
    };
    if((bounds->count&&!read(bounds->count-1,last))||(stage>=0&&!read(stage,current))||
       (stage>0&&!read(stage-1,prior))||Open(instance+0x588,4096)!=bounds||Open(type+0x680,4096)!=types)return false;
    out["stage_count"]=bounds->count;
    out["progress_goal_raw"]=bounds->count?Json(std::to_string(last)):Json(nullptr);
    out["previous_stage_end_raw"]=stage>0?Json(std::to_string(prior)):Json(nullptr);
    out["stage_end_raw"]=stage>=0?Json(std::to_string(current)):Json(nullptr);
    return true;
}

// The serialized target is a typed reference, not authority to read it.
// Reuse the same country visibility checks as the corresponding tools.
Json Target(Address image,Id country,Address instance){
    const auto location=instance+field::target;
    native_scope::Kind kind{};
    Id id{};
    if(Pointer(image+0x6C22FD)!=0x4801E9BAF4058D48ULL||Pointer(image+0x6C2353)!=0x89000001E0978948ULL||
       Pointer(location)!=image+0x255DDF8||!Read(location+8,kind)||!Read(location+16,id)||id==Invalid||
       !Same(location+sdk::rt::CEventScope_local,Address{}))return nullptr;
    Json result=nullptr;
    if(kind==native_scope::Country&&(id==country||diplomacy::Known(image,country,id)))
        result={{"kind","country"},{"target_country_id",id}};
    if(kind==native_scope::System&&space::ReadSurveyState(image,country,id).known)
        result={{"kind","system"},{"system_id",id}};
    if(kind==native_scope::Planet){
        const auto system=space::VisibleBodySystem(image,country,id);
        if(system!=Invalid)result={{"kind","planet"},{"planet_id",id},{"system_id",system}};
    }
    if(kind==native_scope::Colony){
        const auto owned=construction::ResolveColony(image,country,id);
        if(owned.reason.empty()&&owned.target.colony&&owned.target.colony_id==id){
            result={{"kind","colony"},{"colony_id",id}};
            if(owned.target.planet&&owned.target.planet_id!=Invalid)result["planet_id"]=owned.target.planet_id;
        }
    }
    if(kind==native_scope::Fleet){
        auto fleet=space::ReadFleet(image,country,id);
        if(fleet.readable&&fleet.owned&&fleet.fleet_id==id)result={{"kind","fleet"},{"fleet_id",id}};
    }
    return Same(location+8,kind)&&Same(location+16,id)?result:Json(nullptr);
}
}

bool Active(Address image,Id country,Id id,Address instance)noexcept{
    const auto actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    if(!instance||id==Invalid||!authority::Actor(image,country,actor)||
       Pointer(image+0xAB7301)!=0x49000029789E8B49ULL||Pointer(image+0x6C3530)!=0x6C894808245C8948ULL||
       engine::Resolve(image,sdk::db::CSituation,sdk::rt::CSituation_id,id)!=instance||
       !Same(instance+field::country,country)||!Same(instance+field::killed,std::uint8_t{}))return false;
    const auto at=actor+sdk::ent::CCountry::events+0x48;
    const auto roster=Open(at);
    if(!roster)return false;
    Address match{};
    for(Id i=0;i<roster->count;++i){
        const auto slot=roster->data+sizeof(Id)*i;
        Id candidate{};
        if(!Read(slot,candidate))return false;
        if(candidate!=id)continue;
        if(match)return false;
        match=slot;
    }
    return match&&Open(at)==roster&&Same(match,id)&&Same(instance+sdk::rt::CSituation_id,id);
}

Json Summary(Address image,Id country,Id id,bool detail){
    const auto s=engine::Resolve(image,sdk::db::CSituation,sdk::rt::CSituation_id,id);
    if(!Active(image,country,id,s))return nullptr;
    const auto type=Pointer(s+field::type),approach=Pointer(s+field::approach);
    const auto key=engine::DefinitionKey(type),current=approach?engine::String(approach+0x18):std::string{};
    std::int32_t stage{};
    std::int64_t progress{},delta{};
    std::uint8_t locked{};
    if(!Key(key)||!Read(s+field::stage,stage)||!Read(s+field::locked,locked)||locked>1||
       !Read(s+field::progress,progress)||!Read(s+field::last_month_progress,delta))return nullptr;
    Json row={{"kind","situation"},{"situation_id",id},{"key",key},{"approach",Key(current)?Json(current):Json(nullptr)},
        {"progress",progress/100000.0},{"last_month_progress",delta/100000.0},{"scale",100000},
        {"progress_raw",std::to_string(progress)},{"last_month_progress_raw",std::to_string(delta)},
        {"stage",stage},{"approach_locked",locked!=0},{"localized_name",Localized(image,key)}};
    row["stage_readback_complete"]=Stages(image,s,type,stage,row);
    if(detail){
        row["localized_description"]=Localized(image,key+"_desc");
        row["approach_name"]=Key(current)?Localized(image,current):Json(nullptr);
        row["target"]=Target(image,country,s);
        if(row.at("target").is_null())row["target_unavailable_reason"]="absent_unknown_or_not_visible";
    }
    if(!Active(image,country,id,s)||Pointer(s+field::type)!=type||Pointer(s+field::approach)!=approach||
       !Same(s+field::stage,stage)||!Same(s+field::progress,progress)||!Same(s+field::locked,locked))return nullptr;
    return row;
}

Json Exact(Address image,Id country,Id id){
    auto row=Summary(image,country,id,true);
    const auto ok=row.is_object();
    Json page={{"country_id",country},{"situation_id",id},{"items",Json::array()},{"offset",0},
        {"next_offset",nullptr},{"readback_complete",ok},{"situations_available",ok}};
    if(ok)page["items"].push_back(std::move(row));
    else page["reason"]="situation_not_active_or_unreadable";
    return page;
}

void Approaches(Address image,Id country,Json& row,const Json& params){
    row["approach_readback_complete"]=false;
    const auto id=row.value("situation_id",Invalid);
    const auto instance=engine::Resolve(image,sdk::db::CSituation,sdk::rt::CSituation_id,id);
    if(!Active(image,country,id,instance))return;
    const auto type=Pointer(instance+field::type);
    const auto list=Open(type+0xA10,4096);
    if(!type||!list||!row.contains("key")||engine::DefinitionKey(type)!=row.value("key",""))return;
    native_scope::Pair scope;
    if(list->count&&!scope.Open(image,{native_scope::Situation,id}))return;
    Json keys=Json::array(),options=Json::array();
    const bool details=params.value("check_choices",false)||params.contains("situation_id");
    const auto offset=params.value("approach_offset",0u),limit=details?8u:32u;
    Id visible{};
    bool complete=true;
    std::set<std::string> unique;
    for(Id i=0;i<list->count;++i){
        const auto slot=list->data+i*sizeof(Address),choice=Pointer(slot);
        const auto valid=Potential(image,choice,scope.Root());
        if(!scope.Stable()||Pointer(slot)!=choice)return;
        if(valid<0){complete=false;continue;}
        if(!valid)continue;
        const auto key=engine::String(choice+0x18);
        if(!Key(key)||!unique.insert(key).second){complete=false;continue;}
        if(visible++<offset||keys.size()>=limit)continue;
        keys.push_back(key);
        if(details)options.push_back({{"approach_key",key},{"selected",row.at("approach")==key},
            {"localized_name",Localized(image,key)},{"localized_description",Localized(image,key+"_desc")}});
    }
    if(Open(type+0xA10,4096)!=list||!Active(image,country,id,instance)||Pointer(instance+field::type)!=type)return;
    const auto end=offset+keys.size();
    row.update({{"approach_keys",std::move(keys)},{"approach_readback_complete",complete},
        {"approach_count",complete?Json(visible):Json(nullptr)},{"approach_offset",offset},
        {"next_approach_offset",end<visible?Json(end):Json(nullptr)},{"approach_basis","native_situation_potential"}});
    if(details)row["approaches"]=std::move(options);
}
}
