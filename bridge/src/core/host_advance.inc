// Included by host_session.cpp. Local SP host only. The empire-facing
// wait_for_update remains observation-only, even while a host run is active.
namespace {
using Day=std::uint32_t;
constexpr Day OriginHour=0x029c55c0u,MaxDay=(0xfffffffeu-OriginHour)/24u;
std::string Calendar(Day d){
    char date[24]{};
    std::snprintf(date,sizeof(date),"%04u.%02u.%02u",d/360u,d%360u/30u+1,d%30u+1);
    return date;
}
std::optional<Day> CalendarDay(const Json& text){
    if(!text.is_string())return {};
    const auto& s=text.get_ref<const std::string&>();
    if(s.size()<10||s.size()>12)return {};
    Day date[3]{},n{};
    for(std::size_t i=0;i<s.size();++i){
        if(i==s.size()-6||i==s.size()-3){
            if(s[i]!='.')return {};
            ++n;
        }else{
            if(s[i]<'0'||s[i]>'9')return {};
            date[n]=date[n]*10u+static_cast<Day>(s[i]-'0');
        }
    }
    if(date[1]<1||date[1]>12||date[2]<1||date[2]>30)return {};
    const Day day=date[0]*360u+(date[1]-1)*30u+date[2]-1;
    if(day>MaxDay)return {};
    return day;
}
struct ClockFrame {
    Address state{},idler{};
    Day day{},speed{},windows{};
    bool paused{},popup{},locked{};
    const char* attention{};
    bool ReadFrame(Address image){
        state=Pointer(image+sdk::glob::g_CurrentGameState);
        idler=ActiveIdler(image);
        Day hours{},index{};
        std::uint8_t stopped{},modal{},lock{};
        if(!state||!LocalFrame(image,idler)||!Pointer(idler+0xf08)||
           !Read(state+rt::CGameState_date_hours,hours)||hours<OriginHour||hours==0xffffffffu||
           !Read(idler+rt::CInGameIdler_speed,index)||index>4||
           !Read(idler+rt::CInGameIdler_paused,stopped)||stopped>1||
           !Read(idler+rt::CInGameIdler_auto_paused_by_popup,modal)||modal>1||
           !Read(idler+0x595,lock))return false;
        day=(hours-OriginHour)/24;
        paused=stopped!=0;popup=modal!=0;locked=lock!=0;speed=index+1;
        return true;
    }
    bool Windows(Address image){
        struct View {std::ptrdiff_t member;Address table;const char* kind;};
        constexpr View views[]={
            {rt::CInGameIdler_CStartScreenWindow,sdk::vt::CStartScreenWindow,"start_screen"},
            {rt::CInGameIdler_CFirstContactView,sdk::vt::CFirstContactView,"first_contact"},
            {rt::CInGameIdler_CAnomalyWindow,sdk::vt::CAnomalyWindow,"anomaly"}};
        // Only counts and kinds are used. Host window text, local-player IDs
        // and options must never become the AI country's decision source.
        for(const auto& v:views){
            Address object{},window{};
            std::uint8_t shown{};
            if(!Read(idler+v.member,object))return false;
            if(!object)continue;
            if(Pointer(object)!=image+v.table||!Read(object+0x78,window))return false;
            if(!window)continue;
            if(!Read(window+0x41,shown)||shown>1)return false;
            if(shown){++windows;if(!attention)attention=v.kind;}
        }
        Address data{},after{};
        Day count{},check{};
        if(!Read(idler+0x170,data)||!Read(idler+0x17c,count)||count>4096||(!data&&count))return false;
        for(Day i=0;i<count;++i){
            Address view{};
            if(!Read(data+i*sizeof(Address),view))return false;
            if(!view)continue;
            ++windows;if(!attention)attention="event";
        }
        return Read(idler+0x170,after)&&data==after&&Read(idler+0x17c,check)&&count==check&&
            state==Pointer(image+sdk::glob::g_CurrentGameState)&&idler==ActiveIdler(image);
    }
    Json Report(Address image,bool windowRead) const {
        Json result={{"game_date",Calendar(day)},{"is_paused",paused},{"game_speed",speed},
            {"paused_by_popup",popup},{"clock_locked",locked},{"host_window_count",windowRead?Json(windows):Json(nullptr)},
            {"host_window_kind",windowRead&&attention?Json(attention):Json(nullptr)},
            {"host_windows_readable",windowRead}};
        if(paused){
            result["pause_reason"]=popup?(attention?"window":"popup"):"manual_or_native";
            const auto settings=Pointer(image+sdk::glob::CSettings_pInstance);
            std::uint8_t automatic{};
            if(popup&&settings&&Read(settings+sdk::ent::CSettings::auto_unpause,automatic)&&automatic<=1)
                result["may_resume_when_closed"]=automatic!=0;
        }
        return result;
    }
};
// Fastest can simulate several days between two safe frame callbacks.
// Use normal speed only for the final stretch of a bounded SP run.
constexpr Day NormalSpeed=3, InitialApproachDays=10;
bool CanSetSpeed(Address image){return Pointer(image+fn::CInGameIdler_SetGameSpeed)==0x83485708245C8948ULL;}
bool CanPause(Address image){return Pointer(image+fn::CInGameIdler_SetPaused)==0x83485710245C8948ULL;}
}

Json ClockState(Address image){
    ClockFrame now;
    if(!now.ReadFrame(image))return {{"clock_readable",false}};
    const auto windows=now.Windows(image);
    auto report=now.Report(image,windows);
    report["clock_readable"]=true;
    return report;
}
void Advance::End(){
    armed=false;
    operation.clear();
    client.reset();
}
Json Advance::Begin(Address image,const Json& params,std::uint64_t epoch,const std::string& id,
                    const Connection& writer,bool pending){
    if(armed)return Error("operation_pending","clock_run_in_progress");
    const bool relative=params.contains("days"),absolute=params.contains("until_date");
    if(!params.is_object()||params.value("action","")!="run_until"||(relative&&absolute)||
       params.size()!=1u+relative+absolute+params.contains("game_speed")+params.contains("max_seconds"))
        return Error("invalid_request","clock_run_fields_mismatch");
    auto positive=[&](const char* k,Day max){
        if(!params.contains(k))return true;
        const auto& v=params.at(k);
        return v.is_number_integer()&&v>=1&&v<=max;
    };
    if(!positive("days",MaxDay)||!positive("game_speed",5)||!positive("max_seconds",600))
        return Error("invalid_request","invalid_run_limit_or_speed");
    ClockFrame current;
    if(!Live(writer.get())||!current.ReadFrame(image)||!current.Windows(image))
        return Error("unavailable_action","host_clock_or_windows_unavailable");
    first=last=current.day;
    hasTarget=relative||absolute;
    if(absolute){
        const auto d=CalendarDay(params.at("until_date"));
        if(!d)return Error("invalid_request","invalid_game_date");
        target=*d;
    }else if(relative){
        const auto days=params.at("days").get<Day>();
        if(days>MaxDay-first)return Error("invalid_request","game_date_out_of_range");
        target=first+days;
    }
    const auto seconds=params.value("max_seconds",60u);
    Json receipt=current.Report(image,true);
    receipt.update({{"status","pending"},{"started_game_date",Calendar(first)},{"previous_paused",current.paused},
                    {"previous_speed",current.speed},{"max_seconds",seconds},{"days_passed",0},
                    {"until_date",hasTarget?Json(Calendar(target)):Json(nullptr)},{"completion_confirmed",false},
                    {"clock_run_active",false},{"submitted",false},{"do_not_retry",true}});
    if(pending||current.windows||current.popup||(hasTarget&&first>=target)){
        receipt.update({{"status","ok"},{"completion_confirmed",true},{"clock_unchanged",true},
            {"stopped_because",pending?"empire_decision":current.windows?"pending_events":current.popup?"popup":"date"},
            {"target_reached",hasTarget?Json(first>=target):Json(nullptr)},{"completion_basis","no_advance_needed"}});
        return receipt;
    }
    requestedSpeed=params.value("game_speed",current.speed);
    approachDays=InitialApproachDays;
    speed=hasTarget&&requestedSpeed>NormalSpeed&&target-first<=approachDays?NormalSpeed:requestedSpeed;
    receipt["requested_speed"]=requestedSpeed;
    if(speed!=requestedSpeed)receipt["approach_speed"]=speed;
    if(current.locked||!CanPause(image)||((speed!=current.speed||speed!=requestedSpeed)&&!CanSetSpeed(image)))
        return Error("unavailable_action",current.locked?"native_pause_lock":"host_clock_profile_unavailable");
    state=current.state;idler=current.idler;generation=epoch;
    const auto same=[&]{return Live(writer.get())&&LocalFrame(image,idler)&&ActiveIdler(image)==idler&&
                              state==Pointer(image+sdk::glob::g_CurrentGameState);};
    if(!same())return Error("not_bound","host_scope_changed");
    const auto uncertain=[&](const char* why){
        receipt.update({{"status","outcome_unknown"},{"submitted",nullptr},{"reason",why},
            {"is_paused",nullptr},{"game_speed",nullptr},{"completion_confirmed",false}});
        return receipt;
    };
    if(speed!=current.speed){
        if(!WriteSpeed(image,idler,static_cast<int>(speed-1)))return uncertain("native_speed_call_incomplete");
        ClockFrame observed;
        if(!same()||!observed.ReadFrame(image)||observed.speed!=speed||observed.paused!=current.paused||
           !observed.Windows(image)||observed.windows||observed.popup||observed.locked)
            return uncertain("speed_or_window_changed_before_unpause");
        receipt["speed_change_confirmed"]=true;
    }
    if(!same())return uncertain("host_changed_before_unpause");
    client=writer;operation=id;started=GetTickCount64();deadline=started+seconds*1000ull;
    armed=true;
    receipt.update({{"submitted",true},{"clock_run_active",true},{"game_speed",speed},{"is_paused",false}});
    if(current.paused){
        ClockFrame observed;
        if(!WritePause(image,idler,false)||!same()||!observed.ReadFrame(image)||observed.paused||observed.speed!=speed){
            // Do not repeat the start call. Only finish this same run.
            receipt=uncertain("unpause_not_confirmed");
            Sample(image,epoch,false,true,receipt);
            return receipt;
        }
        receipt["unpause_confirmed"]=true;
    }
    return receipt;
}

void Advance::Sample(Address image,std::uint64_t epoch,bool pending,bool interrupt,Json& receipt){
    if(!armed)return;
    const auto now=GetTickCount64();
    ClockFrame observed;
    const bool same=epoch==generation&&state==Pointer(image+sdk::glob::g_CurrentGameState)&&idler==ActiveIdler(image);
    if(!same||!observed.ReadFrame(image)||observed.idler!=idler||observed.state!=state){
        receipt.update({{"status","outcome_unknown"},{"stopped_because",same?"clock_unreadable":"left_game"},
            {"completion_confirmed",false},{"clock_run_active",false},{"is_paused",nullptr},
            {"do_not_retry",true},{"last_observed_game_date",Calendar(last)},{"game_date",nullptr}});
        End();return;
    }
    const bool windows=observed.Windows(image);
    const char* cause=interrupt?"interrupted":!Live(client.get())?"host_disconnected":
        observed.day<last?"date_rewound":pending?"empire_decision":!windows?"windows_unreadable":
        observed.windows?"event":observed.popup?"popup":observed.paused?"paused":
        observed.speed!=speed?"speed_changed":hasTarget&&observed.day>=target?"date":now>=deadline?"time_limit":nullptr;
    const bool changed=observed.day!=last;
    if(!cause&&hasTarget&&speed>NormalSpeed){
        approachDays=std::max(approachDays,2*(observed.day-last));
        if(target-observed.day<=approachDays){
            ClockFrame check;
            if(observed.locked||!CanSetSpeed(image)||!WriteSpeed(image,idler,NormalSpeed-1)||
               !check.ReadFrame(image)||check.idler!=idler||check.state!=state||check.speed!=NormalSpeed||
               check.day!=observed.day||check.paused||check.popup){
                cause="approach_speed_unconfirmed";
                receipt["reason"]=cause;
            }else{
                speed=NormalSpeed;
                receipt["game_speed"]=speed;
                receipt["approach_speed"]=speed;
                observed.speed=speed;
            }
        }
    }
    last=observed.day;
    if(!cause){
        if(changed){
            receipt["game_date"]=Calendar(last);
            receipt["days_passed"]=last-first;
        }
        return;
    }
    const bool alreadyPaused=observed.paused;
    bool paused=alreadyPaused;
    if(!alreadyPaused&&std::string_view(cause)!="date_rewound"&&
       CanPause(image)&&!observed.locked&&observed.state==Pointer(image+sdk::glob::g_CurrentGameState)&&
       idler==ActiveIdler(image)&&LocalFrame(image,idler)){
        // The final pause belongs to the original bounded operation. There
        // is no deferred unpause and no second attempt after uncertainty.
        ClockFrame after;
        receipt["pause_attempted"]=true;
        if(WritePause(image,idler,true)&&after.ReadFrame(image)&&after.state==state&&after.idler==idler&&after.paused){
            observed.paused=true;observed.popup=after.popup;paused=true;
            observed.speed=after.speed;observed.locked=after.locked;last=observed.day=after.day;
        }
    }
    if(hasTarget){
        receipt["target_exact"]=last==target;
        receipt["overshoot_days"]=last>target?last-target:0u;
    }
    // A manual speed change belongs to the user. Never reapply our setting over it.
    if(paused&&speed!=requestedSpeed&&observed.speed==speed&&!observed.locked&&
       std::string_view(cause)!="date_rewound"&&CanSetSpeed(image)){
        ClockFrame after;
        const bool restored=WriteSpeed(image,idler,static_cast<int>(requestedSpeed-1))&&
            after.ReadFrame(image)&&after.state==state&&after.idler==idler&&after.paused&&
            after.day==last&&after.speed==requestedSpeed;
        receipt["speed_restored"]=restored;
        if(restored)observed.speed=after.speed;
        else receipt["reason"]="restore_speed_unconfirmed";
    }
    receipt.update(observed.Report(image,windows));
    const bool complete=paused&&windows&&std::string_view(cause)!="date_rewound"&&!receipt.contains("reason");
    receipt.update({{"status",complete?"ok":"outcome_unknown"},{"stopped_because",cause},{"clock_run_active",false},
        {"days_passed",last>=first?Json(last-first):Json(nullptr)},{"elapsed_ms",now-started},
        {"target_reached",hasTarget?Json(last>=target):Json(nullptr)},{"already_paused_at_stop",alreadyPaused},
        {"pause_confirmed",paused},{"completion_confirmed",complete},{"do_not_retry",true}});
    if(complete)receipt["completion_basis"]="same_world_and_observed_pause";
    if(!paused){receipt["is_paused"]=nullptr;receipt["reason"]="pause_not_confirmed";}
    else if(!alreadyPaused)receipt["pause_reason"]="run_until";
    End();
}
