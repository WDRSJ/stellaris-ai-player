#include "domains/terraforming.hpp"

#include "core/authority.hpp"
#include "domains/charge_readback.hpp"
#include "domains/colony_resolver.hpp"
#include "domains/space.hpp"
#include "sdk/semantics.hpp"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace ai_player::terraforming {
namespace {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;
using engine::InvalidId;
using engine::Pointer;
using engine::Read;
using engine::Resolve;
namespace start=sdk::cmd::start_terraformation;
namespace factory=sdk::cmd::start_terraformation_2;
namespace cancel=sdk::cmd::cancel_terraformation;
namespace planetFields=sdk::ent::CPlanet;
namespace processFields=sdk::ent::CTerraformProcess;

// Adapted from the MIT upstream OutlinerManager terraforming commands and
// CTerraformDatabase reader. Engine calls are pinned to the locally loaded
// 4.6.2 variants and use the authorized country rather than the host.
constexpr Ptr StartDestroy=0x1caf90, StartValidate=0x784560, StartExecute=0x784260;
constexpr Ptr CancelDestroy=0x1cafd0, CancelValidate=0x784670, CancelExecute=0x784570;
constexpr Ptr PlanetProcess=0xd00, ProcessLink=0x68, ProcessTable=0x2532798;
constexpr Ptr LinkSource=0x2d8, LinkTarget=0x2e0, LinkDays=0x2d0, LinkDisabled=0x71;
constexpr Ptr NativeCost=0x568760, ResourceAllocator=0x2adc1b0;
static_assert(sdk::kExeTimestamp==0x6b12a621&&start::kSize==factory::kSize&&start::kSize==0x30&&
    start::planet==factory::planet&&start::terraform_link==factory::terraform_link&&start::who==factory::who);

bool Profile(Ptr image,bool ending) noexcept {
    const auto table=image+(ending?cancel::kVtableRva:start::kVtableRva);
    return image && Pointer(table)==image+(ending?CancelDestroy:StartDestroy) &&
        Pointer(table+8*8)==image+(ending?CancelValidate:StartValidate) &&
        Pointer(table+9*8)==image+(ending?CancelExecute:StartExecute) &&
        Pointer(image+(ending?cancel::kFactoryRva:factory::kFactoryRva))==
            (ending?0x000028b928ec8348ULL:0x000030b928ec8348ULL);
}

Id Number(const J& p,const char* key) {
    if(!p.contains(key)||!p.at(key).is_number_unsigned())return InvalidId;
    const auto n=p.at(key).get<std::uint64_t>();
    return n<InvalidId?static_cast<Id>(n):InvalidId;
}

struct Body {
    Ptr object{},definition{};
    Id system{InvalidId};
    std::string key;
    Id planet{InvalidId},country{InvalidId};
    Ptr actor{};
};

bool Surveyed(Ptr image,Ptr actor,Ptr holder) noexcept {
    __try {
        return reinterpret_cast<bool(*)(Ptr,Ptr)>(image+sdk::fn::CCountry_HasSurveyedDepositHolder)(actor,holder);
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}

std::optional<Body> Target(Ptr image,Id country,Id planet) {
    const auto actor=Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    if(!authority::Actor(image,country,actor))return {};
    auto entry=construction::ResolvePlanet(image,country,planet);
    // A compound colony reference that resolves to a ship must not be used
    // as a native planet command. For uncolonized worlds, require a visible
    // surveyed body in the authorized country's actual owned system.
    if(entry.reason.empty()&&entry.target.ship)return {};
    const auto object=Resolve(image,sdk::db::CPlanet,sdk::rt::CPlanet_id,planet);
    if(!object)return {};
    Body result{object,Pointer(object+planetFields::planet_class)};
    result.planet=planet;result.country=country;result.actor=actor;
    if(!result.definition)return {};
    result.key=engine::DefinitionKey(result.definition);
    if(result.key.empty())return {};
    if(entry.reason.empty()&&entry.target.planet==object)return result;
    Id owner{};
    if(!Read(object+planetFields::owner,owner)||owner!=InvalidId)return {};
    result.system=space::VisibleBodySystem(image,country,planet);
    if(result.system==InvalidId)return {};
    const auto system=Resolve(image,sdk::db::CGalacticObject,sdk::rt::CGalacticObject_id,result.system);
    const auto holder=object+0x20;
    if(!system||!Read(system+sdk::rt::CGalacticObject_owner,owner)||owner!=country)return {};
    return Surveyed(image,actor,holder)?std::optional{std::move(result)}:std::nullopt;
}

int ActiveProcess(Ptr image,Ptr process,Ptr fn) noexcept {
    if(fn<=image||fn-image>0x2200000)return -1;
    __try { return reinterpret_cast<bool(*)(Ptr)>(fn)(process)?1:0; }
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}

struct Process {
    std::string target;
    Id country{InvalidId};
    Id link{InvalidId};
    Ptr object{};
    std::int64_t progress{},total{};
};

struct Current {
    bool known{};
    std::optional<Process> progress;
};

Current View(Ptr image,const Body& target) {
    Ptr object{};
    if(!Read(target.object+PlanetProcess,object))return {};
    if(!object)return {true,{}};
    const auto table=Pointer(object);
    if(table<image||table-image>0x2ffffff)return {};
    const auto active=ActiveProcess(image,object,Pointer(table+8*8));
    if(active<=0)return {active==0,{}};
    Process result;
    result.object=object;
    const auto definition=Pointer(object+processFields::planet_class);
    result.target=engine::DefinitionKey(definition);
    if(result.target.empty()||!Read(object+processFields::who,result.country)||
        !Read(object+processFields::progress,result.progress)||!Read(object+processFields::total,result.total)||
        result.progress<0||result.total<=0||Pointer(target.object+PlanetProcess)!=object)return {};
    if(table==image+ProcessTable){
        const auto link=Pointer(object+ProcessLink);
        if(!link||Pointer(link+LinkTarget)!=definition||!Read(link+8,result.link)||result.link==InvalidId)return {};
    }
    return {true,std::move(result)};
}

struct Link {
    Id id,days;
    std::string target;
    Ptr object{};
};

// 4.6.2 CTerraformDatabase list (566DD8..567015) sets the country
// as the main scope and the planet as FROM. The player's list checks
// potential even when currently blocked links are requested. IsValid
// remains the separate authority on affordability and actual execution.
int Potential(Ptr image,const Body& body,Ptr link) noexcept {
    Ptr gate{};
    if(!Read(link+0x2C8,gate))return -1;
    if(!gate)return 1;
    if(Pointer(image+0x5682C0)!=0x57565510245c8948ULL||Pointer(image+0x566FEC)!=0x74c084000012cfe8ULL||
       Pointer(image+0x566DD8)!=0xa885c74818458b41ULL||Pointer(image+0x566F5E)!=0x2444c74820478b41ULL||
       Pointer(image+0x429770)!=0x8b4820ec83485340ULL||Pointer(image+0x2d00b0)!=0x8b4820ec83485340ULL)return -1;
    alignas(16) std::uint64_t planet[0x170/8]{},actor[0x170/8]{};
    using Init=void*(*)(void*);
    using Free=void(*)(void*);
    using Check=bool(*)(Ptr,void*);
    const auto init=reinterpret_cast<Init>(image+0x429770);
    const auto release=reinterpret_cast<Free>(image+0x2D00B0);
    int result=-1;
    __try{
        init(planet);
        __try{
            init(actor);
            __try{
                if(planet[0]==image+0x255DDB8&&actor[0]==planet[0]){
                    planet[1]=2;planet[2]=body.planet;
                    actor[1]=4;actor[2]=body.country;actor[0x38/8]=reinterpret_cast<Ptr>(planet);
                    result=reinterpret_cast<Check>(image+0x5682C0)(link,actor)?1:0;
                }
            }__finally{release(actor);}
        }__finally{release(planet);}
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    return result;
}

std::optional<std::vector<Link>> Links(Ptr image,const Body& body,Id* unreadable=nullptr) {
    const auto db=Pointer(image+sdk::glob::TGameDatabase_CTerraformDatabase_pInstance);
    Id count{};
    if(!db||!Read(db+sdk::rt::TGameDatabase_count,count)||count>16384)return {};
    const auto array=Pointer(db+sdk::rt::TGameDatabase_items);
    if(count&&!array)return {};
    std::vector<Link> result;
    for(Id i=0;i<count;++i){
        const auto link=Pointer(array+i*sizeof(Ptr));
        if(!link){if(unreadable)++*unreadable;continue;}
        if(Pointer(link+LinkSource)!=body.definition)continue;
        Link value{};
        value.object=link;
        std::uint8_t disabled{};
        if(!Read(link+LinkDisabled,disabled)){if(unreadable)++*unreadable;continue;}
        if(disabled)continue;
        const int visible=Potential(image,body,link);
        if(visible<0&&unreadable)++*unreadable;
        if(visible!=1)continue;
        value.target=engine::DefinitionKey(Pointer(link+LinkTarget));
        if(value.target.empty()||!Read(link+8,value.id)||value.id!=i){if(unreadable)++*unreadable;continue;}
        if(!Read(link+LinkDays,value.days)||value.days>INT32_MAX)value.days=InvalidId;
        result.push_back(std::move(value));
    }
    return result;
}

std::optional<Link> Select(const std::vector<Link>& links,Id id,const std::string& key) {
    if(id==InvalidId&&key.empty())return {};
    std::optional<Link> match;
    for(const auto& link:links){
        if((id!=InvalidId&&link.id!=id)||(!key.empty()&&link.target!=key))continue;
        if(match)return {};
        match=link;
    }
    return match;
}

struct Command {
    Ptr image{},value{};
    bool ending{};
    ~Command() noexcept {
        if(!value)return;
        __try { reinterpret_cast<void(*)(Ptr,unsigned)>(image+(ending?CancelDestroy:StartDestroy))(value,1); }
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Open(Id country,Id planet,Id link) noexcept {
        if(!Profile(image,ending))return false;
        __try {
            value=reinterpret_cast<Ptr(*)()>(image+(ending?cancel::kFactoryRva:factory::kFactoryRva))();
            if(!value)return false;
            const auto expected=image+(ending?cancel::kVtableRva:factory::kVtableRva);
            if(Pointer(value)!=expected)return false;
            if(!ending){
                // The UI validation variant has the same destructor, payload
                // and execution slot as the factory-produced variant.
                *reinterpret_cast<Ptr*>(value)=image+start::kVtableRva;
                *reinterpret_cast<Id*>(value+start::terraform_link)=link;
            }
            *reinterpret_cast<Id*>(value+start::planet)=planet;
            *reinterpret_cast<Id*>(value+(ending?cancel::who:start::who))=country;
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    int Check(engine::detail::CString* reason=nullptr) const noexcept {
        if(!value)return -1;
        __try {
            return reinterpret_cast<bool(*)(Ptr,void*)>(image+(ending?CancelValidate:StartValidate))(value,reason)?1:0;
        } __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool Execute() const noexcept {
        __try { reinterpret_cast<void(*)(Ptr)>(image+(ending?CancelExecute:StartExecute))(value);return true; }
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};

std::string Reason(Ptr image,const Command& command) {
    engine::detail::CString details{};
    details.text.capacity=15;
    command.Check(&details);
    auto reason=engine::String(reinterpret_cast<Ptr>(&details.text));
    if(details.text.capacity>15)engine::detail::FreeName(image+sdk::fn::CString_Free,&details);
    std::erase_if(reason,[](unsigned char c){return c<32||c==127;});
    return reason;
}

// Native planet window 1354DC3 passes link.base_days * 100000. The
// process tooltip 5660B0 passes total - progress to the same calculator.
// The first argument is the CColonyCarrier subobject (DEB900), not CPlanet.
int Duration(Ptr image,const Body& body,std::int64_t work) noexcept {
    if(!body.object||!body.actor||work<0||work>std::int64_t(INT32_MAX)*100000||
       Pointer(image+0x565EE0)!=0x8b4820ec83485340ULL||Pointer(image+0x566300)!=0x6c894810245c8948ULL||
       Pointer(image+0x1354DDE)!=0x808589ff2110fde8ULL||Pointer(image+0x1354DC3)!=0x48000002d0886348ULL)return -1;
    __try{return reinterpret_cast<int(*)(Ptr,std::int64_t,Ptr)>(image+0x565EE0)(body.object+0x20,work,body.actor);}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}

J Status(Ptr image,const Body& body,const Process& process) {
    const auto remaining=std::max<std::int64_t>(0,process.total-process.progress);
    const auto days=Duration(image,body,remaining);
    return {{"planet_id",body.planet},{"country_id",body.country},
        {"planet_class",body.key},{"target_planet_class",process.target},
        {"link_index",process.link==InvalidId?J(nullptr):J(process.link)},
        {"last_progress_raw",std::to_string(process.progress)},{"progress_needed_raw",std::to_string(process.total)},
        {"remaining_work_raw",std::to_string(remaining)},{"remaining_days",days<0?J(nullptr):J(days)},
        {"time_basis",days<0?"native_duration_unavailable":"native_terraform_progress_rate"},
        {"progress_percent",100.0*double(std::min(process.progress,process.total))/double(process.total)}};
}

struct NativeResources {
    Ptr holder{},values{};
    Id capacity{},count{};
    Ptr allocator{};
};
static_assert(sizeof(NativeResources)==0x20&&offsetof(NativeResources,allocator)==0x18);

// 568760 is shared by the player's validation and execution paths. It builds
// the table with the actual country, link and planet, including modifiers.
bool Measure(Ptr image,const Link& link,Ptr actor,const Body& body,NativeResources& table) noexcept {
    if(Pointer(image+NativeCost)!=0x6c894808245c8948ULL)return false;
    __try {
        return reinterpret_cast<NativeResources*(*)(Ptr,NativeResources*,Ptr,Ptr)>(image+NativeCost)(
            link.object,&table,actor,body.object)==&table;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}

void FreeResources(Ptr image,NativeResources& table) noexcept {
    if(!table.values||table.allocator!=image+ResourceAllocator)return;
    __try {
        const auto release=Pointer(Pointer(table.allocator)+0x10);
        if(release>image&&release-image<0x2200000)
            reinterpret_cast<void(*)(Ptr,Ptr)>(release)(table.allocator,table.values);
    } __except(EXCEPTION_EXECUTE_HANDLER){}
}

J ReadResources(Ptr image,Ptr values,Id count) {
    const auto db=Pointer(image+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto defs=Pointer(db+sdk::rt::TGameDatabase_items);
    Id size{};
    if(!db||!defs||!Read(db+sdk::rt::TGameDatabase_count,size)||count!=size||!count||count>65536||!values)return nullptr;
    J result=J::object();
    for(Id i=0;i<count;++i){
        const auto def=Pointer(defs+i*sizeof(Ptr));
        const auto key=engine::DefinitionKey(def);
        Id index{};
        std::int64_t amount{};
        if(key.empty()||result.contains(key)||!Read(def+8,index)||index!=i||
           !Read(values+i*sizeof(amount),amount)||amount<0)return nullptr;
        if(amount)result[key]=std::to_string(amount);
    }
    return result;
}

J Quote(Ptr image,Id country,const Body& body,const Link& link) {
    const auto actor=Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    if(!authority::Actor(image,country,actor))return nullptr;
    NativeResources table{};
    const auto measured=Measure(image,link,actor,body,table);
    const auto result=measured&&table.holder==reinterpret_cast<Ptr>(&table.values)?
        ReadResources(image,table.values,table.count):J(nullptr);
    FreeResources(image,table);
    return result;
}

J Reserved(Ptr image,const Process& process) {
    if(Pointer(process.object)!=image+ProcessTable)return nullptr;
    const auto holder=Pointer(process.object+0x48);
    Id count{};
    return holder&&Read(holder+12,count)?ReadResources(image,Pointer(holder),count):J(nullptr);
}

J ActualDelta(const charge::Snapshot& before,const charge::Snapshot& after) {
    return charge::Compare(before,after,J::object(),false).at("stockpile_delta_raw");
}

J ConfirmRefund(const charge::Snapshot& before,const charge::Snapshot& after,const J& reserved) {
    const auto credit=ActualDelta(after,before);
    if(!credit.is_object()||!reserved.is_object())return nullptr;
    for(const auto& [key,value]:credit.items()){
        if(!reserved.contains(key))return nullptr;
        const auto delta=std::stoll(value.get_ref<const std::string&>());
        if(delta<0||delta>std::stoll(reserved.at(key).get_ref<const std::string&>()))return nullptr;
    }
    return credit;
}

J RefundDetails(const charge::Snapshot& before,const charge::Snapshot& after,const J& reserved){
    const auto credit=ConfirmRefund(before,after,reserved);
    const auto comparable=credit.is_object()&&reserved.is_object()&&!reserved.empty();
    const bool full=comparable&&credit==reserved;
    return {{"reserved_resources_raw",reserved},{"refund_raw",credit},
        {"refund_status",!credit.is_object()?"unverified":reserved.empty()?"no_reserved_cost":
            full?"full_credit":credit.empty()?"no_credit_observed":"partial_credit"},
        {"refund_confirmed",comparable?J(full):J(nullptr)},{"refund_matches_reserved",comparable?J(full):J(nullptr)}};
}

J Error(const char* reason,const char* status="unavailable_action") {
    return {{"status",status},{"reason",reason},{"submitted",false}};
}

bool ValidFields(const J& parameters,bool ending) {
    for(const auto& [key,value]:parameters.items())
        if(key!="action"&&key!="planet_id"&&key!="commit"&&key!="confirm"&&
           (ending||(key!="link_index"&&key!="target_planet_class")))return false;
    return parameters.contains("commit")&&parameters.at("commit")==true&&
        (!parameters.contains("confirm")||parameters.at("confirm")==true)&&
        (!parameters.contains("link_index")||Number(parameters,"link_index")!=InvalidId)&&
        (!parameters.contains("target_planet_class")||(parameters.at("target_planet_class").is_string()&&
            !parameters.at("target_planet_class").get_ref<const std::string&>().empty()));
}

}

bool IsQuery(const J& p) {
    return p.contains("management")&&p.at("management")==true&&p.value("section","")=="terraforming";
}
bool IsAction(std::string_view action) {
    return action=="start_terraforming"||action=="cancel_terraforming";
}

bool DecodePaired(Ptr image,Id country,Ptr command,bool ending,J& arguments) {
    const auto table=image+(ending?cancel::kVtableRva:start::kVtableRva);
    Id owner{},planet{};
    const auto actual=Pointer(command);
    if(!command||(actual!=table&&(ending||actual!=image+factory::kVtableRva))||
       !engine::Read(command+(ending?cancel::who:start::who),owner)||owner!=country||
       !engine::Read(command+(ending?cancel::planet:start::planet),planet)||planet==InvalidId)return false;
    arguments={{"action",ending?"cancel_terraforming":"start_terraforming"},{"planet_id",planet},{"commit",true}};
    if(!ending){
        Id link{};
        if(!engine::Read(command+start::terraform_link,link)||link==InvalidId)return false;
        arguments["link_index"]=link;
    }
    return true;
}

bool PreparePaired(Ptr image,Id country,const J& p,Ptr& command,J& normalized,J& out) {
    const bool ending=p.value("action","")=="cancel_terraforming";
    if(command||!ValidFields(p,ending)){out=Error("terraforming_order_fields","invalid_request");return false;}
    const auto planet=Number(p,"planet_id");
    const auto body=Target(image,country,planet);
    if(!body){out=Error("planet_outside_authorized_view","invalid_target");return false;}
    normalized={{"action",p.at("action")},{"planet_id",planet},{"commit",true}};
    if(!ending){
        const auto links=Links(image,*body);
        const auto selected=links?Select(*links,Number(p,"link_index"),p.value("target_planet_class",std::string{})):std::nullopt;
        if(!selected){out=Error("terraforming_target_missing_or_ambiguous","invalid_target");return false;}
        normalized["link_index"]=selected->id;
    }
    Witness witness;
    if(!Capture(image,country,normalized,witness)){out=Error("terraforming_process_unavailable");return false;}
    Command native{image,0,ending};
    const auto valid=native.Open(country,planet,witness.link)?native.Check():-1;
    if(valid!=1){
        out=Error(valid==0?"native_terraforming_rejected":"native_validation_unavailable");
        if(valid==0)out["native_explanation"]=Reason(image,native);
        return false;
    }
    command=std::exchange(native.value,0);
    return true;
}

bool Capture(Ptr image,Id country,const J& p,Witness& witness) {
    const bool ending=p.value("action","")=="cancel_terraforming";
    witness.planet=Number(p,"planet_id");
    const auto body=Target(image,country,witness.planet);
    if(!body)return false;
    const auto current=View(image,*body);
    if(!current.known||bool(current.progress)!=ending)return false;
    witness.original_class=body->key;
    if(ending){
        const auto& active=*current.progress;
        if(active.country!=country)return false;
        witness.process=active.object;
        witness.link=active.link;
        witness.target_class=active.target;
        witness.quote=Reserved(image,active);
    }else{
        const auto links=Links(image,*body);
        const auto link=links?Select(*links,Number(p,"link_index"),std::string{}):std::nullopt;
        if(!link)return false;
        witness.link=link->id;
        witness.target_class=link->target;
        witness.quote=Quote(image,country,*body,*link);
    }
    witness.resources=charge::Read(image,Pointer(image+sdk::glob::g_CurrentGameState),country);
    return true;
}

bool Receipt(Ptr image,Id country,bool ending,Witness& witness,J& effect) {
    const auto body=Target(image,country,witness.planet);
    if(!body||body->key!=witness.original_class)return false;
    const auto current=View(image,*body);
    if(!current.known||bool(current.progress)==ending)return false;
    const auto funds=charge::Read(image,Pointer(image+sdk::glob::g_CurrentGameState),country);
    effect.update({{"planet_id",witness.planet},{"link_index",witness.link==InvalidId?J(nullptr):J(witness.link)},
        {"target_planet_class",witness.target_class},{"completed",ending},{"readback_confirmed",true},
        {"stockpile_delta_raw",ActualDelta(witness.resources,funds)}});
    if(ending){
        effect.update(RefundDetails(witness.resources,funds,witness.quote));
        effect.update({{"terraforming_cancelled",true},{"cancellation_confirmed",true}});
        return true;
    }
    const auto& active=*current.progress;
    if(active.country!=country||active.link!=witness.link||active.target!=witness.target_class)return false;
    witness.process=active.object;
    witness.progress=active.progress;
    witness.total=active.total;
    effect.update(Status(image,*body,active));
    effect.update({{"terraforming_started",true},{"cost_raw",witness.quote},{"reserved_resources_raw",Reserved(image,active)},
        {"charge_matches_quote",charge::Compare(witness.resources,funds,witness.quote).at("charge_matches_quote")}});
    return true;
}

J Follow(Ptr image,Id country,Witness& witness) {
    const auto body=Target(image,country,witness.planet);
    if(!body)return {};
    const auto current=View(image,*body);
    if(!current.known)return {};
    if(current.progress){
        const auto& active=*current.progress;
        if(active.country==country&&active.object==witness.process&&active.link==witness.link&&
           active.target==witness.target_class&&active.total==witness.total&&active.progress>=witness.progress){
            witness.progress=active.progress;
            auto result=Status(image,*body,active);
            result.update({{"terraforming_state","executing"},{"completion_confirmed",false}});
            return result;
        }
    }
    const auto completed=!current.progress&&body->key==witness.target_class&&body->key!=witness.original_class;
    return {{"terraforming_state",completed?"completed":current.progress?"interrupted":"outcome_unknown"},
        {"country_id",country},{"planet_id",witness.planet},{"link_index",witness.link},
        {"target_planet_class",witness.target_class},{"original_planet_class",witness.original_class},
        {"completion_confirmed",completed},{"planet_class",body->key}};
}

J Read(Ptr image,Id country,const J& p,Id offset,Id limit,bool allowStart,bool allowCancel) {
    for(const auto& [key,value]:p.items())
        if(key!="management"&&key!="section"&&key!="planet_id"&&key!="offset"&&key!="limit"&&
           key!="link_index"&&key!="target_planet_class")return Error("terraforming_query_fields","invalid_request");
    const auto planet=Number(p,"planet_id");
    if(planet==InvalidId)return Error("planet_id_required","invalid_request");
    const auto selected=Number(p,"link_index");
    if((p.contains("link_index")&&(selected==InvalidId||offset))||
       (p.contains("target_planet_class")&&(!p.at("target_planet_class").is_string()||
            p.at("target_planet_class").get_ref<const std::string&>().empty())))
        return Error("terraforming_selector_mismatch","invalid_request");
    const auto target=p.value("target_planet_class",std::string{});
    const auto body=Target(image,country,planet);
    if(!body)return Error("planet_outside_authorized_view","invalid_target");
    const auto current=View(image,*body);
    Id unreadable{};
    auto links=Links(image,*body,&unreadable);
    allowStart=allowStart&&Profile(image,false);
    allowCancel=allowCancel&&Profile(image,true);
    J result={{"available",true},{"country_id",country},{"planet_id",planet},{"planet_class",body->key},
        {"planet_class_name",engine::Localize(image,body->key)},
        {"process_readable",current.known},{"active",current.known?J(bool(current.progress)):J(nullptr)},
        {"submission_supported",allowStart},{"cancellation_supported",allowCancel},{"current_process",nullptr},
        {"candidate_scope","authorized_country_planet_potential"},{"unreadable_links",unreadable},
        {"options",J::array()},{"offset",offset},{"limit",limit}};
    if(current.progress&&current.progress->country==country){
        result["current_process"]=Status(image,*body,*current.progress);
        result["current_process"]["reserved_resources_raw"]=Reserved(image,*current.progress);
        Command command{image,0,true};
        const auto valid=command.Open(country,planet,InvalidId)?command.Check():-1;
        result["current_process"]["can_cancel"]=valid<0?J(nullptr):J(valid==1);
        if(valid==0)result["current_process"]["reason"]=Reason(image,command);
        if(valid==1&&allowCancel)result["current_process"]["arguments"]={{"action","cancel_terraforming"},{"planet_id",planet},{"commit",true}};
    }
    if(!links){result["options_available"]=false;result["readback_complete"]=false;return result;}
    std::erase_if(*links,[&](const auto& link){
        return (selected!=InvalidId&&selected!=link.id)||(!target.empty()&&target!=link.target);
    });
    result["options_available"]=true;
    const auto end=std::min<std::size_t>(std::size_t(offset)+limit,links->size());
    bool complete=current.known&&!unreadable;
    for(std::size_t i=offset;i<end;++i){
        const auto& link=(*links)[i];
        const auto days=link.days==InvalidId?-1:Duration(image,*body,std::int64_t(link.days)*100000);
        J row={{"planet_id",planet},{"link_index",link.id},{"target_planet_class",link.target},
            {"target_planet_class_name",engine::Localize(image,link.target)},
            {"base_duration_days",link.days==InvalidId?J(nullptr):J(link.days)},
            {"estimated_days",days<0?J(nullptr):J(days)},
            {"time_basis",days<0?"native_duration_unavailable":"native_terraform_progress_rate"},
            {"cost_raw",Quote(image,country,*body,link)},{"native_valid",nullptr}};
        row["cost_complete"]=row.at("cost_raw").is_object();
        complete&=days>=0&&row.at("cost_raw").is_object();
        if(current.progress){
            row.update({{"native_valid",false},{"reason","terraforming_in_progress"}});
            result["options"].push_back(std::move(row));
            continue;
        }
        if(current.known){
            Command command{image};
            const auto valid=command.Open(country,planet,link.id)?command.Check():-1;
            row["native_valid"]=valid<0?J(nullptr):J(valid==1);
            complete&=valid>=0;
            if(valid==0){
                const auto reason=Reason(image,command);
                if(!reason.empty())row["reason"]=reason;
            }
            if(valid==1&&allowStart)
                row["arguments"]={{"action","start_terraforming"},{"planet_id",planet},{"link_index",link.id},{"commit",true}};
        }
        result["options"].push_back(std::move(row));
    }
    const auto check=Target(image,country,planet);
    if(!check||check->object!=body->object||check->definition!=body->definition||
       check->actor!=body->actor)return Error("terraforming_target_changed","invalid_target");
    result["total_count"]=links->size();
    result["readback_complete"]=complete;
    result["returned_count"]=result.at("options").size();
    result["has_more"]=end<links->size();
    result["next_offset"]=end<links->size()?J(end):J(nullptr);
    return result;
}

J Watch::Order(Ptr image,Id country,std::uint64_t scope,std::string_view date,const std::string& operation,
    const J& p,const std::function<bool()>& live,J& events) {
    const bool ending=p.value("action","")=="cancel_terraforming";
    if(!ValidFields(p,ending))
        return Error("terraforming_order_fields","invalid_request");
    if(!scope)return Error("terraforming_order_scope_unavailable");
    const auto planet=Number(p,"planet_id");
    const auto body=Target(image,country,planet);
    if(!body)return Error("planet_outside_authorized_view","invalid_target");
    const auto old=View(image,*body);
    if(!old.known)return Error("terraforming_process_unreadable");
    if(ending&&(!old.progress||old.progress->country!=country))
        return Error("authorized_terraforming_process_not_found","invalid_target");
    if(!ending&&old.progress)return Error("terraforming_in_progress");
    const auto link=Number(p,"link_index");
    const auto key=p.value("target_planet_class",std::string{});
    std::optional<Link> selected;
    if(!ending){
        const auto links=Links(image,*body);
        if(!links)return Error("terraforming_links_unavailable");
        if(link==InvalidId&&key.empty())return Error("terraforming_target_required","invalid_request");
        for(const auto& row:*links){
            if((link==InvalidId||row.id==link)&&(key.empty()||row.target==key)){
                if(selected)return Error("terraforming_target_ambiguous","invalid_request");
                selected=row;
            }
        }
        if(!selected)return Error("terraforming_target_unavailable","invalid_target");
    }
    Command command{image,0,ending};
    if(!command.Open(country,planet,selected?selected->id:InvalidId))return Error("terraforming_command_profile_unavailable");
    const auto valid=command.Check();
    if(valid!=1){
        auto result=Error(valid<0?"native_validation_unavailable":"native_terraforming_rejected");
        if(valid==0)result["native_explanation"]=Reason(image,command);
        return result;
    }
    if(!live())return Error("terraforming_authority_changed");
    Sample(image,country,scope,date,events);
    const auto quoted=ending?Reserved(image,*old.progress):Quote(image,country,*body,*selected);
    const auto state=Pointer(image+sdk::glob::g_CurrentGameState);
    const auto before=charge::Read(image,state,country);
    const auto ready=Target(image,country,planet);
    if(!ready||ready->object!=body->object||ready->definition!=body->definition||ready->actor!=body->actor)
        return Error("terraforming_target_changed");
    const auto recheck=View(image,*ready);
    if(!recheck.known||bool(recheck.progress)!=ending||
       (ending&&(recheck.progress->object!=old.progress->object||recheck.progress->link!=old.progress->link||
             recheck.progress->target!=old.progress->target||recheck.progress->country!=country))||
       command.Check()!=1||!live())return Error("terraforming_authority_or_process_changed");
    const bool returned=command.Execute();
    if(!returned||Pointer(image+sdk::glob::g_CurrentGameState)!=state||!live())
        return {{"status","outcome_unknown"},{"submitted",nullptr},{"native_call_returned",returned},
            {"do_not_retry",true},{"reason","terraforming_execution_or_authority_changed"}};
    const auto now=View(image,*body);
    const auto afterClass=engine::DefinitionKey(Pointer(body->object+planetFields::planet_class));
    const bool applied=now.known&&(ending?!now.progress&&afterClass==body->key:
        now.progress&&now.progress->country==country&&now.progress->target==selected->target&&now.progress->link==selected->id);
    J out={{"status",applied?(ending?"completed":"accepted"):"outcome_unknown"},
        {"operation_phase",applied?(ending?"completed":"accepted"):"outcome_unknown"},
        {"submitted",true},{"native_call_returned",returned},{"readback_confirmed",applied&&ending},
        {"native_accepted",applied&&!ending},{"completion_confirmed",applied&&ending},
        {"action",ending?"cancel_terraforming":"start_terraforming"},{"planet_id",planet},
        {"country_id",country},{"target_planet_class",ending?old.progress->target:selected->target},
        {"link_index",ending?(old.progress->link==InvalidId?J(nullptr):J(old.progress->link)):J(selected->id)},
        {"do_not_retry",true}};
    const auto after=charge::Read(image,state,country);
    out["stockpile_delta_raw"]=ActualDelta(before,after);
    if(!ending){
        out["cost_raw"]=quoted;
        out["charge_matches_quote"]=charge::Compare(before,after,quoted).at("charge_matches_quote");
    }
    if(applied){
        if(ending){
            out.update(RefundDetails(before,after,quoted));
            out.update({{"completion_confirmed",true},{"terraforming_cancelled",true},{"cancellation_confirmed",true}});
            for(auto it=active_.begin();it!=active_.end();++it){
                const auto& order=it->second;
                if(order.country!=country||order.scope!=scope||order.planet!=planet||order.process!=old.progress->object||
                   order.link!=old.progress->link||order.target!=old.progress->target)continue;
                out["original_operation_id"]=it->first;
                out["refund_matches_debit"]=!order.debit.empty()&&out.at("refund_raw").is_object()?
                    J(order.debit==out.at("refund_raw")):J(nullptr);
                auto edge=out;
                edge.erase("stockpile_delta_raw");
                edge.update({{"game_date",date},{"event","terraforming_cancelled"},{"method","set_domain_control"},
                    {"operation_id",it->first},{"action","start_terraforming"},{"cancel_operation_id",operation},
                    {"status","cancelled"},{"operation_phase","cancelled"},{"completion_confirmed",false},
                    {"readback_confirmed",false},{"cancellation_confirmed",true},{"urgent",true}});
                events.push_back(std::move(edge));
                active_.erase(it);
                break;
            }
        }else{
            out.update(Status(image,*body,*now.progress));
            out["terraforming_started"]=true;
            out["reserved_resources_raw"]=Reserved(image,*now.progress);
            active_[operation]={country,planet,selected->id,scope,now.progress->object,
                selected->target,body->key,now.progress->progress,now.progress->total,
                out.at("charge_matches_quote")==true&&quoted.is_object()&&!quoted.empty()?quoted:J(nullptr)};
        }
    }else out["reason"]="terraforming_native_effect_unconfirmed";
    return out;
}

void Watch::Sample(Ptr image,Id country,std::uint64_t scope,std::string_view date,J& events) {
    if(!scope)return;
    for(auto it=active_.begin();it!=active_.end();){
        auto& order=it->second;
        if(order.country!=country||order.scope!=scope){++it;continue;}
        const auto body=Target(image,country,order.planet);
        if(!body){++it;continue;}
        const auto current=View(image,*body);
        if(!current.known){++it;continue;}
        J event={{"game_date",date},{"method","set_domain_control"},{"action","start_terraforming"},
            {"operation_id",it->first},{"planet_id",order.planet},
            {"country_id",country},{"target_planet_class",order.target},{"link_index",order.link},{"submitted",true}};
        if(current.progress&&current.progress->country==country&&current.progress->target==order.target&&
           current.progress->object==order.process&&current.progress->link==order.link&&
           current.progress->total==order.total&&current.progress->progress>=order.progress){
            if(current.progress->progress!=order.progress){
                order.progress=current.progress->progress;
                event.update(Status(image,*body,*current.progress));
                event.update({{"event","terraforming_executing"},{"status","ok"},{"operation_phase","executing"}});
                events.push_back(std::move(event));
            }
            ++it;
            continue;
        }
        const auto completed=!current.progress&&body->key==order.target&&body->key!=order.before;
        const auto replaced=bool(current.progress);
        const auto phase=completed?"completed":replaced?"interrupted":"outcome_unknown";
        event.update({{"event",std::string("terraforming_")+phase},
            {"status",phase},{"operation_phase",phase},
            {"completion_confirmed",completed},{"readback_confirmed",completed},{"planet_class",body->key},{"urgent",true}});
        if(completed)event["completion_basis"]="process_exit_and_target_planet_class";
        if(!completed&&!replaced)event["reason"]="terraforming_process_disappeared";
        events.push_back(std::move(event));
        it=active_.erase(it);
    }
}
}
