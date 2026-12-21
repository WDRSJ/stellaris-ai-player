#include "domains/event_source.hpp"
#include "core/authority.hpp"
#include "core/native_event_scope.hpp"
#include "domains/situation_log.hpp"
#include <cstring>
#include <vector>

namespace ai_player::event_source {
const char* SubjectKind(std::uint64_t kind)noexcept{
    switch(kind){
        case native_scope::Country:return "country";
        case native_scope::Situation:return "situation";
        case native_scope::System:return "system";
        case native_scope::Sector:return "sector";
        case native_scope::Species:return "species";
        case native_scope::Megastructure:return "megastructure";
        case native_scope::Starbase:return "starbase";
        case native_scope::Planet:return "planet";
        case native_scope::Colony:return "colony";
        case native_scope::Fleet:return "fleet";
        case native_scope::Ship:return "ship";
        case native_scope::Leader:return "leader";
        case native_scope::Army:return "army";
        default:return "unresolved";
    }
}
namespace {
namespace rt=sdk::rt;
namespace glob=sdk::glob;
namespace state=sdk::ent::CGameState;
namespace instance=sdk::ent::COpenPlayerEvent;
using engine::Pointer;
using Byte=std::uint8_t;
constexpr Ptr OpenTable=0x2528DD0, ScopeTable=0x255DDB8, DefinitionDb=0x3357AF8;
constexpr Id MaxId=0x7fffffff, CountryScope=4;
constexpr Ptr OpenData=0x180, HistoryData=state::open_player_event_selection_history+0x10;
static_assert(state::player_event==OpenData+12 && HistoryData==0x1A0);
static_assert(instance::scope==0x10 && instance::country==0x184 && instance::id==0x180);

struct Array {
    Ptr data{};
    Id count{};
    bool operator==(const Array&) const = default;
};
bool LoadArray(Ptr at,Id limit,Array& out) noexcept {
    return engine::Read(at,out.data) && engine::Read(at+12,out.count) &&
        out.count<=limit && (!out.count || out.data);
}
bool UniqueReference(Ptr at,Id wanted)noexcept{
    Array before,after;
    if(wanted==engine::InvalidId||!LoadArray(at,65536,before))return false;
    unsigned hits{};
    for(Id i=0;i<before.count;++i){
        Id id{};
        if(!engine::Read(before.data+i*sizeof(Id),id))return false;
        if(id==wanted&&++hits>1)return false;
    }
    return hits==1&&LoadArray(at,65536,after)&&before==after;
}
struct View {
    Ptr game{},actor{},idler{};
    Id last{},now{};
    Array instances,history;
    bool operator==(const View&) const = default;
};
bool Snapshot(Ptr base,Id country,View& v,bool mp=false) noexcept {
    Ptr loading{};
    Byte multiplayer{};
    v.game=Pointer(base+glob::g_CurrentGameState);
    v.idler=Pointer(base+glob::g_CurrentInGameIdler);
    if (!v.game || !v.idler || !engine::Read(base+glob::s_pLoadGameProgress,loading) || loading ||
        !engine::Read(v.idler+rt::CGameIdler_is_multiplayer,multiplayer) || multiplayer!=static_cast<Byte>(mp)) return false;
    v.actor=engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,country);
    if (!authority::Actor(base,country,v.actor) || !engine::Read(v.game+state::last_event_id,v.last) ||
        !engine::Read(v.game+rt::CGameState_date_hours,v.now) || v.now>MaxId ||
        !LoadArray(v.game+OpenData,16384,v.instances) || !LoadArray(v.game+HistoryData,SelectionHistoryLimit,v.history)) return false;
    // 2DC011 initializes to zero. 52C48C, 9F650A and E7D988 increment
    // before insertion. Never adopt an empty sentinel as a future high-water mark.
    if (v.last==engine::InvalidId && !v.instances.count && !v.history.count) v.last=0;
    return v.last<=MaxId;
}
bool Header(Ptr base,const View& v,Id i,Ptr& object,Id& id) noexcept {
    object=Pointer(v.instances.data+sizeof(Ptr)*i);
    return object && Pointer(object)==base+OpenTable && engine::Read(object+instance::id,id) && id && id<=v.last;
}
bool HistoryId(const View& v,Id i,Id& id) noexcept {
    // AAC88C..AAC8BB compares the *instance*, not the numeric script definition.
    return engine::Read(v.history.data+i*0x18+8,id) && id && id<=v.last;
}

// AAD388..AAD3CC resolves the command's definition number via two arrays.
// Both the handle and its current pointee must agree with the open instance.
bool BoundDefinition(Ptr base,Id id,Ptr handle,Ptr event) noexcept {
    Array buckets,entries;
    const Ptr db=Pointer(base+DefinitionDb);
    const Id bucket=id/100000,index=id%100000;
    return db && id<=MaxId && LoadArray(db+0x98,MaxId/100000+1,buckets) && bucket<buckets.count &&
        LoadArray(buckets.data+bucket*0x18+8,100000,entries) && index<entries.count &&
        Pointer(entries.data+index*sizeof(Ptr))==handle && Pointer(handle)==event;
}

// 42B114 -> 4275B0 resolves country scopes. 42D060..87 clears the
// reference field when the copy contains a direct local object pointer.
bool Country(Ptr base,Ptr scope,Ptr actor,Id country) noexcept {
    Ptr local{};
    Id id{};
    std::uint64_t type{};
    return Pointer(scope)==base+ScopeTable && engine::Read(scope+rt::CEventScope_type,type) &&
        type==CountryScope && engine::Read(scope+rt::CEventScope_id,id) &&
        engine::Read(scope+rt::CEventScope_local,local) && (local ? local==actor && !id : id==country);
}
// 42736A, 4276BA, 4277AA and 4287FD resolve the same typed reference
// layout. A local scope has its id cleared by the engine. Recover the
// full reference from the local object and require the database backlink.
// These checks also run from the AI worker, without UI, locks or allocation.
bool Object(Ptr base,Ptr scope,Ptr actor,Id country,Subject& subject)noexcept{
    namespace ent=sdk::ent;
    namespace db=sdk::db;
    Ptr local{};
    if(!scope||Pointer(scope)!=base+ScopeTable||!engine::Read(scope+rt::CEventScope_type,subject.kind)||
       !engine::Read(scope+rt::CEventScope_id,subject.id)||!engine::Read(scope+rt::CEventScope_local,local)||
       (local&&subject.id))return false;
    if(subject.kind==CountryScope){
        if(!Country(base,scope,actor,country))return false;
        subject.id=country;return true;
    }
    const auto resolve=[&](Ptr table,std::ptrdiff_t offset)->Ptr{
        if(local&&!engine::Read(local+offset,subject.id))return 0;
        if(subject.id==engine::InvalidId)return 0;
        const auto object=engine::Resolve(base,table,offset,subject.id);
        return (!local||object==local)?object:0;
    };
    const auto owned=[&](Ptr instance,std::ptrdiff_t offset){
        Id owner{};
        return instance&&engine::Read(instance+offset,owner)&&owner==country;
    };
    switch(subject.kind){
    case native_scope::Situation:{
        const auto object=resolve(db::CSituation,rt::CSituation_id);
        return object&&situation_log::Active(base,country,subject.id,object);
    }
    case native_scope::System:
        return owned(resolve(db::CGalacticObject,rt::CGalacticObject_id),rt::CGalacticObject_owner);
    case native_scope::Sector:
        return owned(resolve(db::CSector,rt::CSector_id),ent::CSector::owner);
    case native_scope::Species:
        return resolve(db::CSpecies,rt::CSpecies_id)&&
            UniqueReference(actor+ent::CCountry::owned_species_refs+rt::CPdxArray_data,subject.id);
    case native_scope::Megastructure:{
        const auto object=resolve(db::CMegaStructure,rt::CMegaStructure_id);
        Byte killed{};
        return owned(object,ent::CMegaStructure::owner)&&
            engine::Read(object+ent::CMegaStructure::killed,killed)&&!killed;
    }
    case native_scope::Starbase:{
        // 970DDE -> 8B4490 -> 8B0520 resolves the station ship and fleet.
        // Contested control does not establish exclusive ownership.
        const auto station=resolve(db::CStarbase,rt::CStarbase_id);
        Id ship{},fleet{};
        if(!station||!Pointer(station+ent::CStarbase::level)||!engine::Read(station+ent::CStarbase::station,ship))return false;
        const auto object=engine::Resolve(base,db::CShip,rt::CShip_id,ship);
        if(!object||!engine::Read(object+ent::CShip::fleet,fleet)||!authority::OwnFleet(base,country,fleet))return false;
        const auto parent=engine::Resolve(base,db::CFleet,rt::CFleet_id,fleet);
        return parent&&UniqueReference(parent+ent::CFleet::ships,ship);
    }
    case native_scope::Planet:return owned(resolve(db::CPlanet,rt::CPlanet_id),ent::CPlanet::owner);
    case native_scope::Colony:{
        const auto object=resolve(db::CColony,rt::CColony_id);
        const auto at=actor+ent::CCountry::owned_planets+rt::CPdxArray_data;
        return object&&UniqueReference(at,subject.id);
    }
    case native_scope::Fleet:return resolve(db::CFleet,rt::CFleet_id)&&authority::OwnFleet(base,country,subject.id);
    case native_scope::Ship:{
        const auto ship=resolve(db::CShip,rt::CShip_id);
        if(!ship||!engine::Read(ship+ent::CShip::fleet,subject.fleet)||
           !authority::OwnFleet(base,country,subject.fleet))return false;
        const auto fleet=engine::Resolve(base,db::CFleet,rt::CFleet_id,subject.fleet);
        return fleet&&UniqueReference(fleet+ent::CFleet::ships,subject.id);
    }
    case native_scope::Leader:return owned(resolve(db::CLeader,rt::CLeader_id),ent::CLeader::country);
    case native_scope::Army:{
        const auto army=resolve(db::CArmy,rt::CArmy_id);
        Byte alive{};
        return owned(army,ent::CArmy::owner)&&engine::Read(army+ent::CArmy::alive,alive)&&alive==1;
    }
    default:return false;
    }
}
bool ScopeMatches(Ptr base,Ptr scope,Ptr actor,Id country,Subject& subject) noexcept {
    if (!Object(base,scope,actor,country,subject))return false;
    const auto root=Pointer(scope+rt::CEventScope_root);
    if(!root)return false;
    if(root!=scope&&!Country(base,root,actor,country)){
        Subject other;
        if(!Object(base,root,actor,country,other)||other!=subject)return false;
    }
    for (const auto offset:{rt::CEventScope_from,rt::CEventScope_prev})
        if (Pointer(Pointer(scope+offset))!=base+ScopeTable) return false;
    return true;
}
enum class Status { Error, Excluded, UnresolvedSubject, UnaddressableOptions, Metadata, Candidate };
struct Candidate {
    Id definition{},date{};
    Ptr event{};
    char key[512]{};
    std::size_t length{};
    bool timed{},special{};
    Id dialog{UINT32_MAX};
    Subject subject{};
};
Status Inspect(Ptr base,const View& v,Ptr object,Id country,Candidate& item) noexcept {
    Id owner{};
    if (!engine::Read(object+instance::country,owner)) return Status::Error;
    if (owner!=country) return Status::Excluded; // Do not follow a foreign handle or scope.
    Byte primary{},selected{};
    if (!engine::Read(object+instance::primary,primary) || !engine::Read(object+0x190,selected) ||
        primary>1 || selected>1) return Status::Error;
    if (!primary) return Status::Excluded;
    const Ptr handle=Pointer(object+instance::event);
    item.event=Pointer(handle);
    if (!handle || !item.event || !engine::Read(item.event+8,item.definition) ||
        !BoundDefinition(base,item.definition,handle,item.event) ||
        !engine::Read(object+instance::date,item.date) || item.date>MaxId) return Status::Error;
    std::uint64_t scopeType{};
    Byte expiry{};
    if (!engine::Read(item.event+0xB0,scopeType) ||
        !engine::Read(item.event+0x6A6,expiry) || expiry>1) return Status::Error;
    // 2F9D60..94 handles timed fallback. 9FC342..47 initializes the
    // scope type and default kind. Other paths need their own validation.
    item.timed=expiry!=0;
    if (expiry && item.date<=v.now) return Status::Excluded;
    const auto definition=Classify(item.event,[](Ptr at,auto& v){return engine::Read(at,v);});
    if(definition==Definition::unreadable)return Status::Error;
    if(definition==Definition::automatic)return Status::Excluded;
    item.special=definition==Definition::special;
    if (!ScopeMatches(base,object+instance::scope,v.actor,country,item.subject)||item.subject.kind!=scopeType)
        return Status::UnresolvedSubject;
    if (selected && !DialogSelected(object,item.event,item.dialog,[](Ptr at,auto& v){return engine::Read(at,v);}))
        return Status::Excluded;
    Array options;
    if (!LoadArray(item.event+rt::CEvent_options+rt::CPdxArray_data,512,options)) return Status::Error;
    for (Id j=0;j<options.count&&options.count<=64;++j)
        if (!Pointer(options.data+j*0x10)) return Status::Error;
    engine::PdxString key{};
    if (!engine::Read(item.event+0x20,key) || !key.size || key.size>sizeof item.key ||
        key.size>key.capacity) return Status::Error;
    item.length=static_cast<std::size_t>(key.size);
    if (key.capacity<sizeof key.inline_text) std::memcpy(item.key,key.inline_text,item.length);
    else if (!engine::Copy(item.key,key.heap_text,item.length)) return Status::Error;
    for (std::size_t i=0;i<item.length;++i)
        if (static_cast<Byte>(item.key[i])<32 || item.key[i]==127) return Status::Error;
    if(!options.count)return Status::Metadata;
    return options.count<=64?Status::Candidate:Status::UnaddressableOptions;
}

bool Gather(Ptr base,Id country,const View& v,Page& page,const std::set<Id>* tracked) {
    page.last_id=v.last;
    page.now=v.now;
    std::vector<std::pair<Id,Ptr>> owned;
    std::set<Id> wanted;
    if(tracked)wanted=*tracked;
    for (Id i=0;i<v.instances.count;++i) {
        Ptr object{};
        Id id{},owner{};
        if (!Header(base,v,i,object,id) || !page.present.insert(id).second||
            !engine::Read(object+instance::country,owner)) return false;
        if(owner!=country)continue;
        wanted.insert(id);
        owned.emplace_back(id,object);
    }
    // 0xAAC88C..0xAAC8EB and 0xA1CC28..0xA1CD3A append to a persistent
    // selection table shared by all countries. A long campaign can exceed
    // the old 4096-entry limit. Check only ids until a known record matches.
    // Keep neither foreign choices nor a map of the entire campaign.
    if(!wanted.empty()){
        const auto low=*wanted.begin(),high=*wanted.rbegin();
        for (Id i=0;i<v.history.count;++i) {
            Id id{};
            if(!HistoryId(v,i,id))return false;
            if(id<low||id>high||!wanted.contains(id))continue;
            History h;
            const auto at=v.history.data+i*0x18;
            if (!engine::Read(at+12,h.human) || !engine::Read(at+16,h.option) ||
                !page.history.emplace(id,h).second) return false;
        }
    }
    for(const auto& [id,object]:owned){
        if (page.history.contains(id)) continue;
        Candidate item;
        const auto status=Inspect(base,v,object,country,item);
        if (status==Status::Error) return false;
        if (status==Status::Excluded) continue;
        if (status==Status::UnresolvedSubject){++page.unresolvedSubjects;continue;}
        if (status==Status::UnaddressableOptions)++page.unaddressableOptions;
        Row row{id,country,item.definition,item.date,object,item.event,object+instance::scope,true,
            std::string(item.key,item.length),item.timed,item.special,item.dialog};
        row.subject=item.subject;
        if (!engine::IsUtf8(row.key)) return false;
        auto& target=status==Status::Candidate?page.open:page.metadata;
        target.emplace(id,std::move(row));
    }
    return true;
}
bool Match(Ptr base,const View& v,const Row& row) noexcept {
    for (Id i=0;i<v.history.count;++i) {
        Id id{};
        if (!HistoryId(v,i,id) || id==row.id) return false;
    }
    bool found=false;
    for (Id i=0;i<v.instances.count;++i) {
        Ptr object{};
        Id id{};
        if (!Header(base,v,i,object,id)) return false;
        if (id!=row.id && row.open!=object) continue;
        if (id!=row.id || row.open!=object || found) return false;
        found=true;
    }
    Candidate item;
    return found && Inspect(base,v,row.open,row.country,item)==Status::Candidate && item.subject==row.subject &&
        item.dialog==row.dialog && item.special==row.special && item.timed==row.timed && item.event==row.event && item.definition==row.definition && item.date==row.date &&
        item.length==row.key.size() && !std::memcmp(item.key,row.key.data(),item.length);
}
}

bool Profile(Ptr b) noexcept {
    return b && Pointer(b+0xCCA102)==0x4800000180B88B48ULL && Pointer(b+0xCCA109)==0x480000018C806348ULL &&
        Pointer(b+0xCD9355)==0x0000018424848B45ULL && Pointer(b+0xCD9483)==0x00018C2484B60F41ULL &&
        Pointer(b+0x30A0B4)==0x480221ED15058D48ULL && Pointer(b+0x30A104)==0x4C000000019086C6ULL &&
        Pointer(b+0x9F974A)==0x89010000019081C6ULL && Pointer(b+0x2F9D72)==0x2B7F000001888139ULL &&
        Pointer(b+0x2F9D86)==0x7400000006A6B880ULL && Pointer(b+0xAAC88C)==0x45000001AC9A634DULL &&
        Pointer(b+0xAAC89A)==0x48000001A0828B49ULL && Pointer(b+0xAAC8B3)==0x7CCB3B4918C08348ULL &&
        Pointer(b+0x52C48C)==0xB88B0000017080FFULL && Pointer(b+0xAAD388)==0x41028AA7690D8B4CULL &&
        Pointer(b+0x4299A5)==0x480213440C058D48ULL && Pointer(b+0x4275CA)==0x8B09750408798348ULL &&
        Pointer(b+0x52A03A)==0x0F00000006AFBE80ULL && Pointer(b+0x9FC342)==0x087989FF33118948ULL;
}
static std::optional<Page> ReadPage(Ptr base,Id country,bool mp,const std::set<Id>* tracked=nullptr) {
    View v,check;
    Page first,second;
    if (!Profile(base) || !Snapshot(base,country,v,mp) || !Gather(base,country,v,first,tracked) ||
        !Snapshot(base,country,check,mp) || check!=v || !Gather(base,country,v,second,tracked) || first!=second ||
        !Snapshot(base,country,check,mp) || check!=v) return std::nullopt;
    return first;
}
std::optional<Page> Read(Ptr b,Id c){return ReadPage(b,c,false);}
std::optional<Page> ReadTracked(Ptr b,Id c,const std::set<Id>& tracked){return ReadPage(b,c,false,&tracked);}
std::optional<Page> ReadMultiplayer(Ptr b,Id c){return ReadPage(b,c,true);}
bool OwnedSubject(Ptr base,Ptr scope,Id country,bool mp,Subject& result) noexcept {
    View v,check;
    Subject first,second;
    if(!scope||!Profile(base)||!Snapshot(base,country,v,mp)||
       !ScopeMatches(base,scope,v.actor,country,first)||!Snapshot(base,country,check,mp)||v!=check||
       !ScopeMatches(base,scope,v.actor,country,second)||first!=second)return false;
    result=first;return true;
}
bool CopiedSubject(Ptr base,Ptr scope,const Row& row,bool multiplayer)noexcept{
    Subject actual;
    return OwnedSubject(base,scope,row.country,multiplayer,actual)&&actual==row.subject;
}
static bool VerifiedScope(Ptr base,Ptr scope,Id country,bool mp) noexcept {
    Subject subject;
    return OwnedSubject(base,scope,country,mp,subject)&&subject.kind==CountryScope&&subject.id==country;
}
bool CountryScopeMatches(Ptr b,Ptr s,Id c) noexcept {return VerifiedScope(b,s,c,false);}
bool MultiplayerScope(Ptr b,Ptr s,Id c) noexcept {return VerifiedScope(b,s,c,true);}
static bool VerifyRow(Ptr base,const Row& row,bool mp) noexcept {
    View v,check;
    return row.primary && row.id && row.open && row.scope==row.open+instance::scope &&
        Profile(base) && Snapshot(base,row.country,v,mp) && Match(base,v,row) &&
        Snapshot(base,row.country,check,mp) && check==v && Match(base,v,row) &&
        Snapshot(base,row.country,check,mp) && check==v;
}
bool Recheck(Ptr b,const Row& r) noexcept {return VerifyRow(b,r,false);}
bool MultiplayerRecheck(Ptr b,const Row& r) noexcept {return VerifyRow(b,r,true);}
std::optional<Row> First(Ptr b,Id c,Ptr object,Id& now) {
    View v,end;
    Id id{}; Candidate item;
    if(!object || !Profile(b) || !Snapshot(b,c,v) || Pointer(object)!=b+OpenTable ||
       !engine::Read(object+instance::id,id) || !id || id>v.last ||
       Inspect(b,v,object,c,item)!=Status::Candidate) return {};
    Row row{id,c,item.definition,item.date,object,item.event,object+instance::scope,true,
        std::string(item.key,item.length),item.timed,item.special,item.dialog};
    row.subject=item.subject;
    if(!engine::IsUtf8(row.key) || !Recheck(b,row) || !Snapshot(b,c,end) || end!=v) return {};
    now=v.now;
    return row;
}
}
