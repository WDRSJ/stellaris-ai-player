#include "domains/archaeology.hpp"
#include "domains/archive_choice.hpp"

#include "core/authority.hpp"
#include "core/p0_effects.hpp"
#include "domains/choice_message.hpp"
#include "domains/event_execution.hpp"
#include "domains/event_options.hpp"
#include "domains/space.hpp"

#include <algorithm>
#include <array>
#include <iterator>
#include <map>
#include <mutex>
#include <optional>
#include <utility>
#include <vector>

namespace ai_player::archaeology {
namespace {
using J=nlohmann::json;
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using engine::InvalidId;
using engine::Pointer;
using engine::Resolve;
namespace layout=sdk::ent::CArchaeologicalSite;
namespace cmd=sdk::cmd::excavate_archaeological_site_fleet_order_command;
namespace siteEvent=sdk::ent::SSiteEventData;
namespace openEvent=sdk::ent::COpenPlayerEvent;
namespace archive=sdk::cmd::set_site_event_expired_command;
namespace choose=sdk::cmd::select_event_option;

// The 4.6.2 command identified by Yidhar/stellaris-mcp GalaxyManager::ExcavateSite
// (MIT) constructs a CExcavateArchaeologicalSiteFleetOrder with exact site and
// fleet refs. The engine validates both the site chapter and the fleet scope.
constexpr Ptr Validate=0xb5e8b0,Execute=0xb5e760,Destroy=0x1caf90;
constexpr Ptr DigOrderTable=0x25c60f8;
constexpr Id DigOrderToken=0x3d79;
constexpr auto QueueMode=cmd::queue;
static_assert(sdk::kExeTimestamp==0x6b12a621&&cmd::kSize==0x30&&cmd::fleet==0x20&&
    cmd::archaeological_site==0x24&&QueueMode==0x28);

bool Profile(Ptr image) noexcept {
    const auto vtable=image+cmd::kVtableRva;
    return image&&Pointer(vtable)==image+Destroy&&Pointer(vtable+8*sizeof(Ptr))==image+Validate&&
        Pointer(vtable+9*sizeof(Ptr))==image+Execute&&Pointer(image+cmd::kFactoryRva)==0x000030b928ec8348ULL&&
        Pointer(image+Validate)==0x74894808245c8948ULL&&m56::effects::entry(image,Execute,0x83485710245c8948ULL);
}

Id Ref(const J& value) {
    return value.is_number_integer()&&value>=0&&value<InvalidId?value.get<Id>():InvalidId;
}

Id Param(const J& params,const char* key) { return params.contains(key)?Ref(params.at(key)):InvalidId; }

J Ref(Id id) { return id==InvalidId?J(nullptr):J(id); }

Ptr Country(Ptr image,Id id) noexcept {
    const auto actor=Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,id);
    return authority::Actor(image,id,actor)?actor:0;
}

Ptr ResolveSite(Ptr image,Id site) noexcept {
    return Resolve(image,sdk::db::CArchaeologicalSite,sdk::rt::CArchaeologicalSite_id,site);
}

bool Visible(Ptr site,Id country) noexcept {
    if(!site||country==InvalidId)return false;
    const auto data=Pointer(site+layout::visible_to+8);
    Id count{},after{};
    if(!engine::Read(site+layout::visible_to+0x14,count)||!count||count>65536||!data)return false;
    bool found=false;
    for(Id i=0;i<count;++i){
        Id row{};
        if(!engine::Read(data+i*sizeof(Id),row))return false;
        if(row==country){found=true;break;}
    }
    return found&&Pointer(site+layout::visible_to+8)==data&&
        engine::Read(site+layout::visible_to+0x14,after)&&count==after;
}

struct Site {
    Ptr object{},definition{};
    Id locationType{InvalidId},locationId{InvalidId},excavator{InvalidId},excavatorCountry{InvalidId};
    std::int32_t chapter{},chapters{},clues{},difficulty{};
    std::int64_t days{};
    bool locked{};
};

std::optional<Site> ReadSite(Ptr image,Id country,Id id) noexcept {
    Site s;
    std::uint8_t lock{};
    s.object=ResolveSite(image,id);
    if(!Visible(s.object,country))return {};
    s.definition=Pointer(s.object+layout::type);
    if(!s.definition||!engine::Read(s.object+layout::location+8,s.locationType)||
        !engine::Read(s.object+layout::location+0xc,s.locationId)||
        !engine::Read(s.object+layout::excavator_fleet,s.excavator)||
        !engine::Read(s.object+layout::last_excavator_country,s.excavatorCountry)||
        !engine::Read(s.object+layout::index,s.chapter)||!engine::Read(s.definition+0x94,s.chapters)||
        !engine::Read(s.object+layout::clues,s.clues)||!engine::Read(s.object+layout::difficulty,s.difficulty)||
        !engine::Read(s.object+layout::days_left,s.days)||!engine::Read(s.object+layout::locked,lock)||
        lock>1||s.chapter<0||s.chapters<0)return {};
    s.locked=lock;
    return s;
}

Id LocationSystem(Ptr image,const Site& s) {
    using namespace sdk;
    using namespace sdk::ent;
    auto origin=[&](Ptr object,std::ptrdiff_t coord){
        Id id{};
        return object&&engine::Read(object+coord+CCelestialCoordinate::origin,id)?id:InvalidId;
    };
    switch(s.locationType){
        case 2:return origin(Resolve(image,db::CPlanet,rt::CPlanet_id,s.locationId),CPlanet::coordinate);
        case 3:return space::ReadFleetPosition(image,Resolve(image,db::CFleet,rt::CFleet_id,s.locationId)).system_id;
        case 4:return s.locationId;
        case 5:return origin(Resolve(image,db::CDebris,rt::CDebris_id,s.locationId),CDebris::coordinate);
        case 6:return origin(Resolve(image,db::CMegaStructure,rt::CMegaStructure_id,s.locationId),CMegaStructure::coordinate);
        case 7:return origin(Resolve(image,db::CNaturalWormhole,rt::CNaturalWormhole_id,s.locationId),CNaturalWormhole::coordinate);
        case 9:return origin(Resolve(image,db::CAstralRift,rt::CAstralRift_id,s.locationId),CAstralRift::coordinate);
        default:return InvalidId;
    }
}

// MIT reference: PaperMan-AWa486's Stellaris MCP PR #5. A site event is an
// inline history row, and only its live, same-country player event is pending.
J SiteChoices(Ptr image,Id country,const Site& site,bool details,const std::map<Id,Ptr>* indexed=nullptr) {
    namespace entry=sdk::ent::SSiteEventData;
    namespace opened=sdk::ent::COpenPlayerEvent;
    constexpr Ptr OpenTable=0x2528dd0;
    constexpr auto EntrySize=entry::player_event+sizeof(Id);
    static_assert(layout::events==0xb8&&EntrySize==0x1f8&&opened::scope==0x10&&opened::country==0x184);
    const auto state=Pointer(image+sdk::glob::g_CurrentGameState);
    const auto history=Pointer(site.object+layout::events),events=Pointer(state+0x180);
    Id historyCount{},eventCount{},countAfter{};
    if(!state||Pointer(image+0x8a56b0)!=0x74c9854808488b48ULL||
        !engine::Read(site.object+layout::events+12,historyCount)||historyCount>1024||(historyCount&&!history)||
        !engine::Read(state+0x18c,eventCount)||eventCount>16384||(eventCount&&!events))return nullptr;
    J items=J::array();
    for(Id n=0;n<historyCount;++n){
        const auto row=history+n*EntrySize;
        Id owner{},id{};
        std::uint8_t expired{};
        if(!engine::Read(row+entry::owner,owner))return nullptr;
        if(owner!=country)continue;
        if(!engine::Read(row+entry::expired,expired)||expired>1)return nullptr;
        // An archived history row may still have a live, unresolved player
        // choice. Require its exact open event and recover only via the ledger.
        if(!engine::Read(row+entry::player_event,id))return nullptr;
        if(!id||id>INT32_MAX)continue;
        const auto handle=Pointer(row+entry::event_id);
        if(!handle){if(expired)continue;return nullptr;}
        Ptr open{};
        if(indexed){
            const auto found=indexed->find(id);
            if(found==indexed->end())continue;
            open=found->second;
            Id instance{};
            if(!open||Pointer(open)!=image+OpenTable||!engine::Read(open+opened::id,instance)||instance!=id)return nullptr;
        }else for(Id i=0;i<eventCount;++i){
            const auto object=Pointer(events+i*sizeof(Ptr));
            Id instance{};
            if(!object||Pointer(object)!=image+OpenTable||!engine::Read(object+opened::id,instance))return nullptr;
            if(instance!=id)continue;
            if(open)return nullptr;
            open=object;
        }
        if(!open||(expired&&Pointer(open+opened::event)!=handle))continue;
        const auto definition=Pointer(handle);
        Id claimant{};
        std::uint8_t selected{},hidden{};
        if(!definition||!engine::Read(open+opened::country,claimant)||claimant!=country||
            Pointer(open+opened::event)!=handle||!engine::Read(open+0x190,selected)||selected>1||
            !engine::Read(definition+0x6af,hidden)||hidden>1)return nullptr;
        if(selected||hidden)continue;
        auto key=engine::String(definition+0x20);
        if(key.empty())return nullptr;
        J item={{"event_instance_id",id},{"script_key",std::move(key)},{"kind","archaeology"},{"native_archived",expired!=0}};
        std::int32_t stage{};
        if(engine::Read(row+entry::index,stage)&&stage>=0)item["site_chapter_index"]=stage;
        if(details&&!expired){
            auto options=event_options::SiteDetails(image,definition,open+opened::scope,0,64);
            item["options_available"]=options.is_object();
            if(options.is_object())item.update(std::move(options));
        }
        items.push_back(std::move(item));
    }
    if(Pointer(image+sdk::glob::g_CurrentGameState)!=state||Pointer(state+0x180)!=events||
        !engine::Read(state+0x18c,countAfter)||countAfter!=eventCount||Pointer(site.object+layout::events)!=history||
        !engine::Read(site.object+layout::events+12,countAfter)||countAfter!=historyCount)return nullptr;
    return items;
}

constexpr Ptr ArchiveRun=0x7992f0,ArchiveCheck=0x799340,ArchiveDestroy=0x799280;
constexpr Ptr ChooseRun=0xaac680,ChooseCheck=0xaad360,ChooseDestroy=0xaac630;
namespace astral { bool Profile(Ptr); }
bool ChoiceProfile(Ptr image,bool rift=false){
    const auto profile=[&](Ptr table,Ptr check,Ptr run,Ptr destroy){
        return Pointer(image+table)==image+destroy&&Pointer(image+table+0x40)==image+check&&
            Pointer(image+table+0x48)==image+run;
    };
    if(!image||!event_execution::Ready()||!(rift?event_options::RiftProfile(image):event_options::Profile(image))||
        !profile(choose::kVtableRva,ChooseCheck,ChooseRun,ChooseDestroy)||
        Pointer(image+choose::kFactoryRva)!=0xa0b920ec83485340ULL||
        Pointer(image+sdk::fn::CEventScope_Copy)!=0x6c894810245c8948ULL||
        Pointer(image+0x8a56b0)!=0x74c9854808488b48ULL||
        Pointer(image+0x8a56f2)!=0x8b4801080144c642ULL)return false;
    if(rift)return astral::Profile(image);
    return profile(archive::kVtableRva,ArchiveCheck,ArchiveRun,ArchiveDestroy)&&
        m56::effects::entry(image,ArchiveRun,0x4c02bc0e09158b48ULL)&&
        Pointer(image+archive::kFactoryRva)==0x000060b928ec8348ULL&&
        Pointer(image+0x7A26B4)==0x0000000F5840C748ULL&&Pointer(image+0x799334)==0x10C333E930418D4DULL&&
        Pointer(image+0x174302)==0x4CF08B4928698B48ULL&&
        Pointer(image+sdk::fn::CString_Assign)==0x6c894810245c8948ULL;
}

struct ChoiceRow {
    Ptr world{},site{},row{},open{},handle{},definition{};
    Id definitionId{};
    bool expired{},rift{};
    Ptr Scope() const {
        return rift?site+sdk::ent::CAstralRift::event+sdk::ent::SAstralRiftScopedEvent::scope:open+openEvent::scope;
    }
    bool operator==(const ChoiceRow&) const =default;
};

#include "astral_choice.inc"
std::optional<ChoiceRow> FindChoice(Ptr image,Id siteId,Id country,Id event,bool archived,bool rift=false){
    const auto site=rift?astral::Object(image,siteId):ResolveSite(image,siteId);
    const auto world=Pointer(image+sdk::glob::g_CurrentGameState);
    if(!world||!(rift?astral::Pending(site,country):Visible(site,country)))return {};
    const auto list=site+(rift?astral::obj::events:layout::events);
    const auto history=Pointer(list),opens=Pointer(world+0x180);
    Id historyCount{},openCount{},after{};
    if(!engine::Read(list+12,historyCount)||historyCount>(rift?65536u:1024u)||(historyCount&&!history)||
        !engine::Read(world+0x18c,openCount)||openCount>16384||(openCount&&!opens))return {};
    ChoiceRow result{world,site};
    for(Id n=0;n<openCount;++n){
        const auto object=Pointer(opens+n*sizeof(Ptr));
        Id id{};
        if(!object||Pointer(object)!=image+0x2528dd0||!engine::Read(object+openEvent::id,id))return {};
        if(id!=event)continue;
        Id owner{};
        std::uint8_t selected{};
        if(result.open||!engine::Read(object+openEvent::country,owner)||owner!=country||
            !engine::Read(object+0x190,selected)||selected)return {};
        result.open=object;
    }
    if(!result.open)return {};
    result.handle=Pointer(result.open+openEvent::event);
    result.definition=Pointer(result.handle);
    std::uint8_t hidden{};
    if(!result.handle||!result.definition||!engine::Read(result.definition+8,result.definitionId)||
        result.definitionId>INT32_MAX||!engine::Read(result.definition+0x6af,hidden)||hidden)return {};
    if(rift){
        result.rift=true;
        result.row=astral::Last(site,event,result.handle);
        if(!result.row||!SameScope(image,result.Scope(),result.open+openEvent::scope)||
           !SameScope(image,result.Scope(),result.row+astral::entry::scope)||Pointer(world+0x180)!=opens||
           !engine::Read(world+0x18c,after)||after!=openCount||Pointer(image+sdk::glob::g_CurrentGameState)!=world)return {};
        return result;
    }
    constexpr auto RowSize=siteEvent::player_event+sizeof(Id);
    for(Id n=0;n<historyCount;++n){
        const auto row=history+n*RowSize;
        if(Pointer(row+siteEvent::event_id)!=result.handle)continue;
        Id id{},owner{};
        std::uint8_t expired{};
        if(!engine::Read(row+siteEvent::player_event,id)||!engine::Read(row+siteEvent::owner,owner)||
            !engine::Read(row+siteEvent::expired,expired)||expired>1)return {};
        // The archive command advances the first unexpired row with this handle.
        // It does not select by country or player event id.
        if(!archived&&!expired&&(id!=event||owner!=country))return {};
        if(id!=event||owner!=country)continue;
        if(result.row||archived!=bool(expired))return {};
        result.row=row;
        result.expired=expired;
        if(!archived)break;
    }
    if(!result.row||Pointer(site+layout::events)!=history||
        !engine::Read(site+layout::events+12,after)||after!=historyCount||Pointer(world+0x180)!=opens||
        !engine::Read(world+0x18c,after)||after!=openCount||Pointer(image+sdk::glob::g_CurrentGameState)!=world)return {};
    return result;
}

std::mutex archiveMutex;
struct ArchivedChoice {
    Ptr world{},siteObject{},open{},handle{};
    Id country{},site{},event{},definition{},source{},sequence{};
    std::string text;
    bool rift{};
};
// The operation ledger admits at most 16,384 entries per world. Never
// rotate an unresolved proof out because a later site was archived.
std::vector<ArchivedChoice> archivedChoices;

std::optional<ChoiceRow> ConfirmedArchive(Ptr image,Id country,Id event,Id source,ArchivedChoice& proof){
    const auto world=Pointer(image+sdk::glob::g_CurrentGameState);
    ArchivedChoice found;
    {
        std::lock_guard lock(archiveMutex);
        for(const auto& row:archivedChoices){
            if(row.world!=world||row.country!=country||row.event!=event)continue;
            if(found.world)return {};
            found=row;
        }
    }
    if(!found.world||found.source!=source||!found.sequence||found.sequence==InvalidId)return {};
    auto exact=FindChoice(image,found.site,country,event,true,found.rift);
    if(!exact||exact->site!=found.siteObject||exact->open!=found.open||exact->handle!=found.handle||
        exact->definitionId!=found.definition)return {};
    if(!Recorded(*exact,found.text))return {};
    proof=std::move(found);
    return exact;
}


struct Command {
    Ptr image,value{};
    ~Command() noexcept {
        if(!value||Pointer(value)!=image+cmd::kVtableRva)return;
        __try { reinterpret_cast<void(*)(Ptr,unsigned)>(image+Destroy)(value,1); }
        __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    bool Open(Id fleet,Id site,bool append) noexcept {
        __try {
            value=reinterpret_cast<Ptr(*)()>(image+cmd::kFactoryRva)();
            if(!value||Pointer(value)!=image+cmd::kVtableRva)return false;
            *reinterpret_cast<Id*>(value+cmd::fleet)=fleet;
            *reinterpret_cast<Id*>(value+cmd::archaeological_site)=site;
            *reinterpret_cast<Id*>(value+QueueMode)=append?1:0;
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    int Check(void* details=nullptr) const noexcept {
        __try { return reinterpret_cast<bool(*)(Ptr,void*)>(image+Validate)(value,details)?1:0; }
        __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
    }
    bool Submit() const noexcept {
        __try { reinterpret_cast<void(*)(Ptr)>(image+Execute)(value); return true; }
        __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
};

J EnterState(Ptr image,Id country,Id siteId,const Site& s) {
    const auto location=LocationSystem(image,s);
    const auto key=engine::DefinitionKey(s.definition);
    auto name=engine::Localize(image,key);
    J row={{"site_id",siteId},{"definition_key",key},{"name",name.empty()?J(nullptr):J(std::move(name))},
        {"chapter",s.chapter},{"chapter_count",s.chapters},{"locked",s.locked},
        {"completed",s.chapter>=s.chapters},{"clues",s.clues},{"difficulty",s.difficulty},
        {"days_left_raw",std::to_string(s.days)},{"excavator_fleet_id",nullptr},
        {"system_id",location!=InvalidId&&space::ReadSurveyState(image,country,location).known?Ref(location):J(nullptr)}};
    if(s.locationType==2&&row.at("system_id").is_number_integer())row["planet_id"]=Ref(s.locationId);
    if(authority::OwnFleet(image,country,s.excavator))row["excavator_fleet_id"]=s.excavator;
    return row;
}

enum class Position {Unreadable,Absent,Queued,Active};

Position FindOrder(Ptr image,Ptr fleet,Id site,Id order) noexcept {
    const auto empty=Pointer(image+0x3358200);
    const auto active=Pointer(fleet+0x2c8);
    const auto data=Pointer(fleet+0x2d8);
    Id count{},after{};
    if(!empty||!active||!engine::Read(fleet+0x2e4,count)||count>100||(count&&!data))return Position::Unreadable;
    auto matches=[&](Ptr object){
        Id current{},token{},target{};
        return object!=empty&&Pointer(object)==image+DigOrderTable&&
            engine::Read(object+sdk::ent::CFleetOrder::order_id,current)&&current==order&&
            engine::Read(object+0x18,token)&&token==DigOrderToken&&engine::Read(object+0x28,target)&&target==site;
    };
    auto position=matches(active)?Position::Active:Position::Absent;
    for(Id i=0;i<count;++i){
        const auto object=Pointer(data+i*sizeof(Ptr));
        if(!object)return Position::Unreadable;
        if(matches(object)){
            if(position!=Position::Absent)return Position::Unreadable;
            position=Position::Queued;
        }
    }
    if(Pointer(fleet+0x2c8)!=active||Pointer(fleet+0x2d8)!=data||
        !engine::Read(fleet+0x2e4,after)||after!=count)return Position::Unreadable;
    return position;
}

struct DigWitness {
    Ptr world{},siteObject{},fleetObject{};
    Id site{},fleet{},order{},country{};
    std::uint64_t sequence{};
    bool complete{};
};
std::mutex digMutex;
std::array<DigWitness,256> digWitnesses{};
std::uint64_t digIndex{};

std::uint64_t NextDigWitness() {
    std::lock_guard lock(digMutex);
    return digIndex;
}

std::pair<bool,bool> DigOutcome(const DigWitness& target) {
    std::lock_guard lock(digMutex);
    std::pair<bool,bool> result{};
    for(const auto& row:digWitnesses){
        if(row.sequence<target.sequence||row.world!=target.world||row.siteObject!=target.siteObject||
           row.fleetObject!=target.fleetObject||row.site!=target.site||row.fleet!=target.fleet||
           row.order!=target.order||row.country!=target.country)continue;
        result.first=true;
        result.second|=row.complete;
    }
    return result;
}

#ifdef M56_PRODUCTION
constexpr Ptr SiteUpdate=0x8a2910;
using Update=void(*)(Ptr,Ptr);
Update originalUpdate{};
Ptr readbackImage{};
bool readbackInstalled{};

void OnSiteUpdate(Ptr site,Ptr manager) {
    const auto caller=reinterpret_cast<Ptr>(_ReturnAddress());
    const auto image=readbackImage;
    DigWitness row;
    std::int32_t chapter{},chapters{};
    std::int64_t days{};
    const auto definition=Pointer(site+layout::type);
    if((caller==image+0xa78123||caller==image+0xa7867a)&&definition&&
        engine::Read(site+sdk::rt::CArchaeologicalSite_id,row.site)&&row.site!=InvalidId&&
        engine::Read(site+layout::excavator_fleet,row.fleet)&&row.fleet!=InvalidId&&
        engine::Read(site+layout::last_excavator_country,row.country)&&row.country!=InvalidId&&
        engine::Read(site+layout::index,chapter)&&engine::Read(definition+0x94,chapters)&&chapter>=0&&chapter<chapters&&
        engine::Read(site+layout::days_left,days)){
        const auto fleet=Resolve(image,sdk::db::CFleet,sdk::rt::CFleet_id,row.fleet);
        const auto active=Pointer(fleet+0x2c8);
        Id owner{};
        if(ResolveSite(image,row.site)==site&&fleet&&engine::Read(fleet+0x448,owner)&&owner==row.country&&
            engine::Read(active+sdk::ent::CFleetOrder::order_id,row.order)&&row.order!=InvalidId&&
            FindOrder(image,fleet,row.site,row.order)==Position::Active){
            row.world=Pointer(image+sdk::glob::g_CurrentGameState);
            row.siteObject=site;
            row.fleetObject=fleet;
        }
    }
    originalUpdate(site,manager);
    std::int32_t after{};
    std::int64_t remaining{};
    if(!row.world||Pointer(image+sdk::glob::g_CurrentGameState)!=row.world||ResolveSite(image,row.site)!=site||
        Pointer(site+layout::type)!=definition||!engine::Read(site+layout::index,after)||
        !engine::Read(site+layout::days_left,remaining)||
        (after<=chapter&&(after!=chapter||remaining>=days)))return;
    row.complete=after>=chapters;
    std::lock_guard lock(digMutex);
    row.sequence=digIndex;
    digWitnesses[digIndex++%digWitnesses.size()]=row;
}
#endif

J Fail(const char* status,const char* reason) {
    return {{"status",status},{"reason",reason},{"submitted",false},{"action","excavate_site"},{"mp_supported",false}};
}
}

bool InstallReadback(Ptr image) noexcept {
#ifdef M56_PRODUCTION
    if(readbackInstalled)return readbackImage==image;
    if(!Profile(image)||Pointer(image+SiteUpdate)!=0x57565510245c8948ULL||
        Pointer(image+0xa7811e)!=0xb60f41ffe2a7ede8ULL||Pointer(image+0xa78675)!=0x8d4890ffe2a296e8ULL||
        Pointer(image+0x8a3490)!=0x000000ac24848b45ULL||Pointer(image+0x8a3603)!=0x000000ac2484c741ULL)return false;
    readbackImage=image;
    const auto target=reinterpret_cast<void*>(image+SiteUpdate);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&OnSiteUpdate),reinterpret_cast<void**>(&originalUpdate))!=MH_OK)return false;
    if(MH_EnableHook(target)!=MH_OK){MH_RemoveHook(target);return false;}
    readbackInstalled=true;
    return true;
#else
    return false;
#endif
}

void RemoveReadback() noexcept {
#ifdef M56_PRODUCTION
    if(!readbackInstalled)return;
    MH_DisableHook(reinterpret_cast<void*>(readbackImage+SiteUpdate));
    readbackInstalled=false;
#endif
}

bool ReadArgument(const J& parameters,const std::string& key,const J& value) {
    if(parameters.contains("astral_rifts"))return parameters.at("astral_rifts")==true&&
        ((key=="astral_rifts"&&value==true)||(key=="check_choices"&&value.is_boolean())||
            (key=="astral_rift_id"&&Ref(value)!=InvalidId));
    return parameters.contains("archaeological_sites")&&parameters.at("archaeological_sites")==true&&
        ((key=="archaeological_sites"&&value==true)||
            (key=="check_choices"&&value.is_boolean())||
            ((key=="site_id"||key=="science_fleet_id")&&Ref(value)!=InvalidId));
}

J Attention(Ptr image,Id country){
    const auto actor=Country(image,country),state=Pointer(image+sdk::glob::g_CurrentGameState);
    const auto table=engine::OpenReferenceTable(image,sdk::db::CArchaeologicalSite);
    if(!actor||!state||!table.slots||table.capacity>65536||Pointer(image+0x8a56b0)!=0x74c9854808488b48ULL)
        return nullptr;
    const auto events=Pointer(state+0x180);
    Id count{};
    if(!engine::Read(state+0x18c,count)||count>16384||(count&&!events))return nullptr;
    std::map<Id,Ptr> open;
    bool complete=true;
    for(Id i=0;i<count;++i){
        const auto object=Pointer(events+sizeof(Ptr)*i);
        Id owner{},id{};
        if(!object||Pointer(object)!=image+0x2528dd0||!engine::Read(object+openEvent::country,owner)){
            complete=false;continue;
        }
        if(owner!=country)continue;
        if(!engine::Read(object+openEvent::id,id)||!id||id>INT32_MAX||!open.emplace(id,object).second)
            return nullptr;
    }
    J choices=J::array();
    // Most turns have no event for this country. In that case there is
    // no need to walk sites or archived chapters at all.
    if(!open.empty())for(Id i=0;i<table.capacity;++i){
        const auto site=table.At(i);
        if(!site)continue;
        Id id{},n{};
        if(!engine::Read(site+sdk::rt::CArchaeologicalSite_id,id)||id==InvalidId||
           (id&sdk::rt::TPdxRef_index_mask)!=i||!engine::Read(site+layout::visible_to+0x14,n)||n>65536){
            complete=false;continue;
        }
        if(!n)continue;
        const auto data=Pointer(site+layout::visible_to+8);
        if(!data){complete=false;continue;}
        bool visible=false;
        for(Id j=0;j<n;++j){
            Id viewer{};
            if(!engine::Read(data+j*sizeof(Id),viewer)){complete=false;break;}
            if(viewer==country){visible=true;break;}
        }
        if(!visible)continue;
        Site source{};
        source.object=site;
        auto items=SiteChoices(image,country,source,false,&open);
        if(!items.is_array()){complete=false;continue;}
        if(ResolveSite(image,id)!=site||!Visible(site,country))return nullptr;
        for(auto& row:items){
            row["site_id"]=id;
            choices.push_back(std::move(row));
        }
    }
    Id after{};
    const auto end=engine::OpenReferenceTable(image,sdk::db::CArchaeologicalSite);
    if(end.slots!=table.slots||end.capacity!=table.capacity||Country(image,country)!=actor||
       Pointer(image+sdk::glob::g_CurrentGameState)!=state||Pointer(state+0x180)!=events||
       !engine::Read(state+0x18c,after)||count!=after)return nullptr;
    return {{"country_id",country},{"complete",complete},{"pending",std::move(choices)}};
}

// Only the exploring country can answer a pending stage. Keep this page
// separate from navigational rift discovery, which includes unvisited targets.
static J RiftPage(Ptr image,Id country,const J& parameters,Id offset,Id limit,bool solo,bool paired){
    const auto actor=Country(image,country);
    const auto table=engine::OpenReferenceTable(image,sdk::db::CAstralRift);
    if(!actor||!table.slots||table.capacity>1000000)return nullptr;
    const auto exact=Param(parameters,"astral_rift_id");
    const bool profile=PairedRiftProfile(image);
    const bool details=exact!=InvalidId||parameters.value("check_choices",false);
    J rows=J::array();
    Id visible{};
    auto visit=[&](Id id){
        namespace r=astral::obj;
        const auto object=astral::Object(image,id);
        if(!astral::Pending(object,country)||visible++<offset||rows.size()>=std::min(24u,limit))return;
        J row={{"astral_rift_id",id},{"rift_key",engine::DefinitionKey(Pointer(object+r::type))},
               {"name",engine::PersistentName(image,object+r::name)},{"pending_choices_available",false}};
        auto value=[&](const char* key,Ptr off){
            std::int32_t v{};
            if(engine::Read(object+off,v))row[key]=v;
        };
        value("difficulty",r::difficulty);
        value("clues",r::clues);
        value("last_roll",r::last_roll);
        Id event{},system{},fleet{};
        if(engine::Read(object+r::coordinate+sdk::ent::CCelestialCoordinate::origin,system)&&system!=InvalidId)
            row["system_id"]=system;
        if(engine::Read(object+r::explorer_fleet,fleet)&&authority::OwnFleet(image,country,fleet))row["fleet_id"]=fleet;
        if(engine::Read(object+r::event+astral::entry::player_event,event)&&event&&event<=INT32_MAX){
            const auto source=FindChoice(image,id,country,event,false,true);
            if(source){
                J item={{"event_instance_id",event},{"kind","astral_rift"},
                        {"script_key",engine::String(source->definition+0x20)},{"selection_available",false}};
                value("stage_index",r::event+astral::entry::index);
                if(details){
                    const auto legal=[&](Id option){
                        if(!profile)return false;
                        ChoiceCommand answer{image,choose::kVtableRva,choose::kFactoryRva,ChooseCheck,ChooseRun,ChooseDestroy};
                        return answer.Open()&&answer.FillSelection(*source,event,option,source->Scope())&&answer.Valid();
                    };
                    auto options=event_options::RiftDetails(image,source->definition,source->Scope(),0,64,legal);
                    item["options_available"]=options.is_object();
                    if(options.is_object()){
                        item["selection_available"]=(solo||paired)&&profile&&options.value("terminal_choice_count",0)>0;
                        if(paired&&item.at("selection_available")==true)item["site_stage"]="archive";
                        item.update(std::move(options));
                    }
                }
                if(FindChoice(image,id,country,event,false,true)==source){
                    row["pending_choices"]=J::array({std::move(item)});
                    row["pending_choices_available"]=true;
                }
            }
        }
        rows.push_back(std::move(row));
    };
    if(exact!=InvalidId)visit(exact);
    else for(Id i=0;i<table.capacity;++i){
        const auto object=table.At(i);
        Id id{};
        if(object&&engine::Read(object+sdk::rt::CAstralRift_id,id)&&id!=InvalidId&&(id&sdk::rt::TPdxRef_index_mask)==i)visit(id);
    }
    if(Country(image,country)!=actor)return nullptr;
    const auto next=offset+rows.size();
    return {{"country_id",country},{"astral_rifts",std::move(rows)},{"total_count",visible},
            {"offset",offset},{"next_offset",next<visible?J(next):J(nullptr)},
            {"singleplayer_write_available",solo&&profile},{"mp_supported",paired&&profile}};
}
J Page(Ptr image,Id country,const J& parameters,Id offset,Id limit,bool singlePlayer,bool pairedWrite,bool pairedChoice) {
    if(parameters.value("astral_rifts",false))return RiftPage(image,country,parameters,offset,limit,singlePlayer,pairedChoice);
    const auto actor=Country(image,country);
    const auto table=engine::OpenReferenceTable(image,sdk::db::CArchaeologicalSite);
    if(!actor||!table.slots||table.capacity>1000000||parameters.contains("project_id")||parameters.value("projects",false))return nullptr;
    const auto exact=Param(parameters,"site_id"),fleet=Param(parameters,"science_fleet_id");
    const auto profile=Profile(image);
    const bool ownedFleet=fleet!=InvalidId&&authority::OwnFleet(image,country,fleet);
    J rows=J::array();
    Id visible{};
    auto entry=[&](Id id){
        const auto s=ReadSite(image,country,id);
        if(!s||visible++<offset||rows.size()>=std::min(limit,24u))return;
        auto row=EnterState(image,country,id,*s);
        auto choices=SiteChoices(image,country,*s,exact!=InvalidId||parameters.value("check_choices",false));
        if(choices.is_array())for(auto& choice:choices){
            if(choice.value("native_archived",false)){
                choice["selection_available"]=false;
                choice["selection_kind"]="original_operation_only";
                continue;
            }
            choice["selection_available"]=(singlePlayer||pairedChoice)&&choice.value("options_available",false)&&ChoiceProfile(image)&&
                FindChoice(image,id,country,choice.at("event_instance_id").get<Id>(),false).has_value();
            if(pairedChoice&&choice.at("selection_available")==true)choice["site_stage"]="archive";
        }
        row["pending_choices_available"]=choices.is_array();
        row["pending_choices"]=std::move(choices);
        row["native_valid"]=nullptr;
        row["native_append_valid"]=nullptr;
        if(ownedFleet&&profile){
            Command probe{image};
            const auto ready=probe.Open(fleet,id,false)?probe.Check():-1;
            if(ready>=0)row["native_valid"]=ready==1;
            // QueueMode participates in native validation. Leave unknown probes null.
            Command queued{image};
            const auto appendReady=queued.Open(fleet,id,true)?queued.Check():-1;
            if(appendReady>=0)row["native_append_valid"]=appendReady==1;
            if(appendReady==0&&exact!=InvalidId&&engine::semantic_detail::Profile(image)){
                choice_message::Buffer message(image);
                if(queued.Check(&message.data)==0){
                    const auto why=message.text();
                    if(!why.empty())row["append_native_explanation"]=why;
                }
            }
            if(ready==0&&exact!=InvalidId&&engine::semantic_detail::Profile(image)){
                choice_message::Buffer message(image);
                if(probe.Check(&message.data)==0){
                    const auto why=message.text();
                    if(!why.empty())row["native_explanation"]=why;
                }
            }
        }
        if((singlePlayer||pairedWrite)&&profile&&fleet==InvalidId)
            row["arguments"]={{"action","excavate_site"},{"site_id",id},{"commit",true}};
        else if((singlePlayer||pairedWrite)&&profile&&ownedFleet)
            row["arguments"]={{"action","excavate_site"},{"site_id",id},{"fleet_id",fleet},{"commit",true}};
        rows.push_back(std::move(row));
    };
    if(exact!=InvalidId)entry(exact);
    else for(Id slot=0;slot<table.capacity;++slot){
        const auto s=table.At(slot);
        Id id{};
        if(s&&engine::Read(s+sdk::rt::CArchaeologicalSite_id,id)&&id!=InvalidId&&
            (id&sdk::rt::TPdxRef_index_mask)==slot)entry(id);
    }
    if(Country(image,country)!=actor)return nullptr;
    const auto next=offset+rows.size();
    return {{"country_id",country},{"archaeological_sites",std::move(rows)},{"total_count",visible},
        {"offset",offset},{"next_offset",next<visible?J(next):J(nullptr)},{"owned_science_fleet_scope",ownedFleet},
        {"singleplayer_write_available",singlePlayer&&profile},{"mp_supported",pairedWrite&&profile}};
}

bool Excavator(Ptr image,Id country,Id id,Id& fleet) noexcept {
    const auto site=ReadSite(image,country,id);
    if(!site)return false;
    fleet=site->excavator;
    return fleet==InvalidId || (site->excavatorCountry==country && authority::OwnFleet(image,country,fleet));
}

bool PairedProfile(Ptr image) noexcept {
#ifdef M56_PRODUCTION
    return readbackInstalled&&readbackImage==image&&Profile(image);
#else
    return false;
#endif
}

bool PairedChoiceProfile(Ptr image) noexcept {return ChoiceProfile(image);}
bool PairedRiftProfile(Ptr image) noexcept {return ChoiceProfile(image,true);}

bool PreparePairedArchive(Ptr image,Id country,const J& args,Ptr& prepared,J& canonical,PairedArchive& capture){
    if(!ChoiceProfile(image,args.contains("astral_rift_id"))||prepared||args.size()!=5||args.value("site_stage","")!="archive"||
        !args.contains("commit")||args.at("commit")!=true)return false;
    const bool rift=args.contains("astral_rift_id");
    const auto site=Param(args,TargetKey(rift)),event=Param(args,"event_instance_id"),option=Param(args,"option_index");
    if(site==InvalidId||!event||event>INT32_MAX||option>=64)return false;
    const auto row=FindChoice(image,site,country,event,false,rift);
    if(!row)return false;
    const auto text=ArchiveText(image,*row,option);
    if(!text)return false;
    ChoiceCommand answer{image,choose::kVtableRva,choose::kFactoryRva,ChooseCheck,ChooseRun,ChooseDestroy};
    auto log=LogCommand(image,rift);
    if(!answer.Open()||!answer.FillSelection(*row,event,option,row->Scope())||!answer.Valid()||!log.Open()||
        !log.FillArchive(site,row->handle,text->data(),text->size())||!log.Valid()||
        FindChoice(image,site,country,event,false,rift)!=row)return false;
    const PairedArchive expected{row->world,row->site,row->row,row->open,row->handle,row->definition,
        country,site,event,row->definitionId,*text,rift};
    if(!DecodePairedArchive(image,country,log.value,canonical,&capture)||capture!=expected)return false;
    prepared=std::exchange(log.value,0);
    return true;
}

bool DecodePairedArchive(Ptr image,Id country,Ptr command,J& canonical,PairedArchive* capture){
    const bool rift=Pointer(command)==image+astral::cmd::kVtableRva;
    if(!ChoiceProfile(image,rift))return false;
    if(rift){
        Id ref{},event{};
        if(!engine::Read(command+astral::cmd::astral_rift,ref))return false;
        const auto object=astral::Object(image,ref);
        if(!object||!engine::Read(object+astral::obj::event+astral::entry::player_event,event)||!event||event>INT32_MAX)return false;
        const auto row=FindChoice(image,ref,country,event,false,true);
        if(!row||row->handle!=Pointer(command+astral::cmd::event))return false;
        canonical={{"astral_rift_id",ref},{"event_instance_id",event},{"site_stage","archive"},{"commit",true}};
        if(capture){
            const auto text=astral::CommandText(command);
            if(!text)return false;
            *capture={row->world,object,row->row,row->open,row->handle,row->definition,country,ref,event,row->definitionId,*text,true};
        }
        return true;
    }
    if(Pointer(command)!=image+archive::kVtableRva)return false;
    Id site{};
    if(!engine::Read(command+archive::archaeological_site,site)||site==InvalidId)return false;
    const auto object=ResolveSite(image,site),handle=Pointer(command+archive::event);
    if(!handle||!Visible(object,country))return false;
    const auto rows=Pointer(object+layout::events);
    Id count{};
    if(!engine::Read(object+layout::events+12,count)||count>1024||(count&&!rows))return false;
    constexpr auto RowSize=siteEvent::player_event+sizeof(Id);
    std::optional<ChoiceRow> found;
    Id event{};
    for(Id i=0;i<count;++i){
        const auto address=rows+i*RowSize;
        if(Pointer(address+siteEvent::event_id)!=handle)continue;
        std::uint8_t expired{};
        if(!engine::Read(address+siteEvent::expired,expired)||expired>1)return false;
        if(expired)continue;
        Id instance{},owner{};
        if(!engine::Read(address+siteEvent::owner,owner)||owner!=country||
           !engine::Read(address+siteEvent::player_event,instance)||!instance||instance>INT32_MAX||found)return false;
        found=FindChoice(image,site,country,instance,false);
        if(!found||found->row!=address||found->handle!=handle)return false;
        event=instance;
    }
    Id currentCount{};
    if(!found||Pointer(object+layout::events)!=rows||!engine::Read(object+layout::events+12,currentCount)||
        currentCount!=count||FindChoice(image,site,country,event,false)!=found)return false;
    canonical={{"site_id",site},{"event_instance_id",event},{"site_stage","archive"},{"commit",true}};
    if(capture){
        const auto text=ReadArchiveText(command+archive::event_effects);
        if(!text)return false;
        *capture={found->world,found->site,found->row,found->open,found->handle,found->definition,country,site,event,found->definitionId,*text};
    }
    return true;
}

void ResetPairedArchive() noexcept {
    std::lock_guard lock(archiveMutex);
    archivedChoices.clear();
}

bool ConfirmPairedArchive(Ptr image,const PairedArchive& state,Id source,Id sequence,J& result){
    if(source==InvalidId||!sequence||sequence==InvalidId)return false;
    const auto row=FindChoice(image,state.site,state.country,state.event,true,state.rift);
    if(!row||row->world!=state.world||row->site!=state.siteObject||row->row!=state.eventRow||
        row->open!=state.open||row->handle!=state.handle||row->definition!=state.definition||row->definitionId!=state.definitionId)return false;
    if(!Recorded(*row,state.text))return false;
    {
        std::lock_guard lock(archiveMutex);
        auto existing=std::ranges::find_if(archivedChoices,[&](const auto& x){return x.world==state.world&&
            x.country==state.country&&x.site==state.site&&x.event==state.event&&x.rift==state.rift;});
        if(existing!=archivedChoices.end()){
            if(existing->source!=source||existing->sequence!=sequence||existing->open!=state.open||
               existing->siteObject!=state.siteObject||existing->handle!=state.handle||
               existing->definition!=state.definitionId||existing->text!=state.text||existing->rift!=state.rift)return false;
        }else{
            if(archivedChoices.size()>=16384)return false;
            archivedChoices.push_back({state.world,state.siteObject,state.open,state.handle,state.country,state.site,state.event,
                state.definitionId,source,sequence,state.text,state.rift});
        }
    }
    result.update({{TargetKey(state.rift),state.site},{"event_instance_id",state.event},{"event_definition",state.definitionId},
        {"site_archive_confirmed",true},{"completed",true}});
    return true;
}

bool PreparePairedSelection(Ptr image,Id country,const J& args,Ptr& prepared,J& result){
    if(!ChoiceProfile(image,args.contains("astral_rift_id"))||prepared||args.size()!=7||args.value("site_stage","")!="select"||
        !args.contains("commit")||args.at("commit")!=true)return false;
    const bool rift=args.contains("astral_rift_id");
    const auto site=Param(args,TargetKey(rift)),event=Param(args,"event_instance_id"),option=Param(args,"option_index");
    const auto source=Param(args,"archive_source"),sequence=Param(args,"archive_sequence");
    if(site==InvalidId||!event||event>INT32_MAX||option>=64)return false;
    ArchivedChoice archiveProof,rechecked;
    const auto row=ConfirmedArchive(image,country,event,source,archiveProof);
    if(!row||archiveProof.site!=site||archiveProof.rift!=rift||archiveProof.sequence!=sequence)return false;
    if(!Legal(image,*row,option))return false;
    ChoiceCommand answer{image,choose::kVtableRva,choose::kFactoryRva,ChooseCheck,ChooseRun,ChooseDestroy};
    if(!answer.Open()||!answer.FillSelection(*row,event,option,row->Scope())||!answer.Valid()||
        ConfirmedArchive(image,country,event,source,rechecked)!=row||rechecked.sequence!=sequence)return false;
    result={{TargetKey(rift),site},{"event_instance_id",event},{"event_definition",row->definitionId},{"option_index",option},
        {"selection_kind","resolve"}};
    prepared=std::exchange(answer.value,0);
    return true;
}

bool PairedSelectionPayload(Ptr image,Id country,Ptr command,Id event,Id definition,Id option,Id source,
    Id& site,Id& archiveSequence,bool& rift) noexcept {
    try {
        if(option>=64)return false;
        ArchivedChoice proof;
        const auto row=ConfirmedArchive(image,country,event,source,proof);
        if(!row||!ChoiceProfile(image,proof.rift)||row->definitionId!=definition||!SameScope(image,command+choose::scope,row->Scope()))return false;
        site=proof.site;rift=proof.rift;archiveSequence=proof.sequence;return true;
    } catch(...) {return false;}
}

Ptr PairedSelectionEvent(Ptr image,Id country,Id event,Id definition,Id option,Id site,Id source,Id archiveSequence,bool rift) noexcept {
    try {
        ArchivedChoice proof;
        const auto row=ConfirmedArchive(image,country,event,source,proof);
        return row&&site==proof.site&&rift==proof.rift&&archiveSequence==proof.sequence&&row->definitionId==definition&&
            Legal(image,*row,option)?row->definition:0;
    } catch(...) {return 0;}
}

bool CapturePaired(Ptr image,Id country,const J& canonical,PairedExcavation& state){
    const auto site=Param(canonical,"site_id"),fleet=Param(canonical,"fleet_id");
    if(!PairedProfile(image)||site==InvalidId||fleet==InvalidId||!Country(image,country)||!authority::OwnFleet(image,country,fleet))return false;
    const auto s=ReadSite(image,country,site);
    const auto world=Pointer(image+sdk::glob::g_CurrentGameState);
    const auto object=Resolve(image,sdk::db::CFleet,sdk::rt::CFleet_id,fleet);
    Id order{};
    if(!s||!world||!object||s->chapter>=s->chapters||!engine::Read(object+sdk::ent::CFleet::order_id,order))return false;
    if(order==InvalidId)order=0;
    if(FindOrder(image,object,site,order)!=Position::Absent)return false;
    state={world,s->object,object,s->definition,NextDigWitness(),country,site,fleet,order};
    return true;
}

bool PreparePaired(Ptr image,Id country,const J& args,Ptr& prepared,J& canonical,J& result){
    if(prepared||args.value("action","")!="excavate_site"||args.size()!=4+args.contains("append_queue")||
        !args.contains("commit")||args.at("commit")!=true||
        (args.contains("append_queue")&&!args.at("append_queue").is_boolean()))return false;
    const bool append=args.value("append_queue",false);
    canonical=args;
    if(!append)canonical.erase("append_queue");
    PairedExcavation state;
    if(!CapturePaired(image,country,canonical,state))return false;
    Command cmdObject{image};
    if(!cmdObject.Open(state.fleet,state.site,append))return false;
    const auto allowed=cmdObject.Check();
    if(allowed!=1){
        result["native_valid"]=allowed==0?J(false):J(nullptr);
        if(allowed==0&&engine::semantic_detail::Profile(image)){
            choice_message::Buffer details(image);
            if(cmdObject.Check(&details.data)==0){
                auto why=details.text();
                if(!why.empty())result["native_explanation"]=std::move(why);
            }
        }
        return false;
    }
    prepared=std::exchange(cmdObject.value,0);
    return true;
}

bool DecodePaired(Ptr image,Id country,Ptr command,J& canonical){
    Id site{},fleet{},queue{};
    if(!PairedProfile(image)||Pointer(command)!=image+cmd::kVtableRva||
        !engine::Read(command+cmd::fleet,fleet)||!engine::Read(command+cmd::archaeological_site,site)||
        !engine::Read(command+QueueMode,queue)||queue>1)return false;
    canonical={{"action","excavate_site"},{"fleet_id",fleet},{"site_id",site},{"commit",true}};
    if(queue)canonical["append_queue"]=true;
    PairedExcavation state;
    return CapturePaired(image,country,canonical,state);
}

J FollowPaired(Ptr image,const PairedExcavation& state){
    if(!state.world||Pointer(image+sdk::glob::g_CurrentGameState)!=state.world||!Country(image,state.country))return nullptr;
    const auto s=ReadSite(image,state.country,state.site);
    const auto fleet=Resolve(image,sdk::db::CFleet,sdk::rt::CFleet_id,state.fleet);
    const bool owned=fleet==state.fleetObject&&authority::OwnFleet(image,state.country,state.fleet);
    const auto pos=owned?FindOrder(image,fleet,state.site,state.order):Position::Unreadable;
    const auto native=DigOutcome({state.world,state.siteObject,state.fleetObject,state.site,state.fleet,state.order,
        state.country,state.firstWitness});
    const bool visible=s&&s->object==state.siteObject&&s->definition==state.definition;
    const bool siteDone=visible&&s->chapter>=s->chapters;
    const bool inOrder=pos==Position::Active||pos==Position::Queued;
    const auto phase=native.second?"completed":siteDone?"effect_observed":inOrder?"executing":
        pos==Position::Absent||!owned?"interrupted":"outcome_unknown";
    return {{"site_id",state.site},{"fleet_id",state.fleet},{"native_order_id",state.order},
        {"native_order_present",pos==Position::Unreadable?J(nullptr):J(inOrder)},
        {"native_order_active",pos==Position::Unreadable?J(nullptr):J(pos==Position::Active)},
        {"site_completed",siteDone||native.second},{"fleet_contribution_confirmed",native.first},
        {"chapter",visible?J(s->chapter):J(nullptr)},{"chapter_count",visible?J(s->chapters):J(nullptr)},
        {"days_left_raw",visible?J(std::to_string(s->days)):J(nullptr)},
        {"excavation_state",phase},{"completion_confirmed",native.second}};
}

J Watch::Start(Ptr image,Id country,std::uint64_t orderScope,const std::string& id,const J& parameters,const std::function<bool()>& stillAuthorized) {
    const auto site=Param(parameters,"site_id"),fleet=Param(parameters,"fleet_id");
    if(site==InvalidId||fleet==InvalidId||!parameters.contains("commit")||parameters.at("commit")!=true||
        (parameters.contains("append_queue")&&!parameters.at("append_queue").is_boolean())||
        (parameters.contains("confirm")&&parameters.at("confirm")!=true)||
        parameters.size()!=4+parameters.contains("append_queue")+parameters.contains("confirm"))
        return Fail("invalid_request","excavation_requires_fleet_site_and_commit");
    if(!Profile(image))return Fail("unavailable_action","native_excavation_profile_unavailable");
    const auto object=Resolve(image,sdk::db::CFleet,sdk::rt::CFleet_id,fleet);
    const auto s=ReadSite(image,country,site);
    if(!s||!object||!orderScope||!stillAuthorized()||!authority::OwnFleet(image,country,fleet))
        return Fail("invalid_target","visible_site_and_owned_fleet_required");
    Command command{image};
    const auto append=parameters.value("append_queue",false);
    if(!command.Open(fleet,site,append))return Fail("unavailable_action","native_excavation_command_unavailable");
    const auto valid=command.Check();
    if(valid!=1){
        auto reply=Fail("unavailable_action",valid==0?(s->chapter>=s->chapters?"site_already_complete":"native_excavation_rejected"):
            "native_excavation_check_unavailable");
        reply.update({{"site_id",site},{"fleet_id",fleet},{"native_valid",valid<0?J(nullptr):J(false)}});
        if(valid==0&&engine::semantic_detail::Profile(image)){
            choice_message::Buffer explanation(image);
            if(command.Check(&explanation.data)==0){
                const auto why=explanation.text();
                if(!why.empty())reply["native_explanation"]=why;
            }
        }
        return reply;
    }
    Id order{};
    if(!engine::Read(object+sdk::ent::CFleet::order_id,order)||!stillAuthorized()||
        !authority::OwnFleet(image,country,fleet)||ResolveSite(image,site)!=s->object||!Visible(s->object,country))
        return Fail("unavailable_action","excavation_scope_changed");
    if(order==InvalidId)order=0;
    if(FindOrder(image,object,site,order)!=Position::Absent)
        return Fail("unavailable_action","excavation_order_identity_unreadable");
    const auto world=Pointer(image+sdk::glob::g_CurrentGameState);
    if(!world)return Fail("unavailable_action","excavation_world_unavailable");
    pending.push_back({country,fleet,site,order,orderScope,NextDigWitness(),world,object,s->object,s->definition,
        s->chapter,s->chapter,s->days,id});
    auto& tracked=pending.back();
    J reply={{"status","outcome_unknown"},{"country_id",country},{"site_id",site},{"fleet_id",fleet},
        {"action","excavate_site"},{"append_queue",append},{"submitted",nullptr},{"native_valid",true},
        {"native_order_id",order},{"chapter",s->chapter},{"chapter_count",s->chapters},
        {"native_confirmed",false},{"completion_confirmed",false},{"mp_supported",false},{"do_not_retry",true}};
    if(!command.Submit())return reply;
    reply["submitted"]=true;
    const auto pos=FindOrder(image,object,site,order);
    tracked.witnessed=pos==Position::Active||pos==Position::Queued;
    tracked.active=pos==Position::Active;
    if(tracked.witnessed)reply.update({{"status","ok"},{"native_confirmed",true},{"native_order_active",pos==Position::Active}});
    else reply.update({{"status","submitted"},{"reason","excavation_order_readback_pending"}});
    return reply;
}

J Watch::ResolveChoice(Ptr image,Id country,std::uint64_t orderScope,const std::string& operation,
    const J& parameters,const std::function<bool()>& stillAuthorized) {
    const bool rift=parameters.contains("astral_rift_id");
    const auto site=Param(parameters,TargetKey(rift)),event=Param(parameters,"event_instance_id"),index=Param(parameters,"option_index");
    J result={{"status","unavailable_action"},{"country_id",country},{TargetKey(rift),Ref(site)},
        {"event_instance_id",Ref(event)},{"option_index",Ref(index)},{"submitted",false},{"mp_supported",false}};
    auto reject=[&](const char* reason){result["reason"]=reason;return result;};
    if(parameters.size()!=4||!parameters.contains("commit")||parameters.at("commit")!=true||
        !event||event>INT32_MAX||site==InvalidId||index>=64){
        result["status"]="invalid_request";
        return reject("site_choice_requires_site_instance_option_and_commit");
    }
    if(!orderScope||!stillAuthorized()||!Country(image,country))return reject("site_choice_scope_changed");
    if(!ChoiceProfile(image,rift))return reject(rift?"native_rift_choice_profile_unavailable":"native_site_choice_profile_unavailable");
    auto saved=std::find_if(selections.begin(),selections.end(),[&](const auto& state){
        return state.country==country&&state.orderScope==orderScope&&state.site==site&&state.event==event&&state.rift==rift;
    });
    const bool resuming=saved!=selections.end();
    if(resuming){
        result["site_archive_confirmed"]=saved->archiveConfirmed;
        result["archive_operation_id"]=saved->archivedBy;
        if(saved->index!=index)return reject("site_choice_option_cannot_change_after_archive_attempt");
        if(saved->archivedBy!=operation)return reject("site_choice_continuation_requires_original_operation_id");
        if(!saved->archiveConfirmed||saved->attemptedSelection){
            result["status"]="outcome_unknown";
            result["submitted"]=nullptr;
            result["do_not_retry"]=true;
            return reject("reconcile_original_site_choice_operation");
        }
    }
    auto row=FindChoice(image,site,country,event,resuming,rift);
    if(!row||(resuming&&(row->site!=saved->siteObject||row->open!=saved->open||row->handle!=saved->handle)))
        return reject("site_choice_not_pending_for_bound_country");
    const auto effects=resuming?std::optional<std::string>{}:ArchiveText(image,*row,index);
    if(resuming?!Legal(image,*row,index):!effects)
        return reject("native_site_choice_hidden_disabled_or_unreadable");
    ChoiceCommand answer{image,choose::kVtableRva,choose::kFactoryRva,ChooseCheck,ChooseRun,ChooseDestroy};
    auto log=LogCommand(image,rift);
    if(!answer.Open()||!answer.FillSelection(*row,event,index,row->Scope())||!answer.Valid())return reject("native_site_selection_rejected");
    if(!resuming&&(!log.Open()||!log.FillArchive(site,row->handle,effects->data(),effects->size())||!log.Valid()))
        return reject("native_site_archive_rejected");
    if(!stillAuthorized()||FindChoice(image,site,country,event,resuming,rift)!=row||
       !SelectionHistory(row->world,event,index,false))return reject("site_choice_scope_changed");
    if(!resuming){
        if(selections.size()>=4096)return reject("site_choice_receipt_capacity_reached");
        selections.push_back({country,site,event,index,orderScope,row->site,row->open,row->handle,operation,false,false,rift});
        saved=std::prev(selections.end());
        const bool returned=log.Run();
        const auto archived=FindChoice(image,site,country,event,true,rift);
        saved->archiveConfirmed=returned&&archived&&archived->row==row->row&&archived->open==row->open&&
            Recorded(*archived,*effects);
        result["site_archive_confirmed"]=saved->archiveConfirmed;
        result["archive_operation_id"]=operation;
        if(!saved->archiveConfirmed){
            result.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true},
                {"archive_native_call_returned",returned}});
            return reject("site_archive_effect_not_confirmed");
        }
        row=archived;
    }
    if(!stillAuthorized()||FindChoice(image,site,country,event,true,rift)!=row||!answer.Valid()||
       !SelectionHistory(row->world,event,index,false)){
        result.update({{"status","partial_success"},{"partial_execution",true},{"submitted",true},{"accepted",true},
            {"site_selection_submitted",false},{"site_selection_can_continue",true}});
        return reject("site_archived_selection_not_submitted");
    }
    saved->attemptedSelection=true;
    auto before=event_execution::current;
    event_execution::current={{answer.value,row->world,row->definition,event,row->definitionId,index}};
    const bool ran=answer.Run();
    const auto observed=event_execution::current;
    event_execution::current=before;
    const bool complete=ran&&observed.complete(false)&&Pointer(image+sdk::glob::g_CurrentGameState)==row->world&&
        SelectionHistory(row->world,event,index);
    result.update({{"status",complete?"ok":"outcome_unknown"},{"submitted",ran?J(true):J(nullptr)},
        {"partial_execution",!complete},{"do_not_retry",true},{"selection_confirmed",complete},
        {"site_selection_submitted",ran?J(true):J(nullptr)},
        {"event_effect_observed",bool(observed.seen&event_execution::Effect)},
        {"event_after_observed",bool(observed.seen&event_execution::After)},
        {"duplicate_native_path_observed",bool(observed.duplicate)}});
    if(complete)selections.erase(saved);
    else result["reason"]="site_selection_effect_readback_incomplete";
    return result;
}

void Watch::Sample(Ptr image,Id country,std::uint64_t orderScope,const std::string& date,J& events) {
    for(auto it=pending.begin();it!=pending.end();){
        auto& watch=*it;
        if(watch.country!=country||watch.orderScope!=orderScope||Pointer(image+sdk::glob::g_CurrentGameState)!=watch.world){++it;continue;}
        auto s=ReadSite(image,country,watch.site);
        const auto fleet=Resolve(image,sdk::db::CFleet,sdk::rt::CFleet_id,watch.fleet);
        const bool ownedFleet=fleet==watch.fleetObject&&authority::OwnFleet(image,country,watch.fleet);
        const auto pos=ownedFleet?FindOrder(image,fleet,watch.site,watch.order):Position::Unreadable;
        if(s&&(s->object!=watch.siteObject||s->definition!=watch.definition))s.reset();
        const bool active=pos==Position::Active;
        const bool witnessed=active||pos==Position::Queued;
        const bool assigned=s&&s->excavator==watch.fleet&&s->excavatorCountry==country&&active;
        const bool advanced=s&&(s->chapter>watch.chapter||(s->chapter==watch.chapter&&s->days<watch.days));
        const bool finished=s&&s->chapter>=s->chapters&&s->chapter>watch.startChapter;
        const bool transitioned=assigned&&watch.assigned&&advanced;
        const auto native=DigOutcome({watch.world,watch.siteObject,watch.fleetObject,watch.site,watch.fleet,watch.order,
            country,watch.firstWitness});
        const bool newlyContributed=!watch.contributed&&(native.first||transitioned);
        watch.contributed|=newlyContributed;
        J edge={{"game_date",date},{"operation_id",watch.operationId},{"country_id",country},{"fleet_id",watch.fleet},
            {"site_id",watch.site},{"native_order_id",watch.order},{"action","excavate_site"},{"urgent",false},
            {"fleet_contribution_confirmed",watch.contributed},{"completion_confirmed",false}};
        if(s)edge.update({{"chapter",s->chapter},{"chapter_count",s->chapters},{"days_left_raw",std::to_string(s->days)},
            {"site_completed",s->chapter>=s->chapters},{"site_locked",s->locked}});
        if(finished||native.second){
            // A historical dig or last_excavator_country cannot identify the final order.
            // Keep global completion available even when the exact order left the queue.
            const bool completedByOrder=native.second;
            edge.update({{"event",completedByOrder?"excavation_completed":"excavation_unconfirmed"},
                {"urgent",true},{"completion_confirmed",completedByOrder}});
            if(completedByOrder)edge.update({{"site_completed",true},{"completion_basis","native_site_update_with_exact_active_order"}});
            else edge["reason"]="site_completed_order_attribution_unconfirmed";
        }else if(s&&((witnessed&&(!watch.witnessed||active!=watch.active||assigned!=watch.assigned||
                   (assigned&&(s->chapter!=watch.chapter||s->days!=watch.days))))||newlyContributed)){
            edge.update({{"event","excavation_progress"},{"native_confirmed",true},
                {"native_order_active",active},{"assigned_to_order_fleet",assigned}});
        }else if((pos==Position::Absent||!ownedFleet)&&++watch.missing>=2){
            edge.update({{"event","excavation_unconfirmed"},{"urgent",true},{"reason",!ownedFleet?
                "excavation_fleet_unavailable":watch.witnessed?"excavation_order_removed_without_attributed_completion":
                "excavation_order_not_observed"}});
        }
        if(s){watch.chapter=s->chapter;watch.days=s->days;}
        watch.witnessed|=witnessed;
        watch.active=active;
        watch.assigned=assigned;
        if(witnessed)watch.missing=0;
        const auto event=edge.value("event","");
        if(!event.empty())events.push_back(std::move(edge));
        if(event=="excavation_completed"||event=="excavation_unconfirmed")it=pending.erase(it);
        else ++it;
    }
}
}
