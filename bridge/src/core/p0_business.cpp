#include "core/p0_business.hpp"
#include "core/p0.hpp"
#include "core/native_session.hpp"
#include "core/m56_evidence.hpp"
#include "domains/action_orders.hpp"
#include "domains/fleet_native.hpp"
#include "domains/move_receipt.hpp"
#include "domains/survey_receipt.hpp"
#include "domains/colonization.hpp"
#include "domains/military.hpp"
#include "domains/outpost.hpp"
#include "domains/space_station.hpp"
#include "domains/event_source.hpp"
#include "domains/event_options.hpp"
#include "domains/event_execution.hpp"
#include "domains/archaeology.hpp"
#include "domains/spy_event.hpp"
#include "domains/armies.hpp"
#include <MinHook.h>
#include <intrin.h>

namespace ai_player::m56::missions {
namespace {
using engine::Read;
using engine::Pointer;
using engine::InvalidId;
namespace fly=sdk::cmd::fleet_fly_to_coordinates;
namespace scan=sdk::cmd::survey_planet_order;
namespace settle=sdk::cmd::colonize_planet_order;
namespace station=sdk::cmd::build_orbital_station_order;
namespace choice=sdk::cmd::select_event_option;
namespace stance=sdk::cmd::switch_fleet_stance_command;
constexpr unsigned Move=4,Survey=8,Colonize=16,Outpost=32,Event=64,Transport=256,Stance=512;
static_assert(Stance==adapter("order_military_action")&&stance::fleet==fly::fleet&&stance::stance==0x24&&
    stance::kSize==0x28&&sdk::ent::CFleet::fleet_stance==0x460);
static_assert(Transport==adapter("order_army_action"));
static_assert(choice::kSize==0x1a0 && choice::id==0x28 && choice::human==0x2c && choice::scope==0x30);
struct Profile {
    unsigned bit;
    Ptr table,factory,drop,check,execute,target,queue,checkBytes,entry;
};
constexpr std::array profiles{
    Profile{Move,fly::kVtableRva,fly::kFactoryRva,0xa2c6b0,0xb532b0,0xb52de0,
        fly::target+sdk::ent::CCelestialCoordinate::origin,fly::queue,0x74894808245c8948,0x6c894810245c8948},
    Profile{Survey,scan::kVtableRva,scan::kFactoryRva,0x78e020,0xb58610,0xb57bb0,
        scan::galactic_object,scan::queue,0x54894808245c8948,0x56535508244c8948},
    Profile{Colonize,settle::kVtableRva,settle::kFactoryRva,0x1cb2a0,0xb567f0,0xb564e0,
        settle::planet,settle::queue,0x74894808245c8948,0x6c894810245c8948},
    Profile{Outpost,station::kVtableRva,station::kFactoryRva,0x78e020,0xb55530,0xb550c0,
        station::galactic_object,station::queue,0x5541544157565540,0x74894810245c8948},
    Profile{Stance,stance::kVtableRva,stance::kFactoryRva,0x1cafd0,0xb5ebb0,0xb5eb60,
        stance::stance,0,0x8b4820ec83485340,0x4c027f9039158b48}
};
static_assert(sdk::kExeTimestamp==0x6b12a621 && fly::fleet==0x20 && scan::fleet==fly::fleet &&
    settle::fleet==fly::fleet && station::fleet==fly::fleet && profiles[0].target==0x48);
using Execute=void(*)(Ptr);
std::array<Execute,profiles.size()> original{};
std::array<Ptr,profiles.size()> trampolines{};
Ptr base{};
bool isHost{};
std::atomic_uint ready{};
struct Witness {
    Stage stage{};
    Ticket t{};
    Ptr identity{}; // exact allocation equality only, never dereferenced
    Id system{InvalidId};
    std::array<Id,100> orders{};
    Id count{},primary{InvalidId};
    bool executing{};
    std::array<Id,100> prior{};
    Id oldCount{},retarget{InvalidId};
    bool dialog{};
    Id siteStep{},siteHours{};
    special_receipt::Watch stationProof;
    Id landingShip{InvalidId},landingSpecies{InvalidId};
    Id surveyShip{InvalidId},scanCount{};
    std::array<std::array<Id,3>,100> scans{};
};
std::mutex guard;
Witness local;
std::array<Witness,8> peer{};
unsigned nextPeer{};
struct StationTrack {
    Ticket ticket;
    Id native{};
    special_receipt::Watch proof;
    J terminal;
};
std::array<StationTrack,96> stationTracks;
unsigned nextStation{},nextStationRead{};
struct MoveTrack {
    Ticket ticket;
    Id native{};
    fleet_move::Watch watch;
    J terminal;
};
std::array<MoveTrack,96> moves;
unsigned nextMove{},nextMoveRead{};
struct SurveyTrack {
    Ticket ticket;
    Id native{},ship{};
    fleets::survey_receipt::Watch watch;
    J agreed;
};
std::array<SurveyTrack,96> surveys;
unsigned nextSurvey{},nextSurveyRead{};
struct LandingTrack {
    Ticket ticket;
    Id native{},ship{},species{},system{};
    colonization::landing::Watch proof;
    J dual;
};
std::array<LandingTrack,64> landings;
unsigned nextLanding{},nextLandingRead{};
J receipt;
std::string operation;
bool unknown{};
constexpr Ptr EventExecute=0xaac680;
constexpr Ptr EventEntry=0x57565518245c8948ULL;
Ptr eventHook{};
Execute originalEvent{};
struct Occurrence {
    std::uint64_t token{},shown{};
    Id definition{},date{};
    bool sent{};
    Id priorDialog{InvalidId};
    std::uint64_t dialogs{},completedDialogs{};
    event_source::Subject subject{};
    bool historyComplete{true};
};
// Mutated only under the P0 state lock on the verified Host. No event or
// scope pointer crosses a callback. Tokens are local lookup handles.
std::map<Id,Occurrence> occurrences;
std::uint64_t nextToken{},eventEpoch{};
Id eventCountry{InvalidId},initialEvent{InvalidId};
unsigned indexFor(unsigned bit) noexcept {
    for(unsigned i=0;i<profiles.size();++i)if(profiles[i].bit==bit)return i;
    return static_cast<unsigned>(profiles.size());
}
bool call(Ptr site,Ptr destination) noexcept {
    std::int32_t delta{};
    std::uint8_t op{};
    return Read(base+site,op)&&op==0xe8&&Read(base+site+1,delta)&&site+5+delta==destination;
}
bool eventProfile(Ptr detour) noexcept {
    const auto table=base+choice::kVtableRva;
    return (!detour||((detour&255)==0xe9&&(detour>>40)==(EventEntry>>40)))&&
        Pointer(base+EventExecute)==(detour?detour:EventEntry)&&Pointer(table)==base+0xaac630&&
        Pointer(table+0x38)==base+0x1c3eea0&&Pointer(table+0x40)==base+0xaad360&&
        Pointer(table+0x48)==base+EventExecute&&Pointer(base+0xaac5a0)==0x74894810245c8948ULL&&
        call(0xcd95ec,sdk::kRvaEngineAlloc)&&call(0xcd9618,0xaac5a0)&&call(0xcd9662,0xc91860)&&
        call(0xaac603,0x429980)&&call(0xaac610,0x42a270)&&call(0xaac8eb,0xa1cc10)&&
        event_source::Profile(base)&&event_options::Profile(base);
}
bool eventPayload(Ptr cmd,Ticket& t) noexcept {
    Id human{};
    if(Pointer(cmd)!=base+choice::kVtableRva||!Read(cmd+choice::human,human)||human!=InvalidId||
        !Read(cmd+choice::id,t.event)||!t.event||t.event>INT32_MAX||
        !Read(cmd+choice::event,t.definition)||t.definition>INT32_MAX||
        !Read(cmd+choice::option,t.option)||t.option>=64)return false;
    Id site=InvalidId,network=InvalidId,spy=InvalidId,sequence{};
    if(archaeology::PairedSelectionPayload(base,t.country,cmd,t.event,t.definition,t.option,t.source,site,sequence,t.astralRift)){
        t.site=site;t.archiveSequence=sequence;
        return site!=InvalidId&&sequence&&t.sequence!=sequence;
    }
    if(spy_event::PairedSelectionPayload(base,t.country,cmd,t.event,t.definition,t.option,t.source,network,spy,sequence)){
        t.spyNetwork=network;t.spyOperation=spy;t.archiveSequence=sequence;
        return network!=InvalidId&&spy!=InvalidId&&sequence&&t.sequence!=sequence;
    }
    event_source::Subject subject;
    if(!event_source::OwnedSubject(base,cmd+choice::scope,t.country,true,subject))return false;
    t.eventSubjectKind=subject.kind;t.eventSubjectId=subject.id;t.eventSubjectFleet=subject.fleet;
    return true;
}
// AAC88C..AAC8EB compares instance IDs and writes a 0x18-byte history row.
// A matching pre-existing choice cannot be attributed to this command.
bool history(const Ticket& t,bool after) noexcept {
    const auto state=Pointer(base+sdk::glob::g_CurrentGameState);
    Id n{},matches{};
    if(!state||!Read(state+0x1ac,n)||n>event_source::SelectionHistoryLimit)return false;
    const auto list=Pointer(state+0x1a0);
    if(n&&!list)return false;
    for(Id i=0;i<n;++i){
        Id id{},human{},option{};auto at=list+i*0x18;
        if(!Read(at+8,id))return false;
        if(id!=t.event)continue;
        if(!after||!Read(at+12,human)||human!=InvalidId||!Read(at+16,option)||option!=t.option)return false;
        ++matches;
    }
    Id check{};
    return matches==static_cast<Id>(after)&&Read(state+0x1ac,check)&&check==n&&
        Pointer(state+0x1a0)==list&&Pointer(base+sdk::glob::g_CurrentGameState)==state;
}
struct PendingEvent {Ptr event{};Id prior{InvalidId};bool dialog{};};
bool openEvent(const Ticket& t,PendingEvent* out=nullptr) noexcept {
    if(t.archived()){
        const auto event=t.spyOperation!=InvalidId?
            spy_event::PairedSelectionEvent(base,t.country,t.event,t.definition,t.option,t.spyNetwork,t.spyOperation,t.source,t.archiveSequence):
            archaeology::PairedSelectionEvent(base,t.country,t.event,t.definition,t.option,t.site,t.source,t.archiveSequence,t.astralRift);
        if(!event||!history(t,false))return false;
        if(out)*out={event};
        return true;
    }
    namespace row=sdk::ent::COpenPlayerEvent;
    const auto state=Pointer(base+sdk::glob::g_CurrentGameState);
    Id n{},matches{};
    if(!state||!Read(state+0x18c,n)||!n||n>16384)return false;
    const auto list=Pointer(state+0x180);
    if(!list)return false;
    for(Id i=0;i<n;++i){
        const auto open=Pointer(list+i*sizeof(Ptr));
        Id id{},country{},definition{};std::uint8_t primary{},selected{};
        if(!open||Pointer(open)!=base+0x2528dd0||!Read(open+row::id,id))return false;
        if(id!=t.event)continue;
        const auto def=Pointer(Pointer(open+row::event));
        event_source::Subject subject;
        std::uint64_t definitionScope{};
        if(!def||!Read(def+8,definition)||definition!=t.definition||
           !Read(open+row::country,country)||country!=t.country||!Read(open+row::primary,primary)||primary!=1||
           !Read(open+0x190,selected)||selected>1||
           !event_source::OwnedSubject(base,open+row::scope,country,true,subject)||
           !Read(def+0xB0,definitionScope)||subject.kind!=definitionScope||
           subject.kind!=t.eventSubjectKind||subject.id!=t.eventSubjectId||subject.fleet!=t.eventSubjectFleet)return false;
        const auto classification=event_source::Classify(def,[](Ptr at,auto& value){return Read(at,value);});
        if(classification!=event_source::Definition::ordinary&&classification!=event_source::Definition::special)
            return false;
        PendingEvent active;active.event=def;
        if(selected&&!event_source::DialogSelected(open,def,active.prior,[](Ptr at,auto& value){return Read(at,value);}))return false;
        Id count{};std::uint8_t dialog{};
        const auto list=Pointer(def+0x628);
        if(!list||!Read(def+0x634,count)||count>64||t.option>=count)return false;
        const auto option=Pointer(list+16*t.option);
        if(!option||!Read(option+0x4eb,dialog)||dialog>1)return false;
        active.dialog=dialog!=0;
        if(out)*out=active;
        ++matches;
    }
    Id check{};
    return matches==1&&Read(state+0x18c,check)&&check==n&&Pointer(state+0x180)==list&&
        Pointer(base+sdk::glob::g_CurrentGameState)==state&&history(t,false);
}
bool siteClock(Ptr world,Id& step,Id& hours) noexcept {
    Id days{},sub{};
    if(!world||!Read(world+0xc4,days)||days>UINT32_MAX/10-1||!Read(world+8,sub)||sub>=10||
       !Read(world+sdk::rt::CGameState_date_hours,hours))return false;
    step=days*10+sub;return step!=0;
}
bool removedEvent(Id event) noexcept {
    const auto game=Pointer(base+sdk::glob::g_CurrentGameState);
    const auto list=Pointer(game+0x180);
    Id count{},n{};
    if(!game||!Read(game+0x18c,count)||count>16384||(count&&!list))return false;
    for(Id i=0;i<count;++i){
        auto open=Pointer(list+sizeof(Ptr)*i);Id id{};
        if(!open||Pointer(open)!=base+0x2528dd0||!Read(open+0x180,id)||id==event)return false;
    }
    return Read(game+0x18c,n)&&count==n&&Pointer(game+0x180)==list;
}
bool profile(unsigned i,Ptr detour) noexcept {
    const auto& p=profiles[i];
    const auto table=base+p.table;
    if(Pointer(table)!=base+p.drop||Pointer(table+0x38)!=base+0x1c3eea0||
       Pointer(table+0x40)!=base+p.check||Pointer(table+0x48)!=base+p.execute||
       Pointer(base+p.check)!=p.checkBytes||!call(p.factory+9,sdk::kRvaEngineAlloc)||
       Pointer(base+p.execute)!=(detour?detour:p.entry)||
       (detour&&((detour&255)!=0xe9||(detour>>40)!=(p.entry>>40))))return false;
    switch(p.bit){
    case Move:return call(0xb534e2,0xd94370)&&call(0xb53018,0xd88ab0)&&call(0xb530d2,0xd89120);
    case Survey:return call(0xcd702a,p.check)&&call(0xcd7056,0xc91860)&&call(0xb57b4e,0xd89120)&&
        call(0xb57c36,0xd88ab0)&&call(0xb58908,0x9655d0);
    case Colonize:return call(0xcd5b47,p.check)&&call(0xcd5b71,0xc91860)&&call(0xb56622,0xd89120)&&
        call(0xb56903,0xf2a6d0)&&call(0xb56a32,0xe02360)&&colonization::Available(base);
    case Outpost:return call(0xd55dbc,p.check)&&call(0xb5516a,0xdfda60)&&call(0xb551e9,0xd89120)&&
        call(0xb552ef,0x965480)&&call(0xb6efca,0xd89120)&&outpost::Profile(base,detour);
    case Stance:{
        std::uint8_t op{};std::int32_t rel{};
        return Read(base+0xb5eba4,op)&&op==0xe9&&Read(base+0xb5eba5,rel)&&0xb5eba9+rel==0xd92960&&
            Pointer(base+0xd929a1)==0xfa83000004609389ULL&&call(0xd929eb,0xd89120);
    }
    default:return false;
    }
}
Witness* locate(const Ticket& t) noexcept;
special_receipt::Watch stationWatch(const Ticket& t) noexcept{
    try{
        const auto builder=space::ReadFleet(base,t.country,t.fleet);
        if(!builder.readable||!builder.owned||!builder.controlled||!builder.constructor)return {};
        const auto cls=t.stationClass?t.stationClass:action_orders::OutpostClass;
        const auto planet=t.stationClass?t.stationPlanet:outpost::PrimaryStar(base,t.target);
        const auto key=t.stationClass?space::OrbitalClass(base,cls):std::string("shipclass_outpost");
        if(!key.starts_with("shipclass_")||planet==InvalidId)return {};
        auto watch=special_receipt::ArmStation(base,t.country,t.fleet,builder.ship_id,t.target,planet,key.substr(10),cls);
        if(!watch)return {};
        std::unique_lock lock(guard,std::try_to_lock);
        if(!lock)return {};
        auto w=locate(t);
        if(!w||!w->executing)return {};
        return w->stationProof=std::move(watch);
    }catch(...){return {};}
}
template<unsigned I> void onExecute(Ptr command){
    Ticket t{};
    if(reinterpret_cast<Ptr>(_ReturnAddress())==base+0x1c1d66b)t=before(command);
    if(t.bit==Outpost){
        special_receipt::Capture capture(stationWatch(t));
        original[I](command);
    }else original[I](command);
    if(t.bit)after(t);
}
void onEventExecute(Ptr command){
    Ticket t{};
    // Do not bind local/solo execution, or a nested call, to a paired order.
    if(reinterpret_cast<Ptr>(_ReturnAddress())==base+0x1c1d66b&&!event_execution::current.call.command)
        t=before(command);
    originalEvent(command);
    if(t.bit==Event)after(t);
}
bool payload(Ptr c,const Profile& p,Ticket& t) noexcept {
    std::uint16_t queue{};
    if(!c||Pointer(c)!=base+p.table||!Read(c+fly::fleet,t.fleet)||t.fleet==InvalidId||
       !Read(c+p.target,t.target)||(t.target==InvalidId&&p.bit!=Outpost&&p.bit!=Survey))return false;
    t.bit=p.bit;
    if(p.bit==Stance)return t.target<=2;
    if(!Read(c+p.queue,queue)||queue>1)return false;
    t.replace=queue==0;
    if(p.bit==Move){
        std::uint16_t flags{};
        return Pointer(c+fly::target)==base+sdk::vt::CCelestialCoordinate&&
            Read(c+0x30,t.point.x)&&Read(c+0x38,t.point.y)&&t.point.valid()&&
            !Pointer(c+0x40)&&Read(c+0x4c,flags)&&!flags;
    }
    if(p.bit==Colonize)return true;
    Id kind{},holder{};std::uint8_t cls{};
    if(p.bit==Survey&&t.target==InvalidId){
        if(Pointer(c+scan::deposit_holder)!=base+0x2528b70||!Read(c+scan::deposit_holder+8,kind)||kind||
           !Read(c+scan::deposit_holder+12,t.surveyPlanet)||t.surveyPlanet==InvalidId)return false;
        t.target=action_orders::PlanetSystem(base,t.surveyPlanet);
        return t.target!=InvalidId;
    }
    if(p.bit==Outpost&&t.target==InvalidId){
        if(Pointer(c+station::deposit_holder)!=base+0x2528b70||!Read(c+0x30,kind)||kind!=0||
           !Read(c+0x34,t.stationPlanet)||t.stationPlanet==InvalidId||!Read(c+station::class_,t.stationClass)||
           (t.stationClass!=5&&t.stationClass!=6&&t.stationClass!=9))return false;
        t.target=action_orders::PlanetSystem(base,t.stationPlanet);
        return t.target!=InvalidId;
    }
    return Pointer(c+scan::deposit_holder)==base+0x2528b70&&Read(c+0x30,kind)&&kind==3&&
        Read(c+0x34,holder)&&holder==InvalidId&&
        (p.bit!=Outpost||(Read(c+station::class_,cls)&&cls==action_orders::OutpostClass));
}
// B52DE0 transports the fleet reference, not the selected army. Reconstruct
// the entire manifest independently on each machine, including both links.
// A mixed or partially legible fleet belongs to neither movement route.
bool passengers(Ticket& t) noexcept try {
    using namespace sdk::ent;
    const auto f=engine::Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,t.fleet);
    const auto ships=Pointer(f+CFleet::ships);
    Id n{},end{};
    if(!f||!ships||!Read(f+CFleet::ships+12,n)||!n||n>army_receipts::Limit)return false;
    std::shared_ptr<Passengers::Rows> manifest;
    std::set<Id> units,vessels;
    t.count=0;
    for(Id i=0;i<n;++i){
        Id sid{},aid{},ref{};std::uint8_t alive{};
        if(!Read(ships+4*i,sid)||sid==InvalidId)return false;
        const auto ship=engine::Resolve(base,sdk::db::CShip,sdk::rt::CShip_id,sid);
        if(!ship||!Read(ship+CShip::fleet,ref)||ref!=t.fleet||!Read(ship+CShip::army,aid))return false;
        if(aid==InvalidId)continue;
        if(i!=t.count)return false;
        const auto a=engine::Resolve(base,sdk::db::CArmy,sdk::rt::CArmy_id,aid);
        if(!a||!Read(a+CArmy::owner,ref)||ref!=t.country||!Read(a+CArmy::alive,alive)||alive!=1||
           !Read(a+CArmy::ship,ref)||ref!=sid||!Read(a+CArmy::colony,ref)||ref!=InvalidId||
           !Read(a+CArmy::ground_combat,ref)||ref!=InvalidId)return false;
        if(!units.insert(aid).second||!vessels.insert(sid).second)return false;
        if(!manifest){manifest=std::make_shared<Passengers::Rows>();manifest->reserve(n);}
        manifest->emplace_back(aid,sid);++t.count;
    }
    if(t.count&&t.count!=n)return false;
    t.passengers.values=std::move(manifest);
    t.bit=t.count?Transport:Move;
    return Pointer(f+CFleet::ships)==ships&&Read(f+CFleet::ships+12,end)&&end==n&&
        engine::Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,t.fleet)==f;
}catch(...){return false;}
J manifest(const Ticket& t){
    J rows=J::array();
    for(Id i=0;i<t.count;++i)rows.push_back(J::array({t.passengers[i].first,t.passengers[i].second}));
    return rows;
}
// Stance owns no queue replacement mode. Native stance side effects belong
// to the engine and are never reported as independently confirmed orders.
bool posture(Ticket& t) noexcept {
    const auto f=engine::Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,t.fleet);
    return military::StanceTransition(f,t.target,t.previous);
}
Ticket decode(Ptr cmd,bool serial) noexcept {
    const auto available=ready.load();
    if(!available||!cmd)return {};
    const auto vt=Pointer(cmd);
    if((available&Event)&&vt==base+choice::kVtableRva){
        Ticket t{};t.country=targetCountry();t.bit=Event;
        std::uint8_t flag{};
        if(t.country==InvalidId||!Read(cmd+0x16,flag)||flag!=1||!Read(cmd+8,t.source)||t.source==InvalidId||
           !Read(cmd+0x18,t.sequence)||t.sequence==InvalidId||bool(t.sequence)!=serial||!eventPayload(cmd,t))return {};
        return t;
    }
    for(auto& p:profiles)if((p.bit&available)&&vt==base+p.table){
        Ticket t{};std::uint8_t flag{};
        if(!Read(cmd+0x16,flag)||flag!=1||!Read(cmd+8,t.source)||t.source==InvalidId||
           !Read(cmd+0x18,t.sequence)||t.sequence==InvalidId||bool(t.sequence)!=serial||
           !payload(cmd,p,t))return {};
        t.country=targetCountry();
        if(t.country==InvalidId||!authority::OwnFleet(base,t.country,t.fleet)||
           (t.bit==Move&&!passengers(t))||(t.bit==Stance&&!posture(t)))return {};
        return t;
    }
    return {};
}
Witness* locate(const Ticket& t) noexcept {
    if(isHost)return local.t==t?&local:nullptr;
    for(auto& w:peer)if(w.t==t)return &w;
    return nullptr;
}
Ptr fleet(Id id) noexcept {return engine::Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,id);}
bool empty(Ptr f) noexcept {
    Id n{};
    const auto none=Pointer(base+0x3358200);
    return f&&none&&Pointer(f+0x2c8)==none&&Read(f+0x2e4,n)&&!n;
}
// Ticket can hold an immutable shared manifest. Keep its destructor out
// of the MSVC structured-exception frames below.
bool checkPayload(Ptr cmd,const Profile& p,const Ticket& wanted) noexcept {
    Ticket check{};
    return payload(cmd,p,check)&&check.fleet==wanted.fleet&&check.target==wanted.target&&
        check.replace==wanted.replace&&check.stationClass==wanted.stationClass&&check.stationPlanet==wanted.stationPlanet&&
        check.surveyPlanet==wanted.surveyPlanet&&check.point==wanted.point;
}
bool make(Ptr& cmd,const Profile& p,const Ticket& wanted) noexcept {
    __try {
        cmd=reinterpret_cast<Ptr(*)()>(base+p.factory)();
        Id initial{};std::uint8_t flag{};std::uint16_t mode{};
        if(!cmd||Pointer(cmd)!=base+p.table||!Read(cmd+8,initial)||initial!=InvalidId||
           !Read(cmd+0x16,flag)||flag||!Read(cmd+0x18,initial)||initial||
           !Read(cmd+fly::fleet,initial)||initial!=InvalidId||!Read(cmd+p.target,initial)||
           initial!=(p.bit==Stance?0:InvalidId)||(p.queue&&(!Read(cmd+p.queue,mode)||mode)))return false;
        *reinterpret_cast<Id*>(cmd+fly::fleet)=wanted.fleet;
        *reinterpret_cast<Id*>(cmd+p.target)=wanted.target;
        if(p.bit==Move){
            *reinterpret_cast<std::int64_t*>(cmd+0x30)=wanted.point.x;
            *reinterpret_cast<std::int64_t*>(cmd+0x38)=wanted.point.y;
        }
        if(p.bit==Survey&&wanted.surveyPlanet!=InvalidId){
            *reinterpret_cast<Id*>(cmd+scan::galactic_object)=InvalidId;
            *reinterpret_cast<Id*>(cmd+scan::deposit_holder+8)=0;
            *reinterpret_cast<Id*>(cmd+scan::deposit_holder+12)=wanted.surveyPlanet;
        }
        if(p.bit==Outpost){
            *reinterpret_cast<std::uint8_t*>(cmd+station::class_)=wanted.stationClass?wanted.stationClass:action_orders::OutpostClass;
            if(wanted.stationClass){
                *reinterpret_cast<Id*>(cmd+station::galactic_object)=InvalidId;
                *reinterpret_cast<Id*>(cmd+0x30)=0;
                *reinterpret_cast<Id*>(cmd+0x34)=wanted.stationPlanet;
            }
        }
        // Default and append always use the native tail. Only a separately
        // granted replacement may enter B52F8A / B57C36 / B5654D / B5512B.
        if(p.queue)*reinterpret_cast<std::uint8_t*>(cmd+p.queue)=wanted.replace?0:1;
        return reinterpret_cast<bool(*)(Ptr,void*)>(base+p.check)(cmd,nullptr)&&checkPayload(cmd,p,wanted);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
Id number(const J& p,const char* key){
    const auto i=p.find(key);
    return i!=p.end()&&i->is_number_integer()&&*i>=0&&*i<InvalidId?i->get<Id>():InvalidId;
}
bool checkChoice(Ptr cmd,const event_source::Row& r,Id option) noexcept {
    Ticket t{};t.country=r.country;
    return eventPayload(cmd,t)&&!t.archived()&&t.event==r.id&&t.definition==r.definition&&t.option==option&&
        t.eventSubjectKind==r.subject.kind&&t.eventSubjectId==r.subject.id&&t.eventSubjectFleet==r.subject.fleet;
}
bool makeChoice(Ptr& cmd,const event_source::Row& r,Id option) noexcept {
    // CD95EC..CD9618, the same engine allocator, selected definition handle,
    // copied event scope, original option and instance, and no human actor.
    using Construct=Ptr(*)(Ptr,Ptr,Ptr,Id,Id,Id);
    const auto handle=Pointer(r.open+sdk::ent::COpenPlayerEvent::event);
    if(!handle||Pointer(handle)!=r.event)return false;
    __try {
        const auto storage=reinterpret_cast<Ptr(*)(std::size_t)>(base+sdk::kRvaEngineAlloc)(choice::kSize);
        if(!storage||reinterpret_cast<Construct>(base+0xaac5a0)(storage,handle,r.scope,option,r.id,InvalidId)!=storage||
           Pointer(storage)!=base+choice::kVtableRva)return false;
        cmd=storage;
        Id source{},sequence{};std::uint8_t flag{};
        return Read(cmd+8,source)&&source==InvalidId&&Read(cmd+0x16,flag)&&!flag&&Read(cmd+0x18,sequence)&&!sequence&&
            checkChoice(cmd,r,option)&&
            reinterpret_cast<bool(*)(Ptr,void*)>(base+0xaad360)(cmd,nullptr);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool currentEvent(Ptr image,Id country) noexcept {
    const auto frame=session::current();
    return image==base&&isHost&&country==eventCountry&&initialEvent!=InvalidId&&
        frame.identified()&&frame.host&&frame.epoch==eventEpoch&&(ready.load()&Event)&&
        p0::events_held(country)&&eventHook&&eventProfile(eventHook);
}
bool chosen(const Occurrence& o,const event_source::Row& r,const J& p){
    return !o.sent&&o.definition==r.definition&&o.date==r.date&&o.priorDialog==r.dialog&&o.subject==r.subject&&
        p.contains("event_token")&&p.at("event_token")==std::to_string(o.token);
}
const char* prepareChoice(Ptr image,Id country,Id source,const J& p,Ptr& cmd,J& out){
    const auto id=number(p,"event_instance_id"),option=number(p,"option_index");
    if(!currentEvent(image,country)||p.size()!=4||!yes(p,"commit")||
       !occurrences.contains(id)||option>=64)return "event_scope_or_commit_required";
    const auto& entry=occurrences.at(id);
    const auto page=event_source::ReadMultiplayer(image,country);
    if(!page||page->last_id<initialEvent||!page->open.contains(id))return "event_not_open";
    const auto& r=page->open.at(id);
    const bool dialog=(entry.dialogs&(1ULL<<option))!=0;
    if(!chosen(entry,r,p)||!(entry.shown&(1ULL<<option))||
       (dialog&&(!entry.historyComplete||r.dialog==option||entry.completedDialogs&(1ULL<<option)))||!event_execution::Ready()||
       !event_options::Legal(image,r.event,r.scope,true,option,dialog))return "option_not_shown_or_unavailable";
    if(!event_options::ChoiceAvailable(image,r.event,r.scope,{entry.historyComplete,r.dialog!=InvalidId}))return "forced_or_unique_option";
    if(!event_source::MultiplayerRecheck(image,r)||!makeChoice(cmd,r,option)||
       !event_options::Legal(image,r.event,cmd+choice::scope,true,option,dialog)||
       !event_source::MultiplayerRecheck(image,r))return "event_changed_or_validation_failed";
    out={{"country_id",country},{"source",source},{"method","resolve_event"},{"event_token",p.at("event_token")},
         {"subject_kind",event_source::SubjectKind(r.subject.kind)},{"subject_id",r.subject.id},
         {"subject_fleet_id",r.subject.fleet==InvalidId?J(nullptr):J(r.subject.fleet)},
         {"open_on_binding",id<=initialEvent},{"dialog_history_complete",entry.historyComplete},
         {"event_instance_id",id},{"event_definition",r.definition},{"option_index",option},
         {"selection_kind",dialog?"dialog_only":"resolve"}};
    return nullptr;
}
}
void beginHold(Ptr image,Id country,std::uint64_t epoch) noexcept {
    eventCountry=country;eventEpoch=epoch;initialEvent=InvalidId;occurrences.clear();
    const auto game=Pointer(image+sdk::glob::g_CurrentGameState);
    Id last{};
    if(!game||!Read(game+sdk::ent::CGameState::last_event_id,last))return;
    if(last<=INT32_MAX)initialEvent=last;
    else if(last==InvalidId){
        Id count{},historyCount{};
        if(Read(game+0x18c,count)&&!count&&Read(game+0x1ac,historyCount)&&!historyCount)initialEvent=0;
    }
}
J queryEvent(Ptr image,Id country,std::string_view method,const J& p){
    auto fail=[](const char* why){return J{{"status","unavailable_action"},{"reason",why},{"submitted",false}};};
    if(!currentEvent(image,country))return fail("active_strategy_event_source_required");
    const auto id=number(p,"event_instance_id"),offset=p.contains("offset")?number(p,"offset"):0u;
    const auto limit=p.contains("limit")?number(p,"limit"):8u;
    if(!limit||limit>32||offset>16384||(p.contains("event_instance_id")&&id>INT32_MAX))return fail("invalid_event_page");
    const auto page=event_source::ReadMultiplayer(image,country);
    if(!page||page->last_id<initialEvent)return fail("event_snapshot_unavailable");
    auto metadata=[&](const event_source::Row& r,const Occurrence& o){
        auto done=J::array();
        for(Id i=0;i<64;++i)if(o.completedDialogs&(1ULL<<i))done.push_back(i);
        return J{{"country_id",country},{"event_instance_id",r.id},{"event_token",std::to_string(o.token)},
            {"subject_kind",event_source::SubjectKind(r.subject.kind)},{"subject_id",r.subject.id},
            {"subject_fleet_id",r.subject.fleet==InvalidId?J(nullptr):J(r.subject.fleet)},
            {"open_on_binding",r.id<=initialEvent},{"dialog_history_complete",o.historyComplete},
            {"previous_dialog_option",r.dialog==InvalidId?J(nullptr):J(r.dialog)},{"completed_dialog_options",done},{"dialog_step",done.size()},
            {"event_key",r.key},{"event_kind",r.special?"special":"ordinary"},{"deadline_game_hour",r.timed?J(r.date):J(nullptr)},{"primary",r.primary}};
    };
    if(method=="get_pending_events"){
        std::erase_if(occurrences,[&](const auto& x){return !page->open.contains(x.first);});
        J rows=J::array();Id count{};
        for(const auto& [ref,r]:page->open){
            // The current page has already excluded closed, hidden, expired
            // and resolved instances. Bind a live inherited instance to a new
            // local token. Older dialog branches cannot be reconstructed.
            if((id!=InvalidId&&id!=ref)||!r.primary||r.country!=country||page->history.contains(ref))continue;
            auto& o=occurrences[ref];
            if(!o.token||(!o.sent&&(o.subject!=r.subject||o.date!=r.date||o.definition!=r.definition||o.priorDialog!=r.dialog))){
                o={++nextToken,0,r.definition,r.date,false,r.dialog};
                o.subject=r.subject;
                if(r.dialog<64){o.completedDialogs=1ULL<<r.dialog;o.historyComplete=false;}
            }
            if(o.sent||o.date!=r.date||o.subject!=r.subject||o.definition!=r.definition||o.priorDialog!=r.dialog||
               count++<offset||rows.size()>=limit)continue;
            rows.push_back(metadata(r,o));
        }
        auto next=offset+rows.size();
        return {{"status","ok"},{"pending_events",rows},{"total_count",count},{"offset",offset},
            {"returned_count",rows.size()},{"has_more",next<count},{"next_offset",next<count?J(next):J(nullptr)},
            {"readback_complete",!page->unresolvedSubjects&&!page->unaddressableOptions},
            {"unresolved_subject_count",page->unresolvedSubjects},{"unaddressable_options_count",page->unaddressableOptions},
            {"coverage","open_primary_owned_subjects_on_strategy_hold"}};
    }
    if(method!="get_event_details"||!occurrences.contains(id)||!page->open.contains(id))return fail("event_not_open");
    auto& o=occurrences.at(id);const auto& r=page->open.at(id);
    if(!chosen(o,r,p))return fail("event_instance_changed");
    auto result=event_options::Details(image,r.event,r.scope,true,offset,limit,
        {event_execution::Ready()&&o.historyComplete,r.dialog!=InvalidId});
    if(!result.is_object()||!result.contains("options")||!result.at("options").is_array())
        return fail("event_changed_or_unreadable");
    if(r.dialog!=InvalidId)result["dialog_response"]=event_options::DialogResponse(image,r);
    if(!event_source::MultiplayerRecheck(image,r))return fail("event_changed_or_unreadable");
    result["selection_available"]=event_execution::Ready()&&result.value("requires_resolution",false);
    if(result.at("selection_available")!=true)o.shown=o.dialogs=0;
    for(auto& item:result.at("options")){
        const auto index=number(item,"option_index");
        if(index>=64)continue;
        const auto bit=1ULL<<index;o.shown&=~bit;o.dialogs&=~bit;
        if(item.value("selection_kind","")=="dialog_only"&&(!o.historyComplete||(o.completedDialogs&bit))){
            item["allowed"]=false;item["blocked_reason"]=(o.completedDialogs&bit)?
                "dialog_option_already_executed":"prior_dialog_history_unavailable";
            continue;
        }
        if(result.at("selection_available")==true&&yes(item,"allowed")){
            o.shown|=bit;
            if(item.value("selection_kind","")=="dialog_only")o.dialogs|=bit;
        }
    }
    result.update(metadata(r,o));result["status"]="ok";
    return result;
}
bool observingOutpost(Ptr image) noexcept {
    return (ready.load()&Outpost)&&image==base&&Pointer(image+profiles[3].execute)==trampolines[3];
}
unsigned nativeAdapters() noexcept {return ready.load();}
bool observingStance(Ptr image) noexcept {
    if(!(ready.load()&Stance)||image!=base)return false;
    const auto i=indexFor(Stance);
    return i<profiles.size()&&original[i]&&trampolines[i]&&profile(i,trampolines[i]);
}
namespace {
bool dropMenu(Ptr cmd) noexcept {
    __try{
        if(!cmd||Pointer(cmd)!=base+stance::kVtableRva||Pointer(Pointer(cmd))!=base+0x1cafd0)return false;
        reinterpret_cast<void(*)(Ptr,unsigned)>(base+0x1cafd0)(cmd,1);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
}
std::optional<bool> stanceMenu(Ptr image,Ptr state,Id country,Id id,Id desired) noexcept {
    try{
        const auto idler=Pointer(image+sdk::glob::g_CurrentInGameIdler);
        Ptr loading{};std::uint8_t mp{},busy{};
        if(!observingStance(image)||country!=targetCountry()||!state||!idler||
           !Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp)||mp!=1||
           !Read(idler+sdk::rt::CInGameIdler_busy,busy)||busy||
           !Read(image+sdk::glob::s_pLoadGameProgress,loading)||loading||
           Pointer(image+sdk::glob::g_CurrentGameState)!=state)return {};
        Ticket t{country,0,0,id,desired,Stance};
        if(!authority::OwnFleet(image,country,id)||!posture(t))return false;
        const auto f=space::ReadFleet(image,country,id);
        if(!f.owned||!f.controlled||!f.readable)return false;
        Ptr cmd{};
        const auto ok=make(cmd,profiles[indexFor(Stance)],t);
        if(!dropMenu(cmd)||Pointer(image+sdk::glob::g_CurrentGameState)!=state||
            !authority::OwnFleet(image,country,id))return {};
        return ok;
    }catch(...){return {};}
}
unsigned switchRole(bool host) noexcept {
    std::lock_guard lock(guard);
    isHost=host;local={};peer={};nextPeer=0;receipt=nullptr;operation.clear();unknown=false;
    stationTracks={};nextStation=nextStationRead=0;
    moves={};nextMove=nextMoveRead=0;
    surveys={};nextSurvey=nextSurveyRead=0;
    landings={};nextLanding=nextLandingRead=0;
    occurrences.clear();eventCountry=initialEvent=InvalidId;eventEpoch=0;
    archaeology::ResetPairedArchive();
    spy_event::ResetPairedArchive();
    return ready.load();
}
unsigned install(Ptr image,bool host) noexcept {
    if(!image||base)return 0;
    base=image;isHost=host;
    unsigned bits=0;
    if(eventProfile(0)&&event_execution::Install(image)){
        const auto entry=reinterpret_cast<void*>(base+EventExecute);
        if(MH_CreateHook(entry,reinterpret_cast<void*>(&onEventExecute),reinterpret_cast<void**>(&originalEvent))==MH_OK){
            if(originalEvent&&MH_EnableHook(entry)==MH_OK){
                const auto detour=Pointer(base+EventExecute);
                if(detour&&eventProfile(detour)){eventHook=detour;bits|=Event;}
                else MH_DisableHook(entry);
            }
            if(!eventHook){MH_RemoveHook(entry);originalEvent=nullptr;}
        }
    }
    constexpr std::array<Execute,profiles.size()> callbacks{&onExecute<0>,&onExecute<1>,&onExecute<2>,&onExecute<3>,&onExecute<4>};
    for(unsigned i=0;i<profiles.size();++i){
        if(!profile(i,0))continue;
        if(profiles[i].bit==Outpost&&(!special_receipt::Install(image)||!special_receipt::StationReady(image)))continue;
        auto entry=reinterpret_cast<void*>(base+profiles[i].execute);
        if(MH_CreateHook(entry,reinterpret_cast<void*>(callbacks[i]),reinterpret_cast<void**>(&original[i]))!=MH_OK)continue;
        if(!original[i]||MH_EnableHook(entry)!=MH_OK){MH_RemoveHook(entry);original[i]=nullptr;continue;}
        auto value=Pointer(base+profiles[i].execute);
        if(!value||!profile(i,value)){
            MH_DisableHook(entry);MH_RemoveHook(entry);original[i]=nullptr;continue;
        }
        trampolines[i]=value;
        bits|=profiles[i].bit;
        if(profiles[i].bit==Move)bits|=Transport;
    }
    ready.store(bits);
    return bits;
}
const char* prepare(Ptr image,Id country,Id source,unsigned bit,const J& p,Ptr& cmd,J& out){
    if(bit==Event){
        const auto& keys=choice_receipt::schema(p);
        if(p.value(keys.stage,"")!="select")return prepareChoice(image,country,source,p,cmd,out);
        if(!keys.target(p))return "invalid_archived_event_target";
        if(!isHost||image!=base||!(ready.load()&Event)||!eventHook||!eventProfile(eventHook)||
           country!=targetCountry()||!p0::events_held(country)||!p.contains("archive_operation_id")||
           !token(p.at("archive_operation_id")))return keys.spy?"paired_spy_selection_profile_unavailable":"paired_site_selection_profile_unavailable";
        auto native=p;
        native.erase("archive_operation_id");
        native["archive_source"]=source;
        if(keys.spy){
            if(!spy_event::PreparePairedSelection(image,country,native,cmd,out))return "spy_selection_preflight_failed";
        }else if(!archaeology::PreparePairedSelection(image,country,native,cmd,out))return "site_selection_preflight_failed";
        if(!keys.same(out,p))return "archived_event_source_mismatch";
        out.update({{"method","resolve_event"},{"country_id",country},{"source",source},
            {keys.stage,"select"},{"archive_operation_id",p.at("archive_operation_id")},
            {"archive_sequence",p.at("archive_sequence")},{"completion_confirmed",false}});
        return nullptr;
    }
    const auto i=indexFor(bit==Transport?Move:bit);
    if(!isHost||image!=base||!(bit&ready.load())||i>=profiles.size()||!profile(i,trampolines[i]))
        return "fleet_command_profile_unavailable";
    if(bit==Stance){
        const auto id=number(p,"fleet_id"),desired=number(p,"stance");
        Ticket t{country,source,0,id,desired,bit};
        if(p.size()!=3||p.value("action","")!="stance"||id==InvalidId||!authority::OwnFleet(base,country,id)||
           !posture(t))return "supported_stance_transition_required";
        const auto f=space::ReadFleet(base,country,id);
        if(!f.owned||!f.controlled||!f.readable||!make(cmd,profiles[i],t))return "native_stance_validation_failed";
        out.update({{"country_id",country},{"source",source},{"method","order_military_action"},
            {"action","stance"},{"fleet_id",id},{"stance",desired},{"stance_before",t.previous}});
        return nullptr;
    }
    for(auto& [k,v]:p.items()){
        if(bit==Outpost&&p.contains("planet_id")&&p.contains("station_type")&&
           (k=="planet_id"||(k=="station_type"&&v.is_string())))continue;
        if(bit==Transport){
            if(k=="army_id"||k=="fleet_id"||k=="target_system_id"||(k=="action"&&v=="move"))continue;
            return "p0_transport_move_only";
        }
        if(bit==Move&&(k=="target_x_raw"||k=="target_y_raw"))continue;
        if(k=="fleet_id"||k==(bit==Colonize?"planet_id":"target_system_id")||(bit==Survey&&k=="planet_id")||
           (k=="ship_id"&&bit!=Colonize))continue;
        if((k=="append_queue"||k=="replace_current")&&v.is_boolean())continue;
        return "p0_idle_fleet_fields_only";
    }
    const Id id=number(p,"fleet_id"),ship=number(p,"ship_id");
    Id target=number(p,bit==Colonize?"planet_id":"target_system_id");
    Id surveyPlanet=InvalidId;
    if(bit==Survey&&p.contains("planet_id")){
        surveyPlanet=number(p,"planet_id");
        if(surveyPlanet==InvalidId)return "invalid_survey_planet";
        auto system=space::VisibleBodySystem(base,country,surveyPlanet);
        if(system==InvalidId||(p.contains("target_system_id")&&target!=system))return "survey_body_not_visible_in_system";
        target=system;
        out["planet_id"]=surveyPlanet;
    }
    if(id==InvalidId||target==InvalidId||(p.contains("ship_id")&&ship==InvalidId)||
       !authority::OwnFleet(base,country,id))return "fleet_or_target_invalid";
    Ticket wanted{country,source,0,id,target,bit};
    if(bit==Move&&!fleet_move::Point::parse(p,wanted.point))return "invalid_local_coordinates";
    wanted.surveyPlanet=surveyPlanet;
    const bool append=yes(p,"append_queue"),replace=yes(p,"replace_current");
    if(append&&replace)return "mutually_exclusive_queue_modes";
    wanted.replace=replace;
    auto chosen=ship;
    if(bit==Move||bit==Transport){
        if(!passengers(wanted)||wanted.bit!=bit)return "use_explicit_transport_or_check_fleet";
        if(bit==Transport){
            const auto army=number(p,"army_id");
            if(p.size()!=4||army==InvalidId||!armies::InTransport(base,country,army,id))
                return "transport_army_not_present";
            for(Id j=0;j<wanted.count;++j)if(wanted.passengers[j].first==army)chosen=wanted.passengers[j].second;
            if(chosen==InvalidId)return "transport_ship_unavailable";
            out.update({{"action","move"},{"army_id",army},{"transport_manifest",manifest(wanted)}});
        }
    }
    const auto f=space::ReadFleet(base,country,id,chosen);
    if(!f.owned||!f.controlled||!f.readable||!f.ship||!f.spatial_readable||f.evading||f.in_ftl||
       military::InCombat(f.fleet)!=false)return "noncombat_fleet_required";
    if(!append&&!replace&&(!f.idle||!empty(f.fleet)))return "idle_fleet_required";
    if(append||replace){
        if(!f.orders_readable||f.order_count!=f.orders.size()||f.order_count>fleet_native::QueueLimit||
           (append&&f.order_count==fleet_native::QueueLimit)||(replace&&f.orders.empty()))return "readable_existing_queue_required";
        for(auto& o:f.orders)
            if(o.id==InvalidId||o.colonize||(append&&o.active&&o.token==fleet_native::ReplacedOnAppend)||
               (replace&&!o.move&&!o.survey)||(bit==Outpost&&o.outpost&&(o.target_system_id==target||o.target_system_id==InvalidId)))
                return "queue_contains_committed_or_ambiguous_order";
        out["append_queue"]=append;out["replace_current"]=replace;
    }
    const Id system=bit==Colonize?action_orders::PlanetSystem(base,target):target;
    if(system==InvalidId)return "target_system_unknown";
    const auto s=space::ReadSurveyState(base,country,system);
    if(!s.known||!s.readable||s.country!=f.country||s.system_id!=system)return "target_system_unknown";
    if((bit==Move||bit==Transport)&&system==f.system_id&&!fleet_move::Point::supplied(p))return "already_at_target";
    if(bit==Survey&&(!f.science||!f.leader_readable||!f.has_leader||!f.scientist||!f.can_survey||
        !s.survey_readable||!s.total_holders||s.surveyed))return "scientist_or_survey_target_unavailable";
    if(surveyPlanet!=InvalidId&&std::ranges::find(s.unsurveyed_planets,surveyPlanet)==s.unsurveyed_planets.end())
        return "survey_body_already_surveyed_or_missing";
    if(bit==Colonize){
        if(!f.colonizer||(!append&&!replace&&!f.native_queue_empty)||f.colonizing_species_id==InvalidId||
           space::NativeColonyMission(base,country,id,target)!=false)return "colony_ship_or_mission_unverified";
        const auto planet=colonization::ReadPlanet(base,country,target);
        std::string reason;
        if(!planet.readable||planet.system_id!=system||planet.colonizing||planet.established||
           colonization::CanColonize(base,country,target,reason)!=true)return "native_colonization_rejected";
        out["planet_id"]=target;out["loaded_species_id"]=f.colonizing_species_id;
    }
    if(bit==Outpost&&!special_receipt::StationReady(base))return "station_readback_unavailable";
    if(bit==Outpost&&p.contains("station_type")){
        wanted.stationPlanet=number(p,"planet_id");
        auto quote=outpost::orbital::Site(base,country,id,system,wanted.stationPlanet,
            p.at("station_type").get_ref<const std::string&>(),append,replace);
        if(!yes(quote,"currently_available")||!yes(quote,"cost_complete")||quote.at("ship_id")!=f.ship_id||
           !quote.at("cost_raw").is_object())return "native_orbital_station_quote_unavailable";
        wanted.stationClass=quote.at("station_class").get<std::uint8_t>();
        out.update({{"type",p.at("station_type")},{"planet_id",wanted.stationPlanet},{"station_class",wanted.stationClass},
            {"cost_scope","native_orbital_station_holder"},{"cost_raw",quote.at("cost_raw")},{"charge_confirmed",false}});
    }else if(bit==Outpost){
        if(!f.constructor||outpost::Landed(base,s)!=InvalidId||outpost::PrimaryStar(base,system)==InvalidId)
            return "constructor_or_outpost_unavailable";
        J quote=J::object();
        outpost::Describe(base,s,quote,id);
        if(!yes(quote,"can_build_outpost")||!yes(quote,"cost_complete")||quote.at("outpost_probe_fleet_id")!=id||
           !quote.at("cost_raw").is_object()||!quote.at("outpost_resource_deficit").is_object()||
           !quote.at("outpost_resource_deficit").empty())return "native_outpost_quote_unavailable";
        out["cost_raw"]=quote.at("cost_raw");out["cost_scope"]="native_outpost_primary_star";
        out["charge_confirmed"]=false;
    }
    if(!make(cmd,profiles[i],wanted)||!authority::OwnFleet(base,country,id)||(!append&&!replace&&!empty(f.fleet))||
       military::InCombat(f.fleet)!=false)return "native_fleet_validation_failed";
    out.update({{"fleet_id",id},{"ship_id",f.ship_id},{"target_system_id",system},{"source",source},
        {"country_id",country},{"method",bit==Transport?"order_army_action":names[i]},{"completion_confirmed",false}});
    if(bit==Move)wanted.point.describe(out);
    return nullptr;
}
bool arm(Ptr cmd,const std::string& id,const J& r){
    std::unique_lock lock(guard,std::try_to_lock);
    if(!lock||local.t.bit||!cmd)return false;
    const auto bit=adapter(r.at("method").get<std::string>());
    if(bit==Event){
        Ticket t{};t.country=number(r,"country_id");t.source=number(r,"source");t.bit=Event;
        const auto& keys=choice_receipt::schema(r);
        const bool archived=r.value(keys.stage,"")=="select";
        if(!eventPayload(cmd,t)||!openEvent(t)||t.archived()!=archived)return false;
        if((archived?(!keys.target(r)||t.archiveSequence!=number(r,"archive_sequence")||
           (keys.spy?(t.spyOperation!=number(r,"spy_operation_id")||t.spyNetwork!=number(r,"network_id")):
                     t.site!=number(r,t.astralRift?"astral_rift_id":"site_id"))):
           (!occurrences.contains(t.event)||occurrences.at(t.event).sent||
            occurrences.at(t.event).subject.kind!=t.eventSubjectKind||occurrences.at(t.event).subject.id!=t.eventSubjectId||
            occurrences.at(t.event).subject.fleet!=t.eventSubjectFleet||number(r,"subject_fleet_id")!=t.eventSubjectFleet||
            r.value("event_token","")!=std::to_string(occurrences.at(t.event).token)||
            number(r,"subject_id")!=t.eventSubjectId||r.value("subject_kind","")!=event_source::SubjectKind(t.eventSubjectKind)))||
           t.event!=number(r,"event_instance_id")||t.definition!=number(r,"event_definition")||
           t.option!=number(r,"option_index"))return false;
        receipt=r;operation=id;unknown=false;
        local={Stage::created,t,cmd};
        if(!archived)occurrences.at(t.event).sent=true;
        return true;
    }
    Ticket t{number(r,"country_id"),number(r,"source"),0,number(r,"fleet_id"),
        number(r,bit==Colonize?"planet_id":"target_system_id"),bit};
    t.replace=yes(r,"replace_current");
    if(bit==Move&&!fleet_move::Point::parse(r,t.point))return false;
    if(bit==Survey)t.surveyPlanet=number(r,"planet_id");
    if(bit==Outpost&&r.contains("station_class")){
        t.stationClass=r.at("station_class").get<std::uint8_t>();
        t.stationPlanet=number(r,"planet_id");
    }
    if(!bit||!(ready.load()&bit)||(bit!=Stance&&!t.replace&&!yes(r,"append_queue")&&!empty(fleet(t.fleet)))||
       !authority::OwnFleet(base,t.country,t.fleet))return false;
    if(bit==Stance){
        t.target=number(r,"stance");
        if(!posture(t)||t.previous!=number(r,"stance_before"))return false;
    }
    if((bit==Move||bit==Transport)&&(!passengers(t)||t.bit!=bit||
       (bit==Transport&&manifest(t)!=r.at("transport_manifest"))))return false;
    receipt=r;operation=id;unknown=false;
    local={Stage::created,t,cmd,number(r,"target_system_id")};
    return true;
}
void appendConfirmed(bool ok) noexcept {
    if(ok)return;
    std::lock_guard lock(guard);unknown=true;local.identity=0;
}
void observe(Ptr cmd,Stage stage) noexcept {
    if((stage==Stage::received)==isHost)return;
    auto t=decode(cmd,stage!=Stage::origin);
    if(!t.bit)return;
    std::unique_lock lock(guard,std::try_to_lock);
    if(!lock)return;
    if(!isHost){
        if(locate(t))return;
        peer[nextPeer++%peer.size()]={Stage::received,t,cmd};
    }else if(local.identity==cmd&&!unknown){
        auto key=t;key.sequence=0;
        if(local.t!=key)return;
        if(stage==Stage::origin&&local.stage==Stage::created)local.stage=stage;
        if(stage==Stage::broadcast&&local.stage==Stage::origin){
            local.stage=stage;local.t.sequence=t.sequence;
        }
    }
}
Ticket before(Ptr cmd) noexcept {
    const auto t=decode(cmd,true);
    PendingEvent pending;
    if(!t.bit||(t.bit==Event&&(!event_execution::Ready()||!openEvent(t,&pending)||
       (pending.dialog&&pending.prior==t.option))))return {};
    const auto state=Pointer(base+sdk::glob::g_CurrentGameState);
    Witness pre;
    if(t.bit==Survey){
        const auto f=fleet(t.fleet);
        const auto roster=f+sdk::ent::CFleet::ships;
        Id count{},parent{};
        if(!f||!Read(roster+12,count)||count!=1||!Read(Pointer(roster),pre.surveyShip))return {};
        const auto ship=engine::Resolve(base,sdk::db::CShip,sdk::rt::CShip_id,pre.surveyShip);
        if(!ship||!Read(ship+sdk::ent::CShip::fleet,parent)||parent!=t.fleet)return {};
    }
    if(t.bit==Colonize&&!colonization::landing::First(base,t.country,t.fleet,pre.landingShip,pre.landingSpecies))return {};
    if(t.bit==Event&&t.archived()&&!siteClock(state,pre.siteStep,pre.siteHours))return {};
    if(t.bit!=Event&&t.bit!=Stance&&!empty(fleet(t.fleet))){
        if(t.bit==Transport)return {};
        const auto f=fleet(t.fleet),none=Pointer(base+0x3358200);
        if(!f||!none)return {};
        const auto active=Pointer(f+0x2c8),list=Pointer(f+0x2d8);
        Id n{};
        if(!active||!Read(f+0x2e4,n)||n>100||n+(active!=none)>100||(n&&!list))return {};
        for(Id i=0;i<n+(active!=none);++i){
            const bool current=i==0&&active!=none;
            auto obj=current?active:Pointer(list+(i-(active!=none))*sizeof(Ptr));
            space::OrderSnapshot old;
            if(!obj||obj==none||!space::ReadOrderForReceipt(base,obj,current,old)||old.id==InvalidId)return {};
            for(Id j=0;j<pre.oldCount;++j)if(pre.prior[j]==old.id)return {};
            pre.prior[pre.oldCount++]=old.id;
            if(t.replace&&current&&t.bit==Move&&old.move&&old.target_system_id!=InvalidId&&
               (old.target_system_id!=t.target||old.point!=t.point))pre.retarget=old.id;
        }
    }
    std::unique_lock lock(guard,std::try_to_lock);
    if(!lock)return {};
    auto w=locate(t);
    if(!w||w->identity!=cmd||w->executing||w->stage!=(isHost?Stage::broadcast:Stage::received))return {};
    if(isHost&&pre.oldCount&&!t.replace&&!yes(receipt,"append_queue"))return {};
    if(t.bit==Survey){
        if(isHost&&pre.surveyShip!=number(receipt,"ship_id"))return {};
        w->surveyShip=pre.surveyShip;
    }
    if(t.bit==Colonize){
        if(isHost&&(pre.landingShip!=number(receipt,"ship_id")||pre.landingSpecies!=number(receipt,"loaded_species_id")))return {};
        w->landingShip=pre.landingShip;w->landingSpecies=pre.landingSpecies;
    }
    w->prior=pre.prior;w->oldCount=pre.oldCount;w->retarget=pre.retarget;
    if(t.bit==Event){
        w->dialog=pending.dialog;
        w->siteStep=pre.siteStep;w->siteHours=pre.siteHours;
        event_execution::current={{cmd,state,pending.event,t.event,t.definition,t.option}};
    }
    w->identity=0;w->executing=true;
    return t;
}
void after(const Ticket& t) noexcept {
    if(t.bit==Event){
        const auto track=event_execution::current;
        event_execution::current={};
        if(!track.call.command||track.call.id!=t.event||track.call.definition!=t.definition||
           track.call.option!=t.option||track.call.state!=Pointer(base+sdk::glob::g_CurrentGameState))return;
        const bool dialog=track.complete(true);
        PendingEvent pending;
        if(dialog){
            if(!openEvent(t,&pending)||!pending.dialog||pending.prior!=t.option||pending.event!=track.call.event)return;
        }else if(!track.complete(false)||!history(t,true)||!removedEvent(t.event))return;
        std::unique_lock lock(guard,std::try_to_lock);
        if(!lock)return;
        if(auto w=locate(t);w&&w->executing&&w->dialog==dialog){
            Id step{},hours{};
            if(t.archived()&&(!siteClock(track.call.state,step,hours)||w->siteStep!=step||w->siteHours!=hours))return;
            w->executing=false;w->stage=Stage::executed;
        }
        return;
    }
    if(!t.bit||!authority::OwnFleet(base,t.country,t.fleet))return;
    if(t.bit==Stance){
        const auto obj=fleet(t.fleet);
        Id now{};
        if(!obj||!Read(obj+sdk::ent::CFleet::fleet_stance,now)||now!=t.target)return;
        std::unique_lock lock(guard,std::try_to_lock);
        if(!lock)return;
        if(auto w=locate(t);w&&w->executing){w->executing=false;w->stage=Stage::executed;}
        return;
    }
    if(t.bit==Transport||t.bit==Move){
        auto live=t;
        if(!passengers(live)||live!=t)return;
    }
    const auto f=fleet(t.fleet),none=Pointer(base+0x3358200);
    if(!f||!none)return;
    const auto active=Pointer(f+0x2c8),list=Pointer(f+0x2d8);
    Id n{};
    if(!active||!Read(f+0x2e4,n)||n>100||(n&&!list))return;
    Witness result{Stage::executed,t};
    {
        std::unique_lock lock(guard,std::try_to_lock);
        if(!lock)return;
        auto w=locate(t);
        if(!w||!w->executing)return;
        result.prior=w->prior;result.oldCount=w->oldCount;result.retarget=w->retarget;
        result.stationProof=w->stationProof;
        result.surveyShip=w->surveyShip;
        result.landingShip=w->landingShip;result.landingSpecies=w->landingSpecies;
    }
    result.system=t.bit==Colonize?action_orders::PlanetSystem(base,t.target):t.target;
    if(result.system==InvalidId)return;
    const auto total=n+(active!=none);
    if(!total||total>result.orders.size())return;
    for(Id i=0;i<total;++i){
        const bool current=i==0&&active!=none;
        const auto obj=current?active:Pointer(list+(i-(active!=none))*sizeof(Ptr));
        space::OrderSnapshot item;
        if(!obj||obj==none||!space::ReadOrderForReceipt(base,obj,current,item)||item.id==InvalidId)return;
        if(!t.replace&&i<result.oldCount){
            if(item.id!=result.prior[i])return;
            continue;
        }
        for(Id j=0;j<result.oldCount;++j)if(item.id==result.prior[j]&&
            !(t.replace&&current&&item.move&&item.id==result.retarget))return;
        if(item.target_system_id!=result.system)return;
        if(t.bit==Move&&item.move&&item.point!=t.point)return;
        for(Id j=0;j<result.count;++j)if(result.orders[j]==item.id)return;
        const bool main=(t.bit==Move||t.bit==Transport)?item.move:t.bit==Survey?item.survey:t.bit==Outpost?
            (item.station&&item.holder_kind==0&&special_receipt::Matches(result.stationProof,item.id)&&
                (t.stationClass?!item.outpost&&item.station_class==t.stationClass&&item.holder_id==t.stationPlanet:
                                 item.outpost&&item.holder_id==outpost::PrimaryStar(base,t.target))):
            item.colonize&&item.target_planet_id==t.target;
        const bool transit=(t.bit==Survey||t.bit==Outpost)&&
            (item.jump||(t.bit==Outpost&&item.move));
        if(!main&&!transit)return;
        if(main&&t.bit==Survey){
            if(item.holder_kind>1||item.holder_id==InvalidId||
               (t.surveyPlanet!=InvalidId&&(result.scanCount||item.holder_kind||item.holder_id!=t.surveyPlanet)))return;
            for(Id j=0;j<result.scanCount;++j)if(result.scans[j][1]==item.holder_kind&&result.scans[j][2]==item.holder_id)return;
            result.scans[result.scanCount++]={item.id,item.holder_kind,item.holder_id};
        }
        if(main&&result.primary==InvalidId)result.primary=item.id;
        result.orders[result.count++]=item.id;
    }
    if(result.primary==InvalidId||!authority::OwnFleet(base,t.country,t.fleet))return;
    colonization::landing::Watch landing;
    fleets::survey_receipt::Watch survey;
    if(t.bit==Survey)try{
        const std::vector<Id> ids(result.orders.begin(),result.orders.begin()+result.count);
        survey=fleets::survey_receipt::Bind(base,t.country,t.fleet,result.surveyShip,t.target,t.surveyPlanet,ids);
    }catch(...){}
    if(t.bit==Colonize){
        Id ship{},species{};
        if(result.count!=1||!colonization::landing::First(base,t.country,t.fleet,ship,species)||
           ship!=result.landingShip||species!=result.landingSpecies)return;
        landing=colonization::landing::Arm(base,t.country,t.fleet,ship,species,result.system,t.target,result.primary);
    }
    std::unique_lock lock(guard,std::try_to_lock);
    if(!lock)return;
    auto w=locate(t);
    if(!w||!w->executing||(isHost&&w->system!=result.system))return;
    if(t.bit==Outpost){
        auto site=t;
        if(!site.stationClass){
            site.stationClass=action_orders::OutpostClass;
            site.stationPlanet=outpost::PrimaryStar(base,t.target);
            if(site.stationPlanet==InvalidId)return;
        }
        stationTracks[nextStation++%stationTracks.size()]={site,result.primary,result.stationProof};
    }
    if(survey)surveys[nextSurvey++%surveys.size()]={t,result.primary,result.surveyShip,std::move(survey),nullptr};
    if(t.bit==Move&&result.count==1){
        auto watch=fleet_move::Bind(base,t.country,t.fleet,t.target,result.primary,t.point);
        if(watch)moves[nextMove++%moves.size()]={t,result.primary,std::move(watch),nullptr};
    }
    if(landing)landings[nextLanding++%landings.size()]={t,result.primary,result.landingShip,result.landingSpecies,
        result.system,std::move(landing),nullptr};
    *w=result;
}
namespace {
bool SameSurvey(const SurveyTrack& tr,const J& row){
    const auto& t=tr.ticket;
    return tr.watch&&number(row,"source")==t.source&&number(row,"sequence")==t.sequence&&
        number(row,"country_id")==t.country&&number(row,"fleet_id")==t.fleet&&number(row,"ship_id")==tr.ship&&
        number(row,"target_system_id")==t.target&&number(row,"native_order_id")==tr.native&&
        row.contains("planet_id")==(t.surveyPlanet!=InvalidId)&&number(row,"planet_id")==t.surveyPlanet;
}
J SurveySample(const SurveyTrack& tr){
    auto proof=fleets::survey_receipt::Read(tr.watch);
    if(!proof.is_object())return nullptr;
    const auto& t=tr.ticket;
    const auto s=space::ReadSurveyState(base,t.country,t.target);
    if(!s.readable||!s.known||!s.survey_readable)return nullptr;
    const bool goal=s.SurveyGoal(t.surveyPlanet);
    if(!goal&&!yes(proof,"ship_contribution_confirmed"))return nullptr;
    const bool complete=goal&&yes(proof,"survey_batch_confirmed")&&
        proof.at("survey_target_count")==proof.at("survey_native_holder_count");
    proof.update({{"strategic_goal_achieved",goal},{"completion_confirmed",complete},
        {"order_completion_confirmed",complete},{"country_id",t.country},{"fleet_id",t.fleet},
        {"ship_id",tr.ship},{"target_system_id",t.target},{"native_order_id",tr.native}});
    if(t.surveyPlanet!=InvalidId)proof["planet_id"]=t.surveyPlanet;
    return proof;
}
void CompareSurvey(SurveyTrack& tr,const J& remote){
    if(yes(tr.agreed,"completion_confirmed"))return;
    const J* other{};
    for(const auto& row:remote)if(row.contains("survey_follow")&&SameSurvey(tr,row)){
        if(other)return;
        other=&row.at("survey_follow");
    }
    if(!other||!other->is_object())return;
    auto proof=SurveySample(tr);
    if(proof.is_object()&&proof==*other)tr.agreed=std::move(proof);
}
bool SameMove(const MoveTrack& tr,const J& row){
    const auto& t=tr.ticket;
    return tr.watch&&t.point.matches(row)&&number(row,"source")==t.source&&number(row,"sequence")==t.sequence&&
        number(row,"country_id")==t.country&&number(row,"fleet_id")==t.fleet&&
        number(row,"target_system_id")==t.target&&number(row,"native_order_id")==tr.native;
}
void CompareMove(MoveTrack& tr,const J& remote){
    if(tr.terminal.is_object())return;
    const J* other{};
    for(const auto& row:remote)if(row.contains("move_follow")&&SameMove(tr,row)){
        if(other)return;
        other=&row.at("move_follow");
    }
    if(!other||!other->is_object())return;
    auto proof=fleet_move::Describe(tr.watch);
    if(proof.is_object()&&proof==*other)tr.terminal=std::move(proof);
}
J StationSample(const StationTrack& tr){
    special_receipt::RefreshStation(tr.proof);
    return special_receipt::Describe(tr.proof);
}
bool StationIdentity(const StationTrack& tr,const J& row){
    const auto& t=tr.ticket;
    return tr.proof&&number(row,"source")==t.source&&number(row,"sequence")==t.sequence&&
        number(row,"country_id")==t.country&&number(row,"fleet_id")==t.fleet&&number(row,"planet_id")==t.stationPlanet&&
        number(row,"target_system_id")==t.target&&number(row,"native_order_id")==tr.native;
}
bool StationTerminal(const J& v){
    return yes(v,"completion_confirmed")||(yes(v,"native_order_removed")&&
        (v.contains("refund_step")||yes(v,"native_station_finish_without_creation")));
}
void CompareStation(StationTrack& tr,const J& remote){
    if(StationTerminal(tr.terminal))return;
    const J* peerResult{};
    for(const auto& e:remote)if(e.contains("station_follow")&&StationIdentity(tr,e)){
        if(peerResult)return;
        peerResult=&e.at("station_follow");
    }
    if(!peerResult||!peerResult->is_object()||!special_receipt::Matches(tr.proof,tr.native))return;
    auto localResult=StationSample(tr);
    if(localResult==*peerResult&&number(localResult,"station_class")==tr.ticket.stationClass&&
       number(localResult,"native_order_id")==tr.native&&number(localResult,"planet_id")==tr.ticket.stationPlanet&&
       number(localResult,"builder_ship_id")!=InvalidId)tr.terminal=std::move(localResult);
}
}
void receiveMoves(Ptr image,Id country,const J& remote){
    if(!isHost||image!=base||!remote.is_array()||
       std::none_of(remote.begin(),remote.end(),[](const auto& row){return row.contains("move_follow")||row.contains("survey_follow");}))return;
    std::lock_guard lock(guard);
    for(auto& tr:moves)if(tr.watch&&tr.ticket.country==country)CompareMove(tr,remote);
    for(auto& tr:surveys)if(tr.watch&&tr.ticket.country==country)CompareSurvey(tr,remote);
}
void receiveStations(Ptr image,Id country,const J& remote){
    if(!isHost||image!=base||!remote.is_array()||
       std::none_of(remote.begin(),remote.end(),[](const auto& row){return row.contains("station_follow");}))return;
    std::lock_guard lock(guard);
    for(auto& tr:stationTracks)if(tr.proof&&tr.ticket.country==country)CompareStation(tr,remote);
}
void collect(J& events){
    std::lock_guard lock(guard);
    auto emit=[&](const Witness& w){
        if(w.stage!=Stage::executed)return;
        if(w.t.bit==Stance){
            J e={{"country_id",w.t.country},{"source",w.t.source},{"sequence",w.t.sequence},
                {"method","order_military_action"},{"action","stance"},{"stage","executed"},{"executed",true},
                {"fleet_id",w.t.fleet},{"stance",w.t.target},{"stance_after",w.t.target},{"stance_before",w.t.previous}};
            if(isHost)e["operation_id"]=operation;
            events.push_back(std::move(e));return;
        }
        if(w.t.bit==Event){
            J e={{"country_id",w.t.country},{"source",w.t.source},{"sequence",w.t.sequence},
                {"method","resolve_event"},{"stage","executed"},{"executed",true},{"event_instance_id",w.t.event},
                {"event_definition",w.t.definition},{"option_index",w.t.option},
                {"selection_kind",w.dialog?"dialog_only":"resolve"},{"event_effect_observed",true},
                {"event_after_observed",!w.dialog},{"event_cleanup_observed",!w.dialog},{"event_still_open",w.dialog}};
            e[w.dialog?"selected_dialog_option":"recorded_option"]=w.t.option;
            if(w.t.archived()){
                const auto& keys=w.t.spyOperation!=InvalidId?choice_receipt::spy:choice_receipt::site;
                if(keys.spy)e.update({{"network_id",w.t.spyNetwork},{"spy_operation_id",w.t.spyOperation}});
                else e[w.t.astralRift?"astral_rift_id":"site_id"]=w.t.site;
                e.update({{keys.stage,"select"},{"archive_sequence",w.t.archiveSequence},
                          {keys.selectionStep,w.siteStep},{keys.selectionHours,w.siteHours}});
            }else e.update({{"subject_kind",event_source::SubjectKind(w.t.eventSubjectKind)},
                {"subject_id",w.t.eventSubjectId}});
            if(!w.t.archived()&&w.t.eventSubjectFleet!=InvalidId)e["subject_fleet_id"]=w.t.eventSubjectFleet;
            if(isHost){
                e["operation_id"]=operation;
                if(w.t.archived())e["archive_operation_id"]=receipt.at("archive_operation_id");
                else {
                    e["event_token"]=receipt.at("event_token");
                    e["open_on_binding"]=receipt.at("open_on_binding");
                    e["dialog_history_complete"]=receipt.at("dialog_history_complete");
                }
            }
            events.push_back(std::move(e));return;
        }
        J ids=J::array();
        for(Id i=0;i<w.count;++i)ids.push_back(w.orders[i]);
        J e={{"country_id",w.t.country},{"source",w.t.source},{"sequence",w.t.sequence},
            {"method",w.t.bit==Transport?"order_army_action":names[indexFor(w.t.bit)]},{"stage","executed"},{"executed",true},
            {"fleet_id",w.t.fleet},{"target_system_id",w.system},{"native_order_id",w.primary},
            {"native_order_ids",std::move(ids)}};
        if(w.t.bit==Move)w.t.point.describe(e);
        if(w.t.bit==Colonize)e.update({{"planet_id",w.t.target},{"ship_id",w.landingShip},
            {"loaded_species_id",w.landingSpecies}});
        if(w.t.bit==Survey){
            e["ship_id"]=w.surveyShip;
            if(w.t.surveyPlanet!=InvalidId)e["planet_id"]=w.t.surveyPlanet;
            auto& scans=e["survey_orders"]=J::array();
            for(Id i=0;i<w.scanCount;++i)scans.push_back(w.scans[i]);
        }
        if(w.t.bit==Outpost){
            if(!special_receipt::Matches(w.stationProof,w.primary))return;
            auto proof=special_receipt::Describe(w.stationProof);
            if(number(proof,"builder_ship_id")==InvalidId||number(proof,"planet_id")==InvalidId||
               number(proof,"station_class")!=(w.t.stationClass?w.t.stationClass:action_orders::OutpostClass)||
               (w.t.stationClass&&number(proof,"planet_id")!=w.t.stationPlanet))return;
            for(auto key:{"type","planet_id","primary_star_id","station_class","builder_ship_id"})
                if(proof.contains(key))e[key]=proof.at(key);
        }
        e["replace_current"]=w.t.replace;
        e["preceding_order_ids"]=J::array();
        for(Id i=0;i<w.oldCount;++i)e["preceding_order_ids"].push_back(w.prior[i]);
        if(w.t.bit==Transport){
            e["action"]="move";e["transport_manifest"]=manifest(w.t);
            if(isHost)e["army_id"]=receipt.at("army_id");
        }
        if(isHost){
            e["operation_id"]=operation;
            for(auto key:{"ship_id","cost_raw","cost_scope","charge_confirmed","loaded_species_id"})
                if(receipt.contains(key))e[key]=receipt.at(key);
        }
        events.push_back(std::move(e));
    };
    if(isHost)emit(local);else for(const auto& w:peer)emit(w);
    if(!isHost)for(unsigned i=0;i<moves.size();++i){
        const auto& tr=moves[nextMoveRead++%moves.size()];
        if(!tr.watch)continue;
        auto proof=fleet_move::Describe(tr.watch);
        if(!proof.is_object())continue;
        const auto& t=tr.ticket;
        events.push_back({{"move_follow",std::move(proof)},{"native_order_id",tr.native},
            {"country_id",t.country},{"fleet_id",t.fleet},{"target_system_id",t.target},
            {"source",t.source},{"sequence",t.sequence}});
        t.point.describe(events.back());
        break;
    }
    if(!isHost)for(unsigned i=0;i<surveys.size();++i){
        const auto& tr=surveys[nextSurveyRead++%surveys.size()];
        if(!tr.watch)continue;
        const auto& t=tr.ticket;
        auto proof=SurveySample(tr);
        if(proof.is_object()){
            J row={{"survey_follow",std::move(proof)},{"native_order_id",tr.native},{"ship_id",tr.ship},
                {"country_id",t.country},{"fleet_id",t.fleet},{"target_system_id",t.target},
                {"source",t.source},{"sequence",t.sequence}};
            if(t.surveyPlanet!=InvalidId)row["planet_id"]=t.surveyPlanet;
            events.push_back(std::move(row));
        }
        // At most one live system read per peer sample, even before the first discovery.
        break;
    }
    if(!isHost)for(unsigned i=0;i<landings.size();++i){
        const auto& tr=landings[nextLandingRead++%landings.size()];
        if(!tr.proof||!colonization::landing::Read(tr.proof))continue;
        auto result=colonization::landing::Describe(tr.proof,true);
        if(!result.is_object())continue;
        const auto& t=tr.ticket;
        events.push_back({{"landing_follow",std::move(result)},{"native_order_id",tr.native},
            {"country_id",t.country},{"fleet_id",t.fleet},{"ship_id",tr.ship},{"loaded_species_id",tr.species},
            {"target_system_id",tr.system},{"planet_id",t.target},{"source",t.source},{"sequence",t.sequence}});
        break;
    }
    if(!isHost)for(unsigned i=0;i<stationTracks.size();++i){
        const auto& tr=stationTracks[nextStationRead++%stationTracks.size()];
        if(!tr.proof||!special_receipt::Matches(tr.proof,tr.native))continue;
        const auto& t=tr.ticket;
        events.push_back({{"station_follow",StationSample(tr)},{"native_order_id",tr.native},
            {"country_id",t.country},{"fleet_id",t.fleet},{"target_system_id",t.target},{"planet_id",t.stationPlanet},
            {"source",t.source},{"sequence",t.sequence}});
        break;
    }
}
void retire(const std::string& id) noexcept {
    std::lock_guard lock(guard);
    if(operation!=id||local.stage!=Stage::executed)return;
    if(local.t.bit==Event&&local.dialog&&local.t.option<64){
        auto it=occurrences.find(local.t.event);
        if(it!=occurrences.end()&&it->second.sent&&it->second.definition==local.t.definition&&
           it->second.subject.kind==local.t.eventSubjectKind&&it->second.subject.id==local.t.eventSubjectId&&
           it->second.subject.fleet==local.t.eventSubjectFleet){
            auto& o=it->second;
            o.completedDialogs|=1ULL<<local.t.option;
            o.token=++nextToken;o.sent=false;o.shown=o.dialogs=0;o.priorDialog=local.t.option;
        }
    }
    local={};operation.clear();receipt=nullptr;unknown=false;
}
// Host-only, on demand, bound to the exact original native order IDs. Never
// infer a charge, a journey's duration or which fleet created a colony from
// a later snapshot. Preserve the dual execution receipt unchanged.
void follow(Ptr image,Id country,J& op){
    if(!isHost||image!=base||!yes(op,"execution_verified")||number(op,"country_id")!=country||
       !op.contains("native_order_ids")||!op.at("native_order_ids").is_array())return;
    const auto bit=adapter(op.value("method",""));
    if(!bit)return;
    const auto fid=number(op,"fleet_id"),system=number(op,"target_system_id"),ship=number(op,"ship_id");
    J track={{"source","host_live"},{"state","unresolved"},{"completion_confirmed",false}};
    const auto f=space::ReadFleet(base,country,fid,ship);
    const auto& ids=op.at("native_order_ids");
    const auto s=space::ReadSurveyState(base,country,system);
    if(bit==Transport){
        Ticket snapshot{country,0,0,fid,system,bit};
        const auto army=number(op,"army_id");
        if(!passengers(snapshot)||snapshot.bit!=bit||!op.contains("transport_manifest")||
           manifest(snapshot)!=op.at("transport_manifest")||!armies::InTransport(base,country,army,fid)){
            track["state"]="transport_changed_or_unreadable";op["mission"]=std::move(track);return;
        }
        track.update({{"army_id",army},{"ship_id",ship},{"transport_size",snapshot.count},{"manifest_unchanged",true}});
    }
    if(f.readable&&f.owned&&f.controlled&&f.ship_id==ship&&f.orders_readable&&authority::OwnFleet(base,country,fid)){
        auto position=space::ReadFleetPosition(base,f.fleet);
        bool found=false,active=false;
        for(const auto& o:f.orders){
            if(o.target_system_id!=system||std::find(ids.begin(),ids.end(),J(o.id))==ids.end())continue;
            if(bit==Move&&!o.point.matches(op))continue;
            if(!((bit==Move||bit==Transport)?o.move:bit==Survey?o.survey&&(!op.contains("planet_id")||
                (!o.holder_kind&&o.holder_id==number(op,"planet_id"))):bit==Outpost?
                (op.contains("planet_id")?o.station&&o.outpost==(number(op,"station_class")==action_orders::OutpostClass)&&
                    o.holder_kind==0&&o.holder_id==number(op,"planet_id"):o.outpost):
                o.colonize&&o.target_planet_id==number(op,"planet_id")))continue;
            found=true;active|=o.active;
            if(o.active&&o.progress)track["progress_raw"]=*o.progress;
            if(o.active&&o.work_required)track["work_required_raw"]=*o.work_required;
        }
        track["matching_order_present"]=found;track["native_queue_size"]=f.order_count;
        if(position.readable){
            track["in_ftl"]=position.in_ftl;track["path_nodes"]=position.path_count;
            track["is_moving"]=position.is_moving;track["movement_state"]=position.movement_state;
            if(position.system_id!=InvalidId)track["system_id"]=position.system_id;
            if(found)track["state"]=position.is_moving?"travelling":active?"active":"queued";
            else if((bit==Move||bit==Transport)&&!position.is_moving&&position.system_id==system){
                const bool confirmed=bit==Transport||yes(op,"arrival_confirmed");
                track["state"]=confirmed?"at_destination":"in_target_system";
                track["completion_confirmed"]=confirmed;
                track["completion_basis"]=bit==Transport?"fleet_at_target_without_original_order":
                    confirmed?"dual_native_move_finish":"host_position_only";
            }else if(f.evading||military::InCombat(f.fleet)==true)track["state"]="interrupted_by_combat_or_evasion";
            else track["state"]="order_absent_check_target";
        }
    }else if(f.readable&&!f.controlled)track["state"]="control_lost";
    if(bit==Survey&&s.readable&&s.known&&s.survey_readable){
        track["surveyed_holders"]=s.surveyed_holders;track["total_holders"]=s.total_holders;
        if(s.SurveyGoal(number(op,"planet_id"))){
            track["state"]=op.contains("planet_id")?"planet_surveyed":"system_surveyed";
            track["strategic_goal_achieved"]=true;
            track["builder_attribution_confirmed"]=yes(op,"ship_contribution_confirmed");
            track["completion_confirmed"]=yes(op,"order_completion_confirmed");
        }
    }else if(bit==Colonize&&s.known){
        const auto p=colonization::ReadPlanet(base,country,number(op,"planet_id"));
        if(p.readable&&p.owned&&p.system_id==system&&(p.established||p.colonizing)){
            track["state"]=p.established?"colony_established":"colonization_started";
            track["colony_id"]=p.colony_id;track["builder_attribution_confirmed"]=false;
            if(p.progress)track["colonization_fraction"]=*p.progress;
        }
    }else if(bit==Outpost&&s.known&&(!op.contains("planet_id")||number(op,"station_class")==action_orders::OutpostClass)){
        Id landed=outpost::Landed(base,s);
        if(landed!=InvalidId){track["state"]="owned_outpost";track["starbase_id"]=landed;track["builder_attribution_confirmed"]=false;}
    }
    op["mission"]=std::move(track);
}
namespace {
bool SameLanding(const LandingTrack& tr,const J& row){
    const auto& t=tr.ticket;
    return tr.proof&&number(row,"source")==t.source&&number(row,"sequence")==t.sequence&&
        number(row,"country_id")==t.country&&number(row,"fleet_id")==t.fleet&&number(row,"ship_id")==tr.ship&&
        number(row,"planet_id")==t.target&&number(row,"loaded_species_id")==tr.species&&
        number(row,"target_system_id")==tr.system&&number(row,"native_order_id")==tr.native;
}
void CompareLanding(LandingTrack& tr,const J& remote){
    if(yes(tr.dual,"completion_confirmed"))return;
    const J* peerResult=nullptr;
    for(const auto& row:remote)if(row.contains("landing_follow")&&SameLanding(tr,row)){
        if(peerResult)return;
        peerResult=&row.at("landing_follow");
    }
    if(!peerResult||!peerResult->is_object())return;
    const auto localResult=colonization::landing::Describe(tr.proof,true);
    if(localResult.is_object()&&localResult==*peerResult&&yes(localResult,"native_landing_confirmed")&&
       yes(localResult,"ship_contribution_confirmed")&&number(localResult,"landing_order_id")==tr.native&&
       number(localResult,"colony_id")!=InvalidId)tr.dual=localResult;
}
}
// Peer samples rotate independently of DSH's operation polling. Retain
// only exact, dual observations, never join partial samples across calls.
void receiveLandings(Ptr image,Id country,const J& remote){
    if(!isHost||image!=base||!remote.is_array()||
       std::none_of(remote.begin(),remote.end(),[](const auto& e){return e.contains("landing_follow");}))return;
    std::lock_guard lock(guard);
    for(auto& tr:landings)if(tr.proof&&tr.ticket.country==country)CompareLanding(tr,remote);
}
void followLanding(Ptr image,Id country,J& op,const J& remote){
    if(!isHost||image!=base||!yes(op,"execution_verified")||!yes(op,"dual_colonizer_payload")||
       number(op,"country_id")!=country||op.value("method","")!="order_colonization"||!remote.is_array())return;
    std::lock_guard lock(guard);
    for(auto& tr:landings){
        if(!SameLanding(tr,op))continue;
        CompareLanding(tr,remote);
        const auto agreed=tr.dual.is_object();
        auto proof=agreed?tr.dual:colonization::landing::Describe(tr.proof,true);
        if(!proof.is_object())return;
        op["paired_effect"]={{"host",proof},{"peer_confirmed",agreed},{"cached_dual_terminal",agreed&&yes(proof,"completion_confirmed")}};
        if(!agreed)return;
        const auto done=yes(proof,"completion_confirmed");
        const auto phase=done?"completed":"executing";
        op.update(fields(proof));
        op.update({{"operation_phase",phase},{"status",phase},{"lifecycle_phase",done?"completed":"colonizing"},
            {"dual_ship_contribution_confirmed",true},{"dual_ship_consumption_confirmed",proof.at("ship_consumption_confirmed")},
            {"readback_confirmed",done},{"operation_confirmed",done},{"order_completion_confirmed",done},
            {"builder_attribution_confirmed",true},{"do_not_retry",true}});
        if(done)op["completion_basis"]="dual_native_landing_same_owned_colony_and_construction_target";
        if(op.contains("mission")&&op.at("mission").is_object()){
            auto& mission=op["mission"];
            if(number(mission,"colony_id")==number(proof,"colony_id")){
                mission["completion_confirmed"]=done;
                mission["builder_attribution_confirmed"]=true;
            }
        }
        op.erase("reason");
        return;
    }
}
void followSurvey(Ptr image,Id country,J& op,const J& remote){
    if(!isHost||image!=base||!yes(op,"execution_verified")||!yes(op,"dual_survey_queue")||
       number(op,"country_id")!=country||op.value("method","")!="order_survey"||!remote.is_array())return;
    std::lock_guard lock(guard);
    for(auto& tr:surveys)if(SameSurvey(tr,op)){
        CompareSurvey(tr,remote);
        const bool agreed=tr.agreed.is_object();
        const auto proof=agreed?tr.agreed:SurveySample(tr);
        if(!proof.is_object()||!op.contains("survey_orders")||proof.at("survey_batch_count")!=op.at("survey_orders").size())return;
        for(const auto& commit:proof.at("survey_commits"))
            if(std::count(op.at("survey_orders").begin(),op.at("survey_orders").end(),commit)!=1)return;
        op["paired_effect"]={{"host",proof},{"peer_confirmed",agreed},{"cached_dual_terminal",agreed&&yes(proof,"completion_confirmed")}};
        if(!agreed)return;
        op.update(fields(proof));
        if(op.contains("mission")&&op.at("mission").is_object()){
            op["mission"]["builder_attribution_confirmed"]=yes(proof,"ship_contribution_confirmed");
            op["mission"]["completion_confirmed"]=yes(proof,"completion_confirmed");
        }
        if(!yes(proof,"completion_confirmed")){
            if(yes(proof,"strategic_goal_achieved"))op["reason"]="survey_goal_reached_partial_or_unattributed";
            else if(yes(proof,"survey_batch_confirmed"))op["reason"]="native_survey_batch_complete_more_targets_remain";
            return;
        }
        op.update({{"status","completed"},{"operation_phase","completed"},{"lifecycle_phase","completed"},
            {"operation_confirmed",true},{"readback_confirmed",true},{"completion_confirmed",true},
            {"completion_basis","dual_native_scan_commits_and_country_surveyed"},{"do_not_retry",true},
            {"late_readback_eligible",false}});
        op.erase("reason");return;
    }
}
void followMove(Ptr image,Id country,J& op,const J& remote){
    if(!isHost||image!=base||!yes(op,"execution_verified")||!yes(op,"dual_move_queue")||
       number(op,"country_id")!=country||op.value("method","")!="order_fleet_move"||!remote.is_array())return;
    std::lock_guard lock(guard);
    for(auto& tr:moves)if(SameMove(tr,op)){
        CompareMove(tr,remote);
        const bool agreed=tr.terminal.is_object();
        const auto proof=agreed?tr.terminal:fleet_move::Describe(tr.watch);
        if(!proof.is_object())return;
        op["paired_effect"]={{"host",proof},{"peer_confirmed",agreed},{"cached_dual_terminal",agreed}};
        if(!agreed)return;
        const bool arrived=yes(proof,"arrival_confirmed");
        const auto phase=arrived?"completed":"interrupted";
        op.update(fields(proof));
        op.update({{"status",phase},{"operation_phase",phase},{"lifecycle_phase",phase},
            {"operation_confirmed",arrived},{"readback_confirmed",arrived},{"completion_confirmed",arrived},
            {"arrival_confirmed",arrived},{"do_not_retry",true},{"late_readback_eligible",false}});
        if(arrived){op["completion_basis"]="dual_native_system_point_finish";op.erase("reason");}
        else op["reason"]=proof.at("move_finish_kind");
        if(op.contains("mission")&&op.at("mission").is_object()){
            op["mission"]["completion_confirmed"]=arrived;
            op["mission"]["completion_basis"]="dual_native_move_finish";
        }
        return;
    }
}
void constructionResult(J& op,const J& proof,bool station){
    if(!yes(op,"dual_construction_queue")||!yes(op,"execution_verified")||
       number(proof,"native_order_id")==InvalidId||number(proof,"native_order_id")!=number(op,"native_order_id")||
       number(proof,"builder_ship_id")!=number(op,"builder_ship_id")||
       number(proof,"builder_fleet_id")!=number(op,"fleet_id")||
       number(proof,"target_system_id")!=number(op,"target_system_id")||
       number(proof,"planet_id")!=number(op,"planet_id")||
       proof.value("type","")!=op.value("type","")||station!=proof.contains("station_class"))return;
    const bool paid=yes(proof,"charge_confirmed")||yes(proof,"zero_cost_confirmed");
    const bool verified=paid&&proof.contains("payment_step")&&proof.contains("native_cost_raw")&&
        proof.at("native_cost_raw").is_object()&&proof.contains("debit_raw")&&proof.at("debit_raw")==proof.at("native_cost_raw")&&
        (station||(op.contains("effect")&&op.at("effect").contains("reserved_resources_raw")&&
                   op.at("effect").at("reserved_resources_raw")==proof.at("native_cost_raw")));
    const bool starbase=station&&number(proof,"station_class")==action_orders::OutpostClass;
    if(station&&number(proof,"station_class")!=number(op,"station_class"))return;
    if(starbase&&(number(proof,"primary_star_id")!=number(op,"primary_star_id")||
       number(proof,"primary_star_id")!=number(proof,"planet_id")))return;
    const bool linked=!station||(yes(proof,"native_station_link_confirmed")&&yes(proof,"native_station_create_returned")&&
        yes(proof,"native_station_holder_verified")&&yes(proof,"native_station_create_called")&&
        number(proof,"created_station_ship_id")!=InvalidId&&number(proof,"created_station_fleet_id")!=InvalidId&&
        number(proof,"created_station_ship_id")==number(proof,"station_ship_id")&&
        number(proof,"created_station_fleet_id")==number(proof,"station_fleet_id")&&
        number(proof,"owner_country_id")==number(op,"country_id")&&
        (starbase||number(proof,"station_fleet_id")==number(proof,"owned_entity_id")));
    const bool done=linked&&verified&&yes(proof,"completion_confirmed")&&yes(proof,"builder_attribution_confirmed")&&
        number(proof,"owned_entity_id")!=InvalidId&&proof.contains("native_finish_step")&&!proof.contains("refund_step")&&
        (starbase?(proof.value("entity_kind","")=="starbase"&&number(proof,"starbase_id")==number(proof,"owned_entity_id")&&
                   number(proof,"owner_country_id")==number(op,"country_id")):
            (proof.value("entity_kind","")=="orbital_station_fleet")==station);
    const bool noCreation=station&&proof.contains("native_finish_step")&&!proof.contains("refund_step")&&
        yes(proof,"native_station_finish_without_creation")&&yes(proof,"native_order_removed")&&
        !yes(proof,"native_station_create_returned")&&!yes(proof,"builder_attribution_confirmed");
    const bool stopped=noCreation||(proof.contains("refund_step")&&!proof.contains("native_finish_step")&&
        (station?yes(proof,"native_order_removed"):yes(proof,"reserved_table_cleared")));
    const bool ended=done||stopped;
    const auto phase=done?"completed":stopped?"interrupted":proof.contains("native_finish_step")?"outcome_unknown":"executing";
    op.update(fields(proof));
    op.update({{"status",phase},{"operation_phase",phase},{"operation_confirmed",done},{"readback_confirmed",done},
        {"completion_confirmed",done},{"order_completion_confirmed",done},{"construction_stopped",stopped},
        {"charge_confirmed",verified&&yes(proof,"charge_confirmed")},
        {"charge_matches_quote",verified&&op.contains("cost_raw")&&op.at("cost_raw").is_object()?
            J(op.at("cost_raw")==proof.at("native_cost_raw")):J(nullptr)},
        {"charge_pending",!ended&&!proof.contains("payment_step")&&!proof.contains("refund_step")},
        {"late_readback_eligible",!ended},{"do_not_retry",true}});
    if(done){
        op["lifecycle_phase"]="completed";
        op["completion_basis"]="dual_native_finish_same_builder_order_and_new_owned_entity";
        if(station)op[starbase?"starbase_id":"station_fleet_id"]=proof.at("owned_entity_id");
        op.erase("reason");
    }else if(stopped){
        op["lifecycle_phase"]="interrupted";
        op["reason"]=noCreation?"native_station_finished_without_creation":"native_construction_order_removed";
    }else if(proof.contains("native_finish_step"))op["reason"]="construction_finish_or_payment_unverified";
    else if(verified)op["lifecycle_phase"]=station?"constructing":"paid";
    if(ended&&op.contains("mission")&&op.at("mission").is_object()){
        op["mission"]["state"]=phase;
        op["mission"]["completion_confirmed"]=done;
        op["mission"]["builder_attribution_confirmed"]=done;
    }
}
void followStation(Ptr image,Id country,J& op,const J& remote){
    if(!isHost||image!=base||!yes(op,"execution_verified")||number(op,"country_id")!=country||
       op.value("method","")!="order_build_outpost"||!op.contains("planet_id")||!remote.is_array())return;
    std::lock_guard lock(guard);
    for(auto& tr:stationTracks){
        if(!StationIdentity(tr,op)||!special_receipt::Matches(tr.proof,tr.native))continue;
        CompareStation(tr,remote);
        const auto proof=StationTerminal(tr.terminal)?tr.terminal:StationSample(tr);
        const bool agreed=tr.terminal==proof;
        op["paired_effect"]={{"host",proof},{"peer_confirmed",agreed},{"cached_dual_terminal",agreed&&StationTerminal(proof)}};
        if(agreed)constructionResult(op,proof,true);
        return;
    }
}
}
