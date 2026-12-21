#pragma once
#include "core/p0_effects.hpp"
#include "domains/fleet_contact.hpp"
#include "domains/space.hpp"
#include "sdk/semantics.hpp"
#include <algorithm>
#include <functional>
#include <memory>

namespace ai_player::fleet_attack {
using namespace fleet_contact;
namespace cmd=sdk::cmd::follow_command;
using Byte=std::uint8_t;
using Json=nlohmann::json;
using Guard=std::function<bool()>;
enum class Mode { Idle, Append, Replace };
inline const char* ModeName(Mode mode){
    if(mode==Mode::Append)return "append";
    if(mode==Mode::Replace)return "replace";
    return "idle";
}
inline std::optional<Mode> Selection(const Json& p){
    for(auto key:{"append_queue","replace_current"})if(p.contains(key)&&!p.at(key).is_boolean())return {};
    const bool append=p.value("append_queue",false),replace=p.value("replace_current",false);
    if(append&&replace)return {};
    if(append)return Mode::Append;
    if(replace)return Mode::Replace;
    return Mode::Idle;
}
constexpr Ptr Check=0xB62B30,Run=0xB62A80,Drop=0x1CAF90,Table=0x25BA8A0;
constexpr Id Token=0x33A2;
#ifdef M56_PRODUCTION
struct Battle;
using BattleWatch=std::shared_ptr<Battle>;
enum class Proof { Unavailable, Joined, Outcome };
void InstallObservers(Ptr image) noexcept;
void DisableObservers() noexcept;
BattleWatch Bind(Ptr image,Id country,Id source,Id target,Id native,std::optional<bool> existing) noexcept;
Proof Describe(const BattleWatch& watch,Ptr image,Id country,Id source,Id target,Id native,Json& edge);
#endif
struct Command {
    Ptr vft,header[3];
    Id fleet,target;
    Byte attack,cancelled,queue,front;
};
static_assert(sdk::kExeTimestamp==0x6B12A621 && sizeof(Command)==cmd::kSize &&
    offsetof(Command,fleet)==cmd::fleet && offsetof(Command,target)==cmd::target_fleet &&
    offsetof(Command,attack)==cmd::attack && offsetof(Command,queue)==cmd::queue);
struct Native {
    Command* (*make)();
    bool (*validate)(Command*,void*);
    void (*execute)(Command*);
    Ptr (*destroy)(Command*,unsigned);
};
struct Site { Ptr rva,value; };
constexpr Site sites[]={{cmd::kFactoryRva,0x000030B928EC8348ULL},
    {Check,0x83485708245C8948ULL},{Run,0x74894808245C8948ULL},
    {0xB62ACF,0x8B482175002A7E80ULL},{0xB62AFD,0xB60F440000029EE8ULL},
    {0xB62B15,0x5C8B4800226606E8ULL},{0xB62B3D,0xD88B480000025EE8ULL},
    {0xB62DBD,0x244B8B2843B60F44ULL},{0xB62DDD,0xC7000033A21840C7ULL},
    {0xB62DEF,0x4801A57AAA158D48ULL},{0xB62E27,0x5948884458408844ULL},
    {0xe95135,0x01ee834810c78348ULL}};
inline bool Profile(Ptr b) {
    if (!b || Pointer(b+cmd::kVtableRva)!=b+Drop ||
        Pointer(b+cmd::kVtableRva+64)!=b+Check || Pointer(b+cmd::kVtableRva+72)!=b+Run || !VisibilityProfile(b)) return false;
    for (auto s:sites) if(!m56::effects::entry(b,s.rva,s.value)) return false;
    return true;
}
inline bool Order(Ptr b,Ptr fleet,Id expected,Id target,bool attack=true) {
    if (!b || !fleet || expected==InvalidId || target==InvalidId) return false;
    const auto active=Pointer(fleet+0x2C8),empty=Pointer(b+0x3358200);
    Id token{},id{},enemy{},count{},again{};std::uint16_t flags{};
    if (!active || !empty || !Read(fleet+0x2e4,count)) return false;
    // D89145..D8918B can publish the one new order into the queue
    // before promoting it to active. Never accept a matching sibling.
    const bool pending=active==empty;
    if (count!=(pending?1u:0u)) return false;
    const auto items=pending?Pointer(fleet+0x2d8):0;
    const auto q=pending?(items?Pointer(items):0):active;
    return q && q!=empty && Pointer(q)==b+Table && Read(q+0x18,token) && token==Token &&
        Read(q+CFleetOrder::order_id,id) && id==expected && Read(q+CFollowFleetOrder::fleet,enemy) &&
        enemy==target && Read(q+CFollowFleetOrder::attack_when_in_range,flags) && flags==std::uint16_t(attack) &&
        Pointer(fleet+0x2c8)==active && Read(fleet+0x2e4,again) && again==count &&
        (!pending || (Pointer(fleet+0x2d8)==items && Pointer(items)==q));
}
inline std::optional<std::vector<Id>> Existing(const space::FleetSnapshot& fleet){
    if(!fleet.owned||!fleet.controlled||!fleet.orders_readable||fleet.order_count!=fleet.orders.size())return {};
    std::vector<Id> out;
    for(const auto& order:fleet.orders){
        if(order.id==InvalidId||std::ranges::find(out,order.id)!=out.end())return {};
        out.push_back(order.id);
    }
    return out;
}

inline bool Changed(const std::vector<Id>& before,const space::FleetSnapshot& after,Id native,Id target,Mode mode,bool attack=true){
    const auto ids=Existing(after);
    if(!ids||std::ranges::find(before,native)!=before.end())return false;
    if(!std::ranges::any_of(after.orders,[&](const auto& order){
        return order.id==native&&(attack?order.attack:order.follow)&&order.target_fleet_id==target;
    }))return false;
    if(mode==Mode::Replace)return *ids==std::vector<Id>{native};
    auto expected=before;
    expected.push_back(native);
    return *ids==expected;
}

struct Payload {
    const Native& api;
    Command* p{};
    bool attack{true};
    ~Payload() noexcept {__try {if (p) api.destroy(p,1);} __except(EXCEPTION_EXECUTE_HANDLER){}}
    bool Same(Ptr b,Id f,Id enemy,Mode mode=Mode::Idle) const noexcept {
        __try {
            return p && p->vft==b+cmd::kVtableRva && Id(p->header[0])==InvalidId &&
                p->fleet==f && p->target==enemy && p->attack==Byte(attack) && p->queue==Byte(mode!=Mode::Replace) && !p->cancelled && !p->front;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Prepare(Ptr b,Id f,Id enemy,bool& valid,Mode mode=Mode::Idle) noexcept {
        __try {
            p=api.make();
            if (!p || p->vft!=b+cmd::kVtableRva || p->fleet!=InvalidId || p->target!=InvalidId ||
                p->attack || p->queue || p->front || p->cancelled || Id(p->header[0])!=InvalidId) return false;
            p->fleet=f; p->target=enemy; p->attack=Byte(attack); p->queue=Byte(mode!=Mode::Replace);
            valid=api.validate(p,nullptr);
            return Same(b,f,enemy,mode);
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Execute() noexcept {
        __try {api.execute(p);return true;} __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
inline void ExplainNative(Ptr base,Command* command,Ptr source,void* reason) noexcept {
    constexpr Ptr MakeOrder=0xb62da0,ValidateOrder=0xe09c90,DestroyOrder=0xc120b0;
    const auto type=base+Table;
    if(!command||!source||Pointer(base+MakeOrder)!=0x8b4820ec83485340ULL||
       Pointer(type)!=base+DestroyOrder||Pointer(type+0xa0)!=base+ValidateOrder)return;
    Ptr order{};
    __try {
        order=reinterpret_cast<Ptr(*)(Command*)>(base+MakeOrder)(command);
        if(order&&Pointer(order)==type)
            reinterpret_cast<bool(*)(Ptr,Ptr,void*)>(base+ValidateOrder)(order,source,reason);
    } __except(EXCEPTION_EXECUTE_HANDLER){}
    if(order&&Pointer(order)==type){
        __try { reinterpret_cast<void(*)(Ptr,unsigned)>(base+DestroyOrder)(order,1); }
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
}

inline std::string Explanation(Ptr base,Command* command,Ptr source){
    engine::detail::CString reason{};
    reason.text.capacity=15;
    ExplainNative(base,command,source,&reason);
    auto message=engine::String(reinterpret_cast<Ptr>(&reason.text));
    if(reason.text.capacity>15)engine::detail::FreeName(base+sdk::fn::CString_Free,&reason);
    return message;
}
inline bool Witness(Ptr b,Id c,Id f,Id enemy,bool attack=true) {
    if(f==enemy||enemy==InvalidId||!authority::OwnFleet(b,c,f))return false;
    const auto source=Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,f);
    if(!source)return false;
    if(!attack){
        if(authority::OwnFleet(b,c,enemy))return FollowTarget(b,c,enemy,source);
        const auto visible=Sensors(b,c,enemy);
        return visible&&visible->contains(enemy)&&FollowTarget(b,c,enemy,source);
    }
    const auto contacts=Sensors(b,c,enemy);
    if(contacts&&contacts->contains(enemy))return HostileTarget(b,c,enemy,source);
    const auto view=military::Observe(b,c);
    if(!view)return false;
    for(Id engaged:view->engaged){
        const auto combat=Local(b,c,engaged);
        if(combat&&combat->contains(enemy))return HostileTarget(b,c,enemy,source);
    }
    return false;
}
template<class Ready>
inline Json Try(const Native& api,Ptr b,Id c,Id f,Id enemy,bool submit,const Guard& live,Ready ready,Ptr* detach=nullptr,
                Mode mode=Mode::Idle,bool attack=true) {
    Json row={{"status","ok"},{"action",attack?"direct_attack":"follow_fleet"},{"country_id",c},{"fleet_id",f},
        {"target_fleet_id",enemy},{"native_order",attack?"follow_attack_when_in_range":"follow_fleet"},
        {"attack_when_in_range",attack},{"engine_supported",true},
        {"scope",attack?"current_visible_hostile_fleet":"visible_owned_or_nonhostile_fleet"},{"native_valid",nullptr},{"queue_mode",ModeName(mode)},
        {"currently_available",false},{"submitted",false},{"completion_confirmed",false},{"mp_supported",false}};
    auto deny=[&](const char* reason,bool invalid=false) {
        row["reason"]=reason;
        if (submit) row["status"]=invalid?"invalid_target":"unavailable_action";
        return row;
    };
    if (!live || !live() || !ready()) return deny(attack?"owned_military_fleet_queue_or_current_hostile_contact_unavailable":"follow_fleet_or_visible_nonhostile_contact_unavailable",true);
    auto fleet=Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,f);
    Id sequence{},after{};
    if (!fleet || !Read(fleet+CFleet::order_id,sequence)) return deny("order_sequence_unreadable");
    const auto prior=mode==Mode::Idle?std::optional{std::vector<Id>{}}:Existing(space::ReadFleet(b,c,f));
    if(!prior)return deny("existing_native_fleet_queue_unreadable");
    Payload command{api};command.attack=attack;bool valid{};
    if (!command.Prepare(b,f,enemy,valid,mode)) return deny("follow_command_unavailable");
    row["native_valid"]=valid;
    if (!valid){
        const auto why=Explanation(b,command.p,fleet);
        if(!why.empty())row["native_explanation"]=why;
        return deny(attack?"native_attack_rejected":"native_follow_rejected",true);
    }
    if (!live() || !ready() || Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,f)!=fleet ||
        !Read(fleet+CFleet::order_id,after) || after!=sequence ||
        !command.Same(b,f,enemy,mode) || !live()) return deny("combat_contact_or_fleet_changed");
    if(mode!=Mode::Idle&&Existing(space::ReadFleet(b,c,f))!=prior)return deny("native_queue_changed_during_validation");
    row["currently_available"]=true;
    if(detach&&!*detach){*detach=reinterpret_cast<Ptr>(command.p);command.p=nullptr;}
    if (!submit||detach) return row;
    if (sequence==InvalidId) sequence=0;
    row.update({{"submitted",nullptr},{"do_not_retry",true},{"status","outcome_unknown"},{"native_order_id",sequence},
        {"preceding_order_ids",*prior}});
    if (!command.Execute() || !live() || !authority::OwnFleet(b,c,f) ||
        Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,f)!=fleet) return row;
    row["submitted"]=true;
    if(mode==Mode::Idle?Order(b,fleet,sequence,enemy,attack):Changed(*prior,space::ReadFleet(b,c,f),sequence,enemy,mode,attack))
        row.update({{"status","ok"},{"native_accepted",true},{"prior_orders_preserved",mode!=Mode::Replace},
            {"prior_orders_replaced",mode==Mode::Replace&&!prior->empty()}});
    if(!attack&&row.value("native_accepted",false))
        row.update({{"follow_order_installed",true},{"completion_confirmed",true},{"readback_confirmed",true},
            {"completion_basis","non_attack_follow_order_installed"},{"arrival_observed",nullptr}});
    return row;
}
inline Json Dispatch(Ptr b,Id c,Id f,Id enemy,bool submit,const Guard& live,Ptr* detach=nullptr,Mode mode=Mode::Idle,bool attack=true) {
    if (!Profile(b)) return {{"status","unavailable_action"},{"reason","follow_attack_profile_unverified"},{"submitted",false}};
    auto ready=[&](Mode selected){
        auto fleet=space::ReadFleet(b,c,f);
        const auto idler=Pointer(b+sdk::glob::g_CurrentInGameIdler);
        Byte mp{};
        return idler && Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp) && mp<=1 &&
            ((!submit&&!detach)||mp==Byte(detach!=nullptr)) &&
            fleet.readable && fleet.owned && fleet.controlled && fleet.spatial_readable && fleet.orders_readable &&
            !fleet.in_ftl && authority::OwnFleet(b,c,f) && (!attack||military::IsMilitary(fleet.fleet)) &&
            (selected!=Mode::Idle||(fleet.idle&&fleet.orders.empty()&&military::InCombat(fleet.fleet)==false))&&
            (selected!=Mode::Append||fleet.order_count<100)&&
            Witness(b,c,f,enemy,attack);
    };
    const Native api{reinterpret_cast<decltype(Native::make)>(b+cmd::kFactoryRva),
        reinterpret_cast<decltype(Native::validate)>(b+Check),reinterpret_cast<decltype(Native::execute)>(b+Run),
        reinterpret_cast<decltype(Native::destroy)>(b+Drop)};
    auto result=Try(api,b,c,f,enemy,submit,live,[&]{return ready(mode);},detach,mode,attack);
    if(!submit&&!detach){
        Json modes=Json::object();
        for(auto selected:{Mode::Idle,Mode::Append,Mode::Replace}){
            const auto preview=selected==mode?result:Try(api,b,c,f,enemy,false,live,[&]{return ready(selected);},nullptr,selected,attack);
            modes[ModeName(selected)]={{"available",preview.value("currently_available",false)},
                {"native_valid",preview.value("native_valid",Json(nullptr))}};
            if(preview.contains("reason"))modes[ModeName(selected)]["reason"]=preview.at("reason");
        }
        result["queue_modes"]=std::move(modes);
    }
    return result;
}
}
