#pragma once
#include "domains/extra_fleet.hpp"
#include "core/native_event_scope.hpp"

namespace ai_player::observation_mission {
using namespace extra_fleet;
namespace mission=sdk::cmd::switch_mission_command;
inline constexpr auto Database=sdk::glob::TGameDatabase_CObservationStationMissionsDatabase_pInstance;
inline constexpr Ptr CurrentMission=ent::CFleet::mission+0x10;
static_assert(mission::fleet==0x20&&mission::mission==0x38&&mission::kSize==0x58&&Database==0x3357528&&
    CurrentMission==0x488&&ent::CFleet::ship_class==0x1280);

struct Site {
    Ptr fleet{},planet{},current{},database{},data{};
    Id id{},body{},count{};
    bool accepts{};
    bool Open(Ptr b,Id country,Id ref) {
        id=ref;
        fleet=Resolve(b,db::CFleet,rt::CFleet_id,id);
        Byte kind{},orbital{};
        Id flags{};
        // 115C5A3 restricts the button to observation posts. 115CFED
        // and D83139 test MIA and can_take_orders for the selected fleet.
        if(!fleet||!Read(fleet+ent::CFleet::ship_class,kind)||kind!=9||
           !authority::OwnFleet(b,country,id)||!Read(fleet+0x67C,orbital)||orbital!=1||
           !Read(fleet+0x678,body)||!Read(fleet+ent::TFleetFlags::can_take_orders,flags))return false;
        accepts=!(flags&(1u<<5))&&(flags&(1u<<15));
        planet=Resolve(b,db::CPlanet,rt::CPlanet_id,body);
        current=Pointer(fleet+CurrentMission);
        database=Pointer(b+Database);
        return planet&&Matches(planet+ent::CPlanet::shipclass_orbital_station,id)&&current&&
            database&&(data=Pointer(database+0x58))&&Read(database+0x64,count)&&count<=65536;
    }
    bool Stable(Ptr b) const {
        return database==Pointer(b+Database)&&Pointer(database+0x58)==data&&Matches(database+0x64,count)&&
            Pointer(fleet+CurrentMission)==current&&Matches(planet+ent::CPlanet::shipclass_orbital_station,id);
    }
    Ptr At(Id index) const {
        const auto row=Pointer(data+sizeof(Ptr)*index);
        Byte disabled{};
        return row&&Read(row+0x71,disabled)&&!disabled?row:0;
    }
};

// Reproduce the site's native Country ROOT / orbiting Planet FROM pair
// (115C5EC..115C67B), without consulting the local human's identity.
// Both scripted potential and valid are required, just as in 117F983
// and 117FF7B. B619D0 alone tests only that the mission key exists.
inline int CheckSite(Ptr b,Ptr missionObject,Ptr fleet,Ptr root,void* why) noexcept {
    __try {
        if(!reinterpret_cast<bool(*)(Ptr,Ptr)>(b+0x5307B0)(missionObject,root))return 0;
        return reinterpret_cast<bool(*)(Ptr,Ptr,Ptr,void*)>(b+0x52FFF0)(missionObject,fleet,root,why)?2:1;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
inline int Available(Ptr b,Id country,const Site& site,Ptr missionObject,void* why=nullptr) {
    native_scope::Pair pair;
    if(!pair.Open(b,{native_scope::Country,country},{native_scope::Planet,site.body}))return -1;
    const auto result=CheckSite(b,missionObject,site.fleet,pair.Root(),why);
    return pair.Stable()?result:-1;
}
struct Operation {
    inline static constexpr const char* Action="switch_fleet_mission";
    static constexpr Ptr Check=0xB619D0,Run=0xB618D0,RunBytes=0x8348564156555340ULL;
    struct cmd {static constexpr Ptr kVtableRva=mission::kVtableRva;};
    using Command=native_setting::Command<cmd::kVtableRva,mission::kFactoryRva,0x792500,Check,Run>;
    struct State {Site site;Ptr chosen{};};
    static bool Profile(Ptr base) noexcept {
        const auto table=base+cmd::kVtableRva;
        return base&&Pointer(table)==base+0x792500&&Pointer(table+0x40)==base+Check&&
            Pointer(table+0x48)==base+Run&&Pointer(table+0x50)==base+0xB6C090&&
            Pointer(table+0xA0)==base+0xB61AF0&&Pointer(table+0xA8)==base+0xB61B60&&
            Pointer(base+0xB6C090)==(0xCCCCC300000000B8ULL|(Ptr(mission::kToken)<<8))&&
            Pointer(base+mission::kFactoryRva)==0x58B928EC8348ULL&&Pointer(base+0x792500)==0x83485708245C8948ULL&&
            Pointer(base+Check)==0x8B4830EC83485640ULL&&m56::effects::entry(base,Run,RunBytes)&&
            Pointer(base+0x5307B0)==0x4856415756535540ULL&&Pointer(base+0x52FFF0)==0x74894808245C8948ULL&&
            Pointer(base+0x117F983)==0xF0B60FFF3B0E28E8ULL&&Pointer(base+0x117FF7B)==0x75C084FF3B0070E8ULL&&
            Pointer(base+sdk::fn::CString_Assign)==0x6C894810245C8948ULL&&Pointer(base+0xDA145B)==0x48000004889F8948ULL;
    }
    static bool Valid(const J& args) {
        return args.is_object()&&args.size()==4&&args.contains("action")&&args.at("action")==Action&&
            args.contains("commit")&&args.at("commit")==true&&args.contains("fleet_id")&&
            args.at("fleet_id").is_number_integer()&&args.at("fleet_id").get<std::uint64_t>()<InvalidId&&
            args.contains("mission_key")&&args.at("mission_key").is_string()&&args.at("mission_key")!="";
    }
    static std::optional<State> Select(Ptr b,Id country,const J& args,J* out=nullptr) {
        State s;
        if(!Valid(args)||!Profile(b)||!s.site.Open(b,country,args.at("fleet_id").get<Id>())||!s.site.accepts)return {};
        for(Id i=0;i<s.site.count;++i){
            const auto row=s.site.At(i);
            if(!row||engine::DefinitionKey(row)!=args.at("mission_key").get_ref<const std::string&>())continue;
            if(row==s.site.current){if(out)(*out)["reason"]="already_selected";return {};}
            design_reason::NativeText why(b);
            if(Available(b,country,s.site,row,out?why.output():nullptr)!=2){
                if(out){why.report(*out);(*out)["reason"]="mission_not_available_at_this_post";}
                return {};
            }
            if(!s.site.Stable(b))return {};
            s.chosen=row;
            return s;
        }
        return {};
    }
    static std::optional<State> Capture(Ptr b,Id country,const J& args){return Select(b,country,args);}
    static bool Decode(Ptr base,Id country,Ptr command,J& args) {
        Id fleet{};
        if(!command||Pointer(command)!=base+cmd::kVtableRva||!Read(command+mission::fleet,fleet)||
           !authority::OwnFleet(base,country,fleet))return false;
        args={{"action",Action},{"fleet_id",fleet},{"mission_key",engine::String(command+mission::mission)},{"commit",true}};
        return Valid(args);
    }
    static bool Fill(Command& owner,Id fleet,const char* text,size_t size) noexcept {
        if(!owner.allocate())return false;
        __try {
            *reinterpret_cast<Id*>(owner.value+mission::fleet)=fleet;
            // CString::assign takes the owning CString (+28), not the
            // serialized std::string payload (+38). See 118033A..118033E.
            reinterpret_cast<void*(*)(Ptr,const char*,size_t)>(owner.base+sdk::fn::CString_Assign)(
                owner.value+mission::mission-0x10,text,size);
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    static bool Prepare(Ptr b,Id country,const J& args,Ptr& command,J& out) {
        if(command)return false;
        const auto s=Select(b,country,args,&out);
        if(!s){if(!out.contains("reason"))out["reason"]="check_observation_post_and_mission_key";return false;}
        Command probe{b};
        const auto& key=args.at("mission_key").get_ref<const std::string&>();
        J decoded;
        if(!Fill(probe,s->site.id,key.c_str(),key.size())||!Decode(b,country,probe.value,decoded)||
           args!=decoded||probe.valid()!=1)return false;
        command=std::exchange(probe.value,0);
        return true;
    }
    static bool Result(Ptr b,Id country,const J& args,const State& state,J& out) {
        Site after;
        if(!after.Open(b,country,state.site.id)||after.fleet!=state.site.fleet||after.planet!=state.site.planet||
           after.current!=state.chosen||after.current==state.site.current||
           engine::DefinitionKey(after.current)!=args.at("mission_key").get_ref<const std::string&>())return false;
        out.update({{"country_id",country},{"action",Action},{"fleet_id",after.id},{"planet_id",after.body},
            {"mission_key",args.at("mission_key")},{"previous_mission_key",engine::DefinitionKey(state.site.current)},
            {"completion_scope",Action},{"readback_confirmed",true},{"completion_confirmed",true},{"completed",true}});
        return true;
    }
    static std::string Execute(Ptr b,Id country,const J& args,J& out,const std::function<bool()>& live) {
        if(!Valid(args)){out={{"submitted",false}};return "invalid_request";}
        return native_setting::Execute<Command>(b,country,args,out,live,Prepare,Capture,Result);
    }
};
inline void Describe(Ptr b,Id country,Id fleet,J& row) {
    Site site;
    if(!Operation::Profile(b)||!site.Open(b,country,fleet))return;
    J options=J::array();
    for(Id i=0;i<site.count;++i){
        const auto candidate=site.At(i);
        if(!candidate)continue;
        const auto available=Available(b,country,site,candidate);
        if(available<0)return;
        if(!available)continue;
        const auto name=engine::DefinitionKey(candidate);
        if(name.empty())continue;
        options.push_back({{"mission_key",name},{"selected",candidate==site.current},
            {"available",site.accepts&&candidate!=site.current&&available==2}});
    }
    if(site.Stable(b))row.update({{"mission_key",engine::DefinitionKey(site.current)},
        {"mission_options",std::move(options)},{"mission_action",Operation::Action}});
}
}
namespace ai_player {
using switch_fleet_mission=observation_mission::Operation;
}
