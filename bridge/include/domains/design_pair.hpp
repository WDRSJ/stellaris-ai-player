#pragma once
#include "core/authority.hpp"
#include "domains/design_revision.hpp"
#include "domains/colonizer_build.hpp"
#include "domains/starbase_queues.hpp"
#include <map>
#include <set>
#include <array>
#include <algorithm>
#include <vector>

// 4.6.2 local paired-read evidence only. No local-player context, changes,
// command execution, or inference that a peer has the same design version.
namespace ai_player::design_pair {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using J=nlohmann::json;
using engine::Read;
using engine::Resolve;
using engine::Pointer;
using engine::InvalidId;
namespace ent=sdk::ent;
namespace rt=sdk::rt;
namespace db=sdk::db;
// A pending design is not an installation. Both the direct design save
// and the fleet manager expose a fresh native preflight, scoped to the
// actual owner of each pending ship at the time of the read.
inline J RefitCheck(Id fleet,Id station=InvalidId){
    if(station!=InvalidId)return {{"method","get_military_ship_build_options"},
        {"arguments",{{"starbase_management",true},{"starbase_id",station}}}};
    return {{"method","get_military_action"},{"arguments",{{"action","upgrade"},{"fleet_id",fleet}}}};
}
struct RefitGroups {
    struct Group {
        Id count{};
        std::vector<Id> ships;
    };
    // Actual fleet, station when present and recipient of an incoming
    // fleet. Being in transit is not proof that the ship has joined it.
    std::map<std::array<Id,3>,Group> groups;
    Id total{};
    void add(Id ship,Id fleet,Id station=InvalidId,Id destination=InvalidId){
        auto& group=groups[{fleet,station,destination==InvalidId?fleet:destination}];
        ++total;++group.count;
        if(group.ships.size()<4)group.ships.push_back(ship);
    }
    void publish(Id target,J& out) const {
        J summaries=J::array();
        for(const auto& [key,group]:groups){
            if(summaries.size()>=16)break;
            const auto [fleet,station,destination]=key;
            J row={{"fleet_id",fleet},{"target_design_id",target},{"pending_ship_count",group.count},
                {"ship_ids",group.ships},{"ship_ids_truncated",group.ships.size()!=group.count},
                {"refit_check",RefitCheck(fleet,station)}};
            if(station!=InvalidId)row["starbase_id"]=station;
            if(fleet!=destination)row["incoming_to_fleet_id"]=destination;
            summaries.push_back(std::move(row));
        }
        out.update({{"pending_physical_refit_count",total},{"refit_group_count",groups.size()},
            {"refit_groups_truncated",groups.size()>summaries.size()},{"refit_groups",std::move(summaries)}});
    }
};
static_assert(sdk::kExeTimestamp==0x6b12a621&&ent::CCountry::ship_design_collection==0x1e80&&
    rt::CShipDesign_id==0x10&&rt::CShipDesignImplementation_design==0x530);
struct Span {
    Ptr data{}; Id size{};
    // Accept the data field itself. Fleet and template SDK offsets already
    // point to the data (A28284, F7769C, F402A8, F3FF2C). Queue::items
    // identifies the CPdxArray container and needs one explicit +8.
    bool open(Ptr field,Id cap=65536) noexcept {
        return Read(field,data)&&Read(field+12,size)&&size<=cap&&(!size||data);
    }
    bool stable(Ptr field) const noexcept {
        Span other;
        return other.open(field)&&other.data==data&&other.size==size;
    }
};
struct Matches {
    Id count{},checked{};
    J examples=J::array();
    void add(Id id){
        ++count;
        if(count<=3)examples.push_back(id);
    }
    J report() const {
        return {{"state",count?"referenced":"no_match_in_scope"},{"matches",count},
            {"checked",checked},{"example_ids",examples}};
    }
};
inline J unknown(const char* why){
    return {{"state","unknown"},{"matches",nullptr},{"reason",why}};
}
// Template manager +10 includes detached templates. Count matching entries,
// not desired hull quantities. One template may have more than one entry.
// Optional exact references for a native entry/return comparison on one thread.
using Links=std::set<std::array<Id,3>>;
struct Link {
    Id object,parent,which,upgrade,stage,extra=InvalidId,wanted{},queued{};
    Id refitShip=InvalidId,reinforcement=InvalidId;
    Id reinforcementTarget=InvalidId;
    bool platform{};
    Id cachedUpgrade=InvalidId,templateUpgrade=InvalidId;
    bool operator==(const Link&) const=default;
    bool matches(Id id)const{return id!=InvalidId&&(which==id||upgrade==id||reinforcementTarget==id||
        cachedUpgrade==id||templateUpgrade==id);}
};
using Details=std::vector<Link>;
inline J fleetReferences(Ptr b,Ptr actor,Id country,Id design,bool models,Links* all=nullptr,Matches* targets=nullptr,Details* details=nullptr){
    const auto field=actor+(models?ent::CCountry::fleet_template_manager+0x10:
        ent::CCountryFleetsManager::owned_fleets);
    Span list;
    if(!list.open(field))return unknown("registry_unavailable");
    std::set<Id> seen;
    Matches out;
    for(Id i=0;i<list.size;++i){
        Id ref{},owner{};
        const auto row=list.data+(models?4*i:0x20*i+ent::CCountryFleetsManager_SOwnedFleetEntry::fleet);
        if(!Read(row,ref)||ref==InvalidId||!seen.insert(ref).second)return unknown("registry_ref_unverified");
        auto asset=models?Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,ref):Resolve(b,db::CFleet,rt::CFleet_id,ref);
        if(!asset||(!models&&(!Read(asset+0x44c,owner)||owner!=country)))return unknown("registry_owner_unverified");
        const auto at=asset+(models?ent::CFleetTemplate::fleet_template_design:ent::CFleet::ships);
        Span members;
        if(!members.open(at,models?512:65536)||members.size>65536-out.checked)return unknown("reference_limit_or_unreadable");
        out.checked+=members.size;
        std::set<Id> ships;
        for(Id j=0;j<members.size;++j){
            Id object=ref,which{},parent{};
            auto implementation=members.data+0x560*j+ent::CFleetTemplateDesign::ship_design_implementation;
            if(!models){
                if(!Read(members.data+4*j,object)||object==InvalidId||!ships.insert(object).second)
                    return unknown("invalid_ship_ref");
                const auto ship=Resolve(b,db::CShip,rt::CShip_id,object);
                if(!ship||!Read(ship+ent::CShip::fleet,parent)||parent!=ref)return unknown("ship_backlink_unverified");
                implementation=ship+ent::CShip::ship_design_implementation;
            }
            if(!Read(implementation+rt::CShipDesignImplementation_design,which)||which==InvalidId)
                return unknown("implementation_design_unreadable");
            if(all&&!all->insert({object,models?j:ref,which}).second)return unknown("duplicate_implementation");
            if(details){
                Link link{object,models?j:ref,which};
                if(!Read(implementation+0x534,link.upgrade)||!Read(implementation+0x52c,link.stage))
                    return unknown("implementation_unreadable");
                if(!models){
                    std::uint8_t cls{};
                    if(!Read(implementation+rt::CShipDesignImplementation_ship_class,cls))return unknown("ship_class_unreadable");
                    link.platform=cls==7;
                }
                if(models&&(!Read(asset+ent::CFleetTemplate::fleet,link.extra)||
                   !Read(members.data+0x560*j+ent::CFleetTemplateDesign::count,link.wanted)||
                   !Read(members.data+0x560*j+0x1c,link.queued)))return unknown("template_quantities_unreadable");
                details->push_back(link);
            }
            if(targets){
                Id upgrade{};
                if(!Read(implementation+0x534,upgrade))return unknown("pending_upgrade_unreadable");
                ++targets->checked;
                if(upgrade==design)targets->add(object);
            }
            if(which==design)out.add(object);
        }
        if(!members.stable(at))return unknown("members_changed");
    }
    return list.stable(field)?out.report():unknown("registry_changed");
}
// DFC2AB..DFC2FE builds a CBuildableShipUpgrade from the active
// fleet order and queues it. C1B840 writes target design +8 and ship +28.
// C17FC0 serializes a reinforcement's implementation +8 and template
// +560. C181C0 and C1E450 resolve both variants at delivery.
// The paid payload can outlive the fleet template. Keep payload identity
// separate from live template resolution at the ship factory callback.
inline bool reinforcementPayload(Ptr b,Ptr action,Link& link){
    if(!action)return false;
    const auto table=Pointer(action);
    std::uint8_t kind{},extended{};
    return ((table==b+0x2599190&&Pointer(table+0x20)==b+0xc1e450)||
            (table==b+0x2598f80&&Pointer(table+0x20)==b+0xc181c0))&&
        Pointer(action+8)==b+sdk::vt::CShipDesignImplementation&&
        Read(action+0x560,link.reinforcement)&&link.reinforcement!=InvalidId&&
        Read(action+0x544,kind)&&kind==2&&Read(action+0x548,extended)&&!extended&&
        Read(action+0x540,link.extra)&&Read(action+8+0x530,link.which)&&link.which!=InvalidId&&
        Read(action+8+0x534,link.upgrade)&&Read(action+8+0x52c,link.stage);
}
inline bool yardPayload(Ptr b,Id country,Ptr action,Link& link){
    if(!action)return false;
    const auto table=Pointer(action);
    std::uint8_t cls{},kind{},extended{};
    if(table==b+0x2599030&&Pointer(table+0x20)==b+0xc18af0){
        link.platform=true;
        return Pointer(action+8)==b+sdk::vt::CShipDesignImplementation&&
            Read(action+8+rt::CShipDesignImplementation_ship_class,cls)&&cls==7&&
            Read(action+0x540,link.extra)&&Read(action+8+0x530,link.which)&&link.which!=InvalidId&&
            Read(action+8+0x534,link.upgrade)&&Read(action+8+0x52c,link.stage);
    }
    if(table==b+0x2598ed0&&Pointer(table+0x20)==b+0xc1b9c0){
        link.platform=true;
        if(!Read(action+8,link.upgrade)||link.upgrade==InvalidId||!Read(action+0xc,link.extra)||
           !Read(action+0x10,link.refitShip))return false;
        auto ship=Resolve(b,db::CShip,rt::CShip_id,link.refitShip);
        auto impl=ship+ent::CShip::ship_design_implementation;
        Id fleet{},owner{};
        if(!ship||!Read(ship+ent::CShip::fleet,fleet))return false;
        auto f=Resolve(b,db::CFleet,rt::CFleet_id,fleet);
        return f&&Read(f+0x44c,owner)&&owner==country&&Read(impl+rt::CShipDesignImplementation_ship_class,cls)&&
            cls==7&&Read(impl+0x530,link.which)&&link.which!=InvalidId&&Read(impl+0x52c,link.stage);
    }
    if(table==b+0x2598e20&&Pointer(table+0x60)==b+0xc1a720){
        if(!Read(action+8,link.upgrade)||link.upgrade==InvalidId||!Read(action+0x28,link.refitShip)||
            !Read(action+0x10,link.extra)||!Read(action+0x14,kind)||kind!=2||
            !Read(action+0x18,extended)||extended)return false;
        const auto ship=Resolve(b,db::CShip,rt::CShip_id,link.refitShip);
        Id fleet{};
        if(!ship||!Read(ship+ent::CShip::fleet,fleet)||!authority::OwnFleet(b,country,fleet))return false;
        const auto implementation=ship+ent::CShip::ship_design_implementation;
        return Read(implementation+0x530,link.which)&&link.which!=InvalidId&&Read(implementation+0x52c,link.stage);
    }
    if(table==b+0x2599190||table==b+0x2598f80)
        return reinforcementPayload(b,action,link)&&Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,link.reinforcement);
    if(!(table==b+0x2599240&&Read(action+8+rt::CShipDesignImplementation_ship_class,cls)&&colonizer_build::OrdinaryPayload(b,action,cls))&&
       !(table==b+sdk::vt::CBuildableColonyShip&&Pointer(action+8)==b+sdk::vt::CShipDesignImplementation&&
         Read(action+8+rt::CShipDesignImplementation_ship_class,cls)&&cls==2&&
         Read(action+0x544,kind)&&kind==2&&Read(action+0x548,extended)&&!extended))return false;
    return Read(action+0x540,link.extra)&&Read(action+8+0x530,link.which)&&link.which!=InvalidId&&
        Read(action+8+0x534,link.upgrade)&&Read(action+8+0x52c,link.stage);
}
// C152CA -> F40790 resolves the reinforcement by its exact queue item ID.
// The paid payload and desired implementation are separate. C15319 sets
// the delivered hull's +534 target if the desired design changed in flight.
inline bool reinforcementTarget(Ptr b,Id country,Link& link,const char** issue=nullptr){
    if(issue)*issue=nullptr;
    if(link.reinforcement==InvalidId)return true;
    const auto fail=[&](const char* why){if(issue)*issue=why;return false;};
    const auto model=Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,link.reinforcement);
    const auto actor=Resolve(b,db::CCountry,rt::CCountry_id,country);
    const auto field=actor+ent::CCountry::fleet_template_manager+0x10;
    Span owned,ids,cache,entries;
    if(!model||!actor||!owned.open(field))return fail("template_manager_unreadable");
    if(!ids.open(model+0x40)||!cache.open(model+0x58)||cache.size!=ids.size)
        return fail("delivery_target_index_unavailable");
    if(!entries.open(model+ent::CFleetTemplate::fleet_template_design,512))return fail("template_rows_unavailable");
    Id n{},v{},index=InvalidId;
    for(Id i=0;i<owned.size;++i){
        if(!Read(owned.data+4*i,v))return fail("template_owner_unreadable");
        n+=v==link.reinforcement;
    }
    if(n!=1)return fail("template_owner_not_unique");
    for(Id i=0;i<ids.size;++i){
        if(!Read(ids.data+4*i,v))return fail("delivery_item_index_unreadable");
        if(v==link.object){
            if(index!=InvalidId)return fail("duplicate_delivery_item_id");
            index=i;
        }
    }
    if(index==InvalidId)return fail("delivery_item_not_indexed");
    const auto impl=cache.data+0x538*index;
    // F40818 copies both IDs. C152FB selects only cached +530 as the
    // delivery design. +534 is a separate pending upgrade and can differ
    // from both the paid buildable and the row's pending upgrade.
    Id stage{},target{},upgrade{},rowUpgrade{};
    if(Pointer(impl)!=b+sdk::vt::CShipDesignImplementation||!Read(impl+0x52c,stage)||
       !Read(impl+0x530,target)||target==InvalidId||!Read(impl+0x534,upgrade))return fail("delivery_implementation_unreadable");
    if(stage!=link.stage)return fail("delivery_stage_differs_from_paid_stage");
    n=0;
    for(Id i=0;i<entries.size;++i){
        const auto row=entries.data+0x560*i;
        Span members;
        if(!members.open(row+0x10))return fail("template_row_items_unreadable");
        for(Id j=0;j<members.size;++j){
            if(!Read(members.data+4*j,v))return fail("template_row_item_unreadable");
            if(v!=link.object)continue;
            if(++n!=1)return fail("duplicate_template_row_item");
            if(!Read(row+0x550,v)||v!=target||!Read(row+0x54c,v)||v!=stage||
               !Read(row+0x554,rowUpgrade))return fail("template_row_delivery_target_mismatch");
            // Quantity is observational. An unreadable count must not lose
            // an otherwise proven delivery. Zero denotes no usable sample.
            Id wanted{};
            if(Read(row+ent::CFleetTemplateDesign::count,wanted)&&wanted<=65536){
                link.wanted=wanted;link.queued=members.size;
            }
        }
        if(!members.stable(row+0x10))return fail("template_row_items_changed");
    }
    if(n!=1)return fail("delivery_item_template_row_missing");
    if(!owned.stable(field)||!ids.stable(model+0x40)||!cache.stable(model+0x58)||
       !entries.stable(model+ent::CFleetTemplate::fleet_template_design))return fail("delivery_template_changed");
    link.reinforcementTarget=target;
    link.cachedUpgrade=upgrade;
    link.templateUpgrade=rowUpgrade;
    return true;
}
// A busy queue by itself says nothing about a given design. Only recognize
// profiled standard ship payloads with a matching queue, station and payer.
inline J yardReferences(Ptr b,Id country,Id design,Links* all=nullptr,bool requireCleanUpgrade=false,Details* details=nullptr,bool retainPaidOrders=false,std::map<Id,Id>* stationFleets=nullptr){
    const auto table=engine::OpenReferenceTable(b,db::CStarbase);
    if(!table.slots||!table.capacity||table.capacity>65536)return unknown("station_table_unavailable");
    std::set<Id> visited,items;
    Matches out;
    for(Id i=0;i<table.capacity;++i){
        Ptr station{};
        if(!Read(table.slots+i*rt::TPdxRefDatabase_slot_size+rt::TPdxRefDatabase_slot_object,station))
            return unknown("station_slot_unreadable");
        if(!station)continue;
        Id ref{},owner{},parent{};
        starbase::Queues queues;
        if(!Read(station+rt::CStarbase_id,ref)||(ref&rt::TPdxRef_index_mask)!=i||
           Resolve(b,db::CStarbase,rt::CStarbase_id,ref)!=station||
           !starbase::EffectiveQueues(b,station,queues))return unknown("station_unverified");
        const auto qid=queues.ships;
        // C1BAF3 can select the station ship's own queue. Otherwise a
        // platform lives on +880, independently of the +884 shipyard.
        // The reference report and the write preconditions use both.
        if(details||all){
            const auto baseQueue=queues.construction;
            auto queue=baseQueue!=InvalidId?Resolve(b,db::CConstructionQueue,rt::CConstructionQueue_id,baseQueue):0;
            if(baseQueue!=InvalidId&&(!queue||!Read(queue+ent::CConstructionQueue::owner,owner)))
                return unknown("station_construction_owner_unreadable");
            if(queue&&owner==country){
                // A platform belongs to the station ship's fleet. A template
                // with the same design is not evidence of an association.
                if(stationFleets){
                    Id main{},fleet{},host{};
                    if(Read(station+ent::CStarbase::station,main)){
                        auto ship=Resolve(b,db::CShip,rt::CShip_id,main);
                        if(ship&&Read(ship+ent::CShip::fleet,fleet)){
                            auto f=Resolve(b,db::CFleet,rt::CFleet_id,fleet);
                            if(f&&Read(f+0x44c,host)&&host==country){
                                auto [it,unique]=stationFleets->emplace(fleet,ref);
                                if(!unique&&it->second!=ref)it->second=InvalidId;
                            }
                        }
                    }
                }
                // A shared carrier queue is visited once, below, after
                // recording the parent fleet for platform references.
                if(baseQueue==qid)queue=0;
            }
            if(queue&&owner==country){
                const auto field=queue+ent::CConstructionQueue::items+rt::CPdxArray_data;
                Span list;
                if(!list.open(field,65536))return unknown("station_queue_items_unreadable");
                for(Id j=0;j<list.size;++j){
                    Id item{},payer{};
                    if(!Read(list.data+j*4,item))return unknown("station_order_unreadable");
                    auto obj=Resolve(b,db::CConstructionQueueItem,8,item);
                    if(!obj||!Read(obj+ent::CConstructionQueueItem::paying_country,payer))return unknown("station_order_owner_unreadable");
                    if(payer!=country)continue;
                    auto action=Pointer(obj+ent::CConstructionQueueItem::back),vt=Pointer(action);
                    if(vt==b+0x2532e38||vt==b+0x2532ee8||vt==b+0x2532f98)continue;
                    if(vt!=b+0x2599030&&vt!=b+0x2598ed0)return unknown("station_payload_unprofiled");
                    Link link{item,baseQueue,InvalidId,InvalidId,0};
                    if(!items.insert(item).second||!Read(obj+ent::CConstructionQueueItem::queue,parent)||parent!=baseQueue||
                       !yardPayload(b,country,action,link)||link.extra!=ref)return unknown("station_platform_unverified");
                    if(out.checked>=65536)return unknown("station_queue_limit");
                    if(requireCleanUpgrade&&link.matches(design)&&link.upgrade!=InvalidId&&
                       (!retainPaidOrders||link.refitShip==InvalidId||link.upgrade!=design||link.which==design))
                        return unknown("source_in_queued_refit");
                    if(all&&!all->insert({item,baseQueue,link.which}).second)return unknown("duplicate_platform_order");
                    ++out.checked;
                    if(details)details->push_back(link);
                    if(link.which==design)out.add(item);
                }
                if(!list.stable(field))return unknown("station_queue_changed");
            }
        }
        if(qid==InvalidId)continue;
        auto q=Resolve(b,db::CConstructionQueue,rt::CConstructionQueue_id,qid);
        if(!q||!Read(q+ent::CConstructionQueue::owner,owner))return unknown("queue_owner_unreadable");
        if(owner!=country)continue;
        if(!visited.insert(qid).second)return unknown("ambiguous_station_queue");
        Span entries;
        const auto at=q+ent::CConstructionQueue::items+rt::CPdxArray_data;
        if(!entries.open(at,4096)||entries.size>65536-out.checked)return unknown("queue_limit_or_unreadable");
        out.checked+=entries.size;
        for(Id j=0;j<entries.size;++j){
            Id item{};
            if(!Read(entries.data+4*j,item)||item==InvalidId||!items.insert(item).second)return unknown("queue_item_ambiguous");
            const auto obj=Resolve(b,db::CConstructionQueueItem,8,item);
            if(!obj||!Read(obj+ent::CConstructionQueueItem::queue,parent)||parent!=qid||
               !Read(obj+ent::CConstructionQueueItem::paying_country,owner)||owner!=country)return unknown("item_owner_unverified");
            const auto action=Pointer(obj+ent::CConstructionQueueItem::back);
            if(qid==queues.construction){
                const auto vt=Pointer(action);
                if(vt==b+0x2532e38||vt==b+0x2532ee8||vt==b+0x2532f98){
                    Id host{};
                    if(!Read(action+0x10,host)||host!=ref)return unknown("shared_station_payload_mismatch");
                    --out.checked;
                    continue;
                }
            }
            Link link{item,qid,InvalidId,InvalidId,0};
            if(!yardPayload(b,country,action,link)||link.extra!=ref)return unknown("ship_payload_unprofiled");
            const char* issue{};
            if(!reinforcementTarget(b,country,link,&issue)){
                auto failed=unknown("queued_template_target_unverified");
                failed["link_reason"]=issue;
                failed["queue_item_id"]=item;
                return failed;
            }
            if(details)details->push_back(link);
            if(requireCleanUpgrade&&link.matches(design)){
                if(link.upgrade!=InvalidId&&(!retainPaidOrders||link.refitShip==InvalidId||
                    link.upgrade!=design||link.which==design))return unknown("source_in_queued_refit");
                if(link.reinforcement!=InvalidId&&!retainPaidOrders)return unknown("source_in_queued_reinforcement");
            }
            if(all&&!all->insert({item,qid,link.which}).second)return unknown("duplicate_queue_item");
            if(link.which==design)out.add(item);
        }
        if(!entries.stable(at))return unknown("yard_changed");
    }
    const auto again=engine::OpenReferenceTable(b,db::CStarbase);
    if(table.capacity!=again.capacity||table.slots!=again.slots)return unknown("station_registry_changed");
    return out.report();
}
// 89EDC0 serializes a subobject starting at item+10. The resource
// tables passed to 838420 are therefore item+38 and item+58. 89F3DB
// passes the former to 8E1B00. Stored amounts are not payment events.
inline J yardState(Ptr b,Id country,Id item,Id queue,Id design){
    const auto obj=Resolve(b,db::CConstructionQueueItem,8,item);
    Link link{item,queue,InvalidId,InvalidId,0};
    Id payer{},parent{};
    const auto action=obj?Pointer(obj+ent::CConstructionQueueItem::back):0;
    std::int64_t progress{},needed{};
    if(!action||!Read(obj+ent::CConstructionQueueItem::paying_country,payer)||payer!=country||
        !Read(obj+ent::CConstructionQueueItem::queue,parent)||parent!=queue||
        !yardPayload(b,country,action,link)||link.which!=design||
        !Read(obj+ent::CConstructionQueueItem::progress,progress)||
        !Read(obj+ent::CConstructionQueueItem::progress_needed,needed))return nullptr;
    const auto registry=Pointer(b+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto definitions=registry?Pointer(registry+rt::TGameDatabase_items):0;
    Id count{};
    if(!definitions||!Read(registry+rt::TGameDatabase_count,count)||!count||count>4096)return nullptr;
    J result={{"queue_item_id",item},{"queue_id",queue},{"starbase_id",link.extra},{"design_id",design},
        {"stage_index",link.stage},{"upgrade_design_id",link.upgrade==InvalidId?J(nullptr):J(link.upgrade)},
        {"progress_raw",std::to_string(progress)},{"progress_needed_raw",std::to_string(needed)}};
    if(link.refitShip!=InvalidId)result["refit_ship_id"]=link.refitShip;
    if(link.platform)result["order_type"]=link.refitShip==InvalidId?"defense_platform":"platform_refit";
    if(link.reinforcement!=InvalidId)result["reinforcement_template_id"]=link.reinforcement;
    for(auto offset:{0x38,0x58}){
        const auto holder=Pointer(obj+offset);
        Span values;
        if(!holder||!values.open(holder,4096)||values.size!=count)return nullptr;
        J amounts=J::object();
        for(Id i=0;i<count;++i){
            std::int64_t amount{};
            if(!Read(values.data+8*i,amount))return nullptr;
            if(!amount)continue;
            const auto def=Pointer(definitions+8*i);
            Id index{};
            if(!def||!Read(def+8,index)||index!=i)return nullptr;
            const auto key=engine::DefinitionKey(def);
            if(key.empty()||amounts.contains(key))return nullptr;
            amounts[key]=std::to_string(amount);
        }
        if(Pointer(obj+offset)!=holder||!values.stable(holder))return nullptr;
        result[offset==0x38?"resources_raw":"back_raw"]=std::move(amounts);
    }
    return result;
}
// Both the summary and exact form use the same verified edges. In particular,
// a guess at an arbitrary global design ID never permits inspecting its object.
inline void survey(Ptr b,Id country,const J& params,J& data,bool paired){
    const auto actor=Resolve(b,db::CCountry,rt::CCountry_id,country);
    if(!authority::Actor(b,country,actor)||(!params.contains("layout_view")&&!data.value("collection_verified",false)))return;
    const auto design=params.value("design_id",InvalidId);
    const bool exact=design!=InvalidId;
    const auto offset=params.value("reference_offset",0u),limit=std::clamp(params.value("reference_limit",24u),1u,128u);
    const auto at=actor+ent::CCountry::ship_design_collection+ent::CShipDesignCollection::ship_design+rt::CPdxArray_data;
    Span ids;
    if(!ids.open(at))return;
    std::set<Id> current;
    for(Id i=0;i<ids.size;++i){
        Id ref{};
        if(!Read(ids.data+4*i,ref))return;
        if(ref!=InvalidId)current.insert(ref);
    }
    const bool owned=current.contains(design);
    if(owned&&params.contains("layout_view")){
        auto page=designs::LayoutPage(b,country,design,params,true);
        if(ids.stable(at)&&authority::Actor(b,country,actor))data=std::move(page);
        return;
    }
    Matches upgrades,templateUpgrades,queueUpgrades,queuedTemplateTargets,cachedUpgrades;
    std::array<Details,3> links;
    std::map<Id,Id> stationFleets;
    const std::array<J,3> reports{
        fleetReferences(b,actor,country,design,false,nullptr,&upgrades,&links[0]),
        fleetReferences(b,actor,country,design,true,nullptr,&templateUpgrades,&links[1]),
        yardReferences(b,country,design,nullptr,false,&links[2],false,exact?&stationFleets:nullptr)};
    if(!authority::Actor(b,country,actor)||!ids.stable(at))return;
    bool complete=true;
    for(unsigned i=0;i<3;++i)if(reports[i].at("state")=="unknown"){
        links[i].clear();
        complete=false;
    }
    std::map<Id,std::array<Id,8>> counts;
    std::set<Id> historical,targets,predecessors;
    J details=J::array();
    Id n{},direct{},refits{},reinforcements{};
    for(unsigned i=0;i<3;++i)for(const auto& ref:links[i]){
        if(i==2){
            ++queueUpgrades.checked;
            if(ref.reinforcementTarget!=InvalidId){
                ++queuedTemplateTargets.checked;
                ++cachedUpgrades.checked;
                if(ref.reinforcementTarget==design)queuedTemplateTargets.add(ref.object);
                counts[ref.reinforcementTarget][6]++;
                if(!current.contains(ref.reinforcementTarget))historical.insert(ref.reinforcementTarget);
                if(ref.cachedUpgrade!=InvalidId){
                    if(ref.cachedUpgrade==design)cachedUpgrades.add(ref.object);
                    ++counts[ref.cachedUpgrade][7];
                    if(!current.contains(ref.cachedUpgrade))historical.insert(ref.cachedUpgrade);
                }
            }
            if(design!=InvalidId&&ref.upgrade==design)queueUpgrades.add(ref.object);
            if(ref.matches(design)){
                if(ref.refitShip!=InvalidId)++refits;
                else if(ref.reinforcement!=InvalidId)++reinforcements;
                else if(ref.upgrade==InvalidId)++direct;
            }
        }
        counts[ref.which][i]++;
        if(!current.contains(ref.which))historical.insert(ref.which);
        if(ref.upgrade!=InvalidId){
            counts[ref.upgrade][i+3]++;
            if(!current.contains(ref.upgrade))historical.insert(ref.upgrade);
        }
        if(!ref.matches(design))continue;
        if(ref.which==design&&ref.upgrade!=InvalidId&&ref.upgrade!=design)targets.insert(ref.upgrade);
        if(ref.upgrade==design&&ref.which!=design)predecessors.insert(ref.which);
        if(n++<offset||details.size()>=limit)continue;
        J row={{"design_id",ref.which},{"stage_index",ref.stage},
               {"upgrade_design_id",ref.upgrade==InvalidId?J(nullptr):J(ref.upgrade)}};
        if(i==0)row.update({{"kind","installed_ship"},{"ship_id",ref.object},{"fleet_id",ref.parent}});
        else if(i==1)row.update({{"kind","fleet_template"},{"template_id",ref.object},{"entry_index",ref.parent},
            {"fleet_id",ref.extra==InvalidId?J(nullptr):J(ref.extra)},{"desired",ref.wanted},{"queued",ref.queued}});
        else row.update({{"kind","shipyard_order"},{"queue_item_id",ref.object},{"queue_id",ref.parent},{"starbase_id",ref.extra}});
        if(ref.platform){
            row["template_association"]="not_applicable_station_defense";
            if(i==0){
                row["ship_role"]="defense_platform";
                auto station=stationFleets.find(ref.parent);
                if(station!=stationFleets.end()&&station->second!=InvalidId)row["starbase_id"]=station->second;
            }else if(i==2){
                row["queue_scope"]="starbase_construction";
                row["paid_target_design_id"]=ref.refitShip==InvalidId?ref.which:ref.upgrade;
            }
        }
        if(i==0&&ref.upgrade!=InvalidId&&ref.upgrade!=ref.which&&
           Resolve(b,db::CShipDesign,rt::CShipDesign_id,ref.upgrade)&&authority::OwnFleet(b,country,ref.parent)){
            if(!ref.platform)row["refit_check"]=RefitCheck(ref.parent);
            else if(row.contains("starbase_id"))row["refit_check"]=RefitCheck(ref.parent,row.at("starbase_id").get<Id>());
        }
        if(i==1&&ref.which!=InvalidId&&ref.object!=InvalidId)
            row["retrofit_check"]={{"method","get_fleets"},{"arguments",{
                {"template_id",ref.object},{"design_id",ref.which},{"retrofit_options",true}}}};
        if(i==1&&ref.extra!=InvalidId&&authority::OwnFleet(b,country,ref.extra)){
            const auto fleet=Resolve(b,db::CFleet,rt::CFleet_id,ref.extra);
            Id incoming{},back{};
            if(fleet&&Read(fleet+ent::CFleet::fleet_template,back)){
                row["template_backlink_matches"]=back==ref.object;
                if(Read(fleet+ent::CFleet::incoming_merges+rt::CPdxArray_count,incoming)&&incoming<=4096)
                    row["incoming_merge_reference_count"]=incoming;
            }
        }
        if(i==2){
            row["stored_order"]=yardState(b,country,ref.object,ref.parent,ref.which);
            row["order_type"]=ref.platform?(ref.refitShip!=InvalidId?"platform_refit":"defense_platform"):
                ref.refitShip!=InvalidId?"ship_refit":ref.reinforcement!=InvalidId?"reinforcement":"direct_build";
            if(ref.refitShip!=InvalidId)row["ship_id"]=ref.refitShip;
            if(ref.reinforcement!=InvalidId)row.update({{"template_id",ref.reinforcement},
                {"reinforcement_target_design_id",ref.reinforcementTarget},
                {"cached_upgrade_design_id",ref.cachedUpgrade==InvalidId?J(nullptr):J(ref.cachedUpgrade)},
                {"template_upgrade_design_id",ref.templateUpgrade==InvalidId?J(nullptr):J(ref.templateUpgrade)},
                {"upgrade_target_differs_from_paid_design",ref.which!=ref.reinforcementTarget}});
        }
        details.push_back(std::move(row));
    }
    data["reference_readback_complete"]=complete;
    data["reference_scope"]="owned_fleets_templates_yards_including_upgrade_targets";
    data["includes_starbase_platform_orders"]=reports[2].at("state")!="unknown";
    if(!exact){
        J old=J::array();
        J sources=J::array();
        Id pos{};
        for(auto id:historical)if(pos++>=offset&&old.size()<limit){
            old.push_back(id);
            const auto& c=counts.at(id);
            if(!c[0]&&!c[1]&&!c[2])continue;
            const auto obj=Resolve(b,db::CShipDesign,rt::CShipDesign_id,id);
            Span stages;
            Id owner{};
            if(!obj||!Read(obj+ent::CShipDesign::ship_owner_type,owner)||owner||
               !stages.open(obj+rt::CShipDesign_stages)||!stages.size||stages.size>32)continue;
            J indices=J::array();
            for(Id i=0;i<stages.size;++i){
                auto size=Pointer(stages.data+0x110*i+rt::CShipGrowthStage_ship_size);
                Id flags{};
                if(!size||!Read(size+rt::CShipSize_flags,flags)||!(flags&2))continue;
                const auto key=engine::DefinitionKey(size);
                if(!key.empty()&&(!params.contains("hull_key")||params.at("hull_key")==key))indices.push_back(i);
            }
            if(!indices.empty()&&stages.stable(obj+rt::CShipDesign_stages))
                sources.push_back({{"base_design_id",id},{"stage_indices",std::move(indices)}});
        }
        data["referenced_draft_candidates"]=std::move(sources);
        data.update({{"referenced_noncurrent_design_ids",old},{"referenced_noncurrent_count",historical.size()},
                     {"next_reference_offset",offset+old.size()<historical.size()?J(offset+old.size()):J(nullptr)}});
        if(!complete)data["reference_diagnostics"]=reports;
    }
    auto lineage=designs::Lineage(b,country,design);
    bool previous=false;
    if(lineage.is_object()){
        for(const auto& e:lineage.at("entries"))if(e.at("old_design_id")==design)previous=true;
        data["design_lineage"]=std::move(lineage);
    }
    const bool historic=!owned&&(n||previous);
    if(params.contains("layout_view")){
        if(historic&&ids.stable(at)&&authority::Actor(b,country,actor))
            data=designs::LayoutPage(b,country,design,params,false);
        return;
    }
    if(historic&&data.at("designs").empty()){
        auto row=designs::ReferencedDesign(b,country,design);
        if(!row.is_null()&&!n&&previous)row["design_state"]="observed_retired_in_world";
        if(!row.is_null()&&(!params.contains("hull_key")||params.at("hull_key")==row.at("hull_key"))){
            if(data.at("reason")=="design_id_not_current_or_not_owned")data["reason"]=nullptr;
            data["total_count"]=1;
            if(!params.value("offset",0u)){
                data["designs"].push_back(std::move(row));
                data["returned_count"]=1;
            }
        }else if(row.is_null()){
            data["reason"]=n?"owned_reference_exists_layout_unavailable":"retired_design_no_longer_resolvable";
            data["readback_complete"]=false;
        }
    }
    for(auto& row:data.at("designs")){
        auto c=counts[row.at("design_id").get<Id>()];
        auto amount=[&](unsigned i){return reports[i%3].at("state")=="unknown"?J(nullptr):J(c[i]);};
        row["reference_counts"]={{"installed_ships",amount(0)},{"templates",amount(1)},{"shipyard_items",amount(2)},
            {"ship_upgrade_targets",amount(3)},{"template_upgrade_targets",amount(4)},{"yard_upgrade_targets",amount(5)},
            {"reinforcement_targets",reports[2].at("state")=="unknown"?J(nullptr):J(c[6])},
            {"reinforcement_cached_upgrades",reports[2].at("state")=="unknown"?J(nullptr):J(c[7])}};
    }
    if(!exact)return;
    const bool returned=data.at("designs").size()==1&&data.at("designs")[0].at("design_id")==design;
    J verified=nullptr;
    if(owned&&returned){
        const auto& row=data.at("designs")[0];
        if(row.contains("design_version")&&row.at("design_version").is_string())
            verified=designs::MatchesVersion(b,country,design,row.at("design_version").get_ref<const std::string&>());
    }
    const bool unnamed=owned&&returned&&data.value("collection_verified",false)&&data.value("readback_complete",false)&&
        data.at("designs")[0].value("name_state","")=="verified_empty_native_name"&&
        data.at("designs")[0].contains("stages")&&data.at("designs")[0].at("stages").is_array()&&
        data.at("designs")[0].at("stages").size()==data.at("designs")[0].value("stage_count",0u);
    const bool known=complete&&returned&&(historic||unnamed||verified==true);
    J check={{"source",paired?"paired_local":"single_player_local"},{"country_id",country},{"design_id",design},
        {"reference_generation",design>>24},{"current_owned",owned},{"session_layout_matches",verified},
        {"peer_id_matches",nullptr},{"peer_version_matches",nullptr},{"native_version",nullptr},{"write_supported",false},
        {"owned_active_ships",reports[0]},{"owned_template_entries",reports[1]},{"owned_shipyard_items",reports[2]},
        {"owned_ship_upgrade_targets",reports[0].at("state")=="unknown"?unknown("ship_or_upgrade_unreadable"):upgrades.report()},
        {"owned_template_upgrade_targets",reports[1].at("state")=="unknown"?unknown("template_or_upgrade_unreadable"):templateUpgrades.report()},
        {"owned_shipyard_upgrade_targets",reports[2].at("state")=="unknown"?unknown("queue_or_upgrade_unreadable"):queueUpgrades.report()},
        {"owned_reinforcement_targets",reports[2].at("state")=="unknown"?unknown("queue_or_reinforcement_unreadable"):queuedTemplateTargets.report()},
        {"owned_reinforcement_cached_upgrades",reports[2].at("state")=="unknown"?unknown("queue_or_reinforcement_unreadable"):cachedUpgrades.report()},
        {"state",known?"verified_in_scope":"partial"},{"reason",known?J(nullptr):J("some_references_or_layout_unknown")},
        {"reference_count",n},{"reference_offset",offset},{"next_reference_offset",offset+details.size()<n?J(offset+details.size()):J(nullptr)},
        {"references",std::move(details)},{"observed_upgrade_design_ids",targets},{"upgrades_from_design_ids",predecessors},
        {"upgrade_evidence","native_implementation_target_only_not_physical_refit"}};
    if(historic){
        check["historical_source"]=n?"owned_implementation_outside_current_roster":"observed_native_replacement";
        if(previous&&data.at("design_lineage").contains("observed_successor_design_id")){
            const auto next=data.at("design_lineage").at("observed_successor_design_id").get<Id>();
            if(current.contains(next)&&ids.stable(at)&&designs::CurrentSource(b,country,next).is_object())
                check["current_successor_design_id"]=next;
        }
        if(returned){
            auto& old=data.at("designs")[0];
            const auto& c=counts[design];
            if((c[0]||c[1]||c[2])&&old.value("ship_size_designable",false)&&
               designs::DraftSource(b,country,design).is_object()){
                old["draft_source"]="owned_implementation_outside_current_roster";
                check["save_as_candidate"]=true;
                check["validation_method"]="validate_ship_design";
                check["validation_arguments"]={{"base_design_id",design}};
                check["commit_method"]="create_ship_design";
                check["requires_new_name"]=true;
            }
            if(!old.at("name_key").is_null()){
                J candidates=J::array();
                auto names=designs::Names(b,country);
                if(names)for(const auto& [id,name]:*names)if(!name.owner_type&&old.at("name_key")==name.key){
                    auto item=designs::CurrentSource(b,country,id);
                    if(item.is_object()&&item.at("hull_key")==old.at("hull_key"))candidates.push_back(id);
                }
                if(!candidates.empty())check["same_name_hull_candidates_only"]=std::move(candidates);
            }
        }
    }
    if(owned&&returned){
        const auto& row=data.at("designs")[0];
        const bool keyless=row.at("name_key").is_null();
        if(unnamed)check.update({{"identity_source","full_design_id"},{"name_state","verified_empty_native_name"}});
        bool migration=counts[design][1]>0||counts[design][0]>0||counts[design][3]>0;
        bool unused=!n&&complete;
        check["revision_candidates"]=J::array({"save_as_new_design"});
        auto& modes=check["revision_candidates"];
        const auto object=Resolve(b,db::CShipDesign,rt::CShipDesign_id,design);
        const auto stage=object?Pointer(object+rt::CShipDesign_stages):0;
        const auto hull=stage?Pointer(stage+rt::CShipGrowthStage_ship_size):0;
        std::uint8_t cls{};Id vars{};
        const bool manual=!row.value("auto_generated",true);
        const bool enabled=manual||(data.contains("auto_generate_designs")&&data.at("auto_generate_designs")==false);
        const bool designer=row.value("ship_size_designable",false);
        if(!designer||verified!=true){
            check["revision_candidates"]=J::array();
            check["revision_block"]=!designer?"ship_size_not_designable":"source_version_unavailable";
        }else if(keyless)check["replace_block"]="native_name_key_required";
        else if(!enabled)check["replace_block"]="generated_source_requires_auto_generation_off";
        if(verified==true&&designer&&enabled&&!keyless&&hull&&Read(hull+0x9f8,cls)&&(cls==0||cls==7)&&
            Read(object+ent::CShipDesign::name+ent::CPersistentName::variables,vars)&&!vars){
            check["replace_name_argument"]=row.at("name_key");
            if(complete&&n==direct)modes.push_back("native_replace");
            if(!cls&&manual&&row.value("literal_name",false)&&unused&&!paired&&row.at("stage_count")==1&&row.value("cost_complete",false))modes.push_back("native_component_edit");
            if(cls==7)check["platform_policy"]="preserve_in_service_platforms_and_paid_orders_refit_separately";
            if(migration&&complete&&refits==counts[design][5]&&!counts[design][4]){
                if(refits){
                    check["queued_refit_policy"]="native_validation_required_queued_refit_can_block_replacement";
                    check["pending_refit_count"]=refits;
                    check["refit_completion_requires_new_version_check"]=true;
                }
                if(counts[design][0])check["installed_hull_policy"]="native_template_targets_or_equivalent_design_rebind_without_physical_refit";
                if(reinforcements)check["reinforcement_policy"]="preserve_paid_design_retarget_template_on_delivery";
                modes.push_back("native_template_replace");
                if(counts[design][3])check["pending_upgrade_policy"]="retarget_template_linked_ships_before_refit";
            }
        }
        if(refits||reinforcements)check["pending_refit_or_reinforcement"]=true;
        check["write_scope"]="reference_report_is_read_only";
        check["same_id_supported_by_native_save"]=false;
        check["revision_mode_count"]=modes.size();
        if(paired){
            check["same_id_restriction"]="native_save_publishes_successor_id_on_both_clients";
            check["same_id_edit_supported"]=false;
            check["same_id_edit_reason"]="no_shared_native_command_to_replace_existing_design_content";
        }
        else if(n)check["same_id_restriction"]="installed_queued_or_template_design_requires_native_successor";
        if(!modes.empty()){
            check["validation_method"]="validate_ship_design";
            check["candidate_validation"]=paired?
                "validate_ship_design with design_version as expected_version; paired saves assign a new ID":
                "validate_ship_design with design_version as expected_version; only isolated native_component_edit keeps the ID";
        }
    }
    data["design_reference_check"]=std::move(check);
}
inline void append(Ptr b,Id country,const J& params,J& data,bool paired=true){
    if(!data.is_object())return;
    if(params.contains("layout_view")){
        try{
            survey(b,country,params,data,paired);
            if(data.contains("layout_view"))return;
        }catch(...){}
        data={{"readback_complete",false},{"rows",J::array()},{"layout_view",params.at("layout_view")},
              {"design_id",params.at("design_id")},{"reason","domestic_design_or_reference_unverified"},
              {"next_offset",nullptr},{"has_more",false}};
        return;
    }
    data["reference_readback_complete"]=false;
    try{survey(b,country,params,data,paired);}
    catch(...){data["reference_readback_complete"]=false;
        data["design_reference_check"]={{"state","unknown"},{"reason","design_reference_unavailable"},{"write_supported",false}};}
}
}
