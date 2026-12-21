#include "domains/galactic_orders.hpp"
#include "domains/choice_message.hpp"
#include "domains/diplomatic_terms.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/fleet_native.hpp"
#include "domains/tradition_quote.hpp"
#include "core/authority.hpp"
#include "core/p0_effects.hpp"
#include <algorithm>
#include <array>
#include <cstring>
#include <limits>
#include <map>
#include <utility>
#include <vector>

namespace ai_player::galactic_orders {
namespace {
using engine::Read;
using engine::Pointer;
using engine::InvalidId;
using diplomatic_terms::Is;
namespace dt=diplomatic_terms;
namespace rt=sdk::rt;
namespace db=sdk::db;
namespace glob=sdk::glob;
namespace cmd=sdk::cmd;
namespace law=sdk::ent::CResolution;
namespace hub=sdk::ent::CGalacticCommunity;
namespace nation=sdk::ent::CCountry;
namespace proposal=cmd::propose_resolution_command;
namespace borrow=cmd::borrow_diplo_weight_for_resolution_command;
namespace focusCommand=cmd::pass_resolution_type_command;
using Refs=std::set<Id>;
using List=std::vector<Id>;
using Credits=std::map<Id,Id>;
constexpr Ptr Community=sdk::ent::CGameState::galactic_community,Ideologies=0x335A390;
constexpr Ptr Types=glob::TGameDatabase_CResolutionTypeDatabase_pInstance;
constexpr Ptr Categories=glob::TGameDatabase_CResolutionCategoryDatabase_pInstance;
constexpr Id MaxRows=65536,MaxCredits=128;
static_assert(sdk::kExeTimestamp==0x6B12A621&&Community==0x550&&nation::subjects==0x2B30&&
    hub::members==0x180&&hub::proposed==0x1C8&&hub::passed==0x1E0&&hub::failed==0x1F8&&
    hub::voting==0x2D0&&hub::last==0x2D4&&law::actual_target==0x24&&law::freeze_date==0x2C&&
    law::pass_date==0x30&&law::supporters==0x38&&law::opponents==0x50&&
    proposal::type==0x20&&proposal::country==0x28&&proposal::target==0x2C&&borrow::kSize==0x48);
struct Layout {Ptr table,factory,release,check,execute,checkSig,runSig;};
constexpr std::array layouts{
    Layout{proposal::kVtableRva,proposal::kFactoryRva,0x781640,0xBA1B80,0xBA18E0,
        0x8D4860EC83485540ULL,0x4156415441575540ULL},
    Layout{cmd::support_proposed_resolution_command::kVtableRva,cmd::support_proposed_resolution_command::kFactoryRva,
        0x1CAF90,0xBA3B80,0xBA3A00,0x57565508245C8948ULL,0x6C894808245C8948ULL},
    Layout{cmd::oppose_proposed_resolution_command::kVtableRva,cmd::oppose_proposed_resolution_command::kFactoryRva,
        0x1CAF90,0xBA4430,0xBA42B0,0x57565508245C8948ULL,0x6C894808245C8948ULL},
    Layout{cmd::remove_support_for_proposed_resolution_command::kVtableRva,
        cmd::remove_support_for_proposed_resolution_command::kFactoryRva,
        0x1CAF90,0xBA4BD0,0xBA4A50,0x57565508245C8948ULL,0x6C894808245C8948ULL},
    Layout{cmd::withdraw_proposed_resolution_command::kVtableRva,cmd::withdraw_proposed_resolution_command::kFactoryRva,
        0x1CAFD0,0xBA7270,0xBA7180,0x8B4820EC83485740ULL,0x3D8020EC83485340ULL},
    Layout{cmd::propose_emergency_measure_command::kVtableRva,cmd::propose_emergency_measure_command::kFactoryRva,
        0x1CAFD0,0xBA6A80,0xBA69B0,0x74894808245C8948ULL,0x3D8020EC83485340ULL},
    Layout{cmd::veto_resolution_command::kVtableRva,cmd::veto_resolution_command::kFactoryRva,
        0x1CAFD0,0xBA61E0,0xBA6040,0x8D4860EC83485540ULL,0x8D4860EC83485540ULL},
    Layout{cmd::freeze_proposed_resolution_command::kVtableRva,cmd::freeze_proposed_resolution_command::kFactoryRva,
        0x1CAFD0,0xBA75B0,0xBA7390,0x8D4860EC83485540ULL,0x8D4870EC83485540ULL},
    Layout{cmd::end_senate_session_command::kVtableRva,cmd::end_senate_session_command::kFactoryRva,
        0x1CAFD0,0xBA7AB0,0xBA78D0,0x8D4860EC83485540ULL,0x8D4870EC83485540ULL},
    Layout{cmd::join_community_command::kVtableRva,cmd::join_community_command::kFactoryRva,
        0x1CAFD0,0xBA52E0,0xBA51F0,0x8148574156415540ULL,0x74894808245C8948ULL},
    Layout{cmd::leave_community_command::kVtableRva,cmd::leave_community_command::kFactoryRva,
        0x1CAFD0,0xBA58D0,0xBA57B0,0x0000B0EC81485540ULL,0x74894808245C8948ULL},
    Layout{borrow::kVtableRva,borrow::kFactoryRva,0x79A7C0,0x79B130,0x79B6A0,
        0x5756551024548948ULL,0x000080EC81485540ULL},
    Layout{focusCommand::kVtableRva,focusCommand::kFactoryRva,0x1CAF90,0xBA2B10,0xBA2950,
        0x8D4860EC83485540ULL,0x000080EC81485540ULL}
};
static_assert(layouts.size()==Actions.size()&&Focus+1==Actions.size()&&
    focusCommand::country==0x20&&focusCommand::type==0x28&&focusCommand::kSize==0x30);
bool Ballot(unsigned i)noexcept{return i>=Support&&i<=Abstain;}
bool Membership(unsigned i)noexcept{return i==Join||i==Leave;}
bool SubjectProfile(Ptr b)noexcept{
    return Pointer(b+0xA67780)==0x83485618245C8948ULL&&Pointer(b+0xA6779C)==0xC28B00002AF0928BULL&&
        Pointer(b+0xA678D2)==0x4801B040245C8B48ULL;
}
bool PassedProfile(Ptr b)noexcept{
    return Pointer(b+0x6D2EB7)==0x448B4130244C8941ULL&&Pointer(b+0x6D2EC1)==0x48000002D4878941ULL&&
        Pointer(b+0x6D2E36)==0xE8000001E08F8D49ULL&&Pointer(b+0x6D35A9)==0xE8000001F88F8D49ULL&&
        Pointer(b+0x6D35B9)==0x48000002D4878941ULL;
}
bool BorrowProfile(Ptr b)noexcept;
bool FocusProfile(Ptr b)noexcept;
bool TypeProfile(Ptr b)noexcept;
}
std::optional<unsigned> Kind(std::string_view name)noexcept{
    for(unsigned i=0;i<Actions.size();++i)if(Actions[i]==name)return i;
    return {};
}
bool Profile(Ptr b,unsigned which)noexcept{
    if(!b||which>=layouts.size())return false;
    const auto& row=layouts[which];
    const auto factory=which==Propose?0x000038B928EC8348ULL:which==Borrow?0x83485710245C8948ULL:
        Ballot(which)||which==Focus?0x000030B928EC8348ULL:0x000028B928EC8348ULL;
    if(Pointer(b+row.table)!=b+row.release||Pointer(b+row.table+0x40)!=b+row.check||
       Pointer(b+row.table+0x48)!=b+row.execute||Pointer(b+row.factory)!=factory||
       Pointer(b+row.release)!=(which==Borrow?0x74894808245C8948ULL:0x8D4820EC83485340ULL)||
       Pointer(b+row.check)!=row.checkSig||!m56::effects::entry(b,row.execute,row.runSig))return false;
    switch(which){
    case Propose:return TypeProfile(b)&&SubjectProfile(b)&&Pointer(b+0xBA1A70)==0x244489482C478B48ULL&&
        Pointer(b+0xBA1A8A)==0x058B4CFFB2F261E8ULL&&Pointer(b+0x6D0DE0)==0x84F641FFC8828BE8ULL&&
        Pointer(b+0xBA1B45)==0x75C084FFEC5C36E8ULL&&Pointer(b+0xBA1B57)==0xC78348FFB32404E8ULL;
    case Support:return SubjectProfile(b)&&Pointer(b+0xBA3ADF)==0xBB8B48FFB3047CE8ULL&&
        Pointer(b+0xBA3B42)==0x75C084FFEC3C39E8ULL&&Pointer(b+0xBA3B54)==0xC78348FFB30407E8ULL&&
        Pointer(b+0x6D3FC8)==0xCE8B48FFE4D6E3E8ULL;
    case Oppose:return SubjectProfile(b)&&Pointer(b+0xBA438F)==0xBB8B48FFB2FC5CE8ULL&&
        Pointer(b+0xBA43F2)==0x75C084FFEC3389E8ULL&&Pointer(b+0xBA4404)==0xC78348FFB2FBE7E8ULL&&
        Pointer(b+0x6D4058)==0xCE8B48FFE4D713E8ULL;
    case Abstain:return SubjectProfile(b)&&Pointer(b+0xBA4B2F)==0xBB8B48FFB2F54CE8ULL&&
        Pointer(b+0xBA4B92)==0x75C084FFEC2BE9E8ULL&&Pointer(b+0xBA4BA4)==0xC78348FFB2F4D7E8ULL&&
        Pointer(b+0x6D40E8)==0xCE8B48FFE4D743E8ULL;
    case Withdraw:return Pointer(b+0xBA7257)==0xC48348FF6F9594E9ULL;
    case Emergency:return Pointer(b+0xBA6A74)==0xCCCCCCFFB2F697E9ULL&&Pointer(b+0x6D19E6)==0x48000002D0878941ULL;
    case Veto:return PassedProfile(b)&&Pointer(b+0xBA61C7)==0x8B4890FFB2D484E8ULL&&
        Pointer(b+0x6D3B1D)==0xD8B60FFFFFF43EE8ULL;
    case Freeze:return Pointer(b+0xBA7595)==0x8B4890FFB2EF26E8ULL&&Pointer(b+0x6D6537)==0x01C88B8D482C4789ULL;
    case EndSession:return PassedProfile(b)&&Pointer(b+0xBA7A8A)==0x8B4890FFB2A281E8ULL;
    case Join:return Pointer(b+0xBA52CD)==0xCCCCCCFFB2F6BEE9ULL&&Pointer(b+0xBA538F)==0xB60F41244EB60F41ULL&&
        Pointer(b+0xBA539C)==0x0FC13A012402E8C0ULL;
    case Leave:return Pointer(b+0xBA58BE)==0xCCCCCCFFB2F77DE9ULL;
    case Borrow:return BorrowProfile(b)&&Pointer(b+0x79B85D)==0x8B489000092E5EE8ULL;
    case Focus:return FocusProfile(b);
    default:return false;
    }
}
#include "galactic_state.inc"
#include "galactic_proposals.inc"
#include "galactic_focus.inc"
#include "galactic_favors.inc"
#include "galactic_command.inc"
#include "galactic_receipts.inc"
#include "galactic_pages.inc"
} // namespace ai_player::galactic_orders
