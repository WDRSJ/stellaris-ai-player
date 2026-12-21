#pragma once
#include "sdk/access.hpp"
#include <cstddef>
#include <cstdint>

namespace ai_player::native_scope {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using Kind=std::uint64_t;

// Game 4.6.2, PE 6B12A621. Each discriminator below is read by the
// corresponding CEventScope accessor just before resolving its typed
// reference database. A scope is a call argument, never proof of visibility.
inline constexpr Kind Megastructure=1,Planet=2,Country=4,Ship=8,Fleet=0x40,
    System=0x80,Leader=0x100,Army=0x200,Species=0x800,PopFaction=0x4000,Federation=0x10000,Starbase=0x20000,
    Sector=0x100000,SpyNetwork=0x1000000,Situation=0x20000000,Colony=0x10000000000ULL;
struct Target {
    Kind kind{};
    Id id{engine::InvalidId};
};

class Pair {
    // The real constructor owns all embedded arrays and self references.
    // Keep the objects stationary and let the non-deleting destructor free
    // any temporaries created by the native expression evaluator.
    struct alignas(16) Scope {
        Ptr table{};
        Kind kind{};
        Id id{};
        std::uint8_t reserved[0x30-0x14]{};
        Scope *root{},*from{},*prev{};
        std::uint8_t payload[0x170-0x48]{};
    };
    static_assert(sizeof(Scope)==0x170&&offsetof(Scope,kind)==sdk::rt::CEventScope_type&&
        offsetof(Scope,id)==sdk::rt::CEventScope_id&&offsetof(Scope,root)==sdk::rt::CEventScope_root&&
        offsetof(Scope,from)==sdk::rt::CEventScope_from&&offsetof(Scope,prev)==sdk::rt::CEventScope_prev);
    static bool Supported(Ptr b,Target t) noexcept {
        if(!b||t.id==engine::InvalidId)return false;
        Ptr at{};
        switch(t.kind){
        case System:at=0x42716d;break;
        case Leader:at=0x42726d;break;
        case Planet:at=0x42736a;break;
        case Country:at=0x4275ca;break;
        case Fleet:at=0x4276ba;break;
        case Ship:at=0x4277aa;break;
        case Army:at=0x4279cd;break;
        case Species:at=0x427acd;break;
        case PopFaction:at=0x427ccd;break; // 427CE8 resolves TPdxRef<CPopFaction>.
        case Federation:at=0x427ead;break; // 427EC8 resolves TPdxRef<CFederation>.
        case Megastructure:at=0x427faa;break;
        case Starbase:at=0x42809d;break;
        case Sector:at=0x42829d;break;
        case SpyNetwork:at=0x4283fd;break; // 428418 resolves TPdxRef<CSpyNetwork>.
        case Situation:at=0x4287fd;break; // 428818 resolves TPdxRef<CSituation>.
        case Colony:return engine::Pointer(b+0x428d90)==0x010000000000b848ULL;
        default:return false;
        }
        const auto cmp=t.kind<0x80?0x8b09750008798348ULL:0x08798148ULL;
        return engine::Pointer(b+at)==(cmp|(t.kind<<32));
    }
    static bool Init(Ptr b,Scope& value) noexcept {
        __try {return reinterpret_cast<Scope*(*)(Scope*)>(b+0x429770)(&value)==&value;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    static void Destroy(Ptr b,Scope& value) noexcept {
        __try {reinterpret_cast<void(*)(Scope*)>(b+0x2d00b0)(&value);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Matches(const Scope& scope,Target t,const Scope* from) const noexcept {
        return scope.table==base_+0x255ddb8&&scope.kind==t.kind&&scope.id==t.id&&
            scope.root==&scope&&scope.prev==&scope&&scope.from==from;
    }
    Ptr base_{};
    Scope root_,source_;
    Target subject_,from_;
    bool madeRoot_{},madeFrom_{};
public:
    Pair()=default;
    Pair(const Pair&)=delete;
    Pair& operator=(const Pair&)=delete;
    ~Pair(){
        if(madeFrom_)Destroy(base_,source_);
        if(madeRoot_)Destroy(base_,root_);
    }
    // Caller supplies already-authorized, full references for this frame.
    // Omit FROM for a single self-rooted scope. Never persist the pointer.
    bool Open(Ptr b,Target root,Target from={}) noexcept {
        if(base_||!Supported(b,root)||(from.kind?!Supported(b,from):from.id!=engine::InvalidId)||
           engine::Pointer(b+0x429770)!=0x8b4820ec83485340ULL||
           engine::Pointer(b+0x4297e7)!=0xc38b4800003784e8ULL||
           engine::Pointer(b+0x42cf70)!=0x74894808245c8948ULL||
           engine::Pointer(b+0x2d00b0)!=0x8b4820ec83485340ULL||
           engine::Pointer(b+0x255ddb8)!=b+0x429800)return false;
        base_=b;subject_=root;from_=from;
        madeRoot_=Init(b,root_);
        if(!madeRoot_||root_.from!=&root_)return false;
        if(from.kind){
            madeFrom_=Init(b,source_);
            if(!madeFrom_)return false;
            source_.kind=from.kind;source_.id=from.id;root_.from=&source_;
        }
        root_.kind=root.kind;root_.id=root.id;
        return Stable();
    }
    bool Stable() const noexcept {
        return madeRoot_&&madeFrom_==bool(from_.kind)&&
            Matches(root_,subject_,madeFrom_?&source_:&root_)&&(!madeFrom_||Matches(source_,from_,&source_));
    }
    Ptr Root() noexcept {return Stable()?reinterpret_cast<Ptr>(&root_):0;}
};
}
