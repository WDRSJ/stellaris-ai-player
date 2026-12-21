namespace stations {
bool owned(const Record& r,starbase::Site& site){
    bool complete{};
    auto candidates=starbase::Owned(base,r.country,num(r.args,"starbase_id"),complete);
    if(!complete||candidates.size()!=1)return false;
    site=candidates.front();
    return true;
}
bool remove(Ptr at,Record& r){
    const auto kind=get(at+0x24),slot=get(at+0x28);
    if((kind!=9&&kind!=10)||slot>=512)return false;
    r.method="set_domain_control";
    r.args={{"action","starbase_dismantle"},{"starbase_id",get(at+0x20)},{"category",kind==9?"module":"building"},
            {"slot_index",slot},{"commit",true}};
    starbase::Site s;
    if(!owned(r,s))return false;
    const auto installed=starbase::Current(base,s,r.args);
    if(!installed.is_string()||installed=="")return false;
    r.args["construction_key"]=installed;
    return true;
}
bool installed(const Record& r,J& before){
    starbase::Site s;
    if(!owned(r,s))return false;
    before=starbase::Current(base,s,r.args);
    return before.is_string()&&before==r.args.at("construction_key");
}
bool removed(Record& r,const J& before){
    starbase::Site s;
    if(!owned(r,s)||before!=r.args.at("construction_key"))return false;
    auto slots=starbase::Slots(base,s,r.args.at("category")=="module");
    const auto slot=num(r.args,"slot_index");
    if(!slots.is_array()||(slot<slots.size()&&slots.at(slot).at("occupied")==true))return false;
    r.effect.update({{"completed",true},{"installed_before",before},{"slot_empty",true}});
    return true;
}
bool build(Ptr at,Ptr payload,Record& r){
    J args=J::object();
    if(!starbase::Payload(base,payload,args))return false;
    if(args.at("category")=="platform_refit")return false;
    args.erase("stage_index");args.erase("design_id");
    r.method="set_domain_control";
    args.update({{"action","starbase_construction"},{"commit",true}});
    r.args=std::move(args);
    starbase::Site s;
    const auto q=get(at+cmd::add_buildable_to_queue_command::queue);
    return owned(r,s)&&s.queue==q&&starbase::Queue(base,r.country,q).is_object()&&
        starbase::Current(base,s,r.args)!=r.args.at("construction_key")&&
        (r.args.at("category")!="upgrade"||starbase::NextLevel(s)==Pointer(payload+8));
}
bool building(const Record& r){
    return r.kind==Yard&&r.method=="set_domain_control"&&r.args.value("action","")=="starbase_construction";
}
J follow(Record& r){
    starbase::Site s;
    if(!owned(r,s))return {};
    J install=J::object();
    if(starbase::installation::Confirm(base,r.country,r.args,r.effect,r.stationInstall,install))
        return r.localTerminal=install;
    if(r.args.at("category")=="platform"){
        J delivery={{"country_id",r.country},{"queue_id",num(r.effect,"queue_id")},
            {"queue_item_id",num(r.effect,"queue_item_id")},{"starbase_id",s.id},
            {"category","platform"},{"construction_key",r.args.at("construction_key")}};
        if(starbase::platform::Confirm(base,r.country,s.object,r.effect,r.platformLaunch,delivery)){
            delivery["readback_confirmed"]=delivery["completion_confirmed"]=true;
            return r.localTerminal=delivery;
        }
    }
    if(s.queue!=num(r.effect,"queue_id"))return {};
    auto q=starbase::Queue(base,r.country,s.queue);
    if(!q.is_object())return {};
    const auto item=num(r.effect,"queue_item_id");
    for(const auto& line:q.at("orders"))if(num(line,"queue_item_id")==item){
        if(!starbase::Matches(line,r.args))return {};
        return {{"queue_item_id",item},{"completion_confirmed",false},{"progress_raw",line.at("progress_raw")},
                {"progress_needed_raw",line.at("progress_needed_raw")}};
    }
    if(r.args.at("category")=="platform")return {};
    auto key=starbase::Current(base,s,r.args);
    J out={{"queue_item_id",item},{"installed_key",key},{"completion_confirmed",false},
        {"matching_key_observed",key==r.args.at("construction_key")},{"native_installation_confirmed",nullptr},
        {"reason","station_queue_item_gone_without_native_installation_witness"}};
    return out;
}
}
