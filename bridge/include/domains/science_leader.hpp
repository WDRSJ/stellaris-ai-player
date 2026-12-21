#pragma once
#include "core/p0_effects.hpp"
#include "domains/science_identity.hpp"
#include "domains/space.hpp"
#include "domains/fleet_native.hpp"
#include <functional>

namespace ai_player::science_leader {
using Json=nlohmann::json;
using Guard=std::function<bool()>;
struct Command {
    Ptr vft,header[3];
    Id leader;
    std::uint8_t location,padding[3];
    Id kind,target,aux;
    std::uint8_t reset,tail[3];
};
static_assert(sizeof(Command)==cmd::kSize && offsetof(Command,leader)==cmd::leader &&
    offsetof(Command,location)==cmd::location && offsetof(Command,reset)==cmd::reset_cooldown);
struct Native {
    Command* (*make)();
    bool (*validate)(Command*,void*);
    void (*execute)(Command*);
    Ptr (*destroy)(Command*,unsigned);
};
inline bool Profile(Ptr b) {
    auto table=b+cmd::kVtableRva;
    return DefaultKind(b).has_value() && Pointer(table)==b+0x781640 &&
        Pointer(table+64)==b+0x1ED5A60 && Pointer(table+72)==b+0x1ED59F0 &&
        Pointer(b+cmd::kFactoryRva)==0x000038b928ec8348ULL &&
        Pointer(b+0xD02B65)==0x28c48348013440c6ULL &&
        Pointer(b+0x1ED5A60)==0x6c894810245c8948ULL &&
        m56::effects::entry(b,0x1ED59F0,0x5d158b4838ec8348ULL) &&
        Pointer(b+0x1ED5B52)==0x74C084FEBF4BA9E8ULL;
}
inline Ptr HiredScientist(Ptr b,Ptr country,Id c,LeaderId id) {
    if (!authority::Actor(b,c,country)) return 0;
    auto leader=Resolve(b,sdk::db::CLeader,sdk::rt::CLeader_id,id.value);
    auto type=leader?Pointer(leader+sdk::ent::CLeader::class_):0;
    Id flags{},owner{},count{},n{};
    if (!type || !Read(type+0x1A8,flags) || !(flags&16) ||
        !Read(leader+sdk::ent::CLeader::country,owner) || owner!=c) return 0;
    const auto array=country+sdk::ent::CCountry::owned_leaders;
    auto list=Pointer(array+sdk::rt::CPdxArray_data);
    if (!list || !Read(array+sdk::rt::CPdxArray_count,count) || count>65536) return 0;
    unsigned seen=0;
    for (Id i=0;i<count;++i) {
        Id current{};
        if (!Read(list+i*4,current)) return 0;
        seen+=current==id.value;
    }
    return seen==1 && Read(array+sdk::rt::CPdxArray_count,n) && n==count &&
        list==Pointer(array+sdk::rt::CPdxArray_data)?leader:0;
}
struct Transaction {
    const Native& api;
    Command* p{};
    ~Transaction() noexcept {
        __try {if (p) api.destroy(p,1);} __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    bool Matches(Ptr table,LeaderId who,ShipId where,Id kind) const noexcept {
        __try {
            return p && p->vft==table && Id(p->header[0])==InvalidId && p->leader==who.value &&
                p->location==2 && p->kind==kind && p->target==where.value && p->reset==1 && !p->aux;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Prepare(Ptr table,LeaderId who,ShipId where,Id kind,bool& valid) noexcept {
        __try {
            p=api.make();
            if (!p || p->vft!=table || p->leader!=InvalidId || p->location!=0 ||
                p->kind!=kind || p->target!=InvalidId || p->reset!=1 || p->aux) return false;
            p->leader=who.value;
            p->location=2;
            p->target=where.value; // preserve native kind and cooldown
            valid=api.validate(p,nullptr);
            return Matches(table,who,where,kind);
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Execute() noexcept {
        __try {api.execute(p);return true;} __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
template<class FleetReader>
Json Try(const Native& api,Ptr b,Id c,FleetId fleet,LeaderId leader,const Guard& live,FleetReader read,Ptr* detach=nullptr) {
    Json receipt={{"action","assign_scientist"},{"country_id",c},{"fleet_id",fleet.value},
        {"leader_id",leader.value},{"mp_supported",false},{"submitted",false},{"readback_confirmed",false}};
    auto deny=[&](const char* reason,const char* status="unavailable_action") {
        receipt.update({{"status",status},{"reason",reason}});
        return receipt;
    };
    const auto kind=DefaultKind(b);
    if (!kind || !live || !live()) return deny("assignment_scope_unverified");
    auto before=First(b,c,fleet);
    if (!before) return deny("first_ship_unresolved_refresh_fleet");
    receipt["ship_id"]=before->ship.value;
    const auto country=Resolve(b,sdk::db::CCountry,sdk::rt::CCountry_id,c);
    auto who=HiredScientist(b,country,c,leader);
    if (!who) return deny("owned_hired_scientist_required","invalid_target");
    auto check=[&](bool assigned) {
        if (!live() || HiredScientist(b,country,c,leader)!=who) return false;
        auto f=read(b,c,fleet.value);
        auto m=First(b,c,fleet);
        if (!m || m->ship.value!=before->ship.value || m->object!=before->object ||
            !f.readable || !f.controlled || !f.owned || !f.science || f.country!=country ||
            f.ship!=m->object || f.ship_id!=m->ship.value || f.fleet_id!=fleet.value ||
            !f.leader_readable || !live()) return false;
        if (assigned) return f.has_leader && f.leader_id==leader.value && f.scientist &&
            Located(b,who,*m,leader);
        std::uint8_t type{};
        return f.orders_readable && f.idle && !f.in_ftl && !f.has_leader &&
            m->leader.value==InvalidId && Read(who+sdk::ent::CLeader::location,type) && !type;
    };
    if (check(true)) {
        receipt.update({{"status","ok"},{"already_assigned",true},{"readback_confirmed",true}});
        return receipt;
    }
    if (!check(false)) return deny("idle_unstaffed_science_fleet_and_unassigned_scientist_required","invalid_target");
    Transaction action{api};
    bool valid{};
    if (!action.Prepare(b+cmd::kVtableRva,leader,before->ship,*kind,valid))
        return deny("assignment_command_unavailable");
    receipt["native_valid"]=valid;
    if (!valid) return deny("native_assignment_rejected","invalid_target");
    if (!check(false) || !action.Matches(b+cmd::kVtableRva,leader,before->ship,*kind) || !live())
        return deny("assignment_scope_changed");
    if(detach){
        if(!*detach){*detach=reinterpret_cast<Ptr>(action.p);action.p=nullptr;}
        return receipt;
    }
    receipt.update({{"status","outcome_unknown"},{"do_not_retry",true},{"submitted",nullptr}});
    if (!action.Execute()) return receipt;
    receipt["submitted"]=true;
    if (check(true)) receipt.update({{"status","ok"},{"do_not_retry",false},{"readback_confirmed",true}});
    return receipt;
}
inline Json Assign(Ptr b,Id country,Id fleet,Id leader,const Guard& live,Ptr* detach=nullptr) {
    if (!Profile(b)) return {{"status","unavailable_action"},{"reason","assignment_profile_unverified"},{"submitted",false}};
    const Native api{reinterpret_cast<decltype(Native::make)>(b+cmd::kFactoryRva),
        reinterpret_cast<decltype(Native::validate)>(b+0x1ED5A60),
        reinterpret_cast<decltype(Native::execute)>(b+0x1ED59F0),
        reinterpret_cast<decltype(Native::destroy)>(b+0x781640)};
    const auto state=Pointer(b+sdk::glob::g_CurrentGameState),idler=Pointer(b+sdk::glob::g_CurrentInGameIdler);
    auto safe=[&] {
        std::uint8_t mp{};
        return live && live() && state && idler && state==Pointer(b+sdk::glob::g_CurrentGameState) &&
            idler==Pointer(b+sdk::glob::g_CurrentInGameIdler) &&
            Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp) && mp==std::uint8_t(detach!=nullptr) && fleet_native::FrameReady(b);
    };
    return Try(api,b,country,{fleet},{leader},safe,[](Ptr base,Id actor,Id id){
        return space::ReadFleet(base,actor,id);
    },detach);
}
}
