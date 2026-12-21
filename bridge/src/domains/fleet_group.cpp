#include "domains/fleet_group.hpp"
#include "core/authority.hpp"
#include "core/p0_effects.hpp"
#include "domains/military.hpp"
#include "domains/space.hpp"
#include <utility>

namespace ai_player::fleet_group {
namespace {
using engine::Pointer;
using engine::Read;
namespace missing=sdk::cmd::mia_command;
namespace clear=sdk::cmd::fleet_cancel_orders;
static_assert(sdk::kExeTimestamp==0x6B12A621 && missing::kSize==0x40 && clear::kSize==0x40 &&
    clear::country==0x20 && clear::fleets==0x28 && missing::fleets==0x20 && sdk::rt::CGoMIACommand_mia_type==0x38);
constexpr Ptr insertIds=0x21D6C0,refArray=0x24E8370;
struct Layout {
    Ptr factory,table,drop,check,run,writer,reader,array,runBytes,readBytes;
};
constexpr Layout cancel{clear::kFactoryRva,clear::kVtableRva,0x605ca0,0xb53850,0xb535c0,
    0xb537c0,0xb53810,clear::fleets,0x6c894808245c8948ULL,0x2cb1f88141c28b48ULL};
constexpr Layout home{missing::kFactoryRva,missing::kVtableRva,0x605d60,0xb63080,0xb62f30,
    0xb63130,0xb63190,missing::fleets,0x74894818246c8948ULL,0x4cc28b4828ec8348ULL};
Id number(Ptr address) noexcept {
    Id n{};
    return Read(address,n)?n:UINT32_MAX;
}
bool matches(Ptr b,Id c,Ptr at,const Selection& s) {
    const auto& l=s.mia?home:cancel;
    if(!at||Pointer(at)!=b+l.table||Pointer(at+l.array)!=b+refArray||
       number(at+l.array+0x14)!=s.ids.size()||
       (s.mia?number(at+sdk::rt::CGoMIACommand_mia_type)!=1:number(at+clear::country)!=c))return false;
    const Ptr ids=Pointer(at+l.array+8);
    if(!ids)return false;
    for(std::size_t i=0;i<s.ids.size();++i)
        if(number(ids+4*i)!=s.ids[i]||!authority::OwnFleet(b,c,s.ids[i]))return false;
    return Pointer(at+l.array+8)==ids&&number(at+l.array+0x14)==s.ids.size();
}

// Allocate the array with the same inserter as the command's copy constructor
// (60F9A7, 6100BD). The native scalar destructor owns the entire allocation.
struct Command {
    Ptr b;
    const Layout& l;
    Ptr at{};
    Command(Ptr image,bool mia):b(image),l(mia?home:cancel){}
    Command(const Command&)=delete;
    Command& operator=(const Command&)=delete;
    ~Command() noexcept {
        __try {
            if(at&&Pointer(at)==b+l.table&&Pointer(b+l.table)==b+l.drop)
                reinterpret_cast<Ptr(*)(Ptr,unsigned)>(b+l.drop)(at,1);
        } __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool fill(Id c,const Id* ids,Id count) noexcept {
        __try {
            at=reinterpret_cast<Ptr(*)()>(b+l.factory)();
            if(!at||Pointer(at)!=b+l.table||number(at+8)!=UINT32_MAX||
               Pointer(at+l.array)!=b+refArray||Pointer(at+l.array+8)||Pointer(at+l.array+0x10))return false;
            if(l.array==clear::fleets){
                if(number(at+clear::country)!=UINT32_MAX)return false;
                *reinterpret_cast<Id*>(at+clear::country)=c;
            }else if(number(at+sdk::rt::CGoMIACommand_mia_type)!=1)return false;
            reinterpret_cast<void(*)(Ptr,Id,const Id*,Id)>(b+insertIds)(at+l.array,0,ids,count);
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool check(bool& eligible) const noexcept {
        __try {
            eligible=reinterpret_cast<bool(*)(Ptr,void*)>(b+l.check)(at,nullptr);
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool execute() const noexcept {
        __try { reinterpret_cast<void(*)(Ptr)>(b+l.run)(at);return true; }
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
bool inspect(Ptr b,Id c,const Selection& s,Witness& dst) {
    Witness rows;
    unsigned orders=0;
    for(const Id id:s.ids){
        if(!authority::OwnFleet(b,c,id))return false;
        const auto f=space::ReadFleet(b,c,id);
        if(!f.owned||!f.controlled||!f.fleet||f.fleet_id!=id)return false;
        const auto absence=military::ReadAbsence(f.fleet);
        if(!absence)return false;
        Member row{id,f.fleet,false,absence->active,{}};
        if(!s.mia){
            if(!f.orders_readable||f.order_count!=f.orders.size())return false;
            for(const auto& q:f.orders){
                if(q.id==UINT32_MAX||std::ranges::find(row.orders,q.id)!=row.orders.end())return false;
                row.orders.push_back(q.id);
            }
            orders+=f.order_count;
        }
        // IsValid on a batch is existential. Check the exact singleton too:
        // some eligible members do not imply that all others can be acted on.
        Command test(b,s.mia);
        if(!test.fill(c,&id,1)||!matches(b,c,test.at,Selection{s.mia,{id}})||!test.check(row.eligible))return false;
        rows.push_back(std::move(row));
    }
    // Keep every original command ID in the dual receipt; no truncated prefix.
    if(orders>384)return false;
    dst=std::move(rows);
    return true;
}
Json memberInfo(const Member& row,bool mia){
    Json o={{"fleet_id",row.id},{"native_eligible",row.eligible},{"missing_before",row.wasMissing}};
    if(!mia)o["order_ids_before"]=row.orders;
    return o;
}
} // anonymous

bool Profile(Ptr b,bool mia) noexcept {
    const auto& l=mia?home:cancel;
    if(!b||Pointer(b+l.table)!=b+l.drop||Pointer(b+l.table+0x40)!=b+l.check||Pointer(b+l.table+0x48)!=b+l.run||
       Pointer(b+l.table+0xa0)!=b+l.writer||Pointer(b+l.table+0xa8)!=b+l.reader||
       Pointer(b+l.drop)!=0x83485708245c8948ULL||Pointer(b+l.factory)!=0x000040b928ec8348ULL||
       Pointer(b+l.writer)!=0x83485708245c8948ULL||Pointer(b+l.reader)!=l.readBytes||
       Pointer(b+l.check)!=0x74894808245c8948ULL||!m56::effects::entry(b,l.run,l.runBytes)||
       Pointer(b+insertIds)!=0x6c894818245c8948ULL)return false;
    // All observed UI paths construct type 1. Combat emergency FTL has a
    // separate retreat command and its own cooldown and combat checks.
    return mia?(Pointer(b+0x610a8d)==0x48000000013840c7ULL&&Pointer(b+0x115eb7e)==0x4800000001df45c7ULL&&
          Pointer(b+0xb63009)==0x83c0334538566348ULL&&Pointer(b+0xb6302b)==0xc78348002356c0e8ULL&&
          Pointer(b+0xd99380)==0x818b20ec83485340ULL&&Pointer(b+0xd986f0)==0x74894810245c8948ULL):
        (Pointer(b+0xb5367a)==0x542ce8cb8b4807b2ULL&&Pointer(b+0xd88ab0)==0x83485620245c8948ULL);
}

bool Decode(Ptr b,Id c,Ptr at,bool mia,Json& p) {
    if(!Profile(b,mia)||!at||c==UINT32_MAX)return false;
    const auto array=at+(mia?missing::fleets:clear::fleets);
    const auto n=number(array+0x14);
    const Ptr ids=Pointer(array+8);
    if(!n||n>MaxFleets||!ids)return false;
    Selection s{mia,{}};
    for(Id i=0;i<n;++i)if(!s.add(number(ids+4*i)))return false;
    if(!matches(b,c,at,s))return false;
    p=s.payload();
    return true;
}
bool Capture(Ptr b,Id c,const Json& p,Witness& before) {
    const auto s=Parse(p);
    return s&&Profile(b,s->mia)&&inspect(b,c,*s,before)&&
        std::ranges::any_of(before,[](const auto& x){return x.eligible;});
}
bool Result(Ptr b,Id c,const Json& p,const Witness& before,Json& e) {
    const auto s=Parse(p);
    if(!s||before.size()!=s->ids.size()||!Profile(b,s->mia))return false;
    auto results=Json::array();
    unsigned count=0;
    for(const auto& old:before){
        if(old.id!=s->ids[results.size()])return false;
        auto row=memberInfo(old,s->mia);
        bool confirmed=false;
        const auto f=space::ReadFleet(b,c,old.id);
        const bool same=f.fleet==old.fleet&&f.owned&&f.controlled&&authority::OwnFleet(b,c,old.id);
        if(!same)row["reason"]="fleet_identity_or_control_changed";
        else if(s->mia){
            const auto state=military::ReadAbsence(f.fleet);
            if(state){
                row["missing_after"]=state->active;
                if(state->active)row["mia_type_raw"]=state->type;
                if(state->scheduled()){
                    row["return_hours_raw"]=state->hours;
                    row["scheduled_return"]=state->date();
                }
                confirmed=old.eligible&&!old.wasMissing&&state->type==1&&state->scheduled();
            }
        }else if(f.orders_readable){
            const auto empty=Pointer(b+0x3358200);
            const bool cleared=!f.order_count&&f.orders.empty()&&empty&&
                Pointer(f.fleet+0x2c8)==empty&&number(f.fleet+0x2e4)==0;
            row["queue_empty_after"]=cleared;
            row["order_count_after"]=f.order_count;
            confirmed=old.eligible&&!old.orders.empty()&&cleared;
        }
        row["confirmed"]=confirmed;
        if(confirmed)++count;
        else if(!row.contains("reason"))row["reason"]=old.eligible?"transition_unconfirmed":"native_ineligible_before";
        results.push_back(std::move(row));
    }
    e.update({{"fleet_id",s->ids.front()},{"fleet_results",std::move(results)},{"confirmed_count",count},
        {"completed",count==s->ids.size()}});
    if(s->mia)e["arrival_observed"]=nullptr;
    return true;
}

Json Dispatch(Ptr b,Id c,const Json& p,bool submit,const std::function<bool()>& live,Ptr* detach) {
    Json out={{"status","invalid_request"},{"currently_available",false},{"submitted",false}};
    const auto s=Parse(p);
    if(!s||!live||(detach&&(submit||*detach)))return out;
    out["arguments"]=s->payload();
    out["status"]="unavailable";
    if(!live()||!Profile(b,s->mia))return out;
    Witness before,again;
    if(!inspect(b,c,*s,before)){
        out["reason"]="fleet_identity_or_complete_queue_unavailable";
        out["max_combined_order_ids"]=384;
        return out;
    }
    Command cmd(b,s->mia);
    bool valid{};
    if(!cmd.fill(c,s->ids.data(),static_cast<Id>(s->ids.size()))||!matches(b,c,cmd.at,*s)||!cmd.check(valid))return out;
    auto rows=Json::array();
    for(const auto& x:before)rows.push_back(memberInfo(x,s->mia));
    const bool any=std::ranges::any_of(before,[](const auto& x){return x.eligible;});
    if(valid!=any||!live())return out;
    out.update({{"status","ok"},{"native_valid",valid},{"currently_available",valid},
        {"all_members_eligible",std::ranges::all_of(before,[](const auto& x){return x.eligible;})},
        {"fleet_results",std::move(rows)},{"fleet_id",s->ids.front()}});
    if(!valid){
        out["reason"]="no_eligible_fleet";
        if(submit)out["status"]="rejected";
        return out;
    }
    if(!submit&&!detach)return out;
    if(!inspect(b,c,*s,again)||before!=again||!matches(b,c,cmd.at,*s)||!cmd.check(valid)||!valid||!live()){
        out.update({{"status","unavailable"},{"currently_available",false},{"reason","fleet_or_authority_changed"}});
        return out;
    }
    if(detach){*detach=std::exchange(cmd.at,0);return out;}
    out.update({{"status","outcome_unknown"},{"submitted",true},{"do_not_retry",true},
        {"readback_confirmed",false},{"completion_confirmed",false}});
    if(!cmd.execute()||!live()||!Result(b,c,p,before,out))return out;
    const auto done=out.at("completed").get<bool>();
    out.update({{"native_accepted",true},{"readback_confirmed",done},{"completion_confirmed",done},
        {"completion_basis",s->mia?"mia_started_and_return_scheduled":"native_queue_cleared"}});
    if(done)out["status"]="ok";
    else out["reason"]="fleet_group_not_fully_observed";
    return out;
}
} // namespace ai_player::fleet_group
