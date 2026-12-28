#pragma once
#include "core/authority.hpp"
#include "domains/design_template.hpp"
#ifdef M56_PRODUCTION
#include "domains/design_pair.hpp"
#endif
#include "sdk/semantics.hpp"
#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <vector>
#include <nlohmann/json.hpp>

namespace ai_player::fleet_composition {
using Id=std::uint32_t;
using Ptr=std::uintptr_t;
using J=nlohmann::json;
using engine::Read;
using engine::Pointer;
using engine::Resolve;
using engine::InvalidId;
namespace db=sdk::db;
namespace rt=sdk::rt;
namespace ent=sdk::ent;
using Key=std::pair<Id,Id>;
struct Hull {Id id,design,stage,target,effective{InvalidId};};
struct Quantity {
    Id installed{},desired{},queued{},pending{},incomingTargets{},effective{},unknownTargets{},templateRows{};
    Id inboundInstalled{},inboundEffective{},inboundRetargeted{},inboundSourceCount{},lastInbound{InvalidId};
    std::vector<Id> inboundSources;
    std::vector<Id> items;
};
struct Frame {
    Ptr fleet{};
    Id model=InvalidId,desired{},queued{},incoming{};
    bool manual{},templateReadable{},incomingReadable{};
    std::uint8_t shipClass{};
    std::vector<Hull> hulls;
    std::map<Key,Quantity> rows;
};
inline bool same(Ptr at,Id id){Id v{};return Read(at,v)&&v==id;}
inline J ref(Id v){return v==InvalidId?J(nullptr):J(v);}

// A current roster can show where delivered ships are now. It cannot
// establish a historical merge or turn a different fleet into the target.
struct DeliveryRoster {
    Ptr fleet{};
    std::set<Id> members;
    Id original{};
};
inline std::optional<DeliveryRoster> DeliveryMembers(Ptr b,Id country,Id fleet,const std::map<Id,Id>& before){
    const auto f=Resolve(b,db::CFleet,rt::CFleet_id,fleet);
    const auto field=f+ent::CFleet::ships;
    Ptr data{};Id count{};
    if(!f||!authority::OwnFleet(b,country,fleet)||!Read(field,data)||!Read(field+12,count)||count>65536||(count&&!data))return {};
    DeliveryRoster result;
    result.fleet=f;
    for(Id i=0;i<count;++i){
        Id id{},parent{};
        if(!Read(data+4*i,id)||id==InvalidId||!result.members.insert(id).second)return {};
        if(!before.contains(id))continue;
        const auto ship=Resolve(b,db::CShip,rt::CShip_id,id);
        // Old members can be between fleets. Their count may be unknown
        // even though a newly delivered hull is verifiably on this roster.
        if(!ship||!Read(ship+ent::CShip::fleet,parent)||parent!=fleet)result.original=InvalidId;
        else if(result.original!=InvalidId)++result.original;
    }
    if(!same(field+12,count)||Pointer(field)!=data||Resolve(b,db::CFleet,rt::CFleet_id,fleet)!=f||!authority::OwnFleet(b,country,fleet))return {};
    return result;
}

// The template manager stores paid item refs on each design+stage entry.
// The same design can occur at more than one growth stage. Do not count a
// pending +534 selection as the currently mounted +530 implementation.
inline bool TemplateRows(Ptr b,Id country,Id fleet,Frame& frame){
    const auto model=Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,frame.model);
    const auto at=model+ent::CFleetTemplate::fleet_template_design;
    Ptr data{};
    Id count{};
    std::uint8_t manual{},flags{};
    if(!model||!same(model+ent::CFleetTemplate::fleet,fleet)||!Read(model+ent::CFleetTemplate::killed,flags)||(flags&2)||
       !Read(model+ent::CFleetTemplate::is_edited_by_human,manual)||manual>1||
       !Read(at,data)||!Read(at+12,count)||count>512||(count&&!data))return false;
    std::map<Key,Quantity> verified;
    std::set<Id> paid;
    Id total{};
    for(Id i=0;i<count;++i){
        const auto entry=data+0x560*i,impl=entry+ent::CFleetTemplateDesign::ship_design_implementation;
        const auto list=entry+ent::CFleetTemplateDesign::items;
        Id design{},stage{},wanted{},queued{};
        Ptr refs{};
        if(!Read(impl+rt::CShipDesignImplementation_design,design)||design==InvalidId||!Read(impl+0x52c,stage)||
           stage==InvalidId||!Read(entry+ent::CFleetTemplateDesign::count,wanted)||wanted>65536-total||
           !Read(list+8,refs)||!Read(list+0x14,queued)||queued>65536-paid.size()||(queued&&!refs))return false;
        auto& quantity=verified[{design,stage}];
        ++quantity.templateRows;quantity.desired+=wanted;total+=wanted;
        for(Id j=0;j<queued;++j){
            Id id{};
            if(!Read(refs+4*j,id)||id==InvalidId||!paid.insert(id).second)return false;
            const auto item=Resolve(b,db::CConstructionQueueItem,8,id);
            if(!item||!same(item+ent::CConstructionQueueItem::paying_country,country))return false;
            quantity.items.push_back(id);
        }
        if(!same(entry+ent::CFleetTemplateDesign::count,wanted)||Pointer(list+8)!=refs||!same(list+0x14,queued))return false;
        quantity.queued+=queued;
    }
    if(Pointer(at)!=data||!same(at+12,count)||
       Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,frame.model)!=model||
       !same(model+ent::CFleetTemplate::fleet,fleet))return false;
    frame.manual=manual!=0;frame.desired=total;frame.queued=static_cast<Id>(paid.size());
    for(auto& [key,target]:verified){
        auto& row=frame.rows[key];
        row.desired=target.desired;row.queued=target.queued;row.items=std::move(target.items);
        row.templateRows=target.templateRows;
    }
    return true;
}

inline bool Template(Ptr b,Id country,Id fleet,Frame& frame){
    return Read(frame.fleet+ent::CFleet::fleet_template,frame.model)&&frame.model!=InvalidId&&
        TemplateRows(b,country,fleet,frame)&&same(frame.fleet+ent::CFleet::fleet_template,frame.model);
}

inline bool Capture(Ptr b,Id country,Id fleet,Frame& frame){
    if(!authority::OwnFleet(b,country,fleet))return false;
    frame.fleet=Resolve(b,db::CFleet,rt::CFleet_id,fleet);
    const auto at=frame.fleet+ent::CFleet::ships;
    const auto data=Pointer(at);
    Id count{};
    if(!frame.fleet||!Read(frame.fleet+ent::CFleet::ship_class,frame.shipClass)||
       !Read(at+12,count)||count>65536||(count&&!data))return false;
    std::set<Id> unique;
    for(Id i=0;i<count;++i){
        Hull h{};
        if(!Read(data+i*4,h.id)||h.id==InvalidId||!unique.insert(h.id).second)return false;
        const auto ship=Resolve(b,db::CShip,rt::CShip_id,h.id);
        const auto impl=ship+ent::CShip::ship_design_implementation;
        if(!ship||!same(ship+ent::CShip::fleet,fleet)||
           !Read(impl+rt::CShipDesignImplementation_design,h.design)||!Read(impl+0x52c,h.stage)||
           !Read(impl+0x534,h.target))return false;
        auto& quantity=frame.rows[{h.design,h.stage}];
        ++quantity.installed;
        h.effective=h.design;
        if(h.target!=InvalidId&&h.target!=h.design){
            if(Resolve(b,db::CShipDesign,rt::CShipDesign_id,h.target)){
                ++quantity.pending;
                h.effective=h.target;
                ++frame.rows[{h.target,h.stage}].incomingTargets;
            }else ++quantity.unknownTargets;
        }
        ++frame.rows[{h.effective,h.stage}].effective;
        frame.hulls.push_back(h);
    }
    const auto incoming=frame.fleet+ent::CFleet::incoming_merges;
    frame.incomingReadable=Read(incoming+rt::CPdxArray_count,frame.incoming)&&frame.incoming<=65536&&
        (!frame.incoming||Pointer(incoming+rt::CPdxArray_data));
    frame.templateReadable=Template(b,country,fleet,frame);
    return same(at+12,count)&&Pointer(at)==data&&authority::OwnFleet(b,country,fleet)&&
        Resolve(b,db::CFleet,rt::CFleet_id,fleet)==frame.fleet;
}
inline J Summary(const Frame& frame,Id fleet){
    return {{"fleet_id",fleet},{"ship_class",frame.shipClass},{"installed_count",frame.hulls.size()},
        {"template_id",ref(frame.model)},{"template_readable",frame.templateReadable},
        {"manual_template",frame.templateReadable?J(frame.manual):J(nullptr)},
        {"desired_count",frame.templateReadable?J(frame.desired):J(nullptr)},
        {"queued_count",frame.templateReadable?J(frame.queued):J(nullptr)},
        {"incoming_merge_count",frame.incomingReadable?J(frame.incoming):J(nullptr)}};
}
// F40240 can retarget both members and inbound fleets. Resolve their
// actual hulls separately. An incoming reference may outlive its fleet,
// so a missing/foreign entry makes these totals explicitly incomplete.
inline bool Incoming(Ptr b,Id country,Id fleet,Frame& frame){
    const auto field=frame.fleet+ent::CFleet::incoming_merges;
    const auto data=Pointer(field+rt::CPdxArray_data);
    if(!frame.incomingReadable||!same(field+rt::CPdxArray_count,frame.incoming)||
       frame.incoming>4096||(!data&&frame.incoming))return false;
    if(!frame.incoming)return true;
    std::set<Id> seen{fleet},hulls;
    for(const auto& h:frame.hulls)hulls.insert(h.id);
    std::map<Key,Quantity> additional;
    for(Id i=0;i<frame.incoming;++i){
        Id source{},count{};
        if(!Read(data+4*i,source)||source==InvalidId||!seen.insert(source).second||!authority::OwnFleet(b,country,source))
            return false;
        const auto parent=Resolve(b,db::CFleet,rt::CFleet_id,source);
        const auto at=parent+ent::CFleet::ships,ships=Pointer(at);
        if(!parent||!Read(at+12,count)||!count||count>65536||hulls.size()+count>65536||!ships)return false;
        const auto track=[&](Id design,Id stage)->Quantity&{
            auto& row=additional[{design,stage}];
            if(row.lastInbound!=source){
                row.lastInbound=source;++row.inboundSourceCount;
                if(row.inboundSources.size()<8)row.inboundSources.push_back(source);
            }
            return row;
        };
        for(Id n=0;n<count;++n){
            Id id{},installed{},pending{},stage{};
            if(!Read(ships+4*n,id)||id==InvalidId||!hulls.insert(id).second)return false;
            const auto ship=Resolve(b,db::CShip,rt::CShip_id,id);
            const auto impl=ship+ent::CShip::ship_design_implementation;
            if(!ship||!same(ship+ent::CShip::fleet,source)||!Read(impl+0x52c,stage)||stage>=32||
               !Read(impl+0x530,installed)||!Resolve(b,db::CShipDesign,rt::CShipDesign_id,installed)||
               !Read(impl+0x534,pending))return false;
            ++track(installed,stage).inboundInstalled;
            const auto effective=pending!=InvalidId&&Resolve(b,db::CShipDesign,rt::CShipDesign_id,pending)?pending:installed;
            auto& destination=track(effective,stage);
            ++destination.inboundEffective;
            destination.inboundRetargeted+=installed!=effective;
        }
        if(!same(at+12,count)||Pointer(at)!=ships||!authority::OwnFleet(b,country,source)||
           Resolve(b,db::CFleet,rt::CFleet_id,source)!=parent||!same(data+4*i,source))return false;
    }
    if(!same(field+rt::CPdxArray_count,frame.incoming)||Pointer(field+rt::CPdxArray_data)!=data)return false;
    for(auto& [key,from]:additional){
        auto& row=frame.rows[key];
        row.inboundInstalled=from.inboundInstalled;row.inboundEffective=from.inboundEffective;
        row.inboundRetargeted=from.inboundRetargeted;row.inboundSourceCount=from.inboundSourceCount;
        row.inboundSources=std::move(from.inboundSources);
    }
    return true;
}
inline void InboundRow(J& row,const Quantity& q,bool complete,bool model){
    row["incoming_roster_verified"]=complete;
    if(!complete)return;
    row.update({{"incoming_installed_count",q.inboundInstalled},{"incoming_effective_count",q.inboundEffective},
        {"incoming_retargeted_count",q.inboundRetargeted},{"incoming_fleet_ids",q.inboundSources},
        {"incoming_fleet_ids_truncated",q.inboundSourceCount>q.inboundSources.size()}});
    if(model)row["desired_minus_effective_and_incoming"]=int(q.desired)-int(q.effective)-int(q.inboundEffective);
}
inline J Reinforcement(Ptr b,Id country,Id fleet,Id model){
    Frame frame;
    if(!Capture(b,country,fleet,frame)||!frame.templateReadable||frame.model!=model)return nullptr;
    const bool complete=Incoming(b,country,fleet,frame);
    J report=Summary(frame,fleet),rows=J::array();
    Id changed{};
    for(const auto& [key,q]:frame.rows){
        if(!q.desired&&!q.inboundEffective&&!q.effective)continue;
        if(q.inboundRetargeted)++changed;
        if(rows.size()>=12)continue;
        J row={{"design_id",ref(key.first)},{"stage_index",key.second},{"desired_count",q.desired},
            {"installed_count",q.installed},{"effective_design_count",q.effective},{"queued_count",q.queued}};
        InboundRow(row,q,complete,true);
        rows.push_back(std::move(row));
    }
    if(!authority::OwnFleet(b,country,fleet)||!same(frame.fleet+ent::CFleet::fleet_template,model))return nullptr;
    report.update({{"incoming_roster_verified",complete},{"retargeted_incoming_rows",complete?J(changed):J(nullptr)},
        {"design_rows_truncated",frame.rows.size()>rows.size()},{"design_rows",std::move(rows)},
        {"composition_query",{{"fleet_id",fleet},{"composition",true}}},
        {"count_scope","installed_pending_incoming_and_paid_orders_separate"}});
    return report;
}
inline J Snapshot(Ptr b,Id country,Id fleet,Id offset=0,Id limit=16,bool members=false,bool paid=false){
    Frame frame;
    if(!limit||limit>100||(members&&paid)||!Capture(b,country,fleet,frame))return nullptr;
    J result=Summary(frame,fleet),rows=J::array();
    const bool incoming=!members&&!paid&&Incoming(b,country,fleet,frame);
    if(!members&&!paid)result["incoming_roster_verified"]=incoming;
    const auto total=paid?frame.queued:static_cast<Id>(members?frame.hulls.size():frame.rows.size());
    auto identity=[&](Id id,Id stage){
        J row={{"fleet_id",fleet},{"design_id",ref(id)},{"stage_index",ref(stage)}};
        const auto design=Resolve(b,db::CShipDesign,rt::CShipDesign_id,id);
        if(design&&engine::semantic_detail::Profile(b)){
            auto name=engine::PersistentName(b,design+ent::CShipDesign::name);
            if(!name.empty()&&name.size()<=1024)row["design_name"]=name;
        }
        return row;
    };
    if(paid){
        Id i{};
        for(const auto& [key,q]:frame.rows)for(auto id:q.items){
            if(i++<offset||rows.size()>=limit)continue;
            const auto item=Resolve(b,db::CConstructionQueueItem,8,id);
            Id queue{};
            std::int64_t progress{},needed{};
            if(!item||!same(item+ent::CConstructionQueueItem::paying_country,country)||
               !Read(item+ent::CConstructionQueueItem::queue,queue))return nullptr;
            auto row=identity(key.first,key.second);
            row.update({{"queue_id",ref(queue)},{"queue_item_id",id},{"template_id",frame.model},
                {"design_basis","template_target"},{"progress_raw",Read(item+ent::CConstructionQueueItem::progress,progress)?J(std::to_string(progress)):J(nullptr)},
                {"progress_needed_raw",Read(item+ent::CConstructionQueueItem::progress_needed,needed)?J(std::to_string(needed)):J(nullptr)}});
#ifdef M56_PRODUCTION
            design_pair::Link link{id,queue,InvalidId,InvalidId,0};
            const auto action=Pointer(item+ent::CConstructionQueueItem::back);
            const char* issue{};
            const bool payload=design_pair::yardPayload(b,country,action,link);
            const bool linked=payload&&link.reinforcement==frame.model&&link.stage==key.second&&
                design_pair::reinforcementTarget(b,country,link,&issue)&&link.reinforcementTarget==key.first;
            row["paid_order_link_verified"]=linked;
            if(!linked)row["paid_order_link_reason"]=issue?issue:!payload?"reinforcement_payload_unavailable":
                link.reinforcement!=frame.model?"reinforcement_template_mismatch":"template_row_delivery_target_mismatch";
            if(linked){
                row.update({{"paid_design_id",link.which},{"paid_stage_index",link.stage},{"starbase_id",ref(link.extra)},
                    {"paid_upgrade_design_id",ref(link.upgrade)},{"cached_upgrade_design_id",ref(link.cachedUpgrade)},
                    {"template_upgrade_design_id",ref(link.templateUpgrade)},
                    {"template_target_differs_from_paid_design",link.which!=key.first}});
                auto state=design_pair::yardState(b,country,id,queue,link.which);
                if(!state.is_null())row["reserved_resources_raw"]=std::move(state.at("resources_raw"));
            }
#endif
            rows.push_back(std::move(row));
        }
    }else if(members){
        for(Id i=offset;i<total&&rows.size()<limit;++i){
            const auto& h=frame.hulls[i];
            auto row=identity(h.design,h.stage);
            row["ship_id"]=h.id;row["pending_design_id"]=ref(h.target);
            row["effective_design_id"]=ref(h.effective);
            row["pending_design_resolved"]=h.target==InvalidId?J(nullptr):J(h.target==h.effective);
            if(frame.templateReadable){
                row["template_id"]=frame.model;
                row["installed_row_desired"]=frame.rows.at({h.design,h.stage}).desired;
                row["effective_row_desired"]=frame.rows.at({h.effective,h.stage}).desired;
            }
            if(total>1&&(frame.shipClass==0||frame.shipClass==4||frame.shipClass==11))
                row["split_query"]={{"action","split_ship"},{"fleet_id",fleet},{"ship_id",h.id}};
            rows.push_back(std::move(row));
        }
    }else{
        Id i{};
        for(const auto& [key,q]:frame.rows){
            if(i++<offset)continue;
            if(rows.size()>=limit)break;
            auto row=identity(key.first,key.second);
            row.update({{"installed_count",q.installed},{"pending_design_change_count",q.pending},
                {"pending_to_this_design_count",q.incomingTargets},{"unresolved_pending_count",q.unknownTargets},
                {"effective_design_count",q.effective},{"template_id",ref(frame.model)},
                {"desired_count",frame.templateReadable?J(q.desired):J(nullptr)},
                {"queued_count",frame.templateReadable?J(q.queued):J(nullptr)},
                {"desired_minus_effective",frame.templateReadable?J(int(q.desired)-int(q.effective)):J(nullptr)},
                {"desired_minus_installed",frame.templateReadable?J(int(q.desired)-int(q.installed)):J(nullptr)}});
            InboundRow(row,q,incoming,frame.templateReadable);
            if(frame.templateReadable){
                design_template::Quantity exact;
                row["matching_template_rows"]=q.templateRows;
                row["template_edit_target_exact"]=key.first!=InvalidId&&key.second<32&&q.templateRows<=1&&
                    design_template::Snapshot(b,country,fleet,key.first,exact,key.second,true)&&
                    exact.model==frame.model&&exact.desired==q.desired&&exact.queued==q.queued;
                if(exact.model==frame.model&&q.templateRows==1)row["template_upgrade_design_id"]=ref(exact.pending);
                row["zero_would_cancel_queued_items"]=q.desired&&q.queued;
                row["queue_item_ids"]=J::array();
                for(auto id:q.items){
                    if(row.at("queue_item_ids").size()>=16)break;
                    row["queue_item_ids"].push_back(id);
                }
                row["queue_item_ids_truncated"]=q.items.size()>16;
            }
            rows.push_back(std::move(row));
        }
    }
    if(!authority::OwnFleet(b,country,fleet)||Resolve(b,db::CFleet,rt::CFleet_id,fleet)!=frame.fleet)return nullptr;
    const auto count=static_cast<Id>(rows.size());
    result.update({{"country_id",country},{"composition",true},{"ship_roster",members},{"queued_items",paid},{"offset",offset},
        {"total_count",total},{"returned_count",count},{"next_offset",offset<total&&count<total-offset?J(offset+count):J(nullptr)},
        {"rows",std::move(rows)},{"installed_basis","current_owned_hulls_by_design_and_stage"},
        {"queued_basis","template_item_ids_with_current_payer"},{"incoming_included_in_installed",false},
        {"effective_basis","installed_hulls_grouped_by_resolved_pending_target_or_installed_design_and_stage"}});
    if(!frame.templateReadable)result["template_reason"]=frame.model==InvalidId?"no_assigned_template":"template_snapshot_unverified";
    if(!paid&&frame.queued)result["queued_items_query"]={{"fleet_id",fleet},{"composition",true},{"queued_items",true}};
    if(!members)result["ship_roster_query"]={{"fleet_id",fleet},{"composition",true},{"ship_roster",true}};
    return result;
}
}
