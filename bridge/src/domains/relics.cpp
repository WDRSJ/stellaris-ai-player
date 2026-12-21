#include "domains/relics.hpp"

#include "core/authority.hpp"
#include "core/p0_effects.hpp"
#include "domains/tradition_quote.hpp"

#include <algorithm>
#include <optional>
#include <string>
#include <vector>

namespace ai_player::relics {
namespace {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using J=nlohmann::json;
using engine::Pointer;
namespace country=sdk::ent::CCountry;
namespace cmd=sdk::cmd::activate_relic_command;

// Yidhar/stellaris-mcp DiscoveriesManager (MIT) identifies the owned
// definition array and the activation command. The pinned 4.6.2 command
// resolves the supplied country and checks that exact country's ownership,
// scripted prerequisites and resources. Keep that scope in all readbacks.
constexpr Ptr Destroy=0x690db0, Validate=0x799020, Execute=0x799170;
constexpr Ptr ExecuteActiveEffect=0x7ee610, CalcPrice=0x523f60;
constexpr auto OwnedRelics=sdk::rt::CCountry_relics;
constexpr auto PriceContextModifier=0x3670;
static_assert(sdk::kExeTimestamp==0x6b12a621&&cmd::kSize==0x58&&
    cmd::country==0x50&&cmd::relic==0x30&&cmd::human==0x54&&OwnedRelics==0x34f8);

bool CommandProfile(Ptr image) noexcept {
    const auto vtable=image+cmd::kVtableRva;
    return image&&Pointer(vtable)==image+Destroy&&Pointer(vtable+8*sizeof(Ptr))==image+Validate&&
        Pointer(vtable+9*sizeof(Ptr))==image+Execute&&Pointer(image+cmd::kFactoryRva)==0x000058b928ec8348ULL&&
        Pointer(image+Validate)==0x5641551024548948ULL&&m56::effects::entry(image,Execute,0x38ec834857415340ULL)&&
        Pointer(image+sdk::fn::CString_Assign)==0x6c894810245c8948ULL;
}

bool ValidKey(const J& value) {
    if(!value.is_string())return false;
    const auto& s=value.get_ref<const std::string&>();
    return !s.empty()&&s.size()<=256&&s.find('\0')==s.npos;
}

Ptr Country(Ptr image,Id id) noexcept {
    const auto actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,id);
    return authority::Actor(image,id,actor)?actor:0;
}

struct Owned {
    Ptr country{}, items{};
    Id count{};
    bool Open(Ptr actor) noexcept {
        country=actor;
        items=Pointer(actor+OwnedRelics+8);
        return actor&&engine::Read(actor+OwnedRelics+0x14,count)&&count<=4096&&(!count||items);
    }
    bool Stable() const noexcept {
        Id current{};
        return Pointer(country+OwnedRelics+8)==items&&engine::Read(country+OwnedRelics+0x14,current)&&current==count;
    }
    Ptr At(Id i) const noexcept { return Pointer(items+i*sizeof(Ptr)); }
    Ptr Find(const std::string& key) const {
        Ptr found{};
        for(Id i=0;i<count;++i){
            const auto def=At(i);
            if(!def)return 0;
            if(engine::DefinitionKey(def)!=key)continue;
            if(found)return 0;
            found=def;
        }
        return Stable()?found:0;
    }
};

struct Command {
    Ptr image, value{};
    ~Command() noexcept {
        if(!value||Pointer(value)!=image+cmd::kVtableRva)return;
        __try { reinterpret_cast<void(*)(Ptr,unsigned)>(image+Destroy)(value,1); }
        __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    bool Open(Id actor,const char* key,std::size_t length) noexcept {
        __try {
            value=reinterpret_cast<Ptr(*)()>(image+cmd::kFactoryRva)();
            if(!value||Pointer(value)!=image+cmd::kVtableRva)return false;
            Id previous{}, human{};
            if(!engine::Read(value+cmd::country,previous)||previous!=engine::InvalidId||
                !engine::Read(value+cmd::human,human)||human!=engine::InvalidId)return false;
            const auto string=value+cmd::relic-sdk::rt::CString_text;
            if(reinterpret_cast<Ptr(*)(Ptr,const char*,std::size_t)>(image+sdk::fn::CString_Assign)(string,key,length)!=string)
                return false;
            *reinterpret_cast<Id*>(value+cmd::country)=actor;
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    int Check(void* details=nullptr) const noexcept {
        __try { return reinterpret_cast<bool(*)(Ptr,void*)>(image+Validate)(value,details)?1:0; }
        __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
    }
    bool Activate() const noexcept {
        __try { reinterpret_cast<void(*)(Ptr)>(image+Execute)(value); return true; }
        __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
};

bool Matches(const Command& command,Id countryId,const std::string& key) {
    Id actor{};
    return command.value&&Pointer(command.value)==command.image+cmd::kVtableRva&&
        engine::Read(command.value+cmd::country,actor)&&actor==countryId&&engine::String(command.value+cmd::relic)==key;
}

// 82C407 (legality) and 7EE70C (execution) calculate the same activation
// price, with an explicit country and the live relic economic definition.
bool PriceCalc(Ptr image,Ptr owner,Id countryId,Ptr definition,tradition_quote::Table& table) noexcept {
    struct Context { Id country, planet; Ptr costModifier, relic; };
    static_assert(sizeof(Context)==0x18&&offsetof(Context,relic)==0x10);
    const Context context{countryId,engine::InvalidId,owner+PriceContextModifier,definition};
    __try {
        reinterpret_cast<void(*)(const Context*,tradition_quote::Table*,std::int64_t,void*)>(image+CalcPrice)(
            &context,&table,100000,nullptr);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

J Price(Ptr image,Ptr owner,Id countryId,Ptr definition) {
    if(Pointer(image+CalcPrice)!=0x5756551024548948ULL||Pointer(image+0x82c407)!=0xce8b49ffcf7b54e8ULL||
        Pointer(image+0x7ee70c)!=0x8e8b48ffd3584fe8ULL)return nullptr;
    const auto quote=tradition_quote::MeasurePrice(image,owner,countryId,
        [&](Ptr,Ptr,tradition_quote::Table& table){return PriceCalc(image,owner,countryId,definition,table);},true);
    return quote.value("available",false)?quote:J(nullptr);
}

J Text(Ptr image,const std::string& key) {
    auto text=engine::Localize(image,key);
    return text.empty()?J(nullptr):J(std::move(text));
}

struct Cooldown {
    bool active{};
    std::int32_t days{};
};

std::optional<Cooldown> ReadCooldown(Ptr image,Ptr owner) noexcept {
    // The Discoveries UI and 82BDA0 both resolve the cached
    // relic_activation_cooldown modifier, then match its full pointer in the
    // country's timed-modifier list. The signed +10 field is remaining days.
    if(Pointer(image+0x64f0d7)!=0x4c000003c8978d49ULL||Pointer(image+0x82bda0)!=0x4502b2bd41058b48ULL||
        Pointer(image+0x82bdef)!=0xc16349f078c98545ULL)return {};
    const auto db=Pointer(image+sdk::glob::TGameDatabase_CStaticModifierDatabase_pInstance);
    const auto definition=db?Pointer(db+0x3c8):0;
    if(!definition)return {};
    const auto data=Pointer(owner+0x1eb0);
    Id size{}, after{};
    if(!engine::Read(owner+0x1ebc,size)||size>65536||(size&&!data))return {};
    Cooldown cooldown;
    for(Id i=0;i<size;++i){
        const auto entry=data+i*0x28;
        Ptr modifier{};
        if(!engine::Read(entry+8,modifier))return {};
        if(modifier!=definition)continue;
        if(cooldown.active||!engine::Read(entry+0x10,cooldown.days))return {};
        cooldown.active=true;
    }
    if(Pointer(owner+0x1eb0)!=data||!engine::Read(owner+0x1ebc,after)||after!=size)return {};
    return cooldown;
}

J CooldownDays(const std::optional<Cooldown>& cooldown) {
    return cooldown&&cooldown->days>=0?J(cooldown->days):J(nullptr);
}

void Eligibility(const Command& command,int result,J& row,bool explain) {
    if(result<0){row["blocked_reason"]="native_validation_unavailable";return;}
    row["native_valid"]=result==1;
    if(result)return;
    row["blocked_reason"]="native_validation_rejected";
    if(explain&&engine::semantic_detail::Profile(command.image)){
        choice_message::Buffer buffer(command.image);
        if(command.Check(&buffer.data)==0){
            auto explanation=buffer.text();
            if(!explanation.empty())row["native_explanation"]=std::move(explanation);
        }
    }
}

J Fail(const char* status,const char* reason) {
    return {{"status",status},{"reason",reason},{"submitted",false},{"action","activate_relic"},{"mp_supported",false}};
}
}

bool Profile(Ptr image) noexcept { return CommandProfile(image); }

bool ReadArgument(const J& parameters,const std::string& key,const J& value) {
    return parameters.contains("relics")&&parameters.at("relics")==true&&
        ((key=="relics"&&value==true)||(key=="relic_key"&&ValidKey(value))||
            (key=="check_choices"&&value.is_boolean()));
}

J Read(Ptr image,Id countryId,const J& parameters,Id offset,Id limit,bool singlePlayer,bool pairedAvailable) {
    if(parameters.value("edicts",false)||parameters.contains("policy_offset")||parameters.contains("option_offset"))
        return nullptr;
    const auto owner=Country(image,countryId);
    Owned owned;
    if(!owned.Open(owner))return nullptr;
    const auto filter=parameters.value("relic_key",std::string{});
    const auto profile=CommandProfile(image);
    const auto cooldown=ReadCooldown(image,owner);
    J rows=J::array();
    Id matches{};
    bool complete=true;
    for(Id i=0;i<owned.count;++i){
        const auto definition=owned.At(i);
        const auto key=engine::DefinitionKey(definition);
        if(key.empty()){complete=false;continue;}
        if(!filter.empty()&&key!=filter)continue;
        if(matches++<offset||rows.size()>=std::min(limit,24u))continue;
        J row={{"relic_key",key},{"name",Text(image,key)},{"description",Text(image,key+"_desc")},
            {"passive_effects",Text(image,key+"_passive")},{"triumph_effects",Text(image,key+"_triumph")},
            {"owned",true},{"native_valid",nullptr},{"can_activate",nullptr},{"cost_complete",false},
            {"cost_raw",nullptr},{"cooldown_days_remaining",CooldownDays(cooldown)}};
        std::int64_t duration{};
        if(Pointer(image+0x168763c)==0xb9000001b0808b48ULL&&engine::Read(definition+0x1b0,duration)&&duration>=0)
            row["activation_duration_days"]=duration/100000.0;
        row["cooldown_active"]=cooldown?J(cooldown->active):J(nullptr);
        if(profile){
            const auto quote=Price(image,owner,countryId,definition);
            if(quote.is_object()){
                row["cost_complete"]=true;
                row["cost_raw"]=quote.at("cost_raw");
                row["cost"]=quote.at("cost");
            }
            Command command{image};
            const auto valid=command.Open(countryId,key.c_str(),key.size())&&Matches(command,countryId,key)?command.Check():-1;
            Eligibility(command,valid,row,true);
            row["can_activate"]=row.at("native_valid");
        } else row["blocked_reason"]="native_activation_profile_unavailable";
        row["singleplayer_write_available"]=singlePlayer&&profile;
        row["submission_supported"]=(singlePlayer||pairedAvailable)&&profile;
        if((singlePlayer||pairedAvailable)&&profile)row["arguments"]={{"action","activate_relic"},{"relic_key",key},{"commit",true}};
        rows.push_back(std::move(row));
    }
    if(!owned.Stable()||Country(image,countryId)!=owner)return nullptr;
    const auto next=offset+rows.size();
    const auto lastPointer=Pointer(owner+country::last_activated_relic);
    const auto last=lastPointer==Pointer(image+0x3358100)?std::string{}:engine::DefinitionKey(lastPointer);
    return {{"held_relics",std::move(rows)},{"country_id",countryId},{"held_count",owned.count},
        {"last_activated_relic_key",last.empty()?J(nullptr):J(last)},{"offset",offset},{"total_count",matches},
        {"next_offset",next<matches?J(next):J(nullptr)},{"relic_roster_complete",complete},
        {"cooldown_active",cooldown?J(cooldown->active):J(nullptr)},
        {"cooldown_days_remaining",CooldownDays(cooldown)},{"mp_supported",pairedAvailable&&profile}};
}

bool DecodePaired(Ptr image,Id countryId,Ptr command,J& parameters){
    if(!CommandProfile(image)||!command||Pointer(command)!=image+cmd::kVtableRva)return false;
    Id actor{},human{};
    if(!engine::Read(command+cmd::country,actor)||actor!=countryId||
       !engine::Read(command+cmd::human,human)||human!=engine::InvalidId)return false;
    auto key=engine::String(command+cmd::relic);
    Owned owned;
    if(!ValidKey(J(key))||!owned.Open(Country(image,countryId))||!owned.Find(key))return false;
    parameters={{"action","activate_relic"},{"relic_key",std::move(key)},{"commit",true}};
    return true;
}

bool PreparePaired(Ptr image,Id countryId,const J& parameters,Ptr& command,J& failure){
    if(command||!CommandProfile(image)||parameters.size()!=3||parameters.value("action","")!="activate_relic"||
       !parameters.contains("relic_key")||!ValidKey(parameters.at("relic_key"))||
       !parameters.contains("commit")||parameters.at("commit")!=true)return false;
    const auto& key=parameters.at("relic_key").get_ref<const std::string&>();
    Command candidate{image};
    J decoded;
    if(!candidate.Open(countryId,key.data(),key.size())||!DecodePaired(image,countryId,candidate.value,decoded)||decoded!=parameters)
        return false;
    const int valid=candidate.Check();
    if(valid!=1){
        failure=Fail("unavailable_action",valid==0?"native_validation_rejected":"native_validation_unavailable");
        failure.erase("mp_supported");
        Eligibility(candidate,valid,failure,true);
        return false;
    }
    command=candidate.value;
    candidate.value=0;
    return true;
}

bool Capture(Ptr image,Id countryId,const J& parameters,Witness& before){
    const auto owner=Country(image,countryId);
    Owned owned;
    if(!owned.Open(owner))return false;
    const auto key=parameters.value("relic_key",std::string{});
    const auto definition=owned.Find(key);
    const auto world=Pointer(image+sdk::glob::g_CurrentGameState);
    if(!world||!definition)return false;
    before.world=world;
    before.owner=owner;
    before.definition=definition;
    before.previous=Pointer(owner+country::last_activated_relic);
    before.quote=Price(image,owner,countryId,definition);
    before.funds=charge::Read(image,world,countryId);
    if(const auto cooldown=ReadCooldown(image,owner))before.cooldown=cooldown->active?cooldown->days:-1;
    return true;
}

bool Receipt(Ptr image,Id countryId,Ptr command,const Witness& before,J& effect){
    if(!before.world||Pointer(image+sdk::glob::g_CurrentGameState)!=before.world||
       !before.owner||Country(image,countryId)!=before.owner||!before.definition)return false;
    const auto last=Pointer(before.owner+country::last_activated_relic);
    const auto cooldown=ReadCooldown(image,before.owner);
    const bool began=before.cooldown&&cooldown&&cooldown->active&&cooldown->days>*before.cooldown;
    auto charges=charge::Compare(before.funds,charge::Read(image,before.world,countryId),
        before.quote.is_object()?before.quote.at("cost_raw"):J::object());
    const bool debit=before.quote.is_object()&&!before.quote.at("cost_raw").empty()&&charges.value("quoted_amounts_match",false);
    if(!before.quote.is_object())charges["charge_matches_quote"]=nullptr;
    Command probe{image,command};
    const auto validAfter=probe.Check();
    probe.value=0;
    if(last!=before.definition||(last==before.previous&&!began&&!debit&&validAfter!=0))return false;
    effect.update({{"relic_key",engine::DefinitionKey(last)},{"activation_confirmed",true},{"completed",true},
        {"cooldown_days_remaining",CooldownDays(cooldown)},
        {"cost_raw",before.quote.is_object()?before.quote.at("cost_raw"):J(nullptr)}});
    effect.update(charges);
    return true;
}

J Activate(Ptr image,Id countryId,const J& parameters,const std::function<bool()>& stillAuthorized) {
    if(!parameters.contains("relic_key")||!ValidKey(parameters.at("relic_key"))||!parameters.contains("commit")||
        parameters.at("commit")!=true||(parameters.contains("confirm")&&parameters.at("confirm")!=true)||
        parameters.size()!=3+parameters.contains("confirm"))return Fail("invalid_request","activate_relic_requires_exact_key_and_commit");
    if(!CommandProfile(image))return Fail("unavailable_action","native_activation_profile_unavailable");
    const auto owner=Country(image,countryId);
    if(!owner||!stillAuthorized())return Fail("unavailable_action","authorized_empire_required");
    const auto& key=parameters.at("relic_key").get_ref<const std::string&>();
    Owned owned;
    if(!owned.Open(owner))return Fail("unavailable_action","relic_roster_unreadable");
    const auto definition=owned.Find(key);
    if(!definition)return Fail("unavailable_action","relic_not_held_by_empire");
    Command command{image};
    if(!command.Open(countryId,key.c_str(),key.size())||!Matches(command,countryId,key))
        return Fail("unavailable_action","native_relic_command_unavailable");
    const auto beforeValid=command.Check();
    if(beforeValid!=1){
        auto result=Fail("unavailable_action",beforeValid==0?"native_validation_rejected":"native_validation_unavailable");
        result["relic_key"]=key;
        result["country_id"]=countryId;
        const auto cooldown=ReadCooldown(image,owner);
        result["cooldown_active"]=cooldown?J(cooldown->active):J(nullptr);
        result["cooldown_days_remaining"]=CooldownDays(cooldown);
        Eligibility(command,beforeValid,result,true);
        return result;
    }
    const auto state=Pointer(image+sdk::glob::g_CurrentGameState);
    const auto quote=Price(image,owner,countryId,definition);
    const auto before=charge::Read(image,state,countryId);
    const auto previous=Pointer(owner+country::last_activated_relic);
    const auto cooldownBefore=ReadCooldown(image,owner);
    if(!state||!stillAuthorized()||Country(image,countryId)!=owner||owned.Find(key)!=definition||
        Pointer(image+sdk::glob::g_CurrentGameState)!=state||!Matches(command,countryId,key))
        return Fail("unavailable_action","relic_scope_changed");
    J result={{"action","activate_relic"},{"relic_key",key},{"country_id",countryId},{"native_valid",true},
        {"status","outcome_unknown"},{"submitted",nullptr},{"mp_supported",false},
        {"cost_complete",quote.is_object()},{"cost_raw",quote.is_object()?quote.at("cost_raw"):J(nullptr)},
        {"do_not_retry",true},{"completion_confirmed",false}};
    if(!command.Activate()){
        result["reason"]="native_activation_interrupted";
        return result;
    }
    result["submitted"]=true;
    if(Pointer(image+sdk::glob::g_CurrentGameState)!=state||Country(image,countryId)!=owner){
        result["reason"]="relic_scope_changed_after_execution";
        return result;
    }
    const auto after=charge::Read(image,state,countryId);
    const auto cooldownAfter=ReadCooldown(image,owner);
    result["cooldown_days_before"]=CooldownDays(cooldownBefore);
    result["cooldown_days_remaining"]=CooldownDays(cooldownAfter);
    result["cooldown_active"]=cooldownAfter?J(cooldownAfter->active):J(nullptr);
    const auto last=Pointer(owner+country::last_activated_relic);
    const auto lastKey=engine::DefinitionKey(last);
    result["last_activated_relic_key"]=lastKey.empty()?J(nullptr):J(lastKey);
    auto difference=charge::Compare(before,after,quote.is_object()?quote.at("cost_raw"):J::object());
    if(!quote.is_object()){
        difference["charge_matches_quote"]=nullptr;
        difference.erase("quoted_amounts_match");
        difference.erase("unquoted_delta_raw");
    }
    result.update(difference);
    const auto afterValid=command.Check();
    result["native_valid_after"]=afterValid<0?J(nullptr):J(afterValid==1);
    // The country writes the activated definition after running the native
    // effect. Reusing the same relic leaves that pointer alone, so use a
    // same-call eligibility transition or the exact nonempty native debit.
    const bool matchedDebit=quote.is_object()&&!quote.at("cost_raw").empty()&&
        difference.value("quoted_amounts_match",false);
    const bool cooldownBegan=cooldownBefore&&cooldownAfter&&cooldownAfter->active&&
        (!cooldownBefore->active||cooldownAfter->days>cooldownBefore->days);
    if(last==definition&&(previous!=last||cooldownBegan||afterValid==0||matchedDebit)){
        result.update({{"status","completed"},{"native_confirmed",true},{"activation_confirmed",true},
            {"completion_confirmed",true},{"completion_basis",previous!=last?"native_last_activated_relic":
                cooldownBegan?"native_last_relic_and_cooldown_transition":afterValid==0?
                "native_last_relic_and_eligibility_transition":"native_last_relic_and_price_debit"}});
    }else{
        result["status"]="submitted";
        result["reason"]="native_activation_effect_unconfirmed";
    }
    return result;
}
}
