namespace {
// Track a list's membership and order, not display strings or transient
// amounts. Every returned row comes from a new observation. Changing a
// value in place cannot move or duplicate an item between adjacent pages.
struct Window {
    Address game{},actor{};
    Id country{};
    bool multiplayer{};
    std::string token,kind;
    std::vector<std::string> keys;
};
std::mutex windowMutex;
std::array<Window,3> windows;
std::uint64_t issued{};
// A type belongs to one observer. This routing table contains no country,
// object identity, snapshot or UI text. An exact read still resamples the
// owner on the game thread. Unknown or conflicting types take the full path.
std::map<std::string,std::string> routes;
void Remember(const Source& source){
    if(source.rows.empty())return;
    std::set<std::string> found;
    for(const auto& item:source.rows){
        const auto& type=item.row.at("type").get_ref<const std::string&>();
        if(type.find('-')==type.npos)found.emplace(type);
    }
    std::lock_guard lock(windowMutex);
    for(const auto& type:found){
        if(routes.size()>=256)break;
        auto [at,fresh]=routes.try_emplace(source.kind+"-"+type,source.name);
        if(!fresh&&at->second!=source.name)at->second.clear();
    }
}
std::string Route(const Frame& frame,const std::string& kind,const std::string& exact){
    const auto prefix=std::string(kind=="alert"?"a-":"n-")+std::to_string(frame.country)+"-";
    if(kind.empty()||!exact.starts_with(prefix))return {};
    const auto end=exact.find('-',prefix.size());
    if(end==exact.npos)return {};
    std::lock_guard lock(windowMutex);
    const auto row=routes.find(kind+"-"+exact.substr(prefix.size(),end-prefix.size()));
    return row==routes.end()?std::string{}:row->second;
}
std::string Membership(const Frame& f,const std::string& kind,const std::vector<Source>& sources){
    std::vector<std::string> keys;
    for(const auto& source:sources){
        keys.push_back(source.name+(source.complete?":read":source.available?":partial":":unavailable"));
        for(const auto& item:source.rows)keys.push_back(item.id);
    }
    std::lock_guard lock(windowMutex);
    auto& window=windows[kind.empty()?0:kind=="notification"?1:2];
    if(window.game!=f.game||window.actor!=f.actor||window.country!=f.country||window.multiplayer!=f.multiplayer||
       window.kind!=kind||window.keys!=keys){
        const auto token="w-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64())+"-"+
            std::to_string(++issued);
        window={f.game,f.actor,f.country,f.multiplayer,token,kind,std::move(keys)};
    }
    return window.token;
}
bool Token(const Json& arg){
    if(!arg.is_string())return false;
    const auto& value=arg.get_ref<const std::string&>();
    return !value.empty()&&value.size()<=96&&
        value.find_first_not_of("abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_-")==std::string::npos;
}
Json Failure(const char* status,const char* reason){
    return {{"status",status},{"reason",reason},{"attention",Json::array()},{"attention_found",nullptr},
        {"readback_complete",false},{"next_offset",nullptr},{"local_gui_read",false}};
}
Json Compact(const Item& item){
    Json out=Json::object();
    for(const auto key:{"attention_id","kind","source","country_id","type","review_method",
        "notification_id","message_type","project_id","project_key","project_status_raw","proposal_id","actor_id","action_key",
        "tech_key","megastructure_id","diplomatic_view","resolutions","market",
        "event_definition","event_token","expiry_hours","timed","special","event_reference","pending_candidate",
        "subject_kind","subject_id","subject_fleet_id","situation_key","approach_key",
        "waiting_for_vote","peace_status","event_instance_id","event_definition_id","dialog_option",
        "leader_id","available_trait_selections","area","candidate_count","resource_key","fleet_id","mia_type",
        "return_date","site_id","planet_id","system_id","war_id","our_side","situation_id","stage","locked","blocked","imminent",
        "target_country_id","astral_rift_id","first_contact_id","storm_id","faction_id","colony_id","position_id",
        "species_id","pop_group_id","military_intel_level","timing",
        "chain_key","event_chain_id","pinned","tracked","counter_key","counter_value","counter_max",
        "mission_id","mission_key","mission_status_raw","point_of_interest_id","point_key","has_location",
        "empire_choices","discoveries","ideology_id","tenet_slot","tenet_index","contest_count","decline_state",
        "requires_system",
        "free_trait_points","free_trait_picks","selection_group","missing_in_action",
        "deadline_hours","approach_id","army_id","ground_combat_id","combat_side","owned_armies_observed",
        "resolution_id","tradition_key","agenda_key","relic_key","open_slots","position_key","points_remaining",
        "civic_key","contact_status_raw","monthly_trade_count","native_archived","site_chapter_index",
        "network_id","spy_operation_id","history_index","chapter_index","operation_event_id","active_operation_count",
        "federation_id","native_alert_key","cycle","modifier_key","occupation_months"}){
        const auto value=item.row.find(key);
        if(value!=item.row.end()&&(!value->is_string()||value->get_ref<const std::string&>().size()<=256))out[key]=*value;
    }
    return out;
}
bool Render(const Frame& f,Item& item){
    if(item.native){
        const auto type=Pointer(item.native+msg::type);
        const auto linked=item.row.find("event_instance_id");
        const Id event=linked==item.row.end()?0:linked->get<Id>();
        return (!event||At(item.native+msg::event,event))&&MessageDetail(f,item)&&EventDetail(f,item,true)&&
            SameMessage(f,item.native,item.row.at("notification_id").get<Id>(),item.row.at("date_hours").get<Id>(),type)&&
            (!event||At(item.native+msg::event,event));
    }
    if(item.row.at("type")=="event")return EventDetail(f,item,false);
    if(item.row.at("type")=="timed_project"){
        const auto id=item.row.at("project_id").get<Id>();
        const auto left=item.row.at("days_left").get<std::int32_t>();
        auto detail=projects::TimedAlert(f.image,f.actor,f.country,item.native,id,left,f.multiplayer);
        if(!detail.is_object())return false;
        item.row.update(detail);
        return true;
    }
    for(const auto key:{"counter_key","mission_key","name_key","project_key","chain_key","situation_key","action_key","class_key","resource_key","relic_key","agenda_key",
        "position_key","civic_key","modifier_key","native_alert_key"}){
        if(!item.row.contains(key)||!item.row.at(key).is_string())continue;
        const auto& value=item.row.at(key).get_ref<const std::string&>();
        if(value.empty()||value.size()>256)continue;
        const auto field=std::string_view(key);
        auto label=engine::Localize(f.image,field=="chain_key"?value+"_title":value);
        auto description=engine::Localize(f.image,item.row.value("description_key",value+"_desc"));
        if(field=="native_alert_key"){
            if(label.empty())label=engine::Localize(f.image,value+"_title");
            if(description.empty())description=engine::Localize(f.image,value+"_instant");
        }
        if(!label.empty())item.row["localized_name"]=label;
        if(!description.empty())item.row["localized_description"]=description;
        break;
    }
    return true;
}
}

Json Read(Address image,Id country,bool multiplayer,const Json& args){
    if(!args.is_object())return Failure("invalid_request","expected_attention_fields");
    for(const auto& [key,value]:args.items()){
        const bool valid=(key=="kind"&&(value=="notification"||value=="alert"))||
            ((key=="attention_id"||key=="window_id")&&Token(value))||
            (key=="offset"&&value.is_number_integer()&&value>=0&&value<=1048576)||
            (key=="limit"&&value.is_number_integer()&&value>=1&&value<=48);
        if(!valid)return Failure("invalid_request","invalid_attention_fields");
    }
    auto kind=args.value("kind","");
    const auto exact=args.value("attention_id",""),window=args.value("window_id","");
    const auto offset=args.value("offset",0u),limit=args.value("limit",12u);
    if((!exact.empty()&&(args.contains("offset")||args.contains("limit")))||(offset&&!args.contains("window_id")))
        return Failure("invalid_request","attention_page_requires_window_or_exact_id");
    const auto frame=Capture(image,country,multiplayer);
    if(!frame)return Failure("not_bound","attention_scope_unavailable");
    if(!window.empty()&&kind.empty()){
        std::lock_guard lock(windowMutex);
        for(const auto& candidate:windows)if(candidate.token==window&&candidate.game==frame->game&&
            candidate.actor==frame->actor&&candidate.country==country&&candidate.multiplayer==multiplayer){
            kind=candidate.kind;break;
        }
    }
    if(window.empty()&&kind.empty()&&!exact.empty()){
        if(exact.starts_with("a-"))kind="alert";
        if(exact.starts_with("n-"))kind="notification";
    }
    std::vector<Source> sources;
    Json reports=Json::array();
    bool available=false,complete=true;
    const auto route=window.empty()&&!exact.empty()?Route(*frame,kind,exact):std::string{};
    for(const auto& lane:Lanes){
        if((!kind.empty()&&kind!=lane.kind)||(!route.empty()&&route!=lane.name))continue;
        const auto& observed=sources.emplace_back(Scan(*frame,lane));
        Remember(observed);
        available|=observed.available;
        complete&=observed.complete;
        reports.push_back(observed.report());
    }
    if(!Current(*frame))return Failure("resync_required","attention_frame_changed");
    const auto current=route.empty()?Membership(*frame,kind,sources):std::string{};
    if(!window.empty()&&window!=current){
        auto stale=Failure("resync_required","attention_window_changed");
        stale["window_id"]=current;stale["restart_offset"]=0;
        return stale;
    }
    Json answer=Json::array();
    std::size_t total{};
    for(auto& source:sources)for(auto& item:source.rows){
        const auto index=total++;
        if(exact.empty()){
            if(index<offset||answer.size()>=limit)continue;
        }else{
            if(exact!=item.id)continue;
            if(!Render(*frame,item))return Failure("resync_required","attention_detail_changed");
        }
        answer.push_back(std::move(item.row));
    }
    if(!Current(*frame)||(!exact.empty()&&answer.size()>1))
        return Failure("resync_required","attention_identity_changed");
    const auto end=offset+answer.size();
    const bool match=!answer.empty(),more=exact.empty()&&end<total;
    Json result={{"status",available?"ok":"unavailable_action"},{"country_id",country},
        {"attention",std::move(answer)},{"sources",std::move(reports)},{"window_id",current},
        {"window_scope","membership_and_order"},{"values_as_of_hours",frame->hours},
        {"offset",offset},{"observed_count",total},{"next_offset",more?Json(end):Json(nullptr)},
        {"readback_complete",complete},{"local_gui_read",false},{"native_alert_banners_available",false},
        {"notification_scope","receiver_queue_open_country_events_incoming_offers_and_situation_log"},
        {"alert_scope","country_facts_only"},{"player_ui_equivalence_verified",false},
        {"unavailable_reason","local_human_banners_do_not_identify_delegated_country"},
        {"empty_means","no_matching_fact_in_observed_sources"}};
    if(!route.empty()){
        result.erase("window_id");
        result["window_scope"]="exact_item_source";
        result["readback_scope"]=route;
    }
    if(!available)result["reason"]="attention_sources_unavailable";
    if(kind!="notification"){
        // A covered family can still be incomplete. Individual source
        // diagnostics and native banner equivalence remain independent.
        result["unmapped_alert_families"]=Json::array();
    }
    if(!kind.empty())result["kind"]=kind;
    if(!exact.empty()){
        result["attention_id"]=exact;
        result["attention_found"]=match||complete?Json(match):Json(nullptr);
        if(!match)result["reason"]=complete?"attention_not_in_current_window":"attention_lookup_incomplete";
    }
    return result;
}

void Tracker::Reset() noexcept{
    try{
        std::lock_guard lock(windowMutex);
        for(auto& row:windows)if(row.game==game_&&row.actor==actor_)row=Window{};
    }catch(...){}
    game_=actor_=sampled_=0;country_=Invalid;hours_=next_=0;paired_=false;
    previous_.clear();
    pending_.clear();
}

void Tracker::Sample(Address image,Id country,bool multiplayer,Json& events) noexcept{
    try{
        if(!events.is_array()||country==Invalid)return;
        const auto now=GetTickCount64();
        if(country_==country&&paired_==multiplayer&&sampled_&&now-sampled_<160)return;
        const auto frame=Capture(image,country,multiplayer);
        if(!frame)return;
        if(country_!=country||game_!=frame->game||actor_!=frame->actor||paired_!=multiplayer||frame->hours<hours_){
            Reset();
            country_=country;game_=frame->game;actor_=frame->actor;paired_=multiplayer;
        }
        // At most one source per turn through the sampler. Slow down while
        // paused. Large rosters do not consume a whole frame on every tick.
        if(sampled_&&frame->hours==hours_&&now-sampled_<500)return;
        sampled_=now;hours_=frame->hours;
        // Preserve each opened/changed/closed edge, including a change that
        // reverses before the next sample of the same source. Six per tick
        // bounds pressure on wait_for_update, separately from sampling.
        unsigned sent{};
        const auto drain=[&]{
            while(sent<6&&!pending_.empty()){
                events.push_back(std::move(pending_.front()));
                pending_.pop_front();
                ++sent;
            }
        };
        drain();
        // Interleave time-sensitive receiver/event/offer observations with
        // the longer alert rotation. Every source still gets sampled.
        constexpr auto fast=3u;
        const auto step=next_++;
        const auto index=step%3==0?(step/3)%fast:fast+((step/3)*2+step%3-1)%(std::size(Lanes)-fast);
        const auto& lane=Lanes[index];
        auto& prior=previous_[lane.name];
        if(prior.sampled&&now-prior.sampled<lane.sampleEveryMs)return;
        prior.sampled=now;
        const auto source=Scan(*frame,lane);
        if(!Current(*frame))return;
        Remember(source);
        const std::string status=source.complete?"available":source.available?"partial":"unavailable";
        const auto state=status+"-"+source.reason;
        std::map<std::string,Json> current;
        for(const auto& item:source.rows)current.emplace(item.id,Compact(item));
        unsigned opened{},changed{},closed{},queued{},lost{},unretained{};
        const auto event=[&](const char* type,const Json& row){
            if(pending_.size()>=512){++lost;return;}
            auto sample=row;
            sample.update({{"event",type},{"observed_hours",hours_},{"source_state",status}});
            pending_.push_back(std::move(sample));++queued;
        };
        if(prior.initialized){
            for(const auto& [id,row]:current){
                const auto before=prior.rows.find(id);
                if(before==prior.rows.end()){++opened;event("attention_opened",row);}
                else if(before->second!=row){++changed;event("attention_changed",row);}
            }
            if(source.complete){
                for(const auto& [id,row]:prior.rows)if(!current.contains(id)){
                    ++closed;event("attention_closed",row);
                }
            }else{
                // The previous id may simply have fallen in an unreadable
                // slot. Wait for a complete sample before declaring closure.
                for(const auto& [id,row]:prior.rows)if(!current.contains(id)){
                    if(current.size()<MaxItems)current.emplace(id,row);
                    else ++unretained;
                }
            }
        }
        const bool initial=!prior.initialized;
        const auto backlog=pending_.size()-queued;
        const auto budget=6u-sent;
        const auto delivered=backlog>=budget?std::size_t{}:std::min<std::size_t>(queued,budget-backlog);
        drain();
        if((initial&&(!source.complete||!source.rows.empty()))||(!initial&&prior.state!=state)||
           queued>delivered||lost||unretained){
            Json edge=source.report();
            edge.update({{"event","attention_source_changed"},{"country_id",country},{"observed_hours",hours_},
                {"source_state",status},{"initial",initial},{"opened",opened},{"changed",changed},{"closed",closed},
                {"more_changes",queued>delivered||lost>0},{"pending_changes",queued-delivered},
                {"dropped_changes",lost},{"unretained_prior_items",unretained},
                {"resync_required",lost!=0||unretained!=0},{"review_method","get_status"}});
            if(initial&&!source.rows.empty())edge["attention_id"]=source.rows.front().id;
            events.push_back(std::move(edge));
        }
        prior.rows=std::move(current);prior.state=state;prior.initialized=true;
    }catch(...){/* Sampling must not advance the caller's journal on failure. */}
}
