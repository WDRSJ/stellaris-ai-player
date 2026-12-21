#include "domains/fleet_attack.hpp"
#include "core/native_event_scope.hpp"
#include "core/native_on_action.hpp"

namespace ai_player::fleet_attack {
namespace battle_native {
using namespace sdk;
constexpr Ptr Combat=0x798,Register=0xe989c0,Role=0xe97cb0,Finish=0xe99ea0;
static_assert(kExeTimestamp==0x6b12a621&&ent::CFleetCombatManager::start_date==0x70&&
              ent::CFollowFleetOrder::attack_when_in_range==0x58&&ent::CFollowFleetOrder::fleet==0x2c);
enum Phase : unsigned { Pending, Entering, Joined, Leaving, Finished, Ambiguous };
struct Contact {
    Id sourceStart{},targetStart{},hour{},system{InvalidId},controller{InvalidId};
    bool originator{},initial{},otherAtJoin{};
};
struct Outcome { Id hour{};bool won{}; };
}
struct Battle {
    // Pointers are comparison witnesses only. Reopen the full references,
    // country, order and world before reading anything from a later callback.
    Ptr image{},world{},actor{},sourceObject{},targetObject{},orderObject{};
    Id country{},source{},target{},order{},hour{};
    std::optional<bool> prior;
    std::atomic<unsigned> phase{battle_native::Pending};
    std::atomic_bool earlier{},additional{};
    battle_native::Contact contact;
    battle_native::Outcome outcome;
};
namespace battle_native {
using RegisterFn=Ptr(*)(Ptr,Ptr,Ptr);
using RoleFn=Ptr(*)(Ptr,Ptr,Ptr,Ptr);
using FinishFn=Ptr(*)(Ptr,Id);
std::atomic<RegisterFn> nextRegister{};
std::atomic<RoleFn> nextRole{};
std::atomic<FinishFn> nextFinish{};
std::atomic<Ptr> installed{},ready{},outcomes{};
std::array<std::atomic<std::weak_ptr<Battle>>,256> slots{};
std::atomic_size_t high{};

bool World(const Battle& w,Id& hour) noexcept {
    return w.world&&ready.load()==w.image&&Pointer(w.image+glob::g_CurrentGameState)==w.world&&
        authority::Actor(w.image,w.country,w.actor)&&Read(w.world+rt::CGameState_date_hours,hour)&&
        hour!=InvalidId&&hour>=w.hour;
}
bool Pair(const Battle& w) noexcept {
    return Resolve(w.image,db::CFleet,rt::CFleet_id,w.source)==w.sourceObject&&
        Resolve(w.image,db::CFleet,rt::CFleet_id,w.target)==w.targetObject&&
        authority::OwnFleet(w.image,w.country,w.source)&&
        Pointer(w.sourceObject+Combat+0x78)==w.sourceObject&&Pointer(w.targetObject+Combat+0x78)==w.targetObject;
}
bool Original(const Battle& w,Ptr q) noexcept {
    Id token{},target{},id{};std::uint16_t flags{};
    return q&&q==w.orderObject&&Pointer(q)==w.image+Table&&Read(q+0x18,token)&&token==Token&&
        Read(q+ent::CFleetOrder::order_id,id)&&id==w.order&&
        Read(q+ent::CFollowFleetOrder::fleet,target)&&target==w.target&&
        Read(q+ent::CFollowFleetOrder::attack_when_in_range,flags)&&flags==1;
}
bool FindOrder(Battle& w) noexcept {
    const auto current=Pointer(w.sourceObject+0x2c8),list=Pointer(w.sourceObject+0x2d8);
    const auto empty=Pointer(w.image+0x3358200);
    Id count{},again{};
    if(!empty||!current||!Read(w.sourceObject+0x2e4,count)||count>100||(count&&!list))return false;
    for(Id i=current==empty?1:0;i<=count;++i){
        const auto q=i?Pointer(list+8*(i-1)):current;
        Id order{};
        if(!q||q==empty||!Read(q+ent::CFleetOrder::order_id,order))return false;
        if(order!=w.order)continue;
        if(w.orderObject)return false;
        w.orderObject=q;
    }
    return Original(w,w.orderObject)&&Pointer(w.sourceObject+0x2c8)==current&&
        Pointer(w.sourceObject+0x2d8)==list&&Read(w.sourceObject+0x2e4,again)&&again==count;
}
// A combat pair is a pair of exact full references. Only sample the watched
// contact. Do not expose names, rosters or candidate targets of another fleet.
bool Membership(Ptr manager,Id other,bool expected,bool& empty) noexcept {
    const auto list=Pointer(manager+0x10);
    Id n{},again{},hits{};
    if(!Read(manager+0x1c,n)||n>4096||(n&&!list))return false;
    for(Id i=0;i<n;++i){
        Id id{};
        if(!Read(list+i*16+ent::CFleetCombatant::fleet,id)||id==InvalidId)return false;
        if(other==id)++hits;
    }
    empty=!n;
    return hits==Id(expected)&&Pointer(manager+0x10)==list&&Read(manager+0x1c,again)&&again==n;
}
bool Candidate(Ptr manager,Id other) noexcept {
    const auto list=Pointer(manager+0x148);
    Id n{},hits{},again{};
    if(!list||!Read(manager+0x154,n)||n>65536)return false;
    for(Id i=0;i<n;++i){
        Id id{};
        if(!Read(list+i*4,id))return false;
        if(other==id)++hits;
    }
    return hits==1&&Pointer(manager+0x148)==list&&Read(manager+0x154,again)&&n==again;
}
struct Joining {
    Ptr manager{},first{},second{};
    Contact evidence;
    bool attacker{},defender{},conflict{};
};
thread_local Joining* joining{};
// E989C0 registers both directions recursively. Its inner call emits a
// reversed pair of on-actions. Accept only the *outer* manager's two sites,
// with the same original combatant array and the two opposite role scopes.
Ptr OnRole(Ptr name,Ptr subject,Ptr from,Ptr participants){
    auto* frame=joining;
    if(frame&&participants==frame->manager+8){
        const auto caller=reinterpret_cast<Ptr>(_ReturnAddress())-ready.load();
        if(caller==0xe98c50&&subject==frame->first&&from==frame->second&&
           native_on_action::Name(name,"on_fleet_combat_joined_attacker")&&!frame->attacker&&!frame->defender)
            frame->attacker=true;
        else if(caller==0xe98cef&&subject==frame->second&&from==frame->first&&
                native_on_action::Name(name,"on_fleet_combat_joined_defender")&&frame->attacker&&!frame->defender)
            frame->defender=true;
        else frame->conflict=true;
    }
    return nextRole.load()(name,subject,from,participants);
}
Ptr RegisterWith(Ptr manager,Ptr other,Ptr list,Joining* frame){
    auto* previous=joining;
    joining=frame;
    __try {return nextRegister.load()(manager,other,list);}
    __finally {joining=previous;}
}
BattleWatch Start(Joining& frame) noexcept {
    const auto end=high.load();
    for(size_t i=0;i<end;++i){
        auto w=slots[i].load().lock();
        if(!w)continue;
        const bool own=frame.first==w->sourceObject&&frame.second==w->targetObject;
        if(!own&&(frame.first!=w->targetObject||frame.second!=w->sourceObject))continue;
        bool sourceEmpty{},targetEmpty{};
        auto& proof=frame.evidence;
        if(!World(*w,proof.hour)||!Pair(*w)||
           !Membership(w->sourceObject+Combat,w->target,false,sourceEmpty)||
           !Membership(w->targetObject+Combat,w->source,false,targetEmpty))continue;
        // A second registration after a gap cannot inherit a result from
        // the first instance, even in the same system and game hour.
        unsigned prior=Joined;
        if(w->phase.compare_exchange_strong(prior,Ambiguous)||prior!=Pending)continue;
        if(!Original(*w,Pointer(w->sourceObject+0x2c8))||!Candidate(frame.manager,own?w->target:w->source)){
            w->earlier.store(true);
            continue;
        }
        if(!w->phase.compare_exchange_strong(prior,Entering))continue;
        proof.originator=own;
        proof.initial=w->prior==false&&!w->earlier.load()&&sourceEmpty&&targetEmpty;
        proof.otherAtJoin=!sourceEmpty;
        return w;
    }
    return {};
}
bool JoinedPair(const Battle& w,Joining& frame) noexcept {
    Id hour{};bool unused{};
    auto& e=frame.evidence;
    if(!frame.attacker||!frame.defender||frame.conflict||!World(w,hour)||hour!=e.hour||!Pair(w)||
       !Membership(w.sourceObject+Combat,w.target,true,unused)||
       !Membership(w.targetObject+Combat,w.source,true,unused)||
       !Read(w.sourceObject+Combat+0x70,e.sourceStart)||!Read(w.targetObject+Combat+0x70,e.targetStart)||
       e.sourceStart>hour||e.targetStart>hour||(e.initial&&(e.sourceStart!=hour||e.targetStart!=hour))||
       !Read(w.targetObject+0x448,e.controller)||e.controller==InvalidId||e.controller==w.country)return false;
    const auto pos=space::ReadFleetPosition(w.image,w.sourceObject);
    if(!pos.readable||pos.in_ftl||pos.fleet_id!=w.source||pos.system_id==InvalidId)return false;
    e.system=pos.system_id;
    return true;
}
// Keep a positive witness even if a third fleet leaves before polling.
// Check only whether the controlled fleet gained another opponent under
// the same native start date. No foreign roster or new identity is returned.
void Additional(Ptr first,Ptr second) noexcept {
    const auto end=high.load();
    for(size_t i=0;i<end;++i){
        auto w=slots[i].load().lock();
        if(!w||w->phase.load()!=Joined||w->additional.load())continue;
        const auto other=first==w->sourceObject?second:second==w->sourceObject?first:0;
        if(!other||other==w->targetObject)continue;
        Id hour{},start{},id{};bool unused{};
        if(World(*w,hour)&&hour>=w->contact.hour&&Pair(*w)&&
           Read(w->sourceObject+Combat+0x70,start)&&start==w->contact.sourceStart&&
           Read(other+rt::CFleet_id,id)&&id!=w->source&&id!=w->target&&id!=InvalidId&&
           Membership(w->sourceObject+Combat,w->target,true,unused)&&
           Membership(w->sourceObject+Combat,id,true,unused))w->additional.store(true);
    }
}
Ptr OnRegister(Ptr manager,Ptr other,Ptr list){
    // E96176..E9651D consult the active attack flag and full target before
    // building +148. E97BBF consumes this list. Ignore reciprocal E98BC3.
    const auto base=ready.load();
    if(!base||reinterpret_cast<Ptr>(_ReturnAddress())!=base+0xe97bc4)
        return nextRegister.load()(manager,other,list);
    Joining frame{manager,Pointer(manager+0x78),other};
    auto watch=Start(frame);
    const auto result=RegisterWith(manager,other,list,watch?&frame:nullptr);
    Additional(frame.first,frame.second);
    if(watch){
        if(JoinedPair(*watch,frame)){
            watch->contact=frame.evidence;
            watch->phase.store(Joined);
        }else watch->phase.store(Ambiguous);
    }
    return result;
}

struct Ending {
    const Battle* watch{};
    Outcome evidence;
    bool lost{},won{},conflict{};
};
thread_local Ending* ending{};
bool Scope(Ptr image,Ptr p,native_scope::Kind kind,Id id) noexcept {
    Id actual{};
    return p&&Pointer(p)==image+0x255ddb8&&Pointer(p+rt::CEventScope_type)==kind&&
        Read(p+rt::CEventScope_id,actual)&&actual==id;
}
void OnResult(Ptr base,Ptr caller,Ptr name,Ptr scope) noexcept {
    auto* f=ending;
    if(!f||!f->watch||f->conflict)return;
    const auto& w=*f->watch;
    const bool lost=caller==0xe9a991;
    const bool ours=lost!=f->evidence.won;
    const auto from=Pointer(scope+rt::CEventScope_from);
    const auto fleet=from?Pointer(from+rt::CEventScope_from):0;
    const auto opponent=fleet?Pointer(fleet+rt::CEventScope_from):0;
    Id hour{};
    // Both native events must agree on THIS/FROM (controllers) and
    // FROMFROM/FROMFROMFROM (fleets) in opposite order, in one Finish.
    if(w.image!=base||!World(w,hour)||hour!=f->evidence.hour||
       (lost?!native_on_action::Name(name,"on_space_battle_lost"):!native_on_action::Name(name,"on_space_battle_won"))||
       !Scope(base,scope,native_scope::Country,ours?w.country:w.contact.controller)||
       !Scope(base,from,native_scope::Country,ours?w.contact.controller:w.country)||
       !Scope(base,fleet,native_scope::Fleet,ours?w.source:w.target)||
       !Scope(base,opponent,native_scope::Fleet,ours?w.target:w.source)||
       f->won||f->lost==lost)f->conflict=true;
    else if(lost)f->lost=true;
    else f->won=true;
}
inline constexpr native_on_action::Site Lost{0xe9a991,0x834890ff6aa59fe8ULL,OnResult};
inline constexpr native_on_action::Site Won{0xe9ab0d,0x834890ff6aa423e8ULL,OnResult};
Ptr FinishWith(Ptr manager,Id reason,Ending* frame){
    auto* previous=ending;
    ending=frame;
    __try {return nextFinish.load()(manager,reason);}
    __finally {ending=previous;}
}
BattleWatch MatchEnd(Ptr manager,Id reason,Ending& frame) noexcept {
    if(reason>3||!outcomes.load())return {};
    const auto self=Pointer(manager+0x78),list=Pointer(manager+0x10);
    Id count{},first{};
    if(!self||self+Combat!=manager||!Read(manager+0x1c,count)||!count||count>4096||
       !list||!Read(list+ent::CFleetCombatant::fleet,first))return {};
    const auto end=high.load();
    for(size_t i=0;i<end;++i){
        auto w=slots[i].load().lock();
        if(!w||w->phase.load()!=Joined)continue;
        const bool own=self==w->sourceObject;
        if((!own&&self!=w->targetObject)||first!=(own?w->target:w->source))continue;
        Id hour{},ourStart{},otherStart{};
        if(!World(*w,hour)||hour<w->contact.hour||!Pair(*w)||
           !Read(w->sourceObject+Combat+0x70,ourStart)||ourStart!=w->contact.sourceStart||
           !Read(w->targetObject+Combat+0x70,otherStart)||otherStart!=w->contact.targetStart)continue;
        unsigned expected=Joined;
        if(!w->phase.compare_exchange_strong(expected,Leaving))continue;
        // E99F50 picks self as winner for 0; E99FC6 selects self as
        // loser for 1..3. The reason alone is not outcome evidence.
        frame.watch=w.get();
        frame.evidence={hour,own==(reason==0)};
        return w;
    }
    return {};
}
Ptr OnFinish(Ptr manager,Id reason){
    Ending frame;
    auto watch=MatchEnd(manager,reason,frame);
    const auto result=FinishWith(manager,reason,watch?&frame:nullptr);
    if(watch){
        Id hour{};
        if(frame.won&&frame.lost&&!frame.conflict&&World(*watch,hour)&&hour==frame.evidence.hour){
            watch->outcome=frame.evidence;
            watch->phase.store(Finished);
        }else watch->phase.store(Ambiguous);
    }
    return result;
}
template<class Fn> bool Hook(Ptr image,Ptr rva,Fn handler,std::atomic<Fn>& original) noexcept {
    auto* target=reinterpret_cast<void*>(image+rva);
    void* next{};
    if(MH_CreateHook(target,reinterpret_cast<void*>(handler),&next)!=MH_OK||!next)return false;
    original.store(reinterpret_cast<Fn>(next));
    return MH_EnableHook(target)==MH_OK;
}
bool ProfileAt(Ptr image,std::initializer_list<Site> checks) noexcept {
    for(const auto& site:checks)if(Pointer(image+site.rva)!=site.value)return false;
    return true;
}
void StopResults() noexcept {
    if(const auto image=outcomes.exchange(0))MH_DisableHook(reinterpret_cast<void*>(image+Finish));
    native_on_action::Detach<Lost>();
    native_on_action::Detach<Won>();
}
}

void InstallObservers(Ptr image) noexcept {
    using namespace battle_native;
    Ptr prior{};
    if(!image||!installed.compare_exchange_strong(prior,image))return;
    if(!ProfileAt(image,{{Register,0x548948182444894cULL},{Role,0x4c894818245c8948ULL},
        {0xe96176,0x81000002c8808b49ULL},{0xe96186,0x788b0d7400587880ULL},{0xe9651d,0x00000112840ffb3bULL},
        {0xe97bbf,0xc5ff4800000dfce8ULL},{0xe98bc3,0x1e8b48fffffdf8e8ULL},
        {0xe98c01,0x0f0173516005100fULL},{0xe98c4b,0x834890fffff060e8ULL},
        {0xe98ca0,0x0f017350a105100fULL},{0xe98cea,0x834890ffffefc1e8ULL},
        {0xe98dc1,0xd68b410000009ae8ULL},{0xe98ea7,0x78558b4970458945ULL}})||
       !Hook(image,Role,OnRole,nextRole))return;
    if(!Hook(image,Register,OnRegister,nextRegister)){
        MH_DisableHook(reinterpret_cast<void*>(image+Role));
        return;
    }
    ready.store(image);
    // Losing the optional outcome path must not disable order submission
    // or the independently verified role and registration evidence.
    if(!ProfileAt(image,{{Finish,0x74894808245c8948ULL},{0xe9a7fe,0x48000003e0858d48ULL},
       {0xe9a80c,0x4800000100858d48ULL},{0xe9a81a,0x4800000270858d48ULL},
       {0xe9a95c,0x0f0173345d05100fULL},{0xe9aae2,0x48017332bf158d48ULL},
       {0xe9ad32,0x4c029c55c07047c7ULL}})||
       !native_on_action::Attach<Lost>(image)||!native_on_action::Attach<Won>(image)||
       !Hook(image,Finish,OnFinish,nextFinish)){
        StopResults();
        return;
    }
    outcomes.store(image);
}
void DisableObservers() noexcept {
    using namespace battle_native;
    if(const auto b=ready.exchange(0)){
        MH_DisableHook(reinterpret_cast<void*>(b+Register));
        MH_DisableHook(reinterpret_cast<void*>(b+Role));
    }
    StopResults();
}
BattleWatch Bind(Ptr image,Id country,Id source,Id target,Id native,std::optional<bool> existing) noexcept {
    using namespace battle_native;
    try{
        if(!image||image!=ready.load()||native==InvalidId||source==target||existing==true)return {};
        auto w=std::make_shared<Battle>();
        w->image=image;w->world=Pointer(image+sdk::glob::g_CurrentGameState);
        w->country=country;w->source=source;w->target=target;w->order=native;w->prior=existing;
        w->actor=Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,country);
        w->sourceObject=Resolve(image,sdk::db::CFleet,sdk::rt::CFleet_id,source);
        w->targetObject=Resolve(image,sdk::db::CFleet,sdk::rt::CFleet_id,target);
        Id now{};bool empty{};
        if(!w->sourceObject||!w->targetObject||!World(*w,now)||!Pair(*w)||!FindOrder(*w)||
           !Membership(w->sourceObject+Combat,target,false,empty))return {};
        w->hour=now;
        for(size_t i=0;i<slots.size();++i){
            auto before=slots[i].load();
            if(!before.expired()||!slots[i].compare_exchange_strong(before,std::weak_ptr<Battle>(w)))continue;
            size_t limit=high.load();
            while(limit<=i&&!high.compare_exchange_weak(limit,i+1)){}
            return w;
        }
    }catch(...){}
    return {};
}
Proof Describe(const BattleWatch& w,Ptr image,Id country,Id source,Id target,Id native,Json& edge){
    using namespace battle_native;
    Id now{};
    if(!w||w->image!=image||w->country!=country||w->source!=source||w->target!=target||
       w->order!=native||!World(*w,now))return Proof::Unavailable;
    const auto phase=w->phase.load();
    if(phase!=Joined&&phase!=Leaving&&phase!=Finished&&phase!=Ambiguous)return Proof::Unavailable;
    const auto& c=w->contact;
    if(c.system==InvalidId||now<c.hour)return Proof::Unavailable;
    // "First" is the outer native registration of a fresh engagement under
    // this active attack order. It is never the first damaging weapon hit.
    edge["battle_contact"]={{"country_id",country},{"fleet_id",source},{"target_fleet_id",target},
        {"native_order_id",native},{"system_id",c.system},{"engagement_hours",c.hour},
        {"source_start_hours",c.sourceStart},{"source_role",c.originator?"attacker":"defender"},
        {"registration_fleet_id",c.originator?source:target},{"initial_engagement",c.initial},
        {"role_basis","outer_native_attacker_and_defender_on_actions"},{"first_shot_attributed",nullptr}};
    edge["first_attack_attributed"]=c.initial?Json(c.originator):Json(nullptr);
    edge["first_attack_scope"]=c.initial?"active_order_first_native_engagement":"join_or_prior_contact_not_excluded";
    edge["other_combat_contacts_observed"]=c.otherAtJoin||w->additional.load();
    edge["battle_result_confirmed"]=false;
    if(phase!=Finished||now<w->outcome.hour)return Proof::Joined;
    const auto& result=w->outcome;
    edge["battle_result_confirmed"]=true;
    edge["battle_won"]=result.won;
    edge["battle_result"]={{"winner_fleet_id",result.won?source:target},{"loser_fleet_id",result.won?target:source},
        {"engagement_hours",c.hour},{"result_hours",result.hour},{"native_order_id",native},
        {"scope","exact_fleet_pair_on_space_battle_won_and_lost"},{"target_destroyed",nullptr}};
    return Proof::Outcome;
}
} // namespace ai_player::fleet_attack
