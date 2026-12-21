#pragma once
#include "domains/economy_research.hpp"
#include "hooks/research_picker.hpp"
#include <atomic>

namespace ai_player::research_cancel {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
namespace spec=sdk::cmd::cancel_research_technology_command;
static_assert(sdk::kExeTimestamp==0x6B12A621 && spec::kSize==0x30 &&
    spec::country==0x20 && spec::technology==0x28);
constexpr Ptr Drop=0x1CAF90, Check=0x78A300, Execute=0x78A150;
struct Site {Ptr rva,bytes;};
// The native validator checks technology and country validity, *not*
// queue membership, AI ownership or the proposed replacement.
constexpr Site sites[]={
    {spec::kFactoryRva,0x000030B928EC8348ULL},{Drop,0x8D4820EC83485340ULL},
    {0x7A1613,0x4801DE6E76058D48ULL},{Check,0x8B4820EC83485340ULL},
    {0x78A323,0x25C08B4120438B44ULL},{0x78A347,0x8B48077420413944ULL},
    {0x78A354,0x18C1834818418B48ULL},{Execute,0x4155415441575540ULL},
    {0x78A19D,0xA0A08D4C28768B4DULL},{0x78A1B0,0xC0B60F000D166BE8ULL},
    {0x78A1E3,0x74CE3B49184E8B48ULL},{0x78A272,0x8463490017A2C9E8ULL},
    {0x78A2DE,0x5C8B480017501DE8ULL},{0x85EC40,0x57565510245C8948ULL},
    {0x8FF0C0,0x6C894808245C8948ULL},{0x8FF1E0,0x74894808245C8948ULL},
    {0x85B820,0x74894808245C8948ULL}
};
// Only the P0 installer publishes a binding, after verifying both native
// entrypoints before and after installation. Never accept an arbitrary jump.
inline std::atomic<Ptr> observerImage{},observerBytes{};
inline bool Profile(Ptr b) noexcept {
    if (!b || b>UINTPTR_MAX-0x3500000) return false;
    for (auto site:sites) {
        const auto actual=engine::Pointer(b+site.rva);
        if(actual==site.bytes)continue;
        if(site.rva!=Execute||observerImage.load()!=b||observerBytes.load()!=actual||
           (actual&0xff)!=0xe9||(actual>>40)!=(site.bytes>>40))return false;
    }
    const auto vt=b+spec::kVtableRva;
    return engine::Pointer(vt)==b+Drop && engine::Pointer(vt+64)==b+Check && engine::Pointer(vt+72)==b+Execute;
}
struct Single {
    Ptr technology,item;
    Id start;
    bool operator==(const Single&) const=default;
};
inline std::optional<Single> Only(Ptr status, unsigned area) noexcept {
    auto q=ReadResearchQueue(status,area,NativeInvalidResearchChoice());
    Id project{},start{};
    if (!q || q->count!=1 || q->index || !q->item || !IsValidResearchChoice(q->technology) ||
        !engine::Read(q->item+sdk::ent::CTechQueueItem::special_project,project) || project!=engine::InvalidId ||
        !engine::Read(q->item+0x24,start)) return {};
    return Single{q->technology,q->item,start};
}
// 8FF14B checks prerequisites before the independent occupied-queue test.
inline bool Prerequisites(Ptr b,Ptr country,Ptr tech) noexcept {
    if (!Profile(b) || !country || !tech) return false;
    __try {return reinterpret_cast<bool(*)(Ptr,Ptr,void*)>(b+0x85EC40)(tech,country,nullptr);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct Command {
    Ptr b,object{};
    ~Command() noexcept {
        __try { if (object) reinterpret_cast<Ptr(*)(Ptr,unsigned)>(b+Drop)(object,1); }
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Matches(Id country,Ptr tech) const noexcept {
        Id sender{},owner{};
        return object && engine::Pointer(object)==b+spec::kVtableRva &&
            engine::Read(object+8,sender) && sender==engine::InvalidId &&
            engine::Read(object+spec::country,owner) && owner==country &&
            engine::Pointer(object+spec::technology)==tech;
    }
    const char* Validate(Id country,Ptr tech) noexcept {
        constexpr auto unavailable="native_cancel_validation_unavailable";
        if (!Profile(b)) return unavailable;
        __try {
            object=reinterpret_cast<Ptr(*)()>(b+spec::kFactoryRva)();
            if (!Matches(engine::InvalidId,NativeInvalidResearchChoice())) return unavailable;
            *reinterpret_cast<Id*>(object+spec::country)=country;
            *reinterpret_cast<Ptr*>(object+spec::technology)=tech;
            if (!reinterpret_cast<bool(*)(Ptr,void*)>(b+Check)(object,nullptr)) return "native_cancel_rejected";
            return Matches(country,tech) ? nullptr : unavailable;
        } __except(EXCEPTION_EXECUTE_HANDLER){return unavailable;}
    }
    bool Run() const noexcept {
        __try {reinterpret_cast<void(*)(Ptr)>(b+Execute)(object);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
}
