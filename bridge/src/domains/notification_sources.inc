// CAlertIconsWindow::Update at AB3D1E gets the *local* observed country.
// Its 74 slots (AB3DC9/ABBB06) therefore cannot stand in for another
// empire, even when a strategic Hold is active. Use that empire's own data.
Json EventFacts(const event_source::Row& event,bool candidate){
    Json row={{"event_instance_id",event.id},{"event_definition",event.key},{"event_definition_id",event.definition},
        {"timed",event.timed},{"special",event.special},{"pending_candidate",candidate},
        {"event_reference","current_receiver_primary"},{"review_method",candidate?"get_pending_events":"get_status"},
        {"subject_kind",event_source::SubjectKind(event.subject.kind)},{"subject_id",event.subject.id}};
    if(event.subject.fleet!=Invalid)row["subject_fleet_id"]=event.subject.fleet;
    if(event.timed)row["expiry_hours"]=event.date;
    if(event.dialog!=Invalid)row["dialog_option"]=event.dialog;
    return row;
}
void Decisions(const Frame& f,Source& out){
    const auto page=f.multiplayer?event_source::ReadMultiplayer(f.image,f.country):event_source::Read(f.image,f.country);
    if(!page)return out.unavailable("country_event_roster_unavailable");
    if(page->unresolvedSubjects)out.partial("primary_event_subject_unresolved");
    if(page->unaddressableOptions)out.partial("primary_event_option_capacity_exceeded");
    const auto add=[&](const auto& rows,bool candidate){
        for(const auto& [id,event]:rows){
            if(event.country!=f.country||id!=event.id||!id){out.partial("event_owner_or_id_unconfirmed");continue;}
            auto row=EventFacts(event,candidate);
            row["basis"]="open_player_country_event";
            out.add(f,"event",std::to_string(id),std::move(row));
        }
    };
    add(page->open,true);
    add(page->metadata,false);
}

// A historical CMessage may reference a now-closed instance. Only join
// a currently verified recipient row. Never infer an option token from it.
bool EventDetail(const Frame& f,Item& item,bool message){
    const auto at=item.row.find("event_instance_id");
    if(at==item.row.end())return message;
    const auto id=at->get<Id>();
    const auto observe=[&]{return f.multiplayer?event_source::ReadMultiplayer(f.image,f.country):
        event_source::Read(f.image,f.country);};
    const auto page=observe();
    if(!page){
        if(message)item.row["event_match"]="observation_unavailable";
        return message;
    }
    const bool candidate=page->open.contains(id);
    const auto& rows=candidate?page->open:page->metadata;
    const auto found=rows.find(id);
    if(found==rows.end()){
        if(message)item.row["event_match"]=page->unresolvedSubjects?"lookup_incomplete":"no_current_receiver_event";
        return message;
    }
    const auto& event=found->second;
    if(event.id!=id||event.country!=f.country||!event.primary)return false;
    auto facts=EventFacts(event,candidate);
    if(!message)for(const auto& [key,value]:facts.items()){
        if(!item.row.contains(key)||item.row.at(key)!=value)return false;
    }
    auto text=event_options::Header(f.image,event);
    if(candidate){
        if(!(f.multiplayer?event_source::MultiplayerRecheck(f.image,event):event_source::Recheck(f.image,event)))return false;
    }else{
        // Metadata can never satisfy Recheck, which is reserved for
        // actionable records. Check membership in the same lane instead.
        const auto check=observe();
        if(!check||!check->metadata.contains(id)||check->metadata.at(id)!=event)return false;
    }
    if(message)item.row.update(facts);
    item.row["event_text_available"]=text.is_object()&&
        (text.at("title").is_string()||text.at("description").is_string());
    if(text.is_object())item.row["event_text"]=std::move(text);
    return true;
}

void Incoming(const Frame& f,Source& out){
    const auto list=diplomatic_inbox::Attention(f.image,f.country,f.multiplayer);
    if(!list.is_object()||!list.contains("offers")||!list.at("offers").is_array())
        return out.unavailable("incoming_proposals_unavailable");
    if(!list.value("complete",false))out.partial("incoming_proposal_unresolved");
    for(auto row:list.at("offers")){
        if(row.at("recipient_id")!=f.country)return out.unavailable("proposal_recipient_changed");
        const auto id=row.at("proposal_id").get<std::string>();
        row.update({{"basis","native_diplomatic_inbox"},{"review_method","get_diplomatic_offers"}});
        const bool peace=row.contains("war_id");
        out.add(f,peace?"peace_offer":"proposal",id,std::move(row));
    }
}

// A joint declaration is addressed to the defender. Only the invited
// empire's own pending ballot belongs in its notifications.
void WarInvitations(const Frame& f,Source& out){
    for(Id offset=0;offset<MaxItems;){
        auto page=diplomatic_action::WarInvitationPage(f.image,f.game,f.country,offset,32,Json::object());
        if(!page.is_object()||!page.contains("rows")||!page.at("rows").is_array())
            return out.unavailable("war_invitation_roster_unavailable");
        if(!page.value("readback_complete",false))out.partial("war_invitation_unresolved");
        for(auto& row:page.at("rows")){
            if(!row.is_object()||row.at("voter_id")!=f.country)return out.unavailable("war_invitation_voter_changed");
            if(!row.value("can_vote",false))continue;
            const auto id=row.at("proposal_id").get<std::string>();
            row.update({{"basis","native_war_invitation"},{"review_method","get_diplomacy"},{"diplomatic_view","war_invitations"}});
            out.add(f,"war_invitation",id,std::move(row));
        }
        if(!page.contains("next_offset")||page.at("next_offset").is_null())return;
        if(!page.at("next_offset").is_number_integer()||
           page.at("next_offset").get<Id>()<=offset)break;
        offset=page.at("next_offset").get<Id>();
    }
    out.partial("war_invitation_page_limit");
}

void Research(const Frame& f,Source& out){
    constexpr std::array names{"physics","society","engineering"};
    const auto status=f.actor+ent::CCountry::tech_status;
    const auto invalid=Pointer(f.image+0x3358040);
    if(!invalid||Pointer(status+0x10)!=f.actor)return out.unavailable("research_owner_unavailable");
    for(Id i=0;i<names.size();++i){
        const auto queue=ReadResearchQueue(status,i,invalid);
        if(!queue){out.partial("research_queue_unresolved");continue;}
        // 8FC480 tests for a technology, while a special project can
        // independently occupy the same area's queue. Preserve that distinction.
        if(queue->technology)continue;
        const auto cards=Array(status+0x108+i*0x18,false,4096);
        if(!cards)out.partial("research_alternatives_unavailable");
        out.add(f,queue->count?"research_project_only":"research_idle",names[i],{{"area",names[i]},
            {"queue_count",queue->count},{"queue_empty",!queue->count},
            {"candidate_count",cards?Json(cards->count):Json(nullptr)},
            {"basis","no_technology_in_native_research_queue"},{"review_method","get_research"}});
    }
    if(Pointer(status+0x10)!=f.actor)out.unavailable("research_owner_changed");
}

// AB47CD..AB4846 tests a positive deadline in state zero and excludes
// projects already in any of the three research queues (8FFD70) and those
// with a blocking sibling. 8E6D5C's six-entry table marks 1, 2 and 4.
void Projects(const Frame& f,Source& out){
    namespace project=ent::CSpecialProjectInstance;
    if(Pointer(f.image+0xAB47E3)!=0x4800002990868B49ULL||
       Pointer(f.image+0x8E6CD6)!=0x45000006408B8B44ULL)return out.unavailable("timed_project_profile_unavailable");
    const auto at=f.actor+ent::CCountry::events+ent::CCountryEventManager::special_project;
    const auto projects=Array(at,true,4096);
    if(!projects)return out.unavailable("special_project_roster_unavailable");
    if(!projects->count)return;
    const auto status=f.actor+ent::CCountry::tech_status;
    if(!At(status+0x10,f.actor))return out.unavailable("project_queue_owner_unavailable");
    std::set<Id> queued;
    for(Id i=0;i<3;++i){
        const auto queue=status+0x48+i*0x18;
        const auto items=Array(queue,false,4096);
        if(!items)return out.unavailable("project_research_queue_unavailable");
        for(Id j=0;j<items->count;++j){
            Id projectId{};
            if(!engine::Read(items->data+j*0x28+ent::CTechQueueItem::special_project,projectId))
                return out.unavailable("project_research_queue_item_unavailable");
            if(projectId!=Invalid)queued.insert(projectId);
        }
        if(Array(queue,false,4096)!=items)return out.unavailable("project_research_queue_changed");
    }
    struct Pending {Address slot,instance,definition;Id id;std::int32_t left,group;};
    std::vector<Pending> pending;
    std::set<std::int32_t> blocked;
    std::set<Id> seen;
    for(Id index=0;index<projects->count;++index){
        const auto slot=projects->data+sizeof(Address)*index,instance=Pointer(slot);
        const auto definition=instance?Pointer(instance+project::special_project):0;
        Id id{},state{},owner{};
        std::int32_t left{},group{};
        if(!instance||!engine::Read(instance+0x18,owner)||owner!=f.country||!definition||
           !engine::Read(instance+project::id,id)||id==Invalid||!seen.insert(id).second||
           !engine::Read(instance+project::status,state)||state>5||!engine::Read(instance+project::days_left,left)||
           !engine::Read(definition+0x640,group))return out.unavailable("project_exclusion_unresolved");
        if((state==1||state==2||state==4)&&group>=0)blocked.insert(group);
        if(state==0&&left>0&&!queued.contains(id))pending.push_back({slot,instance,definition,id,left,group});
    }
    for(const auto& p:pending){
        if(blocked.contains(p.group))continue;
        const auto key=engine::DefinitionKey(p.definition);
        if(Pointer(p.slot)!=p.instance||!At(p.instance+project::id,p.id)||!At(p.instance+project::status,Id{})||
           !At(p.instance+project::special_project,p.definition)||!At(p.instance+project::days_left,p.left))
            return out.unavailable("project_changed_during_read");
        out.add(f,"timed_project",std::to_string(p.id),{{"project_id",p.id},{"project_status_raw",0},
            {"project_key",key.empty()?Json(nullptr):Json(key)},{"days_left",p.left},
            {"basis","unstarted_unqueued_timed_project"},{"native_alert_key","alert_timed_project"},
            {"review_method","get_situations"}},p.instance);
    }
    if(Array(at,true,4096)!=projects||!At(status+0x10,f.actor))out.unavailable("project_roster_changed");
}

// AB5F6D skips attackers. For an eligible attacker on a defensive war,
// AB6025..AB608C compares the native fixed-point ratio against 0x30000
// in units of 0x8000. Return only the resulting alert, never the opponent's
// raw strength. Participants come from wars::Read's contact-filtered list.
int WarWarning(Address image,Address actor,Address attacker) noexcept{
    if(Pointer(image+0xAB6025)!=0x088B48FFD45F36E8ULL||Pointer(image+0xAB6085)!=0x7D00030000F88149ULL||
       Pointer(image+0x7FBF60)!=0x4856415756535540ULL)return -1;
    const auto type=Pointer(attacker+ent::CCountry::type);
    std::uint64_t flags{};
    if(!type||!engine::Read(type+0x80,flags))return -1;
    if((flags&0x500)!=0x100)return 0;
    std::int64_t ratio{};
    __try{
        using Rating=std::int64_t*(*)(Address,std::int64_t*,Address,void*);
        if(reinterpret_cast<Rating>(image+0x7FBF60)(attacker,&ratio,actor,nullptr)!=&ratio||ratio<0)return -1;
        return ratio>=600000?1:0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
void Wars(const Frame& f,Source& out){
    const auto page=wars::Read(f.image,f.actor,f.country);
    if(!page.is_object()||!page.value("wars_available",false))return out.unavailable("war_participation_unavailable");
    if(page.at("wars").empty())return;
    std::int64_t threshold{};
    const bool loaded=Pointer(f.image+0x7D65C9)==0x0F02BC1128053B48ULL&&engine::Read(f.image+0x33976F8,threshold);
    if(!loaded)out.partial("war_exhaustion_threshold_unavailable");
    std::int32_t occupied{};
    if(Pointer(f.image+0xAB6158)!=0x7E000033E4AE3945ULL||
       !engine::Read(f.actor+ent::CCountry::full_occupation_months,occupied))out.partial("occupation_clock_unknown");
    else if(occupied>0)out.add(f,"full_occupation","country",{{"occupation_months",occupied},
        {"basis","native_full_occupation_clock_running"},{"native_alert_key","alert_full_occupation"},
        {"review_method","get_wars"}});
    for(const auto& war:page.at("wars")){
        const bool attack=war.at("our_side")=="attacker";
        const auto& own=war.at(attack?"attacker_war_exhaustion_raw":"defender_war_exhaustion_raw");
        const auto& other=war.at(attack?"defender_war_exhaustion_raw":"attacker_war_exhaustion_raw");
        if(own.is_null()||other.is_null())out.partial("war_exhaustion_unavailable");
        const auto id=war.at("war_id").get<Id>();
        out.add(f,"active_war",std::to_string(id),{{"war_id",id},{"our_side",war.at("our_side")},
            {"start_day",war.at("start_day")},{"our_principal",war.at("our_principal")},
            {"our_exhaustion_raw",own},{"opposing_exhaustion_raw",other},
            {"basis","current_war_participation"},{"review_method","get_wars"}});
        if(loaded&&own.is_number_integer()&&own.get<std::int64_t>()>=threshold)
            out.add(f,"high_war_exhaustion",std::to_string(id),{{"war_id",id},{"our_side",war.at("our_side")},
                {"our_exhaustion_raw",own},{"threshold_raw",threshold},{"review_method","get_wars"},
                {"basis","own_side_at_loaded_exhaustion_threshold"},{"native_alert_key","alert_high_war_exhaustion"}});
        if(attack)continue;
        if(war.at("our_principal")==true&&war.at("defender_war_goal_set").is_null())
            out.partial("defender_war_goal_unknown");
        if(war.at("our_principal")==true&&war.at("defender_war_goal_set")==false)
            out.add(f,"defender_goal_missing",std::to_string(id),{{"war_id",id},{"defender_goal_query",war.at("defender_goal_query")},
                {"basis","defending_principal_has_no_assigned_goal"},{"native_alert_key","alert_set_war_goal"},
                {"review_method","get_wars"}});
        for(const auto& entry:war.at("attackers")){
            const auto known=entry.get<Id>();
            const auto enemy=engine::Resolve(f.image,sdk::db::CCountry,rt::CCountry_id,known);
            const auto warning=enemy?WarWarning(f.image,f.actor,enemy):-1;
            if(warning<0){out.partial("defensive_war_warning_unknown");continue;}
            if(!warning)continue;
            out.add(f,"defensive_war_warning",std::to_string(id),{{"war_id",id},{"review_method","get_wars"},
                {"basis","native_defensive_war_warning_for_known_combatant"},{"native_alert_key","alert_hopeless_war"}});
            break;
        }
    }
    if(loaded&&!At(f.image+0x33976F8,threshold))out.unavailable("war_exhaustion_threshold_changed");
}

void Leaders(const Frame& f,Source& out){
    namespace leader=ent::CLeader;
    const auto at=f.actor+ent::CCountry::owned_leaders;
    const auto list=Array(at,false,8192);
    Id ruler{};
    if(!list||!engine::Read(f.actor+ent::CCountry::ruler,ruler))return out.unavailable("leader_roster_unavailable");
    for(Id index=0;index<list->count;++index){
        Id id{};
        const auto slot=list->data+index*sizeof(Id);
        if(!engine::Read(slot,id)||id==Invalid){out.partial("leader_id_unavailable");continue;}
        const auto object=engine::Resolve(f.image,sdk::db::CLeader,rt::CLeader_id,id);
        if(!object||!At(object+leader::country,f.country)){out.partial("leader_owner_unconfirmed");continue;}
        std::uint8_t post{},seat{};
        std::int32_t points{};
        const bool located=engine::Read(object+leader::location,post)&&engine::Read(object+leader::council_location,seat);
        const bool traits=engine::Read(object+leader::available_trait_selections,points)&&points>=0;
        if(!located||!traits)out.partial("leader_state_unreadable");
        const auto cls=engine::DefinitionKey(Pointer(object+leader::class_));
        if(!At(slot,id)||!At(object+leader::country,f.country)||!At(object+rt::CLeader_id,id))
            return out.unavailable("leader_changed_during_read");
        if(located&&post==0&&seat==0&&id!=ruler)
            out.add(f,"leader_unassigned",std::to_string(id),{{"leader_id",id},{"class_key",cls},
                {"basis","owned_non_ruler_without_field_or_council_post"},{"review_method","get_leaders"}});
        if(traits&&points)
            out.add(f,"leader_trait_points",std::to_string(id),{{"leader_id",id},{"class_key",cls},
                {"available_trait_selections",points},{"basis","native_unspent_trait_points"},{"review_method","get_leaders"}});
    }
    if(Array(at,false,8192)!=list||!At(f.actor+ent::CCountry::ruler,ruler))out.unavailable("leader_roster_changed");
}

// The shortage check is stricter than negative monthly income. When a
// resource carries a situation definition it consults the current country's
// event manager instead. AB59D8 passes true, selecting both paths in 822F40.
int ResourceShortage(Address image,Address actor,Address definition) noexcept{
    if(Pointer(image+0xAB59D8)!=0x0FC084FFD6D563E8ULL||Pointer(image+0x822F40)!=0x6C894818245C8948ULL||
       Pointer(image+0x822FAA)!=0x48000029308B8D48ULL)return -1;
    __try{return reinterpret_cast<bool(*)(Address,Address,bool)>(image+0x822F40)(actor,definition,true)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
void Resources(const Frame& f,Source& out){
    const auto db=Pointer(f.image+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto definitions=db?Pointer(db+rt::TGameDatabase_items):0;
    Id count{};
    if(!definitions||!engine::Read(db+rt::TGameDatabase_count,count)||!count||count>4096)
        return out.unavailable("resource_database_unavailable");
    Id rules{};
    const bool rulesRead=Pointer(f.image+0xAB5967)==0x4100002F30AE8B45ULL&&engine::Read(f.actor+0x2F30,rules);
    if(!rulesRead)out.partial("resource_shortage_rule_unknown");
    const auto ignore1=Pointer(db+0x98),ignore2=Pointer(db+0xB0);
    Id offset{};
    do{
        const auto page=QueryEconomyResearch(f.image,f.actor,f.country,"get_economy",offset,64,true);
        if(!page.is_object()||page.at("country_id")!=f.country||page.at("game_hours")!=f.hours)
            return out.unavailable("resource_tables_changed_or_unavailable");
        if(!page.value("resource_rows_complete",false))out.partial("resource_definitions_incomplete");
        if(page.at("page").at("total_entries")!=count)return out.unavailable("resource_count_changed");
        Id index=offset;
        for(const auto& row:page.at("resources")){
            const auto& net=row.at("monthly_net");
            const auto& maximum=row.at("stockpile_max");
            if(!net.is_number())out.partial("resource_monthly_net_unreadable");
            const bool shortfall=net.is_number()&&net<0;
            if(row.at("storage_limited").is_null()||
               (row.at("storage_limited")==true&&(!row.contains("capped")||!maximum.is_number())))
                out.partial("resource_capacity_unavailable");
            const bool capped=maximum.is_number()&&maximum>0&&row.value("capped",false);
            const auto key=row.at("resource_key").get<std::string>();
            if(key.empty()){out.partial("resource_key_unavailable");continue;}
            // Resolve skipped or malformed definition slots before making
            // the stable id. Mod keys need not be short ASCII tokens.
            for(;index<count&&index<offset+64;++index){
                const auto object=Pointer(definitions+sizeof(Address)*index);
                if(object&&At(object+8,index)&&engine::DefinitionKey(object)==key)break;
            }
            if(index>=count||index>=offset+64)return out.unavailable("resource_identity_changed");
            const auto definition=Pointer(definitions+sizeof(Address)*index);
            if(!definition||!At(definition+8,index))return out.unavailable("resource_definition_changed");
            const bool exempt=(rules&0x800u)&&(definition==ignore1||definition==ignore2);
            const int shortage=!rulesRead?-1:exempt?0:ResourceShortage(f.image,f.actor,definition);
            if(shortage<0)out.partial("resource_shortage_check_unavailable");
            const auto id=std::to_string(index++);
            if(!shortfall&&!capped&&shortage<=0)continue;
            Json facts={{"resource_key",key},{"stockpile_raw",row.at("stockpile_raw")},
                {"stockpile_max_raw",row.at("stockpile_max_raw")},{"monthly_net",net},
                {"review_method","get_economy"},{"basis","native_stockpile_and_monthly_balance"}};
            if(shortage>0){
                auto warning=facts;
                warning.update({{"native_alert_key","alert_resource_shortage"},{"basis","native_country_shortage_condition"}});
                out.add(f,"resource_shortage",id,std::move(warning));
            }
            if(shortfall)out.add(f,"monthly_deficit",id,facts);
            if(capped){
                // AB5819..AB5835 suppresses a cap banner when the current
                // monthly balance is negative. Preserve the stockpile fact.
                if(net.is_number()&&!shortfall&&At(definition+0x71,std::uint8_t{}))
                    facts["native_alert_key"]="alert_capped_resources";
                out.add(f,"resource_capped",id,std::move(facts));
            }
        }
        const auto& next=page.at("page").at("next_offset");
        if(next.is_null())break;
        if(!next.is_number_unsigned()||next<=offset||next>=4096){out.partial("resource_scan_limit");break;}
        offset=next.get<Id>();
    }while(true);
    if(Pointer(f.image+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance)!=db||
       !At(db+rt::TGameDatabase_items,definitions)||!At(db+rt::TGameDatabase_count,count)||
       (rulesRead&&!At(f.actor+0x2F30,rules)))
        out.unavailable("resource_database_changed");
}

void Fleets(const Frame& f,Source& out){
    namespace fields=ent::CCountryFleetsManager_SOwnedFleetEntry;
    const auto at=f.actor+ent::CCountryFleetsManager::owned_fleets;
    // The fleet manager and CFleet::ships symbols identify the data slot,
    // unlike CCountry::owned_leaders, which identifies the array header.
    const auto list=Array(at,true,16384);
    if(!list)return out.unavailable("fleet_roster_unavailable");
    for(Id index=0;index<list->count;++index){
        const auto slot=list->data+index*0x20+fields::fleet;
        Id id{},owner{},controller{};
        if(!engine::Read(slot,id)||id==Invalid){out.partial("fleet_id_unavailable");continue;}
        const auto fleet=engine::Resolve(f.image,sdk::db::CFleet,rt::CFleet_id,id);
        if(!fleet||!engine::Read(fleet+0x448,controller)||!engine::Read(fleet+0x44C,owner)){
            out.partial("fleet_owner_unavailable");continue;
        }
        if(owner!=f.country||controller!=f.country)continue;
        const auto ships=Array(fleet+ent::CFleet::ships,true);
        if(!ships){out.partial("fleet_members_unavailable");continue;}
        if(!ships->count)continue;
        const auto combat=military::InCombat(fleet);
        const auto missing=military::ReadAbsence(fleet);
        if(!combat||!missing)out.partial("fleet_state_unavailable");
        if(!At(slot,id)||!authority::OwnFleet(f.image,f.country,id))return out.unavailable("fleet_changed_during_read");
        if(combat&&*combat)
            out.add(f,"fleet_combat",std::to_string(id),{{"fleet_id",id},{"in_combat",true},
                {"basis","native_fleet_combatants"},{"review_method","get_fleets"}});
        if(missing&&missing->active){
            Json state={{"fleet_id",id},{"mia_type",missing->type},
                {"return_date",missing->scheduled()?Json(missing->date()):Json(nullptr)},
                {"basis","native_fleet_mia_flag"},{"review_method","get_fleets"}};
            // 14DC297..14DC358, jump table 14DC3B8. Branches for foreign
            // fleets decloaked by the observer use a different roster.
            constexpr std::array keys{"alert_mia","alert_mia","alert_mia_reinforce","alert_mia",
                "alert_mia_forced_to_decloak","","alert_mia_phase_out_fleet","alert_mia_fleet_eaten","alert_mia_ship_stolen"};
            if(missing->type<keys.size()&&keys[missing->type][0])state["native_alert_key"]=keys[missing->type];
            out.add(f,"fleet_missing",std::to_string(id),std::move(state));
        }
        std::uint8_t decloaked{};
        if(Pointer(f.image+0x14DC2F7)!=0x7400000012E0BB80ULL||
           !engine::Read(fleet+0x12E0,decloaked)||decloaked>1)out.partial("fleet_decloak_state_unknown");
        else if(decloaked&&missing&&(!missing->active||missing->type!=4))
            out.add(f,"forced_decloak",std::to_string(id),{{"fleet_id",id},{"native_alert_key","alert_forced_to_decloak"},
                {"basis","owned_fleet_native_forced_decloak_flag"},{"review_method","get_fleets"}});
    }
    if(Array(at,true,16384)!=list)out.unavailable("fleet_roster_changed");
}

// Both alert paths (AB6CBD and AB7301) use the country event manager's
// own roster. The blocking flag at +54 and the policy lock at +661 have
// different meanings. Reconstruct them independently.
void Situations(const Frame& f,Source& out){
    namespace situation=ent::CSituation;
    const auto roster=f.actor+ent::CCountry::events+0x48;
    if(Pointer(f.image+0xAB7301)!=0x49000029789E8B49ULL||
       Pointer(f.image+0xAB7362)!=0x8D482A7454683944ULL||
       Pointer(f.image+0xAB6D1F)!=0x750100000C50B883ULL)
        return out.unavailable("country_situation_profile_unavailable");
    const auto list=Array(roster,true);
    if(!list)return out.unavailable("country_situation_roster_unavailable");
    for(Id index=0;index<list->count;++index){
        const auto slot=list->data+sizeof(Id)*index;
        Id id{};
        if(!engine::Read(slot,id)||id==Invalid){out.partial("situation_id_unreadable");continue;}
        const auto object=engine::Resolve(f.image,sdk::db::CSituation,rt::CSituation_id,id);
        std::uint8_t killed{},locked{};
        std::int32_t stage{},blocked{},classification{};
        if(!object||!At(object+situation::country,f.country)||!engine::Read(object+situation::killed,killed)||killed>1){
            out.partial("situation_owner_unconfirmed");continue;
        }
        if(killed)continue;
        const auto type=Pointer(object+situation::type);
        if(!type||!engine::Read(object+situation::stage,stage)||!engine::Read(object+situation::locked,locked)||locked>1||
           !engine::Read(object+0x54,blocked)||!engine::Read(type+0xC50,classification)){
            out.partial("situation_stage_unavailable");continue;
        }
        const auto key=engine::DefinitionKey(type);
        if(!At(slot,id)||!At(object+situation::country,f.country)||!At(object+rt::CSituation_id,id)||
           !At(object+situation::type,type))return out.unavailable("situation_changed_during_read");
        const auto current=Pointer(object+situation::approach);
        const auto approach=current?engine::String(current+0x18):std::string{};
        Json facts={{"situation_id",id},{"stage",stage},{"locked",locked!=0},
            {"imminent",classification==1},{"blocked",blocked!=0},{"situation_key",key},
            {"basis","active_country_situation"},{"review_method","get_situations"}};
        if(!approach.empty()&&approach.size()<=256)facts["approach_key"]=approach;
        out.add(f,"situation",std::to_string(id),std::move(facts));
    }
    if(Array(roster,true)!=list)out.unavailable("situation_roster_changed");
}

// AB6524..AB65C5 consumes full first-contact refs belonging to this
// country. +30 (the other empire) is deliberately never dereferenced or
// returned. A contact event must not defeat the game's first-contact fog.
void FirstContacts(const Frame& f,Source& out){
    namespace contact=ent::CFirstContact;
    if(Pointer(f.image+0xAB6524)!=0x4D00003A748E8B45ULL||
       Pointer(f.image+0xAB6577)!=0x74C084FFF3C184E8ULL)
        return out.unavailable("first_contact_profile_unavailable");
    const auto roster=f.actor+ent::CCountry::first_contact;
    const auto list=Array(roster);
    if(!list)return out.unavailable("first_contact_roster_unavailable");
    for(Id i=0;i<list->count;++i){
        const auto slot=list->data+sizeof(Id)*i;
        Id id{},leader{};
        if(!engine::Read(slot,id)||id==Invalid){out.partial("first_contact_id_unavailable");continue;}
        const auto object=engine::Resolve(f.image,sdk::db::CFirstContact,rt::CFirstContact_id,id);
        std::uint8_t status{};
        if(!object||!At(object+contact::owner,f.country)||!engine::Read(object+contact::status,status)){
            out.partial("first_contact_owner_unconfirmed");continue;
        }
        if(status==2||status==3)continue;
        const auto ready=Predicate<0x9F2700,0x3879834828EC8348ULL>(f.image,object);
        if(ready<0){out.partial("first_contact_event_state_unknown");continue;}
        if(!ready)continue;
        Json fact={{"first_contact_id",id},{"contact_status_raw",status},
            {"basis","owned_first_contact_has_pending_stage_event"},
            {"native_alert_key","alert_first_contact_stage_done"},{"review_method","get_diplomacy"},{"first_contacts",true}};
        if(engine::Read(object+contact::leader,leader)&&leader!=Invalid){
            const auto envoy=engine::Resolve(f.image,sdk::db::CLeader,rt::CLeader_id,leader);
            if(envoy&&At(envoy+ent::CLeader::country,f.country))fact["leader_id"]=leader;
        }
        std::int32_t clues{},difficulty{};
        if(engine::Read(object+contact::clues,clues))fact["clues"]=clues;
        if(engine::Read(object+contact::difficulty,difficulty))fact["difficulty"]=difficulty;
        if(!At(slot,id)||!At(object+rt::CFirstContact_id,id)||!At(object+contact::owner,f.country)||
           !At(object+contact::status,status))return out.unavailable("first_contact_changed_during_read");
        out.add(f,"first_contact_stage_done",std::to_string(id),std::move(fact));
    }
    if(Array(roster)!=list)out.unavailable("first_contact_roster_changed");
}

void SiteEvents(const Frame& f,Source& out){
    const auto view=archaeology::Attention(f.image,f.country);
    if(!view.is_object()||view.at("country_id")!=f.country||!view.at("pending").is_array())
        return out.unavailable("archaeology_event_observation_interrupted");
    if(!view.value("complete",false))out.partial("archaeology_event_visibility_incomplete");
    for(auto row:view.at("pending")){
        const auto site=row.at("site_id").get<Id>(),event=row.at("event_instance_id").get<Id>();
        row.update({{"basis","visible_site_matched_open_country_event"},{"native_alert_key","alert_site_event"},
            {"archaeological_sites",true},{"review_method","get_situations"}});
        out.add(f,"site_event",std::to_string(site)+"-"+std::to_string(event),std::move(row));
    }
}

void Intelligence(const Frame& f,Source& out){
    const auto view=upstream_read::SpyAttention(f.image,f.actor,f.country);
    if(!view.is_object()||view.at("country_id")!=f.country||!view.at("attention").is_array())
        return out.unavailable("network_alert_observation_unavailable");
    if(!view.value("complete",false))out.partial("network_or_operation_reference_unresolved");
    for(auto row:view.at("attention")){
        const auto type=row.at("type").get<std::string>();
        auto key=std::to_string(row.at("network_id").get<Id>());
        if(type=="espionage_event"){
            key+="-"+std::to_string(row.at("spy_operation_id").get<Id>())+"-"+std::to_string(row.at("history_index").get<Id>());
            row.update({{"basis","owned_operation_unexpired_scope"},{"native_alert_key","alert_espionage_event"}});
        }else if(type=="network_lacking_power"){
            row.update({{"basis","owned_network_negative_power_with_active_operations"},
                {"native_alert_key","alert_spynetwork_lacking_power"}});
        }else {out.partial("unknown_network_alert");continue;}
        row.update({{"review_method","get_diplomacy"},{"spy_networks",true}});
        out.add(f,type,key,std::move(row));
    }
}

void EventLog(const Frame& f,Source& out){
    auto data=event_chains::Attention(f.image,f.country);
    if(!data.is_object())return out.unavailable("situation_log_roster_unavailable");
    if(!data.value("complete",false))out.partial("situation_log_link_or_counter_unavailable");
    for(auto& row:data.at("rows")){
        const auto kind=row.value("kind","");
        auto token=row.value("entry_token","");
        if(!token.starts_with(kind+"-")){out.partial("event_entry_token_unavailable");continue;}
        out.add(f,kind,token.substr(kind.size()+1),std::move(row));
    }
}

struct Lane {
    const char* name;
    const char* kind;
    void (*sample)(const Frame&,Source&);
    unsigned sampleEveryMs{0};
};
constexpr Lane Lanes[]={
    {"receiver_messages","notification",MessagesFor},
    {"country_events","notification",Decisions},
    {"incoming_offers","notification",Incoming},
    {"war_invitations","notification",WarInvitations,3000},
    {"situation_log","notification",EventLog,3000},
    {"research_queues","alert",Research},
    {"special_projects","alert",Projects},
    {"owned_fleets","alert",Fleets},
    {"detected_fleets","alert",Detected,3000},
    {"fauna_bombardment","alert",Fauna,6000},
    {"colony_stability","alert",Stability,6000},
    {"population_warnings","alert",PopulationWarnings,9000},
    {"species_modification","alert",SpeciesModifications,15000},
    {"research_traditions","alert",Traditions,6000},
    {"ground_battles","alert",LandBattles},
    {"war_participation","alert",Wars},
    {"leader_assignments","alert",Leaders},
    {"council_positions","alert",Council,6000},
    {"first_contact_events","alert",FirstContacts},
    {"archaeological_site_events","alert",SiteEvents,4500},
    {"astral_rift_events","alert",AstralRifts,6000},
    {"owned_spy_networks","alert",Intelligence,6000},
    {"rival_intel","alert",FallingIntel,9000},
    {"war_warnings","alert",WarIntel,4500},
    {"resource_balances","alert",Resources,9000},
    {"owned_relics","alert",Relics,9000},
    {"galactic_community","alert",Community,9000},
    {"current_federation","alert",Federation,9000},
    {"country_cycles","alert",Cycles,9000},
    {"country_ideology","alert",IdeologyEvents,6000},
    {"shroud_access","alert",ShroudAccess,9000},
    {"discovery_actions","alert",Discoveries,12000},
    {"reported_system_threats","alert",Threats,6000},
    {"country_situations","alert",Situations},
    {"monthly_market_orders","alert",MonthlyTrade,9000},
    {"installed_civics","alert",Civics,9000}
};

Source Scan(const Frame& f,const Lane& lane){
    Source source(lane.name,lane.kind);
    try{lane.sample(f,source);}
    catch(...){source.unavailable("native_projection_unreadable");}
    return source;
}
