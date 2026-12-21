// Included by special_native.cpp. Probes and writes share the exact native menu,
// country projection, coordinate calculation and validation path.
namespace ai_player::special_native {
namespace {
std::string QueueIssue(const space::FleetSnapshot& f,bool append,bool replace,bool paired){
    if(!f.orders_readable||f.orders.size()!=f.order_count)return "queue_unreadable";
    if(!f.spatial_readable)return "position_unreadable";
    if(f.in_ftl||f.evading)return f.in_ftl?"in_ftl":"evading";
    if(!append&&!replace&&(f.order_count||f.is_moving||(paired&&!f.idle)))return "busy_choose_append_or_explicit_replace";
    if(paired&&(append||replace)&&!f.order_count)return "idle_omit_queue_flags";
    if((append&&f.order_count>=fleet_native::QueueLimit)||(paired&&f.order_count>=96))return "queue_capacity";
    if(append&&std::ranges::any_of(f.orders,[](const auto& o){
        return o.colonize||(o.active&&o.token==fleet_native::ReplacedOnAppend);
    }))return "append_cannot_preserve_existing_mission";
    if(paired&&std::ranges::any_of(f.orders,[replace](const auto& o){
        return o.colonize||o.target_system_id==InvalidId||(replace&&!o.move&&!o.survey);
    }))return "paired_queue_has_protected_or_unresolved_order";
    return {};
}
json BuilderRow(const space::FleetSnapshot& f){
    json row{{"fleet_id",f.fleet_id},{"ship_id",f.ship_id},{"native_order_count",f.orders_readable?json(f.order_count):json(nullptr)},
        {"current_activity",f.current_activity},{"in_ftl",f.in_ftl},{"orders",json::array()},
        {"system_id",f.system_id==InvalidId?json(nullptr):json(f.system_id)}};
    for(const auto& o:f.orders){
        json item{{"native_order_id",o.id},{"active",o.active},{"token",o.token}};
        if(o.target_system_id!=InvalidId)item["target_system_id"]=o.target_system_id;
        if(o.mega_type){
            item["type"]=engine::DefinitionKey(o.mega_type);
            if(o.target_planet_id!=InvalidId)item["planet_id"]=o.target_planet_id;
            item["work_done"]=o.progress?json(*o.progress/double(Scale)):json(nullptr);
        }
        if(o.station&&!o.outpost&&o.holder_kind==0&&o.holder_id!=InvalidId&&
           (o.station_class==5||o.station_class==6||o.station_class==9)){
            item["station_class"]=o.station_class;
            item["planet_id"]=o.holder_id;
            item["work_done"]=o.progress?json(*o.progress/double(Scale)):json(nullptr);
        }
        if((o.mega_type||item.contains("station_class"))&&o.id!=InvalidId&&o.target_system_id!=InvalidId)
            item["cancel_arguments"]={{"action","cancel"},{"fleet_id",f.fleet_id},{"native_order_id",o.id},{"commit",true}};
        row["orders"].push_back(std::move(item));
    }
    return row;
}
json BuilderMenu(const Native& api,const Frame& frame,const space::FleetSnapshot& f,const json& p){
    const auto offset=p.value("offset",0u),limit=p.value("limit",6u);
    const auto menu=Menu(api,frame,f,false,true);
    json out{{"country_id",f.country_id},{"fleet_id",f.fleet_id},{"ship_id",f.ship_id},{"menu_only",true},
        {"options",json::array()},{"offset",offset},{"quote_only",true},{"site_validation_required",true},
        {"readback_complete",menu.has_value()}};
    if(!menu){out["reason"]="builder_menu_unreadable";return out;}
    std::size_t i{},bytes{};
    for(const auto& item:*menu){
        if(p.contains("type")&&p.at("type")!=item.key)continue;
        ++i;
        if(i<=offset||out.at("options").size()>=limit||bytes>=14000)continue;
        bool affordable{};
        json exact=nullptr;
        const auto cost=Price(api,frame.base,f,item.type,affordable,&exact);
        const bool complete=cost.is_object()&&exact.is_object();
        std::int64_t work{};
        json row{{"type",item.key},{"localized_name",engine::Localize(frame.base,item.key)},
            {"placement",!item.placement?"around_planet":item.placement==1?"inside_gravity_well":"outside_gravity_well"},
            {"cost_scope","native_megastructure_type"},{"cost_complete",complete},{"cost_raw",std::move(exact)},{"cost",cost},
            {"can_afford",complete?json(affordable):json(nullptr)},{"native_valid",nullptr},
            {"work_required",Read(item.type+0x5b0,work)&&work>0?json(work/double(Scale)):json(nullptr)},
            {"site_query",{{"fleet_id",f.fleet_id},{"type",item.key}}}};
        bytes+=row.dump().size();
        if(bytes>14000&&!out.at("options").empty())continue;
        out["options"].push_back(std::move(row));
    }
    const auto next=offset+out.at("options").size();
    out.update({{"total_count",i},{"returned_count",out.at("options").size()},{"has_more",next<i},
        {"next_offset",next<i?json(next):json(nullptr)},{"next_page",nullptr}});
    if(next<i){out["next_page"]=p;out["next_page"]["offset"]=next;}
    if(!i)out["reason"]="no_matching_builder_menu_type";
    return out;
}
}

json Discover(Address base,Id country,const json& p){
    if(!p.is_object())return nullptr;
    if(p.contains("megastructure_id"))return upgrade::Page(base,country,p,true,true,true);
    if(p.contains("station_type"))return outpost::orbital::Discover(base,country,p);
    for(const auto& [key,value]:p.items()){
        if(key=="append_queue"||key=="replace_current"||key=="menu_only"){
            if(!value.is_boolean())return nullptr;
        }else if(key=="type"){
            if(!value.is_string()||value.get_ref<const std::string&>().empty()||
               value.get_ref<const std::string&>().size()>4096)return nullptr;
        }else if(key=="fleet_id"||key=="ship_id"||key=="target_system_id"||key=="toward_system_id"||
                 key=="planet_id"||key=="offset"||key=="limit"||key=="site_offset"||key=="site_limit"){
            if(!value.is_number_integer()||value.get<std::uint64_t>()>=InvalidId)return nullptr;
        }else return nullptr;
    }
    const Id fleet=p.value("fleet_id",InvalidId),ship=p.value("ship_id",InvalidId),
        planet=p.value("planet_id",InvalidId),toward=p.value("toward_system_id",InvalidId),
        offset=p.value("offset",0u),limit=p.value("limit",6u);
    Id system=p.value("target_system_id",InvalidId);
    const bool requestedAppend=p.value("append_queue",false),replace=p.value("replace_current",false);
    if(!limit||limit>16||(requestedAppend&&replace)||(planet!=InvalidId&&toward!=InvalidId))return nullptr;
    const bool menuOnly=p.value("menu_only",false);
    if(menuOnly&&((fleet==InvalidId&&ship==InvalidId)||system!=InvalidId||planet!=InvalidId||toward!=InvalidId||
        requestedAppend||replace||p.contains("site_offset")||p.contains("site_limit")))return nullptr;
    json out{{"country_id",country},{"offset",offset},{"options",json::array()},
        {"candidates",json::array()},{"builders",json::array()},{"rejections",json::array()},
        {"currently_available",false},{"receipt_observer_ready",special_receipt::Ready(base)},
        {"distance_scope","visible_hyperlanes_from_builder_not_route_permission_or_eta"},
        {"placement_scope","visible_planets_and_visible_lanes_inside_or_outside_gravity_well"}};
    Frame frame(base);
    std::uint8_t mp{};
    frame.paired=Read(frame.idler+rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    if(!Available(base)||!frame.Safe()||!special_receipt::Ready(base)){
        out["reason"]="special_profile_or_frame_unavailable";return out;
    }
    if(planet!=InvalidId){
        const auto parent=space::VisibleBodySystem(base,country,planet);
        if(parent==InvalidId||(system!=InvalidId&&system!=parent)){
            out["reason"]="unknown_or_mismatched_visible_planet";return out;
        }
        system=parent;
    }
    const bool precise=(fleet!=InvalidId||ship!=InvalidId)&&system!=InvalidId;
    construction_sites::Window window(p,precise);
    if(!window.Valid())return nullptr;
    auto registry=space::SpecialBuilders(base,country);
    if(!registry){out["reason"]="builder_registry_unreadable";return out;}
    auto& list=*registry;
    std::erase_if(list,[&](const auto& f){
        return (fleet!=InvalidId&&fleet!=f.fleet_id)||(ship!=InvalidId&&ship!=f.ship_id)||!Owned(base,f);
    });
    if(list.empty()){out["reason"]="no_matching_controlled_builder";return out;}
    std::ranges::sort(list,{},&space::FleetSnapshot::fleet_id);
    const auto api=Functions(base);
    if(menuOnly)return list.size()==1?BuilderMenu(api,frame,list.front(),p):json(nullptr);
    // Interleave builders by visible jumps, then by full reference. No game
    // strategy ranking. A cursor indexes builder-system pairs, not matches.
    struct Pair {Id distance,index,target;};
    std::vector<Pair> probes;
    std::vector<unsigned> modes(list.size());
    bool incomplete=false;
    for(Id i=0;i<list.size();++i){
        const auto& f=list[i];
        auto builder=BuilderRow(f);
        builder["menu_query"]={{"fleet_id",f.fleet_id},{"menu_only",true}};
        const auto menu=Menu(api,frame,f,false,true);
        builder["available_types"]=json::array();
        builder["around_planet_types"]=json::array();
        if(menu)for(const auto& t:*menu){
            if(builder.at("available_types").size()<16){
                builder["available_types"].push_back(t.key);
                if(!t.placement)builder["around_planet_types"].push_back(t.key);
            }else builder["available_types_truncated"]=true;
            if(p.contains("type")&&p.at("type")!=t.key)continue;
            if(t.placement&&planet==InvalidId)modes[i]|=1;
            if(!t.placement&&toward==InvalidId)modes[i]|=2;
        }
        const bool matches=modes[i]!=0;
        if(!menu||!matches){
            builder["reason"]=!menu?"builder_menu_unreadable":"no_matching_builder_menu_type";
            incomplete|=!menu;
        }
        if(matches){
            auto systems=space::SpecialSystems(base,country,f.system_id,system);
            if(!systems){incomplete=true;builder["reason"]="system_registry_unreadable";}
            else for(auto [distance,target]:*systems)probes.push_back({distance,i,target});
        }
        if(menu)builder["available_type_count"]=menu->size();
        if(out["builders"].size()<16)out["builders"].push_back(std::move(builder));
    }
    std::ranges::sort(probes,[](const auto& a,const auto& b){
        return std::tie(a.distance,a.index,a.target)<std::tie(b.distance,b.index,b.target);
    });
    out["builder_count"]=list.size();
    out["builders_truncated"]=list.size()>out["builders"].size();
    out["pair_count"]=probes.size();
    out["registry_incomplete"]=incomplete;
    std::size_t index=offset;
    for(;index<probes.size()&&index-offset<limit;++index){
        auto [distance,i,target]=probes[index];
        const auto& f=list[i];
        // When browsing without a queue preference, offer the preserving
        // variant as explicit arguments. Discovery never executes anything.
        const bool append=requestedAppend||(!replace&&!precise&&f.order_count!=0);
        const auto issue=QueueIssue(f,append,replace,frame.paired);
        const auto filter=p.value("type","");
        window.Begin(index);
        auto page=QueryOptions(base,country,f.fleet_id,target,append,modes[i]==2,planet,filter,&window,toward);
        if(modes[i]==3&&!window.Pending()){
            auto extra=QueryOptions(base,country,f.fleet_id,target,append,true,planet,filter,&window);
            if(page.at("options").empty())page=std::move(extra);
            else{
                for(auto& option:extra.at("options"))page["options"].push_back(std::move(option));
                if(extra.at("currently_available")==true)page.erase("reason");
            }
        }
        if(precise){
            for(auto key:{"fleet_id","ship_id","native_order_count","system_id","system_name","surveyed",
                          "engine_supported","empire_applicable","append_queue","reason"})
                if(page.contains(key))out[key]=page.at(key);
            if(!issue.empty())out["queue_issue"]=issue;
        }
        bool any=false,clipped=false;
        std::string why=issue.empty()?page.value("reason",""):issue;
        json explanation=nullptr;
        for(auto& row:page.at("options")){
            if(issue.empty()&&row.contains("reason"))why=row.at("reason").get<std::string>();
            auto sites=std::move(row.at("sites"));
            row["sites"]=json::array();
            const auto header=precise?row.dump().size():0;
            for(auto& site:sites){
                if(site.contains("native_explanation"))explanation=site.at("native_explanation");
                const auto n=site.at("site_index").get<std::size_t>();
                if(!issue.empty()){
                    site["currently_available"]=false;
                    site["queue_issue"]=issue;
                }
                const bool valid=site.at("currently_available")==true;
                if(!precise&&!valid)continue;
                json candidate;
                std::size_t bytes=precise?site.dump().size()+(row.at("sites").empty()?header:0):0;
                if(valid){
                    json args{{"fleet_id",f.fleet_id},{"target_system_id",target},{"type",row.at("type")}};
                    if(site.contains("planet_id"))args["planet_id"]=site.at("planet_id");
                    else args["toward_system_id"]=site.at("toward_system_id");
                    if(append)args["append_queue"]=true;
                    if(replace)args["replace_current"]=true;
                    candidate={{"arguments",args},{"ship_id",f.ship_id},{"system_name",page.at("system_name")},
                        {"native_order_count",f.order_count},{"work_required",row.at("work_required")},
                        {"position_raw",site.value("position_raw",json(nullptr))},{"cost",row.at("cost")},
                        {"cost_raw",row.at("cost_raw")},{"placement",row.at("placement")},
                        {"localized_name",row.at("localized_name")},{"site_index",n},
                        {"currently_available",true},{"native_valid",true},
                        {"visible_jumps",distance==InvalidId?json(nullptr):json(distance)}};
                    for(auto key:{"planet_name","toward_system_name"})if(site.contains(key))candidate[key]=site.at(key);
                    bytes+=candidate.dump().size();
                }
                if(!window.Display(n,bytes)){clipped=true;break;}
                if(valid){out["candidates"].push_back(std::move(candidate));any=true;}
                if(precise)row["sites"].push_back(std::move(site));
            }
            if(precise&&!row.at("sites").empty())out["options"].push_back(std::move(row));
            if(clipped)break;
        }
        if(!any){
            json reject{{"fleet_id",f.fleet_id},{"target_system_id",target},
                {"reason",why.empty()?"no_matching_type_or_direction_on_page":why}};
            if(!explanation.is_null()&&explanation.dump().size()<512)reject["native_explanation"]=std::move(explanation);
            out["rejections"].push_back(std::move(reject));
        }
        if(window.Pending())break;
        if(window.Full()||(!precise&&out["candidates"].size()>=limit)){++index;break;}
    }
    window.Finish(out,p,index,probes.size());
    out["currently_available"]=!out["candidates"].empty();
    if(probes.empty())out["reason"]="no_visible_system_or_matching_builder_menu";
    else if(out["candidates"].empty()&&!out.contains("reason"))out["reason"]="no_matching_site_on_page";
    // Shorten ancillary display data first. Never drop an addressable site
    // or skip directions to fit a frame. menu_query retrieves every type.
    if(out.dump().size()>17500){
        for(auto& builder:out.at("builders")){
            if(!builder.at("orders").empty()){builder["orders"]=json::array();builder["queue_detail_omitted"]=true;}
            if(!builder.at("available_types").empty()){
                builder.erase("available_types");builder.erase("around_planet_types");
                builder["available_types_truncated"]=true;
            }
        }
        for(auto& row:out.at("rejections"))row.erase("native_explanation");
        if(out.dump().size()>17500){
            auto& builders=out.at("builders").get_ref<json::array_t&>();
            while(builders.size()>1&&out.dump().size()>17500){builders.pop_back();out["builders_truncated"]=true;}
        }
    }
    return out;
}

// CFleetCancelOrderCommand, 4.6.2. B539AE checks controller then tail-calls
// D88D30 with the full native ID, matching active and queued orders at +12.
// For a queued order D88DB2 invokes slot 10 before removing exactly that item.
namespace {
namespace single_cancel=sdk::cmd::fleet_cancel_order;
struct CancelCommand {
    Address vt;
    unsigned char header[24];
    Id country,fleet,order,pad;
};
static_assert(sizeof(CancelCommand)==single_cancel::kSize&&offsetof(CancelCommand,order)==single_cancel::order&&
    offsetof(CancelCommand,country)==single_cancel::country&&offsetof(CancelCommand,fleet)==single_cancel::fleet);
}
bool QueueCancellationProfile(Address b) noexcept {
    const auto vt=b+single_cancel::kVtableRva;
    return b&&Pointer(vt)==b+0x1caf90&&
        Pointer(vt+0x40)==b+0xb539d0&&Pointer(vt+0x48)==b+0xb53930&&
        Pointer(b+single_cancel::kFactoryRva)==0x000030b928ec8348ULL&&
        m56::effects::entry(b,0xb53930,0x4c02804269158b48ULL)&&Pointer(b+0xb539d0)==0x8b4820ec83485340ULL&&
        Pointer(b+0xb539ae)==0x3b00000448808b41ULL&&Pointer(b+0xb539bd)==0x0023536be9c88b49ULL&&
        Pointer(b+0xd88d30)==0xc8818b4828ec8348ULL&&Pointer(b+0xd88d77)==0xe983481a74125039ULL&&
        Pointer(b+0xd88db2)==0x01ba078b485050ffULL&&Calls(b,0xd88d45,0xd88ab0)&&Calls(b,0xd88dcb,0x28d880);
}
static Result CancelAt(Address base,Id country,Id fleet,Id native,Address* paired,bool special=true) noexcept{
    Frame frame(base);frame.paired=paired!=nullptr;
    const auto vt=base+single_cancel::kVtableRva;
    if(!frame.Safe()||!QueueCancellationProfile(base)||native==InvalidId||!authority::OwnFleet(base,country,fleet)||
       (special&&(!Available(base)||!special_receipt::Ready(base))))return Result::Unavailable;
    auto result=Result::Unavailable;
    CancelCommand* c{};
    __try{
        c=reinterpret_cast<CancelCommand*(*)()>(base+single_cancel::kFactoryRva)();
        if(c&&c->vt==vt&&c->country==InvalidId&&c->fleet==InvalidId&&c->order==InvalidId){
            c->country=country;c->fleet=fleet;c->order=native;
            if(!reinterpret_cast<bool(*)(CancelCommand*,void*)>(base+0xb539d0)(c,nullptr))result=Result::Rejected;
            else if(frame.Safe()&&authority::OwnFleet(base,country,fleet)){
                if(paired){
                    if(!*paired){*paired=reinterpret_cast<Address>(c);c=nullptr;}
                }else{
                    result=Result::OutcomeUnknown;
                    reinterpret_cast<void(*)(CancelCommand*)>(base+0xb53930)(c);
                    result=Result::Submitted;
                }
            }
        }
    }__except(EXCEPTION_EXECUTE_HANDLER){}
    __try{
        if(c&&c->vt==vt)reinterpret_cast<Address(*)(CancelCommand*,unsigned)>(base+0x1caf90)(c,1);
    }__except(EXCEPTION_EXECUTE_HANDLER){if(result==Result::Submitted)result=Result::OutcomeUnknown;}
    return result;
}
Result Cancel(Address base,Id country,Id fleet,Id native) noexcept{
    return CancelAt(base,country,fleet,native,nullptr);
}
Result CancelMove(Address base,Id country,Id fleet,Id native,Address* paired) noexcept{
    return CancelAt(base,country,fleet,native,paired,false);
}
bool PrepareCancel(Address base,Id country,Id fleet,Id native,Address& command) noexcept{
    if(command)return false;
    CancelAt(base,country,fleet,native,&command);
    return command!=0;
}
}

