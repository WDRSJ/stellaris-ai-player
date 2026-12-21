#pragma once
#include "core/authority.hpp"
#include "domains/military.hpp"
#include <algorithm>

// UI template edits affect the desired count. They never construct or refit
// ships. Reopen the manager, backlink and complete design ID on every read.
namespace ai_player::design_template {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using engine::Read;
using engine::Pointer;
using engine::Resolve;
using engine::InvalidId;
namespace ent=sdk::ent;
namespace rt=sdk::rt;
namespace db=sdk::db;

inline bool Action(std::string_view s) noexcept {
    return s=="template_add_one"||s=="template_remove_one";
}
inline constexpr Id MaxCount=65536;
inline std::optional<military::TemplateEdit> ParseEdit(const nlohmann::json& args) {
    military::TemplateEdit edit;
    if(!args.is_object()||!args.contains("action")||!args.at("action").is_string())return {};
    if(args.at("action")=="upgrade"){
        for(auto key:{"replace_current","append_queue"})
            if(args.contains(key)&&!args.at(key).is_boolean())return {};
        const bool replace=args.value("replace_current",false),append=args.value("append_queue",false);
        if(replace&&append)return {};
        if(replace)edit.upgrade=military::UpgradeMode::Replace;
        else if(append)edit.upgrade=military::UpgradeMode::Append;
        return edit;
    }
    if(!Action(args.at("action").get_ref<const std::string&>()))return edit;
    if(args.size()!=3u+args.contains("amount")+args.contains("expected_desired")+args.contains("stage_index")+args.contains("expected_template_id")||
       !args.contains("fleet_id")||!args.contains("design_id"))return {};
    auto field=[&](const char* name,Id min,Id max,Id& out){
        const auto it=args.find(name);
        if(it==args.end())return true;
        if(!it->is_number_integer()||*it<min||*it>max)return false;
        out=it->get<Id>();
        return true;
    };
    if(!field("amount",1,MaxCount,edit.amount)||!field("expected_desired",0,MaxCount,edit.expected)||
       !field("stage_index",0,31,edit.stage)||!field("expected_template_id",0,InvalidId-1,edit.model))return {};
    return edit;
}
struct Quantity {
    Id model=InvalidId,design=InvalidId,stage{},desired{},rows{},queued{};
    std::int64_t size{},unit{};
    bool manual{};
    Id pending=InvalidId;
    bool operator==(const Quantity&) const = default;
};
inline bool Includes(Ptr field,Id id) noexcept {
    auto items=Pointer(field);
    Id n{},count{},value{};
    if(!items||id==InvalidId||!Read(field+12,n)||!n||n>65536)return false;
    for(Id i=0;i<n;++i){
        if(!Read(items+4*i,value))return false;
        count+=value==id;
    }
    return count==1&&Pointer(field)==items&&Read(field+12,value)&&value==n;
}
// F3F5F6 and F3FE25 account for the hull at this stage using the size
// definition's +6A8. An absent design can be added at its first stage.
inline bool Snapshot(Ptr base,Id actor,Id fleet,Id design,Quantity& out,Id absentStage=0,
                     bool exactStage=false) noexcept {
    if(!authority::OwnFleet(base,actor,fleet))return false;
    const auto empire=Resolve(base,db::CCountry,rt::CCountry_id,actor);
    const auto f=Resolve(base,db::CFleet,rt::CFleet_id,fleet);
    const auto obj=Resolve(base,db::CShipDesign,rt::CShipDesign_id,design);
    Quantity q{};
    q.design=design;
    q.stage=absentStage;
    Id owner{},stageCount{},back{};
    std::uint8_t cls{},manual{};
    if(!empire||!f||!obj||!authority::Actor(base,actor,empire)||
       !Read(f+ent::CFleet::ship_class,cls)||cls||
       !Read(obj+ent::CShipDesign::ship_owner_type,owner)||owner||
       !Read(obj+rt::CShipDesign_stages+12,stageCount)||!stageCount||stageCount>32||
       !Read(f+ent::CFleet::fleet_template,q.model)||q.model==InvalidId||
       !Includes(empire+ent::CCountry::fleet_template_manager+0x10,q.model))return false;
    const auto model=Resolve(base,db::CFleetTemplate,rt::CFleetTemplate_id,q.model);
    const auto at=model+ent::CFleetTemplate::fleet_template_design;
    Ptr entries{};
    if(!model||!Read(model+ent::CFleetTemplate::fleet,back)||back!=fleet||
       !Read(model+ent::CFleetTemplate::is_edited_by_human,manual)||manual>1||
       !Read(model+ent::CFleetTemplate::fleet_size,q.size)||q.size<0||
       !Read(at+12,q.rows)||q.rows>512||!Read(at,entries)||(q.rows&&!entries))return false;
    q.manual=manual!=0;
    for(Id i=0;i<q.rows;++i){
        const auto row=entries+0x560*i;
        const auto impl=row+ent::CFleetTemplateDesign::ship_design_implementation;
        Id ref{},upgrade{},stage{};
        if(!Read(impl+rt::CShipDesignImplementation_design,ref)||ref==InvalidId||
           !Read(impl+0x534,upgrade)||!Read(impl+0x52c,stage))return false;
        // F41770 -> F3E6B0 compares +530 (vtable +8 = 2D2690) and
        // +52C. An old template entry can already be scheduled for
        // upgrade. +534 neither changes its key nor aliases another row.
        if(exactStage&&stage!=absentStage)continue;
        if(ref!=design)continue;
        if(q.desired||
           !Read(row+ent::CFleetTemplateDesign::count,q.desired)||!q.desired||q.desired>65536||
           !Read(row+0x1c,q.queued)||q.queued>65536)return false;
        q.stage=stage;q.pending=upgrade;
    }
    const auto stages=Pointer(obj+rt::CShipDesign_stages);
    if(q.stage>=stageCount||!stages)return false;
    const auto hull=Pointer(stages+0x110*q.stage+rt::CShipGrowthStage_ship_size);
    if(!hull||!Read(hull+0x9F8,cls)||cls||!Read(hull+0x6A8,q.unit)||q.unit<0||
       Pointer(at)!=entries||!Read(at+12,back)||back!=q.rows)return false;
    out=q;
    return true;
}
// The queue belongs to this specific design/stage row. A count alone
// cannot show that a paid item was retained when editing a busy template.
inline bool QueuedItems(Ptr base,const Quantity& q,std::vector<Id>& ids) {
    ids.clear();
    if(!q.queued)return true;
    const auto model=Resolve(base,db::CFleetTemplate,rt::CFleetTemplate_id,q.model);
    const auto at=model+ent::CFleetTemplate::fleet_template_design,entries=Pointer(at);
    Id count{},value{};
    if(!model||!entries||!Read(at+12,count)||count!=q.rows||q.queued>MaxCount)return false;
    for(Id i=0;i<count;++i){
        const auto row=entries+0x560*i;
        if(!Read(row+0x550,value))return false;
        if(value!=q.design)continue;
        if(!Read(row+0x54c,value))return false;
        if(value!=q.stage)continue;
        const auto data=Pointer(row+0x10);
        if(!data||!ids.empty()||!Read(row+0x1c,value)||value!=q.queued)return false;
        ids.reserve(q.queued);
        for(Id j=0;j<q.queued;++j){
            if(!Read(data+4*j,value)||value==InvalidId)return false;
            ids.push_back(value);
        }
        if(Pointer(row+0x10)!=data||!Read(row+0x1c,value)||value!=q.queued)return false;
    }
    std::sort(ids.begin(),ids.end());
    return ids.size()==q.queued&&std::adjacent_find(ids.begin(),ids.end())==ids.end()&&
        Pointer(at)==entries&&Read(at+12,value)&&value==count;
}
inline bool RemovesPaidRow(const Quantity& q,bool increase,Id amount) noexcept {
    return !increase&&q.queued&&q.desired==amount&&amount;
}
inline bool RemovalProfile(Ptr base) noexcept {
#ifdef M56_PRODUCTION
    // F3FE61 falls through only when the row reaches zero. F3EBA0
    // visits that row's linked items, invoking the same native queue
    // removal and resource return as the construction UI.
    return Pointer(base+0xF3FE61)==0x7f0000000558bf83ULL&&Pointer(base+0xF3FE6D)==0x48d58bffffed2ee8ULL&&
        Pointer(base+0xF3FE78)==0xcb8b4800001563e8ULL&&Pointer(base+0xF3FE80)==0x7c8b4800000f2be8ULL&&
        Pointer(base+0xF3EBA0)==0x518b20ec83485640ULL&&Pointer(base+0xF3ECBE)==0xef8348ff95f37de8ULL&&
        Pointer(base+0x89E0B8)==0xdc3d8000001363e8ULL;
#else
    (void)base;
    return false;
#endif
}
inline bool Fits(const Quantity& q,bool increase,Id amount) noexcept {
    if(!amount||amount>MaxCount||q.desired>MaxCount||q.unit<0||q.size<0||
       q.unit>INT64_MAX/amount)return false;
    const auto delta=q.unit*amount;
    return increase?amount<=MaxCount-q.desired&&q.size<=INT64_MAX-delta:
        q.desired>=amount&&q.size>=delta;
}
inline bool Ready(Ptr base,Id actor,Id fleet,Id design,bool increase,Quantity& q,
                  military::TemplateEdit edit={}) noexcept {
    const bool exact=edit.stage!=InvalidId;
    if(!Snapshot(base,actor,fleet,design,q,exact?edit.stage:0,exact)||
       (edit.model!=InvalidId&&edit.model!=q.model)||(edit.expected!=InvalidId&&edit.expected!=q.desired)||
       !Fits(q,increase,edit.amount))return false;
    if(!increase)return !RemovesPaidRow(q,false,edit.amount)||RemovalProfile(base);
    const auto empire=Resolve(base,db::CCountry,rt::CCountry_id,actor);
    return empire&&
        Includes(empire+ent::CCountry::ship_design_collection+
                 ent::CShipDesignCollection::ship_design+rt::CPdxArray_data,design);
}
inline bool Match(Ptr base,Ptr cmd,Id actor,const Quantity& q,bool add,Id amount=1) noexcept {
    const auto impl=cmd+0x28;
    Id v{};
    std::uint8_t manual{},cls{};
    return cmd&&Pointer(impl)==base+sdk::vt::CShipDesignImplementation&&
        Read(cmd+0x20,v)&&v==q.model&&Read(impl+0x530,v)&&v==q.design&&
        Read(impl+0x534,v)&&v==InvalidId&&Read(impl+0x52c,v)&&v==q.stage&&
        Read(impl+rt::CShipDesignImplementation_ship_class,cls)&&!cls&&
        (!add||(Read(cmd+0x560,v)&&v==actor))&&
        Read(cmd+(add?0x564:0x560),manual)&&manual==1&&
        Read(cmd+(add?0x568:0x564),v)&&v==amount&&Fits(q,add,amount);
}
inline bool Applied(const Quantity& q,const Quantity& now,bool add,Id amount=1) noexcept {
    return Fits(q,add,amount)&&q.model==now.model&&q.design==now.design&&q.stage==now.stage&&
        now.pending==(now.desired?q.pending:InvalidId)&&
        now.manual&&now.queued==(RemovesPaidRow(q,add,amount)?0:q.queued)&&q.unit==now.unit&&
        (add?(q.desired+amount==now.desired&&now.size==q.size+q.unit*amount&&now.rows==q.rows+!q.desired):
            (now.desired==q.desired-amount&&q.size-q.unit*amount==now.size&&q.rows==now.rows+!now.desired));
}
} // namespace ai_player::design_template
