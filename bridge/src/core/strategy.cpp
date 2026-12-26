#include "core/strategy.hpp"
#include "core/strategy_events.hpp"
#include "core/authority.hpp"
#include "core/plugin.hpp"
#include "core/p0.hpp"
#include "core/native_session.hpp"
#include <intrin.h>
#include <MinHook.h>

namespace ai_player::m56::strategy {
namespace {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
constexpr Ptr dailyRva=0x1cc10f0, monthlyRva=0xc823a0, diplomacyRva=0xca00a0;
constexpr Ptr upkeepRva=0xc81c10, ministerDayRva=0x1cc1550;
constexpr Ptr aiTable=0x25bf310, aiSecondary=0x25bf3a8;
constexpr Ptr interiorTable=0x25c0d60,consumeRva=0xcd84b0,refreshRva=0xc54b50;
constexpr Ptr colonyTaskRva=0xc5b4d0;
constexpr Ptr fleetTable=0x25c1ed8,fleetWeekRva=0xd1a670,fleetMonthRva=0xd1a520;
constexpr Ptr fleetEvaluateRva=0xd1ad90,clearRva=0xd38a30,workTable=0x25c1eb8;
// Each factory allocates 8 bytes, assigns exactly one table and transfers
// ownership through R8. There is no object-local plan on this strategy object.
// The owner's distinct +B8 worklist is the persistent strategic cache.
struct Planner {Ptr factory,table,prepare,weight;};
constexpr Planner planners[]{
    {0xd36550,0x25c18d0,0x1726a0,0xd34cc0},{0xd37810,0x25c1880,0x1726a0,0xd34cc0},
    {0xd4f1c0,0x25c1fc8,0x1726a0,0xd34cc0},{0xd4fff0,0x25c2018,0x1726a0,0xd34cc0},
    {0xd52810,0x25c2080,0xd52370,0xd34cc0},{0xd54060,0x25c20d0,0xd53ca0,0xd34cc0},
    {0xd54450,0x25c2120,0x1726a0,0xd34cc0},{0xd588b0,0x25c2300,0x1726a0,0xd58870}
};
struct Builder { Ptr check,enqueue,skip; };
constexpr Builder builders[]{
    {0xfa098b,0xfa0a58,0xfa0a7f},{0xfa0c0b,0xfa0ccd,0xfa0cf4},
    {0xfa0e7b,0xfa0f48,0xfa0f6f},{0xfa10fb,0xfa11bc,0xfa11e3},
    {0xfa136b,0xfa1438,0xfa145f},{0xfa15eb,0xfa16b8,0xfa16df}
};
struct Edge { Ptr at,to; };
constexpr Edge calls[]{
    // +378 is set when the native session is Host. Keep the controller
    // in ProcessAI's gather list so C91860 submissions can still drain.
    {0x301582,0xc81a00},{0x81c85b,0xc81a00},{0x3016dd,0x298780},
    // Both direct automation branches require a human country. All six
    // FA1710 builders enter through this same country-level gate.
    {0x7c6ce0,0x7c7160},{0x7c73f1,0xf9d780},{0xf9dc08,0xf9f2a0},{0xf9e23e,0xfa04c0},
    {0xf9de39,0xfa0280},{0xf9e093,0xfa03a0},{0xf9ed3d,0xfa03a0},{0xf9db08,0xf9f470},
    {0xf9e6a5,0xf9f470},{0xfa0385,0xfa0830},{0xfa0499,0xfa0ab0},{0xfa0619,0xfa0d20},
    {0xf9e4e4,0xfa0fa0},{0xf9f211,0xfa1210},{0xf9f887,0xfa1490},{0xf9ec78,0xf9f0b0},
    {0xf9f42e,0xf9f0b0},{0xf9f265,0xfa0280},
    {0x2ee6e5,0x3015a0},{0x3016bd,0xc815d0},{0x30178b,0xc9a3a0},{0xc81b62,0x224320},
    {0xc81d40,0xc91860},{0xc81da6,0xc91860},{0xc81f50,0xc91860},
    {0xc81efc,0x79ba30},{0x79548c,0xd1ae60},{0xccb02b,0xc92200},{0x1cc25a3,0x297a40},
    {0x2feafd,0x34c570},{0x34c768,0x366ce0},{0x34c6db,0x36f490},
    {0x3a206e,0xc92270},{0x366d98,0xc92270},{0xc82503,0xc83590},{0xc8250b,0xc82c80},
    {0x2feb79,0x34c7b0},{0x34c9a8,0x366be0},{0x3a1dcf,0xc92270},{0x366ca0,0xc92270},
    {0x2fed47,0x7bbee0},{0x2fed53,0x7c6230},{0x2fef03,0xf6f850},
    {0xd58c22,diplomacyRva},{0x1007748,diplomacyRva},{0xca02aa,0xcb4250},
    {0xcb66fb,0xca0570},{0xca049d,0xc91860},{0xcc9bc7,0x902d50},{0xcc9c3b,0xc91860},
    {0x7c3029,0x902d50},{0x7c3044,0x8ff1e0},{0xcc9ed9,0xcd84b0},
    {0xcd89c9,0xbdc150},{0xcd89d7,0xd00950},{0xcd8a3f,0xc66cb0},{0xc918f4,0x298780},
    {0x301698,0xc81a00},{0xcca2ac,0xc5ecc0},{0xcca2b8,refreshRva},{0xff53d3,refreshRva},
    {0xc54b8f,0xc66cb0},{0xcd8578,0xcd8a60},{0xc553ac,0xc57f60},{0xc5552f,0xc5a210},
    {0xc584dd,0xc5b110},{0xc5b2ec,0xc73c40},{0xc73d3a,0xc77530},{0xc7761e,0xc7a430},
    {0xc7a57d,0xc7c050},{0xc7a5b6,0xc7c320},{0xc7a600,0xc7c050},{0xc7a60f,0xc7c320},
    {0xc7e171,colonyTaskRva},{0xc73dd6,colonyTaskRva},{0xc5c12e,0xc91860},
    // Mixed weekly event chooser and mandatory/expiry paths, no filter on
    // either command constructor. Preserve lease return and completed builds.
    {0xcca126,0xcd9310},{0xcd9618,0xaac5a0},{0xcd9656,0xaad490},{0xcd9662,0xc91860},
    {0x2f9d94,0x30a490},{0x30a51f,0xaac5a0},{0x30a548,0xaad490},
    {0xa27eef,0xc91860},{0xa27fb2,0xc91860},{0xa28052,0xc91860},{0xdffab9,0xc91860},
    // Daily shipyard production, two construction branches, colonization,
    // weekly policy, monthly edict, responses and mercenary on_action.
    {0xcc9cee,0xccb120},{0xccb7c8,0xccbbd0},{0xccba3d,0xcffc60},
    {0xcc9d9d,0xccced0},{0xcce0e3,0xccbeb0},{0xccbffe,0xbb3080},{0xccc06e,0xcffc60},
    {0xcc9c87,0xcec060},{0xced0f5,0xcffc60},{0xd5483b,0xd54bc0},{0xd5532d,0xc91860},
    {0xd56dd9,0xd57290},{0xd57a34,0xc91860},{0xcca155,0xce8340},{0xce855a,0xc91860},
    {0xcca50f,0xce6930},{0xce6fee,0xce6550},{0xce6876,0xc91860},{0xd58dde,0xc91860},
    {0xd61092,0xd61590},{0xd61b6f,0x60c640},{0xd61b75,0x3e0e20},
    // Interior week: market/leader/claim. Month: traditions inline the
    // Host validator and enqueue (CD9D51), bypassing the shared C91860 entry.
    {0xcc9f16,0xcf3980},{0xcf4002,0xcf5070},{0xcf4eb7,0xcf5070},
    {0xcf4f3f,0xc91860},{0xcf59a2,0xc91860},{0xcc9f06,0xce1f30},{0xcca0f6,0xce1f30},
    {0xce2943,0xcdfcb0},{0xce2980,0xce0d50},{0xce28db,0xce0400},{0xce0344,0xc91860},
    {0xce16e5,0xc91860},{0xce0695,0xc91860},{0xcca1fa,0xcf6df0},{0xcf7485,0xc91860},
    {0xcca608,0xcd96f0},{0xcd9d15,0x518b00},{0xcd9d51,0x298780},{0xcca62a,0xcd9d90},
    {0xcda32d,0xc91860},{0xd2c9bf,0xd2ca10},{0xd2c769,0xc91860},{0xd2d08e,0xc91860},
    {0xd594b2,0xd598e0},{0xd59b52,0xc91860},
    // Monthly fleet inputs, old weekly list destruction, new evaluation,
    // ship design, fleet movement and emergency FTL.
    {0xd1a5e2,0xd30990},{0xd1a5ea,0xd30d00},{0xd1a5f6,0xd31540},{0xd1a602,0xd688d0},
    {0xd1aaaa,0xd37c60},{0xd1ab1a,0xd1ae60},{0xd1ab3c,0xd20250},{0xd1ab67,0xd19070},
    {0xd1a8ef,0xc91860},{0xd1aa14,0xc91860},{0xd1ab80,0xd2ab70},{0xd2b1ba,0xc91860},
    {0xd1abaa,0xd2c2b0},{0xd2c4ba,0xd2c560},{0xd2c6af,0xc91860},{0xd5f040,0xc91860},
    {0xd1a447,clearRva},{0xd1a4d9,clearRva},{0xd38a57,0xd37c60},{0xd37cb3,0x21ecddc},
    {0xd1ae01,0xd25f80},{0xd1ae09,0xd264d0},{0xd1ab26,0xd69fe0},{0xd1ab2e,0xd1f510},
    {0xd52547,0xd503d0},{0xd53d58,0xbbae40},{0xd53dd7,0xcba990},{0xd58880,0x2f9a00}
};
constexpr Edge jumps[]{
    {0xc81bf4,dailyRva},{0xc820a3,ministerDayRva},{0xc820b0,0x1cc1880},{0x79bc5f,0xc91a60},
    {0xc8227f,0x1cc1be0},{0xc82290,0x1cc1f40},{0x39e314,0x3a1f30},{0x39e2d4,0x3a1c90}
};
constexpr Edge slots[]{
    {aiTable+8,0x1cc24f0},
    {0x2586c88,0x794990},{0x2586c90,0x795330},{0x2586bd0,0x794990},{0x2586bd8,0x795380},
    {0x25861a0,0x79ba30},{0x25861a8,0x79bc10},
    {interiorTable+0x20,0xccb000},{aiTable+0x40,0xc81b00},{aiTable+0x48,0xc81c10},{aiTable+0x50,0xc820b0},
    {aiTable+0x58,0xc820c0},{aiTable+0x60,0xc82290},{aiTable+0x78,monthlyRva},
    {aiTable+0x90,0xc82340},{0x25c0d88,0x1cc27b0},{0x25c0d90,0xcc9ae0},
    {0x25c0d98,0xcc9e50},{0x25353f8,0x39e310},{0x25353c8,0x39e2d0},
    {0x25bf498,0xcb66b0},{0x25c2420,0xd58a90},
    {aiTable+0x30,0x1728c0},{interiorTable+0x40,0xcca240},{0x25be6e8,0xc7e0b0},
    {0x2574c90,0xb686a0},{0x2575318,0xb53850},
    {fleetTable+0x20,fleetMonthRva},{fleetTable+0x38,fleetWeekRva},{fleetTable+0x40,fleetEvaluateRva},
    {workTable,0xd1a4c0},{workTable+8,0xd38a90},
    {0x25c21a0,0xd547e0},{0x25c2298,0xd56dd0},{0x25c24e0,0xd5ee60},{0x25c2670,0xd60e70}
};
// Read the executable as mapped, including all entry points before
// installing our hooks. Existing observer, picker and queue hooks own other
// entries. Check the original call sites and internal invariants for those.
constexpr Edge anchors[]{
    // The C81C10 prefix only emits the strategic-cache synchronizers
    // and the expired diplomacy entry cleanup. Its tail runs ministers.
    {upkeepRva,0x4c894818245c8948},{0xc81c7d,0x8b00000580878b41},{0xc81c8d,0x41000000307cbf83},
    {0xc81d09,0x4801904f38058d48},{0xc81d93,0x4801904df6158d48},{0xc81db8,0x80000005689f8b49},
    {0xc81dfa,0xe3158b48567cc63b},{0xc81ec4,0x48019042950d8d48},{0xc81f35,0x48019042240d8d48},
    {0xc82086,0xf0249c8b48cf8b49},{ministerDayRva,0x74894808245c8948},
    {0x79536d,0x4800001fa8898b48},{0x795374,0xcc7860ff48018b48},{0x79543b,0xfeff00000580a781},
    {0x795486,0xcfe8cb8b482050ff},{0x795491,0x245c8b48015143c6},{0x79bc58,0xe900001fa8898b48},
    {0xc91bad,0x05708eff000440c6},{0x1cc24f0,0x56415618246c8948},
    {0xccb0eb,0x4808c783480850ff},{0x1cc2594,0x0c8d490470891889},
    {0x7c718a,0x0f000000361cb983},{0x7c7191,0x3d80000002ac840f},
    {0x7c2fb0,0x0f000000361cbf83},{0x7c2fb7,0x3d8000000095840f},
    {0xc91892,0x750000000a08b880},{0xc918c4,0x48d574c0844050ff},
    {0x301849,0x750000000a08b880},{0x301890,0x48018b48604e8b48},{0x3018c5,0x490000055cb78945},
    {0xc9a761,0x75de3bc3ff4050ff},{0xc9ad51,0x75df3bc3ff4050ff},
    {0xc81b91,0x6074000003798738},{0xc81ba5,0x74000000361cbe83},
    {dailyRva,0x54415508244c8948},{monthlyRva,0x83485710245c8948},{diplomacyRva,0x4c89481024548948},
    {0xc82349,0x4800000320918948},{0xc82367,0xffb8000003a08189},
    {0xc81b69,0x48000004f8878948},{0xc81bf9,0x4830245c8b4801b0},
    {0x1cc1184,0x4800000348bf8b4c},{0x1cc118b,0x4d00000354876348},
    {0x1cc11b9,0x7d850fc0842850ff},{0x1cc2817,0x5f850fc0842850ff},
    {0x1cc1455,0x0003348fff4850ff},{0x1cc146d,0x00033487c75050ff},
    {0x1cc148f,0x00033887c75850ff},{0x1cc14b1,0x00033c87c76050ff},
    {0x1cc15c8,0x64850fc0843050ff},{0x1cc18fb,0x8b850fc0843850ff},
    {0x1cc1c5b,0x8b850fc0844050ff},{0x1cc1fbb,0x8b850fc0844850ff},
    {0x3a2042,0x4800001fa88f8b48},{0x3a2084,0x2024748b487850ff},{0x366dae,0x0fdf3bc3ff7850ff},
    {0xc8255a,0xee75fe3b482050ff},{0xc82562,0xc6000000037b83c6},
    {0x100773e,0x4800001fa8938b48},{0xd58c1c,0x79e8cd8b49d08b48},
    {0xcd84d7,0x08488b4870418b48},{0xc918b8,0x33038b48011643c6},
    {0x3017c7,0x4d0000055cb7634d},{0x3017e0,0x4800000550bf8b49},{0x30189a,0xff854812eb2850ff},
    {0x1cc0fcb,0x00000000037887c7},{0xc81ab5,0x740000000a08b880},{0xc81abe,0x010000037886c641},
    {0x3016c2,0x740000000378bb80},{0xc81b79,0x7874000003788738},{0x1728c0,0xccccccccc3c18b48},
    {consumeRva,0x4154415756535540},{refreshRva,0x56535508244c8948},{0xcc0654,0xff018b4808498b48},
    {0xcca285,0xe80b8b48705e8b48},{0xcca2b1,0xe8cb8b4808438948},
    {0xc54b8b,0x01211ce830c18348},{0xc54bc8,0x58478b41584fff41},{0xc54c5d,0xae840fc0840850ff},
    {colonyTaskRva,0x56535508244c8948},{0xc5b227,0xa7458d480f7d8948},{0xc5b243,0xff4589480f458d48},
    {0xc73d1e,0x0000018824b48948},{0xc7c0b8,0xbd019426193d8d4c},{0xc7c388,0x4101942349258d4c},
    {0xc7e16e,0xfffdd35ae80f8b49},{0xc73dd3,0xfffe76f5e80e8b48},
    {0xc5c102,0x8b48088b48068b48},{0xc5c10c,0x8b483050ff018b48},
    {0xcd95a6,0x8148777e00147d83},{0x2f9d86,0x7400000006a6b880},{0xb686e4,0x0800000005808881},
    {fleetWeekRva,0x4154415756535540},{fleetMonthRva,0x6c894808245c8948},
    {0xd1aa8e,0xc085000000cc868b},{0xd1aaa0,0x48000000c08e8b48},{0xd1aab9,0xc6000000ccae8944},
    {0xd1aac4,0x48000000d08e8b48},{0xd1aad1,0x517e80d88b4850ff},
    {0xd1a607,0x48000000d0b58b48},{0xd1a633,0x087500387d80d7ff},
    {0xccbde6,0x48018eea03058d48},{0xd5529f,0x480185af6a158d48},{0xd57903,0x48018589be058d48},
    {0xd1a899,0x4801894c60058d48},{0xd5ef80,0x66018283f11d8d48},{0xd58cdc,0x4801852c9d058d48},
    {0xca0413,0x4c0190b3f6258d4c},{0xce8436,0x480189f5eb058d48},{0xce6798,0x48018a13f9058d48},
    {0xd2c620,0x4801895469058d48},{0xcc9c05,0x89018be93c158d48},{0xd61a52,0x48018259d70d8d48},
    {0xd2b195,0x480184a364058d48},{0xcf4f07,0x4801964c6a058d48},{0xcf5913,0x48018cb0e6058d48},
    {0xce02a3,0x48018a7f060d8d48},{0xce15f4,0x48018a6bb50d8d48},{0xce055c,0x4c018e09dd358d4c},
    {0xcd9bcd,0x4c018598042d8d4c},{0xcd9ca8,0x00000a0824bc8041},{0xcd9d40,0x4c000005488e8d49},
    {0xcf7329,0x480188f2a0058d48},{0xcda26a,0x4c0185921f258d4c},{0xd2c718,0x48018828d9058d48},
    {0xd2d025,0x48018948f4058d48},{0xd59b1f,0x480182dab2158d48},{0xccc02d,0x4c018eb7cc358d4c},
    {0xd1a260,0x4c894818245c8948},{0xd1a271,0x8948f18b48f88b49},{0xd1a294,0x48018a7c3d058d48},
    {0xd1a33f,0x48018a7b72058d48},{0xd1a346,0x48000000b8868948},{0xd1a35b,0x89482f8948078b48},
    {0xd1a361,0x48000000d0868948},{0xd1a41c,0x48000000d08b8b48},{0xd1a430,0x8a7a7f058d4810ff},
    {0xd1a439,0x48000000b88b8d48},{0xd1a75c,0x000604850f50463a},{0xd1a768,0x468800000356840f},
    {fleetEvaluateRva,0x8b4820ec83485340},{0xd1ae28,0xff018b48015143c6},{0xd1ab15,0x0341e8ce8b482a75},
    {0xd20e28,0x058d48005145c641},{0xd26501,0x0f00000000ccbf83},{0xd25fcb,0x4c000000c0ab8b4c},
    {clearRva,0x418b20ec83485740},{0xd38a50,0xe8cb0348084f8b48},{0xd38a6b,0x3824748b48147789},
    {0xd37c60,0x8b4820ec83485340},{0xd37cb0,0x014b5124e8cb8b48},{0xd34cc0,0x651605af0f01428d},
    {0xd58870,0x8b4820ec83485340},{0xd58889,0x8b0260294c1daf0f},{0xd58898,0x8b026029411daf0f},
    {0xd52370,0x5441575653dc8b4c},{0xd52592,0x98248c8b480850ff},{0xd52652,0x5544058b4c0850ff},
    {0xd53ca0,0x4156415655dc8b4c},{0xd53eb6,0x4904c683480850ff},{0x1726a0,0xcccccccccc0000c2},
    {0x1cc1458,0xbf83000003348fff},{0x1cc1470,0x00070000033487c7},{0xd1ab1f,0xe8000000b88e8d48},
    {0xd1ab41,0x48000000c09e8b48},{0xd1ab60,0xe80b8b48d4b60f41},{0xd1a635,0x8844087500387d80},
    {0x1cc145e,0x7f0000000334bf83},{0x1cc147a,0xbf83000003388fff},{0x1cc1480,0x7f0000000338bf83},
    {0x1cc1492,0x001e0000033887c7},{0x1cc149c,0xbf830000033c8fff},{0x1cc14a2,0x7f000000033cbf83},
    {0x1cc14b6,0x000001680000033c}
};
bool profile(Ptr base,Ptr preferred) noexcept {
    auto branch=[&](Ptr at,Ptr target,unsigned opcode){
        std::uint8_t op{};
        std::int32_t displacement{};
        return engine::Read(base+at,op)&&op==opcode&&engine::Read(base+at+1,displacement)
            &&static_cast<std::int64_t>(at+5)+displacement==static_cast<std::int64_t>(target);
    };
    for(auto [at,to]:calls)if(!branch(at,to,0xe8))return false;
    for(auto [at,to]:jumps)if(!branch(at,to,0xe9))return false;
    for(auto [at,to]:slots)if(engine::Pointer(base+at)!=preferred+to)return false;
    for(auto [at,value]:anchors)if(engine::Pointer(base+at)!=value)return false;
    for(const auto& p:planners){
        const auto f=p.factory;
        std::uint32_t size{},lea{},assign{};
        std::uint8_t immediate{};
        if(!engine::Read(base+f+0x27,immediate)||immediate!=0xb9||
           !engine::Read(base+f+0x28,size)||size!=8||!branch(f+0x2c,0x21ecda0,0xe8)||
           !engine::Read(base+f+0x31,lea)||(lea&0xffffff)!=0x0d8d48||!branch(f+0x33,p.table,0x0d)||
           !engine::Read(base+f+0x38,assign)||(assign&0xffffff)!=0x088948||
           engine::Pointer(base+f+0x51)!=0xd78b485024448d4c||!branch(f+0x5c,0xd1a260,0xe8)||
           engine::Pointer(base+p.table+0x10)!=preferred+p.prepare||
           engine::Pointer(base+p.table+0x48)!=preferred+p.weight)return false;
    }
    for(auto [check,enqueue,skip]:builders){
        std::uint8_t mov{};std::uint32_t test{};
        if(!engine::Read(base+check-9,mov)||mov!=0x4d||engine::Pointer(base+check-8)!=0xce8b48d48b49c78b
            ||!branch(check,0xfa1710,0xe8)||!branch(enqueue,0x89e550,0xe8)
            ||!engine::Read(base+check+5,test)||test!=0x840fc084||!branch(check+8,skip,0x84))return false;
    }
    return true;
}
using Daily=bool(*)(Ptr);
using Monthly=void(*)(Ptr);
using Diplomacy=void(*)(Ptr,Ptr);
Daily nativeDaily{},nativeFleetWeek{},nativeFleetEvaluate{};
Monthly nativeFleetMonth{},nativeMinisterDay{};
Diplomacy nativeDiplomacy{};
using Plan=void(*)(Ptr);
Plan nativeConsume{},nativeRefresh{},nativeClear{};
using ColonyTask=void(*)(Ptr,Ptr);
ColonyTask nativeColonyTask{};
Ptr image{};
std::atomic_bool observing{};
struct Observation {
    std::atomic<std::uint64_t> prepare{},evaluate{},weekly{},cached{},requested{},malformed{},unknown{};
    std::atomic<Ptr> lastUnknownTable{},lastUnknownInput{},lastUnknownWeight{};
    std::array<std::atomic<std::uint64_t>,std::size(planners)> seen{};
} samples;
using Counts=std::array<std::uint32_t,3>;
constexpr Counts periods{7,30,360};
static_assert(sizeof(Counts)==12);
// These are the controller's three *scheduling countdowns*, not plan data.
// The original decrement is followed by a signed >0 check. Both initial
// zero (country index modulo period) and one have work due today.
bool advance(Ptr ai,const Counts& before) noexcept {
    Counts after{};
    for(std::size_t n=0;n<after.size();++n)after[n]=before[n]>1?before[n]-1:periods[n];
    Counts now{};
    if(!engine::Read(ai+0x334,now)||now!=before)return false;
    __try {
        std::memcpy(reinterpret_cast<void*>(ai+0x334),after.data(),sizeof(after));
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// Return only the table index. Never persist an engine pointer past a pass.
int planner(Ptr minister) noexcept {
    if(!minister||engine::Pointer(minister)!=image+fleetTable)return -1;
    const auto table=engine::Pointer(engine::Pointer(minister+0xd0));
    for(int i=0;i<static_cast<int>(std::size(planners));++i){
        const auto& p=planners[i];
        if(table==image+p.table&&engine::Pointer(table+0x10)==image+p.prepare&&
           engine::Pointer(table+0x48)==image+p.weight)return i;
    }
    return -1;
}
bool workList(Ptr minister,Id& count) noexcept {
    Id capacity{};
    if(engine::Pointer(minister+0xb8)!=image+workTable||!engine::Read(minister+0xc8,capacity)||
       !engine::Read(minister+0xcc,count)||count>capacity||count>65536)return false;
    const auto list=engine::Pointer(minister+0xc0);
    return !count||(list&&!(list&7));
}
bool binding(Ptr minister) noexcept {
    Id count{};
    return planner(minister)>=0&&workList(minister,count);
}
void sample(Ptr minister,FleetPass pass) noexcept {
    const auto idler=engine::Pointer(image+sdk::glob::g_CurrentInGameIdler);
    std::uint8_t mp{};
    if(!observing.load()||!idler||!engine::Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp)||mp||
       !minister||engine::Pointer(minister)!=image+fleetTable)return;
    const auto ai=engine::Pointer(minister+8);
    if(!ai||engine::Pointer(ai)!=image+aiTable)return;
    if(pass==FleetPass::weekly)++samples.weekly;
    else if(pass==FleetPass::prepare)++samples.prepare;
    else ++samples.evaluate;
    const auto index=planner(minister);
    if(index<0){
        auto rva=[](Ptr p){return p>=image&&p-image<61243392?p-image:0;};
        auto table=engine::Pointer(engine::Pointer(minister+0xd0));
        samples.lastUnknownTable=rva(table);
        samples.lastUnknownInput=rva(engine::Pointer(table+0x10));
        samples.lastUnknownWeight=rva(engine::Pointer(table+0x48));
        ++samples.unknown;
    }else ++samples.seen[index];
    Id count{};
    if(!workList(minister,count))++samples.malformed;
    else if(count)++samples.cached;
    std::uint8_t requested{};
    if(engine::Read(minister+0x51,requested)&&requested==1)++samples.requested;
}
// Native multiplayer identity stays in session::Frame. Solo has no
// synthetic player, roster or transport and publishes its own generation.
struct Owner {
    std::uint64_t epoch{};
    bool host{},single{};
    bool identified() const noexcept {return epoch&&host;}
    bool operator==(const Owner&) const=default;
};
Owner currentOwner() noexcept {
    // Session epochs and single-player generations are different counters.
    // A numerical coincidence must never revive an old handback fence.
    if(detail::single.load()){
        const auto single=solo::binding.load();
        if(!single)return {};
        return {single->epoch,single->current(),true};
    }
    const auto frame=session::current();
    return {frame.epoch,frame.host&&frame.identified(),false};
}
Id controller(Ptr ai,Ptr actor) noexcept {
    // Performance may reorder workers. Reject unrelated controllers before
    // looking up the game database. Never infer identity from a worker slot.
    const auto target=detail::target.load();
    Id id{};
    if(target==engine::InvalidId||!ai||!available()||engine::Pointer(ai)!=image+aiTable||
       !engine::Read(ai+0x3a0,id)||id!=target||engine::Pointer(ai+0x380)!=image+aiSecondary)
        return engine::InvalidId;
    const auto owner=engine::Pointer(ai+0x320);
    return owner&&(!actor||owner==actor)&&engine::Pointer(owner+0x1fa8)==ai&&
        autonomous_actor(image,owner,id)?id:engine::InvalidId;
}
bool match(Ptr ai,Ptr actor,std::string_view branch) noexcept {
    return suppress(controller(ai,actor),branch);
}
template<class EventPass>
bool runDaily(Ptr ai,EventPass eventPass){
    // The original C81B00 has already run maintenance. Its own no-decision
    // branch returns AL=1. Never replace ProcessAI, the collector or its drain.
    const auto id=controller(ai,0);
    if(!suppress(id,"other")){
        if(id==engine::InvalidId||!detail::single.load()||solo::active())return nativeDaily(ai);
        const auto b=solo::binding.load();
        const bool track=b&&b->country==id&&b->current()&&!solo::active();
        const bool result=nativeDaily(ai);
        // Count an actual return through the restored native scheduler.
        // This alone does not prove it chose or completed an order.
        if(track&&b==solo::binding.load()&&!solo::active()&&b->current()){
            std::uint64_t empty{};
            b->resumed->firstReturnMs.compare_exchange_strong(empty,GetTickCount64());
            ++b->resumed->returns;
        }
        return result;
    }
    // Peer has no synthetic daily updates. Host advances only on entry
    // through the already enabled native controller.
    const auto frame=currentOwner();
    std::uint8_t enabled{};
    if(!frame.host)return nativeDaily(ai);
    if(!engine::Read(ai+0x378,enabled)||enabled!=1){
        fault("strategy_host_controller_inactive");
        return true;
    }
    if(frame.single)++solo::daily;
    Counts before{};
    if(!engine::Read(ai+0x334,before)||before[0]>7||before[1]>30||before[2]>360){
        fault("strategy_schedule_invalid");
        return true;
    }
    if(const auto military=engine::Pointer(ai+0x3a8);military&&!binding(military))
        fault("strategy_planner_type_unverified");
    if(!eventPass(ai,id,before[0]<=1)){
        // A failed preflight cannot return an entire day to autonomous AI.
        // Keep the ordinary timeout path and stop admitting new orders.
        fault("strategy_event_snapshot_invalid");
    }
    // Never replay an event pass, including on fault.
    if(frame!=currentOwner()||controller(ai,0)!=id||!advance(ai,before))
        fault("strategy_schedule_changed");
    return true;
}
// C81C10 -> 1CC1550 is a tail jump. Run the native prefix only during
// a verified held controller's own day. No saved engine pointer survives
// the call and other workers or controllers always use the original.
thread_local Ptr maintenanceOwner{};
void onMinisterDay(Ptr ai) {
    if(ai&&maintenanceOwner==ai){
        maintenanceOwner=0;
        return;
    }
    nativeMinisterDay(ai);
}
bool boundMaintenance() noexcept {
    // MinHook copies the five-byte first instruction, appends an absolute
    // return to +5 and a relay to our callback. Recheck before any entry.
    const auto t=reinterpret_cast<Ptr>(nativeMinisterDay);
    auto jump=[](Ptr at,Ptr to){
        std::uint8_t opcode{};
        std::int32_t offset{};
        return engine::Read(at,opcode)&&opcode==0xe9&&engine::Read(at+1,offset)&&at+5+offset==to;
    };
    auto absolute=[](Ptr at,Ptr to){
        return (engine::Pointer(at)&0xffffffffffffULL)==0x25ff&&engine::Pointer(at+6)==to;
    };
    return t&&(engine::Pointer(t)&0xffffffffffULL)==0x08245c8948ULL&&
        absolute(t+5,image+ministerDayRva+5)&&absolute(t+19,reinterpret_cast<Ptr>(&onMinisterDay))&&
        jump(image+ministerDayRva,t+19)&&jump(image+0xc820a3,image+ministerDayRva)&&
        engine::Pointer(image+upkeepRva)==0x4c894818245c8948ULL;
}
bool maintain(Ptr ai,Id country,bool due) {
    if(maintenanceOwner||!boundMaintenance()||!engine::Pointer(ai+0x568)){
        fault("strategy_maintenance_unavailable");
    }else{
        maintenanceOwner=ai;
        reinterpret_cast<Monthly>(image+upkeepRva)(ai);
        if(maintenanceOwner){
            maintenanceOwner=0;
            fault("strategy_maintenance_tail_missing");
        }
    }
    return controller(ai,0)==country&&strategy_events::held_daily(ai,country,due);
}
bool onDaily(Ptr ai){return runDaily(ai,maintain);}
// C823A0 also runs on Peer. It updates attitude caches, +379 and the
// ministers' +20 inputs. Leave the entire call native on both sides.
bool diplomacySite(Ptr site,Ptr actor,Ptr ai) noexcept {
    return actor&&(site==0xd58c27||site==0x100774d)&&match(ai,actor,"diplomacy");
}
__declspec(noinline) void onDiplomacy(Ptr actor,Ptr ai){
    if(!diplomacySite(reinterpret_cast<Ptr>(_ReturnAddress())-image,actor,ai))nativeDiplomacy(actor,ai);
}
// CCA2B8 naturally destroys stale interior plans and builds from live state.
// Never invoke this producer early: it may issue orders of its own. Hold
// CD84B0 until the normal monthly call returns in the *same* generation.
Id planOwner(Ptr minister,Ptr plan) noexcept {
    if(!available()||!minister||!plan||engine::Pointer(minister)!=image+interiorTable
       ||engine::Pointer(minister+0x70)!=plan||engine::Pointer(plan)!=minister)return engine::InvalidId;
    return controller(engine::Pointer(minister+8),0);
}
std::uint64_t pendingPlan(Id id,const std::atomic<std::uint64_t>& pending=detail::pending) noexcept {
    const auto token=pending.load();
    if(!token||id==engine::InvalidId||id!=detail::target.load())return 0;
    const auto frame=currentOwner();
    return frame.identified()&&frame.epoch==detail::world.load()&&token==pending.load()?token:0;
}
bool deferPlan(Ptr site,Ptr minister) noexcept {
    if(site!=0xcc9ede||!available()||!minister)return false;
    const auto id=planOwner(minister,engine::Pointer(minister+0x70));
    if(suppress(id,"queued_plan"))return true;
    if(!pendingPlan(id))return false;
    ++detail::deferred;
    return true;
}
__declspec(noinline) void onConsume(Ptr minister){
    if(!deferPlan(reinterpret_cast<Ptr>(_ReturnAddress())-image,minister))nativeConsume(minister);
}
void refresh(Ptr site,Ptr plan){
    if(!available()||!plan||(site!=0xcca2bd&&site!=0xff53d8))return nativeRefresh(plan);
    const auto id=planOwner(engine::Pointer(plan),plan);
    if(suppress(id,"queued_plan"))return;
    auto token=site==0xcca2bd?pendingPlan(id):0;
    nativeRefresh(plan);
    // The engine owns the plan. Do not touch it after the callback.
    if(token&&pendingPlan(id)==token&&!held(id)&&detail::pending.compare_exchange_strong(token,0))
        ++detail::refreshed;
}
__declspec(noinline) void onRefresh(Ptr plan){
    refresh(reinterpret_cast<Ptr>(_ReturnAddress())-image,plan);
}
bool skipTask(Ptr site,Ptr context,Ptr colony) noexcept {
    if(!available()||!context||!colony||(site!=0xc7e176&&site!=0xc73ddb))return false;
    // RCX is the short-lived work item, not the controller. Its first field
    // points to the plan. C5C102 follows both backlinks before posting.
    const auto plan=engine::Pointer(context);
    return plan&&suppress(planOwner(engine::Pointer(plan),plan),"queued_plan");
}
__declspec(noinline) void onColonyTask(Ptr context,Ptr colony){
    if(!skipTask(reinterpret_cast<Ptr>(_ReturnAddress())-image,context,colony))nativeColonyTask(context,colony);
}
Id fleetOwner(Ptr minister) noexcept {
    if(!available()||!minister||engine::Pointer(minister)!=image+fleetTable)return engine::InvalidId;
    return controller(engine::Pointer(minister+8),0);
}
bool discard(Ptr minister,Id country) noexcept {
    // D38A30 traverses ONLY this minister's owned strategy objects. It calls
    // D37C60 (the same destructor as D1AAAA), zeros +CC and retains storage.
    // D1A447 passes the identical +B8 receiver. Neither AI +548 nor CFleet
    // orders have this owner, table or disposal contract.
    Id count{};
    if(country==engine::InvalidId||fleetOwner(minister)!=country||held(country)||!nativeClear||
       !workList(minister,count)||engine::Pointer(image+clearRva)!=0x418b20ec83485740||
       engine::Pointer(image+0xd37c60)!=0x8b4820ec83485340)return false;
    if(!count)return true;
    const auto list=engine::Pointer(minister+0xc0);
    const auto ai=engine::Pointer(minister+8);
    if(!ai||list==engine::Pointer(ai+0x550)||list==engine::Pointer(ai+0x348))return false;
    // Do not dereference any fleet or target reference from an old plan.
    nativeClear(minister+0xb8);
    Id remain{};
    if(!workList(minister,remain)||remain||engine::Pointer(minister+0xc0)!=list)return false;
    detail::fleetDiscarded+=count;
    return true;
}
bool fleetPass(Ptr site,Ptr minister,FleetPass pass){
    const auto explicitSite=pass==FleetPass::weekly?(site==0x1cc18fe||site==0x1cc2e1a):
        pass==FleetPass::evaluate?(site==0x1cc1c5e||site==0x1cc311a):site==0xc8255d;
    if(observing.load()&&explicitSite)sample(minister,pass);
    auto invoke=[&](){
        if(pass==FleetPass::weekly)return nativeFleetWeek(minister);
        if(pass==FleetPass::evaluate)return nativeFleetEvaluate(minister);
        nativeFleetMonth(minister);
        return true;
    };
    const auto country=explicitSite?fleetOwner(minister):engine::InvalidId;
    if(country==engine::InvalidId||country!=detail::target.load())return invoke();
    const auto frame=currentOwner();
    if(!frame.host||!frame.identified()||frame.epoch!=detail::world.load())return invoke();
    const auto ai=engine::Pointer(minister+8);
    const bool known=engine::Pointer(ai+0x3a8)==minister&&binding(minister);
    bool retain=true;
    dispatch_fleet(country,frame.epoch,pass,known,
        [&]{return discard(minister,country);},
        [&]{
            retain=invoke();
            if(!retain||pass==FleetPass::weekly||!detail::fleetPending.load())return true;
            // The parent owns the live receiver until this callback returns.
            // Re-resolve via controller before reading the fresh state.
            if(frame!=currentOwner()||engine::Pointer(ai+0x3a8)!=minister||
               fleetOwner(minister)!=country||!binding(minister))return false;
            std::uint8_t flag{};
            return engine::Read(minister+(pass==FleetPass::evaluate?0x51:0x38),flag)&&flag==1;
        });
    return retain;
}
__declspec(noinline) bool onFleetWeek(Ptr minister){
    return fleetPass(reinterpret_cast<Ptr>(_ReturnAddress())-image,minister,FleetPass::weekly);
}
__declspec(noinline) bool onFleetEvaluate(Ptr minister){
    return fleetPass(reinterpret_cast<Ptr>(_ReturnAddress())-image,minister,FleetPass::evaluate);
}
__declspec(noinline) void onFleetMonth(Ptr minister){
    fleetPass(reinterpret_cast<Ptr>(_ReturnAddress())-image,minister,FleetPass::prepare);
}
struct Hook { Ptr rva;void* callback;void** original;bool enabled=false; };
Hook hooks[]{
    {dailyRva,reinterpret_cast<void*>(&onDaily),reinterpret_cast<void**>(&nativeDaily)},
    {ministerDayRva,reinterpret_cast<void*>(&onMinisterDay),reinterpret_cast<void**>(&nativeMinisterDay)},
    {diplomacyRva,reinterpret_cast<void*>(&onDiplomacy),reinterpret_cast<void**>(&nativeDiplomacy)},
    {consumeRva,reinterpret_cast<void*>(&onConsume),reinterpret_cast<void**>(&nativeConsume)},
    {refreshRva,reinterpret_cast<void*>(&onRefresh),reinterpret_cast<void**>(&nativeRefresh)},
    {colonyTaskRva,reinterpret_cast<void*>(&onColonyTask),reinterpret_cast<void**>(&nativeColonyTask)},
    {fleetWeekRva,reinterpret_cast<void*>(&onFleetWeek),reinterpret_cast<void**>(&nativeFleetWeek)},
    {fleetMonthRva,reinterpret_cast<void*>(&onFleetMonth),reinterpret_cast<void**>(&nativeFleetMonth)},
    {fleetEvaluateRva,reinterpret_cast<void*>(&onFleetEvaluate),reinterpret_cast<void**>(&nativeFleetEvaluate)}
};
}
bool automation_site(Ptr returnRva) noexcept {
    for(auto site:builders)if(returnRva==site.check+5)return true;
    return false;
}
bool autonomous_actor(Ptr base,Ptr actor,Id id) noexcept {
    if(!available()||!base||id==engine::InvalidId||id!=detail::target.load())return false;
    const auto frame=currentOwner();
    if(!frame.host||!frame.identified()||frame.epoch!=detail::world.load())return false;
    const auto idler=engine::Pointer(base+sdk::glob::g_CurrentInGameIdler);
    std::uint8_t multiplayer{};
    return idler&&engine::Read(idler+sdk::rt::CGameIdler_is_multiplayer,multiplayer)
        &&multiplayer==(frame.single?0:1)&&authority::Actor(base,id,actor);
}
namespace {
bool installMode(Ptr base,bool observeOnly) noexcept {
    if(image)return image==base&&(observeOnly?observing.load():detail::state.load()==detail::State::bound);
    if(!MatchesBuild(base)||!profile(base,base)){
        detail::state=detail::State::mismatch;
        return false;
    }
    image=base;
    if(!(observeOnly?strategy_events::observe(base):strategy_events::install(base))){
        strategy_events::remove();
        detail::state=detail::State::hookFailure;
        return false;
    }
    if(!observeOnly)nativeClear=reinterpret_cast<Plan>(base+clearRva);
    for(auto& hook:hooks){
        if(observeOnly&&hook.rva!=fleetWeekRva&&hook.rva!=fleetMonthRva&&hook.rva!=fleetEvaluateRva)continue;
        auto target=reinterpret_cast<void*>(image+hook.rva);
        if(MH_CreateHook(target,hook.callback,hook.original)!=MH_OK||MH_EnableHook(target)!=MH_OK){
            remove();
            detail::state=detail::State::hookFailure;
            return false;
        }
        hook.enabled=true;
    }
    if(observeOnly){
        observing=true;
        return true;
    }
    if(!boundMaintenance()){
        remove();
        detail::state=detail::State::hookFailure;
        return false;
    }
    // All callbacks, the planner type profile and the independent event
    // selector are mandatory. Neither fixture state nor observations qualify.
    detail::coverage=detail::daily|detail::monthly|detail::diplomacy|detail::colony|
                     detail::planRefresh|detail::independent;
    detail::state=detail::State::bound;
    return true;
}
}
bool install(Ptr base) noexcept {return installMode(base,false);}
bool observe(Ptr base) noexcept {return installMode(base,true);}
nlohmann::json observations(){
    nlohmann::json rows=nlohmann::json::array();
    for(std::size_t i=0;i<std::size(planners);++i){
        const auto& p=planners[i];
        rows.push_back({{"table_rva",p.table},{"slot_10_rva",p.prepare},{"slot_48_rva",p.weight},
                        {"observed",samples.seen[i].load()}});
    }
    return {{"observing",observing.load()},{"planner",{
        {"prepare",samples.prepare.load()},{"evaluate",samples.evaluate.load()},{"weekly",samples.weekly.load()},
        {"with_cached_plans",samples.cached.load()},{"rebuild_requested",samples.requested.load()},
        {"invalid_worklist",samples.malformed.load()},{"unknown_types",samples.unknown.load()},
        {"last_unknown_table_rva",samples.lastUnknownTable.load()},{"last_unknown_slot_10_rva",samples.lastUnknownInput.load()},
        {"last_unknown_slot_48_rva",samples.lastUnknownWeight.load()},{"types",std::move(rows)}}},
        {"events",strategy_events::observations()}};
}
void remove() noexcept {
    solo::reset();
    observing=false;
    detail::state=detail::State::uninstalled;
    detail::coverage=0;
    forget();
    for(auto& hook:hooks)if(hook.enabled){
        // Same lifetime as construction: keep trampolines for in-flight work.
        MH_DisableHook(reinterpret_cast<void*>(image+hook.rva));
        hook.enabled=false;
    }
    strategy_events::remove();
}
}

namespace ai_player::m56::solo {
const char* bindingIssue(Ptr base,Id country,Generation epoch,std::shared_ptr<const Binding>* prepared){
    if(!base||!epoch||country==engine::InvalidId||!strategy::available())return "strategy_binding";
    // A read-only inspection must not allocate a control sequence, register a
    // candidate or alter the native AI scheduler. Use the same checks at Hold.
    const Binding b{base,engine::Pointer(base+sdk::glob::g_CurrentGameState),
        engine::Pointer(base+sdk::glob::g_CurrentInGameIdler),country,epoch,0,{}};
    if(!b.current())return "strategy_binding";
    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    const auto ai=engine::Pointer(actor+0x1fa8);
    std::uint8_t gathering{},scheduled{},busy{};
    Id id{},n{};
    if(!actor||!ai||engine::Pointer(ai)!=base+0x25bf310||engine::Pointer(ai+0x380)!=base+0x25bf3a8||
       engine::Pointer(ai+0x320)!=actor||!engine::Read(ai+0x3a0,id)||id!=country)return "strategy_controller";
    if(!engine::Read(ai+0x378,scheduled)||scheduled!=1)return "strategy_country_not_scheduled";
    if(!engine::Read(base+0x2a357d0,gathering)||!gathering)return "strategy_scheduler_not_ready";
    if(!engine::Read(b.idler+sdk::rt::CInGameIdler_busy,busy)||busy)return "fleet_frame";
    if(!engine::Read(b.state+0x35c,n)||!n||n>65536)return "strategy_roster";
    const auto refs=engine::Pointer(b.state+0x350);
    if(!refs)return "strategy_roster";
    for(Id i=0;i<n;++i){
        if(!engine::Read(refs+i*sizeof(Id),id))return "strategy_roster";
        if(id==country){
            if(prepared)*prepared=std::make_shared<Binding>(Binding{base,b.state,b.idler,country,epoch});
            return nullptr;
        }
    }
    return "strategy_country_not_scheduled";
}
bool acquire(const std::shared_ptr<const Binding>& prepared) noexcept {
    if(!prepared||!prepared->current()||!strategy::available())return false;
    if(enabled.load())return held(prepared->country)&&!fault();
    strategy::begin_hold(prepared->country,prepared->epoch,true);
    problem=nullptr;
    daily=0;
    sent=0;
    choicePending=false;
    binding.store(prepared);
    enabled=true;
    return true;
}
}
