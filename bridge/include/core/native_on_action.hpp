#pragma once
#include "sdk/access.hpp"
#include <MinHook.h>
#include <array>
#include <atomic>
#include <intrin.h>
#include <mutex>

namespace ai_player::native_on_action {
using Ptr=std::uintptr_t;
// Observe only an explicitly profiled call to COnActionManager. The game
// retains ownership of both arguments. Never copy a scope into a later tick.
struct Site {
    Ptr returnRva,callPrefix;
    void (*observe)(Ptr base,Ptr returnRva,Ptr name,Ptr scope) noexcept;
};
template<size_t N> bool Name(Ptr text,const char (&expected)[N]) noexcept {
    engine::PdxString raw{};
    if(!text||!engine::Read(text+offsetof(engine::detail::CString,text),raw)||
       raw.size!=N-1||raw.capacity<raw.size)return false;
    char buffer[N]{};
    if(raw.capacity>=sizeof(raw.inline_text)){
        if(!engine::Copy(buffer,raw.heap_text,N))return false;
        return std::memcmp(buffer,expected,N)==0;
    }
    return N<=sizeof(raw.inline_text)&&std::memcmp(raw.inline_text,expected,N)==0;
}
namespace detail {
inline constexpr Ptr Dispatch=0x544f30;
// 544F8F tail-calls 544FF0. Preserve the fifth stack argument read at 545048.
using Fn=bool(*)(Ptr,Ptr,Ptr,std::uint32_t,Ptr);
inline std::atomic<Fn> next{};
inline std::atomic<Ptr> image{};
inline std::array<std::atomic<const Site*>,32> sites{};
inline std::atomic_size_t high{};
inline std::mutex gate;
inline bool enabled{};
__declspec(noinline) inline bool OnDispatch(Ptr manager,Ptr name,Ptr scope,std::uint32_t flags,Ptr aux){
    const auto base=image.load(),caller=reinterpret_cast<Ptr>(_ReturnAddress())-base;
    const auto end=high.load();
    for(size_t i=0;i<end;++i){
        const auto* site=sites[i].load();
        if(site&&site->returnRva==caller)site->observe(base,caller,name,scope);
    }
    return next.load()(manager,name,scope,flags,aux);
}
}
// A static Site cannot expire while an in-flight game thread is reading it.
template<const Site& S> bool Attach(Ptr base) noexcept {
    using namespace detail;
    static_assert(S.returnRva>=5);
    if(!base||!S.observe||engine::Pointer(base+S.returnRva-5)!=S.callPrefix||
       engine::Pointer(base+0x544f8f)!=0x7b83480000005ce9ULL||
       engine::Pointer(base+0x545048)!=0x0000008024ac8b4cULL)return false;
    std::int32_t displacement{};
    if((S.callPrefix&0xff)!=0xe8||!engine::Read(base+S.returnRva-4,displacement)||
       S.returnRva+displacement!=Dispatch)return false;
    std::lock_guard lock(gate);
    size_t index=sites.size();
    for(size_t i=0;i<sites.size();++i){
        const auto* current=sites[i].load();
        if(current==&S)return enabled&&image.load()==base;
        if(!current&&index==sites.size())index=i;
    }
    if(index==sites.size()||(image.load()&&image.load()!=base))return false;
    auto* target=reinterpret_cast<void*>(base+Dispatch);
    if(!next.load()){
        void* original{};
        if(engine::Pointer(base+Dispatch)!=0x74894810245c8948ULL||
           MH_CreateHook(target,reinterpret_cast<void*>(&OnDispatch),&original)!=MH_OK||!original)return false;
        next.store(reinterpret_cast<Fn>(original));
        image.store(base);
    }
    if(!enabled&&MH_EnableHook(target)!=MH_OK)return false;
    enabled=true;
    sites[index].store(&S);
    if(index>=high.load())high.store(index+1);
    return true;
}
template<const Site& S> void Detach() noexcept {
    using namespace detail;
    std::lock_guard lock(gate);
    size_t limit{};
    for(size_t i=0;i<sites.size();++i){
        if(sites[i].load()==&S)sites[i].store(nullptr);
        if(sites[i].load())limit=i+1;
    }
    high.store(limit);
    if(enabled&&!limit&&MH_DisableHook(reinterpret_cast<void*>(image.load()+Dispatch))==MH_OK)
        enabled=false;
}
}
