// Included by outpost.cpp. Class 10 targets a system. The other branches
// in E00727 use a typed deposit holder, B55138 -> DFDA60 -> D89120.
#include "domains/space_station.hpp"
#include "domains/construction_sites.hpp"
#include "sdk/semantics.hpp"
#include <algorithm>
#include <set>
#include <tuple>

namespace ai_player::outpost::orbital {
namespace {
struct Kind {std::string name; std::uint8_t cls;};
std::vector<Kind> Classes(Address b,std::string_view filter){
    std::vector<Kind> types;
    // Use the current static lexer's conversion, not a ship-size key.
    for(std::uint8_t cls:{5,6,9}){
        auto key=space::OrbitalClass(b,cls);
        if(!key.starts_with("shipclass_"))continue;
        key.erase(0,10);
        if(key!="mining_station"&&key!="research_station"&&key!="observation_station")continue;
        if(filter=="all"||filter==key)types.push_back({std::move(key),cls});
    }
    return types;
}
bool Ready(Address b){
    Address loading{};std::uint8_t multiplayer{};
    const auto idler=Pointer(b+glob::g_CurrentInGameIdler);
    return idler&&Pointer(b+glob::g_CurrentGameState)&&Read(b+glob::s_pLoadGameProgress,loading)&&!loading&&
        Read(idler+rt::CGameIdler_is_multiplayer,multiplayer)&&multiplayer<=1&&fleet_native::FrameReady(b)&&
        Available(b)&&(multiplayer||fleet_native::OutpostAvailable())&&special_receipt::StationReady(b)&&
        Calls(b,0xb5516a,0xdfda60)&&Calls(b,0xb551e9,0xd89120)&&Calls(b,0xb561de,0xdfda60);
}
bool Explain(const Native& api,const Command& c,engine::detail::CString* reason)noexcept{
    __try{api.validate(&c,reason);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
std::string Queue(const space::FleetSnapshot& f,bool append,bool replace){
    if(!f.constructor||!f.owned||!f.controlled||!f.readable||f.member_ids.size()!=1)return "single_owned_constructor_required";
    if(!f.orders_readable||f.orders.size()!=f.order_count||!f.spatial_readable)return "builder_readback_incomplete";
    if(f.in_ftl||f.evading)return "builder_in_ftl_or_evading";
    if(!append&&!replace&&(!f.idle||f.order_count))return "busy_choose_append_or_explicit_replace";
    if(append&&f.order_count>=fleet_native::QueueLimit)return "queue_capacity";
    for(const auto& o:f.orders){
        if(append&&o.active&&o.token==fleet_native::ReplacedOnAppend)return "append_cannot_preserve_existing_mission";
        if(o.colonize||(replace&&(o.mega_type||o.station)))return "committed_construction_in_queue";
    }
    return {};
}
bool Busy(const std::vector<space::FleetSnapshot>& fleets,Id planet){
    for(const auto& f:fleets)if(f.constructor)
        for(const auto& o:f.orders)if(o.station&&o.holder_kind==0&&o.holder_id==planet)return true;
    return false;
}
Command Body(Address b,Id fleet,Id planet,std::uint8_t cls,bool append){
    Command c;c.vtable=b+cmd::kVtableRva;c.holder_table=b+HolderTable;
    c.fleet=fleet;c.kind=0;c.body=planet;c.type=cls;c.queue=append?1:0;
    return c;
}
J AssessBody(Address b,const space::FleetSnapshot& f,const space::SystemSnapshot& s,Id planet,
             const Kind& type,bool append,bool replace,bool busy,bool detail){
    J row{{"type",type.name},{"station_class",type.cls},{"planet_id",planet},{"target_system_id",s.system_id},
        {"fleet_id",f.fleet_id},{"ship_id",f.ship_id},{"currently_available",false},{"native_valid",nullptr},
        {"native_order_count",f.order_count},{"cost_complete",false},{"cost_scope","native_orbital_station_holder"}};
    const auto issue=Queue(f,append,replace);
    if(!issue.empty()){row["reason"]=issue;return row;}
    if(!Matches(b,s)||!s.survey_readable||std::ranges::find(s.unsurveyed_planets,planet)!=s.unsurveyed_planets.end()){
        row["reason"]="survey_required";return row;
    }
    if(busy){row["reason"]="native_station_order_already_present";return row;}
    const auto obj=Resolve(b,db::CPlanet,rt::CPlanet_id,planet);
    if(!obj){row["reason"]="planet_unresolved";return row;}
    const auto api=Functions(b);
    const auto c=Body(b,f.fleet_id,planet,type.cls,append);
    bool valid{};
    if(!Valid(api,c,valid)){row["reason"]="station_validation_unavailable";return row;}
    row["native_valid"]=valid;
    if(!valid){
        row["reason"]="native_validation_rejected";
        if(!detail)return row;
        if(engine::semantic_detail::Profile(b)){
            engine::detail::CString why{};why.text.capacity=15;
            if(Explain(api,c,&why)){
                auto text=engine::String(reinterpret_cast<Address>(&why.text));
                if(!text.empty())row["native_explanation"]=std::move(text);
            }
            if(why.text.capacity>15&&why.text.heap_text>0x10000)engine::detail::FreeName(b+sdk::fn::CString_Free,&why);
        }
    }
    row["planet_name"]=engine::PersistentName(b,obj+ent::CPlanet::name);
    row["system_name"]=engine::PersistentName(b,s.system+ent::CGalacticObject::name);
    const auto price=Price(api,b,s,c);
    if(!price){row["reason"]="station_quote_unavailable";return row;}
    row["cost_raw"]=price->raw;row["cost"]=price->amounts;row["cost_complete"]=true;
    row["resource_shortfall"]=price->deficit;
    if(!valid){
        if(price->deficit.is_object()&&!price->deficit.empty())row["reason"]="insufficient_resources";
        return row;
    }
    row["currently_available"]=true;
    J args{{"fleet_id",f.fleet_id},{"target_system_id",s.system_id},{"planet_id",planet},{"station_type",type.name}};
    if(append)args["append_queue"]=true;
    if(replace)args["replace_current"]=true;
    row["arguments"]=std::move(args);
    return row;
}
Result ExecuteBody(const Native& api,Address b,Id country,const Command& request) noexcept{
    const auto state=Pointer(b+glob::g_CurrentGameState),idler=Pointer(b+glob::g_CurrentInGameIdler);
    auto result=Result::Unavailable;
    Command* actual{};
    __try{
        actual=api.make();
        if(actual&&actual->vtable==request.vtable&&actual->holder_table==request.holder_table&&
           actual->kind==3&&actual->body==InvalidId&&actual->system==InvalidId){
            actual->fleet=request.fleet;actual->kind=0;actual->body=request.body;
            actual->type=request.type;actual->queue=request.queue;actual->front=0;
            if(!api.validate(actual,nullptr))result=Result::Rejected;
            else if(SafeFrame(b,state,idler)&&authority::OwnFleet(b,country,actual->fleet)){
                result=Result::OutcomeUnknown;
                api.execute(actual);
                result=Result::Submitted;
            }
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){}
    __try{if(actual&&actual->vtable==request.vtable)api.destroy(actual,1);}
    __except(EXCEPTION_EXECUTE_HANDLER){if(result==Result::Submitted)result=Result::OutcomeUnknown;}
    return result;
}
}

J Site(Address b,Id country,Id fleet,Id system,Id planet,std::string_view type,bool append,bool replace){
    if(!Ready(b))return {{"reason","station_profile_unavailable"}};
    if(planet==InvalidId||system==InvalidId||space::VisibleBodySystem(b,country,planet)!=system)
        return {{"reason","unknown_or_mismatched_visible_planet"}};
    const auto choices=Classes(b,type);
    if(type=="all"||choices.size()!=1)return {{"reason","unknown_station_class"}};
    const auto all=space::CivilianRegistry(b,country);
    if(!all)return {{"reason","builder_registry_unreadable"}};
    auto it=std::ranges::find(*all,fleet,&space::FleetSnapshot::fleet_id);
    if(it==all->end())return {{"reason","not_constructor"}};
    return AssessBody(b,*it,space::ReadSurveyState(b,country,system),planet,choices.front(),append,replace,Busy(*all,planet),true);
}

J Discover(Address b,Id country,const J& p){
    for(const auto& [key,value]:p.items()){
        if(key=="station_type"){if(!value.is_string())return nullptr;}
        else if(key=="append_queue"||key=="replace_current"){if(!value.is_boolean())return nullptr;}
        else if(key=="planet_id"||key=="fleet_id"||key=="ship_id"||key=="target_system_id"||
                key=="offset"||key=="limit"||key=="site_offset"||key=="site_limit"){
            if(!value.is_number_integer()||value.get<std::uint64_t>()>=InvalidId)return nullptr;
        }else return nullptr;
    }
    const Id planet=p.value("planet_id",InvalidId),fleet=p.value("fleet_id",InvalidId),ship=p.value("ship_id",InvalidId),
        limit=p.value("limit",6u),offset=p.value("offset",0u);
    const bool replace=p.value("replace_current",false),append=p.value("append_queue",false);
    const bool selected=fleet!=InvalidId||ship!=InvalidId;
    const bool detail=selected&&(p.contains("target_system_id")||planet!=InvalidId);
    construction_sites::Window window(p,detail);
    if(!limit||limit>16||(replace&&append)||!window.Valid())return nullptr;
    Id system=p.value("target_system_id",InvalidId);
    J out{{"country_id",country},{"station_type",p.at("station_type")},{"options",J::array()},
        {"candidates",J::array()},{"builders",J::array()},{"rejections",J::array()},
        {"write_method","order_build_outpost"},{"write_tool","ai_player_frontier_order"},{"write_op","outpost"},
        {"offset",offset},{"currently_available",false},{"distance_scope","visible_hyperlanes_not_eta"}};
    if(!Ready(b)){out["reason"]="station_profile_unavailable";return out;}
    auto choices=Classes(b,p.value("station_type",""));
    if(choices.empty()){out["reason"]="unknown_station_class";return out;}
    if(planet!=InvalidId){
        auto parent=space::VisibleBodySystem(b,country,planet);
        if(parent==InvalidId||(system!=InvalidId&&system!=parent)){out["reason"]="unknown_or_mismatched_visible_planet";return out;}
        system=parent;
    }
    const auto all=space::CivilianRegistry(b,country);
    if(!all){out["reason"]="builder_registry_unreadable";return out;}
    std::set<Id> busy;
    for(const auto& f:*all)if(f.constructor)
        for(const auto& o:f.orders)if(o.station&&o.holder_kind==0&&o.holder_id!=InvalidId)busy.insert(o.holder_id);
    std::vector<std::tuple<Id,Id,Id>> pairs;
    std::size_t builders{};
    for(Id i=0;i<all->size();++i){
        const auto& f=all->at(i);
        if(!f.constructor||(fleet!=InvalidId&&f.fleet_id!=fleet)||(ship!=InvalidId&&f.ship_id!=ship)||!f.owned||!f.controlled)continue;
        ++builders;
        const auto queue=Queue(f,append||(!replace&&f.order_count),replace);
        if(out.at("builders").size()<16)out["builders"].push_back({{"fleet_id",f.fleet_id},{"ship_id",f.ship_id},
            {"system_id",f.system_id},{"native_order_count",f.order_count},{"queue_issue",queue.empty()?J(nullptr):J(queue)}});
        if(!queue.empty()&&!selected)continue;
        const auto visible=space::SpecialSystems(b,country,f.system_id,system);
        if(!visible){out["registry_incomplete"]=true;continue;}
        for(auto [distance,target]:*visible)pairs.emplace_back(distance,i,target);
    }
    std::sort(pairs.begin(),pairs.end(),[&](const auto& a,const auto& b){
        const auto [ad,ai,at]=a;
        const auto [bd,bi,bt]=b;
        return std::tie(ad,all->at(ai).fleet_id,at)<std::tie(bd,all->at(bi).fleet_id,bt);
    });
    out["builder_count"]=builders;
    out["builders_truncated"]=builders>out.at("builders").size();
    out["pair_count"]=pairs.size();
    std::size_t index=offset;
    for(;index<pairs.size()&&index-offset<limit;++index){
        const auto [distance,i,target]=pairs[index];
        const auto& f=all->at(i);
        const auto s=space::ReadSurveyState(b,country,target);
        auto bodies=space::SpecialBodies(b,country,target,planet);
        if(!bodies||!s.known||!s.survey_readable){
            out["registry_incomplete"]=true;
            out["rejections"].push_back({{"target_system_id",target},{"fleet_id",f.fleet_id},
                {"reason","visible_planets_or_survey_state_unreadable"}});
            continue;
        }
        std::ranges::sort(*bodies);
        window.Begin(index);
        const auto count=bodies->size()*choices.size();
        const auto range=window.Select(count);
        if(detail)out["site_count"]=count;
        const bool tail=append||(!replace&&f.order_count);
        std::size_t matches{};
        for(auto n=range.from;n<range.to;++n){
            const auto id=bodies->at(n/choices.size());
            const auto& kind=choices[n%choices.size()];
            auto row=AssessBody(b,f,s,id,kind,tail,replace,busy.contains(id),detail);
            const bool valid=row.value("currently_available",false);
            if(!detail&&!valid)continue;
            row["site_index"]=n;
            row["visible_jumps"]=distance==InvalidId?J(nullptr):J(distance);
            if(!window.Display(n,row.dump().size()*(detail&&valid?2:1)))break;
            if(valid){
                ++matches;
                out["candidates"].push_back(row);
            }
            if(detail)out["options"].push_back(std::move(row));
        }
        if(window.Pending())break;
        if(!matches)out["rejections"].push_back({{"target_system_id",target},{"fleet_id",f.fleet_id},
            {"visible_planets",bodies->size()},{"reason","no_available_station_on_page"}});
        if(window.Full()||out.at("candidates").size()>=limit){++index;break;}
    }
    window.Finish(out,p,index,pairs.size());
    out["currently_available"]=!out.at("candidates").empty();
    if(out.at("candidates").empty())out["reason"]=selected&&!builders?"no_matching_controlled_builder":
        pairs.empty()?"no_available_constructor_or_visible_target":"no_station_site_on_page";
    return out;
}

Result Submit(Address b,Id country,Id fleet,Id ship,Id system,Id planet,bool append,bool replace,const J& quote,
              std::vector<Id>& ids,bool& full){
    auto current=Site(b,country,fleet,system,planet,quote.at("type").get_ref<const std::string&>(),append,replace);
    if(!current.value("currently_available",false)||current.at("cost_raw")!=quote.at("cost_raw")||
       current.at("station_class")!=quote.at("station_class")||current.at("ship_id")!=ship)return Result::Rejected;
    auto before=space::ReadFleet(b,country,fleet,ship);
    if(!Queue(before,append,replace).empty()||!Ready(b)||!authority::OwnFleet(b,country,fleet))return Result::Unavailable;
    auto command=Body(b,fleet,planet,quote.at("station_class").get<std::uint8_t>(),append);
    ids.clear();ids.reserve(fleet_native::QueueLimit);
    const auto status=ExecuteBody(Functions(b),b,country,command);
    if(status!=Result::Submitted)return status;
    try{
        const auto after=space::ReadFleet(b,country,fleet,ship);
        if(!after.readable||!after.owned||!after.controlled||!after.orders_readable||
           after.orders.size()!=after.order_count||after.country!=before.country||after.fleet!=before.fleet||
           after.ship_id!=ship)return Result::OutcomeUnknown;
        if(append&&(before.orders.size()>=after.orders.size()||!std::equal(before.orders.begin(),before.orders.end(),
           after.orders.begin(),[](const auto& x,const auto& y){return x.id==y.id&&x.token==y.token;})))return Result::OutcomeUnknown;
        unsigned matches{};
        for(std::size_t i=append?before.orders.size():0;i<after.orders.size();++i){
            const auto& item=after.orders[i];
            if(item.target_system_id!=system||item.id==InvalidId||
               std::ranges::find(before.orders,item.id,&space::OrderSnapshot::id)!=before.orders.end())return Result::OutcomeUnknown;
            if(item.station&&!item.outpost&&item.station_class==command.type&&item.holder_kind==0&&item.holder_id==planet)++matches;
            else if(!item.move&&!item.jump)return Result::OutcomeUnknown;
            ids.push_back(item.id);
        }
        full=after.order_count==fleet_native::QueueLimit;
        return matches==1?Result::Submitted:Result::OutcomeUnknown;
    }catch(...){return Result::OutcomeUnknown;}
}
}

