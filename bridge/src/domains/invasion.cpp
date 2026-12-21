#include "core/p0_effects.hpp"
#include "domains/invasion.hpp"
#include "domains/armies.hpp"
#include "domains/choice_message.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/space.hpp"
#include "domains/fleet_native.hpp"
#include "domains/wars.hpp"
#include "core/authority.hpp"
#include "core/army_receipts.hpp"
#ifdef M56_PRODUCTION
#include "core/native_on_action.hpp"
#include "core/native_event_scope.hpp"
#endif
#include <algorithm>
#include <map>
#include <mutex>

namespace ai_player::invasion {
namespace {
using Json=nlohmann::json;
using Id=std::uint32_t;
using Address=std::uintptr_t;
using engine::InvalidId;
using engine::Read;
using engine::Resolve;
using engine::Pointer;
using namespace sdk::ent;
namespace cmd=sdk::cmd::fleet_land_armies_command;
bool Ready(Address b,Address state,bool paired=false) {
    const auto idler=Pointer(b+sdk::glob::g_CurrentInGameIdler);
    Address progress{};
    std::uint8_t mp{};
    return state && Pointer(b+sdk::glob::g_CurrentGameState)==state && idler &&
        Read(b+sdk::glob::s_pLoadGameProgress,progress) && !progress &&
        Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp) && mp==std::uint8_t(paired) && fleet_native::FrameReady(b);
}

// B54250 reads only the two full references and passes a temporary land
// order to E0B110. Preview never calls the execution slot.
struct Preview { Address table; Address unused[3]; Id fleet,colony; Address flags; };
static_assert(sizeof(Preview)==cmd::kSize && offsetof(Preview,fleet)==cmd::fleet &&
    offsetof(Preview,colony)==cmd::colony);
bool Profile(Address b) {
    std::int32_t delta{};
    std::uint8_t call{};
    return b && Pointer(b+cmd::kVtableRva+64)==b+0xB54250 &&
        Pointer(b+0xB54250)==0x83485708245c8948ULL &&
        Read(b+0xB542F3,call) && call==0xE8 && Read(b+0xB542F4,delta) && delta==0xE0B110-0xB542F8;
}
bool Check(Address b,Id f,Id c,bool& valid,void* message=nullptr) noexcept {
    if (!Profile(b)) return false;
    Preview p{b+cmd::kVtableRva,{},f,c,0};
    __try {
        valid=reinterpret_cast<bool(*)(const Preview*,void*)>(b+0xB54250)(&p,message);
        return p.table==b+cmd::kVtableRva && p.fleet==f && p.colony==c && !p.flags;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool Transport(Address b,Id self,Id fleet) {
    if (!authority::OwnFleet(b,self,fleet)) return false;
    const auto f=space::ReadFleet(b,self,fleet);
    Id army{},owner{},ship{},parent{};
    if (!f.readable || !f.owned || !f.controlled || !f.ship || f.fleet_id!=fleet ||
        !Read(f.ship+CShip::fleet,parent) || parent!=fleet || !Read(f.ship+CShip::army,army)) return false;
    const auto a=Resolve(b,sdk::db::CArmy,sdk::rt::CArmy_id,army);
    return a && Read(a+CArmy::owner,owner) && owner==self &&
        Read(a+CArmy::ship,ship) && ship==f.ship_id &&
        Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,ship)==f.ship;
}
struct Target { Id planet,system,colony,owner,controller=InvalidId; };
Address Colony(Address b,const Target& t) {
    const auto p=Resolve(b,sdk::db::CPlanet,sdk::rt::CPlanet_id,t.planet);
    const auto c=Resolve(b,sdk::db::CColony,sdk::rt::CColony_id,t.colony);
    Id link{},carrier{},owner{},region{};
    std::uint8_t kind{};
    return p && c && Read(p+CPlanet::coordinate+CCelestialCoordinate::origin,region) &&
        region==t.system && Read(p+CPlanet::owner,owner) && owner==t.owner && owner!=InvalidId &&
        Read(p+CPlanet::controller,owner) && owner==t.controller && owner!=InvalidId &&
        Read(p+CPlanet::colony,link) && link==t.colony &&
        Read(c+CColony::carrier,carrier) && carrier==t.planet &&
        Read(c+CColony::carrier+4,kind) && !kind ? c : 0;
}
// Only an owned colony authorizes a garrison roster. Known system, survey
// and communications alone do not authorize foreign army or combat details.
Json OwnGarrison(Address b,Id self,Id colony,Address c) {
    wars::detail::Array roster;
    if (!roster.read(c+CColony::army,4096)) return nullptr;
    std::set<Id> seen;
    for (Id i=0;i<roster.count;++i) {
        Id id{},owner{},at{};
        if (!Read(roster.data+i*4,id) || !seen.insert(id).second) return nullptr;
        const auto a=Resolve(b,sdk::db::CArmy,sdk::rt::CArmy_id,id);
        if (!a || !Read(a+CArmy::owner,owner) || owner!=self ||
            !Read(a+CArmy::colony,at) || at!=colony) return nullptr;
    }
    return roster.unchanged(c+CColony::army)?Json(roster.count):Json(nullptr);
}

constexpr Address OrderTable=0x25C6C00,Dtor=0x1CAF90,Valid=0xB54250,Execute=0xB53FD0;
constexpr Id LandToken=0x33A6; // command token is 33A7
struct Signature {Address rva,bytes;};
constexpr Signature sites[]={
    {cmd::kFactoryRva,0x000030B928EC8348ULL},{Dtor,0x8D4820EC83485340ULL},
    {Execute,0x6C894810245C8948ULL},{0xB54024,0x8B48217500287D80ULL},
    {0xB54080,0xC7000033A61840C7ULL},{0xB5409C,0x00C6ED5CE8285389ULL},
    {0xB540B7,0x5C8B4800235064E8ULL},{0xE0B110,0x8348571024748948ULL}
};
using Guard=std::function<bool()>;
using Byte=std::uint8_t;
template<typename T> bool Is(Address a,T v) {T x{};return Read(a,x) && x==v;}
struct Api {
    Address (*make)();
    Address (*destroy)(Address,unsigned);
    bool (*validate)(Address,void*);
    void (*execute)(Address);
};
struct Request {
    const Api& api;
    Address obj{};
    ~Request() noexcept {
        __try { if (obj) api.destroy(obj,1); }
        __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    bool Matches(Address b,Id fleet,Id colony,bool replace) const {
        return obj && Is(obj,b+cmd::kVtableRva) && Is(obj+8,InvalidId) && Is(obj+cmd::fleet,fleet) &&
            Is(obj+cmd::colony,colony) && Is(obj+cmd::queue,Byte(!replace)) && Is(obj+cmd::queue_to_front,Byte{});
    }
    bool Prepare(Address b,Id fleet,Id colony,bool replace,bool& valid) noexcept {
        __try {
            obj=api.make();
            if (!obj || !Is(obj,b+cmd::kVtableRva) || !Is(obj+8,InvalidId) ||
                !Is(obj+cmd::fleet,InvalidId) || !Is(obj+cmd::colony,InvalidId) ||
                !Is(obj+cmd::queue,std::uint16_t{})) return false;
            *reinterpret_cast<Id*>(obj+cmd::fleet)=fleet;
            *reinterpret_cast<Id*>(obj+cmd::colony)=colony;
            // B54024: queue=true skips both native cancellation calls.
            *reinterpret_cast<Byte*>(obj+cmd::queue)=Byte(!replace);
            valid=api.validate(obj,nullptr);
            return Matches(b,fleet,colony,replace);
        } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
    bool Run() const noexcept {
        __try {api.execute(obj);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
};
Json Deny(const char* why,const char* status="unavailable_action") {
    return {{"status",status},{"reason",why},{"submitted",false},{"mp_supported",false}};
}
using Ids=std::set<Id>;
bool Known(Address b,Id self,Id id) {
    return id!=InvalidId&&(id==self||diplomacy::Known(b,self,id));
}
bool NativeHostile(Address b,Address actor,Address opponent,bool& hostile) noexcept {
    // CArmy::CanLand, 8F3471, asks whether the army owner is hostile
    // to the current controller. A formal war is neither required nor sufficient.
    if(!actor||!opponent||Pointer(b+0x7d4080)!=0x57565518245c8948ULL||
       Pointer(b+0x8f3471)!=0x75c084ffee0c0ae8ULL)return false;
    __try {
        hostile=reinterpret_cast<bool(*)(Address,Address,void*)>(b+0x7d4080)(actor,opponent,nullptr);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool Opposition(Address b,Id self,Id controller,bool& invade) {
    if(!Known(b,self,controller))return false;
    invade=false;
    if(controller==self)return true;
    const auto actor=diplomacy::relations::Country(b,self);
    const auto other=diplomacy::relations::Country(b,controller);
    return authority::Actor(b,self,actor)&&NativeHostile(b,actor,other,invade);
}
bool Destination(Address b,Id self,Target& target,bool& invade) {
    const auto p=Resolve(b,sdk::db::CPlanet,sdk::rt::CPlanet_id,target.planet);
    target.system=space::VisibleBodySystem(b,self,target.planet);
    return p&&target.system!=InvalidId&&Read(p+CPlanet::owner,target.owner)&&Known(b,self,target.owner)&&
        Read(p+CPlanet::controller,target.controller)&&Read(p+CPlanet::colony,target.colony)&&
        Colony(b,target)&&Opposition(b,self,target.controller,invade);
}
bool Queue(Address b,Id self,Id fleet,const space::FleetSnapshot& snap,bool append,bool replace) {
    const auto empty=Pointer(b+0x3358200);
    if((append&&replace)||!empty||!snap.fleet||!snap.readable||!snap.owned||!snap.controlled||
       snap.fleet_id!=fleet||snap.country_id!=self||!snap.orders_readable||snap.order_count!=snap.orders.size()||
       snap.order_count>100||(!replace&&snap.order_count>=100)||!authority::OwnFleet(b,self,fleet))return false;
    const bool active=!snap.orders.empty()&&snap.orders.front().active;
    const auto head=Pointer(snap.fleet+0x2c8);
    if(!head||(head!=empty)!=active||!Is(snap.fleet+0x2e4,Id(snap.order_count-active)))return false;
    if(!append&&!replace&&(!snap.idle||snap.in_ftl||snap.evading))return false;
    Ids seen;
    for(const auto& order:snap.orders)
        if(order.id==InvalidId||!seen.insert(order.id).second)return false;
    return true;
}
void Explain(Address b,Id f,Id c,Json& row) {
    if(!engine::semantic_detail::Profile(b))return;
    choice_message::Buffer details(b);
    bool valid{};
    if(Check(b,f,c,valid,&details.data)&&!valid){
        auto why=details.text();
        if(!why.empty())row["native_explanation"]=std::move(why);
    }
}
}

bool Action(Address b,Id self,Id planet,bool& invade) {
    Target target{planet,InvalidId,InvalidId,InvalidId};
    return Destination(b,self,target,invade);
}

#include "ground_landing.inc"

namespace {
Json Try(const Api& api,Address b,Id self,Id army,Id fleet,Id planet,bool invade,const Guard& live,
    bool append,bool replace,Watch* watch,Address* detach=nullptr) {
    const auto state=Pointer(b+sdk::glob::g_CurrentGameState),idler=Pointer(b+sdk::glob::g_CurrentInGameIdler);
    const auto actor=diplomacy::relations::Country(b,self);
    Id time{};
    if(!live||!live()||!Ready(b,state,detach!=nullptr)||!authority::Actor(b,self,actor)||
       !Read(state+sdk::rt::CGameState_date_hours,time))return Deny("landing_context_unavailable");
    const auto manifest=armies::TransportManifest(b,self,fleet);
    if(!manifest||!manifest->contains(army))return Deny("transport_manifest_unverified","invalid_target");
    auto ticket=Capture(b,self,fleet,planet,invade,append,replace,*manifest);
    if(!ticket)return Deny("visible_colony_and_explicit_busy_transport_queue_mode_required","invalid_target");
    const auto& target=ticket->target;
    const auto safe=[&](){
        return live()&&Ready(b,state,detach!=nullptr)&&Is(b+sdk::glob::g_CurrentInGameIdler,idler)&&
            Is(state+sdk::rt::CGameState_date_hours,time)&&authority::Actor(b,self,actor)&&Colony(b,target);
    };
    Request cmd{api};
    bool valid{};
    if(!cmd.Prepare(b,fleet,target.colony,replace,valid))return Deny("landing_validation_unavailable");
    if(!valid){
        auto denied=Deny("native_land_rejected","invalid_target");
        Explain(b,fleet,target.colony,denied);
        return denied;
    }
    Json receipt={{"country_id",self},{"army_id",army},{"planet_id",planet},{"fleet_id",fleet},
        {"action",invade?"invade":"land"},{"colony_id",target.colony},{"owner_country_id",target.owner},
        {"controller_country_id",target.controller},{"target_system_id",target.system},{"army_count",manifest->size()},
        {"army_ids",*manifest},{"scope","entire_transport_fleet"},{"mp_supported",false},{"submitted",nullptr},
        {"readback_confirmed",false},{"do_not_retry",true},{"status","outcome_unknown"},{"native_accepted",nullptr}};
    if(!safe()||!cmd.Matches(b,fleet,target.colony,replace)||!landing_native::Stable(*ticket)||
       armies::TransportManifest(b,self,fleet)!=manifest||!safe())return Deny("landing_scope_changed");
    if(detach&&!*detach){*detach=cmd.obj;cmd.obj=0;return {{"prepared",true}};}
    if(detach||!cmd.Run()||!safe())return receipt;
    receipt["submitted"]=true;
    if(!Accept(b,ticket,receipt)||!safe())return receipt;
    if(watch)*watch=std::move(ticket);
    receipt.update({{"status","ok"},{"native_accepted",true},{"lifecycle_phase","native_accepted"}});
    return receipt;
}
}

bool SubmissionProfile(Address b) noexcept {
    if (!Profile(b) || Pointer(b+cmd::kVtableRva)!=b+Dtor || Pointer(b+cmd::kVtableRva+72)!=b+Execute ||
        Pointer(b+OrderTable+16)!=b+0xE0A9D0 || Pointer(b+OrderTable+160)!=b+0xE0B110) return false;
    for (auto& s:sites) if (!m56::effects::entry(b,s.rva,s.bytes)) return false;
    return true;
}
Json Submit(Address b,Id self,Id army,Id fleet,Id planet,bool invade,const Guard& live,
    bool append,bool replace,Watch* watch) {
    if (!SubmissionProfile(b)) return Deny("landing_profile_unverified");
    return Try({reinterpret_cast<decltype(Api::make)>(b+cmd::kFactoryRva),
        reinterpret_cast<decltype(Api::destroy)>(b+Dtor),
        reinterpret_cast<decltype(Api::validate)>(b+Valid),
        reinterpret_cast<decltype(Api::execute)>(b+Execute)},b,self,army,fleet,planet,invade,live,append,replace,watch);
}

Json Options(Address b,Id self,const Json& params) {
    const auto actor=diplomacy::relations::Country(b,self);
    const auto state=Pointer(b+sdk::glob::g_CurrentGameState);
    Byte mp{};
    if(!Read(Pointer(b+sdk::glob::g_CurrentInGameIdler)+sdk::rt::CGameIdler_is_multiplayer,mp)||mp>1)return nullptr;
    if(!authority::Actor(b,self,actor)||!Ready(b,state,mp==1)||!params.is_object())return nullptr;
    for(const auto& [key,val]:params.items()){
        if((key=="detail"||key=="append_queue"||key=="replace_current")&&val.is_boolean())continue;
        if(key!="fleet_id"&&key!="planet_id"&&key!="offset"&&key!="limit")return nullptr;
        if(!val.is_number_integer()||val.get<std::uint64_t>()>=InvalidId)return nullptr;
    }
    const Id only=params.value("planet_id",InvalidId),fleet=params.value("fleet_id",InvalidId);
    const Id offset=params.value("offset",0u),limit=params.value("limit",8u);
    const bool append=params.value("append_queue",false),replace=params.value("replace_current",false);
    if(offset>0x100000||!limit||limit>32||(append&&replace))return nullptr;
    const bool detail=params.value("detail",only!=InvalidId);
    const auto table=engine::OpenReferenceTable(b,sdk::db::CGalacticObject);
    if(!table.slots||table.capacity>65536)return nullptr;
    const auto specific=only==InvalidId?InvalidId:space::VisibleBodySystem(b,self,only);
    std::map<Id,Target> visible;
    for(Id i=0;i<table.capacity;++i){
        if(only!=InvalidId&&(specific==InvalidId||(specific&sdk::rt::TPdxRef_index_mask)!=i))continue;
        const auto system=table.At(i);
        Id sid{};
        if(!system||!Read(system+sdk::rt::CGalacticObject_id,sid)||sid==InvalidId||
           (sid&sdk::rt::TPdxRef_index_mask)!=i||(only!=InvalidId&&sid!=specific))continue;
        const auto planets=space::SpecialBodies(b,self,sid,only);
        if(!planets)continue;
        for(const auto pid:*planets){
            const auto p=Resolve(b,sdk::db::CPlanet,sdk::rt::CPlanet_id,pid);
            Target t{pid,sid,InvalidId,InvalidId};
            if(!p||!Read(p+CPlanet::colony,t.colony)||t.colony==InvalidId||
               !Read(p+CPlanet::owner,t.owner)||!Known(b,self,t.owner)||
               !Read(p+CPlanet::controller,t.controller)||!Known(b,self,t.controller))continue;
            if(Colony(b,t))visible.emplace(pid,t);
        }
    }
    const bool verified=fleet!=InvalidId&&Transport(b,self,fleet);
    const auto snap=verified?space::ReadFleet(b,self,fleet):space::FleetSnapshot{};
    const auto manifest=verified?armies::TransportManifest(b,self,fleet):std::optional<Ids>{};
    const bool all=manifest&&!manifest->empty()&&manifest->size()<=m56::army_receipts::Limit;
    const bool queue=all&&Queue(b,self,fleet,snap,append,replace);
    const bool supported=SubmissionProfile(b);
    Json rows=Json::array();
    Id index{};
    for(const auto& [pid,t]:visible){
        if(index++<offset)continue;
        if(rows.size()>=limit)break;
        const auto c=Colony(b,t);
        bool invade{};
        if(!c||!authority::Actor(b,self,actor)||!Ready(b,state,mp==1))return nullptr;
        const bool classified=Opposition(b,self,t.controller,invade);
        const auto p=Resolve(b,sdk::db::CPlanet,sdk::rt::CPlanet_id,pid);
        bool valid{};
        const bool checked=verified&&Check(b,fleet,t.colony,valid);
        if(checked&&(!Ready(b,state,mp==1)||!authority::OwnFleet(b,self,fleet)||Colony(b,t)!=c))return nullptr;
        const bool eligible=supported&&valid&&queue&&classified;
        const char* action=invade?"invade":"land";
        Json row{{"planet_id",pid},{"system_id",t.system},{"owner_country_id",t.owner},
            {"controller_country_id",t.controller},{"controlled_by_owner",t.owner==t.controller},
            {"relation",!classified?"unverified":t.controller==self?"our_control":invade?"hostile_control":"non_hostile_control"},
            {"name",Pointer(b+sdk::fn::CPersistentName_BuildString)?engine::PersistentName(b,p+CPlanet::name):""},
            {"name_key",engine::String(p+CPlanet::name+CPersistentName::key)},
            {"colony_id",t.colony},{"native_land_armies_valid",checked?Json(valid):Json(nullptr)},
            {"native_valid",checked?Json(valid):Json(nullptr)},{"submission_supported",supported},
            {"action",classified?Json(action):Json(nullptr)},{"transport_army_id",all?Json(*manifest->begin()):Json(nullptr)},
            {"can_land",checked?Json(eligible&&!invade):Json(nullptr)},{"can_invade",checked?Json(eligible&&invade):Json(nullptr)},
            {"reason",fleet==InvalidId?"fleet_query_required":!all?"transport_manifest_unverified":
                !classified?"controller_relation_unverified":!checked?"land_validation_unavailable":!valid?"native_land_rejected":
                !supported?"submission_unverified":!queue?(snap.order_count>=100?"queue_limit_or_replace_required":
                "transport_queue_mode_required"):"recheck_at_submission"},
            {"defense_strength",nullptr},{"own_garrison_count",t.owner==self?OwnGarrison(b,self,t.colony,c):Json(nullptr)}};
        if(all&&classified){
            row["arguments"]={{"action",action},{"army_id",*manifest->begin()},{"planet_id",pid},{"fleet_id",fleet},{"commit",true}};
            if(append||replace)row["arguments"][append?"append_queue":"replace_current"]=true;
            row["system_travel_required"]=snap.spatial_readable?Json(t.system!=snap.system_id):Json(nullptr);
        }
        if(detail){
            if(checked&&!valid)Explain(b,fleet,t.colony,row);
            row["defense_reason"]=t.owner==self?"combat_strength_unverified":"foreign_garrison_intel_unverified";
            row["validation_scope"]="native_transport_order_and_complete_manifest";
            row["cost"]=nullptr;
        }
        rows.push_back(std::move(row));
    }
    const auto end=std::size_t(offset)+rows.size();
    Json reply={{"country_id",self},{"options",std::move(rows)},{"offset",offset},{"limit",limit},
        {"scope","visible_known_colonies_current_controller"},{"detail",detail},{"submission_supported",supported},
        {"append_queue",append},{"replace_current",replace},{"mp_supported",false},
        {"total_count",visible.size()},{"returned_count",end-offset},{"has_more",end<visible.size()},
        {"next_offset",end<visible.size()?Json(end):Json(nullptr)}};
    if(verified){
        reply.update({{"fleet_id",fleet},{"army_count",manifest?Json(manifest->size()):Json(nullptr)},
            {"queue_count",snap.orders_readable?Json(snap.order_count):Json(nullptr)},
            {"queue_mode_required",snap.orders_readable&&!snap.idle&&!append&&!replace},
            {"can_append",all&&Queue(b,self,fleet,snap,true,false)},{"can_replace",all&&Queue(b,self,fleet,snap,false,true)}});
    }
    return reply;
}

bool PreparePaired(Address b,Id c,Id army,Id fleet,Id planet,bool invade,Address& out,bool append,bool replace){
    if(out||!SubmissionProfile(b))return false;
    auto live=[&](){return authority::OwnFleet(b,c,fleet);};
    auto reply=Try({reinterpret_cast<decltype(Api::make)>(b+cmd::kFactoryRva),
        reinterpret_cast<decltype(Api::destroy)>(b+Dtor),reinterpret_cast<decltype(Api::validate)>(b+Valid),
        reinterpret_cast<decltype(Api::execute)>(b+Execute)},b,c,army,fleet,planet,invade,live,append,replace,nullptr,&out);
    return out&&reply.value("prepared",false);
}
}
