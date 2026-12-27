#include "core/strategy_events.hpp"
#include "core/p0.hpp"
#include "core/sp_strategy.hpp"
#include "core/plugin.hpp"
#include "domains/managed_events.hpp"
#include <MinHook.h>

namespace ai_player::m56::strategy_events {
extern "C" {
void P04ChoiceBoundary();
void SPChoiceBoundary();
void* SPFastChoice{};
void* SPOpenPrimary{};
void* P04OriginalChoice{};
void* P04CleanupChoice{};
}
namespace {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using Byte=std::uint8_t;
using engine::Read;
using engine::Pointer;
namespace instance=sdk::ent::COpenPlayerEvent;
constexpr Ptr chooser=0xcd9310,boundary=0xcd95a6,cleanup=0xcd9668;
constexpr Ptr aiTable=0x25bf310,secondaryTable=0x25bf3a8,interiorTable=0x25c0d60,openTable=0x2528dd0;
static_assert(sdk::kExeTimestamp==0x6B12A621 && instance::country==0x184 && instance::event==8 &&
    instance::primary==0x18c && sdk::glob::g_CurrentGameState==0x3359b98 && sdk::rt::CEvent_options==0x620);
struct Edge { Ptr at,value; };
constexpr Edge calls[]{
    {0xcc9e77,0xcc0650},{0xcca126,chooser},{0xcd938d,0xcc0650},
    {0xcd9471,0x429980},{0xcd947e,0x42a270},{0xcd949b,0xb2e690},
    {0xcd94bb,0xb2e3c0},{0xcd94dc,0x3591a0},{0xcd94ef,0xb2f150},{0xcd94fb,0x6a2570},
    {0xcd9535,0xb2de40},{0xcd9544,0xb2e3c0},{0xcd9561,0x3591a0},{0xcd9571,0xb2f150},{0xcd957d,0x6a2570},
    {0xcd95b3,0x1d19c00},{0xcd95cb,0x1d13fe0},{0xcd9618,0xaac5a0},{0xcd9656,0xaad490},{0xcd9662,0xc91860},
    {0xcd966f,0x2d0040},{0xcd96bd,0x2cfa00},{0xcd96c7,0x348ed0},{0xcd96d1,0x345760},
    {0x2f9d94,0x30a490},{0x30a51f,0xaac5a0},{0x30a548,0xaad490}
};
constexpr Edge anchors[]{
    // Weekly opt-out and open list loop. No test of the chooser's return.
    {0xcc9e50,0x57565508245c8948},{0xcc9e64,0x6864723d80f18b48},{0xcc9e6e,0x0003a2e901b00774},
    {0xcca0fb,0x480268fa96058b48},{0xcca102,0x4800000180b88b48},{0xcca109,0x480000018c806348},
    {0xcca110,0x74fd3b48c72c8d48},{0xcca120,0xe5e8ce8b48178b48},{0xcca12b,0x75fd3b4808c78348},
    {0xcca12f,0xce8b48ec75fd3b48},{0xcc0650,0x08498b4828ec8348},{0xcc066a,0xc28b000003a0908b},
    // Frame, owner check, array allocations and filtering. CD9310 itself may
    // already be owned by the Host single-player gate (checked separately).
    {0xcd9315,0x56535508244c8948},{0xcd931a,0x5541544157565355},{0xcd9322,0x08ec814857415641},
    {0xcd932d,0xe28b4c30246c8d48},{0xcd9335,0x8b48028b48f18b48},{0xcd933e,0x91840fc0843850ff},
    {0xcd9355,0x0000018424848b45},{0xcd938a,0xfffe72bee8ce8b48},{0xcd9392,0x00033f850fd83b48},
    {0xcd939b,0x6c8b4d1024748d4d},{0xcd93a0,0xad894c08246c8b4d},{0xcd93ac,0x20c78149007d8b4d},
    {0xcd93d8,0xe8c18b48f0e18348},{0xcd93e4,0x3024448d48e12b48},{0xcd9410,0x145d89db33105589},
    {0xcd942f,0xe8c18b48f0e18348},{0xcd943b,0x3024448d48e12b48},{0xcd9460,0x8938558930458948},
    {0xcd9483,0x00018c2484b60f41},{0xcd94a0,0x485e78c085f86348},{0xcd94c0,0x000000da840fc084},
    {0xcd9512,0x30a5b60f44f38b48},{0xcd953a,0x48d68b494474c084},{0xcd9549,0x02309d893574c084},
    {0xcd955a,0xe8004d8d4814558b},{0xcd9584,0x7cdd3b4110c68348},{0xcd958d,0x4800000228a58b4c},
    {0xcd9594,0x4c00000220b58b48},{0xcd959b,0x4800000238ad8b4c},
    // RNG, command branches, common exit, destructors and expiry.
    {0xcd95ac,0xe80000032cc18148},{0xcd95b8,0x483c4d6348c08b4c},{0xcd95d3,0x48881c8b08458b48},
    {0xcd9621,0x3050ff018b483ceb},{0xcd965c,0xf9e8d08b48cb8b48},{0xcd9667,0x000000d08d8d4890},
    {0xcd9674,0x48000000c08d8b48},{0xcd9688,0x0000b88d8b4810ff},{0xcd969e,0x0000b08d8b4810ff},
    {0xcd96b4,0x0000a88d8b4810ff},{0xcd96c2,0xf804e8284d8d4890},{0xcd96cc,0xc08ae8004d8d4890},
    {0xcd96d6,0x8d48c03202eb01b0},{0xcd96dc,0x41000001d8a58d48},{0xcd96e8,0xc35d5b5e5f5c415d},
    {0x2f9d72,0x2b7f000001888139},{0x2f9d86,0x7400000006a6b880},{0x9f974a,0x89010000019081c6},
    {0x52a03a,0x0f00000006afbe80},{0x9fc342,0x087989ff33118948},
    {0x30a0b4,0x480221ed15058d48},{0x30a104,0x4c000000019086c6},
    {0xcd9326,0x4800000208ec8148},{0xcd9464,0x8b493c5d89385589}
};
bool absolute(Ptr at,Ptr to) noexcept {
    return to&&(Pointer(at)&0xffffffffffffULL)==0x25ff&&Pointer(at+6)==to;
}
bool branch(Ptr at,Ptr to,Byte wanted) noexcept {
    std::int32_t distance{};
    Byte opcode{};
    return Read(at,opcode)&&opcode==wanted&&Read(at+1,distance)&&at+5+distance==to;
}
struct Binding {Ptr original{},callback{};};
bool owned(Ptr entry,Binding hook,Ptr relayOffset) noexcept {
    return hook.original && branch(entry,hook.original+relayOffset,0xe9)
        && absolute(hook.original+relayOffset,hook.callback);
}
bool choiceProfile(Ptr entry,Binding hook,Ptr after,Ptr normal) noexcept {
    // The vendored x64 MinHook inverts the short jle to jg +14, records
    // both original destinations, then appends the relay to our callback.
    const auto t=hook.original;
    Byte last{};
    return owned(entry,hook,34)&&Read(entry+5,last)&&last==0x77
        &&Pointer(t)==0x25ff0e7f00147d83&&absolute(t+6,after)&&absolute(t+20,normal);
}
bool profile(Ptr base,Ptr preferred,Binding gate={},Binding choice={}) noexcept {
    if(!base||!preferred||Pointer(base+interiorTable+0x38)!=preferred+0xcc9e50)return false;
    for(auto [at,to]:calls)if(!branch(base+at,base+to,0xe8))return false;
    for(auto [at,value]:anchors)if(Pointer(base+at)!=value)return false;
    if(!gate.original){
        if(Pointer(base+chooser)!=0x4c89481024548948)return false;
    }else if(!owned(base+chooser,gate,19)||(Pointer(gate.original)&0xffffffffffULL)!=0x1024548948||
             !absolute(gate.original+5,base+chooser+5))return false;
    Id aiLoad{};
    if(!Read(base+boundary-4,aiLoad)||aiLoad!=0x084e8b48)return false;
    return choice.original?choiceProfile(base+boundary,choice,base+0xcd9623,base+0xcd95ac)
                          :Pointer(base+boundary)==0x8148777e00147d83;
}
Binding managedGate(Ptr base) noexcept {
    if(!managed_events::Installed()||managed_events::image!=base)return {};
    return {reinterpret_cast<Ptr>(managed_events::original),reinterpret_cast<Ptr>(&managed_events::ChooseOne)};
}
Binding choiceGate() noexcept {
    return {reinterpret_cast<Ptr>(P04OriginalChoice),reinterpret_cast<Ptr>(&P04ChoiceBoundary)};
}
enum class Mode { off,observe,control };
std::atomic<Mode> mode{};
Ptr image{};
struct Counters {
    std::atomic<std::uint64_t> weeks{},visits{},after{},unique{},ordinary{},special{},specialChoices{},deferred{},unknown{},expired{},alreadyChosen{};
    std::atomic<Id> lastCountry{},lastInstance{},lastCount{};
} stats;
bool controller(Ptr ai,Id id) noexcept {
    const auto actor=Pointer(ai+0x320);
    Id bound{};
    return ai&&actor&&Pointer(ai)==image+aiTable&&Pointer(ai+0x380)==image+secondaryTable&&
        Read(ai+0x3a0,bound)&&bound==id&&Pointer(actor+0x1fa8)==ai&&authority::Actor(image,id,actor);
}
bool world(bool mp) noexcept {
    auto idler=Pointer(image+sdk::glob::g_CurrentInGameIdler);
    Ptr loading{};Byte value{};
    return idler&&Read(idler+sdk::rt::CGameIdler_is_multiplayer,value)&&value==static_cast<Byte>(mp)
        &&Read(image+sdk::glob::s_pLoadGameProgress,loading)&&!loading;
}
#include "sp_primary_events.inc"
enum class Eligibility { ordinary,specialChoice,special,unknown };
Eligibility classify(Ptr open,Ptr handle,int count,Ptr game,Id country,bool multiplayer,bool& continuing) noexcept {
    // Owner and event scope are independent. Never delay a choice that
    // cannot be addressed by the active instance reader.
    Byte primary{},chosen{},timed{};
    Id date{},now{},total{};
    auto definition=Pointer(handle);
    if(!definition||Pointer(open+instance::event)!=handle||
       !Read(open+instance::primary,primary)||primary>1||!Read(open+0x190,chosen)||chosen>1||
       !Read(definition+0x6a6,timed)||timed>1||
       !Read(definition+sdk::rt::CEvent_options+sdk::rt::CPdxArray_count,total)||
       count<0||static_cast<Id>(count)>total)return Eligibility::unknown;
    Id prior{};
    if(chosen&&!event_source::DialogSelected(open,definition,prior,[](Ptr at,auto& v){return Read(at,v);})){
        ++stats.alreadyChosen;return Eligibility::special;
    }
    continuing=chosen!=0; // DialogSelected verified the exact prior question.
    std::uint64_t scopeType{};
    if(!Read(definition+0xb0,scopeType))return Eligibility::unknown;
    event_source::Subject subject;
    if(!primary||total>64||!event_source::OwnedSubject(image,open+instance::scope,country,multiplayer,subject)||
       subject.kind!=scopeType)return Eligibility::special;
    if(timed){
        if(!game||!Read(game+sdk::rt::CGameState_date_hours,now)||!Read(open+instance::date,date))
            return Eligibility::unknown;
        if(date<=now){++stats.expired;return Eligibility::special;}
    }
    switch(event_source::Classify(definition,[](Ptr at,auto& v){return Read(at,v);})){
    case event_source::Definition::ordinary:return Eligibility::ordinary;
    case event_source::Definition::special:return Eligibility::specialChoice;
    case event_source::Definition::automatic:return Eligibility::special;
    default:return Eligibility::unknown;
    }
}
void fail(const char* why) noexcept {
    if(solo::active())solo::fail(why);
    else p0::strategy_fault(why);
}
// A preference can arrive between weekly ticks. Visit that exact instance
// on the next held day. If it became forced in the meantime, leave the
// native forced result on its original schedule.
thread_local Ptr earlyInstance{};
bool unknown(bool controlling) noexcept {
    ++stats.unknown;
    if(controlling)fail("event_choice_context_unknown");
    return earlyInstance!=0;
}
namespace choice=sdk::cmd::select_event_option;
static_assert(choice::kSize==0x1a0&&choice::scope==0x30&&choice::id==0x28&&choice::human==0x2c);
// CD95DA dispatches AI +30 (1728C0, return this). C91860 owns the
// draft on entry, including validation refusal. Only the pre-transfer
// failure path may destroy it. A queue append is not game confirmation.
bool enqueueChoice(Ptr ai,Ptr handle,const event_source::Row& row,Id wanted,bool dialog) noexcept {
    const auto table=image+choice::kVtableRva;
    Id prior{},n{};
    if(Pointer(image+aiTable+0x30)!=image+0x1728c0||Pointer(table)!=image+0xaac630||
       Pointer(table+0x40)!=image+0xaad360||Pointer(image+0xaac5a0)!=0x74894810245c8948ULL||
       !branch(image+0xcd95ec,image+sdk::kRvaEngineAlloc,0xe8)||
       !Read(ai+0x55c,prior)||prior>=4096)return false;
    using Construct=Ptr(*)(Ptr,Ptr,Ptr,Id,Id,Id);
    __try {
        const auto storage=reinterpret_cast<Ptr(*)(std::size_t)>(image+sdk::kRvaEngineAlloc)(choice::kSize);
        if(!storage)return false;
        const auto cmd=reinterpret_cast<Construct>(image+0xaac5a0)(
            storage,handle,row.scope,wanted,row.id,engine::InvalidId);
        if(cmd!=storage||Pointer(cmd)!=table)return false;
        Id human{},option{},definition{},id{};
        if(!Read(cmd+choice::human,human)||human!=engine::InvalidId||
           !Read(cmd+choice::id,id)||id!=row.id||!Read(cmd+choice::event,definition)||definition!=row.definition||
           !Read(cmd+choice::option,option)||option!=wanted||
           !event_source::CopiedSubject(image,cmd+choice::scope,row,false)||
           !event_options::Legal(image,row.event,cmd+choice::scope,true,wanted,dialog)){
            reinterpret_cast<void(*)(Ptr,unsigned)>(image+0xaac630)(cmd,1);
            return false;
        }
        reinterpret_cast<void(*)(Ptr,Ptr)>(image+0xc91860)(ai,cmd);
        return Read(ai+0x55c,n)&&n==prior+1&&Pointer(Pointer(ai+0x550)+prior*sizeof(Ptr))==cmd;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
using managed_events::Stage;
std::shared_ptr<managed_events::Decision> approved(
    const std::shared_ptr<managed_events::Feed>& feed,Ptr open,Id country,Id id) noexcept {
    if(!feed||feed->country!=country||feed->base!=image||!feed->New(id)||solo::fault())return {};
    auto d=feed->requests.Get(id);
    if(!d||!d->index||*d->index>=64||d->row.country!=country||d->row.open!=open||d->row.id!=id||
       d->stage!=Stage::Waiting||!d->arbitration||!feed->Live()||!feed->Current(*d)||
       feed!=managed_events::active.load()||!event_source::Recheck(image,d->row))return {};
    return d;
}
void offer(Ptr ai,Ptr open,Ptr handle,Ptr frame,Id country,Id id,int count) noexcept {
    const auto feed=managed_events::active.load();
    const auto d=approved(feed,open,country,id);
    if(!d||Pointer(handle)!=d->row.event||count>64)return;
    const auto indices=Pointer(frame+8);
    bool found=false;
    if(!indices)return;
    for(int i=0;i<count;++i){
        Id index{};
        if(!Read(indices+i*sizeof(Id),index)||index>=64)return;
        if(index==*d->index)found=true;
    }
    Stage waiting=Stage::Waiting;
    if(!found||!event_options::Legal(image,d->row.event,d->row.scope,true,*d->index,d->dialog)||
       !d->stage.compare_exchange_strong(waiting,Stage::Forwarding))return;
    if(!(d->dialog?feed->New(id):feed->Claim(id))||!feed->Live()||!feed->Current(*d)||!d->arbitration||
       feed!=managed_events::active.load()||feed->requests.Get(id)!=d||
       !solo::held(country)||!event_source::Recheck(image,d->row)){
        d->stage=Stage::Expired;
        return;
    }
    if(enqueueChoice(ai,handle,d->row,*d->index,d->dialog)){
        ++solo::sent;
        d->stage=Stage::Offered;
    }else{
        d->stage=Stage::Skipped;
        solo::fail("event_choice_enqueue_unconfirmed");
    }
}
}
extern "C" bool P04InspectChoice(Ptr planner,Ptr open,Ptr handle,Ptr frame) noexcept {
    const auto active=mode.load();
    if(active==Mode::off)return false;
    const bool control=active==Mode::control;
    Id country{},instanceId{};
    if(!open||!Read(open+instance::country,country))return false;
    const bool single=control&&solo::held(country);
    const bool early=single&&earlyInstance==open;
    if((control&&!single&&!p0::events_held(country))||!world(control&&!single))return early;
    if(!planner||Pointer(planner)!=image+interiorTable||!controller(Pointer(planner+8),country))
        return unknown(control);
    int count{},weights{};
    if(Pointer(open)!=image+openTable||!Read(open+instance::id,instanceId)||
       !Read(frame+0x14,count)||count<0||!Read(frame+0x3c,weights)||weights!=count)
        return unknown(control);
    ++stats.visits;
    stats.lastCountry=country;stats.lastInstance=instanceId;stats.lastCount=count;
    if(!count){++stats.after;return early;}
    // Fast path for ordinary automatic resolutions. After a non-closing
    // answer the last question can disappear, leaving only the exit.
    Byte chosen{};
    if(count==1&&(!Read(open+0x190,chosen)||chosen!=1)){++stats.unique;return early;}
    bool continuing=false;
    const auto eligibility=classify(open,handle,count,Pointer(image+sdk::glob::g_CurrentGameState),country,control&&!single,continuing);
    if(eligibility==Eligibility::unknown)return unknown(control);
    const bool ordinary=eligibility==Eligibility::ordinary||eligibility==Eligibility::specialChoice;
    Id terminals{};
    if(ordinary){
        // CD9561 records even a dialog-only option. B2F159 gives it
        // zero AI weight and AAC844 skips the terminal history.
        const auto indices=Pointer(frame+8),options=Pointer(Pointer(handle)+0x628);
        Id n{};
        if(!indices||!options||!Read(Pointer(handle)+0x634,n)||n>64)return unknown(control);
        std::uint64_t seen{};
        for(int i=0;i<count;++i){
            Id k{};Byte dialog{};
            if(!Read(indices+i*4,k)||k>=n||(seen&(1ULL<<k)))return unknown(control);
            seen|=1ULL<<k;
            const auto option=Pointer(options+16*k);
            if(!option||!Read(option+0x4eb,dialog)||dialog>1)return unknown(control);
            terminals+=dialog==0;
        }
        if(!event_options::Conversation{true,continuing}.pending(terminals,count-terminals)){++stats.unique;return early;}
    }
    if(eligibility==Eligibility::specialChoice)++stats.specialChoices;
    else if(ordinary)++stats.ordinary;
    else ++stats.special;
    if(!defer(control&&mode.load()==Mode::control&&
              (single?solo::held(country):p0::events_held(country)),ordinary,terminals,count-terminals,continuing))return early;
    if(single)offer(Pointer(planner+8),open,handle,frame,country,instanceId,count);
    ++stats.deferred;
    return true;
}
namespace {
struct List {
    Ptr data{};Id count{};
    bool operator==(const List&) const=default;
    bool load(Ptr at,Id limit) noexcept {
        return Read(at,data)&&Read(at+12,count)&&count<=limit&&(!count||data);
    }
};
using Choose=void(*)(Ptr,Ptr);
bool weekly(Ptr ai,Id country,Choose choose,bool due=true) noexcept {
    Byte paused{};
    List ministers,events;
    const bool single=solo::held(country);
    if(!choose||!world(!single)||!controller(ai,country)||!Read(image+0x33502e0,paused))return false;
    if(paused)return true; // CC9E67 skips the entire interior week.
    if(!ministers.load(ai+0x348,4096))return false;
    Ptr planner{};
    for(Id i=0;i<ministers.count;++i){
        auto entry=Pointer(ministers.data+i*sizeof(Ptr));
        if(!entry||!Pointer(entry))return false;
        if(Pointer(entry)!=image+interiorTable)continue;
        if(planner||Pointer(entry+8)!=ai)return false;
        planner=entry;
    }
    if(!planner)return true; // No such minister in the native weekly list.
    const auto game=Pointer(image+sdk::glob::g_CurrentGameState);
    if(!game||!events.load(game+0x180,16384))return false;
    for(Id i=0;i<events.count;++i){
        const auto open=Pointer(events.data+i*sizeof(Ptr));
        Id owner{};
        if(!open||!Read(open+instance::country,owner)||(owner==country&&Pointer(open)!=image+openTable))
            return false;
    }
    if(due)++stats.weeks;
    // This is the only replacement for CCA0FB..CCA132. Keep no event,
    // selection or command after returning. Never replay a partial pass.
    for(Id i=0;i<events.count;++i){
        List live;
        Id owner{};
        if(!world(!single)||game!=Pointer(image+sdk::glob::g_CurrentGameState)||
           !live.load(game+0x180,16384)||events!=live){
            fail("event_iteration_changed");
            break;
        }
        const auto open=Pointer(events.data+i*sizeof(Ptr));
        if(!open||!Read(open+instance::country,owner)||
           (owner==country&&(Pointer(open)!=image+openTable||Pointer(planner+8)!=ai||!controller(ai,country)))){
            fail("event_iteration_changed");
            break;
        }
        if(owner!=country)continue;
        if(!due){
            Id id{};
            if(!single||!Read(open+instance::id,id)||!approved(managed_events::active.load(),open,country,id))continue;
            earlyInstance=open;
        }
        choose(planner,open);
        earlyInstance=0;
    }
    return true;
}
bool bind(Ptr base,Mode wanted) noexcept {
    if(image)return base==image&&mode.load()==wanted;
    if(!MatchesBuild(base)||!profile(base,base,managedGate(base)))return false;
    image=base;
    auto target=reinterpret_cast<void*>(base+boundary);
    P04CleanupChoice=reinterpret_cast<void*>(base+cleanup);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&P04ChoiceBoundary),&P04OriginalChoice)!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);return false;}
    if(!profile(base,base,managedGate(base),choiceGate())){
        MH_DisableHook(target);
        return false;
    }
    if(wanted==Mode::control)installPrimary(base);
    mode=wanted;
    return true;
}
}
bool install(Ptr base) noexcept {return bind(base,Mode::control);}
bool observe(Ptr base) noexcept {return bind(base,Mode::observe);}
void remove() noexcept {
    if(managed_events::primaryRouting.exchange(false))MH_DisableHook(reinterpret_cast<void*>(image+fastEntry));
    if(mode.exchange(Mode::off)!=Mode::off)MH_DisableHook(reinterpret_cast<void*>(image+boundary));
}
bool held_daily(Ptr ai,Id country,bool due) noexcept {
    const bool requested=solo::held(country)&&solo::choicePending.exchange(false);
    if(!due&&!requested)return true;
    return mode.load()==Mode::control&&profile(image,image,managedGate(image),choiceGate())
        &&weekly(ai,country,reinterpret_cast<Choose>(image+chooser),due);
}
nlohmann::json observations(){
    const auto current=mode.load();
    return {{"bound",current!=Mode::off},{"observe_only",current==Mode::observe},
        {"held_weeks",stats.weeks.load()},{"filtered",stats.visits.load()},
        {"after",stats.after.load()},{"forced_or_unique",stats.unique.load()},
        {"ordinary_multi",stats.ordinary.load()},{"special_multi",stats.specialChoices.load()},
        {"preserved_special",stats.special.load()},{"preserved_deadlines",stats.expired.load()},
        {"preserved_already_selected",stats.alreadyChosen.load()},
        {"deferred",stats.deferred.load()},{"unclassified",stats.unknown.load()},
        {"last_country_id",stats.lastCountry.load()},{"last_instance_id",stats.lastInstance.load()},
        {"last_legal_count",stats.lastCount.load()}};
}
}
