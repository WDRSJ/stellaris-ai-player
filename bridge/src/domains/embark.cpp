#include "core/p0_effects.hpp"
#include "domains/embark.hpp"
#include "domains/armies.hpp"
#include "domains/army_type.hpp"
#include "core/authority.hpp"
#include <algorithm>
#include <iterator>
#include <optional>
#include <set>
#include <vector>

namespace ai_player::embark {
namespace {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using Byte=std::uint8_t;
using Json=nlohmann::json;
using Guard=std::function<bool()>;
using engine::Read;
using engine::Resolve;
using engine::Pointer;
using engine::InvalidId;
using namespace sdk::ent;
namespace rt=sdk::rt;
namespace db=sdk::db;
namespace glob=sdk::glob;
namespace mv=sdk::cmd::move_army_to_orbit_command;

constexpr Ptr Ctor=0x1EE1AA0,Dtor=0x605D60,Valid=0x1EE2680,Execute=0x1EE1CF0,RefArray=0x24E8370;
static_assert(sdk::kExeTimestamp==0x6B12A621 && mv::kSize==0x40 && mv::army==0x20 &&
    mv::retreat==0x38 && rt::CArmy_id==0x10);
struct Signature {Ptr rva,bytes;};
constexpr Signature signatures[]={
    {Ctor,0x54894818245C8948ULL},{0x1EE1AEB,0x48006DFEE6058D48ULL},
    {0x1EE1AF9,0x4800606870058D48ULL},{0x1EE1B0B,0x8B48D38B38798840ULL},
    {0x1EE1B14,0x4CEF8BFE3ABCD7E8ULL},{0x28D7F0,0x8348571024748948ULL},
    {0x1EE1B40,0xBBC08548EE048B49ULL},{0x1EE1B4E,0x8B147E634810588BULL},
    {0x1EE1C1A,0xFFB81C8908468B48ULL},{0x1EE1CC1,0x4903EB7024448B48ULL},
    {Dtor,0x83485708245C8948ULL},{0x605D8A,0x43C74801BE704DE8ULL},
    {0x605DA1,0x40BA0D7401C7F640ULL},
    {Valid,0x74894808245C8948ULL},{Execute,0x4154415756535540ULL},
    {0x1EE26DD,0x74C084FEA10A3EE8ULL},{0x1EE1F67,0xE8CB8B483856B60FULL},
    {0x1EE1F6E,0x74C084FEA0EE9DE8ULL},{0x8F0E10,0x44884408245C8948ULL},
    {0x8F0E83,0x0000013D840FDB84ULL},{0x8F3120,0x8B4820EC83485340ULL},
    {0x8F31B0,0x8B4830EC83485340ULL},{0x8F1031,0xD88B48FFEEEFEAE8ULL},
    {0x8F10EC,0xE88B4CFFA1420FE8ULL},{0x8F11DB,0xF88B48FFA155D0E8ULL},
    {0x8F13A7,0x10468BFFFFF8C4E8ULL},{0x8F13B8,0x4900000B28858941ULL},
    {0x8F0C92,0xF633000001749189ULL},{0x8F0DA7,0xFFFF0000017083C7ULL}
};
template<class T> bool Is(Ptr at,T expected) noexcept {
    T v{};return Read(at,v) && v==expected;
}
struct Api {
    Ptr (*construct)(Ptr,const Ptr*,int);
    Ptr (*destroy)(Ptr,unsigned);
    bool (*validate)(Ptr,void*);
    void (*execute)(Ptr);
};
struct Command {
    const Api& api;
    Ptr obj{},item{},source{};
    bool paired{};
    alignas(16) Byte storage[mv::kSize]{};
    ~Command() noexcept { if (obj) Drop(); }
    void Drop() noexcept {
        // Release the engine-owned reference array, never the caller's storage.
        __try {api.destroy(obj,paired?1:0);}
        __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    bool Init(Ptr b,Ptr army,bool retreat=false) noexcept {
        __try {
            // 1EE1B40..4E copies each CArmy*'s full reference into a private
            // CPdxArray. Leave allocation to its native constructor, including
            // when the launcher has replaced the game's global operator new.
            const auto at=paired?reinterpret_cast<Ptr(*)(std::size_t)>(b+sdk::kRvaEngineAlloc)(mv::kSize):
                reinterpret_cast<Ptr>(storage);
            if(!at)return false;
            source=army;
            if (!army || api.construct(at,&source,1)!=at) return false;
            obj=at;
            item=Pointer(obj+0x28);
            if (source!=army || !item || !Is(obj,b+mv::kVtableRva) || !Is(obj+mv::army,b+RefArray) ||
                !Is(obj+mv::retreat,Byte{})) return false;
            if (retreat) *reinterpret_cast<Byte*>(obj+mv::retreat)=1;
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
    bool Matches(Ptr b,Id id,bool retreat=false) const noexcept {
        return obj && item && Is(obj,b+mv::kVtableRva) && Is(obj+mv::army,b+RefArray) &&
            Is(obj+0x28,item) && Is(obj+0x30,Id{1}) && Is(obj+0x34,Id{1}) &&
            Is(item,id) && Is(source+rt::CArmy_id,id) && Is(obj+mv::retreat,Byte(retreat)) && Is(obj+8,InvalidId);
    }
    bool Check(bool& allowed) const noexcept {
        __try {allowed=api.validate(obj,nullptr);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
    bool Run() const noexcept {
        __try {api.execute(obj);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
};
using Ids=std::vector<Id>;
std::optional<Ids> Members(Ptr at) {
    Ptr data{};Id count{};
    if (!Read(at+rt::CPdxArray_data,data) || !Read(at+rt::CPdxArray_count,count) || count>65536) return {};
    Ids ids(count);
    if ((count && !engine::Copy(ids.data(),data,sizeof(Id)*count)) ||
        !Is(at+rt::CPdxArray_data,data) || !Is(at+rt::CPdxArray_count,count)) return {};
    std::ranges::sort(ids);
    if ((!ids.empty() && ids.back()==InvalidId) || std::adjacent_find(ids.begin(),ids.end())!=ids.end()) return {};
    return ids;
}
struct Identity {
    Ptr state{},idler{},actor{},army{},planet{},colony{},type{};
    Id colony_id{},species{},date{};
    bool operator==(const Identity&) const=default;
};
struct Target {
    Ptr b;
    Id country,id,planet;
    bool paired{};
    std::optional<Identity> Current() const {
        Identity t{};
        t.state=Pointer(b+glob::g_CurrentGameState);
        t.idler=Pointer(b+glob::g_CurrentInGameIdler);
        if (!t.state || !t.idler || !Is(b+glob::s_pLoadGameProgress,Ptr{}) ||
            !Is(t.idler+rt::CGameIdler_is_multiplayer,Byte(paired)) || !Is(t.idler+rt::CInGameIdler_busy,Byte{}) ||
            !Read(t.state+rt::CGameState_date_hours,t.date)) return {};
        t.actor=Resolve(b,db::CCountry,rt::CCountry_id,country);
        t.army=Resolve(b,db::CArmy,rt::CArmy_id,id);
        t.planet=Resolve(b,db::CPlanet,rt::CPlanet_id,planet);
        if (!authority::Actor(b,country,t.actor) || !t.army || !t.planet ||
            !Is(t.planet+CPlanet::owner,country) || !Is(t.planet+CPlanet::controller,country) ||
            !Read(t.planet+CPlanet::colony,t.colony_id) || t.colony_id==InvalidId) return {};
        t.colony=Resolve(b,db::CColony,rt::CColony_id,t.colony_id);
        if (!t.colony || !Is(t.colony+CColony::carrier,planet) ||
            !Is(t.colony+CColony::carrier+4,Byte{}) || !Is(t.colony+CColony::ground_combat,InvalidId)) return {};
        const auto owned=Members(t.actor+CCountry::owned_planets);
        if (!owned || !std::ranges::binary_search(*owned,t.colony_id)) return {};
        t.type=Pointer(t.army+CArmy::type);
        std::int64_t health{};
        if (!t.type || !Read(t.army+CArmy::species,t.species) || !Is(t.army+CArmy::owner,country) ||
            !Is(t.army+CArmy::alive,Byte{1}) || !Read(t.army+CArmy::health,health) || health<=0 ||
            !Is(t.army+CArmy::ground_combat,InvalidId) || !Is(t.army+CArmy::disengaged,Byte{})) return {};
        return t;
    }
    Json One() const {
        const auto result=armies::List(b,country,{{"army_id",id},{"limit",1}});
        if (!result.value("readback_complete",false) || result.at("total_count")!=1 ||
            result.at("armies").size()!=1) return nullptr;
        const auto& item=result.at("armies").at(0);
        if (item.at("army_id")!=id || item.at("owner_country_id")!=country || !item.value("location_readable",false)) return nullptr;
        return item;
    }
    bool Ground(const Identity& t) const {
        // 8F31B0 excludes both type flags and checks for a transport
        // design. Do not substitute the old outliner defensive offset.
        if (!Is(t.army+CArmy::colony,t.colony_id) || !Is(t.army+CArmy::ship,InvalidId) ||
            !Is(t.army+CArmy::retreat_date,Id{}) || !Is(t.type+army_type::Occupation,Byte{}) ||
            !Is(t.type+army_type::Defense,Byte{})) return false;
        const auto row=One();
        return row.is_object() && row.at("state")=="ground" && row.at("planet_id")==planet &&
            row.at("colony_id")==t.colony_id;
    }
    bool Delivered(const Identity& t,const Ids& expected,Id& ship,Id& fleet) const {
        // 8F0C92/8F0DA7 keep the original army, set its ship and clear
        // its colony. 8F13B8 records the reverse link before fleet insertion.
        const auto remaining=Members(t.colony+CColony::army);
        if (!remaining || *remaining!=expected || !Is(t.army+CArmy::colony,InvalidId) ||
            !Read(t.army+CArmy::ship,ship) || ship==InvalidId) return false;
        const auto s=Resolve(b,db::CShip,rt::CShip_id,ship);
        if (!s || !Is(s+CShip::army,id) || !Read(s+CShip::fleet,fleet) || fleet==InvalidId) return false;
        const auto row=One();
        return row.is_object() && row.at("state")=="transport" && row.at("ship_id")==ship &&
            row.at("fleet_id")==fleet && row.at("colony_id").is_null() &&
            armies::InTransport(b,country,id,fleet);
    }
};
Json Deny(const char* why,const char* status="unavailable_action") {
    return {{"status",status},{"reason",why},{"submitted",false},{"readback_confirmed",false},{"mp_supported",false}};
}
Json Try(const Api& api,const Target& target,const Guard& live,Ptr* detach=nullptr) {
    Json uncertain={{"status","outcome_unknown"},{"reason","embark_readback_unconfirmed"},{"do_not_retry",true},
        {"army_id",target.id},{"planet_id",target.planet},{"submitted",nullptr},{"readback_confirmed",false},
        {"ship_id",nullptr},{"fleet_id",nullptr},{"mp_supported",false}};
    bool attempted=false;
    try {
        if (!live || !live()) return Deny("embark_scope_unavailable");
        const auto before=target.Current();
        if (!before || !target.Ground(*before)) return Deny("own_idle_ground_army_required","invalid_target");
        auto expected=Members(before->colony+CColony::army);
        if (!expected || std::erase(*expected,target.id)!=1) return Deny("garrison_unverified");
        Command cmd{api};cmd.paired=target.paired;
        if (!cmd.Init(target.b,before->army) || !cmd.Matches(target.b,target.id)) return Deny("embark_command_unavailable");
        bool allowed{};
        if (!cmd.Check(allowed)) return Deny("embark_validation_unavailable");
        if (!allowed) return Deny("native_embark_rejected","invalid_target");
        if (!live() || target.Current()!=before || !target.Ground(*before) ||
            !cmd.Matches(target.b,target.id) || !live()) return Deny("embark_scope_changed");
        if(target.paired){
            if(!detach||*detach)return Deny("invalid_paired_command");
            *detach=cmd.obj;cmd.obj=0;
            return {{"prepared",true}};
        }
        attempted=true;
        if (!cmd.Run() || !live() || target.Current()!=before) return uncertain;
        Id ship{},fleet{};
        if (!target.Delivered(*before,*expected,ship,fleet) || target.Current()!=before || !live()) return uncertain;
        return {{"status","ok"},{"action","embark"},{"country_id",target.country},{"army_id",target.id},
            {"planet_id",target.planet},{"colony_id",before->colony_id},{"ship_id",ship},{"fleet_id",fleet},
            {"submitted",true},{"readback_confirmed",true},{"mp_supported",false}};
    } catch (...) {
        if (attempted) return uncertain;
        return Deny("embark_evidence_unreadable");
    }
}
// 1EE1F57 revalidates the army, then 1EE1F67 passes the command's
// retreat byte to 8F0E10. That branch can destroy the army. A removed
// reference or a changed combat roster alone cannot prove a death.
constexpr Signature retreatSites[]={
    {0x1EE1F57,0x0FC084FEA111C4E8ULL},{0x8F3178,0xC985000001888B8BULL},
    {0x8F0F5B,0xC08B440134D0B0E8ULL},{0x8F0F81,0xA955E8427DC33B48ULL},
    {0x8F0FAD,0x0140B6894CF63345ULL},{0x8F0FBC,0xE9C032FFFFD81FE8ULL}
};
Json TryRetreat(const Api& api,const Target& t,Id combat,const Guard& live,Ptr* detach=nullptr) {
    const auto b=t.b;
    const auto state=Pointer(b+glob::g_CurrentGameState),idler=Pointer(b+glob::g_CurrentInGameIdler);
    const auto actor=Resolve(b,db::CCountry,rt::CCountry_id,t.country);
    const auto army=Resolve(b,db::CArmy,rt::CArmy_id,t.id);
    const auto battle=Resolve(b,db::CGroundCombat,rt::CGroundCombat_id,combat);
    Id date{};
    if (!live || !state || !idler || !army || !battle || !Read(state+rt::CGameState_date_hours,date))
        return Deny("retreat_context_unavailable");
    const auto safe=[&](){
        return live() && Is(b+glob::g_CurrentGameState,state) && Is(b+glob::g_CurrentInGameIdler,idler) &&
            Is(b+glob::s_pLoadGameProgress,Ptr{}) && Is(idler+rt::CGameIdler_is_multiplayer,Byte(t.paired)) &&
            Is(idler+rt::CInGameIdler_busy,Byte{}) && Is(state+rt::CGameState_date_hours,date) &&
            authority::Actor(b,t.country,actor) && Resolve(b,db::CArmy,rt::CArmy_id,t.id)==army &&
            Is(army+CArmy::owner,t.country);
    };
    const auto current=[&](){
        if (!safe() || Resolve(b,db::CGroundCombat,rt::CGroundCombat_id,combat)!=battle ||
            !Is(army+CArmy::alive,Byte{1}) || !Is(army+CArmy::ground_combat,combat)) return false;
        const auto row=t.One();
        return row.is_object() && row.at("state")=="ground_combat" && row.at("combat_side")=="attacker" &&
            row.at("ground_combat_id")==combat && row.at("planet_id")==t.planet && row.at("ship_id").is_null();
    };
    if (!current()) return Deny("own_attacking_army_required","invalid_target");
    Command cmd{api};cmd.paired=t.paired;
    bool valid{};
    if (!cmd.Init(b,army,true) || !cmd.Matches(b,t.id,true) || !cmd.Check(valid)) return Deny("retreat_validation_unavailable");
    if (!valid) return Deny("native_retreat_rejected","invalid_target");
    if (!current() || !cmd.Matches(b,t.id,true) || !safe()) return Deny("retreat_scope_changed");
    if(t.paired){
        if(!detach||*detach)return Deny("invalid_paired_command");
        *detach=cmd.obj;cmd.obj=0;
        return {{"prepared",true}};
    }
    Json receipt={{"status","outcome_unknown"},{"action","retreat"},{"army_id",t.id},{"country_id",t.country},
        {"planet_id",t.planet},{"ground_combat_id",combat},{"do_not_retry",true},{"submitted",nullptr},
        {"mp_supported",false},{"loss_confirmed",false},{"readback_confirmed",false}};
    try {
        if (!cmd.Run() || !safe()) return receipt;
        receipt["submitted"]=true;
        if (Is(army+CArmy::alive,Byte{}) && Is(army+CArmy::health,std::int64_t{})) {
            receipt.update({{"status","ok"},{"loss_confirmed",true},{"outcome","army_lost"},
                {"retreated",false},{"readback_confirmed",true}});
            return receipt;
        }
        const auto row=t.One();
        if (!row.is_object() || row.at("state")!="transport" || !row.at("ground_combat_id").is_null() ||
            !armies::InTransport(b,t.country,t.id,row.at("fleet_id").get<Id>()) || !safe()) return receipt;
        receipt.update({{"status","ok"},{"outcome","retreated_to_transport"},{"retreated",true},
            {"ship_id",row.at("ship_id")},{"fleet_id",row.at("fleet_id")},{"readback_confirmed",true}});
    } catch (...) {return receipt;}
    return receipt;
}
}
const char* ProfileFailure(Ptr b,bool retreat) noexcept {
    if (!b || b>UINTPTR_MAX-0x3500000) return "army_command_image_unverified";
    auto vt=b+mv::kVtableRva;
    if (!Is(vt,b+Dtor) || !Is(vt+8*8,b+Valid) || !Is(vt+9*8,b+Execute)) return "army_command_vtable_unverified";
    for (const auto& s:signatures) if (!m56::effects::entry(b,s.rva,s.bytes)) {
        if (s.rva==0x28D7F0 || (s.rva>=Ctor && s.rva<Execute)) return "army_command_constructor_unverified";
        if (s.rva>=Dtor && s.rva<Dtor+0x60) return "army_command_destructor_unverified";
        return "army_command_execution_unverified";
    }
    if (retreat) {
        for (const auto& s:retreatSites) if (!Is(b+s.rva,s.bytes)) return "retreat_profile_unverified";
        if (!Is(b+0x8EE839,Ptr{0x4000000002C187C6ULL})) return "retreat_loss_readback_unverified";
    }
    return nullptr;
}
bool Profile(Ptr b) noexcept { return !ProfileFailure(b); }
Json Submit(Ptr b,Id country,Id army,Id planet,const Guard& live) {
    if (const auto why=ProfileFailure(b)) return Deny(why);
    return Try({reinterpret_cast<decltype(Api::construct)>(b+Ctor),
        reinterpret_cast<decltype(Api::destroy)>(b+Dtor),
        reinterpret_cast<decltype(Api::validate)>(b+Valid),
        reinterpret_cast<decltype(Api::execute)>(b+Execute)},Target{b,country,army,planet},live);
}
bool RetreatProfile(Ptr b) noexcept { return !ProfileFailure(b,true); }
Json Retreat(Ptr b,Id country,Id army,Id planet,Id combat,const Guard& live) {
    if (const auto why=ProfileFailure(b,true)) return Deny(why);
    return TryRetreat({reinterpret_cast<decltype(Api::construct)>(b+Ctor),
        reinterpret_cast<decltype(Api::destroy)>(b+Dtor),
        reinterpret_cast<decltype(Api::validate)>(b+Valid),
        reinterpret_cast<decltype(Api::execute)>(b+Execute)},Target{b,country,army,planet},combat,live);
}

bool PreparePaired(Ptr b,Id c,Id army,Id planet,Id combat,Ptr& out){
    if(out||ProfileFailure(b,combat!=InvalidId))return false;
    Api api{reinterpret_cast<decltype(Api::construct)>(b+Ctor),reinterpret_cast<decltype(Api::destroy)>(b+Dtor),
        reinterpret_cast<decltype(Api::validate)>(b+Valid),reinterpret_cast<decltype(Api::execute)>(b+Execute)};
    const Target t{b,c,army,planet,true};
    auto live=[&](){return authority::Actor(b,c,Resolve(b,db::CCountry,rt::CCountry_id,c));};
    auto reply=combat==InvalidId?Try(api,t,live,&out):TryRetreat(api,t,combat,live,&out);
    return out&&reply.value("prepared",false);
}
} // namespace ai_player::embark

#ifdef M56_PRODUCTION
#include "embark_actions.inc"
#endif

