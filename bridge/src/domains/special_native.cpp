#include "core/p0_effects.hpp"
#include "core/native_event_scope.hpp"
#include "core/authority.hpp"
#include "domains/special_native.hpp"
#include "domains/special_receipt.hpp"
#include "domains/special_entity.hpp"
#include "domains/space_station.hpp"
#include "domains/construction_sites.hpp"
#include "domains/charge_readback.hpp"
#include "sdk/semantics.hpp"
#include "domains/space.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <limits>
#include <set>
#include <tuple>
#include <vector>

namespace ai_player::special_native {
namespace {
using space::Address;
using space::Id;
using engine::Read;
using engine::Resolve;
using engine::Pointer;
using engine::InvalidId;
using fleet_native::Result;
using nlohmann::json;
namespace cmd = sdk::cmd::build_megastructure_command;
namespace cc = sdk::ent::CCelestialCoordinate;
namespace rt = sdk::rt;
namespace fn = sdk::fn;
namespace glob = sdk::glob;
namespace ent = sdk::ent;
constexpr Address Validate = 0xB63670, Run = 0xB63900, Destroy = 0xB633A0;
constexpr Address CoordinateTable = 0x2534610, FixedAllocator = 0x25366A0;
constexpr std::int64_t Scale = 100000;

struct Coordinate {
    Address vtable;
    std::int64_t x, y, extra;
    Id origin, flags;
};
struct Command {
    Address vtable;
    std::uint8_t header[24];
    Id fleet, padding;
    Address type;
    Id planet, queue;
    Coordinate position;
};
static_assert(sizeof(Command) == cmd::kSize && offsetof(Command, fleet) == cmd::fleet &&
    offsetof(Command, type) == cmd::type && offsetof(Command, planet) == cmd::planet &&
    offsetof(Command, queue) == cmd::queue && offsetof(Command, position) == cmd::coordinate);
static_assert(offsetof(Coordinate,x) == cc::x && offsetof(Coordinate,y) == cc::y &&
    offsetof(Coordinate,origin) == cc::origin);

// E721BF..E72231: the same stack-backed table and country economic unit used
// by CMegaStructureType::CanAfford. Never debit a resource from this quote.
struct Table {
    struct Storage { std::int64_t* data; Id capacity, size; };
    struct Allocator { Address vtable; std::int64_t* data; Id size; };
    Storage* holder;
    Storage storage;
    Allocator* allocator;
    Allocator stack;
};
struct Unit { Id country, none; Address scope, type; };
static_assert(offsetof(Table, storage)==8 && offsetof(Table, allocator)==0x18 &&
    offsetof(Table, stack)==0x20 && sizeof(Unit)==0x18);
struct Native {
    Command* (*make)();
    bool (*validate)(const Command*, void*);
    void (*execute)(Command*);
    Address (*destroy)(Command*, unsigned);
    bool (*menu)(Address,Address,Address);
    bool (*potential)(Address,Address,Address);
    bool (*afford)(Address,Address,void*);
    void (*cost)(const Unit*,Table*,std::int64_t,bool);
    Coordinate* (*point)(Address,Coordinate*,Address);
};
Native Functions(Address base) noexcept {
    return {
        reinterpret_cast<decltype(Native::make)>(base+cmd::kFactoryRva),
        reinterpret_cast<decltype(Native::validate)>(base+Validate),
        reinterpret_cast<decltype(Native::execute)>(base+Run),
        reinterpret_cast<decltype(Native::destroy)>(base+Destroy),
        reinterpret_cast<decltype(Native::menu)>(base+fn::CMegaStructureType_IsPotentialInBuildMenu),
        reinterpret_cast<decltype(Native::potential)>(base+fn::CMegaStructureType_IsPotentiallyBuildable),
        reinterpret_cast<decltype(Native::afford)>(base+fn::CMegaStructureType_CanAfford),
        reinterpret_cast<decltype(Native::cost)>(base+fn::CMegaStructureType_CalcCostTable),
        reinterpret_cast<decltype(Native::point)>(base+fn::CGalacticObject_CalcFTLPointWith)
    };
}
bool Calls(Address base, Address at, Address target) noexcept {
    std::uint8_t op{};
    std::int32_t delta{};
    return Read(base+at,op) && op==0xe8 && Read(base+at+1,delta)
        && std::int64_t(at+5)+delta == std::int64_t(target);
}

struct Frame {
    Address base, state, idler;
    bool paired{};
    explicit Frame(Address b) : base(b), state(Pointer(b+glob::g_CurrentGameState)),
        idler(Pointer(b+glob::g_CurrentInGameIdler)) {}
    bool Safe() const noexcept {
        std::uint8_t busy{}, multiplayer{};
        Address loading{};
        return state && idler && Pointer(base+glob::g_CurrentGameState)==state &&
            Pointer(base+glob::g_CurrentInGameIdler)==idler && Read(base+glob::s_pLoadGameProgress,loading) &&
            !loading && Read(idler+rt::CGameIdler_is_multiplayer,multiplayer) && multiplayer==std::uint8_t(paired) &&
            Read(idler+rt::CInGameIdler_busy,busy) && !busy;
    }
};

bool Owned(Address base, const space::FleetSnapshot& f) noexcept {
    Id controller{};
    return f.readable && f.owned && f.controlled && f.country && f.fleet &&
        Resolve(base,sdk::db::CCountry,rt::CCountry_id,f.country_id)==f.country &&
        Resolve(base,sdk::db::CFleet,rt::CFleet_id,f.fleet_id)==f.fleet &&
        Read(f.fleet+0x448,controller) && controller==f.country_id && authority::OwnFleet(base,f.country_id,f.fleet_id);
}

struct Definitions {
    Address items{};
    Id count{};
    bool Open(Address base, Address rva) noexcept {
        auto db = Pointer(base+rva);
        return db && Read(db+rt::TGameDatabase_count,count) && count && count<=4096 &&
            Read(db+rt::TGameDatabase_items,items) && items;
    }
    Address At(Id i) const noexcept { return Pointer(items+i*sizeof(Address)); }
};
bool MenuEntry(const Native& api, const space::FleetSnapshot& f, Address type, bool& yes) noexcept {
    __try {
        yes = api.menu(type,f.country,f.fleet) && api.potential(type,f.country,f.fleet);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
struct Choice {
    std::string key;
    Address type;
    Id placement;
};
using Choices = std::vector<Choice>;

// E1AF9D tests a runtime capability bit, independent of hull names and class.
// 116A74D..116A798 iterates the loaded type database, applying both menu predicates.
std::optional<Choices> Menu(const Native& api, const Frame& frame, const space::FleetSnapshot& f, bool first,
                            bool includeBodies=false) {
    std::uint8_t builder{};
    if (!frame.Safe() || !Owned(frame.base,f) || !Read(f.fleet+0x126a,builder)) return {};
    Choices choices;
    if (!(builder&1)) return choices;
    Definitions defs;
    if (!defs.Open(frame.base,glob::TGameDatabase_CMegaStructureTypeDatabase_pInstance)) return {};
    for (Id i=0;i<defs.count;++i) {
        const auto type=defs.At(i);
        Id placement{};
        if (!type || !Read(type+rt::CMegaStructureType_build_type,placement)) return {};
        if (placement!=1 && placement!=2 && (!includeBodies||placement!=0)) continue;
        bool yes{};
        if (!MenuEntry(api,f,type,yes)) return {};
        if (!yes) continue;
        auto key=engine::DefinitionKey(type);
        if (key.empty() || std::any_of(choices.begin(),choices.end(),
            [&](const Choice& item){ return item.key==key; })) return {};
        choices.push_back({std::move(key),type,placement});
        if (first) break;
    }
    return choices;
}
bool Measure(const Native& api,const Unit& unit,Address country,Table& table,bool& affordable) noexcept {
    __try {
        api.cost(&unit,&table,Scale,false);
        affordable=api.afford(unit.type,country,nullptr);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
json Price(const Native& api,Address base,const space::FleetSnapshot& f,Address type,bool& affordable,json* raw=nullptr) {
    Definitions defs;
    if (!defs.Open(base,glob::TGameDatabase_CStrategicResourceDatabase_pInstance)) return nullptr;
    std::vector<std::int64_t> values(defs.count);
    Table table{nullptr,{values.data(),defs.count,defs.count},nullptr,{base+FixedAllocator,values.data(),defs.count}};
    table.holder=&table.storage;
    table.allocator=&table.stack;
    Unit unit{f.country_id,InvalidId,f.country+rt::CCountry_economic_scope,type};
    if (!Measure(api,unit,f.country,table,affordable) || table.holder!=&table.storage ||
        table.storage.data!=values.data() || table.storage.capacity!=defs.count ||
        table.storage.size!=defs.count || table.allocator!=&table.stack) return nullptr;
    json price=json::object(), exact=json::object();
    for (Id i=0;i<defs.count;++i) {
        if (!values[i]) continue;
        const auto key=engine::DefinitionKey(defs.At(i));
        if (key.empty() || price.contains(key)) return nullptr;
        price[key]=static_cast<double>(values[i])/Scale;
        exact[key]=std::to_string(values[i]);
    }
    if (raw) *raw=std::move(exact);
    return price;
}

struct Site { Id toward; Coordinate point; };
bool FtlPoint(const Native& api, Address system, Address other, Coordinate& result) noexcept {
    constexpr auto pos=ent::CGalacticObject::coordinate;
    __try {
        return api.point(system,&result,other+pos)==&result;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
// Same visibility and topology checks as space::QuerySystems. A caller never
// supplies raw coordinates. The engine recreates the local point per request.
std::optional<std::vector<Site>> Sites(const Native& api, Address base, const space::SystemSnapshot& s,
                                       Id wanted=InvalidId) {
    if (!s.readable || !s.known || !s.system) return {};
    const auto lanes=s.system+ent::CGalacticObject::hyperlane;
    Address data{};
    Id count{};
    if (!Read(lanes,data) || !Read(lanes+12,count) || count>8192 || (count&&!data)) return {};
    std::vector<Site> sites;
    for (Id i=0;i<count;++i) {
        const auto edge=data+i*0x20;
        Id id{};
        std::uint8_t hidden{};
        if (!Read(edge+ent::CHyperlane::to,id) || !Read(edge+ent::CHyperlane::hidden_in_galaxy,hidden)) return {};
        if (hidden || id==InvalidId || id==s.system_id || (wanted!=InvalidId && id!=wanted)) continue;
        const auto other=space::ReadSurveyState(base,s.country_id,id);
        if (!other.known || !other.readable || !other.system || other.country!=s.country) continue;
        Coordinate point{};
        if (!Read(s.system+ent::CGalacticObject::coordinate,point) ||
            !FtlPoint(api,s.system,other.system,point) || point.origin!=s.system_id) return {};
        sites.push_back({id,point});
    }
    return sites;
}
bool Position(Address base,Id placement,Coordinate& p) noexcept {
    if (placement==2) return true;
    std::int64_t pct{};
    if (placement!=1 || !Read(base+glob::NDefines_DEEPSPACE_CITADEL_INNER_RADIUS_PERCENTAGE,pct)
        || pct<=0 || pct>Scale) return false;
    const auto bound=std::numeric_limits<std::int64_t>::max()/pct;
    if (p.x>bound || p.x < -bound || p.y>bound || p.y < -bound) return false;
    p.x=p.x*pct/Scale;
    p.y=p.y*pct/Scale;
    return true;
}

// For probes use the exact factory too. Only the explicit submit path invokes
// Execute, once. The caller verifies native order IDs before reporting success.
Result CommandAt(const Native& api,const Frame& frame,const space::FleetSnapshot& f,
                 const space::SystemSnapshot& s,const Choice& choice,Coordinate p,bool append,
                 bool submit,bool& valid,Address* detach=nullptr,engine::detail::CString* reason=nullptr,
                 Id planet=InvalidId) noexcept {
    valid=false;
    if (!frame.Safe() || !Owned(frame.base,f) || s.country!=f.country ||!s.known||!s.readable||
        (planet==InvalidId?(p.origin!=s.system_id||!Position(frame.base,choice.placement,p)):
         (choice.placement!=0||!Resolve(frame.base,sdk::db::CPlanet,rt::CPlanet_id,planet))))return Result::Unavailable;
    Command* c{};
    Result result=Result::Unavailable;
    __try {
        c=api.make();
        if (c && c->vtable==frame.base+cmd::kVtableRva && c->position.vtable==frame.base+CoordinateTable &&
            c->planet==InvalidId && c->position.origin==InvalidId && c->queue==2 && c->fleet==InvalidId) {
            c->type=choice.type;
            c->fleet=f.fleet_id;
            c->queue=append?1:2;
            if(planet==InvalidId){
                c->position.origin=p.origin;
                c->position.x=p.x;
                c->position.y=p.y;
            }else{
                // B63732 and B63A18 take the around-planet path only when
                // the factory's empty origin and zero x/y are retained.
                if(c->position.x||c->position.y){api.destroy(c,1);return Result::Unavailable;}
                c->planet=planet;
            }
            valid=api.validate(c,nullptr);
            if (!valid && !submit && reason) api.validate(c,reason);
            if (!valid) result=Result::Rejected;
            else if (frame.Safe() && Owned(frame.base,f) &&
                     Resolve(frame.base,sdk::db::CGalacticObject,rt::CGalacticObject_id,s.system_id)==s.system) {
                if(frame.paired&&detach&&!*detach){*detach=reinterpret_cast<Address>(c);c=nullptr;}
                else if (submit&&!frame.paired) {
                    result=Result::OutcomeUnknown;
                    api.execute(c);
                    result=Result::Submitted;
                }
            } else valid=false;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { valid=false; }
    __try {
        if (c && c->vtable==frame.base+cmd::kVtableRva) api.destroy(c,1);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        valid=false;
        if (result==Result::Submitted) result=Result::OutcomeUnknown;
    }
    return result;
}
} // namespace

bool Available(Address base) noexcept {
    const auto vt=base+cmd::kVtableRva;
    return base && Pointer(vt)==base+Destroy && Pointer(vt+8*8)==base+Validate &&
        Pointer(vt+9*8)==base+Run && Pointer(base+0x25B07D0+20*8)==base+0xE1AA50 &&
        Pointer(base+cmd::kFactoryRva)==0x000060b928ec8348ULL &&
        Pointer(base+Destroy)==0x8d4820ec83485340ULL &&
        Pointer(base+Validate)==0x74894808245c8948ULL && m56::effects::entry(base,Run,0x74894808245c8948ULL) &&
        Pointer(base+0xB6395F)==0x8d48207502347b83ULL && Pointer(base+0xE1A64D)==0xb9000037e61841c7ULL &&
        Pointer(base+0xE1AF9D)==0x0f010000126a86f6ULL && Pointer(base+0xE1D5C4)==0x4500002660a28b44ULL &&
        Pointer(base+fn::CGalacticObject_CalcFTLPointWith)==0x6c894808245c8948ULL &&
        Pointer(base+fn::CMegaStructureType_IsPotentialInBuildMenu)==0x57565508245c8948ULL &&
        Pointer(base+fn::CMegaStructureType_IsPotentiallyBuildable)==0x74894808245c8948ULL &&
        Pointer(base+fn::CMegaStructureType_CanAfford)==0x8d4870ec83485540ULL &&
        Pointer(base+fn::CMegaStructureType_CalcCostTable)==0x5756551024548948ULL &&
        Pointer(base+0xE721EB)==0x48000036708a8d48ULL &&
        Calls(base,cmd::kFactoryRva+9,sdk::kRvaEngineAlloc) &&
        Calls(base,0x116A781,fn::CMegaStructureType_IsPotentialInBuildMenu) &&
        Calls(base,0x116A793,fn::CMegaStructureType_IsPotentiallyBuildable) &&
        Calls(base,0xE72231,fn::CMegaStructureType_CalcCostTable) &&
        Calls(base,0xE6DB59,fn::CMegaStructureType_CanAfford) &&
        Calls(base,0xE1D5AB,0xE6D9E0) && Calls(base,0xB63810,0xE1A620) &&
        Calls(base,0xB63863,0xE1D4C0) && Calls(base,0xB63978,0xD88AB0) &&
        Calls(base,0xB63980,0xD88DF0) && Calls(base,0xB63A78,0xE1A620) && Calls(base,0xB63A9E,0xD89120);
}

std::optional<bool> Applicable(Address base,Id country,Id fleet) {
    if (!Available(base)) return {};
    const Frame frame(base);
    if (!frame.Safe()) return {};
    const auto menu=Menu(Functions(base),frame,space::ReadFleet(base,country,fleet),true,true);
    if (!menu) return {};
    return !menu->empty();
}

static json QueryOptions(Address base,Id country,Id fleet,Id system,bool append,bool bodies=false,
                         Id planet=InvalidId,const std::string& filter={},
                         construction_sites::Window* window=nullptr,Id toward=InvalidId) {
    const bool profile=Available(base);
    json result{{"fleet_id",fleet},{"system_id",system},{"options",json::array()},{"engine_supported",profile},
        {"empire_applicable",nullptr},{"currently_available",false},{"mp_supported",false}};
    if (!profile) { result["reason"]="special_profile_unavailable"; return result; }
#ifdef M56_PRODUCTION
    result["receipt_observer_ready"]=special_receipt::Ready(base);
    if(!special_receipt::Ready(base)){result["reason"]="special_receipt_observer_unavailable";return result;}
#endif
    Frame frame(base);
    std::uint8_t mp{};
    frame.paired=Read(frame.idler+rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    if (!frame.Safe()) { result["reason"]="unsafe_frame"; return result; }
    const auto api=Functions(base);
    const auto f=space::ReadFleet(base,country,fleet);
    const auto menu=Menu(api,frame,f,false,bodies);
    if (!menu) { result["reason"]="builder_or_menu_unreadable"; return result; }
    result["empire_applicable"]=!menu->empty();
    if (menu->empty()) { result["reason"]="empty_builder_menu"; return result; }
    const auto s=space::ReadSurveyState(base,country,system);
    auto sites=bodies?std::optional<std::vector<Site>>{}:Sites(api,base,s,toward);
#ifdef M56_PRODUCTION
    if(bodies){
        const auto ids=space::SpecialBodies(base,country,system,planet);
        if(!ids){result["reason"]="body_visibility_unavailable";return result;}
        sites=std::vector<Site>{};
        for(Id id:*ids)sites->push_back({id,{}});
    }
#endif
    if (!sites || s.country!=f.country) { result["reason"]="unknown_system_or_lanes"; return result; }
    if(window)std::ranges::sort(*sites,{},&Site::toward);
    bool possible{};
#ifdef M56_PRODUCTION
    const auto balance=charge::Read(base,frame.state,country);
    result["ship_id"]=f.ship_id;
    result["native_order_count"]=f.orders_readable?json(f.order_count):json(nullptr);
    result["append_queue"]=append;
    result["system_name"]=engine::PersistentName(base,s.system+ent::CGalacticObject::name);
    result["surveyed"]=s.survey_readable?json(s.surveyed):json(nullptr);
#endif
    for (const auto& choice:*menu) {
        if((choice.placement==0)!=bodies||(!filter.empty()&&filter!=choice.key))continue;
        auto range=window?window->Select(sites->size()):construction_sites::Window::Range{0,sites->size(),0};
        if(window&&range.from==range.to)continue;
        bool affordable{};
        json raw=nullptr;
        auto price=Price(api,base,f,choice.type,affordable,&raw);
        bool payable=affordable&&price.is_object()&&raw.is_object();
#ifdef M56_PRODUCTION
        auto pending=bodies?std::optional<bool>{false}:space::NativeSpecialMission(base,country,fleet,system,choice.key);
        payable=payable&&pending==false;
#endif
        json row{{"type",choice.key},{"placement",bodies?"around_planet":choice.placement==1?"inside_gravity_well":"outside_gravity_well"},
            {"cost_scope","native_megastructure_type"},{"cost_complete",raw.is_object()},{"cost_raw",std::move(raw)},
            {"can_afford",price.is_null()?json(nullptr):json(affordable)},{"cost",std::move(price)},
            {"sites",json::array()}};
#ifdef M56_PRODUCTION
        row["same_site_native_order"]=pending&&!bodies?json(*pending):json(nullptr);
        row["localized_name"]=engine::Localize(base,choice.key);
        std::int64_t required{};
        row["work_required"]=Read(choice.type+0x5b0,required)&&required>0?json(required/double(Scale)):json(nullptr);
        row["resource_shortfall_raw"]=nullptr;
        if(balance.balances.is_object()&&row["cost_raw"].is_object()){
            auto& missing=row["resource_shortfall_raw"]=json::object();
            for(const auto& [key,value]:row.at("cost_raw").items()){
                if(!balance.balances.contains(key)){missing=nullptr;break;}
                auto stock=balance.balances.at(key).get<std::int64_t>();
                auto cost=std::stoll(value.get_ref<const std::string&>());
                if(stock<0&&cost>INT64_MAX+stock){missing=nullptr;break;}
                if(stock<cost)missing[key]=std::to_string(cost-stock);
            }
        }
        const auto entity=bodies?std::optional<Id>{InvalidId}:special_entity::Find(base,s,choice.key);
        payable&=entity==InvalidId;
        if(!entity)row["reason"]="entity_registry_unreadable";
        else if(*entity!=InvalidId){
            row["reason"]="matching_entity_already_exists";row["existing_entity_id"]=*entity;
        }
        if(!pending)row["reason"]="special_builder_or_queue_unverified";
        else if(*pending)row["reason"]="native_order_already_present";
        else if(!row.contains("reason")&&!row.at("cost_complete").get<bool>())row["reason"]="native_price_unavailable";
        else if(!row.contains("reason")&&!affordable)row["reason"]="insufficient_resources";
#endif
        if(window)row["site_count"]=sites->size();
        for (auto n=range.from;n<range.to;++n) {
            const auto& site=sites->at(n);
            bool valid{};
            engine::detail::CString reason{};
            reason.text.capacity=15;
            auto status=CommandAt(api,frame,f,s,choice,site.point,append,false,valid,nullptr,
                engine::semantic_detail::Profile(base)?&reason:nullptr,bodies?site.toward:InvalidId);
            bool siteAvailable=valid&&payable;
#ifdef M56_PRODUCTION
            std::optional<bool> bodyPending;
            if (bodies&&(siteAvailable||planet!=InvalidId)){
                bodyPending=space::NativeSpecialMission(base,country,fleet,system,choice.key,site.toward);
                siteAvailable&=special_entity::Find(base,s,choice.key,site.toward)==InvalidId&&bodyPending==false;
                if(planet!=InvalidId)row["same_site_native_order"]=bodyPending?json(*bodyPending):json(nullptr);
            }
#endif
            possible|=siteAvailable;
            row["sites"].push_back({{bodies?"planet_id":"toward_system_id",site.toward},
                {"currently_available",siteAvailable},
                {"native_valid",valid||status==Result::Rejected?json(valid):json(nullptr)}});
            if(window)row["sites"].back()["site_index"]=range.base+n;
            if(!valid&&status==Result::Rejected){
                auto message=engine::String(reinterpret_cast<Address>(&reason.text));
                if(!message.empty())row["sites"].back()["native_explanation"]=std::move(message);
            }
            if(reason.text.capacity>15&&reason.text.heap_text>0x10000)
                engine::detail::FreeName(base+fn::CString_Free,&reason);
            Coordinate point=site.point;
            if(bodies){
#ifdef M56_PRODUCTION
                row["sites"].back()["same_site_native_order"]=bodyPending?json(*bodyPending):json(nullptr);
#endif
                const auto body=Resolve(base,sdk::db::CPlanet,rt::CPlanet_id,site.toward);
                if(body)row["sites"].back()["planet_name"]=engine::PersistentName(base,body+ent::CPlanet::name);
            }else if(window){
                const auto other=Resolve(base,sdk::db::CGalacticObject,rt::CGalacticObject_id,site.toward);
                if(other)row["sites"].back()["toward_system_name"]=engine::PersistentName(base,other+ent::CGalacticObject::name);
            }
            if(Position(base,choice.placement,point))row["sites"].back()["position_raw"]={
                {"x",std::to_string(point.x)},{"y",std::to_string(point.y)},{"origin",point.origin}};
        }
        result["options"].push_back(std::move(row));
    }
    result["currently_available"]=possible;
    if (!possible) result["reason"]=sites->empty()?(bodies?"no_visible_planet":"no_known_hyperlane"):"no_validated_site";
    return result;
}
json Options(Address base,Id country,Id fleet,Id system,bool append){
    return QueryOptions(base,country,fleet,system,append);
}
#ifdef M56_PRODUCTION
json BodyOptions(Address base,Id country,Id fleet,Id system,bool append,Id planet){
    return QueryOptions(base,country,fleet,system,append,true,planet);
}
static Result BodyCommand(Address base,Id country,Id fleet,Id system,std::string_view type,Id planet,bool append,
                          Address* detached,json& quote,bool replace){
    Frame frame(base);frame.paired=detached!=nullptr;
    if(!Available(base)||!frame.Safe()||planet==InvalidId||system==InvalidId||type.empty()||
       !Calls(base,0xb63732,0xe1a520)||!Calls(base,0xb63a18,0xe1a520)||!Calls(base,0xb63a3e,0xd89120)||
       space::VisibleBodySystem(base,country,planet)!=system)return Result::Unavailable;
    const auto api=Functions(base);
    auto f=space::ReadFleet(base,country,fleet);
    if(!f.orders_readable||f.order_count!=f.orders.size()||(append&&f.order_count>=fleet_native::QueueLimit))
        return Result::Rejected;
    if(frame.paired&&(!f.spatial_readable||f.in_ftl||f.evading||f.order_count>=96||(append&&replace)||
       (append||replace?f.orders.empty():!f.idle||f.order_count)))return Result::Rejected;
    const auto menu=Menu(api,frame,f,false,true);
    if(!menu)return Result::Unavailable;
    auto choice=std::ranges::find_if(*menu,[&](const Choice& v){return !v.placement&&v.key==type;});
    if(choice==menu->end())return Result::Rejected;
    bool affordable{},valid{};
    if(detached)Price(api,base,f,choice->type,affordable,&quote);
    auto target=space::ReadSurveyState(base,country,system);
    return CommandAt(api,frame,f,target,*choice,{},frame.paired?!replace:append,!frame.paired,valid,detached,nullptr,planet);
}
Result ExecuteBody(Address base,Id country,Id fleet,Id system,std::string_view type,Id planet,bool append) noexcept{
    try{json quote;return BodyCommand(base,country,fleet,system,type,planet,append,nullptr,quote,false);}
    catch(...){return Result::Unavailable;}
}
bool PreparePairedBody(Address base,Id country,Id fleet,Id system,std::string_view type,Id planet,
                       Address& out,json& quote,bool append,bool replace){
    if(out)return false;
    BodyCommand(base,country,fleet,system,type,planet,append,&out,quote,replace);
    return out!=0;
}
#endif

Result Execute(Address base,Id country,Id fleet,Id system,std::string_view type,Id toward,bool append) noexcept {
    if (!Available(base)) return Result::Unavailable;
    try {
        const Frame frame(base);
        if (!frame.Safe()) return Result::Unavailable;
        if (type.empty() || toward==InvalidId || system==toward) return Result::Rejected;
        const auto api=Functions(base);
        const auto f=space::ReadFleet(base,country,fleet);
        if (!f.orders_readable || (append && f.order_count>=fleet_native::QueueLimit)) return Result::Rejected;
        const auto menu=Menu(api,frame,f,false);
        if (!menu) return Result::Unavailable;
        const auto item=std::find_if(menu->begin(),menu->end(),[&](const Choice& c){ return c.key==type; });
        if (item==menu->end()) return Result::Rejected;
        const auto s=space::ReadSurveyState(base,country,system);
        const auto sites=Sites(api,base,s,toward);
        if (!sites || sites->size()!=1 || s.country!=f.country) return Result::Rejected;
        bool valid{};
        return CommandAt(api,frame,f,s,*item,sites->front().point,append,true,valid);
    } catch (...) { return Result::Unavailable; }
}

bool PreparePaired(Address b,Id c,Id fleet,Id system,std::string_view type,Id toward,Address& out,json& quote,bool append,bool replace){
    Frame frame(b);frame.paired=true;
    if(!Available(b)||!frame.Safe()||out||type.empty()||toward==InvalidId||system==toward)return false;
    const auto api=Functions(b);
    const auto f=space::ReadFleet(b,c,fleet);
    if(!f.orders_readable||!f.spatial_readable||f.in_ftl||f.evading||f.order_count!=f.orders.size()||
       f.order_count>=fleet_native::QueueLimit||f.order_count>=96||(append&&replace)||
       (append||replace?f.orders.empty():!f.idle||f.order_count))return false;
    const auto menu=Menu(api,frame,f,false);
    if(!menu)return false;
    auto it=std::find_if(menu->begin(),menu->end(),[&](const Choice& x){return x.key==type;});
    if(it==menu->end())return false;
    auto s=space::ReadSurveyState(b,c,system);
    auto sites=Sites(api,b,s,toward);
    bool afford{},valid{};
    if(!sites||sites->size()!=1||s.country!=f.country)return false;
    Price(api,b,f,it->type,afford,&quote);
    // B6395F: 2 calls D88AB0/D88DF0 before D89120. The tail variant 1
    // is safe for both the idle default and explicit non-empty append.
    CommandAt(api,frame,f,s,*it,sites->front().point,!replace,false,valid,&out);
    return valid&&out;
}
// Reconstruct the unique known lane for this exact position. Cross-machine
// IDs are checked independently. Do not assume that a direction survived
// serialization merely because the system and structure type matched.
Id Direction(Address b,Id c,Address cmdptr){
    if(!Available(b)||Pointer(cmdptr)!=b+cmd::kVtableRva)return InvalidId;
    Coordinate p{};
    Id placement{};
    auto type=Pointer(cmdptr+cmd::type);
    if(!type||!Read(type+rt::CMegaStructureType_build_type,placement)||!Read(cmdptr+cmd::coordinate,p)||
       p.vtable!=b+CoordinateTable||p.origin==InvalidId)return InvalidId;
    auto sites=Sites(Functions(b),b,space::ReadSurveyState(b,c,p.origin));
    if(!sites)return InvalidId;
    Id match=InvalidId;
    for(auto site:*sites){
        if(!Position(b,placement,site.point))return InvalidId;
        if(site.point.x!=p.x||site.point.y!=p.y)continue;
        if(match!=InvalidId)return InvalidId;
        match=site.toward;
    }
    return match;
}
} // namespace ai_player::special_native
#ifdef M56_PRODUCTION
#include "special_receipt.inc"
#include "special_lifecycle.inc"
#include "special_upgrade.inc"
#include "special_discovery.inc"
#endif
