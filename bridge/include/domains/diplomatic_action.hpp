#pragma once
#include "core/p0_effects.hpp"

#include "domains/fleet_native.hpp"
#include "domains/diplomatic_terms.hpp"
#include "domains/diplomatic_federation.hpp"
#include "domains/diplomatic_membership.hpp"
#include "domains/diplomatic_requests.hpp"
#include "domains/diplomatic_preftl.hpp"
#include "domains/diplomatic_opinion.hpp"
#include "domains/diplomatic_ideology.hpp"
#include "domains/diplomatic_favors.hpp"
#include "domains/diplomatic_subject.hpp"
#include "domains/diplomatic_agreements.hpp"
#include "domains/diplomatic_agreement_receipt.hpp"
#include "sdk/access.hpp"
#include <nlohmann/json.hpp>

namespace ai_player::diplomatic_action {
using Address = std::uintptr_t;
using Id = std::uint32_t;

// Only bilateral actions whose full native payload consists of the two
// countries. Token/key pairs are from the 4.6.2 lexer registrations.
struct Kind { std::string_view key; Id token; };
inline constexpr Kind Supported[] {
    {"action_form_research_agreement",0x2A4E},
    {"action_break_research_agreement",0x2A51},
    {"action_make_rival",0x33BB},
    {"action_end_rivalry",0x355B},
    {"action_close_borders",0x36CD},
    {"action_open_borders",0x36CE},
    {"action_form_defensive_pact",0x36D5},
    {"action_break_defensive_pact",0x36D6},
    {"action_form_commercial_pact",0x3CFB},
    {"action_break_commercial_pact",0x3CFC},
    {"action_form_non_aggression_pact",0x4125},
    {"action_break_non_aggression_pact",0x4126},
    {"action_guarantee_independence",0x4127},
    {"action_break_guarantee",0x4128},
    {"action_support_independence",0x4129},
    {"action_break_support",0x412A},
    {"action_form_migration_pact",0x413A},
    {"action_break_migration_pact",0x413B},
    {"action_form_waystation_pact",0x413C},
    {"action_break_waystation_pact",0x413D},
    // 1A014B / 1A2A1D / 1BE7B8 / 1BE7D1 register the four keys.
    // AD1D27 / AD1FBF / AD2A9E / AD2A74 build bilateral 0x50 actions.
    {"action_embassy",0x33BA},
    {"action_recall_embassy",0x355C},
    {"action_declare_ideological_rival",0x472F},
    {"action_end_ideological_rivalry",0x4730},
    // Further bilateral actions. Same 0x50 object and A4F3A0 constructor.
    // Registration / factory RVAs. Modal, envoy and parameterized payloads excluded.
    {"action_ask_to_join_federation",0x2EBF}, // 1984C8 / AD1C2F
    {"action_sow_peace",0x33B9}, // 1A0132 / AD1D51
    {"action_insult",0x33BC}, // 1A017D / AD1EAA
    {"action_integrate_subject",0x35D5}, // 1A35EE / AD1F41
    {"action_release_subject",0x35BC}, // 1A337D / AD1F6B
    {"action_ask_to_be_released_subject",0x35BB}, // 1A3364 / AD1F95
    {"action_cancel_subject_integration",0x35DA}, // 1A366B / AD1FE9
    {"action_ask_to_leave_federation",0x37D1}, // 1A678A / AD213C
    {"action_end_federation_association_status",0x371C}, // 1A55DD / AD2166
    {"action_ask_for_federation_association_status",0x371B}, // 1A55C4 / AD2190
    {"action_revoke_federation_association_status",0x371A}, // 1A55AB / AD21BA
    {"action_pledge_secret_fealty",0x3B56}, // 1ABF87 / AD21E4
    {"action_propose_to_break_secret_fealty",0x3B59}, // 1ABFD2 / AD2224
    {"action_break_secret_fealty",0x3B58}, // 1ABFB9 / AD224E
    {"action_propose_secret_fealty",0x3B57}, // 1ABFA0 / AD2278
    {"action_ask_to_join_galactic_empire",0x3EC0}, // 1B14E1 / AD23D3
    {"action_kick_from_federation",0x4138}, // 1B5299 / AD2585
    {"action_reveal_presence",0x41C7}, // 1B6090 / AD282E
    {"action_societal_enlightenment",0x41C8}, // 1B60A9 / AD2858
    {"action_stop_societal_enlightenment",0x41C9}, // 1B60C2 / AD2882
    {"action_open_technological_enlightenment",0x41CA}, // 1B60DB / AD28AC
    {"action_stop_open_technological_enlightenment",0x41CB}, // 1B60F4 / AD28D6
    {"action_stratified_technological_enlightenment",0x41CC}, // optional loaded definition, AD2900
    {"action_stop_stratified_technological_enlightenment",0x41CD}, // AD292A
    {"action_pre_ftl_trade",0x41CE}, // 1B613F / AD2954
    {"action_stop_pre_ftl_trade",0x41CF}, // 1B6158 / AD297E
    {"action_invite_adopt_ideology",0x4724}, // 1BE6A5 / AD2AC8
    // Native bool defaults are part of the variant identity, never player input.
    {diplomatic_membership::Leave,0x2EC0}, // 1984E8 / AD1CC1
    {diplomatic_membership::Associate,0x3719}, // 1A5599 / AD20DA
    {diplomatic_membership::Appoint,0x41C5}, // 1B6065 / AD2729
    {diplomatic_membership::Dismiss,0x41C6}, // 1B607E / AD2795
};

inline constexpr Kind EnvoyOnly[] {{"action_improve_relation",0x3554},{"action_harm_relation",0x3555}};
namespace assign=sdk::cmd::assign_leader_command;

// 1ED5B52 -> ACA700. At ACAA2F the type-4 location selects the mask
// returned by ACC4E4 through ACC504. ACAA3C uses the loaded class flags.
inline Address OwnedEnvoy(Address base,Id country,Id id) noexcept {
    auto leader=engine::Resolve(base,sdk::db::CLeader,sdk::rt::CLeader_id,id);
    Id owner{},flags{};
    if (!leader || !engine::Read(leader+sdk::ent::CLeader::country,owner) || owner!=country) return 0;
    auto type=engine::Pointer(leader+sdk::ent::CLeader::class_);
    return type && engine::Read(type+0x1A8,flags) && (flags&0x2000) ? leader : 0;
}
inline bool EnvoyProfile(Address base) noexcept {
    const auto vt=base+assign::kVtableRva;
    return base && engine::Pointer(vt)==base+0x781640 && engine::Pointer(vt+64)==base+0x1ED5A60 &&
        engine::Pointer(vt+72)==base+0x1ED59F0 &&
        engine::Pointer(base+assign::kFactoryRva)==0x000038b928ec8348ULL &&
        engine::Pointer(base+0xD02B65)==0x28c48348013440c6ULL &&
        engine::Pointer(base+0x1ED5A60)==0x6c894810245c8948ULL &&
        m56::effects::entry(base,0x1ED59F0,0x5d158b4838ec8348ULL) &&
        engine::Pointer(base+0xACAA3C)==0x840f000001a88785ULL &&
        engine::Pointer(base+0xACC504)==0x00acc4c600acc4e4ULL &&
        engine::Pointer(base+0xACC4E4)==0xc4834800002000b8ULL;
}

// Worker thread: no heap, game calls, name localization or shared mutable
// lookups. AFFB46/AFFB4D serialize the definition token from action+40.
inline bool ControlledProposal(Address base,Address command,Id country) noexcept {
    if (!base || !command || country==engine::InvalidId) return false;
    const auto vt=engine::Pointer(command);
    if (vt!=base+assign::kVtableRva && vt!=base+sdk::cmd::diplo_action_propose_command::kVtableRva)
        return false;
    const auto actorPtr=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    Id humans{};
    if (!actorPtr || !engine::Read(actorPtr+0x361C,humans) || humans) return false;
    if (vt==base+assign::kVtableRva) {
        Id leader{},kind{},target{};
        std::uint8_t location{};
        return engine::Read(command+assign::location,location) && location==4 &&
            engine::Read(command+assign::location+4,kind) && kind<2 &&
            engine::Read(command+assign::location+8,target) && target!=country && target!=engine::InvalidId &&
            EnvoyProfile(base) && engine::Read(command+assign::leader,leader) && OwnedEnvoy(base,country,leader);
    }
    if (vt!=base+sdk::cmd::diplo_action_propose_command::kVtableRva) return false;
    const Address action=engine::Pointer(command+0x20);
    Id actor{},recipient{},token{};
    if (!action || !engine::Read(action+sdk::ent::CDiplomaticAction::actor,actor) || actor!=country ||
        !engine::Read(action+sdk::ent::CDiplomaticAction::recipient,recipient) ||
        recipient==engine::InvalidId) return false;
    const Address definition=engine::Pointer(action+0x40);
    Id flags{};
    if (!definition || !engine::Read(definition+0x88,token) ||
        !engine::Read(definition+0x660,flags) || (flags&0x200000)) return false;
    if(token==diplomatic_federation::LawToken) {
        namespace df=diplomatic_federation;
        namespace dt=diplomatic_terms;
        engine::PdxString key{};char text[64]{};
        Id owner{},leader{};
        if(!df::Profile(base)||engine::Pointer(action)!=base+df::LawTable||
           !engine::Read(actorPtr+sdk::ent::CCountry::federation,owner)||owner==engine::InvalidId)return false;
        const auto federation=engine::Resolve(base,sdk::db::CFederation,sdk::rt::CFederation_id,owner);
        if(!federation||!engine::Read(federation+sdk::ent::CFederation::leader,leader)||leader!=recipient)return false;
        dt::Registry db;
        const auto law=engine::Pointer(action+0x50);
        Id i{};
        return law&&db.Open(base,sdk::glob::TGameDatabase_CFederationLawDatabase_pInstance)&&
            engine::Read(law+8,i)&&db.At(i)==law&&engine::Read(definition+0x20,key)&&
            key.size==df::LawKey.size()&&key.size<=key.capacity&&key.capacity>=16&&key.size<=sizeof(text)&&
            engine::Copy(text,key.heap_text,key.size)&&std::string_view(text,key.size)==df::LawKey;
    }
    if(recipient==country)return false;
    if(const auto selected=diplomatic_federation::Action(token);!selected.empty()) {
        namespace df=diplomatic_federation;
        namespace dt=diplomatic_terms;
        engine::PdxString key{};char text[64]{};
        dt::Registry db;
        const auto type=engine::Pointer(action+df::TypeOffset(selected));
        Id index{},owner{};
        if(!df::TypeProfile(base,selected)||engine::Pointer(action)!=base+df::Table(selected)||
           !db.Open(base,sdk::glob::TGameDatabase_CFederationTypeDatabase_pInstance)||!type||
           !engine::Read(type+8,index)||db.At(index)!=type||
           !engine::Read(actorPtr+sdk::ent::CCountry::federation,owner)||
           !engine::Read(definition+0x20,key)||key.size!=selected.size()||key.capacity<16||key.size>key.capacity||
           key.size>sizeof(text)||!engine::Copy(text,key.heap_text,key.size)||std::string_view(text,key.size)!=selected)return false;
        const auto federation=owner==engine::InvalidId?Address{}:
            engine::Resolve(base,sdk::db::CFederation,sdk::rt::CFederation_id,owner);
        if(selected==df::TypeKey) {
            if(!federation||!dt::Is(federation+df::fed::leader,country))return false;
        } else {
            if(!dt::Is(action+0x50,std::uint8_t{}))return false;
            if(owner!=engine::InvalidId) {
                const auto progression=engine::Pointer(federation+df::fed::federation_progression);
                return federation&&progression&&engine::Pointer(progression+df::prog::federation_type)==type&&
                    df::EmptyName(action+0x58)&&db.Stable();
            }
        }
        engine::PdxString value{};
        const auto name=action+0x58;
        return dt::Is(name+sdk::ent::CPersistentName::literal,std::uint8_t{1})&&
            dt::Is(name+sdk::ent::CPersistentName::variables,Id{})&&
            engine::Read(name+sdk::ent::CPersistentName::key,value)&&value.size&&value.size<=128&&
            value.size<=value.capacity&&db.Stable();
    }
    if(const auto selected=diplomatic_agreements::Action(token);!selected.empty()) {
        namespace da=diplomatic_agreements;
        namespace dt=diplomatic_terms;
        engine::PdxString key{};char text[64]{};
        Id i{},owner{},subject{};
        dt::Registry db;
        const auto preset=engine::Pointer(action+da::TermData+0x70);
        return da::EditorProfile(base)&&engine::Pointer(action)==base+da::Table(selected)&&
            da::Parties(action,actor,recipient,selected,owner,subject)&&
            preset&&db.Open(base,sdk::glob::TGameDatabase_CAgreementPresetDatabase_pInstance)&&
            engine::Read(preset+8,i)&&db.At(i)==preset&&engine::Read(definition+0x20,key)&&
            key.size==selected.size()&&key.size<=key.capacity&&key.capacity>=16&&key.size<=sizeof(text)&&
            engine::Copy(text,key.heap_text,key.size)&&std::string_view(text,key.size)==selected;
    }
    if(token==diplomatic_terms::CancelToken) {
        namespace dt=diplomatic_terms;
        engine::PdxString key{};char text[64]{};
        Id deal{};
        return (flags&0x100)&&engine::Read(action+0x50,deal)&&
            dt::Cancellation(base,action,actor,recipient,deal)&&dt::Deal(base,actor,recipient,deal)&&
            engine::Read(definition+0x20,key)&&key.size==dt::CancelKey.size()&&key.size<=key.capacity&&
            key.capacity>=16&&key.size<=sizeof(text)&&engine::Copy(text,key.heap_text,key.size)&&
            std::string_view(text,key.size)==dt::CancelKey;
    }
    if(token==diplomatic_terms::TradeToken) {
        namespace dt=diplomatic_terms;
        engine::PdxString key{};char text[64]{};
        return dt::Profile(base)&&engine::Pointer(action)==base+dt::TradeTable&&
            dt::Giving(action+0x50,actor,recipient)==action+0x68&&
            engine::Read(definition+0x20,key)&&key.size==dt::TradeKey.size()&&key.size<=key.capacity&&
            key.capacity>=16&&key.size<=sizeof(text)&&engine::Copy(text,key.heap_text,key.size)&&
            std::string_view(text,key.size)==dt::TradeKey;
    }
    for (const auto& kind:Supported) if (kind.token==token) {
        namespace dm=diplomatic_membership;
        Id amount{};
        if(!engine::Read(action+0x4C,amount)||(token!=diplomatic_opinion::PeaceToken&&amount&&
           !diplomatic_favors::Exact(base,action,actor,recipient,amount)))return false;
        if(const auto d=diplomatic_subject::Find(token);d&&
           (kind.key!=d->key||!diplomatic_subject::Fields(base,action,*d)))return false;
        if(const auto d=diplomatic_requests::Find(token);d&&
           (kind.key!=d->key||!diplomatic_requests::Fields(base,action,*d)))return false;
        if(const auto d=diplomatic_preftl::Find(token);d&&
           (kind.key!=d->key||!diplomatic_preftl::Fields(base,action,*d)))return false;
        if(diplomatic_opinion::Handles(token)&&
           !diplomatic_opinion::Fields(base,action,token==diplomatic_opinion::PeaceToken))return false;
        if(token==diplomatic_ideology::Token&&!diplomatic_ideology::Fields(base,action))return false;
        if(const auto d=dm::Find(kind.key);d&&(!dm::Fields(base,action,*d)||
           (d->key==dm::Leave&&dm::LeaveTarget(base,actorPtr)!=recipient)))return false;
        engine::PdxString text{};
        char key[64]{};
        if (!engine::Read(definition+0x20,text) || text.size!=kind.key.size() ||
            text.size>text.capacity || text.size>sizeof(key)) return false;
        if (text.capacity<16) return std::string_view(text.inline_text,text.size)==kind.key;
        return engine::Copy(key,text.heap_text,text.size) && std::string_view(key,text.size)==kind.key;
    }
    return false;
}
bool Available(Address base) noexcept;
bool VariantProfile(Address base,std::string_view action) noexcept;
nlohmann::json LawPage(Address base,Address state,Id country,Id offset,Id limit);
nlohmann::json TypePage(Address base,Address state,Id country,Id target,std::string_view key,
                        Id offset,Id limit,bool onlyAvailable);
nlohmann::json TradePage(Address base,Address state,Id country,Id target,std::string_view side,
                         std::string_view clause,Id offset,Id limit,bool onlyAvailable);
nlohmann::json WarInvitationPage(Address base,Address state,Id country,Id offset,Id limit,const nlohmann::json& args);
nlohmann::json VotePage(Address base,Address state,Id country,Id offset,Id limit,const nlohmann::json& args);
bool VoteProfile(Address base) noexcept;
bool CaptureVote(Address base,Id country,const nlohmann::json& p,nlohmann::json& before);
bool VoteResult(Address base,Id country,const nlohmann::json& p,const nlohmann::json& before,nlohmann::json& effect);
bool FollowVote(Address base,Id country,const nlohmann::json& receipt,nlohmann::json& effect);
bool DecodeVote(Address base,Address command,Id country,nlohmann::json& p);
bool PrepareVote(Address base,Id country,const nlohmann::json& p,Address& command);
std::string Vote(Address base,Id country,const nlohmann::json& p,nlohmann::json& data);
bool DecodeDraft(Address base,Address action,Id country,Id target,nlohmann::json& params);
bool PrepareDraft(Address base,Id country,Id target,const nlohmann::json& params,Address& out,
                  nlohmann::json* nativeArgs=nullptr);
fleet_native::Result Draft(Address base,Address state,Id country,Id target,
                           const nlohmann::json& params,bool submit,nlohmann::json& data);
nlohmann::json Options(Address base,Address state,Id country,Id target,std::string_view only={});
fleet_native::Result Execute(Address base,Address state,Id country,Id target,std::string_view action,
                             Id envoy_id=engine::InvalidId) noexcept;
} // namespace ai_player::diplomatic_action
