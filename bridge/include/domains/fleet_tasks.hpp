#pragma once

#include "domains/extra_fleet.hpp"
#include "domains/navigation.hpp"
#include "domains/space.hpp"
#include "domains/fleet_contact.hpp"

namespace ai_player::fleet_tasks {
using namespace extra_fleet;
namespace seal=sdk::cmd::lock_bypass_command;
namespace spy=sdk::cmd::active_reconnaissance_command;
namespace detect=sdk::cmd::assist_detection_command;
namespace terra=sdk::cmd::terraform_fleet_command;
namespace rift=sdk::cmd::explore_astral_rift_fleet_order_command;
namespace start=sdk::cmd::initiate_cosmic_storm_command;
namespace sustain=sdk::cmd::sustain_cosmic_storm_command;
namespace snare=sdk::cmd::send_gravity_snare_command;
namespace queued=sdk::cmd::queue_fleet_order_command;
enum Kind : unsigned { Lock, Recon, Assist, Terraform, Rift, Start, Sustain, Snare, Killer };

// The native dispatchers construct different fleet orders, but use
// the same fleet ref and queue semantics. Mode 1 appends. Mode 2 takes the
// D88AB0/D88DF0 branch before D89120, replacing existing orders.
struct Task {
    Layout command;
    const char* target;
    Ptr orderTable,serializer;
    Id token;
    Ptr offset;
};
inline constexpr Task tasks[]{
    {{"lock_bypass",seal::kSpec,0xB64400,0xB641E0,0x6C894818245C8948ULL,
        0xB6BD90,0xB63D10,0xB63DD0,0x74894808245C8948ULL},
        "bypass_id",0x25C8408,0xE23920,0x3B0D,ent::CLockBypassOrder::bypass},
    {{"active_reconnaissance",spy::kSpec,0xB68380,0xB681C0,0x74894810245C8948ULL,
        0xB6B540,0xB68560,0xB68620,0x74894808245C8948ULL},
        "planet_id",0x25B0928,0xE31690,0x3335,ent::CActiveReconnaissanceFleetOrder::target_planet},
    {{"assist_detection",detect::kSpec,0xB61D50,0xB61BA0,0x6C894810245C8948ULL,
        0xB6BFB0,0xB62300,0xB623C0,0x57565508245C8948ULL},
        "target_fleet_id",0x25B0E88,0xE078F0,0x3334,ent::CAssistDetectionFleetOrder::target_fleet},
    // B6A16C..B6A1A9 constructs this order. E397A8 serializes its planet
    // reference (token 2A3A) at +30; this is not planetary terraforming.
    {{"terraform_fleet",terra::kSpec,0xB6A1C0,0xB6A090,0x83485710245C8948ULL,
        0xB6B0B0,0xB58CB0,0xB58D70,0x74894808245C8948ULL},
        "planet_id",0x25C6250,0xE39790,0x45B7,0x30},
    // 4.6.2 B68883/B68BE5/B69015 and E25AF2 initialize these order
    // tokens. The serializers bind the queue entry back to the target.
    {{"explore_astral_rift",rift::kSpec,0xB688D0,0xB68780,0x83485710245C8948ULL,
        0xB6B4A0,0xB68A10,0xB68AD0,0x8B4C60EC83485340ULL},
        "astral_rift_id",0x25C5FA0,0xE35C30,0x4282,ent::CExploreAstralRiftFleetOrder::astral_rift},
    {{"initiate_cosmic_storm",start::kSpec,0xB68D00,0xB68B50,0x6C894810245C8948ULL,
        0xB6B400,0xB68560,0xB68620,0x74894808245C8948ULL},
        "planet_id",0x25B0A80,0xE377E0,0x43EA,ent::CInitiateCosmicStormFleetOrder::target_planet},
    {{"sustain_cosmic_storm",sustain::kSpec,0xB69150,0xB68F80,0x6C894810245C8948ULL,
        0xB6B360,0xB69390,0xB69480,0x6C894808245C8948ULL},
        "planet_id",0x25B0BD8,0xE38620,0x43EC,ent::CSustainCosmicStormFleetOrder::target_planet},
    {{"send_gravity_snare",snare::kSpec,0xB69640,0xB69510,0x74894810245C8948ULL,
        0xB6B2B0,0xB69800,0xB69900,0x74894808245C8948ULL},
        "target_fleet_id",0x25C86F8,0xE25B40,0x42F2,ent::CSendGravitySnareOrder::target_fleet},
    // 4.6.2 UI 11A6073..11A6161 wraps the 3ADD order in a generic
    // CQueueFleetOrderCommand. The equipped weapon determines its effect.
    {{"use_planet_killer",queued::kSpec,0xB5F180,0xB5F0A0,0x83485708245C8948ULL,
        0xB6C250,0xB5F290,0xB5F3B0,0x74894808245C8948ULL},
        "planet_id",0x25C7E28,0xE1E6B0,0x3ADD,0x28}
};
static_assert(seal::fleet==0x20&&seal::bypass==0x24&&seal::queue==0x28&&
    spy::fleet==seal::fleet&&spy::planet==seal::bypass&&spy::queue_mode==seal::queue&&
    detect::fleet==seal::fleet&&detect::target_fleet==seal::bypass&&detect::queue==seal::queue&&
    terra::fleet==seal::fleet&&terra::planet==seal::bypass&&terra::queue==seal::queue&&
    rift::fleet==seal::fleet&&rift::astral_rift==seal::bypass&&rift::queue==seal::queue&&
    start::fleet==seal::fleet&&start::planet==seal::bypass&&start::queue_mode==seal::queue&&
    sustain::fleet==seal::fleet&&sustain::planet==seal::bypass&&snare::fleet==seal::fleet&&
    tasks[Lock].offset==0x28&&tasks[Recon].offset==0x30&&tasks[Assist].offset==0x28);

inline bool Inspect(Ptr base,Ptr order,Ptr table,space::OrderSnapshot& row) {
    for(const auto& task:tasks)if(task.token==row.token&&table==base+task.orderTable){
        row.task=task.command.action;
        if(row.token==tasks[Sustain].token&&!Read(order+ent::CSustainCosmicStormFleetOrder::cosmic_storm,row.task_context))return false;
        if(row.token==tasks[Snare].token&&(!Read(order+ent::CSendGravitySnareOrder::galactic_object,row.task_context)||
           !Read(order+ent::CSendGravitySnareOrder::design,row.snare_design)))return false;
        return Read(order+task.offset,row.task_target);
    }
    return true;
}
inline void Describe(const space::OrderSnapshot& row,J& out) {
    for(const auto& task:tasks)if(task.token==row.token&&row.task_target!=InvalidId){
        out.update({{"order_action",row.task},{"native_order_id",row.id},{task.target,row.task_target}});
        if(row.token==tasks[Sustain].token)out["storm_id"]=row.task_context;
        if(row.token==tasks[Snare].token)out.update({{"system_id",row.task_context},{"snare_design_id",row.snare_design}});
        return;
    }
}
inline Id Ref(const J& args,const char* key) {
    const auto it=args.find(key);
    if(it==args.end()||!it->is_number_integer())return InvalidId;
    const auto raw=it->get<std::uint64_t>();
    return raw<InvalidId?static_cast<Id>(raw):InvalidId;
}

// UI 1178E84 and validator E20042 select the same *equipped* weapon.
// Its key (+20, 7293D0) can belong to a mod. Never infer an effect from
// the hull class or assume that the weapon destroys the planet.
inline Ptr PlanetKillerWeapon(Ptr base,Ptr fleet) noexcept {
    if(!base||!fleet||Pointer(base+0xE205B0)!=0x48564120245C8948ULL||
       Pointer(base+0xE20634)!=0x4800000990B88B48ULL||
       Pointer(base+0xE205C4)!=0x85025380B51D8B48ULL)return 0;
    __try {
        const auto item=reinterpret_cast<Ptr(*)(Ptr)>(base+0xE205B0)(fleet);
        return item&&item!=Pointer(base+0x3358680)?item:0;
    } __except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}

struct Before {
    Ptr fleet{},target{};
    Ptr weapon{};
    Id source{InvalidId},subject{InvalidId},linked{InvalidId};
    Id context{InvalidId},design{InvalidId};
    std::vector<Id> queue;
};

// E25B16 (execution) and B69761 (validation) select the design for
// the fleet's controller. Players choose the target fleet, not a design.
inline Id SnareDesign(Ptr base,Id country) noexcept {
    if(Pointer(base+0xE27490)!=0x8B4840EC83485340ULL||Pointer(base+0xE25B16)!=0x30778900001975E8ULL)return InvalidId;
    const auto owner=Resolve(base,db::CCountry,rt::CCountry_id,country);
    if(!owner)return InvalidId;
    __try {
        const auto design=reinterpret_cast<Ptr(*)(Ptr)>(base+0xE27490)(owner);
        Id id{};
        if(design&&Read(design+rt::CShipDesign_id,id)&&id!=InvalidId&&
            design==Resolve(base,db::CShipDesign,rt::CShipDesign_id,id))return id;
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
    return InvalidId;
}

template<Kind K> struct Dispatch {
    static constexpr auto task=tasks[K];
    static constexpr auto layout=task.command;
    static constexpr auto Action=layout.action;
    static constexpr Ptr Check=layout.check,Run=layout.run,RunBytes=layout.runBytes;
    struct cmd {static constexpr Ptr kVtableRva=layout.spec.vtable_rva;};
    static constexpr Ptr Destroy=K==Killer?0xB5EFE0:K==Snare?0x781640:0x1CAF90;
    static constexpr Ptr FleetOffset=K==Killer?queued::fleet:seal::fleet;
    static constexpr Ptr SubjectOffset=K==Snare?snare::target_fleet:seal::bypass;
    static constexpr Ptr ModeOffset=K==Killer?queued::queue:K==Snare?snare::queue:K==Sustain?sustain::queue_mode:seal::queue;
    static constexpr auto ContextKey=K==Snare?"system_id":"storm_id";
    static constexpr bool Context=K==Snare||K==Sustain;
    using Command=native_setting::Command<cmd::kVtableRva,layout.spec.factory_rva,Destroy,Check,Run>;
    using State=Before;
    static bool Profile(Ptr base) noexcept {
        const auto table=base+cmd::kVtableRva;
        if constexpr(K==Killer){
            if(!base||Pointer(base+0xDF6B60)!=0x83485718245C8948ULL||
               Pointer(base+0xDF7358)!=0xBA00003ADD1840C7ULL||
               Pointer(base+0x11A60A3)!=0x48002C47C6284789ULL||
               Pointer(base+task.orderTable+0x40)!=base+0x1CBDB0||
               Pointer(base+task.orderTable+0xA0)!=base+0xE1E980||
               Pointer(base+0xE1E980)!=0x25E9C03345C88B4DULL)return false;
        }
        return base&&Pointer(table)==base+Destroy&&Pointer(table+0x40)==base+Check&&
            Pointer(table+0x48)==base+Run&&Pointer(table+0x50)==base+layout.token&&
            Pointer(table+0xA0)==base+layout.writer&&Pointer(table+0xA8)==base+layout.reader&&
            Pointer(base+layout.spec.factory_rva)==(K==Snare||K==Killer?0x38B928EC8348ULL:0x30B928EC8348ULL)&&
            Pointer(base+layout.token)==(0xCCCCC300000000B8ULL|(Ptr(layout.spec.token)<<8))&&
            Pointer(base+task.orderTable+0x10)==base+task.serializer&&
            Pointer(base+Check)==layout.checkBytes&&m56::effects::entry(base,Run,RunBytes);
    }
    static bool Valid(const J& args) {
        return args.is_object()&&args.size()==(Context?6u:5u)&&args.contains("action")&&args.at("action")==Action&&
            (!Context||Ref(args,ContextKey)!=InvalidId)&&
            args.contains("commit")&&args.at("commit")==true&&
            args.contains("queue_mode")&&(args.at("queue_mode")=="append"||args.at("queue_mode")=="replace")&&
            Ref(args,"fleet_id")!=InvalidId&&Ref(args,task.target)!=InvalidId;
    }
    static Ptr Target(Ptr base,Id country,Id subject,Id context) {
        if constexpr (K==Lock)return navigation::KnownBypassObject(base,country,subject);
        if constexpr (K==Assist)return authority::OwnFleet(base,country,subject)?
            Resolve(base,db::CFleet,rt::CFleet_id,subject):0;
        if constexpr(K==Rift)return space::VisibleRift(base,country,subject);
        if constexpr(K==Snare){
            const auto sensor=fleet_contact::Sensors(base,country,subject);
            if(!sensor||!sensor->contains(subject)||!space::RouteSystem(base,country,context,nullptr))return 0;
            const auto fleet=Resolve(base,db::CFleet,rt::CFleet_id,subject);
            return fleet&&space::ReadFleetPosition(base,fleet).system_id==context?fleet:0;
        }
        const auto system=space::VisibleBodySystem(base,country,subject);
        if(system==InvalidId)return 0;
        if constexpr(K==Sustain)if(context==InvalidId||space::VisibleStorm(base,country,system)!=context)return 0;
        return Resolve(base,db::CPlanet,rt::CPlanet_id,subject);
    }
    static bool Decode(Ptr base,Id country,Ptr command,J& args) {
        Id fleet{},subject{},mode{},context=InvalidId;
        if constexpr(Context)if(!command||!Read(command+(K==Snare?snare::galactic_object:sustain::cosmic_storm),context)||context==InvalidId)return false;
        if(!command||Pointer(command)!=base+cmd::kVtableRva)return false;
        if constexpr(K==Killer){
            const auto order=Pointer(command+0x30);
            Id owner{},token{};
            std::uint8_t fired{};
            if(!Read(command+queued::country,owner)||owner!=country||!order||Pointer(order)!=base+task.orderTable||
               Pointer(order+8)!=Pointer(base+0x3358200)||!Read(order+0x18,token)||token!=task.token||
               !Read(order+0x2C,fired)||fired||!Read(order+task.offset,subject))return false;
        }else if(!Read(command+SubjectOffset,subject))return false;
        if(!Read(command+FleetOffset,fleet)||
           !Read(command+ModeOffset,mode)||(mode!=1&&mode!=2)||
           !authority::OwnFleet(base,country,fleet)||!Target(base,country,subject,context))return false;
        if constexpr(K==Snare){
            Id design{};
            if(!Read(command+snare::design,design)||design==InvalidId||SnareDesign(base,country)!=design)return false;
        }
        args={{"action",Action},{"fleet_id",fleet},{task.target,subject},{"queue_mode",mode==2?"replace":"append"},{"commit",true}};
        if constexpr(Context)args[ContextKey]=context;
        return true;
    }
    static std::optional<State> Capture(Ptr base,Id country,const J& args) {
        if(!Valid(args)||!Profile(base))return {};
        State state;
        state.source=Ref(args,"fleet_id");state.subject=Ref(args,task.target);
        if(!authority::OwnFleet(base,country,state.source))return {};
        if constexpr(Context)state.context=Ref(args,ContextKey);
        state.target=Target(base,country,state.subject,state.context);
        if(!state.target)return {};
        if constexpr(K==Snare){
            state.design=SnareDesign(base,country);
            if(state.design==InvalidId)return {};
        }
        // B64324..B643AB can normalize the request to the owned endpoint.
        // Only recognize it when that exact linked bypass is also visible.
        if constexpr(K==Lock){
            Id linked{};
            if(Read(state.target+ent::CBypass::linked_to,linked)&&linked!=InvalidId&&
               navigation::KnownBypassObject(base,country,linked))state.linked=linked;
        }
        const auto f=space::ReadFleet(base,country,state.source);
        if(!f.readable||!f.owned||!f.controlled||!f.orders_readable||!f.fleet||
           (args.at("queue_mode")=="append"&&f.orders.size()>=100))return {};
        state.fleet=f.fleet;
        if constexpr(K==Killer)state.weapon=PlanetKillerWeapon(base,f.fleet);
        for(const auto& order:f.orders)state.queue.push_back(order.id);
        return state;
    }
    static bool Fill(Command& owner,Id fleet,Id subject,Id mode,Id context,Id design,Id country) noexcept {
        if(!owner.allocate())return false;
        __try {
            if constexpr(K==Killer){
                // Same ownership transfer as auto-survey. B5EFE0 releases
                // the payload on failure. Never modify a live fleet order.
                const auto empty=Pointer(owner.base+0x3358200);
                if(!empty||Pointer(owner.value+0x30)!=empty||country==InvalidId)return false;
                const auto order=reinterpret_cast<Ptr(*)(Id)>(owner.base+0xDF6B60)(task.token);
                if(!order||order==empty)return false;
                *reinterpret_cast<Ptr*>(owner.value+0x30)=order;
                if(Pointer(order)!=owner.base+task.orderTable||Pointer(order+8)!=empty||
                   *reinterpret_cast<Id*>(order+0x18)!=task.token||*reinterpret_cast<Id*>(order+task.offset)!=InvalidId||
                   *reinterpret_cast<std::uint8_t*>(order+0x2C))return false;
                *reinterpret_cast<Id*>(order+task.offset)=subject;
                *reinterpret_cast<Id*>(owner.value+queued::country)=country;
            }else *reinterpret_cast<Id*>(owner.value+SubjectOffset)=subject;
            *reinterpret_cast<Id*>(owner.value+FleetOffset)=fleet;
            *reinterpret_cast<Id*>(owner.value+ModeOffset)=mode;
            if constexpr(K==Sustain)*reinterpret_cast<Id*>(owner.value+sustain::cosmic_storm)=context;
            if constexpr(K==Snare){
                *reinterpret_cast<Id*>(owner.value+snare::galactic_object)=context;
                *reinterpret_cast<Id*>(owner.value+snare::design)=design;
            }
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    static void Explain(Ptr base,Ptr command,void* why) noexcept {
        __try { reinterpret_cast<bool(*)(Ptr,void*)>(base+Check)(command,why); }
        __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    static bool Prepare(Ptr base,Id country,const J& args,Ptr& command,J& out) {
        if(command||!Valid(args)||!Profile(base))return false;
        const auto state=Capture(base,country,args);
        if(!state){out["reason"]="fleet_queue_or_target_unavailable";return false;}
        Command probe{base};
        J decoded;
        if(!Fill(probe,state->source,state->subject,args.at("queue_mode")=="replace"?2:1,state->context,state->design,country)||
            !Decode(base,country,probe.value,decoded)||decoded!=args)return false;
        if(const auto valid=probe.valid();valid!=1){
            if(!valid){
                design_reason::NativeText why(base);
                if(auto text=why.output()){Explain(base,probe.value,text);why.report(out);}
            }
            out["reason"]=valid==0?"native_command_rejected":"native_validation_unavailable";
            return false;
        }
        command=std::exchange(probe.value,0);
        return true;
    }
    static bool Result(Ptr base,Id country,const J& args,const State& state,J& out) {
        if(!Valid(args)||state.source!=Ref(args,"fleet_id")||state.subject!=Ref(args,task.target)||
           !authority::OwnFleet(base,country,state.source))return false;
        const auto f=space::ReadFleet(base,country,state.source);
        if(!f.readable||!f.owned||!f.controlled||!f.orders_readable||f.fleet!=state.fleet)return false;
        const bool replace=args.at("queue_mode")=="replace";
        const auto prefix=replace?0:state.queue.size();
        if(f.orders.size()!=prefix+1)return false;
        for(size_t i=0;i<prefix;++i)if(f.orders[i].id!=state.queue[i])return false;
        const auto& added=f.orders.back();
        if(!added.task||added.token!=task.token||added.id==InvalidId||added.task_target==InvalidId||
           added.task_context!=state.context||added.snare_design!=state.design||
           (added.task_target!=state.subject&&added.task_target!=state.linked)||
           std::ranges::find(state.queue,added.id)!=state.queue.end())return false;
        if constexpr(Context)out[ContextKey]=added.task_context;
        if constexpr(K==Snare)out["snare_design_id"]=added.snare_design;
        if constexpr(K==Killer){
            out["order_token"]=task.token;
            if(state.weapon)out["planet_killer_weapon"]=engine::DefinitionKey(state.weapon);
        }
        out.update({{"country_id",country},{"action",Action},{"fleet_id",state.source},{task.target,state.subject},
            {"queue_mode",args.at("queue_mode")},{"effective_target_id",added.task_target},{"native_order_id",added.id},
            {"queue_confirmed",true},{"mission_completion_confirmed",false},{"completion_scope",Action},
            {"readback_confirmed",true},{"completion_confirmed",true},{"completed",true}});
        return true;
    }
    static std::string Execute(Ptr base,Id country,const J& args,J& out,const std::function<bool()>& live) {
        if(!Valid(args)){out={{"submitted",false}};return "invalid_request";}
        return native_setting::Execute<Command>(base,country,args,out,live,Prepare,Capture,Result);
    }
};
}
namespace ai_player {
using lock_bypass=fleet_tasks::Dispatch<fleet_tasks::Lock>;
using active_reconnaissance=fleet_tasks::Dispatch<fleet_tasks::Recon>;
using assist_detection=fleet_tasks::Dispatch<fleet_tasks::Assist>;
using terraform_fleet=fleet_tasks::Dispatch<fleet_tasks::Terraform>;
using explore_astral_rift=fleet_tasks::Dispatch<fleet_tasks::Rift>;
using initiate_cosmic_storm=fleet_tasks::Dispatch<fleet_tasks::Start>;
using sustain_cosmic_storm=fleet_tasks::Dispatch<fleet_tasks::Sustain>;
using send_gravity_snare=fleet_tasks::Dispatch<fleet_tasks::Snare>;
using use_planet_killer=fleet_tasks::Dispatch<fleet_tasks::Killer>;
}
