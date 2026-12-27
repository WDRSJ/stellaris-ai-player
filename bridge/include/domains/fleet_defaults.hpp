#pragma once
#include "domains/extra_fleet.hpp"
#include "domains/design_pair.hpp"
#include "domains/fleet_automation.hpp"
#include <algorithm>
#include <unordered_set>

namespace ai_player::fleet_defaults {
using namespace extra_fleet;
using design_pair::Span;
namespace defs=sdk::cmd::set_fleet_automation_default_command;
inline constexpr Ptr Defaults=0x39E0,Keys=0x28,Group=defs::fleet_automation_group;
static_assert(defs::kSize==0x48&&defs::country==0x20&&Group==0x40&&ent::CFleet::ship_class==0x1280);

// 13A6777 asks the selected fleet for its *country preference group*.
// This includes the two special mobile fleets. No fleet id is serialized.
inline int GroupOf(Ptr b,Ptr fleet) noexcept {
    __try {return reinterpret_cast<int(*)(Ptr)>(b+0xD8A600)(fleet);}
    __except(EXCEPTION_EXECUTE_HANDLER){return -3;}
}
inline bool CanBuild(Ptr b,Ptr fleet,Id kind) noexcept {
    __try {return reinterpret_cast<bool(*)(Ptr,Id)>(b+0xD7E980)(fleet,kind);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
inline bool Applicable(Ptr b,Ptr fleet,Ptr action) noexcept {
    // Native UI 13A3AAA..13A3ADB uses CFleet's scripted scope.
    __try {
        const auto valid=Pointer(Pointer(action)+8);
        return valid&&reinterpret_cast<bool(*)(Ptr)>(valid)(action)&&
            reinterpret_cast<bool(*)(Ptr,Ptr,Ptr)>(b+0x608A30)(action,fleet+0x48,0);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// 13A47DB, 13A4B9F and 13A4C5B. Check the controlling empire's
// astral-rift feature, selected ship and gravity-snare facility, never
// the local human's DLC or the name of a modded ship.
inline fleet_automation::Settings ScienceExtras(Ptr b,Ptr actor,Ptr fleet) noexcept {
    fleet_automation::Settings extras{};
    __try {
        const auto dbPtr=Pointer(b+0x3357A00),feature=Pointer(b+0x3359428);
        using Test=bool(*)(Ptr,Ptr,Ptr,Ptr);
        if(dbPtr&&feature&&reinterpret_cast<Test>(b+0x63E8F0)(dbPtr,actor,feature,0)){
            const auto ship=reinterpret_cast<Ptr(*)(Ptr)>(b+0xD94D80)(fleet);
            if(ship&&reinterpret_cast<Test>(b+0x63EC10)(dbPtr,ship,feature,0))extras|=8;
        }
        const auto facility=reinterpret_cast<Ptr(*)(Ptr)>(b+0xE27490)(actor);
        if(facility){
            const auto valid=Pointer(Pointer(facility+8)+8);
            if(valid&&reinterpret_cast<bool(*)(Ptr)>(valid)(facility+8))extras|=32;
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){}
    return extras;
}
inline fleet_automation::Settings Builtins(Ptr b,Ptr actor,Ptr fleet,int group) {
    using namespace fleet_automation;
    if(group==14)return 0;
    Settings available{};
    if(group==3)available=(Science&~(8|32))|ScienceExtras(b,actor,fleet);
    if(group==1||group==-1||group==-2)available|=Projects;
    // 13A4F60..13A5259 checks each station type independently of class.
    for(Id kind=1;kind<=3;++kind)if(CanBuild(b,fleet,kind))available|=Settings(1u<<(6+kind));
    return available;
}
inline J Options(Ptr b,Ptr fleet,int group,fleet_automation::Settings available) {
    J keys=J::array();
    if(group==14)return J::array({"AUTOMATION_CONVERT_PLANETS","AUTOMATION_CONVERT_ARKSHIPS"});
    static constexpr std::array names{"AUTOMATION_EXPLORE","AUTOMATION_SURVEY","AUTOMATION_ANOMALIES",
        "AUTOMATION_ASTRAL_RIFTS","AUTOMATION_DIGSITES","AUTOMATION_SEND_GRAVITY_SNARES",
        "AUTOMATION_COMPLETE_SPECIAL_PROJECTS","AUTOMATION_MINING_STATIONS","AUTOMATION_RESEARCH_STATIONS",
        "AUTOMATION_OBSERVATION_POSTS"};
    static_assert(names.size()==fleet_automation::names.size());
    for(size_t i=0;i<names.size();++i)if(available&(1u<<i))keys.push_back(names[i]);
    Id flags{};
    if(!Read(fleet+0x1268,flags)||!(flags&(1u<<20)))return keys;
    const auto database=Pointer(b+sdk::glob::TGameDatabase_CScriptedActionDatabase_pInstance);
    Span actions;
    if(!database||!actions.open(database+0x58))return keys;
    // Scripted (including modded) actions with automation priority. The
    // defaults serializer uses action/setting, unlike an active order.
    for(Id i=0;i<actions.size;++i){
        const auto a=Pointer(actions.data+i*sizeof(Ptr));
        int priority{};Byte kinds{};
        if(!a||!Read(a+0x1140,priority)||priority<=0||!Read(a+0x1130,kinds)||
           !(kinds&0x10)||!Applicable(b,fleet,a))continue;
        const auto name=engine::DefinitionKey(a);
        if(name.empty())continue;
        keys.push_back(name);
        Span opts;
        if(!opts.open(a+0x11C8))continue;
        for(Id j=0;j<opts.size;++j){
            const auto option=engine::String(opts.data+0xD8*j+0x18);
            if(!option.empty())keys.push_back(name+"/"+option);
        }
    }
    return keys;
}
inline bool ReadKeys(Ptr array,J& keys) {
    Span strings;
    if(!strings.open(array+8))return false;
    keys=J::array();
    for(Id i=0;i<strings.size;++i){
        const auto key=engine::String(strings.data+0x30*i+0x10);
        if(key.empty())return false;
        keys.push_back(key);
    }
    return strings.stable(array+8);
}
inline bool ReadDefaults(Ptr actor,int group,J& keys) {
    Span rows;
    if(!rows.open(actor+Defaults))return false;
    keys=J::array();
    for(Id i=0;i<rows.size;++i){
        const auto entry=rows.data+0x20*i;
        int type{};
        if(!Read(entry+0x18,type))return false;
        if(type==group)return ReadKeys(entry,keys)&&rows.stable(actor+Defaults);
    }
    return rows.stable(actor+Defaults);
}
struct Operation {
    inline static constexpr const char* Action="set_fleet_automation";
    static constexpr Ptr Check=0x7924B0,Run=0xB6AB20,RunBytes=0x83485710245C8948ULL;
    struct cmd {static constexpr Ptr kVtableRva=defs::kVtableRva;};
    using Command=native_setting::Command<cmd::kVtableRva,defs::kFactoryRva,0xB6AA60,Check,Run>;
    struct State {Ptr actor{};int group{};J previous;};
    static bool Profile(Ptr b) noexcept {
        const auto table=b+cmd::kVtableRva;
        return b&&Pointer(table)==b+0xB6AA60&&Pointer(table+0x40)==b+Check&&Pointer(table+0x48)==b+Run&&
            Pointer(table+0x50)==b+0xB6AE40&&Pointer(table+0xA0)==b+0xB6ABC0&&Pointer(table+0xA8)==b+0xB6AC50&&
            Pointer(b+0xB6AE40)==(0xCCCCC300000000B8ULL|(Ptr(defs::kToken)<<8))&&
            Pointer(b+defs::kFactoryRva)==0x48B928EC8348ULL&&Pointer(b+0xB6AA60)==0x74894808245C8948ULL&&
            Pointer(b+Check)==0x4802BC7D31158B48ULL&&m56::effects::entry(b,Run,RunBytes)&&
            Pointer(b+0xB6AB91)==0x40578BFF6081BAE8ULL&&Pointer(b+0xB6ABA1)==0x5C8B48FFC5CA3AE8ULL&&
            Pointer(b+0x172D50)==0x6C894808245C8948ULL&&Pointer(b+sdk::fn::CString_Assign)==0x6C894810245C8948ULL&&
            Pointer(b+0x7C7609)==0xC985000039EC898BULL&&Pointer(b+0xD8A600)==0xB98020EC83485340ULL&&
            Pointer(b+0xD7E980)==0x6C894808245C8948ULL&&Pointer(b+0x608A30)==0x74894808245C8948ULL&&
            Pointer(b+0x13A47F2)==0xB60F44FF29A0F9E8ULL&&Pointer(b+0x13A4C29)==0xD8B60FFF299FE2E8ULL&&
            Pointer(b+0x63E8F0)==0x74894808245C8948ULL&&Pointer(b+0x63EC10)==0x74894808245C8948ULL&&
            Pointer(b+0xD94D80)==0x74894808245C8948ULL&&Pointer(b+0xE27490)==0x8B4840EC83485340ULL&&
            Pointer(b+0x13A3AD6)==0x0FC084FF264F55E8ULL&&Pointer(b+0x13A401F)==0x4D000000D8E0694CULL&&
            Pointer(b+0x13A6777)==0xE08B44FF9E3E84E8ULL&&Pointer(b+0x13A68B0)==0x678944FEDCC49BE8ULL;
    }
    static bool Valid(const J& args) {
        if(!args.is_object()||args.size()!=4||!args.contains("action")||args.at("action")!=Action||
           !args.contains("commit")||args.at("commit")!=true||!args.contains("automation_group")||
           !args.at("automation_group").is_number_integer()||args.at("automation_group") < -2||
           args.at("automation_group") > 255||!args.contains("automation_keys"))return false;
        const auto& keys=args.at("automation_keys");
        if(!keys.is_array()||keys.size()>100)return false;
        std::unordered_set<std::string> seen;
        for(const auto& key:keys){
            if(!key.is_string())return false;
            const auto& text=key.get_ref<const std::string&>();
            const auto slash=text.find('/');
            if(text.empty()||text.size()>4096||text.find_first_of(" \t\r\n\v\f,")!=std::string::npos||
               text.find('\0')!=std::string::npos||
               (slash!=std::string::npos&&(slash+1==text.size()||text.find('/',slash+1)!=std::string::npos||
                !seen.count(text.substr(0,slash))))||!seen.insert(text).second)return false;
        }
        return true;
    }
    static std::optional<State> Capture(Ptr b,Id country,const J& args) {
        if(!Valid(args)||!Profile(b))return {};
        State s;
        s.actor=Resolve(b,db::CCountry,rt::CCountry_id,country);
        s.group=args.at("automation_group").get<int>();
        const auto& keys=args.at("automation_keys");
        if(!authority::Actor(b,country,s.actor)||!ReadDefaults(s.actor,s.group,s.previous)||s.previous==keys)return {};
        // Empty means clear the stored preference (7C7685), even after
        // the last fleet in this group has been retired.
        if(keys.empty())return s;
        Span fleets;
        const auto field=s.actor+ent::CCountryFleetsManager::owned_fleets;
        if(!fleets.open(field))return {};
        for(Id i=0;i<fleets.size;++i){
            Id id{};
            if(!Read(fleets.data+i*0x20+ent::CCountryFleetsManager_SOwnedFleetEntry::fleet,id))return {};
            const auto fleet=Resolve(b,db::CFleet,rt::CFleet_id,id);
            if(!fleet||GroupOf(b,fleet)!=s.group||!authority::OwnFleet(b,country,id))continue;
            const auto offered=Options(b,fleet,s.group,Builtins(b,s.actor,fleet,s.group));
            if(std::all_of(keys.begin(),keys.end(),[&](const J& key){
                return std::find(offered.begin(),offered.end(),key)!=offered.end();
            })&&fleets.stable(field))return s;
        }
        return {};
    }
    static bool Decode(Ptr b,Id country,Ptr command,J& args) {
        int group{};J keys;
        if(!command||Pointer(command)!=b+cmd::kVtableRva||!Matches(command+defs::country,country)||
           !Read(command+Group,group)||!ReadKeys(command+Keys,keys))return false;
        args={{"action",Action},{"automation_group",group},{"automation_keys",std::move(keys)},{"commit",true}};
        return Valid(args);
    }
    // 13A68B0 and B6AB91 both use CPdxArray<CString>::Insert. Insert
    // empty inline strings first, then assign *inside* the native command.
    // Its destructor owns the full array, including all heap payloads.
    struct EmptyString {Ptr words[6]{0,0,0,0,0,15};};
    static_assert(sizeof(EmptyString)==0x30);
    static bool Allocate(Command& owner,Id country,int group,const EmptyString* empty,Id n) noexcept {
        if(!owner.allocate())return false;
        __try {
            *reinterpret_cast<Id*>(owner.value+defs::country)=country;
            *reinterpret_cast<int*>(owner.value+Group)=group;
            if(n)reinterpret_cast<void(*)(Ptr,Id,const EmptyString*,Id)>(owner.base+0x172D50)(
                owner.value+Keys,0,empty,n);
            return Matches(owner.value+Keys+0x14,n);
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    static bool Assign(Ptr b,Ptr item,const char* text,size_t size) noexcept {
        __try {
            reinterpret_cast<void*(*)(Ptr,const char*,size_t)>(b+sdk::fn::CString_Assign)(item,text,size);
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    static bool Prepare(Ptr b,Id country,const J& args,Ptr& command,J& out) {
        if(command)return false;
        const auto s=Capture(b,country,args);
        if(!s){out["reason"]="check_automation_group_options_and_current_keys";return false;}
        Command probe{b};
        const auto& keys=args.at("automation_keys");
        std::vector<EmptyString> empty(keys.size());
        if(!Allocate(probe,country,s->group,empty.data(),static_cast<Id>(keys.size())))return false;
        const auto data=Pointer(probe.value+Keys+8);
        for(size_t i=0;i<keys.size();++i){
            const auto& text=keys.at(i).get_ref<const std::string&>();
            if(!data||!Assign(b,data+i*0x30,text.c_str(),text.size()))return false;
        }
        J decoded;
        if(!Decode(b,country,probe.value,decoded)||args!=decoded||probe.valid()!=1)return false;
        command=std::exchange(probe.value,0);
        return true;
    }
    static bool Result(Ptr b,Id country,const J& args,const State& s,J& out) {
        J after;
        if(!authority::Actor(b,country,s.actor)||!ReadDefaults(s.actor,s.group,after)||
           after!=args.at("automation_keys")||after==s.previous)return false;
        out.update({{"country_id",country},{"action",Action},{"automation_group",s.group},{"automation_keys",after},
            {"previous_automation_keys",s.previous},{"defaults_cleared",after.empty()},{"completion_scope",Action},
            {"readback_confirmed",true},{"completion_confirmed",true},{"completed",true}});
        return true;
    }
    static std::string Execute(Ptr b,Id country,const J& args,J& out,const std::function<bool()>& live) {
        if(!Valid(args)){out={{"submitted",false}};return "invalid_request";}
        return native_setting::Execute<Command>(b,country,args,out,live,Prepare,Capture,Result);
    }
};
inline void Describe(Ptr b,Ptr actor,Ptr fleet,J& row) {
    if(!actor||!fleet)return;
    if(!Operation::Profile(b)){
        // Keep the independent 4681 dispatch discoverable on builds
        // where only the defaults command or checkbox UI has changed.
        Byte cls{};
        if(Read(fleet+ent::CFleet::ship_class,cls)){
            const auto available=(cls==1?fleet_automation::Construction:0)|
                (cls==3||row.value("scripted_survey",false)?fleet_automation::Science:0);
            if(available)row["automation_options"]=fleet_automation::Options(static_cast<fleet_automation::Settings>(available));
        }
        return;
    }
    const auto group=GroupOf(b,fleet);
    if(group< -2||group>255)return;
    const auto available=Builtins(b,actor,fleet,group);
    auto options=Options(b,fleet,group,available);
    const auto dispatch=available|(row.value("scripted_survey",false)?fleet_automation::Survey:0);
    if(dispatch)row["automation_options"]=fleet_automation::Options(static_cast<fleet_automation::Settings>(dispatch));
    J keys;
    if(!ReadDefaults(actor,group,keys)||(keys.empty()&&options.empty()))return;
    row.update({{"automation_group",group},{"automation_keys",std::move(keys)},
                {"automation_key_options",std::move(options)}});
}
}
namespace ai_player {using set_fleet_automation=fleet_defaults::Operation;}
