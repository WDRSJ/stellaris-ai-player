#pragma once

#include "core/authority.hpp"
#include "domains/colony_resolver.hpp"
#include "domains/space.hpp"
#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace ai_player::sectors {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;
using engine::Pointer;
using engine::Read;
using engine::Resolve;
constexpr auto Missing=engine::InvalidId;
namespace field=sdk::ent::CSector;
namespace rt=sdk::rt;

// The outliner reference from Stellaris MCP (MIT) uses the sector table and
// the native colony membership list. Preserve complete reference generations.
inline std::optional<std::vector<Id>> Refs(Ptr at){
    const auto data=Pointer(at);
    Id count{},after{};
    if(!Read(at+12,count)||count>65536||(count&&!data))return {};
    std::vector<Id> out(count);
    if((count&&!engine::Copy(out.data(),data,count*sizeof(Id)))||
       Pointer(at)!=data||!Read(at+12,after)||after!=count)return {};
    return out;
}
// CSetAutomatedDevelopmentCommand (4.6.2, 78384E -> 783A89..783ACA)
// writes CColony+10A8 for range=0. Sector-wide and empire-wide modes
// iterate additional colonies and must never masquerade as a local order.
inline constexpr auto Automation=sdk::ent::CColony::automation+0x28;
static_assert(sdk::kExeTimestamp==0x6B12A621 && Automation==0x10A8);
inline std::optional<bool> Flag(Ptr object,std::ptrdiff_t fieldOffset){
    std::uint8_t bit{};
    if(!object||!Read(object+fieldOffset,bit)||bit>1)return {};
    return bit!=0;
}
inline J Boolean(std::optional<bool> flag){return flag?J(*flag):J(nullptr);}
inline J Page(Ptr image,Ptr actor,Id country,Id exact,bool unassigned,Id offset,Id limit){
    if(!authority::Actor(image,country,actor))return nullptr;
    const auto table=engine::OpenReferenceTable(image,sdk::db::CSector);
    if(!table.slots||table.capacity>65536)return nullptr;
    const auto owned=construction::OwnedColonies(image,country);
    if(!owned.readable)return nullptr;
    std::map<Id,construction::Planet> colonies;
    bool readable=true;
    for(const auto& row:owned.entries){
        if(row.target.colony_id==Missing||!row.target.colony){readable=false;continue;}
        if(!colonies.emplace(row.target.colony_id,row.target).second)readable=false;
    }
    std::set<Id> assigned;
    J rows=J::array(),detail=nullptr;
    Id visited{},next{};
    const auto colonize=[](const construction::Planet& colony){
        return J{{"colony_id",colony.colony_id},{"planet_id",colony.planet_id},{"carrier_id",colony.carrier_id},
            {"carrier_type",colony.ship?"ship":"planet"},{"colony_automation",Boolean(Flag(colony.colony,Automation))}};
    };
    auto add=[&](Id id,Ptr sector){
        auto residents=Refs(sector+0x158);
        auto systems=Refs(sector+field::systems+rt::CPdxArray_data);
        if(!residents||!systems)readable=false;
        std::vector<Id> covered;
        if(residents){
            std::set<Id> distinct;
            for(const auto ref:*residents)if(colonies.contains(ref)){
                if(!distinct.insert(ref).second||!assigned.insert(ref).second)readable=false;
                else covered.push_back(ref);
            }
        }
        if(unassigned||(exact!=Missing&&id!=exact))return;
        const auto index=visited++;
        if(exact==Missing&&(index<offset||rows.size()>=limit))return;
        Id capital=Missing;
        Read(sector+field::local_capital,capital);
        const auto type=engine::DefinitionKey(Pointer(sector+field::type));
        J row={{"sector_id",id},{"name",engine::PersistentName(image,sector+field::name)},
            {"auto_expand",Boolean(Flag(sector,field::auto_expand))},
            {"capital_planet_id",colonies.contains(capital)?J(colonies.at(capital).planet_id):J(nullptr)},
            {"type",type},{"is_core",type=="core_sector"},{"capital_colony_id",colonies.contains(capital)?J(capital):J(nullptr)},
            {"colony_count",residents?J(covered.size()):J(nullptr)},
            {"system_count",systems?J(systems->size()):J(nullptr)},{"unassigned",false}};
        if(exact!=Missing){
            const auto stop=std::min<std::size_t>(covered.size(),std::size_t(offset)+limit);
            auto members=J::array(),known=J::array();
            for(std::size_t i=offset;i<stop;++i)members.push_back(colonize(colonies.at(covered[i])));
            if(systems){
                const auto stopSystems=std::min<std::size_t>(systems->size(),std::size_t(offset)+limit);
                for(std::size_t i=offset;i<stopSystems;++i){
                    auto system=systems->at(i);
                    if(space::ReadSurveyState(image,country,system).known)known.push_back(system);
                    else readable=false;
                }
                next=std::max(stop,stopSystems);
            }else next=stop;
            row["colonies"]=std::move(members);
            row["known_system_ids"]=std::move(known);
            row["next_offset"]=next<std::max(covered.size(),systems?systems->size():0u)?J(next):J(nullptr);
            detail=std::move(row);
        }else rows.push_back(std::move(row));
    };
    for(Id i=0;i<table.capacity;++i){
        const auto sector=table.At(i);
        if(!sector)continue;
        Id id{},owner{};
        if(!Read(sector+field::owner,owner)){readable=false;continue;}
        if(owner!=country)continue;
        if(!Read(sector+rt::CSector_id,id)||id==Missing||Resolve(image,sdk::db::CSector,rt::CSector_id,id)!=sector){
            readable=false;continue;
        }
        add(id,sector);
    }
    if(readable&&exact==Missing){
        std::vector<Id> frontier;
        for(const auto& [id,_]:colonies)if(!assigned.contains(id))frontier.push_back(id);
        if(unassigned){
            auto entries=J::array();
            const auto end=std::min<std::size_t>(frontier.size(),std::size_t(offset)+limit);
            for(std::size_t i=offset;i<end;++i)entries.push_back(colonize(colonies.at(frontier[i])));
            detail={{"sector_id",nullptr},{"unassigned",true},{"colonies",std::move(entries)},{"colony_count",frontier.size()},
                {"next_offset",end<frontier.size()?J(end):J(nullptr)}};
        }else if(!frontier.empty()){
            const auto index=visited++;
            if(index>=offset&&rows.size()<limit)
                rows.push_back({{"sector_id",nullptr},{"unassigned",true},{"colony_count",frontier.size()}});
        }
    }
    const auto after=engine::OpenReferenceTable(image,sdk::db::CSector);
    if(!authority::Actor(image,country,actor)||after.slots!=table.slots||after.capacity!=table.capacity)return nullptr;
    if(exact!=Missing||unassigned)return {{"sector",detail},{"readback_complete",readable},
        {"next_offset",detail.is_object()?detail.at("next_offset"):J(nullptr)}};
    next=std::min(offset,visited)+static_cast<Id>(rows.size());
    return {{"sectors",std::move(rows)},{"total_count",visited},{"readback_complete",readable},
        {"next_offset",next<visited?J(next):J(nullptr)}};
}
}
