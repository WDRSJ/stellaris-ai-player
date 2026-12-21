#pragma once
#include "profile.hpp"
#include <nlohmann/json.hpp>
#include <atomic>
#include <array>
#include <mutex>
#include <string>

namespace m51::observer {
using namespace ai_player::engine;
using J=nlohmann::json;
enum class Lane : unsigned { background, peerBuild, peerMove, all };
struct Counters {
    std::atomic_uint64_t hits{},builds{},unsupported{},unreadable{},filtered{},raw{},verified{},categories{};
    std::atomic_uint32_t hooks{};
    std::atomic_bool peerPost{};
    // A rolling, per-process budget shared across all out-of-scope samples.
    // Each execution pair reserves both segments before the first sample.
    std::mutex lock;
    struct Pool {
        U used{};
        std::array<ULONGLONG,32> times{};
        bool room(ULONGLONG now,U n,U width,U limit)const{
            if(!n||n>width||used>limit-n)return false;
            for(U pos=used;pos<used+n;++pos)
                if(pos>=width&&(now<times[pos%width]||now-times[pos%width]<1000))return false;
            return true;
        }
        void advance(ULONGLONG now,U n,U width){
            while(n--){times[used%width]=now;++used;}
        }
    } total,lanes[3];
    std::atomic_uint32_t used{};
    // B is the paired human actor, solely a diagnostic filter. Under AI
    // load keep room for the origin, transfer and execution of a B command.
    bool reserve(ULONGLONG now,U n=1,Lane lane=Lane::all) {
        std::lock_guard guard(lock);
        if(!total.room(now,n,32,2048)){++filtered;return false;}
        if(lane!=Lane::all){
            auto& part=lanes[static_cast<unsigned>(lane)];
            const bool background=lane==Lane::background;
            const U width=background?16:8;
            if(!part.room(now,n,width,background?1536:256)){++filtered;return false;}
            part.advance(now,n,width);
        }
        total.advance(now,n,32);used=total.used;
        return true;
    }
    J values() const {
        return {{"observer_hits",hits.load()},{"build_hits",builds.load()},{"category_hits",categories.load()},
                {"category_hook_mask",hooks.load()},{"peer_post_hook",peerPost.load()},{"unsupported_types",unsupported.load()},
                {"read_failures",unreadable.load()},{"target_filtered",filtered.load()},
                {"raw_records",raw.load()},{"source_confirmed",verified.load()},{"budget_used",used.load()}};
    }
};
inline Counters metrics;

// S2-E061/E062. Common session fills machine at +8 before handing
// ownership of the command to transport. The client can assign +18 later.
// Check the transport slot, machine copy, exact caller and function entry
// separately. Failure cannot affect other passive observation paths.
constexpr Address peerPostRva=0x1CAB030;
inline bool peerPostProfile(Address image,Address preferred) noexcept {
    auto bytes=[&](U at,std::initializer_list<unsigned char> expected){
        unsigned char actual[32]{};
        return expected.size()<=sizeof actual&&Copy(actual,image+at,expected.size())
            &&std::memcmp(actual,expected.begin(),expected.size())==0;
    };
    return image&&Pointer(image+0x2775870+0x28)==preferred+peerPostRva&&
        bytes(peerPostRva,{0x48,0x8b,0xc4,0x48,0x89,0x50,0x10,0x48,0x89,0x48,0x08,0x53,0x56,0x57,0x41,0x54})&&
        bytes(0x1C1BE68,{0x8b,0x87,0x94,0,0,0,0xb9,0xff,0x7f,0,0,0x89,0x43,8,0x48,0x8b,0xd3})&&
        bytes(0x1C1BE86,{0x48,0x8b,0x4f,0x60,0x48,0x8b,1,0xff,0x50,0x28,0xb0,1})&&
        bytes(0x1CAB051,{0x4c,0x8b,0xe2,0x4c,0x8b,0xe9,0x80,0x7a,0x14,0})&&
        bytes(0x1CAB06E,{0x89,0x50,0x18});
}
// Vtable-only records are never promoted. The extended adapter additionally
// needs the common network header serializer and both command-specific slots
// from the 4.6.2 profile. Never read the sequence on a pre-assignment path.
// No machine key is interpreted as a country ID.
struct Category {Address table,check,run;const char* name;};
constexpr std::array categories{
    Category{sdk::cmd::fleet_fly_to_coordinates::kVtableRva,0xB532B0,0xB52DE0,"fleet_fly_to_coordinates"},
    Category{sdk::cmd::fleet_send_to_location::kVtableRva,0xB55040,0xB54DB0,"fleet_send_to_location"},
    Category{sdk::cmd::select_event_option::kVtableRva,0xAAD360,0xAAC680,"select_event_option"},
    Category{sdk::cmd::move_army_to_orbit_command::kVtableRva,0x1EE2680,0x1EE1CF0,"move_army_to_orbit_command"},
    Category{sdk::cmd::create_or_update_ship_design::kVtableRva,0x1ECF870,0x1ECF220,"create_or_update_ship_design"}
};
constexpr std::array<std::uint64_t,3> entryBytes{
    0x6c894810245c8948ULL,0x74894810245c8948ULL,0x57565518245c8948ULL
};
inline bool slots(Address image,Address preferred,const Category& item) {
    const auto v=image+item.table;
    return Pointer(v+0x40)==preferred+item.check&&Pointer(v+0x48)==preferred+item.run;
}
inline bool extended(Address image,Address preferred,const Category& item) {
    if(!slots(image,preferred,item)||Pointer(image+item.table+0x38)!=preferred+0x1C3EEA0)return false;
    // These two passive decoders never detour the SP executors. Their
    // command profiles are also required unchanged by embark/design_commit.
    if(item.table==categories[3].table)
        return Pointer(image+item.table)==preferred+0x605D60&&
            Pointer(image+item.check)==0x74894808245C8948ULL&&Pointer(image+item.run)==0x4154415756535540ULL;
    if(item.table==categories[4].table)
        return Pointer(image+item.table)==preferred+0xD38670&&
            Pointer(image+item.check)==0x5653551024548948ULL&&Pointer(image+item.run)==0x74894808245C8948ULL;
    return item.table==categories[0].table||item.table==categories[1].table||item.table==categories[2].table;
}
inline bool execProfile(Address image,Address preferred,std::size_t index){
    return index<entryBytes.size()&&extended(image,preferred,categories[index])
        &&Pointer(image+categories[index].run)==entryBytes[index];
}
inline J categoryRow(Address image,Address command,const Category& item,const char* stage,U tick,bool beforeSerial=false) {
    J out{{"event","command_category"},{"stage",stage},{"category",item.name},{"prev_tick",tick}};
    if(!extended(image,image,item)||Pointer(command)!=image+item.table)return out;
    U source{},sequence{},fleet{},system{},instance{},definition{},option{};
    std::uint8_t ai{};
    if(!Read(command+8,source)||source==InvalidId||
       (!beforeSerial&&(!Read(command+0x18,sequence)||!sequence||sequence==InvalidId))||
       !Read(command+0x16,ai)||ai>1){
        ++metrics.unreadable;out["reason"]="header_unverified";return out;
    }
    if(item.table==sdk::cmd::move_army_to_orbit_command::kVtableRva){
        namespace mv=sdk::cmd::move_army_to_orbit_command;
        const auto ids=Pointer(command+mv::army+sdk::rt::CPdxArray_data);
        U n{},capacity{},army{},owner{};std::uint8_t retreat{};
        if(Pointer(command+mv::army)!=image+0x24E8370||!ids||!Read(command+0x30,capacity)||
            !Read(command+mv::army+sdk::rt::CPdxArray_count,n)||!n||n>capacity||capacity>65536||
            !Read(command+mv::retreat,retreat)||retreat>1){
            ++metrics.unreadable;out["reason"]="army_payload_unverified";return out;
        }
        out["army_count"]=n;out["army_retreat"]=retreat==1;
        if(n!=1){++metrics.unsupported;out["reason"]="army_group_not_profiled";return out;}
        if(!Read(ids,army)||army==InvalidId){
            ++metrics.unreadable;out["reason"]="army_reference_unverified";return out;
        }
        out["army_id"]=army;
        const auto a=Resolve(image,sdk::db::CArmy,sdk::rt::CArmy_id,army);
        if(a&&Read(a+sdk::ent::CArmy::owner,owner)&&Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,owner))
            out["scope_country"]=owner;
    }else if(item.table==sdk::cmd::create_or_update_ship_design::kVtableRva){
        namespace cu=sdk::cmd::create_or_update_ship_design;
        U owner{},alliance{},type{},draft{},n{};
        const auto stages=command+cu::design+sdk::rt::CShipDesign_stages;
        if(!Read(command+0x228,owner)||owner==InvalidId||
            !Read(command+cu::alliance,alliance)||!Read(command+cu::ship_owner_type,type)||
            !Read(command+cu::design+sdk::rt::CShipDesign_id,draft)||
            !Pointer(stages)||!Read(stages+12,n)||!n||n>32){
            ++metrics.unreadable;out["reason"]="design_payload_unverified";return out;
        }
        if(alliance!=InvalidId||type){++metrics.unsupported;out["reason"]="design_owner_not_profiled";return out;}
        out["scope_country"]=owner;out["design_stage_count"]=n;
        // Embedded draft reference only. Never the ID of a saved design.
        if(draft!=InvalidId)out["design_id"]=draft;
    }else if(item.table==sdk::cmd::select_event_option::kVtableRva) {
        namespace choice=sdk::cmd::select_event_option;
        if(!Read(command+choice::event,definition)||definition==InvalidId||
           !Read(command+choice::id,instance)||instance>0x7fffffff||!instance||
           !Read(command+choice::option,option)||option==InvalidId){
            ++metrics.unreadable;out["reason"]="event_target_unverified";return out;
        }
        out["event_instance_id"]=instance;out["event_definition"]=definition;out["option_index"]=option;
    } else {
        namespace fly=sdk::cmd::fleet_fly_to_coordinates;
        namespace send=sdk::cmd::fleet_send_to_location;
        static_assert(fly::fleet==send::fleet&&fly::target==send::coordinate);
        if(!Read(command+fly::fleet,fleet)||fleet==InvalidId||
           Pointer(command+fly::target)!=image+sdk::vt::CCelestialCoordinate||
           !Read(command+fly::target+sdk::ent::CCelestialCoordinate::origin,system)||system==InvalidId){
            ++metrics.unreadable;out["reason"]="movement_target_unverified";return out;
        }
        out["fleet_id"]=fleet;out["system_id"]=system;
        // space.cpp: CFleet controller, not owner, transport key or grant.
        // Resolve by full live reference on this thread. Missing scope
        // remains useful evidence but cannot draw from the paired B reserve.
        const auto f=Resolve(image,sdk::db::CFleet,sdk::rt::CFleet_id,fleet);
        U controller{};
        if(f&&Read(f+0x448,controller)&&Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,controller))
            out["scope_country"]=controller;
    }
    out["source"]=source;out["ai_flag"]=ai;
    out["origin"]=beforeSerial?stage:"transport_header";
    out["current_serial_known"]=!beforeSerial;
    if(!beforeSerial)out["sequence"]=sequence;
    return out;
}
// Serial callback only. Read scalar fields from the same native queue and
// event history layouts used by domains/space.cpp and domains/event_source.cpp.
// No game methods, no UI state, no inference that observed intent completed.
inline const char* fleetResult(Address image,J& out){
    const auto id=out.at("fleet_id").get<U>();
    const auto f=Resolve(image,sdk::db::CFleet,sdk::rt::CFleet_id,id);
    U pending{},token{},system{},orderId{};
    const auto empty=Pointer(image+0x3358200);
    if(!f||!empty||!Read(f+0x2D8+12,pending)||pending>100)return "fleet_queue_unverified";
    const auto active=Pointer(f+0x2C8);
    if(!active||(pending&&!Pointer(f+0x2D8)))return "fleet_queue_unverified";
    out["order_count"]=pending+(active!=empty);
    if(active==empty)return "no_current_order";
    if(Pointer(active)!=image+0x25B0D30||!Read(active+0x18,token)||token!=0x2D0D)return "current_not_move";
    if(!Read(active+sdk::ent::CFleetOrder::order_id,orderId)||orderId==InvalidId||
       !Read(active+0x50,system)||!Resolve(image,sdk::db::CGalacticObject,sdk::rt::CGalacticObject_id,system))
        return "move_order_unverified";
    out["native_order_id"]=orderId;out["observed_system_id"]=system;
    return nullptr;
}
inline const char* eventResult(Address image,Address state,J& out) {
    constexpr Address history=sdk::ent::CGameState::open_player_event_selection_history+0x10;
    static_assert(history==0x1A0);
    if(Pointer(image+0xAAC88C)!=0x45000001AC9A634DULL||Pointer(image+0xAAC89A)!=0x48000001A0828B49ULL||
       Pointer(image+0xAAC8B3)!=0x7CCB3B4918C08348ULL)return "history_profile_unverified";
    U n{},option{};Address data{};
    if(!state||!Read(state+history,data)||!Read(state+history+12,n)||n>4096||(n&&!data))
        return "history_unverified";
    const auto instance=out.at("event_instance_id").get<U>();
    bool seen=false;
    for(U i=0;i<n;++i){
        U id{};
        const auto at=data+i*0x18;
        if(!Read(at+8,id))return "history_unverified";
        if(id!=instance)continue;
        if(seen)return "history_ambiguous";
        if(!Read(at+16,option)||option==InvalidId)return "history_unverified";
        seen=true;
    }
    if(!seen)return "history_absent";
    U end{};
    if(!Read(state+history+12,end)||end!=n||Pointer(state+history)!=data)return "history_changed";
    out["history_option"]=option;
    return nullptr;
}
inline void observeResult(Address image,Address state,J& row) {
    const char* reason=row.contains("fleet_id")?fleetResult(image,row):eventResult(image,state,row);
    if(reason)row["reason"]=reason;
}
}
