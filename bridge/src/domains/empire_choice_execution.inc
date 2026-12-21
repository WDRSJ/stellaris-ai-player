namespace {
// Evidence from the shipped 4.6.2 ideology actions. These marker checks
// report an actual new process only. An overridden action with no matching
// transition remains unconfirmed. The final ideology may change much later.
J Process(const Context& c,const std::string& key){
    if(key!="action_adopt_ideology"&&key!="action_abandon_ideology")return nullptr;
    const bool adoption=key=="action_adopt_ideology";
    const auto marked=country_flag::Present(c.image,c.country,c.actor,
        adoption?"adopt_ideology_yourself":"abandoning_ideology");
    if(marked<0)return nullptr;
    J state={{"marked",marked!=0},{"projects",J::array()}};
    if(!adoption)return state;
    namespace project=fields::CSpecialProjectInstance;
    const auto at=c.actor+fields::CCountry::events+fields::CCountryEventManager::special_project;
    const auto list=Array(at-8,4096);
    if(!list)return nullptr;
    std::set<Id> seen;
    for(Id i=0;i<list->count;++i){
        const auto value=Pointer(list->data+i*sizeof(Ptr));
        const auto def=Pointer(value+project::special_project);
        Id id{},status{},owner{};
        if(!value||!def||!Read(value+project::id,id)||id==InvalidId||!seen.insert(id).second||
           !Read(value+0x18,owner)||owner!=c.country||!Read(value+project::status,status)||status>5)return nullptr;
        const auto name=engine::DefinitionKey(def);
        if(name.empty()){
            // Species conversions legitimately carry a null project type.
            Id pairs{};
            if(!Read(value+project::species+0x14,pairs)||!pairs||pairs>4096)return nullptr;
            continue;
        }
        if(name=="ADOPT_IDEOLOGY_SPECIAL_PROJECT")state["projects"].push_back(id);
    }
    return Array(at-8,4096)==list?state:J(nullptr);
}
bool ProcessStarted(const Context& c,const Witness& before,J& receipt){
    if(!before.process.is_object()||before.process.at("marked")!=false)return false;
    const auto now=Process(c,before.key);
    if(!now.is_object()||now.at("marked")!=true)return false;
    const bool adoption=before.key=="action_adopt_ideology";
    if(adoption){
        if(before.currentIdeology!=InvalidId)return false;
        std::vector<Id> added;
        const auto& old=before.process.at("projects");
        for(const auto& id:now.at("projects"))
            if(std::find(old.begin(),old.end(),id)==old.end())added.push_back(id.get<Id>());
        if(added.size()!=1)return false;
        receipt["project_id"]=added.front();
    }else if(before.currentIdeology!=before.ideology)return false;
    receipt.update({{"process_started",true},{"process_kind",adoption?"adopt_ideology":"abandon_ideology"},
        {"final_ideology_change_confirmed",false}});
    return true;
}

bool ComputeCost(Ptr image,Action k,const Witness& w,tradition_quote::Table* table) noexcept{
    __try{
        if(k==Action::Select||k==Action::Reroll){
            const auto rva=k==Action::Select?0x947BF0u:0x947CB0u;
            if(Pointer(image+rva)!=0x74894810245C8948ULL||
               Pointer(image+0x1ED9A53)!=0x8F8B48FEA6E198E8ULL||
               Pointer(image+0x1EDA668)!=0x8F8B48FEA6D643E8ULL)return false;
            // The selection quote takes the level, the redraw takes the
            // slot and its existing reroll counter. They are not the same.
            using Price=void(*)(Ptr,tradition_quote::Table*,Id);
            reinterpret_cast<Price>(image+rva)(w.object,table,k==Action::Select?w.tier:w.slot);
            return true;
        }
        if(k!=Action::Start||Pointer(image+0x604450)!=0x4C894818245C8948ULL||
           Pointer(image+0x2D00B0)!=0x8B4820EC83485340ULL||
           Pointer(image+0x69D733)!=0x7F8B49011B4328E8ULL||
           Pointer(image+0x1851A60)!=0x575553182444894CULL)return false;
        alignas(16) std::uint64_t scope[0x170/8]{};
        reinterpret_cast<void*(*)(void*,Ptr,Ptr)>(image+0x604450)(scope,w.actor,w.object);
        bool measured=false;
        __try{
            if(scope[0]==image+0x255DDB8){
                using Cost=void(*)(Ptr,tradition_quote::Table*,void*,std::int64_t);
                reinterpret_cast<Cost>(image+0x1851A60)(w.definition+0x498,table,scope,100000);
                measured=true;
            }
        }__finally{reinterpret_cast<void(*)(void*)>(image+0x2D00B0)(scope);}
        return measured;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
J Price(Ptr image,Action k,const Witness& w){
    if(k==Action::Reroll&&w.initial)return J::object(); // 1EDA5D4 skips 947CB0 and the debit.
    if(k==Action::Select&&w.slot==w.activeCount)return J::object(); // 1ED9980 charges replacements only.
    if(k==Action::Cancel||k==Action::Delve)return nullptr;
    const auto db=Pointer(image+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    const auto defs=Pointer(db+rt::TGameDatabase_items);
    Id count{};
    if(!db||!defs||!Read(db+rt::TGameDatabase_count,count)||!count||count>65536)return nullptr;
    std::vector<std::int64_t> amounts(count);
    tradition_quote::Table t{};
    t.holder=&t.storage;t.storage={amounts.data(),count,count};
    t.allocator=&t.stack;t.stack={image+0x25366A0,amounts.data(),count};
    if(!ComputeCost(image,k,w,&t)||t.holder!=&t.storage||t.storage.data!=amounts.data()||
       t.storage.size!=count||t.storage.capacity!=count||t.allocator!=&t.stack||t.stack.data!=amounts.data()||
       t.stack.capacity!=count||Pointer(db+rt::TGameDatabase_items)!=defs||!At(db+rt::TGameDatabase_count,count))
        return nullptr;
    J result=J::object();
    for(Id i=0;i<count;++i)if(amounts[i]){
        const auto def=Pointer(defs+i*sizeof(Ptr));
        const auto key=engine::DefinitionKey(def);
        if(!def||!At(def+8,i)||key.empty()||result.contains(key))return nullptr;
        result[key]=std::to_string(amounts[i]);
    }
    return result;
}
J Arguments(Action kind,const Witness& w){
    J args={{"action",Spec(kind).action},{"commit",true}};
    if(kind==Action::Delve)return args;
    args["ideology_id"]=w.ideology;
    if(kind==Action::Start||kind==Action::Cancel)args["action_key"]=w.key;
    else{
        args.update({{"tenet_slot",w.slot},{"tenet_index",w.tier}});
        if(kind==Action::Select)args["tenet_key"]=w.key;
        if(kind==Action::Reroll&&w.initial)args["initial_draw"]=true;
    }
    return args;
}
void Explain(const Command& cmd,J& row){
    if(!engine::semantic_detail::Profile(cmd.image))return;
    choice_message::Buffer why(cmd.image);
    if(cmd.check(&why.data)!=0)return;
    auto explanation=why.text();
    if(!explanation.empty())row["native_explanation"]=std::move(explanation);
}
}

bool Decode(Ptr image,Id country,Ptr command,Action k,J& args){
    if(!command||!Ready(image,k)||!At(command,image+Spec(k).spec.vtable_rva)||
       !At(command+Spec(k).country,country))return false;
    Context c;
    if(!c.open(image,country,k==Action::Delve)||!c.module)return false;
    Witness w;
    if(k!=Action::Delve){
        const bool action=k==Action::Start||k==Action::Cancel;
        if(!Read(command+(action?0x2C:0x20),w.ideology)||
           (action?!VisibleTarget(c,w.ideology):!c.ideology||w.ideology!=c.id))return false;
        if(k!=Action::Reroll){
            Catalogue db;
            w.definition=Pointer(command+(action?0x20:0x28));
            if(!db.open(image,action?Actions:TenetTypes)||(w.key=db.name(w.definition)).empty())return false;
        }else{
            std::uint8_t initial{};
            if(!Read(command+0x30,initial)||initial>1)return false;
            w.initial=initial!=0;
        }
        if(!action&&(!Read(command+(k==Action::Select?0x30:0x28),w.tier)||
           !Read(command+(k==Action::Select?0x34:0x2C),w.slot)))return false;
    }
    args=Arguments(k,w);
    return Input(k,args)&&c.stable();
}

bool Capture(Ptr image,Id country,Action k,const J& args,Witness& w,bool track){
    if(!Ready(image,k)||!Input(k,args))return false;
    Context c;
    if(!c.open(image,country,k==Action::Delve)||!c.module)return false;
    w=Witness{};
    w.world=c.world;w.hours=c.hours;w.actor=c.actor;w.module=c.module;
    if(k==Action::Delve){
        if(!Read(c.module+fields::CShroudCountryModule::last_delve_date,w.delveDate))return false;
    }else{
        w.currentIdeology=c.id;
        w.ideology=args.at("ideology_id").get<Id>();
        w.object=VisibleTarget(c,w.ideology);
        if(!w.object)return false;
        Catalogue db;
        if(k==Action::Start||k==Action::Cancel){
            w.key=args.at("action_key").get<std::string>();
            if(!db.open(image,Actions)||!(w.definition=db.find(w.key)))return false;
            const auto active=Running(image,c.module,w.ideology,w.definition);
            if(active<0||((k==Action::Cancel)!=(active!=0)))return false;
            w.active=active!=0;
            if(!w.active&&Potential(image,c.actor,w.object,w.definition)!=1)return false;
        }else{
            Selection state;
            w.slot=args.at("tenet_slot").get<Id>();w.tier=args.at("tenet_index").get<Id>();
            if(w.ideology!=c.id||!state.open(c)||w.slot>=state.unlocked||w.slot>state.active.count||state.tier(w.slot)!=w.tier||
               !db.open(image,TenetTypes)||!state.offered(w.slot,db,w.offered,w.counter))return false;
            w.activeCount=state.active.count;
            if(k==Action::Select){
                w.key=args.at("tenet_key").get<std::string>();
                // The command accepts a definition pointer. Only a member of
                // this slot's current roll can be selected by a player.
                if(!w.offered.is_array()||std::find(w.offered.begin(),w.offered.end(),w.key)==w.offered.end()||
                   !(w.definition=db.find(w.key)))return false;
            }else{
                w.initial=args.contains("initial_draw");
                if(w.initial!=w.offered.empty()||(!w.initial&&w.counter==InvalidId))return false;
            }
        }
    }
    if(track){
        w.price=Price(image,k,w);
        w.resources=charge::Read(image,c.world,country);
        if(k==Action::Start)w.process=Process(c,w.key);
    }
    return c.stable();
}

bool Prepare(Ptr image,Id country,Action kind,const J& args,Ptr& command,J& receipt){
    if(command)return false;
    Witness w;
    if(!Capture(image,country,kind,args,w,false)){
        receipt["reason"]="empire_choice_not_visible_or_changed";return false;
    }
    Command probe{image,kind};
    J decoded;
    if(!probe.build(country,w)||!Decode(image,country,probe.at,kind,decoded)||decoded!=args){
        receipt["reason"]="empire_choice_encoding_unavailable";return false;
    }
    if(const auto valid=probe.check();valid!=1){
        receipt["reason"]=valid==0?"native_empire_choice_rejected":"native_empire_choice_validation_unknown";
        if(!valid)Explain(probe,receipt);
        return false;
    }
    command=probe.at;probe.at=0;
    return true;
}

bool Result(Ptr image,Id country,Action k,const Witness& w,J& receipt){
    auto original=Arguments(k,w);
    original.erase("commit");
    receipt.update(original);
    receipt.update({{"completed",false},{"country_id",country},{"completion_basis","outcome_unconfirmed"}});
    if(!w.world||!w.actor||!w.module||!At(image+sdk::glob::g_CurrentGameState,w.world)||
       !At(w.world+rt::CGameState_date_hours,w.hours)||!authority::Actor(image,country,w.actor))return false;
    receipt["cost_raw"]=w.price;
    auto delta=charge::Compare(w.resources,charge::Read(image,w.world,country),w.price.is_object()?w.price:J::object());
    if(!w.price.is_object())delta["charge_matches_quote"]=nullptr;
    receipt.update(delta);
    Context c;
    if(!c.open(image,country,k==Action::Delve)||c.world!=w.world||c.actor!=w.actor||
       c.module!=w.module||c.hours!=w.hours)return false;
    const char* basis=nullptr;
    if(k==Action::Delve){
        Id date{};
        if(!Read(c.module+fields::CShroudCountryModule::last_delve_date,date))return false;
        receipt.update({{"last_delve_hours",date},{"previous_delve_hours",w.delveDate}});
        if(date!=w.hours||date==w.delveDate)return false;
        basis="shroud_last_delve_date_changed_to_execution_hour";
    }else{
        if(!w.object||VisibleTarget(c,w.ideology)!=w.object)return false;
        Catalogue db;
        if(k==Action::Start||k==Action::Cancel){
            if(!db.open(image,Actions)||!w.definition||db.find(w.key)!=w.definition)return false;
            const auto current=Running(image,c.module,w.ideology,w.definition);
            if(current<0)return false;
            receipt.update({{"active",current!=0},{"previously_active",w.active}});
            if((current!=0)!=w.active&&(current!=0)==(k==Action::Start))
                basis="named_ideology_action_membership_changed";
            else if(k==Action::Start&&!current&&!w.active&&ProcessStarted(c,w,receipt))
                basis="country_ideology_process_started";
            else return false;
        }else{
            Selection after;
            J drawn;
            Id counter{};
            if(c.id!=w.ideology||!after.open(c)||!db.open(image,TenetTypes)||!after.offered(w.slot,db,drawn,counter))return false;
            receipt["active_count"]=after.active.count;
            if(k==Action::Select){
                Id installed{};
                const auto expected=std::max(w.activeCount,w.slot+1);
                if(!drawn.empty()||after.active.count!=expected||!w.definition||db.find(w.key)!=w.definition||
                   after.installed(c,w.slot,installed)!=w.definition)return false;
                receipt["installed_tenet_id"]=installed;
                basis="selected_tenet_installed_in_slot_and_draw_consumed";
            }else{
                receipt.update({{"reroll_count",counter},{"offered_tenets",drawn}});
                if(after.active.count!=w.activeCount||drawn.empty())return false;
                if(w.initial){
                    if(!w.offered.empty()||counter!=w.counter)return false;
                    basis="initial_tenet_draw_populated_empty_slot";
                }else{
                    if(w.offered.empty()||counter!=w.counter+1||!At(c.ideology+0x478,w.hours))return false;
                    basis="tenet_redraw_counter_and_date_advanced";
                }
            }
        }
    }
    if(!c.stable())return false;
    receipt.update({{"completed",true},{"completion_basis",basis}});
    return true;
}

J Execute(Ptr image,Id country,Action k,const J& args,const std::function<bool()>& live){
    J out={{"status","unavailable_action"},{"submitted",false}};
    if(!live())return out;
    Command cmd{image,k};
    Witness w;
    J decoded;
    if(!Prepare(image,country,k,args,cmd.at,out)||!Capture(image,country,k,args,w)||
       !Decode(image,country,cmd.at,k,decoded)||decoded!=args||cmd.check()!=1||!live())return out;
    out.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true}});
    if(!cmd.run())return out;
    out["submitted"]=true;
    if(Result(image,country,k,w,out))out.update({{"status","completed"},{"completion_confirmed",true},{"do_not_retry",false}});
    return out;
}
