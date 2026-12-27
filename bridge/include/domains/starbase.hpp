#pragma once
#include "domains/design_pair.hpp"
#include "domains/charge_readback.hpp"
#include "domains/starbase_platform.hpp"
#include "domains/starbase_queues.hpp"
#include "domains/design_reason.hpp"
#include "domains/extra_fleet.hpp"
#include "sdk/semantics.hpp"

namespace ai_player::starbase {
using namespace design_pair;
using engine::DefinitionKey;
using engine::Localize;
struct Site {
    Id id{},system{},position{},queue{},yard{};
    Ptr object{},owner{};
    bool carrierQueue{};
};
namespace installation {
struct Entry;
using Ticket=std::shared_ptr<Entry>;
void Install(Ptr image) noexcept;
void Disable() noexcept;
Ticket Arm(Id country,const J& args,const J& receipt) noexcept;
bool Installed(const Ticket& ticket) noexcept;
bool Confirm(Ptr image,Id country,const J& args,const J& receipt,const Ticket& ticket,J& result);
}
inline std::vector<Site> Owned(Ptr b,Id country,Id selected,bool& complete,Id selectedSystem=InvalidId){
    std::vector<Site> sites;
    complete=false;
    const auto actor=Resolve(b,db::CCountry,rt::CCountry_id,country);
    const auto systems=engine::OpenReferenceTable(b,db::CGalacticObject);
    if(!authority::Actor(b,country,actor)||!systems.slots||systems.capacity>65536)return sites;
    complete=true;
    for(Id i=0;i<systems.capacity;++i){
        const auto system=systems.At(i);
        Id sid{},owner{};
        if(!system||!Read(system+rt::CGalacticObject_owner,owner)||owner!=country||
            !Read(system+rt::CGalacticObject_id,sid)||(sid&rt::TPdxRef_index_mask)!=i||
            (selectedSystem!=InvalidId&&selectedSystem!=sid))continue;
        const auto at=system+ent::CGalacticObject::starbases+rt::CPdxArray_data;
        Span list;
        if(!list.open(at,4096)){complete=false;continue;}
        for(Id j=0;j<list.size;++j){
            Site s;
            if(!Read(list.data+j*4,s.id)||s.id==InvalidId||(selected!=InvalidId&&selected!=s.id))continue;
            s.object=Resolve(b,db::CStarbase,rt::CStarbase_id,s.id);
            Queues queues;
            if(!EffectiveQueues(b,s.object,queues)){
                complete=false;continue;
            }
            s.queue=queues.construction;s.yard=queues.ships;s.carrierQueue=queues.shipBased;
            s.owner=actor;s.system=sid;s.position=j;
            sites.push_back(s);
        }
        if(!list.stable(at)){complete=false;return {};}
    }
    if(!authority::Actor(b,country,actor)){complete=false;return {};}
    return sites;
}
inline bool Payload(Ptr b,Ptr item,J& out){
    if(platform::Payload(b,item,out))return true;
    auto table=Pointer(item);
    const auto kind=table==b+0x2532e38?"building":table==b+0x2532ee8?"module":table==b+0x2532f98?"upgrade":nullptr;
    if(!kind)return false;
    Id id{},slot{};
    auto key=DefinitionKey(Pointer(item+8));
    if(key.empty()||!Read(item+0x10,id))return false;
    out.update({{"category",kind},{"starbase_id",id},{"construction_key",key}});
    if(table!=b+0x2532f98){
        if(!Read(item+0x14,slot)||slot>=512)return false;
        out["slot_index"]=slot;
    }
    return true;
}
inline J Reserved(Ptr b,Ptr item){
    if(!item)return nullptr;
    const auto table=Pointer(item+0x38);
    const auto data=Pointer(table);
    const auto catalog=Pointer(b+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto defs=Pointer(catalog+rt::TGameDatabase_items);
    Id n{},count{};
    if(!table||!data||!defs||!Read(table+12,n)||!n||n>65536||
       !Read(catalog+rt::TGameDatabase_count,count)||n!=count)return nullptr;
    J paid=J::object();
    for(Id i=0;i<n;++i){
        std::int64_t value{};
        if(!Read(data+8*i,value)||value<0)return nullptr;
        if(!value)continue;
        auto def=Pointer(defs+8*i);
        Id index{};
        auto name=DefinitionKey(def);
        if(name.empty()||paid.contains(name)||!Read(def+8,index)||i!=index)return nullptr;
        paid[name]=std::to_string(value);
    }
    return Pointer(item+0x38)==table&&Pointer(table)==data&&Pointer(catalog+rt::TGameDatabase_items)==defs?paid:J(nullptr);
}
inline J Queue(Ptr b,Id country,Id queue){
    if(queue==InvalidId)return nullptr;
    auto q=Resolve(b,db::CConstructionQueue,rt::CConstructionQueue_id,queue);
    const auto at=q+ent::CConstructionQueue::items+rt::CPdxArray_data;
    Id owner{},slots{};

    std::uint8_t off{};
    Span orders;
    if(!q||!Read(q+ent::CConstructionQueue::owner,owner)||owner!=country||
       !Read(q+ent::CConstructionQueue::simultaneous,slots)||!Read(q+ent::CConstructionQueue::disabled,off)||
       !orders.open(at,4096))return nullptr;
    J items=J::array();
    std::set<Id> unique;
    for(Id i=0;i<orders.size;++i){
        Id item{},parent{},payer{};
        if(!Read(orders.data+4*i,item)||item==InvalidId||!unique.insert(item).second)return nullptr;
        const auto obj=Resolve(b,db::CConstructionQueueItem,8,item);
        std::int64_t progress{},needed{};
        if(!obj||!Read(obj+ent::CConstructionQueueItem::queue,parent)||parent!=queue||
           !Read(obj+ent::CConstructionQueueItem::paying_country,payer)||payer!=country||
           !Read(obj+ent::CConstructionQueueItem::progress,progress)||!Read(obj+ent::CConstructionQueueItem::progress_needed,needed))
           return nullptr;
        J row={{"queue_id",queue},{"queue_item_id",item},{"position",i},{"progress_raw",std::to_string(progress)},
               {"progress_needed_raw",std::to_string(needed)}};
        const auto payload=Pointer(obj+ent::CConstructionQueueItem::back);
        Link link{item,queue,InvalidId,InvalidId,0};
        row["reserved_resources_raw"]=Reserved(b,obj);
        J detail=J::object();
        if(Payload(b,payload,detail))row.update(detail);
        else if(yardPayload(b,country,payload,link)){
            row.update({{"starbase_id",link.extra},{"design_id",link.which},{"stage_index",link.stage},
                {"category",link.refitShip!=InvalidId?"refit":link.reinforcement!=InvalidId?"reinforcement":"ship"}});
            if(link.refitShip!=InvalidId)row["ship_id"]=link.refitShip;
            if(link.reinforcement!=InvalidId)row["template_id"]=link.reinforcement;
            if(link.upgrade!=InvalidId)row["upgrade_design_id"]=link.upgrade;
            if(link.refitShip==InvalidId){
                std::uint8_t cls{};
                if(Read(payload+8+rt::CShipDesignImplementation_ship_class,cls)){
                    row["ship_class"]=cls;
                    if(colonizer_build::StandardHull(cls))row["ship_role"]=colonizer_build::OrdinaryRole(cls);
                    if(cls==2&&Pointer(payload)==b+sdk::vt::CBuildableColonyShip){
                        Id species{};
                        row["ship_role"]="colonizer";
                        if(Read(payload+0x560+ent::SColonizationData::species,species)&&species!=InvalidId)
                            row["species_id"]=species;
                    }
                }
            }
        }else row["category"]="unprofiled";
        row["management_actions"]=J::array({"cancel_queue"});
        if(i)row["management_actions"].push_back("raise_queue");
        if(i+1<orders.size)row["management_actions"].push_back("lower_queue");
        row["management_method"]="set_domain_control";
        items.push_back(std::move(row));
    }
    if(!orders.stable(at)||Resolve(b,db::CConstructionQueue,rt::CConstructionQueue_id,queue)!=q||
       !Read(q+ent::CConstructionQueue::owner,owner)||owner!=country)return nullptr;
    return {{"queue_id",queue},{"queue_length",orders.size},{"parallel_slots",slots},{"disabled",bool(off)},{"orders",std::move(items)}};
}
#include "starbase_refits.inc"
inline std::string Label(Ptr b,const std::string& key,bool level=false){
    if(key.empty())return {};
    auto text=Localize(b,key);
    if(!text.empty())return text;
    if(level)return key.starts_with("starbase_level_")?Localize(b,"starbase_"+key.substr(15)):std::string{};
    return Localize(b,"sm_"+key);
}
// 9DAFD1..9DAFF8 reads the actual module array, 8B9930..8B9979
// grows the building array. Both can be shorter than the available slots.
inline J Slots(Ptr b,const Site& s,bool modules){
    const auto at=s.object+(modules?0x5e0:0x5f8);
    Ptr empty{};
    if(!Read(b+(modules?0x3359000:0x3359008),empty))return nullptr;
    Span slots;
    Id capacity{};
    // 8CB427 / 8CB957 compare the requested position with the live
    // effective module/building count including country modifiers.
    if(!slots.open(at,512)||!Read(s.object+(modules?0x14e8:0x14ec),capacity)||capacity>512)return nullptr;
    J rows=J::array();
    for(Id i=0;i<std::max(slots.size,capacity);++i){
        Ptr definition{};
        if(i<slots.size&&!Read(slots.data+i*8,definition))return nullptr;
        bool occupied=definition&&definition!=empty;
        auto key=occupied?DefinitionKey(definition):std::string{};
        auto text=Label(b,key);
        J row={{"starbase_id",s.id},{"category",modules?"module":"building"},{"slot_index",i},{"occupied",occupied},{"slot_enabled",i<capacity},
            {"construction_key",key.empty()?J(nullptr):J(key)},{"localized_name",text.empty()?J(nullptr):J(text)}};
        if(occupied&&!key.empty())row["dismantle_arguments"]={{"action","starbase_dismantle"},{"starbase_id",s.id},
            {"category",modules?"module":"building"},{"slot_index",i},{"construction_key",key},{"commit",true},{"confirm",true}};
        rows.push_back(std::move(row));
    }
    return slots.stable(at)?rows:J(nullptr);
}
inline Ptr NextLevel(const Site& s){
    // Station upgrade UI 1355444..1355467 passes the current level's
    // successor directly into CAddBuildableToQueueCommand.
    const auto level=Pointer(s.object+ent::CStarbase::level);
    return level?Pointer(level+0x138):0;
}
inline void QueuedSlots(J& slots,const J& queue,std::string_view category){
    if(!slots.is_array())return;
    bool verified=queue.is_object();
    if(verified)for(const auto& line:queue.at("orders"))
        if(line.value("category","")=="unprofiled"){verified=false;break;}
    for(auto& slot:slots){
        if(!verified){slot["queue_item_ids"]=nullptr;continue;}
        J items=J::array();
        for(const auto& order:queue.at("orders"))if(order.value("category","")==category&&order.contains("slot_index")&&
            order.value("starbase_id",InvalidId)==slot.at("starbase_id")&&
            order.at("slot_index")==slot.at("slot_index"))items.push_back(order.at("queue_item_id"));
        slot["queue_item_ids"]=std::move(items);
    }
}
inline void SummarizeSlots(J& station,const J& slots,const std::string& category){
    Id occupied{},enabled{},claimed{},first=InvalidId;
    bool queueKnown=slots.is_array();
    if(slots.is_array())for(const auto& slot:slots){
        const bool on=slot.value("slot_enabled",false),used=slot.value("occupied",false);
        occupied+=used;enabled+=on;
        if(!slot.contains("queue_item_ids")||!slot.at("queue_item_ids").is_array()){queueKnown=false;continue;}
        if(!slot.at("queue_item_ids").empty())++claimed;
        else if(on&&!used&&first==InvalidId)first=slot.at("slot_index").get<Id>();
    }
    station[category+"_capacity"]=slots.is_array()?J(enabled):J(nullptr);
    station[category+"_occupied"]=slots.is_array()?J(occupied):J(nullptr);
    station[category+"_queued_slots"]=queueKnown?J(claimed):J(nullptr);
    station["next_"+category+"_slot"]=queueKnown&&first!=InvalidId?J(first):J(nullptr);
}
inline void SummarizeQueue(J& queue,Id station,const char* cat){
    if(!queue.is_object())return;
    auto& orders=queue.at("orders");
    const bool more=orders.size()>16;
    if(more){
        orders.erase(orders.begin()+16,orders.end());
        queue["next_query"]={{"starbase_management",true},{"starbase_id",station},{"category",cat},{"offset",16},{"limit",16}};
    }
    queue["orders_truncated"]=more;
}
inline J Describe(Ptr b,Id c,const Site& s){
    auto level=DefinitionKey(Pointer(s.object+ent::CStarbase::level));
    auto type=DefinitionKey(Pointer(s.object+ent::CStarbase::type));
    Id ship{};
    if(!Read(s.object+ent::CStarbase::station,ship))return nullptr;
    auto localized=Label(b,level,true),next=DefinitionKey(NextLevel(s)),kind=Localize(b,type);
    auto defenses=platform::Roster(b,c,s.object);
    J refits={{"currently_available",false},{"reason",defenses.is_null()?"platform_roster_unknown":"no_attached_platforms"}};
    if(defenses.is_array()&&!defenses.empty()){
        refits=J::object();
        platform::Upgrade(b,c,s,refits);
    }
    auto queue=Queue(b,c,s.queue);
    auto modules=Slots(b,s,true),buildings=Slots(b,s,false);
    QueuedSlots(modules,queue,"module");
    QueuedSlots(buildings,queue,"building");
    J upgrade=queue.is_object()?J::array():J(nullptr);
    if(queue.is_object())for(const auto& order:queue.at("orders"))
        if(order.value("category","")=="upgrade"&&order.value("starbase_id",InvalidId)==s.id)upgrade.push_back(order);
    auto yard=s.yard==s.queue?queue:Queue(b,c,s.yard);
    SummarizeQueue(queue,s.id,"build_queue");SummarizeQueue(yard,s.id,"shipyard_queue");
    J station={{"starbase_id",s.id},{"system_id",s.system},{"system_station_index",s.position},{"station_ship_id",ship},
        {"build_queue_id",s.queue==InvalidId?J(nullptr):J(s.queue)},{"shipyard_queue_id",s.yard==InvalidId?J(nullptr):J(s.yard)},
        {"queue_source",s.carrierQueue?"station_ship":"starbase"},{"shared_build_and_ship_queue",s.queue!=InvalidId&&s.queue==s.yard},
        {"level",level},{"localized_level",localized.empty()?J(nullptr):J(localized)},{"next_level_key",next.empty()?J(nullptr):J(next)},
        {"type_key",type},{"localized_type",kind.empty()?J(nullptr):J(kind)},{"modules",std::move(modules)},
        {"buildings",std::move(buildings)},{"platforms",std::move(defenses)},{"platform_upgrade",std::move(refits)},
        {"upgrade_orders",std::move(upgrade)},{"build_queue",std::move(queue)},{"shipyard_build_queue",std::move(yard)}};
    SummarizeSlots(station,station.at("modules"),"module");
    const auto vessel=engine::Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,ship);
    Id stationFleet{};
    if(vessel&&engine::Read(vessel+ent::CShip::fleet,stationFleet)&&authority::OwnFleet(b,c,stationFleet))
        station["station_fleet_id"]=stationFleet;
    extra_fleet::StationOptions(b,c,s.id,station);
    SummarizeSlots(station,station.at("buildings"),"building");
    for(const auto& category:{std::string("module"),std::string("building")}){
        const auto& available=station.at("next_"+category+"_slot");
        if(!available.is_null())station["next_"+category+"_query"]={{"starbase_management",true},{"starbase_id",s.id},
            {"category",category},{"slot_index",available}};
    }
    if(!next.empty())station["upgrade_query"]={{"starbase_management",true},{"starbase_id",s.id},
        {"category","upgrade"},{"construction_key",next}};
    station["next_slot_scope"]="enabled_unoccupied_no_queue_claim_requires_native_quote";
    return station;
}
inline std::optional<bool> Check(Ptr b,Ptr station,Ptr definition,Id slot,bool module,void* reason)noexcept{
    const auto code=b+(module?0x8c73c0:0x8c7910);
    if(!station||!definition||Pointer(code)!=0x74894808245c8948ULL)return {};
    __try{return reinterpret_cast<bool(*)(Ptr,Ptr,Id,void*)>(code)(station,definition,slot,reason);}
    __except(EXCEPTION_EXECUTE_HANDLER){return {};}
}
inline bool Handles(const J& p){
    auto a=p.value("action","");
    return a=="starbase_construction"||a=="starbase_dismantle"||a=="starbase_upgrade_platforms";
}
using Alive=std::function<bool()>;
bool Native(Ptr b,Id c,const Site& s,Ptr def,const J& args,J& out,const Alive& live,Ptr* paired);
inline bool Category(std::string_view cat){return cat=="module"||cat=="building"||cat=="upgrade"||cat=="platform";}
inline bool Definitions(Ptr b,const Site& s,const std::string& cat,const std::string& key,const auto& each){
    if(cat=="platform")return platform::Designs(b,s.owner,key,each);
    if(cat=="upgrade"){
        const auto next=NextLevel(s);
        auto k=DefinitionKey(next);
        if(next&&!k.empty()&&(key.empty()||k==key))each(next,k);
        return true;
    }
    auto catalog=Pointer(b+(cat=="module"?sdk::glob::TGameDatabase_CStarbaseModuleDatabase_pInstance:
        sdk::glob::TGameDatabase_CStarbaseBuildingDatabase_pInstance));
    auto data=Pointer(catalog+rt::TGameDatabase_items);
    Id count{};
    if(!catalog||!data||!Read(catalog+rt::TGameDatabase_count,count)||!count||count>32768)return false;
    for(Id i=0;i<count;++i){
        const auto def=Pointer(data+i*8);
        auto k=DefinitionKey(def);
        if(!k.empty()&&(key.empty()||key==k))each(def,k);
    }
    return data==Pointer(catalog+rt::TGameDatabase_items);
}
inline J Options(Ptr b,Id c,const J& p){
    auto id=p.value("starbase_id",InvalidId),system=p.value("system_id",InvalidId),slot=p.value("slot_index",InvalidId);
    auto cat=p.value("category",""),key=p.value("construction_key","");
    const bool slotted=cat=="module"||cat=="building";
    const bool queuePage=cat=="build_queue"||cat=="shipyard_queue";
    auto offset=p.value("offset",0u),limit=p.value("limit",16u);
    if(!limit||limit>32||p.contains("ship_role")||p.contains("design_id")||
        (p.contains("system_id")&&system==InvalidId)||(p.contains("starbase_id")&&id==InvalidId)||
        (!cat.empty()&&((!Category(cat)&&!queuePage)||(id==InvalidId&&system==InvalidId)))||
        (queuePage&&p.contains("construction_key"))||(!slotted&&p.contains("slot_index"))||
        (cat.empty()&&(!key.empty()||p.contains("slot_index"))))return nullptr;
    bool complete{};
    auto sites=Owned(b,c,id,complete,system);
    J rows=J::array(),out={{"starbase_management",true},{"submission_supported",true},{"country_id",c},{"offset",offset}};
    if(system!=InvalidId)out["system_id"]=system;
    if(!cat.empty()&&sites.size()!=1){
        out.update({{"complete",complete},{"rows",std::move(rows)},{"total_count",0},{"next_offset",nullptr},
            {"reason",sites.empty()?"authorized_starbase_not_found":"choose_starbase_id_in_system"}});
        return out;
    }
    Id total{};
    auto show=[&]{return total++>=offset&&rows.size()<limit;};
    for(const auto& s:sites){
        if(cat.empty()){
            if(show())rows.push_back(Describe(b,c,s));
            continue;
        }
        if(queuePage){
            const auto qid=cat=="build_queue"?s.queue:s.yard;
            const auto queue=Queue(b,c,qid);
            out.update({{"category",cat},{"starbase_id",s.id},{"system_id",s.system},{"queue_id",qid==InvalidId?J(nullptr):J(qid)},
                {"queue_source",s.carrierQueue?"station_ship":"starbase"},{"submission_supported",false}});
            if(!queue.is_object()){
                complete=complete&&qid==InvalidId;
                out["reason"]=qid==InvalidId?"queue_not_present":"queue_unverified";
            }else{
                for(auto k:{"parallel_slots","disabled","queue_length"})out[k]=queue.at(k);
                for(const auto& order:queue.at("orders"))if(show())rows.push_back(order);
            }
            continue;
        }
        auto station=Describe(b,c,s);
        if(!station.is_object())return nullptr;
        out["station"]=station;
        if(slotted&&!station.at(cat+"s").is_array()){
            complete=false;out["reason"]="station_slots_unreadable";continue;
        }
        if(slotted&&slot==InvalidId&&key.empty()){
            for(const auto& row:station.at(cat+"s"))if(show())rows.push_back(row);
            continue;
        }
        const bool byDefinition=slotted&&slot==InvalidId;
        if(slotted&&!byDefinition&&slot>=512)return nullptr;
        // Keep slot-compatible definitions first without quoting every
        // unavailable item in a large mod catalogue. Gray items remain pageable.
        struct Candidate{Ptr definition;std::string key;Id index;bool fit;};
        std::vector<Candidate> candidates;
        complete&=Definitions(b,s,cat,key,[&](Ptr def,const std::string& k){
            auto append=[&](Id position){
                candidates.push_back({def,k,position,!slotted||Check(b,s.object,def,position,cat=="module",nullptr).value_or(false)});
            };
            if(byDefinition)for(const auto& target:station.at(cat+"s"))append(target.at("slot_index").get<Id>());
            else append(slot);
        });
        auto partition=std::stable_partition(candidates.begin(),candidates.end(),[](const auto& item){return item.fit;});
        if(slotted)out["slot_compatible_count"]=std::distance(candidates.begin(),partition);
        for(const auto& [def,k,position,fit]:candidates){
            if(!show())continue;
            J args={{"action","starbase_construction"},{"category",cat},{"construction_key",k},{"starbase_id",s.id},{"commit",true},{"confirm",true}};
            if(slotted)args["slot_index"]=position;
            J row=args;row.erase("commit");row.erase("confirm");
            const auto label=cat=="platform"?engine::PersistentName(b,def+ent::CShipDesign::name):Label(b,k,cat=="upgrade");
            if(cat=="platform"){
                Id design{};
                if(Read(def+rt::CShipDesign_id,design))row["design_id"]=design;
                row["hull_key"]=DefinitionKey(platform::Hull(def));
            }
            row["localized_name"]=label.empty()?J(nullptr):J(label);
            const auto description=Localize(b,(cat=="upgrade"?k:"sm_"+k)+"_desc");
            if(!description.empty())row["localized_description"]=description;
            if(slotted){
                const auto& slots=station.at(cat+"s");
                if(position<slots.size()){
                    row["existing_key"]=slots[position].at("construction_key");
                    row["replacement"]=slots[position].at("occupied");
                    row["slot_enabled"]=slots[position].at("slot_enabled");
                    row["queued_item_ids"]=slots[position].at("queue_item_ids");
                }
            }
            if(slotted&&!fit){
                design_reason::NativeText text(b);
                auto valid=Check(b,s.object,def,position,cat=="module",text.output());
                row["native_slot_valid"]=valid?J(*valid):J(nullptr);
                if(!valid.value_or(false))text.report(row);
            }
            if(slotted&&fit)row["native_slot_valid"]=true;
            if(Native(b,c,s,def,args,row,{},nullptr))row["arguments"]=args;
            rows.push_back(std::move(row));
        }
    }
    if(!queuePage)for(auto& row:rows)if(row.is_object())row["submission_supported"]=true;
    out["rows"]=std::move(rows);out["total_count"]=total;out["complete"]=complete;
    out["next_offset"]=offset<total&&total-offset>limit?J(offset+limit):J(nullptr);
    return out;
}
inline J Submit(Ptr b,Id c,const J& p,const Alive& live,Ptr* paired=nullptr){
    J result={{"status","invalid_request"},{"submitted",false}};
    auto cat=p.value("category",""),key=p.value("construction_key","");
    auto id=p.value("starbase_id",InvalidId),slot=p.value("slot_index",InvalidId);
    if(p.at("action")=="starbase_upgrade_platforms"){
        Site s;
        if(!live||!live()||!p.contains("commit")||p.at("commit")!=true||p.size()!=(paired?3:4)||
           (!paired&&(!p.contains("confirm")||p.at("confirm")!=true))||!p.contains("starbase_id")||p.at("starbase_id")!=id||
           !platform::UniqueSite(b,c,id,s))return result;
        result["status"]="unavailable_action";
        platform::Upgrade(b,c,s,result,live,paired);
        return result;
    }
    const bool upgrade=cat=="upgrade"||cat=="platform";
    if(!p.contains("commit")||p.at("commit")!=true||(!paired&&(!p.contains("confirm")||p.at("confirm")!=true))||
       p.size()!=5u+unsigned(!upgrade)+unsigned(!paired)||!p.contains("starbase_id")||p.at("starbase_id")!=id||
       (!upgrade&&(!p.contains("slot_index")||p.at("slot_index")!=slot)))return result;
    if(!live||!live()||!Handles(p)||!Category(cat)||key.empty()||id==InvalidId||
       (upgrade?(p.contains("slot_index")||p.at("action")=="starbase_dismantle"):slot>=512))return result;
    bool complete{};
    auto sites=Owned(b,c,id,complete);
    result["status"]="invalid_target";
    if(sites.size()!=1||!complete)return result;
    const auto& s=sites.front();
    Ptr def{};
    Id count{};
    if(!Definitions(b,s,cat,key,[&](Ptr d,const std::string&){def=d;++count;})||count!=1)return result;
    result.update(p);result["country_id"]=c;result["status"]="unavailable_action";
    Native(b,c,s,def,p,result,live,paired);
    return result;
}
inline J Current(Ptr b,const Site& s,const J& args){
    auto cat=args.value("category","");
    if(cat=="platform")return nullptr;
    if(cat=="upgrade")return DefinitionKey(Pointer(s.object+ent::CStarbase::level));
    auto slots=Slots(b,s,cat=="module");
    auto slot=args.value("slot_index",InvalidId);
    return slot<slots.size()?slots.at(slot).at("construction_key"):J(nullptr);
}
inline bool Matches(const J& order,const J& args){
    for(auto k:{"starbase_id","category","construction_key","slot_index"})
        if(args.contains(k)&&(!order.contains(k)||order.at(k)!=args.at(k)))return false;
    return true;
}
class Watch {
    struct Pending{
        Id country;std::uint64_t scope;std::string op;J receipt;std::string date;J cancellation;
        platform::Ticket platformLaunch;J platformInstalled;installation::Ticket stationInstall;
    };
    std::vector<Pending> list;
public:
    void Add(Id c,std::uint64_t scope,const std::string& op,J& data){
        if(!scope)return;
        list.push_back({c,scope,op,data,{}});
        if(data.value("category","")=="platform")list.back().platformLaunch=platform::Arm(c,data,false);
        else if(data.contains("queue_item_id"))list.back().stationInstall=installation::Arm(c,data,data);
        if(data.contains("queue_item_id"))
            data["delivery_observer"]=bool(list.back().stationInstall||list.back().platformLaunch);
    }
    // Only a native cancellation whose before/after queue identity and item
    // membership match this exact construction can close the earlier order.
    void Cancel(Id c,std::uint64_t scope,Id item,const std::string& operation,J& result){
        if(!scope||item==InvalidId||operation.empty())return;
        if(!result.contains("effect")||!result.value("execution_verified",false)||
           !result.value("cancellation_confirmed",false)||!result.value("full_queue_transition_verified",false))return;
        auto& effect=result.at("effect");
        if(!effect.value("completed",false)||!effect.contains("before")||!effect.contains("after"))return;
        const auto& from=effect.at("before");
        const auto& to=effect.at("after");
        if(from.value("queue_id",InvalidId)==InvalidId||from.value("queue_id",InvalidId)!=to.value("queue_id",InvalidId)||
           from.value("queue_item_id",InvalidId)!=item||to.value("queue_item_id",InvalidId)!=item||!from.value("item_exists",false)||
           to.value("item_exists",true))return;
        for(auto& pending:list){
            const auto& r=pending.receipt;
            if(pending.country!=c||pending.scope!=scope||!r.contains("queue_item_id")||r.at("queue_item_id")!=item||
               r.at("queue_id")!=from.at("queue_id")||pending.cancellation.is_object()||pending.op.empty()||pending.op==operation||
               installation::Installed(pending.stationInstall)||colonizer_build::Launched(pending.platformLaunch))continue;
            auto& edge=pending.cancellation;
            edge={{"event","starbase_construction_cancelled"},{"cancel_operation_id",operation},
                  {"country_id",c},{"operation_id",pending.op},{"completion_confirmed",false},
                  {"cancellation_confirmed",true},{"readback_confirmed",false},{"refund_confirmed",nullptr},{"refund_raw",nullptr}};
            for(auto key:{"starbase_id","queue_item_id","queue_id","slot_index","construction_key","category"})
                if(r.contains(key))edge[key]=r.at(key);
            for(auto key:{"refund_confirmed","refund_matches_reserved","refund_raw","refund_step"})
                if(result.contains(key))edge[key]=result.at(key);
            result["original_operation_id"]=pending.op;
            return;
        }
    }
    void Sample(Ptr b,Id c,std::uint64_t scope,const std::string& date,J& events){
        std::erase_if(list,[&](Pending& order){
            if(!scope||order.country!=c||order.scope!=scope)return false;
            if(order.cancellation.is_object()){
                order.cancellation.update({{"urgent",true},{"game_date",date},{"status","cancelled"}});
                events.push_back(std::move(order.cancellation));
                return true;
            }
            if(order.date==date)return false;
            order.date=date;
            const auto& a=order.receipt;
            if(a.contains("platform_refits")){
                auto edge=platform::Follow(b,c,a,order.platformInstalled);
                if(!edge.is_object())return false;
                const bool active=edge.at("waiting_refit_count")!=0;
                if(active&&a.contains("verified_refit_count")&&a.at("verified_refit_count")==edge.at("verified_refit_count"))return false;
                order.receipt["verified_refit_count"]=edge.at("verified_refit_count");
                edge["country_id"]=c;edge["operation_id"]=order.op;
                if(a.contains("partial_execution"))edge["partial_execution"]=a.at("partial_execution");
                edge["game_date"]=date;edge["urgent"]=!active;
                edge["status"]=active?"executing":edge.at("completion_confirmed")==true?"completed":"outcome_unknown";
                edge["event"]=active?"starbase_platform_upgrade_executing":edge.at("completion_confirmed")==true?
                    "starbase_platform_upgrade_completed":"starbase_platform_upgrade_outcome_unknown";
                events.push_back(std::move(edge));
                return !active;
            }
            bool complete{};
            auto sites=Owned(b,c,a.value("starbase_id",InvalidId),complete);
            if(!complete)return false;
            J edge={{"country_id",c},{"operation_id",order.op},{"game_date",date},{"urgent",false}};
            for(auto k:{"starbase_id","queue_item_id","queue_id","slot_index","construction_key","category"})
                if(a.contains(k))edge[k]=a.at(k);
            bool done=false;
            if(sites.size()==1&&(installation::Confirm(b,c,a,a,order.stationInstall,edge)||
               (a.at("category")=="platform"&&platform::Confirm(b,c,sites.front().object,a,order.platformLaunch,edge)))){
                done=true;
            }else if(sites.size()==1&&sites.front().queue==a.value("queue_id",InvalidId)){
                auto queue=Queue(b,c,a.value("queue_id",InvalidId));
                if(!queue.is_object())return false;
                for(const auto& item:queue.at("orders")){
                    if(item.at("queue_item_id")!=a.at("queue_item_id"))continue;
                    if(!Matches(item,a))break;
                    if(item.at("progress_raw")!="0"&&!order.receipt.contains("observed_progress")){
                        order.receipt["observed_progress"]=true;
                        edge.update(item);edge["event"]="starbase_construction_executing";edge["status"]="executing";
                        events.push_back(std::move(edge));
                    }
                    return false;
                }
                if(a.at("category")!="platform"){
                    edge["installed_key"]=Current(b,sites.front(),a);
                    edge["native_installation_confirmed"]=nullptr;
                    edge["matching_key_observed"]=edge.at("installed_key")==a.at("construction_key");
                }
            }
            edge["completion_confirmed"]=done;edge["urgent"]=true;
            edge["readback_confirmed"]=done;
            edge["status"]=done?"completed":"outcome_unknown";
            edge["event"]=done?"starbase_construction_completed":"starbase_construction_outcome_unknown";
            if(!done)edge["reason"]="order_gone_without_matching_station_readback";
            events.push_back(std::move(edge));
            return true;
        });
    }
};
} // namespace ai_player::starbase
