#pragma once
#include "core/authority.hpp"
#include "domains/armies.hpp"
#include "domains/invasion.hpp"
#include "domains/military.hpp"
#include "domains/home_base.hpp"
#include "domains/designs.hpp"
#include "domains/design_template.hpp"
#ifdef M56_PRODUCTION
#include "domains/design_delivery.hpp"
#include "domains/design_cancellation.hpp"
#endif
#include "domains/fleet_attack.hpp"
#include "domains/fleet_composition.hpp"
#include "domains/space.hpp"
#include <map>
#include <set>
#include <string>

namespace ai_player::force_orders {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using Json=nlohmann::json;
using engine::InvalidId;
using engine::Read;
using engine::Resolve;
using engine::Pointer;
using namespace sdk::ent;
using Ships=std::map<Id,Id>; // full ship ID -> current design ID
using Fleets=std::set<Id>;
struct Order {
    std::string operation,action;
    Id country{},fleet=InvalidId,arg=InvalidId,army=InvalidId,ship=InvalidId,planet=InvalidId,
        colony=InvalidId,combat=InvalidId,native=InvalidId,model=InvalidId;
    std::uint64_t move{};
    Ships ships;
    std::map<Id,std::pair<Id,Id>> upgrades;
    Fleets prior;
    std::optional<std::pair<Id,std::uint8_t>> base;
    std::string previous;
    bool accepted{},in_combat{};
    std::optional<bool> attack_preexisting_contact;
    bool attack_arrival_observed{},attack_contact_after_order{},attack_other_contacts_observed{};
    Id rechecked_fleet=InvalidId,rechecked_ship=InvalidId;
    std::string recovery;
    std::map<Id,Id> original_stages,upgrade_queue_items;
    std::set<Id> untargeted;
    std::map<Id,Id> mergeSequences;
    std::vector<Id> mergeFleets;
    std::map<Id,std::pair<Id,Id>> mergeOrders;
    std::map<Id,Id> mergeTemplates;
    std::map<Id,std::vector<Id>> regroupQueues;
    bool cancelPrimary{},regroupSampled{},regroupBound{},regroupConflict{};
    Json regroupWitness=Json::object(),regroupEffect=Json::object();
    bool native_upgrade_rows{},conflicting_upgrade_rows{};
    military::UpgradeMode upgradeMode{};
    bool upgradeTransition{},upgradeActive{};
    std::vector<Id> precedingOrders;
    std::map<Id,std::pair<Id,Id>> proposed_upgrades;
    designs::ReplacementCursor replacementCursor;
    design_template::Quantity templateBefore;
    military::TemplateEdit templateEdit;
    std::vector<Id> templatePending;
#ifdef M56_PRODUCTION
    design_delivery::Watch supply;
    fleet_attack::BattleWatch battle;
    invasion::Watch groundLanding;
    Json upgradePayment=Json::object();
    Json templateWitness;
    std::optional<design_cancellation::Plan> templateRemoval;
#endif
    home_base::Link homeBefore;
    Id priorHome=InvalidId;
    Json homeOrders;
};
#ifdef M56_PRODUCTION
inline void BindAttack(Ptr b,Order& o,Json& receipt) {
    if(o.action!="direct_attack")return;
    if(!o.battle&&o.accepted)o.battle=fleet_attack::Bind(b,o.country,o.fleet,o.arg,o.native,o.attack_preexisting_contact);
    receipt["preexisting_target_contact"]=o.attack_preexisting_contact?Json(*o.attack_preexisting_contact):Json(nullptr);
    receipt["first_attack_attributed"]=o.attack_preexisting_contact==true?Json(false):Json(nullptr);
    if(o.attack_preexisting_contact==true)receipt["first_attack_scope"]="target_already_engaged_before_order";
    receipt["battle_won"]=nullptr;
}
#endif
inline bool Same(Ptr at,Id id) {Id n{};return Read(at,n) && id==n;}
inline Ptr Fleet(Ptr b,Id c,Id f) {
    return authority::OwnFleet(b,c,f)?Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,f):0;
}
inline std::optional<Ships> Roster(Ptr b,Id c,Id f) {
    auto fleet=Fleet(b,c,f);
    auto at=fleet+CFleet::ships;
    auto list=Pointer(at); Id count{};
    if (!fleet || !list || !Read(at+12,count) || !count || count>65536) return {};
    Ships out;
    for (Id i=0;i<count;++i) {
        Id id{},design{};
        if (!Read(list+i*4,id)) return {};
        auto ship=Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,id);
        if (!ship || !Same(ship+CShip::fleet,f) ||
            !Read(ship+CShip::ship_design_implementation+sdk::rt::CShipDesignImplementation_design,design) ||
            design==InvalidId || !out.emplace(id,design).second) return {};
    }
    if (Pointer(at)!=list || !Same(at+12,count) || Fleet(b,c,f)!=fleet) return {};
    return out;
}
#ifdef M56_PRODUCTION
// A template edit must leave every existing hull and paid queue item
// untouched, even if one stage has been upgraded since the last query.
inline Json TemplateWitness(Ptr b,Id c,Id f,const design_template::Quantity& q,
                            const Ships& ships,const std::vector<Id>& pending){
    Json hulls=Json::array(),paid=Json::array(),deliveryUpgrades=Json::array();
    for(const auto& [id,design]:ships){
        const auto ship=Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,id);
        const auto impl=ship+CShip::ship_design_implementation;
        Id stage{},upgrade{};
        if(!ship||!Same(ship+CShip::fleet,f)||!Same(impl+0x530,design)||!Read(impl+0x52c,stage)||
           !Read(impl+0x534,upgrade))return nullptr;
        hulls.push_back(Json::array({id,design,stage,upgrade}));
    }
    for(auto id:pending){
        const auto item=Resolve(b,sdk::db::CConstructionQueueItem,8,id);
        design_pair::Link link{id,InvalidId,InvalidId,InvalidId,0};
        if(!item||!Read(item+CConstructionQueueItem::queue,link.parent)||
           !design_pair::yardPayload(b,c,Pointer(item+CConstructionQueueItem::back),link)||
           link.reinforcement!=q.model||link.stage!=q.stage||!design_pair::reinforcementTarget(b,c,link)||
           link.reinforcementTarget!=q.design||link.templateUpgrade!=q.pending)return nullptr;
        auto row=design_pair::yardState(b,c,id,link.parent,link.which);
        if(row.is_null())return nullptr;
        if(link.cachedUpgrade!=InvalidId)deliveryUpgrades.push_back(Json::array({id,link.cachedUpgrade}));
        paid.push_back(std::move(row));
    }
    return {{"hulls",std::move(hulls)},{"paid",std::move(paid)},{"cached_upgrades",std::move(deliveryUpgrades)}};
}
#endif
inline bool Healthy(Ptr b,const Ships& ships) {
    for(auto [id,_]:ships) {
        auto s=Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,id);
        std::int64_t hp{},armor{},max_hp{},max_armor{};
        if (!s || !Read(s+0xb00,hp) || !Read(s+0xb10,armor) ||
            !Read(s+0xfb8,max_hp) || !Read(s+0xfc8,max_armor) ||
            max_hp<=0 || max_armor<0 || hp<max_hp || armor<max_armor) return false;
    }
    return true;
}
// DCF5D0 is the native read-only selector used by DFD57E as well as the
// player's fleet order. It returns {design, growth stage}. Query before
// submission: a nearby yard can finish before the next observation.
inline bool SelectUpgrade(Ptr b,Ptr ship,Id& design,Id& stage) noexcept {
#ifdef M56_PRODUCTION
    if(!ship||Pointer(b+0xDCF5D0)!=0xEC83485756555340ULL||
       Pointer(b+0xDCF853)!=0x00000A44868B0789ULL||
       Pointer(b+0xDFD57E)!=0x108B48FFFD204DE8ULL)return false;
    Id pair[2]{InvalidId,InvalidId};
    __try {
        if(reinterpret_cast<Id*(*)(Ptr,Id*)>(b+0xDCF5D0)(ship,pair)!=pair)return false;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    if(pair[0]==InvalidId||pair[1]>=32||!Resolve(b,sdk::db::CShipDesign,sdk::rt::CShipDesign_id,pair[0]))return false;
    design=pair[0];stage=pair[1];return true;
#else
    return false;
#endif
}
// A proposed destination is not an accepted or a paid order. In
// particular, a ship outside the template may have no explicit +534 target
// yet DCF5D0 can still choose a suitable current design.
inline void PreviewUpgrades(Ptr b,Id country,Id fleet,Json& out){
    auto ships=Roster(b,country,fleet);
    if(!ships)return;
    Json rows=Json::array();
    Id proposed{},different{},pending{};
    auto optional=[](Id id){return id==InvalidId?Json(nullptr):Json(id);};
    for(const auto& [id,design]:*ships){
        const auto ship=Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,id);
        const auto impl=ship+CShip::ship_design_implementation;
        Id current{},target{},stage{},next=InvalidId,destination=InvalidId;
        if(!ship||!Same(ship+CShip::fleet,fleet)||!Read(impl+0x530,current)||current!=design||
            !Read(impl+0x534,target)||!Read(impl+0x52c,stage))return;
        const bool selected=SelectUpgrade(b,ship,next,destination);
        const bool changed=selected&&(next!=design||destination!=stage);
        proposed+=selected;different+=changed;pending+=target!=InvalidId;
        if(rows.size()<48)rows.push_back({{"ship_id",id},{"installed_design_id",design},
            {"installed_stage_index",stage},{"pending_design_id",optional(target)},
            {"selected_design_id",optional(next)},{"selected_stage_index",optional(destination)},
            {"selected_change",selected?Json(changed):Json(nullptr)}});
    }
    out.update({{"upgrade_preview",std::move(rows)},{"upgrade_preview_truncated",ships->size()>48},
        {"fleet_ship_count",ships->size()},{"hulls_with_pending_design",pending},
        {"native_upgrade_selections",proposed},{"selected_changes",different},
        {"upgrade_preview_source","native_ship_selector_before_order"}});
}
// DFD551..DFD58A records the full hull ID and the upgrade returned
// by DCF5D0. DCF848..DCF85B and DF50C9..DF50FD identify the two
// 32-bit fields as the design reference followed by the growth stage.
inline bool UpgradePlan(Ptr b,Ptr active,Order& o) {
    namespace status=sdk::ent::CUpgradeDesignAtOrbitableFleetOrder_SBuildingStatus;
    constexpr auto array=CUpgradeDesignAtOrbitableFleetOrder::status;
    const auto data=Pointer(active+array);
    Id count{};
    if (!data || !Read(active+array+12,count) || count!=o.ships.size() || !count) return false;
    decltype(o.upgrades) plan;
    decltype(o.untargeted) untargeted;
    decltype(o.upgrade_queue_items) items;
    for(Id i=0;i<count;++i) {
        const auto row=data+0x28*i;
        Id ship{},design{},stage{},item{},state{};
        if (!Read(row+status::ship,ship) || !o.ships.contains(ship) || !o.original_stages.contains(ship) ||
            !Read(row+status::upgrade_implementation,design) ||
            !Read(row+status::upgrade_implementation+4,stage) ||
            !Read(row+status::build_queue_item,item) || !Read(row+status::status,state)) return false;
        // DFD74E..DFD77B still writes a row for a non-participant.
        // Keep it in the full-roster proof, but never count it as a refit.
        if (design==InvalidId) {
            if (stage || state || item!=InvalidId) return false;
            untargeted.insert(ship);
            design=o.ships.at(ship);
            stage=o.original_stages.at(ship);
        } else if (!Resolve(b,sdk::db::CShipDesign,sdk::rt::CShipDesign_id,design)) return false;
        if(design==o.ships.at(ship)&&stage==o.original_stages.at(ship))untargeted.insert(ship);
        if (!plan.emplace(ship,std::pair{design,stage}).second) return false;
        if (item!=InvalidId) {
            const auto obj=Resolve(b,sdk::db::CConstructionQueueItem,8,item);
            if (obj && Same(obj+CConstructionQueueItem::queue,o.arg) &&
                Same(obj+CConstructionQueueItem::paying_country,o.country)) items.emplace(ship,item);
        }
    }
    if (Pointer(active+array)!=data || !Same(active+array+12,count))return false;
    if(o.native_upgrade_rows&&(o.upgrades!=plan||o.untargeted!=untargeted)){
        o.conflicting_upgrade_rows=true;
        return false;
    }
    o.native_upgrade_rows=true;
    o.upgrades=std::move(plan);
    o.untargeted=std::move(untargeted);
    // Preserve the last witnessed, owner-checked item after the queue removes it.
    for(auto [id,item]:items)o.upgrade_queue_items[id]=item;
    return true;
}
#ifdef M56_PRODUCTION
// A refit uses the actual change in equipment, not the total price of a
// new ship. Compare only orders created in the immediate Execute window.
// Queuing after travel must not be charged to unrelated economic ticks.
inline Json RefitPayment(Ptr b,const Order& o){
    if(o.upgrade_queue_items.empty()||o.upgrade_queue_items.size()+o.untargeted.size()!=o.ships.size())
        return Json::object();
    design_delivery::ResourceTotal debits,back;
    std::set<Id> seen;
    for(auto [id,item]:o.upgrade_queue_items){
        if(!seen.insert(item).second||o.untargeted.contains(id)||!o.upgrades.contains(id)||!o.ships.contains(id))
            return Json::object();
        const auto row=design_pair::yardState(b,o.country,item,o.arg,o.ships.at(id));
        if(!row.is_object()||row.value("refit_ship_id",InvalidId)!=id||
           row.at("upgrade_design_id")!=o.upgrades.at(id).first||
           !debits.add(row.at("resources_raw"))||!back.add(row.at("back_raw")))return Json::object();
    }
    auto result=debits.compare(b,o.country,o.supply.funds,"immediate_ship_refit_command_only");
    result["queued_refit_back_raw"]=back.raw();
    result["refit_cost_record_count"]=seen.size();
    return result;
}
#endif
inline Ptr UpgradeOrder(Ptr b,const space::FleetSnapshot& view,const Order& o,bool& running){
    const auto f=view.fleet,active=Pointer(f+0x2c8),empty=Pointer(b+0x3358200),items=Pointer(f+0x2d8);
    Id count{};
    if(!f||!empty||!active||!Read(f+0x2e4,count)||count>fleet_native::QueueLimit||(count&&!items)||
       count+unsigned(active!=empty)!=view.orders.size()||!view.orders_readable||view.order_count!=view.orders.size())return 0;
    Ptr found{};
    for(size_t i=0;i<view.orders.size();++i){
        const auto& candidate=view.orders[i];
        if(candidate.id!=o.native)continue;
        running=i==0&&active!=empty;
        const auto slot=running?0:items+(i-unsigned(active!=empty))*sizeof(Ptr);
        const auto native=running?active:Pointer(slot);
        if(found||!native||running!=candidate.active||candidate.token!=0x3a9c||Pointer(native)!=b+0x25c7198||
           !Same(native+0x18,0x3a9c)||!Same(native+CFleetOrder::order_id,o.native)||
           !Same(native+CUpgradeDesignAtOrbitableFleetOrder::queue,o.arg)||(!running&&Pointer(slot)!=native))return 0;
        found=native;
    }
    return Same(f+0x2e4,count)&&Pointer(f+0x2c8)==active&&Pointer(f+0x2d8)==items&&
        Fleet(b,o.country,o.fleet)==f?found:0;
}
inline bool ObserveUpgrade(Ptr b,Order& o,Json* receipt=nullptr){
    if(o.action!="upgrade"||o.native==InvalidId)return false;
    const auto view=space::ReadFleet(b,o.country,o.fleet);
    const auto ids=fleet_attack::Existing(view);
    const bool replace=o.upgradeMode==military::UpgradeMode::Replace;
    auto expected=replace?std::vector<Id>{}:o.precedingOrders;
    expected.push_back(o.native);
    if(!ids||*ids!=expected)return false;
    bool running{};
    const auto native=UpgradeOrder(b,view,o,running);
    if(!native)return false;
    o.upgradeTransition=o.accepted=true;
    o.upgradeActive=running;
    if(running)UpgradePlan(b,native,o);
    if(receipt)receipt->update({{"native_order_id",o.native},{"order_token",0x3a9c},{"construction_queue_id",o.arg},
        {"fleet_id",o.fleet},{"country_id",o.country},{"action","upgrade"},{"queue_mode",replace?"replace":"append"},
        {"preceding_order_ids",o.precedingOrders},{"native_order_ids",expected},{"upgrade_order_observed",true},
        {"prior_orders_preserved",!replace},{"prior_orders_replaced",replace&&!o.precedingOrders.empty()},
        {"native_order_active",running},{"order_acceptance_confirmed",true}});
#ifdef M56_PRODUCTION
    if(receipt){
        o.upgradePayment=RefitPayment(b,o);
        o.supply.funds={};
        receipt->update(o.upgradePayment);
    }
#endif
    return true;
}
// Separate stable game reads from full-roster and upgrade-stage accounting.
template<class HullReader,class Successor>
inline bool UpgradeRoster(const Order& o,const Ships& now,bool finished,Json& edge,
                          HullReader hull,Successor successor) {
    if(o.conflicting_upgrade_rows){edge["reason"]="native_upgrade_targets_changed";return false;}
    if (o.upgrades.size()!=now.size() || o.ships.size()!=now.size()) return false;
    edge["upgrade_order_observed"]=o.accepted;
    edge["upgrade_targets_readable"]=true;
    edge["upgrade_target_source"]=o.native_upgrade_rows?"native_order_hulls":"native_selector_before_command";
    unsigned designs{},stages{},matched{},changed{},untouched{},successors{};
    const auto targets=now.size()-o.untargeted.size();
    Json sample=Json::array();
    for (auto [id,installed]:now) {
        Id stage{};
        Id pending=InvalidId;
        if(!o.upgrades.contains(id)||!o.original_stages.contains(id)||!o.ships.contains(id)||
           !hull(id,installed,stage,pending))return false;
        const auto [target,expected]=o.upgrades.at(id);
        const auto before=o.ships.at(id),original=o.original_stages.at(id);
        const bool skipped=o.untargeted.contains(id);
        const bool exact=target==installed && expected==stage;
        if (skipped) {
            untouched+=exact;
            continue;
        }
        bool replaced=false;
#ifdef M56_PRODUCTION
        // This is a real refit to a different successor. Distinguish it
        // from the exact requested loadout and report both full IDs.
        if(finished&&!exact&&expected==stage&&target!=installed&&before!=installed&&
           o.native_upgrade_rows&&o.upgrade_queue_items.contains(id))
            replaced=successor(target,installed);
#endif
        const bool matches=exact||replaced;
        successors+=replaced;
        matched+=matches;
        designs+=before!=installed;
        stages+=original!=stage;
        changed+=matches && (before!=installed || original!=stage);
        if (sample.size()<12) sample.push_back({{"ship_id",id},
            {"pending_design_id",pending!=InvalidId?Json(pending):Json(nullptr)},{"base_design_id",before},{"base_stage_index",original},
            {"target_design_id",target},{"target_stage_index",expected},{"installed_design_id",installed},
            {"installed_stage_index",stage},{"target_installed",exact},{"automatic_successor_installed",replaced},
            {"witnessed_queue_item_id",o.upgrade_queue_items.contains(id)?Json(o.upgrade_queue_items.at(id)):Json(nullptr)}});
    }
    const bool done=finished && changed && matched==targets && untouched==o.untargeted.size();
    edge.update({{"upgrade_hull_count",targets},{"skipped_hull_count",o.untargeted.size()},
        {"unchanged_skipped_hulls",untouched},{"changed_design_count",designs},{"changed_stage_count",stages},
        {"verified_refit_count",changed},{"matched_upgrade_hulls",matched},{"upgrade_hulls",std::move(sample)},
        {"upgrade_hulls_truncated",targets>12},{"witnessed_upgrade_queue_items",o.upgrade_queue_items.size()},
        {"all_upgrades_confirmed",done},{"physical_refit_confirmed",done}});
    edge["automatic_successor_hulls"]=successors;
    edge["all_exact_targets_installed"]=done&&!successors;
    if (done) edge["completion_basis"]=successors?"native_order_closed_full_roster_automatic_successor_verified":
        "native_order_closed_full_roster_design_and_stage_verified";
    return done;
}
inline bool UpgradeEffect(Ptr b,const Order& o,const Ships& now,bool finished,Json& edge) {
    auto hull=[&](Id id,Id installed,Id& stage,Id& pending){
        const auto ship=Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,id);
        if (!ship || !Same(ship+CShip::fleet,o.fleet) ||
            !Read(ship+CShip::ship_design_implementation+0x52c,stage) ||
            !Same(ship+CShip::ship_design_implementation+sdk::rt::CShipDesignImplementation_design,installed) ||
            (finished && !Resolve(b,sdk::db::CShipDesign,sdk::rt::CShipDesign_id,installed))) return false;
        Id value{};
        if(Read(ship+CShip::ship_design_implementation+0x534,value))pending=value;
        return true;
    };
    return UpgradeRoster(o,now,finished,edge,hull,[&](Id target,Id installed){
#ifdef M56_PRODUCTION
        return ai_player::designs::AutomaticSuccessor(b,o.country,o.replacementCursor,target,installed);
#else
        return false;
#endif
    });
}
inline bool PriorFleetIds(Ptr b,Id c,Fleets& ids){
    const auto actor=Resolve(b,sdk::db::CCountry,sdk::rt::CCountry_id,c);
    const auto at=actor+CCountryFleetsManager::owned_fleets;
    const auto list=Pointer(at);
    Id count{};
    if(!authority::Actor(b,c,actor)||!list||!Read(at+12,count)||!count||count>65536)return false;
    for(Id i=0;i<count;++i){
        Id id{};
        if(!Read(list+i*0x20+CCountryFleetsManager_SOwnedFleetEntry::fleet,id))return false;
        if(id!=InvalidId)ids.insert(id);
    }
    return authority::Actor(b,c,actor)&&Same(at+12,count)&&Pointer(at)==list;
}
inline bool CaptureRegroup(Ptr b,Order& o){
    const auto ids=o.action=="merge"?o.mergeFleets:std::vector<Id>{o.fleet};
    Json hulls=Json::array(),before=Json::array(),queues=Json::array();
    std::set<Id> seen;
    for(auto source:ids){
        fleet_composition::Frame frame;
        if(!fleet_composition::Capture(b,o.country,source,frame)||frame.hulls.empty())return false;
        before.push_back(fleet_composition::Summary(frame,source));
        for(const auto& h:frame.hulls){
            const auto it=o.ships.find(h.id);
            if(it==o.ships.end()||it->second!=h.design||!seen.insert(h.id).second)return false;
            hulls.push_back(Json::array({source,h.id,h.design,h.stage}));
        }
        if(o.action!="merge")continue;
        auto orders=fleet_attack::Existing(space::ReadFleet(b,o.country,source));
        const auto serial=o.mergeSequences.at(source);
        if(!orders||orders->size()>fleet_native::QueueLimit||std::ranges::find(*orders,serial)!=orders->end())return false;
        queues.push_back(Json::array({source,serial,*orders}));
        o.regroupQueues[source]=std::move(*orders);
    }
    if(seen.size()!=o.ships.size())return false;
    o.regroupWitness={{"hulls",std::move(hulls)},{"fleets",std::move(before)},{"queues",std::move(queues)}};
    return true;
}
inline std::optional<Order> Military(Ptr b,Id c,Id f,const std::string& action,Id arg,const std::string& op,
    const fleet_merge::Selection* merge=nullptr,military::TemplateEdit edit={}) {
    Order o{op,action,c,f,arg};
    auto fleet=Fleet(b,c,f);
    if (!fleet) return {};
    if(action=="set_home_base"){
        if(!home_base::Inspect(b,c,f,arg,o.homeBefore)||home_base::Selected(o.homeBefore,arg))return {};
        o.model=o.homeBefore.model;
        o.priorHome=empire_settings::HomeStarbase(b,c,f,o.model);
        o.homeOrders=home_base::Pending(b,c,f,o.model);
        if(o.homeOrders.is_null())return {};
        return o;
    }
    if(action=="follow_fleet")return o;
    if(action=="direct_attack"){
        if(auto contacts=fleet_contact::Local(b,c,f))o.attack_preexisting_contact=contacts->contains(arg);
        return o;
    }
    if (action=="reinforce" || action=="split_template" || action=="split_ship") {
        if (action!="split_ship"&&(!Read(fleet+CFleet::fleet_template,o.model) || o.model==InvalidId)) return {};
#ifdef M56_PRODUCTION
        if(action=="reinforce")design_delivery::Begin(b,c,f,o.model,o.supply,op);
#endif
        if (action!="reinforce") {
            if(!PriorFleetIds(b,c,o.prior)||!o.prior.contains(f))return {};
        }
    }
    if (action=="stance") return o;
    if (action=="retreat") {
        auto state=military::ReadAbsence(fleet);
        if(!state || state->active || military::InCombat(fleet)!=true)return {};
        o.in_combat=true;
        return o;
    }
    if (action=="return_to_base" || action=="repair" || action=="upgrade") {
        if (!Read(fleet+CFleet::order_id,o.native)) return {};
        if (o.native==InvalidId) o.native=0;
        if(action=="upgrade"){
            const auto ids=fleet_attack::Existing(space::ReadFleet(b,c,f));
            if(!ids||ids->size()>fleet_native::QueueLimit||std::ranges::find(*ids,o.native)!=ids->end()||
               (edit.upgrade==military::UpgradeMode::Idle&&!ids->empty())||
               (edit.upgrade==military::UpgradeMode::Append&&ids->size()>=fleet_native::QueueLimit))return {};
            o.upgradeMode=edit.upgrade;
            o.precedingOrders=*ids;
        }
    }
    auto current=Roster(b,c,f);
    if (!current) return {};
    o.ships=std::move(*current);
#ifdef M56_PRODUCTION
    if(action=="upgrade"){
        o.replacementCursor=designs::MarkReplacements(b,c);
        o.supply.funds=charge::Read(b,Pointer(b+sdk::glob::g_CurrentGameState),c);
    }
#endif
    if(design_template::Action(action)){
        if(!design_template::Ready(b,c,f,arg,action=="template_add_one",o.templateBefore,edit)||
           !design_template::QueuedItems(b,o.templateBefore,o.templatePending))return {};
        o.model=o.templateBefore.model;
        o.templateEdit=edit;
#ifdef M56_PRODUCTION
        o.templateWitness=TemplateWitness(b,c,f,o.templateBefore,o.ships,o.templatePending);
        if(o.templateWitness.is_null())return {};
        if(design_template::RemovesPaidRow(o.templateBefore,action=="template_add_one",edit.amount)){
            o.templateRemoval=design_cancellation::Before(b,c,f,o.templateBefore,o.templatePending,&o.templateWitness.at("paid"));
            if(!o.templateRemoval)return {};
        }
#endif
    }
    if (action=="upgrade") for (auto [id,design]:o.ships) {
        const auto ship=Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,id);
        Id stage{};
        if (!ship || !Same(ship+CShip::fleet,f) ||
            !Same(ship+CShip::ship_design_implementation+sdk::rt::CShipDesignImplementation_design,design) ||
            !Read(ship+CShip::ship_design_implementation+0x52c,stage)) return {};
        o.original_stages.emplace(id,stage);
        Id selected{},selectedStage{};
        if(SelectUpgrade(b,ship,selected,selectedStage))
            o.proposed_upgrades[id]={selected,selectedStage};
    }
    if (action=="split_ship"&&(!o.ships.contains(arg)||o.ships.size()<2))return {};
    if (action=="merge") {
        o.cancelPrimary=merge&&merge->cancel;
        if(merge)o.mergeFleets.assign(merge->ids().begin(),merge->ids().end());
        else o.mergeFleets={f,arg};
        if(o.mergeFleets.size()<2||o.mergeFleets.front()!=f)return {};
        for(auto id:o.mergeFleets){
            const auto parent=Fleet(b,c,id);
            Id sequence{};
            if(!parent||!Read(parent+CFleet::order_id,sequence))return {};
            if(!o.mergeSequences.emplace(id,sequence==InvalidId?0:sequence).second)return {};
            Id model{};
            if(Read(parent+CFleet::fleet_template,model)&&model!=InvalidId)o.mergeTemplates[id]=model;
            if(id==f)continue;
            auto other=Roster(b,c,id);
            if(!other)return {};
            o.ships.merge(*other);
            if(!other->empty())return {};
        }
    }
    if((action=="merge"||action=="split_ship"||action=="split_template")&&!CaptureRegroup(b,o))return {};
    return o;
}
// Splitting partitions the input roster exactly. A travelling merge can
// receive other ships while the original hulls are on their way.
template<class Location,class OwnedRoster,class Composition>
inline bool RegroupRoster(const Order& o,Json& edge,Location location,OwnedRoster rosterFor,Composition capture) {
    const bool split=o.action=="split_template"||o.action=="split_ship";
    if(o.ships.empty()||(!split&&o.action!="merge"))return false;
    Fleets ids;
    std::size_t atPrimary{},unlocated{};
    for(const auto& [id,_]:o.ships) {
        Id f{};
        if(!location(id,f)){++unlocated;continue;}
        atPrimary+=f==o.fleet;
        ids.insert(f);
    }
    if(!split){
        edge["original_ships_at_primary"]=atPrimary;
        edge["original_ships_unlocated"]=unlocated;
    }
    if(unlocated)return false;
    if (split ? (ids.size()!=2 || !ids.contains(o.fleet)) :
        (ids.size()!=1 || !ids.contains(o.fleet))) return false;
    Ships after;
    Id detached=InvalidId;
    Json memberships=Json::array(),composition=Json::array();
    for(Id f:ids) {
        if (split && f!=o.fleet && o.prior.contains(f)) return false;
        auto roster=rosterFor(f);
        if (!roster || roster->empty()) return false;
        if (split&&f!=o.fleet){
            if (o.action=="split_ship"&&(roster->size()!=1||!roster->contains(o.arg)))return false;
            detached=f;
        }
        memberships.push_back({{"fleet_id",f},{"count",roster->size()},{"first_ship",roster->begin()->first}});
        fleet_composition::Frame frame;
        if(!capture(f,frame)||frame.hulls.size()!=roster->size())return false;
        for(const auto& hull:frame.hulls)
            if(!roster->contains(hull.id)||roster->at(hull.id)!=hull.design)return false;
        composition.push_back(fleet_composition::Summary(frame,f));
        after.merge(*roster);
        if(!roster->empty())return false;
    }
    // Hull IDs include the reference generation. A refit during a long
    // rendezvous can change the design, but cannot replace a missing hull.
    if(split&&after.size()!=o.ships.size())return false;
    unsigned changed{};
    for(const auto& [id,design]:o.ships){
        auto current=after.find(id);
        if(current==after.end())return false;
        if(current->second!=design)++changed;
    }
    edge["result_ship_count"]=after.size();
    edge["additional_ship_count"]=after.size()-o.ships.size();
    if(detached!=InvalidId)edge["new_fleet_id"]=detached;
    edge["fleet_memberships"]=std::move(memberships);
    edge["result_fleet_templates"]=std::move(composition);
    edge["changed_design_count"]=changed;
    edge["result_fleet_ids"]=ids;edge["verified_ship_count"]=o.ships.size();
    return true;
}
inline bool Regroup(Ptr b,const Order& o,Json& edge) {
    auto location=[&](Id id,Id& fleet){
        auto s=Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,id);
        return s&&Read(s+CShip::fleet,fleet);
    };
    return RegroupRoster(o,edge,location,
        [&](Id f){return Roster(b,o.country,f);},
        [&](Id f,fleet_composition::Frame& frame){return fleet_composition::Capture(b,o.country,f,frame);});
}
// B5C375 skips native sorting when the country has no human controllers.
// B5C3E0..B5C47C clears each secondary queue then inserts a typed order
// pointing at the first fleet. The primary queue obeys command +41.
inline bool MergeOrder(Ptr b,Order& o,Id source) {
    const auto f=Fleet(b,o.country,source);
    if(!f||source==o.fleet)return false;
    const auto active=Pointer(f+0x2c8),queued=Pointer(f+0x2d8);
    Id count{};
    if(!Read(f+0x2e4,count)||count>fleet_native::QueueLimit||(count&&!queued))return false;
    const auto expected=o.mergeSequences.at(source);
    std::optional<std::pair<Id,Id>> match;
    const auto inspect=[&](Ptr order){
        Id target{};
        if(!order||Pointer(order)!=b+0x25c7008||!Same(order+0x18,0x350b)||!Same(order+CMergeFleetOrder::ordered_by,o.country)||
           !Same(order+CFleetOrder::order_id,expected)||!Read(order+CMergeFleetOrder::target,target)||
           target!=o.fleet||!Fleet(b,o.country,target))return;
        match.emplace(target,expected);
    };
    inspect(active);
    for(Id i=0;i<count&&!match;++i)inspect(Pointer(queued+i*sizeof(Ptr)));
    if(!match||Pointer(f+0x2c8)!=active||Pointer(f+0x2d8)!=queued||!Same(f+0x2e4,count)||
       Fleet(b,o.country,source)!=f)return false;
    o.mergeOrders[source]=*match;
    return true;
}
inline bool JoinedPrimary(Ptr b,const Order& o,Id source){
    bool seen{};
    for(const auto& hull:o.regroupWitness.at("hulls")){
        if(hull.at(0)!=source)continue;
        const auto ship=Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,hull.at(1).get<Id>());
        if(!ship||!Same(ship+CShip::fleet,o.fleet))return false;
        seen=true;
    }
    return seen&&Fleet(b,o.country,o.fleet);
}
inline bool BindMerge(Ptr b,Order& o){
    bool primaryVerified{},all=true;
    Id removed{};
    Json transitions=Json::array();
    for(auto source:o.mergeFleets){
        const auto& previous=o.regroupQueues.at(source);
        const auto after=fleet_attack::Existing(space::ReadFleet(b,o.country,source));
        const bool primary=source==o.fleet;
        const bool joined=!primary&&JoinedPrimary(b,o,source);
        const bool issued=!primary&&o.mergeOrders.contains(source)&&after&&
            *after==std::vector<Id>{o.mergeOrders.at(source).second};
        const bool expected=primary?(after&&(o.cancelPrimary?after->empty():*after==previous)):(issued||joined);
        all&=expected;
        if(primary)primaryVerified=expected;
        if(expected&&(!primary||o.cancelPrimary))removed+=static_cast<Id>(previous.size());
        transitions.push_back({{"fleet_id",source},{"prior_order_count",previous.size()},
            {"queue_transition_verified",expected},{"primary",primary},{"already_joined",joined},
            {"native_merge_order_id",issued?Json(o.mergeOrders.at(source).second):Json(nullptr)}});
    }
    o.regroupEffect={{"merge_queue_transitions",std::move(transitions)},{"cancel_orders",o.cancelPrimary},
        {"primary_queue_transition_verified",primaryVerified},{"primary_queue_preserved",primaryVerified&&!o.cancelPrimary},
        {"prior_orders_removed",removed},{"merge_queue_transition_verified",all}};
    return all;
}
inline const char* TrackRegroup(Ptr b,Order& o,Json& edge) {
    const bool merge=o.action=="merge";
    const bool immediate=!o.regroupSampled;
    o.regroupSampled=true;
    edge.update({{"country_id",o.country},{"fleet_id",o.fleet},{"action",o.action},
                 {"original_fleet_templates",o.regroupWitness.at("fleets")}});
    if(merge){
        edge["merge_fleet_ids"]=o.mergeFleets;
        if(o.mergeFleets.size()==2)edge["other_fleet_id"]=o.mergeFleets[1];
    }
    else if(o.action=="split_ship")edge["ship_id"]=o.arg;
    else edge["template_id"]=o.model;
    edge["original_ship_count"]=o.ships.size();
    const bool complete=Regroup(b,o,edge);
    bool travelling=false;
    if(merge){
        if(!complete)for(auto source:o.mergeFleets){
            if(source==o.fleet)continue;
            const bool matching=MergeOrder(b,o,source);
            travelling|=matching;
            if(!immediate&&!matching&&o.mergeOrders.contains(source)&&!JoinedPrimary(b,o,source)){
                const auto live=fleet_attack::Existing(space::ReadFleet(b,o.country,source));
                if(live&&!live->empty()&&std::ranges::find(*live,o.mergeSequences.at(source))==live->end())
                    o.regroupConflict=true;
            }
        }
        if(immediate)o.regroupBound=BindMerge(b,o);
        edge.update(o.regroupEffect);
        o.accepted|=travelling;
        Json orders=Json::array(),templates=Json::array();
        for(const auto& [source,order]:o.mergeOrders)
            orders.push_back({{"source_fleet_id",source},{"target_fleet_id",order.first},{"native_order_id",order.second}});
        for(const auto& [source,model]:o.mergeTemplates)templates.push_back({{"fleet_id",source},{"template_id",model}});
        edge["merge_orders"]=std::move(orders);
        edge["prior_fleet_templates"]=std::move(templates);
        if(o.mergeOrders.size()==1)edge.update(edge.at("merge_orders").front());
        if(complete){
            const auto id=edge.at("result_fleet_ids").front().get<Id>();
            edge["primary_fleet_retained"]=id==o.fleet;
            Id model{};
            if(Read(Fleet(b,o.country,id)+CFleet::fleet_template,model)&&model!=InvalidId)edge["result_template_id"]=model;
        }
    }else if(immediate)o.regroupBound=complete;
    edge["original_regroup_verified"]=o.regroupBound&&!o.regroupConflict;
    if(complete&&o.regroupBound&&!o.regroupConflict){
        edge["readback_confirmed"]=true;
        edge["completion_basis"]=merge?"original_hulls_in_one_owned_fleet":o.action=="split_ship"?
            "selected_ship_alone_in_new_fleet_remaining_roster_preserved":"original_hulls_partitioned_with_new_fleet";
        return "completed";
    }
    if(travelling&&o.regroupBound&&!o.regroupConflict)return "accepted";
    // A surviving primary fleet alone never indicates ongoing execution.
    // Keep the original operation under observation across publication gaps.
    edge["reason"]=!merge?"split_hull_partition_unverified":o.regroupConflict?"merge_order_replaced":
        !o.regroupBound?"original_merge_transitions_unverified":
        o.accepted?"merge_order_no_longer_observed":"merge_order_not_observed";
    if(o.regroupConflict||!o.regroupBound){
        edge["regroup_observation_ended"]=true;
        edge["recovery_required"]=false;
        return "outcome_unknown";
    }
    edge["recovery_required"]=true;
    edge["recovery_action"]="recheck_original_hull_ids_without_resubmit";
    return "outcome_unknown";
}
inline void ObserveRegroup(Ptr b,Order& o,Json& receipt){
    Json edge=Json::object();
    const std::string_view stage=TrackRegroup(b,o,edge);
    receipt.update(edge);
    receipt.update({{"same_frame_readback",stage!="outcome_unknown"},{"native_accepted",stage=="completed"||stage=="accepted"},
        {"completion_confirmed",stage=="completed"},{"readback_confirmed",stage=="completed"}});
}
inline bool GroundLoss(Ptr b,const Order& o) {
    const auto a=Resolve(b,sdk::db::CArmy,sdk::rt::CArmy_id,o.army);
    std::uint8_t alive{};std::int64_t hp{};
    return a && Same(a+CArmy::owner,o.country) && Read(a+CArmy::alive,alive) && !alive &&
        Read(a+CArmy::health,hp) && hp==0;
}
// The roster tracker validates both ends of the object graph. Only an
// uninterrupted, exact transition can bridge two transport identities.
inline const Json* Transition(const Json& events,const Order& o,const Json& row) {
    const Json* found{};
    for(const auto& e:events) {
        if(!e.contains("army_id") || e.at("army_id")!=o.army ||
           !e.contains("country_id") || e.at("country_id")!=o.country ||
           !e.contains("sampling_gap") || e.at("sampling_gap")!=false ||
           !e.contains("previous") || !e.contains("current"))continue;
        const auto& before=e.at("previous");const auto& after=e.at("current");
        if(!before.is_object() || !after.is_object())continue;
        bool same=true;
        for(auto key:{"fleet_id","ship_id","landing_order_id","landing_colony_id","planet_id","colony_id"})
            if(!after.contains(key) || !row.contains(key) || after.at(key)!=row.at(key)) same=false;
        if(!same || !before.contains("fleet_id") || before.at("fleet_id")!=o.fleet ||
           !before.contains("ship_id") || before.at("ship_id")!=o.ship) continue;
        if(found)return nullptr;
        found=&before;
    }
    return found;
}
inline const char* Army(Ptr b,Order& o,Json& edge,const Json& events) {
    edge["army_id"]=o.army;
    if (o.planet!=InvalidId) edge["planet_id"]=o.planet;
#ifdef M56_PRODUCTION
    if(o.action=="land"||o.action=="invade"){
        if(!o.groundLanding||!o.accepted||o.native==InvalidId)return "outcome_unknown";
        const auto observation=invasion::Observe(b,o.groundLanding);
        if(observation.empty()||observation.value("native_order_id",InvalidId)!=o.native||
           observation.value("colony_id",InvalidId)!=o.colony)return "outcome_unknown";
        edge.update(observation);
        edge["readback_confirmed"]=observation.value("landing_confirmed",false);
        if(observation.value("landing_confirmed",false))return "completed";
        if(observation.value("landing_terminal",false)){edge["reason"]=observation.at("ground_outcome");return "failed";}
        return observation.value("ground_outcome","")=="unverified"||observation.value("conflicting_combat",false)?
            "outcome_unknown":"executing";
    }
#endif
    if (o.combat!=InvalidId) edge["ground_combat_id"]=o.combat;
    if (GroundLoss(b,o)) {
        edge["loss_confirmed"]=true;edge["reason"]="confirmed_army_loss";
        return "failed";
    }
    // Fleet events are drained once. Retain the exact order's arrival while
    // its army, ship or fleet references are temporarily being republished.
    if (o.action=="move") {
        edge["target_system_id"]=o.arg;
        edge["transport_order_id"]=o.move;
        for (const auto& e:events) {
            if (!e.contains("order_id") || e.at("order_id")!=o.move ||
                !e.contains("fleet_id") || e.at("fleet_id")!=o.fleet ||
                !e.contains("target_system_id") || e.at("target_system_id")!=o.arg ||
                (e.contains("country_id") && e.at("country_id")!=o.country)) continue;
            if (e.value("event","")=="fleet_move_interrupted") {
                edge["reason"]="transport_interrupted";
                edge["recovery_action"]="refresh_army_and_transport_before_new_route";
                edge["recovery_required"]=true;
                return "failed";
            }
            if (e.value("event","")=="fleet_arrived") o.accepted=true;
        }
        edge["fleet_arrival_seen"]=o.accepted;
    }
    const auto roster=armies::List(b,o.country,{{"army_id",o.army},{"limit",1}});
    if (!roster.value("readback_complete",false) || roster.at("armies").size()!=1) {
        edge["reason"]="army_roster_or_conversion_unreadable";
        return "outcome_unknown";
    }
    const auto& row=roster.at("armies").at(0);
    if (!row.value("location_readable",false) || row.at("owner_country_id")!=o.country ||
        row.at("army_id")!=o.army) return "outcome_unknown";
    if (row.at("state")=="transport") {
        Id fleet=row.at("fleet_id").get<Id>(),ship=row.at("ship_id").get<Id>();
        if (!armies::InTransport(b,o.country,o.army,fleet)) return "outcome_unknown";
        edge["ship_id"]=ship;edge["fleet_id"]=fleet;
        if (o.action=="embark" || o.action=="retreat") return "completed";
        const auto before=Transition(events,o,row);
        if (fleet!=o.fleet || ship!=o.ship) {
            edge["original_ship_id"]=o.ship;edge["original_fleet_id"]=o.fleet;
            edge["reason"]="transport_changed";
            if(fleet!=o.fleet) {
                o.rechecked_fleet=fleet;
                if(before) {
                    // The submitted order belongs to the old fleet. A
                    // different fleet's arrival can never satisfy it.
                    edge["recovery_action"]="refresh_reassigned_transport_and_current_orders";
                    edge["recovery_required"]=true;
                    return "failed";
                }
                return "outcome_unknown";
            }
            if(before) o.rechecked_ship=ship;
            if(o.rechecked_ship!=ship)return "outcome_unknown";
            edge["reconciliation_result"]="same_army_same_fleet_transport_republished";
        } else {o.rechecked_ship=InvalidId;}
        o.rechecked_fleet=InvalidId;
        if (o.action=="move") {
            auto actual=space::ReadFleet(b,o.country,fleet,ship);
            if (o.accepted && actual.readable && actual.owned && actual.controlled && actual.ship_id==ship &&
                actual.spatial_readable && !actual.in_ftl && actual.system_id==o.arg) return "completed";
            return actual.readable?"executing":"outcome_unknown";
        }
        if (o.in_combat) {edge["reason"]="attacker_returned_to_transport";return "failed";}
        if(before && o.accepted && o.native!=InvalidId && before->contains("landing_order_id") &&
           before->at("landing_order_id")==o.native && before->contains("landing_colony_id") &&
           before->at("landing_colony_id")==o.colony && !row.at("landing_order_id").is_null() &&
           row.at("landing_order_id")!=o.native && row.at("landing_colony_id")!=o.colony) {
            edge["reason"]="landing_redirected";edge["native_order_id"]=o.native;
            edge["recovery_required"]=true;edge["recovery_action"]="inspect_replacement_landing_order";
            return "failed";
        }
        if (row.at("landing_colony_id")==o.colony && !row.at("landing_order_id").is_null()) {
            auto ref=row.at("landing_order_id").get<Id>();
            if (o.native!=InvalidId && o.native!=ref) return "outcome_unknown";
            o.native=ref;edge["native_order_id"]=ref;o.accepted=true;
            return "accepted";
        }
        return "outcome_unknown";
    }
    if (o.action=="move" || o.action=="embark" || o.action=="retreat" ||
        row.at("planet_id")!=o.planet || row.at("colony_id")!=o.colony) return "outcome_unknown";
    edge["colony_id"]=o.colony;
    if (o.action=="land") return row.at("planet_owner_country_id")==o.country &&
        row.at("planet_controller_country_id")==o.country && row.at("state")=="ground"?"completed":"outcome_unknown";
    if (row.at("state")=="ground_combat" && row.at("combat_side")=="attacker") {
        const auto combat=row.at("ground_combat_id").get<Id>();
        if (o.in_combat && o.combat!=combat) return "outcome_unknown";
        edge["ground_combat_id"]=o.combat=combat;o.in_combat=true;return "executing";
    }
    const auto col=Resolve(b,sdk::db::CColony,sdk::rt::CColony_id,o.colony);
    if (row.at("state")=="ground" && col && Same(col+CColony::ground_combat,InvalidId) &&
        row.at("planet_controller_country_id")==o.country &&
        (row.at("occupied_by_us")==true || row.at("planet_owner_country_id")==o.country)) {
        edge["occupied_by_us"]=row.at("occupied_by_us");return "completed";
    }
    return "outcome_unknown";
}
inline const char* AttackResult(const Order& o,Json& edge,bool actual,bool ordersKnown,bool present,bool visible){
    edge["active_order_contact_observed"]=o.attack_contact_after_order;
    edge["engagement_observed"]=o.in_combat;
    // Merely observing a contact while the attack waited behind a
    // different order cannot satisfy this order.
    if(o.accepted&&o.attack_contact_after_order&&actual&&ordersKnown&&!present){
        edge["completion_basis"]="observed_exact_engagement_and_order_ended";
        edge["engagement_state"]="ended";
        edge["readback_confirmed"]=true;
        return "completed";
    }
    if(present){
        edge["engagement_state"]=visible?"approaching":"target_position_unavailable";
        return "executing";
    }
    if(ordersKnown&&o.accepted)edge["attack_native_ended"]=true;
    edge["reason"]=visible?"attack_order_ended_without_combat_readback":"target_no_longer_confirmed_in_current_view";
    return "outcome_unknown";
}
inline const char* ObserveHome(Ptr b,const Order& o,Json& edge,bool synchronous) {
    edge.update({{"action",o.action},{"country_id",o.country},{"fleet_id",o.fleet},{"template_id",o.model},
        {"starbase_id",o.arg},{"previous_home_starbase_id",fleet_composition::ref(o.priorHome)},
        {"manual_template_before",o.homeBefore.manual!=0},{"readback_confirmed",false}});
    // A later identical selection could have come from another command.
    // Only the synchronous comparison belongs to this operation.
    if(!synchronous||o.homeOrders.is_null()||o.model!=o.homeBefore.model||
       !home_base::Applied(b,o.country,o.fleet,o.arg,o.homeBefore)||
       home_base::Pending(b,o.country,o.fleet,o.model)!=o.homeOrders){
        edge["reason"]="home_base_same_frame_readback_unconfirmed";
        edge["home_starbase_id"]=nullptr;
        return "outcome_unknown";
    }
    edge.update({{"home_starbase_id",o.arg},{"home_station_ship_id",o.homeBefore.stationShip},
        {"manual_template",o.homeBefore.manual!=0},{"manual_template_unchanged",true},
        {"template_quantities_unchanged",true},{"queued_items_unchanged",true},
        {"desired_ship_count",o.homeOrders.at("desired")},{"paid_queue_count",o.homeOrders.at("paid").size()},
        {"completion_basis","same_template_home_starbase"},{"readback_confirmed",true},{"same_frame_readback",true}});
    return "completed";
}
inline const char* Navy(Ptr b,Order& o,Json& edge,const Json& events,bool synchronous=false) {
    if(o.action=="set_home_base")return ObserveHome(b,o,edge,synchronous);
    if(design_template::Action(o.action)){
        const auto& prior=o.templateBefore;
        edge.update({{"template_id",o.model},{"fleet_id",o.fleet},{"design_id",o.arg},{"template_stage_index",prior.stage},
            {"stage_index",prior.stage},{"amount",o.templateEdit.amount},{"reinforcements_queued",prior.queued},
            {"desired_before",prior.desired},{"template_size_before_raw",std::to_string(prior.size)}});
        if(prior.pending!=InvalidId)edge["template_upgrade_design_id_before"]=prior.pending;
        design_template::Quantity now;
        auto roster=Roster(b,o.country,o.fleet);
        std::vector<Id> pending;
        if(!roster||!design_template::Snapshot(b,o.country,o.fleet,o.arg,now,prior.stage,true)||
           !design_template::QueuedItems(b,now,pending))return "outcome_unknown";
        edge.update({{"desired_after",now.desired},{"template_size_after_raw",std::to_string(now.size)},
            {"queued_items_unchanged",pending==o.templatePending},
            {"manual_template",now.manual},{"installed_hulls_unchanged",*roster==o.ships}});
        if(now.pending!=InvalidId)edge["template_upgrade_design_id_after"]=now.pending;
        if(*roster!=o.ships||
           !design_template::Applied(prior,now,o.action=="template_add_one",o.templateEdit.amount))return "outcome_unknown";
#ifdef M56_PRODUCTION
        const auto current=TemplateWitness(b,o.country,o.fleet,now,*roster,pending);
        if(o.templateWitness.is_null()||current.is_null()||o.templateWitness.at("hulls")!=current.at("hulls"))return "outcome_unknown";
        edge["stages_and_upgrade_targets_unchanged"]=true;
        if(o.templateRemoval){
            if(!pending.empty()||!current.at("paid").empty()||!design_cancellation::After(
                b,o.country,o.fleet,o.model,*o.templateRemoval,synchronous,o.operation,edge))return "outcome_unknown";
            edge["paid_order_records_unchanged"]=false;
            edge["completion_basis"]="native_template_zero_row_and_exact_cancelled_queue_set";
            return "completed";
        }
        if(current!=o.templateWitness)return "outcome_unknown";
        edge["paid_order_records_unchanged"]=true;
#else
        (void)synchronous;
#endif
        if(pending!=o.templatePending)return "outcome_unknown";
        edge["completion_basis"]="native_template_quantity_size_and_unchanged_hulls";
        return "completed";
    }
    if (o.action=="merge" || o.action=="split_template" || o.action=="split_ship")return TrackRegroup(b,o,edge);
#ifdef M56_PRODUCTION
    if(o.action=="upgrade")edge.update(o.upgradePayment);
#endif
    if (o.action=="upgrade")edge.update({{"construction_queue_id",o.arg},{"native_order_id",o.native},
        {"all_upgrades_confirmed",false},{"physical_refit_confirmed",false}});
    auto f=Fleet(b,o.country,o.fleet);
    if(o.action=="follow_fleet"){
        const auto after=space::ReadFleet(b,o.country,o.fleet);
        edge.update({{"native_order_id",o.native},{"target_fleet_id",o.arg},{"attack_when_in_range",false}});
        if(o.native==InvalidId||!fleet_attack::Existing(after))return "outcome_unknown";
        for(const auto& entry:after.orders)if(entry.id==o.native){
            if(!entry.follow||entry.target_fleet_id!=o.arg)return "outcome_unknown";
            edge.update({{"follow_order_installed",true},{"native_order_active",entry.active},{"readback_confirmed",true},
                {"completion_basis","non_attack_follow_order_installed"},{"arrival_observed",nullptr}});
            return "completed";
        }
        // Missing later is never proof of acceptance. Avoid keeping the fleet
        // artificially locked when another order has already superseded it.
        edge["reason"]="follow_order_no_longer_observable";
        return "outcome_unknown";
    }
    if (o.action=="direct_attack") {
        edge["target_fleet_id"]=o.arg;
        edge["native_order_id"]=o.native;
        edge["order_acceptance_confirmed"]=o.accepted;
        edge["arrival_observed"]=o.attack_arrival_observed;
        edge["preexisting_target_contact"]=o.attack_preexisting_contact?Json(*o.attack_preexisting_contact):Json(nullptr);
        edge["engagement_observed"]=o.in_combat;
        edge["active_order_contact_observed"]=o.attack_contact_after_order;
        edge["other_combat_contacts_observed"]=o.attack_other_contacts_observed;
        edge["first_attack_attributed"]=o.attack_preexisting_contact==true?Json(false):Json(nullptr);
        if(o.attack_preexisting_contact==true)edge["first_attack_scope"]="target_already_engaged_before_order";
        edge["battle_won"]=nullptr;
#ifdef M56_PRODUCTION
        // A pair may form and finish between two samples, including loss of
        // the source. Only an original-order native event survives this gap.
        const auto proof=fleet_attack::Describe(o.battle,b,o.country,o.fleet,o.arg,o.native,edge);
        if(proof!=fleet_attack::Proof::Unavailable){
            o.in_combat=o.attack_contact_after_order=o.attack_arrival_observed=true;
            if(edge.value("other_combat_contacts_observed",false))o.attack_other_contacts_observed=true;
            edge.update({{"engagement_observed",true},{"active_order_contact_observed",true},{"arrival_observed",true}});
            if(proof==fleet_attack::Proof::Outcome){
                edge.update({{"engagement_state","native_pair_result"},{"readback_confirmed",true},
                    {"completion_basis","exact_active_attack_and_native_pair_result"}});
                return "completed";
            }
        }
#endif
        if(!f){
            edge["reason"]="source_fleet_no_longer_confirmed_in_current_view";
            return "outcome_unknown";
        }
        const auto source=space::ReadFleet(b,o.country,o.fleet);
        const auto ordersKnown=source.orders_readable&&source.orders.size()==source.order_count;
        const auto found=std::ranges::find_if(source.orders,[&](const auto& row){
            return row.id==o.native&&row.attack&&row.target_fleet_id==o.arg;
        });
        const auto present=ordersKnown&&found!=source.orders.end();
        if(present&&!o.accepted){
            o.accepted=true;
#ifdef M56_PRODUCTION
            BindAttack(b,o,edge);
#endif
        }
        const auto position=space::ReadFleetPosition(b,f);
        edge["system_id"]=position.readable&&position.system_id!=InvalidId?Json(position.system_id):Json(nullptr);
        edge["in_ftl"]=position.readable?Json(position.in_ftl):Json(nullptr);
        edge["native_order_active"]=ordersKnown?Json(present&&found->active):Json(nullptr);
        edge["native_order_present"]=ordersKnown?Json(present):Json(nullptr);
        edge["order_acceptance_confirmed"]=o.accepted;
        const auto contacts=fleet_contact::Sensors(b,o.country,o.arg);
        const auto visible=contacts&&contacts->contains(o.arg);
        edge["target_visible"]=contacts?Json(visible):Json(nullptr);
        if(visible){
            const auto target=Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,o.arg);
            const auto destination=space::ReadFleetPosition(b,target);
            if(destination.readable&&destination.system_id!=InvalidId){
                edge["target_system_id"]=destination.system_id;
                if(present&&found->active&&position.readable&&!position.in_ftl&&!destination.in_ftl&&
                   position.system_id==destination.system_id)o.attack_arrival_observed=true;
            }
        }
        auto actual=fleet_contact::Local(b,o.country,o.fleet);
        if(actual&&std::ranges::any_of(*actual,[&](Id contact){return contact!=o.arg;}))
            o.attack_other_contacts_observed=true;
        edge["arrival_observed"]=o.attack_arrival_observed;
        edge["other_combat_contacts_observed"]=o.attack_other_contacts_observed;
        if (o.accepted && actual && actual->contains(o.arg)) {
            o.in_combat=true;
            if(present&&found->active)o.attack_contact_after_order=true;
            edge["engagement_observed"]=true;
            edge["active_order_contact_observed"]=o.attack_contact_after_order;
            edge["engagement_state"]="in_combat";
            return "executing";
        }
        return AttackResult(o,edge,bool(actual),ordersKnown,present,visible);
    }
#ifdef M56_PRODUCTION
    if(!f&&o.action=="reinforce"&&o.supply.batch)
        return design_delivery::Readback(b,*o.supply.batch,edge,o.ships);
#endif
    if (!f) return "outcome_unknown";
    if (o.action=="stance") {
        edge["stance"]=o.arg;
        return Same(f+CFleet::fleet_stance,o.arg)?"completed":"outcome_unknown";
    }
    if (o.action=="retreat") {
        const auto combat=military::InCombat(f);
        if (!combat) return "outcome_unknown";
        if (*combat) return "executing";
        const auto state=military::ReadAbsence(f);
        if (o.in_combat && state && state->scheduled() && state->type==0) {
            edge.update({{"return_date_hours",state->hours},{"return_date",state->date()},
                {"mia_type",state->type},{"missing_in_action",true},{"retreated",true},
                {"completion_basis","combat_to_emergency_ftl_mia_with_return_schedule"},
                {"return_confirmed",false}});
            return "completed";
        }
        edge["reason"]="emergency_ftl_schedule_unconfirmed";
        return "outcome_unknown";
    }
    if (o.action=="reinforce") {
#ifdef M56_PRODUCTION
        const char* status=nullptr;
        if(!o.supply.batch&&!o.supply.localOperation.empty()){
            if(!o.supply.newRows||o.supply.newRows->empty()){
                edge.update({{"reason",o.supply.newRows?"no_new_paid_queue_items":"original_reinforcement_queue_delta_unverified"},
                    {"template_id",o.model},{"delivery_confirmed",false}});
                if(o.supply.newRows)edge["reinforcement_observation_ended"]=true;
                return "outcome_unknown";
            }
        }
        if(o.supply.batch){
            status=design_delivery::Readback(b,*o.supply.batch,edge,o.ships);
            if(std::string_view(status)=="completed"||std::string_view(status)=="failed"||
               edge.value("reinforcement_cancellation_observed",false))return status;
            // A fleet-level comparison cannot repair a known per-item
            // contradiction (wrong stage, unknown retarget or two hulls).
            if(std::ranges::any_of(o.supply.batch->items,[](const auto& item){
                return item->claimedHull.load()!=InvalidId||item->cancelled.load()||item->ambiguous.load();
            }))return status;
        }
#endif
        for (const auto& e:events) if (e.at("event")=="fleet_reinforced" &&
            e.at("fleet_id")==o.fleet && e.at("template_id")==o.model && e.at("country_id")==o.country) {
#ifdef M56_PRODUCTION
            if(o.supply.batch){
                const auto& items=o.supply.batch->items;
                if(!e.contains("queue_item_ids")||e.at("queue_item_ids").size()!=items.size()||
                    !std::ranges::all_of(items,[&](const auto& item){
                        return std::count(e.at("queue_item_ids").begin(),e.at("queue_item_ids").end(),Json(item->item))==1;
                    }))continue;
            }else if(!o.supply.localOperation.empty()){
                const auto& rows=*o.supply.newRows;
                if(!e.contains("queue_item_ids")||e.at("queue_item_ids").size()!=rows.size()||
                   !std::ranges::all_of(rows,[&](Id item){
                       return std::count(e.at("queue_item_ids").begin(),e.at("queue_item_ids").end(),Json(item))==1;
                   }))continue;
            }
#endif
            edge["completion_basis"]="template_queue_drained_new_hulls_at_target";
            edge["template_id"]=o.model;edge["ship_ids"]=e.at("ship_ids");
            edge["individual_order_attribution"]=false;return "completed";
        }
#ifdef M56_PRODUCTION
        if(status)return status;
#endif
        return Same(f+CFleet::fleet_template,o.model)?"executing":"outcome_unknown";
    }
    auto fleet=space::ReadFleet(b,o.country,o.fleet);
    if (!fleet.readable || !fleet.controlled || !fleet.orders_readable || fleet.fleet!=f) return "outcome_unknown";
    const auto active=Pointer(f+0x2C8);
    const Id token=o.action=="upgrade"?0x3A9C:o.action=="repair"?0x3052:0x32C9;
    const Ptr table=b+(o.action=="upgrade"?0x25C7198:o.action=="repair"?0x25C6520:0x25C1C00);
    const bool service=o.action=="repair"||o.action=="return_to_base";
    edge["native_order_id"]=o.native;
    for (const auto& q:fleet.orders) if (q.id==o.native) {
        // The native service wrapper can leave the verified clone in
        // the queue until the game promotes it to the active slot.
        if(service&&!q.active&&o.accepted&&q.token==token){
            edge.update({{"order_acceptance_confirmed",true},{"native_order_present",true},{"native_order_active",false}});
            return "accepted";
        }
        if(o.action=="upgrade"){
            bool running{};
            const auto native=UpgradeOrder(b,fleet,o,running);
            if(!native)return "outcome_unknown";
            edge.update({{"upgrade_order_observed",true},{"native_order_active",running},
                         {"order_acceptance_confirmed",true},{"native_order_present",true}});
            o.accepted=true;
            if(!running)return "accepted";
            if(active!=native)return "outcome_unknown";
            o.upgradeActive=true;
        }
        if (q.token!=token || !q.active || !active || Pointer(active)!=table ||
            !Same(active+CFleetOrder::order_id,o.native)) return "outcome_unknown";
        if (o.action=="upgrade") {
            if (!Same(active+CUpgradeDesignAtOrbitableFleetOrder::queue,o.arg)) return "outcome_unknown";
            std::uint8_t cancelled{};
            if (!Read(active+CUpgradeDesignAtOrbitableFleetOrder::cancelled,cancelled)) return "outcome_unknown";
            if (cancelled==1) {edge["reason"]="native_upgrade_cancelled";return "failed";}
            if(cancelled)return "outcome_unknown";
            // An active upgrade can be en route before its target rows are
            // populated. The native order is then accepted, never complete.
            edge["upgrade_order_observed"]=true;
            const bool ready=UpgradePlan(b,active,o);
            o.accepted=true;
            edge["upgrade_targets_readable"]=ready;
            if(ready){
                const auto now=Roster(b,o.country,o.fleet);
                if(now)UpgradeEffect(b,o,*now,false,edge);
            }else if(!o.upgrades.empty())return "outcome_unknown";
        }
        if (o.action=="return_to_base") {
            // E3B8EF..F5 installs a typed orbit child (DFA6E0) at +8.
            const auto child=Pointer(active+8);
            Id target{};std::uint8_t kind{};
            if (child && Pointer(child)==b+0x25C4420 && Same(child+0x18,0x2d0e) &&
                Read(child+0x28,target) && target!=InvalidId && Read(child+0x2c,kind)) o.base={{target,kind}};
        }
        o.accepted=true;
        if(service)edge.update({{"order_acceptance_confirmed",true},{"native_order_present",true},{"native_order_active",true}});
        return "accepted";
    }
    if(service&&fleet.order_count==fleet.orders.size())
        edge.update({{"order_acceptance_confirmed",o.accepted},{"native_order_present",false},{"native_order_active",false}});
    if (!o.accepted || !fleet.spatial_readable||fleet.order_count!=fleet.orders.size()||
        ((!fleet.idle||fleet.in_ftl)&&!(o.action=="upgrade"&&o.upgradeActive&&o.native_upgrade_rows)))return "outcome_unknown";
    auto roster=Roster(b,o.country,o.fleet);
    if (!roster) return "outcome_unknown";
    // A paid reinforcement may join while the fleet is travelling. Verify
    // every original hull and design, allowing additions only for service.
    if(service&&!std::ranges::all_of(o.ships,[&](const auto& original){
        const auto current=roster->find(original.first);
        return current!=roster->end()&&current->second==original.second;
    }))return "outcome_unknown";
    if(!service&&roster->size()!=o.ships.size())return "outcome_unknown";
    if (o.action=="repair" && Healthy(b,*roster)){
        edge.update({{"readback_confirmed",true},{"verified_ship_count",roster->size()},
            {"completion_basis",roster->size()==o.ships.size()?"repair_order_closed_same_roster_hull_and_armor_restored":
                "repair_order_closed_original_hulls_retained_all_current_hull_and_armor_restored"}});
        return "completed";
    }
    if (o.action=="upgrade") {
        edge["native_order_present"]=false;
        if(!o.native_upgrade_rows&&o.proposed_upgrades.size()==o.ships.size()&&
           (o.upgradeActive||(o.upgradeTransition&&(o.precedingOrders.empty()||o.upgradeMode==military::UpgradeMode::Replace)))){
            // A target prediction alone proves nothing. This branch also
            // requires the exact native order seen above (including ID zero),
            // disappearance, idle fleet and every original hull's final state.
            o.upgrades=o.proposed_upgrades;
            o.untargeted.clear();
            for(auto [id,target]:o.upgrades)if(target.first==o.ships.at(id)&&target.second==o.original_stages.at(id))
                o.untargeted.insert(id);
        }
        if (UpgradeEffect(b,o,*roster,true,edge)){
            edge["readback_confirmed"]=true;
            return "completed";
        }
        if(!edge.contains("reason"))edge["reason"]="upgrade_roster_design_or_stage_unconfirmed";
        return "outcome_unknown";
    }
    if (o.action=="return_to_base" && o.base && Same(f+0x678,o.base->first) &&
        Same(f+0x690,2u)) {
        std::uint8_t kind{};
        if (Read(f+0x67c,kind) && kind==o.base->second) {
            edge.update({{"orbit_target_id",o.base->first},{"orbit_target_kind",kind},{"readback_confirmed",true},
                {"completion_basis","return_order_resolved_to_current_orbit"},{"verified_ship_count",roster->size()}});
            return "completed";
        }
    }
    return "outcome_unknown";
}

class Watch {
    std::map<std::string,Order> active_;
public:
    bool UnboundReinforcement(Ptr b,Id c,Id fleet) const {
        for(const auto& [_,o]:active_){
            if(o.country!=c||o.fleet!=fleet||o.action!="reinforce")continue;
#ifdef M56_PRODUCTION
            // A bound batch is identified by the full paid queue item IDs.
            // Begin()/Bind() subtract those existing rows from a new order.
            if(o.supply.batch)continue;
            if(o.supply.newRows){
                const auto current=design_delivery::Queue(b,c,fleet,o.model);
                if(current&&std::ranges::all_of(*o.supply.newRows,[&](Id item){
                    if(!current->contains(item))
                        return design_delivery::ReferenceRetired(b,sdk::db::CConstructionQueueItem,8,item);
                    const auto row=Resolve(b,sdk::db::CConstructionQueueItem,8,item);
                    return row&&Same(row+CConstructionQueueItem::paying_country,c);
                }))continue;
            }
#endif
            const auto current=Fleet(b,c,fleet);
            Id model{};
            if(current&&Read(current+CFleet::fleet_template,model)&&model!=InvalidId&&model!=o.model&&
                Resolve(b,sdk::db::CFleetTemplate,sdk::rt::CFleetTemplate_id,model))continue;
            return true;
        }
        return false;
    }
    // The watch owns receipts. Only a conflicting execution owns the
    // fleet order queue. In particular, a yard delivery is not a move.
    bool Busy(Ptr b,Id c,Id fleet,Id army=InvalidId) const {
        for (const auto& [_,o]:active_) {
            if(o.country!=c)continue;
            if(army!=InvalidId&&army==o.army)return true;
            if(fleet==InvalidId||(fleet!=o.fleet&&fleet!=o.rechecked_fleet&&
                !(o.action=="merge"&&o.mergeSequences.contains(fleet))))continue;
            if(o.army!=InvalidId)return true;
            if(o.action=="reinforce"||o.action=="stance"||o.action=="set_home_base"||design_template::Action(o.action))continue;
            // Only the secondary fleets receive native merge orders.
            if(o.action=="merge"&&fleet==o.fleet&&o.regroupBound)continue;
            if(o.action=="repair"||o.action=="return_to_base"||o.action=="upgrade"||
               o.action=="direct_attack"||o.action=="follow_fleet"||o.action=="merge"){
                // Do not infer release from a failed read or a missing
                // receipt. An owned empty queue is independent evidence.
                const auto view=space::ReadFleet(b,c,fleet);
                if(view.readable&&view.owned&&view.controlled&&view.orders_readable&&
                   view.idle&&view.order_count==0&&view.orders.empty())continue;
            }
            return true;
        }
        return false;
    }
    void Add(Order o) { active_.emplace(o.operation,std::move(o)); }
    template<class Unlock>
    void Sample(Ptr b,Id country,const std::string& date,Json& events,Unlock unlock) {
        // Never retain a transient entity address in an order. Reopen the
        // complete references and ownership graph for each sample.
        for (auto it=active_.begin();it!=active_.end();) {
            auto& o=it->second;
            if (o.country!=country) {++it;continue;}
            Json edge={{"operation_id",o.operation},{"action",o.action},{"country_id",country},{"game_date",date}};
            if (o.fleet!=InvalidId) edge["fleet_id"]=o.fleet;
            std::string status=o.army==InvalidId?Navy(b,o,edge,events):Army(b,o,edge,events);
            if(o.action=="reinforce"&&status=="failed"&&edge.value("all_items_cancelled",false)&&
               edge.value("reinforcement_accounting_complete",false))status="cancelled";
            if(o.action=="reinforce"||design_template::Action(o.action))edge["readback_confirmed"]=status=="completed";
            const bool done=status=="completed",terminal=done||o.action=="set_home_base"||status=="failed"||status=="cancelled"||edge.value("attack_native_ended",false)||
                edge.value("regroup_observation_ended",false)||edge.value("reinforcement_observation_ended",false)||
                (o.action=="follow_fleet"&&edge.value("reason","")=="follow_order_no_longer_observable");
            std::string recovery;
            if(o.army!=InvalidId && status=="outcome_unknown") {
                edge["recovery_required"]=true;
                edge["recovery_action"]="requery_same_army_transport_and_order_without_resubmit";
                recovery=edge.value("reason","reference_unavailable")+std::to_string(o.rechecked_fleet);
            } else if(o.army!=InvalidId && o.previous=="outcome_unknown") {
                if(!edge.contains("recovery_required"))edge["recovery_required"]=false;
                if(!edge.contains("reconciliation_result"))edge["reconciliation_result"]="army_references_reopened";
            }
            if(o.action=="land"||o.action=="invade")
                for(const auto key:{"ground_outcome","system_id","in_ftl","order_present","active","landed_count",
                    "attacking_count","defending_count","ground_loss_count","ground_combat_id","ground_result_confirmed"})
                    if(edge.contains(key))recovery+="/"+edge.at(key).dump();
            if(o.action=="merge"&&edge.contains("original_ships_at_primary"))
                recovery+="/"+edge.at("original_ships_at_primary").dump()+"/"+edge.at("original_ships_unlocated").dump();
            if(o.action=="reinforce"&&edge.contains("reinforcements_joined")){
                if(edge.contains("cancelled_queue_count"))recovery+="/cancelled/"+edge.at("cancelled_queue_count").dump();
                for(const auto key:{"reinforcements_joined","reinforcements_ever_joined","reinforcement_deliveries_witnessed",
                                    "queued_reinforcements_remaining","template_target_assignments","native_equivalent_rebindings",
                                    "reinforcement_target_state","reinforcement_observation_ended","template_overwrite_count",
                                    "currently_verified_ship_count",
                                    "reinforcement_common_fleet_id","reinforcement_common_original_hulls",
                                    "reinforcements_with_original_hulls","reinforcements_in_other_fleets",
                                    "reinforcement_unwitnessed_retired_items","reinforcement_deliveries","reason"})
                    if(edge.contains(key))recovery+="/"+edge.at(key).dump();
                if(edge.contains("template_model_writes"))recovery+="/"+std::to_string(edge.at("template_model_writes").get<Id>());
            }
            if (o.action=="upgrade" && edge.contains("matched_upgrade_hulls")) {
                for (const auto key:{"matched_upgrade_hulls","verified_refit_count","witnessed_upgrade_queue_items",
                                     "changed_design_count","changed_stage_count","unchanged_skipped_hulls"})
                    recovery+="/"+std::to_string(edge.at(key).get<Id>());
            }
            if(o.action=="direct_attack")for(auto key:{"system_id","target_system_id","in_ftl","target_visible","engagement_state",
                "native_order_active","arrival_observed","active_order_contact_observed","other_combat_contacts_observed",
                "battle_contact","battle_result","first_attack_attributed"})
                if(edge.contains(key))recovery+="/"+edge.at(key).dump();
            if(o.action=="return_to_base"||o.action=="repair")
                for(auto key:{"order_acceptance_confirmed","native_order_present","native_order_active"})
                    if(edge.contains(key))recovery+="/"+edge.at(key).dump();
            if (o.previous!=status || o.recovery!=recovery) {
                edge.update({{"event",std::string(o.army==InvalidId?"military_action_":"army_action_")+status},
                    {"urgent",terminal || status=="outcome_unknown"},{"status",status},
                    {"completion_confirmed",done},{"do_not_retry",!terminal||status=="outcome_unknown"}});
                events.push_back(std::move(edge));
                o.previous=status;
                o.recovery=std::move(recovery);
            }
            if (terminal) {
                if (o.army!=InvalidId) unlock(o);
                it=active_.erase(it);
            } else ++it;
        }
    }
};
}
