namespace {
int SlotLimit(Ptr image,Ptr ideology) noexcept{
    if(!ideology||Pointer(image+0x947D50)!=0x4802A12491158B48ULL||
       Pointer(image+0x947E1D)!=0xCCC302A12A490503ULL)return -1;
    __try{return reinterpret_cast<int(*)(Ptr)>(image+0x947D50)(ideology);}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
template<Ptr RVA,Ptr signature,class... Args>
int Test(Ptr b,Args... args) noexcept{
    if(Pointer(b+RVA)!=signature)return -1;
    __try{return reinterpret_cast<bool(*)(Args...)>(b+RVA)(args...)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
int DeclineState(Ptr image,Ptr module) noexcept{
    if(Pointer(image+0x69CE10)!=0x4800000120818B48ULL)return -1;
    __try{return reinterpret_cast<std::uint8_t(*)(Ptr)>(image+0x69CE10)(module);}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
bool Advocate(Ptr image,Ptr module,Id* id) noexcept{
    if(Pointer(image+0x69DE00)!=0x8B4420EC83485340ULL)return false;
    __try{return reinterpret_cast<Id*(*)(Ptr,Id*)>(image+0x69DE00)(module,id)==id;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool AdoptedBy(Ptr image,Ptr country,Id* id) noexcept{
    if(Pointer(image+0x817DF0)!=0x83485708245C8948ULL)return false;
    __try{return reinterpret_cast<Id*(*)(Ptr,Id*)>(image+0x817DF0)(country,id)==id;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void Localized(Ptr b,J& row,const std::string& key,bool detail){
    if(key.empty()||key.size()>256)return;
    for(const auto& name:{key,key+"_name"}){
        const auto label=engine::Localize(b,name);
        if(!label.empty()&&label!=name){row["name"]=label;break;}
    }
    if(detail){
        const auto text=engine::Localize(b,key+"_desc");
        if(!text.empty()&&text!=key+"_desc")row["description"]=text;
    }
}
J BaseView(Ptr image,Id country,const std::string& view){
    return {{"country_id",country},{"empire_choices",view},{"available",true},{"readback_complete",true},
        {"options",J::array()},{"next_offset",nullptr},{"world_bound",Pointer(image+sdk::glob::g_CurrentGameState)!=0}};
}
void Incomplete(J& page,const char* reason){
    page["readback_complete"]=false;
    if(!page.contains("reason"))page["reason"]=reason;
}
void SubjectTerms(const Context& c,J& result){
    // 4.6.2 AB77ED..AB7ADD tests the current subject's own agreement,
    // including the no-ideology adoption prompt. The overlord's ideology
    // is shown only if also present in the subject's visible collection.
    Id lord{};
    if(!Read(c.actor+fields::CCountry::overlord,lord))return Incomplete(result,"overlord_identity_unknown");
    if(lord==InvalidId)return;
    const auto other=engine::Resolve(c.image,sdk::db::CCountry,rt::CCountry_id,lord);
    const auto controller=Pointer(c.world+0x750);
    if(!other||other==c.actor||!controller||Pointer(c.image+0xAB7868)!=0xD8B60FFFFB0553E8ULL||
       Pointer(c.image+0xAB799B)!=0x74C084FFFB0420E8ULL||Pointer(c.image+0xAB7AC9)!=0x74C084FFFB02F2E8ULL)
        return Incomplete(result,"ideology_agreement_profile_unavailable");
    auto add=[&](const char* type,const char* key,Id target){
        result["rows"].push_back({{"type",type},{"native_alert_key",key},{"ideology_id",target},
            {"target_country_id",lord},{"empire_choices","ideology"},{"review_method","get_government"},
            {"basis","country_subject_agreement"}});
    };
    const auto agreement=controller+0x9C0;
    if(c.ideology){
        const auto banned=Test<0xA67DC0,0x74894818245C8948ULL>(c.image,agreement,c.actor,Id{});
        if(banned<0)Incomplete(result,"ideology_ban_term_unknown");
        if(banned==1)add("ideological_ban","alert_ideological_ban",c.id);
    }
    const auto unified=Test<0xA67DC0,0x74894818245C8948ULL>(c.image,agreement,c.actor,Id{1});
    if(unified<0)return Incomplete(result,"unified_ideology_term_unknown");
    if(!unified)return;
    Id required{};
    if(!AdoptedBy(c.image,other,&required)||!At(c.actor+fields::CCountry::overlord,lord)||
       !At(other+rt::CCountry_id,lord))return Incomplete(result,"unified_ideology_target_unavailable");
    if(required==InvalidId||required==c.id)return;
    if(!VisibleTarget(c,required))return Incomplete(result,"unified_ideology_not_in_known_roster");
    if(c.ideology)add("overlord_ideology_abandonment","alert_overlord_ideology_abandonment",c.id);
    else add("overlord_ideology_adoption","alert_overlord_ideology_adoption",required);
}
J Row(const Context& c,Action kind,Witness& w,bool submission,bool details){
    J row=Arguments(kind,w);row.erase("commit");
    row["native_valid"]=nullptr;
    Command command{c.image,kind};
    if(!command.build(c.country,w)){row["reason"]="empire_choice_command_unavailable";return row;}
    const auto allowed=command.check();
    if(allowed<0){row["reason"]="empire_choice_validation_unknown";return row;}
    row["native_valid"]=allowed!=0;
    if(!allowed){
        row["reason"]="native_empire_choice_rejected";
        if(details)Explain(command,row);
    }else if(submission)row["arguments"]=Arguments(kind,w);
    if(kind!=Action::Delve&&kind!=Action::Cancel)row["cost_raw"]=Price(c.image,kind,w);
    if(!w.key.empty())Localized(c.image,row,w.key,details);
    return row;
}
Witness Target(const Context& c){
    Witness w;
    w.world=c.world;w.hours=c.hours;w.actor=c.actor;w.module=c.module;w.object=c.ideology;w.ideology=c.id;
    return w;
}

void TenetPage(const Context& c,J& page,const J& params,Id offset,Id limit,bool submit){
    if(!At(c.ideology+0x24,c.country)){
        // The ideology is visible through our own membership. Its
        // custodian's pending, privately drawn options are not.
        page["custodian"]=false;
        page["reason"]="not_tenet_custodian";
        return;
    }
    Selection state;
    Catalogue db;
    if(!state.open(c)||!db.open(c.image,TenetTypes)){
        page["available"]=false;return Incomplete(page,"tenet_selection_unreadable");
    }
    const auto cap=SlotLimit(c.image,c.ideology);
    if(cap<0||cap>static_cast<int>(MaxSlots)){
        page["available"]=false;return Incomplete(page,"tenet_slot_limit_unavailable");
    }
    page.update({{"custodian",true},{"active_count",state.active.count},{"unlocked_slots",state.unlocked},
        {"slot_limit",cap},{"tenet_level_limit",state.ceiling}});
    const auto wanted=params.value("tenet_key","");
    Id index{};
    auto& options=page["options"];
    auto take=[&](){
        if(index<offset){++index;return false;}
        if(options.size()>=limit){page["next_offset"]=index;return false;}
        ++index;
        return true;
    };
    const auto slots=std::max(state.active.count,std::min({state.unlocked,static_cast<Id>(cap),state.active.count+1}));
    for(Id slot=0;slot<slots&&page["next_offset"].is_null();++slot){
        if(slot<state.active.count){
            Id id=InvalidId;
            const auto key=db.name(state.installed(c,slot,id));
            if(key.empty())Incomplete(page,"installed_tenet_unreadable");
            else if((wanted.empty()||wanted==key)&&take()){
                J installed={{"tenet_key",key},{"tenet_slot",slot},{"tenet_index",state.tier(slot)},
                    {"ideology_id",c.id},{"installed_tenet_id",id},{"installed",true}};
                Localized(c.image,installed,key,!wanted.empty());
                options.push_back(std::move(installed));
            }
        }
        if(slot>=state.unlocked||slot>=static_cast<Id>(cap)||!page["next_offset"].is_null())continue;
        auto w=Target(c);
        w.slot=slot;w.tier=state.tier(slot);w.activeCount=state.active.count;
        if(!state.offered(slot,db,w.offered,w.counter)){Incomplete(page,"tenet_draw_unreadable");continue;}
        if(wanted.empty()&&take()){
            w.initial=w.offered.empty();
            auto reroll=Row(c,Action::Reroll,w,submit,true);
            reroll["reroll_count"]=w.counter;
            reroll["offered_count"]=w.offered.size();
            if(reroll.at("native_valid").is_null())Incomplete(page,"tenet_draw_validation_unknown");
            options.push_back(std::move(reroll));
        }
        if(!page["next_offset"].is_null())break;
        w.initial=false;
        for(const auto& value:w.offered){
            w.key=value.get<std::string>();
            if(!wanted.empty()&&w.key!=wanted)continue;
            if(!take()){
                if(!page["next_offset"].is_null())break;
                continue;
            }
            w.definition=db.find(w.key);
            auto row=Row(c,Action::Select,w,submit,!wanted.empty());
            if(row.at("native_valid").is_null())Incomplete(page,"tenet_selection_validation_unknown");
            row.update({{"offered",true},{"reroll_count",w.counter}});
            options.push_back(std::move(row));
        }
    }
    if(Array(c.ideology+0x300)!=state.active||Array(c.ideology+0x460)!=state.draws||
       !At(c.module+0xE0,state.unlocked)||!At(c.image+0x335A86C,state.ceiling))page=nullptr;
}

void IdeologyPage(const Context& c,J& page,const J& params,Id offset,Id limit,bool submit){
    Catalogue db;
    if(!db.open(c.image,Actions)){
        page["available"]=false;return Incomplete(page,"ideology_catalogue_unavailable");
    }
    const auto wanted=params.value("action_key","");
    Known known;
    if(!known.open(c)){
        known.objects.clear();
        if(c.ideology)known.objects.emplace(c.id,c.ideology);
        Incomplete(page,"ideology_visibility_roster_unavailable");
    }else if(!known.complete)Incomplete(page,"ideology_visibility_incomplete");
    if(params.contains("ideology_id")){
        const auto selected=params.at("ideology_id").get<Id>();
        const auto i=known.objects.find(selected);
        if(i==known.objects.end()){
            page["available"]=false;
            page["reason"]="no_matching_country_ideology";
            return;
        }
        const auto chosen=i->second;
        known.objects={{selected,chosen}};
        page["ideology_id"]=selected;
    }
    page["current_ideology_id"]=c.ideology?J(c.id):J(nullptr);
    if(c.ideology){
        const auto state=DeclineState(c.image,c.module);
        if(state>=0&&state<=3)page["decline_state"]=state;
        else Incomplete(page,"ideology_decline_unknown");
    }
    Id advocate{};
    if(!c.ideology)page["advocate_leader_id"]=nullptr;
    else if(!Advocate(c.image,c.module,&advocate))Incomplete(page,"ideology_advocate_unknown");
    else if(advocate==InvalidId)page["advocate_leader_id"]=nullptr;
    else{
        const auto leader=engine::Resolve(c.image,sdk::db::CLeader,rt::CLeader_id,advocate);
        if(leader&&At(leader+fields::CLeader::country,c.country))page["advocate_leader_id"]=advocate;
        else Incomplete(page,"ideology_advocate_unverified");
    }
    auto& options=page["options"];
    const auto add=[&](Id id,Ptr object,const std::string& key){
        auto w=Target(c);
        w.object=object;w.ideology=id;
        w.key=key;w.definition=db.find(key);
        if(!w.definition)return;
        const auto running=Running(c.image,c.module,id,w.definition);
        const auto visible=running==1?1:Potential(c.image,c.actor,object,w.definition);
        if(visible<0||running<0)return Incomplete(page,"ideology_action_visibility_unknown");
        if(!visible)return;
        w.active=running!=0;
        auto row=Row(c,w.active?Action::Cancel:Action::Start,w,submit,!wanted.empty());
        row["active"]=w.active;
        row["adopted"]=c.ideology==object;
        row["custodian"]=At(object+0x24,c.country);
        std::uint8_t lasting{},confirm{};
        if(Read(w.definition+0x80,lasting)&&lasting<=1)row["has_lasting_effect"]=lasting!=0;
        if(Read(w.definition+0x81,confirm)&&confirm<=1&&confirm){
            const auto prompt=engine::Localize(c.image,w.key+"_confirm");
            if(!prompt.empty())row["confirmation_text"]=prompt;
        }
        if(row.at("native_valid").is_null())Incomplete(page,"ideology_action_validation_unknown");
        options.push_back(std::move(row));
    };
    if(!wanted.empty()&&!db.find(wanted))return;
    const auto width=wanted.empty()?static_cast<Id>(db.keys.size()):1u;
    if(!width)return;
    page["cursor_basis"]="visible_ideology_then_action_definition";
    const auto count=static_cast<Id>(known.objects.size())*width;
    const auto end=offset<count?offset+std::min(128u,count-offset):count;
    auto target=known.objects.begin();
    Id i=offset;
    if(i<count)std::advance(target,i/width);
    for(;i<end&&options.size()<limit;++i){
        const auto& [id,object]=*target;
        add(id,object,wanted.empty()?db.keys[i%width]:wanted);
        if(!At(object+8,id)||!At(object+0x318,std::uint8_t{})){page=nullptr;return;}
        if((i+1)%width==0)++target;
    }
    if(i<count)page["next_offset"]=i;
}
}

J Page(Ptr image,Id country,const J& params,Id offset,Id limit,bool submission){
    const auto view=params.value("empire_choices","");
    if(view!="shroud"&&view!="ideology"&&view!="tenets")return nullptr;
    Context c;
    if(!c.open(image,country,view=="shroud"))return nullptr;
    auto page=BaseView(image,country,view);
    limit=std::clamp(limit,1u,24u);
    if(!c.module){
        page.update({{"available",false},{"reason","empire_module_inactive"}});
    }else if(c.shroud){
        Id last{};
        if(Read(c.module+fields::CShroudCountryModule::last_delve_date,last))page["last_delve_hours"]=last;
        else Incomplete(page,"last_delve_date_unknown");
        if(!offset){
            auto w=Target(c);
            auto row=Row(c,Action::Delve,w,submission,true);
            if(row.at("native_valid").is_null())Incomplete(page,"shroud_delve_validation_unknown");
            page["options"].push_back(std::move(row));
        }
    }else if(view=="ideology"){
        IdeologyPage(c,page,params,offset,limit,submission);
    }else if(!c.ideology||(params.contains("ideology_id")&&params.at("ideology_id")!=c.id)){
        page.update({{"available",false},{"reason","no_matching_country_ideology"}});
    }else{
        page.update({{"ideology_id",c.id},{"custodian",At(c.ideology+0x24,c.country)}});
        TenetPage(c,page,params,offset,limit,submission);
    }
    return c.stable()?page:J(nullptr);
}

J Attention(Ptr image,Id country){
    Context c;
    if(!c.open(image,country,false))return nullptr;
    J result={{"country_id",country},{"available",true},{"readback_complete",true},{"rows",J::array()}};
    if(!c.module)return result;
    SubjectTerms(c,result);
    if(!c.ideology)return c.stable()?result:J(nullptr);
    auto add=[&](const char* type,const char* alert,J extra=J::object()){
        extra.update({{"type",type},{"native_alert_key",alert},{"ideology_id",c.id},{"review_method","get_government"},
            {"empire_choices",std::string_view(type)=="pending_tenet_selection"?"tenets":"ideology"}});
        result["rows"].push_back(std::move(extra));
    };
    const auto decline=DeclineState(image,c.module);
    if(decline<0||decline>3)Incomplete(result,"ideology_decline_unknown");
    else if(decline)add("ideology_in_decline","alert_ideology_in_decline",{{"decline_state",decline}});
    const auto pending=Test<0x69A7A0,0x4C02CBFBE9158B48ULL>(image,c.module);
    if(pending<0)Incomplete(result,"tenet_alert_unknown");
    else if(pending){
        Selection state;
        if(!state.open(c)||state.active.count>=state.draws.count)Incomplete(result,"tenet_draw_state_unverified");
        else add("pending_tenet_selection","alert_pending_tenet_selection",{{"tenet_slot",state.active.count},
            {"tenet_index",state.tier(state.active.count)}});
    }
    const auto contest=Test<0x948EC0,0x45000003DC816348ULL>(image,c.ideology,c.actor);
    if(contest<0)Incomplete(result,"ideology_contest_unavailable");
    else if(contest)add("contesting_custody","alert_empire_contesting_custody");
    Id contests{};
    if(!Read(c.ideology+0x3DC,contests))Incomplete(result,"custody_challenge_count_unknown");
    else if(contests&&At(c.ideology+0x24,country))
        add("custodian_contested","alert_custodian_contested",{{"contest_count",contests}});
    const auto rules=Pointer(image+0x3357A00);
    const auto canAssign=rules?Test<0x6304F0,0x74894808245C8948ULL>(image,rules,c.actor,c.ideology,Ptr{}):-1;
    if(canAssign<0)Incomplete(result,"advocate_rule_unknown");
    else if(canAssign){
        Id leader{};
        if(!Advocate(image,c.module,&leader))Incomplete(result,"advocate_assignment_unknown");
        else if(leader==InvalidId)add("assign_advocate","alert_assign_advocate");
        else if(!engine::Resolve(image,sdk::db::CLeader,rt::CLeader_id,leader))
            Incomplete(result,"advocate_reference_unresolved");
    }
    return c.stable()?result:J(nullptr);
}
