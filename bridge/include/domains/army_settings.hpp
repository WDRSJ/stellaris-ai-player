#pragma once

#include "core/p0_effects.hpp"
#include "domains/colony_resolver.hpp"
#include "domains/choice_message.hpp"
#include <array>
#include <optional>

namespace ai_player::army_settings {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;
using engine::Pointer;
using engine::Read;
namespace deploy=sdk::cmd::toggle_deploy_in_orbit_command;
namespace builder=sdk::cmd::toggle_include_in_army_builder_command;

// Adapted from the Stellaris MCP outliner (MIT). Both engine commands toggle
// one bit. Check the current country-owned object before deriving a change.
enum class Action : unsigned { Deploy, Builder };
struct Profile {
    std::string_view action;
    sdk::CmdSpec spec;
    Ptr check,run,runBytes;
    std::ptrdiff_t field;
    Id mask;
};
inline constexpr std::array profiles{
    Profile{"set_army_deploy_in_orbit",deploy::kSpec,0x785470,0x785410,0x4802bd4f49158b48ULL,sdk::ent::CPlanet::binary_flags,0x40},
    Profile{"set_army_builder_inclusion",builder::kSpec,0x785640,0x7855e0,0x4802bd4da1158b48ULL,sdk::ent::CColony::binary_flags,8}
};
inline const Profile& Spec(Action action){return profiles[static_cast<unsigned>(action)];}
inline std::optional<Action> Kind(std::string_view action){
    for(unsigned i=0;i<profiles.size();++i)if(profiles[i].action==action)return Action(i);
    return {};
}
inline bool Ready(Ptr b,Action kind) noexcept {
    const auto& p=Spec(kind);
    const auto table=b+p.spec.vtable_rva;
    return b&&Pointer(table)==b+0x1cafd0&&Pointer(table+0x40)==b+p.check&&Pointer(table+0x48)==b+p.run&&
        Pointer(b+p.spec.factory_rva)==0x000028b928ec8348ULL&&Pointer(b+p.check)==0x8b4820ec83485340ULL&&
        m56::effects::entry(b,p.run,p.runBytes);
}
struct Value {
    Id planet{},colony{};
    Ptr object{};
    bool selected{};
};
inline std::optional<Value> Current(Ptr b,Id country,Id id,Action kind,bool byColony=false){
    if(id==engine::InvalidId)return {};
    const auto p=(byColony?construction::ResolveColony(b,country,id):construction::ResolvePlanet(b,country,id)).target;
    const auto object=kind==Action::Deploy?p.planet:p.colony;
    Id bits{};
    if(!p.planet||!p.colony||!object||p.ship||!Read(object+Spec(kind).field,bits))return {};
    return Value{p.planet_id,p.colony_id,object,(bits&Spec(kind).mask)!=0};
}
inline Id IdField(const J& args,const char* key){
    auto value=args.find(key);
    return value!=args.end()&&value->is_number_integer()&&*value>=0&&*value<engine::InvalidId?value->get<Id>():engine::InvalidId;
}
inline J Arguments(Action kind,const Value& view,bool selected){
    return {{"action",Spec(kind).action},{"planet_id",view.planet},{"selected",selected},{"commit",true}};
}
struct Command {
    Ptr image;
    Action kind;
    Ptr value{};
    ~Command() noexcept {
        if(!value||Pointer(value)!=image+Spec(kind).spec.vtable_rva)return;
        __try {reinterpret_cast<void(*)(Ptr,unsigned)>(image+0x1cafd0)(value,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Make(Id country,Id target) noexcept {
        __try {
            value=reinterpret_cast<Ptr(*)()>(image+Spec(kind).spec.factory_rva)();
            std::uint64_t empty{};
            if(!value||Pointer(value)!=image+Spec(kind).spec.vtable_rva||
               !Read(value+0x20,empty)||empty!=UINT64_MAX)return false;
            *reinterpret_cast<Id*>(value+0x20)=country;
            *reinterpret_cast<Id*>(value+0x24)=target;
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    int Check(void* reason=nullptr) const noexcept {
        __try{return reinterpret_cast<bool(*)(Ptr,void*)>(image+Spec(kind).check)(value,reason)?1:0;}
        __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool Run() const noexcept {
        __try{reinterpret_cast<void(*)(Ptr)>(image+Spec(kind).run)(value);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
inline bool Decode(Ptr b,Id country,Ptr command,Action kind,J& args){
    Id owner{},target{};
    if(!Ready(b,kind)||Pointer(command)!=b+Spec(kind).spec.vtable_rva||
       !Read(command+0x20,owner)||owner!=country||!Read(command+0x24,target))return false;
    const auto view=Current(b,country,target,kind,kind==Action::Builder);
    if(!view)return false;
    args=Arguments(kind,*view,!view->selected);
    return true;
}
inline bool Prepare(Ptr b,Id country,Action kind,const J& args,Ptr& command,J& receipt){
    if(command||args.size()!=4||!args.contains("commit")||args.at("commit")!=true||
       !args.contains("selected")||!args.at("selected").is_boolean()||!Ready(b,kind))return false;
    const auto view=Current(b,country,IdField(args,"planet_id"),kind);
    if(!view)return false;
    if(args.at("selected")==view->selected){
        receipt.update({{"reason","already_selected"},{"selected",view->selected}});
        return false;
    }
    Command probe{b,kind};
    J decoded;
    if(!probe.Make(country,kind==Action::Deploy?view->planet:view->colony)||
       !Decode(b,country,probe.value,kind,decoded)||decoded!=args)return false;
    if(const auto result=probe.Check();result!=1){
        receipt["reason"]=result==0?"native_army_setting_rejected":"native_validation_unavailable";
        if(result==0&&engine::semantic_detail::Profile(b)){
            choice_message::Buffer text(b);
            if(probe.Check(&text.data)==0)receipt["native_explanation"]=text.text();
        }
        return false;
    }
    command=probe.value;probe.value=0;
    return true;
}
inline bool Result(Ptr b,Id country,Action kind,const J& args,const Value& before,J& receipt){
    const auto after=Current(b,country,before.planet,kind);
    if(!after||after->object!=before.object||after->selected==before.selected||args.at("selected")!=after->selected)return false;
    receipt.update({{"planet_id",after->planet},{"colony_id",after->colony},{"previous_selected",before.selected},
        {"selected",after->selected},{"completed",true}});
    return true;
}
inline J Execute(Ptr b,Id country,Action kind,const J& args,const std::function<bool()>& live){
    J out={{"status","unavailable_action"},{"submitted",false}};
    if(!live())return out;
    const auto before=Current(b,country,IdField(args,"planet_id"),kind);
    Command command{b,kind};
    if(!before||!Prepare(b,country,kind,args,command.value,out)||!live())return out;
    out.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true}});
    if(!command.Run())return out;
    out["submitted"]=true;
    if(Result(b,country,kind,args,*before,out))
        out.update({{"status","completed"},{"completion_confirmed",true},{"do_not_retry",false}});
    return out;
}
inline J Page(Ptr b,Id country,Id planet,bool submission){
    J rows=J::array();
    for(auto kind:{Action::Deploy,Action::Builder}){
        const auto view=Current(b,country,planet,kind);
        if(!view)return nullptr;
        J row={{"action",Spec(kind).action},{"planet_id",planet},{"colony_id",view->colony},
            {"selected",view->selected},{"native_valid",nullptr}};
        Command probe{b,kind};
        const auto args=Arguments(kind,*view,!view->selected);
        if(Ready(b,kind)){
            row["native_valid"]=Prepare(b,country,kind,args,probe.value,row);
            if(submission)row["arguments"]=args;
        }
        rows.push_back(std::move(row));
    }
    return {{"planet_id",planet},{"settings",std::move(rows)}};
}
}
