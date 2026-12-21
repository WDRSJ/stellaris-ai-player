#pragma once
#include "core/authority.hpp"
#include "domains/military.hpp"
#include <set>

namespace ai_player::fleet_contact {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using engine::Pointer;
using engine::Read;
using engine::Resolve;
using engine::InvalidId;
using namespace sdk::ent;
using Ids=std::set<Id>;
constexpr Ptr NativeVisible=0x7e71c0, NativeHostile=0x7d4080, FleetHostileOverride=0xda5120;

inline bool VisibilityProfile(Ptr b){
    return b&&Pointer(b+NativeVisible)==0x74894808245c8948ULL&&
        Pointer(b+NativeHostile)==0x57565518245c8948ULL&&Pointer(b+FleetHostileOverride)==0x83485708245c8948ULL;
}

inline bool Visible(Ptr b,Ptr actor,Ptr fleet) noexcept {
    // The country sensor update at 7E5F98 and the follow-order validator at
    // E09F58 use this same ship-count, native visibility and cloak predicate.
    if(!VisibilityProfile(b)||!actor||!fleet)return false;
    __try { return reinterpret_cast<bool(*)(Ptr,Ptr,std::uint8_t)>(b+NativeVisible)(actor,fleet,0); }
    __except(EXCEPTION_EXECUTE_HANDLER){ return false; }
}

inline std::optional<Ids> Sensors(Ptr b,Id country,Id selected=InvalidId){
    const auto actor=Resolve(b,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    if(!VisibilityProfile(b)||!authority::Actor(b,country,actor))return {};
    // 7E5F4C/7E5F53 use a 4-byte full fleet reference from this CPdxArray.
    const auto refs=actor+CCountry::sensor_range_fleets;
    const auto data=Pointer(refs+sdk::rt::CPdxArray_data);
    Id n{},after{};
    if(!Read(refs+sdk::rt::CPdxArray_count,n)||n>65536||(n&&!data))return {};
    Ids out;
    for(Id i=0;i<n;++i){
        Id id{};
        if(!Read(data+i*sizeof(Id),id))return {};
        if(selected!=InvalidId&&id!=selected)continue;
        const auto fleet=Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,id);
        if(Visible(b,actor,fleet))out.insert(id);
    }
    if(!authority::Actor(b,country,actor)||Pointer(refs+sdk::rt::CPdxArray_data)!=data||
       !Read(refs+sdk::rt::CPdxArray_count,after)||after!=n)return {};
    return out;
}
// E950DA/E950E6 and E95135: the owned fleet's combat manager keeps
// CFleetCombatant entries with stride 0x10. Never enumerate foreign fleets.
inline std::optional<Ids> Local(Ptr b,Id c,Id f) {
    if (!authority::OwnFleet(b,c,f)) return {};
    const auto fleet=Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,f);
    const auto list=fleet+0x798+CFleetCombatManager::in_combat_with;
    const auto data=Pointer(list);
    Id count{},size{};
    if (!fleet || !Read(list+12,count) || count>4096 || (count && !data)) return {};
    Ids result;
    for (Id i=0;i<count;++i) {
        Id enemy{};
        const auto row=data+0x10*i;
        if (!Read(row+CFleetCombatant::fleet,enemy) || enemy==InvalidId || enemy==f ||
            !result.insert(enemy).second) return {};
    }
    if (Pointer(list)!=data || !Read(list+12,size) || size!=count || !authority::OwnFleet(b,c,f)) return {};
    return result;
}
inline bool LegalHostility(Ptr b,Ptr actor,Ptr opponent,Ptr source,Ptr target) noexcept {
    __try {
        // E0A091 checks fleet-specific hostile scenarios, then E0A11B
        // checks the controlling countries' native attack permissions.
        return (source&&reinterpret_cast<bool(*)(Ptr,Ptr)>(b+FleetHostileOverride)(source,target))||
            reinterpret_cast<bool(*)(Ptr,Ptr,void*)>(b+NativeHostile)(actor,opponent,nullptr);
    } __except(EXCEPTION_EXECUTE_HANDLER){ return false; }
}

// Negating an unreadable hostility predicate would expose an unknown fleet
// as a friendly target. Only a complete native check can classify a contact.
inline bool NonHostile(Ptr b,Ptr actor,Ptr opponent,Ptr source,Ptr target) noexcept {
    if(!VisibilityProfile(b)||!actor||!opponent||!target)return false;
    __try {
        return (!source||!reinterpret_cast<bool(*)(Ptr,Ptr)>(b+FleetHostileOverride)(source,target))&&
            !reinterpret_cast<bool(*)(Ptr,Ptr,void*)>(b+NativeHostile)(actor,opponent,nullptr);
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
inline bool FollowTarget(Ptr b,Id c,Id id,Ptr source=0){
    const auto actor=Resolve(b,sdk::db::CCountry,sdk::rt::CCountry_id,c);
    const auto target=Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,id);
    if(!target||source==target||!authority::Actor(b,c,actor)||!Visible(b,actor,target))return false;
    Id controller{};
    if(!Read(target+0x448,controller)||controller==InvalidId)return false;
    if(controller==c)return authority::OwnFleet(b,c,id);
    const auto other=Resolve(b,sdk::db::CCountry,sdk::rt::CCountry_id,controller);
    return other&&NonHostile(b,actor,other,source,target);
}
inline bool HostileTarget(Ptr b,Id c,Id enemy,Ptr source=0) {
    const auto actor=Resolve(b,sdk::db::CCountry,sdk::rt::CCountry_id,c);
    if (!authority::Actor(b,c,actor)) return false;
    const auto fleet=Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,enemy);
    Id controller{};
    if(!Visible(b,actor,fleet)||!Read(fleet+0x448,controller)||controller==c)return false;
    const auto opponent=Resolve(b,sdk::db::CCountry,sdk::rt::CCountry_id,controller);
    return opponent&&LegalHostility(b,actor,opponent,source,fleet);
}
}
