#pragma once
#include "domains/designs.hpp"
#include "domains/design_blank.hpp"
#include "core/p0_effects.hpp"
#include "domains/design_usage.hpp"
#include "domains/design_migration.hpp"
#include "domains/design_component_edit.hpp"
#include "core/authority.hpp"
#include <functional>
#include <set>

namespace ai_player::design_commit {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using J=nlohmann::json;
using Book=std::map<Id,designs::Name>;
using Guard=std::function<bool()>;
namespace cu=sdk::cmd::create_or_update_ship_design;
using engine::Read;
using engine::Pointer;
using engine::InvalidId;
inline bool Profile(Ptr b) noexcept {
    // 9281 country constructor, validation and execution. The two native
    // removal predicates must still be called at the inspected sites.
    return b && Pointer(b+cu::kVtableRva+0x40)==b+0x1ECF870 &&
      Pointer(b+cu::kVtableRva+0x48)==b+0x1ECF220 &&
      Pointer(b+0x1ECF870)==0x5653551024548948ULL && m56::effects::entry(b,0x1ECF220,0x74894808245c8948ULL) &&
      Pointer(b+0x1ECF402)==0xbf3844ff06ddc9e8ULL && Pointer(b+0xF3CFB9)==0x74c084ff4ac2e2e8ULL &&
      Pointer(b+0xF3D0CB)==0x74c084fffffba0e8ULL && Pointer(b+0xF3D0E4)==0x358b4cfffff557e8ULL;
}
inline bool Same(Ptr b,Ptr draft,Ptr previous,bool& name,bool& layout) noexcept {
    using Compare=bool(*)(Ptr,Ptr);
    __try {
        name=reinterpret_cast<Compare>(b+0x3E92A0)(draft+0x38,previous+0x38);
        layout=reinterpret_cast<Compare>(b+0xF3CC70)(draft,previous) &&
            reinterpret_cast<Compare>(b+0xF3C640)(draft,previous);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
inline std::optional<bool> Upgrade(Ptr design) noexcept {
    Id flags{};
    if(!design||!Read(design+0x30,flags))return {};
    return bool(flags&64);
}
inline bool Run(Ptr b,Ptr command) noexcept {
    __try { reinterpret_cast<void(*)(Ptr)>(b+0x1ECF220)(command);return true; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}
inline J reject(const char* reason,const char* status="unavailable_action") {
    return {{"valid",false},{"status",status},{"reason",reason},{"submitted",false}};
}
inline J unknown() {
    return {{"valid",true},{"status","outcome_unknown"},{"reason","design_readback_unconfirmed"},
        {"submitted",nullptr},{"design_id",nullptr},{"do_not_retry",true}};
}
inline bool unchanged(const Book& before,const Book& after,Id& fresh) {
    if(after.size()!=before.size()+1) return false;
    for (auto& [id,name]:before) {
        const auto it=after.find(id);
        if(it==after.end() || name!=it->second) return false;
    }
    for (auto& [id,name]:after) if(!before.contains(id)) {
        fresh=id;
        return id!=InvalidId && name.owner_type==0;
    }
    return false;
}
// The game thread owns this ledger. Retain values, never native pointers,
// temporary command storage, transport handles or executable callbacks.
struct Attempt {
    std::string world,player,operation,version,name;
    Id country{},source=InvalidId;
    Book before;
    J baseline=nullptr,expected=nullptr;
    bool replace{},entered{},returned{},not_submitted{},partial{},reported{},ambiguous{};
    std::string reason="design_readback_unconfirmed";
    Id observed=InvalidId;
    std::optional<design_migration::Snapshot> migration;
    std::optional<design_component_edit::Evidence> edit;
    design_pair::Links retainedYard;
    J projects=J::array(),orderDelta=nullptr;
    std::optional<bool> automatic;
    bool literal=true;
    std::uint64_t order_scope{};
    bool SettingChange()const{return automatic&&baseline.contains("auto_upgrade")&&baseline.at("auto_upgrade")!=*automatic;}
    bool ReferencedSource() const {
        return !replace&&version.empty()&&baseline.contains("referenced_only")&&baseline.at("referenced_only")==true;
    }
    bool NewHull() const {
        return source==InvalidId&&!replace&&version.empty()&&baseline.contains("new_hull_key")&&
               baseline.at("new_hull_key").is_string();
    }
    bool VerifyReferences(Ptr b,J& out)const{
        if(out.at("status")!="ok")return true;
        if(automatic){
            const auto stored=engine::Resolve(b,sdk::db::CShipDesign,sdk::rt::CShipDesign_id,out.at("design_id").get<Id>());
            if(Upgrade(stored)!=automatic)return false;
            if(!edit){
                // 1ECF24A clears the generated flag in the command itself.
                // Test the resulting database object independently.
                Id flags{};std::uint8_t actual{};
                if(!Read(stored+0x30,flags)||(flags&8)||
                    !Read(stored+sdk::ent::CShipDesign::name+sdk::ent::CPersistentName::literal,actual)||
                    actual!=std::uint8_t(literal))return false;
                out["auto_generated"]=false;
                out["name_kind"]=literal?"literal":"localization_key";
            }
            out["auto_upgrade"]=*automatic;
            out["auto_upgrade_confirmed"]=true;
        }
        if(migration){
            design_migration::Snapshot after;
            auto fresh=out.at("design_id").get<Id>();
            if(!design_migration::Capture(b,country,fresh,after,source)||
               !design_migration::Verify(*migration,after,source,fresh,out))return false;
        }
#ifdef M56_PRODUCTION
        if(edit&&!edit->Verify(b,country,source,out))return false;
        if(!version.empty()){
            design_pair::Links after;
            auto result=design_pair::yardReferences(b,country,source,&after,replace,nullptr,migration.has_value());
            if(result.at("state")=="unknown"||after!=retainedYard||
               (edit&&result.at("state")!="no_match_in_scope"))return false;
            if(replace&&!projects.empty()){
                if(design_migration::Projects(b,country,source,after)!=projects)return false;
                design_migration::ReportProjects(projects,out);
                out["stockpile_delta_raw"]=orderDelta;
                out["charge_window"]="design_command_only_not_original_payment";
            }
            out["shipyard_items_checked"]=after.size();
            out["source_shipyard_items_retained"]=projects.empty()?result.at("matches"):J(projects.size());
            out["shipyard_references_preserved"]=true;
        }
#endif
        return true;
    }
    bool scoped() const {return !operation.empty();}
    J State() const {
        J data=unknown();
        data.update({{"operation_id",operation},{"player_id",player},{"country_id",country},
            {"session_id",world},{"base_design_id",source},{"old_design_id",source},
            {"source_version",version.empty()?J("pre_submit_structural_snapshot"):J(version)},{"design_name",name},
            {"reconciliation_result","unresolved"},
            {"pre_submit_count",before.size()},{"expected_stage_count",expected.size()},
            {"revision_mode",edit?design_component_edit::Mode:migration?design_migration::Mode:replace?"native_replace":"save_as_new_design"},
            {"execution_stage",not_submitted?"not_submitted":returned?"native_returned":entered?"native_entered":"prepared"},
            {"partial_execution",partial},{"native_call_returned",returned},{"reason",reason},
            {"submitted",not_submitted?J(false):returned?J(true):J(nullptr)},
            {"remaining_effects",partial?"verify_source_and_result_references":"await_authoritative_readback"}});
        if(NewHull())data.update({{"base_design_id",nullptr},{"old_design_id",nullptr},{"source_version",nullptr},
            {"hull_key",baseline.at("new_hull_key")},{"draft_source","native_hull_designer"}});
        if(edit){edit->Describe(data);data["native_in_place"]=nullptr;}
        if (observed!=InvalidId) data["observed_design_id"]=observed;
        return data;
    }
};
struct Ledger {
    std::string session;
    std::map<Id,Attempt> uncertain;
    using Key=std::pair<Id,std::string>;
    struct Result { J receipt; std::uint64_t order_scope; };
    std::map<Key,Result> finished;
    // One immutable native outcome, two destinations. The small pending key
    // survives a lost wrapper return, a discarded event batch or an MCP reset.
    // It never stores engine pointers or a callback capable of resubmission.
    std::set<Key> pending;
    std::map<Id,std::string> last;
    static bool Owns(std::string_view owner,std::uint64_t original,std::string_view player,std::uint64_t scope) {
        return scope&&original ? original==scope : owner==player;
    }
    void Bind(std::string_view id) {
        if(session!=id) { session=id; uncertain.clear(); finished.clear(); pending.clear(); last.clear(); }
    }
    J State(Id c,std::string_view player={},std::string_view operation={},std::uint64_t scope=0) const {
        if(!operation.empty()){
            auto it=finished.find({c,std::string(operation)});
            if(it!=finished.end()&&Owns(it->second.receipt.value("player_id",""),it->second.order_scope,player,scope)) {
                auto state=it->second.receipt;
                state["design_receipt_delivered"]=!pending.contains(it->first);
                return state;
            }
            auto p=uncertain.find(c);
            if(p==uncertain.end()||!Owns(p->second.player,p->second.order_scope,player,scope)||p->second.operation!=operation)return nullptr;
        }
        if (auto p=uncertain.find(c);p!=uncertain.end()) {
            if (Owns(p->second.player,p->second.order_scope,player,scope)) return p->second.State();
            return {{"status","outcome_unknown"},{"reason","original_design_scope_required"}};
        }
        auto it=last.find(c);
        if (operation.empty()&&it!=last.end())return State(c,player,it->second,scope);
        return nullptr;
    }
    // The caller tracks entry into the sole native execution callback.
    // A missing receipt alone never proves a negative outcome.
    J RecoverCallback(Id c,std::string_view world,std::string_view player,
        std::string_view operation,bool entered) const {
        if(world!=session || operation.empty() || player.empty())return unknown();
        auto result=State(c,player,operation);
        if(!result.is_null())return result;
        if(entered)return unknown();
        auto negative=reject("draft_failed_before_native_execution","rejected");
        negative.update({{"operation_id",operation},{"no_execution_confirmed",true},
            {"reconciliation_result","not_executed"},{"execution_stage","not_submitted"},
            {"partial_execution",false},{"remaining_effects",nullptr}});
        return negative;
    }
    // A completed native call is a witness of execution, not a minted ID.
    // Require a unique new full reference, original name kind and all stage contents.
    // A complete reader may see unrelated changes after the call. A source
    // change, competing name, or second matching layout defeats attribution.
    template<class Reread,class Source,class Shape,class Safe>
    static J ResolveAttempt(Attempt& a,Reread names,Source source,Shape shape,Safe safe) {
        auto wait=[&](const char* why){a.reason=why;return a.State();};
        if (a.not_submitted && !a.entered && !a.partial) {
            auto output=a.State();
            output.update({{"status","rejected"},{"reason","guard_changed_before_execution"},
                {"valid",false},{"operation_phase","rejected"},{"completion_confirmed",false},
                {"remaining_effects",nullptr},{"reconciliation_result","not_executed"},{"no_execution_confirmed",true}});
            return output;
        }
        if (!a.entered || !safe()) return wait("design_scope_unavailable");
        auto current=names();
        if (!current || !safe()) return wait("design_collection_unreadable");
        const bool old_present=current->contains(a.source);
        if(a.edit){
            // The only successful edit is the original full ID with exactly
            // the authorized slots changed. It never creates a new design.
            if(!a.returned)return wait("native_component_exit_unconfirmed");
            const auto expected=a.edit->Expected(a.baseline,a.expected);
            if(!a.replace||a.migration||expected.is_null()||!old_present||*current!=a.before||a.ambiguous){
                a.ambiguous=true;
                return wait("component_edit_scope_changed");
            }
            const auto actual=source();
            const auto layout=shape(a.source);
            if(actual.is_null()||layout.is_null())return wait("edited_source_unreadable");
            if(actual!=expected||layout!=a.expected){
                a.ambiguous=true;
                return wait("component_edit_readback_mismatch");
            }
            if(!safe()||names()!=current||source()!=expected||shape(a.source)!=a.expected||!safe())
                return wait("component_edit_readback_changed");
            a.observed=a.source;
            auto output=a.State();
            output.update({{"valid",true},{"status","ok"},{"submitted",true},{"design_id",a.source},
                {"new_design_id",nullptr},{"source_id_retained",true},{"source_preserved",false},
                {"native_in_place",true},{"physical_refit_confirmed",false},{"replaces_existing",false},
                {"post_submit_count",current->size()},{"other_collection_changes",false},{"partial_execution",false},
                {"readback_confirmed",true},{"completion_confirmed",true},{"remaining_effects",nullptr},
                {"reconciliation_result","executed"},{"execution_stage","verified"},{"reason",nullptr},
                {"operation_phase","completed"}});
            return output;
        }
        if (!old_present&&!a.ReferencedSource()&&!a.NewHull()) a.partial=true;
        Id match=InvalidId;
        // A name collision must persist even if the competing layout is not
        // readable in this sample and disappears by the next one.
        unsigned matchingNames=0;
        for(const auto& [id,n]:*current){
            if(id==a.source&&a.replace)continue;
            if(n.key!=a.name&&n.display!=a.name)continue;
            if(++matchingNames>1||a.before.contains(id)||n.literal!=a.literal||n.owner_type||n.key!=a.name){
                a.ambiguous=true;
                return wait("ambiguous_design_candidates");
            }
        }
        bool unrelated=false;
        for (const auto& [id,n]:*current) {
            const bool old=a.before.contains(id);
            if (id==a.source && a.replace) continue;
            if (old && a.before.at(id)==n) continue;
            if (!n.issue.empty() && !n.verified_empty) return wait("design_identity_unreadable");
            const bool named=n.key==a.name || n.display==a.name;
            if (n.owner_type || n.literal!=a.literal || n.verified_empty) {unrelated=true;continue;}
            const auto layout=shape(id);
            if (layout.is_null()) return wait("new_design_layout_unreadable");
            const bool same=layout==a.expected;
            if (same || named) a.partial=true;
            // Persist a proven collision immediately. A subsequent unreadable
            // row in this same sample must not make us forget the first one.
            if (named!=same || (same && (old || match!=InvalidId))) {
                a.ambiguous=true;
                return wait("ambiguous_design_candidates");
            }
            if (!old && named && same) {
                if (a.observed!=InvalidId && a.observed!=id) {
                    a.ambiguous=true;
                    return wait("design_result_reference_changed");
                }
                // Keep a witnessed full ID even if a later row is unreadable.
                a.observed=match=id;
            } else unrelated=true;
        }
        if (a.ambiguous) return wait("ambiguous_design_candidates");
        if (a.ReferencedSource()||a.NewHull()){
            if(old_present)return wait("retired_source_returned_to_roster");
        }else if (old_present==a.replace) return wait(a.replace?"source_not_replaced":"design_source_missing");
        if (!a.replace && !a.NewHull() && source()!=a.baseline) return wait("design_source_version_changed");
        if (match==InvalidId) return wait("no_matching_design_yet");
        if (!a.returned) return wait("native_exit_unconfirmed");
        bool preserved=true;
        for (const auto& [id,n]:a.before) {
            if (id==a.source && a.replace) continue;
            const auto it=current->find(id);
            if (it==current->end() || it->second!=n) preserved=false;
        }
        if (!safe() || shape(match)!=a.expected || names()!=current ||
            (!a.replace && !a.NewHull() && source()!=a.baseline) || !safe()) return wait("design_readback_changed");
        auto output=a.State();
        output.update({{"valid",true},{"status","ok"},{"submitted",true},{"design_id",match},
            {"new_design_id",match},{"previous_designs_preserved",preserved&&!a.replace},
            {"source_preserved",a.NewHull()?J(nullptr):J(!a.replace)},{"native_in_place",false},
            {"replaces_existing",a.replace},{"post_submit_count",current->size()},
            {"other_collection_changes",unrelated||!preserved},{"partial_execution",false},
            {"readback_confirmed",true},{"completion_confirmed",true},{"remaining_effects",nullptr},
            {"reconciliation_result","executed"},
            {"execution_stage","verified"},{"reason",nullptr},{"operation_phase","completed"}});
        return output;
    }
    void Remember(const Attempt& a,const J& result) {
        const Key key{a.country,a.operation};
        pending.insert(key);
        finished.insert_or_assign(key,Result{result,a.order_scope});
        last.insert_or_assign(a.country,a.operation);
        uncertain.erase(a.country);
    }
    // Called from RecordState on an authorized safe frame. A missing receipt
    // is never a reason to execute the design command a second time.
    template<class Operations>
    void Deliver(Operations& ops,Id c,const std::string& world,const std::string& player,
                 std::string_view date,J& events,std::uint64_t order_scope=0) {
        if(world.empty()||world!=session||player.empty()||pending.empty())return;
        for(auto it=pending.lower_bound({c,{}});it!=pending.end()&&it->first==c;) {
            const auto row=finished.find(*it);
            if(row==finished.end()||!Owns(row->second.receipt.value("player_id",""),row->second.order_scope,player,order_scope)){
                ++it;continue;
            }
            auto result=row->second.receipt;
            const bool done=result.at("reconciliation_result")=="executed";
            const char* type=done?"design_commit_completed":"design_commit_failed";
            result["event"]=type;
            if(!result.contains("game_date"))result["game_date"]=date;
            result["urgent"]=true;
            result["design_receipt_delivered"]=true;
            result["operation_confirmed"]=done;
            // Reuse the first observation in the current batch, or recreate
            // it from the immutable receipt if the earlier batch was lost.
            auto candidate=events.end();
            for(auto e=events.begin();e!=events.end();++e)
                if(e->value("event","")==type&&e->value("operation_id","")==it->second) {
                    candidate=e;break;
                }
            if(candidate==events.end()) {
                events.push_back(result);
                candidate=events.end()-1;
            } else *candidate=result;
            const auto ack=ops.acceptDesign(world,player,c,result,order_scope);
            if(!ack.value_or(false))events.erase(candidate);
            if(ack.has_value())it=pending.erase(it);
            else ++it;
        }
    }
    template<class Reread,class Source,class Shape,class Safe>
    void Observe(Id c,std::string_view world,std::string_view player,std::string_view date,J& events,
                 Reread names,Source source,Shape shape,Safe safe,Ptr image=0,std::uint64_t order_scope=0) {
        const auto it=uncertain.find(c);
        if (world!=session || it==uncertain.end() || it->second.world!=world ||
            !Owns(it->second.player,it->second.order_scope,player,order_scope) || !it->second.scoped() || !safe()) return;
        auto& a=it->second;
        J output;
        try {
            output=ResolveAttempt(a,names,source,shape,safe);
            if(!a.VerifyReferences(image,output)){
                a.partial=true;a.reason=a.edit?"component_reference_or_quote_unconfirmed":"design_reference_migration_unconfirmed";output=a.State();
            }
        }
        catch (...) { a.reason="design_evidence_unavailable";return; }
        const bool done=output.at("status")=="ok",failed=output.at("status")=="rejected";
        if (!done && !failed && a.reported) return;
        if (done&&!a.edit) for (auto& edge:events) {
            if (edge.value("event","")=="ship_design_added" && edge.contains("country_id") && edge.at("country_id")==c &&
                edge.contains("design_id") && edge.at("design_id")==output.at("design_id")) {
                edge["correlated_operation_id"]=a.operation;
                output["design_addition_observed"]=true;
            }
        }
        output.update({{"event",done?"design_commit_completed":failed?"design_commit_failed":"design_commit_outcome_unknown"},
            {"game_date",date},{"urgent",true}});
        events.push_back(output);
        if (done || failed) Remember(a,output);
        else a.reported=true;
    }
    void Reconcile(Ptr base,Id c,std::string_view world,std::string_view date,J& events,
                   std::string_view player={},std::uint64_t order_scope=0) {
        const auto it=uncertain.find(c);
        if (it==uncertain.end()) return;
        const auto& a=it->second;
        const auto state=Pointer(base+sdk::glob::g_CurrentGameState);
        const auto idler=Pointer(base+sdk::glob::g_CurrentInGameIdler);
        const auto actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,c);
        auto safe=[&] {
            std::uint8_t mp{},busy{};Ptr loading{};
            return state && idler && Pointer(base+sdk::glob::g_CurrentGameState)==state &&
              Pointer(base+sdk::glob::g_CurrentInGameIdler)==idler &&
              Read(idler+sdk::rt::CGameIdler_is_multiplayer,mp) && !mp &&
              Read(idler+sdk::rt::CInGameIdler_busy,busy) && !busy &&
              Read(base+sdk::glob::s_pLoadGameProgress,loading) && !loading && authority::Actor(base,c,actor) &&
              (!a.replace || a.migration || (a.not_submitted && !a.entered && !a.partial) || !design_revision::Unreferenced(base,c,a.source));
        };
        Observe(c,world,player,date,events,[&](){return designs::Names(base,c);},
            [&](){return designs::CurrentSource(base,c,a.source);},
            [&](Id id){return designs::LiveLayout(base,id);},safe,base,order_scope);
    }
    template<class Stable,class Equal,class Execute,class Reread,class Check>
    J ApplyChecked(Id country,const std::string& name,const Book& before,bool commit,
            Stable stable,Equal equal,Execute execute,Reread reread,Attempt intent,Check confirm,const Guard& ready={}) {
        if (intent.scoped()) {
            if (session.empty() || session!=intent.world || intent.player.empty() || country!=intent.country ||
                (intent.source==InvalidId&&!intent.NewHull()) ||
                before.contains(intent.source)==(intent.ReferencedSource()||intent.NewHull()) || intent.baseline.is_null() ||
                !intent.expected.is_array() || intent.expected.empty()) return reject("invalid_design_scope");
            if (auto it=finished.find({country,intent.operation});it!=finished.end()) {
                const auto& r=it->second.receipt;
                if (!Owns(r.at("player_id").get_ref<const std::string&>(),it->second.order_scope,intent.player,intent.order_scope) ||
                    (intent.NewHull()?(!r.contains("hull_key")||r.at("hull_key")!=intent.baseline.at("new_hull_key")):
                        r.at("base_design_id")!=intent.source) || r.at("design_name")!=name ||
                    (r.value("revision_mode","")==design_component_edit::Mode)!=intent.edit.has_value()) return reject("design_operation_conflict","invalid_request");
                auto result=r;result["deduplicated"]=true;return result;
            }
        }
        auto unresolved=uncertain.find(country);
        if(unresolved!=uncertain.end()&&intent.order_scope&&unresolved->second.order_scope&&
            unresolved->second.order_scope!=intent.order_scope){
            uncertain.erase(unresolved);
            unresolved=uncertain.end();
        }
        if (auto it=unresolved;it!=uncertain.end()) {
            if (!intent.scoped()) return unknown();
            if (it->second.operation!=intent.operation || !Owns(it->second.player,it->second.order_scope,intent.player,intent.order_scope))
                return reject("reconcile_original_design_operation");
            if (it->second.expected!=intent.expected || it->second.source!=intent.source || it->second.name!=name ||
                it->second.edit.has_value()!=intent.edit.has_value())
                return reject("design_operation_conflict","invalid_request");
            auto result=it->second.State();result["deduplicated"]=true;return result;
        }
        if((before.empty()&&!intent.ReferencedSource()&&!intent.NewHull()) || !stable()) return reject("design_scope_changed");
        for (const auto& [id,row]:before) {
            if ((!row.issue.empty() || row.key.empty() || row.display.empty()) && !row.verified_empty)
                return reject("name_comparison_unverified");
            const bool replacing=intent.replace && id==intent.source;
            if(!replacing && (row.key==name || row.display==name)) return reject("design_name_conflict","invalid_target");
            bool named{},layout{};
            if(!equal(id,named,layout)) return reject("design_comparison_unavailable");
            if (replacing) {
                if (!named || row.literal!=intent.literal || row.key!=name || (layout&&!intent.SettingChange()))
                    return reject("unchanged_or_wrong_source_name","invalid_target");
            } else if(named || layout) return reject(named?"design_name_conflict":"would_replace_design","invalid_target");
        }
        if(!stable() || reread()!=before) return reject("design_set_changed");
        if(!commit) return {{"valid",true},{"status","ok"},{"submitted",false}};
        if(!stable()) return reject("design_scope_changed");
        intent.before=before; intent.name=name;intent.country=country;
        auto& attempt=uncertain.emplace(country,std::move(intent)).first->second;
        try {
            if (!stable()||(ready&&!ready())) {
                attempt.not_submitted=true;
                attempt.reason="guard_changed_before_execution";
                return attempt.State();
            }
            attempt.entered=true;
            attempt.returned=execute();
            if(!attempt.returned) {
                if(attempt.edit){
                    attempt.partial=true;attempt.reason="native_component_update_unconfirmed";
                }
                return attempt.State();
            }
            auto result=confirm(attempt);
            if (result.at("status")=="ok") {
                if (attempt.scoped()) Remember(attempt,result);
                else uncertain.erase(country);
            }
            return result;
        } catch(...) {
            if (!attempt.entered) attempt.not_submitted=true;
            return attempt.State();
        }
    }
    // Compatibility adapter for the original boundary fixtures.
    template<class Stable,class Equal,class Execute,class Reread>
    J Apply(Id country,const std::string& name,const Book& before,bool commit,
            Stable stable,Equal equal,Execute execute,Reread reread) {
        return ApplyChecked(country,name,before,commit,stable,equal,execute,reread,{},[&](Attempt&) {
            if(!stable()) return unknown();
            const auto after=reread();
            Id created{};
            if(!after || !unchanged(before,*after,created)) return unknown();
            const auto& row=after->at(created);
            bool named{},layout{};
            if((row.key!=name && row.display!=name) || !equal(created,named,layout) || !named || !layout ||
                !stable()) return unknown();
            return J{{"valid",true},{"status","ok"},{"submitted",true},{"design_id",created},
                      {"readback_confirmed",true},{"previous_designs_preserved",true}};
        });
    }
    J Inspect(Ptr base,Id c,Ptr cmd,Id source,const std::string& name,bool commit,const Guard& guard,
              std::string_view version={},std::string_view operation={},std::string_view mode="save_as_new_design",
              std::string_view player={},bool* entered=nullptr,const design_component_edit::Prepared* edit=nullptr,
              std::uint64_t order_scope=0,std::string_view hullKey={}) {
        const bool migrate=mode==design_migration::Mode;
        const bool replace=edit||migrate||mode=="native_replace";
        const bool fresh=!hullKey.empty();
        if(fresh!=(source==InvalidId)||(fresh&&(replace||!version.empty())))
            return reject("invalid_design_source","invalid_request");
        if((mode==design_component_edit::Mode)!=(edit!=nullptr)||(edit&&(!edit->apply||!edit->ready||
            !design_component_edit::Profile(base))))return reject("invalid_component_edit_scope","invalid_request");
        if ((commit && (operation.empty() || player.empty())) || (replace && version.empty()) ||
            (!replace && mode!="save_as_new_design")) return reject("invalid_design_mode_or_scope","invalid_request");
        const Ptr draft=cmd+cu::design;
        Id owner{},country{},alliance{},type{},id{};
        std::uint16_t flags{};
        std::uint64_t tag_length{};
        if(!cmd || !Profile(base) || !guard() || Pointer(cmd)!=base+cu::kVtableRva ||
          !Read(cmd+0x228,country) || country!=c || !Read(cmd+cu::alliance,alliance) || alliance!=InvalidId ||
          !Read(cmd+cu::ship_owner_type,type) || type || !Read(cmd+cu::ignore_auto_gen,flags) || flags ||
          !Read(draft+sdk::ent::CShipDesign::ship_owner_type,owner) || owner ||
          !Read(draft+sdk::rt::CShipDesign_id,id) || id!=InvalidId ||
          !Read(draft+0x108,tag_length) || tag_length ||
          engine::String(draft+sdk::ent::CShipDesign::name+sdk::ent::CPersistentName::key)!=name)
            return reject("unsafe_design_command_or_specialization");
        const auto before=designs::Names(base,c);
        if(!before) return reject("design_collection_changed_or_unverified");
        const bool referenced=!fresh&&!before->contains(source);
        if(!fresh&&(referenced?(replace||!version.empty()):before->at(source).owner_type!=0))return reject("design_source_not_owned");
        const auto access=fresh?design_blank::Lookup(base,c,hullKey):design_catalog::HullAccess{};
        if(fresh&&(!access.selectable||!access.object||
           Pointer(Pointer(draft+sdk::rt::CShipDesign_stages)+sdk::rt::CShipGrowthStage_ship_size)!=access.object))
            return reject("draft_hull_or_eligibility_changed");
        const auto baseline=fresh?J{{"new_hull_key",std::string(hullKey)}}:designs::DraftSource(base,c,source);
        if(baseline.is_null()||baseline.contains("referenced_only")!=referenced)return reject("design_source_version_unverified");
        Attempt intent;
        intent.operation=operation;intent.player=player;intent.world=session;
        intent.order_scope=order_scope;
        intent.country=c;intent.source=source;intent.version=version;
        intent.replace=replace;intent.baseline=baseline;intent.expected=designs::DraftLayout(base,draft);
        intent.automatic=Upgrade(draft);
        std::uint8_t literal{};
        if(!Read(draft+sdk::ent::CShipDesign::name+sdk::ent::CPersistentName::literal,literal)||
           literal>1||(!literal&&(!replace||edit)))return reject("unexpected_design_name_kind");
        intent.literal=literal!=0;
        if (!intent.automatic||intent.expected.is_null()) return reject("draft_layout_unreadable");
        if(fresh&&(intent.expected.empty()||intent.expected.at(0).at("hull_key")!=baseline.at("new_hull_key")))
            return reject("native_hull_layout_changed");
        if(edit){
            if(edit->evidence.Expected(baseline,intent.expected).is_null())return reject("invalid_component_delta");
            intent.edit=edit->evidence;
        }
        if (replace) {
            if(migrate){
                if(auto why=design_migration::Validate(base,c,source,intent.migration.emplace()))return reject(why);
            }else if (const char* why=design_revision::Unreferenced(base,c,source)) return reject(why);
            const auto at=Pointer(draft+sdk::rt::CShipDesign_stages);
            const auto hull=Pointer(at+sdk::rt::CShipGrowthStage_ship_size);
            std::uint8_t cls{};
            if (!at || !hull || !Read(hull+0x9F8,cls) ||
#ifdef M56_PRODUCTION
                (cls&&!(cls==7&&!edit&&Pointer(base+0xC1B9C0)==0x8b4820ec83485640ULL&&
                              Pointer(base+0xC18AF0)==0x57565510245c8948ULL)) ||
#else
                cls ||
#endif
                (edit&&baseline.value("auto_generated",true)) ||
                before->at(source).literal!=intent.literal || before->at(source).key!=name ||
                (intent.expected==designs::LiveLayout(base,source)&&!intent.SettingChange())) return reject("changed_native_design_or_platform_required");
        }
        auto compare=[&](Id ref,bool& n,bool& l) {
            const auto obj=engine::Resolve(base,sdk::db::CShipDesign,sdk::rt::CShipDesign_id,ref);
            return obj && Same(base,draft,obj,n,l);
        };
        if(!version.empty())if(auto why=design_migration::Revision(base,c,source,version,replace,&intent.retainedYard,edit!=nullptr,migrate))
            return reject(why);
        auto live=[&] {return guard() && (!replace || migrate || !design_revision::Unreferenced(base,c,source));};
        const auto expectedRefs=intent.migration;
        const auto expectedYard=intent.retainedYard;
        if(replace){
            intent.projects=design_migration::Projects(base,c,source,expectedYard);
            if(intent.projects.is_null())return reject("queued_order_amounts_unreadable");
        }
        const auto projects=intent.projects;
        auto expected=intent.expected;
        const auto automatic=intent.automatic;
        const auto stable=[&] {
            if(!live())return false;
            if(expectedRefs){
                design_migration::Snapshot now;
                if(design_migration::Validate(base,c,source,now)||now!=*expectedRefs)return false;
            }
            design_pair::Links yard;
            if(fresh){
                const auto check=design_blank::Lookup(base,c,hullKey);
                if(!check.selectable||check.object!=access.object)return false;
            }
            return (fresh||designs::DraftSource(base,c,source)==baseline) &&
                (version.empty() || (!design_migration::Revision(base,c,source,version,replace,&yard,edit!=nullptr,migrate)&&yard==expectedYard)) &&
                (!replace||design_migration::Projects(base,c,source,yard)==projects)&&
                designs::DraftLayout(base,draft)==expected && Upgrade(draft)==automatic && guard();
        };
        auto names=[&](){return designs::Names(base,c);};
        return ApplyChecked(c,name,*before,commit,stable,compare,[&](){
            if(entered)*entered=true;
            if(edit)return edit->apply();
            if(projects.empty())return Run(base,cmd);
            auto state=Pointer(base+sdk::glob::g_CurrentGameState);
            const auto before=charge::Read(base,state,c);
            const auto executed=Run(base,cmd);
            if(executed)try{
                const auto now=charge::Read(base,state,c);
                uncertain.at(c).orderDelta=charge::Compare(before,now,J::object()).at("stockpile_delta_raw");
            }catch(...){}
            return executed;
        },names,std::move(intent),
            [&](Attempt& a) {
                auto result=ResolveAttempt(a,names,[&](){return designs::CurrentSource(base,c,source);},
                    [&](Id ref){return designs::LiveLayout(base,ref);},live);
                if(!a.VerifyReferences(base,result)){
                    a.partial=true;a.reason=a.edit?"component_reference_or_quote_unconfirmed":"design_reference_migration_unconfirmed";return a.State();
                }
                if(result.at("status")=="ok") {
                    bool named{},layout{};
                    if (!compare(result.at("design_id").get<Id>(),named,layout) || !named || !layout || !live()) {
                        if(a.edit)a.ambiguous=true;
                        a.reason="native_comparison_unconfirmed";
                        return a.State();
                    }
                }
                return result;
            },edit?edit->ready:Guard{});
    }
};
}
