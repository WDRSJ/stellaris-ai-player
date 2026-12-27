#pragma once

#include "domains/extra_fleet.hpp"
#include "domains/design_target.hpp"

namespace ai_player::ship_target {
using namespace extra_fleet;
namespace cmd=sdk::cmd::set_ship_design_upgrade_command;
static_assert(cmd::ships==0x20&&cmd::design==0x38&&cmd::kSize==0x40&&
    ent::CShip::ship_design_implementation==0x518&&rt::CShipDesignImplementation_design==0x530);
struct State {
    Ptr vessel{};
    Id ship{},fleet{},stage{},installed{},pending{},target{};
};
struct Operation {
    inline static constexpr const char* Action="set_ship_design_upgrade_target";
    static constexpr Ptr Check=0xB65720,Run=0xB65770,RunBytes=0x83485618246C8948ULL;
    using State=ship_target::State;
    struct cmd {static constexpr Ptr kVtableRva=ship_target::cmd::kVtableRva;};
    using Command=native_setting::Command<cmd::kVtableRva,ship_target::cmd::kFactoryRva,0x605D60,Check,Run>;
    static bool Profile(Ptr base) noexcept {
        const auto table=base+cmd::kVtableRva;
        return base&&Pointer(table)==base+0x605D60&&Pointer(table+0x40)==base+Check&&
            Pointer(table+0x48)==base+Run&&Pointer(table+0x50)==base+0xB6B950&&
            Pointer(table+0xA0)==base+0xB65810&&Pointer(table+0xA8)==base+0xB65860&&
            Pointer(base+0xB6B950)==(0xCCCCC300000000B8ULL|(Ptr(ship_target::cmd::kToken)<<8))&&
            Pointer(base+ship_target::cmd::kFactoryRva)==0x40B928EC8348ULL&&
            Pointer(base+0x605D60)==0x83485708245C8948ULL&&Pointer(base+Check)==0x48027F43E9158B48ULL&&
            Pointer(base+Insert)==0x6C894818245C8948ULL&&Pointer(base+0xB6B937)==0x38478BFF6B1D84E8ULL&&
            Pointer(base+0xB657E8)==0x3B48C7FF483850FFULL&&Pointer(base+0x7DFCE0)==0x4E74D28528EC8348ULL&&
            Pointer(base+0xF40A60)==0x83485708245C8948ULL&&design_delivery::TargetProfile(base)&&
            m56::effects::entry(base,Run,RunBytes);
    }
    static bool Valid(const J& args) {
        if(!args.is_object()||args.size()!=5||!args.contains("action")||args.at("action")!=Action||
           !args.contains("commit")||args.at("commit")!=true)return false;
        for(const auto k:{"fleet_id","ship_id","target_design_id"})
            if(!args.contains(k)||!args.at(k).is_number_integer()||args.at(k).get<std::uint64_t>()>=InvalidId)return false;
        return true;
    }
    static bool Contains(Ptr field,Id id) {
        design_pair::Span span;
        if(!span.open(field))return false;
        for(Id i=0;i<span.size;++i){
            Id ref{};
            if(!Read(span.data+sizeof(Id)*i,ref))return false;
            if(ref==id)return span.stable(field);
        }
        return false;
    }
    static bool Member(Ptr base,Id country,State& s) {
        const auto vessel=Resolve(base,db::CShip,rt::CShip_id,s.ship);
        const auto impl=vessel+ent::CShip::ship_design_implementation;
        const auto fleet=Resolve(base,db::CFleet,rt::CFleet_id,s.fleet);
        if(!vessel||!fleet||!authority::OwnFleet(base,country,s.fleet)||
           !Matches(vessel+ent::CShip::fleet,s.fleet)||!Contains(fleet+ent::CFleet::ships,s.ship)||
           Pointer(impl)!=base+sdk::vt::CShipDesignImplementation||!Read(impl+0x52C,s.stage)||
           !Read(impl+0x530,s.installed)||s.installed==InvalidId||!Read(impl+0x534,s.pending))return false;
        s.vessel=vessel;
        return true;
    }
    static bool Eligible(Ptr base,Id country,const State& s) {
        if(s.target==s.pending)return false;
        // DF1A74..DF1A81 permits clearing a pending target by selecting
        // the existing installation, even when the old design is retired.
        const auto hull=fleet_design::Hull(base,s.installed,s.stage);
        if(!hull)return false;
        if(s.target==s.installed)return s.pending!=InvalidId;
        Id flags{},model{};
        const auto actor=Resolve(base,db::CCountry,rt::CCountry_id,country);
        const auto fleet=Resolve(base,db::CFleet,rt::CFleet_id,s.fleet);
        if(!actor||!fleet||fleet_design::Hull(base,s.target,s.stage)!=hull||
           !Read(hull+rt::CShipSize_flags,flags)||!(flags&2u)||!Read(fleet+ent::CFleet::fleet_template,model))return false;
        auto collection=actor+ent::CCountry::ship_design_collection;
        if(model!=InvalidId){
            const auto object=Resolve(base,db::CFleetTemplate,rt::CFleetTemplate_id,model);
            Id owner{};
            if(!object||!Matches(object+ent::CFleetTemplate::fleet,s.fleet))return false;
            collection=fleet_design::Collection(base,actor,object,owner);
        }
        return collection&&Contains(collection+ent::CShipDesignCollection::ship_design+rt::CPdxArray_data,s.target);
    }
    static std::optional<State> Capture(Ptr base,Id country,const J& args) {
        if(!Valid(args)||!Profile(base))return {};
        State state;
        state.ship=args.at("ship_id").get<Id>();state.fleet=args.at("fleet_id").get<Id>();
        state.target=args.at("target_design_id").get<Id>();
        if(!Member(base,country,state)||!Eligible(base,country,state))return {};
        return state;
    }
    static bool Decode(Ptr base,Id country,Ptr command,J& args) {
        const auto field=command+ship_target::cmd::ships;
        State s;
        if(!command||Pointer(command)!=base+cmd::kVtableRva||Pointer(field)!=base+RefArray||
           !Matches(field+rt::CPdxArray_count,1)||!Read(Pointer(field+rt::CPdxArray_data),s.ship)||
           !Read(command+ship_target::cmd::design,s.target)||s.target==InvalidId)return false;
        const auto vessel=Resolve(base,db::CShip,rt::CShip_id,s.ship);
        if(!vessel||!Read(vessel+ent::CShip::fleet,s.fleet)||!Member(base,country,s)||!Eligible(base,country,s))return false;
        args={{"action",Action},{"fleet_id",s.fleet},{"ship_id",s.ship},{"target_design_id",s.target},{"commit",true}};
        return true;
    }
    static bool Fill(Command& owner,const State& state) noexcept {
        if(!owner.allocate())return false;
        const auto array=owner.value+ship_target::cmd::ships;
        __try {
            if(Pointer(array)!=owner.base+RefArray||Pointer(array+8)||Pointer(array+0x10))return false;
            // Same CPdxArray insert and layout as B6B937 in the engine copy constructor.
            reinterpret_cast<void(*)(Ptr,Id,const Id*,Id)>(owner.base+Insert)(array,0,&state.ship,1);
            *reinterpret_cast<Id*>(owner.value+ship_target::cmd::design)=state.target;
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    static bool Prepare(Ptr base,Id country,const J& args,Ptr& command,J& out) {
        const auto state=Capture(base,country,args);
        if(command||!state){out["reason"]="check_ship_membership_current_target_and_compatible_design";return false;}
        Command probe{base};
        J decoded;
        if(!Fill(probe,*state)||!Decode(base,country,probe.value,decoded)||decoded!=args)return false;
        if(probe.valid()!=1){out["reason"]="native_design_rejected";return false;}
        command=std::exchange(probe.value,0);
        return true;
    }
    static bool Result(Ptr base,Id country,const J& args,const State& state,J& out) {
        auto after=state;
        if(!Member(base,country,after)||after.vessel!=state.vessel||after.stage!=state.stage||
           args.at("target_design_id")!=state.target||args.at("ship_id")!=state.ship||args.at("fleet_id")!=state.fleet)return false;
        const bool clear=state.installed==state.target;
        const bool bound=after.installed==state.target&&after.pending==InvalidId;
        const bool pending=after.installed==state.installed&&after.pending==state.target;
        if(!bound&&(!pending||clear))return false;
        out.update({{"country_id",country},{"action",Action},{"fleet_id",state.fleet},{"ship_id",state.ship},
            {"target_design_id",state.target},{"previous_design_id",state.installed},{"installed_design_id",after.installed},
            {"previous_target_design_id",state.pending==InvalidId?J(nullptr):J(state.pending)},
            {"pending_upgrade_design_id",after.pending==InvalidId?J(nullptr):J(after.pending)},
            {"target_cleared",clear},{"design_rebound",bound&&!clear},{"refit_order_submitted",false},
            {"completion_scope",Action},{"readback_confirmed",true},{"completion_confirmed",true},{"completed",true}});
        return true;
    }
    static std::string Execute(Ptr base,Id country,const J& args,J& out,const std::function<bool()>& live) {
        if(!Valid(args)){out={{"submitted",false}};return "invalid_request";}
        return native_setting::Execute<Command>(base,country,args,out,live,Prepare,Capture,Result);
    }
};
}
namespace ai_player {
using set_ship_design_upgrade_target=ship_target::Operation;
}
