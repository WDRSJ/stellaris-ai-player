#include "domains/discoveries.hpp"
#include "core/native_event_scope.hpp"
#include "core/p0_effects.hpp"
#include "domains/choice_message.hpp"
#include "domains/space.hpp"
#include "domains/tradition_quote.hpp"
#include <algorithm>
#include <set>

namespace ai_player::discoveries {
namespace {
using engine::Pointer;
using engine::Read;
using engine::InvalidId;
namespace astral=sdk::cmd::activate_astral_action_command;
namespace artifact=sdk::cmd::artifact_action_command;
namespace rt=sdk::rt;
constexpr auto UsageArray=sdk::ent::CCountry::astral_actions_usage_states_array;
static_assert(sdk::kExeTimestamp==0x6b12a621&&UsageArray==0x35d0&&
    astral::country==0x28&&artifact::country==0x28&&astral::galactic_object==0x2c&&
    astral::astral_action==0x20&&artifact::artifact_action==0x20&&
    astral::kSize==0x30&&artifact::kSize==0x30);
constexpr Ptr Drop=0x1caf90;
bool Key(const J& v){
    if(!v.is_string())return false;
    const auto& s=v.get_ref<const std::string&>();
    return !s.empty()&&s.size()<=256&&s.find('\0')==s.npos&&engine::IsUtf8(s);
}
bool ObjectId(const J& v){return v.is_number_integer()&&v>=0&&v<InvalidId;}
bool Flag(Ptr address,bool& out){
    std::uint8_t value{};
    if(!Read(address,value)||value>1)return false;
    out=value!=0;return true;
}
Ptr Owner(Ptr b,Id c){
    const auto owner=engine::Resolve(b,sdk::db::CCountry,rt::CCountry_id,c);
    return owner&&authority::Actor(b,c,owner)?owner:0;
}
// Same country potential as the two discovery lists (1682dd9, 169584f).
// In particular a script-defined action can exist in the data without being
// visible, and the artifact command can omit potential when allow is empty.
int Potential(Ptr fn,Ptr entry,Ptr scope) noexcept {
    __try { return reinterpret_cast<bool(*)(Ptr,Ptr)>(fn)(entry,scope)?1:0; }
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
struct Choice {
    Ptr definition{};
    std::string key;
    bool target{},oneUse{};
    std::int16_t charges{};
    Id cooldown{};
    Usage usage;
};
struct Catalogue {
    Ptr b{},world{},owner{},database{},items{},states{};
    Id c{},count{},stateCount{},hours{};
    Action kind{};
    bool Open(Ptr image,Id country,Action k){
        b=image;c=country;kind=k;
        if(!Ready(b,kind)||!(owner=Owner(b,c))||!(world=Pointer(b+sdk::glob::g_CurrentGameState))||
           !Read(world+rt::CGameState_date_hours,hours)||!(database=Pointer(b+Spec(kind).database))||
           !Read(database+rt::TGameDatabase_count,count)||count>65536)return false;
        items=Pointer(database+rt::TGameDatabase_items);
        if(kind==Action::Astral){
            if(!Read(owner+UsageArray+0x14,stateCount)||stateCount>65536)return false;
            states=Pointer(owner+UsageArray+8);
            if(stateCount&&!states)return false;
        }
        return !count||items;
    }
    bool Stable() const {
        Id n{},now{};
        return Pointer(b+sdk::glob::g_CurrentGameState)==world&&Owner(b,c)==owner&&
            Read(world+rt::CGameState_date_hours,now)&&now==hours&&Pointer(b+Spec(kind).database)==database&&
            Pointer(database+rt::TGameDatabase_items)==items&&Read(database+rt::TGameDatabase_count,n)&&n==count&&
            (kind!=Action::Astral||(Read(owner+UsageArray+0x14,n)&&n==stateCount&&Pointer(owner+UsageArray+8)==states));
    }
    // Command validation indexes state by definition id, with no upper-bound
    // check at 79d2b3. Check it here before calling even the read-only quote.
    bool Astral(Choice& row) const {
        const auto def=row.definition;
        Id index{};
        if(!def||!states||!Read(def+8,index)||index>=stateCount||index>=count||Pointer(items+8ull*index)!=def)return false;
        const auto state=states+0x40ull*index;
        return Flag(def+0x678,row.target)&&Flag(def+0x1ec,row.oneUse)&&Read(def+0x1b2,row.charges)&&
            Read(def+0x1e8,row.cooldown)&&Flag(state,row.usage.unlocked)&&Flag(state+1,row.usage.used)&&
            Read(state+4,row.usage.remaining)&&Read(state+8,row.usage.until)&&
            Pointer(owner+UsageArray+8)==states;
    }
    int Get(Id index,Choice& row) const {
        if(index>=count)return -1;
        row.definition=Pointer(items+8ull*index);
        bool disabled{};
        if(!row.definition||!Flag(row.definition+0x71,disabled))return -1;
        if(disabled||(kind==Action::Astral&&!stateCount))return 0;
        if(kind==Action::Astral&&!Astral(row))return -1;
        native_scope::Pair scope;
        if(!scope.Open(b,{native_scope::Country,c}))return -1;
        const auto visible=Potential(b+Spec(kind).potential,row.definition,scope.Root());
        if(!scope.Stable()||Pointer(items+8ull*index)!=row.definition)return -1;
        if(visible!=1)return visible;
        row.key=engine::DefinitionKey(row.definition);
        return Key(row.key)?1:-1;
    }
    bool Match(const std::string& key,Choice& row) const {
        Id found=InvalidId;
        for(Id i=0;i<count;++i){
            auto def=Pointer(items+8ull*i);
            if(!def||engine::DefinitionKey(def)!=key)continue;
            bool disabled{};
            if(!Flag(def+0x71,disabled))return false;
            if(disabled)continue;
            if(found!=InvalidId)return false;
            found=i;
        }
        return found!=InvalidId&&Get(found,row)==1&&row.key==key&&Stable();
    }
    bool Target(const Choice& row,Id system) const {
        if(!row.target)return system==InvalidId;
        return system!=InvalidId&&space::RouteSystem(b,c,system,nullptr);
    }
};
struct Command {
    Ptr b;
    Action kind;
    Ptr value{};
    ~Command() noexcept {
        if(!value||Pointer(value)!=b+Spec(kind).spec.vtable_rva)return;
        __try {reinterpret_cast<void(*)(Ptr,unsigned)>(b+Drop)(value,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Make(Id country,Ptr def,Id system) noexcept {
        const auto& spec=Spec(kind).spec;
        __try{
            value=reinterpret_cast<Ptr(*)()>(b+spec.factory_rva)();
            if(!value||Pointer(value)!=b+spec.vtable_rva||Pointer(value+0x20)||
               *reinterpret_cast<Id*>(value+0x28)!=InvalidId)return false;
            if(kind==Action::Astral){
                if(*reinterpret_cast<Id*>(value+0x2c)!=InvalidId)return false;
                *reinterpret_cast<Id*>(value+0x2c)=system;
            }
            *reinterpret_cast<Ptr*>(value+0x20)=def;
            *reinterpret_cast<Id*>(value+0x28)=country;
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    int Check(void* reason=nullptr) const noexcept {
        __try{return reinterpret_cast<bool(*)(Ptr,void*)>(b+Spec(kind).check)(value,reason)?1:0;}
        __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool Run() const noexcept{
        __try{reinterpret_cast<void(*)(Ptr)>(b+Spec(kind).run)(value);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
bool Calculate(const Catalogue& db,Ptr def,tradition_quote::Table& table) noexcept{
    // 79ca95 and 799b73 build the exact cost carrier for the owning country.
    struct Cost {Id country,planet;Ptr modifiers,definition;};
    const Cost context{db.c,InvalidId,db.owner+0x3670,def+(db.kind==Action::Astral?0x80:0)};
    __try{
        reinterpret_cast<void(*)(const Cost*,tradition_quote::Table*,std::int64_t,void*)>(db.b+Spec(db.kind).calc)(
            &context,&table,100000,nullptr);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
J Quote(const Catalogue& db,Ptr def){
    if(Pointer(db.b+Spec(db.kind).calc)!=0x5756551024548948ULL)return nullptr;
    const auto price=tradition_quote::MeasurePrice(db.b,db.owner,db.c,
        [&](Ptr,Ptr,tradition_quote::Table& table){return Calculate(db,def,table);},true);
    return price.value("available",false)?price.at("cost_raw"):J(nullptr);
}
J Args(Action kind,const std::string& key,Id system){
    J value={{"action",Spec(kind).action},{"commit",true},{"action_key",key}};
    if(system!=InvalidId)value["system_id"]=system;
    return value;
}
bool Request(const Catalogue& db,const J& args,Choice& choice,Id& system){
    if(!args.is_object()||!args.contains("action_key")||!Key(args.at("action_key"))||
       (args.contains("system_id")&&!ObjectId(args.at("system_id"))))return false;
    system=args.value("system_id",InvalidId);
    const auto& key=args.at("action_key").get_ref<const std::string&>();
    return args==Args(db.kind,key,system)&&db.Match(key,choice)&&db.Target(choice,system);
}
void Explain(const Command& command,J& row){
    if(!engine::semantic_detail::Profile(command.b))return;
    choice_message::Buffer buffer(command.b);
    if(command.Check(&buffer.data)!=0)return;
    auto text=buffer.text();
    if(!text.empty())row["native_explanation"]=std::move(text);
}
void DescribeUsage(const Usage& usage,Id hours,J& row){
    row["unlocked"]=usage.unlocked;row["used"]=usage.used;
    row["cooldown_until_hours_raw"]=usage.until==InvalidId?J(nullptr):J(usage.until);
    if(usage.until!=InvalidId)row["cooldown_days_remaining"]=hours>=usage.until?0:(usage.until-hours-1)/24+1;
}
J List(Ptr b,Id country,Action kind,const J& params,Id offset,Id limit,bool submission,bool brief){
    Catalogue db;
    if(!limit||!db.Open(b,country,kind))return {{"available",false},{"readback_complete",false},{"reason","discovery_catalog_unavailable"}};
    if(params.contains("action_key")&&!Key(params.at("action_key")))return nullptr;
    const auto filter=params.value("action_key",std::string{});
    if(!filter.empty()&&offset)return nullptr;
    if(params.contains("system_id")&&(kind!=Action::Astral||filter.empty()||!ObjectId(params.at("system_id"))))return nullptr;
    const auto system=params.value("system_id",InvalidId);
    if(system!=InvalidId&&!space::RouteSystem(b,country,system,nullptr))
        return {{"available",false},{"readback_complete",false},{"reason","known_system_required"}};
    J rows=J::array();
    bool complete=true;
    Id i=offset;
    std::set<std::string> shown;
    for(;i<db.count&&rows.size()<limit;++i){
        if(!filter.empty()&&engine::DefinitionKey(Pointer(db.items+8ull*i))!=filter)continue;
        Choice entry;
        const auto visible=db.Get(i,entry);
        if(visible<0){complete=false;continue;}
        if(!visible)continue;
        if(!shown.insert(entry.key).second){complete=false;continue;}
        if(!filter.empty()&&filter!=entry.key)return nullptr;
        J row={{"action",Spec(kind).action},{"action_key",entry.key},{"name",engine::Localize(b,entry.key)},
            {"source_offset",i},{"native_valid",nullptr},{"requires_system",entry.target},{"submission_supported",submission}};
        if(!brief){
            row["description"]=engine::Localize(b,entry.key+"_desc");
            row["cost_raw"]=Quote(db,entry.definition);
            row["cost_complete"]=row.at("cost_raw").is_object();
            row["raw_per_unit"]=100000;
        }
        if(kind==Action::Astral){
            DescribeUsage(entry.usage,db.hours,row);
            row["single_use"]=entry.oneUse;
            row["cooldown_days"]=entry.cooldown;
            if(entry.charges>0){
                row["max_charges"]=entry.charges;
                row["remaining_charges"]=entry.usage.remaining;
            }
        }
        if(!entry.target&&system!=InvalidId)return {{"available",false},{"reason","unexpected_system_id"}};
        Command command{b,kind};
        if(!db.Stable()||!command.Make(country,entry.definition,system))return nullptr;
        const int valid=command.Check();
        if(valid<0){complete=false;row["reason"]="native_discovery_validation_unavailable";}
        else {
            if(entry.target&&system==InvalidId){
                row["can_start_targeting"]=valid==1;
                row["reason"]=valid?"system_id_required":"native_validation_rejected";
                if(!valid)row["native_valid"]=false;
            }else{
                row["native_valid"]=valid==1;
                if(!valid)row["reason"]="native_validation_rejected";
                if(valid)row["arguments"]=Args(kind,entry.key,system);
            }
            if(!valid&&!brief&&(!filter.empty()||params.value("check_choices",false)))Explain(command,row);
        }
        rows.push_back(std::move(row));
        if(!filter.empty()){i=db.count;break;}
    }
    if(!db.Stable())return {{"available",false},{"readback_complete",false},{"reason","discovery_catalog_changed"}};
    return {{"available",true},{"readback_complete",complete&&(!brief||i==db.count)},{"country_id",country},
        {"discoveries",Spec(kind).view},{"offset",offset},{"limit",limit},{"cursor_basis","native_definition_slot"},
        {"has_more",i<db.count},{"next_offset",i<db.count?J(i):J(nullptr)},{"rows",std::move(rows)}};
}
} // namespace

bool Ready(Ptr image,Action kind) noexcept{
    const auto& p=Spec(kind);
    const auto table=image+p.spec.vtable_rva;
    return image&&Pointer(table)==image+Drop&&Pointer(table+0x40)==image+p.check&&Pointer(table+0x48)==image+p.run&&
        Pointer(image+p.spec.factory_rva)==0x000030b928ec8348ULL&&Pointer(image+p.check)==p.checkBytes&&
        Pointer(image+p.potential)==0x4856415756535540ULL&&m56::effects::entry(image,p.run,p.runBytes)&&
        (kind==Action::Artifact||(Pointer(image+0x1685876)==0x0f0000000678bf80ULL&&
            Pointer(image+0x79d2b7)==0xd88b034806e1c148ULL));
}
bool ReadArgument(const J& params,const std::string& key,const J& value){
    const auto kind=View(params);
    if(!kind)return false;
    return key=="discoveries"||(key=="action_key"&&Key(value))||
        (key=="system_id"&&*kind==Action::Astral&&params.contains("action_key")&&ObjectId(value))||
        (key=="check_choices"&&value.is_boolean());
}
J Menu(Ptr image,Id country,bool astralActions){
    return List(image,country,astralActions?Action::Astral:Action::Artifact,J::object(),0,256,false,true);
}
J Page(Ptr image,Id country,const J& params,Id offset,Id limit,bool submission){
    const auto kind=View(params);
    if(!kind)return nullptr;
    for(const auto& [key,value]:params.items())
        if(key!="offset"&&key!="limit"&&!ReadArgument(params,key,value))return nullptr;
    return List(image,country,*kind,params,offset,limit,submission,false);
}
bool Decode(Ptr b,Id country,Ptr command,Action kind,J& args){
    if(!command||Pointer(command)!=b+Spec(kind).spec.vtable_rva)return false;
    Catalogue db;
    Id actor{},system=InvalidId;
    const auto def=Pointer(command+0x20);
    if(!def||!Read(command+0x28,actor)||actor!=country||!db.Open(b,country,kind)||
       (kind==Action::Astral&&!Read(command+0x2c,system)))return false;
    Choice choice;
    if(!db.Match(engine::DefinitionKey(def),choice)||choice.definition!=def||!db.Target(choice,system)||
       def!=Pointer(command+0x20)||!db.Stable())return false;
    args=Args(kind,choice.key,system);
    return true;
}
bool Capture(Ptr b,Id country,Action kind,const J& args,Witness& out){
    Catalogue db;
    Choice row;
    if(!db.Open(b,country,kind)||!Request(db,args,row,out.system))return false;
    out.world=db.world;out.hours=db.hours;out.owner=db.owner;out.definition=row.definition;out.key=row.key;
    out.usage=row.usage;
    out.price=Quote(db,row.definition);
    out.funds=charge::Read(b,db.world,country);
    return db.Stable();
}
bool Prepare(Ptr b,Id country,Action kind,const J& args,Ptr& command,J& failure){
    Catalogue db;
    Choice row;
    Id system=InvalidId;
    if(command||!db.Open(b,country,kind)||!Request(db,args,row,system)){
        failure["reason"]="discovery_or_target_unavailable";return false;
    }
    Command probe{b,kind};
    J decoded;
    if(!probe.Make(country,row.definition,system)||!Decode(b,country,probe.value,kind,decoded)||decoded!=args)return false;
    const auto valid=probe.Check();
    if(valid!=1){
        failure["reason"]=valid==0?"native_discovery_rejected":"native_discovery_validation_unavailable";
        if(valid==0)Explain(probe,failure);
        return false;
    }
    if(!db.Stable())return false;
    command=probe.value;probe.value=0;
    return true;
}
bool Result(Ptr b,Id country,Action kind,const Witness& before,J& receipt){
    Catalogue db;
    if(!db.Open(b,country,kind)||db.world!=before.world||db.owner!=before.owner||db.hours!=before.hours||
       !before.definition||engine::DefinitionKey(before.definition)!=before.key)return false;
    auto costs=charge::Compare(before.funds,charge::Read(b,db.world,country),before.price.is_object()?before.price:J::object());
    const bool paid=before.price.is_object()&&!before.price.empty()&&costs.value("quoted_amounts_match",false);
    if(!before.price.is_object())costs["charge_matches_quote"]=nullptr;
    receipt.update(costs);
    receipt.update({{"action",Spec(kind).action},{"action_key",before.key},{"country_id",country},
        {"cost_raw",before.price},{"cost_complete",before.price.is_object()},{"effect_observed",nullptr},
        {"native_command_returned",true},{"do_not_retry",true}});
    if(before.system!=InvalidId)receipt["system_id"]=before.system;
    bool used=false;
    if(kind==Action::Astral){
        Choice row;row.definition=before.definition;
        if(!db.Astral(row))return false;
        const auto& now=row.usage;
        const auto& old=before.usage;
        const bool charged=row.charges>0&&old.remaining>0&&old.remaining-1==now.remaining;
        const bool once=row.oneUse&&!old.used&&now.used;
        const bool cooldown=!row.oneUse&&now.until!=old.until&&row.cooldown&&
            std::uint64_t(db.hours)+std::uint64_t(row.cooldown)*24==now.until;
        used=charged||once||cooldown;
        DescribeUsage(now,db.hours,receipt);
        if(row.charges>0)receipt.update({{"remaining_charges",now.remaining},{"previous_charges",old.remaining}});
        receipt["usage_change_observed"]=used;
    }
    // A scripted outcome (including queued events) is distinct from paying
    // for or consuming the action. Never infer the outcome from a debit.
    receipt["activation_confirmed"]=used||paid?J(true):J(nullptr);
    receipt["completed"]=used||paid;
    receipt["readback_confirmed"]=used||paid;
    if(used||paid)receipt["completion_basis"]=used?"native_action_usage_changed":"same_command_cost_debited";
    return db.Stable();
}
J Execute(Ptr b,Id country,Action kind,const J& args,const std::function<bool()>& live){
    J out={{"status","unavailable_action"},{"submitted",false},{"action",Spec(kind).action},{"mp_supported",false}};
    Command command{b,kind};
    Witness before;
    if(!live()||!Prepare(b,country,kind,args,command.value,out)||!Capture(b,country,kind,args,before)||
       command.Check()!=1||!live())return out;
    out.update({{"status","outcome_unknown"},{"action_key",before.key},{"submitted",nullptr},
        {"completion_confirmed",false},{"do_not_retry",true}});
    if(!command.Run())return out;
    out["submitted"]=true;
    J result=J::object();
    if(live()&&Result(b,country,kind,before,result)){
        out.update(result);
        if(result.value("completed",false))out.update({{"status","completed"},{"completion_confirmed",true}});
        else out["reason"]="native_activation_effect_unconfirmed";
    }
    return out;
}
} // namespace ai_player::discoveries
