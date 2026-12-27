#pragma once
#include "sdk/access.hpp"
#include <optional>
#include <string>

namespace ai_player::archive_choice {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using engine::Pointer;
using engine::InvalidId;
namespace site=sdk::cmd::set_site_event_expired_command;
namespace operation=sdk::cmd::set_operation_event_expired_command;
namespace rift=sdk::cmd::set_astral_rift_event_effects_command;
static_assert(rift::astral_rift==0x20&&rift::event==0x28&&rift::kSize==0x48);
namespace choose=sdk::cmd::select_event_option;
namespace openEvent=sdk::ent::COpenPlayerEvent;
static_assert(site::event_effects==0x40&&site::kSize==0x60&&operation::event_effects==0x38&&operation::kSize==0x60);
struct ChoiceCommand {
    Ptr image,table,factory,check,run,destroy,value{};
    ChoiceCommand(Ptr b,Ptr vt,Ptr create,Ptr validate,Ptr execute,Ptr release)noexcept:
        image(b),table(vt),factory(create),check(validate),run(execute),destroy(release){}
    ChoiceCommand(const ChoiceCommand&)=delete;
    ChoiceCommand& operator=(const ChoiceCommand&)=delete;
    ~ChoiceCommand() noexcept {
        __try { if(value&&Pointer(value)==image+table)reinterpret_cast<Ptr(*)(Ptr,unsigned)>(image+destroy)(value,1); }
        __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    bool Open() noexcept {
        __try {
            if(value)return false;
            value=reinterpret_cast<Ptr(*)()>(image+factory)();
            return value&&Pointer(value)==image+table;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    bool FillArchive(Id ref,Ptr handle,const char* text,std::size_t size,Id country=InvalidId) const noexcept {
        __try {
            if(!handle||ref==InvalidId||!text||size>4096)return false;
            // 128139A..12813DC uses a byte vector with no trailing NUL.
            // The append helper reserves and owns the vector's storage.
            if(table==rift::kVtableRva){
                if(country!=InvalidId||Pointer(value+0x30)!=image+0x24E8CA0||Pointer(value+0x38)||Pointer(value+0x40))return false;
                *reinterpret_cast<Id*>(value+rift::astral_rift)=ref;
                *reinterpret_cast<Ptr*>(value+rift::event)=handle;
                reinterpret_cast<void(*)(Ptr,const char*,Id)>(image+0x1D0F0A0)(value+0x30,text,static_cast<Id>(size));
                Id stored{};
                return engine::Read(value+0x44,stored)&&stored==size;
            }
            const bool spy=table==operation::kVtableRva;
            if(spy) {
                if(country==InvalidId)return false;
                *reinterpret_cast<Id*>(value+operation::country)=country;
                *reinterpret_cast<Id*>(value+operation::espionage_operation)=ref;
                *reinterpret_cast<Ptr*>(value+operation::event)=handle;
            }else{
                if(table!=site::kVtableRva||country!=InvalidId)return false;
                *reinterpret_cast<Id*>(value+site::archaeological_site)=ref;
                *reinterpret_cast<Ptr*>(value+site::event)=handle;
            }
            // The SDK string field addresses the inner std::string.
            // 799334 / 1EE5614 pass its enclosing CString instead.
            // 174302 expects the capacity at this + 0x28.
            const auto at=value+(spy?operation::event_effects:site::event_effects)-0x10;
            if(Pointer(at+0x28)!=15||Pointer(at+0x20))return false;
            return reinterpret_cast<Ptr(*)(Ptr,const char*,std::size_t)>(image+sdk::fn::CString_Assign)(at,text,size)==at;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    template<class Row>bool FillSelection(const Row& row,Id event,Id option,Ptr scope=0) const noexcept {
        __try {
            *reinterpret_cast<Id*>(value+choose::event)=row.definitionId;
            *reinterpret_cast<Id*>(value+choose::option)=option;
            *reinterpret_cast<Id*>(value+choose::id)=event;
            *reinterpret_cast<Id*>(value+choose::human)=InvalidId;
            reinterpret_cast<void(*)(Ptr,Ptr)>(image+sdk::fn::CEventScope_Copy)(
                value+choose::scope,scope?scope:row.open+openEvent::scope);
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    bool Valid() const noexcept {
        __try { return reinterpret_cast<bool(*)(Ptr,void*)>(image+check)(value,nullptr); }
        __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    bool Run() const noexcept {
        __try { reinterpret_cast<void(*)(Ptr)>(image+run)(value);return true; }
        __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
};

inline bool SelectionHistory(Ptr world,Id event,Id option,bool afterSelection=true){
    constexpr Ptr History=0x1a0;
    const auto data=Pointer(world+History);
    Id count{},after{};
    if(!engine::Read(world+History+12,count)||count>4096||(count&&!data))return false;
    bool found=false;
    for(Id i=0;i<count;++i){
        const auto row=data+i*0x18;
        Id id{},human{},index{};
        if(!engine::Read(row+8,id))return false;
        if(id!=event)continue;
        if(!afterSelection||found||!engine::Read(row+12,human)||human!=InvalidId||!engine::Read(row+16,index)||index!=option)return false;
        found=true;
    }
    return found==afterSelection&&Pointer(world+History)==data&&engine::Read(world+History+12,after)&&after==count;
}

inline std::optional<std::string> ReadArchiveText(Ptr string){
    engine::PdxString native{};
    if(!engine::Read(string,native)||native.size>native.capacity||native.size>4096)return {};
    auto text=engine::String(string);
    if(text.size()!=native.size||text.find('\0')!=text.npos)return {};
    return text;
}

inline bool SameScope(Ptr image,Ptr command,Ptr source) noexcept {
    // The restored scope uses native tagged references. A local-only object
    // would not be a safe substitute for the same typed reference on the Peer.
    constexpr auto Type=sdk::rt::CEventScope_type,IdField=sdk::rt::CEventScope_id;
    for(auto link:{std::ptrdiff_t(0),sdk::rt::CEventScope_root,sdk::rt::CEventScope_from,sdk::rt::CEventScope_prev}){
        const auto lhs=link?Pointer(command+link):command;
        const auto rhs=link?Pointer(source+link):source;
        if(lhs==rhs&&link)continue;
        std::uint64_t firstType{},secondType{};
        Id first{},second{};
        if(!lhs||!rhs||Pointer(lhs)!=image+0x255ddb8||Pointer(rhs)!=image+0x255ddb8||
            !engine::Read(lhs+Type,firstType)||!engine::Read(rhs+Type,secondType)||firstType!=secondType||
            !engine::Read(lhs+IdField,first)||!engine::Read(rhs+IdField,second)||first!=second)return false;
        if(firstType!=0x8000000&&Pointer(lhs+sdk::rt::CEventScope_local)!=Pointer(rhs+sdk::rt::CEventScope_local))return false;
        if(firstType==0x8000000&&Pointer(lhs+0x24)!=Pointer(rhs+0x24))return false;
    }
    return true;
}
} // namespace ai_player::archive_choice
