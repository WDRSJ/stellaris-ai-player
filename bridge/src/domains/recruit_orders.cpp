#include "domains/recruit_orders.hpp"
#ifdef M56_PRODUCTION
#include "core/m56_evidence.hpp"
#include "core/native_session.hpp"
#endif
#include "domains/army_type.hpp"
#include "domains/charge_readback.hpp"
#include "domains/armies.hpp"
#include "domains/fleet_native.hpp"
#include <MinHook.h>
#include <intrin.h>
#include <array>
#include <algorithm>
#include <set>

namespace ai_player::recruit {
namespace {
namespace cmd=sdk::cmd::add_buildable_to_queue_command;
namespace qi=sdk::ent::CConstructionQueueItem;
namespace ent=sdk::ent;
namespace rt=sdk::rt;
using engine::InvalidId;
using engine::Pointer;
using engine::Resolve;
using engine::Read;

constexpr Address FinishRva=0xB1F750, BirthRva=0x306CE0;
using FinishFn=Address(*)(Address,Address,std::uint8_t);
using BirthFn=Address(*)(Address,Address,Address,Address,Address,Address);
std::atomic<FinishFn> finish{};
std::atomic<BirthFn> create{};
std::atomic<Address> installed{};
std::array<std::atomic<std::weak_ptr<Ticket>>,128> watching{};
struct Context {Address payload,item;};
thread_local Context finishing{};
#ifdef M56_PRODUCTION
std::atomic<Address> validationEntry{};
struct Birth {
    std::uint64_t epoch{};
    Ref country{},colony{},species{},queue{},item{},unit{};
};
std::array<Birth,128> births{};
unsigned nextBirth{};
std::mutex birthLock;
#endif
bool Is(Address p,Ref v) noexcept {Ref r{};return Read(p,r) && r==v;}
bool Matches(Address b,const Ticket& t) noexcept {
    const auto item=Resolve(b,sdk::db::CConstructionQueueItem,8,t.item);
    return item && t.payload && Pointer(item+qi::back)==t.payload &&
        Is(item+qi::queue,t.queue) && (Is(item+qi::paying_country,t.country) || Is(item+qi::paying_country,InvalidId)) &&
        Pointer(t.payload)==b+sdk::vt::CBuildableArmy && Pointer(t.payload+8)==t.type &&
        Is(t.payload+0x10,t.species) && Is(t.payload+0x18,t.colony) && Is(t.payload+0x20,InvalidId);
}
// 4.6.2: vslot 4 receives the exact payload. Only its call at B1F90D
// produces the returned CArmy used at B1F972. Keep nesting thread-local.
Address OnFinish(Address payload,Address item,std::uint8_t flag) {
    struct Restore { Context old; ~Restore(){finishing=old;} } restore{finishing};
    finishing=reinterpret_cast<Address>(_ReturnAddress())==installed.load()+0x89F51E ?
        Context{payload,item}:Context{};
    return finish.load()(payload,item,flag);
}
void Capture(Address b,Address caller,Address payload,Address actor,Address colony,Address species,
             Address type,Address army) noexcept {
    if (!b || caller!=b+0xB1F912 || !payload || !army || !actor || !species || !colony) return;
    const auto idler=Pointer(b+sdk::glob::g_CurrentInGameIdler);
    std::uint8_t mp{}; Address loading{};
    Ref id{};
#ifdef M56_PRODUCTION
    if(idler&&Read(idler+rt::CGameIdler_is_multiplayer,mp)&&mp==1){
        const auto frame=m56::session::current();
        const auto c=m56::targetCountry();
        const auto item=finishing.item;
        Birth r{frame.epoch,c};
        if(!frame.identified()||c==InvalidId||!item||!authority::Actor(b,c,actor)||
           !Read(b+sdk::glob::s_pLoadGameProgress,loading)||loading||
           !Read(item+8,r.item)||Resolve(b,sdk::db::CConstructionQueueItem,8,r.item)!=item||
           !Read(item+qi::queue,r.queue)||!Is(item+qi::paying_country,c)||Pointer(item+qi::back)!=payload||
           Pointer(payload)!=b+sdk::vt::CBuildableArmy||Pointer(payload+8)!=type||!Is(payload+0x20,InvalidId)||
           !Read(payload+0x10,r.species)||Resolve(b,sdk::db::CSpecies,rt::CSpecies_id,r.species)!=species||
           !Read(payload+0x18,r.colony)||Resolve(b,sdk::db::CColony,rt::CColony_id,r.colony)!=colony||
           !Read(army+rt::CArmy_id,r.unit)||Resolve(b,sdk::db::CArmy,rt::CArmy_id,r.unit)!=army||
           !Is(army+ent::CArmy::owner,c)||!Is(army+ent::CArmy::species,r.species)||Pointer(army+ent::CArmy::type)!=type)return;
        std::unique_lock lock(birthLock,std::try_to_lock);
        if(lock)births[nextBirth++%births.size()]=r;
        return;
    }
#endif
    if(!idler || !Read(idler+rt::CGameIdler_is_multiplayer,mp) || mp ||
        !Read(b+sdk::glob::s_pLoadGameProgress,loading) || loading ||
        !Read(army+rt::CArmy_id,id) || id==InvalidId || Resolve(b,sdk::db::CArmy,rt::CArmy_id,id)!=army) return;
    for(auto& slot:watching) {
        auto t=slot.load().lock();
        if(!t || !finishing.item || Resolve(b,sdk::db::CConstructionQueueItem,8,t->item)!=finishing.item || t->payload!=payload || t->type!=type || !t->world || Pointer(b+sdk::glob::g_CurrentGameState)!=t->world ||
           !authority::Actor(b,t->country,actor) || !Is(colony+rt::CColony_id,t->colony) ||
           Resolve(b,sdk::db::CColony,rt::CColony_id,t->colony)!=colony ||
           Resolve(b,sdk::db::CSpecies,rt::CSpecies_id,t->species)!=species || !Matches(b,*t)) continue;
        Ref empty=InvalidId;
        if(!t->born.compare_exchange_strong(empty,id) && empty!=id) t->conflict=true;
    }
}
Address OnBirth(Address mgr,Address owner,Address col,Address sp,Address type,Address name) {
    const auto caller=reinterpret_cast<Address>(_ReturnAddress());
    const auto army=create.load()(mgr,owner,col,sp,type,name);
    if(finishing.item && mgr==Pointer(installed.load()+sdk::glob::g_CurrentGameState)) Capture(installed.load(),caller,finishing.payload,owner,col,sp,type,army);
    return army;
}
bool Profile(Address b) noexcept {
    return army_type::Verified(b) && Pointer(b+0x89F516)==0x2050ff018b48d78bULL && Pointer(b+sdk::vt::CBuildableArmy+32)==b+FinishRva &&
        Pointer(b+cmd::kVtableRva)==b+0xBDC1C0 && Pointer(b+cmd::kVtableRva+64)==b+0xBDC3B0 &&
        Pointer(b+0x46E610)==0x8b4820ec83485340ULL && Pointer(b+0xBDC150)==0x8b4820ec83485340ULL &&
        Pointer(b+0xBDC1C0)==0x83485708245c8948ULL &&
        (Pointer(b+0xBDC3B0)==0x8d4860ec83485540ULL
#ifdef M56_PRODUCTION
         || (validationEntry.load()&&Pointer(b+0xBDC3B0)==validationEntry.load())
#endif
        ) &&
        Pointer(b+0xBDC5B0)==0x57565520245c8948ULL && Pointer(b+0xBDC6E6)==0x8b4890ffcc1e65e8ULL &&
        Pointer(b+0xB1F90D)==0xf08b48ff7e73cee8ULL && Pointer(b+0xB1F96C)==0xa9e8cf8b48d68b48ULL;
}
struct Payload { Address vt,type; Ref species,pad1,colony,pad2,base,pad3; };
struct Command { Address vt; Ref header[6]; Address payload; Ref country,queue; };
static_assert(sizeof(Payload)==40 && sizeof(Command)==cmd::kSize && offsetof(Command,payload)==32);
struct Api {
    Address (*clone)(const Payload*);
    Command* (*init)(Command*,Ref,Ref,Address*);
    Address (*drop)(Command*,unsigned);
    bool (*check)(const Command*,void*);
    Ref* (*execute)(Command*,Ref*);
};
// 46E610 clones via the game's allocator. BDC150 takes ownership. BDC681
// transfers that pointer exactly once to 89E550, never a stack quote.
struct Prepared {
    Command cmd{};
    Api api;
    bool initialized{};
    bool Prepare(Address b,Ticket& t) noexcept {
        __try {
            Payload src{b+sdk::vt::CBuildableArmy,t.type,t.species,0,t.colony,0,InvalidId,0};
            Address p=api.clone(&src);
            if(!p) return false;
            t.payload=p;
            initialized=api.init(&cmd,t.country,t.queue,&p)==&cmd;
            return initialized && !p && cmd.payload==t.payload && cmd.vt==b+cmd::kVtableRva &&
                cmd.country==t.country && cmd.queue==t.queue && api.check(&cmd,nullptr);
        } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
    bool Send(Ticket& t) noexcept {
        __try {return api.execute(&cmd,&t.item)==&t.item && !cmd.payload && t.item!=InvalidId;}
        __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    }
    void Drop() noexcept {
        __try {if(initialized) api.drop(&cmd,0);}
        __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    ~Prepared(){Drop();}
};
std::optional<std::set<Ref>> QueueIds(Address b,const Ticket& t) {
    const auto q=Resolve(b,sdk::db::CConstructionQueue,rt::CConstructionQueue_id,t.queue);
    if(!q || !Is(q+ent::CConstructionQueue::owner,t.country)) return {};
    auto at=q+ent::CConstructionQueue::items;
    Ref n{};
    if(!Read(at+rt::CPdxArray_count,n) || n>4096) return {};
    const auto data=Pointer(at+rt::CPdxArray_data);
    std::set<Ref> ids;
    for(Ref i=0;i<n;++i) {
        Ref id{};
        if(!data || !Read(data+4*i,id) || id==InvalidId || !ids.insert(id).second) return {};
    }
    if(!Is(at+rt::CPdxArray_count,n) || Pointer(at+rt::CPdxArray_data)!=data) return {};
    return ids;
}
Address FindType(Address b,const std::string& key) {
    const auto db=Pointer(b+sdk::glob::TGameDatabase_CArmyTypeDatabase_pInstance);
    Ref n{};
    if(!db || !Read(db+rt::TGameDatabase_count,n) || n>65536) return 0;
    auto list=Pointer(db+rt::TGameDatabase_items);
    Address found{};
    for(Ref i=0;list && i<n;++i){
        const auto type=Pointer(list+8*i);
        if(type && engine::DefinitionKey(type)==key){
            if(found) return 0;
            found=type;
        }
    }
    return found;
}
}
bool Available(Address b) noexcept {return b && installed.load()==b && Profile(b);}
#ifdef M56_PRODUCTION
void BindValidation(Address image) noexcept {
    // Only the shared m51 preflight + MH_ApplyQueued success path calls this.
    auto entry=Pointer(image+0xbdc3b0);
    if((entry&255)==0xe9&&(entry>>48)==0x8d48)validationEntry=entry;
}
static bool PrepareNative(Address b,Ref c,Ref queue,Ref colony,Ref species,Address type,Address& command) noexcept {
    __try {
        // The MP collector requires an owned command. The SP stack command
        // and its local executor are never used. 46E610 clones the payload.
        command=reinterpret_cast<Address(*)()>(b+cmd::kFactoryRva)();
        std::uint8_t ai{};
        if(!command||Pointer(command)!=b+cmd::kVtableRva||!Is(command+8,InvalidId)||
            !Read(command+0x16,ai)||ai||!Is(command+0x18,0)||Pointer(command+0x20)||
            !Is(command+cmd::country,InvalidId)||!Is(command+cmd::queue,InvalidId))return false;
        Payload src{b+sdk::vt::CBuildableArmy,type,species,0,colony,0,InvalidId,0};
        auto owned=reinterpret_cast<Address(*)(const Payload*)>(b+0x46e610)(&src);
        if(!owned)return false;
        *reinterpret_cast<Address*>(command+0x20)=owned;
        *reinterpret_cast<Ref*>(command+cmd::country)=c;
        *reinterpret_cast<Ref*>(command+cmd::queue)=queue;
        return Pointer(owned)==src.vt&&Pointer(owned+8)==type&&Is(owned+0x10,species)&&
            Is(owned+0x18,colony)&&Is(owned+0x20,InvalidId)&&
            reinterpret_cast<bool(*)(Address,void*)>(b+0xbdc3b0)(command,nullptr);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
const char* PrepareMultiplayer(Address b,Ref c,const Json& p,Address& command,Json& out){
    const auto number=[&](const char* k){return p.contains(k)&&p.at(k).is_number_integer()&&
        p.at(k)>=0&&p.at(k)<InvalidId?p.at(k).get<Ref>():InvalidId;};
    const auto planet=number("planet_id"),species=number("species_id");
    if(!Available(b)||p.size()!=5||planet==InvalidId||species==InvalidId||!m56::yes(p,"commit")||
       !p.contains("build_token")||!m56::token(p.at("build_token"))||!p.contains("army_type")||
       !p.at("army_type").is_string())return "invalid_recruitment_request";
    const auto key=p.at("army_type").get<std::string>();
    const auto options=MultiplayerOptions(b,c,{{"planet_id",planet},{"species_id",species},{"army_type",key},
        {"detail",false},{"limit",1}});
    if(!m56::yes(options,"readback_complete")||options.at("options").size()!=1||
       !m56::yes(options.at("options")[0],"native_valid")||!options.at("options")[0].contains("cost_raw"))
        return "native_recruitment_quote_unavailable";
    const auto colony=options.at("colony_id").get<Ref>(),queue=options.at("army_queue_id").get<Ref>();
    const auto target=Resolve(b,sdk::db::CPlanet,rt::CPlanet_id,planet);
    const auto q=Resolve(b,sdk::db::CConstructionQueue,rt::CConstructionQueue_id,queue);
    const auto type=FindType(b,key);
    std::uint8_t custom{},disabled{};
    if(!target||!Is(target+ent::CPlanet::controller,c)||!Is(target+ent::CPlanet::owner,c)||
       !Is(target+ent::CPlanet::colony,colony)||army_type::Candidate(type)!=true||!q||
       !Read(q+ent::CConstructionQueue::disabled,disabled)||disabled||
       !Read(q+0x50,custom)||custom>1||!Is(q+(custom?0x58:0x30),c))return "recruitment_scope_changed";
    if(!PrepareNative(b,c,queue,colony,species,type,command))return "army_command_rejected";
    out.update({{"method","recruit_army"},{"country_id",c},{"planet_id",planet},{"colony_id",colony},
        {"queue_id",queue},{"army_type",key},{"species_id",species},{"build_token",p.at("build_token")},
        {"cost_raw",options.at("options")[0].at("cost_raw")},{"delivery_confirmed",false},{"charge_confirmed",false}});
    return nullptr;
}
void BirthReceipts(Json& events){
    const auto frame=m56::session::current();
    const auto c=m56::targetCountry();
    if(!frame.identified()||frame.host)return;
    std::lock_guard lock(birthLock);
    for(unsigned i=0;i<8&&i<nextBirth;++i){
        const auto& r=births[(nextBirth-1-i)%births.size()];
        if(r.epoch==frame.epoch&&r.country==c)events.push_back({{"method","army_birth"},{"country_id",c},
            {"colony_id",r.colony},{"species_id",r.species},{"queue_id",r.queue},{"item_id",r.item},{"army_id",r.unit}});
    }
}
void Delivery(Address b,Ref c,Json& op,const Json& remote){
    if(op.value("method","")!="recruit_army"||!m56::yes(op,"execution_verified")||
       op.at("country_id")!=c||!op.contains("queue_item_id"))return;
    const auto frame=m56::session::current();
    if(!frame.identified()||!frame.host)return;
    const auto item=op.at("queue_item_id").get<Ref>(),qid=op.at("queue_id").get<Ref>();
    Birth result{};
    {
        std::lock_guard lock(birthLock);
        for(const auto& r:births)if(r.epoch==frame.epoch&&r.country==c&&r.item==item&&r.queue==qid&&
            r.species==op.at("species_id")&&r.colony==op.at("colony_id")){
            if(result.epoch)return;
            result=r;
        }
    }
    Ticket t;t.country=c;t.item=item;t.queue=qid;
    const auto ids=QueueIds(b,t);
    if(!ids)return;
    if(ids->contains(item)){op["delivery_state"]="in_queue";return;}
    op["delivery_state"]="birth_unconfirmed";
    if(!result.epoch)return;
    const auto unit=Resolve(b,sdk::db::CArmy,rt::CArmy_id,result.unit);
    if(!unit||!Is(unit+ent::CArmy::owner,c)||!Is(unit+ent::CArmy::species,result.species)||
       op.at("army_type")!=engine::DefinitionKey(Pointer(unit+ent::CArmy::type)))return;
    const auto roster=armies::List(b,c,{{"army_id",result.unit},{"limit",1},{"detail",true}});
    if(!m56::yes(roster,"readback_complete")||roster.at("armies").size()!=1||
       roster.at("armies")[0].at("army_id")!=result.unit)return;
    op["host_army"]=roster.at("armies")[0];op["delivery_state"]="host_birth_and_roster";
    if(!remote.is_array())return;
    unsigned count{};
    for(const auto& e:remote)if(e.is_object()&&e.value("method","")=="army_birth"&&e.value("item_id",InvalidId)==item&&
        e.value("country_id",InvalidId)==c&&e.value("queue_id",InvalidId)==qid&&
        e.value("colony_id",InvalidId)==result.colony&&e.value("species_id",InvalidId)==result.species){
        if(e.value("army_id",InvalidId)!=result.unit)return;
        ++count;
    }
    if(count==1)op.update({{"delivery_state","dual_birth_and_host_roster"},{"delivery_confirmed",true},{"army_id",result.unit}});
}
#endif
// AI workers may guard the specific queue only while a DSH order with
// a verified payload and item identity actually occupies it.
static bool HasMatchingOrder(Address b,Ref country,const Ref* queue) noexcept {
    if(!Available(b)) return false;
    for(auto& w:watching) if(auto t=w.load().lock();t && t->country==country && (!queue || t->queue==*queue) &&
        t->world==Pointer(b+sdk::glob::g_CurrentGameState) && t->born.load()==InvalidId &&
        !t->conflict.load() && Matches(b,*t)) return true;
    return false;
}
bool HasActiveOrder(Address b,Ref country) noexcept {return HasMatchingOrder(b,country,nullptr);}
bool HasOrder(Address b,Ref country,Ref queue) noexcept {return HasMatchingOrder(b,country,&queue);}
bool Install(Address b) noexcept {
    if(installed.load()) return Available(b);
    if(!Profile(b) || Pointer(b+FinishRva)!=0x57565510245c8948ULL ||
        Pointer(b+BirthRva)!=0x4c894c10245c8948ULL) return false;
    auto f=reinterpret_cast<void*>(b+FinishRva),c=reinterpret_cast<void*>(b+BirthRva);
    void *x{},*y{};
    if(MH_CreateHook(f,reinterpret_cast<void*>(OnFinish),&x)!=MH_OK || !x ||
       MH_CreateHook(c,reinterpret_cast<void*>(OnBirth),&y)!=MH_OK || !y) return false;
    finish.store(reinterpret_cast<FinishFn>(x));
    create.store(reinterpret_cast<BirthFn>(y));
    if(MH_EnableHook(c)!=MH_OK) return false;
    if(MH_EnableHook(f)!=MH_OK){MH_DisableHook(c);return false;}
    installed.store(b);
    return true;
}
void Remove() noexcept {
    if(auto b=installed.exchange(0)) {
        MH_DisableHook(reinterpret_cast<void*>(b+FinishRva));
        MH_DisableHook(reinterpret_cast<void*>(b+BirthRva));
    }
}
void Orders::Sync(const std::string& session) {
    if(scope!=session){orders.clear();scope=session;}
}
Json Orders::Submit(Address b,Ref c,const Json& params,const std::function<bool()>& live) {
    auto deny=[](const char* why){return Json{{"status","unavailable_action"},{"reason",why},{"submitted",false}};};
    if(scope.empty() || !live() || !Available(b)) return deny("army_delivery_observer_unavailable");
    const auto token=params.at("build_token").get<std::string>();
    const auto key=params.at("army_type").get<std::string>();
    const auto s=params.at("species_id").get<Ref>(),p=params.at("planet_id").get<Ref>();
    const auto id=std::make_pair(c,token);
    if(auto prior=orders.find(id);prior!=orders.end()){
        auto r=prior->second.receipt;
        if(r["planet_id"]!=p || r["species_id"]!=s || r["army_type"]!=key) return deny("build_token_conflict");
        r["duplicate_request"]=true;
        return r;
    }
    if(orders.size()>=4096) return deny("army_ledger_full");
    const auto options=Options(b,c,{{"planet_id",p},{"species_id",s},{"army_type",key},{"limit",32}});
    if(!options.value("readback_complete",false)) return deny(options.contains("reason") ?
        options.at("reason").get_ref<const std::string&>().c_str() : "army_readback_incomplete");
    if(options.at("options").size()!=1) return deny("army_type_not_in_catalog");
    const auto& option=options.at("options")[0];
    if(option.at("native_valid")!=true) return deny(option.at("native_valid")==false ?
        "native_validation_rejected" : "army_option_not_verified");
    auto t=std::make_shared<Ticket>();
    t->country=c;t->planet=p;t->colony=options.at("colony_id");t->queue=options.at("army_queue_id");
    t->species=s;t->type=FindType(b,key);t->world=Pointer(b+sdk::glob::g_CurrentGameState);
    const auto before=QueueIds(b,*t);
    if(army_type::Candidate(t->type)!=true || !before || !t->world) return deny("army_queue_unverified");
    Prepared transaction{{},{reinterpret_cast<decltype(Api::clone)>(b+0x46E610),
        reinterpret_cast<decltype(Api::init)>(b+0xBDC150),reinterpret_cast<decltype(Api::drop)>(b+0xBDC1C0),
        reinterpret_cast<decltype(Api::check)>(b+0xBDC3B0),reinterpret_cast<decltype(Api::execute)>(b+0xBDC5B0)}};
    if(!transaction.Prepare(b,*t)) return deny("native_army_command_rejected");
    auto free=std::ranges::find_if(watching,[](auto& slot){return slot.load().expired();});
    if(free==watching.end()) return deny("army_observer_full");
    Json receipt={{"status","outcome_unknown"},{"reason","army_queue_receipt_unconfirmed"},{"do_not_retry",true},
        {"country_id",c},{"planet_id",p},{"species_id",s},{"army_type",key},{"build_token",token},
        {"queue_id",t->queue},{"queue_item_id",nullptr},{"army_id",nullptr},{"submitted",nullptr},
        {"delivery_confirmed",false},{"mp_supported",false}};
    if(!live() || QueueIds(b,*t)!=before || !Available(b)) return deny("army_scope_changed");
    auto& order=orders.emplace(id,Order{t,receipt}).first->second;
    if(!live()){orders.erase(id);return deny("army_scope_changed");}
    // A returned fresh item ref is a candidate for reconciliation, not a
    // queue confirmation. Publish it once after native ownership transfer
    // so the exact Finish -> Birth callback survives a lost queue snapshot.
    const auto quote=option.find("cost_raw");
    const bool priced=quote!=option.end()&&quote->is_object();
    receipt["cost_raw"]=priced?*quote:Json(nullptr);
    receipt["estimated_days"]=option.at("estimated_days");
    receipt["charge_confirmed"]=false;
    receipt["charge_matches_quote"]=nullptr;
    const auto cash=charge::Read(b,t->world,c);
    if(!live()){orders.erase(id);return deny("army_scope_changed");}
    const bool issued=transaction.Send(*t);
    const auto afterCash=live()?charge::Read(b,t->world,c):charge::Snapshot{};
    auto compared=charge::Compare(cash,afterCash,priced?*quote:Json::object(),true,true);
    if(!priced)compared["charge_matches_quote"]=nullptr;
    receipt.update(compared);
    order.receipt=receipt;
    if(!issued || before->contains(t->item)) {order.metrics.Uncertain();return receipt;}
    free->store(t);
    auto uncertain=[&] {
        order.metrics.Uncertain();
        receipt.update({{"state","outcome_unknown"},{"queue_confirmed",false},
            {"delivery_readback_pending",true},{"recovery_required",true},
            {"recovery_action","reopen_original_queue_and_birth_without_resubmit"}});
        order.receipt=receipt;
        return receipt;
    };
    if(!live())return uncertain();
    auto after=QueueIds(b,*t);
    if(!after || !after->erase(t->item) || *after!=*before || !Matches(b,*t))return uncertain();
    order.metrics.Submitted();
    if(priced&&!quote->empty()&&receipt["charge_matches_quote"]==true){
        receipt["charge_confirmed"]=true;
        receipt["debit_raw"]=receipt["stockpile_delta_raw"];
    }
    receipt.update({{"status","ok"},{"queue_item_id",t->item},{"reason",nullptr},{"submitted",true},
        {"state","queued"},{"queue_confirmed",true}});
    order.receipt=receipt;
    return receipt;
}
namespace {
bool CurrentOwner(Address b,Ref c,const Ticket& t) noexcept {
    const auto idler=Pointer(b+sdk::glob::g_CurrentInGameIdler);
    std::uint8_t mp{};Address loading{};
    return idler && t.world && c==t.country && t.item!=InvalidId &&
        t.world==Pointer(b+sdk::glob::g_CurrentGameState) &&
        Read(idler+rt::CGameIdler_is_multiplayer,mp) && !mp &&
        Read(b+sdk::glob::s_pLoadGameProgress,loading) && !loading &&
        authority::Actor(b,c,Resolve(b,sdk::db::CCountry,rt::CCountry_id,c));
}
bool Delivered(Address b,const Ticket& t,Ref born) {
    // Only Capture can supply this full army reference. A new roster row
    // with the same type, species, planet or name is never a substitute.
    if(born==InvalidId || t.conflict.load())return false;
    const auto army=Resolve(b,sdk::db::CArmy,rt::CArmy_id,born);
    auto same=[&] {
        return army && t.type && Resolve(b,sdk::db::CArmy,rt::CArmy_id,born)==army &&
            Is(army+ent::CArmy::owner,t.country) && Is(army+ent::CArmy::species,t.species) &&
            Pointer(army+ent::CArmy::type)==t.type;
    };
    if(!same())return false;
    const auto roster=armies::List(b,t.country,{{"army_id",born},{"limit",1}});
    if(!roster.value("readback_complete",false) || roster.at("armies").size()!=1)return false;
    const auto& unit=roster.at("armies").front();
    if(unit.at("army_id")!=born || unit.at("owner_country_id")!=t.country ||
       unit.at("species_id")!=t.species || !unit.value("location_readable",false))return false;
    const auto after=QueueIds(b,t);
    return after && !after->contains(t.item) && same() && CurrentOwner(b,t.country,t) &&
        t.born.load()==born && !t.conflict.load();
}
void SampleTicket(Address b,Ref c,const std::string& date,Json& events,std::shared_ptr<Ticket>& ticket,
                  Json& r,std::optional<Ref>& missing,order_metrics::Stamp& metrics) {
    if(!ticket || !CurrentOwner(b,c,*ticket))return;
    const auto state=r.value("state","");
    const bool unknown=state=="outcome_unknown";
    if(!unknown && state!="queued")return;
    auto emit=[&](const char* name) {
        auto e=r;
        e.update({{"event",name},{"game_date",date},{"urgent",true}});
        events.push_back(std::move(e));
    };
    const auto& t=*ticket;
    const auto ids=QueueIds(b,t);
    const auto born=t.born.load();
    if(!t.conflict.load() && ids && ids->contains(t.item) && Matches(b,t) && CurrentOwner(b,c,t)) {
        missing.reset();r.erase("delivery_readback_pending");
        if(unknown && born==InvalidId) {
            metrics.Submitted();
            r.update({{"state","queued"},{"status","ok"},{"submitted",true},{"queue_confirmed",true},
                {"queue_item_id",t.item},{"recovered_from_unknown",true},{"reason",nullptr},
                {"recovery_required",false},{"reconciliation_result","original_queue_item_reopened"}});
            r.erase("recovery_action");
            emit("army_recruit_queued");
        }
        return;
    }
    if(ids && !ids->contains(t.item) && Delivered(b,t,born)) {
        metrics.Submitted();metrics.Finish("completed");
        r.erase("delivery_readback_pending");r.erase("recovery_action");
        r.update({{"state","delivered"},{"status","ok"},{"reason",nullptr},{"submitted",true},
            {"queue_confirmed",true},{"queue_item_id",t.item},{"army_id",born},
            {"delivery_confirmed",true},{"recovery_required",false},
            {"recovered_from_unknown",unknown || r.value("recovered_from_unknown",false)},
            {"reconciliation_result","exact_queue_birth_and_owned_roster"}});
        emit("army_recruited");
        ticket.reset();
        return;
    }
    const bool conflict=t.conflict.load();
    if(!conflict) {
        if(unknown)return; // retain the original watcher without repeating an edge or a native command
        Ref now{};
        if(Read(t.world+rt::CGameState_date_hours,now)) {
            if(!missing)missing=now;
            if(now>=*missing && now-*missing<24) {
                r["delivery_readback_pending"]=true;
                return;
            }
        }
    }
    // A missed publication window is an incident. Only conflicting
    // native births permanently prevent attribution for this ticket.
    metrics.Uncertain();
    r.update({{"state","outcome_unknown"},{"status","outcome_unknown"},{"delivery_confirmed",false},
        {"delivery_readback_pending",!conflict},{"do_not_retry",true},{"recovery_required",true},
        {"reason",conflict?"ambiguous_army_birth":!ids?"army_queue_readback_failed":"army_delivery_unverified"},
        {"recovery_action",conflict?"inspect_conflicting_births":"reopen_original_queue_and_birth_without_resubmit"}});
    emit("army_recruit_unconfirmed");
    if(conflict){metrics.Finish("outcome_unknown");ticket.reset();}
}
}
void Orders::Sample(Address b,Ref c,const std::string& date,Json& events) {
    for(auto& [id,o]:orders) if(id.first==c)
        SampleTicket(b,c,date,events,o.ticket,o.receipt,o.missing_since,o.metrics);
}
Json Orders::Read(Ref country,Ref planet,const std::string& token) const {
    auto list=Json::array();
    for(const auto& [id,o]:orders) {
        if(id.first!=country || o.receipt.at("planet_id")!=planet || (!token.empty() && token!=id.second)) continue;
        if(token.empty() && o.receipt.value("state","")!="queued" &&
           !o.receipt.value("delivery_readback_pending",false)) continue;
        list.push_back(o.receipt);
    }
    return list;
}
} // namespace ai_player::recruit
