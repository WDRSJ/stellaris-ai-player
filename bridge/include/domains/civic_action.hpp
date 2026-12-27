#pragma once
#include "domains/action_orders.hpp"
#include "domains/charge_readback.hpp"
#include "domains/design_reason.hpp"
#include "domains/native_setting.hpp"
#include "domains/mega_settings.hpp"
#include "domains/sectors.hpp"

namespace ai_player::civic {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using Byte=std::uint8_t;
using J=nlohmann::json;
using engine::InvalidId;
using engine::Pointer;
using engine::Read;
using engine::Resolve;
namespace db=sdk::db;
namespace rt=sdk::rt;
namespace ent=sdk::ent;
namespace cmd=sdk::cmd;
namespace pname=ent::CPersistentName;
static_assert(sdk::kExeTimestamp==0x6B12A621 && pname::key-rt::CString_text==8);

// One binding per native factory. A zero offset denotes a field absent from
// that command. CFaction and pending colonization carry an owned reference
// instead of a separate country, so Decode validates the actor transitively.
enum class Op { Country, Planet, System, Ship, Fleet, Leader, Army, Faction, Sector, Network, Ideology, Automation, Pending, Capital, Create, Remove, Relocate, Expand, Add, Detach, Emergency, Elect, Support, Unlock, RulerTitles, CouncilTitles, Accord, FactionAction, Overclock, ModuleBuild, ModuleRemove, RejectCalling, ConfirmCalling };
struct Binding {
    Op op;
    const char *action,*key;
    sdk::CmdSpec spec;
    Byte owner,target,name;
    Ptr destroy,check,run,bytes,checkBytes,factoryBytes;
    Ptr table=spec.vtable_rva;
    constexpr bool module() const {return op==Op::ModuleBuild||op==Op::ModuleRemove;}
    constexpr bool calling() const {return op==Op::RejectCalling||op==Op::ConfirmCalling;}
    constexpr bool mega() const {return op==Op::Overclock||module();}
    constexpr bool titles() const {return op==Op::RulerTitles||op==Op::CouncilTitles;}
    constexpr bool election() const {return op==Op::Emergency||op==Op::Elect||op==Op::Support;}
    constexpr bool planet() const {return op==Op::Automation||op==Op::Create||op==Op::Capital||op==Op::Relocate;}
    constexpr bool membership() const {return op==Op::Add||op==Op::Detach;}
    constexpr bool setting() const {return op==Op::Automation||op==Op::Expand||op==Op::Pending;}
    constexpr Byte colonyField() const {return op==Op::Relocate?0x28:target;}
};
inline constexpr std::array Profiles{
    Binding{Op::Country,"rename_country",nullptr,cmd::rename_country_command::kSpec,
        0x20,0x0,0x28,
        0x1CB000,0x795960,0x7958B0,0x83485708245C8948ULL,0x6C894808245C8948ULL,0x000080B928EC8348ULL},
    Binding{Op::Planet,"rename_planet","planet_id",cmd::change_planet_name_command::kSpec,
        0x20,0x24,0x30,
        0x1CB2A0,0x781400,0x781280,0x74894808245C8948ULL,0x74894810245C8948ULL,0x000088B928EC8348ULL},
    Binding{Op::System,"rename_system","system_id",cmd::rename_system_command::kSpec,
        0x20,0x24,0x28,
        0x1CB000,0x7954F0,0x7954A0,0x4C02BC4EF1158B48ULL,0x8B4820EC83485740ULL,0x000080B928EC8348ULL},
    Binding{Op::Ship,"rename_ship","ship_id",cmd::change_ship_name_command::kSpec,
        0x20,0x24,0x28,
        0x1CB000,0xB628A0,0xB62750,0x81485708245C8948ULL,0x83485708245C8948ULL,0x000080B928EC8348ULL},
    Binding{Op::Fleet,"rename_fleet","fleet_id",cmd::change_fleet_name_command::kSpec,
        0x20,0x24,0x28,
        0x1CB000,0xB625B0,0xB62440,0x74894808245C8948ULL,0x83485708245C8948ULL,0x000080B928EC8348ULL},
    Binding{Op::Leader,"rename_leader","leader_id",cmd::change_leader_name_command::kSpec,
        0x20,0x24,0x28,
        0x1CB000,0x1ED5FE0,0x1ED5CD0,0x74894808245C8948ULL,0x83485708245C8948ULL,0x000080B928EC8348ULL},
    Binding{Op::Army,"rename_army","army_id",cmd::change_army_name_command::kSpec,
        0x20,0x24,0x28,
        0x1CB000,0x1EE2770,0x1EE2720,0x4C01477AB1158B48ULL,0x83485708245C8948ULL,0x000080B928EC8348ULL},
    Binding{Op::Faction,"rename_faction","faction_id",cmd::change_faction_name_command::kSpec,
        0x0,0x20,0x28,
        0x1CB000,0x794540,0x7944F0,0x4C02BC5D19158B48ULL,0x4802BC5CC9158B48ULL,0x000080B928EC8348ULL},
    Binding{Op::Sector,"rename_sector","sector_id",cmd::set_sector_name_command::kSpec,
        0x24,0x20,0x28,
        0x1CB000,0xBF6630,0xBF65C0,0x3D158B4828EC8348ULL,0x83485708245C8948ULL,0x000080B928EC8348ULL},
    Binding{Op::Network,"rename_waystation_network","waystation_network_id",cmd::set_waystation_network_name_command::kSpec,
        0x24,0x20,0x28,
        0x1CB000,0x1EE9150,0x1EE9100,0x4C01471161158B48ULL,0x74894808245C8948ULL,0x000080B928EC8348ULL},
    Binding{Op::Ideology,"rename_ideology","ideology_id",cmd::rename_ideology_command::kSpec,
        0x20,0x24,0x28,
        0x1CB000,0x1ED8AC0,0x1ED8A50,0x8B4820EC83485340ULL,0x74894808245C8948ULL,0x000080B928EC8348ULL},
    Binding{Op::Automation,"set_colony_automation","planet_id",cmd::set_automated_development_command::kSpec,
        0x24,0x20,0x0,
        0x1CAF90,0x783AE0,0x783840,0x8B4820EC83485640ULL,0x74894808245C8948ULL,0x000030B928EC8348ULL},
    Binding{Op::Pending,"set_pending_colony_designation","ship_id",cmd::set_pending_colony_designation_command::kSpec,
        0x0,0x20,0x0,
        0x781640,0xB56B50,0xB56A80,0x74894810245C8948ULL,0x4802803671158B48ULL,0x000038B928EC8348ULL},
    Binding{Op::Capital,"move_capital","planet_id",cmd::move_capital_command::kSpec,
        0x20,0x24,0x0,
        0x1CAFD0,0x795BA0,0x795AB0,0x74894808245C8948ULL,0x83485708245C8948ULL,0x000028B928EC8348ULL},
    Binding{Op::Create,"create_sector","planet_id",cmd::create_sector_command::kSpec,
        0x20,0x24,0x0,
        0x1CAFD0,0xBF75C0,0xBF7530,0x4C02762E51158B48ULL,0x74894808245C8948ULL,0x000028B928EC8348ULL},
    Binding{Op::Remove,"delete_sector","sector_id",cmd::delete_sector_command::kSpec,
        0x24,0x20,0x0,
        0x1CAFD0,0xBF79E0,0xBF7980,0x8B4820EC83485340ULL,0x74894808245C8948ULL,0x000028B928EC8348ULL},
    Binding{Op::Relocate,"move_sector_capital","sector_id",cmd::move_sector_capital_command::kSpec,
        0x24,0x20,0x0,
        0x1CAF90,0xBF7070,0xBF6FA0,0x83485708245C8948ULL,0x74894808245C8948ULL,0x000030B928EC8348ULL},
    Binding{Op::Expand,"set_sector_auto_expand","sector_id",cmd::toggle_auto_expand_sector_command::kSpec,
        0x24,0x20,0x0,
        0x1CAFD0,0xBF6E00,0xBF6DB0,0x4802763451158B48ULL,0x8B4820EC83485340ULL,0x000028B928EC8348ULL},
    Binding{Op::Add,"add_to_sector","sector_id",cmd::add_to_sector_command::kSpec,
        0x24,0x20,0x0,
        0x1CAF90,0xBF6AB0,0xBF6890,0x8B4820EC83485340ULL,0x8B4820EC83485340ULL,0x000030B928EC8348ULL},
    Binding{Op::Detach,"remove_from_sector","sector_id",cmd::remove_from_sector_command::kSpec,
        0x24,0x20,0x0,
        0x1CAF90,0xBF6AB0,0xBF6CD0,0x8B4820EC83485340ULL,0x8B4820EC83485340ULL,0x000030B928EC8348ULL},
    Binding{Op::Emergency,"emergency_election",nullptr,cmd::emergency_election_command::kSpec,
        0x20,0x00,0,
        0x1CAFD0,0x794EA0,0x794DE0,0x83485708245C8948ULL,0x74894808245C8948ULL,0x000028B928EC8348ULL},
    Binding{Op::Elect,"elect_ruler","leader_id",cmd::select_election_winner_command::kSpec,
        0x20,0x24,0,
        0x1CAFD0,0x78EE70,0x78EE20,0x4C02BCB3C1158B48ULL,0x83485708245C8948ULL,0x000028B928EC8348ULL},
    Binding{Op::Support,"support_election_candidate","leader_id",cmd::support_election_candidate_command::kSpec,
        0x20,0x24,0,
        0x1CAFD0,0x78F200,0x78F060,0x74894808245C8948ULL,0x57565508245C8948ULL,0x000028B928EC8348ULL},
    Binding{Op::Unlock,"unlock_council_position",nullptr,cmd::unlock_council_position_command::kSpec,
        0x20,0,0,0x1CAF90,0x78D950,0x78D780,0x83485720245C8948ULL,0x6C894808245C8948ULL,0x000030B928EC8348ULL},
    Binding{Op::RulerTitles,"rename_ruler_titles",nullptr,cmd::change_ruler_titles_command::kSpec,
        0x20,0,0,0xCC9090,0x1ED6220,0x1ED61C0,0x4C01484021158B48ULL,0x8B4820EC83485340ULL,0xE0B928EC8348ULL},
    Binding{Op::CouncilTitles,"rename_council_titles","position_id",cmd::change_council_position_titles_command::kSpec,
        0,0x20,0,0xCC90E0,0x1ED6490,0x1ED6400,0x4C01483D49158B48ULL,0x4801483CB9158B48ULL,0x88B928EC8348ULL},
    Binding{Op::Accord,"activate_accord","relation_id",cmd::activate_accord_command::kSpec,
        0,0x20,0,0x1CAFD0,0x1ED7980,0x1ED7930,0x4C01482821158B48ULL,0x74894808245C8948ULL,0x28B928EC8348ULL},
    Binding{Op::FactionAction,"faction_action","faction_id",cmd::execute_faction_action_command::kSpec,
        0,0x20,0,0x1CAFD0,0x7943C0,0x794370,0x4C02BC5E99158B48ULL,0x4C02BC5E49058B4CULL,0x28B928EC8348ULL},
    Binding{Op::Overclock,"overclock_megastructure","megastructure_id",cmd::overclock_megastructure_command::kSpec,
        0x20,0x24,0,0x1CAF90,0x7966E0,0x796780,0x8D4870EC83485540ULL,0x8B4C5708245C8948ULL,0x30B928EC8348ULL},
    Binding{Op::ModuleBuild,"build_megastructure_module","megastructure_id",cmd::build_megastructure_module_command::kSpec,
        0,0x20,0,0x781640,0xC26720,0xC26510,0x8148574156415540ULL,0x8D4860EC83485540ULL,0x38B928EC8348ULL},
    Binding{Op::ModuleRemove,"dismantle_megastructure_module","megastructure_id",cmd::dismantle_megastructure_module_command::kSpec,
        0,0x20,0,0x1CAFD0,0xC26D70,0xC26B90,0x8D4870EC83485540ULL,0x75158B4828EC8348ULL,0x28B928EC8348ULL},
    Binding{Op::RejectCalling,"reject_calling","relation_id",cmd::reject_calling::kSpec,
        0,cmd::reject_calling::patron_relation,0,0x1CAFD0,0x1ED75F0,0x1ED7460,0x83485708245C8948ULL,0x20418B4428EC8348ULL,0x28B928EC8348ULL},
    Binding{Op::ConfirmCalling,"confirm_calling_completion","relation_id",cmd::confirm_calling_completion_command::kSpec,
        0,cmd::confirm_calling_completion_command::relation,0,0x1CAFD0,0x1ED7D20,0x1ED7C70,0x48014824E1158B48ULL,0x83485708245C8948ULL,0x28B928EC8348ULL},
};
inline constexpr const Binding* Find(std::string_view action){
    for(const auto& binding:Profiles)if(action==binding.action)return &binding;
    return nullptr;
}
inline constexpr bool Match(std::string_view action){return Find(action)!=nullptr;}
inline bool Profile(Ptr base,std::string_view action) noexcept {
    const auto* p=Find(action);
    if(!base||!p)return false;
    const auto table=base+p->table;
    const auto token=Pointer(table+0x50);
    Id id{};
    if((p->name||p->titles()) && (Pointer(base+sdk::fn::CString_Assign)!=0x6C894810245C8948ULL ||
        Pointer(base+0x174314)!=0x798D481028798348ULL||Pointer(base+0x1743C1)!=0xC38B4850246C8B48ULL))return false;
    return Pointer(table)==base+p->destroy && Pointer(table+0x40)==base+p->check &&
        Pointer(table+0x48)==base+p->run && token && (Pointer(token)&0xFF)==0xB8 &&
        Read(token+1,id) && id==p->spec.token && Pointer(base+p->spec.factory_rva)==p->factoryBytes &&
        Pointer(base+p->check)==p->checkBytes && m56::effects::entry(base,p->run,p->bytes);
}
inline Id Number(const J& args,const char* field){
    const auto it=args.find(field);
    return it!=args.end()&&it->is_number_integer()&&*it>=0&&*it<InvalidId?it->get<Id>():InvalidId;
}
inline bool Text(const J& value){
    if(!value.is_string())return false;
    const auto& text=value.get_ref<const std::string&>();
    return !text.empty() && text.size()<=4096 && text.find_first_not_of(" \t\r\n")!=std::string::npos &&
        std::none_of(text.begin(),text.end(),[](unsigned char c){return c<32||c==127;}) && engine::IsUtf8(text);
}
inline const Binding* Parse(const J& args){
    const auto a=args.find("action");
    if(a==args.end()||!a->is_string()||!args.contains("commit")||args.at("commit")!=true)return nullptr;
    const auto p=Find(a->get_ref<const std::string&>());
    if(!p)return nullptr;
    std::size_t count=2;
    if(p->key){++count;if(Number(args,p->key)==InvalidId)return nullptr;}
    if(p->mega()){
        const auto field=p->module()?"module_key":"overclock_key";
        ++count;
        if(!args.contains(field)||!Text(args.at(field)))return nullptr;
        if(p->module()){++count;if(Number(args,"slot_index")>=INT32_MAX)return nullptr;}
    }
    if(p->membership()){++count;if(Number(args,"system_id")==InvalidId)return nullptr;}
    if(p->op==Op::Relocate){++count;if(Number(args,"planet_id")==InvalidId)return nullptr;}
    if(p->setting()){++count;if(!args.contains("enabled")||!args.at("enabled").is_boolean())return nullptr;}
    if(p->name){++count;if(!args.contains("name")||!Text(args.at("name")))return nullptr;}
    if(p->op==Op::Pending&&args.contains("designation_key")){++count;if(!Text(args.at("designation_key")))return nullptr;}
    if(p->op==Op::Unlock){++count;if(!args.contains("position_key")||!Text(args.at("position_key")))return nullptr;}
    if(p->titles()){
        for(const auto field:{"male","female"}){++count;if(!args.contains(field)||!Text(args.at(field)))return nullptr;}
        if(p->op==Op::RulerTitles){++count;if(!args.contains("heir")||!args.at("heir").is_boolean())return nullptr;}
    }
    if(p->op==Op::Accord){++count;if(Number(args,"active_accord")>=INT32_MAX)return nullptr;}
    if(p->op==Op::RejectCalling){++count;if(!args.contains("calling_key")||!Text(args.at("calling_key")))return nullptr;}
    if(p->op==Op::ConfirmCalling){
        count+=2;
        if(Number(args,"completion_id")==InvalidId||Number(args,"completion_key_id")==InvalidId)return nullptr;
    }
    if(p->op==Op::FactionAction){++count;if(!args.contains("action_key")||!Text(args.at("action_key")))return nullptr;}
    return args.size()==count?p:nullptr;
}
inline bool Is(Ptr field,Id expected){
    Id id{};
    return field&&Read(field,id)&&id==expected;
}
inline Ptr OwnSector(Ptr base,Id country,Id ref){
    const auto sector=Resolve(base,db::CSector,rt::CSector_id,ref);
    return sector && Is(sector+ent::CSector::owner,country)?sector:0;
}
inline Ptr OwnShip(Ptr base,Id country,Id ref,bool colonyShip=false){
    const auto ship=Resolve(base,db::CShip,rt::CShip_id,ref);
    Id fleet{};
    if(!ship||!Read(ship+ent::CShip::fleet,fleet)||!authority::OwnFleet(base,country,fleet))return 0;
    if(colonyShip){
        const auto parent=Resolve(base,db::CFleet,rt::CFleet_id,fleet);
        Byte cls{};
        if(!parent||!Read(parent+ent::CFleet::ship_class,cls)||cls!=action_orders::ColonizerClass ||
            action_orders::ColonizingSpecies(base,ship)==InvalidId)return 0;
    }
    return ship;
}
// 1ED8FB5 writes ideology token 46D9 from +24. 69F6C0..69F753 checks
// both the owning country and its active ideology module. The native check
// additionally enforces the DLC, definition flag and game predicates.
inline Ptr OwnIdeology(Ptr base,Ptr actor,Id country,Id& ref){
    const auto module=Pointer(actor+0x2F88);
    std::uint64_t mask{};
    if(!module||!Read(base+0x3350420,mask)||!(mask&(1ULL<<35))||
       Pointer(module+0x10)!=actor||!Read(module+0x20,ref))return 0;
    const auto ideology=Resolve(base,0x335A390,8,ref);
    Byte killed{};
    return ideology&&Is(ideology+0x24,country)&&Read(ideology+0x318,killed)&&!killed?ideology:0;
}
inline auto Networks(Ptr actor){
    return sectors::Refs(actor+ent::CCountryWaystationNetworkManager::waystation_networks+rt::CPdxArray_data);
}
inline Ptr NameField(Ptr base,Ptr actor,Id country,Op op,Id target){
    auto owned=[&](Ptr object,Ptr owner,Ptr field)->Ptr{
        return object&&Is(object+owner,country)?object+field:0;
    };
    switch(op){
    case Op::Country:return actor+ent::CCountry::name;
    case Op::Planet:return owned(Resolve(base,db::CPlanet,rt::CPlanet_id,target),ent::CPlanet::owner,ent::CPlanet::name);
    case Op::Fleet:{
        const auto f=Resolve(base,db::CFleet,rt::CFleet_id,target);
        return f&&authority::OwnFleet(base,country,target)?f+ent::CFleet::name:0;
    }
    case Op::Ship:{
        const auto s=OwnShip(base,country,target);
        return s?s+ent::CShip::name:0;
    }
    case Op::Army:return owned(Resolve(base,db::CArmy,rt::CArmy_id,target),ent::CArmy::owner,ent::CArmy::name);
    // 996155..99615D copies SLeaderName::full_names to CLeader+38.
    case Op::Leader:return owned(Resolve(base,db::CLeader,rt::CLeader_id,target),ent::CLeader::country,
        ent::CLeader::name+ent::SLeaderName::full_names);
    case Op::Faction:return owned(Resolve(base,db::CPopFaction,rt::CPopFaction_id,target),ent::CPopFaction::country,ent::CPopFaction::name);
    case Op::Sector:return owned(Resolve(base,db::CSector,rt::CSector_id,target),ent::CSector::owner,ent::CSector::name);
    case Op::System:return owned(Resolve(base,db::CGalacticObject,rt::CGalacticObject_id,target),
        rt::CGalacticObject_owner,ent::CGalacticObject::name);
    case Op::Network:{
        const auto ids=Networks(actor);
        if(!ids||std::find(ids->begin(),ids->end(),target)==ids->end())return 0;
        const auto network=Resolve(base,db::CWaystationNetwork,rt::CWaystationNetwork_id,target);
        return network?network+ent::CWaystationNetwork::name:0;
    }
    case Op::Ideology:{
        Id ref{};
        const auto obj=OwnIdeology(base,actor,country,ref);
        return obj&&ref==target?obj+0x288:0;
    }
    default:return 0;
    }
}

// 795B06..795B3C debits the dynamically configured resource at db+A0.
// Quote and receipt use exact fixed point units. Never infer payment from
// a successful capital change, or a free move from an unavailable quote.
inline J CapitalCost(Ptr base){
    const auto dbAddress=Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto resource=dbAddress?Pointer(dbAddress+0xA0):0;
    std::int64_t raw{};
    if(!resource||!Read(base+0x33972F0,raw)||raw<0)return nullptr;
    const auto key=engine::DefinitionKey(resource);
    if(key.empty())return nullptr;
    return J{{key,std::to_string(raw)}};
}
// 80120F installs an election at CCountry+1DC0. 78EECD..78EF8F
// permits a manual selection only for type 1. Other modes share the
// support vectors; they have no selectable-candidate array at +58.
inline constexpr Ptr Election=ent::CCountry::next_election+4;
static_assert(Election==0x1DC0);
inline bool ElectionKind(Ptr base,Ptr election,Id& kind){
    return election&&Read(election+0x10,kind)&&
        ((kind==1&&Pointer(election)==base+0x25B6308)||(kind==2&&Pointer(election)==base+0x258C428));
}
// 78F17B..78F1EE increments support at the matching leader index, or
// appends both a leader and an initial count of one. Missing is not zero
// when the two native arrays disagree.
inline std::optional<Id> Support(Ptr election,Id target,J* rows=nullptr){
    const auto leaders=sectors::Refs(election+0x28),counts=sectors::Refs(election+0x40);
    if(!leaders||!counts||leaders->size()!=counts->size())return {};
    Id previous=0;
    for(std::size_t i=0;i<leaders->size();++i){
        const auto leader=leaders->at(i),value=counts->at(i);
        if(leader==InvalidId||!value||value>=INT32_MAX)return {};
        if(leader==target){
            if(previous)return {};
            previous=value;
        }
        if(rows)rows->push_back({{"leader_id",leader},{"support_count",value}});
    }
    return previous;
}
inline J ElectionDetails(Ptr base,Ptr actor){
    Ptr election{};
    if(!Read(actor+Election,election))return nullptr;
    if(!election)return J{{"active",false}};
    Id kind{};
    if(!ElectionKind(base,election,kind))return nullptr;
    J info={{"active",true},{"kind",kind},{"manual_selection",kind==1}};
    J rows=J::array();
    if(Support(election,InvalidId,&rows))info["support"]=std::move(rows);
    if(kind==1){
        const auto ids=sectors::Refs(election+ent::COligarchicElection::candidates+rt::CPdxArray_data);
        if(ids)info["candidate_leader_ids"]=*ids;
        Id ruler{};
        if(Read(actor+ent::CCountry::ruler,ruler)&&ruler!=InvalidId)info["incumbent_leader_id"]=ruler;
    }
    return info;
}
// Exact production payment calls at 794E46 and 78F0F4. The former uses
// the government type, the latter the individual candidate. Both debit
// the resource selected at CStrategicResourceDatabase+E8.
inline bool ElectionPrice(Ptr base,Ptr actor,Ptr leader,std::int64_t& raw) noexcept {
    using Quote=std::int64_t*(*)(Ptr,std::int64_t*,Ptr);
    __try {
        const auto government=Pointer(actor+ent::CCountry::government);
        const auto definition=government?Pointer(government+8):0;
        const auto dbPtr=Pointer(base+0x3357A00);
        if(!leader&&(!definition||!dbPtr))return false;
        if(Pointer(base+0x7CE4B0)!=0x83485708245C8948ULL||Pointer(base+0x63B4F0)!=0x74894808245C8948ULL||
            Pointer(base+0x78F0F4)!=0x8F8B480003F3B7E8ULL||Pointer(base+0x794E46)!=0x8F8B48FFEA66A5E8ULL)return false;
        if(leader)return reinterpret_cast<Quote>(base+0x7CE4B0)(actor,&raw,leader)==&raw&&raw>=0;
        reinterpret_cast<Quote>(base+0x63B4F0)(dbPtr,&raw,definition);
        return raw>=0;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
inline J ElectionCost(Ptr base,Ptr actor,Ptr leader){
    const auto resources=Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto resource=resources?Pointer(resources+0xE8):0;
    std::int64_t raw=-1;
    if(!resource||!ElectionPrice(base,actor,leader,raw))return nullptr;
    const auto key=engine::DefinitionKey(resource);
    return key.empty()?J(nullptr):J{{key,std::to_string(raw)}};
}
// 78D92C..78D93B resolves the serialized key against the councilor
// type database. 78D7DF and 78D864 append the type and the new seat id
// to separate arrays. Successful receipt requires a new owned seat.
inline Ptr CouncilType(Ptr base,std::string_view key,J* keys=nullptr){
    const auto dbAddress=Pointer(base+sdk::glob::TGameDatabase_CGovernmentCouncilorTypeDatabase_pInstance);
    const auto defs=dbAddress?Pointer(dbAddress+rt::TGameDatabase_items):0;
    Ptr result{};
    Id count{};
    if(!defs||!Read(dbAddress+rt::TGameDatabase_count,count)||count>65536)return 0;
    for(Id i=0;i<count;++i){
        const auto def=Pointer(defs+sizeof(Ptr)*i);
        const auto name=engine::DefinitionKey(def);
        if(name.empty())continue;
        if(keys)keys->push_back(name);
        if(name!=key)continue;
        if(result)return 0;
        result=def;
    }
    return result;
}
// 801D70 writes separate ruler/heir CPersistentName pairs. Council
// titles are type-specific CStrings in a country array (8018B0, 845A88).
inline Ptr Ruler(Ptr actor,bool heir){return actor+(heir?0x1C90:0x1C38);}
inline Ptr SeatType(Ptr base,Id country,Id seatId){
    const auto seat=Resolve(base,db::CCouncilPosition,rt::CCouncilPosition_id,seatId);
    return seat&&Is(seat+ent::CCouncilPosition::country,country)?Pointer(seat+ent::CCouncilPosition::type):0;
}
inline J CouncilTitles(Ptr actor){
    J result=J::object();
    const auto entries=Pointer(actor+0x1DA0);
    Id count{};
    if(!Read(actor+0x1DAC,count)||count>65536||(count&&!entries))return nullptr;
    for(Id i=0;i<count;++i){
        const auto entry=entries+i*0x98;
        const auto key=engine::String(entry+0x18);
        if(key.empty()||result.contains(key))return nullptr;
        result[key]={{"male",engine::String(entry+0x48)},{"female",engine::String(entry+0x78)}};
    }
    return result;
}
inline bool Literal(Ptr field,const std::string& text);
inline bool TitleMatch(Ptr actor,Ptr type,const J& args){
    if(type){
        const auto names=CouncilTitles(actor);
        const auto key=engine::DefinitionKey(type);
        return names.contains(key)&&names.at(key).at("male")==args.at("male")&&names.at(key).at("female")==args.at("female");
    }
    const auto start=Ruler(actor,args.at("heir").get<bool>());
    return Literal(start,args.at("male").get_ref<const std::string&>())&&
           Literal(start+0xB0,args.at("female").get_ref<const std::string&>());
}
// 761130..761157 indexes the faction type's action pointer vector.
// 761634..76164D emits the selected script key from the action at +28.
// Use exact keys on the wire so a changed local definition order can never
// silently select another action. The actual native command stores an index.
inline std::optional<std::vector<std::string>> FactionKeys(Ptr base,Id country,Id ref){
    const auto faction=Resolve(base,db::CPopFaction,rt::CPopFaction_id,ref);
    if(!faction||!Is(faction+ent::CPopFaction::country,country))return {};
    const auto type=Pointer(faction+ent::CPopFaction::type);
    const auto defs=type?Pointer(type+0x588):0;
    Id n{};
    if(!type||!Read(type+0x594,n)||n>65536||(n&&!defs))return {};
    std::vector<std::string> keys;
    keys.reserve(n);
    for(Id i=0;i<n;++i){
        const auto def=Pointer(defs+i*sizeof(Ptr));
        if(!def)return {};
        auto key=engine::String(def+0x28);
        if(key.empty())return {};
        keys.push_back(std::move(key));
    }
    return keys;
}
// Both 7611D6 (validation) and 761569 -> 7C5370 -> 8E1B00 (debit)
// consume the definition's resource table before the scripted effect.
inline J FactionCost(Ptr base,Ptr faction,Id index){
    if(!faction||Pointer(base+0x761569)!=0xE800000350978D48ULL||
       Pointer(base+0x761570)!=0xD38B4800063DFBE8ULL||Pointer(base+0x7C53AF)!=0xCCCCCC0011C74CE9ULL)return nullptr;
    const auto type=Pointer(faction+ent::CPopFaction::type);
    const auto actions=type?Pointer(type+0x588):0;
    Id n{};
    if(!actions||!Read(type+0x594,n)||index>=n)return nullptr;
    const auto action=Pointer(actions+sizeof(Ptr)*index);
    const auto table=action?Pointer(action+0x350):0;
    const auto entries=table?Pointer(table):0;
    diplomatic_terms::Registry resources;
    if(!entries||!resources.Open(base)||!Is(table+12,resources.count))return nullptr;
    J raw=J::object();
    for(Id i=0;i<resources.count;++i){
        std::int64_t amount{};
        if(!Read(entries+sizeof(amount)*i,amount)||amount<0)return nullptr;
        if(!amount)continue;
        const auto key=resources.Name(i);
        if(key.empty()||raw.contains(key))return nullptr;
        raw[key]=std::to_string(amount);
    }
    return resources.Stable()?raw:J(nullptr);
}
inline Id FactionIndex(Ptr base,Id country,Id id,const J& args){
    const auto keys=FactionKeys(base,country,id);
    if(!keys)return InvalidId;
    const auto& key=args.at("action_key").get_ref<const std::string&>();
    const auto entry=std::find(keys->begin(),keys->end(),key);
    if(entry==keys->end()||std::find(entry+1,keys->end(),key)!=keys->end())return InvalidId;
    return static_cast<Id>(entry-keys->begin());
}
// 1ED7A43 checks the signed index. 6B13CA..6B13E5 stamps the exact
// execution date into the chosen active accord, after applying the effect.
inline Ptr Accord(Ptr base,Id country,Id relation,Id index){
    const auto obj=Resolve(base,db::CPatronRelation,rt::CPatronRelation_id,relation);
    Id n{};
    if(!obj||!Is(obj+ent::CPatronRelation::owner,country)||!Read(obj+0x17C,n)||index>=n||n>65536)return 0;
    const auto list=Pointer(obj+0x170);
    return list?list+index*16:0;
}
// 1ED757A rejects the current calling through 6ADA10(false). This clears
// +E8 to the null definition and may immediately draw a replacement.
// 1ED7C70 instead acknowledges just the first completed notification. It
// shifts 0x20-byte entries from +150, independent of the active objective.
struct PatronQueue {
    Ptr relation{},objective{};
    Id started{},tier{},count{},completion=InvalidId,definition=InvalidId,completedTier{};
    std::int64_t attunement{};
    std::string key;
    bool completed{};
    bool load(Ptr base,Id country,Id id){
        relation=Resolve(base,db::CPatronRelation,rt::CPatronRelation_id,id);
        if(!relation||!Is(relation+ent::CPatronRelation::owner,country))return false;
        const auto active=relation+ent::CPatronRelation::calling;
        const auto empty=Pointer(base+0x3359920);
        if(!empty||!Read(active+ent::CPatronCalling::patron_objective,objective)||
           !Read(relation+0x15C,count)||count>65536)return false;
        if(objective&&objective!=empty){
            Byte flag{};
            key=engine::DefinitionKey(objective);
            if(key.empty()||!Read(active+ent::CPatronCalling::calling_start_date,started)||
               !Read(active+ent::CPatronCalling::tier,tier)||!Read(active+ent::CPatronCalling::completed,flag)||flag>1)return false;
            completed=flag!=0;
        }
        if(!count)return true;
        // Serializer 6B2D90 and shift 1ED7CE2 use entry-relative offsets.
        const auto head=Pointer(relation+0x150);
        return head&&Read(head+8,completion)&&completion!=InvalidId&&Read(head+12,definition)&&definition!=InvalidId&&
            Read(head+0x10,completedTier)&&Read(head+0x18,attunement);
    }
    // 5EDA80 checks the cached tier and shape. 5EDB20..5EDBB9
    // indexes each live progress counter by its local definition id.
    J counters() const {
        const auto active=relation+ent::CPatronRelation::calling;
        const auto cached=Pointer(active+0x30),values=Pointer(active+0x20);
        Id n{};
        if(!cached||!Read(active+0x2C,n)||n>4096||!Is(cached+0x1C,n))return nullptr;
        const auto list=Pointer(cached+0x10);
        if(n&&(!values||!list))return nullptr;
        J rows=J::array();
        for(Id i=0;i<n;++i){
            const auto item=Pointer(list+i*sizeof(Ptr));
            const auto name=engine::DefinitionKey(item);
            Id index{};
            std::int32_t current{},maximum{};
            if(name.empty()||!Read(item+8,index)||index>=n||!Read(item+0x40,maximum)||
               !Read(values+index*sizeof(current),current))return nullptr;
            rows.push_back({{"key",name},{"current",current},{"maximum",maximum}});
        }
        return rows;
    }
    bool identify(Op op,J& args) const {
        if(op==Op::RejectCalling){
            if(key.empty()||completed)return false;
            args["calling_key"]=key;
        }else{
            if(!count)return false;
            // 6ADB17 increments the id per definition. Adjacent entries
            // can have the same count for two different callings.
            args["completion_id"]=completion;
            args["completion_key_id"]=definition;
        }
        return true;
    }
};
inline J Associations(Ptr base,Id country,bool patrons){
    const auto dbRva=patrons?db::CPatronRelation:db::CPopFaction;
    const auto idOffset=patrons?rt::CPatronRelation_id:rt::CPopFaction_id;
    const auto owner=patrons?ent::CPatronRelation::owner:ent::CPopFaction::country;
    const auto table=engine::OpenReferenceTable(base,dbRva);
    if(!table.slots||table.capacity>65536)return nullptr;
    J rows=J::array();
    for(Id i=0;i<table.capacity;++i){
        const auto obj=table.At(i);
        Id ref{};
        if(!obj||!Is(obj+owner,country))continue;
        if(!Read(obj+idOffset,ref)||Resolve(base,dbRva,idOffset,ref)!=obj)return nullptr;
        if(patrons){
            Id n{};
            if(!Read(obj+0x17C,n)||n>65536)return nullptr;
            PatronQueue q;
            const auto ready=q.load(base,country,ref);
            if(!n&&(!ready||(q.key.empty()&&!q.count)))continue;
            J slots=J::array();
            for(Id slot=0;slot<n;++slot){
                const auto record=Accord(base,country,ref,slot);
                Id hours{};
                if(!record||!Read(record+8,hours))return nullptr;
                slots.push_back({{"active_accord",slot},{"last_activation_hours",hours}});
            }
            J row={{"relation_id",ref},{"patron_key",engine::DefinitionKey(Pointer(obj+ent::CPatronRelation::patron))},
                {"accords",std::move(slots)},{"callings_readable",ready}};
            if(ready&&!q.key.empty())
                row["calling"]={{"calling_key",q.key},{"tier",q.tier},{"start_date_hours",q.started},{"completed",q.completed},
                    {"counters",q.counters()}};
            if(ready&&q.count){
                row["next_completion"]={{"completion_id",q.completion},{"completion_key_id",q.definition},{"tier",q.completedTier},
                    {"attunement_raw",std::to_string(q.attunement)},{"pending_completions",q.count}};
                const auto defs=Pointer(base+sdk::glob::TGameDatabase_CPatronCallingTypeDatabase_pInstance);
                const auto entries=defs?Pointer(defs+rt::TGameDatabase_items):0;
                Id total{};
                if(entries&&Read(defs+rt::TGameDatabase_count,total)&&total<=65536&&q.definition<total){
                    const auto entry=Pointer(entries+q.definition*sizeof(Ptr));
                    const auto key=engine::DefinitionKey(entry);
                    if(!key.empty()&&Is(entry+8,q.definition))row["next_completion"]["calling_key"]=key;
                }
            }
            rows.push_back(std::move(row));
        }else{
            auto keys=FactionKeys(base,country,ref);
            rows.push_back({{"faction_id",ref},{"name",engine::PersistentName(base,obj+ent::CPopFaction::name)},
                {"type_key",engine::DefinitionKey(Pointer(obj+ent::CPopFaction::type))},
                {"action_keys",keys?J(*keys):J(nullptr)}});
        }
    }
    return rows;
}
// Crisis progression belongs to this country. 5CDB00 serializes the path
// and unlocked levels. 5CE700 picks its next level by that count. 5CE380
// filters active objectives into +28 rather than exposing every scripted
// possibility. Level advancement is automatic and still checks script
// conditions after the fixed-point balance comparison at 5CDD88.
inline J Crisis(Ptr base,Ptr actor,Id country){
    Ptr state{};
    if(!Read(actor+ent::CCountry::crisis_progression,state))return nullptr;
    if(!state)return {{"active",false}};
    const auto path=Pointer(state+ent::CCrisisProgression::path);
    const auto key=engine::DefinitionKey(path);
    const auto currency=path?engine::String(path+0xC0):std::string{};
    Id n{},total{},eligible{};
    if(key.empty()||currency.empty()||!Read(state+0x24,n)||!Read(path+0x94,total)||n>total||
       total>4096||!Read(state+0x3C,eligible)||eligible>4096)return nullptr;
    const auto levels=Pointer(state+0x18),objectives=Pointer(state+0x30);
    if((n&&!levels)||(eligible&&!objectives))return nullptr;
    J result={{"active",true},{"path_key",key},{"currency_key",currency},{"currency_raw",nullptr},
        {"levels_unlocked",n},{"levels_total",total},{"next_level_key",nullptr},
        {"objective_keys",J::array()}};
    if(n){
        const auto level=engine::DefinitionKey(Pointer(levels+(n-1)*sizeof(Ptr)));
        if(level.empty())return nullptr;
        result["current_level_key"]=level;
    }
    for(Id i=0;i<eligible;++i){
        auto objective=engine::DefinitionKey(Pointer(objectives+i*sizeof(Ptr)));
        if(objective.empty())return nullptr;
        result["objective_keys"].push_back(std::move(objective));
    }
    // 7CDD7D looks up path+0xC0 in the strategic resource registry. Its
    // balance reader 8E27A0 has the same research overrides as charge::Read.
    const auto bank=charge::Read(base,Pointer(base+sdk::glob::g_CurrentGameState),country);
    const auto balance=bank.balances.find(currency);
    if(balance!=bank.balances.end())result["currency_raw"]=std::to_string(balance->get<std::int64_t>());
    if(n<total){
        const auto all=Pointer(path+0x88),next=all?Pointer(all+n*sizeof(Ptr)):0;
        const auto level=engine::DefinitionKey(next);
        std::int32_t required{};
        if(level.empty()||!Read(next+0x80,required))return nullptr;
        const auto raw=std::int64_t(required)*100000;
        result["next_level_key"]=level;
        result["next_currency_required_raw"]=std::to_string(raw);
        if(balance!=bank.balances.end())result["currency_requirement_met"]=balance->get<std::int64_t>()>=raw;
    }
    return result;
}
inline void Availability(Ptr base,Ptr actor,Id country,J& info);
inline J Details(Ptr base,Id country){
    const auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    if(!authority::Actor(base,country,actor))return nullptr;
    Id ideology{},capital{};
    const auto own=OwnIdeology(base,actor,country,ideology);
    J info={{"election",ElectionDetails(base,actor)},{"ideology_id",own?J(ideology):J(nullptr)},{"waystation_networks",nullptr},
        {"move_capital_cost_raw",Profile(base,"move_capital")?CapitalCost(base):J(nullptr)}};
    const auto government=Pointer(actor+ent::CCountry::government);
    int seats{},used{};
    if(government&&Read(government+ent::CGovernment::unlocked_civic_council_slots,seats)&&
       Read(government+0xA4,used)&&used>=0&&seats>=0){
        info["unlocked_civic_slots"]=seats;
        info["filled_civic_slots"]=used;
        if(used<seats){
            J keys=J::array();
            CouncilType(base,"",&keys);
            if(!keys.empty())info["council_position_definitions"]=std::move(keys);
        }
    }
    info["factions"]=Associations(base,country,false);
    info["patron_relations"]=Associations(base,country,true);
    info["crisis_progression"]=Crisis(base,actor,country);
    info["definitions_require_native_validation"]=true;
    Availability(base,actor,country,info);
    // AI governor ratios are read-only. 794AE0 writes an internal controller,
    // with no corresponding game UI command found for an independent player.
    const auto ai=Pointer(actor+0x1FA8);
    Id bits{};
    std::uint64_t robots{},free{};
    if(ai&&Pointer(ai+0x320)==actor&&Is(ai+0x3A0,country)&&Read(ai+0x580,bits)&&
        Read(ai+0x3E8,robots)&&Read(ai+0x3F0,free)&&robots<=100000&&free<=100000)
        info["native_ai_robot_settings"]={{"can_build_robots",bool(bits&0x80)},
            {"robot_colonies_raw",robots},{"robot_colonies_with_free_buildings_raw",free}};
    info["custom_council_titles_by_type"]=CouncilTitles(actor);
    for(bool heir:{false,true}){
        const auto start=Ruler(actor,heir);
        info[heir?"heir_titles":"ruler_titles"]={{"male",engine::String(start+pname::key)},
            {"female",engine::String(start+0xB0+pname::key)}};
    }
    if(own)info["ideology_name"]=engine::PersistentName(base,own+0x288);
    if(Read(actor+ent::CCountry::capital,capital)&&capital!=InvalidId){
        const auto p=construction::ResolveColony(base,country,capital).target;
        if(p.colony)info["capital_planet_id"]=p.planet_id;
    }
    if(const auto ids=Networks(actor)){
        auto rows=J::array();
        for(auto id:*ids){
            const auto obj=Resolve(base,db::CWaystationNetwork,rt::CWaystationNetwork_id,id);
            if(!obj)return info;
            rows.push_back({{"waystation_network_id",id},{"name",engine::PersistentName(base,obj+ent::CWaystationNetwork::name)}});
        }
        info["waystation_networks"]=std::move(rows);
    }
    return info;
}
// Pending colonization uses a definition pointer, serialized by key. The UI
// at 14892B0..1489391 passes (ship, designation, automation) together.
inline Ptr Designation(Ptr base,std::string_view key){
    if(key.empty())return Pointer(base+sdk::glob::TPdxNullObject_CColonyType_pInstance);
    const auto defs=Pointer(base+sdk::glob::TGameDatabase_CColonyTypeDatabase_pInstance);
    const auto items=defs?Pointer(defs+rt::TGameDatabase_items):0;
    Id count{};
    if(!items||!Read(defs+rt::TGameDatabase_count,count)||count>65536)return 0;
    Ptr found{};
    for(Id i=0;i<count;++i){
        const auto item=Pointer(items+sizeof(Ptr)*i);
        if(!item||engine::DefinitionKey(item)!=key)continue;
        if(found)return 0;
        found=item;
    }
    return found;
}
inline bool Literal(Ptr field,const std::string& text){
    Byte flag{};
    return field&&Read(field+pname::literal,flag)&&flag==1&&Is(field+pname::variables,0)&&
        engine::String(field+pname::key)==text;
}
inline bool Decode(Ptr base,Id country,Ptr command,J& out){
    if(!base||!command||country==InvalidId)return false;
    const auto table=Pointer(command);
    const auto p=std::find_if(Profiles.begin(),Profiles.end(),[&](const Binding& x){return table==base+x.table;});
    if(p==Profiles.end()||!Profile(base,p->action)||(p->owner&&!Is(command+p->owner,country)))return false;
    const auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    if(!authority::Actor(base,country,actor))return false;
    J args={{"action",p->action},{"commit",true}};
    Id target=InvalidId;
    if(p->target){
        if(!Read(command+p->target,target)||target==InvalidId)return false;
        args[p->key]=target;
    }
    if(p->planet()){
        Id colony{};
        if(!Read(command+p->colonyField(),colony))return false;
        const auto owner=construction::ResolveColony(base,country,colony).target;
        if(!owner.colony||owner.colony_id!=colony)return false;
        args["planet_id"]=owner.planet_id;
    }
    if(p->name){
        // CChangePlanetNameCommand uses a tagged CColonyCarrier reference.
        // 7812A2 tests +28 for a ship. This action names a planet only.
        Byte tag{};
        if((p->op==Op::Planet&&(!Read(command+0x28,tag)||tag))||
           !NameField(base,actor,country,p->op,target))return false;
        const auto text=engine::String(command+p->name+pname::key);
        if(!Literal(command+p->name,text))return false;
        args["name"]=text;
    }else if(p->mega()){
        const auto object=mega_settings::Owned(base,country,target);
        if(!object)return false;
        Ptr definition{};
        if(p->module()){
            Id slot{};
            if(!Read(command+(p->op==Op::ModuleBuild?0x34:0x24),slot))return false;
            args["slot_index"]=slot;
            if(p->op==Op::ModuleRemove){
                const auto current=mega_settings::Get(base,object,slot);
                if(!current||!current->type)return false;
                definition=current->type;
            }
        }
        if(!definition)definition=Pointer(command+0x28);
        const auto key=engine::DefinitionKey(definition);
        if(key.empty()||(p->op!=Op::ModuleRemove&&mega_settings::Option(object,p->module(),key)!=definition))return false;
        args[p->module()?"module_key":"overclock_key"]=key;
    }else if(p->op==Op::FactionAction){
        Id index{};
        const auto keys=FactionKeys(base,country,target);
        if(!keys||!Read(command+cmd::execute_faction_action_command::action,index)||index>=keys->size())return false;
        args["action_key"]=keys->at(index);
    }else if(p->calling()){
        PatronQueue q;
        if(!q.load(base,country,target)||!q.identify(p->op,args))return false;
    }else if(p->op==Op::Accord){
        Id index{};
        if(!Read(command+cmd::activate_accord_command::active_accord,index)||!Accord(base,country,target,index))return false;
        args["active_accord"]=index;
    }else if(p->op==Op::RulerTitles){
        namespace title=cmd::change_ruler_titles_command;
        const auto heir=sectors::Flag(command,title::heir);
        if(!heir)return false;
        args["heir"]=*heir;
        const auto male=engine::String(command+title::male+pname::key);
        const auto female=engine::String(command+title::female+pname::key);
        if(!Literal(command+title::male,male)||!Literal(command+title::female,female))return false;
        args["male"]=male;
        args["female"]=female;
    }else if(p->op==Op::CouncilTitles){
        namespace title=cmd::change_council_position_titles_command;
        if(!SeatType(base,country,target))return false;
        args["male"]=engine::String(command+title::male);
        args["female"]=engine::String(command+title::female);
    }else if(p->op==Op::Unlock){
        const auto type=Pointer(command+cmd::unlock_council_position_command::council_position);
        const auto key=engine::DefinitionKey(type);
        if(key.empty()||CouncilType(base,key)!=type)return false;
        args["position_key"]=key;
    }else if(p->membership()){
        Id system{};
        if(!Read(command+0x28,system))return false;
        args["system_id"]=system;
    }else if(p->op==Op::Expand){
        const auto value=sectors::Flag(OwnSector(base,country,target),ent::CSector::auto_expand);
        if(!value)return false;
        args["enabled"]=!*value;
    }else if(p->op==Op::Automation){
        const auto enabled=sectors::Flag(command,cmd::set_automated_development_command::automated_development);
        if(!Is(command+cmd::set_automated_development_command::range,0)||!enabled)return false;
        args["enabled"]=*enabled;
    }else if(p->op==Op::Pending){
        if(!OwnShip(base,country,target,true))return false;
        const auto value=Pointer(command+cmd::set_pending_colony_designation_command::designation);
        const auto flag=sectors::Flag(command,cmd::set_pending_colony_designation_command::automation);
        if(!flag||!value)return false;
        if(value!=Designation(base,"")){
            auto key=engine::DefinitionKey(value);
            if(key.empty()||Designation(base,key)!=value)return false;
            args["designation_key"]=std::move(key);
        }
        args["enabled"]=*flag;
    }
    if(!Parse(args))return false;
    out=std::move(args);
    return true;
}

struct State {
    Ptr actor{},object{},colony{},desired{},prior{};
    Id colonyId=InvalidId,previous=InvalidId,date{},slot=InvalidId;
    bool enabled{};
    std::vector<Id> references;
    charge::Snapshot balances;
    J cost=nullptr;
};
inline std::optional<std::vector<Id>> OwnedSectors(Ptr base,Id country){
    const auto table=engine::OpenReferenceTable(base,db::CSector);
    if(!table.slots||table.capacity>65536)return {};
    std::vector<Id> ids;
    for(Id i=0;i<table.capacity;++i){
        const auto sector=table.At(i);
        Id owner{},id{};
        if(!sector)continue;
        if(!Read(sector+ent::CSector::owner,owner))return {};
        if(owner!=country)continue;
        if(!Read(sector+rt::CSector_id,id)||OwnSector(base,country,id)!=sector)return {};
        ids.push_back(id);
    }
    return ids;
}
// BF6B9F passes +28 as a CGalacticObject reference to 970D20; the native
// UI writes the system id at 143DA22/143DABC. A system, including every
// colony there, is the unit of sector membership.
inline std::optional<bool> Member(Ptr base,Ptr sector,Id country,Id system){
    const auto obj=Resolve(base,db::CGalacticObject,rt::CGalacticObject_id,system);
    if(!sector||!obj||!Is(obj+rt::CGalacticObject_owner,country))return {};
    auto ids=sectors::Refs(sector+ent::CSector::systems+rt::CPdxArray_data);
    if(!ids)return {};
    return std::find(ids->begin(),ids->end(),system)!=ids->end();
}
inline std::optional<State> Before(Ptr base,Id country,const Binding& p,const J& args,J* failure){
    auto reject=[&](const char* reason)->std::optional<State>{
        if(failure)(*failure)["reason"]=reason;
        return {};
    };
    State s;
    s.actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
    if(!authority::Actor(base,country,s.actor))return reject("actor_unavailable");
    const Id target=p.key?Number(args,p.key):InvalidId;
    if(p.name){
        s.object=NameField(base,s.actor,country,p.op,target);
        if(!s.object)return reject("rename_target_missing_or_not_owned");
        if(Literal(s.object,args.at("name").get_ref<const std::string&>()))return reject("already_selected");
        return s;
    }
    if(p.planet()){
        const auto colony=construction::ResolvePlanet(base,country,Number(args,"planet_id")).target;
        if(!colony.colony||colony.colony_id==InvalidId)return reject("colony_not_owned");
        s.colony=colony.colony;
        s.colonyId=colony.colony_id;
    }
    if(p.mega()){
        s.object=mega_settings::Owned(base,country,target);
        if(!s.object)return reject("megastructure_not_owned");
        const auto& key=args.at(p.module()?"module_key":"overclock_key").get_ref<const std::string&>();
        const auto world=Pointer(base+sdk::glob::g_CurrentGameState);
        if(p.op!=Op::ModuleRemove){
            s.desired=mega_settings::Option(s.object,p.module(),key);
            if(!s.desired)return reject("unsupported_megastructure_option");
        }
        if(p.module()){
            s.slot=Number(args,"slot_index");
            const auto current=mega_settings::Get(base,s.object,s.slot);
            if(!current)return reject("module_slot_unreadable");
            if(p.op==Op::ModuleBuild){
                const auto capacity=mega_settings::Capacity(base,s.object);
                if(!capacity||s.slot>=*capacity)return reject("module_slot_locked");
                if(current->type)return reject("module_slot_occupied");
                if(!world||!Read(world+rt::CGameState_date_hours,s.date))return reject("game_date_unavailable");
            }else if(!current->type||engine::DefinitionKey(current->type)!=key){
                return reject("module_missing_or_replaced");
            }else{
                s.cost=current->active?J::object():mega_settings::Price(base,s.object,current->type,true);
            }
        }else if(Pointer(s.object+ent::CMegaStructure::overclock_type)==s.desired){
            return reject("already_selected");
        }
        if(p.op!=Op::ModuleRemove)s.cost=mega_settings::Price(base,s.object,s.desired,p.module());
        s.balances=charge::Read(base,world,country);
    }else if(p.calling()){
        PatronQueue q;
        auto current=args;
        if(!q.load(base,country,target)||!q.identify(p.op,current)||args!=current)
            return reject("patron_calling_changed");
        s.object=q.relation;s.prior=q.objective;s.date=q.started;s.previous=q.count;
    }else if(p.op==Op::Accord||p.op==Op::FactionAction){
        if(p.op==Op::Accord){
            s.object=Accord(base,country,target,Number(args,"active_accord"));
            if(!s.object||!Read(s.object+8,s.previous))return reject("accord_not_owned_or_not_unlocked");
        }else{
            s.previous=FactionIndex(base,country,target,args);
            if(s.previous==InvalidId)return reject("faction_action_not_owned_or_ambiguous");
            s.object=Resolve(base,db::CPopFaction,rt::CPopFaction_id,target);
            s.cost=FactionCost(base,s.object,s.previous);
        }
        s.balances=charge::Read(base,Pointer(base+sdk::glob::g_CurrentGameState),country);
    }else if(p.titles()){
        if(p.op==Op::CouncilTitles){
            s.object=SeatType(base,country,target);
            if(!s.object)return reject("council_position_not_owned");
        }
        if(TitleMatch(s.actor,s.object,args))return reject("already_selected");
    }else if(p.op==Op::Unlock){
        s.object=Pointer(s.actor+ent::CCountry::government);
        if(!s.object)return reject("government_not_found");
        s.desired=CouncilType(base,args.at("position_key").get_ref<const std::string&>());
        if(!s.desired)return reject("council_position_unknown_or_ambiguous");
        auto ids=sectors::Refs(s.object+ent::CGovernment::council_positions);
        if(!ids)return reject("council_positions_unreadable");
        s.references=std::move(*ids);
    }else if(p.election()){
        if(!Read(s.actor+Election,s.object))return reject("election_state_unreadable");
        Id kind{};
        if(p.op==Op::Emergency){
            if(s.object)return reject("election_already_active");
        }else{
            if(!ElectionKind(base,s.object,kind))return reject("no_active_election");
            const auto leader=Resolve(base,db::CLeader,rt::CLeader_id,target);
            if(!leader||!Is(leader+ent::CLeader::country,country))return reject("candidate_not_owned");
            if(p.op==Op::Elect){
                if(kind!=1)return reject("manual_selection_unavailable");
                return s;
            }
            const auto n=Support(s.object,target);
            if(!n)return reject("election_support_unreadable");
            s.previous=*n;
            s.desired=leader;
        }
        s.cost=ElectionCost(base,s.actor,s.desired);
        s.balances=charge::Read(base,Pointer(base+sdk::glob::g_CurrentGameState),country);
    }else if(p.op==Op::Automation){
        const auto flag=sectors::Flag(s.colony,sectors::Automation);
        if(!flag)return reject("automation_state_unreadable");
        s.enabled=*flag;
        if(s.enabled==args.at("enabled"))return reject("already_selected");
    }else if(p.op==Op::Pending){
        s.object=OwnShip(base,country,target,true);
        if(!s.object)return reject("owned_colony_ship_required");
        const auto data=Pointer(s.object+ent::CShip::colonization_data);
        const auto flag=sectors::Flag(data,ent::SColonizationData::automation);
        if(!flag||!(s.prior=Pointer(data+ent::SColonizationData::designation)))return reject("pending_designation_unreadable");
        s.enabled=*flag;
        s.desired=Designation(base,args.value("designation_key",""));
        if(!s.desired)return reject("designation_missing_or_ambiguous");
        if(s.desired==s.prior&&s.enabled==args.at("enabled"))return reject("already_selected");
    }else if(p.op==Op::Capital){
        if(!Read(s.actor+ent::CCountry::capital,s.previous))return reject("capital_unreadable");
        if(s.previous==s.colonyId)return reject("already_selected");
        s.cost=CapitalCost(base);
        s.balances=charge::Read(base,Pointer(base+sdk::glob::g_CurrentGameState),country);
    }else if(p.op==Op::Create){
        auto ids=OwnedSectors(base,country);
        if(!ids)return reject("sector_list_unreadable");
        s.references=std::move(*ids);
    }else{
        s.object=OwnSector(base,country,target);
        if(!s.object)return reject("sector_not_owned");
        if(p.op==Op::Expand){
            const auto flag=sectors::Flag(s.object,ent::CSector::auto_expand);
            if(!flag)return reject("sector_auto_expand_unreadable");
            s.enabled=*flag;
            if(s.enabled==args.at("enabled"))return reject("already_selected");
        }else if(p.op==Op::Relocate){
            if(!Read(s.object+ent::CSector::local_capital,s.previous))return reject("sector_capital_unreadable");
            if(s.previous==s.colonyId)return reject("already_selected");
        }else if(p.membership()){
            const auto member=Member(base,s.object,country,Number(args,"system_id"));
            if(!member)return reject("sector_membership_unavailable");
            if(*member==(p.op==Op::Add))return reject("already_selected");
        }
    }
    return s;
}
// A fresh command is the only writable object. Its destructor is the native
// deleting destructor. Once handed to the paired transport we relinquish it.
struct Command {
    Ptr base{},value{};
    const Binding* binding() const noexcept {
        const auto table=value?Pointer(value):0;
        for(const auto& p:Profiles)if(table==base+p.table)return &p;
        return nullptr;
    }
    ~Command() noexcept {
        const auto p=binding();
        if(!p)return;
        __try {reinterpret_cast<void(*)(Ptr,unsigned)>(base+p->destroy)(value,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool run() const noexcept {
        const auto p=binding();
        if(!p)return false;
        __try {reinterpret_cast<void(*)(Ptr)>(base+p->run)(value);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    int valid(const Binding& p,void* reason) const noexcept {
        __try {return reinterpret_cast<bool(*)(Ptr,void*)>(base+p.check)(value,reason)?1:0;}
        __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool putId(Byte offset,Id id) noexcept {
        if(!offset||id==InvalidId||!Is(value+offset,InvalidId))return false;
        __try {*reinterpret_cast<Id*>(value+offset)=id;return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool assign(Ptr address,const std::string& text,bool persistent) noexcept {
        using Assign=Ptr(*)(Ptr,const char*,std::size_t);
        const auto str=address+(persistent?pname::key:0)-rt::CString_text;
        __try {
            if(persistent&&!Is(address+pname::variables,0))return false;
            if(reinterpret_cast<Assign>(base+sdk::fn::CString_Assign)(str,text.c_str(),text.size())!=str)return false;
            if(persistent)*reinterpret_cast<Byte*>(address+pname::literal)=1;
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool fillNames(const Binding& p,const J& args) noexcept {
        if(p.name)return assign(value+p.name,args.at("name").get_ref<const std::string&>(),true);
        if(!p.titles())return true;
        const auto& male=args.at("male").get_ref<const std::string&>();
        const auto& female=args.at("female").get_ref<const std::string&>();
        if(p.op==Op::CouncilTitles){
            namespace title=cmd::change_council_position_titles_command;
            return assign(value+title::male,male,false)&&assign(value+title::female,female,false);
        }
        namespace title=cmd::change_ruler_titles_command;
        return assign(value+title::male,male,true)&&assign(value+title::female,female,true);
    }
    bool make(const Binding& p,const State& state,Id country,Id target,Id system,bool enabled,
              bool heir) noexcept {
        __try {
            value=reinterpret_cast<Ptr(*)()>(base+p.spec.factory_rva)();
            if(!value||Pointer(value)!=base+p.table||(p.owner&&!putId(p.owner,country)))return false;
            if(p.planet()&&!putId(p.colonyField(),state.colonyId))return false;
            if(p.target&&(!p.planet()||p.op==Op::Relocate)&&!putId(p.target,target))return false;
            if(p.membership()&&!putId(0x28,system))return false;
            if(p.op==Op::Overclock){
                *reinterpret_cast<Ptr*>(value+cmd::overclock_megastructure_command::type)=state.desired;
            }else if(p.op==Op::ModuleBuild){
                // UI 17650DD..17650F1. Date is observed, never supplied by the client.
                if(!putId(0x34,state.slot))return false;
                *reinterpret_cast<Ptr*>(value+0x28)=state.desired;
                *reinterpret_cast<Id*>(value+0x30)=state.date;
            }else if(p.op==Op::ModuleRemove){
                if(!putId(0x24,state.slot))return false;
            }else if(p.op==Op::FactionAction){
                if(!putId(cmd::execute_faction_action_command::action,state.previous))return false;
            }else if(p.op==Op::Accord){
                *reinterpret_cast<Id*>(value+cmd::activate_accord_command::active_accord)=system;
            }else if(p.op==Op::RulerTitles){
                *reinterpret_cast<Byte*>(value+cmd::change_ruler_titles_command::heir)=heir;
            }else if(p.op==Op::Unlock){
                *reinterpret_cast<Ptr*>(value+cmd::unlock_council_position_command::council_position)=state.desired;
            }else if(p.op==Op::Automation){
                *reinterpret_cast<Byte*>(value+cmd::set_automated_development_command::automated_development)=enabled;
            }else if(p.op==Op::Pending){
                *reinterpret_cast<Ptr*>(value+cmd::set_pending_colony_designation_command::designation)=state.desired;
                *reinterpret_cast<Byte*>(value+cmd::set_pending_colony_designation_command::automation)=enabled;
            }
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
inline std::optional<State> Capture(Ptr base,Id country,const J& args){
    const auto p=Parse(args);
    if(!p||!Profile(base,p->action))return {};
    auto state=Before(base,country,*p,args,nullptr);
    // A queued MP action can become ineligible between posting and its
    // shared execution step. Check again before claiming a transition.
    if(state&&(p->op==Op::FactionAction||p->calling())){
        Command probe{base};
        if(!probe.make(*p,*state,country,Number(args,p->key),0,false,false)||probe.valid(*p,nullptr)!=1)return {};
    }
    return state;
}
// 78F551..78F5A5 builds a transient array of (leader, weight) pairs.
// The candidate set includes eligible newcomers without support history.
// Reuse that exact source rather than testing every leader in the galaxy.
struct CandidateList {
    Ptr table{},data{};
    Id capacity{},count{};
    bool fill(Ptr base,Ptr government) noexcept {
        static_assert(sizeof(CandidateList)==0x18);
        if(!government||Pointer(base+0x6F7160)!=0x74894808245C8948ULL||
           Pointer(base+0x78F56F)!=0xD48B41FFF67BECE8ULL||
           Pointer(base+0x24E8198)!=base+0x16AC10||
           Pointer(base+0x21ECDDC)!=0xCCCCCCFFB3FF2FE9ULL)return false;
        __try {
            table=base+0x24E8198;
            reinterpret_cast<void(*)(Ptr,CandidateList*)>(base+0x6F7160)(government,this);
            return table==base+0x24E8198&&count<=capacity&&count<=65536&&(!count||data);
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    ~CandidateList() noexcept {
        // 78F6F1..78F701 releases the data, not the on-stack array.
        __try {if(data&&table)reinterpret_cast<void(*)(Ptr)>(table-0x24E8198+0x21ECDDC)(data);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
};
inline bool Check(Ptr base,const Binding& p,const Command& probe,J& out){
    const auto valid=probe.valid(p,nullptr);
    out["native_valid"]=valid<0?J(nullptr):J(valid!=0);
    if(valid==1)return true;
    out["reason"]=valid==0?"native_civic_action_rejected":"native_validation_unavailable";
    if(!valid){
        design_reason::NativeText reason(base);
        if(auto text=reason.output()){probe.valid(p,text);reason.report(out);}
    }
    return false;
}
inline void Availability(Ptr base,Ptr actor,Id country,J& info){
    const auto inspect=[&](const char* action,Id target,Id index,J& row){
        const auto p=Find(action);
        State state;
        state.previous=index;
        Command probe{base};
        row["native_valid"]=nullptr;
        if(p&&Profile(base,action)&&probe.make(*p,state,country,target,index,false,false))
            Check(base,*p,probe,row);
    };
    auto& election=info.at("election");
    if(election.is_object()){
        if(election.at("active")==false){
            auto& row=info["emergency_election"];
            row["cost_raw"]=ElectionCost(base,actor,0);
            inspect("emergency_election",InvalidId,0,row);
        }else{
            CandidateList list;
            if(list.fill(base,Pointer(actor+ent::CCountry::government))){
                J options=J::array();
                for(Id i=0;i<list.count;++i){
                    Id leaderId{};
                    if(!Read(list.data+16*i,leaderId)){options=nullptr;break;}
                    const auto leader=Resolve(base,db::CLeader,rt::CLeader_id,leaderId);
                    if(!leader||!Is(leader+ent::CLeader::country,country))continue;
                    J row={{"leader_id",leaderId},{"cost_raw",ElectionCost(base,actor,leader)}};
                    inspect("support_election_candidate",leaderId,0,row);
                    options.push_back(std::move(row));
                }
                election["support_candidates"]=std::move(options);
            }
        }
    }
    for(auto& faction:info.at("factions")){
        const auto& keys=faction.at("action_keys");
        if(!keys.is_array())continue;
        J actions=J::array();
        const auto id=Number(faction,"faction_id");
        const auto object=Resolve(base,db::CPopFaction,rt::CPopFaction_id,id);
        for(Id i=0;i<keys.size();++i){
            J row={{"action_key",keys.at(i)},{"cost_raw",FactionCost(base,object,i)}};
            inspect("faction_action",id,i,row);
            actions.push_back(std::move(row));
        }
        faction["actions"]=std::move(actions);
    }
    for(auto& relation:info.at("patron_relations")){
        const auto ref=Number(relation,"relation_id");
        if(relation.contains("calling")&&!relation.at("calling").value("completed",true))
            inspect("reject_calling",ref,0,relation["calling"]);
        if(relation.contains("next_completion"))
            inspect("confirm_calling_completion",ref,0,relation["next_completion"]);
        for(auto& row:relation.at("accords"))
            inspect("activate_accord",ref,Number(row,"active_accord"),row);
    }
}
inline bool Prepare(Ptr base,Id country,const J& args,Ptr& command,J& out){
    const auto p=Parse(args);
    if(command||!p||!Profile(base,p->action))return false;
    const auto view=Before(base,country,*p,args,&out);
    if(!view)return false;
    Command probe{base};
    J decoded;
    if(!probe.make(*p,*view,country,p->key?Number(args,p->key):InvalidId,
       Number(args,p->op==Op::Accord?"active_accord":"system_id"),args.value("enabled",false),args.value("heir",false))||!probe.fillNames(*p,args)||
       !Decode(base,country,probe.value,decoded)||decoded!=args){
        out["reason"]="civic_command_roundtrip_failed";
        return false;
    }
    if(!view->cost.is_null())out[p->op==Op::ModuleRemove?"refund_quote_raw":"cost_raw"]=view->cost;
    if(!Check(base,*p,probe,out))return false;
    command=std::exchange(probe.value,0);
    return true;
}

inline bool Changed(Ptr base,Id country,const Binding& p,const J& args,const State& before,J& out){
    if(!authority::Actor(base,country,before.actor))return false;
    const auto target=p.key?Number(args,p.key):InvalidId;
    if(p.name){
        const auto field=NameField(base,before.actor,country,p.op,target);
        return field&&field==before.object&&Literal(field,args.at("name").get_ref<const std::string&>());
    }
    if(p.planet()){
        const auto colony=construction::ResolveColony(base,country,before.colonyId).target;
        if(!before.colony||colony.colony!=before.colony||colony.planet_id!=Number(args,"planet_id"))return false;
        out["colony_id"]=before.colonyId;
    }
    if(p.calling()){
        PatronQueue after;
        if(!after.load(base,country,target)||after.relation!=before.object)return false;
        out["pending_completions"]=after.count;
        if(p.op==Op::ConfirmCalling){
            if(!before.previous||after.count+1!=before.previous||
               (after.completion==Number(args,"completion_id")&&after.definition==Number(args,"completion_key_id")))return false;
            out["previous_pending_completions"]=before.previous;
            out["completion_acknowledged"]=true;
        }else{
            if(after.objective==before.prior&&after.started==before.date)return false;
            out["calling_rejected"]=true;
            if(!after.key.empty())out["next_calling_key"]=after.key;
        }
        return true;
    }
    if(p.op==Op::Accord||p.op==Op::FactionAction||p.mega()){
        const auto world=Pointer(base+sdk::glob::g_CurrentGameState);
        const auto after=charge::Read(base,world,country);
        if(p.op==Op::ModuleRemove){
            out["refund_quote_raw"]=before.cost;
            out["refund_matches_quote"]=charge::Compare(after,before.balances,before.cost).at("charge_matches_quote");
        }
        if(!before.cost.is_null()&&p.op!=Op::ModuleRemove){
            out["cost_raw"]=before.cost;
            out.update(charge::Compare(before.balances,after,before.cost));
        }else{
            out["stockpile_delta_raw"]=charge::Compare(before.balances,after,J::object()).at("stockpile_delta_raw");
        }
        out["native_execute_returned"]=true;
        if(p.mega()){
            const auto object=mega_settings::Owned(base,country,target);
            if(!object||object!=before.object)return false;
            if(p.op==Op::Overclock)return Pointer(object+ent::CMegaStructure::overclock_type)==before.desired;
            const auto slot=mega_settings::Get(base,object,before.slot);
            if(!slot)return false;
            if(p.op==Op::ModuleRemove)return !slot->type;
            if(slot->type!=before.desired)return false;
            out["start_date_hours"]=slot->date;
            out["construction_started"]=true;
            out["module_active"]=slot->active!=0;
            return true; // The action starts a build. Activation is a separate observation.
        }
        out["scripted_followups_confirmed"]=nullptr;
        if(p.op==Op::Accord){
            const auto entry=Accord(base,country,target,Number(args,"active_accord"));
            Id date{};
            if(!entry||entry!=before.object||!Read(world+rt::CGameState_date_hours,date)||
               date==before.previous||!Is(entry+8,date))return false;
            out["last_activation_hours"]=date;
            return true;
        }
        // A matching nonzero debit witnesses the paid action even when
        // the mod allows repeats. This never certifies scripted followups.
        if(before.cost.is_object()&&!before.cost.empty()&&out.value("charge_matches_quote",J(nullptr))==true){
            out["witness"]="faction_action_debit_matched";
            return true;
        }
        // Without that evidence insist on an observable eligibility change.
        if(Resolve(base,db::CPopFaction,rt::CPopFaction_id,target)!=before.object||
           FactionIndex(base,country,target,args)!=before.previous)return false;
        Command probe{base};
        if(!probe.make(p,before,country,target,0,false,false))return false;
        const int valid=probe.valid(p,nullptr);
        if(valid<0)return false;
        out["same_action_still_available"]=valid!=0;
        if(valid!=0)return false;
        out["witness"]="faction_action_no_longer_available";
        return true;
    }
    if(p.titles()){
        if(p.op==Op::CouncilTitles&&SeatType(base,country,target)!=before.object)return false;
        return TitleMatch(before.actor,before.object,args);
    }
    if(p.op==Op::Unlock){
        if(!before.object||Pointer(before.actor+ent::CCountry::government)!=before.object)return false;
        const auto ids=sectors::Refs(before.object+ent::CGovernment::council_positions);
        if(!ids||ids->size()!=before.references.size()+1)return false;
        for(auto id:*ids){
            if(std::find(before.references.begin(),before.references.end(),id)!=before.references.end())continue;
            const auto seat=Resolve(base,db::CCouncilPosition,rt::CCouncilPosition_id,id);
            if(!seat||!Is(seat+ent::CCouncilPosition::country,country)||
               Pointer(seat+ent::CCouncilPosition::type)!=before.desired)return false;
            out["position_id"]=id;
            return true;
        }
        return false;
    }
    if(p.election()){
        Ptr election{};
        if(!Read(before.actor+Election,election))return false;
        if(p.op==Op::Elect)return !election&&Is(before.actor+ent::CCountry::ruler,target);
        const auto after=charge::Read(base,Pointer(base+sdk::glob::g_CurrentGameState),country);
        out["cost_raw"]=before.cost;
        out.update(charge::Compare(before.balances,after,before.cost.is_object()?before.cost:J::object()));
        if(before.cost.is_null())out["charge_matches_quote"]=nullptr;
        Id kind{};
        if(!ElectionKind(base,election,kind))return false;
        out["election_active"]=true;
        if(p.op==Op::Emergency)return !before.object;
        if(election!=before.object)return false;
        const auto count=Support(election,target);
        if(!count||*count!=before.previous+1)return false;
        out["support_count"]=*count;
        out["previous_support_count"]=before.previous;
        return true;
    }
    if(p.setting()){
        const bool enabled=args.at("enabled").get<bool>();
        out["previous_enabled"]=before.enabled;
        if(p.op==Op::Pending){
            const auto ship=OwnShip(base,country,target,true);
            if(!ship||ship!=before.object)return false;
            const auto data=Pointer(ship+ent::CShip::colonization_data);
            return data&&Pointer(data+ent::SColonizationData::designation)==before.desired&&
                sectors::Flag(data,ent::SColonizationData::automation)==enabled;
        }
        if(before.enabled==enabled)return false;
        if(p.op==Op::Automation)return sectors::Flag(before.colony,sectors::Automation)==enabled;
        return OwnSector(base,country,target)==before.object&&
            sectors::Flag(before.object,ent::CSector::auto_expand)==enabled;
    }
    if(p.op==Op::Capital||p.op==Op::Relocate){
        out["previous_capital_colony_id"]=before.previous;
        if(p.op==Op::Relocate)return OwnSector(base,country,target)==before.object&&
            Is(before.object+ent::CSector::local_capital,before.colonyId);
        const auto after=charge::Read(base,Pointer(base+sdk::glob::g_CurrentGameState),country);
        out["cost_raw"]=before.cost;
        out.update(charge::Compare(before.balances,after,before.cost));
        return Is(before.actor+ent::CCountry::capital,before.colonyId);
    }
    if(p.membership()){
        if(OwnSector(base,country,target)!=before.object)return false;
        const auto member=Member(base,before.object,country,Number(args,"system_id"));
        if(!member||*member!=(p.op==Op::Add))return false;
        out["system_in_sector"]=*member;
        return true;
    }
    const auto ids=OwnedSectors(base,country);
    if(!ids)return false;
    if(p.op==Op::Remove)return std::find(ids->begin(),ids->end(),target)==ids->end()&&
        !Resolve(base,db::CSector,rt::CSector_id,target);
    Id created=InvalidId;
    for(auto id:*ids){
        if(std::find(before.references.begin(),before.references.end(),id)!=before.references.end())continue;
        const auto obj=OwnSector(base,country,id);
        if(!obj||!Is(obj+ent::CSector::local_capital,before.colonyId))continue;
        if(created!=InvalidId)return false;
        created=id;
    }
    if(created==InvalidId)return false;
    out["sector_id"]=created;
    return true;
}
inline bool Result(Ptr base,Id country,const J& args,const State& before,J& out){
    const auto p=Parse(args);
    if(!p||!Changed(base,country,*p,args,before,out))return false;
    for(const auto& [key,value]:args.items())if(key!="commit")out[key]=value;
    out.update({{"country_id",country},{"completion_scope",p->action},{"readback_confirmed",true},
        {"completion_confirmed",true},{"completed",true}});
    return true;
}
inline std::string Execute(Ptr base,Id country,const J& args,J& out,const std::function<bool()>& live){
    if(!Parse(args)){out={{"submitted",false}};return "invalid_request";}
    return native_setting::Execute<Command>(base,country,args,out,live,Prepare,Capture,Result);
}
} // namespace ai_player::civic
