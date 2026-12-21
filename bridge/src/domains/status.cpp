#include "domains/status.hpp"

#include "sdk/access.hpp"
#include "core/authority.hpp"
#include "domains/armies.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/military.hpp"
#include <map>
#include <set>
#include <optional>

namespace ai_player {

nlohmann::json ReadEmpireSummary(std::uintptr_t country) {
    namespace layout = sdk::ent::CCountry;
    nlohmann::json result = nlohmann::json::object();
    if (!country) return result;

    std::uint32_t capital = engine::InvalidId;
    if (engine::Read(country + layout::capital, capital) && capital != engine::InvalidId) {
        result["capital_colony_id"] = capital;
    }
    std::int32_t population = 0;
    if (engine::Read(country + layout::num_pops, population) && population >= 0) {
        result["population_raw"] = population;
    }
    std::int32_t empire_size = 0;
    if (engine::Read(country + layout::empire_size, empire_size) && empire_size >= 0) {
        result["empire_size_raw"] = empire_size;
    }
    const auto definition = engine::Pointer(country + layout::type);
    const auto type = engine::DefinitionKey(definition);
    if (!type.empty()) result["country_type"] = type;
    return result;
}

namespace {
using J=nlohmann::json;
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using engine::Pointer;
using engine::Read;
namespace countryField=sdk::ent::CCountry;
namespace rt=sdk::rt;
constexpr Id None=engine::InvalidId;
constexpr auto CapacityGetter=0x812610;
static_assert(sdk::kExeTimestamp==0x6B12A621&&countryField::used_naval_capacity==0x3428);

// The country overload is used by the resource bar at 15B1438..15B14D5
// and the native over-cap calculation at 81EAEF..81EB24. Both pass false,
// false, nullptr. Never parse the observing client's localized GUI text.
bool Capacity(Ptr image,Ptr country,std::int64_t* result) noexcept {
    if(Pointer(image+CapacityGetter)!=0x44884420244c8844ULL||
       Pointer(image+0x15b1438)!=0x4900003428868b4dULL||
       Pointer(image+0x15b149a)!=0x008b4cff261171e8ULL||
       Pointer(image+0x81eb10)!=0x448b4cffff3afbe8ULL||!Pointer(country+countryField::type))return false;
    using Get=std::int64_t*(*)(Ptr,std::int64_t*,bool,bool,void*);
    __try {
        return reinterpret_cast<Get>(image+CapacityGetter)(country,result,false,false,nullptr)==result&&*result>=0;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
J Limits(Ptr field,std::optional<std::int64_t> limit){
    std::int64_t used{};
    const bool readable=Read(field,used)&&used>=0;
    return {{"used_raw",readable?J(used):J(nullptr)},{"used",readable?J(used/100000.0):J(nullptr)},
        {"capacity_raw",limit?J(*limit):J(nullptr)},{"capacity",limit?J(*limit/100000.0):J(nullptr)},
        {"over_capacity",readable&&limit?J(used>*limit):J(nullptr)},
        {"remaining_raw",readable&&limit?J(*limit-used):J(nullptr)},{"raw_scale",100000}};
}
J Count(Ptr array,bool compact=false){
    const auto data=array+(compact?0:rt::CPdxArray_data);
    Id count{},after{};
    Ptr rows{},check{};
    if(!Read(data,rows)||!Read(data+12,count)||count>1048576||(count&&!rows)||
       !Read(data,check)||check!=rows||!Read(data+12,after)||after!=count)return nullptr;
    return count;
}
J VisibleRelations(Ptr b,Ptr actor,Id c) {
    diplomacy::relations::List list;
    if(!list.Open(actor))return nullptr;
    std::map<Id,Id> unique;
    for(Id i=0;i<list.count;++i){
        const auto v=list.At(i,c);
        if(!v.relation)continue;
        const auto [it,inserted]=unique.emplace(v.target,i);
        if(!inserted)it->second=None;
    }
    Id known{},pending{};
    for(const auto& [other,i]:unique){
        if(i==None)continue;
        const auto row=list.At(i,c);
        if(row.target!=other)return nullptr;
        if(!row.Communicated()&&!row.FirstContact())continue;
        if(!diplomacy::relations::Country(b,other))continue;
        if(row.Communicated())++known;else ++pending;
    }
    if(!list.Stable(actor))return nullptr;
    return {{"communicating",known},{"first_contact_in_progress",pending},{"visible_contacts",known+pending}};
}
J ScopedCount(Ptr b,Id c,bool situations) {
    const auto db=situations?sdk::db::CSituation:sdk::db::CSector;
    const auto table=engine::OpenReferenceTable(b,db);
    if(!table.slots||table.capacity>65536)return nullptr;
    Id count{};
    for(Id index=0;index<table.capacity;++index){
        const auto object=table.At(index);
        if(!object)continue;
        Id owner{},id{};
        if(!Read(object+(situations?sdk::ent::CSituation::country:sdk::ent::CSector::owner),owner))return nullptr;
        if(owner!=c)continue;
        if(!Read(object+(situations?rt::CSituation_id:rt::CSector_id),id)||
           id==None||(id&rt::TPdxRef_index_mask)!=index)return nullptr;
        if(situations){
            std::uint8_t killed{};
            if(!Read(object+sdk::ent::CSituation::killed,killed)||killed>1)return nullptr;
            if(killed)continue;
        }
        ++count;
    }
    const auto end=engine::OpenReferenceTable(b,db);
    return end.slots==table.slots&&end.capacity==table.capacity?J(count):J(nullptr);
}
J FleetCounts(Ptr b,Ptr actor,Id c) {
    namespace field=sdk::ent::CFleet;
    const auto array=actor+sdk::ent::CCountryFleetsManager::owned_fleets;
    const auto size=Count(array);
    if(!size.is_number_integer()||size>65536)return nullptr;
    const auto data=Pointer(array+rt::CPdxArray_data);
    Id combatFleets{},constructor{},colonizer{},science{},transport{},other{},combat{},missing{},controlled{};
    bool complete=true,combatRead=true,absenceRead=true;
    std::set<Id> seen;
    for(Id i=0;i<size.get<Id>();++i){
        Id id{},owner{},controller{};
        if(!Read(data+i*0x20+sdk::ent::CCountryFleetsManager_SOwnedFleetEntry::fleet,id)||id==None||
           !seen.insert(id).second){complete=false;continue;}
        const auto obj=engine::Resolve(b,sdk::db::CFleet,rt::CFleet_id,id);
        std::uint8_t cls{};
        if(!obj||!Read(obj+0x44c,owner)||owner!=c||!Read(obj+0x448,controller)||
           !Read(obj+field::ship_class,cls)){complete=false;continue;}
        controlled+=controller==c;
        switch(cls){
        case 0:case 11:{
            ++combatFleets;
            const auto engaged=military::InCombat(obj);
            if(engaged)combat+=*engaged;else combatRead=false;
            break;
        }
        case 1:++constructor;break;
        case 2:++colonizer;break;
        case 3:++science;break;
        case 4:++transport;break;
        default:++other;continue;
        }
        const auto state=military::ReadAbsence(obj);
        if(state)missing+=state->active;else absenceRead=false;
    }
    if(size!=Count(array)||Pointer(array+rt::CPdxArray_data)!=data)return nullptr;
    const auto total=[&](Id n){return complete?J(n):J(nullptr);};
    return {{"readback_complete",complete},{"registry_count",size},{"controlled_count",total(controlled)},
        {"military_fleets_count",total(combatFleets)},{"military_in_combat",combatRead?total(combat):J(nullptr)},
        {"civilian_fleets_count",total(constructor+colonizer+science+transport)},{"science_ships_count",total(science)},
        {"construction_ships_count",total(constructor)},{"colony_ships_count",total(colonizer)},
        {"transport_fleets_count",total(transport)},{"other_fleet_classes_count",total(other)},
        {"mobile_fleets_mia",absenceRead?total(missing):J(nullptr)},{"count_unit","fleet"}};
}
} // namespace

J ReadNavalCapacity(Ptr image,Ptr country,Id id){
    if(!authority::Actor(image,id,country))return nullptr;
    std::int64_t cap{-1},used{},again{};
    const auto field=country+countryField::used_naval_capacity;
    if(!Read(field,used)||used<0)return nullptr;
    const bool valid=Capacity(image,country,&cap);
    auto row=Limits(field,valid?std::optional<std::int64_t>(cap):std::nullopt);
    if(!Read(field,again)||again!=used||!authority::Actor(image,id,country))return nullptr;
    row["capacity_source"]=valid?"native_country_naval_capacity":"native_capacity_unavailable";
    return row;
}

J ReadPlayerOverview(Ptr image,Ptr country,Id id,bool outliner) {
    if(!authority::Actor(image,id,country))return nullptr;
    const auto world=Pointer(image+sdk::glob::g_CurrentGameState);
    const auto idler=Pointer(image+sdk::glob::g_CurrentInGameIdler);
    Id hours{},after{};
    if(!world||!idler||!Read(world+rt::CGameState_date_hours,hours)||hours==None)return nullptr;
    J result=ReadEmpireSummary(country);
    const auto colonies=Count(country+countryField::owned_planets);
    std::int64_t bases{};
    const bool baseLimit=Read(country+countryField::starbase_capacity,bases)&&bases>=0;
    J stats={{"colonies",colonies},{"empire_size",result.value("empire_size_raw",J(nullptr))},
        {"starbases",Limits(country+countryField::starbase_capacity_used,baseLimit?std::optional<std::int64_t>(bases):std::nullopt)},
        {"naval_capacity",ReadNavalCapacity(image,country,id)}};
    const auto events=country+countryField::events;
    const auto traditions=country+countryField::last_picked_tradition;
    Id ruler{};std::uint8_t paused{};std::int32_t speed{};
    const bool clock=Read(idler+rt::CInGameIdler_paused,paused)&&paused<=1;
    const bool rate=Read(idler+rt::CInGameIdler_speed,speed)&&speed>=0&&speed<=4;
    const bool rulerKnown=Read(country+countryField::ruler,ruler)&&ruler!=None&&engine::Resolve(image,sdk::db::CLeader,rt::CLeader_id,ruler);
    result.update({{"country_id",id},{"in_game",true},{"game_hours",hours},{"stats",std::move(stats)},
        {"is_paused",clock?J(paused!=0):J(nullptr)},{"speed",rate?J(speed+1):J(nullptr)},{"clock_scope","shared_game_clock"},
        {"pause_reason",nullptr},{"pause_attribution","local_observer_windows_excluded"},
        {"situation_log",{{"anomalies_count",Count(events+sdk::ent::CCountryEventManager::anomalies)},
            {"special_projects_count",Count(events+sdk::ent::CCountryEventManager::special_project,true)}}},
        {"leaders",{{"owned_count",Count(country+countryField::owned_leaders)},{"ruler_id",rulerKnown?J(ruler):J(nullptr)}}},
        {"society",{{"adopted_trees",Count(traditions+0x10,true)},{"adopted_traditions",Count(traditions+0x28,true)},
            {"ascension_perks",Count(traditions+0x40,true)}}},
        {"detail_queries",J::array({J{{"method","get_status"},{"params",{{"attention",true}}}},
            J{{"method","get_status"},{"params",{{"outliner",true}}}},J{{"method","get_situations"}},
            J{{"method","get_economy"}},J{{"method","get_government"}},J{{"method","get_research"}}})}});
    if(outliner){
        result["situation_log"]["situations_count"]=ScopedCount(image,id,true);
        result["contacts"]=VisibleRelations(image,country,id);
        result["outliner"]={{"sectors_count",ScopedCount(image,id,false)},{"colonies_count",colonies},
            {"fleets",FleetCounts(image,country,id)},{"armies",armies::Summary(image,id)},
            {"detail_queries",J::array({J{{"method","get_galaxy"},{"params",{{"sectors",true}}}},
                J{{"method","get_colonies"}},J{{"method","get_fleets"},{"params",{{"role","military"}}}},
                J{{"method","get_fleets"},{"params",{{"role","civilian"}}}},J{{"method","get_armies"}},
                J{{"method","get_leaders"}},J{{"method","get_diplomacy"}}})}};
    }
    if(world!=Pointer(image+sdk::glob::g_CurrentGameState)||idler!=Pointer(image+sdk::glob::g_CurrentInGameIdler)||
       !Read(world+rt::CGameState_date_hours,after)||after!=hours||!authority::Actor(image,id,country))return nullptr;
    return result;
}

}
