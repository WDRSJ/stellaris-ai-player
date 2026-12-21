#include "domains/spy_orders.hpp"
#include "domains/spy_event.hpp"
#include "domains/archive_choice.hpp"
#include "domains/event_execution.hpp"
#include "domains/event_options.hpp"
#include "core/authority.hpp"
#include "core/native_event_scope.hpp"
#include "core/p0_effects.hpp"
#include "domains/choice_message.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/diplomatic_terms.hpp"
#include "domains/fleet_native.hpp"
#include "domains/tradition_quote.hpp"
#include <algorithm>
#include <cstddef>
#include <cstring>
#include <mutex>
#include <set>
#include <utility>
#include <vector>

namespace ai_player::spy_orders {
namespace {
using engine::InvalidId;
using engine::Pointer;
using engine::Read;
namespace dt=diplomatic_terms;
namespace net=sdk::ent::CSpyNetwork;
namespace op=sdk::ent::CEspionageOperation;
namespace rt=sdk::rt;
namespace create=sdk::cmd::create_espionage_operation_command;
namespace cancel=sdk::cmd::destroy_espionage_operation_command;
namespace automatic=sdk::cmd::set_espionage_operation_auto_accept_event_command;
using dt::Is;
using Refs=std::vector<Id>;

constexpr Ptr Networks=sdk::ent::CCountry::espionage_manager+
    sdk::ent::CCountryEspionageManager::spy_networks-rt::CPdxArray_count;
constexpr Ptr Active=net::active_operations-rt::CPdxArray_count;
constexpr Ptr Operations=0x335A110,AssetLimit=0x335A9B4,TargetTable=0x255DDF8,ArrayTable=0x24E8370;
static_assert(sdk::kExeTimestamp==0x6B12A621&&Networks==0x30C0&&Active==0x60&&net::stored_assets==0x30&&
    op::assigned_assets==0x60&&op::auto_accept==0x2f0&&op::type==0x78&&op::target==0x80&&op::spy_network==0xAC&&
    create::kSize==0x78&&create::espionage_operation==0x20&&create::espionage_assets==0x28&&
    create::country==0x40&&create::spy_network==0x44&&create::target==0x48&&create::auto_accept==0x74&&
    cancel::country==0x20&&cancel::spy_network==0x24&&cancel::espionage_operation==0x28&&
    automatic::country==0x20&&automatic::espionage_operation==0x24&&automatic::auto_accept==0x28);
struct Layout {
    Ptr vt,factory,release,check,execute,checkSignature,executeSignature;
};
constexpr std::array layouts{
    Layout{create::kVtableRva,create::kFactoryRva,0x1457820,0x1EE4510,0x1EE42F0,
           0x8D4860EC83485540ULL,0x000080EC81485540ULL},
    Layout{cancel::kVtableRva,cancel::kFactoryRva,0x1CAF90,0x1EE52F0,0x1EE4DC0,
           0x74894808245C8948ULL,0x57565520245C8948ULL},
    Layout{automatic::kVtableRva,automatic::kFactoryRva,0x1CAF90,0x1EE58D0,0x1EE5870,
           0x83485708245C8948ULL,0x4C01474899158B48ULL}
};
bool TargetProfile(Ptr b)noexcept{
    // 144F06B/144F0D8 are the actual target selector, not the create
    // validator. Build exactly its candidates for this network's target.
    return Pointer(b+0x144F06B)==0xC0634CFF1729D0E8ULL&&Pointer(b+0x144F0D8)==0x147D83FF172A93E8ULL&&
        Pointer(b+0x144F0AB)==0x48011739B60D8D48ULL&&Pointer(b+0x144F0E7)==0xC985000007E0888BULL&&
        Pointer(b+0x5C1A40)==0x8B4860EC83485340ULL&&Pointer(b+0x5C1B70)==0xE081634838EC8348ULL&&
        Pointer(b+0x5C1B7B)==0x83000005E0918D4CULL&&Pointer(b+0x5C9C10)==0x6C894810245C8948ULL&&
        Pointer(b+0x25C2A68+0x18)==b+0x2540D0&&Pointer(b+0x25411D)==0x43C74801F98CBAE8ULL&&
        Pointer(b+TargetTable+0x38)==b+0x428F70&&Pointer(b+0x428F70)==0x08418B4828EC8348ULL&&
        Pointer(b+0x1736018)==0x48000002B0888D49ULL&&Pointer(b+0x173602C)==0x320475C084D0FF41ULL&&
        Pointer(b+0x1EE4C84)==0x75C084FE6DD027E8ULL&&Pointer(b+0x5C1CB0)==0x57565508245C8948ULL&&
        Pointer(b+0x5C2910)==0x57565508245C8948ULL&&Pointer(b+0x5C2BD0)==0x48000006B8878B49ULL&&
        Pointer(b+0x5C2BE2)==0x4D6E75C0841050FFULL&&
        Pointer(b+0x1EE4979)==0x010000009845C748ULL&&Pointer(b+0x1EE4AE2)==0x840FC084901050FFULL&&
        Pointer(b+0x1EE4C3D)==0x1C75C084901050FFULL&&Pointer(b+0x1EE4CA3)==0x75C084FE6DDC68E8ULL;
}
}
std::optional<unsigned> Kind(std::string_view name)noexcept{
    for(unsigned i=0;i<Actions.size();++i)if(name==Actions[i])return i;
    return {};
}
bool Profile(Ptr b,unsigned which)noexcept{
    if(!b||which>=layouts.size())return false;
    const auto& s=layouts[which];
    if(Pointer(b+s.vt)!=b+s.release||Pointer(b+s.vt+0x40)!=b+s.check||Pointer(b+s.vt+0x48)!=b+s.execute||
       Pointer(b+s.release)!=(which==Start?0x83485708245C8948ULL:0x8D4820EC83485340ULL)||
       Pointer(b+s.factory)!=(which==Start?0x000090EC81485340ULL:0x000030B928EC8348ULL)||
       Pointer(b+s.check)!=s.checkSignature||!m56::effects::entry(b,s.execute,s.executeSignature)||
       Pointer(b+0xAB4B64)!=0x48000030C8B08B48ULL||Pointer(b+0x6EA38C)!=0x8B000000AC908B41ULL)return false;
    if(which==Auto)return Pointer(b+0x1EE58B0)==0x32D8F62841B60F41ULL&&
        Pointer(b+0x1EE58BD)==0x000002F082300224ULL&&Pointer(b+0x1EE5963)==0x0D7520473B18408BULL;
    if(which==Cancel)return Pointer(b+0x1EE4E62)==0x00F0BAFE9B54F9E8ULL&&
        Pointer(b+0x89A3BE)==0x087F83FFAA2D4DE8ULL&&Pointer(b+0x89A414)==0x83000000007445C7ULL&&
        Pointer(b+0xA73FA5)==0x00000008F844C74AULL&&
        Pointer(b+0x1EE5214)==0x8D4890FEB8ECC7E8ULL&&Pointer(b+0xA73EF4)==0x4B8D48FFFFF377E8ULL&&
        Pointer(b+0xA73F05)==0x3D8B48FFE26556E8ULL;
    return TargetProfile(b)&&Pointer(b+0x415B53)==0x4802F44E5A0D8D4CULL&&
        Pointer(b+0xA73A41)==0xDD0B41FFE247DAE8ULL&&Pointer(b+0x8982EB)==0x89000000888B894CULL&&
        Pointer(b+0x8982FF)==0x8948000000AC9389ULL&&
        Pointer(b+0x16E623A)==0x4801C74773152B44ULL&&Pointer(b+0x144FEA5)==0xD2339000A94366E8ULL&&
        Pointer(b+0x144FEB1)==0x358D4800A9465AE8ULL&&Pointer(b+0x1EE4282)==0x405E89FE339439E8ULL&&
        Pointer(b+0x21D6C0)==0x6C894818245C8948ULL&&Pointer(b+0x1EE45B2)==0x8B489000000209E8ULL&&
        Pointer(b+0x1EE47C0)==0x54894818245C8948ULL&&Pointer(b+0x1EE4D41)==0x8D4890FE6E43CAE8ULL&&
        Pointer(b+0x1EE435F)==0x158B48FE8067ECE8ULL&&Pointer(b+0x6EAC37)==0x74C08400001214E8ULL&&
        Pointer(b+0x6EAC45)==0xC38348FFFFCB86E8ULL&&Pointer(b+0x1EE4402)==0x8B48000002F08B88ULL&&
        Pointer(b+0x1EE44C7)==0x8F8B48FE6E4C44E8ULL&&Pointer(b+0x1EE44F2)==0x8B4890FE9FD609E8ULL;
}

namespace {
#include "spy_selection.inc"
#include "spy_command.inc"
}
#include "spy_receipt.inc"
#include "spy_definitions.inc"
#include "spy_options.inc"
} // namespace ai_player::spy_orders

#include "spy_event.inc"
