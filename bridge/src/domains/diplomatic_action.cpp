#include "core/p0_effects.hpp"
#include "domains/diplomatic_action.hpp"
#include "domains/empire_settings.hpp"
#include "domains/diplomatic_ballot.hpp"
#include "core/diplomatic_pages.hpp"
#include "core/native_event_scope.hpp"
#include "domains/diplomatic_receipts.hpp"
#include "domains/war_actions.hpp"
#include "domains/leader_orders.hpp"
#include "domains/wars.hpp"
#include "domains/subject_details.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/space.hpp"
#include "domains/observation_mission.hpp"
#include "domains/space_station.hpp"
#include "domains/special_entity.hpp"
#include "sdk/semantics.hpp"
#include "domains/choice_message.hpp"
#include <set>
#include <numeric>

#include "diplomatic_observation.inc"
namespace ai_player::diplomatic_action {
namespace {
using engine::Pointer;
using engine::Read;
using fleet_native::Result;
using nlohmann::json;
namespace cmd=sdk::cmd::diplo_action_propose_command;
namespace act=sdk::ent::CDiplomaticAction;
namespace rt=sdk::rt;
namespace glob=sdk::glob;
namespace da=diplomatic_agreements;
namespace dm=diplomatic_membership;
namespace opinion=diplomatic_opinion;
inline constexpr Kind SowPeace{opinion::Peace,opinion::PeaceToken};

constexpr Address Create=sdk::fn::NDiplomacyUtil_CreateDiplomaticAction;
constexpr Address Validate=0xAFFBF0, Submit=0xAFFAE0, Destroy=0xAFFA20;
constexpr Address FixedAllocator=0x25366A0;

struct Command {
    Address vtable,header[3],action;
};
static_assert(sizeof(Command)==cmd::kSize && offsetof(Command,action)==0x20);

// A52065..A52179. The table used in the proposal's own affordability test
// covers only upfront payments. Treaty upkeep and the other party's decision
// are separate. Never subtract a resource or force the diplomatic effect.
using Table=diplomatic_terms::ResourceTable;
struct Native {
    Command* (*make)();
    Address (*create)(Address,Address,Address);
    bool (*potential)(Address,void*);
    void (*cost)(Address,Table*);
    bool (*validate)(Command*,void*);
    void (*execute)(Command*);
    Address (*destroy)(Command*,unsigned);
};
Native Functions(Address base) noexcept {
    return {
        reinterpret_cast<decltype(Native::make)>(base+cmd::kFactoryRva),
        reinterpret_cast<decltype(Native::create)>(base+Create),
        nullptr,nullptr,
        reinterpret_cast<decltype(Native::validate)>(base+Validate),
        reinterpret_cast<decltype(Native::execute)>(base+Submit),
        reinterpret_cast<decltype(Native::destroy)>(base+Destroy)
    };
}

struct Pair {
    Address base,state,idler,actor,other;
    Id country,target;
    bool paired{},federationVote{},observationOnly{};
    Pair(Address b,Address s,Id c,Id t) noexcept
        : base(b),state(s),idler(Pointer(b+glob::g_CurrentInGameIdler)),
          actor(diplomacy::relations::Country(b,c)),other(diplomacy::relations::Country(b,t)),
          country(c),target(t) {}
    bool Safe() const noexcept {
        std::uint8_t busy{},mp{};
        Id humans{};
        Address loading{};
        return base && state && idler && country!=engine::InvalidId && actor && other &&
            Pointer(base+glob::g_CurrentGameState)==state && Pointer(base+glob::g_CurrentInGameIdler)==idler &&
            Read(base+glob::s_pLoadGameProgress,loading) && !loading &&
            Read(idler+rt::CGameIdler_is_multiplayer,mp) && mp==std::uint8_t(paired) &&
            Read(idler+rt::CInGameIdler_busy,busy) && !busy &&
            diplomacy::relations::Country(base,country)==actor && diplomacy::relations::Country(base,target)==other &&
            Read(actor+0x361C,humans) && !humans &&
            (actor==other ? federationVote&&country==target :
                observationOnly?diplomatic_preftl::Accessible(base,country,target,diplomatic_preftl::Home):
                diplomacy::Known(base,country,target));
    }
};
struct Definitions {
    Address items{};
    Id count{};
    bool Open(Address base,Address rva) noexcept {
        auto db=Pointer(base+rva);
        return db && Read(db+rt::TGameDatabase_count,count) && count && count<=4096 &&
            Read(db+rt::TGameDatabase_items,items) && items;
    }
    Address At(Id index) const noexcept { return Pointer(items+index*sizeof(Address)); }
};
Address Find(Address base,const Kind& kind) {
    Definitions defs;
    if (!defs.Open(base,glob::TGameDatabase_CDiplomaticActionTypeDatabase_pInstance)) return 0;
    Address selected{};
    for (Id i=0;i<defs.count;++i) {
        auto def=defs.At(i);
        Id token{};
        if (!def || !Read(def+0x88,token)) return 0;
        if (token!=kind.token) continue;
        if (selected || engine::DefinitionKey(def)!=kind.key) return 0;
        selected=def;
    }
    return selected;
}

struct Proposal {
    Native api;
    Command* command{};
    Address action{};
    ~Proposal() { Release(); }
    void Release() noexcept {
        // AFFA20 owns the scoped action pointer after transfer. This releases
        // both on preview, failed validation and successful submission.
        auto* old=command;
        command=nullptr;
        __try { if (old) api.destroy(old,1); }
        __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    bool Prepare(const Pair& p,Address type,Id cancelDeal=engine::InvalidId) noexcept {
        __try {
            command=api.make();
            if (!command || command->vtable!=p.base+cmd::kVtableRva || command->action) return false;
            if(cancelDeal!=engine::InvalidId) {
                // AD1DB2 initializes an unlisted action with an invalid ref.
                // AEE5B3/AEE5F3 serialize and deserialize that one field.
                namespace trade=diplomatic_terms;
                if(!trade::Is(type+0x88,trade::CancelToken)||!trade::Deal(p.base,p.country,p.target,cancelDeal))
                    return false;
                action=reinterpret_cast<Address(*)(Id)>(p.base+0xAD1A40)(trade::CancelToken);
                if(!action)return false;
                command->action=action;
                if(Pointer(action)!=p.base+trade::CancelTable||Pointer(action+0x40)!=type||
                   !trade::Is(action+0x50,engine::InvalidId))return false;
                reinterpret_cast<void(*)(Address,Address,Address)>(p.base+0xA4F460)(action,p.actor,p.other);
                if(!trade::Is(action+0x50,engine::InvalidId))return false;
                *reinterpret_cast<Id*>(action+0x50)=cancelDeal;
            } else if(p.federationVote) {
                namespace fed=diplomatic_federation;
                Id token{};
                if(!Read(type+0x88,token)||
                   !(token==fed::LawToken?fed::LawFactoryProfile(p.base):
                     token==fed::TypeToken&&fed::TypeProfile(p.base,fed::TypeKey)))return false;
                action=reinterpret_cast<Address(*)(Id)>(p.base+0xAD1A40)(token);
                if(!action)return false;
                command->action=action;
                if(Pointer(action)!=p.base+(token==fed::LawToken?fed::LawTable:fed::TypeTable)||
                   Pointer(action+0x40)!=type)return false;
                reinterpret_cast<void(*)(Address,Address,Address)>(p.base+0xA4F460)(action,p.actor,p.other);
            } else action=api.create(type,p.actor,p.other);
            if (!action) return false;
            command->action=action;
            const auto vt=Pointer(action);
            Id token{};
            if(!Read(type+0x88,token))return false;
            if(const auto subject=diplomatic_subject::Find(token)){
                if(!diplomatic_subject::Fields(p.base,action,*subject))return false;
            }else if(const auto request=diplomatic_requests::Find(token)){
                if(!diplomatic_requests::Fields(p.base,action,*request))return false;
            }else if(const auto native=diplomatic_preftl::Find(token)){
                if(!diplomatic_preftl::Fields(p.base,action,*native))return false;
            }else if(opinion::Handles(token)){
                if(!opinion::Fields(p.base,action,token==opinion::PeaceToken,1))return false;
            }else if(token==diplomatic_ideology::Token){
                if(!diplomatic_ideology::Fields(p.base,action))return false;
            }else if(vt==p.base+da::DemandTable||vt==p.base+da::RequestTable||vt==p.base+da::NegotiateTable) {
                if(!da::EditorProfile(p.base)||p.base+da::Table(da::Action(token))!=vt)return false;
            } else if(vt<p.base+0x259E0C0||vt>=p.base+cmd::kVtableRva||
                      Pointer(vt+0x38)!=p.base+0xA4F460)return false;
            const auto potential=Pointer(vt+8*sdk::vt::CDiplomaticAction_IsPotential);
            const auto cost=Pointer(vt+0x198);
            if (potential<p.base+0x1000 || potential>=p.base+0x23FD000 ||
                cost<p.base+0x1000 || cost>=p.base+0x23FD000) return false;
            if (!api.potential) api.potential=reinterpret_cast<decltype(api.potential)>(potential);
            if (!api.cost) api.cost=reinterpret_cast<decltype(api.cost)>(cost);
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    bool Matches(const Pair& p,Address type) const noexcept {
        Id from{},to{};
        return command && action && Pointer(reinterpret_cast<Address>(command)+0x20)==action &&
            Pointer(reinterpret_cast<Address>(command))==p.base+cmd::kVtableRva &&
            Pointer(action+0x40)==type && Read(action+act::actor,from) && from==p.country &&
            Read(action+act::recipient,to) && to==p.target && p.Safe();
    }
    bool Offered(bool& potential) const noexcept {
        __try {potential=api.potential(action,nullptr);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
    bool Check(bool& potential,bool& valid) const noexcept {
        __try {
            potential=api.potential(action,nullptr);
            valid=potential && api.validate(command,nullptr);
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    // AFFC00 passes the optional command explanation as r8. The same
    // IsPossible at A52000 forwards this buffer to payment and script checks.
    bool Explain(void* text) const noexcept {
        __try{return !api.validate(command,text);}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Measure(Table& table) const noexcept {
        __try { api.cost(action,&table); return true; }
        __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    Result Run() const noexcept {
        // AFFAE0 -> 7CECC0 validates the proposal again. An exception once
        // execution has begun must not become an automatic retry.
        __try { api.execute(command); return Result::Submitted; }
        __except(EXCEPTION_EXECUTE_HANDLER) { return Result::OutcomeUnknown; }
    }
};

json Price(Address base,const Proposal& proposal) {
    Definitions defs;
    if (!defs.Open(base,glob::TGameDatabase_CStrategicResourceDatabase_pInstance)) return nullptr;
    std::vector<std::int64_t> values(defs.count);
    Table table{nullptr,{values.data(),defs.count,defs.count},nullptr,{base+FixedAllocator,values.data(),defs.count}};
    table.holder=&table.storage;
    table.allocator=&table.stack;
    if (!proposal.Measure(table) || table.holder!=&table.storage || table.allocator!=&table.stack ||
        table.storage.data!=values.data() || table.storage.size!=defs.count ||
        table.storage.capacity!=defs.count) return nullptr;
    json cost=json::object();
    for (Id i=0;i<defs.count;++i) {
        if (!values[i]) continue;
        auto key=engine::DefinitionKey(defs.At(i));
        if (key.empty() || cost.contains(key)) return nullptr;
        cost[key]=static_cast<double>(values[i])/100000;
    }
    return cost;
}

// 12A7D54..12A7DDA uses the listed action's acceptance icon gate,
// recipient player list, optional scripted alternate, and current favors.
// 1646894..16468A0 instead evaluates the completed trade with zero favors.
// Only preview a score. Never use it as an order validator or a reply.
bool NativeAcceptance(Address b,Address action,Id favors,std::int32_t& score)noexcept {
    if(Pointer(b+0xCA0A20)!=0x6C894808245C8948ULL||Pointer(b+0xCA0A41)!=0x0F0001DA27883D80ULL||
       Pointer(b+0xCA0B7A)!=0x0F0001DA26503D80ULL||
       !diplomatic_terms::Is(b+0x2A431D0,std::uint8_t{})||!diplomatic_terms::Is(b+0x2A431D1,std::uint8_t{}))return false;
    __try {
        using Score=std::int32_t(*)(Address,Id,void*);
        score=reinterpret_cast<Score>(b+0xCA0A20)(action,favors,nullptr);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool TradeWillingness(const Pair& p,std::int64_t& value)noexcept {
    // 1646A54..1646ADF: second country (+138), output, first (+20), null tooltip.
    if(Pointer(p.base+0x1646A54)!=0x41000003709F8B4DULL||Pointer(p.base+0x1646ADF)!=0x088B48FF1C8B0CE8ULL||
       Pointer(p.base+0x80F5F0)!=0x57565518245C8948ULL)return false;
    __try {
        using Willing=std::int64_t*(*)(Address,std::int64_t*,Address,void*);
        return reinterpret_cast<Willing>(p.base+0x80F5F0)(p.other,&value,p.actor,nullptr)==&value;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void Acceptance(const Pair& p,const Proposal& proposal,Address type,json& row,bool trade=false) {
    namespace terms=diplomatic_terms;
    const auto b=p.base,a=proposal.action;
    Id flags{},players{},favors{};
    if(!proposal.Matches(p,type)||!Read(type+0x660,flags)||!Read(p.other+0x361C,players))return;
    row["acceptance"]=nullptr;
    if(players) {
        row["acceptance_reason"]="recipient_player_decision";
        return;
    }
    if(trade) {
        if(Pointer(b+0x16468A0)!=0x49F08BFF65A17BE8ULL||Pointer(b+0xCA0CD7)!=0x01F4E90000BDA4E8ULL||
           Pointer(a)!=b+terms::TradeTable||terms::Giving(a+0x50,p.country,p.target)!=a+0x68)return;
        std::int64_t willingness{};
        if(TradeWillingness(p,willingness)&&proposal.Matches(p,type)) {
            row["trade_willingness_raw"]=std::to_string(willingness);
            row["trade_willingness_percent"]=static_cast<double>(willingness)*100.0/terms::Scale;
        }
    }else {
        if(Pointer(b+0x12A7D54)!=0xC084000000E890FFULL||Pointer(b+0x12A7DA3)!=0x74000000361CB883ULL||
           Pointer(b+0x12A7DC1)!=0x0000000120B88348ULL||Pointer(b+0x12A7DDA)!=0x01F883FF9F8C41E8ULL||
           Pointer(b+0xA4FFC0)!=0x0660808B40418B48ULL||Pointer(Pointer(a)+0xE8)!=b+0xA4FFC0)return;
        if(!Read(a+0x4C,favors)||favors>0x7fffffffu)return;
        if((!(flags&0x200)&&!favors)||!terms::Is(type+0x120,Address{})) {
            row["acceptance_reason"]="score_not_shown_for_action";
            return;
        }
        if(favors&&!diplomatic_favors::Exact(b,a,p.country,p.target,favors))return;
    }
    std::int32_t score{};
    if(!NativeAcceptance(b,a,favors,score)||!proposal.Matches(p,type)||
       !terms::Is(p.other+0x361C,players)||!terms::Is(type+0x660,flags))return;
    row.update({{"acceptance",score},{"acceptance_reason","native_ui_score"},
        {"acceptance_scope","recipient_ai_estimate_only"},{"acceptance_favors",favors},
        {"acceptance_is_decision",false}});
    if(!trade)row["native_acceptance_threshold_met"]=score>=1;
}

// The diplomacy stack selector (12B2F5C..12B3005) writes only the
// freshly prepared action. With a stack definition +4C is a positive
// action count, otherwise this field would spend the issuer's favors.
bool StackCount(const Pair& p,const Proposal& proposal,Address type,Id count,Id& maximum)noexcept{
    if(!proposal.Matches(p,type)||!opinion::Fields(p.base,proposal.action,true,1)||
       !opinion::Limits(type,maximum)||!count||count>maximum)return false;
    __try{
        *reinterpret_cast<Id*>(proposal.action+0x4C)=count;
        return opinion::Fields(p.base,proposal.action,true,count);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool StackCheck(Address b,Address definition,Address scope,Id count,void* explanation,bool& permitted)noexcept{
    if(!scope||!definition)return false;
    __try{
        permitted=reinterpret_cast<bool(*)(Address,Address,Id,void*)>(b+0x4EE6C0)(definition,scope,count,explanation);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool StackPossible(const Pair& p,Address type,Id count,json* row,bool& allowed){
    // 12B1C84, 12B1E6E: ROOT=issuer, FROM=recipient. 12AB20C
    // passes the proposed count to the stack's own scripted possible
    // block. The ordinary command check covers the base action only.
    native_scope::Pair scope;
    const auto definition=Pointer(type+0x120);
    if(!scope.Open(p.base,{native_scope::Country,p.country},{native_scope::Country,p.target})||
       !StackCheck(p.base,definition,scope.Root(),count,nullptr,allowed)||!scope.Stable())return false;
    if(row){
        (*row)["stack_possible"]=allowed;
        if(!allowed&&engine::semantic_detail::Profile(p.base)){
            choice_message::Buffer text(p.base);
            bool withMessage{};
            if(StackCheck(p.base,definition,scope.Root(),count,&text.data,withMessage)&&!withMessage){
                auto why=text.text();
                if(!why.empty())(*row)["stack_explanation"]=std::move(why);
            }
        }
    }
    return scope.Stable()&&Pointer(type+0x120)==definition&&p.Safe();
}
// A preview and a submission always use separate, freshly constructed actions.
// In particular the target's full reference and communications are rechecked
// after native validation. No user-provided type pointers or numeric tokens.
Result Probe(const Native& api,const Pair& p,const Kind& kind,json* row,Address* detach=nullptr,Id stacks=1,Id favors=0) {
    bool supported=false;
    for (const auto& entry:Supported)
        if (entry.token==kind.token && entry.key==kind.key) supported=true;
    if (!p.Safe() || (!supported && !row)||(p.observationOnly&&!diplomatic_preftl::Find(kind.key))) return Result::Rejected;
    const auto type=Find(p.base,kind);
    Proposal proposal{api};
    if (!type || !proposal.Prepare(p,type) || !proposal.Matches(p,type)) return Result::Unavailable;
    const bool stacked=kind.token==opinion::PeaceToken;
    if(favors){
        if(stacked||stacks!=1||!supported)return Result::Rejected;
        Id held{};
        if(!diplomatic_favors::Select(p.base,proposal.action,p.country,p.target,favors,held)){
            if(row)row->update({{"native_valid",false},{"favors",favors},{"available_favors",held},
                {"reason",held?"requested_favors_exceed_balance":"favor_picker_unavailable_or_empty"}});
            return Result::Rejected;
        }
    }
    if(stacked){
        Id maximum{};
        const bool set=StackCount(p,proposal,type,stacks,maximum);
        if(row)row->update({{"stacks",stacks},{"minimum_stacks",1},{"maximum_stacks",maximum?json(maximum):json(nullptr)},
            {"stack_possible",nullptr},{"cost_scope","native_selected_stacks"}});
        if(!set){
            if(row&&maximum&&stacks>maximum)row->update({{"native_valid",false},{"reason","stack_count_out_of_range"}});
            return maximum&&stacks>maximum?Result::Rejected:Result::Unavailable;
        }
    }else if(stacks!=1)return Result::Rejected;
    if(const auto d=dm::Find(kind.key)) {
        if(!dm::Fields(p.base,proposal.action,*d))return Result::Unavailable;
        if(row) {
            (*row)["target_country_id"]=p.target;
            if(dm::Ballot(kind.key))(*row)["federation_vote_possible"]=true;
        }
        if(kind.key==dm::Leave&&dm::LeaveTarget(p.base,p.actor)!=p.target) {
            if(row)row->update({{"empire_applicable",false},{"native_valid",false},
                {"target_reason","requires_first_other_federation_member"}});
            return Result::Rejected;
        }
    }
    // 4EEA45 installs the script reader at definition+78. 4EF113..4EF170
    // (auto_accepted) and 4EF211..4EF26E (require_envoy) set flags at
    // +5E8 relative to it. Neither bit estimates AI acceptance scores.
    Id flags{};
    if (!Read(type+0x660,flags)) return Result::Unavailable;
    const bool automatic=(flags&0x100)!=0,requiresEnvoy=(flags&0x200000)!=0;
    if (row) {
        (*row)["auto_accepted"]=automatic;
        (*row)["acceptance_mode"]=automatic ? "automatic" : "recipient_decision";
        if (automatic) (*row)["acceptance_reason"]="no_recipient_vote";
        if(dm::Ballot(kind.key)) {
            (*row)["acceptance_mode"]=automatic?"federation_rules_then_automatic":"federation_rules_then_recipient";
            if(automatic)(*row)["acceptance_reason"]="federation_rules_may_require_ballot";
        }
    }
    if (requiresEnvoy==supported || (requiresEnvoy && !automatic)) return Result::Unavailable;
    // 12B0D40..12B0DB7 converts the current definition's assignment token,
    // so changing a task in a mod cannot silently assign a different mission.
    Id mission{};
    if (requiresEnvoy && (!Read(type+0x118,mission) ||
        mission!=0x33DBu+(kind.token-EnvoyOnly[0].token))) return Result::Unavailable;
    bool potential{},valid{};
    if (!proposal.Check(potential,valid) || !proposal.Matches(p,type)) return Result::Unavailable;
    if(favors&&!diplomatic_favors::Exact(p.base,proposal.action,p.country,p.target,favors))return Result::Unavailable;
    if(stacked&&potential){
        bool allowed{};
        if(!StackPossible(p,type,stacks,row,allowed)||!proposal.Matches(p,type)||
           !opinion::Fields(p.base,proposal.action,true,stacks))return Result::Unavailable;
        valid=valid&&allowed;
    }
    if (row) {
        (*row)["empire_applicable"]=potential;
        if (potential) (*row)["native_valid"]=valid;
        if (potential&&!valid&&Pointer(Pointer(proposal.action)+0x58)==p.base+0xA52000&&
            engine::semantic_detail::Profile(p.base)){
            choice_message::Buffer text(p.base);
            if(proposal.Explain(&text.data)&&proposal.Matches(p,type)){
                auto why=text.text();
                if(!why.empty())(*row)["native_explanation"]=std::move(why);
            }
        }
    }
    if (!potential || (!row && !valid)) return Result::Rejected;
    if (!proposal.Matches(p,type) || Find(p.base,kind)!=type) return Result::Unavailable;
    if (row) {
        auto cost=Price(p.base,proposal);
        if(!stacked&&supported){
            diplomatic_favors::Balance balance;
            const bool picker=diplomatic_favors::Available(p.base,proposal.action,p.country,p.target,balance);
            (*row)["favor_picker_available"]=picker;
            if(picker){
                (*row)["available_favors"]=balance.count;
                if(favors)(*row)["favors"]=favors;
                (*row)["favors_spent_on_acceptance"]=true;
            }
        }
        if(kind.token==diplomatic_ideology::Token){
            const auto ideology=diplomatic_ideology::Current(p.base,p.country,p.actor);
            row->update({{"ideology_id",ideology==engine::InvalidId?json(nullptr):json(ideology)},
                {"proposal_result_scope","ideology_invitation_only"},{"final_ideology_change_confirmed",nullptr}});
        }
        if(const auto rule=diplomatic_preftl::Find(kind.token)){
            diplomatic_preftl::Pair status;
            row->update({{"pre_ftl_actor_id",p.country},{"pre_ftl_country_id",p.target},
                {"pre_ftl_effect",rule->effect},{"pre_ftl_requested_active",rule->enable},
                {"pre_ftl_active",status.Open(p.base,p.country,p.target)?json(status.Active(*rule)):json(nullptr)}});
        }
        if(diplomatic_requests::Reverse(kind.key)){
            row->update({{"reverse_invitation_required",true},
                {"followup_action_key",diplomatic_requests::Reply(kind.key)},
                {"proposal_result_scope","request_then_reverse_invitation_and_membership"}});
        }
        if(valid&&supported&&(!automatic||favors))Acceptance(p,proposal,type,*row);
        if(!proposal.Matches(p,type))return Result::Unavailable;
        (*row)["cost_complete"]=cost.is_object();
        (*row)["cost"]=std::move(cost);
        (*row)["currently_available"]=supported && valid;
        return valid && supported ? Result::Unavailable : Result::Rejected; // previews never submit
    }
    if (!ControlledProposal(p.base,reinterpret_cast<Address>(proposal.command),p.country) ||
        (stacked&&!opinion::Fields(p.base,proposal.action,true,stacks))||
        (favors&&!diplomatic_favors::Exact(p.base,proposal.action,p.country,p.target,favors))||
        !proposal.Matches(p,type)) return Result::Rejected;
    if(p.paired){
        if(!detach || *detach)return Result::Rejected;
        *detach=reinterpret_cast<Address>(proposal.command);
        proposal.command=nullptr;
        return Result::Submitted;
    }
    return proposal.Run();
}

Result StackDraft(const Pair& p,const json& args,bool submit,json& data,Address* detach=nullptr){
    data={{"action",SowPeace.key},{"target_country_id",p.target},{"native_valid",nullptr},
        {"submission_supported",false},{"currently_available",false},{"quote_only",!submit},{"cost",nullptr}};
    if(!args.is_object()||args.size()!=3||!args.contains("action")||args.at("action")!=std::string(SowPeace.key)||
       !args.contains("target_country_id")||args.at("target_country_id")!=p.target||
       !args.contains("stacks")||!args.at("stacks").is_number_integer())return Result::Rejected;
    const auto stacks=args.at("stacks").get<std::uint64_t>();
    if(!stacks||stacks>0x7fffffffU)return Result::Rejected;
    if(!p.Safe()||!Available(p.base)||!opinion::Profile(p.base,true))return Result::Unavailable;
    data["submission_supported"]=true;
    Probe(Functions(p.base),p,SowPeace,&data,nullptr,Id(stacks));
    if(data["currently_available"]!=true){
        if(!data.contains("reason"))data["reason"]=data["native_valid"].is_null()?"stack_quote_unavailable":"native_rejected";
        return data["native_valid"].is_null()?Result::Unavailable:Result::Rejected;
    }
    if(!submit)return Result::Unavailable;
    return Probe(Functions(p.base),p,SowPeace,nullptr,detach,Id(stacks));
}

Result FavorDraft(const Pair& p,const json& args,bool submit,json& data,Address* detach=nullptr){
    data={{"target_country_id",p.target},{"native_valid",nullptr},{"submission_supported",false},
        {"currently_available",false},{"quote_only",!submit},{"cost",nullptr}};
    if(!args.is_object()||args.size()!=3||!args.contains("action")||!args.at("action").is_string()||
       !args.contains("target_country_id")||args.at("target_country_id")!=p.target||
       !args.contains("favors")||!args.at("favors").is_number_integer())return Result::Rejected;
    const auto count=args.at("favors").get<std::uint64_t>();
    const auto& key=args.at("action").get_ref<const std::string&>();
    data["action"]=key;
    data["favors"]=count;
    if(!count||count>0x7fffffffu||key==opinion::Peace)return Result::Rejected;
    if(!p.Safe()||!Available(p.base)||!diplomatic_favors::Profile(p.base))return Result::Unavailable;
    for(const auto& kind:Supported)if(key==kind.key){
        data["submission_supported"]=true;
        Probe(Functions(p.base),p,kind,&data,nullptr,1,Id(count));
        if(data["currently_available"]!=true){
            if(!data.contains("reason"))data["reason"]=data["native_valid"].is_null()?"favor_quote_unavailable":"native_rejected";
            return data["native_valid"].is_null()?Result::Unavailable:Result::Rejected;
        }
        if(!submit)return Result::Unavailable;
        return Probe(Functions(p.base),p,kind,nullptr,detach,1,Id(count));
    }
    data["reason"]="favor_picker_not_applicable";
    return Result::Rejected;
}

bool Branch(Address base,Address at,Address target,std::uint8_t opcode=0xE8) noexcept {
    std::int32_t offset{};
    std::uint8_t code{};
    return Read(base+at,code) && code==opcode && Read(base+at+1,offset) &&
        std::int64_t(at+5)+offset==std::int64_t(target);
}

// Assigned through CAssignLeaderCommand, never by executing the diplomatic
// preview. Keep the factory's cooldown byte, including on reassignment.
struct Assignment {
    Address vtable,header[3];
    Id leader;
    std::uint8_t location,padding[3];
    Id kind,target,extra;
    std::uint8_t cooldown,tail[3];
};
static_assert(sizeof(Assignment)==assign::kSize && offsetof(Assignment,leader)==assign::leader &&
    offsetof(Assignment,location)==assign::location && offsetof(Assignment,kind)==assign::location+4 &&
    offsetof(Assignment,target)==assign::location+8 && offsetof(Assignment,cooldown)==assign::reset_cooldown);
struct AssignApi {
    Assignment* (*make)();
    bool (*validate)(Assignment*,void*);
    void (*run)(Assignment*);
    Address (*destroy)(Assignment*,unsigned);
};
AssignApi AssignFunctions(Address base) noexcept {
    return {reinterpret_cast<decltype(AssignApi::make)>(base+assign::kFactoryRva),
        reinterpret_cast<decltype(AssignApi::validate)>(base+0x1ED5A60),
        reinterpret_cast<decltype(AssignApi::run)>(base+0x1ED59F0),
        reinterpret_cast<decltype(AssignApi::destroy)>(base+0x781640)};
}

struct Hired {
    Address array{},data{};
    Id count{};
    bool Open(const Pair& p) noexcept {
        array=p.actor+sdk::ent::CCountry::owned_leaders;
        return p.Safe() && Read(array+rt::CPdxArray_count,count) && count<=8192 &&
            Read(array+rt::CPdxArray_data,data) && (data || !count);
    }
    bool Stable() const noexcept {
        Id size{};
        return Read(array+rt::CPdxArray_count,size) && count==size && Pointer(array+rt::CPdxArray_data)==data;
    }
    bool Contains(Id id) const noexcept {
        bool seen=false;
        for (Id i=0;i<count;++i) {
            Id candidate{};
            if (!Read(data+i*sizeof(Id),candidate)) return false;
            if (id!=candidate) continue;
            if (seen) return false;
            seen=true;
        }
        return seen && Stable();
    }
};
Result Assign(const AssignApi& api,const Pair& p,Id id,Id task,bool* preview,Address* detach=nullptr) noexcept {
    if (preview) *preview=false;
    Hired hired;
    if (task>1 || id==engine::InvalidId || !hired.Open(p) || !hired.Contains(id)) return Result::Rejected;
    auto leader=OwnedEnvoy(p.base,p.country,id);
    if (!leader) return Result::Rejected;
    Assignment* action{};
    Result result=Result::Unavailable;
    __try {
        action=api.make();
        if (action && action->vtable==p.base+assign::kVtableRva && action->cooldown==1) {
            action->leader=id;
            action->location=4;
            action->kind=task;
            action->target=p.target;
            if (!api.validate(action,nullptr)) result=Result::Rejected;
            else if (action->vtable==p.base+assign::kVtableRva && action->cooldown==1 &&
                action->leader==id && action->location==4 && action->kind==task &&
                action->target==p.target && p.Safe() && hired.Contains(id) &&
                OwnedEnvoy(p.base,p.country,id)==leader) {
                if (preview) *preview=true;
                else if(p.paired){
                    if(detach&&!*detach){
                        *detach=reinterpret_cast<Address>(action);action=nullptr;
                        result=Result::Submitted;
                    }
                }
                else {
                    result=Result::OutcomeUnknown;
                    api.run(action);
                    result=Result::Submitted;
                }
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
    __try { if (action) api.destroy(action,1); }
    __except(EXCEPTION_EXECUTE_HANDLER) {}
    return result;
}
bool EnvoyReady(Address base) noexcept {
    return EnvoyProfile(base) && Branch(base,0xD02B19,sdk::kRvaEngineAlloc) &&
        Pointer(base+0x12B0D51)==0x458900000118838bULL && Branch(base,0x12B0D5E,0x3D4B40) &&
        Pointer(base+0x3D4B4C)==0x2f7f000033dcfa81ULL && Pointer(base+0x3D4B66)==0x0975000033dbfa81ULL &&
        Branch(base,0x1ED5A49,0xACAE10) && Branch(base,0x1ED5B52,0xACA700) &&
        Branch(base,0x1ED5B64,0xACABA0) && Branch(base,0xACAA2F,0xACC440);
}
void AddEnvoys(const Pair& p,Id task,json& row) {
    const bool supported=EnvoyReady(p.base);
    row["engine_supported"]=supported;
    row["requires_envoy_id"]=true;
    row["envoys"]=nullptr;
    Hired hired;
    if (!supported || !hired.Open(p)) { row["reason"]="envoy_readback_unavailable";return; }
    json candidates=json::array();
    bool any=false;
    for (Id i=0;i<hired.count;++i) {
        Id id{};
        if (!Read(hired.data+i*sizeof(Id),id)) return;
        auto leader=OwnedEnvoy(p.base,p.country,id);
        if (!leader) continue;
        const auto current=leader+sdk::ent::CLeader::location;
        std::uint8_t slot{};
        Id kind{},target{};
        if (!Read(current,slot) || !Read(current+4,kind) || !Read(current+8,target)) return;
        bool valid=false;
        if (row["native_valid"]==true)
            Assign(AssignFunctions(p.base),p,id,task,&valid);
        any|=valid;
        candidates.push_back({{"envoy_id",id},{"currently_available",valid},{"assigned",slot!=0},
            {"current_location_type",slot},{"current_task",slot==4 && kind<2 ? json(EnvoyOnly[kind].key):json(nullptr)},
            {"current_target_country_id",slot==4 && diplomacy::Known(p.base,p.country,target) ?
                json(target):json(nullptr)}});
    }
    if (!hired.Stable()) return;
    row["envoys"]=std::move(candidates);
    row["currently_available"]=any;
    if (!any && !row.contains("reason")) row["reason"]="no_eligible_envoy";
}
#include "diplomatic_trade.inc"
#include "diplomatic_cancellation.inc"
#include "diplomatic_federation.inc"
#include "diplomatic_type.inc"
#include "diplomatic_agreement.inc"
#include "diplomatic_preftl.inc"
// The listed contact-page entry is a navigation button, not the action
// to propose. Route to the real chooser using this same authorized pair.
void Navigation(const Pair& p,const Proposal& proposal,std::string_view key,json& row) {
    struct Link {std::string_view key;Address table;Id token;Address potential;const char* view;};
    static constexpr Link links[]{
        {"action_offer_peace_diplomacy_view",0x25AA978,0x3C24,0xAD7AF0,"peace"},
        {"action_make_claims_diplomacy_view",0x25AB3A0,0x3C25,0xA51480,"claims"},
        {"action_open_pre_ftl_homeworld",0x25A5150,0x42BD,0xA51480,"pre_ftl_homeworld"},
        {"action_build_spy_network",0x25AA480,0x3EAF,0xAF21E0,"spy_network"},
        {"action_manage_spy_network",0x25AA2D8,0x3EB0,0xAF2410,"spy_network"}
    };
    for(const auto& link:links)if(key==link.key) {
        const auto type=Pointer(proposal.action+0x40);
        if(!type||!dt::Is(type+0x88,link.token)||Pointer(proposal.action)!=p.base+link.table||
           Pointer(p.base+link.table+0x48)!=p.base+link.potential)return;
        row.erase("reason");
        row.update({{"navigation",link.view},{"engine_supported",true},{"submission_supported",false},
            {"availability_state","selection_required"},{"currently_available",nullptr}});
        if(link.token==0x42BD){
            Homeworld(p,row);
        }else if(link.token==0x3C24) {
            const auto active=wars::Read(p.base,p.actor,p.country);
            if(!active.value("wars_available",false))return;
            auto queries=json::array();
            for(const auto& war:active.at("wars")){
                const auto& query=war.at("peace_query");
                if(query.is_object()&&query.at("target_country_id")==p.target)queries.push_back(query);
            }
            row["peace_queries"]=std::move(queries);
        } else if(link.token!=0x3C25) {
            if(!leader_orders::SpyAssignments(p.base,p.country,p.target,row))
                row["assignment_sources_complete"]=false;
        }
        return;
    }
}
} // namespace

#include "diplomatic_votes.inc"

bool Available(Address base) noexcept {
    const auto vt=base+cmd::kVtableRva;
    return base && Pointer(vt)==base+Destroy && Pointer(vt+8*8)==base+Validate &&
        Pointer(vt+9*8)==base+Submit && Pointer(base+cmd::kFactoryRva)==0x000028b928ec8348ULL &&
        Pointer(base+Destroy)==0x83485708245c8948ULL && Pointer(base+Validate)==0x20498b4828ec8348ULL &&
        m56::effects::entry(base,Submit,0x74d2854820518b48ULL) && Pointer(base+Create)==0x74894808245c8948ULL &&
        Pointer(base+0xAFFC00)==0x5850ffd233c28b4cULL && Pointer(base+0xAFFB46)==0x8bcf8b4840438b48ULL &&
        Pointer(base+0xA5210A)==0x8b480000019890ffULL && Pointer(base+0xA52179)==0xc084000000b890ffULL &&
        Pointer(base+0x7CECF7)==0x03840fc0845850ffULL &&
        Pointer(base+0x4EEA45)==0xf0058d4878478948ULL && Pointer(base+0x4EEFE1)==0x0f000032b8f88141ULL &&
        Pointer(base+0x4EF16A)==0x9f0900000100e381ULL && Pointer(base+0x4EF268)==0x9f0900200000e381ULL &&
        Branch(base,cmd::kFactoryRva+9,sdk::kRvaEngineAlloc) && Branch(base,0xAFFB25,0x7CECC0,0xE9) &&
        Branch(base,0xBC59B4,0xAD1A40) && Branch(base,0x12AFDC0,Create);
}

bool VariantProfile(Address base,std::string_view action) noexcept {
    if(!Available(base))return false;
    if(action=="action_open_pre_ftl_homeworld")return false;
    if(const auto subject=diplomatic_subject::Find(action))return diplomatic_subject::Profile(base,*subject);
    if(const auto request=diplomatic_requests::Find(action))return diplomatic_requests::Profile(base,*request);
    if(const auto native=diplomatic_preftl::Find(action))return diplomatic_preftl::Profile(base,*native);
    if(opinion::Handles(action))return opinion::Profile(base,action==opinion::Peace);
    if(action==diplomatic_ideology::Key)return diplomatic_ideology::Profile(base);
    if(action==dt::CancelKey)return dt::CancelProfile(base);
    if(const auto d=dm::Find(action))return dm::Profile(base,*d)&&(!dm::Ballot(action)||VoteProfile(base));
    if(action==Trade.key)return TradeProfile(base);
    if(action==Law.key)return df::LawFactoryProfile(base)&&VoteProfile(base);
    if(df::Table(action))return df::TypeProfile(base,action)&&(action!=df::TypeKey||VoteProfile(base));
    if(da::Table(action))return da::EditorProfile(base);
    for(const auto& task:EnvoyOnly)if(action==task.key)return EnvoyReady(base);
    return true;
}
json Options(Address base,Address state,Id country,Id target,std::string_view only) {
    Pair pair{base,state,country,target};
    pair.observationOnly=!diplomacy::Known(base,country,target);
    if(pair.observationOnly&&!only.empty()&&!diplomatic_preftl::Action(only))return {{"error","diplomatic_pair_unavailable"}};
    std::uint8_t mp{};
    pair.paired=Read(pair.idler+rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    if (!Available(base) || !pair.Safe()) return {{"error","diplomatic_pair_unavailable"}};
    auto actions=json::array();
    std::set<std::string,std::less<>> handled;
    auto append=[&](const Kind& kind,bool supported) {
        handled.emplace(kind.key);
        if(pair.observationOnly&&!diplomatic_preftl::Find(kind.key))return;
        if(!only.empty()&&kind.key!=only)return;
        if((kind.token==0x41CC||kind.token==0x41CD)&&!Find(base,kind))return;
        json row={{"action",kind.key},{"target_country_id",target},{"engine_supported",supported},{"submission_supported",true},{"empire_applicable",nullptr},
            {"currently_available",false},{"native_valid",nullptr},{"cost",nullptr},{"acceptance",nullptr},
            {"cost_scope","native_proposal_upfront_only"},{"acceptance_reason","native_acceptance_unverified"}};
        row["proposal_result_scope"]=supported ? "submission_delivery_and_recipient_response" : "envoy_assignment";
        row["effect_requires_separate_observation"]=true;
        Probe(Functions(base),pair,kind,&row);
        if (row["empire_applicable"].is_null()) row["reason"]="native_action_unavailable";
        else if (row["empire_applicable"]==false) row["reason"]="not_offered";
        else if (row["native_valid"]==false) row["reason"]="native_rejected";
        else if (row["cost"].is_null()) row["reason"]="proposal_quote_unavailable";
        if (!supported) AddEnvoys(pair,kind.token-EnvoyOnly[0].token,row);
        auto name=engine::Localize(base,std::string(kind.key));
        row["localized_name"]=name.empty()?json(nullptr):json(name);
        const bool unavailable=row["engine_supported"]==false || row["empire_applicable"]==false ||
            row["native_valid"]==false || (!supported && row["envoys"].is_array());
        if (row["currently_available"]==true) row["availability_state"]="available";
        else if (unavailable) row["availability_state"]="unavailable";
        else {
            row["currently_available"]=nullptr;
            row["availability_state"]="unknown";
        }
        actions.push_back(std::move(row));
    };
    for (const auto& kind:Supported) append(kind,true);
    for (const auto& kind:EnvoyOnly) append(kind,false);
    if(!pair.observationOnly&&(only.empty()||only==dt::CancelKey)) {
        handled.emplace(dt::CancelKey);
        if(auto row=CancellationMenu(pair);row.is_object())actions.push_back(std::move(row));
    }
    // The upstream diplomacy panel asks IsPotential for loaded definitions
    // using the concrete actor and recipient. The remaining definitions are
    // visible here even if a tracked proposal adapter isn't available.
    Definitions defs;
    bool catalogueComplete=defs.Open(base,glob::TGameDatabase_CDiplomaticActionTypeDatabase_pInstance);
    if(catalogueComplete&&(only.empty()||!handled.contains(only)))for(Id i=0;i<defs.count;++i){
        const auto type=defs.At(i);
        const auto key=engine::DefinitionKey(type);
        if(key.empty()){catalogueComplete=false;continue;}
        if(pair.observationOnly&&key!=diplomatic_preftl::Home)continue;
        if((!only.empty()&&key!=only)||!handled.emplace(key).second)continue;
        if(da::Table(key)) {
            json row;
            if(!AgreementMenu(pair,key,type,!only.empty(),row))catalogueComplete=false;
            if(row.is_object())actions.push_back(std::move(row));
            continue;
        }
        if(df::Table(key)) {
            json row;
            if(!FederationMenu(pair,key,row))catalogueComplete=false;
            if(row.is_object())actions.push_back(std::move(row));
            continue;
        }
        Id flags{};
        if(!Read(type+0x660,flags)){catalogueComplete=false;continue;}
        // BC599F rejects unlisted actions. Their own menus (war, federation)
        // are backed by dedicated factories rather than the contacts page.
        if(!(flags&1))continue;
        Proposal candidate{Functions(base)};
        bool shown{};
        if(!candidate.Prepare(pair,type)||!candidate.Matches(pair,type)||!candidate.Offered(shown)){
            catalogueComplete=false;continue;
        }
        if(!shown)continue;
        if(!candidate.Matches(pair,type)){catalogueComplete=false;break;}
        const auto name=engine::Localize(base,key);
        // A modal action may require additional player selections before
        // IsPossible/IsValid or a price has any meaning. Never validate its
        // factory's uninitialized payload merely to enumerate a button.
        json row={{"action",key},{"localized_name",name.empty()?json(nullptr):json(name)},
            {"empire_applicable",true},{"native_visible",true},{"native_valid",nullptr},{"target_country_id",target},
            {"engine_supported",false},{"submission_supported",false},{"currently_available",false},
            {"availability_state","unavailable"},{"reason","no_tracked_submission_adapter"},
            {"cost",nullptr},{"cost_complete",false},{"acceptance",nullptr}};
        if(key==Trade.key)TradeOptions(pair,row);
        Navigation(pair,candidate,key,row);
        if(key==war_actions::ProxyAction&&war_actions::ProxyProfile(base)) {
            row.update({{"engine_supported",true},{"submission_supported",true},{"requires_attackers",true},
                {"currently_available",nullptr},{"availability_state","requires_attackers"},
                {"max_attackers",war_actions::MaxProxyAttackers},
                {"attacker_query",{{"proxy_war",true},{"target_country_id",target}}}});
            row.erase("reason");
        }
        actions.push_back(std::move(row));
    }
    if (!pair.Safe()) return {{"error","diplomatic_pair_changed"}};
    return {{"country_id",country},{"target_country_id",target},{"native_catalog_complete",catalogueComplete},
        {"pre_ftl_observation_only",pair.observationOnly},
        {"actions",std::move(actions)}};
}

Result Execute(Address base,Address state,Id country,Id target,std::string_view action,Id envoy_id) noexcept {
    try {
        if (!Available(base)) return Result::Unavailable;
        Pair p{base,state,country,target};
        p.observationOnly=diplomatic_preftl::Find(action)&&!diplomacy::Known(base,country,target);
        if (envoy_id!=engine::InvalidId) {
            if (!EnvoyReady(base)) return Result::Unavailable;
            for (Id task=0;task<std::size(EnvoyOnly);++task) if (EnvoyOnly[task].key==action) {
                json menu;
                Probe(Functions(base),p,EnvoyOnly[task],&menu);
                if (menu["native_valid"]!=true || !menu["cost"].is_object()) return Result::Rejected;
                return Assign(AssignFunctions(base),p,envoy_id,task,nullptr);
            }
            return Result::Rejected;
        }
        for (const auto& kind:Supported) if (kind.key==action)
            return Probe(Functions(base),p,kind,nullptr);
        return Result::Rejected;
    } catch (...) { return Result::Unavailable; }
}

json TradePage(Address b,Address state,Id c,Id target,std::string_view side,std::string_view clause,
               Id offset,Id limit,bool onlyAvailable) {
    Pair p{b,state,c,target};std::uint8_t mp{};
    p.paired=Read(p.idler+rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    return TradeRows(p,side,clause,offset,limit,onlyAvailable);
}
json TypePage(Address b,Address state,Id c,Id target,std::string_view key,Id offset,Id limit,bool onlyAvailable) {
    Pair p{b,state,c,target};std::uint8_t mp{};
    p.paired=Read(p.idler+rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    FederationEditor editor;
    json page={{"available",false},{"action",key},{"country_id",c},{"target_country_id",target},
        {"offset",offset},{"limit",limit},{"actions",json::array()},{"readback_complete",false}};
    if(!limit||limit>32||!editor.Open(p,key)) {
        page["reason"]="federation_profile_or_member_pair_unavailable";
        if(editor.member.object&&editor.member.Stable()) {
            const auto other=editor.member.TypeTarget();
            if(other!=engine::InvalidId)page["type_vote_target_country_id"]=other;
        }
        return page;
    }
    const Id count=editor.invite?1:editor.db.count;
    const auto end=offset<count?offset+(std::min)(limit,count-offset):offset;
    bool complete=true;
    auto& rows=page["actions"];
    for(Id i=offset;i<end;++i) {
        json row;
        if(editor.invite) {
            editor.Probe(p,json::object(),false,row);
            if(row.at("native_valid").is_null())complete=false;
            if(onlyAvailable&&row.at("currently_available")!=true)continue;
        } else {
            row=editor.Base(p,false);
            if(!editor.Select(p,editor.db.At(i),row)){complete=false;continue;}
            if(row.at("type_visible")!=true||(onlyAvailable&&row.at("type_selectable")!=true))continue;
            row["federation"]={{"type_key",row.at("type_key")}};
            row["definition_index"]=i;
            row["requires_federation_draft"]=true;
            if(row.at("type_selectable")==true) {
                row["currently_available"]=nullptr;
                row["reason"]="literal_name_required_for_quote";
            } else row["native_valid"]=false;
            auto name=engine::Localize(b,row.at("type_key").get_ref<const std::string&>());
            if(!name.empty())row["localized_name"]=std::move(name);
        }
        rows.push_back(std::move(row));
    }
    if(!editor.Stable(p))return {{"available",false},{"reason","federation_or_membership_changed"}};
    page.update({{"available",true},{"readback_complete",complete},{"returned_count",rows.size()},
        {"cursor_basis",editor.invite?"existing_federation":"loaded_federation_type_definition"},
        {"total_count",count},{"has_more",end<count},{"next_offset",end<count?json(end):json(nullptr)}});
    return page;
}
json LawPage(Address b,Address state,Id c,Id offset,Id limit) {
    auto denied=[](const char* reason){return json{{"available",false},{"reason",reason},{"readback_complete",false}};};
    df::Membership member;
    if(!member.Open(b,diplomacy::relations::Country(b,c),c))return denied("federation_membership_unverified");
    Pair p{b,state,c,member.leader};p.federationVote=true;
    std::uint8_t mp{};
    p.paired=Read(p.idler+rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    LawEditor editor;
    if(!editor.Open(p)||editor.member.object!=member.object)return denied("federation_law_menu_unavailable");
    json active=json::array(),rows=json::array();
    bool complete=true;
    for(const auto& [category,law]:editor.laws.current) {
        json row=json::object();
        if(!editor.laws.Option(law,row)){complete=false;continue;}
        active.push_back(std::move(row));
    }
    const auto n=editor.laws.definitions.count;
    const auto end=offset<n?(std::min)(n,offset+limit):offset;
    for(Id i=offset;i<end;++i) {
        const auto law=editor.laws.definitions.At(i);
        json row;
        editor.ProbeLaw(p,law,false,row);
        if(!row.contains("law_key")){complete=false;continue;}
        if(row.at("native_valid").is_null())complete=false;
        row["definition_index"]=i;
        auto name=engine::Localize(b,row.at("law_key").get_ref<const std::string&>());
        if(!name.empty())row["localized_name"]=std::move(name);
        rows.push_back(std::move(row));
    }
    if(!member.Stable()||!p.Safe()||!editor.laws.definitions.Stable())return denied("federation_or_membership_changed");
    const auto recipient=member.TypeTarget();
    return {{"section","federation_laws"},{"available",true},{"federation_id",member.id},
        {"type_vote_target_country_id",recipient==engine::InvalidId?json(nullptr):json(recipient)},
        {"leader_country_id",member.leader},{"member_country_id",c},{"vote_permitted_by_agreement",editor.permitted},
        {"active_laws",std::move(active)},{"rows",std::move(rows)},{"offset",offset},{"total_count",n},
        {"cursor_basis","loaded_federation_law_definition"},{"next_offset",end<n?json(end):json(nullptr)},
        {"readback_complete",complete}};
}
Result Draft(Address base,Address state,Id country,Id target,const json& params,bool submit,json& data) {
    Pair p{base,state,country,target};
    std::uint8_t mp{};
    if(!submit)p.paired=Read(p.idler+rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    if(params.contains("stacks"))return StackDraft(p,params,submit,data);
    if(params.contains("favors"))return FavorDraft(p,params,submit,data);
    if(params.contains("deal_id"))return CancelDraft(p,params,submit,data);
    if(params.contains("agreement"))return AgreementDraft(p,params,submit,data);
    if(params.contains("federation"))return FederationDraft(p,params,submit,data);
    if(params.contains("law_key"))return LawDraft(p,params,submit,data);
    return TradeDraft(p,params,submit,data);
}
bool PrepareDraft(Address b,Id c,Id target,const json& params,Address& out,json* nativeArgs) {
    Pair p{b,Pointer(b+glob::g_CurrentGameState),c,target};p.paired=true;
    json detail;
    if(params.contains("stacks"))return !out&&StackDraft(p,params,true,detail,&out)==Result::Submitted&&out;
    if(params.contains("favors"))return !out&&FavorDraft(p,params,true,detail,&out)==Result::Submitted&&out;
    if(params.contains("deal_id"))return !out&&CancelDraft(p,params,true,detail,&out)==Result::Submitted&&out;
    if(params.contains("agreement"))return !out&&nativeArgs&&
        AgreementDraft(p,params,true,detail,&out,nativeArgs)==Result::Submitted&&out;
    if(params.contains("law_key"))return !out&&LawDraft(p,params,true,detail,&out)==Result::Submitted&&out;
    if(params.contains("federation"))return !out&&FederationDraft(p,params,true,detail,&out)==Result::Submitted&&out;
    return !out&&TradeDraft(p,params,true,detail,&out)==Result::Submitted&&out;
}
bool DecodeDraft(Address b,Address object,Id c,Id target,json& args) {
    if(Pointer(object)==b+opinion::PeaceTable){
        Id stacks{};
        if(!dt::Is(object+act::actor,c)||!dt::Is(object+act::recipient,target)||
           Pointer(object+0x40)!=Find(b,SowPeace)||!Read(object+0x4C,stacks)||
           !opinion::Fields(b,object,true,stacks))return false;
        args={{"action",SowPeace.key},{"target_country_id",target}};
        if(stacks>1)args["stacks"]=stacks;
        return true;
    }
    Id amount{},token{};
    if(!object||!Read(object+0x4C,amount)||!Read(Pointer(object+0x40)+0x88,token))return false;
    if(amount){
        for(const auto& k:Supported)if(k.token==token&&token!=opinion::PeaceToken){
            if(Pointer(object+0x40)!=Find(b,k)||!diplomatic_favors::Exact(b,object,c,target,amount))return false;
            args={{"action",k.key},{"target_country_id",target},{"favors",amount}};
            return true;
        }
        return false;
    }
    if(Pointer(object)==b+dt::CancelTable) {
        Id ref{};
        if(!Read(object+0x50,ref)||!dt::Cancellation(b,object,c,target,ref)||
           Pointer(object+0x40)!=Find(b,CancelTrade)||!dt::Deal(b,c,target,ref))return false;
        args={{"action",dt::CancelKey},{"target_country_id",target},{"deal_id",ref}};
        return true;
    }
    for(const auto& k:FederationKinds)if(Pointer(object)==b+df::Table(k.key))
        return DecodeFederation(b,object,c,target,k,args);
    for(const auto& k:ContractKinds)if(Pointer(object)==b+da::Table(k.key))
        return DecodeAgreement(b,object,c,target,k,args)&&args.dump().size()<=dt::MaxPairedDraftBytes;
    if(Pointer(object)==b+df::LawTable) {
        df::Membership member;
        const auto law=Pointer(object+0x50);
        dt::Registry defs;
        Id i{};
        if(!member.Open(b,diplomacy::relations::Country(b,c),c)||member.leader!=target||
           Pointer(object+0x40)!=Find(b,Law)||!defs.Open(b,glob::TGameDatabase_CFederationLawDatabase_pInstance)||
           !law||!Read(law+8,i)||defs.At(i)!=law)return false;
        auto key=defs.Name(i);
        if(key.empty())return false;
        args={{"action",Law.key},{"target_country_id",target},{"law_key",std::move(key)}};
        return true;
    }
    json trade;
    if(!TradeProfile(b)||Pointer(object+0x40)!=Find(b,Trade)||!dt::Offer(b,object,c,target,trade))return false;
    args={{"action",Trade.key},{"target_country_id",target},{"trade",std::move(trade)}};
    return args.dump().size()<=dt::MaxPairedDraftBytes;
}
bool PreparePaired(Address b,Id c,Id target,std::string_view key,Id envoy,Address& out) {
    Pair p{b,Pointer(b+glob::g_CurrentGameState),c,target};p.paired=true;
    p.observationOnly=diplomatic_preftl::Find(key)&&!diplomacy::Known(b,c,target);
    if(out||!Available(b)||!p.Safe())return false;
    if(envoy==engine::InvalidId){
        for(const auto& k:Supported)if(k.key==key)
            return Probe(Functions(b),p,k,nullptr,&out)==Result::Submitted&&out;
    }else if(EnvoyReady(b)){
        for(Id i=0;i<std::size(EnvoyOnly);++i)if(EnvoyOnly[i].key==key){
            json menu;
            Probe(Functions(b),p,EnvoyOnly[i],&menu);
            return menu["native_valid"]==true&&menu["cost"].is_object()&&
                Assign(AssignFunctions(b),p,envoy,i,nullptr,&out)==Result::Submitted&&out;
        }
    }
    return false;
}
} // namespace ai_player::diplomatic_action
