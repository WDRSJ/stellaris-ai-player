#pragma once

#include "core/operations.hpp"
#include "domains/research_cancel.hpp"
#include "sdk/access.hpp"

namespace ai_player::m56::submission {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;

// Run in addition to the 4.6.2 m51 preflight, which owns the shared hooks.
// These anchors stay outside their patched prologues. 'preferred' permits
// testing the same checks on a PE mapped as data, without loading the game.
// A post-install check accepts only the two exact entry snapshots taken
// immediately after our own hooks were enabled. No generic JMP exemption.
struct ExecuteBindings { Ptr selection{},cancellation{}; };
inline unsigned profile(Ptr base,Ptr preferred,ExecuteBindings installed={}) noexcept {
    namespace build=sdk::cmd::add_buildable_to_queue_command;
    namespace research=sdk::cmd::research_technology_command;
    namespace cancel=sdk::cmd::cancel_research_technology_command;
    static_assert(sdk::kExeTimestamp==0x6B12A621 && build::kSize==0x30 && research::kSize==0x30);
    static_assert(build::country==0x28 && build::queue==0x2c && research::country==0x20 &&
        research::technology==0x28 && sdk::ent::CCountry::tech_status==0x1aa0 &&
        sdk::ent::CTechnologyStatus::stored_techpoints==0x90);
    const auto exact=[base](Ptr at,Ptr value){return engine::Pointer(base+at)==value;};
    const auto call=[base](Ptr at,Ptr destination){
        std::int32_t delta{};std::uint8_t op{};
        return engine::Read(base+at,op)&&op==0xe8&&engine::Read(base+at+1,delta)&&
            static_cast<std::int64_t>(at+5)+delta==static_cast<std::int64_t>(destination);
    };
    const auto slots=[&](Ptr table,Ptr drop,Ptr check,Ptr execute){
        return exact(table,preferred+drop)&&exact(table+0x38,preferred+0x1c3eea0)&&
            exact(table+0x40,preferred+check)&&exact(table+0x48,preferred+execute);
    };
    // Shared gather and drain. The server copies the pointer into its
    // pending list, then passes the same RSI to broadcast and execution.
    if(!base||!preferred||!exact(0x3015b7,0x0f00027342123d80ULL)||
       !exact(0x3015c4,0x4800000350b18b48ULL)||!exact(0x301630,0x4800001fa89f8b48ULL)||
       !exact(0x3016c2,0x740000000378bb80ULL)||!exact(0x3017c7,0x4d0000055cb7634dULL)||
       !exact(0x3017e0,0x4800000550bf8b49ULL)||!exact(0x301875,0x478900000094868bULL)||
       !exact(0x301897,0x12eb2850ffd78b48ULL)||!exact(0xc918bf,0x4050ffcb8b48d233ULL)||
       !exact(0xc918b8,0x33038b48011643c6ULL)||!exact(0xc918e5,0x4c000005488f8d48ULL)||
       !call(0xc918f4,0x298780)||!exact(0x1ca5b66,0x4818488910438b49ULL)||
       !exact(0x1ca5a22,0x244c8948c00c8b4aULL)||!exact(0x1ca5a2b,0x4c000000b08b8d48ULL)||
       !exact(0x1cacde6,0xb024848948f88b48ULL)||!exact(0x1cacdfa,0x4c000000b08b8d48ULL)||
       !exact(0x1c1d035,0x0dbe804100758b49ULL)||!exact(0x1c1d651,0x0000f090ffd68b48ULL)||
       !exact(0x1c1d665,0x8b494850ffce8b48ULL))return 0;
    unsigned mask=0;
    if(slots(build::kVtableRva,0xbdc1c0,0xbdc3b0,0xbdc470)&&
       exact(build::kFactoryRva,0x30b928ec8348ULL)&&call(0xbde339,sdk::kRvaEngineAlloc)&&
       exact(0xbde34c,0x89ffffffff0840c7ULL)&&exact(0xbde361,0x8948185089165088ULL)&&
       exact(0xbde36a,0x2840c74820508948ULL)&&exact(0xbde36e,0xffffffff2840c748ULL)&&
       exact(0xbdc1c0,0x83485708245c8948ULL)&&exact(0xbdc44b,0xe800558d48c38b4cULL)&&call(0xd00a91,0xc91860)&&
       call(0xbdc479,0xbdc5b0)&&call(0xbdc6e6,0x89e550)&&call(0x89e6ae,0x89f080)&&
       exact(0x89f20b,0x4801edda56158d48ULL)&&exact(0x277cc68,0xfffffffffffe7960ULL)&&
       call(0x89f216,0x4b3860)&&exact(0x89f33b,0x458b4838245c8b49ULL)&&
       exact(0x89f3db,0x271be83824548d49ULL)&&call(0x89f3e0,0x8e1b00)&&
       exact(0x89f3e5,0x2444894120458b41ULL)&&exact(0x8e1bd5,0x6348fe8b45038b48ULL))mask|=1;
    bool cancellation=slots(cancel::kVtableRva,research_cancel::Drop,research_cancel::Check,research_cancel::Execute)&&
        call(0x7a15e9,sdk::kRvaEngineAlloc)&&exact(0x7a15f8,0x89ffffffff0840c7ULL)&&
        exact(0x7a160d,0x8d48185089165088ULL)&&exact(0x7a161d,0xc702bb6a1c058b48ULL)&&
        exact(0x7a1624,0x48ffffffff2041c7ULL)&&exact(0x7a162b,0x48c18b4828418948ULL)&&
        exact(cancel::kVtableRva+0xa0,preferred+0x78a010)&&exact(cancel::kVtableRva+0xa8,preferred+0x78a080)&&
        call(0x78a1b0,0x85b820)&&call(0x78a272,0x904540)&&call(0x78a2de,0x8ff300);
    const auto entry=[&](Ptr at,Ptr original,Ptr observed){
        return observed?((observed&0xff)==0xe9&&(observed>>40)==(original>>40)&&exact(at,observed)):exact(at,original);
    };
    for(auto site:research_cancel::sites){
        if(site.rva==research_cancel::Execute)cancellation&=entry(site.rva,site.bytes,installed.cancellation);
        else cancellation&=exact(site.rva,site.bytes);
    }
    if(cancellation&&slots(research::kVtableRva,0x1caf90,0x78a0e0,0x789fc0)&&
       exact(research::kFactoryRva,0x30b928ec8348ULL)&&call(0x7a1589,sdk::kRvaEngineAlloc)&&
       exact(0x7a1598,0x89ffffffff0840c7ULL)&&exact(0x7a15ad,0x8d48185089165088ULL)&&
       exact(0x7a15bd,0xc702bb6a7c058b48ULL)&&exact(0x7a15c4,0x48ffffffff2041c7ULL)&&
       exact(0x7a15cb,0x48c18b4828418948ULL)&&exact(0x7a15b3,0x4801de6f8e058d48ULL)&&
       exact(0x1caf90,0x8d4820ec83485340ULL)&&
       call(0xcc9bc7,0x902d50)&&exact(0xcc9c05,0x89018be93c158d48ULL)&&call(0xcc9c3b,0xc91860)&&
       exact(0x78a0e0,0xfd058b4c28ec8348ULL)&&call(0x78a133,0x8ff0c0)&&
       entry(0x789fc0,0x4c02bd0221158b48ULL,installed.selection)&&call(0x8ff1f8,0x8ff0c0)&&call(0x8ff20c,0x85b820)&&
       exact(0x8ff0c0,0x6c894808245c8948ULL)&&exact(0x8ff1e0,0x74894808245c8948ULL)&&
       exact(0x85b820,0x74894808245c8948ULL)&&exact(0x8fa01e,0xba00000090868d4cULL)&&
       call(0x8fa033,0x6a4a20))mask|=2;
    return mask;
}

bool producerReady(Ptr image,Id country) noexcept;
unsigned switchRole(bool host) noexcept;
unsigned install(Ptr image,bool host) noexcept;
J submit(Ptr image,Id country,const std::string& operation,const std::string& method,const J& params);
bool ours(Ptr command) noexcept;
void origin(Ptr command) noexcept;
void broadcast(Ptr command) noexcept;
void receive(Ptr command) noexcept;
bool expectsBuild(Ptr command) noexcept;
void executed(const J& event) noexcept;
J observations();
void followBuild(const J& events,J* operation=nullptr);
bool queueAlreadyDelivered(const J& proof) noexcept;
void stopCancelledQueue(const J& proof) noexcept;
void retire(const std::string& operation) noexcept;
}
