#pragma once

#include "core/p0_effects.hpp"
#include "domains/charge_readback.hpp"
#include "domains/choice_message.hpp"
#include <algorithm>
#include <array>
#include <optional>
#include <string_view>

namespace ai_player::council_agenda {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;
using engine::Pointer;
using engine::Read;
namespace fields=sdk::ent::CGovernment;
namespace select=sdk::cmd::set_council_agenda_command;
namespace finish=sdk::cmd::finish_agenda_command;
namespace early=sdk::cmd::early_finish_agenda_command;

// The command and catalogue layout follows Yidhar/stellaris-mcp (MIT).
// 6F5D00..6F5D22 appends the exact finished definition and cooldown, then clears the active agenda.
enum class Action : unsigned { Select, Finish, Early };
struct Profile {
    std::string_view action;
    sdk::CmdSpec spec;
    Ptr drop,check,run,checkBytes,runBytes,makeBytes;
    std::ptrdiff_t country;
};
inline constexpr std::array profiles{
    Profile{"set_council_agenda",select::kSpec,0x690db0,0x790260,0x790150,0x6c894808245c8948ULL,0x38ec834855415340ULL,0x000058b928ec8348ULL,select::country},
    Profile{"finish_council_agenda",finish::kSpec,0x1cafd0,0x78cd70,0x78c840,0x8b4820ec83485340ULL,0x74894808245c8948ULL,0x000028b928ec8348ULL,finish::country},
    Profile{"finish_council_agenda_early",early::kSpec,0x1cafd0,0x78d440,0x78ce00,0x74894808245c8948ULL,0x74894808245c8948ULL,0x000028b928ec8348ULL,early::country}
};
inline const Profile& Spec(Action kind) {return profiles[static_cast<unsigned>(kind)];}
inline std::optional<Action> Kind(std::string_view value) {
    for(unsigned i=0;i<profiles.size();++i)if(profiles[i].action==value)return Action(i);
    return {};
}
inline bool ReadArgument(const J& params,const std::string& key,const J& value){
    if(!params.value("agendas",false))return false;
    if(key=="agendas")return value==true;
    if(key!="agenda_key"||!value.is_string())return false;
    const auto& text=value.get_ref<const std::string&>();
    return !text.empty()&&text.size()<=256&&text.find('\0')==text.npos;
}
inline bool Ready(Ptr image,Action kind) noexcept {
    const auto& p=Spec(kind);
    const auto table=image+p.spec.vtable_rva;
    return image&&Pointer(table)==image+p.drop&&Pointer(table+0x40)==image+p.check&&
        Pointer(table+0x48)==image+p.run&&Pointer(image+p.check)==p.checkBytes&&
        Pointer(image+p.spec.factory_rva)==p.makeBytes&&m56::effects::entry(image,p.run,p.runBytes)&&
        (kind!=Action::Select||Pointer(image+sdk::fn::CString_Assign)==0x6c894810245c8948ULL);
}
inline Ptr Government(Ptr image,Id country) {
    const auto owner=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    return authority::Actor(image,country,owner)?Pointer(owner+sdk::ent::CCountry::government):0;
}
struct Catalogue {
    Ptr items{};
    Id count{};
    explicit Catalogue(Ptr image) {
        const auto db=Pointer(image+sdk::glob::TGameDatabase_CCouncilAgendaDatabase_pInstance);
        if(db&&Read(db+sdk::rt::TGameDatabase_count,count)&&count<=8192)items=Pointer(db+sdk::rt::TGameDatabase_items);
    }
    Ptr Find(const std::string& key) const {
        Ptr found{};
        if(!items||key.empty())return 0;
        for(Id i=0;i<count;++i){
            auto def=Pointer(items+i*sizeof(Ptr));
            if(engine::DefinitionKey(def)!=key)continue;
            if(found)return 0;
            found=def;
        }
        return found;
    }
};
inline Ptr Active(Ptr image,Ptr government) {
    const auto def=Pointer(government+fields::council_agenda);
    return def==Pointer(image+0x3358230)?0:def;
}
inline std::optional<std::int64_t> Work(Ptr image,Ptr definition,Ptr owner) noexcept {
    std::int64_t cost=-1;
    if(!definition||!owner||Pointer(image+sdk::fn::CCouncilAgenda_GetCost)!=0x4c894820245c8948ULL)return {};
    __try {
        reinterpret_cast<void(*)(Ptr,std::int64_t*,Ptr,void*)>(image+sdk::fn::CCouncilAgenda_GetCost)(definition,&cost,owner,nullptr);
    } __except(EXCEPTION_EXECUTE_HANDLER){return {};}
    return cost<0?std::nullopt:std::optional{cost};
}
struct Completed {
    unsigned count{};
    Id cooldownUntil{};
};
inline std::optional<Completed> History(Ptr gov,Ptr definition) {
    auto data=Pointer(gov+0x78);
    Id size{},now{};
    if(!definition||!Read(gov+0x84,size)||size>8192||(size&&!data))return {};
    Completed out;
    for(Id i=0;i<size;++i){
        const auto row=data+i*0x10;
        if(Pointer(row+8)!=definition)continue;
        Id deadline{};
        if(!Read(row,deadline))return {};
        ++out.count;
        out.cooldownUntil=std::max(deadline,out.cooldownUntil);
    }
    return Pointer(gov+0x78)==data&&Read(gov+0x84,now)&&now==size?std::optional{out}:std::nullopt;
}
struct Command {
    Ptr image;
    Action kind;
    Ptr command{};
    ~Command() noexcept {
        if(!command||Pointer(command)!=image+Spec(kind).spec.vtable_rva)return;
        __try {reinterpret_cast<void(*)(Ptr,unsigned)>(image+Spec(kind).drop)(command,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Build(Id country,const char* key,std::size_t size) noexcept {
        const auto& spec=Spec(kind);
        __try {
            command=reinterpret_cast<Ptr(*)()>(image+spec.spec.factory_rva)();
            Id empty{};
            if(!command||Pointer(command)!=image+spec.spec.vtable_rva||
               !Read(command+spec.country,empty)||empty!=engine::InvalidId)return false;
            if(kind==Action::Select){
                const auto text=command+select::name-sdk::rt::CString_text;
                if(reinterpret_cast<Ptr(*)(Ptr,const char*,std::size_t)>(image+sdk::fn::CString_Assign)(text,key,size)!=text)return false;
            }
            *reinterpret_cast<Id*>(command+spec.country)=country;
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    int Check(void* reason=nullptr) const noexcept {
        __try{return reinterpret_cast<bool(*)(Ptr,void*)>(image+Spec(kind).check)(command,reason)?1:0;}
        __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool Run() const noexcept {
        __try{reinterpret_cast<void(*)(Ptr)>(image+Spec(kind).run)(command);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
struct Witness {
    Ptr world{},government{},before{},definition{};
    std::int64_t progress{};
    std::optional<Completed> history;
    charge::Snapshot resources;
};
inline bool Capture(Ptr image,Id country,Action kind,const J& args,Witness& out,bool track=true){
    const auto gov=Government(image,country);
    const auto world=Pointer(image+sdk::glob::g_CurrentGameState);
    if(!gov||!world||!Read(gov+fields::council_agenda_progress,out.progress))return false;
    out.world=world;out.government=gov;
    out.before=Active(image,gov);
    const auto key=args.value("agenda_key",std::string{});
    out.definition=kind==Action::Select?Catalogue(image).Find(key):out.before;
    if(!out.definition||engine::DefinitionKey(out.definition)!=key)return false;
    if(kind==Action::Select&&out.definition==out.before)return false;
    if(kind==Action::Finish){
        const auto actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,country);
        const auto cost=Work(image,out.definition,actor);
        if(!cost||out.progress<*cost)return false;
    }
    if(track){
        out.history=History(gov,out.definition);
        out.resources=charge::Read(image,world,country);
    }
    return true;
}
inline bool Decode(Ptr image,Id country,Ptr command,Action kind,J& args){
    Id actor{};
    const auto gov=Government(image,country);
    if(!gov||!Ready(image,kind)||Pointer(command)!=image+Spec(kind).spec.vtable_rva||
       !Read(command+Spec(kind).country,actor)||actor!=country)return false;
    auto key=kind==Action::Select?engine::String(command+select::name):engine::DefinitionKey(Active(image,gov));
    if(key.empty()||key.size()>256||!Catalogue(image).Find(key))return false;
    args={{"action",Spec(kind).action},{"agenda_key",std::move(key)},{"commit",true}};
    return true;
}
inline bool Prepare(Ptr image,Id country,Action kind,const J& args,Ptr& command,J& receipt){
    if(command||args.size()!=3||!args.contains("agenda_key")||!args.at("agenda_key").is_string()||
       !args.contains("commit")||args.at("commit")!=true||!Ready(image,kind))return false;
    const auto& key=args.at("agenda_key").get_ref<const std::string&>();
    Witness before;
    if(!Capture(image,country,kind,args,before,false)){
        receipt["reason"]=kind==Action::Finish?"agenda_changed_or_progress_required":"agenda_changed_or_unavailable";
        return false;
    }
    Command probe{image,kind};
    J decoded;
    if(!probe.Build(country,key.data(),key.size())||!Decode(image,country,probe.command,kind,decoded)||decoded!=args)return false;
    if(const int valid=probe.Check();valid!=1){
        receipt["reason"]=valid==0?"native_agenda_rejected":"native_agenda_validation_unknown";
        if(valid==0&&engine::semantic_detail::Profile(image)){
            choice_message::Buffer text(image);
            if(probe.Check(&text.data)==0&&!text.text().empty())receipt["native_explanation"]=text.text();
        }
        return false;
    }
    command=probe.command;probe.command=0;
    return true;
}
inline bool Result(Ptr image,Id country,Action kind,const Witness& before,J& receipt){
    if(Pointer(image+sdk::glob::g_CurrentGameState)!=before.world||Government(image,country)!=before.government)return false;
    const auto current=Active(image,before.government);
    const auto key=engine::DefinitionKey(before.definition);
    if(kind==Action::Select){
        if(current!=before.definition)return false;
        receipt["selected_agenda_key"]=key;
    }else{
        const auto finished=History(before.government,before.definition);
        std::int64_t progress{};
        if(current==before.definition||!Read(before.government+fields::council_agenda_progress,progress)||progress||
           !finished||!before.history||finished->count!=before.history->count+1)return false;
        receipt["finished_agenda_key"]=key;
        receipt["cooldown_until_hours"]=finished->cooldownUntil;
    }
    receipt.update({{"agenda_key",key},{"completed",true}});
    auto delta=charge::Compare(before.resources,charge::Read(image,before.world,country),J::object());
    delta["charge_matches_quote"]=nullptr;
    receipt.update(delta);
    return true;
}
inline J Execute(Ptr image,Id country,Action kind,const J& args,const std::function<bool()>& live){
    J out={{"status","unavailable_action"},{"submitted",false}};
    if(!live())return out;
    Command command{image,kind};
    Witness before;
    if(!Prepare(image,country,kind,args,command.command,out)||!Capture(image,country,kind,args,before)||!live())return out;
    out.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true}});
    if(!command.Run())return out;
    out["submitted"]=true;
    if(Result(image,country,kind,before,out))
        out.update({{"status","completed"},{"completion_confirmed",true},{"do_not_retry",false}});
    return out;
}
inline J Page(Ptr image,Id country,const J& params,Id offset,Id limit,bool submission){
    const auto gov=Government(image,country);
    const auto actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    const Catalogue catalog(image);
    if(!gov||!catalog.items)return nullptr;
    const auto active=Active(image,gov);
    J page={{"available",true},{"current_agenda",nullptr},{"options",J::array()},{"next_offset",nullptr}};
    const auto key=engine::DefinitionKey(active);
    auto& options=page["options"];
    if(active&&!key.empty()){
        std::int64_t progress{};
        const auto goal=Work(image,active,actor);
        J current={{"agenda_key",key},{"progress_raw",Read(gov+fields::council_agenda_progress,progress)?J(std::to_string(progress)):J(nullptr)},
            {"required_progress_raw",goal?J(std::to_string(*goal)):J(nullptr)},{"actions",J::array()}};
        for(auto kind:{Action::Finish,Action::Early}){
            J args={{"action",Spec(kind).action},{"agenda_key",key},{"commit",true}};
            J row={{"action",Spec(kind).action}};
            Command cmd{image,kind};
            row["native_valid"]=Prepare(image,country,kind,args,cmd.command,row);
            if(submission)row["arguments"]=args;
            current["actions"].push_back(std::move(row));
        }
        page["current_agenda"]=std::move(current);
    }
    const auto wanted=params.value("agenda_key",std::string{});
    auto append=[&](Ptr definition){
        const auto name=engine::DefinitionKey(definition);
        if(name.empty())return;
        J args={{"action",Spec(Action::Select).action},{"agenda_key",name},{"commit",true}};
        J row={{"agenda_key",name},{"name",engine::Localize(image,"council_agenda_"+name+"_name")}};
        Command cmd{image,Action::Select};
        const bool allowed=Prepare(image,country,Action::Select,args,cmd.command,row);
        if(!allowed&&wanted.empty())return;
        row["selectable"]=allowed;
        if(auto history=History(gov,definition);history&&history->count)row["cooldown_until_hours"]=history->cooldownUntil;
        if(submission)row["arguments"]=args;
        options.push_back(std::move(row));
    };
    if(!wanted.empty())append(catalog.Find(wanted));
    else{
        const auto end=std::min(catalog.count,offset+96);
        auto i=offset;
        for(;i<end&&options.size()<std::min(16u,limit);++i)append(Pointer(catalog.items+i*sizeof(Ptr)));
        if(i<catalog.count)page["next_offset"]=i;
    }
    return Government(image,country)==gov?page:J(nullptr);
}
}
