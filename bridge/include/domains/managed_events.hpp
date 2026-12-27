#pragma once
#include "context/player_context.hpp"
#include "domains/event_source.hpp"
#include "domains/event_options.hpp"
#include "domains/event_execution.hpp"
#include "domains/world.hpp"
#include "sdk/semantics.hpp"
#include "core/sp_strategy.hpp"
#include "domains/fleet_native.hpp"
#include <array>
#include <atomic>
#include <memory>
#include <new>
#include <set>
#ifdef M56_PRODUCTION
#include <MinHook.h>
#include <intrin.h>
#endif

namespace ai_player::managed_events {
using namespace event_source;
using engine::Pointer;
using engine::Read;
namespace select_cmd=sdk::cmd::select_event_option;
namespace after_cmd=sdk::cmd::execute_event_after_command;
inline bool Ready(Ptr b) noexcept {
    return fleet_native::EventPostAvailable() && event_source::Profile(b) && event_options::Profile(b);
}

// Read by the native AI producer. It never touches the main-thread registry,
// holds an engine object past the callback, or sends a second command.
// Defer only an individual primary country choice. Its native caller
// enumerates all open instances again on the next AI pass. Never sleep,
// keep a command alive, or defer a world change, human or foreign empire.
inline constexpr Id PreferenceHours=48;
inline constexpr Id NativeFallbackHours=24;
struct Gate {
    authority::Connection writer;
    Id start{},until{};
    std::atomic_uint32_t visits{};
    std::atomic_bool released{};
    bool valid(const authority::Connection& current,Id now) const noexcept {
        return !released && current==writer && authority::Live(current) && now>=start && now<until;
    }
};
inline std::atomic_bool installed{},primaryRouting{};
inline bool Installed() noexcept {return installed.load();}
enum class Stage { Waiting, Native, Skipped, Forwarding, Offered, Expired };
struct Decision {
    Row row;
    std::optional<Id> index;
    authority::Connection lease;
    Id start{},until{};
    bool Within(Id now) const noexcept {
        return now>=start && now<until && (!row.timed || now<row.date);
    }
    std::atomic<Stage> stage{Stage::Waiting};
    bool dialog{};
    std::atomic_uint nativePaths{},duplicates{};
    std::atomic_bool arbitration{true};
    std::atomic_uint32_t suppressed{};
    std::atomic<std::shared_ptr<Gate>> gate{};
};
// Event ids are global and increase across countries. Two live records a
// multiple of 512 apart are still independent choices. Keep exact ids, and
// retain only their consumed marker when the choice itself retires. The
// chain and ids are immutable after publication. Every native reader owns
// the Feed, so no node can be recycled during a lookup or callback.
class RequestTable {
    using Slot=std::atomic<std::shared_ptr<Decision>>;
    struct Node {
        Id id{};
        Node* next{};
        std::atomic_bool claimed{};
        Slot value{};
        explicit Node(Id key) noexcept:id(key){}
    };
    struct Bucket {
        std::atomic<Node*> head{};
        std::atomic_bool pending{};
    };
    std::array<Bucket,512> buckets{};
    std::atomic_bool unavailable{},hasPending{};
    static std::size_t groupIndex(Id id) noexcept {return (id^(id>>9)^(id>>18))&511u;}
    const Bucket& group(Id id) const noexcept {return buckets[groupIndex(id)];}
    Bucket& group(Id id) noexcept {return buckets[groupIndex(id)];}
    static Node* find(Node* node,Id id) noexcept {
        for(;node;node=node->next)if(node->id==id)return node;
        return nullptr;
    }
    Node* acquire(Id id) noexcept {
        auto& head=group(id).head;
        auto* old=head.load();
        if(auto* known=find(old,id))return known;
        std::unique_ptr<Node> candidate(new(std::nothrow) Node(id));
        if(!candidate){
            // Forgetting a native claim could forward it for a second time.
            unavailable.store(true);return nullptr;
        }
        for(;;){
            candidate->next=old;
            if(head.compare_exchange_strong(old,candidate.get()))return candidate.release();
            if(auto* known=find(old,id))return known;
        }
    }
public:
    ~RequestTable(){
        for(auto& stripe:buckets)for(auto* p=stripe.head.load();p;){
            auto* next=p->next;delete p;p=next;
        }
    }
    bool Available() const noexcept {return !unavailable.load();}
    bool New(Id id) const noexcept {
        auto* row=find(group(id).head.load(),id);
        return Available()&&(!row||!row->claimed.load());
    }
    bool Claim(Id id) noexcept {
        auto* row=acquire(id);
        return row&&!row->claimed.exchange(true)&&Available();
    }
    Slot& operator[](Id id) {
        auto* row=acquire(id);
        if(!row)throw std::bad_alloc();
        return row->value;
    }
    std::shared_ptr<Decision> Get(Id id) const noexcept {
        const auto* row=find(group(id).head.load(),id);
        return row?row->value.load():nullptr;
    }
    void Pending(Id id) noexcept {group(id).pending.store(true);hasPending.store(true);}
    // The chooser may arrive before the game-thread snapshot. Inspect only
    // buckets it touched, without walking the entire history every sample.
    template<class F> void Visit(bool all,F visit) noexcept {
        if(!all&&!hasPending.exchange(false))return;
        for(auto& stripe:buckets){
            if(!all&&(!stripe.pending.load()||!stripe.pending.exchange(false)))continue;
            for(auto* p=stripe.head.load();p;p=p->next)
                if(auto d=p->value.load())visit(p->value,d);
        }
    }
};
struct Feed {
    Ptr base{},state{},idler{},actor{};
    Id country{},hours{},initial{};
    // Immutable after publication. Only verified C-owned instances open on
    // this binding can cross the initial fence. An inherited dialog has no
    // complete branch history. Its visible terminal options are still usable.
    std::set<Id> inherited;
    std::atomic<Id> routed{},scopeUnknown{},choiceUnknown{},ineligible{};
    bool AuthorizedId(Id id)const noexcept{
        return id>initial||(inherited.contains(id)&&m56::solo::held(country));
    }
    const PlayerManager* owner{};
    std::uint64_t lifecycle{};
    std::atomic<authority::Connection> writer{};
    RequestTable requests;
    bool Live() const noexcept {
        Id now{}; Ptr loading{}; std::uint8_t mp{};
        return owner && owner->Lifecycle()==lifecycle && state && idler &&
            Pointer(base+sdk::glob::g_CurrentGameState)==state &&
            Pointer(base+sdk::glob::g_CurrentInGameIdler)==idler &&
            Read(base+sdk::glob::s_pLoadGameProgress,loading) && !loading &&
            Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp) && !mp &&
            Read(state+sdk::rt::CGameState_date_hours,now) && now>=hours &&
            authority::Actor(base,country,actor);
    }
    bool Current(const Decision& d) const noexcept {
        Id now{};
        return authority::Live(d.lease) && Read(state+sdk::rt::CGameState_date_hours,now) && d.Within(now);
    }
    bool New(Id id) const noexcept {
        return id&&id<0x80000000U&&AuthorizedId(id)&&requests.New(id);
    }
    bool Claim(Id id) noexcept {
        if(!id || id>=0x80000000U) return false;
        return requests.Claim(id);
    }
};
inline std::atomic<std::shared_ptr<Feed>> active{};
inline void Revoke() noexcept {active.store(nullptr);}
inline bool Admitted(const event_execution::Call& call) noexcept {
    const auto f=active.load();
    if(!f||call.state!=f->state||!f->Live())return false;
    const auto d=f->requests.Get(call.id);
    if(!d||!d->index||*d->index!=call.option||d->row.id!=call.id||d->row.event!=call.event||
       d->row.definition!=call.definition||d->row.country!=f->country)return false;
    const auto stage=d->stage.load();
    return (stage==Stage::Forwarding||stage==Stage::Offered)&&
        event_source::CopiedSubject(f->base,call.command+select_cmd::scope,d->row,false);
}
inline void Returned(const event_execution::Call& call,unsigned path) noexcept {
    const auto f=active.load();
    if(!f||call.state!=f->state||!f->Live())return;
    const auto d=f->requests.Get(call.id);
    if(!d||!d->index||*d->index!=call.option||d->row.id!=call.id||
       d->row.event!=call.event||d->row.definition!=call.definition||d->row.country!=f->country)return;
    const auto previous=d->nativePaths.fetch_or(path);
    if((previous&path)||(path==event_execution::After&&previous!=event_execution::Effect))
        d->duplicates.fetch_or(path);
}
inline bool CanDialog(Id c,const Row& row) noexcept {
    return row.country==c&&row.primary&&event_execution::Ready()&&m56::solo::held(c);
}

template<class Live>
inline bool Defer(Feed& f,const Row& row,Id now,Live live) {
    const auto writer=f.writer.load();
    if(!authority::Live(writer) || row.country!=f.country || !row.primary || !f.New(row.id) ||
       now<f.hours || now>0x7fffffff-PreferenceHours || !live()) return false;
    auto& slot=f.requests[row.id];
    auto d=slot.load();
    if(!d) {
        auto first=std::make_shared<Decision>();
        first->row=row;
        if(slot.compare_exchange_strong(d,first)) {d=first;f.requests.Pending(row.id);}
    }
    if(d->index || d->stage!=Stage::Waiting || !d->arbitration || d->row!=row) return false;
    auto gate=d->gate.load();
    if(!gate) {
        auto first=std::make_shared<Gate>();
        first->writer=writer;first->start=now;first->until=now+PreferenceHours;
        if(row.timed) {
            if(row.date<=now+NativeFallbackHours) return false;
            first->until=std::min(first->until,row.date-NativeFallbackHours);
        }
        if(d->gate.compare_exchange_strong(gate,first)) gate=first;
    }
    if(!gate->valid(f.writer.load(),now) || !f.New(row.id) || !live() ||
       !d->arbitration || d->stage!=Stage::Waiting || slot.load()!=d) {
        gate->released=true;
        return false;
    }
    ++gate->visits;
    return true;
}
inline bool GateProfile(Ptr b) noexcept {
    return b && Pointer(b+0xCD9310)==0x4c89481024548948ULL &&
        Pointer(b+0xCCA120)==0xe5e8ce8b48178b48ULL && Pointer(b+0xCCA126)==0xc783480000f1e5e8ULL &&
        Pointer(b+0xCC0650)==0x08498b4828ec8348ULL && Pointer(b+0xCC066A)==0xc28b000003a0908bULL &&
        Pointer(b+0xCD938A)==0xfffe72bee8ce8b48ULL && Pointer(b+0xCD9392)==0x00033f850fd83b48ULL &&
        Pointer(b+0xCD95B3)==0xc08b4c01040648e8ULL;
}
#ifdef M56_PRODUCTION
using Choose=void(*)(Ptr,Ptr);
inline Choose original{};
inline Ptr image{};
inline Ptr CountryFor(Ptr b,Ptr planner) noexcept {
    // CD938A uses this exact accessor to compare the event's resolved owner.
    __try {return reinterpret_cast<Ptr(*)(Ptr)>(b+0xCC0650)(planner);}
    __except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
inline bool Before(Ptr planner,Ptr open,Ptr site) noexcept {
    try {
        const auto f=active.load();
        Id c{},id{},now{};
        if(!f || !Installed() || site!=image+0xCCA12B || f->base!=image ||
           !authority::Live(f->writer.load()) || !Read(open+sdk::ent::COpenPlayerEvent::country,c) ||
           c!=f->country || !Read(open+sdk::ent::COpenPlayerEvent::id,id) || !f->New(id) ||
           !planner || !f->Live() || CountryFor(image,planner)!=f->actor || !Ready(image)) return false;
        auto row=event_source::First(image,c,open,now);
        if(!row||row->id!=id||!event_options::ChoiceAvailable(image,row->event,row->scope))return false;
        return Defer(*f,*row,now,[&]{
            return f==active.load() && f->Live() && event_source::Recheck(image,*row);
        });
    } catch(...) {return false;}
}
inline void ChooseOne(Ptr planner,Ptr open) {
    if(!Before(planner,open,reinterpret_cast<Ptr>(_ReturnAddress()))) original(planner,open);
}
inline bool Install(Ptr b) noexcept {
    if(Installed()) return image==b;
    if(!GateProfile(b) || !Ready(b)) return false;
    image=b;
    auto target=reinterpret_cast<void*>(b+0xCD9310);
    if(MH_CreateHook(target,reinterpret_cast<void*>(&ChooseOne),reinterpret_cast<void**>(&original))!=MH_OK ||
       MH_EnableHook(target)!=MH_OK) return false;
    if(event_execution::Install(b)){
        event_execution::admit.store(Admitted);
        event_execution::sink.store(Returned);
    }
    installed=true;
    return true;
}
inline void Remove() noexcept {
    event_execution::Remove();
    if(installed.exchange(false)) MH_DisableHook(reinterpret_cast<void*>(image+0xCD9310));
}
#endif

template<class Live,class Check>
inline void Match(Feed& f,Ptr cmd,bool choice,Live live,Check check) noexcept {
    Id id{},def{},human{},original{};
    if(!Read(cmd+select_cmd::event,def) ||
        !Read(cmd+(choice?select_cmd::human:after_cmd::human),human) || human!=engine::InvalidId ||
        !Read(cmd+(choice?select_cmd::id:after_cmd::id),id) || !f.AuthorizedId(id) || !f.Claim(id)) return;
    auto p=f.requests.Get(id);
    if(!p || p->row.id!=id || p->row.country!=f.country || p->row.definition!=def ||
        p->stage.load()!=Stage::Waiting) return;
    if(!p->index) {p->stage=Stage::Native;return;}
    const Id wanted=*p->index;
    if(!f.Current(*p)) {p->stage=Stage::Expired;return;}
    // A non-closing action is only dispatched from the held native chooser.
    if(p->dialog){p->stage=Stage::Skipped;return;}
    if(!choice || !p->row.primary || !Read(cmd+select_cmd::option,original) || original>=64 ||
        wanted>=64 || !authority::Live(p->lease) || !live() || !check(p->row,wanted,original) ||
        !live() || !authority::Live(p->lease)) {p->stage=Stage::Skipped;return;}
    // AAC5A0 stores the index as the sole choice field. The producer still
    // owns this private draft. C91860 performs the normal vtable +40 check.
    Stage waiting=Stage::Waiting;
    if(!p->stage.compare_exchange_strong(waiting,Stage::Forwarding)) return;
    if(!live() || !f.Current(*p)) {p->stage=Stage::Expired;return;}
    p->stage=(original==wanted || engine::Copy(reinterpret_cast<void*>(cmd+select_cmd::option),
        reinterpret_cast<Ptr>(&wanted),sizeof(wanted))) ? Stage::Offered : Stage::Skipped;
}
// Only a second conflicting primary choice after forwarding can be
// discarded. No arbitrary producer is stalled. Never keep an engine pointer.
template<class Live,class Check>
inline bool Conflict(Feed& f,Ptr cmd,Live live,Check check) noexcept {
    Id id{},def{},human{},option{};
    if(!Read(cmd+select_cmd::human,human)||human!=engine::InvalidId||
       !Read(cmd+select_cmd::id,id)||!f.AuthorizedId(id)||!Read(cmd+select_cmd::event,def)||
       !Read(cmd+select_cmd::option,option)||option>=64)return false;
    auto p=f.requests.Get(id);
    if(!p||!p->index||p->row.id!=id||p->row.country!=f.country||p->row.definition!=def||
       !p->row.primary||p->stage.load()!=Stage::Offered||!p->arbitration.load()||
       *p->index==option||!live()||!f.Current(*p)||!check(p->row,*p->index,option)||
       !live()||!f.Current(*p)||!p->arbitration.load()||
        f.requests.Get(id)!=p)return false;
    ++p->suppressed;
    return true;
}
inline bool OnPost(Ptr base,Ptr ai,Ptr cmd,bool choice) noexcept {
    const auto f=active.load();
    Id actor{};
    if(!f || f->base!=base || !Read(ai+0x3A0,actor) || actor!=f->country ||
       Pointer(cmd)!=base+(choice?select_cmd::kVtableRva:after_cmd::kVtableRva) || !f->Live()) return false;
    auto live=[&]{return active.load()==f && f->Live();};
    auto check=[&](const Row& row,Id wanted,Id original){
        return Ready(base) && event_source::Recheck(base,row) &&
            event_source::CopiedSubject(base,cmd+select_cmd::scope,row,false) &&
            event_options::Legal(base,row.event,row.scope,true,original) &&
            event_options::Legal(base,row.event,row.scope,true,wanted) &&
            event_options::Legal(base,row.event,cmd+select_cmd::scope,true,wanted) &&
            event_source::Recheck(base,row);
    };
    if(choice&&Conflict(*f,cmd,live,check))return true;
    Match(*f,cmd,choice,live,check);
    return false;
}

inline Json Error(const char* reason,const char* status="unavailable_action") {
    return {{"status",status},{"reason",reason},{"submitted",false}};
}
struct Entry {
    std::shared_ptr<Decision> decision;
    std::string token;
    std::set<Id> shown,dialogs;
    // Keep the indices already executed within this exact open instance.
    // Native +194 only records the most recent non-closing option.
    std::set<Id> completedDialogs;
    Stage announced=Stage::Waiting;
    bool accepted{},terminal{},historyComplete{true};
    std::uint32_t holds{};
    bool released{};
    bool cancelledBeforeSelection{};
};
struct Watch {
    std::shared_ptr<Feed> feed;
    std::map<Id,Entry> entries;
    // Scalar readback only. Never retain the old decision's lease, scope,
    // open-event pointer or arbitration slot to recover a lost history read.
    struct PendingHistory {
        std::uint64_t lifecycle{};
        Id country{},definition{},option{},since{},deadline{};
        std::string token,key;
        bool accepted{},closed{};
        Subject subject{};
        unsigned paths{},duplicates{};
    };
    std::map<Id,PendingHistory> historyPending;
    std::uint64_t serial{};
    Id unresolvedSubjects{},unaddressableOptions{},unavailableInstances{};
    bool readable{};
    authority::Connection armed;
    void Arm(const authority::Connection& writer) noexcept {
        if(!authority::Live(writer)) return;
        armed=writer;
        if(feed) feed->writer.store(writer);
    }
    void Cancel() noexcept {
        armed.reset();
        if(feed) {
            feed->writer.store(nullptr);
            feed->requests.Visit(true,[](auto&,const auto& d){
                if(auto g=d->gate.load()) g->released=true;
            });
        }
        for(auto& [_,e]:entries) if(e.decision->index) {
            e.decision->arbitration.store(false);
            auto expected=Stage::Waiting;
            if(e.decision->stage.compare_exchange_strong(expected,Stage::Expired)) e.cancelledBeforeSelection=true;
        }
    }
    void ForgetNative() {
        Cancel();
        Revoke(); feed.reset(); entries.clear(); readable=false;
    }
    void Reset() {
        ForgetNative();
        historyPending.clear();
    }
    void AwaitHistory(const Entry& e,Id now,bool closed) {
        const auto& d=*e.decision;
        const auto& r=d.row;
        if(!feed||feed->country!=r.country||!d.index||*d.index>=64||!r.primary||
           d.stage!=Stage::Offered||now<d.start||historyPending.size()>=512||
           (r.timed&&now>=r.date&&!e.accepted))return;
        historyPending.try_emplace(r.id,PendingHistory{feed->lifecycle,r.country,r.definition,
            *d.index,now,r.timed?r.date:0,e.token,r.key,e.accepted,closed,
            r.subject,d.nativePaths.load(),d.duplicates.load()});
    }
    void ReadHistory(const Page& page,const std::string& date,Json& events) {
        for(auto it=historyPending.begin();it!=historyPending.end();) {
            const auto id=it->first;
            auto& w=it->second;
            const bool present=page.present.contains(id);
            const auto open=page.open.find(id);
            const auto h=page.history.find(id);
            // History alone has no owner. Only join it to a previously
            // forwarded, checked primary event in this exact lifecycle.
            if(!feed||w.lifecycle!=feed->lifecycle||w.country!=feed->country||
               page.last_id<id||page.now<w.since||(w.deadline&&!w.accepted&&page.now>=w.deadline)||
               (w.closed&&(present||open!=page.open.end()))||
               (present&&open==page.open.end()&&h==page.history.end())||
               (open!=page.open.end() && (open->second.definition!=w.definition||
                  open->second.country!=w.country||open->second.subject!=w.subject||!open->second.primary||open->second.key!=w.key||
                  (open->second.timed?open->second.date:0)!=w.deadline))||
               (h!=page.history.end()&&(h->second.human!=engine::InvalidId||h->second.option>=64))) {
                it=historyPending.erase(it);
                continue;
            }
            w.since=page.now;
            w.closed=!present&&open==page.open.end();
            if(h==page.history.end()) {++it;continue;}
            const bool matched=h->second.option==w.option;
            if(!w.closed) {
                if(matched)w.accepted=true;
                else {it=historyPending.erase(it);continue;}
                ++it;continue;
            }
            if(w.accepted&&!matched){it=historyPending.erase(it);continue;}
            const bool confirmed=matched&&!w.duplicates&&w.paths==(event_execution::Effect|event_execution::After);
            events.push_back({{"event",confirmed?"event_choice_recorded":matched?"event_choice_unconfirmed":"native_event_decision"},
                {"event_token",w.token},{"event_instance_id",id},{"country_id",w.country},
                {"subject_kind",event_source::SubjectKind(w.subject.kind)},{"subject_id",w.subject.id},
                {"subject_fleet_id",w.subject.fleet==engine::InvalidId?Json(nullptr):Json(w.subject.fleet)},
                {"event_effect_observed",bool(w.paths&event_execution::Effect)},
                {"event_after_observed",bool(w.paths&event_execution::After)},{"duplicate_native_path_observed",bool(w.duplicates)},
                {"requested_option",w.option},{"recorded_option",h->second.option},
                {"game_date",date},{"status",confirmed?"confirmed":matched?"outcome_unknown":"preempted_by_native"},
                {"urgent",true},{"do_not_retry",true},{"resolution_confirmed",confirmed},
                {"submitted",true},{"accepted",matched},{"event_cleanup_observed",true},
                {"reconciliation_result","late_native_event_history"},{"causal_attribution","unknown"}});
            if(matched&&!confirmed)events.back()["reason"]="native_effect_or_after_unverified";
            it=historyPending.erase(it);
        }
    }
    static Json Metadata(const Entry& e) {
        const auto& r=e.decision->row;
        auto g=e.decision->gate.load();
        const auto visits=g?g->visits.load():0u;
        return {{"event_instance_id",r.id},{"event_token",e.token},{"country_id",r.country},
            {"previous_dialog_option",r.dialog==engine::InvalidId?Json(nullptr):Json(r.dialog)},
            {"completed_dialog_options",e.completedDialogs},{"dialog_step",e.completedDialogs.size()},
            {"dialog_history_complete",e.historyComplete},
            {"script_key",r.key},{"date_raw",r.date},{"classification","managed_ai_pending"},
            {"subject_kind",event_source::SubjectKind(r.subject.kind)},{"subject_id",r.subject.id},
            {"subject_fleet_id",r.subject.fleet==engine::InvalidId?Json(nullptr):Json(r.subject.fleet)},
            {"preselection_scope","primary_owned_ai_subject"},{"event_kind",r.special?"special":"ordinary"},{"deferred_ai_visits",visits},
            {"preselection_deferred",visits>0},{"preselection_released",g && g->released.load()},
            {"preselection_until_game_hour",g?Json(g->until):Json(nullptr)},
            {"native_deadline_game_hour",r.timed?Json(r.date):Json(nullptr)}};
    }
    static void Emit(const Entry& e,const char* type,const std::string& date,Json& events,const char* status) {
        auto j=Metadata(e);
        j.erase("classification");j.erase("script_key");
        j.update({{"event",type},{"urgent",true},{"game_date",date},{"status",status}});
        const auto paths=e.decision->nativePaths.load();
        j["event_effect_observed"]=bool(paths&event_execution::Effect);
        j["event_after_observed"]=bool(paths&(event_execution::After|event_execution::ForcedAfter));
        j["forced_after_observed"]=bool(paths&event_execution::ForcedAfter);
        j["duplicate_native_path_observed"]=e.decision->duplicates.load()!=0;
        j["event_cleanup_observed"]=std::string_view(status)=="confirmed"||std::string_view(status)=="native_history";
        if(e.decision->index) {
            j["selection_kind"]=e.decision->dialog?"dialog_only":"resolve";
            if(std::string_view(type)=="event_dialog_completed"){
                j["completion_confirmed"]=true;
                j["event_still_open"]=true;
                j["refresh_event_token"]=true;
                j["selected_dialog_option"]=*e.decision->index;
            }
            if(e.decision->stage.load()==Stage::Offered)j["submitted"]=true;
            if(std::string_view(type)=="event_dialog_completed"||std::string_view(type)=="event_choice_accepted"||
                std::string_view(type)=="event_choice_recorded")j["accepted"]=true;
            j["requested_option"]=*e.decision->index;
            j["exclusive"]=false;
            j["suppressed_conflicting_posts"]=e.decision->suppressed.load();
            j["arbitration_scope"]="duplicate_primary_choice_after_forward";
            j["do_not_retry"]=true;
            j["resolution_confirmed"]=std::string_view(status)=="confirmed";
            j["causal_attribution"]="unknown";
        }
        events.push_back(std::move(j));
    }
    void Update(const Page& page,const std::string& date,Json& events) {
        ReadHistory(page,date,events);
        for(auto it=entries.begin();it!=entries.end();) {
            auto& e=it->second;
            auto& d=*e.decision;
            Id id=it->first;
            const auto found=page.open.find(id);
            const bool same=found!=page.open.end() && found->second==d.row;
            const bool present=page.present.contains(id);
            const auto h=page.history.find(id);
            const bool ai=h!=page.history.end() && h->second.option<64 && h->second.human==engine::InvalidId;
            if(auto g=d.gate.load()) {
                if(!same || h!=page.history.end() || !g->valid(feed->writer.load(),page.now) ||
                   d.index || d.stage!=Stage::Waiting) g->released=true;
                if(!e.holds && g->visits.load()) {
                    e.holds=g->visits.load();
                    Emit(e,"event_preselection_deferred",date,events,"native_chooser_deferred");
                }
                if(!e.released && g->released && e.holds) {
                    e.released=true;
                    Emit(e,"event_preselection_released",date,events,d.index?"choice_ready":"native_resumed");
                    if(!d.index) {
                        auto waiting=Stage::Waiting;
                        d.stage.compare_exchange_strong(waiting,Stage::Expired);
                    }
                }
            }
            if(d.index && (!authority::Live(d.lease) || !d.Within(page.now))) {
                auto waiting=Stage::Waiting;
                d.stage.compare_exchange_strong(waiting,Stage::Expired);
            }
            const auto stage=d.stage.load();
            if(stage==Stage::Forwarding) {++it;continue;}
            auto terminal=[&](const char* event,const char* result){
                Emit(e,event,date,events,result);
                if(e.cancelledBeforeSelection) {
                    events.back()["reason"]="event_control_released_before_native_selection";
                    events.back()["submitted"]=false;
                }
                if(ai&&!d.dialog)events.back()["recorded_option"]=h->second.option;
                if(!d.dialog&&std::string_view(result)=="outcome_unknown"&&(same||(!present&&found==page.open.end())||ai)&&
                   (h==page.history.end()||ai))AwaitHistory(e,page.now,!present&&!same);
                d.arbitration.store(false);
                e.terminal=true;
            };
            if(d.index && !e.terminal) {
                if(stage==Stage::Offered && e.announced!=stage) {
                    Emit(e,"event_choice_forwarded",date,events,"submitted");
                    e.announced=stage;
                }
                if(d.dialog){
                    // AACA86 skips after/history/removal for dialog-only options.
                    // Issue a fresh token for the same surviving instance only
                    // after the exact effect returned and 9F9751 stored its index.
                    auto next=d.row;next.dialog=*d.index;
                    if(stage==Stage::Offered&&!d.duplicates.load()&&d.nativePaths.load()==event_execution::Effect&&
                       h==page.history.end()&&present&&found!=page.open.end()&&found->second==next&&
                       // Only dispatch is subject to the short preference lease.
                       // An accepted draft can finish at the next day boundary.
                       // This is readback only. The replacement carries no selection.
                       feed->New(id)&&d.arbitration.load()&&authority::Live(d.lease)&&
                       page.now>=d.start&&(!d.row.timed||page.now<d.row.date)){
                        auto replacement=std::make_shared<Decision>();replacement->row=next;
                        auto expected=e.decision;
                        if(feed->requests[id].compare_exchange_strong(expected,replacement)){
                            terminal("event_dialog_completed","dialog_effect_returned");
                            auto completed=std::move(e.completedDialogs);
                            completed.insert(*d.index);
                            e=Entry{};e.decision=replacement;e.token=std::to_string(++serial);
                            e.completedDialogs=std::move(completed);
                            events.back()["next_event_token"]=e.token;
                            Emit(e,"managed_event_pending",date,events,"query_details");
                            ++it;continue;
                        }
                    }
                    if(!same||stage==Stage::Expired||!d.Within(page.now)){
                        terminal("event_choice_unconfirmed","outcome_unknown");
                        if(!e.cancelledBeforeSelection) events.back()["reason"]=!present?"event_instance_missing":found==page.open.end()?"event_no_longer_open":
                            h!=page.history.end()?"event_history_already_recorded":!d.Within(page.now)?"choice_lease_elapsed":
                            found->second!=next?"dialog_instance_changed":"dialog_effect_or_ownership_unverified";
                    }
                } else
                // AAC8BC records the AI history before effects. AACF35 removes
                // the instance. Neither proves which producer won a race.
                if(ai && (found==page.open.end() || same) && stage!=Stage::Expired) {
                    if(stage!=Stage::Offered || h->second.option!=*d.index)
                        terminal("native_event_decision","preempted_by_native");
                    else if(!e.accepted && d.row.timed && page.now>=d.row.date)
                        terminal("event_choice_unconfirmed","outcome_unknown");
                    else {
                        if(!e.accepted) {
                            Emit(e,"event_choice_accepted",date,events,"accepted");
                            events.back()["recorded_option"]=h->second.option;
                            e.accepted=true;
                        }
                        if(!present&&!d.duplicates.load()&&
                           d.nativePaths.load()==(event_execution::Effect|event_execution::After))
                            terminal("event_choice_recorded","confirmed");
                        else if(!present){
                            terminal("event_choice_unconfirmed","outcome_unknown");
                            events.back()["event_cleanup_observed"]=true;
                            events.back()["accepted"]=true;
                            events.back()["reason"]="native_effect_or_after_unverified";
                            historyPending.erase(id);
                        }
                        else if(!d.Within(page.now)) terminal("event_choice_unconfirmed","outcome_unknown");
                    }
                } else if(stage==Stage::Expired)
                    terminal("event_choice_expired","expired");
                // A skipped preference may still receive native history on the next frame.
                else if(!same || h!=page.history.end() || !d.Within(page.now))
                    terminal("event_choice_unconfirmed","outcome_unknown");
            } else if(!d.index && !same) {
                Emit(e,ai && !present?"native_ai_event_processed":"managed_event_closed",date,events,
                    ai && !present?"native_history":"resolution_unknown");
            } else if(!d.index && stage==Stage::Native && stage!=e.announced) {
                Emit(e,"native_event_decision",date,events,"native_post_observed");
                e.announced=stage;
            }
            if(same || (e.accepted && !e.terminal && present)) {++it;continue;}
            // Retiring a token consumes its id even on a same-frame identity
            // change. Never bind a second gate to the replacement object.
            feed->Claim(id);
            auto expected=e.decision;
            feed->requests[id].compare_exchange_strong(expected,nullptr);
            it=entries.erase(it);
        }
        // A chooser can arrive before the next main-thread sample. Adopt
        // that gate once, or retire its slot if the instance already closed.
        feed->requests.Visit(false,[&](auto& s,auto d){
            if(entries.contains(d->row.id))return;
            if(d->row.id>page.last_id){feed->requests.Pending(d->row.id);return;}
            const auto row=page.open.find(d->row.id);
            if(row!=page.open.end()&&row->second==d->row&&feed->New(d->row.id)&&
               !historyPending.contains(d->row.id))return;
            if(auto g=d->gate.load()) g->released=true;
            feed->Claim(d->row.id);
            s.compare_exchange_strong(d,nullptr);
        });
        for(const auto& [id,r]:page.open) {
            if(entries.contains(id) || historyPending.contains(id) || !feed->New(id)) continue;
            auto p=std::make_shared<Decision>();p->row=r;
            auto& slot=feed->requests[id];
            std::shared_ptr<Decision> empty;
            if(!slot.compare_exchange_strong(empty,p)) {
                if(empty->row!=r || empty->index) continue;
                p=empty;
            }
            if(!feed->New(id)) {slot.compare_exchange_strong(p,nullptr);continue;}
            auto& e=entries[id];
            e.decision=std::move(p);e.token=std::to_string(++serial);
            if(r.dialog!=engine::InvalidId){e.completedDialogs.insert(r.dialog);e.historyComplete=false;}
            Emit(e,"managed_event_pending",date,events,"query_details");
        }
    }
    void Sample(Ptr base,Id c,const PlayerManager& players,const std::string& date,Json& events,Json* journal=nullptr) {
        readable=false;
        std::set<Id> tracked;
        if(feed&&feed->country==c&&feed==active.load()&&feed->Live())
            for(const auto& [id,entry]:entries)if(entry.decision->row.country==c)tracked.insert(id);
        for(const auto& [id,pending]:historyPending)
            if(pending.country==c&&pending.lifecycle==players.SampledLifecycle())tracked.insert(id);
        const auto page=tracked.empty()?event_source::Read(base,c):event_source::ReadTracked(base,c,tracked);
        if(journal)*journal=page&&players.BoundActorLive()?ReadOpenPlayerEventState(*page,c):Json(nullptr);
        if(!page || !players.BoundActorLive() || !fleet_native::EventPostAvailable()) {
            const bool same=players.BoundActorLive()&&(!feed||
                (feed->country==c&&feed==active.load()&&feed->Live()));
            if(players.BoundActorLive() && feed && feed->country==c) {
                Id now{};
                const bool clock=same&&Read(feed->state+sdk::rt::CGameState_date_hours,now);
                for(const auto& [_,e]:entries) if(e.decision->index && !e.terminal) {
                    Emit(e,"event_choice_unconfirmed",date,events,"outcome_unknown");
                    if(clock)AwaitHistory(e,now,false);
                }
            }
            if(same)ForgetNative();else Reset();
            return;
        }
        if(!feed || feed!=active.load() || !feed->Live() || feed->country!=c) {
            const auto writer=feed?authority::Connection{}:armed;
            if(feed)Reset();else ForgetNative();
            auto f=std::make_shared<Feed>();
            f->base=base;f->state=Pointer(base+sdk::glob::g_CurrentGameState);
            f->idler=Pointer(base+sdk::glob::g_CurrentInGameIdler);
            f->owner=&players;f->lifecycle=players.SampledLifecycle();f->country=c;f->actor=players.ResolveCountry(c);
            f->initial=page->last_id==engine::InvalidId?0:page->last_id;
            for(const auto& [id,r]:page->open)if(id&&id<=f->initial&&r.country==c&&r.primary&&
                !page->history.contains(id))f->inherited.insert(id);
            if(!Read(f->state+sdk::rt::CGameState_date_hours,f->hours) || !f->Live()) return;
            feed=f;active.store(f);
            Arm(writer);
        }
        unresolvedSubjects=page->unresolvedSubjects;
        unaddressableOptions=page->unaddressableOptions;
        readable=true;
        Update(*page,date,events);
        unavailableInstances=0;
        for(const auto& [id,current]:page->open){
            if(!feed->AuthorizedId(id))continue;
            const auto entry=entries.find(id);
            // A stale token, pending history or released
            // native gate must not make an open record look like absence.
            if(entry==entries.end()||entry->second.decision->row!=current||
               (!entry->second.decision->index&&!Eligible(entry->second)))++unavailableInstances;
        }
    }
    bool Eligible(const Entry& e) const {
        if(auto g=e.decision->gate.load();g && (g->released || !authority::Live(g->writer) ||
            g->writer!=feed->writer.load())) return false;
        return e.decision->stage.load()==Stage::Waiting && !e.decision->index &&
            feed->New(e.decision->row.id);
    }
    bool WaitingForChoice() const {
        // The observer can still see unclaimed events after handback. Those
        // belong to native AI, and must not stop the host clock on every tick.
        if(!authority::Live(armed)||!readable||!feed||active.load()!=feed||
           feed->writer.load()!=armed||!feed->Live())return false;
        for(const auto& [_,entry]:entries)if(Eligible(entry))return true;
        return false;
    }
    Json Query(std::string_view method,Id id,const std::string& token,Id index,Id offset,Id limit,
               const authority::Connection& writer) {
        if(!readable || !feed || active.load()!=feed || !feed->Live()) return Error("event_source_unavailable");
        const Ptr b=feed->base;
        if(method=="get_pending_events") {
            Json items=Json::array();
            Id count{};
            for(const auto& [ref,e]:entries) {
                if((id!=engine::InvalidId && ref!=id) || !Eligible(e)) continue;
                if(count++<offset || items.size()>=limit) continue;
                auto j=Metadata(e);
                j["requires_detail"]=true;
                j["open_on_binding"]=ref<=feed->initial;
                items.push_back(std::move(j));
            }
            return {{"status","ok"},{"pending_events",items},{"offset",offset},{"total_count",count},
                {"returned_count",items.size()},{"has_more",offset+items.size()<count},
                {"next_offset",offset+items.size()<count?Json(offset+items.size()):Json(nullptr)},
                {"coverage",m56::solo::held(feed->country)?"pending_primary_owned_subjects":"new_open_owned_subjects_since_binding"},
                {"readback_complete",feed->requests.Available()&&!unresolvedSubjects&&!unaddressableOptions&&!unavailableInstances},
                {"unavailable_instance_count",unavailableInstances},{"review_method","get_status"},
                {"unresolved_subject_count",unresolvedSubjects},{"unaddressable_options_count",unaddressableOptions},
                {"selection_available",Ready(b)&&feed->requests.Available()},
                {"event_registry_available",feed->requests.Available()},{"primary_routing",primaryRouting.load()},
                {"routed_since_binding",feed->routed.load()},{"scope_unverified",feed->scopeUnknown.load()},
                {"choices_unverified",feed->choiceUnknown.load()},{"preserved_native",feed->ineligible.load()},
                {"preselection_hook",Installed()},{"preselection_armed",Installed() && authority::Live(feed->writer.load())}};
        }
        auto it=entries.find(id);
        if(it==entries.end() || it->second.token!=token || !Eligible(it->second)) return Error("event_no_longer_pending","invalid_target");
        auto& e=it->second;const auto& r=e.decision->row;
        if(!event_source::Recheck(b,r)) return Error("event_identity_or_state_changed","invalid_target");
        if(method=="get_event_details") {
            const bool controlled=CanDialog(feed->country,r);
            auto data=event_options::Details(b,r.event,r.scope,r.primary,offset,limit,
                {controlled&&e.historyComplete,controlled&&r.dialog!=engine::InvalidId});
            if(!data.is_object() || !data.contains("options") || !data["options"].is_array()) return Error("visible_options_unverified");
            if(r.dialog!=engine::InvalidId)data["dialog_response"]=event_options::DialogResponse(b,r);
            if(!Eligible(e) || !feed->Live() || !event_source::Recheck(b,r)) return Error("event_changed");
            data.update(Metadata(e));data["status"]="ok";data["selection_available"]=r.primary && Ready(b) && data.value("requires_resolution",false);
            if(data["selection_available"]!=true){e.shown.clear();e.dialogs.clear();}
            else for(auto& opt:data["options"]){
                const auto index=opt.at("option_index").get<Id>();
                e.shown.erase(index);e.dialogs.erase(index);
                if(opt.value("selection_kind","")=="dialog_only"&&(!e.historyComplete||e.completedDialogs.contains(index))){
                    opt["allowed"]=false;opt["blocked_reason"]=e.completedDialogs.contains(index)?
                        "dialog_option_already_executed":"prior_dialog_history_unavailable";
                    continue;
                }
                if(!opt.value("allowed",false))continue;
                e.shown.insert(index);
                if(opt.value("selection_kind","")=="dialog_only")e.dialogs.insert(index);
            }
            return data;
        }
        if(method!="resolve_event" || !Ready(b) || !authority::Live(writer)) return Error("native_choice_path_unavailable");
        if(e.completedDialogs.contains(index))return Error("dialog_option_already_executed","invalid_target");
        const bool dialog=e.dialogs.contains(index);
        if(!e.shown.contains(index)||!r.primary||(dialog&&(!e.historyComplete||!CanDialog(feed->country,r)))||
           !event_options::Legal(b,r.event,r.scope,true,index,dialog))
            return Error("option_not_visible_or_disallowed","invalid_target");
        const bool controlled=CanDialog(feed->country,r);
        if(!event_options::ChoiceAvailable(b,r.event,r.scope,
           {controlled&&e.historyComplete,controlled&&r.dialog!=engine::InvalidId}))return Error("forced_or_unique_option");
        auto decision=std::make_shared<Decision>();
        decision->row=r;decision->index=index;decision->lease=writer;decision->dialog=dialog;
        Id now{};
        if(!Read(feed->state+sdk::rt::CGameState_date_hours,now) || now<feed->hours ||
            now>0x7fffffff-PreferenceHours) return Error("event_clock_unavailable");
        decision->start=now;
        decision->until=now+PreferenceHours;
        auto gate=e.decision->gate.load();
        if(gate) {
            if(!gate->valid(writer,now)) return Error("preselection_lease_expired","expired");
            decision->gate.store(gate);
            decision->until=std::min(decision->until,gate->until);
        }
        if(r.timed && r.date<decision->until) decision->until=r.date;
        if(!decision->Within(now)) return Error("event_expired","expired");
        auto response=Metadata(e);
        response["selection_kind"]=dialog?"dialog_only":"resolve";
        response["lease_until_game_hour"]=decision->until;
        response["arbitration_scope"]="duplicate_primary_choice_after_forward";
        response["exclusive"]=false;
        response["native_ai_suppressed"]=gate && gate->visits.load()>0;
        response.update({{"status","preference_queued"},{"option_index",index},{"do_not_retry",true},
            {"submitted",false},{"resolution_confirmed",false},{"execution_track","next_native_ai_selection"}});
        auto prior=e.decision;
        if(!event_source::Recheck(b,r) || !Eligible(e) || !feed->Live() || !feed->Current(*decision) ||
            !feed->requests[id].compare_exchange_strong(prior,decision))
            return Error("native_decision_already_started");
        if(gate) gate->released=true;
        e.cancelledBeforeSelection=false;
        e.decision=std::move(decision);
        return response;
    }
};
}
