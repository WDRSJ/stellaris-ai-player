// 12ECB53..12ECD39 posts CDiploActionStartProxyWarCommand. Its 351E
// payload is separate from the 449A contacts-page action. That action has
// no serialized attacker list and cannot be sent as an ordinary proposal.
namespace proxy {
namespace command=sdk::cmd::diplo_action_start_proxy_war_command;
namespace dt=diplomatic_terms;
constexpr Address ActionTable=0x25A7620,ArrayTable=0x25A5B40,MemberTable=0x25A48D0,RecordTable=0x25B6E08;
constexpr Id Token=0x449A;
constexpr Address Registry=ent::CCountry::relations_manager+0x40;
struct Goal {
    Address table{},type{};
    Id parameters[3]{};
    std::uint16_t flags{},padding{};
};
struct Attacker {
    Address table{};
    Id country{},padding{};
    Goal goal;
};
struct Array {
    Address table{},data{};
    Id capacity{},count{};
    bool Open(Address b,Address at,Id cap)noexcept {
        return Read(at,*this)&&table==b+ArrayTable&&count<=cap&&count<=capacity&&(!count||data);
    }
    bool Same(Address at)const noexcept {
        return Pointer(at)==table&&dt::Is(at+8,data)&&dt::Is(at+0x10,capacity)&&dt::Is(at+0x14,count);
    }
};
static_assert(sizeof(Goal)==0x20&&sizeof(Attacker)==0x30&&sizeof(Array)==0x18&&command::kSize==0x40);
static_assert(offsetof(Attacker,country)==ent::NWar_SWarAttendantData::country&&
    offsetof(Attacker,goal)==ent::NWar_SWarAttendantData::attacker_war_goal);
inline bool Profile(Address b)noexcept {
    const auto v=b+command::kVtableRva;
    return Available(b)&&command::kVtableRva==0x25ABA38&&command::kFactoryRva==0xB020A0&&
        Pointer(v)==b+0xB00750&&Pointer(v+0x40)==b+0xB01720&&Pointer(v+0x48)==b+0xB00810&&
        Pointer(v+0xA0)==b+0xB01650&&Pointer(v+0xA8)==b+0xB016D0&&
        Pointer(b+0xB01650)==0x83485708245C8948ULL&&Pointer(b+0xB016D0)==0x746BF88341C28B48ULL&&
        Calls(b,0xB016B7,0xB01C50)&&
        Pointer(b+command::kFactoryRva)==0x000040B928EC8348ULL&&Pointer(b+0xB01720)==0x6C894808245C8948ULL&&
        m56::effects::entry(b,0xB00810,0x4154415756535540ULL)&&Pointer(b+0xB00750)==0x74894808245C8948ULL&&
        Pointer(b+ActionTable)==b+0xAD0190&&Pointer(b+ActionTable+0x38)==b+0xA4F460&&
        Pointer(b+ActionTable+0x48)==b+0xAEE780&&Pointer(b+ActionTable+0x50)==b+0xAE1B20&&
        Pointer(b+ActionTable+0x58)==b+0xAF6C20&&Pointer(b+ActionTable+0x198)==b+0xAF7060&&
        Pointer(b+MemberTable+0x10)==b+0xBAE230&&Pointer(b+RecordTable+0x10)==b+0xBAE2D0&&
        Pointer(b+GoalTable+0x10)==b+0x913810&&Pointer(b+ArrayTable)==b+0xAF6BA0&&
        Pointer(b+0x12ECB5E)==0x458900000410818BULL&&Pointer(b+0x12ECB64)==0x000414818BA74589ULL&&
        Pointer(b+0x12E9550)==0x850000042C816348ULL&&Pointer(b+0x12E9590)==0x4802070C51158B48ULL&&
        Pointer(b+0x12E9670)==0x4802070B71158B48ULL&&Pointer(b+0xAF8780)==0x74894810245C8948ULL&&
        Pointer(b+0xAFA560)==0x49D08B4D08EC8348ULL&&Pointer(b+0xAFA5BB)==0x4900002C40C74166ULL&&
        Pointer(b+0xAF6C20)==0x24548818245C8948ULL&&Pointer(b+0xAF7060)==0x5641554154415540ULL&&
        Pointer(b+0xB010A8)==0x0000304824848B49ULL&&Pointer(b+0xB0117F)==0x00003080248C8D49ULL&&
        Pointer(b+0xBC9040)==0x83485708245C8948ULL&&Pointer(b+0x12EBFF2)==0x00000002202444C7ULL&&
        Pointer(b+0x80BD30)==0x74894808245C8948ULL&&Pointer(b+0x5AC990)==0x74894808245C8948ULL&&
        Pointer(b+0x5ACC30)==0x74894808245C8948ULL&&Pointer(b+0xAD4690)==0x57565508245C8948ULL&&
        Calls(b,0x12EA641,0xAD4690)&&Calls(b,0x12EA65A,0x80BD30)&&Calls(b,0x12E9315,0x5ACC30)&&
        Calls(b,0x12EC003,0x917450)&&Calls(b,0x9174D8,0x5AC990)&&Calls(b,0x12E9886,0xAF7060)&&
        Calls(b,0x12ECB97,0xAF8780)&&Calls(b,0x12ECC7E,0xAF6C20)&&Calls(b,0xB01838,0xAF6C20)&&
        Calls(b,0xB0118E,0xBC8EC0)&&Calls(b,0xBC9082,0xAF8780)&&Calls(b,0xAF6F0A,0xAD4690);
}
// The same SDK goal constructor used by 12E9422 sets the three optional
// beneficiaries to engine nulls. Reject any packet that substitutes a
// different goal parameter even if its visible type key is the same.
bool InitGoal(Address b,Address type,Goal& goal)noexcept {
    __try {
        using Make=Goal*(*)(Goal*,Address);
        return reinterpret_cast<Make>(b+0x913770)(&goal,type)==&goal&&
            goal.table==b+GoalTable&&goal.type==type&&!goal.flags;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool BoundGoal(Address b,const Goal& value)noexcept {
    Goal expected;
    return value.type&&InitGoal(b,value.type,expected)&&value.table==expected.table&&!value.flags&&
        std::equal(std::begin(expected.parameters),std::end(expected.parameters),std::begin(value.parameters));
}
bool Attendees(Address b,Address array,Id actor,Id defender,Json& out) {
    Array rows;
    dt::Registry goals;
    if(!rows.Open(b,array,MaxProxyAttackers)||!rows.count||!goals.Open(b,sdk::glob::TGameDatabase_CWarGoalTypeDatabase_pInstance))
        return false;
    std::set<Id> seen{actor,defender};
    Json all=Json::array();
    for(Id i=0;i<rows.count;++i) {
        Attacker entry{};
        Id index{};
        if(!Read(rows.data+sizeof(Attacker)*i,entry)||entry.table!=b+MemberTable||entry.country==InvalidId||
           !seen.insert(entry.country).second||!BoundGoal(b,entry.goal)||!Read(entry.goal.type+8,index)||
           goals.At(index)!=entry.goal.type)return false;
        const auto key=goals.Name(index),cb=engine::DefinitionKey(Pointer(entry.goal.type+0x80));
        if(!dt::Key(key)||!dt::Key(cb))return false;
        all.push_back({{"country_id",entry.country},{"casus_belli",cb},{"war_goal",key}});
    }
    if(!goals.Stable()||!rows.Same(array))return false;
    out=std::move(all);
    return true;
}
bool Decode(Address b,Address object,Id c,Json& args) {
    Id target{};
    Json rows;
    if(!object||!Profile(b)||Pointer(object)!=b+command::kVtableRva||!dt::Is(object+0x20,c)||
       !Read(object+0x24,target)||!diplomacy::Known(b,c,target)||!Attendees(b,object+0x28,c,target,rows))return false;
    for(const auto& row:rows)if(!diplomacy::Known(b,c,row.at("country_id").get<Id>()))return false;
    args={{"action",ProxyAction},{"target_country_id",target},{"attackers",std::move(rows)}};
    return true;
}
void Release(Address object,Address destroy)noexcept {
    __try {if(object)reinterpret_cast<Address(*)(Address,unsigned)>(destroy)(object,1);}
    __except(EXCEPTION_EXECUTE_HANDLER){}
}
bool Append(Address b,Address at,const Attacker* entries,Id count)noexcept {
    Array initial,filled;
    if(!entries||!count||count>MaxProxyAttackers||!initial.Open(b,at,0)||initial.data||initial.capacity)return false;
    __try {
        reinterpret_cast<void(*)(Address,Id,const Attacker*,Id)>(b+0xAF8780)(at,0,entries,count);
        return filled.Open(b,at,count)&&filled.count==count;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
// Private actions only. A preview never allocates any engine order on behalf
// of another country. The proxy command's own implementation creates those.
struct Action {
    Address b{},object{},destructor{};
    explicit Action(Address base):b(base){}
    Action(const Action&)=delete;
    ~Action(){Release(object,destructor);}
    bool Open(Address type,Address actor,Address target,bool proxy)noexcept {
        if(!b||!type||!actor||!target||object)return false;
        const auto table=b+(proxy?ActionTable:declareTable);
        const auto destroy=b+(proxy?0xAD0190:0xACE3D0);
        if(Pointer(table)!=destroy)return false;
        __try {
            const auto created=reinterpret_cast<Address(*)(Address,Address,Address)>
                (b+sdk::fn::NDiplomacyUtil_CreateDiplomaticAction)(type,actor,target);
            if(!created||Pointer(created)!=table)return false;
            object=created;destructor=destroy;
            Id from{},to{};
            return Pointer(object+0x40)==type&&Read(actor+sdk::rt::CCountry_id,from)&&Read(target+sdk::rt::CCountry_id,to)&&
                dt::Is(object+0x20,from)&&dt::Is(object+0x24,to);
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Potential()const noexcept {
        __try {
            return reinterpret_cast<bool(*)(Address,void*)>(b+0xAEE780)(object,nullptr)&&
                reinterpret_cast<bool(*)(Address,void*)>(b+0xAE1B20)(object,nullptr);
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Measure(dt::ResourceTable* table)const noexcept {
        __try {
            reinterpret_cast<void(*)(Address,dt::ResourceTable*)>(b+0xAF7060)(object,table);
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Price(Json& data)const {
        dt::Registry resources;
        if(!resources.Open(b))return false;
        std::vector<std::int64_t> values(resources.count);
        dt::ResourceTable table{nullptr,{values.data(),resources.count,resources.count},nullptr,
            {b+0x25366A0,values.data(),resources.count}};
        table.holder=&table.storage;table.allocator=&table.stack;
        if(!Measure(&table)||table.holder!=&table.storage||table.allocator!=&table.stack||
           table.storage.data!=values.data()||table.storage.size!=resources.count||
           table.storage.capacity!=resources.count)return false;
        Json raw=Json::object(),cost=Json::object();
        for(Id i=0;i<resources.count;++i)if(values[i]) {
            auto key=resources.Name(i);
            if(key.empty()||cost.contains(key))return false;
            raw[key]=std::to_string(values[i]);cost[key]=static_cast<double>(values[i])/dt::Scale;
        }
        if(!resources.Stable())return false;
        data.update({{"cost",std::move(cost)},{"cost_raw",std::move(raw)},{"cost_complete",true}});
        return true;
    }
};
struct Command {
    Address b{},object{};
    explicit Command(Address base):b(base){}
    Command(const Command&)=delete;
    ~Command(){Release(object,b+0xB00750);}
    bool Make(Id actor,Id target,const Attacker* participants,Id count)noexcept {
        __try {
            const auto created=reinterpret_cast<Address(*)()>(b+command::kFactoryRva)();
            if(!created||Pointer(created)!=b+command::kVtableRva)return false;
            object=created;
            if(!dt::Is(object+0x20,InvalidId)||!dt::Is(object+0x24,InvalidId))return false;
            *reinterpret_cast<Id*>(object+0x20)=actor;
            *reinterpret_cast<Id*>(object+0x24)=target;
            return Append(b,object+0x28,participants,count);
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Check(bool& valid,void* text=nullptr)const noexcept {
        __try {valid=reinterpret_cast<bool(*)(Address,void*)>(b+0xB01720)(object,text);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Run()const noexcept {
        __try {reinterpret_cast<void(*)(Address)>(b+0xB00810)(object);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
bool AttackerRule(const Frame& f,Address declaration,Address attacker,bool& listed,bool& allowed,void* reason=nullptr)noexcept {
    // 12EA641 tests an empty declare-war action first, 12EA65A then
    // checks the proxy-specific trigger and availability of any goal.
    __try {
        using Test=bool(*)(Address,Address,Address,void*);
        listed=reinterpret_cast<bool(*)(Address,void*)>(f.base+0xAD4690)(declaration,nullptr);
        allowed=listed&&reinterpret_cast<Test>(f.base+0x80BD30)(attacker,f.from,f.to,reason);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool GoalRule(const Frame& f,Address attacker,Address goal,bool& visible,bool& allowed,void* text=nullptr)noexcept {
    // 12EBFF2 passes 2 to 917450. With this exact mode 9174D8 calls
    // potential with false, no type is suppressed at 9174E1..917506.
    // The selected row is checked separately at 12E9315.
    __try {
        using Test=bool(*)(Address,Address,Address,bool,void*);
        visible=reinterpret_cast<Test>(f.base+0x5AC990)(goal,attacker,f.to,false,nullptr);
        allowed=visible&&reinterpret_cast<Test>(f.base+0x5ACC30)(goal,attacker,f.to,false,text);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
struct Editor {
    const Frame& f;
    Action action;
    Address definition{},declare{};
    dt::Registry goals;
    explicit Editor(const Frame& context):f(context),action(f.base){}
    bool Open() {
        Definitions types;
        if(!Profile(f.base)||!f.Safe()||!types.Open(f.base,sdk::glob::TGameDatabase_CDiplomaticActionTypeDatabase_pInstance)||
           !goals.Open(f.base,sdk::glob::TGameDatabase_CWarGoalTypeDatabase_pInstance))return false;
        definition=types.Find(ProxyAction);declare=ActionType(f,false);
        return definition&&declare&&dt::Is(definition+0x88,Token)&&action.Open(definition,f.from,f.to,true);
    }
    bool Stable()const noexcept {
        return f.Safe()&&goals.Stable()&&Pointer(action.object)==f.base+ActionTable&&
            Pointer(action.object+0x40)==definition&&dt::Is(action.object+0x20,f.country)&&
            dt::Is(action.object+0x24,f.target);
    }
    // First contacts never become candidates. Enumerate the same direction
    // as 12EA54E: the instigator's relations, excluding the defender.
    bool Eligible(Id id,Address& attacker,bool& allowed,Json* row=nullptr,bool* visible=nullptr)const {
        if(id==f.country||id==f.target||!diplomacy::Known(f.base,f.country,id))return false;
        attacker=diplomacy::relations::Country(f.base,id);
        Action candidate(f.base);
        bool listed{};
        if(!attacker||!candidate.Open(declare,attacker,f.to,false)||
           !AttackerRule(f,candidate.object,attacker,listed,allowed))return false;
        if(visible)*visible=listed;
        if(row&&listed&&!allowed&&engine::semantic_detail::Profile(f.base)) {
            choice_message::Buffer explanation(f.base);
            bool recheck{},shown{};
            if(AttackerRule(f,candidate.object,attacker,shown,recheck,&explanation.data)&&shown&&!recheck) {
                auto why=explanation.text();
                if(!why.empty())(*row)["native_explanation"]=std::move(why);
            }
        }
        return Stable()&&diplomacy::relations::Country(f.base,id)==attacker;
    }
    bool Choice(Address attacker,Address goal,bool& visible,bool& allowed,Json* row=nullptr)const {
        if(!goal||!Pointer(goal+0x80)||!GoalRule(f,attacker,goal,visible,allowed))return false;
        if(row&&visible&&!allowed&&engine::semantic_detail::Profile(f.base)) {
            choice_message::Buffer explanation(f.base);
            bool stillVisible{},recheck{};
            if(GoalRule(f,attacker,goal,stillVisible,recheck,&explanation.data)&&stillVisible&&!recheck) {
                auto why=explanation.text();
                if(!why.empty())(*row)["native_explanation"]=std::move(why);
            }
        }
        return Stable();
    }
    bool Fill(const Json& entries,Command& native,Json& data) {
        if(!entries.is_array()||entries.empty()||entries.size()>MaxProxyAttackers)return false;
        std::set<Id> seen{f.country,f.target};
        std::vector<Attacker> actors;
        for(const auto& selection:entries) {
            Id id{},index{};
            if(!selection.is_object()||selection.size()!=3||!ParamRef(selection,"country_id",id)||
               !seen.insert(id).second||!selection.contains("war_goal")||!selection.at("war_goal").is_string()||
               !selection.contains("casus_belli")||!selection.at("casus_belli").is_string())return false;
            const auto& name=selection.at("war_goal").get_ref<const std::string&>();
            const auto& cause=selection.at("casus_belli").get_ref<const std::string&>();
            if(!dt::Key(name)||!dt::Key(cause))return false;
            const auto goal=goals.Resolve(name,index);
            bool allowed{},visible{};
            Address attacker{};
            if(!goal||engine::DefinitionKey(Pointer(goal+0x80))!=cause||
               !Eligible(id,attacker,allowed,&data)||!allowed||!Choice(attacker,goal,visible,allowed,&data)||!allowed) {
                data["invalid_attacker_index"]=actors.size();return false;
            }
            Attacker entry{};
            entry.table=f.base+MemberTable;entry.country=id;
            if(!InitGoal(f.base,goal,entry.goal))return false;
            actors.push_back(entry);
        }
        const auto count=static_cast<Id>(actors.size());
        return Stable()&&Append(f.base,action.object+0x50,actors.data(),count)&&
            native.Make(f.country,f.target,actors.data(),count);
    }
    bool Matches(const Command& native,const Json& p)const {
        Json decoded,costList;
        return Decode(f.base,native.object,f.country,decoded)&&decoded==p&&
            Attendees(f.base,action.object+0x50,f.country,f.target,costList)&&costList==p.at("attackers")&&Stable();
    }
};
struct Journal {
    Address data{};
    Id size{},capacity{};
    bool Open(Address country)noexcept {
        const auto slot=country+Registry;
        return country&&dt::Is(country+ent::CCountry::relations_manager+8,country)&&Read(slot+8,data)&&
            Read(slot+0x10,capacity)&&Read(slot+0x14,size)&&size<=capacity&&size<=65536&&(!size||data);
    }
    bool Same(Address country)const noexcept {
        const auto slot=country+Registry;
        return dt::Is(slot+8,data)&&dt::Is(slot+0x10,capacity)&&dt::Is(slot+0x14,size);
    }
};
bool Recorded(Address b,Address record,Id actor,Id target,const Json& attackers) {
    namespace proxyRecord=ent::NWar_SProxyWarData;
    Json decoded;
    return Pointer(record)==b+RecordTable&&dt::Is(record+proxyRecord::instigator,actor)&&
        dt::Is(record+proxyRecord::defender,target)&&Attendees(b,record+proxyRecord::attackers,actor,target,decoded)&&
        decoded==attackers;
}
} // namespace proxy
bool ProxyProfile(Address b)noexcept {return proxy::Profile(b);}
bool DecodeProxy(Address b,Address command,Id c,Json& params) {
    return proxy::Decode(b,command,c,params);
}
bool CaptureProxy(Address b,Id c,const Json& params,Json& before) {
    Id target{};
    if(!ProxyProfile(b)||params.size()!=3||!params.contains("action")||params.at("action")!=std::string(ProxyAction)||
       !ParamRef(params,"target_country_id",target)||!params.contains("attackers")||
       !params.at("attackers").is_array()||params.at("attackers").empty()||
       params.at("attackers").size()>MaxProxyAttackers)return false;
    const auto owner=diplomacy::relations::Country(b,c);
    proxy::Journal journal;
    if(!diplomacy::Known(b,c,target)||!journal.Open(owner)||!journal.Same(owner))return false;
    before={{"request",params},{"country_id",c},{"registered_count",journal.size}};
    return true;
}
bool ProxyResult(Address b,Id c,const Json& params,const Json& before,Json& effect) {
    Id count{},target{};
    if(!ProxyProfile(b)||!before.is_object()||!before.contains("request")||before.at("request")!=params||
       before.value("country_id",InvalidId)!=c||!ParamRef(before,"registered_count",count)||
       !ParamRef(params,"target_country_id",target)||!params.contains("attackers"))return false;
    const auto owner=diplomacy::relations::Country(b,c);
    proxy::Journal journal;
    // B0117F..B0118E appends a 0x30-byte NWar::SProxyWarData after
    // dispatching the declarations. Neither declaration success nor the
    // foreign empires' subsequent war state is inferred from this record.
    if(!journal.Open(owner)||journal.size!=count+1||
       !proxy::Recorded(b,journal.data+0x30ull*count,c,target,params.at("attackers"))||
       !journal.Same(owner)||diplomacy::relations::Country(b,c)!=owner)return false;
    effect.update(params);
    effect.update({{"proxy_attacker_count",params.at("attackers").size()},{"proxy_war_confirmed",true},
        {"proxy_war_effect_source","instigator_registry_append_and_all_attacker_goals"},
        {"completion_scope","proxy_war_initiation"},{"individual_war_outcomes_confirmed",nullptr},
        {"completion_confirmed",true},{"readback_confirmed",true},{"do_not_retry",true}});
    return true;
}
namespace proxy {
std::string Draft(Frame f,const Json& params,bool submit,Json& data,Address* detach) {
    const auto fail=[&](const char* reason,const char* status="invalid_target"){
        data["reason"]=reason;return std::string(status);
    };
    data={{"action",ProxyAction},{"target_country_id",f.target},{"country_id",f.country},{"quote_only",!submit},
        {"submission_supported",false},{"submitted",false},{"native_valid",nullptr},{"currently_available",false},
        {"cost_complete",false},{"cost",nullptr},{"completion_confirmed",false},{"proxy_war_confirmed",nullptr}};
    if(!params.is_object()||params.size()!=3||!params.contains("action")||params.at("action")!=std::string(ProxyAction)||
       !params.contains("attackers")||!params.contains("target_country_id")||params.at("target_country_id")!=f.target)
        return fail("proxy_war_fields","invalid_request");
    Editor editor(f);
    Command command(f.base);
    if(!editor.Open())return fail("proxy_war_profile_or_contacts_unavailable","unavailable_action");
    data["submission_supported"]=true;
    if(!editor.action.Potential()||!editor.Stable())return fail("proxy_war_not_offered");
    const auto& selected=params.at("attackers");
    if(!editor.Fill(selected,command,data)||!editor.Matches(command,params))
        return fail("proxy_attacker_or_goal_not_available");
    data["attackers"]=selected;
    bool valid{};
    if(!command.Check(valid)||!editor.Matches(command,params)||!editor.action.Price(data))
        return fail("proxy_war_quote_incomplete","unavailable_action");
    data["native_valid"]=valid;
    if(!valid) {
        if(engine::semantic_detail::Profile(f.base)) {
            choice_message::Buffer explanation(f.base);
            bool recheck{};
            if(command.Check(recheck,&explanation.data)&&!recheck&&editor.Matches(command,params)) {
                auto why=explanation.text();
                if(!why.empty())data["native_explanation"]=std::move(why);
            }
        }
        return fail("native_proxy_war_rejected");
    }
    if(!editor.Matches(command,params))return fail("proxy_war_selection_changed");
    data["currently_available"]=true;
    if(!submit)return "ok";
    if(f.paired) {
        if(!detach||*detach)return fail("proxy_paired_transport_required","invalid_request");
        *detach=command.object;command.object=0;
        return "ok";
    }
    Json before;
    if(!CaptureProxy(f.base,f.country,params,before)||!editor.Matches(command,params)||
       !command.Check(valid)||!valid||!editor.Matches(command,params))return fail("proxy_war_preconditions_changed");
    data["do_not_retry"]=true;
    const bool returned=command.Run();
    data["submitted"]=returned?Json(true):Json(nullptr);
    if(!f.Safe()||!ProxyResult(f.base,f.country,params,before,data)) {
        data["readback_confirmed"]=nullptr;
        data["readback_limit"]="instigator_registry_append_unconfirmed";
    }
    return returned?"ok":"outcome_unknown";
}
} // namespace proxy
std::string ProxyDraft(Address b,Address state,Id c,const Json& params,bool submit,Json& data) {
    Id target{};
    if(!ParamRef(params,"target_country_id",target))return "invalid_request";
    auto f=Context(b,state,c,target);
    std::uint8_t mp{};
    if(!submit)f.paired=Read(f.idler+sdk::rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    auto status=proxy::Draft(f,params,submit,data,nullptr);
    return !submit&&status=="invalid_target"?"ok":status;
}
bool PrepareProxy(Address b,Id c,const Json& params,Address& command) {
    Id target{};
    if(command||!ParamRef(params,"target_country_id",target))return false;
    auto f=Context(b,Pointer(b+sdk::glob::g_CurrentGameState),c,target);
    f.paired=true;
    Json data;
    return proxy::Draft(f,params,true,data,&command)=="ok"&&command;
}
Json ProxyPage(Address b,Address state,Id c,Id target,Id offset,Id limit,Id attacker) {
    const bool goals=attacker!=InvalidId;
    Json page={{"query",goals?"proxy_war_goals":"proxy_attackers"},{"country_id",c},{"target_country_id",target},
        {"proxy_war",true},{"max_attackers",MaxProxyAttackers},{"offset",offset},{"limit",limit},
        {"checks",Json::array()},{"options",Json::array()},{"currently_available",nullptr},
        {"next_offset",nullptr},{"readback_complete",false},{"action",ProxyAction},
        {"availability_scope","individual_selection_requires_complete_command_quote"}};
    if(goals)page["attacker_country_id"]=attacker;
    const auto fail=[&](const char* why) {
        page["reason"]=why;page["options"].clear();page["checks"].clear();
        return page;
    };
    auto f=Context(b,state,c,target);
    std::uint8_t mp{};
    f.paired=Read(f.idler+sdk::rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    proxy::Editor editor(f);
    if(!limit||limit>32||!editor.Open())return fail("proxy_war_profile_or_contacts_unavailable");
    if(!editor.action.Potential()) {
        page["currently_available"]=false;
        return fail("proxy_war_not_offered");
    }
    Id total{};
    bool complete=true;
    const auto append=[&](Json row,bool allowed) {
        if(total++<offset||page.at("checks").size()>=limit)return;
        row["index"]=total-1;row["currently_available"]=allowed;row["native_valid"]=allowed;
        if(allowed)page["options"].push_back(row);
        page["checks"].push_back(std::move(row));
    };
    if(goals) {
        Address actor{};bool eligible{};
        if(!editor.Eligible(attacker,actor,eligible)||!eligible)return fail("ineligible_proxy_attacker");
        for(Id i=0;i<editor.goals.count;++i) {
            const auto at=editor.goals.At(i);
            if(!at){complete=false;continue;}
            if(!Pointer(at+0x80))continue;
            Json row=Json::object();
            bool visible{},allowed{};
            const bool selected=total>=offset&&page.at("checks").size()<limit;
            if(!editor.Choice(actor,at,visible,allowed,selected?&row:nullptr)){complete=false;continue;}
            if(!visible)continue;
            auto key=editor.goals.Name(i),cause=engine::DefinitionKey(Pointer(at+0x80));
            if(!proxy::dt::Key(key)||!proxy::dt::Key(cause)){complete=false;continue;}
            row.update({{"country_id",attacker},{"casus_belli",cause},{"war_goal",key}});
            if(selected)GoalNames(b,row);
            if(selected&&allowed)row["attacker"]={{"country_id",attacker},{"casus_belli",cause},{"war_goal",key}};
            append(std::move(row),allowed);
        }
        if(diplomacy::relations::Country(b,attacker)!=actor||!diplomacy::Known(b,c,attacker))
            return fail("proxy_attacker_changed");
    }else {
        diplomacy::relations::List list;
        if(!list.Open(f.from))return fail("proxy_contacts_unavailable");
        std::set<Id> seen;
        std::vector<Id> disabled;
        for(Id i=0;i<list.count;++i) {
            const auto row=list.At(i,c);
            if(!row.Communicated()||row.target==target)continue;
            if(!seen.insert(row.target).second){complete=false;continue;}
            Address actor{};bool eligible{},listed{};
            Json check=Json::object();
            if(!editor.Eligible(row.target,actor,eligible,nullptr,&listed)){complete=false;continue;}
            // The proxy UI omits states that cannot declare on this target.
            // Do not disclose their private reasons for failed declarations.
            if(!listed)continue;
            if(!eligible){disabled.push_back(row.target);continue;}
            check.update({{"country_id",row.target},{"attacker_country_id",row.target}});
            check["goals_query"]={{"proxy_war",true},{"target_country_id",target},{"attacker_country_id",row.target}};
            append(std::move(check),true);
        }
        // At 12EA858 the panel appends disabled, but visible, candidates
        // after its selectable group. Ask for a tooltip only on this page.
        for(Id id:disabled) {
            Json check={{"country_id",id},{"attacker_country_id",id},{"reason","proxy_requirements_not_met"}};
            if(total>=offset&&page.at("checks").size()<limit) {
                Address actor{};bool eligible{},listed{};
                if(!editor.Eligible(id,actor,eligible,&check,&listed)||!listed||eligible)
                    return fail("proxy_attacker_changed");
            }
            append(std::move(check),false);
        }
        if(!list.Stable(f.from))return fail("proxy_contacts_changed");
    }
    if(!editor.Stable())return fail("proxy_war_selection_changed");
    const auto next=offset+page.at("checks").size();
    page.update({{"next_offset",next<total?Json(next):Json(nullptr)},{"has_more",next<total},
        {"returned_count",page.at("checks").size()},{"total_count",total},{"readback_complete",complete},
        {"currently_available",!page.at("options").empty()?Json(true):
            !offset&&complete&&next>=total?Json(false):Json(nullptr)}});
    return page;
}
