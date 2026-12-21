#include "domains/template_retrofit.hpp"
#include "domains/design_pair.hpp"
#include "domains/design_target.hpp"
#include "domains/reform_limits.hpp"
#include "core/p0_effects.hpp"
#include <algorithm>
#include <cstddef>
#include <map>
#include <set>
#include <string_view>
#include <utility>
#include <vector>

// The fleet manager issues a single CRetrofitDesignInFleetTemplateCommand.
// 1EE3C4B repeats F40240 for the original design, across all growth stages.
// Changing a target does not pay for an upgrade or replace an installed hull.
namespace ai_player::template_retrofit {
using engine::InvalidId;
using engine::Read;
using engine::Resolve;
using engine::Pointer;
using design_pair::Span;
namespace ent=sdk::ent;
namespace rt=sdk::rt;
namespace db=sdk::db;
namespace cmd=sdk::cmd::retrofit_design_from_fleet_template;
constexpr Ptr Check=0x1ee3cc0,Run=0x1ee3bc0,Destroy=0xd38620;
static_assert(cmd::kSize==0xaa0&&cmd::fleet_template==0x20&&cmd::from_design==0x28&&
    cmd::to_design==0x560&&cmd::is_human_request==0xa98&&rt::CShipDesignImplementation_design==0x530);
static bool Calls(Ptr b,Ptr site,Ptr target) noexcept {
    std::int32_t relative{};std::uint8_t op{};
    return Read(b+site,op)&&op==0xe8&&Read(b+site+1,relative)&&b+site+5+relative==b+target;
}
bool Profile(Ptr b) noexcept {
    const auto table=b+cmd::kVtableRva;
    return b&&Pointer(table)==b+Destroy&&Pointer(table+0x40)==b+Check&&Pointer(table+0x48)==b+Run&&
        Pointer(b+Check)==0x8b4820ec83485740ULL&&m56::effects::entry(b,Run,0x6c894808245c8948ULL)&&
        Pointer(b+cmd::kFactoryRva)==0xa0b920ec83485340ULL&&Pointer(b+Destroy)==0x83485708245c8948ULL&&
        Pointer(b+0xdf1c90)==0x4154415756535540ULL&&Pointer(b+0xf40240)==0x4c894408245c8948ULL&&
        Pointer(b+0x7dfce0)==0x4e74d28528ec8348ULL&&Pointer(b+0xf40a60)==0x83485708245c8948ULL&&
        Calls(b,0x1603e11,0xf40a60)&&Calls(b,0x1603e1b,0x7dfce0)&&Calls(b,0x1720d88,0x1ee3ae0)&&
        Calls(b,0x1720d95,Check)&&Calls(b,0x1ee3d8b,0x8d6870)&&Calls(b,0x1ee3c4b,0xf40240)&&
        Calls(b,0xf40287,0xf417e0)&&Calls(b,0xf402f5,0xf3fea0)&&Calls(b,0xf4035c,0xf3fea0)&&
        design_delivery::TargetProfile(b)&&
        Calls(b,0x1ee41ea,0xdf4ce0)&&Calls(b,0x1ee41f7,0xdf4ce0);
}
static Id Number(const J& p,const char* key){
    const auto it=p.find(key);
    return it!=p.end()&&it->is_number_integer()&&*it>=0&&*it<InvalidId?it->get<Id>():InvalidId;
}
static J Arguments(Id model,Id source,Id target){
    return {{"action",Action},{"template_id",model},{"design_id",source},{"target_design_id",target},{"commit",true}};
}
static bool Selection(const J& p){
    const auto model=Number(p,"template_id"),source=Number(p,"design_id"),target=Number(p,"target_design_id");
    return model!=InvalidId&&source!=InvalidId&&target!=InvalidId&&source!=target&&p==Arguments(model,source,target);
}
bool ValidRead(const J& p){
    if(!p.is_object()||!p.contains("retrofit_options")||p.at("retrofit_options")!=true||
       (p.contains("template_id")&&p.contains("fleet_id"))||
       (p.contains("design_id")&&!p.contains("template_id")&&!p.contains("fleet_id"))||
       (p.contains("target_design_id")&&!p.contains("design_id")))return false;
    for(const auto& [k,v]:p.items()){
        if(k=="retrofit_options"||(k=="detail"&&v.is_boolean()))continue;
        if(k!="fleet_id"&&k!="template_id"&&k!="design_id"&&k!="target_design_id"&&k!="limit"&&k!="offset")return false;
        const auto n=Number(p,k.c_str());
        if(n==InvalidId||(k=="limit"&&(!n||n>100))||(k=="offset"&&n>0x100000))return false;
    }
    return true;
}
static bool Refs(Ptr at,std::vector<Id>& values){
    Span s;std::set<Id> distinct;
    if(!s.open(at))return false;
    values.clear();values.reserve(s.size);
    for(Id i=0;i<s.size;++i){
        Id id{};
        if(!Read(s.data+4*i,id)||id==InvalidId||!distinct.insert(id).second)return false;
        values.push_back(id);
    }
    return s.stable(at);
}
static Ptr Registry(Ptr b,Id country,std::vector<Id>& models){
    const auto actor=Resolve(b,db::CCountry,rt::CCountry_id,country);
    if(!authority::Actor(b,country,actor)||!Refs(actor+ent::CCountry::fleet_template_manager+0x10,models))return 0;
    return actor;
}
// The UI derives the current owner's design collection from the selected
// template (1603E11..1603E20), including shared fleets under actual control.
static Ptr Collection(Ptr b,Ptr actor,Ptr model,Id& owner) noexcept {
    __try{
        owner=reinterpret_cast<Id(*)(Ptr)>(b+0xf40a60)(model);
        if(owner>2)return 0;
        return reinterpret_cast<Ptr(*)(Ptr,Id)>(b+0x7dfce0)(actor,owner);
    }__except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
static Ptr Hull(Ptr b,Id design,Id stage){
    const auto d=Resolve(b,db::CShipDesign,rt::CShipDesign_id,design);
    Span stages;
    if(!d||!stages.open(d+rt::CShipDesign_stages,32)||stage>=stages.size)return 0;
    return Pointer(stages.data+stage*0x110+rt::CShipGrowthStage_ship_size);
}
using Key=std::pair<Id,Id>; // full design reference and stage
struct Line {
    Id desired{},pending=InvalidId;
    std::vector<Id> items;
    bool operator==(const Line&)const=default;
};
struct Ship {
    Id fleet{},design{},stage{},target{},effective{};
};
struct Payment {
    Id queue{},design{},stage{},pending{},target{};
    J yard;
    Id cachedUpgrade=InvalidId;
    bool operator==(const Payment&)const=default;
};
struct Evidence {
    Ptr actor{},model{},collection{};
    Id country=InvalidId,id=InvalidId,fleet=InvalidId,ownerType=InvalidId;
    std::int64_t capacity{};
    bool manual{};
    std::vector<Id> designs;
    std::map<Key,Line> rows;
    std::map<Id,Ship> ships;
    std::map<Id,Payment> paid;
    std::vector<Id> roster,inbound;
    std::set<Id> selected;
    design_delivery::TargetWatch targets;
};
static bool Model(Ptr b,Id country,Id id,Evidence& s){
    std::vector<Id> models;
    s.actor=Registry(b,country,models);
    if(!s.actor||std::find(models.begin(),models.end(),id)==models.end())return false;
    const auto model=Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,id);
    std::uint8_t manual{};
    if(!model||!Read(model+ent::CFleetTemplate::fleet,s.fleet)||
       !Read(model+ent::CFleetTemplate::is_edited_by_human,manual)||manual>1||
       !Read(model+ent::CFleetTemplate::fleet_size,s.capacity)||s.capacity<0)return false;
    if(s.fleet!=InvalidId){
        Id parent{};
        const auto fleet=Resolve(b,db::CFleet,rt::CFleet_id,s.fleet);
        if(!fleet||!authority::OwnFleet(b,country,s.fleet)||!Read(fleet+ent::CFleet::fleet_template,parent)||parent!=id)return false;
    }
    s.model=model;s.country=country;s.id=id;s.manual=manual!=0;
    s.collection=Collection(b,s.actor,model,s.ownerType);
    if(!s.collection||!Refs(s.collection+ent::CShipDesignCollection::ship_design+rt::CPdxArray_data,s.designs))return false;
    Span rows;
    const auto at=model+ent::CFleetTemplate::fleet_template_design;
    if(!rows.open(at,512))return false;
    for(Id i=0;i<rows.size;++i){
        const auto row=rows.data+0x560*i,impl=row+ent::CFleetTemplateDesign::ship_design_implementation;
        Id design{},stage{};
        Line line;
        if(Pointer(impl)!=b+sdk::vt::CShipDesignImplementation||!Read(impl+0x530,design)||
           !Read(impl+0x52c,stage)||!Hull(b,design,stage)||!Read(impl+0x534,line.pending)||
           !Read(row+ent::CFleetTemplateDesign::count,line.desired)||line.desired>65536||
           !Refs(row+0x10,line.items))return false;
        std::sort(line.items.begin(),line.items.end());
        if(!s.rows.emplace(Key{design,stage},std::move(line)).second)return false;
    }
    return rows.stable(at)&&Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,id)==model;
}

// Inspect only the fleets traversed by F402F5 and F4035C. The native
// lookup includes inbound reinforcement fleets, even while in transit.
static bool Hulls(Ptr b,Evidence& s,Id id){
    if(!authority::OwnFleet(b,s.country,id))return false;
    const auto fleet=Resolve(b,db::CFleet,rt::CFleet_id,id);
    std::vector<Id> ids;
    if(!fleet||!Refs(fleet+ent::CFleet::ships,ids)||s.ships.size()+ids.size()>65536)return false;
    for(const auto ship:ids){
        const auto object=Resolve(b,db::CShip,rt::CShip_id,ship);
        const auto impl=object+ent::CShip::ship_design_implementation;
        Ship member{};
        if(!object||!Read(object+ent::CShip::fleet,member.fleet)||member.fleet!=id||
            !Read(impl+0x530,member.design)||member.design==InvalidId||!Read(impl+0x52c,member.stage)||
            !Read(impl+0x534,member.target))return false;
        // F3FF75 first resolves the pending design. A stale reference
        // falls back to the installed design, just like the native getter.
        member.effective=member.target!=InvalidId&&Resolve(b,db::CShipDesign,rt::CShipDesign_id,member.target)?
            member.target:member.design;
        if(!s.ships.emplace(ship,member).second)return false;
        s.roster.push_back(ship);
    }
    return true;
}
static bool References(Ptr b,Evidence& s){
    if(s.fleet!=InvalidId){
        const auto f=Resolve(b,db::CFleet,rt::CFleet_id,s.fleet);
        if(!f||!Hulls(b,s,s.fleet)||!Refs(f+0x1248,s.inbound))return false;
        for(const auto other:s.inbound)if(other==s.fleet||!Hulls(b,s,other))return false;
    }
    // The paid payload and the template's cached delivery target are
    // independent. Match the three indexes by the full queue-item ID.
    std::vector<Id> ids;
    Span goals;
    if(!Refs(s.model+0x40,ids)||!goals.open(s.model+0x58)||goals.size!=ids.size())return false;
    std::map<Id,Key> members;
    for(const auto& [key,row]:s.rows)for(auto item:row.items)if(!members.emplace(item,key).second)return false;
    if(members.size()!=ids.size())return false;
    for(Id i=0;i<ids.size();++i){
        const auto id=ids[i];
        const auto found=members.find(id);
        if(found==members.end())return false;
        const auto impl=goals.data+0x538*i;
        const auto q=Resolve(b,db::CConstructionQueueItem,8,id);
        Id stage{},target{},pending{},payer{},parent{};
        design_pair::Link link{id,0,InvalidId,InvalidId,0};
        if(!q||!Read(q+ent::CConstructionQueueItem::paying_country,payer)||payer!=s.country||
           !Read(q+ent::CConstructionQueueItem::queue,parent)||parent==InvalidId||
           !design_pair::yardPayload(b,s.country,Pointer(q+ent::CConstructionQueueItem::back),link)||
           link.reinforcement!=s.id||Pointer(impl)!=b+sdk::vt::CShipDesignImplementation||
           !Read(impl+0x52c,stage)||!Read(impl+0x530,target)||!Read(impl+0x534,pending)||
           link.stage!=stage||found->second!=Key{target,stage})return false;
        auto yard=design_pair::yardState(b,s.country,id,parent,link.which);
        if(!yard.is_object()||Number(yard,"reinforcement_template_id")!=s.id||Number(yard,"stage_index")!=stage)return false;
        s.paid.emplace(id,Payment{parent,link.which,stage,link.upgrade,target,std::move(yard),pending});
    }
    return goals.stable(s.model+0x58);
}
static const char* Compatible(Ptr b,const Evidence& s,Id source,Id target,Id& first){
    first=InvalidId;
    if(source==target)return "source_and_target_must_differ";
    if(std::find(s.designs.begin(),s.designs.end(),target)==s.designs.end())return "target_not_in_fleet_design_collection";
    for(const auto& [key,row]:s.rows){
        if(key.first!=source)continue;
        const auto stage=key.second;
        const auto hull=Hull(b,source,stage);
        Id flags{};
        // 1603F5C compares ship size identity and the designable bit. The
        // executor keeps the old row's stage, even for a multistage design.
        if(!hull||Hull(b,target,stage)!=hull||!Read(hull+rt::CShipSize_flags,flags)||!(flags&2u))
            return "target_ship_size_or_growth_stage_mismatch";
        const auto dest=s.rows.find({target,stage});
        if(dest!=s.rows.end()){
            // F40567 takes the merge path and skips the queue transfer at
            // F4049F. A nonempty source then survives F406AD, so the native
            // all-rows loop can encounter that very same row again.
            if(!row.items.empty())return "paid_row_cannot_merge_without_queue_transfer";
            if(dest->second.desired>65536-row.desired)return "combined_template_count_out_of_range";
        }
        if(first==InvalidId)first=stage;
    }
    return first==InvalidId?"source_not_in_template":nullptr;
}
static bool Populate(Ptr b,Ptr impl,Id design,Id stage,Id pending) noexcept {
    __try{
        Id prior{};
        if(Pointer(impl)!=b+sdk::vt::CShipDesignImplementation||Pointer(impl+8)||
           !Read(impl+0x530,prior)||prior!=InvalidId||!Read(impl+0x534,prior)||prior!=InvalidId)return false;
        *reinterpret_cast<Id*>(impl+0x52c)=stage;
        *reinterpret_cast<Id*>(impl+0x530)=design;
        *reinterpret_cast<Id*>(impl+0x534)=pending;
        reinterpret_cast<void(*)(Ptr)>(b+0xdf1c90)(impl);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct Command {
    Ptr b{},object{};
    Command(const Command&)=delete;
    Command& operator=(const Command&)=delete;
    explicit Command(Ptr image):b(image){}
    ~Command() noexcept {
        if(!object||Pointer(object)!=b+cmd::kVtableRva)return;
        __try{reinterpret_cast<void(*)(Ptr,unsigned)>(b+Destroy)(object,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Build(Id model,Id source,Id target,Id stage,Id pending) noexcept {
        __try{
            object=reinterpret_cast<Ptr(*)()>(b+cmd::kFactoryRva)();
            Id value{};std::uint8_t edited{};
            if(!object||Pointer(object)!=b+cmd::kVtableRva||
               !Read(object+cmd::fleet_template,value)||value!=InvalidId||
               !Read(object+cmd::is_human_request,edited)||edited||
               !Populate(b,object+cmd::from_design,source,stage,pending)||
               !Populate(b,object+cmd::to_design,target,stage,InvalidId))return false;
            *reinterpret_cast<Id*>(object+cmd::fleet_template)=model;
            *reinterpret_cast<std::uint8_t*>(object+cmd::is_human_request)=1;
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Valid()const noexcept {
        __try{return object&&reinterpret_cast<bool(*)(Ptr,void*)>(b+Check)(object,nullptr);}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Submit()const noexcept {
        __try{reinterpret_cast<void(*)(Ptr)>(b+Run)(object);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
static bool Make(const Evidence& s,Id source,Id target,Id stage,Command& cmdObject){
    const auto it=s.rows.find({source,stage});
    return it!=s.rows.end()&&cmdObject.Build(s.id,source,target,stage,it->second.pending)&&cmdObject.Valid();
}
bool Decode(Ptr b,Ptr obj,Id country,J& args){
    if(!Profile(b)||!obj||Pointer(obj)!=b+cmd::kVtableRva)return false;
    const auto from=obj+cmd::from_design,to=obj+cmd::to_design;
    Id model{},source{},target{},stage{},second{},pending{},upgrade{},first{};
    std::uint8_t human{};
    if(Pointer(from)!=b+sdk::vt::CShipDesignImplementation||Pointer(to)!=b+sdk::vt::CShipDesignImplementation||
       !Read(obj+cmd::fleet_template,model)||!Read(obj+cmd::is_human_request,human)||human!=1||
       !Read(from+0x530,source)||!Read(to+0x530,target)||!Read(from+0x52c,stage)||
       !Read(to+0x52c,second)||stage!=second||!Read(from+0x534,pending)||!Read(to+0x534,upgrade)||upgrade!=InvalidId)return false;
    Evidence s;
    if(!Model(b,country,model,s)||Compatible(b,s,source,target,first)||first!=stage||
       s.rows.at({source,first}).pending!=pending)return false;
    args=Arguments(model,source,target);
    return true;
}
bool Capture(Ptr b,Id country,const J& args,Witness& before){
    before.reset();
    if(!Selection(args)||!Profile(b))return false;
    auto s=std::make_shared<Evidence>();Id stage{};
    if(!Model(b,country,Number(args,"template_id"),*s)||
       Compatible(b,*s,Number(args,"design_id"),Number(args,"target_design_id"),stage)||!References(b,*s))return false;
    // F402C5 uses the source row's desired count for this stage. The
    // original fleet consumes that count first. F40343 passes only the
    // remainder to the incoming fleets, in their native order.
    const auto source=Number(args,"design_id");
    std::map<Id,Id> taken;
    std::set<Key> zeroRows;
    std::vector<std::array<Id,5>> candidates;
    for(const auto ship:s->roster){
        const auto& old=s->ships.at(ship);
        const auto line=s->rows.find({source,old.stage});
        if(old.effective!=source||line==s->rows.end())continue;
        if(line->second.desired){
            if(taken[old.stage]>=line->second.desired)continue;
        }else if(!zeroRows.emplace(old.fleet,old.stage).second)continue; // F40010 compares after the first call
        ++taken[old.stage];
        s->selected.insert(ship);
        candidates.push_back({ship,old.fleet,old.design,old.stage,old.target});
    }
    if(!candidates.empty())s->targets.Start(b,country,candidates);
    before=std::move(s);
    return true;
}
static bool PrepareFrom(Ptr b,Id country,const J& args,const Evidence& s,Command& cmdObject){
    const auto source=Number(args,"design_id"),target=Number(args,"target_design_id");
    Id stage{};J decoded;
    return !Compatible(b,s,source,target,stage)&&Make(s,source,target,stage,cmdObject)&&
        Decode(b,cmdObject.object,country,decoded)&&decoded==args;
}
bool Prepare(Ptr b,Id country,const J& args,Ptr& command){
    Witness before;
    Command owned{b};
    if(command||!Capture(b,country,args,before)||!PrepareFrom(b,country,args,*before,owned))return false;
    command=std::exchange(owned.object,Ptr{});
    return true;
}

static J Ref(Id id){return id==InvalidId?J(nullptr):J(id);}
bool Result(Ptr b,Id country,const J& args,const Witness& before,J& data){
    if(!before||!Selection(args)||!Profile(b)||country!=before->country||Number(args,"template_id")!=before->id)return false;
    const auto source=Number(args,"design_id"),target=Number(args,"target_design_id");
    Evidence after;
    if(!Model(b,country,before->id,after)||after.model!=before->model||after.actor!=before->actor||
       after.fleet!=before->fleet||after.collection!=before->collection||after.designs!=before->designs||
       !after.manual||after.capacity!=before->capacity||!References(b,after)||after.ships.size()!=before->ships.size()||
       after.paid.size()!=before->paid.size()||after.roster!=before->roster||after.inbound!=before->inbound)return false;
    auto expected=before->rows;
    J stages=J::array(),ships=J::array(),paid=J::array();
    Id desired{},changed{},installed{},retargeted{},unchanged{};
    Id cleared{},retained{};
    design_pair::RefitGroups refits;
    for(const auto& [key,row]:before->rows){
        if(key.first!=source)continue;
        const auto stage=key.second;
        auto& dest=expected[{target,stage}];
        const auto prior=dest.desired;
        dest.desired+=row.desired;
        if(!row.items.empty()){
            if(!dest.items.empty())return false;
            dest.items=row.items;
        }
        desired+=row.desired;
        stages.push_back({{"stage_index",stage},{"source_desired",row.desired},{"target_desired_before",prior},
            {"target_desired_after",dest.desired},{"queued_count",row.items.size()}});
        expected.erase(key);
    }
    if(stages.empty()||expected!=after.rows)return false;
    for(const auto& [item,old]:before->paid){
        const auto it=after.paid.find(item);
        auto now=old;
        if(old.target==source){
            // F40606 through F40627 copy both references and the stage
            // from the destination row. The shipyard payload is unchanged.
            now.cachedUpgrade=expected.at({target,old.stage}).pending;
            now.target=target;++retargeted;
            paid.push_back(J::array({item,old.queue,old.design,old.stage,Ref(old.pending),old.target,target,
                old.yard.at("starbase_id"),old.yard.at("progress_raw"),old.yard.at("progress_needed_raw")}));
        }
        if(it==after.paid.end()||it->second!=now)return false;
    }
    for(const auto& [id,old]:before->ships){
        const auto it=after.ships.find(id);
        if(it==after.ships.end())return false;
        const auto& now=it->second;
        if(now.fleet!=old.fleet||now.stage!=old.stage)return false;
        const auto effective=old.effective;
        const bool selected=before->selected.contains(id);
        if(now.design!=old.design||now.target!=old.target){
            // DF1A50 can clear a pending target, point at a new design, or
            // rebind an equivalent implementation without a physical refit.
            if(!selected||effective!=source||!before->rows.contains({source,old.stage})||now.effective!=target)return false;
            if(now.design!=old.design){
                if(now.design!=target||now.target!=InvalidId||
                   !before->targets.Verified(id,old.fleet,old.stage,old.design,old.target,target,now.design,now.target))return false;
                ++installed;
            }else if(old.design==target){
                if(now.target!=InvalidId)return false;
                ++cleared;
            }else{
                if(now.target!=target)return false;
                refits.add(id,old.fleet,InvalidId,before->fleet);
            }
            ++changed;
        }else if(effective==source&&before->rows.contains({source,old.stage})){
            if(selected){
                if(old.target!=source||!before->targets.Verified(id,old.fleet,old.stage,old.design,old.target,
                   target,now.design,now.target))return false;
                ++retained;
            }
            ++unchanged;
        }
        if(effective==source&&before->rows.contains({source,old.stage}))
            ships.push_back(J::array({id,old.fleet,old.stage,old.design,Ref(old.target),now.design,Ref(now.target),selected}));
    }
    if(changed+retained!=before->selected.size())return false;
    refits.publish(target,data);
    J proof={{"stages",std::move(stages)},
        {"ship_columns",J::array({"ship_id","fleet_id","stage_index","installed_before","pending_before","installed_after","pending_after","selected"})},
        {"ships",std::move(ships)},{"paid_columns",J::array({"queue_item_id","queue_id","paid_design_id","stage_index",
         "paid_upgrade_id","delivery_target_before","delivery_target_after","starbase_id","progress_raw","progress_needed_raw"})},
        {"paid_rows",std::move(paid)},{"queue_reservations_preserved",true},{"construction_progress_preserved",true}};
    data.update({{"country_id",country},{"action",Action},{"template_id",after.id},{"fleet_id",Ref(after.fleet)},
        {"design_id",source},{"target_design_id",target},{"source_desired",desired},
        {"template_retrofit_confirmed",true},{"all_source_stages",true},{"template_capacity_preserved",true},
        {"paid_payloads_preserved",true},{"paid_targets_updated",retargeted},{"ship_targets_updated",changed},
        {"native_hull_selection_verified",true},{"template_target_assignments",changed},{"native_equivalent_rebindings",installed},
        {"pending_targets_cleared",cleared},{"equivalent_pending_targets_retained",retained},{"physical_hulls_preserved",true},
        {"source_ships_unchanged",unchanged},{"installed_design_ids_changed",installed},{"physical_refit_confirmed",false},{"separate_upgrade_order",true},
        {"retrofit",std::move(proof)},{"completed",true},{"completion_confirmed",true},{"readback_confirmed",true},
        {"completion_basis","native_fleet_template_retrofit"}});
    return true;
}
std::string Execute(Ptr b,Id country,const J& args,J& data,const std::function<bool()>& live){
    data={{"submitted",false},{"action",Action}};
    if(!Selection(args))return "invalid_request";
    Witness before;
    Command owned{b};
    if(!live()||!Capture(b,country,args,before)||!PrepareFrom(b,country,args,*before,owned)||!live()){
        data["reason"]="retrofit_template_or_design_changed";return "unavailable_action";
    }
    data.update({{"submitted",nullptr},{"do_not_retry",true},{"template_id",before->id},
        {"design_id",Number(args,"design_id")},{"target_design_id",Number(args,"target_design_id")}});
    if(!owned.Valid()||!live()){data["submitted"]=false;data.erase("do_not_retry");return "unavailable_action";}
    if(!owned.Submit())return "outcome_unknown";
    data["submitted"]=true;
    J observed=J::object();
    if(!live()||!Result(b,country,args,before,observed)||!live()){
        data["reason"]="retrofit_native_result_unverified";return "outcome_unknown";
    }
    data.update(observed);
    return "completed";
}

static void Name(Ptr b,Id design,J& row){
    const auto d=Resolve(b,db::CShipDesign,rt::CShipDesign_id,design);
    if(!d)return;
    const auto name=engine::PersistentName(b,d+ent::CShipDesign::name);
    if(!name.empty()&&name.size()<=512)row["design_name"]=name;
}
J Options(Ptr b,Id country,const J& p){
    J out={{"available",false},{"retrofit_options",true},{"rows",J::array()}};
    auto reject=[&](const char* why){
        out["reason"]=why;out["readback_complete"]=false;out["rows"]=J::array();return out;
    };
    if(!ValidRead(p)||!Profile(b))return reject("retrofit_command_unavailable");
    std::vector<Id> models;
    const auto actor=Registry(b,country,models);
    if(!actor)return reject("fleet_templates_unavailable");
    const auto fleet=Number(p,"fleet_id"),source=Number(p,"design_id"),target=Number(p,"target_design_id");
    Id id=Number(p,"template_id");
    if(fleet!=InvalidId){
        const auto f=Resolve(b,db::CFleet,rt::CFleet_id,fleet);
        if(!f||!authority::OwnFleet(b,country,fleet)||!Read(f+ent::CFleet::fleet_template,id)||id==InvalidId)
            return reject("owned_fleet_template_required");
    }
    const auto offset=p.value("offset",0u),limit=(std::min)(p.value("limit",12u),16u);
    auto& rows=out["rows"];
    Id total{};
    const auto show=[&](){return total++>=offset&&rows.size()<limit;};
    if(id==InvalidId){
        out["retrofit_view"]="templates";
        for(const auto model:models){
            if(!show())continue;
            const auto obj=Resolve(b,db::CFleetTemplate,rt::CFleetTemplate_id,model);
            Id attached{},count{};
            J row={{"template_id",model}};
            if(obj&&Read(obj+ent::CFleetTemplate::fleet,attached)&&Read(obj+ent::CFleetTemplate::fleet_template_design+12,count)){
                row["design_rows"]=count;
                if(attached!=InvalidId&&authority::OwnFleet(b,country,attached))row["fleet_id"]=attached;
            }else row["readable"]=false;
            rows.push_back(std::move(row));
        }
    }else{
        Evidence s;
        if(!Model(b,country,id,s)||(fleet!=InvalidId&&fleet!=s.fleet))return reject("template_context_unavailable");
        out.update({{"template_id",id},{"fleet_id",Ref(s.fleet)},{"ship_owner_type",s.ownerType},
            {"all_source_stages",true},{"separate_upgrade_order",true},{"is_edited_by_human",s.manual}});
        if(source==InvalidId){
            out["retrofit_view"]="sources";
            std::map<Id,J> grouped;
            for(const auto& [key,line]:s.rows){
                auto& row=grouped[key.first];
                if(row.is_null())row={{"design_id",key.first},{"template_id",id},{"stage_count",0u},{"desired",0u},{"queued_count",0u}};
                row["stage_count"]=row.at("stage_count").get<Id>()+1;
                row["desired"]=row.at("desired").get<Id>()+line.desired;
                row["queued_count"]=row.at("queued_count").get<Id>()+line.items.size();
            }
            for(auto& [design,row]:grouped)if(show()){
                Name(b,design,row);rows.push_back(std::move(row));
            }
        }else{
            const auto first=s.rows.lower_bound({source,0});
            if(first==s.rows.end()||first->first.first!=source)return reject("source_not_in_template");
            const bool references=References(b,s);
            out.update({{"retrofit_view","targets"},{"design_id",source},{"references_complete",references}});
            if(references){
                out["observed_ship_count"]=s.ships.size();
                out["paid_queue_count"]=s.paid.size();
            }
            for(const auto design:s.designs){
                if(target!=InvalidId&&design!=target)continue;
                Id stage{};
                const auto reason=Compatible(b,s,source,design,stage);
                if(target==InvalidId&&reason&&(design==source||stage==InvalidId&&
                   std::string_view(reason)=="target_ship_size_or_growth_stage_mismatch"))continue;
                if(!show())continue;
                J row={{"template_id",id},{"design_id",source},{"target_design_id",design},
                    {"native_valid",nullptr},{"selectable",false}};
                Name(b,design,row);
                if(reason){
                    row["reason"]=reason;
                    if(std::string_view(reason)=="paid_row_cannot_merge_without_queue_transfer"){
                        Id blocked{};
                        auto& examples=row["affected_items"]=J::array();
                        for(const auto& [key,line]:s.rows)if(key.first==source&&s.rows.contains({design,key.second})){
                            for(auto item:line.items){
                                if(++blocked<=8)examples.push_back({{"queue_item_id",item},{"stage_index",key.second}});
                            }
                        }
                        row["affected_item_count"]=blocked;
                        if(s.fleet!=InvalidId)row["queued_items_query"]={{"fleet_id",s.fleet},{"composition",true},{"queued_items",true}};
                    }
                }else if(!references)row["reason"]="template_references_unavailable";
                else{
                    Command check{b};
                    const bool valid=Make(s,source,design,stage,check);
                    row["native_valid"]=valid;row["selectable"]=valid;
                    if(valid)row["arguments"]=Arguments(id,source,design);
                    else row["reason"]="native_retrofit_validation_failed";
                }
                rows.push_back(std::move(row));
            }
            if(target!=InvalidId&&!total)return reject("target_not_in_fleet_design_collection");
        }
        Evidence check;
        if(!Model(b,country,id,check)||s.rows!=check.rows||s.fleet!=check.fleet||s.model!=check.model||
           s.collection!=check.collection||s.designs!=check.designs)return reject("template_changed_during_read");
    }
    std::vector<Id> current;
    if(Registry(b,country,current)!=actor||current!=models)return reject("fleet_template_registry_changed");
    const auto next=offset+rows.size();
    out.update({{"available",true},{"readback_complete",true},{"total_count",total},{"offset",offset},
        {"returned_count",rows.size()},{"has_more",next<total},{"next_offset",next<total?J(next):J(nullptr)}});
    return out;
}
} // namespace ai_player::template_retrofit
