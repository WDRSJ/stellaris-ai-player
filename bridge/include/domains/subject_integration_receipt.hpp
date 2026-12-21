#pragma once
#include "domains/subject_integration.hpp"
#include "core/authority.hpp"
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#ifdef M56_PRODUCTION
#include <MinHook.h>
#include <intrin.h>
#endif

namespace ai_player::subject_integration {
enum class Stage:std::uint8_t {Running,Finishing,Integrated,Cancelled,Lost};
struct Watch {
    Ptr b{},world{},owner{},child{},object{};
    Id actor{InvalidId},subject{InvalidId},started{},subjectSince{};
    std::atomic<Stage> state{Stage::Running};
    std::atomic<Id> finished{};
    bool Tracking()const noexcept{
        const auto s=state.load();
        return s==Stage::Running||s==Stage::Finishing;
    }
    bool Current()const noexcept{
        Ptr load{};
        Id now{};
        return world&&object&&owner&&actor!=subject&&actor!=InvalidId&&subject!=InvalidId&&
            Is(b+sdk::glob::g_CurrentGameState,world)&&Read(b+sdk::glob::s_pLoadGameProgress,load)&&!load&&
            Read(world+sdk::rt::CGameState_date_hours,now)&&now>=started&&Country(b,actor)==owner&&
            authority::Actor(b,actor,owner);
    }
    bool SameEntry()const {
        Entry entry;
        return Current()&&child&&Country(b,subject)==child&&Is(child+nation::subject_date,subjectSince)&&
            Link(b,actor,subject,true)&&entry.Open(b,actor,subject)&&entry.object==object;
    }
    void Lost()noexcept{
        auto stage=state.load();
        while((stage==Stage::Running||stage==Stage::Finishing)&&!state.compare_exchange_weak(stage,Stage::Lost)){}
    }
    void Mark(Stage next)noexcept{
        Id now{};
        if(!Current()||!Read(world+sdk::rt::CGameState_date_hours,now)){Lost();return;}
        auto old=Stage::Running;
        finished=now;
        state.compare_exchange_strong(old,next);
    }
    void Sample()noexcept{
        if(!Tracking())return;
        try{
            if(!Current()){Lost();return;}
            if(state==Stage::Running){
                if(!SameEntry()&&state==Stage::Running)Lost();
                return;
            }
            // 8D4440 dispatched on_subject_integrated. 7C64DF destroys
            // the integration *after* the callback. Wait until the same
            // actor's integration and subject rosters both prove removal.
            Entry after;
            std::vector<Id> ids;
            if(!after.Open(b,actor,subject)||!dt::Array(owner+nation::subjects,65536,ids))return;
            if(after.object){
                if(after.object!=object)Lost();
                return;
            }
            if(std::find(ids.begin(),ids.end(),subject)!=ids.end())return;
            const auto table=engine::OpenReferenceTable(b,sdk::db::CCountry);
            const auto index=subject&sdk::rt::TPdxRef_index_mask;
            Ptr live{};
            if(!table.slots||index>=table.capacity||!Read(table.slots+index*sdk::rt::TPdxRefDatabase_slot_size+
               sdk::rt::TPdxRefDatabase_slot_object,live))return;
            if(live){
                Id id{},overlord{};
                if(!Read(live+sdk::rt::CCountry_id,id))return;
                if(id==subject&&(live!=child||!Read(live+nation::overlord,overlord)||overlord==actor))return;
            }
            if(Current()){
                auto stage=Stage::Finishing;
                state.compare_exchange_strong(stage,Stage::Integrated);
            }
        }catch(...){Lost();}
    }
    void Describe(J& out)const{
        const auto stage=state.load();
        out["subject_integration_state"]=stage==Stage::Running?"active":stage==Stage::Finishing?
            "awaiting_removal":stage==Stage::Integrated?"integrated":stage==Stage::Cancelled?"cancelled":"outcome_unknown";
        out["subject_integration_active"]=stage==Stage::Running?J(true):
            stage==Stage::Integrated||stage==Stage::Cancelled?J(false):J(nullptr);
        out["subject_integration_completed"]=stage==Stage::Integrated?J(true):stage==Stage::Cancelled?J(false):J(nullptr);
        out["subject_integration_started_hours_raw"]=started;
        if(stage==Stage::Integrated||stage==Stage::Cancelled){
            out["subject_integration_finished_hours_raw"]=finished.load();
            out["subject_integration_completion_source"]=stage==Stage::Integrated?
                "same_integration_native_completion_and_subject_removed":"same_integration_cancelled_by_native_action";
        }
    }
};
using Witness=std::shared_ptr<Watch>;
using Index=std::pair<Ptr,Id>;
inline std::mutex lock;
inline std::map<Index,std::weak_ptr<Watch>> active;
inline std::atomic_bool installed{};
inline void Clear()noexcept{
    try{
        std::lock_guard guard(lock);
        for(auto& [key,weak]:active)if(auto ticket=weak.lock())ticket->Lost();
        active.clear();
    }catch(...){}
}
inline Witness Existing(Ptr owner,Id subject)noexcept{
    try{
        std::lock_guard guard(lock);
        auto found=active.find({owner,subject});
        if(found==active.end())return {};
        auto ticket=found->second.lock();
        if(!ticket||!ticket->Tracking()){active.erase(found);return {};}
        return ticket;
    }catch(...){return {};}
}
inline Witness Begin(Ptr b,Ptr world,Id actor,Id subject,const Entry& order){
    auto next=std::make_shared<Watch>();
    next->b=b;next->world=world;next->actor=actor;next->subject=subject;next->owner=order.owner;
    next->object=order.object;next->child=Country(b,subject);
    if(!installed||!Read(world+sdk::rt::CGameState_date_hours,next->started)||!next->child||
       !Read(next->child+nation::subject_date,next->subjectSince)||!next->SameEntry()){
        next->Lost();return next;
    }
    std::lock_guard guard(lock);
    for(auto it=active.begin();it!=active.end();){
        const auto ticket=it->second.lock();
        if(!ticket||!ticket->Tracking())it=active.erase(it);
        else ++it;
    }
    auto& previous=active[{order.owner,subject}];
    if(auto prior=previous.lock())prior->Lost();
    previous=next;
    return next;
}
#ifdef M56_PRODUCTION
namespace observation {
inline bool (*start)(Ptr,Ptr){};
inline void (*finish)(Ptr){};
inline void (*cancel)(Ptr){};
inline Ptr image{};
inline bool Start(Ptr owner,Ptr ref){
    // A replacement can reuse a just-freed object in the same game hour.
    // Invalidate the old witness even if the numeric pointer is identical.
    Id id{};
    auto prior=installed&&Read(ref,id)?Existing(owner,id):Witness{};
    const bool ok=start(owner,ref);
    if(ok&&prior)prior->Lost();
    return ok;
}
inline void Cancel(Ptr offer){
    Witness ticket;
    try{
        Id actor{},subject{};
        if(installed&&Is(offer,image+0x25BB768)&&Read(offer+0x20,actor)&&Read(offer+0x24,subject)){
            ticket=Existing(Country(image,actor),subject);
            if(ticket&&(ticket->state!=Stage::Running||!ticket->SameEntry()))ticket.reset();
        }
    }catch(...){ticket.reset();}
    cancel(offer);
    try{
        if(ticket){
            Entry after;
            if(ticket->Current()&&after.Open(image,ticket->actor,ticket->subject)&&!after.object&&
               Link(image,ticket->actor,ticket->subject,true))ticket->Mark(Stage::Cancelled);
        }
    }catch(...){if(ticket)ticket->Lost();}
}
inline void Finish(Ptr object){
    Witness ticket;
    try{
        Id subject{};
        if(installed&&reinterpret_cast<Ptr>(_ReturnAddress())==image+0x8D442B&&
           Is(object,image+0x2590100)&&Read(object+0x10,subject)){
            ticket=Existing(Pointer(object+8),subject);
            if(ticket&&(ticket->state!=Stage::Running||ticket->object!=object||!ticket->SameEntry()))ticket.reset();
        }
    }catch(...){ticket.reset();}
    finish(object);
    if(ticket)ticket->Mark(Stage::Finishing);
}
struct Hook {Ptr rva;void* observer;void** original;};
inline Hook hooks[]{
    {0x81A890,reinterpret_cast<void*>(&Start),reinterpret_cast<void**>(&start)},
    {0xC324B0,reinterpret_cast<void*>(&Cancel),reinterpret_cast<void**>(&cancel)},
    {0x8D4440,reinterpret_cast<void*>(&Finish),reinterpret_cast<void**>(&finish)}
};
}
inline void Remove()noexcept{
    installed=false;
    for(auto& hook:observation::hooks)if(*hook.original)MH_DisableHook(reinterpret_cast<void*>(observation::image+hook.rva));
    Clear();
}
inline void Install(Ptr b)noexcept{
    if(installed||!Profile(b)||Pointer(b+0x81A890)!=0x83485708245C8948ULL||
       Pointer(b+0x81A93F)!=0xC35F20C4834801B0ULL||Pointer(b+0xC324B0)!=0x6C894810245C8948ULL||
       Pointer(b+0xC32562)!=0x00002FAC938B10FFULL||Pointer(b+0xC325AE)!=0x8B4800002FAC8389ULL||
       Pointer(b+0x7C64C6)!=0x74C0840010DE35E8ULL||Pointer(b+0x7C64DF)!=0x00002FAC8E8B10FFULL||
       Pointer(b+0x8D441D)!=0x8B48107C18433948ULL||Pointer(b+0x8D4426)!=0x4801B000000015E8ULL||
       Pointer(b+0x8D4440)!=0x74894808245C8948ULL||Pointer(b+0x8D481B)!=0x5885C74810468B41ULL||
       Pointer(b+0x8D4849)!=0x4820488B08468B49ULL||Pointer(b+0x8D488D)!=0x4801CBB7BC158D48ULL||
       Pointer(b+0x8D48B3)!=0x834890FFC70678E8ULL||Pointer(b+0x8D496E)!=0x4801CBB76B158D48ULL)return;
    observation::image=b;
    for(auto& hook:observation::hooks){
        auto address=reinterpret_cast<void*>(b+hook.rva);
        if(MH_CreateHook(address,hook.observer,hook.original)!=MH_OK||MH_EnableHook(address)!=MH_OK){
            Remove();return;
        }
    }
    installed=true;
}
#endif
} // namespace ai_player::subject_integration
