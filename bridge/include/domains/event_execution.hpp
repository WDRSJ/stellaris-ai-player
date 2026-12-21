#pragma once
#include "sdk/access.hpp"
#include <atomic>
#ifdef M56_PRODUCTION
#include <MinHook.h>
#include <intrin.h>
#endif
namespace ai_player::event_execution {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using engine::Read;
using engine::Pointer;
namespace select=sdk::cmd::select_event_option;
namespace post=sdk::cmd::execute_event_after_command;
enum Path:unsigned { Effect=1,After=2,ForcedAfter=4 };
struct Call {
    Ptr command{},state{},event{};
    Id id{},definition{},option{};
    bool operator==(const Call&) const = default;
};
struct Track {
    Call call{};
    unsigned seen{},duplicate{};
    void mark(const Call& current,unsigned path) noexcept {
        if(call.command && current==call){
            duplicate|=seen&path;
            seen|=path;
        }
    }
    bool complete(bool dialog) const noexcept {
        return !duplicate&&seen==(dialog?Effect:Effect|After);
    }
};
// The paired observer brackets a single Execute() on this thread. Never
// infer another command's effects from a matching option number alone.
inline thread_local Track current;
using Callback=void(*)(const Call&,unsigned) noexcept;
inline std::atomic<Callback> sink{};
using Admission=bool(*)(const Call&) noexcept;
inline std::atomic<Admission> admit{};
inline std::atomic_bool installed{};
inline bool Ready() noexcept {return installed.load();}
#ifdef M56_PRODUCTION
inline Ptr image{};
using EffectFn=Ptr(*)(Ptr,Ptr,Id,Id,Ptr);
using AfterFn=Ptr(*)(Ptr,Ptr);
inline EffectFn effect{};
inline AfterFn after{};
inline Call identify(Ptr definition,Ptr scope,Id option,bool forced) noexcept {
    static_assert(select::scope==0x30 && post::scope==select::scope);
    if(!Ready()||!scope||!definition)return {};
    const auto cmd=scope-select::scope;
    Call out{cmd,Pointer(image+sdk::glob::g_CurrentGameState),definition};
    Id human{},key{};
    if(!out.state||Pointer(cmd)!=image+(forced?post::kVtableRva:select::kVtableRva)||
       !Read(cmd+(forced?post::human:select::human),human)||human!=engine::InvalidId||
       !Read(cmd+(forced?post::id:select::id),out.id)||!out.id||out.id>INT32_MAX||
       !Read(cmd+select::event,out.definition)||!Read(definition+8,key)||key!=out.definition||
       (!forced&&(!Read(cmd+select::option,out.option)||out.option>=64||
                    (option!=engine::InvalidId&&out.option!=option))))return {};
    if(forced)out.option=engine::InvalidId;
    return out;
}
inline void done(const Call& call,unsigned path) noexcept {
    if(!call.command||!Ready()||Pointer(image+sdk::glob::g_CurrentGameState)!=call.state)return;
    current.mark(call,path);
    if(auto f=sink.load())f(call,path);
}
// Only count a returned native call from the exact select/after command.
// Script functions are never called here to preview or repeat an effect.
inline Ptr onEffect(Ptr event,Ptr scope,Id index,Id mode,Ptr extra){
    const auto call=reinterpret_cast<Ptr>(_ReturnAddress())==image+0xaaca86&&!mode&&!extra?
        identify(event,scope,index,false):Call{};
    // A script may remove its own planet, leader or situation. Validate the
    // SP recipient's copied scope before it runs. Paired and site observers
    // have already bound an exact Execute call in current.
    const auto check=admit.load();
    const bool witnessed=call.command&&(current.call.command||!check||check(call));
    const auto result=effect(event,scope,index,mode,extra);
    if(witnessed)done(call,Effect);
    return result;
}
inline Ptr onAfter(Ptr event,Ptr scope){
    const auto caller=reinterpret_cast<Ptr>(_ReturnAddress());
    const bool forced=caller==image+0xaad854;
    const auto call=forced||caller==image+0xaaca9f?identify(event,scope,engine::InvalidId,forced):Call{};
    const auto result=after(event,scope);
    done(call,forced?ForcedAfter:After);
    return result;
}
inline bool Install(Ptr b) noexcept {
    if(Ready())return b==image;
    if(!b||Pointer(b+0x9fe5f0)!=0x6c894810245c8948ULL||Pointer(b+0x9fe230)!=0x6c894810245c8948ULL||
       Pointer(b+0x9fe60c)!=0x48bfe98b48fa8b4cULL||Pointer(b+0x9fe6ca)!=0x8948900012f4e1e8ULL||
       Pointer(b+0xaaca7a)!=0xe8ce8b4930538d48ULL||Pointer(b+0xaaca81)!=0xad3844fff51b6ae8ULL||
       Pointer(b+0xaaca93)!=0xe8ce8b4930538d48ULL||Pointer(b+0xaaca9a)!=0xae3845fff51791e8ULL||
       Pointer(b+0xaad84f)!=0xe48445fff509dce8ULL||Pointer(b+0xaacf35)!=0xb60f90ff85d456e8ULL||
       Pointer(b+0x9f9751)!=0x45c7000001949189ULL||Pointer(b+0xaac818)!=0x287b83fff4cf03e8ULL)return false;
    image=b;
    const auto opt=reinterpret_cast<void*>(b+0x9fe5f0),postStep=reinterpret_cast<void*>(b+0x9fe230);
    if(MH_CreateHook(opt,reinterpret_cast<void*>(&onEffect),reinterpret_cast<void**>(&effect))!=MH_OK)return false;
    if(MH_CreateHook(postStep,reinterpret_cast<void*>(&onAfter),reinterpret_cast<void**>(&after))!=MH_OK){
        MH_RemoveHook(opt);return false;
    }
    if(MH_EnableHook(opt)!=MH_OK||MH_EnableHook(postStep)!=MH_OK){
        MH_DisableHook(opt);MH_DisableHook(postStep);
        MH_RemoveHook(postStep);MH_RemoveHook(opt);return false;
    }
    installed=true;return true;
}
inline void Remove() noexcept {
    sink.store(nullptr);
    admit.store(nullptr);
    if(installed.exchange(false)){
        MH_DisableHook(reinterpret_cast<void*>(image+0x9fe230));
        MH_DisableHook(reinterpret_cast<void*>(image+0x9fe5f0));
    }
}
#else
inline bool Install(Ptr) noexcept{return false;}
#endif
}
