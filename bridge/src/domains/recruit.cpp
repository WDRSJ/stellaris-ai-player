#include "domains/recruit.hpp"
#include "domains/army_type.hpp"
#include "domains/colony_resolver.hpp"
#include "core/authority.hpp"
#include "sdk/semantics.hpp"
#include "domains/choice_message.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <set>

namespace ai_player::recruit {
namespace {
using Addr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;
using engine::InvalidId;
using engine::Read;
using engine::Resolve;
using engine::Pointer;
namespace rt=sdk::rt;
namespace ent=sdk::ent;
namespace cq=ent::CConstructionQueue;
namespace qi=ent::CConstructionQueueItem;
namespace cmd=sdk::cmd::add_buildable_to_queue_command;
constexpr double scale=100000.;

J Failure(const char* why) {
    return {{"reason",why},{"readback_complete",false},{"mp_supported",false},{"options",J::array()},
        {"total_count",nullptr},{"returned_count",0},{"next_offset",nullptr},{"has_more",false}};
}
bool ValidId(const J& v) {
    return v.is_number_integer() && v.get<std::uint64_t>()<InvalidId;
}
struct List { Addr data{}; Id n{}; };
bool Array(Addr owner, std::ptrdiff_t data, std::ptrdiff_t count, List& out) {
    return owner && Read(owner+count,out.n) && out.n<=65536 &&
        (!out.n || (out.data=Pointer(owner+data))!=0);
}
bool Catalog(Addr base,Addr rva,List& out) {
    return Array(Pointer(base+rva),rt::TGameDatabase_items,rt::TGameDatabase_count,out) && out.n;
}
J Fixed(Addr field) {
    std::int64_t value{};
    return Read(field,value) ? J(value/scale) : J(nullptr);
}

// Read-only stack probe. Army payload layout confirmed by CBuildableArmy::CSerializer,
// native B1FDA0..B20030 and the upstream army query. No execute or posting address.
struct Army {
    Addr vt,type;
    Id species, pad1{}, colony, pad2{}, starbase{InvalidId}, pad3{};
};
struct Probe {
    Addr vt;
    Id sender{InvalidId},reserved{},flags{0xffff0000},unused{};
    std::uint64_t pad{};
    const Army* payload;
    Id country,queue;
};
static_assert(sizeof(Army)==0x28 && offsetof(Army,colony)==0x18 && offsetof(Army,starbase)==0x20);
static_assert(sizeof(Probe)==cmd::kSize && offsetof(Probe,country)==cmd::country && offsetof(Probe,queue)==cmd::queue);
struct Price {
    struct Storage { std::int64_t* data; int capacity,size; };
    struct Allocator { Addr vt; std::int64_t* data; int capacity; };
    Storage* holder;
    Storage storage;
    Allocator* allocator;
    Allocator local;
};
static_assert(offsetof(Price,storage)==8 && offsetof(Price,local)==0x20);
bool Profile(Addr base) {
    const auto vt=base+sdk::vt::CBuildableArmy;
    return Pointer(base+cmd::kVtableRva+8*8)==base+0xBDC3B0 &&
        Pointer(vt+9*8)==base+0xB1FDA0 && Pointer(vt+10*8)==base+0xB1FE60 &&
        Pointer(vt+11*8)==base+0xB1FFC0 && Pointer(vt+16*8)==base+0x46BE70 &&
        Pointer(base+0xBDC720)==0x8d4860ec83485540ULL;
}
int Legal(Addr base,const Probe& p,void* reason=nullptr) noexcept {
    using Check=bool(*)(const Probe*,void*);
    __try { return reinterpret_cast<Check>(base+0xBDC3B0)(&p,reason) ? 1 : 0; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
bool Measure(Addr base,const Probe& p,Price& out,std::int64_t& speed,std::int64_t& work) noexcept {
    using Cost=void(*)(const Probe*, Price*);
    using Metric=std::int64_t*(*)(const Army*,std::int64_t*,void*);
    __try {
        reinterpret_cast<Cost>(base+0xBDC720)(&p,&out);
        return reinterpret_cast<Metric>(base+0xB1FE60)(p.payload,&speed,nullptr)==&speed &&
            reinterpret_cast<Metric>(base+0xB1FFC0)(p.payload,&work,nullptr)==&work;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
void Quote(Addr base,const Probe& probe,J& row) {
    const auto legal=Legal(base,probe);
    if (legal<0) return;
    row["native_valid"]=legal==1;
    row["availability_state"]=legal?"available":"unavailable";
    row["unavailable_reason"]=legal?J(nullptr):J("native_validation_rejected");
    if (!legal) {
        if(engine::semantic_detail::Profile(base)){
            choice_message::Buffer reason(base);
            if(Legal(base,probe,&reason.data)==0){
                auto text=reason.text();
                if(!text.empty())row["native_explanation"]=std::move(text);
            }
        }
        return;
    }
    List resources;
    if (!Catalog(base,sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance,resources)) return;
    const int n=static_cast<int>(resources.n);
    std::vector<std::int64_t> values(n);
    Price price{};
    price.holder=&price.storage;
    price.storage={values.data(),n,n};
    price.allocator=&price.local;
    price.local={base+0x25366A0,values.data(),n};
    std::int64_t speed{},work{};
    if (!Measure(base,probe,price,speed,work) || price.holder!=&price.storage ||
        price.storage.data!=values.data() || price.storage.size!=n) return;
    if (work>0 && speed>0) row["estimated_days"]=std::ceil(double(work)/double(speed));
    J cost=J::object(),raw=J::object();
    for (Id i=0;i<resources.n;++i) if (values[i]) {
        const auto key=engine::DefinitionKey(Pointer(resources.data+i*8));
        if (key.empty() || cost.contains(key)) return;
        cost[key]=values[i]/scale;
        raw[key]=std::to_string(values[i]);
    }
    row["effective_cost"]=std::move(cost);
    row["cost_raw"]=std::move(raw);
}

J Queue(Addr base,const construction::Planet& p,Id id,Addr queue,Id offset,Id limit) {
    List items;
    if (!queue || !Array(queue+cq::items,rt::CPdxArray_data,rt::CPdxArray_count,items)) return nullptr;
    J rows=J::array();
    std::set<Id> seen;
    bool complete=true;
    for (Id i=0;i<items.n;++i) {
        Id ref{};
        if (!Read(items.data+i*4,ref) || ref==InvalidId || !seen.insert(ref).second) return nullptr;
        if (i<offset || rows.size()>=limit) continue;
        const auto item=Resolve(base,sdk::db::CConstructionQueueItem,8,ref);
        const auto build=item ? Pointer(item+qi::back) : 0;
        Id backlink{},payer{},colony{},species{};
        if (!item || !Read(item+qi::queue,backlink) || backlink!=id ||
            !Read(item+qi::paying_country,payer) || (payer!=InvalidId && payer!=p.country_id) ||
            !build || Pointer(build)!=base+sdk::vt::CBuildableArmy ||
            !Read(build+0x18,colony) || colony!=p.colony_id || !Read(build+0x10,species)) {
            rows.push_back({{"index",i},{"reason","army_queue_item_unverified"}});
            complete=false;
            continue;
        }
        auto key=engine::DefinitionKey(Pointer(build+8));
        if (key.empty()) complete=false;
        rows.push_back({{"index",i},{"queue_item_id",ref},{"army_type",key.empty()?J(nullptr):J(key)},
            {"species_id",species==InvalidId?J(nullptr):J(species)},{"work_done",Fixed(item+qi::progress)},
            {"work_required",Fixed(item+qi::progress_needed)}});
    }
    const auto next=offset+rows.size();
    return {{"items",rows},{"offset",offset},{"total_count",items.n},{"returned_count",rows.size()},
        {"has_more",next<items.n},{"next_offset",next<items.n?J(next):J(nullptr)},{"page_complete",complete}};
}
} // namespace

static J Menu(Addr base, Id country, const J& params,bool paired) {
    if (!params.is_object() || !params.contains("planet_id") || !ValidId(params.at("planet_id")))
        return Failure("invalid_request");
    for (const auto& [k,v]:params.items()) {
        if (k=="offset" || k=="species_id" || k=="planet_id") { if (!ValidId(v)) return Failure("invalid_request"); }
        else if (k=="limit") { if (!ValidId(v) || v<1 || v>100) return Failure("invalid_request"); }
        else if (k=="detail"||k=="residents_only") { if (!v.is_boolean()) return Failure("invalid_request"); }
        else if (k=="army_type") {
            if (!v.is_string() || v=="" || v.get_ref<const std::string&>().size()>4096 ||
                v.get_ref<const std::string&>().find('\0')!=std::string::npos) return Failure("invalid_request");
        } else return Failure("invalid_request");
    }
    const auto target=construction::ResolvePlanet(base,country,params.at("planet_id").get<Id>());
    const auto& p=target.target;
    Id owner{};
    if (!target.reason.empty() || !p.planet || !Read(p.planet+ent::CPlanet::owner,owner) || owner!=country ||
        !authority::Actor(base,country,p.country)) return Failure("owned_planet_required");
    const auto idler=Pointer(base+sdk::glob::g_CurrentInGameIdler);
    std::uint8_t mp{},busy{};
    Addr loading{};
    if (!idler || !Read(idler+rt::CGameIdler_is_multiplayer,mp) || mp!=static_cast<std::uint8_t>(paired) ||
        !Read(base+sdk::glob::s_pLoadGameProgress,loading) || loading ||
        !Read(idler+rt::CInGameIdler_busy,busy) || busy) return Failure(paired?"multiplayer_frame_required":"singleplayer_frame_required");

    const auto offset=params.value("offset",0u), limit=params.value("limit",12u);
    const auto selected=params.value("army_type","");
    const auto species=params.value("species_id",InvalidId);
    const bool detail=params.value("detail",!selected.empty());
    List pops;
    std::set<Id> residents;
    bool pops_ok=Array(p.colony+0x10E0,rt::CPdxArray_data,rt::CPdxArray_count,pops);
    if (pops_ok) for (Id i=0;i<pops.n;++i) {
        Id n{},id{};
        if (!Read(pops.data+12*i,n)) { pops_ok=false;continue; }
        if(!n)continue;
        if (!Read(pops.data+12*i+8,id)||id==InvalidId||
            !Resolve(base,sdk::db::CSpecies,rt::CSpecies_id,id)) { pops_ok=false; continue; }
        residents.insert(id);
    }
    List after;
    if(!Array(p.colony+0x10E0,rt::CPdxArray_data,rt::CPdxArray_count,after)||after.n!=pops.n||after.data!=pops.data||
       !Read(p.planet+ent::CPlanet::owner,owner)||owner!=country||!authority::Actor(base,country,p.country))
        return Failure("resident_roster_or_authority_changed");
    if(params.value("residents_only",false)){
        if(species!=InvalidId)return Failure("resident_page_cannot_filter_species");
        auto rows=J::array();
        std::size_t i{};
        for(const auto id:residents){
            if(i++<offset)continue;
            if(rows.size()>=limit)break;
            J option={{"planet_id",p.planet_id},{"species_id",id},{"resident_verified",true}};
            if(!selected.empty())option["army_type"]=selected;
            rows.push_back(std::move(option));
        }
        const auto next=offset+rows.size();
        return {{"residents_only",true},{"country_id",country},{"planet_id",p.planet_id},{"colony_id",p.colony_id},
            {"species_readback_complete",pops_ok},{"readback_complete",pops_ok},{"offset",offset},{"limit",limit},
            {"total_count",residents.size()},{"returned_count",rows.size()},{"has_more",next<residents.size()},
            {"next_offset",next<residents.size()?J(next):J(nullptr)},{"options",std::move(rows)}};
    }
    auto residentPage=J::array();
    for(const auto id:residents){if(residentPage.size()>=256)break;residentPage.push_back(id);}
    if (species!=InvalidId && !residents.contains(species)) return Failure("resident_species_unverified");
    Id qid=InvalidId;
    Addr queue{};
    if (Read(p.colony+ent::CColony::army_build_queue,qid)) {
        queue=Resolve(base,sdk::db::CConstructionQueue,rt::CConstructionQueue_id,qid);
        if (!queue || !Read(queue+cq::owner,owner) || owner!=country) queue=0;
    }
    const auto roster=Queue(base,p,qid,queue,offset,limit);
    if (!army_type::Verified(base)) return Failure("army_type_layout_unverified");
    List types;
    const bool typed=Catalog(base,sdk::glob::TGameDatabase_CArmyTypeDatabase_pInstance,types);
    bool complete=typed;
    std::map<std::string,Addr> menu;
    if (typed) for (Id i=0;i<types.n;++i) {
        const auto type=Pointer(types.data+i*8);
        auto key=engine::DefinitionKey(type);
        const auto candidate=army_type::Candidate(type);
        if (key.empty() || !candidate) { complete=false; continue; }
        if (!selected.empty() && key!=selected) continue;
        if (!*candidate) continue;
        if (!menu.try_emplace(std::move(key),type).second) complete=false;
    }
    J rows=J::array();
    const bool profile=Profile(base);
    const bool probe=profile && !roster.is_null() && species!=InvalidId;
    Id index{};
    for (const auto& [key,type]:menu) {
        if (index++<offset || rows.size()>=limit) continue;
        const auto name=engine::Localize(base,key);
        J row{{"army_type",key},{"internal_key",key},{"localized_name",name.empty()?J(nullptr):J(name)},
            {"species_id",species==InvalidId?J(nullptr):J(species)},{"base_build_days",Fixed(type+army_type::Days)},
            {"effective_cost",nullptr},{"estimated_days",nullptr},{"native_valid",nullptr},
            {"availability_state",species==InvalidId?"query_required":"unknown"},
            {"unavailable_reason",species==InvalidId?"specify_resident_species":roster.is_null()?"army_queue_unverified":
                !profile?"army_probe_profile_unavailable":"army_validation_unavailable"}};
        if (detail) {
            engine::Describe(base,key,row);
            row["base_multipliers"]={{"health",Fixed(type+army_type::Health)},{"morale",Fixed(type+army_type::Morale)},
                {"damage",Fixed(type+army_type::Damage)},{"morale_damage",Fixed(type+army_type::MoraleDamage)}};
        }
        if (probe) {
            const Army a{base+sdk::vt::CBuildableArmy,type,species,0,p.colony_id};
            Probe command{};
            command.vt=base+cmd::kVtableRva;
            command.payload=&a;
            command.country=country;
            command.queue=qid;
            Quote(base,command,row);
        }
        row["native_profile_ready"]=profile;
        row["runtime_verified"]=false;
        row["quote_available"]=row["effective_cost"].is_object();
        row["eligibility_checked"]=row["native_valid"].is_boolean();
        row["currently_available"]=row["availability"]=row["native_valid"];
        rows.push_back(std::move(row));
    }
    const auto next=offset+rows.size();
    return {{"country_id",country},{"planet_id",p.planet_id},{"colony_id",p.colony_id},
        {"army_queue_id",queue?J(qid):J(nullptr)},{"recruitment_queue",roster},
        {"resident_species_ids",std::move(residentPage)},{"resident_species_count",residents.size()},
        {"resident_species_ids_truncated",residents.size()>256},{"species_readback_complete",pops_ok},{"catalog_complete",complete},
        {"readback_complete",complete && pops_ok && !roster.is_null() && roster.value("page_complete",false)},
        {"native_probe_supported",profile},{"type_layout_verified",true},{"quote_only",true},{"mp_supported",false},
        {"total_count",menu.size()},{"returned_count",rows.size()},{"offset",offset},{"limit",limit},
        {"has_more",next<menu.size()},{"next_offset",next<menu.size()?J(next):J(nullptr)},{"options",std::move(rows)}};
}
J Options(Addr b,Id c,const J& p){return Menu(b,c,p,false);}
J MultiplayerOptions(Addr b,Id c,const J& p){return Menu(b,c,p,true);}
} // namespace ai_player::recruit
