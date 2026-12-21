// Adapted from Stellaris MCP's OutlinerManager (MIT). Rebind names, dates
// and each collection to the supplied empire and its live typed carrier.
#include "domains/colony_statistics.hpp"
#include "domains/government.hpp"
#include "sdk/access.hpp"
#include "sdk/semantics.hpp"
#include <algorithm>
#include <cstdio>
#include <map>
#include <set>

namespace ai_player::colony_statistics {
namespace {
using J=nlohmann::json;
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using engine::Pointer;
using engine::Read;
using engine::Resolve;
using engine::InvalidId;
using construction::Planet;
namespace ent=sdk::ent;
namespace rt=sdk::rt;
namespace db=sdk::db;
namespace colony=ent::CColony;
namespace carrier=ent::CColonyCarrier;

J text(std::string value){return value.empty()?J(nullptr):J(std::move(value));}
J value(Ptr addr){
    std::int32_t n{};
    return Read(addr,n)?J(n):J(nullptr);
}
J fixed(Ptr addr){
    std::int64_t raw{};
    return Read(addr,raw)?J(double(raw)/100000.0):J(nullptr);
}
J date(Ptr addr){
    constexpr Id firstHour=0x029c55c0;
    Id hours{};
    if(!Read(addr,hours)||hours<firstHour||hours==InvalidId)return nullptr;
    const auto days=(hours-firstHour)/24;
    char value[32]{};
    std::snprintf(value,sizeof(value),"%04u.%02u.%02u",days/360,(days%360)/30+1,days%30+1);
    return value;
}
bool habitability(Ptr b,Ptr species,Ptr host,Ptr country,Ptr type,std::int64_t& result)noexcept{
    const auto fn=b+sdk::fn::NHabitability_CalcHabitability;
    if(!species||!host||!country||!type||Pointer(fn)!=0x74894808245C8948ULL)return false;
    using Measure=std::int64_t*(*)(std::int64_t*,Ptr,Ptr,Ptr,Ptr,Ptr,Ptr);
    __try{
        return reinterpret_cast<Measure>(fn)(&result,species,host,country,type,0,0)==&result&&result>=0&&result!=UINT32_MAX;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
J habitabilityPercent(Ptr b,const Planet& p,Ptr species){
    std::int64_t raw{};
    const auto type=Pointer(p.carrier+carrier::planet_class);
    return habitability(b,species,p.carrier,p.country,type,raw)?J(double(raw)/1000.0):J(nullptr);
}
struct SpeciesRow {Id count{},enslaved{},species{};};
static_assert(sizeof(SpeciesRow)==12);
struct Population {
    std::map<Id,SpeciesRow> bySpecies;
    std::uint64_t total{},enslaved{};
    bool open(Ptr c){
        // CColony::SSpeciesInformation::CSerializer EDE2F0 writes count
        // followed by enslaved count. The full species handle follows both.
        const auto array=c+0x10e0;
        Id n{},cap{};
        const auto data=Pointer(array+rt::CPdxArray_data);
        if(!Read(array+rt::CPdxArray_count,n)||n>65536||
           (n&&(!data||!Read(array+0x10,cap)||cap<n)))return false;
        for(Id i=0;i<n;++i){
            SpeciesRow entry{};
            if(!Read(data+i*sizeof(entry),entry)||entry.species==InvalidId||entry.count>INT32_MAX||
               entry.enslaved>entry.count||!bySpecies.emplace(entry.species,entry).second)return false;
            total+=entry.count;
            enslaved+=entry.enslaved;
        }
        Id after{};
        return Pointer(array+rt::CPdxArray_data)==data&&Read(array+rt::CPdxArray_count,after)&&after==n;
    }
};

// SMonthlyGrowthData::Write F8F090 uses two different robin-hood maps.
// F903A0 advances 0x48 for TPdxRef<CSpecies> rows. B141A0 advances 0x40
// for category strings. Include the displacement tail after the mask.
template<class Visitor>
bool buckets(Ptr table,Id stride,Id max,Visitor visit){
    Id n{},mask{};
    std::uint8_t tail{};
    if(!Read(table+16,n)||n>max)return false;
    if(!n)return true;
    const auto data=Pointer(table+8);
    if(!data||!Read(table+20,mask)||mask>262143||!Read(table+24,tail)||n>mask+tail+1)return false;
    Id found{};
    for(Id i=0;i<=mask+tail&&found<n;++i){
        auto cell=data+i*stride;
        std::uint8_t used{};
        if(!Read(cell+4,used))return false;
        if(!used)continue;
        if(used==0xff||!visit(cell))return false;
        ++found;
    }
    Id after{};
    return found==n&&Read(table+16,after)&&after==n&&Pointer(table+8)==data;
}
J categories(Ptr table){
    J result=J::object();
    bool ok=buckets(table,0x40,128,[&](Ptr cell){
        auto key=engine::String(cell+0x18);
        std::int32_t amount{};
        if(key.empty()||result.contains(key)||!Read(cell+0x38,amount))return false;
        result[key]=amount;
        return true;
    });
    return ok?result:J(nullptr);
}
struct Growth {
    std::int32_t start{},change{};
    Ptr categories{};
};
bool speciesHistory(Ptr sample,std::map<Id,Growth>& records){
    return buckets(sample+0x18,0x48,65536,[&](Ptr cell){
        Id species{};
        Growth g;
        // F90BEF copies the two signed counters serialized by F8ECE0.
        g.categories=cell+0x28;
        return Read(cell+8,species)&&species!=InvalidId&&Read(cell+0x20,g.start)&&
            Read(cell+0x24,g.change)&&records.emplace(species,g).second;
    });
}
J monthly(Ptr sample,bool detail){
    J result={{"month_start_size",value(sample+0x10)},{"net_change",value(sample+0x14)}};
    if(detail)result["categories"]=categories(sample+0x38);
    return result;
}
}

void Describe(Ptr b,const Planet& p,bool detail,J& row){
    const auto c=p.colony;
    Population pop;
    const bool valid=pop.open(c);
    row["species_population"]=nullptr;
    row["population"]=valid?J(pop.total):J(nullptr);
    row["enslaved_population"]=valid?J(pop.enslaved):J(nullptr);
    row["species_population_count"]=valid?J(pop.bySpecies.size()):J(nullptr);
    const auto preview=detail?32u:8u;
    row["species_population_complete"]=valid&&pop.bySpecies.size()<=preview;
    if(valid){
        auto rows=J::array();
        for(const auto& [id,v]:pop.bySpecies){
            if(rows.size()==preview)break;
            rows.push_back({{"species_id",id},{"population",v.count},{"enslaved",v.enslaved}});
        }
        row["species_population"]=std::move(rows);
    }
    if(detail||!valid||pop.bySpecies.size()>preview)
        row["demographics_page"]={{"management",true},{"section","demographics"},{"colony_id",p.colony_id}};
    row["ascension_tier"]=value(c+colony::ascension_tier);
    row["designation_key"]=row.at("designation");
    row["last_month_net_change"]=value(c+colony::last_month_growth_data+0x14);
    if(!detail)return;
    if(row.at("designation_key").is_string())row["designation_name"]=text(engine::Localize(b,row.at("designation_key").get<std::string>()));
    row["colony_date"]=date(p.carrier+carrier::colonize_date);
    row["designation_changed_date"]=date(c+colony::manual_designation_changed_date);
    row["housing"]=fixed(c+colony::total_housing);
    row["housing_used"]=fixed(c+colony::housing_usage);
    row["amenities"]=fixed(c+colony::amenities);
    row["amenities_used"]=fixed(c+colony::amenities_usage);
    row["sapient_population"]=value(c+colony::num_sapient_pops);
    row["civilian_population"]=value(c+colony::civilian);
    row["pop_group_count"]=value(c+colony::pop_groups+rt::CPdxArray_count);
    row["district_count"]=value(c+colony::districts);
    row["stationed_army_count"]=value(c+colony::army+rt::CPdxArray_count);
    row["last_month_population"]=monthly(c+colony::last_month_growth_data,true);
    row["current_month_population"]=monthly(c+colony::current_month_growth_data,true);
    Id founder{};
    if(Read(p.country+ent::CCountry::founder_species_ref,founder)&&founder!=InvalidId){
        const auto species=Resolve(b,db::CSpecies,rt::CSpecies_id,founder);
        row["habitability_species_id"]=founder;
        row["habitability_percent"]=habitabilityPercent(b,p,species);
    }
    if(row.at("system_id").is_number_integer()){
        auto system=Resolve(b,db::CGalacticObject,rt::CGalacticObject_id,row.at("system_id").get<Id>());
        row["system_name"]=system?text(engine::PersistentName(b,system+ent::CGalacticObject::name)):J(nullptr);
    }
    row["governor"]=nullptr;
    if(row.at("governor_id").is_number_integer()){
        const auto governor=row.at("governor_id").get<Id>();
        row["governor"]=ColonyGovernor(b,p.country_id,governor);
        row["governor_page"]={{"leader_id",governor}};
    }
}

J Demographics(Ptr b,const Planet& p,bool current,Id species,Id offset,Id limit){
    Population pop;
    if(!pop.open(p.colony))return {{"available",false},{"reason","colony_species_population_unreadable"}};
    auto sample=p.colony+(current?colony::current_month_growth_data:colony::last_month_growth_data);
    auto totals=monthly(sample,true);
    std::map<Id,Growth> growth;
    const bool detail=species!=InvalidId,history=speciesHistory(sample,growth);
    if(!history)growth.clear();
    std::set<Id> roster;
    for(auto& [id,_]:pop.bySpecies)if(!detail||species==id)roster.insert(id);
    for(auto& [id,_]:growth)if(!detail||species==id)roster.insert(id);
    if(detail&&roster.empty())return {{"available",false},{"reason",history?"species_not_in_colony_or_period":"monthly_species_unavailable"}};
    Id index{},gaps{};
    J rows=J::array();
    for(auto id:roster){
        if(index++<offset)continue;
        if(rows.size()>=limit)break;
        const auto present=pop.bySpecies.find(id);
        const auto count=present!=pop.bySpecies.end()?present->second.count:0;
        J row={{"species_id",id},{"colony_id",p.colony_id},{"population",count},
            {"currently_present",present!=pop.bySpecies.end()},{"month_start_size",nullptr},{"net_change",nullptr},
            {"share_percent",pop.total?J(100.0*count/pop.total):J(nullptr)}};
        if(present!=pop.bySpecies.end()){
            row["enslaved"]=present->second.enslaved;
            auto object=Resolve(b,db::CSpecies,rt::CSpecies_id,id);
            if(object){
                row["species_name"]=text(engine::PersistentName(b,object+ent::CSpecies::name));
                row["portrait"]=text(engine::String(object+ent::CSpecies::portrait));
                row["habitability_percent"]=habitabilityPercent(b,p,object);
            }else ++gaps;
        }
        if(auto it=growth.find(id);it!=growth.end()){
            row["month_start_size"]=it->second.start;
            row["net_change"]=it->second.change;
            if(detail){
                row["categories"]=categories(it->second.categories);
                if(row.at("categories").is_null())++gaps;
            }
        }
        rows.push_back(std::move(row));
    }
    auto now=construction::RevalidateColony(b,p.country_id,p.colony_id,p.owned_slot);
    if(!now.reason.empty()||now.target.colony!=p.colony||now.target.carrier!=p.carrier)
        return {{"available",false},{"reason","colony_scope_changed"}};
    auto total=roster.size();
    const bool complete=history&&!gaps&&!totals.at("net_change").is_null()&&!totals.at("categories").is_null();
    return {{"section","demographics"},{"available",true},{"country_id",p.country_id},{"colony_id",p.colony_id},
        {"planet_id",p.planet_id},{"population",pop.total},{"enslaved_population",pop.enslaved},
        {"period",current?"current":"last"},{"monthly_population",std::move(totals)},{"species_history_readable",history},
        {"readback_complete",complete},{"unreadable_targets",gaps},{"count_scope","resident_or_recorded_species"},
        {"total_count",total},{"offset",offset},{"limit",limit},{"rows",std::move(rows)},
        {"next_offset",offset<total&&total-offset>limit?J(offset+limit):J(nullptr)}};
}
} // namespace ai_player::colony_statistics
