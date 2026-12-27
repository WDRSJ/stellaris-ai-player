#pragma once
#include "domains/extra_fleet.hpp"
#include "domains/design_pair.hpp"

namespace ai_player::bombardment {
using namespace extra_fleet;
namespace native=sdk::cmd::set_fleet_ground_support_stance_command;
constexpr auto Database=sdk::glob::TGameDatabase_CBombardmentStanceDatabase_pInstance;
// The generated 968h offset belongs to another field. The 4.6.2
// deserializer D7D136, UI 1161613 and command B58FDE agree on 458h.
inline constexpr Ptr Current=0x458;
static_assert(Database==0x33576F0&&native::fleet==0x20&&native::ground_support_stance==0x28&&native::kSize==0x30);
struct Fleet {
    Id id{};
    Ptr fleet{},prior{},definitions{};
    design_pair::Span options;
    bool Open(Ptr b,Id country,Id ref) {
        id=ref;
        fleet=Resolve(b,db::CFleet,rt::CFleet_id,id);
        Byte cls{};Id flags{};
        // Player button 1160DD8..1160DF5 permits military hulls and
        // mobile stations. Do not classify them by vanilla hull names.
        if(!fleet||!Read(fleet+ent::CFleet::ship_class,cls)||(cls!=0&&cls!=10)||
           !Read(fleet+ent::TFleetFlags::killed,flags)||(flags&Killed)||(cls==10&&!(flags&(1u<<9)))||
           !authority::OwnFleet(b,country,id))return false;
        prior=Pointer(fleet+Current);
        definitions=Pointer(b+Database);
        return prior&&definitions&&options.open(definitions+0x58)&&options.size;
    }
    bool Stable(Ptr b)const {
        return definitions==Pointer(b+Database)&&options.stable(definitions+0x58)&&prior==Pointer(fleet+Current);
    }
    Ptr At(Id i)const {
        if(i>=options.size)return 0;
        const auto row=Pointer(options.data+i*8);
        Byte inactive{};
        return row&&Read(row+0x71,inactive)&&!inactive?row:0;
    }
    // Fleet-scoped rule check shared by button 116176C and IsValid B59053.
    int CanSelect(Ptr b,Ptr option)const noexcept {
        __try {return reinterpret_cast<bool(*)(Ptr,Ptr)>(b+0xDA1BB0)(fleet,option)?1:0;}
        __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
};
struct Operation {
    static constexpr const char* Action="set_bombardment_stance";
    static constexpr Ptr Check=0xB58FF0,Run=0xB58F80,RunBytes=0x83485708245C8948ULL;
    struct cmd {static constexpr Ptr kVtableRva=native::kVtableRva;};
    using Command=native_setting::Command<cmd::kVtableRva,native::kFactoryRva,0x1CAF90,Check,Run>;
    struct State {Fleet source;Ptr next{};};
    static bool Profile(Ptr b) noexcept {
        const auto t=b+cmd::kVtableRva;
        return b&&Pointer(t)==b+0x1CAF90&&Pointer(t+64)==b+Check&&Pointer(t+72)==b+Run&&
            Pointer(t+80)==b+0xB6C6F0&&Pointer(t+160)==b+0xB59080&&Pointer(t+168)==b+0xB59100&&
            Pointer(b+0xB6C6F0)==(0xCCCCC300000000B8ULL|(Ptr(native::kToken)<<8))&&
            Pointer(b+native::kFactoryRva)==0x30B928EC8348ULL&&Pointer(b+Check)==0x83485708245C8948ULL&&
            m56::effects::entry(b,Run,RunBytes)&&Pointer(b+0xB58FDE)==0x4800000458838948ULL&&
            Pointer(b+0xD7D136)==0xE900000458868948ULL&&Pointer(b+0x1160DD8)==0x840000128088B60FULL&&
            Pointer(b+0x1160DE3)==0x68808B15750AF980ULL&&Pointer(b+0x116176C)==0x74C084FFC4043FE8ULL&&
            Pointer(b+0xDA1BB0)==0x74894808245C8948ULL&&Pointer(b+0xB59053)==0x74C08400248B58E8ULL&&
            Pointer(b+0xB590D4)==0x538D4810387B8348ULL&&Pointer(b+0x92A9FB)==0xC83C8B4858458B49ULL;
    }
    static bool Valid(const J& args) {
        return args.is_object()&&args.size()==4&&args.contains("action")&&args.at("action")==Action&&
            args.contains("commit")&&args.at("commit")==true&&args.contains("fleet_id")&&
            args.at("fleet_id").is_number_integer()&&args.at("fleet_id").get<std::uint64_t>()<InvalidId&&
            args.contains("bombardment_stance")&&args.at("bombardment_stance").is_string()&&args.at("bombardment_stance")!="";
    }
    static std::optional<State> Capture(Ptr b,Id c,const J& args) {
        State s;
        if(!Valid(args)||!Profile(b)||!s.source.Open(b,c,args.at("fleet_id").get<Id>()))return {};
        for(Id i=0;i<s.source.options.size;++i){
            const auto row=s.source.At(i);
            if(!row||engine::DefinitionKey(row)!=args.at("bombardment_stance").get_ref<const std::string&>())continue;
            if(row==s.source.prior||s.next||s.source.CanSelect(b,row)!=1)return {};
            s.next=row;
        }
        if(!s.next||!s.source.Stable(b))return {};
        return s;
    }
    static bool Decode(Ptr b,Id c,Ptr object,J& args) {
        Id id{};
        if(!object||Pointer(object)!=b+cmd::kVtableRva||!Read(object+native::fleet,id)||!authority::OwnFleet(b,c,id))return false;
        const auto option=Pointer(object+native::ground_support_stance);
        Id index{};design_pair::Span rows;
        const auto dbPtr=Pointer(b+Database);
        if(!option||!dbPtr||!Read(option+8,index)||!rows.open(dbPtr+0x58)||index>=rows.size||
           Pointer(rows.data+8*index)!=option)return false;
        args={{"action",Action},{"fleet_id",id},{"bombardment_stance",engine::DefinitionKey(option)},{"commit",true}};
        return Valid(args);
    }
    static bool Fill(Command& command,const State& s) noexcept {
        if(!command.allocate())return false;
        __try {
            *reinterpret_cast<Id*>(command.value+native::fleet)=s.source.id;
            *reinterpret_cast<Ptr*>(command.value+native::ground_support_stance)=s.next;
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    static bool Prepare(Ptr b,Id c,const J& args,Ptr& result,J& out) {
        if(result)return false;
        const auto s=Capture(b,c,args);
        if(!s){out["reason"]="check_fleet_and_bombardment_options";return false;}
        Command probe{b};
        J actual;
        if(!Fill(probe,*s)||!Decode(b,c,probe.value,actual)||actual!=args||probe.valid()!=1||!s->source.Stable(b))return false;
        result=std::exchange(probe.value,0);
        return true;
    }
    static bool Result(Ptr b,Id c,const J& args,const State& s,J& out) {
        Fleet current;
        if(!current.Open(b,c,s.source.id)||current.fleet!=s.source.fleet||current.prior!=s.next||
           current.prior==s.source.prior||engine::DefinitionKey(current.prior)!=args.at("bombardment_stance").get_ref<const std::string&>())
            return false;
        out.update({{"country_id",c},{"action",Action},{"fleet_id",current.id},{"bombardment_stance",args.at("bombardment_stance")},
            {"previous_bombardment_stance",engine::DefinitionKey(s.source.prior)},{"readback_confirmed",true},
            {"completed",true},{"completion_confirmed",true},{"completion_scope",Action}});
        return true;
    }
    static std::string Execute(Ptr b,Id c,const J& args,J& out,const std::function<bool()>& live) {
        if(!Valid(args)){out={{"submitted",false}};return "invalid_request";}
        return native_setting::Execute<Command>(b,c,args,out,live,Prepare,Capture,Result);
    }
};
inline void Describe(Ptr b,Id c,Id id,J& row) {
    Fleet fleet;
    if(!Operation::Profile(b)||!fleet.Open(b,c,id))return;
    J options=J::array();
    for(Id i=0;i<fleet.options.size;++i){
        const auto candidate=fleet.At(i);
        if(!candidate)continue;
        const auto selected=candidate==fleet.prior;
        if(!selected&&fleet.CanSelect(b,candidate)!=1)continue;
        const auto key=engine::DefinitionKey(candidate);
        if(!key.empty())options.push_back({{"bombardment_stance",key},{"selected",selected},{"available",!selected}});
    }
    if(fleet.Stable(b))row.update({{"bombardment_stance",engine::DefinitionKey(fleet.prior)},
                                     {"bombardment_options",std::move(options)}});
}
}
namespace ai_player {using set_bombardment_stance=bombardment::Operation;}
