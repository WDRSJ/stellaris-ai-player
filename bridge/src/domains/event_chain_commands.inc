namespace {
struct Profile { const char* action; sdk::CmdSpec command; Address execute; };
constexpr Profile Track{"track_event_chain",sdk::cmd::track_event_chain_command::kSpec,0x153DDB0};
constexpr Profile Pin{"pin_event_chain",sdk::cmd::pin_event_chain_command::kSpec,0x154DC40};
constexpr const Profile& Spec(Action action)noexcept{return action==Action::Track?Track:Pin;}
constexpr Address Check=0x153DE10,Destroy=0x1CAF90;

// The two generated commands share validation and data layout. Their native
// Execute functions change a different byte of the *active* event chain.
struct Command {
    Address image{};
    Action action{};
    Address at{};
    ~Command()noexcept{
        if(!at||Pointer(at)!=image+Spec(action).command.vtable_rva)return;
        __try{reinterpret_cast<void(*)(Address,unsigned)>(image+Destroy)(at,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool build(Id country,Id ordinal,bool selected)noexcept{
        if(at||!Ready(image,action)||country==Invalid||ordinal==Invalid)return false;
        const auto& profile=Spec(action).command;
        __try{
            at=reinterpret_cast<Address(*)()>(image+profile.factory_rva)();
            if(!at||Pointer(at)!=image+profile.vtable_rva||!Same(at+0x20,Invalid)||!Same(at+0x24,Invalid)||
               !Same(at+0x28,std::uint8_t{}))return false;
            *reinterpret_cast<Id*>(at+0x20)=country;
            *reinterpret_cast<Id*>(at+0x24)=ordinal;
            *reinterpret_cast<std::uint8_t*>(at+0x28)=selected?1:0;
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    int check()const noexcept{
        __try{return at&&reinterpret_cast<bool(*)(Address,void*)>(image+Check)(at,nullptr)?1:0;}
        __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool run()const noexcept{
        __try{reinterpret_cast<void(*)(Address)>(image+Spec(action).execute)(at);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
Json Args(Action action,const std::string& key,bool selected){
    return {{"action",Spec(action).action},{"chain_key",key},{"selected",selected},{"commit",true}};
}
void Choices(const Roster& roster,Json& row,bool authorized){
    const auto ordinal=row.at("event_chain_id").get<Id>();
    const auto key=row.at("chain_key").get<std::string>();
    Json choices=Json::array();
    for(const auto action:{Action::Track,Action::Pin}){
        const bool selected=!row.at(action==Action::Track?"tracked":"pinned").get<bool>();
        Command command{roster.image,action};
        const bool built=command.build(roster.country,ordinal,selected);
        const int valid=built?command.check():-1;
        Json option={{"action",Spec(action).action},{"selected",selected},{"native_valid",valid<0?Json(nullptr):Json(valid==1)},
            {"submission_supported",built&&authorized},{"can_submit",valid==1&&authorized}};
        if(built&&valid==1)option["arguments"]=Args(action,key,selected);
        else option["reason"]=valid==0?"native_event_chain_rejected":"event_chain_command_unavailable";
        choices.push_back(std::move(option));
    }
    row["log_actions"]=std::move(choices);
}
}

std::optional<Action> Kind(std::string_view name)noexcept{
    if(name==Track.action)return Action::Track;
    if(name==Pin.action)return Action::Pin;
    return {};
}
bool Ready(Address image,Action action)noexcept{
    if(!image||(action!=Action::Track&&action!=Action::Pin))return false;
    const auto& p=Spec(action);
    const auto table=image+p.command.vtable_rva;
    return Pointer(table)==image+Destroy&&Pointer(table+0x40)==image+Check&&
        Pointer(table+0x48)==image+p.execute&&Pointer(image+Check)==0x83485708245C8948ULL&&
        Pointer(image+0x153DE7A)==0xC88B48FF3A6BB1E8ULL&&Pointer(image+0x8E4A72)==0x48000029488F8B48ULL&&
        Pointer(image+p.command.factory_rva)==0x000030B928EC8348ULL&&Pointer(image+Destroy)==0x8D4820EC83485340ULL&&
        m56::effects::entry(image,p.execute,0x8B4820EC83485340ULL);
}
bool Decode(Address image,Id country,Address command,Action action,Json& args){
    Id ordinal{};
    std::uint8_t selected{};
    Roster roster;
    if(!command||!Ready(image,action)||Pointer(command)!=image+Spec(action).command.vtable_rva||
       !Same(command+0x20,country)||!Read(command+0x24,ordinal)||!Read(command+0x28,selected)||selected>1||
       !roster.open(image,country))return false;
    for(const auto& chain:roster.all)if(chain.id==ordinal){
        args=Args(action,chain.key,selected!=0);
        return true;
    }
    return false;
}
bool Capture(Address image,Id country,Action action,const Json& args,Witness& w){
    w={};
    if(!Ready(image,action)||!args.is_object()||!args.contains("chain_key")||!args.at("chain_key").is_string()||
       !args.contains("selected")||!args.at("selected").is_boolean())return false;
    w.key=args.at("chain_key").get<std::string>();
    w.selected=args.at("selected").get<bool>();
    Roster roster;
    if(!Key(w.key)||args!=Args(action,w.key,w.selected)||!roster.open(image,country))return false;
    for(const auto& chain:roster.all)if(chain.key==w.key){
        w.game=roster.game;w.actor=roster.actor;w.object=chain.object;w.definition=chain.definition;
        w.id=chain.id;w.pinned=chain.pinned!=0;w.tracked=chain.tracked!=0;
        return Read(w.game+sdk::rt::CGameState_date_hours,w.hours)&&w.hours!=Invalid&&
            (action==Action::Track?w.tracked:w.pinned)!=w.selected;
    }
    return false;
}
bool Prepare(Address image,Id country,Action action,const Json& args,Address& command,Json& receipt){
    if(command)return false;
    Witness w;
    if(!Capture(image,country,action,args,w)){
        receipt["reason"]="chain_not_active_or_target_state_unchanged";return false;
    }
    Command probe{image,action};
    Json decoded;
    if(!probe.build(country,w.id,w.selected)||!Decode(image,country,probe.at,action,decoded)||decoded!=args){
        receipt["reason"]="event_chain_encoding_unavailable";return false;
    }
    if(const auto valid=probe.check();valid!=1){
        receipt["reason"]=valid==0?"native_event_chain_rejected":"event_chain_validation_unavailable";return false;
    }
    command=probe.at;probe.at=0;
    return true;
}
bool Result(Address image,Id country,Action action,const Witness& w,Json& receipt){
    receipt.update({{"country_id",country},{"action",Spec(action).action},{"chain_key",w.key},{"event_chain_id",w.id},
        {"selected",w.selected},{"previous_pinned",w.pinned},{"previous_tracked",w.tracked},
        {"completed",false},{"completion_basis","event_chain_change_unconfirmed"}});
    Roster roster;
    if(!w.game||!w.actor||!w.definition||!w.object||!roster.open(image,country)||roster.game!=w.game||
       roster.actor!=w.actor||!Same(w.game+sdk::rt::CGameState_date_hours,w.hours))return false;
    const auto current=roster.find(w.definition);
    if(!current||current->object!=w.object||current->key!=w.key||current->id!=w.id)return false;
    const bool tracked=current->tracked!=0,pinned=current->pinned!=0;
    receipt.update({{"pinned",pinned},{"tracked",tracked}});
    if(action==Action::Track?(pinned!=w.pinned||tracked!=w.selected||tracked==w.tracked):
                            (tracked!=w.tracked||pinned!=w.selected||pinned==w.pinned))return false;
    receipt.update({{"completed",true},{"completion_basis",action==Action::Track?
        "same_active_chain_tracking_changed":"same_active_chain_pin_changed"}});
    return true;
}
Json Execute(Address image,Id country,Action action,const Json& args,const std::function<bool()>& live){
    Json receipt={{"status","unavailable_action"},{"submitted",false}};
    if(!live())return receipt;
    Witness w;
    Command command{image,action};
    Json decoded;
    if(!Prepare(image,country,action,args,command.at,receipt)||!Capture(image,country,action,args,w)||
       !Decode(image,country,command.at,action,decoded)||decoded!=args||command.check()!=1||!live())return receipt;
    receipt.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true}});
    if(!command.run())return receipt;
    receipt["submitted"]=true;
    if(Result(image,country,action,w,receipt))
        receipt.update({{"status","completed"},{"completion_confirmed",true},{"do_not_retry",false}});
    return receipt;
}
