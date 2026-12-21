#include "core/p0_effects.hpp"
#include "domains/claims.hpp"
#include "domains/diplomacy_read.hpp"
#include "domains/space.hpp"

namespace ai_player::claims {
namespace {
using space::Address;
using space::Id;
using engine::Read;
using engine::Resolve;
using engine::Pointer;
using engine::InvalidId;
namespace add=sdk::cmd::add_system_claim_command;
namespace drop=sdk::cmd::remove_system_claim_command;
namespace rt=sdk::rt;
namespace glob=sdk::glob;
using nlohmann::json;
constexpr Address CheckAdd=0x798320, ExecuteAdd=0x798330, CheckDrop=0x798950, ExecuteDrop=0x798CA0;
constexpr Address Destroy=0x1CAF90, Price=0x802940, ReadClaims=sdk::fn::CGalacticObject_GetClaimsBy;
constexpr Address ClaimTable=0x2527B10;
struct Claim {
    Address vtable;
    Id country,date;
    std::int32_t count;
    Id padding;
};
struct Command {
    Address vtable;
    std::byte header[0x18];
    Id country,system;
    std::int32_t count;
    Id date;
};
static_assert(sizeof(Command)==add::kSize && sizeof(Command)==drop::kSize);
static_assert(offsetof(Command,country)==add::country && add::country==drop::country);
static_assert(offsetof(Command,system)==add::system && add::system==drop::system);
static_assert(offsetof(Command,count)==add::claims && add::claims==drop::claims);
static_assert(offsetof(Command,date)==add::date);
static_assert(sizeof(Claim)==0x18 && offsetof(Claim,count)==sdk::ent::CClaim::claims);
struct Native {
    Command* (*make)();
    bool (*validate)(const Command*,void*);
    void (*execute)(Command*);
    Address (*destroy)(Command*,unsigned);
    Claim* (*claims)(Address,Claim*,Address);
    std::int64_t* (*price)(Address,std::int64_t*,Address,std::int32_t,void*);
    std::uint8_t (*intel)(Address,Address);
};
Native Functions(Address base,bool remove) noexcept {
    return {reinterpret_cast<decltype(Native::make)>(base+(remove?drop::kFactoryRva:add::kFactoryRva)),
        reinterpret_cast<decltype(Native::validate)>(base+(remove?CheckDrop:CheckAdd)),
        reinterpret_cast<decltype(Native::execute)>(base+(remove?ExecuteDrop:ExecuteAdd)),
        reinterpret_cast<decltype(Native::destroy)>(base+Destroy),
        reinterpret_cast<decltype(Native::claims)>(base+ReadClaims),
        reinterpret_cast<decltype(Native::price)>(base+Price),
        reinterpret_cast<decltype(Native::intel)>(base+sdk::fn::CCountry_GetIntelLevel)};
}
bool Calls(Address base, Address at, Address target) noexcept {
    std::uint8_t op{};
    std::int32_t rel{};
    return Read(base+at,op) && op==0xe8 && Read(base+at+1,rel) &&
        static_cast<std::int64_t>(at+5)+rel==static_cast<std::int64_t>(target);
}
bool Profile(Address base, Address factory, Address table, Address check, Address execute) noexcept {
    return Pointer(base+table)==base+Destroy && Pointer(base+table+64)==base+check &&
        Pointer(base+table+72)==base+execute && Pointer(base+factory)==0x000030b928ec8348ULL &&
        Calls(base,factory+9,sdk::kRvaEngineAlloc);
}

struct Scope {
    Address base,state,idler,country,system;
    Id actor,target,owner,hours;
    bool paired{};
    bool safe() const noexcept {
        Address progress{};
        std::uint8_t multi{},busy{},resign{},resigned{};
        Id humans{};
        return base && state && idler && country && system &&
            Pointer(base+glob::g_CurrentGameState)==state && Pointer(base+glob::g_CurrentInGameIdler)==idler &&
            Read(base+glob::s_pLoadGameProgress,progress) && !progress &&
            Read(idler+rt::CGameIdler_is_multiplayer,multi) && multi==std::uint8_t(paired) &&
            Read(idler+rt::CInGameIdler_busy,busy) && !busy &&
            Read(idler+rt::CInGameIdler_resign_pending,resign) && !resign &&
            Read(idler+rt::CInGameIdler_resigned,resigned) && !resigned &&
            Resolve(base,sdk::db::CCountry,rt::CCountry_id,actor)==country &&
            Resolve(base,sdk::db::CGalacticObject,rt::CGalacticObject_id,target)==system &&
            Read(country+0x361c,humans) && !humans;
    }
    bool visible(const Native& api) const {
        Id current{},date{};
        if (!safe() || owner==actor || owner==InvalidId ||
            !Read(system+rt::CGalacticObject_owner,current) || current!=owner ||
            !Read(state+rt::CGameState_date_hours,date) || date!=hours ||
            !diplomacy::Known(base,actor,owner)) return false;
        // GalaxyManager's external owner visibility threshold is low intel.
        // Require actual intel even if another rule marked a system known.
        const auto level=api.intel(country,system);
        return level>=1 && level<=4;
    }
};
bool Count(const Native& api,const Scope& s,std::int32_t& out) {
    Claim claim{};
    if (api.claims(s.system,&claim,s.country)!=&claim || claim.vtable!=s.base+ClaimTable ||
        claim.count<0 || (claim.count && claim.country!=s.actor)) return false;
    out=claim.count;
    return true;
}
enum class Result { Unavailable, Rejected, Quote, Confirmed, Unknown };
struct Receipt {
    std::int32_t before{},after{};
    std::int64_t cost{};
    bool valid{},executed{};
};

// 798320 forces the economic gate on. 798767 computes the resource table,
// 798798 checks affordability. Only 798330 mutates and pays (798490).
// No manual influence debit, no separate refund, no retry.
Result Apply(const Native& api,const Scope& s,bool remove,bool submit,Receipt& out,Address* detach=nullptr) noexcept {
    const auto table=s.base+(remove?drop::kVtableRva:add::kVtableRva);
    Command* cmd{};
    auto result=Result::Unavailable;
    __try {
        if (!s.visible(api) || !Count(api,s,out.before) || out.before==INT32_MAX) return result;
        // 7985C2 and C832F9: RCX country, RDX out, R8 system, R9D count,
        // null breakdown. Removing one claim incurs no new influence debit.
        if (!remove && (api.price(s.country,&out.cost,s.system,1,nullptr)!=&out.cost ||
            out.cost<0 || out.cost>9007199254740991LL)) return result;
        cmd=api.make();
        if (cmd && cmd->vtable==table && cmd->country==InvalidId && cmd->system==InvalidId && !cmd->count) {
            cmd->country=s.actor;
            cmd->system=s.target;
            cmd->count=1;
            if (!remove) cmd->date=s.hours;
            out.valid=api.validate(cmd,nullptr);
            std::int32_t current{};
            if (cmd->vtable==table && cmd->country==s.actor && cmd->system==s.target &&
                cmd->count==1 && (remove || cmd->date==s.hours) && s.visible(api) &&
                Count(api,s,current) && current==out.before && s.safe()) {
                if (!out.valid) result=Result::Rejected;
                else if (s.paired&&detach&&!*detach&&(!remove||out.before>0)){
                    *detach=reinterpret_cast<Address>(cmd);cmd=nullptr;result=Result::Quote;
                }else if (!submit) result=Result::Quote;
                else if (s.paired) result=Result::Rejected;
                else if (!remove || out.before>0) {
                    result=Result::Unknown;
                    api.execute(cmd);
                    out.executed=true;
                    if (s.visible(api) && Count(api,s,out.after) && out.after==out.before+(remove?-1:1))
                        result=Result::Confirmed;
                }
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        result=out.executed || result==Result::Unknown ? Result::Unknown : Result::Unavailable;
    }
    __try {
        if (cmd && cmd->vtable==table) api.destroy(cmd,1);
        else if(!(detach&&*detach))result=out.executed || result==Result::Unknown ? Result::Unknown : Result::Unavailable;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        result=out.executed || result==Result::Unknown ? Result::Unknown : Result::Unavailable;
    }
    return result;
}

std::string Request(const Native& api,Address base,Address state,Id country,Id system,bool remove,bool submit,json& receipt) {
    Scope s{base,state,Pointer(base+glob::g_CurrentInGameIdler),
        Resolve(base,sdk::db::CCountry,rt::CCountry_id,country),
        Resolve(base,sdk::db::CGalacticObject,rt::CGalacticObject_id,system),country,system,InvalidId,0};
    std::uint8_t mp{};
    s.paired=!submit&&Read(s.idler+rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    if (!s.country || !s.system) return "invalid_target";
    if (!s.safe() || !Read(state+rt::CGameState_date_hours,s.hours) || s.hours<0x029c55c0u ||
        s.hours==InvalidId) return "unavailable_action";
    const auto view=space::ReadSurveyState(base,country,system);
    if (!view.readable || !view.known || view.country!=s.country || view.system!=s.system ||
        view.country_id!=country || view.system_id!=system ||
        !Read(s.system+rt::CGalacticObject_owner,s.owner) || !diplomacy::Known(base,country,s.owner))
        return "invalid_target";
    Receipt out;
    const auto result=Apply(api,s,remove,submit,out);
    if (result==Result::Unavailable) return "unavailable_action";
    receipt["system_id"]=system;
    receipt["owner_country_id"]=s.owner;
    receipt["remove"]=remove;
    receipt["count"]=1;
    receipt["native_valid"]=out.valid;
    receipt["influence_cost"]=static_cast<double>(out.cost)/100000.0;
    receipt["readback_confirmed"]=result==Result::Confirmed;
    receipt["claims_before"]=out.before;
    receipt["claims_after"]=result==Result::Confirmed ? json(out.after) : json(nullptr);
    receipt["submitted"]=result==Result::Unknown ? json(nullptr) : json(result==Result::Confirmed);
    if (result==Result::Unknown) {
        receipt["do_not_retry"]=true;
        return "outcome_unknown";
    }
    if (result==Result::Rejected) {
        receipt["reason"]="native_validation_rejected";
        if (submit) return "unavailable_action";
    }
    return "ok";
}
} // namespace

bool OwnCount(Address base,Id country,Id system,std::int32_t& count) noexcept {
    if(!base||country==InvalidId||system==InvalidId||
       Pointer(base+ReadClaims)!=0x74894808245c8948ULL||!Calls(base,0x798A0F,ReadClaims))return false;
    const auto actor=Resolve(base,sdk::db::CCountry,rt::CCountry_id,country);
    const auto target=Resolve(base,sdk::db::CGalacticObject,rt::CGalacticObject_id,system);
    if(!actor||!target)return false;
    const auto api=Functions(base,false);
    Scope s{base,0,0,actor,target,country,system,InvalidId,0};
    __try {
        Id owner{};
        if(!Read(target+rt::CGalacticObject_owner,owner))return false;
        if(owner!=country){
            const auto intel=api.intel(actor,target);
            if(intel<1||intel>4)return false;
        }
        return Count(api,s,count);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}

bool Available(std::uintptr_t base) noexcept {
    return Available(base,false)||Available(base,true);
}
bool Available(std::uintptr_t base,bool remove) noexcept {
    if(!base)return false;
    const bool command=remove?
        Profile(base,drop::kFactoryRva,drop::kVtableRva,CheckDrop,ExecuteDrop) &&
        Pointer(base+CheckDrop)==0x74894808245c8948ULL && m56::effects::entry(base,ExecuteDrop,0x83485708245c8948ULL) &&
        Calls(base,0x798A0F,ReadClaims) && Calls(base,0x798D31,0x966640):
        Profile(base,add::kFactoryRva,add::kVtableRva,CheckAdd,ExecuteAdd) &&
        Pointer(base+CheckAdd)==0x02d6e901b2c28b4cULL && m56::effects::entry(base,ExecuteAdd,0x000080ec81485540ULL) &&
        Calls(base,0x7983D3,0x965FC0) && Calls(base,0x798490,0x8E1B00);
    return command &&
        Pointer(base+Destroy)==0x8d4820ec83485340ULL && Pointer(base+ReadClaims)==0x74894808245c8948ULL &&
        Pointer(base+Price)==0x44894c20245c8948ULL && Pointer(base+sdk::fn::CCountry_GetIntelLevel)==0x28ec834856415340ULL &&
        Pointer(base+0x798798)==0xc084000000b890ffULL && Pointer(base+0x7985B2)==0x2024748948cf8b44ULL &&
        Pointer(base+0x966E0A)==0x4801bc0cff058d48ULL &&
        Calls(base,0x7986C0,0x966E90) && Calls(base,0x798767,0x7984F0) &&
        Calls(base,0x7985C2,Price) && Calls(base,0xC832F9,Price);
}
std::string Run(std::uintptr_t base,std::uintptr_t state,std::uint32_t country,
                std::uint32_t system,bool remove,bool submit,nlohmann::json& receipt) {
    if (!Available(base,remove)) return "unavailable_action";
    return Request(Functions(base,remove),base,state,country,system,remove,submit,receipt);
}

bool PreparePaired(Address b,Id c,Id system,bool remove,Address& out){
    Scope s{b,Pointer(b+glob::g_CurrentGameState),Pointer(b+glob::g_CurrentInGameIdler),
        Resolve(b,sdk::db::CCountry,rt::CCountry_id,c),Resolve(b,sdk::db::CGalacticObject,rt::CGalacticObject_id,system),
        c,system,InvalidId,0,true};
    if(out||!Available(b,remove)||!s.safe()||!Read(s.state+rt::CGameState_date_hours,s.hours)||
        s.hours<0x029c55c0u||s.hours==InvalidId||!Read(s.system+rt::CGalacticObject_owner,s.owner))return false;
    const auto view=space::ReadSurveyState(b,c,system);
    Receipt r;
    return view.readable&&view.known&&view.country==s.country&&view.system==s.system&&view.country_id==c&&view.system_id==system&&
        Apply(Functions(b,remove),s,remove,false,r,&out)==Result::Quote&&out;
}
} // namespace ai_player::claims
