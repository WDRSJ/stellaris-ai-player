#pragma once
#include "domains/design_pair.hpp"
#include "domains/fleet_composition.hpp"
#include "domains/design_target.hpp"
#include "domains/design_template.hpp"
#include "domains/charge_readback.hpp"
#include <algorithm>
#include <atomic>
#include <charconv>
#include <memory>
#include <string>

// Native reinforcement completion is distinct from a direct build. Bind a
// full queue item and its buildable to the ship factory observation. Do not
// infer the final fleet in the hook: the game has not attached the ship yet.
namespace ai_player::design_delivery {
using namespace design_pair;
using Ids=std::set<Id>;
using DesignStage=std::pair<Id,Id>;
using PriorRows=std::map<DesignStage,std::pair<Id,Id>>;
// Only an observed call to a profiled quantity writer can identify a source.
// The poller never substitutes a stock change, day tick or later +1 for it.
enum class Source : std::uint8_t { Other,Add,Remove,Overwrite,Attach,Detach,PaidAttach };
struct Change {
    Id sequence{},hours{},design{},stage{},before{},after{},queued{},ship{InvalidId};
    Source source{};
    bool humanRequest{},manualBefore{};
    Id requestedAmount{},queuedAfter{};
};
inline std::atomic_bool addObserver{},removeObserver{},attachObserver{},joinObserver{},comparisonObserver{},mergeObserver{};
inline std::atomic_bool overwriteObserver{};
enum class JoinSource : std::uint8_t { Other,Merge,Delivery,DirectDelivery,Surplus,Split,Transfer };
// A merge compares the actual native count and the installed design's
// template row. Attachment accounting can address a different design.
// Carry only scalar values between these three consecutive native calls.
struct MergeComparison {
    Id fleet{InvalidId},ship{InvalidId},model{InvalidId},present{InvalidId},wanted{InvalidId};
};
inline thread_local MergeComparison merging{};
struct MergeScope {
    Id source{InvalidId},fleet{InvalidId},country{InvalidId},sourceTemplate{InvalidId},initialFlag{InvalidId};
    Id compared{},belowGoal{};
    bool nullTemplate{};
};
inline thread_local MergeScope* mergeScope{};
struct Join {
    JoinSource source{};
    Id sequence{},hours{},ship{},installed{},pending{},effective{},flags{},mode{};
    Id present{InvalidId},wanted{InvalidId},installedDesired{InvalidId},effectiveDesired{InvalidId};
    Id queued{InvalidId},writeSequence{},writtenDesign{InvalidId},before{InvalidId},after{InvalidId};
    // A roster census is deliberately independent of the native count.
    // D78C80 filters by installed ID, stage and effective/raw pending ID.
    // It need not agree with the effective design's total population.
    Id installedBefore{InvalidId},effectiveBefore{InvalidId},effectiveAfter{InvalidId},desiredAfterJoin{InvalidId};
    MergeScope merge{};
    bool added{};
};
struct FirstJoin {
    std::atomic_bool claimed{},ready{};
    Join event{};
    void store(const Join& sample) noexcept {
        if(claimed.exchange(true))return;
        event=sample;
        ready.store(true,std::memory_order_release);
    }
};
inline Id Hours(Ptr world) noexcept {
    Id value{};
    return world&&Read(world+rt::CGameState_date_hours,value)&&value<0x80000000u?value:InvalidId;
}

struct Item {
    Id item,queue,design,stage,originalTarget,originalDesired,originalQueued;
    // design remains the actual paid buildable for the life of the order.
    // A new installed ID requires the native branch and an unbroken chain.
    std::atomic<Id> reboundDesign{InvalidId},rebindings{};
    Id expectedInstalled() const noexcept {
        const Id rebound=reboundDesign.load();
        return rebound==InvalidId?design:rebound;
    }
    std::atomic<Id> factoryTarget{InvalidId},factoryDesired{},factoryQueued{};
    std::atomic<Id> factoryHours{InvalidId};
    std::atomic<Id> claimedHull{InvalidId},hull{InvalidId};
    // A later disband, transfer or fleet split cannot erase a confirmed
    // earlier arrival. It also cannot make this a current membership.
    std::atomic<Id> firstJoinedHours{InvalidId};
    std::atomic_bool cachedAfterOverwrite{};
    std::atomic<bool> ambiguous{},cancelled{};
    bool cancelledByTemplate{};
    std::string localCancellation;
    std::atomic<Id> nativeAttachBefore{InvalidId},nativeAttachAfter{InvalidId};
    std::atomic<Id> nativeAttachDesign{InvalidId},nativeAttachHours{InvalidId},nativeAttachQueued{InvalidId};
    Id beforeCommand{InvalidId},queuedBeforeCommand{InvalidId};
    std::atomic<Id> observedWrites{},paidIncrements{};
    // The winning writer initializes first, then publishes it exactly once.
    std::atomic<bool> firstReady{};
    Change first{};
    void observe(const Change& change) noexcept {
        if(change.source==Source::PaidAttach)++paidIncrements;
        if(observedWrites.fetch_add(1)==0){
            first=change;
            firstReady.store(true,std::memory_order_release);
        }
    }
    // Written by the game-thread receipt reader. The factory callback only
    // publishes the atomic handoff values above.
    Id transitTarget{InvalidId},transitDesired{InvalidId},transitQueued{InvalidId};
    Id joinTarget{InvalidId},joinDesired{InvalidId},joinQueued{InvalidId};
    explicit Item(const Link& order,const PriorRows& prior):item(order.object),queue(order.parent),design(order.which),stage(order.stage),
        originalTarget(order.reinforcementTarget),originalDesired(order.wanted),originalQueued(order.queued){
        if(auto it=prior.find({originalTarget,stage});it!=prior.end()){
            beforeCommand=it->second.first;queuedBeforeCommand=it->second.second;
        }
    }
};
struct FirstTarget {
    std::atomic_bool claimed{},ready{};
    TargetEvent event{};
    Id item{},queue{},paid{},sequence{};
    void store(const TargetEvent& e,const Item& row,Id index) noexcept {
        if(claimed.exchange(true))return;
        event=e;item=row.item;queue=row.queue;paid=row.design;sequence=index;
        ready.store(true,std::memory_order_release);
    }
};
struct OverwriteNote {
    std::atomic_bool ready{};
    Id number{},hours{},firstWrite{},writes{},rosterSize{},installed{},paidInRoster{},paidInQueue{};
    Id firstPaidHull{InvalidId},firstPaidItem{InvalidId};
    design_template::Quantity before,after;
};
struct Batch {
    Id country{},model{},fleet{};
    Ptr world{};
    std::string localOperation;
    Id paidHours{InvalidId};
    std::atomic<Id> writes{},paidIncrements{},joins{},comparisons{},switchedRows{};
    // Keep the first merge and the first paid increment independently.
    // A previous player edit or a normal join cannot mask the writer.
    FirstJoin firstJoin,firstComparison,firstIncrement,firstSwitchedRow;
    FirstJoin firstIncrementAtGoal;
    std::atomic<Id> censusAttempts{};
    FirstTarget firstTarget,firstRebind;
    std::atomic<Id> targetChanges{},rebindings{};
    bool overwriteTracking{};
    std::atomic<Id> overwrites{},overwriteChanges{};
    std::array<OverwriteNote,8> overwriteNotes;
    bool targetTracking{};
    std::atomic<bool> sealed{};
    bool addTracking{},removeTracking{},attachTracking{},joinTracking{},comparisonTracking{},mergeTracking{};
    std::vector<std::unique_ptr<Item>> items;
    J payment=J::object();
};
struct Watch {
    std::optional<Ids> previous;
    // If richer factory tracking fails later, the original queue delta
    // still distinguishes this batch from an unrelated future delivery.
    std::optional<Ids> newRows;
    PriorRows prior;
    Ptr world{};
    Id hours{InvalidId};
    charge::Snapshot funds;
    std::string localOperation;
    std::shared_ptr<Batch> batch;
};
inline std::array<std::atomic<std::weak_ptr<Batch>>,128> tracked;
inline bool Register(const std::shared_ptr<Batch>& batch){
    for(auto& slot:tracked){
        auto old=slot.load();
        if(old.expired()&&slot.compare_exchange_strong(old,std::weak_ptr<Batch>(batch)))return true;
    }
    return false;
}
inline std::optional<Ids> Queue(Ptr b,Id country,Id fleet,Id model){
    auto obj=Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,model);
    Id owner{};
    Span ids;
    if(!obj||!authority::OwnFleet(b,country,fleet)||!Read(obj+ent::CFleetTemplate::fleet,owner)||owner!=fleet||
       !ids.open(obj+0x40,65536))return {};
    Ids result;
    for(Id i=0;i<ids.size;++i){
        Id value{};
        if(!Read(ids.data+4*i,value)||value==InvalidId||!result.insert(value).second)return {};
    }
    if(!ids.stable(obj+0x40))return {};
    return result;
}
// B65340 clears the template rows at B65390 and resets size. B6543B then
// passes each installed CShip implementation to the ordinary +1 writer.
// The first nested 0 -> 1 is NOT the net change to the paid design.
// Sample both ends of the native command without ever issuing it.
using OverwriteRoster=std::map<Id,DesignStage>;
inline bool RosterAtOverwrite(Ptr b,const Batch& batch,OverwriteRoster& roster){
    const auto fleet=Resolve(b,db::CFleet,rt::CFleet_id,batch.fleet);
    const auto field=fleet+ent::CFleet::ships;
    Span ids;
    Id model{};
    if(!fleet||!authority::OwnFleet(b,batch.country,batch.fleet)||
       !Read(fleet+ent::CFleet::fleet_template,model)||model!=batch.model||!ids.open(field))return false;
    for(Id i=0;i<ids.size;++i){
        Id ship{},owner{},stage{},design{};
        if(!Read(ids.data+4*i,ship)||ship==InvalidId)return false;
        const auto hull=Resolve(b,db::CShip,rt::CShip_id,ship);
        const auto impl=hull+ent::CShip::ship_design_implementation;
        if(!hull||!Read(hull+ent::CShip::fleet,owner)||owner!=batch.fleet||
           !Read(impl+0x530,design)||design==InvalidId||!Read(impl+0x52c,stage)||stage>=32||
           !roster.emplace(ship,DesignStage{design,stage}).second)return false;
    }
    return ids.stable(field);
}
struct OverwriteRow {
    design_template::Quantity before;
    Item* exemplar{};
    Id observedWrites{},paidInRoster{},paidInQueue{},firstPaidHull{InvalidId},firstPaidItem{InvalidId};
};
struct Overwrite {
    std::shared_ptr<Batch> batch;
    Ptr model{};
    Id hours{};
    OverwriteRoster roster;
    Ids queue;
    std::map<DesignStage,OverwriteRow> rows;
};
inline void BeforeOverwrite(Ptr base,Ptr command,std::vector<Overwrite>& samples){
    namespace cmd=sdk::cmd::overwrite_fleet_template_command;
    Id country{},model{};
    if(!base||!command||Pointer(command)!=base+cmd::kVtableRva||
       !Read(command+cmd::country,country)||!Read(command+cmd::fleet_template,model)||model==InvalidId)return;
    const auto world=Pointer(base+sdk::glob::g_CurrentGameState);
    const auto hours=Hours(world);
    if(hours==InvalidId)return;
    for(auto& slot:tracked){
        auto batch=slot.load().lock();
        if(!batch||!batch->overwriteTracking||batch->sealed.load()||batch->country!=country||
           batch->model!=model||batch->world!=world||batch->paidHours>hours)continue;
        Overwrite sample;
        sample.batch=batch;
        sample.hours=hours;
        sample.model=Resolve(base,db::CFleetTemplate,rt::CFleetTemplate_id,model);
        auto queue=Queue(base,country,batch->fleet,model);
        if(!sample.model||!queue||!RosterAtOverwrite(base,*batch,sample.roster))continue;
        sample.queue=std::move(*queue);
        for(const auto& item:batch->items){
            if(item->ambiguous.load()||item->cancelled.load())continue;
            const Id factory=item->factoryTarget.load();
            const DesignStage key{factory==InvalidId?item->originalTarget:factory,item->stage};
            auto [it,inserted]=sample.rows.try_emplace(key);
            auto& row=it->second;
            if(inserted&&design_template::Snapshot(base,country,batch->fleet,key.first,row.before,key.second,true)&&
               row.before.model==model){
                row.exemplar=item.get();
                row.observedWrites=item->observedWrites.load();
            }
            if(!row.exemplar)continue;
            row.paidInQueue+=sample.queue.contains(item->item);
            const auto ship=item->hull.load();
            const auto member=sample.roster.find(ship);
            if(member!=sample.roster.end()&&member->second==key&&item->expectedInstalled()==key.first){
                if(!row.paidInRoster++){row.firstPaidHull=ship;row.firstPaidItem=item->item;}
                Id unset=InvalidId;
                item->firstJoinedHours.compare_exchange_strong(unset,hours);
            }
        }
        if(!sample.rows.empty())samples.push_back(std::move(sample));
    }
}
inline void AfterOverwrite(Ptr base,const std::vector<Overwrite>& samples){
    for(const auto& sample:samples){
        auto& batch=*sample.batch;
        if(batch.sealed.load()||batch.world!=Pointer(base+sdk::glob::g_CurrentGameState)||
           sample.hours!=Hours(batch.world)||Resolve(base,db::CFleetTemplate,rt::CFleetTemplate_id,batch.model)!=sample.model)continue;
        const auto queue=Queue(base,batch.country,batch.fleet,batch.model);
        OverwriteRoster now;
        if(!queue||*queue!=sample.queue||!RosterAtOverwrite(base,batch,now)||now!=sample.roster)continue;
        const Id number=++batch.overwrites;
        for(auto& item:batch.items)if(queue->contains(item->item)&&!item->cancelled.load()&&!item->ambiguous.load())
            item->cachedAfterOverwrite.store(true);
        std::map<DesignStage,Id> installed;
        for(const auto& [id,key]:now)++installed[key];
        for(const auto& [key,row]:sample.rows){
            if(!row.exemplar||row.exemplar->ambiguous.load()||row.exemplar->cancelled.load())continue;
            design_template::Quantity after;
            if(!design_template::Snapshot(base,batch.country,batch.fleet,key.first,after,key.second,true)||
               after.model!=batch.model||after.desired!=installed[key]||row.before.desired==after.desired)continue;
            const Id index=batch.overwriteChanges.fetch_add(1);
            if(index>=batch.overwriteNotes.size())continue;
            auto& note=batch.overwriteNotes[index];
            note.number=number;note.hours=sample.hours;note.before=row.before;note.after=after;
            note.writes=row.exemplar->observedWrites.load()-row.observedWrites;
            if(!row.observedWrites&&note.writes&&row.exemplar->firstReady.load(std::memory_order_acquire)&&
               row.exemplar->first.source==Source::Overwrite&&row.exemplar->first.hours==sample.hours)
                note.firstWrite=row.exemplar->first.sequence;
            note.installed=after.desired;note.rosterSize=static_cast<Id>(now.size());
            note.paidInRoster=row.paidInRoster;note.paidInQueue=row.paidInQueue;
            note.firstPaidHull=row.firstPaidHull;note.firstPaidItem=row.firstPaidItem;
            note.ready.store(true,std::memory_order_release);
        }
    }
}
inline PriorRows Quantities(Ptr b,Id model){
    auto obj=Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,model);
    Span rows;
    PriorRows result;
    if(!obj||!rows.open(obj+ent::CFleetTemplate::fleet_template_design,512))return {};
    for(Id i=0;i<rows.size;++i){
        auto row=rows.data+0x560*i;
        Id target{},stage{},n{},queued{};
        if(!Read(row+0x550,target)||target==InvalidId||!Read(row+0x54c,stage)||stage>=32||
           !Read(row+ent::CFleetTemplateDesign::count,n)||!n||n>65536||
           !Read(row+0x1c,queued)||queued>65536||
           !result.emplace(DesignStage{target,stage},std::pair{n,queued}).second)return {};
    }
    if(!rows.stable(obj+ent::CFleetTemplate::fleet_template_design))return {};
    return result;
}
inline void Begin(Ptr b,Id country,Id fleet,Id model,Watch& watch,const std::string& operation={}){
    watch.world=Pointer(b+sdk::glob::g_CurrentGameState);
    const auto idler=Pointer(b+sdk::glob::g_CurrentInGameIdler);
    std::uint8_t paired{};
    if(idler&&Read(idler+rt::CGameIdler_is_multiplayer,paired)&&!paired)watch.localOperation=operation;
    watch.hours=Hours(watch.world);
    watch.previous=Queue(b,country,fleet,model);
    if(watch.previous){
        watch.prior=Quantities(b,model);
        watch.funds=charge::Read(b,watch.world,country);
    }
}
struct ResourceTotal {
    std::map<std::string,std::int64_t> amounts;
    bool add(const J& values){
        if(!values.is_object())return false;
        for(const auto& [key,s]:values.items()){
            const auto& value=s.get_ref<const std::string&>();
            std::int64_t cost{};
            const auto parsed=std::from_chars(value.data(),value.data()+value.size(),cost);
            if(parsed.ec!=std::errc{}||parsed.ptr!=value.data()+value.size()||cost<0||amounts[key]>INT64_MAX-cost)
                return false;
            amounts[key]+=cost;
        }
        return true;
    }
    J raw() const {
        J sum=J::object();
        for(const auto& [key,value]:amounts)if(value)sum[key]=std::to_string(value);
        return sum;
    }
    J compare(Ptr b,Id country,const charge::Snapshot& prior,const char* window) const {
        auto sum=raw();
        auto delta=charge::Compare(prior,charge::Read(b,Pointer(b+sdk::glob::g_CurrentGameState),country),sum);
        const auto& measured=delta.at("stockpile_delta_raw");
        const bool matched=delta.at("charge_matches_quote")==true && measured==sum;
        // A reinforcement batch can contain multiple items. Report the actual
        // aggregate debit without inventing a payment count or a per-ship split.
        return {{"ordered_resources_raw",sum},{"stockpile_delta_raw",measured},
                {"charge_confirmed",matched},{"charge_raw",matched?measured:J(nullptr)},
                {"charge_matches_queue_records",delta.at("charge_matches_quote")},{"charge_window",window}};
    }
};
inline bool Bind(Ptr b,Id country,Id fleet,Id model,Watch& watch,J& out){
    const auto fail=[&](const char* why,Id item=InvalidId){
        out["reinforcement_tracking_reason"]=why;
        if(item!=InvalidId)out["reinforcement_tracking_item_id"]=item;
        return false;
    };
    if(!watch.previous)return fail("before_template_queue_unavailable");
    if(watch.batch)return fail("reinforcement_already_bound");
    if(!watch.world||watch.world!=Pointer(b+sdk::glob::g_CurrentGameState)||
       watch.hours==InvalidId||Hours(watch.world)!=watch.hours)return fail("reinforcement_command_frame_changed");
    if(Pointer(b+0xc150ad)!=0x448948ffffd60ee8ULL||
       Pointer(b+0xc1e56a)!=0x5c8b48ffff6ac1e8ULL)return fail("reinforcement_factory_profile_unavailable");
    auto current=Queue(b,country,fleet,model);
    if(!current)return fail("after_template_queue_unavailable");
    for(auto id:*watch.previous)if(!current->erase(id))return fail("prior_queue_item_disappeared",id);
    if(current->size()>4096)return fail("reinforcement_tracking_capacity_exceeded");
    watch.newRows=*current;
    if(current->empty())return fail("no_new_paid_queue_items");
    auto batch=std::make_shared<Batch>();
    batch->country=country;batch->fleet=fleet;batch->model=model;
    batch->localOperation=watch.localOperation;
    batch->world=watch.world;batch->paidHours=watch.hours;
    batch->addTracking=addObserver.load();batch->removeTracking=removeObserver.load();
    batch->attachTracking=attachObserver.load();
    batch->joinTracking=joinObserver.load();batch->comparisonTracking=comparisonObserver.load();
    batch->mergeTracking=mergeObserver.load();
    batch->targetTracking=TargetAvailable(b);
    batch->overwriteTracking=overwriteObserver.load();
    auto& payment=batch->payment;
    ResourceTotal amounts;
    bool complete=true;
    for(auto id:*current){
        const auto item=Resolve(b,db::CConstructionQueueItem,8,id);
        Link link{id,InvalidId,InvalidId,InvalidId,0};
        Id payer{};
        if(!item||!Read(item+ent::CConstructionQueueItem::paying_country,payer)||payer!=country||
           !Read(item+ent::CConstructionQueueItem::queue,link.parent)||link.parent==InvalidId)
            return fail("reinforcement_queue_or_payer_unverified",id);
        if(!yardPayload(b,country,Pointer(item+ent::CConstructionQueueItem::back),link))
            return fail("reinforcement_payload_unavailable",id);
        if(link.reinforcement!=model)return fail("reinforcement_template_mismatch",id);
        const char* issue{};
        if(!reinforcementTarget(b,country,link,&issue))return fail(issue,id);
        batch->items.push_back(std::make_unique<Item>(link,watch.prior));
        auto data=yardState(b,country,id,link.parent,link.which);
        if(data.is_null()||!amounts.add(data.at("resources_raw")))complete=false;
    }
    if(complete)payment=amounts.compare(b,country,watch.funds,"reinforcement_command_only");
    watch.funds={};
    watch.prior.clear();
    if(!Register(batch))return fail("reinforcement_tracking_slots_full");
    watch.newRows.reset();
    watch.batch=batch;
    out.update(payment);
    out.update({{"reinforcement_item_count",current->size()},{"reinforcement_delivery_tracking",true},
        {"reinforcement_paid_hours",batch->paidHours},{"template_add_observer",batch->addTracking},
        {"template_remove_observer",batch->removeTracking},{"template_attachment_observer",batch->attachTracking},
        {"template_join_observer",batch->joinTracking},{"template_merge_comparison_observer",batch->comparisonTracking},
        {"template_merge_source_observer",batch->mergeTracking},{"template_target_observer",batch->targetTracking},
        {"template_overwrite_observer",batch->overwriteTracking}});
    if(current->size()==1)out["queue_item_id"]=*current->begin();
    if(batch->items.size()<=128){
        J sources=J::array();
        for(const auto& row:batch->items)sources.push_back(J::array({row->queue,row->item,row->design,row->stage}));
        out["reinforcement_queues"]=std::move(sources);
    }
    return true;
}
// B65390 destroys the old row-local item arrays; it does not cancel the
// paid orders kept in +40/+58. At the factory, F40790 consumes those two
// parallel arrays. Never use this fallback to authorize a template edit.
inline bool RebuiltFactoryTarget(Ptr b,const Batch& batch,const Item& row,Link& link) noexcept {
    if(!row.cachedAfterOverwrite.load()||link.reinforcement!=batch.model||link.object!=row.item)return false;
    const auto model=Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,batch.model);
    Span ids,cache;
    Id fleet{},index=InvalidId;
    if(!model||!Read(model+ent::CFleetTemplate::fleet,fleet)||fleet!=batch.fleet||
       !ids.open(model+0x40)||!cache.open(model+0x58)||ids.size!=cache.size)return false;
    for(Id i=0;i<ids.size;++i){
        Id id{};
        if(!Read(ids.data+4*i,id))return false;
        if(id!=row.item)continue;
        if(index!=InvalidId)return false;
        index=i;
    }
    if(index==InvalidId)return false;
    const auto impl=cache.data+0x538*index;
    Id target{},stage{};
    design_template::Quantity q;
    if(Pointer(impl)!=b+sdk::vt::CShipDesignImplementation||!Read(impl+0x530,target)||target==InvalidId||
       !Read(impl+0x52c,stage)||stage!=row.stage||!ids.stable(model+0x40)||!cache.stable(model+0x58)||
       !design_template::Snapshot(b,batch.country,fleet,target,q,stage,true)||q.model!=batch.model)return false;
    link.reinforcementTarget=target;link.wanted=q.desired;link.queued=q.queued;
    return true;
}
// C181C0, C183A0 and C1E450 pass the original buildable implementation
// to C15030. C150AD forwards it unchanged to C126C0. Filter before any
// search; a direct build, platform, colony or foreign country cannot match.
inline void Observe(Ptr b,Ptr caller,Ptr actor,Ptr impl,Ptr ship) noexcept {
    if(!b||caller!=b+0xc150b2||!actor||impl<8||!ship)return;
    Id country{},hull{},model{};
    if(!Read(actor+rt::CCountry_id,country)||Resolve(b,db::CCountry,rt::CCountry_id,country)!=actor||
       !Read(ship+rt::CShip_id,hull)||Resolve(b,db::CShip,rt::CShip_id,hull)!=ship||
       !Read(impl-8+0x560,model)||model==InvalidId)return;
    for(auto& slot:tracked){
        auto batch=slot.load().lock();
        if(!batch||batch->sealed.load()||batch->country!=country||batch->model!=model||
           batch->world!=Pointer(b+sdk::glob::g_CurrentGameState))continue;
        const auto hours=Hours(batch->world);
        if(hours==InvalidId||hours<batch->paidHours)continue;
        for(const auto& record:batch->items){
            auto& row=*record;
            if(row.cancelled.load())continue;
            const auto item=Resolve(b,db::CConstructionQueueItem,8,row.item);
            Id payer{},queue{};
            Link link{row.item,row.queue,InvalidId,InvalidId,0};
            if(!item||Pointer(item+ent::CConstructionQueueItem::back)!=impl-8||
               !Read(item+ent::CConstructionQueueItem::paying_country,payer)||payer!=country||
               !Read(item+ent::CConstructionQueueItem::queue,queue)||queue!=row.queue||
               !reinforcementPayload(b,impl-8,link)||link.reinforcement!=model||link.which!=row.design||link.stage!=row.stage)continue;
            // A duplicate callback must not replace a first factory sample
            // with a later quota. Publish the hull only after its metadata.
            Id empty=InvalidId;
            if(!row.claimedHull.compare_exchange_strong(empty,hull)){
                if(empty!=hull)row.ambiguous=true;
                continue;
            }
            // C150AD returns before C152CA removes the item from the
            // template. Read the exact row again, including any successor
            // chosen after payment. This callback only publishes values.
            const char* reason{};
            if(reinforcementTarget(b,country,link,&reason)||
               (reason&&std::string_view(reason)=="delivery_item_template_row_missing"&&RebuiltFactoryTarget(b,*batch,row,link))){
                row.factoryTarget=link.reinforcementTarget;
                row.factoryDesired=link.wanted;
                row.factoryQueued=link.queued;
            }
            row.factoryHours=hours;
            row.hull.store(hull,std::memory_order_release);
        }
    }
}
inline void AfterTarget(Ptr b,Ptr impl,TargetSample& sample) noexcept {
    if(!FinishTarget(b,impl,sample))return;
    const auto& e=sample.event;
    std::shared_ptr<Batch> selected;
    Item* record{};
    for(auto& slot:tracked){
        auto batch=slot.load().lock();
        if(!batch||!batch->targetTracking||batch->sealed.load()||batch->country!=e.country||
           batch->world!=sample.world||batch->paidHours>e.hours)continue;
        for(const auto& ptr:batch->items){
            auto& row=*ptr;
            if(row.hull.load()!=e.ship||row.cancelled.load()||row.ambiguous.load()||row.stage!=e.stage||
               row.factoryHours.load()>e.hours||row.expectedInstalled()!=e.installed)continue;
            if(e.source==TargetSource::Factory&&
               (row.factoryHours.load()!=e.hours||row.factoryTarget.load()!=e.requested))continue;
            if(record)return;
            selected=batch;record=&row;
        }
    }
    if(!record)return;
    const Id sequence=selected->targetChanges.fetch_add(1)+1;
    selected->firstTarget.store(e,*record,sequence);
    if(e.rebound()){
        record->reboundDesign.store(e.after);
        ++record->rebindings;
        ++selected->rebindings;
        selected->firstRebind.store(e,*record,sequence);
    }
}
struct NativeAttach {
    std::shared_ptr<Batch> batch;
    Item* item{};
    design_template::Quantity before;
    Id hours{InvalidId};
};
// No object addresses escape the native call stack. Nesting a second
// attachment shadows the first, including when it is a foreign ship.
inline thread_local const NativeAttach* edge{};
// F3ED00 chooses the resolved pending design only when its native object
// is valid. A stale +534 is reported separately and cannot shadow +530.
inline Id EffectiveDesign(Ptr base,Id installed,Id pending) noexcept {
    return pending!=InvalidId&&Resolve(base,db::CShipDesign,rt::CShipDesign_id,pending)?pending:installed;
}
// DA2EEC initializes a merge-local flag from bit zero at +18 of the
// source template (or the native null template). It is distinct from the
// player's manual-edit flag at +98. DA30DE can set it for later ships.
inline MergeScope BeforeMerge(Ptr b,Ptr from,Ptr into) noexcept {
    MergeScope result;
    Id owner{};
    if(!from||!into||from==into||!Read(from+rt::CFleet_id,result.source)||!Read(into+rt::CFleet_id,result.fleet)||
       Resolve(b,db::CFleet,rt::CFleet_id,result.source)!=from||Resolve(b,db::CFleet,rt::CFleet_id,result.fleet)!=into||
       !Read(from+0x44c,result.country)||result.country==InvalidId||!Read(into+0x44c,owner)||owner!=result.country||
       !Read(from+0x448,owner)||owner!=result.country||!Read(into+0x448,owner)||owner!=result.country||
       !Read(from+ent::CFleet::fleet_template,result.sourceTemplate))return {};
    auto source=Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,result.sourceTemplate);
    if(!source){
        result.nullTemplate=true;
        source=Pointer(b+sdk::glob::TPdxNullObject_CFleetTemplate_pInstance);
    }
    std::uint8_t flag{};
    if(source&&Read(source+0x18,flag))result.initialFlag=flag&1;
    return result;
}
inline void MergeCount(Ptr members,Ptr impl,std::uint8_t include,Id amount) noexcept {
    merging={};
    static_assert(ent::CFleet::ships==0x320&&ent::CShip::ship_design_implementation==0x518);
    Id fleet{},ship{};
    if(include!=1||amount>65536||members<0x318||impl<0x518||
       !Read(members-0x318+rt::CFleet_id,fleet)||fleet==InvalidId||
       !Read(impl-0x518+rt::CShip_id,ship)||ship==InvalidId)return;
    merging.fleet=fleet;merging.ship=ship;merging.present=amount;
}
inline void MergeGoal(Ptr model,Ptr impl,Id wanted) noexcept {
    Id fleet{},ship{},id{};
    if(merging.present==InvalidId||!model||impl<0x518||wanted>65536||
       !Read(model+rt::CFleetTemplate_id,id)||id==InvalidId||
       !Read(model+ent::CFleetTemplate::fleet,fleet)||fleet!=merging.fleet||
       !Read(impl-0x518+rt::CShip_id,ship)||ship!=merging.ship){merging={};return;}
    merging.wanted=wanted;merging.model=id;
}
struct JoinTrace {
    std::shared_ptr<Batch> batch;
    Item* item{};
    Join event{};
};
struct JoinCensus {
    Id installed{InvalidId},effective{InvalidId};
};
inline JoinCensus Census(Ptr b,const Batch& batch,const Item& item,const Join& j,bool after) noexcept {
    const auto fleet=Resolve(b,db::CFleet,rt::CFleet_id,batch.fleet);
    const auto field=fleet+ent::CFleet::ships;
    Span members;
    Id model{};
    if(!fleet||!authority::OwnFleet(b,batch.country,batch.fleet)||
       !Read(fleet+ent::CFleet::fleet_template,model)||model!=batch.model||!members.open(field))return {};
    try {
        std::vector<Id> seen(members.size);
        if(!seen.empty()&&!engine::Copy(seen.data(),members.data,seen.size()*sizeof(Id)))return {};
        std::sort(seen.begin(),seen.end());
        if(std::adjacent_find(seen.begin(),seen.end())!=seen.end()||
           std::binary_search(seen.begin(),seen.end(),j.ship)!=after)return {};
        JoinCensus count{0,0};
        for(const auto id:seen){
            const auto ship=Resolve(b,db::CShip,rt::CShip_id,id);
            const auto impl=ship+ent::CShip::ship_design_implementation;
            Id owner{},stage{},installed{},pending{};
            if(!ship||!Read(ship+ent::CShip::fleet,owner)||owner!=batch.fleet||
               !Read(impl+0x52c,stage)||stage>=32||!Read(impl+0x530,installed)||installed==InvalidId||
               !Read(impl+0x534,pending))return {};
            if(id==j.ship&&(stage!=item.stage||installed!=j.installed||pending!=j.pending))return {};
            if(stage!=item.stage)continue;
            count.installed+=installed==j.installed;
            count.effective+=EffectiveDesign(b,installed,pending)==j.effective;
        }
        if(members.stable(field)&&Hours(batch.world)==j.hours&&Pointer(b+sdk::glob::g_CurrentGameState)==batch.world)
            return count;
    }catch(...){}
    return {};
}
inline bool PaidIncrementAtGoal(const Join& j) noexcept {
    return j.added&&j.writeSequence&&(j.flags&2)&&j.writtenDesign==j.effective&&
        j.before&&j.before==j.effectiveDesired&&j.effectiveBefore!=InvalidId&&
        j.effectiveBefore+1==j.before&&j.effectiveAfter==j.before&&
        j.after==j.before+1&&j.desiredAfterJoin==j.after;
}
inline thread_local JoinTrace* joining{};
inline JoinTrace BeforeJoin(Ptr b,JoinSource source,Ptr fleet,Ptr ship,std::uint8_t flags,Id mode) noexcept {
    MergeComparison comparison;
    if(source==JoinSource::Merge){
        comparison=merging;
        merging={};
    }
    MergeScope prior;
    if(source==JoinSource::Merge&&mergeScope&&comparison.fleet==mergeScope->fleet&&comparison.wanted!=InvalidId){
        prior=*mergeScope;
        ++mergeScope->compared;
        if(comparison.present<comparison.wanted)++mergeScope->belowGoal;
    }
    if(source==JoinSource::Other||!fleet||!ship)return {};
    Id fleetId{},shipId{},stage{},installed{},pending{},model{};
    const auto impl=ship+ent::CShip::ship_design_implementation;
    if(!Read(fleet+rt::CFleet_id,fleetId)||!Read(ship+rt::CShip_id,shipId)||
       !Read(fleet+ent::CFleet::fleet_template,model)||model==InvalidId||
       !Read(impl+0x530,installed)||installed==InvalidId||!Read(impl+0x534,pending)||
       !Read(impl+0x52c,stage)||stage>=32)return {};
    const auto world=Pointer(b+sdk::glob::g_CurrentGameState);
    const auto hours=Hours(world);
    if(hours==InvalidId)return {};
    JoinTrace trace;
    for(auto& slot:tracked){
        auto batch=slot.load().lock();
        if(!batch||batch->sealed.load()||batch->fleet!=fleetId||batch->model!=model||
           batch->world!=world||hours<batch->paidHours)continue;
        for(const auto& ptr:batch->items){
            auto& item=*ptr;
            if(item.hull.load()!=shipId||item.stage!=stage||item.expectedInstalled()!=installed||
               item.ambiguous.load()||item.factoryHours.load()>hours)continue;
            if(trace.item||Resolve(b,db::CFleet,rt::CFleet_id,fleetId)!=fleet||
               Resolve(b,db::CShip,rt::CShip_id,shipId)!=ship||!authority::OwnFleet(b,batch->country,fleetId))return {};
            trace.batch=batch;trace.item=&item;
        }
    }
    if(!trace.item)return {};
    auto& j=trace.event;
    j.source=source;j.hours=hours;j.ship=shipId;j.flags=flags;j.mode=mode;
    j.installed=installed;j.pending=pending;j.effective=EffectiveDesign(b,installed,pending);
    if(comparison.fleet==fleetId&&comparison.ship==shipId&&comparison.model==model&&
       comparison.wanted!=InvalidId&&comparison.present!=InvalidId&&comparisonObserver.load()){
        j.present=comparison.present;j.wanted=comparison.wanted;
        if(prior.country==trace.batch->country&&prior.fleet==fleetId)j.merge=prior;
    }
    design_template::Quantity observed;
    if(design_template::Snapshot(b,trace.batch->country,fleetId,j.effective,observed,stage,true)&&observed.model==model){
        j.effectiveDesired=observed.desired;j.queued=observed.queued;
    }
    if(installed==j.effective)j.installedDesired=j.effectiveDesired;
    else if(design_template::Snapshot(b,trace.batch->country,fleetId,installed,observed,stage,true)&&observed.model==model)
        j.installedDesired=observed.desired;
    // Bound extra roster reads to the first candidate for each recorded
    // branch. Never run a second native comparison or issue a command.
    if((j.flags&2)&&(!trace.batch->firstIncrement.claimed.load()||
       (j.installed!=j.effective&&!trace.batch->firstSwitchedRow.claimed.load())||
       !trace.batch->firstIncrementAtGoal.claimed.load())&&trace.batch->censusAttempts.fetch_add(1)<8){
        const auto counts=Census(b,*trace.batch,*trace.item,j,false);
        j.installedBefore=counts.installed;j.effectiveBefore=counts.effective;
    }
    return trace;
}
inline bool RosterContains(Ptr b,Id fleet,Id ship) noexcept {
    auto f=Resolve(b,db::CFleet,rt::CFleet_id,fleet);
    auto h=Resolve(b,db::CShip,rt::CShip_id,ship);
    Id parent{};
    return f&&h&&Read(h+ent::CShip::fleet,parent)&&parent==fleet&&
        design_template::Includes(f+ent::CFleet::ships,ship);
}
inline void AfterJoin(Ptr b,JoinTrace& trace,std::uint8_t added) noexcept {
    if(!trace.item||added>1||trace.item->ambiguous.load()||trace.batch->sealed.load())return;
    auto& batch=*trace.batch;
    auto& j=trace.event;
    if(batch.world!=Pointer(b+sdk::glob::g_CurrentGameState)||Hours(batch.world)!=j.hours)return;
    j.added=added!=0;j.sequence=++batch.joins;
    if(j.added&&RosterContains(b,batch.fleet,j.ship)){
        Id unset=InvalidId;
        trace.item->firstJoinedHours.compare_exchange_strong(unset,j.hours);
    }
    if(j.added&&j.writeSequence&&j.effectiveBefore!=InvalidId){
        j.effectiveAfter=Census(b,batch,*trace.item,j,true).effective;
        design_template::Quantity q;
        if(design_template::Snapshot(b,batch.country,batch.fleet,j.writtenDesign,q,trace.item->stage,true)&&
           q.model==batch.model)j.desiredAfterJoin=q.desired;
    }
    if(j.wanted!=InvalidId){++batch.comparisons;batch.firstComparison.store(j);}
    batch.firstJoin.store(j);
    if(!j.writeSequence)return;
    batch.firstIncrement.store(j);
    if(PaidIncrementAtGoal(j))batch.firstIncrementAtGoal.store(j);
    if(j.wanted!=InvalidId&&j.writtenDesign!=j.installed){
        ++batch.switchedRows;
        batch.firstSwitchedRow.store(j);
    }
}
// F3F5A0 increments an existing row at F3F5EF or initializes a new one
// at F3F5DA. Both paths change total size and preserve the manual flag.
constexpr bool NativeAttachIncrement(const design_template::Quantity& before,
                                     const design_template::Quantity& after) noexcept {
    return before.model==after.model&&before.design==after.design&&before.stage==after.stage&&
        before.desired<65536&&after.desired==before.desired+1&&after.rows==before.rows+!before.desired&&
        after.manual==before.manual&&after.queued==before.queued&&after.unit==before.unit&&
        before.unit>=0&&before.size>=0&&before.size<=INT64_MAX-before.unit&&
        after.size==before.size+before.unit;
}
// D86463 enters the native ship-attachment path with template accounting
// enabled. F7A7DF passes one to F3F5A0 on an existing template, whose F3F5EF
// writes the desired count. Sample only the already-attributed paid hull.
inline NativeAttach BeforeNativeAttach(Ptr b,Ptr manager,Ptr fleet,Ptr ship) {
    Id fleetId{},shipId{},stage{},installed{},upgrade{};
    const auto impl=ship+ent::CShip::ship_design_implementation;
    if(!Read(fleet+rt::CFleet_id,fleetId)||!Read(ship+rt::CShip_id,shipId)||
       Resolve(b,db::CFleet,rt::CFleet_id,fleetId)!=fleet||Resolve(b,db::CShip,rt::CShip_id,shipId)!=ship||
       !Read(impl+0x530,installed)||!Read(impl+0x534,upgrade)||!Read(impl+0x52c,stage))return {};
    if(installed==InvalidId)return {};
    const Id target=EffectiveDesign(b,installed,upgrade);
    const auto world=Pointer(b+sdk::glob::g_CurrentGameState);
    const auto hours=Hours(world);
    if(hours==InvalidId)return {};
    NativeAttach sample;
    for(auto& slot:tracked){
        auto batch=slot.load().lock();
        if(!batch||batch->sealed.load()||batch->fleet!=fleetId||batch->world!=world||hours<batch->paidHours||
           manager!=Resolve(b,db::CCountry,rt::CCountry_id,batch->country)+ent::CCountry::fleet_template_manager)continue;
        for(const auto& ptr:batch->items){
            auto& item=*ptr;
            // A successor may replace the desired target while the same
            // already-paid hull is in transit. Only DF1B72 can establish
            // a new installed ID. A second attachment remains independent.
            if(item.hull.load()!=shipId||item.stage!=stage||item.expectedInstalled()!=installed||
               item.ambiguous.load()||item.factoryHours.load()>hours)continue;
            design_template::Quantity before;
            if(!design_template::Snapshot(b,batch->country,fleetId,target,before,stage,true)||
               before.model!=batch->model)continue;
            if(sample.item)return {};
            sample={batch,&item,before,hours};
        }
    }
    return sample;
}
inline void AfterNativeAttach(Ptr b,const NativeAttach& sample) {
    if(!sample.item||!sample.batch)return;
    const auto& before=sample.before;
    design_template::Quantity after;
    if(sample.batch->world!=Pointer(b+sdk::glob::g_CurrentGameState)||Hours(sample.batch->world)!=sample.hours||
       !design_template::Snapshot(b,sample.batch->country,sample.batch->fleet,before.design,after,before.stage,true)||
       !NativeAttachIncrement(before,after))return;
    Id empty=InvalidId;
    if(sample.item->nativeAttachBefore.compare_exchange_strong(empty,before.desired)){
        sample.item->nativeAttachDesign=before.design;
        sample.item->nativeAttachHours=sample.hours;
        sample.item->nativeAttachQueued=before.queued;
        sample.item->nativeAttachAfter.store(after.desired);
    }
}
struct Write {
    Ptr world{},object{};
    Id country{},fleet{},hours{},amount{};
    design_template::Quantity before;
    Source source{};
    bool add{},human{};
    Id requestedAmount{};
};
// Both writer entry points use F41770 (full ID + stage). Verify the
// installed template and exact signature before observing any call. This
// is passive evidence only. Never skip, alter or replay the original call.
inline Write BeforeWrite(Ptr base,Ptr caller,Ptr object,Ptr impl,Id amount,bool add) noexcept {
    Write sample;
    Id model{},design{},stage{},next{};
    if(!base||!object||!impl||!amount||amount>65536||Pointer(impl)!=base+sdk::vt::CShipDesignImplementation||
       !Read(impl+0x530,design)||design==InvalidId||
       !Read(impl+0x52c,stage)||stage>=32||!Read(object+rt::CFleetTemplate_id,model)||model==InvalidId||
       Resolve(base,db::CFleetTemplate,rt::CFleetTemplate_id,model)!=object)return {};
    const auto world=Pointer(base+sdk::glob::g_CurrentGameState);
    const auto hours=Hours(world);
    if(hours==InvalidId)return {};
    for(auto& slot:tracked){
        const auto batch=slot.load().lock();
        if(!batch||batch->model!=model||batch->world!=world||batch->paidHours>hours||batch->sealed.load())continue;
        auto& q=sample.before;
        if(!design_template::Snapshot(base,batch->country,batch->fleet,design,q,stage,true)||
           q.model!=model||q.unit>INT64_MAX/amount||
           (add?(amount>65536-q.desired||q.size>INT64_MAX-q.unit*amount):
                (q.desired<amount||q.size<q.unit*amount)))continue;
        sample.world=world;sample.object=object;sample.country=batch->country;sample.fleet=batch->fleet;
        sample.hours=hours;sample.amount=amount;sample.add=add;
        if((add&&caller==base+0x1EE3242)||(!add&&caller==base+0x1EE365C)){
            const auto cmd=impl-0x28;
            const auto table=add?sdk::cmd::add_design_to_fleet_template_command::kVtableRva:
                sdk::cmd::remove_design_from_fleet_template_command::kVtableRva;
            std::uint8_t human{};
            if(Pointer(cmd)!=base+table||!Read(cmd+0x20,next)||next!=model||
               !Read(cmd+(add?0x564:0x560),human)||human>1||
               !Read(cmd+(add?0x568:0x564),sample.requestedAmount)||!sample.requestedAmount)return {};
            sample.source=add?Source::Add:Source::Remove;
            sample.human=human!=0;
        }else if(add&&caller==base+0xB65450)sample.source=Source::Overwrite;
        else if(add&&caller==base+0xF7A7E4)sample.source=Source::Attach;
        else if(!add&&caller==base+0xD8674A)sample.source=Source::Detach;
        return sample;
    }
    return {};
}
inline void AfterWrite(Ptr base,const Write& sample) noexcept {
    if(!sample.object)return;
    const auto& q=sample.before;
    design_template::Quantity after;
    if(sample.world!=Pointer(base+sdk::glob::g_CurrentGameState)||sample.hours!=Hours(sample.world)||
       Resolve(base,db::CFleetTemplate,rt::CFleetTemplate_id,q.model)!=sample.object||
       !design_template::Snapshot(base,sample.country,sample.fleet,q.design,after,q.stage,true)||
       after.model!=q.model||after.unit!=q.unit||after.manual!=q.manual||
       after.queued==InvalidId||after.queued!=(design_template::RemovesPaidRow(q,sample.add,sample.amount)?0:q.queued))return;
    if(sample.add){
        if(after.desired!=q.desired+sample.amount||after.size!=q.size+q.unit*sample.amount||
           after.rows!=q.rows+!q.desired)return;
    }else if(after.desired!=q.desired-sample.amount||after.size!=q.size-q.unit*sample.amount||
             after.rows+!after.desired!=q.rows)return;
    const bool paid=sample.source==Source::Attach&&edge&&edge->item&&edge->hours==sample.hours&&
        edge->before==q&&NativeAttachIncrement(q,after);
    for(auto& slot:tracked){
        const auto batch=slot.load().lock();
        if(!batch||batch->sealed.load()||batch->model!=q.model||batch->world!=sample.world||
           batch->country!=sample.country||batch->fleet!=sample.fleet||batch->paidHours>sample.hours)continue;
        Id sequence{};
        for(auto& ptr:batch->items){
            auto& row=*ptr;
            if(row.stage!=q.stage||row.ambiguous.load()||row.cancelled.load())continue;
            const bool own=paid&&edge->batch==batch&&edge->item==&row;
            const auto atFactory=row.factoryTarget.load();
            if(!own&&(atFactory==InvalidId?row.originalTarget:atFactory)!=q.design)continue;
            if(!sequence)sequence=++batch->writes;
            if(own){
                ++batch->paidIncrements;
                if(joining&&joining->batch==batch&&joining->item==&row&&joining->event.hours==sample.hours&&
                   joining->event.ship==row.hull.load()&&(joining->event.flags&2)&&!joining->event.writeSequence){
                    auto& j=joining->event;
                    j.writeSequence=sequence;j.writtenDesign=q.design;j.before=q.desired;j.after=after.desired;
                }
            }
            row.observe({sequence,sample.hours,q.design,q.stage,q.desired,after.desired,q.queued,
                own?row.hull.load():InvalidId,own?Source::PaidAttach:sample.source,sample.human,q.manual,
                sample.requestedAmount,after.queued});
        }
    }
}
inline const char* SourceName(Source source) noexcept {
    switch(source){
    case Source::PaidAttach:return "paid_hull_attached_to_target";
    case Source::Attach:return "attachment_without_this_paid_hull";
    case Source::Detach:return "native_detachment";
    case Source::Add:return "template_add_command";
    case Source::Remove:return "template_remove_command";
    case Source::Overwrite:return "native_template_overwrite";
    default:return "other_native_writer";
    }
}
inline const char* JoinName(JoinSource source) noexcept {
    switch(source){
    case JoinSource::Merge:return "merge";
    case JoinSource::Delivery:return "delivery";
    case JoinSource::DirectDelivery:return "direct_delivery";
    case JoinSource::Surplus:return "split_template";
    case JoinSource::Split:return "split_ships";
    case JoinSource::Transfer:return "transfer_ships";
    default:return "other";
    }
}
inline void PublishJoins(const Batch& batch,J& out){
    J details=J::array();
    std::map<Id,const Join*> events;
    for(const auto* slot:{&batch.firstJoin,&batch.firstComparison,&batch.firstIncrement,&batch.firstSwitchedRow,&batch.firstIncrementAtGoal}){
        if(slot->ready.load(std::memory_order_acquire))events.emplace(slot->event.sequence,&slot->event);
    }
    auto opt=[](Id value){return value==InvalidId?J(nullptr):J(value);};
    for(const auto& [sequence,event]:events){
        const auto& j=*event;
        const auto found=std::find_if(batch.items.begin(),batch.items.end(),[&](const auto& row){
            return row->hull.load()==j.ship&&!row->ambiguous.load();
        });
        if(found==batch.items.end())continue;
        const auto& row=**found;
        J entry={{"sequence",sequence},{"source",JoinName(j.source)},{"country_id",batch.country},
            {"template_id",batch.model},{"fleet_id",batch.fleet},{"queue_id",row.queue},{"queue_item_id",row.item},
            {"ship_id",j.ship},{"stage_index",row.stage},{"join_hours",j.hours},{"payment_hours",batch.paidHours},
            {"paid_design_id",row.design},
            {"factory_hours",opt(row.factoryHours.load())},{"design_at_payment",opt(row.originalTarget)},
            {"desired_at_payment",row.originalDesired?J(row.originalDesired):J(nullptr)},
            {"design_at_factory",opt(row.factoryTarget.load())},{"desired_at_factory",row.factoryDesired.load()?J(row.factoryDesired.load()):J(nullptr)},
            {"installed_design_id",j.installed},{"pending_upgrade_design_id",opt(j.pending)},{"effective_design_id",j.effective},
            {"installed_row_desired",opt(j.installedDesired)},{"effective_row_desired",opt(j.effectiveDesired)},
            {"effective_row_queued",opt(j.queued)},{"join_flags",j.flags},{"join_mode",j.mode},
            {"template_accounting_requested",bool(j.flags&2)},{"native_join_accepted",j.added}};
        if(j.wanted!=InvalidId){
            entry.update({{"native_present",j.present},{"native_desired",j.wanted},
                {"native_present_at_least_desired",j.present>=j.wanted},
                {"installed_lookup_agrees",j.installedDesired==InvalidId?J(nullptr):J(j.wanted==j.installedDesired)}});
        }
        if(j.merge.source!=InvalidId){
            entry.update({{"merge_source_fleet_id",j.merge.source},{"merge_source_template_id",opt(j.merge.sourceTemplate)},
                {"merge_used_null_template",j.merge.nullTemplate},{"merge_source_flag_at_entry",opt(j.merge.initialFlag)},
                {"earlier_comparisons_in_merge",j.merge.compared},{"earlier_below_goal_in_merge",j.merge.belowGoal}});
            if(j.merge.initialFlag!=InvalidId&&j.wanted!=InvalidId){
                const bool branch=!j.merge.initialFlag&&!j.merge.belowGoal&&j.present>=j.wanted;
                entry["merge_accounting_branch_matches"]=branch==bool(j.flags&2);
            }
        }
        if(j.writeSequence){
            entry.update({{"write_sequence",j.writeSequence},{"design_at_write",j.writtenDesign},
                {"desired_before_write",j.before},{"desired_after_write",j.after},{"created_template_row",j.before==0},
                {"writer_used_different_design",j.writtenDesign!=j.installed},
                {"writer_used_effective_row",j.writtenDesign==j.effective&&j.before==j.effectiveDesired}});
            if(j.effectiveBefore!=InvalidId){
                entry.update({{"installed_hulls_before_join",j.installedBefore},{"effective_hulls_before_join",j.effectiveBefore},
                    {"effective_hulls_after_join",opt(j.effectiveAfter)},{"desired_after_join",opt(j.desiredAfterJoin)}});
                if(j.effectiveAfter!=InvalidId&&j.desiredAfterJoin!=InvalidId){
                    entry["paid_join_raised_satisfied_quota"]=PaidIncrementAtGoal(j);
                    if(PaidIncrementAtGoal(j)&&j.wanted!=InvalidId&&j.wanted==j.installedDesired&&
                       j.present>=j.wanted&&j.pending==j.effective&&j.installed!=j.effective)
                        entry["quota_change_basis"]="merge_compared_installed_design_and_incremented_pending_design";
                }
            }
        }
        details.push_back(std::move(entry));
    }
    if(batch.firstIncrementAtGoal.ready.load(std::memory_order_acquire)){
        const auto& j=batch.firstIncrementAtGoal.event;
        out.update({{"paid_join_raised_satisfied_quota",true},{"quota_change_ship_id",j.ship},
            {"quota_change_design_id",j.writtenDesign},{"quota_change_sequence",j.writeSequence},
            {"quota_before_join",j.before},{"quota_after_join",j.after}});
    }
    if(batch.censusAttempts.load()>8)out["prejoin_census_truncated"]=true;
    out.update({{"template_join_observer",batch.joinTracking},{"template_merge_comparison_observer",batch.comparisonTracking},
        {"template_merge_source_observer",batch.mergeTracking},
        {"template_observed_joins",batch.joins.load()},{"template_observed_merge_comparisons",batch.comparisons.load()},
        {"template_merge_writer_design_changes",batch.switchedRows.load()},
        {"template_first_native_joins",std::move(details)}});
}
inline void PublishOverwrites(const Batch& batch,J& out){
    J rows=J::array();
    const Id changes=batch.overwriteChanges.load();
    for(const auto& entry:batch.overwriteNotes){
        if(!entry.ready.load(std::memory_order_acquire))continue;
        const auto& before=entry.before;
        const auto& after=entry.after;
        J row={{"source","native_template_overwrite"},{"sequence",entry.number},{"hours",entry.hours},
            {"fleet_id",batch.fleet},{"template_id",batch.model},{"design_id",before.design},{"stage_index",before.stage},
            {"desired_before",before.desired},{"desired_after",after.desired},{"delta",int(after.desired)-int(before.desired)},
            {"manual_before",before.manual},{"manual_after",after.manual},{"row_queued_before",before.queued},
            {"row_queued_after",after.queued},{"template_queue_ids_unchanged",true},{"installed_roster_unchanged",true},
            {"installed_count",entry.installed},{"fleet_size_in_hulls",entry.rosterSize},{"nested_writes",entry.writes},
            {"paid_hulls_in_row",entry.paidInRoster},{"paid_items_still_queued",entry.paidInQueue},
            {"quota_change_basis","native_template_rebuilt_from_installed_design_and_stage"}};
        if(entry.firstWrite)row["first_nested_write_sequence"]=entry.firstWrite;
        if(entry.firstPaidHull!=InvalidId){
            row["example_included_ship_id"]=entry.firstPaidHull;
            row["example_included_queue_item_id"]=entry.firstPaidItem;
        }
        rows.push_back(std::move(row));
    }
    out.update({{"template_overwrite_observer",batch.overwriteTracking},{"template_overwrite_count",batch.overwrites.load()},
        {"template_overwrite_quota_changes",changes},{"template_overwrites_truncated",rows.size()<changes},
        {"template_overwrites",std::move(rows)}});
}
inline void PublishChanges(const Batch& batch,J& out){
    PublishJoins(batch,out);
    PublishOverwrites(batch,out);
    out.update({{"template_target_observer",batch.targetTracking},
        {"template_target_assignments",batch.targetChanges.load()},{"native_equivalent_rebindings",batch.rebindings.load()}});
    J targets=J::array();
    auto idOrNull=[](Id v){return v==InvalidId?J(nullptr):J(v);};
    Id last{};
    for(const auto* slot:{&batch.firstTarget,&batch.firstRebind}){
        if(!slot->ready.load(std::memory_order_acquire)||slot->sequence==last)continue;
        const auto& e=slot->event;
        targets.push_back({{"sequence",slot->sequence},{"source",e.source==TargetSource::Factory?"factory":"template"},
            {"country_id",e.country},{"template_id",batch.model},{"fleet_id",e.fleet},{"ship_id",e.ship},
            {"queue_id",slot->queue},{"queue_item_id",slot->item},{"paid_design_id",slot->paid},{"stage_index",e.stage},
            {"requested_design_id",e.requested},{"installed_before",e.installed},{"installed_after",e.after},
            {"pending_before",idOrNull(e.pending)},{"pending_after",idOrNull(e.next)},{"hours",e.hours},
            {"native_design_rebound",e.rebound()},{"physical_refit_confirmed",false}});
        last=slot->sequence;
    }
    if(!targets.empty())out["template_first_design_assignments"]=std::move(targets);
    if(batch.rebindings.load()){
        J bindings=J::array();
        // The queue_item_id indexes reinforcement_queues, which retains
        // the original design and stage. Never rewrite that paid identity.
        for(const auto& row:batch.items)if(row->rebindings.load()){
            if(bindings.size()>=128){out["rebound_hulls_truncated"]=true;break;}
            bindings.push_back(J::array({row->item,row->hull.load(),row->expectedInstalled(),row->rebindings.load()}));
        }
        out["rebound_hull_columns"]=J::array({"queue_item_id","ship_id","installed_design_id","rebind_count"});
        out["rebound_hulls"]=std::move(bindings);
    }
    std::map<Id,const Item*> first;
    Id changedDuringPayment{},retargeted{},repeated{};
    for(const auto& ptr:batch.items){
        const auto& row=*ptr;
        if(row.beforeCommand!=InvalidId&&row.originalDesired&&row.beforeCommand!=row.originalDesired)++changedDuringPayment;
        const auto target=row.factoryTarget.load(),attached=row.nativeAttachDesign.load();
        if((target!=InvalidId&&row.originalTarget!=target)||(attached!=InvalidId&&target!=InvalidId&&attached!=target))++retargeted;
        if(row.paidIncrements.load()>1)++repeated;
        if(!row.firstReady.load(std::memory_order_acquire))continue;
        auto [it,inserted]=first.try_emplace(row.first.sequence,&row);
        if(!inserted&&row.first.source==Source::PaidAttach)it->second=&row;
    }
    auto opt=[](Id value){return value==InvalidId?J(nullptr):J(value);};
    J changes=J::array();
    for(const auto& [sequence,ptr]:first){
        if(changes.size()>=3)break;
        const auto& row=*ptr;
        const auto& event=row.first;
        const auto factory=row.factoryHours.load();
        const bool same=event.design==row.originalTarget&&row.originalDesired;
        const bool command=event.source==Source::Add||event.source==Source::Remove;
        changes.push_back({{"sequence",sequence},{"queue_item_id",row.item},{"queue_id",row.queue},
            {"source",SourceName(event.source)},{"is_human_request",command?J(event.humanRequest):J(nullptr)},
            {"command_amount",command?J(event.requestedAmount):J(nullptr)},{"queued_after_write",event.queuedAfter},
            {"ship_id",opt(event.ship)},{"template_id",batch.model},{"fleet_id",batch.fleet},
            {"paid_design_id",row.design},{"design_at_payment",row.originalTarget},
            {"design_at_factory",opt(row.factoryTarget.load())},{"design_at_write",event.design},{"stage_index",event.stage},
            {"payment_hours",batch.paidHours},{"factory_hours",opt(factory)},{"write_hours",event.hours},
            {"crossed_game_day",batch.paidHours/24!=event.hours/24},
            {"desired_pre_command",opt(row.beforeCommand)},{"queued_pre_command",opt(row.queuedBeforeCommand)},
            {"desired_at_payment",row.originalDesired?J(row.originalDesired):J(nullptr)},
            {"queued_at_payment",row.originalDesired?J(row.originalQueued):J(nullptr)},
            {"desired_before_write",event.before},{"desired_after_write",event.after},{"queued_at_write",event.queued},
            {"already_changed_before_write",same?J(event.before!=row.originalDesired):J(nullptr)},
            {"manual_before_write",event.manualBefore},{"observed_writes_on_row",row.observedWrites.load()},
            {"this_hull_increments",row.paidIncrements.load()}});
        if(event.source==Source::Overwrite){
            // All paid items on this design see the same writer. Map
            // iteration order does not identify the hull behind a +1.
            auto& entry=changes.back();
            for(const auto key:{"queue_item_id","queue_id","paid_design_id","factory_hours","design_at_factory",
                "already_changed_before_write","this_hull_increments"})entry.erase(key);
            entry["write_scope"]="single_nested_row_write_after_native_template_reset";
            entry["attributed_to_paid_hull"]=false;
        }
    }
    out.update({{"reinforcement_paid_hours",batch.paidHours},{"template_add_observer",batch.addTracking},
        {"template_remove_observer",batch.removeTracking},{"template_attachment_observer",batch.attachTracking},
        {"template_model_writes",batch.writes.load()},{"template_paid_attachment_increments",batch.paidIncrements.load()},
        {"items_with_repeated_attachment_increments",repeated},{"items_changed_during_payment",changedDuringPayment},
        {"items_retargeted_before_attachment",retargeted},{"template_first_observed_writes",std::move(changes)},
        {"template_first_write_details_truncated",first.size()>3}});
}
// A paid order can complete while the desired quantity changes. Neither a
// discrepancy nor a proposed manual edit changes completion attribution.
// F3ED00 chooses +534 when present and otherwise +530 for template matching.
inline void ObserveQuantity(Ptr b,const Batch& batch,Ptr fleet,const Span& members,bool drained,J& out){
    std::map<DesignStage,Id> matching;
    std::map<Id,DesignStage> destinations;
    bool full=true,changed=false;
    auto optional=[](Id n){return n==InvalidId?J(nullptr):J(n);};
    for(Id i=0;i<members.size;++i){
        Id id{},owner{},installed{},target{},stage{};
        if(!Read(members.data+i*4,id)){full=false;break;}
        auto obj=Resolve(b,db::CShip,rt::CShip_id,id);
        auto impl=obj+ent::CShip::ship_design_implementation;
        if(!obj||!Read(obj+ent::CShip::fleet,owner)||owner!=batch.fleet||
           !Read(impl+0x530,installed)||installed==InvalidId||!Read(impl+0x534,target)||
           !Read(impl+0x52c,stage)){full=false;break;}
        const DesignStage expected{EffectiveDesign(b,installed,target),stage};
        if(!destinations.emplace(id,expected).second){full=false;break;}
        ++matching[expected];
    }
    if(!members.stable(fleet+ent::CFleet::ships))full=false;
    J details=J::array(),choices=J::array();
    std::set<DesignStage> offered;
    const bool stableRoster=full;
    for(const auto& ptr:batch.items){
        const auto& row=*ptr;
        if(row.cancelled.load())continue;
        auto ship=row.hull.load();
        auto it=destinations.find(ship);
        const Id finalTarget=it==destinations.end()?InvalidId:it->second.first;
        const Id prior=row.factoryTarget.load(),atFactory=row.factoryDesired.load();
        const Id attachAfter=row.nativeAttachAfter.load(),attachBefore=row.nativeAttachBefore.load();
        design_template::Quantity current;
        const bool verified=stableRoster&&finalTarget!=InvalidId&&it->second.second==row.stage&&row.originalDesired&&
            design_template::Snapshot(b,batch.country,batch.fleet,finalTarget,current,row.stage,true)&&
            current.model==batch.model&&current.stage==row.stage&&current.desired;
        const bool comparable=verified&&row.originalTarget==finalTarget;
        design_template::Quantity original;
        const bool originalKnown=row.originalDesired&&stableRoster&&
            design_template::Snapshot(b,batch.country,batch.fleet,row.originalTarget,original,row.stage,true)&&
            original.model==batch.model;
        if(originalKnown&&original.desired!=row.originalDesired)changed=true;
        if(!comparable)full=false;
        const auto delta=static_cast<int>(current.desired)-static_cast<int>(row.originalDesired);
        if(comparable&&delta)changed=true;
        if(details.size()>=16)continue;
        J evidence={{"queue_item_id",row.item},{"ship_id",ship},{"paid_design_id",row.design},
            {"template_id",batch.model},{"stage_index",row.stage},{"design_at_payment",optional(row.originalTarget)},
            {"desired_before",row.originalDesired?J(row.originalDesired):J(nullptr)},
            {"payment_row_desired_now",originalKnown?J(original.desired):J(nullptr)},
            {"payment_row_delta",originalKnown?J(int(original.desired)-int(row.originalDesired)):J(nullptr)},
            {"queued_before",row.originalQueued?J(row.originalQueued):J(nullptr)},
            {"design_at_factory",optional(prior)},{"desired_at_factory",atFactory?J(atFactory):J(nullptr)},
            {"queued_at_factory",atFactory?J(row.factoryQueued.load()):J(nullptr)},
            {"last_transit_design_id",optional(row.transitTarget)},{"desired_during_transit",optional(row.transitDesired)},
            {"queued_during_transit",optional(row.transitQueued)},{"design_on_first_join_read",optional(row.joinTarget)},
            {"desired_on_first_join_read",optional(row.joinDesired)},{"queued_on_first_join_read",optional(row.joinQueued)},
             {"native_attach_desired_before",optional(attachBefore)},
             {"native_attach_desired_after",optional(attachAfter)},
             {"native_attach_design_id",optional(row.nativeAttachDesign.load())},
             {"native_attach_hours",optional(row.nativeAttachHours.load())},
             {"queued_at_native_attach",optional(row.nativeAttachQueued.load())},
             {"native_template_increment_confirmed",row.paidIncrements.load()>0},
             {"attachment_window_increment_observed",attachAfter!=InvalidId},
            {"design_id",optional(finalTarget)},{"desired_now",verified?J(current.desired):J(nullptr)},
            {"queued_now",verified?J(current.queued):J(nullptr)},{"delta",comparable?J(delta):J(nullptr)},
             {"matching_hulls_including_upgrade_targets",verified?J(matching.at(it->second)):J(nullptr)}};
        details.push_back(std::move(evidence));
        // Do not infer a user's intention from a change. Offer one
        // preflightable decrement only for an exact, unambiguous surplus.
        if(!comparable||!drained||current.queued||delta!=1||current.size<current.unit||
           row.paidIncrements.load()>1||(row.observedWrites.load()&&!row.paidIncrements.load())||
           prior!=finalTarget||atFactory!=row.originalDesired||matching.at(it->second)!=row.originalDesired||
           !offered.insert(it->second).second)continue;
        choices.push_back({{"method","order_military_action"},{"arguments",{
             {"action","template_remove_one"},{"fleet_id",batch.fleet},{"design_id",finalTarget},
             {"stage_index",row.stage},{"expected_desired",current.desired},{"expected_template_id",batch.model}}},
             {"template_id",batch.model},{"desired_before",row.originalDesired},
             {"desired_now",current.desired},{"desired_if_applied",current.desired-1},
             {"basis",row.paidIncrements.load()==1&&attachBefore==atFactory&&attachAfter==current.desired?
                 "observed_native_attachment_increment":"observed_net_surplus"},
            {"requires_explicit_intent",true},{"recheck_required",true}});
    }
    if(!full||batch.items.size()>16)choices=J::array();
    // A retargeted order can have no comparable payment row. A direct
    // comparison and nested writer on its first merge still establish
    // which row changed. Offer a guarded preview only if the live hull
    // count, command size, unchanged queue and last write all agree.
    if(stableRoster&&drained)for(const auto* event:{&batch.firstSwitchedRow,&batch.firstIncrementAtGoal}){
        if(!event->ready.load(std::memory_order_acquire))continue;
        const auto& j=event->event;
        const auto where=destinations.find(j.ship);
        const auto paid=std::find_if(batch.items.begin(),batch.items.end(),[&](const auto& item){
            return !item->ambiguous.load()&&!item->cancelled.load()&&item->hull.load()==j.ship;
        });
        design_template::Quantity current;
        const bool switched=j.source==JoinSource::Merge&&j.wanted==0&&j.installedDesired==0&&
            j.pending==j.effective&&j.installed!=j.effective&&j.effective==j.writtenDesign;
        const bool atGoal=PaidIncrementAtGoal(j);
        if(paid!=batch.items.end()&&where!=destinations.end()&&j.added&&
           (atGoal||(switched&&j.effectiveBefore==InvalidId))&&j.effectiveDesired==j.before&&
           j.before&&j.after==j.before+1&&j.queued==0&&
           j.writeSequence==batch.writes.load()&&(*paid)->paidIncrements.load()==1&&
           where->second==DesignStage{j.writtenDesign,(*paid)->stage}&&matching.at(where->second)==j.before&&
           design_template::Snapshot(b,batch.country,batch.fleet,j.writtenDesign,current,(*paid)->stage,true)&&
           current.model==batch.model&&current.desired==j.after&&!current.queued&&design_template::Fits(current,false,1)){
            J candidate={{"method","order_military_action"},{"arguments",{
                {"action","template_remove_one"},{"fleet_id",batch.fleet},{"design_id",j.writtenDesign},
                {"stage_index",current.stage},{"expected_desired",current.desired},{"expected_template_id",batch.model}}},
                {"template_id",batch.model},{"queue_item_id",(*paid)->item},{"ship_id",j.ship},
                {"write_sequence",j.writeSequence},{"desired_before",j.before},{"desired_now",j.after},
                {"desired_if_applied",j.before},{"basis",switched?"native_merge_installed_lookup_and_different_writer_row":
                    "native_paid_join_filled_original_quota_and_incremented_it"},
                {"prejoin_roster_confirmed",atGoal},
                {"requires_explicit_intent",true},{"recheck_required",true}};
            auto existing=std::find_if(choices.begin(),choices.end(),[&](const auto& option){
                return option.at("arguments")==candidate.at("arguments");
            });
            if(existing==choices.end())choices.insert(choices.begin(),candidate);
            else *existing=std::move(candidate);
        }
    }
    out.update({{"template_drift_observed",changed?J(true):full?J(false):J(nullptr)},
        {"template_drift_details",std::move(details)},{"template_recovery_candidates",std::move(choices)},
        {"template_drift_scope",batch.items.size()>16?"payment_to_join_first_16_details_no_cause_inferred":
            "payment_to_join_no_cause_inferred"}});
}
// A null Resolve alone can mean unreadable memory. Only a stable empty
// slot or a later full reference proves that the old full ID has gone away.
inline bool ReferenceRetired(Ptr b,Ptr database,std::ptrdiff_t idOffset,Id expected) noexcept {
    const auto table=engine::OpenReferenceTable(b,database);
    const auto index=expected&rt::TPdxRef_index_mask;
    if(expected==InvalidId||!table.slots||index>=table.capacity)return false;
    const auto slot=table.slots+index*rt::TPdxRefDatabase_slot_size+rt::TPdxRefDatabase_slot_object;
    Ptr current{},again{};
    Id id{},check{};
    if(!Read(slot,current)||(current&&(!Read(current+idOffset,id)||id==expected||id==InvalidId||
       (id&rt::TPdxRef_index_mask)!=index)))return false;
    const auto confirm=engine::OpenReferenceTable(b,database);
    return confirm.slots==table.slots&&confirm.capacity==table.capacity&&Read(slot,again)&&again==current&&
        (!current||(Read(current+idOffset,check)&&check==id));
}
inline bool PaidQueueContains(Ptr b,Id country,Id queue,Id item) noexcept {
    const auto obj=Resolve(b,db::CConstructionQueue,rt::CConstructionQueue_id,queue);
    Id owner{};
    return obj&&Read(obj+ent::CConstructionQueue::owner,owner)&&owner==country&&
        design_template::Includes(obj+ent::CConstructionQueue::items+rt::CPdxArray_data,item)&&
        Resolve(b,db::CConstructionQueue,rt::CConstructionQueue_id,queue)==obj;
}
// Retain queue-to-hull attribution even when only the first eight deliveries
// fit in the preview. Oversized orders already support detail_receipt paging.
inline void FactoryReferences(const Batch& batch,const Ids& hulls,J& out){
    constexpr std::size_t page=128;
    if(!hulls.empty()){
        J ids=J::array();
        for(Id id:hulls){if(ids.size()==page)break;ids.push_back(id);}
        out["factory_ship_ids"]=std::move(ids);
        if(batch.items.size()>8){
            J pairs=J::array();
            for(const auto& item:batch.items){
                const auto id=item->hull.load();
                if(id!=InvalidId&&hulls.contains(id))pairs.push_back(J::array({item->item,id}));
            }
            out["reinforcement_factory_pairs"]=std::move(pairs);
        }
    }
    out["factory_ship_ids_truncated"]=hulls.size()>page;
}
inline const char* Readback(Ptr b,Batch& batch,J& out,const std::map<Id,Id>& before){
    if(batch.world!=Pointer(b+sdk::glob::g_CurrentGameState))return "outcome_unknown";
    const auto hours=Hours(batch.world);
    if(hours==InvalidId||hours<batch.paidHours)return "outcome_unknown";
    PublishChanges(batch,out);
    if(!batch.localOperation.empty()&&batch.items.size()<=128){
        J rows=J::array();
        for(const auto& row:batch.items)rows.push_back(J::array({row->queue,row->item,row->design,row->stage}));
        out["reinforcement_queues"]=std::move(rows);
    }
    auto pending=Queue(b,batch.country,batch.fleet,batch.model);
    const bool owned=authority::OwnFleet(b,batch.country,batch.fleet);
    const auto destination=owned?Resolve(b,db::CFleet,rt::CFleet_id,batch.fleet):0;
    const bool retired=!owned&&ReferenceRetired(b,db::CFleet,rt::CFleet_id,batch.fleet);
    Id attached{};
    const bool templateRead=destination&&Read(destination+ent::CFleet::fleet_template,attached);
    const bool targetVerified=templateRead&&attached==batch.model&&pending.has_value();
    const char* targetState=targetVerified?"original_fleet_and_template":
        retired?"original_fleet_reference_retired":!owned?"original_fleet_unavailable_or_control_changed":
        templateRead&&attached!=batch.model?"original_template_replaced":"original_template_unverified";
    out["reinforcement_target_state"]=targetState;
    Ids hulls;
    Id joined{},everJoined{},witnessed{},waiting{},retargeted{},unwitnessedRetired{};
    std::map<Id,std::optional<fleet_composition::DeliveryRoster>> rosters;
    Id verifiedMembers{},withOriginal{},inOtherFleets{};
    bool unobserved=false,unknownQueue=false,unknownOriginal=false;
    J samples=J::array(),cancelled=J::array();
    std::map<std::string,std::vector<Id>> cancellations,directCancellations;
    Id templateRemoved{};
    for(const auto& record:batch.items){
        auto& row=*record;
        if(row.ambiguous.load())return "outcome_unknown";
        auto id=row.hull.load();
        const auto existing=Resolve(b,db::CConstructionQueueItem,8,row.item);
        const bool listed=pending&&pending->contains(row.item);
        // A template edit can sever the template link while the paid item
        // is still at the yard. Follow the exact item, never the slot index.
        Id payer{},queue{};
        const bool open=existing&&Read(existing+ent::CConstructionQueueItem::paying_country,payer)&&payer==batch.country&&
            Read(existing+ent::CConstructionQueueItem::queue,queue)&&queue==row.queue&&
            (listed||PaidQueueContains(b,batch.country,row.queue,row.item));
        const bool missingReceipt=!existing&&!listed&&id==InvalidId&&!row.cancelled.load()&&
            ReferenceRetired(b,db::CConstructionQueueItem,8,row.item);
        if(missingReceipt)++unwitnessedRetired;
        const bool queueKnown=open||(!existing&&!listed&&(missingReceipt||id!=InvalidId||row.cancelled.load()));
        if(!queueKnown)unknownQueue=true;
        if(row.cancelled.load()){
            if(listed||id!=InvalidId||existing)return "outcome_unknown";
            cancelled.push_back(row.item);
            if(row.cancelledByTemplate)++templateRemoved;
            if(!row.localCancellation.empty())
                (row.cancelledByTemplate?cancellations:directCancellations)[row.localCancellation].push_back(row.item);
            if(samples.size()<8)samples.push_back({{"queue_item_id",row.item},{"queue_id",row.queue},
                {"paid_design_id",row.design},{"stage_index",row.stage},{"ship_id",nullptr},
                {"still_queued",false},{"cancelled_by_template_edit",row.cancelledByTemplate},
                {"cancelled_by_queue_action",!row.cancelledByTemplate}});
            continue;
        }
        if(open)++waiting;
        Id fleet=InvalidId,design=InvalidId,target=InvalidId,stage=InvalidId;
        bool readable=false,arrived=false,atOriginal=false,member=false;
        Id originalInFleet=InvalidId;
        if(id!=InvalidId){
            ++witnessed;
            if(!hulls.insert(id).second)return "outcome_unknown";
            auto ship=Resolve(b,db::CShip,rt::CShip_id,id);
            auto impl=ship+ent::CShip::ship_design_implementation;
            readable=ship&&Read(ship+ent::CShip::fleet,fleet)&&authority::OwnFleet(b,batch.country,fleet)&&
                Read(impl+0x530,design)&&Read(impl+0x534,target)&&Read(impl+0x52c,stage);
            if(!readable){
                // Never project another empire's current IDs or mistake
                // a lost read for destruction of a witnessed ship.
                unobserved=true;
                fleet=design=stage=target=InvalidId;
            }
            if(readable){
                auto [it,fresh]=rosters.try_emplace(fleet);
                if(fresh)it->second=fleet_composition::DeliveryMembers(b,batch.country,fleet,before);
                const auto& roster=it->second;
                if(roster&&roster->members.contains(id)&&Resolve(b,db::CShip,rt::CShip_id,id)==ship&&
                   fleet_composition::same(ship+ent::CShip::fleet,fleet)){
                    member=true;
                    ++verifiedMembers;
                    originalInFleet=roster->original;
                    if(originalInFleet==InvalidId)unknownOriginal=true;
                    else withOriginal+=originalInFleet!=0;
                    inOtherFleets+=fleet!=batch.fleet;
                }
            }
            // A backlink can move ahead of the recipient list during a transfer.
            // Keep the historical factory ID but don't publish a provisional destination.
            atOriginal=member&&fleet==batch.fleet;
            arrived=atOriginal&&queueKnown&&!open&&design==row.expectedInstalled()&&stage==row.stage;
            if(!batch.localOperation.empty()&&member&&targetVerified&&
               (fleet!=batch.fleet||(arrived&&row.joinTarget==InvalidId))){
                const auto candidate=EffectiveDesign(b,design,target);
                design_template::Quantity quantity;
                if(candidate!=InvalidId&&design_template::Snapshot(b,batch.country,batch.fleet,candidate,quantity,row.stage,true)&&
                   quantity.model==batch.model&&quantity.stage==row.stage){
                    if(arrived){row.joinTarget=candidate;row.joinDesired=quantity.desired;row.joinQueued=quantity.queued;}
                    else {row.transitTarget=candidate;row.transitDesired=quantity.desired;row.transitQueued=quantity.queued;}
                }
            }
            if(arrived){
                ++joined;
                // MP peers can poll on different days. Keep poll history
                // local to SP. Only native join/overwrite observations and
                // the current verified roster contribute to the paired fact.
                if(!batch.localOperation.empty()){
                    Id unset=InvalidId;
                    row.firstJoinedHours.compare_exchange_strong(unset,hours);
                }
                retargeted+=EffectiveDesign(b,design,target)!=design;
            }
        }
        auto optional=[](Id v){return v==InvalidId?J(nullptr):J(v);};
        const auto joinedAt=row.firstJoinedHours.load();
        const bool ever=arrived||joinedAt!=InvalidId;
        if(ever)++everJoined;
        if(samples.size()>=8)continue;
        samples.push_back({{"queue_item_id",row.item},{"queue_id",row.queue},{"still_queued",queueKnown?J(open):J(nullptr)},
            {"factory_delivery_confirmed",id!=InvalidId},{"factory_hours",optional(row.factoryHours.load())},
            {"ever_verified_at_target",ever},
            {"queue_retired_without_factory_receipt",missingReceipt},
            {"current_fleet_original_hull_count",optional(originalInFleet)},
            {"current_membership_verified",member},
            {"currently_at_original_fleet",member?J(atOriginal):J(nullptr)},
            {"current_hull_readable",id!=InvalidId?J(readable):J(nullptr)},
            {"ship_id",optional(id)},{"paid_design_id",row.design},{"installed_design_id",optional(design)},
            {"native_equivalent_rebindings",row.rebindings.load()},{"expected_installed_design_id",row.expectedInstalled()},
            {"stage_index",row.stage},{"observed_stage_index",optional(stage)},{"upgrade_design_id",optional(target)},
            {"current_fleet_id",member?optional(fleet):J(nullptr)}});
        if(!batch.localOperation.empty())samples.back()["first_verified_at_target_hours"]=optional(joinedAt);
    }
    out.update(batch.payment);
    // Factory evidence survives retirement of the receiving fleet. These are
    // historical references, not a claim that a hull is still ours or alive.
    // Only the caller's ordered hulls are included, never unrelated members.
    FactoryReferences(batch,hulls,out);
    out["currently_verified_ship_count"]=verifiedMembers;
    const bool common=verifiedMembers&&verifiedMembers+cancelled.size()==batch.items.size()&&rosters.size()==1;
    out.update({{"template_id",batch.model},{"reinforcement_item_count",batch.items.size()},
        {"reinforcement_original_hull_count",before.size()},
        {"reinforcement_common_fleet_id",common?J(rosters.begin()->first):J(nullptr)},
        {"reinforcement_common_original_hulls",common&&!unknownOriginal?J(rosters.begin()->second->original):J(nullptr)},
        {"reinforcements_with_original_hulls",verifiedMembers==witnessed&&!unknownOriginal?J(withOriginal):J(nullptr)},
        {"reinforcements_in_other_fleets",verifiedMembers==witnessed?J(inOtherFleets):J(nullptr)},
        {"queued_reinforcements_remaining",unknownQueue?J(nullptr):J(waiting)},{"reinforcement_deliveries_witnessed",witnessed},
        {"reinforcement_unwitnessed_retired_items",unwitnessedRetired},
        {"reinforcement_factory_delivery_confirmed",witnessed==batch.items.size()},{"reinforcements_ever_joined",everJoined},
        {"reinforcements_joined",joined},{"reinforcements_with_upgrade_target",retargeted},
        {"reinforcement_deliveries",std::move(samples)},{"delivery_samples_truncated",batch.items.size()>8}});
    if(batch.items.size()==1){
        out["queue_item_id"]=batch.items.front()->item;
        if(hulls.size()==1)out["ship_id"]=*hulls.begin();
    }
    if(!cancelled.empty()){
        out.update({{"cancelled_queue_count",cancelled.size()},{"remaining_queue_count",batch.items.size()-cancelled.size()},
            {"all_items_cancelled",cancelled.size()==batch.items.size()},{"reinforcement_cancellation_observed",true},
            {"template_cancellation_observed",templateRemoved!=0},{"direct_queue_cancellation_observed",templateRemoved<cancelled.size()}});
        if(cancelled.size()<=128)out["cancelled_queue_items"]=cancelled;
        else out["cancelled_queue_items_truncated"]=true;
        if(!cancellations.empty()){
            J links=J::array();
            for(const auto& [operation,items]:cancellations){
                if(links.size()>=128){out["template_cancellations_truncated"]=true;break;}
                links.push_back({{"cancel_operation_id",operation},{"queue_item_ids",items},{"refund_scope","template_batch"}});
            }
            out["template_cancellations"]=std::move(links);
        }
        if(!directCancellations.empty()){
            J links=J::array();
            for(const auto& [operation,items]:directCancellations){
                if(links.size()>=128){out["queue_cancellations_truncated"]=true;break;}
                links.push_back({{"cancel_operation_id",operation},{"queue_item_ids",items},{"refund_scope","single_queue_item"}});
            }
            out["queue_cancellations"]=std::move(links);
        }
    }
    if(!targetVerified||unobserved){
        // The factory and historical arrivals are still true. A retired
        // full reference can never be satisfied by a new fleet in its slot.
        const bool ended=retired&&!waiting&&!unknownQueue&&witnessed+unwitnessedRetired+cancelled.size()==batch.items.size();
        out.update({{"reason",!targetVerified?targetState:"delivered_hull_currently_unobservable"},
            {"delivery_confirmed",false},{"reinforcement_observation_ended",ended}});
        if(ended)batch.sealed.store(true);
        return "outcome_unknown";
    }
    if(joined+cancelled.size()==batch.items.size()){
        // A backlink alone is insufficient to show a merge completed.
        auto fleet=Resolve(b,db::CFleet,rt::CFleet_id,batch.fleet);
        Span members;
        if(!fleet||!members.open(fleet+ent::CFleet::ships))return "outcome_unknown";
        for(Id i=0;i<members.size;++i){
            Id ship{};
            if(!Read(members.data+4*i,ship))return "outcome_unknown";
            hulls.erase(ship);
        }
        if(!hulls.empty()||!members.stable(fleet+ent::CFleet::ships))return "outcome_unknown";
        if(joined)ObserveQuantity(b,batch,fleet,members,pending->empty(),out);
        J ids=J::array();
        for(const auto& item:batch.items)if(!item->cancelled.load())ids.push_back(item->hull.load());
        if(!cancelled.empty()){
            out.update({{"ship_ids",std::move(ids)},{"individual_order_attribution",true},{"delivery_confirmed",false},
                {"partial_execution",joined!=0},
                {"uncancelled_deliveries_confirmed",joined?J(true):J(nullptr)},{"reinforcement_accounting_complete",true},
                {"reason",joined?"some_reinforcements_cancelled":"all_reinforcements_cancelled"},
                {"completion_basis","native_reinforcement_cancellation_and_surviving_paid_hulls"}});
            batch.sealed.store(true);
            return "failed";
        }
        out.update({{"ship_ids",std::move(ids)},{"individual_order_attribution",true},
            {"delivery_confirmed",true},{"completion_basis",batch.rebindings.load()?
                "native_reinforcement_delivery_verified_rebind_and_target_fleet":"native_reinforcement_delivery_paid_design_and_target_fleet"}});
        batch.sealed.store(true);
        return "completed";
    }
    return waiting||witnessed+cancelled.size()==batch.items.size()?"executing":"outcome_unknown";
}
}
