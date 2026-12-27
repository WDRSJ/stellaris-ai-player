// CDiploActionSetDefenderWarGoalCommand is a distinct player command, not an
// offer. The native execution (B00140) binds the goal to this war, selects
// the two principals, sets have_defender_war_goal, and updates the war.
namespace defender=sdk::cmd::diplo_action_set_defender_war_goal_command;
bool DefenderProfile(Address b) noexcept {
    const auto vt=b+defender::kVtableRva;
    return b&&Pointer(vt)==b+0xB000E0&&Pointer(vt+0x40)==b+0xB002B0&&Pointer(vt+0x48)==b+0xB00140&&
        Pointer(vt+0xA0)==b+0xB001D0&&Pointer(vt+0xA8)==b+0xB00260&&
        Pointer(b+defender::kFactoryRva)==0x000048B928EC8348ULL&&Calls(b,0xB02049,sdk::kRvaEngineAlloc)&&
        Calls(b,0xB02089,0x9136D0)&&Pointer(b+0x913770)==0x4801C7EB51058D48ULL&&
        Pointer(b+0x9137E0)==0x0841894808428B48ULL&&Pointer(b+0x1250C60)==0x480135AE89058D48ULL&&
        Pointer(b+0x1250C7B)==0x4800000488868B48ULL&&Pointer(b+0xB002B0)==0x74894808245C8948ULL&&
        Calls(b,0xB006BB,0x9E7D30)&&Calls(b,0xB0070F,0x5ACC30)&&
        m56::effects::entry(b,0xB00140,0x8B4820EC83485340ULL)&&Calls(b,0xB001B0,0x913CE0)&&
        Pointer(b+0xB001B7)==0x48010000011083C6ULL&&Pointer(b+0x913D09)==0x4C1C418844105189ULL;
}
namespace {
namespace dw=diplomatic_terms;
constexpr Address GoalTable=0x25922C8;
static_assert(defender::country==0x20&&defender::war==0x24&&defender::defender_war_goal==0x28&&
              defender::kSize==0x48);
bool ParamRef(const Json& p,const char* field,Id& value) {
    if(!p.contains(field)||!p.at(field).is_number_integer()||p.at(field)<0||p.at(field)>=InvalidId)return false;
    value=p.at(field).get<Id>();return true;
}
bool LeadingDefender(Address b,Address war,Id ref,Id c,Id target,bool set) noexcept {
    return war&&engine::Resolve(b,sdk::db::CWar,sdk::rt::CWar_id,ref)==war&&Principals(war,c,target)&&
        dw::Is(Pointer(war+ent::CWar::defenders+8)+ent::SWarParticipant::country,c)&&
        dw::Is(war+ent::CWar::have_defender_war_goal,std::uint8_t(set));
}
struct Defense {
    Id target{},ref{},start{};
    Address war{},type{};
    bool Open(Address b,Id c,const Json& p,bool assigned) {
        if(!DefenderProfile(b)||!p.is_object()||p.size()!=5||!p.contains("action")||p.at("action")!=std::string(DefenderAction)||
           !ParamRef(p,"target_country_id",target)||!ParamRef(p,"war_id",ref)||!p.contains("war_goal")||
           !p.at("war_goal").is_string()||!p.contains("casus_belli")||!p.at("casus_belli").is_string())return false;
        const auto& goal=p.at("war_goal").get_ref<const std::string&>();
        const auto& cb=p.at("casus_belli").get_ref<const std::string&>();
        Definitions goals;
        if(!dw::Key(goal)||!dw::Key(cb)||!goals.Open(b,sdk::glob::TGameDatabase_CWarGoalTypeDatabase_pInstance)||
           !(type=goals.Find(goal))||engine::DefinitionKey(Pointer(type+0x80))!=cb||!diplomacy::Known(b,c,target))return false;
        const auto actor=diplomacy::relations::Country(b,c);
        std::vector<Id> refs;
        if(!actor||!dw::Array(actor+wars::detail::active,wars::detail::maxWars,refs)||
           std::count(refs.begin(),refs.end(),ref)!=1)return false;
        war=engine::Resolve(b,sdk::db::CWar,sdk::rt::CWar_id,ref);
        return LeadingDefender(b,war,ref,c,target,assigned)&&PlayerGoal(b,type,war)==GoalAccess::Allowed&&Read(war+0xC8,start);
    }
};
struct DefensiveOrder {
    Address b,command{};
    explicit DefensiveOrder(Address image):b(image){}
    DefensiveOrder(const DefensiveOrder&)=delete;
    ~DefensiveOrder() noexcept {Release();}
    void Release() noexcept {
        const Address old=command;command=0;
        __try {
            if(old&&Pointer(old)==b+defender::kVtableRva)
                reinterpret_cast<Address(*)(Address,unsigned)>(b+0xB000E0)(old,1);
        } __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Init(Id c,Id ref,Address goal) noexcept {
        // 1250C60..1250CA1 copies the player's selected CWarGoal. Preserve
        // the factory's invalid inner references until B001B0 binds them.
        __try {
            command=reinterpret_cast<Address(*)()>(b+defender::kFactoryRva)();
            if(!command||Pointer(command)!=b+defender::kVtableRva||
               !dw::Is(command+defender::country,InvalidId)||!dw::Is(command+defender::war,InvalidId)||
               Pointer(command+defender::defender_war_goal)!=b+GoalTable)return false;
            alignas(8) std::uint8_t storage[0x20]{};
            const auto temp=reinterpret_cast<Address>(storage),at=command+defender::defender_war_goal;
            using Assign=Address(*)(Address,Address);
            if(reinterpret_cast<Assign>(b+0x913770)(temp,goal)!=temp||Pointer(temp)!=b+GoalTable||
               reinterpret_cast<Assign>(b+0x9137E0)(at,temp)!=at||Pointer(at+8)!=goal)return false;
            std::memcpy(reinterpret_cast<void*>(command+defender::country),&c,sizeof(c));
            std::memcpy(reinterpret_cast<void*>(command+defender::war),&ref,sizeof(ref));
            return dw::Is(command+defender::country,c)&&dw::Is(command+defender::war,ref);
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Check(bool& valid,void* text=nullptr) const noexcept {
        __try {valid=reinterpret_cast<bool(*)(Address,void*)>(b+0xB002B0)(command,text);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Run() const noexcept {
        __try {reinterpret_cast<void(*)(Address)>(b+0xB00140)(command);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    void Explain(Json& row) const {
        if(!engine::semantic_detail::Profile(b))return;
        choice_message::Buffer why(b);bool valid{};
        if(Check(valid,&why.data)&&!valid) {
            auto text=why.text();
            if(!text.empty())row["native_explanation"]=std::move(text);
        }
    }
};
}
bool DecodeDefender(Address b,Address command,Id c,Json& p) {
    if(!DefenderProfile(b)||!command||Pointer(command)!=b+defender::kVtableRva||
       !dw::Is(command+defender::country,c))return false;
    const auto at=command+defender::defender_war_goal;
    Id ref{},target{};
    if(Pointer(at)!=b+GoalTable||!Read(command+defender::war,ref)||ref==InvalidId||
       !dw::Is(at+ent::CWarGoal::war,InvalidId)||!dw::Is(at+ent::CWarGoal::actor,InvalidId)||
       !dw::Is(at+ent::CWarGoal::target,InvalidId)||!dw::Is(at+ent::CWarGoal::win,std::uint16_t{}))return false;
    const auto war=engine::Resolve(b,sdk::db::CWar,sdk::rt::CWar_id,ref);
    if(!war||!Read(Pointer(war+ent::CWar::attackers+8)+ent::SWarParticipant::country,target)||
       !LeadingDefender(b,war,ref,c,target,false))return false;
    const auto type=Pointer(at+ent::CWarGoal::type);
    if(!type)return false;
    Json row={{"action",DefenderAction},{"war_id",ref},{"target_country_id",target},
              {"war_goal",engine::DefinitionKey(type)},{"casus_belli",engine::DefinitionKey(Pointer(type+0x80))}};
    Defense d;
    if(!d.Open(b,c,row,false)||d.war!=war||d.type!=type)return false;
    p=std::move(row);return true;
}
bool CaptureDefender(Address b,Id c,const Json& p,Json& before) {
    Defense d;
    if(!d.Open(b,c,p,false))return false;
    before=p;
    before["war_start_hours_raw"]=d.start;
    before["country_id"]=c;
    before["defender_war_goal_set"]=false;
    return true;
}
bool DefenderResult(Address b,Id c,const Json& p,const Json& before,Json& effect) {
    Defense d;
    if(!d.Open(b,c,p,true)||!before.is_object()||before.value("country_id",InvalidId)!=c||
       before.value("war_start_hours_raw",InvalidId)!=d.start||!before.contains("defender_war_goal_set")||
       before.at("defender_war_goal_set")!=false)return false;
    for(const auto& [field,value]:p.items())if(!before.contains(field)||before.at(field)!=value)return false;
    const auto at=d.war+ent::CWar::defender_war_goal;
    if(Pointer(at)!=b+GoalTable||Pointer(at+ent::CWarGoal::type)!=d.type||
       !dw::Is(at+ent::CWarGoal::war,d.ref)||!dw::Is(at+ent::CWarGoal::actor,c)||
       !dw::Is(at+ent::CWarGoal::target,d.target)||!dw::Is(at+ent::CWarGoal::win,std::uint8_t{})||
       !LeadingDefender(b,d.war,d.ref,c,d.target,true))return false;
    effect=before;
    effect.update({{"defender_war_goal_set",true},{"completion_confirmed",true},{"readback_confirmed",true},
        {"effect_source","same_active_war_defender_principal_and_bound_goal"},{"do_not_retry",true}});
    return true;
}
bool PrepareDefender(Address b,Id c,const Json& p,Address& command) {
    Defense d;bool valid{};
    if(command||!d.Open(b,c,p,false))return false;
    auto f=Context(b,Pointer(b+sdk::glob::g_CurrentGameState),c,d.target);f.paired=true;
    DefensiveOrder order(b);Json decoded;
    if(!f.Safe()||!order.Init(c,d.ref,d.type)||!order.Check(valid)||!valid||
       !DecodeDefender(b,order.command,c,decoded)||decoded!=p||!f.Safe())return false;
    command=order.command;order.command=0;
    return true;
}
std::string SetDefender(Address b,Address state,Id c,const Json& p,Json& data) {
    Defense d;bool valid{};
    data=p;
    data.update({{"submitted",false},{"completion_confirmed",false},{"native_valid",nullptr}});
    if(!DefenderProfile(b))return "unavailable_action";
    if(!d.Open(b,c,p,false)){data["reason"]="war_or_unassigned_defender_principal_mismatch";return "invalid_target";}
    const auto f=Context(b,state,c,d.target);
    DefensiveOrder order(b);Json check,before,effect;
    if(!f.Safe()||!order.Init(c,d.ref,d.type)||!order.Check(valid))return "unavailable_action";
    data["native_valid"]=valid;
    if(!valid){order.Explain(data);return "invalid_target";}
    if(!DecodeDefender(b,order.command,c,check)||check!=p||!CaptureDefender(b,c,p,before)||!f.Safe())return "unavailable_action";
    data["submitted"]=nullptr;data["do_not_retry"]=true;
    if(!order.Run())return "outcome_unknown";
    data["submitted"]=true;
    if(!DefenderResult(b,c,p,before,effect))return "outcome_unknown";
    data.update(effect);
    return "ok";
}

Json DefenderPage(Address b,Address state,Id c,Id target,Id offset,Id limit,Id ref) {
    Json page={{"query","defender_war_goals"},{"country_id",c},{"target_country_id",target},
        {"war_id",ref},{"offset",offset},{"limit",limit},{"readback_complete",false},
        {"currently_available",nullptr},{"actions_required","set_defender_war_goal"},
        {"checks",Json::array()},{"options",Json::array()},{"next_offset",nullptr},
        {"returned_count",0},{"all_candidates_checked",false},{"has_more",false}};
    auto fail=[&](const char* reason,bool impossible=false) {
        page["reason"]=reason;
        page["checks"].clear();page["options"].clear();
        if(impossible)page["currently_available"]=false;
        page["candidate_state"]=impossible?"inapplicable_target":"readback_incomplete";
        return page;
    };
    auto f=Context(b,state,c,target);std::uint8_t mp{};
    f.paired=Read(f.idler+sdk::rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    if(!limit||limit>32||!DefenderProfile(b)||!f.Safe())return fail("defensive_war_profile_or_pair_unavailable");
    const auto roster=wars::Read(b,f.from,c,ref);
    if(!roster.value("wars_available",false))return fail("war_roster_unavailable");
    if(!roster.value("active_war_found",false))return fail("not_active_own_war",true);
    const auto& self=roster.at("wars").at(0);
    if(self.at("our_side")!="defender"||self.at("our_principal")!=true||self.at("opposing_principal_id")!=target)
        return fail("opposing_attacker_and_leading_defender_required",true);
    const auto war=engine::Resolve(b,sdk::db::CWar,sdk::rt::CWar_id,ref);
    if(LeadingDefender(b,war,ref,c,target,true))return fail("defender_war_goal_already_set",true);
    if(!LeadingDefender(b,war,ref,c,target,false))return fail("defensive_war_identity_unverified");
    Definitions goals;
    if(!goals.Open(b,sdk::glob::TGameDatabase_CWarGoalTypeDatabase_pInstance))return fail("war_goal_definitions_unavailable");
    bool complete=true;
    Id i=offset;
    for(;i<goals.count&&i-offset<limit;++i) {
        const auto goal=goals.At(i);
        const auto key=goal?engine::DefinitionKey(goal):std::string{};
        const auto casus=goal?engine::DefinitionKey(Pointer(goal+0x80)):std::string{};
        Json row={{"index",i},{"native_valid",nullptr},{"currently_available",nullptr}};
        if(!dw::Key(key)||!dw::Key(casus)||goals.Find(key)!=goal) {
            complete=false;row["reason"]="war_goal_or_cb_unresolved";
        } else {
            Json choice={{"action",DefenderAction},{"target_country_id",target},{"war_id",ref},
                         {"casus_belli",casus},{"war_goal",key}};
            row.update(choice);
            GoalNames(b,row);
            if(const auto gate=PlayerGoal(b,goal,war);gate!=GoalAccess::Allowed){
                row.update({{"reason",GoalReason(gate)},{"can_submit",false}});
                if(gate==GoalAccess::Unknown)complete=false;
                else row.update({{"native_valid",false},{"currently_available",false}});
                page["checks"].push_back(std::move(row));
                continue;
            }
            DefensiveOrder order(b);bool valid{};Json decoded;
            if(order.Init(c,ref,goal)&&order.Check(valid)&&DecodeDefender(b,order.command,c,decoded)&&decoded==choice) {
                row["native_valid"]=valid;row["currently_available"]=valid;row["can_submit"]=valid;
                if(valid) {
                    row["arguments"]=std::move(choice);
                    page["options"].push_back(row);
                } else {
                    row["reason"]="native_defender_goal_rejected";
                    order.Explain(row);
                }
            }else {complete=false;row["reason"]="defensive_goal_validation_unavailable";}
        }
        page["checks"].push_back(std::move(row));
    }
    if(!f.Safe()||!LeadingDefender(b,war,ref,c,target,false))return fail("defensive_war_changed");
    page["total_count"]=goals.count;
    page["readback_complete"]=complete;
    page["returned_count"]=page["checks"].size();
    page["available_count_on_page"]=page["options"].size();
    page["has_more"]=i<goals.count;
    if(i<goals.count)page["next_offset"]=i;
    const bool full=complete&&!offset&&i==goals.count;
    page["all_candidates_checked"]=full;
    const bool any=!page["options"].empty();
    if(full||any)page["currently_available"]=any;
    page["candidate_state"]=any?"submittable":full?"native_rejected_all":complete?"partial_page":"readback_incomplete";
    return page;
}
