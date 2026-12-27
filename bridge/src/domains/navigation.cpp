#include "domains/navigation.hpp"

#include "core/authority.hpp"
#include "core/p0_effects.hpp"
#include "domains/choice_message.hpp"
#include "domains/space.hpp"

#include <algorithm>
#include <array>
#include <mutex>
#include <optional>
#include <utility>
#ifdef M56_PRODUCTION
#include <MinHook.h>
#endif

namespace ai_player::navigation {
namespace {
using engine::InvalidId;
using engine::Pointer;
using engine::Read;
using engine::Resolve;
namespace orbit=sdk::cmd::fleet_orbit_planet;
namespace use=sdk::cmd::use_bypass_command;
namespace explore=sdk::cmd::explore_bypass_command;
namespace bypass=sdk::ent::CBypass;
namespace fleetOrder=sdk::ent::CFleetOrder;
namespace celestial=sdk::ent::CCelestialCoordinate;

// Yidhar/stellaris-mcp (MIT), GalaxyManager::OrbitPlanet, UseBypass and
// ExploreBypass. Scope and result receipts below refer to the delegated empire.
struct Layout {
    std::string_view action;
    Ptr table,factory,check,execute,destroy,factoryCode,checkCode,executeCode,orderTable;
    Id orderToken;
};
constexpr std::array layouts{
    Layout{"orbit_planet",orbit::kVtableRva,orbit::kFactoryRva,0xb53f50,0xb53c20,0xa2c680,
        0x000048b928ec8348ULL,0x8b4820ec83485340ULL,0x57565520245c8948ULL,0x25c4420,0x2d0e},
    Layout{"use_bypass",use::kVtableRva,use::kFactoryRva,0xb63f50,0xb63e50,0x1caf90,
        0x000030b928ec8348ULL,0x74894808245c8948ULL,0x74894810245c8948ULL,0x25c7f80,0x3b0b},
    Layout{"explore_bypass",explore::kVtableRva,explore::kFactoryRva,0xb63be0,0xb63b20,0x1caf90,
        0x000030b928ec8348ULL,0x74894808245c8948ULL,0x74894810245c8948ULL,0x25c8118,0x3b07}
};
constexpr Id PlanetOrbitKind=1;
constexpr Ptr LocationResolver=0x92ef70;
static_assert(sdk::kExeTimestamp==0x6b12a621&&orbit::orbitable==0x28&&
    orbit::queue==0x40&&use::bypass==0x24&&explore::bypass==0x24&&bypass::owner==0x58);

const Layout* Find(std::string_view action) noexcept {
    const auto at=std::ranges::find(layouts,action,&Layout::action);
    return at!=layouts.end()?&*at:nullptr;
}

Id Ref(const Json& args,const char* key){
    const auto it=args.find(key);
    return it!=args.end()&&it->is_number_integer()&&*it>=0&&*it<InvalidId?it->get<Id>():InvalidId;
}

bool Ready(Ptr image,const Layout& layout) noexcept {
    const auto table=image+layout.table;
    return image&&Pointer(table)==image+layout.destroy&&Pointer(table+0x40)==image+layout.check&&
        Pointer(table+0x48)==image+layout.execute&&Pointer(image+layout.factory)==layout.factoryCode&&
        Pointer(image+layout.check)==layout.checkCode&&m56::effects::entry(image,layout.execute,layout.executeCode);
}

Ptr Country(Ptr image,Id id){
    const auto country=Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,id);
    return authority::Actor(image,id,country)?country:0;
}

std::optional<std::vector<Id>> References(Ptr array){
    const auto data=Pointer(array+8);
    Id count{},after{};
    if(!Read(array+0x14,count)||count>65536||(count&&!data))return {};
    std::vector<Id> refs;
    refs.reserve(count);
    for(Id i=0;i<count;++i){
        Id id{};
        if(!Read(data+i*sizeof(Id),id))return {};
        if(id!=InvalidId)refs.push_back(id);
    }
    if(Pointer(array+8)!=data||!Read(array+0x14,after)||after!=count)return {};
    std::ranges::sort(refs);
    refs.erase(std::unique(refs.begin(),refs.end()),refs.end());
    return refs;
}

bool ObjectIntel(Ptr image,Id country,Ptr system) noexcept {
    const auto actor=Country(image,country);
    Id owner{};
    if(!actor||!system||!Read(system+sdk::rt::CGalacticObject_owner,owner))return false;
    if(owner==country)return true;
    __try {
        const auto intel=reinterpret_cast<std::uint8_t(*)(Ptr,Ptr)>(image+sdk::fn::CCountry_GetIntelLevel)(actor,system);
        return intel>=2&&intel<=4;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}

Id BypassSystem(Ptr image,Ptr object) noexcept {
    Id type{},id{},system{};
    if(!object||Pointer(image+LocationResolver)!=0x0002c9870f09f983ULL||
        Pointer(image+0xe20a4d)!=0xc88b48ffb0e51ee8ULL||!Read(object+bypass::owner+8,type)||
        !Read(object+bypass::owner+12,id))return InvalidId;
    // E20A47 resolves the bypass object's tagged location and gets its coordinate.
    __try {
        const auto location=reinterpret_cast<Ptr(*)(Id,Id)>(image+LocationResolver)(type,id);
        const auto getter=Pointer(Pointer(location)+8);
        if(!getter)return InvalidId;
        const auto coordinate=reinterpret_cast<Ptr(*)(Ptr)>(getter)(location);
        return coordinate&&Read(coordinate+celestial::origin,system)?system:InvalidId;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return InvalidId; }
}

Ptr BypassObject(Ptr image,Id id){return Resolve(image,sdk::db::CBypass,sdk::rt::CBypass_id,id);}

struct Known {Ptr object{};Id system{InvalidId};};
Known KnownBypass(Ptr image,Id country,Id id){
    const auto object=BypassObject(image,id);
    const auto where=BypassSystem(image,object);
    if(where==InvalidId)return {};
    const auto system=Resolve(image,sdk::db::CGalacticObject,sdk::rt::CGalacticObject_id,where);
    if(!ObjectIntel(image,country,system))return {};
    const auto members=References(system+sdk::ent::CGalacticObject::bypasses);
    return members&&std::ranges::binary_search(*members,id)?Known{object,where}:Known{};
}

std::optional<std::vector<Id>> Links(Ptr object){
    auto links=References(object+bypass::active_connections);
    Id direct{};
    if(!links||!Read(object+bypass::linked_to,direct))return {};
    if(direct!=InvalidId&&!std::ranges::binary_search(*links,direct))links->push_back(direct);
    return links;
}

std::optional<bool> Usable(Ptr image,Id country,Id id){
    const auto actor=Country(image,country);
    const auto refs=actor?References(actor+sdk::ent::CCountry::usable_bypasses):std::nullopt;
    return refs?std::optional(std::ranges::binary_search(*refs,id)):std::nullopt;
}

std::optional<bool> Active(Ptr object){
    std::uint8_t flag{};
    if(!object||!Read(object+bypass::active,flag)||flag>1)return {};
    return bool(flag);
}

std::optional<bool> InOrbit(Ptr fleet,Id planet){
    Id id{},status{};
    std::uint8_t type{};
    if(!Read(fleet+0x678,id)||!Read(fleet+0x67c,type)||!Read(fleet+0x690,status))return {};
    return id==planet&&type==PlanetOrbitKind&&status==2;
}

struct QueueRow {Id id;Ptr object;bool active;Id token;};
std::optional<std::vector<QueueRow>> Queue(Ptr image,Ptr fleet){
    const auto empty=Pointer(image+0x3358200),active=Pointer(fleet+0x2c8),queue=Pointer(fleet+0x2d8);
    Id count{},after{};
    if(!empty||!active||!Read(fleet+0x2e4,count)||count>100||count+(active!=empty)>100||(count&&!queue))return {};
    std::vector<QueueRow> out;
    out.reserve(count+1);
    auto add=[&](Ptr item,bool isActive){
        Id id{};
        if(!item||item==empty||!Read(item+fleetOrder::order_id,id)||id==InvalidId||std::ranges::find(out,id,&QueueRow::id)!=out.end())return false;
        Id token{};
        if(!Read(item+0x18,token))return false;
        out.push_back({id,item,isActive,token});
        return true;
    };
    if(active!=empty&&!add(active,true))return {};
    for(Id i=0;i<count;++i)if(!add(Pointer(queue+i*sizeof(Ptr)),false))return {};
    if(Pointer(fleet+0x2c8)!=active||Pointer(fleet+0x2d8)!=queue||!Read(fleet+0x2e4,after)||after!=count)return {};
    return out;
}

bool Matches(Ptr image,const Layout& layout,Ptr item,const Trace& trace){
    Id token{},id{},destination{};
    if(Pointer(item)!=image+layout.orderTable||!Read(item+0x18,token)||token!=layout.orderToken||
        !Read(item+0x28,id)||id!=trace.subject)return false;
    if(layout.action=="orbit_planet"){
        std::uint8_t kind{};
        return Read(item+0x2c,kind)&&kind==PlanetOrbitKind;
    }
    return layout.action!="use_bypass"||(Read(item+0x2c,destination)&&destination==trace.destination);
}

struct Witness {
    Ptr world{},fleet{};
    Id fleetId{},country{},id{},subject{},destination{InvalidId},token{};
    std::uint64_t sequence{};
    Id sourceSystem{InvalidId},targetSystem{InvalidId},arrivedVia{InvalidId},hours{InvalidId};
    Ptr subjectObject{},destinationObject{};
    bool explored{},arrived{};
};
std::mutex witnessesMutex;
std::array<Witness,1024> witnesses{};
std::uint64_t nextWitness{};
#ifdef M56_PRODUCTION
std::array<Witness,512> watched{};
std::size_t nextWatch{};
#endif

std::uint64_t WitnessFence(){
    std::lock_guard lock(witnessesMutex);
    return nextWitness;
}

Witness Witnessed(const Layout& layout,const Trace& state){
    Witness proof{};
    if(state.order==InvalidId)return proof;
    std::lock_guard lock(witnessesMutex);
    for(auto n=nextWitness;n>state.firstWitness&&nextWitness-n<witnesses.size();){
        const auto& row=witnesses[--n%witnesses.size()];
        if(row.sequence!=n||row.world!=state.world||row.fleet!=state.fleetObject||row.fleetId!=state.fleet||
           row.country!=state.country||row.id!=state.order||row.subject!=state.subject||
           row.destination!=state.destination||row.token!=layout.orderToken||row.subjectObject!=state.subjectObject||
           row.sourceSystem!=state.sourceSystem||(state.system!=InvalidId&&row.targetSystem!=state.system))continue;
        if(!proof.world)proof=row;
        else if(proof.arrivedVia==row.arrivedVia&&proof.targetSystem==row.targetSystem)proof.explored|=row.explored;
        if(proof.arrived&&(layout.action!="explore_bypass"||proof.explored))break;
    }
    return proof;
}

#ifdef M56_PRODUCTION
constexpr Ptr OrbitTick=0xdfa9e0,BypassTick=0xe208c0;
using Tick=void(*)(Ptr,Ptr);
Tick orbitTick{},bypassTick{};
Ptr observerImage{};
bool observersInstalled{};

void WatchOrder(const Layout& layout,const Trace& trace){
    std::lock_guard lock(witnessesMutex);
    watched[nextWatch++%watched.size()]={trace.world,trace.fleetObject,trace.fleet,trace.country,
        trace.order,trace.subject,trace.destination,layout.orderToken,trace.firstWitness,trace.sourceSystem,
        trace.system,InvalidId,InvalidId,trace.subjectObject,trace.destinationObject};
}

bool CaptureWitness(Ptr order,Ptr fleet,const Layout& layout,Witness& row){
    if(Pointer(fleet+0x2c8)!=order||Pointer(order)!=observerImage+layout.orderTable||
        !Read(order+0x18,row.token)||row.token!=layout.orderToken||
        !Read(order+fleetOrder::order_id,row.id)||row.id==InvalidId||!Read(order+0x28,row.subject)||row.subject==InvalidId||
        !Read(fleet+sdk::rt::CFleet_id,row.fleetId)||row.fleetId==InvalidId||!Read(fleet+0x448,row.country)||row.country==InvalidId)return false;
    if(layout.action=="orbit_planet"){
        std::uint8_t kind{};
        if(!Read(order+0x2c,kind)||kind!=PlanetOrbitKind)return false;
    }else if(layout.action=="use_bypass"&&(!Read(order+0x2c,row.destination)||row.destination==InvalidId))return false;
    row.world=Pointer(observerImage+sdk::glob::g_CurrentGameState);
    row.fleet=fleet;
    if(!row.world||!authority::OwnFleet(observerImage,row.country,row.fleetId))return false;
    std::lock_guard lock(witnessesMutex);
    for(auto n=nextWatch;n&&nextWatch-n<watched.size();){
        const auto& entry=watched[--n%watched.size()];
        if(entry.world==row.world&&entry.fleet==row.fleet&&entry.fleetId==row.fleetId&&entry.country==row.country&&
           entry.id==row.id&&entry.subject==row.subject&&entry.destination==row.destination&&entry.token==row.token){
            row=entry;return true;
        }
    }
    return false;
}

void Remember(Witness row){
    if(Pointer(observerImage+sdk::glob::g_CurrentGameState)!=row.world||
       !authority::OwnFleet(observerImage,row.country,row.fleetId)||
       !Read(row.world+sdk::rt::CGameState_date_hours,row.hours)||
       Resolve(observerImage,sdk::db::CFleet,sdk::rt::CFleet_id,row.fleetId)!=row.fleet)return;
    std::lock_guard lock(witnessesMutex);
    row.sequence=nextWitness;
    witnesses[nextWitness++%witnesses.size()]=row;
}

void OnOrbitTick(Ptr order,Ptr fleet){
    Witness row;
    const bool moved=CaptureWitness(order,fleet,layouts[0],row)&&InOrbit(fleet,row.subject)==false;
    orbitTick(order,fleet);
    if(moved&&InOrbit(fleet,row.subject)==true&&
       Resolve(observerImage,sdk::db::CPlanet,sdk::rt::CPlanet_id,row.subject)==row.subjectObject){
        const auto p=space::ReadFleetPosition(observerImage,fleet);
        if(p.readable&&!p.in_ftl&&p.system_id==row.targetSystem){row.arrived=true;Remember(row);}
    }
}

void OnBypassTick(Ptr order,Ptr fleet){
    const auto table=Pointer(order);
    const auto& mode=table==observerImage+layouts[1].orderTable?layouts[1]:layouts[2];
    Witness row;
    Id start{},end{};
    const bool tracking=CaptureWitness(order,fleet,mode,row)&&Read(order+sdk::ent::CBypassBaseOrder::state,start)&&
        start<3&&BypassObject(observerImage,row.subject)==row.subjectObject&&
        BypassSystem(observerImage,row.subjectObject)==row.sourceSystem;
    const bool discovering=tracking&&row.destination==InvalidId&&start==1;
    const auto usable=discovering?Usable(observerImage,row.country,row.subject):std::nullopt;
    bypassTick(order,fleet);
    if(!tracking||Pointer(observerImage+sdk::glob::g_CurrentGameState)!=row.world||
       Pointer(fleet+0x2c8)!=order||Pointer(order)!=table||!Read(order+sdk::ent::CBypassBaseOrder::state,end)||
       !Read(order+sdk::ent::CBypassBaseOrder::destination,row.arrivedVia)||row.arrivedVia==InvalidId||
       (row.destination!=InvalidId&&row.arrivedVia!=row.destination))return;
    const auto endpoint=BypassObject(observerImage,row.arrivedVia);
    const auto system=BypassSystem(observerImage,endpoint);
    if(!endpoint||system==InvalidId||(row.destinationObject&&endpoint!=row.destinationObject)||
       (row.targetSystem!=InvalidId&&row.targetSystem!=system))return;
    row.targetSystem=system;
    // E22657 records the discovered endpoint and switches to 2. E210E7
    // switches 2 -> 3 only at that exit. Crossing a system boundary on a
    // nested approach leg is not evidence of this bypass being used.
    if(discovering&&end==2&&usable==false&&Usable(observerImage,row.country,row.subject)==true){
        row.explored=true;Remember(row);
    }
    if(start==2&&end==3){
        const auto p=space::ReadFleetPosition(observerImage,fleet);
        if(p.readable&&!p.in_ftl&&p.system_id==system){row.arrived=true;Remember(row);}
    }
}
#endif

struct Draft {
    Ptr image;
    const Layout& layout;
    Ptr object{};
    ~Draft() noexcept {
        __try { if(object&&Pointer(object)==image+layout.table)
            reinterpret_cast<Ptr(*)(Ptr,unsigned)>(image+layout.destroy)(object,1); }
        __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    bool Open(const Trace& trace) noexcept {
        __try {
            object=reinterpret_cast<Ptr(*)()>(image+layout.factory)();
            if(!object||Pointer(object)!=image+layout.table)return false;
            *reinterpret_cast<Id*>(object+0x20)=trace.fleet;
            if(layout.action=="orbit_planet"){
                *reinterpret_cast<Id*>(object+orbit::orbitable)=trace.subject;
                *reinterpret_cast<std::uint8_t*>(object+orbit::orbitable+4)=PlanetOrbitKind;
                *reinterpret_cast<std::uint8_t*>(object+orbit::queue)=trace.mode==1?1:0;
                *reinterpret_cast<std::uint8_t*>(object+orbit::queue_to_front)=0;
            }else if(layout.action=="use_bypass"){
                *reinterpret_cast<Id*>(object+use::bypass)=trace.subject;
                *reinterpret_cast<Id*>(object+use::destination)=trace.destination;
                *reinterpret_cast<Id*>(object+use::queue)=trace.mode;
            }else{
                *reinterpret_cast<Id*>(object+explore::bypass)=trace.subject;
                *reinterpret_cast<Id*>(object+explore::queue)=trace.mode;
            }
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    int Validate(void* reason=nullptr) const noexcept {
        __try { return reinterpret_cast<bool(*)(Ptr,void*)>(image+layout.check)(object,reason)?1:0; }
        __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
    }
    bool Execute() const noexcept {
        __try { reinterpret_cast<void(*)(Ptr)>(image+layout.execute)(object);return true; }
        __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
};

bool InspectArgs(Ptr image,Id country,const Json& args,Trace& state){
    const auto action=args.value("action","");
    const auto* layout=Find(action);
    const auto fleet=Ref(args,"fleet_id");
    if(!layout||!Ready(image,*layout)||fleet==InvalidId||!Country(image,country)||!authority::OwnFleet(image,country,fleet)||
        !args.contains("commit")||args.at("commit")!=true||
        (args.contains("append_queue")&&!args.at("append_queue").is_boolean())||
        (args.contains("replace_current")&&!args.at("replace_current").is_boolean())||
        (args.value("append_queue",false)&&args.value("replace_current",false)))return false;
    const auto ship=Resolve(image,sdk::db::CFleet,sdk::rt::CFleet_id,fleet);
    const auto world=Pointer(image+sdk::glob::g_CurrentGameState);
    if(!world||!ship)return false;
    state={};
    state.mode=args.value("replace_current",false)?2u:args.value("append_queue",false)?1u:0u;
    state.world=world;
    state.fleetObject=ship;
    state.country=country;
    state.fleet=fleet;
    state.firstWitness=WitnessFence();
    state.action=action;
    if(action=="orbit_planet"){
        if(args.size()!=4+args.contains("append_queue")+args.contains("replace_current"))return false;
        state.subject=Ref(args,"planet_id");
        if(state.subject==InvalidId)return false;
        state.system=space::VisibleBodySystem(image,country,state.subject);
        state.subjectObject=Resolve(image,sdk::db::CPlanet,sdk::rt::CPlanet_id,state.subject);
        if(state.system==InvalidId||!state.subjectObject)return false;
    }else{
        const bool usingBypass=action=="use_bypass";
        if(args.size()!=4+usingBypass+args.contains("append_queue")+args.contains("replace_current")+args.contains("destination_bypass_id")||
            (!usingBypass&&args.contains("destination_bypass_id")))return false;
        state.subject=Ref(args,"bypass_id");
        const auto source=KnownBypass(image,country,state.subject);
        if(!source.object)return false;
        state.subjectObject=source.object;
        state.sourceSystem=source.system;
        state.sourceUsable=Usable(image,country,state.subject);
        state.sourceActive=Active(source.object);
        if(usingBypass){
            state.system=Ref(args,"target_system_id");
            const auto explicitDestination=Ref(args,"destination_bypass_id");
            if(state.system==InvalidId||(args.contains("destination_bypass_id")&&explicitDestination==InvalidId)||state.system==source.system)return false;
            const auto links=Links(source.object);
            if(!links)return false;
            for(Id id:*links){
                if(explicitDestination!=InvalidId&&id!=explicitDestination)continue;
                const auto endpoint=KnownBypass(image,country,id);
                if(!endpoint.object||endpoint.system!=state.system)continue;
                if(state.destination!=InvalidId)return false;
                state.destination=id;
                state.destinationObject=endpoint.object;
            }
            if(state.destination==InvalidId)return false;
        }
    }
    const auto queue=Queue(image,ship);
    if(!queue||(state.mode!=2&&queue->size()>=100))return false;
    // B53C6F uses a boolean and clears the whole queue on zero. An idle
    // orbit uses the tail so a later player order cannot be silently lost.
    if(action=="orbit_planet"&&!state.mode){
        if(!queue->empty())return false;
        state.mode=1;
    }
    for(const auto& row:*queue){
        state.precedingOrders.push_back(row.id);
        state.precedingTokens.push_back(row.token);
    }
    return true;
}

Json Canonical(const Trace& state){
    Json args={{"action",state.action},{"fleet_id",state.fleet},{"commit",true}};
    if(state.action=="orbit_planet")args["planet_id"]=state.subject;
    else args["bypass_id"]=state.subject;
    if(state.action=="use_bypass")args.update({{"destination_bypass_id",state.destination},{"target_system_id",state.system}});
    if(state.mode==1)args["append_queue"]=true;
    if(state.mode==2)args["replace_current"]=true;
    return args;
}
}

Ptr KnownBypassObject(Ptr image,Id country,Id bypassId) {
    return KnownBypass(image,country,bypassId).object;
}

bool Profile(Ptr image) noexcept {
    return std::ranges::all_of(layouts,[&](const auto& layout){return Ready(image,layout);});
}

bool ReadbackProfile(Ptr image) noexcept {
#ifdef M56_PRODUCTION
    return observersInstalled&&observerImage==image&&Profile(image);
#else
    return false;
#endif
}

bool InstallReadback(Ptr image) noexcept {
#ifdef M56_PRODUCTION
    if(observersInstalled)return observerImage==image;
    if(!Profile(image)||Pointer(image+layouts[0].orderTable+0x68)!=image+OrbitTick||
        Pointer(image+layouts[1].orderTable+0xb0)!=image+0xe21120||Pointer(image+layouts[2].orderTable+0xb0)!=image+0xe21120||
        Pointer(image+layouts[1].orderTable+0x170)!=image+0xe20fd0||Pointer(image+layouts[2].orderTable+0x160)!=image+0xe220f0||
        Pointer(image+layouts[1].orderTable+0x68)!=image+BypassTick||Pointer(image+layouts[2].orderTable+0x68)!=image+BypassTick||
        Pointer(image+OrbitTick)!=0x57565510245c8948ULL||Pointer(image+BypassTick)!=0x83485708245c8948ULL)return false;
    observerImage=image;
    const auto orbit=reinterpret_cast<void*>(image+OrbitTick),bypass=reinterpret_cast<void*>(image+BypassTick);
    if(MH_CreateHook(orbit,reinterpret_cast<void*>(&OnOrbitTick),reinterpret_cast<void**>(&orbitTick))!=MH_OK)return false;
    if(MH_CreateHook(bypass,reinterpret_cast<void*>(&OnBypassTick),reinterpret_cast<void**>(&bypassTick))!=MH_OK){
        MH_RemoveHook(orbit);
        return false;
    }
    if(MH_EnableHook(orbit)!=MH_OK||MH_EnableHook(bypass)!=MH_OK){
        MH_DisableHook(orbit);MH_DisableHook(bypass);
        MH_RemoveHook(orbit);MH_RemoveHook(bypass);
        return false;
    }
    observersInstalled=true;
    return true;
#else
    return false;
#endif
}

void RemoveReadback() noexcept {
#ifdef M56_PRODUCTION
    if(!observersInstalled)return;
    MH_DisableHook(reinterpret_cast<void*>(observerImage+OrbitTick));
    MH_DisableHook(reinterpret_cast<void*>(observerImage+BypassTick));
    observersInstalled=false;
#endif
}

Json RouteEndpoint(Ptr image,Id country,Id system,Id bypassId){
    if(bypassId==InvalidId)return nullptr;
    const auto endpoint=KnownBypass(image,country,bypassId);
    if(!endpoint.object||endpoint.system!=system)return nullptr;
    const auto key=engine::DefinitionKey(Pointer(endpoint.object+bypass::type));
    if(key.empty()||key.size()>256)return nullptr;
    Json result={{"bypass_id",bypassId},{"type_key",key}};
    const auto name=engine::Localize(image,key);
    if(!name.empty()&&name.size()<=512)result["display_name"]=name;
    return result;
}

Json Bypasses(Ptr image,Id country,Id systemId){
    const auto system=Resolve(image,sdk::db::CGalacticObject,sdk::rt::CGalacticObject_id,systemId);
    if(!ObjectIntel(image,country,system))return nullptr;
    const auto refs=References(system+sdk::ent::CGalacticObject::bypasses);
    if(!refs)return nullptr;
    Json rows=Json::array();
    for(Id id:*refs){
        const auto object=BypassObject(image,id);
        if(!object||BypassSystem(image,object)!=systemId)continue;
        const auto active=Active(object),usable=Usable(image,country,id);
        const auto key=engine::DefinitionKey(Pointer(object+bypass::type));
        Json row={{"bypass_id",id},{"system_id",systemId},{"type_key",key.empty()?Json(nullptr):Json(key)},
            {"active",active?Json(*active):Json(nullptr)},{"usable_by_country",usable?Json(*usable):Json(nullptr)}};
        auto name=engine::Localize(image,key);
        if(!name.empty())row["display_name"]=std::move(name);
        const auto links=Links(object);
        if(links){
            auto destinations=Json::array();
            for(Id ref:*links){
                if(ref==id)continue;
                const auto endpoint=KnownBypass(image,country,ref);
                if(!endpoint.object||endpoint.system==systemId)continue;
                destinations.push_back({{"target_system_id",endpoint.system},{"destination_bypass_id",ref}});
            }
            row["destinations"]=std::move(destinations);
        }else row["destinations"]=nullptr;
        rows.push_back(std::move(row));
    }
    return rows;
}

bool Capture(Ptr image,Id country,const Json& canonical,Trace& state){
    return InspectArgs(image,country,canonical,state)&&Canonical(state)==canonical;
}

bool Prepare(Ptr image,Id country,const Json& args,Ptr& command,Json& canonical,Json& result){
    Trace state;
    if(command||!InspectArgs(image,country,args,state))return false;
    const auto* layout=Find(state.action);
    Draft draft{image,*layout};
    if(!draft.Open(state))return false;
    const auto check=draft.Validate();
    result["native_valid"]=check<0?Json(nullptr):Json(check==1);
    if(check!=1){
        if(check==0&&engine::semantic_detail::Profile(image)){
            choice_message::Buffer reason(image);
            if(draft.Validate(&reason.data)==0){
                auto why=reason.text();
                if(!why.empty())result["native_explanation"]=std::move(why);
            }
        }
        return false;
    }
    canonical=Canonical(state);
    command=std::exchange(draft.object,0);
    return true;
}

bool Decode(Ptr image,Id country,Ptr command,Json& canonical){
    const auto table=Pointer(command);
    const auto at=std::ranges::find(layouts,table-image,&Layout::table);
    if(at==layouts.end()||!Ready(image,*at))return false;
    Id fleet{};
    if(!Read(command+0x20,fleet)||fleet==InvalidId)return false;
    Json args={{"action",at->action},{"fleet_id",fleet},{"commit",true}};
    Id subject{},queue{};
    if(at->action=="orbit_planet"){
        std::uint8_t kind{},usesLocalObject{},queueByte{},front{};
        if(!Read(command+orbit::orbitable,subject)||!Read(command+orbit::orbitable+4,kind)||kind!=PlanetOrbitKind||
            !Read(command+orbit::orbitable+8,usesLocalObject)||usesLocalObject||
            !Read(command+orbit::queue,queueByte)||!Read(command+orbit::queue_to_front,front)||front)return false;
        if(queueByte>1)return false;
        queue=queueByte?1u:2u;
        args["planet_id"]=subject;
    }else if(at->action=="use_bypass"){
        Id destination{};
        if(!Read(command+use::bypass,subject)||!Read(command+use::destination,destination)||!Read(command+use::queue,queue))return false;
        const auto target=KnownBypass(image,country,destination);
        if(!target.object)return false;
        args.update({{"bypass_id",subject},{"destination_bypass_id",destination},{"target_system_id",target.system}});
    }else{
        if(!Read(command+explore::bypass,subject)||!Read(command+explore::queue,queue))return false;
        args["bypass_id"]=subject;
    }
    if(subject==InvalidId||queue>2)return false;
    if(queue==1)args["append_queue"]=true;
    if(queue==2)args["replace_current"]=true;
    Trace state;
    if(!Capture(image,country,args,state))return false;
    canonical=std::move(args);
    return true;
}

bool Accept(Ptr image,Trace& state,Json& effect){
    const auto* layout=Find(state.action);
    const auto fleet=Resolve(image,sdk::db::CFleet,sdk::rt::CFleet_id,state.fleet);
    if(!layout||!fleet||fleet!=state.fleetObject||Pointer(image+sdk::glob::g_CurrentGameState)!=state.world||
        !authority::OwnFleet(image,state.country,state.fleet))return false;
    const auto queue=Queue(image,fleet);
    if(!queue||state.order!=InvalidId||state.precedingOrders.size()!=state.precedingTokens.size())return false;
    std::vector<Id> accepted;
    std::size_t kept{};
    Id primary=InvalidId;
    for(const auto& row:*queue){
        if(std::ranges::find(state.precedingOrders,row.id)!=state.precedingOrders.end()){
            if(state.mode==2||kept>=state.precedingOrders.size()||state.precedingOrders[kept]!=row.id||
               state.precedingTokens[kept]!=row.token)return false;
            ++kept;continue;
        }
        if(state.mode==1&&kept!=state.precedingOrders.size())return false;
        if(Matches(image,*layout,row.object,state)){
            if(primary!=InvalidId)return false;
            primary=row.id;
        }else{
            space::OrderSnapshot transit;
            if(layout->action!="orbit_planet"||!space::ReadOrderForReceipt(image,row.object,row.active,transit)||
               !transit.jump||transit.target_system_id!=state.system)return false;
        }
        accepted.push_back(row.id);
    }
    if(primary==InvalidId||(state.mode!=2&&kept!=state.precedingOrders.size()))return false;
    state.order=primary;
    state.acceptedOrders=std::move(accepted);
#ifdef M56_PRODUCTION
    WatchOrder(*layout,state);
#endif
    auto current=Observe(image,state);
    if(!current.is_object())return false;
    effect.update(std::move(current));
    effect["native_confirmed"]=true;
    return true;
}

Json Observe(Ptr image,const Trace& state){
    const auto* layout=Find(state.action);
    if(!layout||!state.world||Pointer(image+sdk::glob::g_CurrentGameState)!=state.world||!Country(image,state.country))return nullptr;
    const auto fleet=Resolve(image,sdk::db::CFleet,sdk::rt::CFleet_id,state.fleet);
    const bool owned=fleet&&fleet==state.fleetObject&&authority::OwnFleet(image,state.country,state.fleet);
    const auto queue=owned?Queue(image,fleet):std::nullopt;
    bool queued=false,running=false;
    if(queue&&state.order!=InvalidId)for(const auto& row:*queue)if(row.id==state.order&&Matches(image,*layout,row.object,state)){
        queued=true;running=row.active;
    }
    const auto position=owned?space::ReadFleetPosition(image,fleet):space::SpatialReadback{};
    bool objective=false;
    Json result={{"action",state.action},{"country_id",state.country},{"fleet_id",state.fleet},
        {"append_queue",state.mode==1},{"replace_current",state.mode==2},{"queue_mode",state.mode},
        {"preceding_order_ids",state.precedingOrders},{"native_order_ids",state.acceptedOrders},
        {"queue_prefix_preserved",state.mode==1&&state.order!=InvalidId},
        {"native_order_id",state.order==InvalidId?Json(nullptr):Json(state.order)},
        {"native_order_present",queue?Json(queued):Json(nullptr)},
        {"native_order_active",queue?Json(running):Json(nullptr)},
        {"system_id",position.system_id==InvalidId?Json(nullptr):Json(position.system_id)},
        {"in_ftl",position.readable?Json(position.in_ftl):Json(nullptr)}};
    if(state.action=="orbit_planet"){
        const auto orbit=owned?InOrbit(fleet,state.subject):std::nullopt;
        objective=orbit==true&&Resolve(image,sdk::db::CPlanet,sdk::rt::CPlanet_id,state.subject)==state.subjectObject;
        result.update({{"planet_id",state.subject},{"target_system_id",state.system},
                       {"in_requested_orbit",orbit?Json(objective):Json(nullptr)}});
    }else{
        const auto current=BypassObject(image,state.subject);
        result["bypass_id"]=state.subject;
        result["source_system_id"]=state.sourceSystem;
        if(state.action=="use_bypass"){
            objective=position.readable&&!position.in_ftl&&position.system_id==state.system&&
                BypassObject(image,state.destination)==state.destinationObject;
            result.update({{"destination_bypass_id",state.destination},{"target_system_id",state.system}});
        }else if(current==state.subjectObject){
            const auto unlocked=Usable(image,state.country,state.subject);
            const auto active=Active(current);
            objective=(state.sourceUsable==false&&unlocked==true)||(state.sourceActive==false&&active==true);
            result.update({{"bypass_usable",unlocked?Json(*unlocked):Json(nullptr)},
                {"bypass_active",active?Json(*active):Json(nullptr)}});
        }
    }
    const auto proof=Witnessed(*layout,state);
    const bool explore=state.action=="explore_bypass";
    const bool completed=proof.arrived&&(!explore||proof.explored);
    if(state.action!="orbit_planet"){
        result["arrival_confirmed"]=proof.arrived;
        if(explore)result["exploration_confirmed"]=proof.explored;
        if(proof.arrivedVia!=InvalidId&&(proof.arrived||
           KnownBypass(image,state.country,proof.arrivedVia).system==proof.targetSystem))
            result.update({{"observed_destination_bypass_id",proof.arrivedVia},{"observed_destination_system_id",proof.targetSystem}});
    }
    if(proof.world)result["navigation_witness_hours"]=proof.hours;
    if(completed){
        // A following order may already have moved the fleet before the
        // partner samples the frame. Retain the immutable arrival witness.
        result["system_id"]=proof.targetSystem;
        result["in_ftl"]=false;
        result["native_order_present"]=nullptr;
        result["native_order_active"]=nullptr;
        if(state.action=="orbit_planet")result["in_requested_orbit"]=true;
        result["completion_basis"]=state.action=="orbit_planet"?"native_orbit_entered":
            explore?"native_bypass_unlocked_and_exit_reached":"native_bypass_exit_reached";
        result.erase("bypass_usable");result.erase("bypass_active");
    }
    result["objective_observed"]=objective||completed;
    result["completion_confirmed"]=completed;
    state.absentSamples=!queued&&(queue||!owned)?state.absentSamples+1:0;
    result["navigation_state"]=completed?"completed":queued?"executing":state.absentSamples<2?"outcome_unknown":
        objective||proof.explored||proof.arrived?"effect_observed":"interrupted";
    return result;
}

Json Watch::Start(Ptr image,Id country,std::uint64_t scope,const std::string& operation,const Json& args,
    const std::function<bool()>& live){
    Json result={{"status","unavailable_action"},{"submitted",false}};
    if(!scope||!live())return result;
    Json canonical;
    const auto* layout=Find(args.value("action",""));
    if(!layout)return result;
    Draft command{image,*layout};
    if(!Prepare(image,country,args,command.object,canonical,result))return result;
    Trace trace;
    if(!Capture(image,country,canonical,trace)||!live())return result;
    auto& entry=entries.emplace_back(Entry{scope,operation,std::move(trace)});
    result.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true}});
    result.update(canonical);
    if(command.Execute())result["submitted"]=true;
    if(Accept(image,entry.trace,result))result["status"]="ok";
    entry.last=Observe(image,entry.trace);
    return result;
}

void Watch::Sample(Ptr image,Id country,std::uint64_t scope,std::string_view date,Json& events){
    for(auto i=entries.begin();i!=entries.end();){
        if(i->scope!=scope||i->trace.country!=country){++i;continue;}
        auto row=Observe(image,i->trace);
        if(!row.is_object()){++i;continue;}
        const auto state=row.value("navigation_state","");
        const bool ending=state=="completed"||state=="effect_observed"||state=="interrupted";
        i->gone=ending?i->gone+1:0;
        const bool ended=state=="completed"||i->gone>=2;
        if((!ending&&row!=i->last)||ended){
            i->last=row;
            row.update({{"event",ended?"navigation_order_ended":"navigation_progress"},{"game_date",date},
                {"operation_id",i->operation},{"country_id",country},{"urgent",ended}});
            if(ended&&i->trace.order==InvalidId)row["navigation_state"]="outcome_unknown";
            events.push_back(std::move(row));
        }
        if(ended)i=entries.erase(i);
        else ++i;
    }
}
}
