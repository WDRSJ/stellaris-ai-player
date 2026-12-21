#pragma once
#include "domains/design_pair.hpp"
#include "domains/design_target.hpp"
#include "domains/charge_readback.hpp"
#include <algorithm>
#include <map>

// F3D1D0 removes the old roster reference then inserts a new design. F775D0
// retargets templates via F40240. F3FEA0 can set +534 or directly rebind
// +530 when DF1A50 recognises an equivalent design. Confirm the latter
// only with the native event for this exact ship. Do not force a refit.
namespace ai_player::design_migration {
using namespace design_pair;
inline constexpr auto Mode="native_template_replace";
inline bool Profile(Ptr b) noexcept {
    return b&&Pointer(b+0xf3d1ed)==0xd38b48fffffd2ee8ULL&&
        Pointer(b+0xf3d1fb)==0x568b48fffffc70e8ULL&&Pointer(b+0xf3d21b)==0x6c8b480003a3b0e8ULL&&
        Pointer(b+0xf776ea)==0x75c084fffc8b51e8ULL&&Pointer(b+0xf402f5)==0x48f88bfffffba6e8ULL&&
        design_delivery::TargetProfile(b)&&
        Pointer(b+0xf40472)==0xe88b4c00001609e8ULL&&Pointer(b+0xf40488)==0x0f00000558b88944ULL;
}
// A successor can leave a previously paid direct order on its original
// design. Never let the old implementation change through the in-place API.
// Capture its full resource/progress record and compare again upon return.
inline J Projects(Ptr b,Id c,Id source,const Links& links){
    J result=J::array();
    for(const auto& [item,q,d]:links){
        if(d!=source){
            // C19FB9 reads the queue's original target and C19FF0
            // installs that exact design. The old hull is a different
            // reference from that target and from a later +534 revision.
            const auto obj=Resolve(b,db::CConstructionQueueItem,8,item);
            const auto action=obj?Pointer(obj+ent::CConstructionQueueItem::back):0;
            Id target{};
            // A platform refit stores its paid target at +8 as well.
            // C1B9DA resolves the ship, C1BA17 resolves that exact target
            // and C1BA52 installs it. Neither may change on design save.
            if(!action||(Pointer(action)!=b+0x2598e20&&Pointer(action)!=b+0x2598ed0)||
               !Read(action+8,target)||target!=source)continue;
        }
        auto row=yardState(b,c,item,q,d);
        if(row.is_null())return nullptr;
        if(d==source&&!row.at("upgrade_design_id").is_null())return nullptr;
        if(d!=source&&(!row.contains("refit_ship_id")||row.at("upgrade_design_id")!=source))return nullptr;
        result.push_back(std::move(row));
    }
    return result;
}
inline void ReportProjects(const J& rows,J& out){
    out["source_shipyard_items_retained"]=rows.size();
    out["source_order_records_preserved"]=true;
    out["original_order_records"]=J::array();
    std::size_t bytes{};
    for(const auto& row:rows){
        if(out.at("original_order_records").size()>=8)break;
        bytes+=row.dump(-1,' ',true).size();
        if(bytes>6144)break;
        out["original_order_records"].push_back(row);
    }
    out["order_records_truncated"]=rows.size()!=out.at("original_order_records").size();
    out["queued_design_policy"]="preserve_existing_order_and_design";
    const auto refits=std::count_if(rows.begin(),rows.end(),[](const J& row){return row.contains("refit_ship_id");});
    const auto platforms=std::count_if(rows.begin(),rows.end(),[](const J& row){return row.contains("order_type");});
    if(platforms)out.update({{"station_platform_orders_retained",platforms},
        {"station_platform_paid_records_preserved",true},{"physical_refit_confirmed",false}});
    if(refits)out.update({{"queued_refits_retained",refits},{"queued_refit_target_preserved",true},
        {"queued_refit_policy","retain_original_paid_target_verify_template_and_hulls_separately"}});
}
struct Records {
    // Plain full IDs only. Native template insertion can reorder entries.
    // model, fleet, installed design, stage, desired count, queued count, upgrade
    std::multiset<std::array<Id,7>> models;
    // ship, fleet, installed design, stage, upgrade
    std::set<std::array<Id,5>> ships;
    // A hull can be detached from the matching template, or the fleet
    // can own more hulls than its desired count. Retain every installed
    // design and independently re-open the controller and stage.
    std::set<Id> controlledSourceHulls;
    // F3FEA0 walks CFleet::ships in native order. A sorted set of ship
    // IDs loses which hull is selected when a stage has excess members.
    std::map<Id,std::vector<Id>> roster;
    std::vector<Id> modelOrder;
    std::map<Id,Id> platformStations;
    std::set<Id> validIncoming;
    // Fleet merges can finish physically before the native maintenance
    // pass cleans the incoming reference list. Compare full entries on
    // both sides of the save without treating list length as active work.
    std::map<std::pair<Id,Id>,std::vector<Id>> incoming;
    // Queue item -> template, native target, stage, paid design. Changes to
    // the delivery target never imply a change to the paid buildable.
    std::map<Id,std::array<Id,4>> reinforcements;
    std::map<Id,J> paidOrders;
    Links yards;
    J projects=J::array();
    bool operator==(const Records&) const=default;
};
// Revalidation compares the references themselves. Two independently
// opened observations never have to share a process-local watch.
struct Snapshot : Records {
    design_delivery::TargetWatch targets;
};
inline bool Capture(Ptr b,Id country,Id source,Snapshot& out,Id original=InvalidId,const char** failure=nullptr){
    auto fail=[&](const char* why){if(failure)*failure=why;return false;};
    const auto actor=Resolve(b,db::CCountry,rt::CCountry_id,country);
    if(!Profile(b))return fail("template_migration_profile_unavailable");
    if(!authority::Actor(b,country,actor)||source==InvalidId)return fail("template_migration_country_changed");
    Links ships,models;
    Details active,templates;
    if(fleetReferences(b,actor,country,source,false,&ships,nullptr,&active).at("state")=="unknown"||
       fleetReferences(b,actor,country,source,true,&models,nullptr,&templates).at("state")=="unknown")return fail("fleet_or_template_inventory_incomplete");
    Snapshot snapshot;
    for(const auto& row:active)snapshot.roster[row.parent].push_back(row.object);
    for(const auto& row:templates)if(snapshot.modelOrder.empty()||snapshot.modelOrder.back()!=row.object)
        snapshot.modelOrder.push_back(row.object);
#ifdef M56_PRODUCTION
    Details orders;
    std::map<Id,Id> stations;
    const auto yard=yardReferences(b,country,source,&snapshot.yards,true,&orders,true,&stations);
    if(yard.at("state")=="unknown"){
        if(yard.at("reason")=="source_in_queued_refit")return fail("source_in_queued_refit");
        if(yard.at("reason")=="queued_template_target_unverified")return fail("queued_template_target_unverified");
        return fail("shipyard_implementation_inventory_incomplete");
    }
    const auto paidSource=original==InvalidId?source:original;
    snapshot.projects=Projects(b,country,paidSource,snapshot.yards);
    if(snapshot.projects.is_null())return fail("queued_order_amounts_unreadable");
    std::set<Id> refitting;
    for(const auto& order:snapshot.projects)if(order.value("order_type","")=="platform_refit")
        refitting.insert(order.at("refit_ship_id").get<Id>());
    for(const auto& row:active)if(row.platform&&(row.which==paidSource||row.which==source||row.upgrade==source||refitting.contains(row.object))){
        const auto it=stations.find(row.parent);
        if(it==stations.end()||it->second==InvalidId||
           !snapshot.platformStations.emplace(row.object,it->second).second)return fail("platform_station_unverified");
    }
    for(const auto& item:orders)if(item.reinforcement!=InvalidId&&item.matches(source)){
        if(item.reinforcementTarget!=source||item.upgrade!=InvalidId)
            return fail("queued_reinforcement_target_conflict");
        auto data=yardState(b,country,item.object,item.parent,item.which);
        if(data.is_null())return fail("queued_order_amounts_unreadable");
        snapshot.paidOrders.emplace(item.object,std::move(data));
        snapshot.reinforcements[item.object]={item.reinforcement,item.reinforcementTarget,item.stage,item.which};
    }
#else
    if(design_revision::Yards(b,country,design_revision::NativeYard{b})!=design_revision::YardState::clear)return false;
#endif
    const auto implementation=[&](Ptr object,Id expected,Id& stage,Id& upgrade){
        Id design{};
        return object&&Read(object+0x52c,stage)&&Read(object+0x530,design)&&design==expected&&
               Read(object+0x534,upgrade);
    };
    for(const auto& [s,f,d]:ships){
        auto obj=Resolve(b,db::CShip,rt::CShip_id,s);
        Id stage{},upgrade{},parent{};
        if(!obj||!Read(obj+ent::CShip::fleet,parent)||parent!=f||
           !implementation(obj+ent::CShip::ship_design_implementation,d,stage,upgrade))return false;
        if(d==(original==InvalidId?source:original)||d==source||upgrade==source||snapshot.platformStations.contains(s)){
            Id stages{};
            const auto design=Resolve(b,db::CShipDesign,rt::CShipDesign_id,d);
            if(!design||!Read(design+rt::CShipDesign_stages+12,stages)||stage>=stages||stages>32||
                !authority::OwnFleet(b,country,f))return fail("installed_design_stage_or_controller_unverified");
            if(upgrade!=InvalidId){
                const auto target=Resolve(b,db::CShipDesign,rt::CShipDesign_id,upgrade);
                if(!target||!Read(target+rt::CShipDesign_stages+12,stages)||stage>=stages||stages>32)
                    return fail("pending_design_stage_unverified");
            }
            if(d==(original==InvalidId?source:original))snapshot.controlledSourceHulls.insert(s);
        }
        snapshot.ships.insert({s,f,d,stage,upgrade});
    }
    for(const auto& [m,i,d]:models){
        auto obj=Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,m);
        Span entries;
        const auto at=obj+ent::CFleetTemplate::fleet_template_design;
        if(!obj||!entries.open(at,512)||i>=entries.size)return false;
        const auto row=entries.data+0x560*i;
        Id stage{},upgrade{},count{},fleet{},queued{};
        if(!Read(obj+ent::CFleetTemplate::fleet,fleet)||
           !Read(row+ent::CFleetTemplateDesign::count,count)||!Read(row+0x1c,queued)||
           !implementation(row+ent::CFleetTemplateDesign::ship_design_implementation,d,stage,upgrade)||
           !entries.stable(at))return false;
        if(d==source&&fleet!=InvalidId){
            const auto f=Resolve(b,db::CFleet,rt::CFleet_id,fleet);
            Id link{};
            if(!f||!authority::OwnFleet(b,country,fleet))return fail("template_fleet_not_controlled");
            if(!Read(f+ent::CFleet::fleet_template,link)||link!=m)return fail("template_fleet_backlink_changed");
            const auto merges=f+ent::CFleet::incoming_merges+rt::CPdxArray_data;
            Span refs;
            if(!refs.open(merges,4096))return fail("incoming_merges_unreadable");
            if(refs.size){
                auto& incoming=snapshot.incoming[{fleet,stage}];
                incoming.resize(refs.size);
                if(!engine::Copy(incoming.data(),refs.data,refs.size*sizeof(Id))||
                    !refs.stable(merges))return fail("incoming_merges_changed");
                for(const auto id:incoming)if(id!=fleet&&authority::OwnFleet(b,country,id))
                    snapshot.validIncoming.insert(id);
            }
        }
        snapshot.models.insert({m,fleet,d,stage,count,queued,upgrade});
    }
    if(!authority::Actor(b,country,actor))return false;
    out=std::move(snapshot);
    return true;
}
struct Selection {
    std::map<Id,Id> modelForShip;
    std::set<Id> incoming;
};
// F776EA repeats F40240 for every old stage. For each stage F402F5
// consumes matching local hulls, then F4035C visits incoming fleets in
// order for the exact outstanding balance. An already-retargeted +534 is
// no longer a candidate for a later template. No fleet is moved here.
inline bool Select(const Snapshot& before,Id source,Selection& selected){
    using Key=std::pair<Id,Id>;
    std::map<Id,Key> eligible;
    std::set<Id> mustRetarget;
    for(const auto& [ship,fleet,design,stage,target]:before.ships){
        if(design==source&&!before.controlledSourceHulls.contains(ship))return false;
        if((target==InvalidId?design:target)!=source)continue;
        if(stage>=32||!eligible.emplace(ship,Key{fleet,stage}).second)return false;
        if(target==source)mustRetarget.insert(ship);
    }
    std::map<Key,std::vector<Id>> candidates;
    for(const auto& [fleet,ships]:before.roster)for(auto ship:ships){
        auto it=eligible.find(ship);
        if(it==eligible.end())continue;
        if(it->second.first!=fleet)return false;
        candidates[it->second].push_back(ship);
        eligible.erase(it);
    }
    if(!eligible.empty())return false;
    std::map<Id,std::map<Id,Key>> rows;
    for(const auto& [model,fleet,design,stage,desired,queued,upgrade]:before.models)
        if(design==source&&!rows[model].emplace(stage,Key{fleet,desired}).second)return false;
    std::map<Key,Id> offsets;
    for(auto model:before.modelOrder){
        const auto found=rows.find(model);
        if(found==rows.end())continue;
        for(const auto& [stage,request]:found->second){
            auto [fleet,remaining]=request;
            if(fleet==InvalidId)continue;
            auto consume=[&](Id current){
                const Key key{current,stage};
                const auto it=candidates.find(key);
                if(it==candidates.end())return true;
                auto& offset=offsets[key];
                while(remaining&&offset<it->second.size()){
                    const auto ship=it->second[offset++];
                    if(!selected.modelForShip.emplace(ship,model).second)return false;
                    mustRetarget.erase(ship);
                    if(current!=fleet)selected.incoming.insert(ship);
                    --remaining;
                }
                return true;
            };
            if(!consume(fleet))return false;
            if(auto it=before.incoming.find({fleet,stage});it!=before.incoming.end()){
                std::set<Id> seen;
                for(auto next:it->second){
                    if(!remaining)break;
                    if(next==fleet||!before.validIncoming.contains(next)||!before.roster.contains(next)||
                       !seen.insert(next).second||!consume(next))return false;
                }
            }
        }
        rows.erase(found);
    }
    return rows.empty()&&mustRetarget.empty();
}
inline bool Eligible(const Snapshot& before,Id source,Selection* plan=nullptr){
    if(source==InvalidId)return false;
    for(const auto& [item,q,d]:before.yards)if(d==source&&
        std::none_of(before.projects.begin(),before.projects.end(),[&](const J& row){
            return row.at("queue_item_id")==item&&row.at("queue_id")==q&&row.at("design_id")==source;
        }))return false;
    std::set<Id> refitShips;
    for(const auto& order:before.projects)if(order.contains("refit_ship_id")){
        const auto ship=order.at("refit_ship_id").get<Id>();
        const bool platform=order.value("order_type","")=="platform_refit";
        if(platform&&(!before.platformStations.contains(ship)||
           order.at("starbase_id")!=before.platformStations.at(ship)))return false;
        if(!refitShips.insert(ship).second||order.at("upgrade_design_id")!=source||
            std::none_of(before.ships.begin(),before.ships.end(),[&](const auto& row){
                return row[0]==ship&&row[2]==order.at("design_id")&&row[2]!=source&&
                       row[3]==order.at("stage_index")&&(row[4]==source||(platform&&row[4]==InvalidId));
            }))return false;
    }
    std::map<std::pair<Id,Id>,Id> slots,queuedByModel;
    for(const auto& [item,entry]:before.reinforcements){
        if(entry[1]!=source||!before.paidOrders.contains(item))return false;
        ++queuedByModel[{entry[0],entry[2]}];
    }
    bool referenced=false;
    for(const auto& [m,f,d,stage,count,queued,upgrade]:before.models){
        if(upgrade==source)return false;
        if(d!=source)continue;
        if(!count||count>65536||stage>=32||queued>count||upgrade!=InvalidId)return false;
        if(queuedByModel[{m,stage}]!=queued)return false;
        queuedByModel.erase({m,stage});
        if(f!=InvalidId&&!slots.emplace(std::pair{f,stage},count).second)return false;
        referenced=true;
    }
    for(const auto& [s,f,d,stage,upgrade]:before.ships){
        // F3FF75 reads +534 via virtual slot 5, falling back to +530
        // only if there is no upgrade. A second save before refitting
        // therefore retargets the original hull through its pending design.
        if(d!=source&&upgrade!=source)continue;
        if(d==source&&upgrade==source)return false;
        referenced=true;
    }
    Selection local;
    return referenced&&queuedByModel.empty()&&Select(before,source,plan?*plan:local);
}
inline bool Verify(const Snapshot& before,const Snapshot& after,Id source,Id fresh,J& out,std::set<Id>* rebindIds=nullptr){
    Selection plan;
    if(fresh==InvalidId||fresh==source||!Eligible(before,source,&plan))return false;
    Snapshot expected;
    for(const auto& entry:before.yards)if(entry[2]==fresh)return false;
    expected.yards=before.yards;expected.projects=before.projects;expected.incoming=before.incoming;
    expected.roster=before.roster;expected.modelOrder=before.modelOrder;
    expected.validIncoming=before.validIncoming;expected.platformStations=before.platformStations;
    expected.reinforcements=before.reinforcements;
    expected.paidOrders=before.paidOrders;
    for(auto& [item,entry]:expected.reinforcements)entry[1]=fresh;
    expected.controlledSourceHulls=before.controlledSourceHulls;
    Id models{},ships{},retargeted{},untargeted{};
    J retained=J::array();
    std::set<Id> rebound;
    RefitGroups refits;
    std::map<Id,Id> destinations;
    for(auto row:before.models){
        if(row[2]==fresh||row[6]==fresh)return false;
        if(row[2]==source){
            destinations[row[0]]=row[1];
            row[2]=fresh;++models;
        }
        expected.models.insert(row);
    }
    for(auto row:before.ships){
        if(row[2]==fresh||row[4]==fresh)return false;
        if(row[2]==source||row[4]==source){
            if(!plan.modelForShip.contains(row[0])){
                if(row[2]!=source||!before.controlledSourceHulls.contains(row[0]))return false;
                ++untargeted;
                if(retained.size()<16)retained.push_back(row[0]);
            }else{
                retargeted+=row[4]==source;
                if(after.ships.contains({row[0],row[1],fresh,row[3],InvalidId})){
                    if(!before.targets.Verified(row[0],row[1],row[3],row[2],row[4],fresh,fresh,InvalidId)||
                       !rebound.insert(row[0]).second)return false;
                    expected.controlledSourceHulls.erase(row[0]);
                    row[2]=fresh;row[4]=InvalidId;
                }else{
                    const auto station=before.platformStations.find(row[0]);
                    const auto model=plan.modelForShip.at(row[0]);
                    if(!destinations.contains(model))return false;
                    refits.add(row[0],row[1],station==before.platformStations.end()?InvalidId:station->second,destinations.at(model));
                    row[4]=fresh;
                }
                ++ships;
            }
        }
        expected.ships.insert(row);
    }
    if(ships!=plan.modelForShip.size()||expected!=after)return false;
    refits.publish(fresh,out);
    if(rebindIds)*rebindIds=rebound;
    if(!rebound.empty()){
        J ids=J::array();
        for(auto id:rebound){if(ids.size()>=16)break;ids.push_back(id);}
        out.update({{"equivalent_rebind_hull_ids",std::move(ids)},{"equivalent_rebind_hulls_truncated",rebound.size()>16},
            {"equivalent_rebind_source","native_template_target_assignment"}});
    }
    ReportProjects(before.projects,out);
    if(!before.reinforcements.empty()){
        J records=J::array();
        for(const auto& [item,entry]:before.reinforcements){
            if(records.size()>=8)break;
            records.push_back({{"queue_item_id",item},{"template_id",entry[0]},{"stage_index",entry[2]},
                {"paid_design_id",entry[3]},{"previous_target_design_id",source},{"delivery_target_design_id",fresh}});
        }
        out.update({{"queued_reinforcements_retargeted",before.reinforcements.size()},
            {"paid_reinforcement_records_preserved",true},{"reinforcement_targets",std::move(records)},
            {"reinforcement_targets_truncated",before.reinforcements.size()>8},
            {"reinforcement_policy","preserve_paid_design_retarget_template_on_delivery"}});
    }
    if(untargeted)out.update({{"untargeted_hull_ids",std::move(retained)},
        {"untargeted_hulls_truncated",untargeted>16},{"untargeted_hull_count",untargeted},
        {"upgrade_selection_check","fleet check upgrade with construction_queue_id"}});
    out.update({{"template_migration_confirmed",models?J(true):J(nullptr)},{"template_entries_migrated",models},
        {"ship_upgrade_targets_changed",ships-rebound.size()},{"previous_upgrade_targets_reassigned",retargeted},
        {"template_target_assignments",ships},{"native_equivalent_rebindings",rebound.size()},
        {"installed_design_ids_changed",rebound.size()},{"physical_hulls_preserved",true},
        {"incoming_merge_hulls_retargeted",plan.incoming.size()},{"native_hull_selection_verified",true},
        {"station_platform_hulls_preserved",before.platformStations.size()},
        {"installed_hulls_unchanged",rebound.empty()},
        {"physical_refit_confirmed",false},{"shipyard_items_checked",before.yards.size()},
        {"native_in_place",false},{"old_design_id",source},{"new_design_id",fresh},
        {"unrelated_references_preserved",true}});
    return true;
}
// Same-ID mutation must not reinterpret any hull that is already paid for.
inline const char* Revision(Ptr b,Id c,Id source,std::string_view version,bool replace,Links* retained=nullptr,bool inplace=false,bool migrate=false){
    auto why=design_revision::Check(b,c,source,version);
#ifdef M56_PRODUCTION
    if(!why||std::string_view(why)=="owned_shipyard_busy"){
        Links items;
        const auto refs=yardReferences(b,c,source,&items,replace,nullptr,migrate);
        if(refs.at("state")=="unknown"){
            if(refs.at("reason")=="source_in_queued_refit")return "source_in_queued_refit";
            if(refs.at("reason")=="queued_template_target_unverified")return "queued_template_target_unverified";
            if(refs.at("reason")=="source_in_queued_reinforcement")return "source_in_queued_reinforcement";
            return why?why:"shipyard_or_station_inventory_incomplete";
        }
        if(items.empty()&&why)return why;
        if(replace&&refs.at("state")=="referenced"){
            if(inplace)return "source_used_by_shipyard";
            if(Projects(b,c,source,items).is_null())return "queued_order_amounts_unreadable";
        }
        if(retained)*retained=std::move(items);
        return nullptr;
    }
#endif
    return why;
}
inline const char* Validate(Ptr b,Id country,Id source,Snapshot& before){
    const char* failure="template_migration_references_or_queue_unverified";
    if(!Capture(b,country,source,before,InvalidId,&failure))return failure;
    if(!before.incoming.empty()&&(Pointer(b+0xf4033b)!=0xc78b41287dff3b41ULL||
       Pointer(b+0xf4035c)!=0x48f803fffffb3fe8ULL||Pointer(b+0xf3ff9d)!=0x707500000a44b339ULL))
        return "incoming_hull_selection_profile_unavailable";
    if(std::ranges::any_of(before.projects,[](const J& row){return row.contains("refit_ship_id");})&&
       (Pointer(b+0xc19f3c)!=0x25c08b4128418b44ULL||Pointer(b+0xc19fb9)!=0x25c08b4108418b45ULL||
        Pointer(b+0xc19ff0)!=0x868b48001b594be8ULL||Pointer(b+0xdcfa3a)!=0x078b4800000861e8ULL))
        return "queued_refit_command_profile_unavailable";
    // F40496 copies the list of order IDs to the new template row.
    // F4060D changes its target cache, not the live queue payload.
    if(!before.reinforcements.empty()&&
        (Pointer(b+0xf4060d)!=0x8b41000005308189ULL||
         Pointer(b+0xf4067d)!=0x4c8b48ff242bcee8ULL||Pointer(b+0xc152ca)!=0x8d48900032b4c1e8ULL||Pointer(b+0xc15319)!=0x000520958b068b49ULL))return "reinforcement_migration_profile_unavailable";
    if(std::ranges::any_of(before.ships,[source](const auto& s){return s[4]==source;})&&
       (Pointer(b+sdk::vt::CShipDesignImplementation+0x28)!=b+0x2a0320||
        Pointer(b+sdk::vt::CShipDesignImplementation+0x10)!=b+0x2a0370))
        return "pending_upgrade_selector_unverified";
    Selection plan;
    if(!Eligible(before,source,&plan))return "template_hull_order_incoming_or_paid_references_unverified";
    if(!plan.modelForShip.empty()&&design_delivery::TargetAvailable(b)){
        std::vector<std::array<Id,5>> candidates;
        candidates.reserve(plan.modelForShip.size());
        for(const auto& row:before.ships)if(plan.modelForShip.contains(row[0]))candidates.push_back(row);
        before.targets.Start(b,country,candidates);
    }
    return nullptr;
}
}
