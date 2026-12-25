#include "core/p0_submit.hpp"
#include "core/p0_business.hpp"
#include "core/p0_effects.hpp"
#include "domains/recruit_orders.hpp"
#include "core/m56_evidence.hpp"
#include "core/native_session.hpp"
#include "core/p0.hpp"
#include "core/plugin.hpp"
#include "domains/construction_native.hpp"
#include "domains/construction_upgrade.hpp"
#include "domains/research_points.hpp"
#include "hooks/research_picker.hpp"
#include <MinHook.h>
#include <intrin.h>
#include <array>
#include <atomic>
#include <utility>
#include <deque>
#include <iterator>

namespace ai_player::m56::submission {
namespace {
using engine::Pointer;
using engine::Read;
using engine::InvalidId;
namespace build=sdk::cmd::add_buildable_to_queue_command;
namespace research=sdk::cmd::research_technology_command;
namespace cancellation=sdk::cmd::cancel_research_technology_command;
static_assert(research::country==cancellation::country&&research::technology==cancellation::technology);
constexpr std::array areas{"physics","society","engineering"};
constexpr Ptr executeTech=0x789fc0, postAi=0xc91860;
using Execute=void(*)(Ptr);
Execute originalResearch{},originalCancellation{};
ExecuteBindings installed{};
Ptr base{};
bool isHost{};
std::atomic_uint ready{};
thread_local Ptr posting{};

// One outstanding Host attempt per command kind. Kind 3 is the
// cancellation stage of research, never a domain mask. The command address is
// used only as a local equality token from allocation through AI drain. After
// serialization the (source, serial, country, method) tuple is authoritative.
// No address or locally synthesized number ever enters a network command.
struct Witness {
    Ptr identity{};
    unsigned bit{};
    Id country{},source{InvalidId},sequence{};
    J data;
};
std::array<Witness,4> orders;
std::array<Witness,12> recent;
unsigned writeIndex{};
std::mutex gate;

Id number(const J& args,const char* key){
    const auto i=args.find(key);
    return i!=args.end()&&i->is_number_integer()&&*i>=0&&*i<InvalidId?i->get<Id>():InvalidId;
}
#ifdef M56_PRODUCTION
#include "p0_build_follow.inc"
#endif
unsigned kind(Ptr cmd) noexcept {
    const auto table=Pointer(cmd);
    if(table==base+build::kVtableRva&&Pointer(Pointer(cmd+0x20))==base+sdk::vt::CBuildableArmy)return 4;
    return table==base+build::kVtableRva?1:table==base+research::kVtableRva?2:
        table==base+cancellation::kVtableRva?3:0;
}
bool header(Ptr command,Witness& w,bool serial){
    w.bit=kind(command);
    std::uint8_t ai{};
    if(!w.bit||!(ready.load()&(w.bit==1?1:w.bit==4?128:2))||
       !Read(command+((w.bit==1||w.bit==4)?build::country:research::country),w.country)||
       w.country==InvalidId||w.country!=targetCountry()||!Read(command+0x16,ai)||ai!=1||
       !Read(command+8,w.source)||w.source==InvalidId)return false;
    if(serial&&(!Read(command+0x18,w.sequence)||!w.sequence||w.sequence==InvalidId))return false;
    w.identity=command;
    return true;
}
bool same(const Witness& a,const Witness& b) noexcept {
    return a.bit==b.bit&&a.country==b.country&&a.source==b.source&&a.sequence==b.sequence;
}
Witness* match(const Witness& sample) noexcept {
    if(isHost){
        auto& w=orders[sample.bit-1];
        return same(w,sample)?&w:nullptr;
    }
    for(auto& w:recent)if(same(w,sample))return &w;
    return nullptr;
}
bool payload(const Witness& w,Ptr command){
    const auto& row=w.data;
    if(w.bit==4){
        Id q{},colony{},species{},yard{};
        const auto a=Pointer(command+0x20);
        return a&&Pointer(a)==base+sdk::vt::CBuildableArmy&&Read(command+build::queue,q)&&q==row.at("queue_id")&&
            Read(a+0x10,species)&&species==row.at("species_id")&&Read(a+0x18,colony)&&colony==row.at("colony_id")&&
            Read(a+0x20,yard)&&yard==InvalidId&&row.at("army_type")==engine::DefinitionKey(Pointer(a+8));
    }
    if(w.bit!=1)return row.at("tech_key")==engine::DefinitionKey(Pointer(command+research::technology));
    Id q{},colony{},zone{},replaced{};
    const auto action=Pointer(command+0x20);
    const bool district=row.at("construction_type")=="district",zoning=row.at("construction_type")=="zone";
    const bool swap=row.at("construction_type")=="replace_district";
    if(row.at("construction_type")==construction::BlockerAction){
        Id deposit{};
        return action&&Pointer(action)==base+construction::BlockerTable&&construction::BlockerProfile(base)&&
            Read(command+build::queue,q)&&q==row.at("queue_id")&&Read(action+12,colony)&&colony==row.at("colony_id")&&
            Read(action+8,deposit)&&deposit==row.at("deposit_id");
    }
    return action&&Pointer(action)==base+(swap?construction::ReplaceDistrictTable:district?sdk::vt::CBuildableDistrict:zoning?construction::ZoneTable:construction::BuildingTable(row.value("construction_type","")))&&
        Read(command+build::queue,q)&&q==row.at("queue_id")&&Read(action+0x10,colony)&&colony==row.at("colony_id")&&
        row.at("construction_key")==engine::DefinitionKey(Pointer(action+8))&&
        (swap?row.at("previous_district_key")==engine::DefinitionKey(Pointer(action+0x18)):district||(Read(action+0x14,zone)&&zone==row.at(zoning?"district_id":"zone_id")&&Read(action+0x18,replaced)&&replaced==row.value(zoning?"zone_slot_id":"building_id",InvalidId)));
}

// Resolve the same full country reference that 3015A0 uses to gather AI
// work. Its temporary +90 list is cleared at 3018F1, so validate membership
// against the source references (+350), never the previous turn's workers.
Ptr hostAi(Id country,Ptr actor){
    Id owner{},count{},members{};
    std::uint8_t enabled{},mp{},busy{};
    Ptr loading{};
    const auto state=Pointer(base+sdk::glob::g_CurrentGameState);
    const auto idler=Pointer(base+sdk::glob::g_CurrentInGameIdler);
    const auto ai=Pointer(actor+0x1fa8);
    if(!state||!idler||!Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp)||mp!=1||
       !Read(idler+sdk::rt::CInGameIdler_busy,busy)||busy||
       !Read(base+sdk::glob::s_pLoadGameProgress,loading)||loading||
       !Pointer(Pointer(base+sdk::glob::g_CurrentIdler)+0x140)||
       !authority::Actor(base,country,actor)||!ai||Pointer(ai)!=base+0x25bf310||
       Pointer(ai+0x380)!=base+0x25bf3a8||Pointer(ai+0x320)!=actor||
       !Read(ai+0x3a0,owner)||owner!=country||!Read(ai+0x378,enabled)||enabled!=1||
       !Read(state+0x24,members)||members!=2||!Read(state+0x35c,count)||!count||count>65536)return 0;
    const auto roster=Pointer(state+0x18),refs=Pointer(state+0x350);
    if(!refs||!roster)return 0;
    for(Id i=0;i<2;++i){
        Id human{};
        const auto row=roster+i*0x68;
        if(Pointer(row)!=base+0x2537f30||!Read(row+0x5c,human)||human==InvalidId||
           ((country^human)&sdk::rt::TPdxRef_index_mask)==0)return 0;
    }
    bool found=false;
    for(Id i=0;i<count;++i){
        Id ref{};
        if(!Read(refs+i*4,ref))return 0;
        if(ref==country){if(found)return 0;found=true;}
    }
    return found&&Pointer(actor+0x1fa8)==ai&&Pointer(base+sdk::glob::g_CurrentGameState)==state?ai:0;
}

// Both game factories initialize the transport header, including invalid
// sender, AI=0 and serial=0. Only the game's AI posting function sets AI,
// owns the command, rejects/deletes it or appends it under its own lock.
// In particular, neither the client post path nor a local executor is used.
struct Command {
    Ptr value{};
    ~Command(){drop();}
    void drop() noexcept {
        if(!value)return;
        __try{reinterpret_cast<void(*)(Ptr,unsigned)>(Pointer(Pointer(value)))(value,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool prepare(unsigned bit,Id country,Id queue,Ptr tech,const construction::Buildable& buildable) noexcept {
        __try {
            value=reinterpret_cast<Ptr(*)()>(base+(bit==1?build::kFactoryRva:research::kFactoryRva))();
            Id owner{},source{},serial{};
            std::uint8_t flag{};
            const auto field=bit==1?build::country:research::country;
            if(!value||kind(value)!=bit||!Read(value+8,source)||source!=InvalidId||
               !Read(value+0x16,flag)||flag||!Read(value+0x18,serial)||serial||
               !Read(value+field,owner)||owner!=InvalidId)return false;
            if(bit==1){
                if(Pointer(value+0x20)||!Read(value+build::queue,owner)||owner!=InvalidId)return false;
                const auto bytes=(buildable.vtable==base+sdk::vt::CBuildableDistrict||buildable.vtable==base+construction::BlockerTable)?0x18u:buildable.vtable==base+construction::ReplaceDistrictTable?0x28u:0x20u;
                auto owned=reinterpret_cast<void*(*)(size_t)>(base+sdk::kRvaEngineAlloc)(bytes);
                if(!owned)return false;
                if(bytes>sizeof(buildable))std::memset(owned,0,bytes);
                std::memcpy(owned,&buildable,bytes>sizeof(buildable)?sizeof(buildable):bytes);
                *reinterpret_cast<void**>(value+0x20)=owned;
                *reinterpret_cast<Id*>(value+build::queue)=queue;
            }else{
                if(!tech||Pointer(value+research::technology)!=Pointer(base+0x3358040))return false;
                *reinterpret_cast<Ptr*>(value+research::technology)=tech;
            }
            *reinterpret_cast<Id*>(value+field)=country;
            return reinterpret_cast<bool(*)(Ptr,void*)>(Pointer(Pointer(value)+0x40))(value,nullptr);
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
bool transfer(Ptr ai,Ptr command) noexcept {
    posting=command;
    __try {reinterpret_cast<void(*)(Ptr,Ptr)>(base+postAi)(ai,command);}
    __except(EXCEPTION_EXECUTE_HANDLER){posting=0;return false;}
    posting=0;
    return true;
}
bool queued(Ptr ai,Ptr command,Id prior) noexcept {
    Id count{};
    auto list=Pointer(ai+0x550);
    return list&&Read(ai+0x55c,count)&&count==prior+1&&Pointer(list+sizeof(Ptr)*prior)==command;
}
Ptr candidate(Ptr status,unsigned area,const std::string& key){
    return UniqueResearchCard(status,area,key);
}
J reject(const std::string& why){
    return {{"status","rejected"},{"submitted",false},{"reason",why},{"cancellation_attempted",false}};
}

// 89F33B fills the +38 table and 89F3DB passes that very table to
// 8E1B00. The companion +58 table is a different value. Confirm actual
// payment only when the corresponding payer inventory changed at slot 9
// by exactly these non-zero amounts. Never infer payment from a quote.
J paid(Id id,Id country,Id queue,const J& before,const J& after){
    const auto item=engine::Resolve(base,sdk::db::CConstructionQueueItem,8,id);
    Id owner{},parent{},count{},n{};
    if(!item||!Read(item+sdk::ent::CConstructionQueueItem::paying_country,owner)||owner!=country||
       !Read(item+sdk::ent::CConstructionQueueItem::queue,parent)||parent!=queue)return nullptr;
    const auto table=Pointer(item+0x38);
    const auto db=Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    if(!table||!db||!Read(table+12,count)||!count||count>4096||
       !Read(db+sdk::rt::TGameDatabase_count,n)||count!=n)return nullptr;
    const auto defs=Pointer(db+sdk::rt::TGameDatabase_items),amounts=Pointer(table);
    if(!defs||!amounts||before.size()!=n||after.size()!=n)return nullptr;
    J paid=J::object();
    for(Id i=0;i<n;++i){
        std::int64_t amount{};
        if(!Read(amounts+8*i,amount)||amount<0)return nullptr;
        if(!amount)continue;
        const auto def=Pointer(defs+i*sizeof(Ptr));
        const auto key=engine::DefinitionKey(def);
        Id index{};
        if(key.empty()||paid.contains(key)||!Read(def+8,index)||index!=i||
           !before.contains(key)||!after.contains(key)||!before.at(key).is_number_integer()||
           !after.at(key).is_number_integer())return nullptr;
        const auto stock=before.at(key).get<std::int64_t>();
        if(stock<amount||after.at(key).get<std::int64_t>()!=stock-amount)return nullptr;
        paid[key]=std::to_string(amount);
    }
    return paid.empty()?J(nullptr):paid;
}

// Snapshot actual state at slot 9, before forwarding. Do not carry a queue
// item address, borrowed command payload, or a mutable reference across it.
struct ResearchBefore {
    struct Points { std::int64_t stored{},saved{},queued{}; Id start{}; };
    std::array<std::optional<Points>,3> areas;
    std::array<J,3> slots;
    Ptr actor{},state{},technology{};
    std::string key;
};
using research_points::bank;
J researchSlot(Ptr status,unsigned area){return research_points::researchSlot(base,status,area);}
ResearchBefore researchBefore(const Witness& sample,Ptr tech){
    ResearchBefore snapshot;
    if(!tech||tech==Pointer(base+0x3358040))return snapshot;
    snapshot.key=engine::DefinitionKey(tech);
    if(snapshot.key.empty()||snapshot.key.size()>256)return snapshot;
    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,sample.country);
    const auto status=actor+sdk::ent::CCountry::tech_status;
    if(!authority::Actor(base,sample.country,actor)||Pointer(status+0x10)!=actor)return snapshot;
    snapshot.actor=actor;snapshot.state=Pointer(base+sdk::glob::g_CurrentGameState);
    snapshot.technology=tech;
    const auto saved=research_points::Saved(status,tech);
    if(!saved)return snapshot;
    for(unsigned i=0;i<3;++i){
        snapshot.slots[i]=researchSlot(status,i);
        const auto q=ReadResearchQueue(status,i,Pointer(base+0x3358040));
        const auto stored=bank(status,i);
        if(!q||!stored)continue;
        if(sample.bit==2&&!q->count)snapshot.areas[i]=ResearchBefore::Points{*stored,*saved};
        if(sample.bit!=3||q->count!=1||q->index||q->technology!=tech)continue;
        Id project{},start{};
        auto active=research_points::Active(status,q->item,tech);
        if(!active||active->saved!=*saved||!Read(q->item+sdk::ent::CTechQueueItem::special_project,project)||
           project!=InvalidId||!Read(q->item+0x24,start))continue;
        snapshot.areas[i]=ResearchBefore::Points{*stored,*saved,active->queued,start};
    }
    return snapshot;
}
void researchExecuted(const Witness& sample,const ResearchBefore& before){
    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,sample.country);
    if(!before.state||!before.technology||actor!=before.actor||!authority::Actor(base,sample.country,actor)||
       before.state!=Pointer(base+sdk::glob::g_CurrentGameState))return;
    const auto status=actor+sdk::ent::CCountry::tech_status;
    if(Pointer(status+0x10)!=actor)return;
    J result;
    for(unsigned i=0;i<3;++i){
        if(!before.areas[i])continue;
        const auto prev=*before.areas[i];
        const auto q=ReadResearchQueue(status,i,Pointer(base+0x3358040));
        const auto stored=bank(status,i);
        if(!q||!stored)continue;
        if(sample.bit==3){
            // The old item can have been freed. Saved() uses only pointer
            // equality against the freshly resolved status and its pool.
            const auto saved=research_points::Saved(status,before.technology);
            if(!saved||q->count||!result.is_null())return;
            result={{"before_count",1},{"after_count",0},{"stored_raw",prev.stored},
                {"saved_raw",prev.saved},{"queued_raw",prev.queued},{"progress_raw",prev.saved+prev.queued},
                {"stored_after_raw",*stored},{"saved_after_raw",*saved},{"start",prev.start},
                {"points_preserved",*saved==prev.saved+prev.queued&&*stored==prev.stored}};
        }else{
            if(q->count!=1||q->index||q->technology!=before.technology)continue;
            Id project{};
            const auto points=research_points::Active(status,q->item,q->technology);
            if(!result.is_null()||!points||!Read(q->item+sdk::ent::CTechQueueItem::special_project,project)||
               project!=InvalidId||engine::DefinitionKey(q->technology)!=before.key)return;
            result={{"before_count",0},{"after_count",1},{"stored_before_raw",prev.stored},
                {"saved_before_raw",prev.saved},{"stored_raw",*stored},{"saved_raw",points->saved},
                {"queued_raw",points->queued},{"progress_raw",points->total()},
                {"points_preserved",points->total()>=prev.saved&&*stored==prev.stored}};
        }
        J others=J::object();
        for(unsigned j=0;j<areas.size();++j){
            if(j==i)continue;
            if(!before.slots[j].is_object()||before.slots[j]!=researchSlot(status,j))return;
            auto row=before.slots[j];
            // Both local comparisons checked every project. Keep the packet
            // bounded for long project queues and disclose any omission.
            if(row.at("projects").size()>8){
                row["projects_checked"]=row.at("projects").size();
                row["projects"]=nullptr;
            }
            others[areas[j]]=std::move(row);
        }
        result.update({{"stage","executed"},{"executed",true},{"area",areas[i]},{"other_areas",std::move(others)},
            {"tech_key",before.key},{"slot",0u},{"scale",100000}});
    }
    if(!result.is_object())return;
    std::unique_lock lock(gate,std::try_to_lock);
    if(!lock)return;
    auto w=match(sample);
    if(!w||w->identity!=sample.identity||w->data.at("stage")!=(isHost?"broadcast":"receive")||
       w->data.at("tech_key")!=before.key)return;
    if(isHost&&(w->data.at("area")!=result.at("area")||
       (sample.bit==3&&w->data.at("start")!=result.at("start"))))return;
    w->data.update(result);
    w->identity=0;
}
template<unsigned kindId> void onResearch(Ptr command){
    Witness sample;
    ResearchBefore before;
    try {
        if(reinterpret_cast<Ptr>(_ReturnAddress())==base+0x1c1d66b&&header(command,sample,true)&&sample.bit==kindId)
            before=researchBefore(sample,Pointer(command+research::technology));
    }catch(...){before={};}
    (kindId==3?originalCancellation:originalResearch)(command);
    if(before.state)try{researchExecuted(sample,before);}catch(...){}
}

// Both stages and construction transfer ownership to the same AI collector.
// Publish the witness before crossing that boundary. No retry or refund is
// possible once the engine may have taken the pointer.
template<class Prepared,class Post>
J commit(Witness w,Prepared& command,Ptr ai,Id prior,Post post){
    auto& slot=orders[w.bit-1];
    {
        std::unique_lock lock(gate,std::try_to_lock);
        if(!lock)return reject("observation_busy");
        if(slot.bit)return reject("domain_attempt_already_recorded");
        slot=std::move(w);
    }
    const auto address=std::exchange(command.value,Ptr{});
    const bool appended=post(ai,address)&&queued(ai,address,prior);
    std::lock_guard lock(gate);
    if(appended)slot.identity=address;
    else slot.data["stage"]="outcome_unknown";
    auto out=slot.data;
    out["status"]=appended?"submitted":"outcome_unknown";
    out["submitted"]=appended?J(true):J(nullptr);
    out["do_not_retry"]=true;
    if(!appended)out["reason"]="ai_queue_append_unconfirmed";
    return out;
}
// Engine boundary only. In particular the solo cancellation executor and
// QueueResearch helper never run here. The MP observer owns Execute's entry,
// so use the post-install profile when calling the prerequisite predicate.
struct NativeResearch {
    using Prepared=Command;
    session::Frame current() const{return session::current();}
    bool held(Id c) const{return p0::can_submit(c,2);}
    bool profileOK() const{return installed.selection&&installed.cancellation&&(profile(base,base,installed)&2);}
    bool valid(Ptr t) const{return IsValidResearchChoice(t);}
    bool area(Ptr actor,Ptr tech,std::uint8_t i) const{return ResearchAreaMatches(base,actor,tech,i);}
    bool mayQueue(Ptr status,Ptr tech) const{return CanQueueTechnology(base,status,tech);}
    bool prerequisites(Ptr actor,Ptr tech) const noexcept {
        return research_cancel::Prerequisites(base,actor,tech);
    }
    auto only(Ptr status,unsigned i) const{return research_cancel::Only(status,i);}
    bool prepare(Prepared& command,unsigned type,Id country,Ptr tech) const{
        if(type==3){
            research_cancel::Command pending{base};
            Id serial{};std::uint8_t flag{};
            if(pending.Validate(country,tech)||!pending.Matches(country,tech)||
               !Read(pending.object+0x16,flag)||flag||!Read(pending.object+0x18,serial)||serial)return false;
            // Ownership goes to the common AI collector, never Command::Run.
            command.value=std::exchange(pending.object,Ptr{});
            return true;
        }
        return command.prepare(type,country,InvalidId,tech,{});
    }
    bool post(Ptr ai,Ptr cmd) const{return transfer(ai,cmd);}
};
template<class Engine>
J researchSubmit(Engine& engineIO,Ptr image,Id country,const std::string& op,const std::string& method,const J& p){
    const bool cancel=method=="cancel_research",replace=yes(p,"replace_current");
    const bool cancelOnly=cancel&&p.is_object()&&p.contains("action")&&p.at("action")=="cancel";
    const unsigned type=cancel?3:2;
    if((!cancel&&method!="set_research")||!(ready.load()&2)||image!=base||!isHost||posting||
       !token(op)||!p.is_object()||!yes(p,"p0")||!yes(p,"confirm")||number(p,"country_id")!=country||
       targetCountry()!=country||!engineIO.held(country)||!engineIO.profileOK())return reject("native_scope_unavailable");
    for(const auto& [k,v]:p.items()){
        if(k=="p0"||k=="confirm"||k=="country_id"||k=="expected_world_id"||k=="expected_control_version"||
           k=="area"||k=="expected_current_tech_key"||(!cancelOnly&&k=="tech_key")||(cancelOnly&&k=="action"))continue;
        if(cancelOnly)return reject("cancellation_fields_mismatch");
        if((k=="force"||k=="cancel_confirm"||k=="replacement_selection"||k=="replace_current")&&v.is_boolean())continue;
        return reject("unexpected_research_parameter");
    }
    for(const auto k:{"area","tech_key","expected_current_tech_key"})if(p.contains(k)&&!p.at(k).is_string())return reject("invalid_research");
    const auto area=p.value("area",""),key=p.value("tech_key",""),oldKey=p.value("expected_current_tech_key","");
    const auto pos=std::find(areas.begin(),areas.end(),area);
    const auto& requested=cancelOnly?oldKey:key;
    if(pos==areas.end()||requested.empty()||requested.size()>256||requested.find('\0')!=requested.npos)return reject("invalid_research");
    if(!cancelOnly&&(cancel||replace||yes(p,"cancel_confirm")||p.contains("replacement_selection"))){
        if(!replace||!yes(p,"cancel_confirm")||!token(oldKey)||oldKey==key||cancel==yes(p,"replacement_selection"))
            return reject("ordinary_replacement_confirmation_required");
    }
    if(replace&&!cancel){
        std::unique_lock lock(gate,std::try_to_lock);
        if(!lock)return reject("observation_busy");
        const auto& receipt=orders[2].data;
        if(!yes(receipt,"executed")||!yes(receipt,"points_preserved")||receipt.at("operation_id")!=op||
           receipt.at("tech_key")!=oldKey||!receipt.contains("requested_tech_key")||receipt.at("requested_tech_key")!=key||
           receipt.at("area")!=area||receipt.at("country_id")!=country)return reject("cancellation_not_confirmed");
    }
    const auto frame=engineIO.current();
    if(!frame.identified()||!frame.host)return reject("host_session_unverified");
    std::uint8_t gather{};
    if(!Read(base+0x2a357d0,gather)||!gather)return reject("native_ai_gather_disabled");
    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    const auto ai=hostAi(country,actor);
    if(!ai)return reject("native_ai_controller_unverified");
    const auto status=actor+sdk::ent::CCountry::tech_status;
    const auto index=static_cast<std::uint8_t>(pos-areas.begin());
    const auto invalid=Pointer(base+0x3358040);
    if(!invalid||Pointer(status+0x10)!=actor)return reject("research_owner_changed");
    const auto q=ReadResearchQueue(status,index,invalid);
    if(!q)return reject("research_slot_unknown");
    if(!cancel&&q->count)return reject("research_slot_busy");
    const Ptr card=cancelOnly?Ptr{}:candidate(status,index,key);
    if(!cancelOnly&&(!card||card==invalid||!engineIO.valid(card)))
        return reject(replace?"replacement_candidate_changed":"technology_not_queueable");
    const auto old=cancel?engineIO.only(status,index):std::optional<research_cancel::Single>{};
    if(cancel){
        Id project{};
        if(q->count&&(!q->technology||q->index||(q->item&&
            Read(q->item+sdk::ent::CTechQueueItem::special_project,project)&&project!=InvalidId)))
            return reject("special_project_queue");
        if(!old||old->item!=q->item||old->technology!=q->technology||
           engine::DefinitionKey(old->technology)!=oldKey||!engineIO.area(actor,old->technology,index))
            return reject("old_tech_changed");
    }
    auto validCard=[&]()->std::string_view{
        if(cancelOnly)return {};
        if(candidate(status,index,key)!=card||!engineIO.valid(card))return "replacement_candidate_changed";
        if(replace){
            auto blocker=ReplacementBlocker(oldKey,key,true,true,engineIO.area(actor,card,index),
                engineIO.prerequisites(actor,card),ResearchLevelCapReached(status,card),
                bank(status,index).has_value()&&research_points::Saved(status,card).has_value());
            if(!blocker.empty())return blocker;
        }
        if(!cancel&&(!engineIO.area(actor,card,index)||!engineIO.mayQueue(status,card)))return "technology_not_queueable";
        return {};
    };
    if(auto why=validCard();!why.empty())return reject(std::string(why));
    const auto tech=cancel?old->technology:card;
    Witness w{0,type,country,frame.local,0,{{"method",method},{"country_id",country},{"operation_id",op},
        {"area",area},{"tech_key",cancel?oldKey:key},{"stage","submitted"},{"executed",false}}};
    if(cancel){
        if(!research_points::Active(status,old->item,old->technology))return reject("research_points_unavailable");
        w.data["start"]=old->start;
        if(cancelOnly)w.data.update({{"cancel_only",true},{"action","cancel"}});
        else w.data["requested_tech_key"]=key;
    }
    typename Engine::Prepared command{};
    if(!engineIO.prepare(command,type,country,tech)||!payload(w,command.value))return reject("native_validation_failed");
    if(!engineIO.profileOK()||engineIO.current()!=frame||!engineIO.held(country)||hostAi(country,actor)!=ai||
       Pointer(status+0x10)!=actor)return reject("native_scope_changed");
    if(auto why=validCard();!why.empty())return reject(std::string(why));
    if(cancel){
        if(engineIO.only(status,index)!=old||engine::DefinitionKey(old->technology)!=oldKey||
           !engineIO.area(actor,old->technology,index)||!research_points::Active(status,old->item,old->technology))
            return reject("old_tech_changed");
    }else{
        const auto current=ReadResearchQueue(status,index,invalid);
        if(!current||current->count)return reject("research_slot_busy");
    }
    Id prior{},owner{};
    if(engineIO.current()!=frame||!engineIO.held(country)||hostAi(country,actor)!=ai||
       !Read(ai+0x55c,prior)||prior>4096||!Read(base+0x2a357d0,gather)||!gather||
       kind(command.value)!=type||!Read(command.value+research::country,owner)||owner!=country||
       Pointer(command.value+research::technology)!=tech||!payload(w,command.value)||
       (!cancelOnly&&candidate(status,index,key)!=card)||(cancel&&engineIO.only(status,index)!=old))
        return reject("native_scope_changed");
    return commit(std::move(w),command,ai,prior,[&](Ptr controller,Ptr cmd){return engineIO.post(controller,cmd);});
}
}

// The receipt-only fixture feeds engine buffers directly at the observer
// boundary. It cannot install hooks or call either posting entry point.
#if !defined(M56_RECEIPT_FIXTURE) || defined(M56_PRODUCTION)
bool producerReady(Ptr image,Id country) noexcept {
    std::uint8_t enabled{};
    return image&&image==base&&isHost&&Read(image+0x2a357d0,enabled)&&enabled&&
        hostAi(country,engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,country));
}
unsigned switchRole(bool host) noexcept {
    std::lock_guard lock(gate);
    if(!base)return 0;
    isHost=host;orders={};recent={};writeIndex=0;
#ifdef M56_PRODUCTION
    constructionWatches.clear();nextBuild=0;
    missions::switchRole(host);
    effects::switchRole(host);
#endif
    return ready.load();
}
unsigned install(Ptr image,bool host) noexcept {
    try {
        if(!image||!p0Round()||!MatchesBuild(image)||base)return 0;
        auto mask=profile(image,image);
        base=image;
        isHost=host;
        if(mask&2){
            auto observe=[image](Ptr rva,Execute handler,Execute& original,Ptr& owned){
                const auto entry=reinterpret_cast<void*>(image+rva);
                if(MH_CreateHook(entry,reinterpret_cast<void*>(handler),reinterpret_cast<void**>(&original))!=MH_OK)return false;
                if(MH_EnableHook(entry)!=MH_OK){MH_RemoveHook(entry);return false;}
                owned=Pointer(image+rva);
                return original&&(owned&0xff)==0xe9;
            };
            if(!observe(executeTech,&onResearch<2>,originalResearch,installed.selection)||
               !observe(research_cancel::Execute,&onResearch<3>,originalCancellation,installed.cancellation)||
               !(profile(image,image,installed)&2))mask&=~2u;
            else{
                research_cancel::observerBytes.store(installed.cancellation);
                research_cancel::observerImage.store(image);
                if(!research_cancel::Profile(image))mask&=~2u;
            }
        }
#ifdef M56_PRODUCTION
        if(mask)mask|=missions::install(image,host);
        if(mask)mask|=effects::install(image,host);
        if((mask&1)&&recruit::Install(image))mask|=missions::adapter("recruit_army");
#endif
        ready.store(mask);
        return mask;
    }catch(...){return 0;}
}
bool ours(Ptr command) noexcept {return command&&command==posting;}

J submit(Ptr image,Id country,const std::string& operation,const std::string& method,const J& args){
    if(method=="set_research"||method=="cancel_research"){
        NativeResearch native;
        return researchSubmit(native,image,country,operation,method,args);
    }
    const auto adapter=missions::adapter(method);
    const auto bit=adapter?4u:method=="queue_construction"?1u:0u;
    if(!(ready.load()&(adapter?adapter:bit))||image!=base||!isHost||posting||!token(operation)||!args.is_object()||
       !yes(args,"p0")||!yes(args,"confirm")||number(args,"country_id")!=country||
       targetCountry()!=country||!p0::can_submit(country,bit))return reject("native_scope_unavailable");
    // The round checked these fields against its bound cohort before the
    // order entered this adapter. Only the domain arguments reach the SDK.
    J p=args;
    for(auto k:{"p0","country_id","confirm","expected_world_id","expected_control_version"})p.erase(k);
    const auto frame=session::current();
    if(!frame.identified()||!frame.host)return reject("host_session_unverified");
    // 3015B7 branches directly to the epilogue when gathering is off.
    // A disabled drain must never leave an undeliverable command in the AI.
    std::uint8_t gather{};
    if(!Read(base+0x2a357d0,gather)||!gather)return reject("native_ai_gather_disabled");
    const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    const auto ai=hostAi(country,actor);
    if(!ai)return reject("native_ai_controller_unverified");
#ifdef M56_PRODUCTION
    if(adapter&&effects::handles(method,p)){
        const auto need=missions::required(method,p);
        if((ready.load()&need)!=need)return reject("paired_execution_observer_unavailable");
        Command command;
        J out=J::object();
        if(auto why=effects::prepare(image,country,frame.local,operation,method,p,command.value,out)){
            auto denied=reject(why);
            if(out.is_object()){
                if(out.contains("reason")&&out.at("reason").is_string())denied["native_reason"]=out.at("reason");
                 for(auto key:{"native_explanation","native_valid","native_checked","planet_id","starbase_id","megastructure_id","army_count","manifest_limit",
                    "army_ids","rejected_army_ids","rejected_count","member_validation_complete","colony_id","embarked_count",
                    "species_id","source_species_id","authority_key","eligibility_reason","reform_cost_unity_raw"})
                    if(out.contains(key))denied[key]=out.at(key);
            }
            return denied;
        }
        Id prior{};
        if(session::current()!=frame||hostAi(country,actor)!=ai||!Read(ai+0x55c,prior)||prior>4096||
           !Read(base+0x2a357d0,gather)||!gather||targetCountry()!=country||!p0::can_submit(country,4)){
            effects::retire(operation);
            return reject("native_scope_changed");
        }
        const auto address=std::exchange(command.value,Ptr{});
        const bool appended=transfer(ai,address)&&queued(ai,address,prior);
        effects::posted(appended);
        out.update({{"operation_id",operation},{"submitted",appended?J(true):J(nullptr)},{"do_not_retry",true},
            {"status",appended?"submitted":"outcome_unknown"},{"execution_stage","awaiting_dual_execute"}});
        if(!appended)out["reason"]="ai_queue_append_unconfirmed";
        return out;
    }
    if(method=="recruit_army"){
        Command command;
        Witness w{0,4,country,frame.local,0,{{"operation_id",operation},{"stage","submitted"},{"executed",false}}};
        if(auto why=recruit::PrepareMultiplayer(image,country,p,command.value,w.data))return reject(why);
        Id prior{};
        if(session::current()!=frame||hostAi(country,actor)!=ai||!Read(ai+0x55c,prior)||prior>4096||
           !Read(base+0x2a357d0,gather)||!gather||targetCountry()!=country||!p0::can_submit(country,4)||
           !payload(w,command.value))return reject("native_scope_changed");
        return commit(std::move(w),command,ai,prior,transfer);
    }
    if(adapter){
        Command command;
        J out=J::object();
        if(auto why=missions::prepare(image,country,frame.local,adapter,p,command.value,out))return reject(why);
        Id prior{};
        if(session::current()!=frame||hostAi(country,actor)!=ai||!Read(ai+0x55c,prior)||prior>4096||
           !Read(base+0x2a357d0,gather)||!gather||targetCountry()!=country||!p0::can_submit(country,4))
            return reject("native_scope_changed");
        if(!missions::arm(command.value,operation,out))return reject("native_order_or_fleet_changed");
        const auto address=std::exchange(command.value,Ptr{});
        const bool appended=transfer(ai,address)&&queued(ai,address,prior);
        missions::appendConfirmed(appended);
        out.update({{"operation_id",operation},{"submitted",appended?J(true):J(nullptr)},{"do_not_retry",true},
            {"status",appended?"submitted":"outcome_unknown"},{"execution_stage","awaiting_dual_execute"}});
        if(!appended)out["reason"]="ai_queue_append_unconfirmed";
        return out;
    }
#else
    if(adapter)return reject("native_scope_unavailable");
#endif
    if(p.contains("force")&&!p.at("force").is_boolean())return reject("invalid_force");
    Witness w;
    w.bit=bit;
    w.country=country;
    w.source=frame.local;
    w.data={{"method",method},{"country_id",country},{"operation_id",operation},
            {"stage","submitted"},{"executed",false}};
    Id queue=InvalidId;
    Ptr technology{};
    construction::Buildable buildable{};
    if(bit==1){
        for(const auto& [k,v]:p.items())
            if(k!="planet_id"&&k!="construction_type"&&k!="construction_key"&&k!="zone_id"&&k!="zone_slot_id"&&k!="district_id"&&k!="force"&&k!="building_id"&&k!="deposit_id"&&k!="commit")
                return reject("unexpected_construction_parameter");
        const auto planet=number(p,"planet_id");
        const auto type=p.value("construction_type",""),key=p.value("construction_key","");
        const bool zoning=type=="zone",swap=type=="replace_district",blocker=type==construction::BlockerAction;
        const auto deposit=number(p,"deposit_id");
        if(blocker?(deposit==InvalidId||p.contains("zone_id")):p.contains("deposit_id"))
            return reject("clear_deposit_blocker_fields_mismatch");
        if(swap?(p.contains("zone_id")||p.contains("building_id")||!yes(p,"commit")):p.contains("district_id"))
            return reject("replacement_district_fields_mismatch");
        if(zoning?(p.contains("zone_id")||p.contains("building_id")||!yes(p,"commit")):p.contains("zone_slot_id"))
            return reject("zone_slot_fields_mismatch");
        const auto zone=number(p,swap?"district_id":zoning?"zone_slot_id":"zone_id");
        const bool upgrading=construction::EditsBuilding(type);
        const auto building=number(p,"building_id");
        if(!swap&&!zoning&&(upgrading?(building==InvalidId||!yes(p,"commit")):(p.contains("commit")||p.contains("building_id"))))
            return reject("upgrade_building_fields_mismatch");
        if(planet==InvalidId||(!blocker&&key.empty())||key.size()>256||key.find('\0')!=key.npos||
           (!upgrading&&!zoning&&!swap&&!blocker&&type!="building"&&type!="district")||(!blocker&&(type!="district"?zone==InvalidId:p.contains("zone_id"))))
            return reject("invalid_construction_target");
        const auto entry=construction::ResolvePlanet(base,country,planet);
        const auto& live=entry.target;
        if(!entry.reason.empty()||!live.colony||!live.carrier||live.carrier_id==InvalidId||
           bool(live.planet)==bool(live.ship)||live.country!=actor||!live.queue||
           live.country_id!=country||live.planet_id!=planet||live.queue_id==InvalidId)
            return reject("planet_or_queue_unavailable");
        Id payer{};
        std::uint8_t custom{};
        if(!Read(live.queue+0x50,custom)||custom>1||!Read(live.queue+(custom?0x58:0x30),payer)||payer!=country)
            return reject("foreign_or_unreadable_payer");
        const auto prepared=construction::Prepare(base,live,type,key,
            zone==InvalidId?std::nullopt:std::optional<Id>(zone),false,UINT32_MAX,building,deposit);
        if(prepared.status!="valid"){
            auto rejected=reject(prepared.status);
            if(blocker&&!prepared.reason.empty())rejected["native_reason"]=prepared.reason;
            return rejected;
        }
        buildable=prepared.value;
        if(blocker){
            if(buildable.vtable!=base+construction::BlockerTable||static_cast<Id>(buildable.definition)!=deposit||
                buildable.definition>>32!=live.colony_id)return reject("blocker_buildable_unverified");
            w.data["deposit_id"]=deposit;
        }else if(!buildable.definition||buildable.colony_id!=live.colony_id||
           buildable.vtable!=base+(swap?construction::ReplaceDistrictTable:type=="district"?sdk::vt::CBuildableDistrict:zoning?construction::ZoneTable:construction::BuildingTable(type))||
           (zoning?(buildable.zone_id==InvalidId||buildable.building_id!=zone):(!swap&&type!="district"&&(buildable.zone_id!=zone||buildable.building_id!=building))))
            return reject("buildable_unverified");
        queue=live.queue_id;
        if(swap){
            auto src=construction::ReplacementSource(base,live,zone);
            if(!src)return reject("district_source_unavailable");
            w.data.update({{"source_district_id",zone},{"previous_district_key",src->key}});
        }
        if(zoning)w.data.update({{"district_id",buildable.zone_id},{"zone_slot_id",zone}});
        if(upgrading)w.data["building_id"]=building;
        w.data["carrier_id"]=live.carrier_id;
        if(live.ship)w.data["ship_id"]=live.carrier_id;
        w.data.update({{"construction_type",type},{"construction_key",blocker?prepared.key:key},{"queue_id",queue},
            {"planet_id",planet},{"colony_id",live.colony_id},{"zone_id",swap||zoning||zone==InvalidId?J(nullptr):J(zone)},
            {"cost_raw",prepared.cost_raw},{"charge_confirmed",false},{"charge_raw",nullptr}});
    }
    Command command;
    if(!command.prepare(bit,country,queue,technology,buildable)||!payload(w,command.value))
        return reject("native_validation_failed");
    Id prior{};
    if(session::current()!=frame||hostAi(country,actor)!=ai||!Read(ai+0x55c,prior)||prior>4096||
       targetCountry()!=country||!p0::can_submit(country,bit))return reject("native_scope_changed");
    return commit(std::move(w),command,ai,prior,transfer);
}

#endif
void origin(Ptr command) noexcept {
#ifdef M56_PRODUCTION
    missions::observe(command,missions::Stage::origin);
    effects::observe(command,1);
#endif
    try {
        if(!ready.load()||!isHost)return;
        Witness sample;
        if(!header(command,sample,false))return;
        std::unique_lock lock(gate,std::try_to_lock);
        if(!lock)return;
        auto& w=orders[sample.bit-1];
        if(!same(w,sample)||w.identity!=command)return;
        // A validation rejection can destroy a command before broadcast.
        // Never attribute a later allocation at the same address to it.
        if(w.data.at("stage")!="submitted"||!payload(w,command)){
            w.identity=0;
            w.data["stage"]="outcome_unknown";
            return;
        }
        w.data["stage"]="origin";
        w.data["source"]=sample.source;
    }catch(...){}
}
void broadcast(Ptr command) noexcept {
#ifdef M56_PRODUCTION
    missions::observe(command,missions::Stage::broadcast);
    effects::observe(command,2);
#endif
    try {
        if(!ready.load()||!isHost)return;
        Witness sample;
        if(!header(command,sample,true))return;
        std::unique_lock lock(gate,std::try_to_lock);
        if(!lock)return;
        auto& w=orders[sample.bit-1];
        if(w.identity!=command||w.country!=sample.country||w.source!=sample.source||w.sequence||
           w.data.at("stage")!="origin"||!payload(w,command))return;
        w.sequence=sample.sequence;
        w.data["sequence"]=w.sequence;
        w.data["stage"]="broadcast";
    }catch(...){}
}
void receive(Ptr command) noexcept {
#ifdef M56_PRODUCTION
    missions::observe(command,missions::Stage::received);
    effects::observe(command,3);
#endif
    try {
        if(!ready.load()||isHost)return;
        Witness sample;
        if(!header(command,sample,true))return;
        sample.data={{"method",sample.bit==1?"queue_construction":sample.bit==4?"recruit_army":sample.bit==3?"cancel_research":"set_research"},
            {"country_id",sample.country},{"sequence",sample.sequence},{"source",sample.source},
            {"stage","receive"},{"executed",false}};
        if(sample.bit==2||sample.bit==3){
            auto key=engine::DefinitionKey(Pointer(command+research::technology));
            if(key.empty())return;
            sample.data["tech_key"]=key;
        }
        std::unique_lock lock(gate,std::try_to_lock);
        if(!lock||match(sample))return;
        recent[writeIndex++%recent.size()]=std::move(sample);
    }catch(...){}
}
bool expectsBuild(Ptr command) noexcept {
#ifdef M56_PRODUCTION
    if(effects::expectsYard(command))return true;
#endif
    try{
        Witness needle;
        if(!header(command,needle,true)||(needle.bit!=1&&needle.bit!=4))return false;
        std::unique_lock lock(gate,std::try_to_lock);
        if(!lock)return false;
        auto w=match(needle);
        return w&&w->identity==command&&w->data.at("stage")== (isHost?"broadcast":"receive")&&
            (!isHost||payload(*w,command));
    }catch(...){return false;}
}
void executed(const J& e) noexcept {
    try {
#ifdef M56_PRODUCTION
        if(e.at("build_type")=="military_ship"||e.at("build_type")=="civilian_ship"||e.at("build_type")=="colony_ship"){
            const auto& before=e.at("before");const auto& after=e.at("after");
            const auto c=number(e,"country"),queue=number(e,"queue"),item=number(after,"inserted_item_id");
            if(e.at("event")!="execute"||e.at("ai")!=1||c!=targetCountry()||queue==InvalidId||item==InvalidId||
               !yes(before,"valid")||!yes(after,"valid")||before.at("humans")!=0||after.at("humans")!=0||
               before.at("roster_humans")!=0||after.at("roster_humans")!=0||
               before.at("starbase_id")!=after.at("starbase_id")||after.at("starbase_id")!=e.at("starbase_id"))return;
            effects::yardResult(e,paid(item,c,queue,before.at("balances"),after.at("balances")));
            return;
        }
#endif
        const bool army=e.at("build_type")=="army",blocker=e.at("build_type")==construction::BlockerAction;
        if(!(ready.load()&1)||e.at("event")!="execute"||e.at("ai")!=1||
           (!army&&!blocker&&e.at("build_type")!="district"&&e.at("build_type")!="building"&&e.at("build_type")!="zone"&&e.at("build_type")!="replace_district"&&!construction::EditsBuilding(e.value("build_type",""))))return;
        Witness sample;
        sample.bit=army?4:1;sample.country=number(e,"country");sample.source=number(e,"source");sample.sequence=number(e,"serial");
        if(sample.country!=targetCountry()||sample.source==InvalidId||!sample.sequence||sample.sequence==InvalidId)return;
        const auto& before=e.at("before");
        const auto& after=e.at("after");
        const auto id=number(after,"inserted_item_id"),queue=number(e,"queue");
        if(!yes(before,"valid")||!yes(after,"valid")||before.at("humans")!=0||after.at("humans")!=0||
           before.at("roster_humans")!=0||after.at("roster_humans")!=0||id==InvalidId||queue==InvalidId||
           before.at("planet")!=after.at("planet")||number(before,"ship_id")!=number(after,"ship_id"))return;
        const auto ship=number(after,"ship_id"),planet=number(after,"planet");
        if((ship==InvalidId)==(planet==InvalidId)||((army||blocker)&&ship!=InvalidId))return;
        const auto carrier=ship==InvalidId?planet:ship;
        const J zone=e.contains("zone_id")?e.at("zone_id"):J(nullptr);
        const auto charge=paid(id,sample.country,queue,before.at("balances"),after.at("balances"));
        std::unique_lock lock(gate,std::try_to_lock);
        if(!lock)return;
        auto w=match(sample);
        if(!w||w->data.at("stage")!=(isHost?"broadcast":"receive"))return;
        auto& data=w->data;
        if(army){
            if(number(e,"species_id")==InvalidId||
               (isHost&&(data.at("army_type")!=e.at("key")||data.at("species_id")!=e.at("species_id")||
               data.at("planet_id")!=after.at("planet")||data.at("colony_id")!=e.at("colony")||data.at("queue_id")!=queue)))return;
            data.update({{"stage","executed"},{"executed",true},{"item_id",id},{"queue_id",queue},
                {"planet_id",after.at("planet")},{"colony_id",e.at("colony")},{"species_id",e.at("species_id")},
                {"army_type",e.at("key")},{"charge_raw",charge},{"charge_confirmed",charge.is_object()}});
            w->identity=0;
            return;
        }
        if(e.at("build_type")=="replace_district"){
            auto entry=construction::ResolveColony(base,sample.country,number(e,"colony"));
            if(!entry.reason.empty()||entry.target.carrier_id!=carrier||entry.target.queue_id!=queue)return;
            auto src=construction::DistrictByKey(base,entry.target,e.value("previous_district_key",""));
            if(!src||(isHost&&(data.at("source_district_id")!=src->id||data.at("previous_district_key")!=src->key)))return;
            data.update({{"source_district_id",src->id},{"previous_district_key",src->key}});
        }
        if(e.at("build_type")=="zone"){
            for(auto key:{"district_id","zone_slot_id"}){
                if(number(e,key)==InvalidId||(isHost&&data.at(key)!=e.at(key)))return;
                data[key]=e.at(key);
            }
        }
        if(construction::EditsBuilding(e.value("build_type",""))){
            const auto building=number(e,"building_id");
            if(building==InvalidId||(isHost&&data.at("building_id")!=building))return;
            data["building_id"]=building;
        }
        J constructionKey=nullptr;
        if(blocker){
            const auto deposit=number(e,"deposit_id");
            if(deposit==InvalidId||(isHost&&number(data,"deposit_id")!=deposit))return;
            const auto object=engine::Resolve(base,sdk::db::CDeposit,sdk::rt::CDeposit_id,deposit);
            const auto key=object?engine::DefinitionKey(Pointer(object+sdk::ent::CDeposit::type)):std::string{};
            constructionKey=key.empty()&&isHost?data.at("construction_key"):J(key);
            data["deposit_id"]=deposit;
            data["planet_id"]=planet;
        }else constructionKey=e.at("key");
        if(isHost&&((!blocker&&data.at("construction_key")!=constructionKey)||data.at("construction_type")!=e.at("build_type")||
           data.at("carrier_id")!=carrier||number(data,"ship_id")!=ship||data.at("colony_id")!=e.at("colony")||
           data.at("zone_id")!=zone||data.at("queue_id")!=queue))return;
        data.update({{"stage","executed"},{"executed",true},{"item_id",id},{"queue_id",queue},
            {"carrier_id",carrier},{"colony_id",e.at("colony")},{"zone_id",zone},
            {"construction_type",e.at("build_type")},{"construction_key",constructionKey},
            {"charge_raw",charge},{"charge_confirmed",charge.is_object()}});
        if(ship!=InvalidId)data["ship_id"]=ship;
        if(isHost&&charge.is_object()&&data.at("cost_raw").is_object())
            data["charge_matches_quote"]=charge==data.at("cost_raw");
        w->identity=0;
#ifdef M56_PRODUCTION
        trackConstruction(*w);
#endif
    }catch(...){}
}
void retire(const std::string& operation) noexcept {
    // Release the transient collector slot only after the world-bound ledger
    // accepted a terminal result. Unknown submissions must stay fenced.
#ifdef M56_PRODUCTION
    missions::retire(operation);
    effects::retire(operation);
#endif
    std::lock_guard lock(gate);
    for(auto& w:orders){
        if(!w.bit||!yes(w.data,"executed")||!w.data.contains("operation_id")||
           w.data.at("operation_id")!=operation)continue;
        w={};
    }
}
bool queueAlreadyDelivered(const J& proof) noexcept{
#ifdef M56_PRODUCTION
    try{
        if(effects::queueAlreadyDelivered(proof))return true;
        std::lock_guard lock(gate);
        return std::ranges::any_of(constructionWatches,[&](const auto& w){
            return w.owner==number(proof,"country_id")&&w.queue==number(proof,"queue_id")&&
                w.item==number(proof,"queue_item_id")&&(!w.dual.is_null()||yes(w.sample,"entity_delta_observed"));
        });
    }catch(...){return true;}
#else
    (void)proof;return false;
#endif
}
void stopCancelledQueue(const J& proof) noexcept{
#ifdef M56_PRODUCTION
    try{
        if(!yes(proof,"execution_verified")||!yes(proof,"cancellation_confirmed")||
           !yes(proof,"full_queue_transition_verified")||proof.value("action","")!="cancel_queue")return;
        effects::stopCancelledQueue(proof);
        std::lock_guard lock(gate);
        if(!isHost)return;
        std::erase_if(constructionWatches,[&](const auto& w){
            return w.owner==number(proof,"country_id")&&w.source==number(proof,"original_queue_source")&&
                w.serial==number(proof,"original_queue_sequence")&&w.queue==number(proof,"queue_id")&&
                w.item==number(proof,"queue_item_id")&&w.dual.is_null();
        });
    }catch(...){}
#else
    (void)proof;
#endif
}
void followBuild(const J& events,J* operation){
#ifdef M56_PRODUCTION
    std::lock_guard lock(gate);
    if(!isHost){
        if(!operation)for(const auto& row:events)if(row.contains("construction_resume")){
            resumeConstruction(row.at("construction_resume"));
            break;
        }
        return;
    }
    if(operation&&yes(*operation,"prior_pair")&&operation->value("method","")=="queue_construction"&&
       yes(*operation,"execution_verified")&&yes(*operation,"queue_item_confirmed")&&
       yes(*operation,"queued_effect_verified")&&!yes(*operation,"completion_confirmed")&&
       !yes(*operation,"cancellation_confirmed")){
        resumeConstruction(*operation);
        (*operation)["rejoin_observation"]="original_item_not_reobserved";
    }
    for(auto& w:constructionWatches){
        if(operation){
            if(operation->value("method","")!="queue_construction"||!yes(*operation,"execution_verified")||
               yes(*operation,"completion_confirmed")||yes(*operation,"cancellation_confirmed")||!w.same(*operation))continue;
            if(yes(*operation,"prior_pair"))
                (*operation)["rejoin_observation"]=w.peer.is_null()?"host_only":"both_observers";
            (*operation)["construction_readback"]={{"local",w.sample},{"peer",w.peer},{"same_entity_delta",!w.dual.is_null()},
                {"basis","unique_queue_item_exit_and_matching_entity_gain"},{"direct_builder_attribution",false}};
            if(w.sample.is_object()){
                for(auto key:{"last_progress_raw","progress_needed_raw","readback_limit"})
                    if(w.sample.contains(key))(*operation)[key]=w.sample.at(key);
                if(w.terminal&&w.dual.is_null())(*operation)["lifecycle_phase"]="queue_exit_unconfirmed";
            }
            return;
        }
        if(!w.dual.is_null())continue;
        const J* match=nullptr;
        for(const auto& r:events)if(r.contains("construction_follow")&&w.same(r.at("construction_follow"))){
            if(match){match=nullptr;break;}
            match=&r.at("construction_follow");
        }
        if(match){w.peer=*match;w.resume=nullptr;w.compare();}
    }
#endif
}
J observations(){
    J result=J::array();
#ifdef M56_PRODUCTION
    missions::collect(result);
    effects::collect(result);
    recruit::BirthReceipts(result);
#endif
    std::lock_guard lock(gate);
#ifdef M56_PRODUCTION
    if(!constructionWatches.empty()){
        auto& w=constructionWatches[nextBuild++%constructionWatches.size()];
        w.observe();
        if(isHost&&!w.terminal&&w.resume.is_object())result.push_back({{"construction_resume",w.resume}});
        if(!isHost&&w.sample.is_object())result.push_back({{"construction_follow",w.sample}});
    }
#endif
    if(isHost){
        for(const auto& w:orders)if(w.bit)result.push_back(w.data);
    }else{
        for(const auto& w:recent)if(w.bit&&yes(w.data,"executed"))result.push_back(w.data);
    }
    return result;
}
}
