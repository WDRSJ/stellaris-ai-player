// Included by invasion.cpp in ai_player::invasion. All persisted references
// are full game IDs. No order, scope, army, fleet or battle pointer outlives
// the read that resolved it.
struct Trace {
    struct Soldier {Id ship=InvalidId;bool dispatched{},killed{};};
    Address image{},world{};
    Id country=InvalidId,fleet=InvalidId,native=InvalidId,hour{};
    Target target{InvalidId,InvalidId,InvalidId,InvalidId};
    bool invade{},append{},replace{},accepted{};
    std::vector<Id> prior,tokens;
    Ids manifest;
    std::map<Id,Soldier> soldiers;
    Id combat=InvalidId,lead=InvalidId,defender=InvalidId,finishHour{};
    bool attacking{},conflict{},firstEvent{},result{},attackerWon{},dispatched{};
};
namespace landing_native {
std::mutex gate;
std::vector<std::weak_ptr<Trace>> watched;
bool World(const Trace& w,Id& hour) noexcept {
    return w.world&&Pointer(w.image+sdk::glob::g_CurrentGameState)==w.world&&
        Read(w.world+sdk::rt::CGameState_date_hours,hour)&&hour>=w.hour;
}
bool Stable(const Trace& w) {
    const auto snap=space::ReadFleet(w.image,w.country,w.fleet);
    Id hour{},next{};
    if(!World(w,hour)||hour!=w.hour||!Colony(w.image,w.target)||
       !Queue(w.image,w.country,w.fleet,snap,w.append,w.replace)||snap.orders.size()!=w.prior.size()||
       !Read(snap.fleet+CFleet::order_id,next)||(next==InvalidId?0:next)!=w.native)return false;
    for(std::size_t i=0;i<w.prior.size();++i)
        if(snap.orders[i].id!=w.prior[i]||snap.orders[i].token!=w.tokens[i])return false;
    return true;
}
void BindCombat(Trace& w,Id id,bool attacker) noexcept {
    if(w.combat==InvalidId){w.combat=id;w.attacking=attacker;}
    else if(w.combat!=id||w.attacking!=attacker)w.conflict=true;
}
#ifdef M56_PRODUCTION
std::atomic<Address> image{};
using Disembark=Address(*)(Address);
std::atomic<Disembark> next{};
std::atomic_bool dispatchReady{},combatReady{};
template<class F> void Each(Address b,F fn) noexcept {
    try {
        std::lock_guard lock(gate);
        for(const auto& weak:watched)if(const auto w=weak.lock();w&&w->image==b&&w->accepted&&!w->conflict&&!w->result){
            Id hour{};
            if(World(*w,hour))fn(*w,hour);
        }
    }catch(...){}
}
Address Battle(Address b,Id colony,Id& id) noexcept {
    const auto city=Resolve(b,sdk::db::CColony,sdk::rt::CColony_id,colony);
    if(!city||!Read(city+CColony::ground_combat,id)||id==InvalidId)return 0;
    const auto battle=Resolve(b,sdk::db::CGroundCombat,sdk::rt::CGroundCombat_id,id);
    return battle&&Is(battle+CGroundCombat::colony,colony)?battle:0;
}
bool Side(Address list,Id id,bool& joined) noexcept {
    Id count{};
    const auto data=Pointer(list+sdk::rt::CPdxArray_data);
    if(!Read(list+sdk::rt::CPdxArray_count,count)||count>4096||(count&&!data))return false;
    joined=false;
    for(Id i=0;i<count;++i){
        Id member{};
        if(!Read(data+4*i,member))return false;
        if(member==id){if(joined)return false;joined=true;}
    }
    return Pointer(list+sdk::rt::CPdxArray_data)==data&&Is(list+sdk::rt::CPdxArray_count,count);
}
bool Joined(Trace& w,Address battle,Id combat,Id soldier) noexcept {
    bool attacking{},defending{};
    const auto a=Resolve(w.image,sdk::db::CArmy,sdk::rt::CArmy_id,soldier);
    if(!a||!Is(a+CArmy::owner,w.country)||!Is(a+CArmy::ground_combat,combat)||
       !Is(a+CArmy::colony,w.target.colony)||!Side(battle+CGroundCombat::attackers,soldier,attacking)||
       !Side(battle+CGroundCombat::defenders,soldier,defending)||attacking==defending)return false;
    BindCombat(w,combat,attacking);
    return !w.conflict;
}
// E0AE9F -> E0AEAB. The army passed its native landing check. Bind the
// exact active order and ship before the ship is consumed by DCACA0.
__declspec(noinline) Address OnDisembark(Address ship) {
    const auto b=image.load();
    Id fleet{},id{},sid{},order{},colony{};
    if(!b||reinterpret_cast<Address>(_ReturnAddress())!=b+0xe0aeb0||
       !Read(ship+CShip::army,id)||!Read(ship+CShip::fleet,fleet)||!Read(ship+sdk::rt::CShip_id,sid)||
       Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,sid)!=ship)return next.load()(ship);
    const auto f=Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,fleet);
    const auto a=Resolve(b,sdk::db::CArmy,sdk::rt::CArmy_id,id);
    const auto q=f?Pointer(f+0x2c8):0;
    if(!q||!a||!Is(a+CArmy::ship,sid)||Pointer(q)!=b+OrderTable||!Is(q+0x18,LandToken)||
       !Read(q+CFleetOrder::order_id,order)||!Read(q+CLandArmiesFleetOrder::colony,colony))return next.load()(ship);
    Each(b,[&](Trace& w,Id){
        if(w.native!=order||w.fleet!=fleet||w.target.colony!=colony||!Is(a+CArmy::owner,w.country))return;
        const auto s=w.soldiers.find(id);
        if(s==w.soldiers.end()||s->second.ship!=sid){w.conflict=true;return;}
        s->second.dispatched=true;
        w.dispatched=true;
    });
    const auto value=next.load()(ship);
    Id combat{};
    if(const auto battle=Battle(b,colony,combat))Each(b,[&](Trace& w,Id){
        if(w.native!=order||w.fleet!=fleet||w.target.colony!=colony)return;
        const auto s=w.soldiers.find(id);
        if(s!=w.soldiers.end()&&s->second.dispatched)Joined(w,battle,combat,id);
    });
    return value;
}
bool Scope(Address b,Address p,native_scope::Kind kind,Id& out) noexcept {
    return p&&Pointer(p)==b+0x255ddb8&&Pointer(p+sdk::rt::CEventScope_type)==kind&&
        Read(p+sdk::rt::CEventScope_id,out)&&out!=InvalidId;
}
Address From(Address p) noexcept {return p?Pointer(p+sdk::rt::CEventScope_from):0;}
void OnDeath(Address b,Address,Address name,Address scope) noexcept {
    Id owner{},army{},colony{},combat{};
    const auto unit=From(scope);
    if(!native_on_action::Name(name,"on_army_killed_in_combat")||
       !Scope(b,scope,native_scope::Country,owner)||!Scope(b,unit,native_scope::Army,army)||
       !Scope(b,From(From(unit)),native_scope::Colony,colony))return;
    const auto battle=Battle(b,colony,combat);
    if(!battle)return;
    Each(b,[&](Trace& w,Id){
        if(!w.dispatched||w.country!=owner||w.target.colony!=colony)return;
        const auto it=w.soldiers.find(army);
        if(it==w.soldiers.end()||!it->second.dispatched)return;
        if(w.combat==InvalidId&&!Joined(w,battle,combat,army))return;
        if(w.combat==combat)it->second.killed=true;
    });
}
void OnVerdict(Address b,Address caller,Address name,Address scope) noexcept {
    const bool first=caller==0x70d43a||caller==0x70d82e;
    const bool victory=caller==0x70d43a||caller==0x70d4c1;
    const bool named=first?(victory?native_on_action::Name(name,"on_colony_attackers_win"):
        native_on_action::Name(name,"on_colony_attackers_lose")):
        (victory?native_on_action::Name(name,"on_colony_defenders_lose"):
        native_on_action::Name(name,"on_colony_defenders_win"));
    Id lead{},owner{},colony{},combat{};
    if(!named||!Scope(b,scope,native_scope::Country,first?lead:owner)||
       !Scope(b,From(scope),native_scope::Country,first?owner:lead)||
       !Scope(b,From(From(scope)),native_scope::Colony,colony))return;
    const auto battle=Battle(b,colony,combat);
    if(!battle)return;
    Each(b,[&](Trace& w,Id hour){
        if(!w.dispatched||w.target.colony!=colony)return;
        if(w.combat==InvalidId)
            for(const auto& [id,s]:w.soldiers)if(s.dispatched&&Joined(w,battle,combat,id))break;
        if(w.combat!=combat||w.conflict)return;
        // The two actions occur during one battle update, before the
        // controller switch. Neither one is evidence of current control.
        if(first&&!w.firstEvent){
            w.firstEvent=true;w.attackerWon=victory;
            w.lead=lead;w.defender=owner;w.finishHour=hour;
        }else if(!first&&w.firstEvent&&w.attackerWon==victory&&w.lead==lead&&w.defender==owner&&w.finishHour==hour)
            w.result=true;
        else w.conflict=true;
    });
}
inline constexpr native_on_action::Site AttackWin{0x70d43a,0x834890ffe37af6e8ULL,OnVerdict};
inline constexpr native_on_action::Site DefendLoss{0x70d4c1,0x8d4890ffe37a6fe8ULL,OnVerdict};
inline constexpr native_on_action::Site AttackLoss{0x70d82e,0x8d4890ffe37702e8ULL,OnVerdict};
inline constexpr native_on_action::Site DefendWin{0x70d872,0x8d4890ffe376bee8ULL,OnVerdict};
inline constexpr native_on_action::Site Killed{0x70e4ab,0x834890ffe36a85e8ULL,OnDeath};
void DetachVerdicts() noexcept {
    native_on_action::Detach<AttackWin>();native_on_action::Detach<AttackLoss>();
    native_on_action::Detach<DefendWin>();native_on_action::Detach<DefendLoss>();
    native_on_action::Detach<Killed>();
    combatReady.store(false);
}
#endif
}
bool InstallObservers(Address b) {
#ifdef M56_PRODUCTION
    using namespace landing_native;
    if(!b||!SubmissionProfile(b)||Pointer(b+0xe0ae9f)!=0x74c084ffae843ce8ULL||
       Pointer(b+0xe0aeab)!=0x01b441fffbfdf0e8ULL||Pointer(b+0xdcacb7)!=0x4100000b28818b44ULL)return false;
    if(image.load())return image.load()==b&&dispatchReady.load();
    void* original{};
    auto* target=reinterpret_cast<void*>(b+0xdcaca0);
    if(Pointer(b+0xdcaca0)!=0x30ec834857565340ULL||
       MH_CreateHook(target,reinterpret_cast<void*>(&OnDisembark),&original)!=MH_OK||!original)return false;
    next.store(reinterpret_cast<Disembark>(original));image.store(b);
    if(MH_EnableHook(target)!=MH_OK)return false;
    dispatchReady.store(true);
    if(Pointer(b+0xee75f7)==0x0fc084ff824c24e8ULL&&Pointer(b+0x70c24b)==0x25c08b4118418b44ULL&&
       native_on_action::Attach<AttackWin>(b)&&native_on_action::Attach<DefendLoss>(b)&&
       native_on_action::Attach<AttackLoss>(b)&&native_on_action::Attach<DefendWin>(b)&&
       native_on_action::Attach<Killed>(b))combatReady.store(true);
    else DetachVerdicts();
    return true;
#else
    (void)b;return false;
#endif
}
void DisableObservers() {
    using namespace landing_native;
#ifdef M56_PRODUCTION
    DetachVerdicts();
    if(dispatchReady.exchange(false))MH_DisableHook(reinterpret_cast<void*>(image.load()+0xdcaca0));
#endif
    std::lock_guard lock(gate);
    watched.clear();
}
Watch Capture(Address b,Id self,Id fleet,Id planet,bool invade,bool append,bool replace,const Ids& manifest,const Watch& prior) {
    if(manifest.empty()||manifest.size()>m56::army_receipts::Limit||!SubmissionProfile(b))return {};
    const auto snap=space::ReadFleet(b,self,fleet);
    if(!Queue(b,self,fleet,snap,append,replace))return {};
    auto ticket=std::make_shared<Trace>();auto& w=*ticket;
    w.image=b;w.world=Pointer(b+sdk::glob::g_CurrentGameState);w.country=self;w.fleet=fleet;
    w.invade=invade;w.append=append;w.replace=replace;w.target.planet=planet;
    bool hostile{};
    if(!w.world||!Read(w.world+sdk::rt::CGameState_date_hours,w.hour)||
       !Destination(b,self,w.target,hostile)||hostile!=invade||!Read(snap.fleet+CFleet::order_id,w.native))return {};
    // D8918B rejects the 101st order. D891AC reserves the next full ID
    // before incrementing the counter and skips the null sentinel.
    if(w.native==InvalidId)w.native=0;
    for(const auto& row:snap.orders){
        if(row.id==w.native)return {};
        w.prior.push_back(row.id);w.tokens.push_back(row.token);
    }
    w.manifest=manifest;
    for(const auto id:manifest){
        const auto a=Resolve(b,sdk::db::CArmy,sdk::rt::CArmy_id,id);
        Id ship{};
        if(!a||!Is(a+CArmy::owner,self)||!Read(a+CArmy::ship,ship)||ship==InvalidId)return {};
        const auto unit=Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,ship);
        if(!unit||!Is(unit+CShip::fleet,fleet)||!Is(unit+CShip::army,id))return {};
        w.soldiers.emplace(id,Trace::Soldier{ship});
    }
    if(prior){
        const auto& before=*prior;
        if(before.image!=b||before.world!=w.world||before.country!=self||before.fleet!=fleet||
           before.native!=w.native||before.prior!=w.prior||before.tokens!=w.tokens||
           before.target.colony!=w.target.colony||before.target.controller!=w.target.controller||
           before.target.owner!=w.target.owner||before.manifest!=w.manifest)return {};
        for(const auto& [id,unit]:w.soldiers)
            if(before.soldiers.at(id).ship!=unit.ship)return {};
    }
    return ticket;
}
bool Accept(Address b,const Watch& ticket,Json& receipt) {
    if(!ticket||ticket->image!=b||ticket->accepted)return false;
    auto& w=*ticket;
    Id hour{};
    if(!landing_native::World(w,hour)||hour!=w.hour||!Colony(b,w.target)||
       !authority::OwnFleet(b,w.country,w.fleet))return false;
    const auto snap=space::ReadFleet(b,w.country,w.fleet);
    const auto before=w.replace?0u:w.prior.size();
    if(!snap.readable||!snap.controlled||!snap.owned||!snap.orders_readable||
       snap.orders.size()!=before+1||!Is(snap.fleet+CFleet::order_id,Id(w.native+1)))return false;
    for(std::size_t i=0;i<before;++i)
        if(snap.orders[i].id!=w.prior[i]||snap.orders[i].token!=w.tokens[i])return false;
    const auto& row=snap.orders.back();
    if(!row.landing||row.token!=LandToken||row.id!=w.native||row.landing_colony_id!=w.target.colony||
       row.target_planet_id!=w.target.planet||row.target_system_id!=w.target.system)return false;
    const auto roster=armies::TransportManifest(b,w.country,w.fleet);
    if(!roster||*roster!=w.manifest)return false;
    for(const auto& [id,unit]:w.soldiers){
        const auto a=Resolve(b,sdk::db::CArmy,sdk::rt::CArmy_id,id);
        if(!a||!Is(a+CArmy::ship,unit.ship))return false;
    }
    receipt.update({{"native_order_id",w.native},{"order_token",LandToken},{"colony_id",w.target.colony},
        {"target_system_id",w.target.system},{"owner_country_id",w.target.owner},{"controller_country_id",w.target.controller},
        {"order_acceptance_confirmed",true},{"queue_mode",w.replace?0:1},{"preceding_order_ids",w.prior},
        {"queue_prefix_preserved",!w.replace},{"active",row.active},{"queue_index",before}});
    std::lock_guard lock(landing_native::gate);
    auto& entries=landing_native::watched;
    std::erase_if(entries,[](const auto& weak){return weak.expired();});
    entries.emplace_back(ticket);w.accepted=true;
    return true;
}
Json Observe(Address b,const Watch& ticket) {
    Json value=Json::object();
    if(!ticket||ticket->image!=b||!ticket->accepted)return value;
    auto& w=*ticket;Id hour{},currentCombat{};
    const auto& t=w.target;
    const auto city=Resolve(b,sdk::db::CColony,sdk::rt::CColony_id,t.colony);
    const auto body=Resolve(b,sdk::db::CPlanet,sdk::rt::CPlanet_id,t.planet);
    if(!city||!body||!landing_native::World(w,hour)||!Is(city+CColony::carrier,t.planet)||
       !Is(city+CColony::carrier+4,Byte{})||!Is(body+CPlanet::colony,t.colony)||
       !Read(city+CColony::ground_combat,currentCombat))return value;
    const auto roster=armies::ReadManifest(b,w.country,w.manifest);
    if(!roster)return value;
    const auto snap=space::ReadFleet(b,w.country,w.fleet);
    const bool visible=snap.readable&&snap.owned&&snap.controlled&&snap.orders_readable;
    bool present{},active{},different{};
    if(visible)for(const auto& order:snap.orders)if(order.id==w.native){
        if(!order.landing||order.landing_colony_id!=t.colony||present)different=true;
        present=true;active=order.active;
    }
    std::lock_guard lock(landing_native::gate);
    w.conflict|=different;
    Ids landed,attackers,defenders,notArrived,absent,unverified,killed;
    bool occupied{},controlled{},allAboard=true;
    for(const auto& [id,soldier]:w.soldiers){
        const auto pos=roster->located.find(id);
        if(soldier.killed){
            killed.insert(id);allAboard=false;continue;
        }
        if(pos==roster->located.end()){
            (roster->absent.contains(id)?absent:unverified).insert(id);
            allAboard=false;continue;
        }
        const auto& p=pos->second;
        if(p.fleet!=w.fleet||p.ship!=soldier.ship)allAboard=false;
        if(p.planet!=t.planet||p.colony!=t.colony){notArrived.insert(id);continue;}
        // Another native order may send the very same army to this colony.
        // Its later position alone cannot settle this order.
        if(!soldier.dispatched){unverified.insert(id);continue;}
        if(p.combat!=InvalidId){
            if(p.combat!=currentCombat){unverified.insert(id);continue;}
            landing_native::BindCombat(w,p.combat,p.attacker);
            (p.attacker?attackers:defenders).insert(id);continue;
        }
        if(p.controller==InvalidId||p.owner==InvalidId){unverified.insert(id);continue;}
        controlled|=p.controller==w.country;
        occupied|=p.occupied_by_us==true;
        landed.insert(id);
    }
    const bool clear=currentCombat==InvalidId;
    const bool resolved=landed.size()+killed.size()==w.manifest.size()&&!w.conflict;
    const bool victory=w.result&&!w.conflict&&w.attackerWon==w.attacking;
    const bool defeat=w.result&&!w.conflict&&!victory;
    const bool eliminated=killed.size()==w.manifest.size()&&!w.conflict;
    const bool ended=visible&&!present&&!w.dispatched&&allAboard&&hour>w.hour&&!w.conflict;
    const bool complete=clear&&resolved&&!landed.empty()&&!defeat&&(!w.invade||controlled||victory);
    const bool terminal=complete||ended||defeat||(eliminated&&clear);
    value={{"planet_id",t.planet},{"colony_id",t.colony},{"native_order_id",w.native},
        {"manifest_count",w.manifest.size()},{"manifest_resolved",resolved},{"landing_terminal",terminal},
        {"landing_confirmed",complete},{"control_confirmed",clear&&controlled&&!w.conflict},{"occupied_by_us",occupied},
        {"ground_combat_observed",w.combat!=InvalidId},{"conflicting_combat",w.conflict},
        {"landed_armies",landed},{"attackers",attackers},{"defending_armies",defenders},
        {"not_arrived_armies",notArrived},{"absent_from_owned_armies",absent},{"unverified_armies",unverified},
        {"ground_loss_armies",killed},{"ground_loss_count",killed.size()},{"loss_confirmed",eliminated?Json(true):Json(nullptr)},
        {"landed_count",landed.size()},{"attacking_count",attackers.size()},{"defending_count",defenders.size()},
        {"unconfirmed_count",w.manifest.size()-landed.size()-killed.size()},
        {"ground_result_confirmed",w.result&&!w.conflict},{"ground_won",w.result&&!w.conflict?Json(victory):Json(nullptr)},
        {"disembark_observed",w.dispatched},{"ground_outcome",w.conflict?"conflicting_evidence":defeat?"defeated":
            ended?"order_ended_still_aboard":eliminated?"all_armies_lost":victory?"victorious":
            complete?"landed":!attackers.empty()||!defenders.empty()?"fighting":w.dispatched?"disembarking":
            present?(active?"active":"queued"):"unverified"}};
    if(!terminal&&visible)value.update({{"order_present",present},{"active",active},{"system_id",snap.system_id},{"in_ftl",snap.in_ftl}});
    if(w.combat!=InvalidId)value.update({{"ground_combat_id",w.combat},{"ground_combat_side",w.attacking?"attacker":"defender"}});
    if(w.result&&!w.conflict)value["ground_result_hours"]=w.finishHour;
    return value;
}
