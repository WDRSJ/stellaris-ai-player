#pragma once

#include "core/authority.hpp"
#include "domains/colony_resolver.hpp"

#include <cstdint>
#include <map>
#include <set>
#include <vector>

// Keep the species UI, rights command and project quote on the same full
// colony/group references. Census covers the actor's own colonies only.
// The species browser obtains the game's contact-filtered list separately.
namespace ai_player::species_scope {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using Counts=std::map<Id,std::uint64_t>;
namespace country=sdk::ent::CCountry;
namespace group=sdk::ent::CPopGroup;
namespace module=sdk::ent::CSpeciesRightsModule;

// One species tab, valid for the current sample. The local player in the
// GUI can differ from the authorized actor, so only call functions taking
// the actor explicitly. Full references are the keys, including ID zero.
struct Browser {
    struct Entry {
        Id root{engine::InvalidId};
        Id population{};
        bool owned{},listedRoot{},built{},isTemplate{};
    };
    std::map<Id,Entry> entries;
    Id founder{engine::InvalidId},built{engine::InvalidId};
    bool read(Ptr image,Ptr actor,Id c,bool galaxy);
};
struct DefaultTemplate {
    Ptr object{};
    Id family{engine::InvalidId},current{engine::InvalidId};
    bool read(Ptr image,Ptr actor,Id c,Id target)noexcept;
    static bool profile(Ptr image)noexcept;
    static int check(Ptr image,Id c,Id target)noexcept;
};

static_assert(group::key+sdk::ent::SPopGroupKey::species==0x198&&group::size==0x3D0&&
    sdk::ent::CColony::pop_groups==0x18&&module::species_rights==0x280);

// 0xBDB980 sums group.size for the exact species reference. Validate every
// backlink, avoid counting duplicate/pending records and never synthesize
// zero from an incomplete group list.
inline bool Population(Ptr image,const construction::Planet& p,Counts& totals){
    if(!p.colony||p.colony_id==engine::InvalidId)return false;
    const auto address=p.colony+sdk::ent::CColony::pop_groups;
    const auto refs=engine::Pointer(address+sdk::rt::CPdxArray_data);
    Id n{},again{};
    if(!engine::Read(address+sdk::rt::CPdxArray_count,n)||n>16384||(n&&!refs))return false;
    std::set<Id> seen;
    Counts counts;
    for(Id i=0;i<n;++i){
        Id id{},owner{},speciesId{};
        std::uint16_t flags{};
        std::int32_t amount{};
        if(!engine::Read(refs+i*sizeof(Id),id)||id==engine::InvalidId||!seen.insert(id).second)return false;
        const auto object=engine::Resolve(image,sdk::db::CPopGroup,sdk::rt::CPopGroup_id,id);
        if(!object||!engine::Read(object+group::planet,owner)||owner!=p.colony_id||
           !engine::Read(object+0x188,flags)||(flags&1)||
           !engine::Read(object+group::key+sdk::ent::SPopGroupKey::species,speciesId)||
           speciesId==engine::InvalidId||!engine::Read(object+group::size,amount)||amount<0)return false;
        if(amount>0)counts[speciesId]+=static_cast<Id>(amount);
    }
    if(refs!=engine::Pointer(address+sdk::rt::CPdxArray_data)||
       !engine::Read(address+sdk::rt::CPdxArray_count,again)||again!=n)return false;
    totals.swap(counts);
    return true;
}

// CSpeciesRightsModule serializes its own explicit configurations using
// 0x8D7E03..0x8D835D. The list is a sparse table, not a CPdxArray. Each
// occupied slot has a full key at +8 and an embedded configuration at +10.
// 0x8D9AD0..0x8D9B76 independently confirms the stride and sentinel.
inline bool Explicit(Ptr image,Ptr actor,std::set<Id>& records){
    if(engine::Pointer(image+0x8D7E03)!=0x4800000280978B48ULL||
       engine::Pointer(image+0x8D7E20)!=0x8B000002908FB60FULL||
       engine::Pointer(image+0x8D9AD0)!=0xB60FD18B4C10528BULL||
       engine::Pointer(image+0x8D9B6B)!=0x83480574FF047880ULL)return false;
    const auto rights=engine::Pointer(actor+sdk::rt::CCountry_species_rights_module);
    if(!rights||engine::Pointer(rights+0x10)!=actor)return false;
    const auto table=rights+module::species_rights;
    const auto data=engine::Pointer(table);
    Id size{},mask{},after{};
    std::uint8_t extra{},last{};
    if(!engine::Read(table+8,size)||size>65536||!engine::Read(table+12,mask)||!engine::Read(table+16,extra))return false;
    if(size&&(!data||mask>262143||size>mask+1u+extra))return false;
    std::set<Id> ids;
    if(size)for(Id i=0;i<mask+1u+extra;++i){
        const auto row=data+0xD8ull*i;
        std::uint8_t used{};
        Id ref{};
        if(!engine::Read(row+4,used))return false;
        if(!used)continue;
        if(used==0xFF||!engine::Read(row+8,ref)||ref==engine::InvalidId||!ids.insert(ref).second)return false;
    }
    if(size!=ids.size()||engine::Pointer(actor+sdk::rt::CCountry_species_rights_module)!=rights||
       engine::Pointer(table)!=data||!engine::Read(table+8,after)||size!=after||!engine::Read(table+12,after)||
       mask!=after||!engine::Read(table+16,last)||extra!=last)return false;
    records.swap(ids);
    return true;
}

struct Census {
    Id founder{engine::InvalidId},unreadable{};
    bool populationComplete{},rightsComplete{};
    std::set<Id> ids,records;
    Counts totals;
    std::map<Id,Id> colonies;
    struct Location {Id colony{};std::uint64_t amount{};};
    std::vector<Location> locations;

    bool read(Ptr image,Id c,Id focus=engine::InvalidId,bool includeRecords=true){
        const auto actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,c);
        if(!actor||!engine::Read(actor+country::founder_species_ref,founder))return false;
        if(founder!=engine::InvalidId)ids.insert(founder);
        if(includeRecords){
            rightsComplete=Explicit(image,actor,records);
            ids.insert(records.begin(),records.end());
            if(!rightsComplete)++unreadable;
        }
        const auto list=construction::OwnedColonies(image,c);
        populationComplete=list.readable;
        if(!list.readable)++unreadable;
        for(const auto& entry:list.entries){
            Counts counts;
            if(!entry.reason.empty()||entry.target.country!=actor||entry.target.country_id!=c||
               !Population(image,entry.target,counts)){
                ++unreadable;populationComplete=false;continue;
            }
            for(const auto& [sid,n]:counts){
                ids.insert(sid);
                totals[sid]+=n;
                ++colonies[sid];
                if(sid==focus)locations.push_back({entry.target.colony_id,n});
            }
        }
        Id current{};
        return engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,c)==actor&&
            engine::Read(actor+country::founder_species_ref,current)&&current==founder;
    }
};
} // namespace ai_player::species_scope
