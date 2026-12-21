// Adapted from Yidhar/stellaris-mcp's MIT-licensed GalaxyManager.
// The megastructure window submits CUpgradeMegastructureCommand directly.
// The engine checks the previous stage and pays using this object's economy scope.
namespace ai_player::special_native::upgrade {
namespace {
namespace spec=sdk::cmd::upgrade_megastructure_command;
namespace take=sdk::cmd::dismantle_megastructure_command;
namespace stop=sdk::cmd::abort_dismantle_megastructure_command;
namespace mega=ent::CMegaStructure;
namespace stage=ent::SMegaStructureUpgrade;
namespace db=sdk::db;
constexpr Address Check=0x7963d0, Execute=0x796470, Delete=0x1caf90;
static_assert(take::megastructure==stop::megastructure&&take::actor==stop::actor&&
              take::kSize==0x28&&stop::kSize==0x28);
struct Method {
    Address table,make,validate,run,destroy,prefix;
};
constexpr Method Upgrade{spec::kVtableRva,spec::kFactoryRva,Check,Execute,Delete,0x8d4870ec83485540ULL};
constexpr Method Dismantle{take::kVtableRva,take::kFactoryRva,0x1ed4f10,0x1ed4ea0,0x1cafd0,0x83485708245c8948ULL};
constexpr Method CancelDismantle{stop::kVtableRva,stop::kFactoryRva,0x1ed5100,0x1ed5090,0x1cafd0,0x8b4820ec83485340ULL};
const Method& MethodFor(std::string_view action) noexcept {
    return action=="dismantle"?Dismantle:action=="abort_dismantle"?CancelDismantle:Upgrade;
}

bool Profile(Address b,const Method& method=Upgrade) noexcept {
    const auto table=b+method.table;
    if(Pointer(table)!=b+method.destroy||Pointer(table+0x40)!=b+method.validate||
       Pointer(table+0x48)!=b+method.run||!m56::effects::entry(b,method.run,method.prefix))return false;
    if(method.table!=Upgrade.table){
        if(Pointer(b+method.make)!=0x28b928ec8348ULL)return false;
        if(method.table==Dismantle.table)return Pointer(b+method.validate)==0x74894808245c8948ULL&&
            Pointer(b+0x1ed4efd)==0x5c8b48fefd3ebee8ULL&&Pointer(b+0xea8ded)==0x480100000c2d81c6ULL&&
            Pointer(b+0xea8e52)==0xba000006e0838944ULL&&Pointer(b+0xea933f)==0xe8000001e0938d48ULL;
        return Pointer(b+method.validate)==0x83485708245c8948ULL&&Pointer(b+0x1ed50e8)==0xc48348fefd4483e9ULL&&
            Pointer(b+0xea9580)==0x480000000c2d81c6ULL&&Pointer(b+0xea9641)==0x45000001e0978d48ULL&&
            Pointer(b+0xea964e)==0x5c8b48ffa3871de8ULL;
    }
    return Pointer(b+Check)==0x8b4c30ec83485340ULL&&Pointer(b+spec::kFactoryRva)==0x30b928ec8348ULL&&
        Pointer(b+fn::CMegaStructureType_IsPotentiallyUpgradableFrom)==0x6c894808245c8948ULL;
}

Id Number(const json& p,const char* key,Id missing=InvalidId){
    const auto pos=p.find(key);
    if(pos==p.end())return missing;
    if(!pos->is_number_integer()||*pos<0||*pos>=InvalidId)return InvalidId;
    return pos->get<Id>();
}

struct Object {
    Address actor{},value{},type{},next{};
    Id owner{InvalidId},system{InvalidId},planet{InvalidId},queue{InvalidId};
    std::string key,target;
    std::int64_t progress{},required{};
    Id dismantleActor{InvalidId},dismantleFinish{InvalidId};
    std::int64_t dismantleProgress{},dismantleRequired{};
    std::int32_t halted{};
    std::uint8_t frozen{},dismantling{};
};

bool Coordinates(Address object,std::int64_t& x,std::int64_t& y) noexcept {
    return Read(object+mega::coordinate+cc::x,x)&&Read(object+mega::coordinate+cc::y,y);
}

std::optional<std::vector<Id>> OwnedRoster(Address actor){
    const auto row=actor+ent::CCountry::owned_megastructures;
    Address data{};Id count{};
    if(!actor||!Read(row+rt::CPdxArray_count,count)||count>16384||
       (count&&(!Read(row+rt::CPdxArray_data,data)||!data)))return {};
    std::vector<Id> out;out.reserve(count);
    for(Id i=0;i<count;++i){Id id{};if(!Read(data+sizeof(Id)*i,id))return {};if(id!=InvalidId)out.push_back(id);}
    std::sort(out.begin(),out.end());
    if(std::adjacent_find(out.begin(),out.end())!=out.end())return {};
    return out;
}

enum class Reference { Unknown, Original, Absent, Replaced };
Reference OriginalReference(Address b,const Witness& w) noexcept {
    const auto table=engine::OpenReferenceTable(b,db::CMegaStructure);
    const auto index=w.id&rt::TPdxRef_index_mask;
    if(!table.slots)return Reference::Unknown;
    if(index>=table.capacity)return Reference::Unknown;
    Address object{};Id id{};
    if(!Read(table.slots+Address(index)*rt::TPdxRefDatabase_slot_size+rt::TPdxRefDatabase_slot_object,object))
        return Reference::Unknown;
    if(!object)return Reference::Absent;
    if(!Read(object+rt::CMegaStructure_id,id))return Reference::Unknown;
    return id==w.id&&object==w.object?Reference::Original:Reference::Replaced;
}

bool Intel(Address b,Address actor,Address system) noexcept {
    __try {
        const auto level=reinterpret_cast<std::uint8_t(*)(Address,Address)>(b+fn::CCountry_GetIntelLevel)(actor,system);
        return level>=2&&level<=4;
    } __except(EXCEPTION_EXECUTE_HANDLER) { return false; }
}

int TypeActive(Address b,Address def) noexcept {
    if(!def)return 0;
    const auto call=Pointer(Pointer(def)+8);
    if(call<b||call-b>=0x2200000)return -1;
    __try { return reinterpret_cast<bool(*)(Address)>(call)(def)?1:0; }
    __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}

std::optional<Object> View(Address b,Id country,Id id,bool requireOwner=true){
    Object result;
    result.actor=Resolve(b,sdk::db::CCountry,rt::CCountry_id,country);
    result.value=Resolve(b,sdk::db::CMegaStructure,rt::CMegaStructure_id,id);
    if(!authority::Actor(b,country,result.actor)||!result.value||!Read(result.value+mega::owner,result.owner)||
       !Read(result.value+mega::coordinate+cc::origin,result.system))return {};
    if(result.owner!=country){
        const auto system=Resolve(b,sdk::db::CGalacticObject,rt::CGalacticObject_id,result.system);
        if(requireOwner||!system||!Intel(b,result.actor,system))return {};
    }
    std::uint8_t killed{};
    if(!Read(result.value+mega::killed,killed)||killed||
       !Read(result.value+mega::type,result.type)||!Read(result.value+stage::upgrade_to,result.next)||
       !Read(result.value+mega::planet,result.planet)||!Read(result.value+mega::build_queue,result.queue)||
       !Read(result.value+mega::is_dismantling,result.dismantling)||result.dismantling>1)return {};
    if(result.dismantling&&result.owner==country){
        if(!Read(result.value+mega::dismantle_actor,result.dismantleActor)||
           !Read(result.value+mega::dismantle_finish_date,result.dismantleFinish)||
           !Read(result.value+mega::dismantle_progress,result.dismantleProgress)||result.dismantleProgress<0||
           !Read(result.type+0x5b8,result.dismantleRequired)||result.dismantleRequired<0)return {};
    }
    result.key=engine::DefinitionKey(result.type);
    const auto active=TypeActive(b,result.next);
    if(active<0||result.key.empty())return {};
    if(active){
        result.target=engine::DefinitionKey(result.next);
        if(result.target.empty()||!Read(result.value+stage::progress,result.progress)||result.progress<0||
           !Read(result.next+0x5b0,result.required)||result.required<0||
           !Read(result.value+stage::halted,result.halted)||!Read(result.value+stage::indefinitely_halted,result.frozen))return {};
    }
    return result;
}

int Potential(Address b,Address type,const Object& object) noexcept {
    __try {
        return reinterpret_cast<bool(*)(Address,Address,Address)>(b+fn::CMegaStructureType_IsPotentiallyUpgradableFrom)(
            type,object.actor,object.value)?1:0;
    } __except(EXCEPTION_EXECUTE_HANDLER){ return -1; }
}

std::optional<Choices> ChoicesFor(Address b,const Object& object,std::string_view type={}){
    Definitions catalog;
    if(!Profile(b)||!catalog.Open(b,glob::TGameDatabase_CMegaStructureTypeDatabase_pInstance))return {};
    Choices result;
    for(Id i=0;i<catalog.count;++i){
        const auto definition=catalog.At(i);
        if(!definition)continue;
        auto key=engine::DefinitionKey(definition);
        if(key.empty()||(!type.empty()&&key!=type))continue;
        const auto offered=Potential(b,definition,object);
        if(offered<0)return {};
        if(offered)result.push_back({std::move(key),definition,0});
    }
    return result;
}

bool NativeCost(Address b,const Unit& unit,Table& table) noexcept {
    __try {
        Functions(b).cost(&unit,&table,Scale,false);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){ return false; }
}

json Cost(Address b,Id country,const Object& object,Address type) {
    Definitions defs;
    if(!defs.Open(b,glob::TGameDatabase_CStrategicResourceDatabase_pInstance))return nullptr;
    std::vector<std::int64_t> values(defs.count);
    Table table{nullptr,{values.data(),defs.count,defs.count},nullptr,{b+FixedAllocator,values.data(),defs.count}};
    table.holder=&table.storage;
    table.allocator=&table.stack;
    Unit unit{country,InvalidId,object.value+rt::CMegaStructure_economic_scope,type};
    if(!NativeCost(b,unit,table)||table.holder!=&table.storage||table.allocator!=&table.stack||
       table.storage.data!=values.data()||table.storage.size!=defs.count)return nullptr;
    json result=json::object();
    for(Id i=0;i<defs.count;++i){
        if(!values[i])continue;
        auto key=engine::DefinitionKey(defs.At(i));
        if(key.empty()||result.contains(key))return nullptr;
        result[key]=std::to_string(values[i]);
    }
    return result;
}

// EA9E2F..EA9F1B in the game's own dismantle IsValid constructs a country
// scope whose FROM is this megastructure. Use the native zero-seed scope
// constructor and release on both temporary objects. No live scope is
// changed and no globally shared resource-calculation hook is required.
bool DismantleCostNative(Address b,Address type,Address scope,Table& amounts) noexcept {
    if(!scope||Pointer(b+0xea9e2f)!=0x010000020885c748ULL||
       Pointer(b+0xea9e52)!=0x040000009885c748ULL||Pointer(b+0xea9e78)!=0x48000000c8858948ULL||
       Pointer(b+0xea9f03)!=0x41000001b8c18148ULL||Pointer(b+0xea9f1b)!=0x8f8b49009a7b40e8ULL||
       Pointer(b+0x1851a60)!=0x575553182444894cULL||Pointer(b+0x1851ad7)!=0x0d840fc0843850ffULL)return false;
    __try {
        reinterpret_cast<void(*)(Address,Table*,Address,std::int64_t)>(b+0x1851a60)(type+0x1b8,&amounts,scope,Scale);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
json DismantleCost(Address b,Id country,Id id,const Object& o){
    Definitions defs;
    if(o.owner!=country||!authority::Actor(b,country,o.actor)||!Profile(b,Dismantle)||
       !defs.Open(b,glob::TGameDatabase_CStrategicResourceDatabase_pInstance))return nullptr;
    std::vector<std::int64_t> values(defs.count);
    Table table{nullptr,{values.data(),defs.count,defs.count},nullptr,{b+FixedAllocator,values.data(),defs.count}};
    table.holder=&table.storage;table.allocator=&table.stack;
    native_scope::Pair scopes;
    if(!scopes.Open(b,{native_scope::Country,country},{native_scope::Megastructure,id})||
       !DismantleCostNative(b,o.type,scopes.Root(),table)||!scopes.Stable()||table.holder!=&table.storage||
       table.allocator!=&table.stack||table.storage.data!=values.data()||table.storage.size!=defs.count||
       !authority::Actor(b,country,o.actor)||Resolve(b,db::CMegaStructure,rt::CMegaStructure_id,id)!=o.value||
       Pointer(o.value+mega::type)!=o.type)return nullptr;
    json amounts=json::object();
    for(Id i=0;i<defs.count;++i){
        if(!values[i])continue;
        const auto key=engine::DefinitionKey(defs.At(i));
        if(values[i]<0||key.empty()||amounts.contains(key))return nullptr;
        amounts[key]=std::to_string(values[i]);
    }
    return amounts;
}

struct CommandOwner {
    Address base{},pointer{};
    const Method* method{&Upgrade};
    ~CommandOwner(){
        if(!pointer)return;
        __try { reinterpret_cast<void(*)(Address,unsigned)>(base+method->destroy)(pointer,1); }
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool Create(Id country,Id id,Address type,const Method& op=Upgrade) noexcept {
        if(pointer||!Profile(base,op))return false;
        method=&op;
        __try {
            pointer=reinterpret_cast<Address(*)()>(base+op.make)();
            if(!pointer||Pointer(pointer)!=base+op.table)return false;
            if(op.table==Upgrade.table){
                *reinterpret_cast<Id*>(pointer+spec::paying_country)=country;
                *reinterpret_cast<Id*>(pointer+spec::object)=id;
                *reinterpret_cast<Address*>(pointer+spec::type)=type;
            }else{
                *reinterpret_cast<Id*>(pointer+take::megastructure)=id;
                *reinterpret_cast<Id*>(pointer+take::actor)=country;
            }
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){ return false; }
    }
    int Validate(void* explanation=nullptr) const noexcept {
        __try { return reinterpret_cast<bool(*)(Address,void*)>(base+method->validate)(pointer,explanation)?1:0; }
        __except(EXCEPTION_EXECUTE_HANDLER){ return -1; }
    }
    bool Run() const noexcept {
        __try { reinterpret_cast<void(*)(Address)>(base+method->run)(pointer);return true; }
        __except(EXCEPTION_EXECUTE_HANDLER){ return false; }
    }
};

std::string Explanation(const CommandOwner& command){
    engine::detail::CString reason{};
    reason.text.capacity=15;
    command.Validate(&reason);
    auto text=engine::String(reinterpret_cast<Address>(&reason.text));
    if(reason.text.capacity>15)engine::detail::FreeName(command.base+fn::CString_Free,&reason);
    return text;
}

json State(const Object& object){
    if(object.target.empty())return nullptr;
    return {{"target_type",object.target},{"progress_raw",std::to_string(object.progress)},
        {"progress_needed_raw",std::to_string(object.required)},
        {"progress_percent",object.required?json(100.0*double((std::min)(object.progress,object.required))/double(object.required)):json(nullptr)},
        {"progress_days",double(object.progress)/Scale},{"halted",object.halted!=0},{"indefinitely_halted",object.frozen!=0}};
}

json DismantleState(const Object& o,Id country){
    if(!o.dismantling||o.owner!=country)return nullptr;
    return {{"actor_id",o.dismantleActor==InvalidId?json(nullptr):json(o.dismantleActor)},
        {"finish_date_hours",o.dismantleFinish==InvalidId?json(nullptr):json(o.dismantleFinish)},
        {"progress_raw",std::to_string(o.dismantleProgress)},{"progress_needed_raw",std::to_string(o.dismantleRequired)},
        {"progress_days",double(o.dismantleProgress)/Scale},
        {"progress_percent",o.dismantleRequired?json(100.0*double((std::min)(o.dismantleProgress,o.dismantleRequired))/
            double(o.dismantleRequired)):json(nullptr)}};
}
bool Eligible(const Object& o,Id country,bool abort) noexcept {
    return o.owner==country&&bool(o.dismantling)==abort&&(!abort||o.dismantleActor==country);
}
json DismantleOption(Address b,Id country,Id id,const Object& o,bool abort,bool enabled){
    const auto action=abort?"abort_dismantle":"dismantle";
    const auto& method=MethodFor(action);
    json row={{"action",action},{"megastructure_id",id},{"submission_supported",enabled&&Profile(b,method)},
        {"native_valid",nullptr},{"cost_raw",nullptr}};
    if(!Eligible(o,country,abort)){
        row["reason"]=abort?"no_current_dismantle_by_controlled_empire":"already_dismantling";
        return row;
    }
    if(abort)row["refund_quote_raw"]=lifecycle::DismantlePrice(b,o.value);
    else{
        row["cost_raw"]=DismantleCost(b,country,id,o);
        if(row.at("cost_raw").is_null())row["cost_reason"]="native_dismantle_scope_unverified";
        std::int64_t duration{};
        if(Read(o.type+0x5b8,duration)&&duration>=0)row["progress_needed_raw"]=std::to_string(duration);
    }
    CommandOwner command{b};
    const int valid=command.Create(country,id,0,method)?command.Validate():-1;
    if(valid<0){row["reason"]="native_validation_unavailable";return row;}
    row["native_valid"]=valid==1;
    if(!valid){
        auto why=Explanation(command);
        row["reason"]=why.empty()?json("native_dismantle_action_rejected"):json(std::move(why));
    }else if(enabled)row["arguments"]={{"action",action},{"megastructure_id",id},{"commit",true}};
    return row;
}

json Reject(const char* reason,const char* status="unavailable_action"){
    return {{"status",status},{"reason",reason},{"submitted",false}};
}
}

json Page(Address b,Id country,const json& p,bool submission,bool dismantle,bool abort){
    for(const auto& [key,value]:p.items())if(key!="megastructure_id"&&key!="type"&&key!="offset"&&key!="limit")return nullptr;
    const auto id=Number(p,"megastructure_id"),offset=Number(p,"offset",0),limit=Number(p,"limit",8);
    if(id==InvalidId||offset==InvalidId||!limit||limit>16||(p.contains("type")&&!p.at("type").is_string()))return nullptr;
    const auto object=View(b,country,id,false);
    if(!object)return {{"available",false},{"reason","megastructure_outside_authorized_view"},{"megastructure_id",id}};
    const auto owned=object->owner==country;
    json out={{"available",true},{"megastructure_id",id},{"type",object->key},
        {"system_id",object->system==InvalidId?json(nullptr):json(object->system)},
        {"planet_id",object->planet==InvalidId?json(nullptr):json(object->planet)},{"owner_id",object->owner},
        {"localized_name",engine::PersistentName(b,object->value+mega::name)},
        {"upgrade",State(*object)},{"dismantling",bool(object->dismantling)},{"options",json::array()},
        {"country_id",country},{"submission_supported",owned&&submission&&Profile(b)},{"offset",offset}};
    if(!owned)return out;
    out["build_queue_id"]=object->queue==InvalidId?json(nullptr):json(object->queue);
    out["native_observers"]={{"upgrade_finish",lifecycle::finishing.load()},
        {"nested_replacement",lifecycle::finishing.load()&&lifecycle::creating.load()&&lifecycle::killing.load()},
        {"ownership_transition",lifecycle::transferring.load()},{"dismantle_finish",lifecycle::killing.load()},
        {"dismantle_abort",lifecycle::aborting.load()},{"dismantle_credit_before_script",lifecycle::beforeAbortScript.load()}};
    out["dismantle"]=DismantleState(*object,country);
    if(!p.contains("type")&&!offset){
        out["dismantle_option"]=DismantleOption(b,country,id,*object,false,dismantle);
        out["abort_dismantle_option"]=DismantleOption(b,country,id,*object,true,abort);
    }
    const auto choices=ChoicesFor(b,*object,p.value("type",std::string{}));
    if(!choices){out["options_available"]=false;return out;}
    out.update({{"options_available",true},{"total_count",choices->size()},{"next_offset",nullptr}});
    const auto end=std::min<std::size_t>(std::size_t(offset)+limit,choices->size());
    for(std::size_t i=offset;i<end;++i){
        const auto& option=choices->at(i);
        CommandOwner command{b};
        const int valid=command.Create(country,id,option.type)?command.Validate():-1;
        json row={{"megastructure_id",id},{"target_type",option.key},{"type",option.key},{"localized_name",engine::Localize(b,option.key)},
            {"cost_raw",Cost(b,country,*object,option.type)},{"native_valid",valid<0?json(nullptr):json(valid==1)}};
        std::int64_t required{};
        if(Read(option.type+0x5b0,required)&&required>=0)row["progress_needed_raw"]=std::to_string(required);
        if(valid==0){const auto why=Explanation(command);if(!why.empty())row["reason"]=why;}
        if(valid==1&&submission)row["arguments"]={{"action","upgrade"},{"megastructure_id",id},{"type",option.key},{"commit",true}};
        out["options"].push_back(std::move(row));
    }
    if(end<choices->size())out["next_offset"]=end;
    return out;
}

json Prepare(Address b,Id country,const json& p,Address& command){
    for(const auto& [key,value]:p.items())if(key!="action"&&key!="megastructure_id"&&key!="type"&&key!="commit"&&key!="confirm")
        return Reject("megastructure_upgrade_fields","invalid_request");
    const auto id=Number(p,"megastructure_id");
    if(command||id==InvalidId||!p.contains("action")||!p.at("action").is_string()||
       !p.contains("commit")||p.at("commit")!=true)return Reject("megastructure_action_fields","invalid_request");
    const auto& action=p.at("action").get_ref<const std::string&>();
    if(!Action(action)||(action=="upgrade"?(!p.contains("type")||!p.at("type").is_string()||p.at("type")==""):
       p.contains("type")))return Reject("megastructure_action_fields","invalid_request");
    const auto object=View(b,country,id);
    if(!object)return Reject("owned_megastructure_required","invalid_target");
    if(action!="upgrade"){
        const bool abort=action=="abort_dismantle";
        if(!Eligible(*object,country,abort))return Reject(abort?"no_current_dismantle_by_controlled_empire":"already_dismantling");
        CommandOwner native{b};
        const auto valid=native.Create(country,id,0,MethodFor(action))?native.Validate():-1;
        if(valid!=1){
            auto result=Reject(valid==0?"native_megastructure_dismantle_rejected":"native_validation_unavailable");
            if(valid==0)result["native_explanation"]=Explanation(native);
            return result;
        }
        json out={{"status","prepared"},{"action",action},{"megastructure_id",id},{"current_type",object->key},
            {"target_type",object->key},{"cost_raw",nullptr}};
        if(abort)out["refund_quote_raw"]=lifecycle::DismantlePrice(b,object->value);
        else out["cost_raw"]=DismantleCost(b,country,id,*object);
        command=native.pointer;native.pointer=0;
        return out;
    }
    if(!object->target.empty())return Reject("megastructure_upgrade_in_progress");
    const auto choices=ChoicesFor(b,*object,p.at("type").get_ref<const std::string&>());
    if(!choices||choices->size()!=1)return Reject("native_upgrade_candidate_unavailable");
    const auto& choice=choices->front();
    CommandOwner native{b};
    const auto valid=native.Create(country,id,choice.type)?native.Validate():-1;
    if(valid!=1){
        auto result=Reject(valid==0?"native_megastructure_upgrade_rejected":"native_validation_unavailable");
        if(valid==0)result["native_explanation"]=Explanation(native);
        return result;
    }
    command=native.pointer;
    native.pointer=0;
    return {{"status","prepared"},{"cost_raw",Cost(b,country,*object,choice.type)},{"megastructure_id",id},{"target_type",choice.key}};
}

bool Decode(Address b,Id country,Address command,json& arguments){
    Id actor{},id{};
    const auto table=Pointer(command);
    if(table==b+take::kVtableRva||table==b+stop::kVtableRva){
        const bool abort=table==b+stop::kVtableRva;
        if(!command||!Profile(b,abort?CancelDismantle:Dismantle)||
           !Read(command+take::actor,actor)||actor!=country||!Read(command+take::megastructure,id))return false;
        const auto object=View(b,country,id);
        if(!object||!Eligible(*object,country,abort))return false;
        arguments={{"action",abort?"abort_dismantle":"dismantle"},{"megastructure_id",id},{"commit",true}};
        return true;
    }
    if(!command||Pointer(command)!=b+spec::kVtableRva||!Read(command+spec::paying_country,actor)||actor!=country||
       !Read(command+spec::object,id)||!View(b,country,id))return false;
    auto key=engine::DefinitionKey(Pointer(command+spec::type));
    if(key.empty())return false;
    arguments={{"action","upgrade"},{"megastructure_id",id},{"type",std::move(key)},{"commit",true}};
    return true;
}

bool Capture(Address b,Id country,const json& arguments,Witness& witness){
    witness={};
    witness.id=Number(arguments,"megastructure_id");
    const auto object=View(b,country,witness.id);
    witness.action=arguments.value("action","");
    if(!object||!Action(witness.action))return false;
    witness.world=Pointer(b+glob::g_CurrentGameState);
    witness.object=object->value;
    witness.owner=object->actor;witness.country=country;
    witness.original_type=object->type;
    witness.queue_object=lifecycle::Queue(b,object->queue,country);
    witness.system=object->system;witness.planet=object->planet;witness.queue=object->queue;
    witness.coordinate_readable=Coordinates(object->value,witness.x,witness.y);
    witness.baseline_roster=OwnedRoster(object->actor);
    if(witness.baseline_roster&&!std::binary_search(witness.baseline_roster->begin(),witness.baseline_roster->end(),witness.id))
        witness.baseline_roster.reset();
    witness.before=object->key;
    if(witness.action!="upgrade"){
        const bool abort=witness.action=="abort_dismantle";
        if(!witness.world||!Eligible(*object,country,abort)||!witness.coordinate_readable||
           !witness.baseline_roster||arguments.contains("type")||!Profile(b,MethodFor(witness.action)))return false;
        witness.target=witness.before;
        witness.target_type=object->type;
        if(abort){
            witness.dismantle_finish=object->dismantleFinish;
            witness.quote=lifecycle::DismantlePrice(b,object->value);
        }else witness.quote=DismantleCost(b,country,witness.id,*object);
        witness.funds=charge::Read(b,witness.world,country);
        lifecycle::Register(b,witness);
        return true;
    }
    if(!object->target.empty())return false;
    witness.target=arguments.value("type","");
    const auto target=ChoicesFor(b,*object,witness.target);
    if(!witness.world||witness.target.empty()||witness.before==witness.target||!target||target->size()!=1)return false;
    witness.target_type=target->front().type;
    witness.quote=Cost(b,country,*object,target->front().type);
    witness.funds=charge::Read(b,witness.world,country);
    lifecycle::Register(b,witness);
    return true;
}

namespace {
bool SameSite(Address b,const Object& now,const Witness& w,bool strictQueue){
    std::int64_t x{},y{};
    if(now.owner!=w.country||now.actor!=w.owner||now.system!=w.system||now.planet!=w.planet||
       !w.coordinate_readable||!Coordinates(now.value,x,y)||x!=w.x||y!=w.y)return false;
    if(now.queue!=w.queue)return !strictQueue&&w.action=="upgrade"&&now.value==w.object&&now.type==w.target_type&&
        w.queue==InvalidId&&lifecycle::Queue(b,now.queue,w.country);
    if(w.queue==InvalidId)return !strictQueue;
    return w.queue_object&&lifecycle::Queue(b,w.queue,w.country)==w.queue_object;
}
void NativeEvidence(json& out,const lifecycle::Result& data){
    out.update({{"transition_hours",data.hours},{"progress_at_transition_raw",std::to_string(data.progress)},
        {"required_at_transition_raw",std::to_string(data.required)},{"native_daily_transition",data.daily},
        {"native_original_removed",data.killed}});
    if(data.spawned)out["native_replacement_ambiguous"]=data.ambiguous;
}
json FollowDismantle(Address b,const Witness& w,Reference ref,const lifecycle::Result* event,json out){
    using lifecycle::Event;
    const bool abort=w.action=="abort_dismantle";
    out.update({{"dismantling",nullptr},{"dismantle",nullptr},{"refund_confirmed",nullptr}});
    if(event&&event->event==Event::Dismantled&&!abort){
        const auto current=OwnedRoster(w.owner);
        if(ref==Reference::Unknown||ref==Reference::Original||!current||
           std::binary_search(current->begin(),current->end(),w.id)){
            out["reason"]="native_dismantle_seen_waiting_for_owned_reference_removal";return out;
        }
        out.update({{"megastructure_state","completed"},{"completion_confirmed",true},{"dismantled",true},
            {"completion_basis","native_dismantle_finish_call_and_owned_reference_removed"},
            {"dismantling",false},{"refund_scope","completion_script_rewards_not_attributed"}});
        return out;
    }
    if(ref!=Reference::Original){
        out["reason"]="original_megastructure_missing_without_native_dismantle_witness";return out;
    }
    const auto now=View(b,w.country,w.id);
    if(!now||now->value!=w.object||now->type!=w.original_type||!SameSite(b,*now,w,false)){
        out["reason"]="dismantle_object_or_owner_changed";return out;
    }
    out.update({{"current_type",now->key},{"dismantling",bool(now->dismantling)},
        {"dismantle",DismantleState(*now,w.country)}});
    if(!now->dismantling){
        Id actor{};std::int64_t progress{};
        if(!Read(w.object+mega::dismantle_actor,actor)||actor==w.country||
           !Read(w.object+mega::dismantle_progress,progress)||progress){
            out["reason"]="dismantle_clear_incomplete";return out;
        }
        const bool observed=event&&(event->event==Event::Abort||event->event==Event::RuleAbort);
        if(!observed&&!abort){out["reason"]="dismantle_cleared_without_native_abort";return out;}
        if(abort){
            // There is no durable cancellation id. A later empty object
            // cannot retrospectively verify an unobserved abort command.
            out["reason"]="abort_requires_synchronous_clear";return out;
        }
        out.update({{"megastructure_state","cancelled"},{"cancellation_confirmed",true},
            {"cancellation_basis",event->event==Event::RuleAbort?"daily_dismantle_revalidation_failed":"native_dismantle_abort"}});
        if(event->refund.is_object())out.update(event->refund);
        return out;
    }
    if(!abort&&now->dismantleActor==w.country&&now->dismantleFinish!=InvalidId&&
       (w.dismantle_finish==InvalidId||w.dismantle_finish==now->dismantleFinish)&&!event)
        out["megastructure_state"]="executing";
    else out["reason"]="dismantle_transition_or_actor_changed";
    return out;
}
}
json Follow(Address b,Id country,const Witness& witness){
    const auto actor=Resolve(b,sdk::db::CCountry,rt::CCountry_id,country);
    if(country!=witness.country||actor!=witness.owner||Pointer(b+glob::g_CurrentGameState)!=witness.world||
       !authority::Actor(b,country,actor))return nullptr;
    const auto ref=OriginalReference(b,witness);
    json out={{"action",witness.action},{"megastructure_id",witness.id},{"current_type",nullptr},{"target_type",witness.target},
        {"original_type",witness.before},{"system_id",witness.system==InvalidId?json(nullptr):json(witness.system)},
        {"planet_id",witness.planet==InvalidId?json(nullptr):json(witness.planet)},
        {"build_queue_id",witness.queue==InvalidId?json(nullptr):json(witness.queue)},
        {"megastructure_state","outcome_unknown"},{"upgrade",nullptr},{"completion_confirmed",false},
        {"conversion_confirmed",nullptr},{"cancellation_confirmed",nullptr},{"replacement_candidate_id",nullptr}};
    out["original_reference_state"]=ref==Reference::Absent?"absent":ref==Reference::Replaced?"replaced":
        ref==Reference::Original?"present":"unreadable";
    const auto* event=witness.observation&&witness.observation->ready.load(std::memory_order_acquire)?
        &witness.observation->result:nullptr;
    if(event)NativeEvidence(out,*event);
    if(witness.action!="upgrade")return FollowDismantle(b,witness,ref,event,std::move(out));
    if(event&&event->event==lifecycle::Event::OwnerCleared){
        if(event->refund.is_object())out.update(event->refund);
        out.update({{"megastructure_state","interrupted"},{"cancellation_confirmed",true},
            {"cancellation_basis","native_ownership_change_cleared_upgrade"},{"refund_confirmed",nullptr},
            {"refund_scope","no_native_upgrade_refund_witness"},{"reason","upgrade_interrupted_by_ownership_change"}});
        return out;
    }
    if(ref!=Reference::Original){
        out["reason"]="original_megastructure_reference_unavailable";
        if(ref==Reference::Unknown||!witness.baseline_roster||!witness.coordinate_readable||witness.system==InvalidId)return out;
        const auto current=OwnedRoster(actor);
        if(!current||std::binary_search(current->begin(),current->end(),witness.id))return out;
        Id candidate=InvalidId;std::optional<bool> queueMatched;
        for(auto id:*current){
            if(std::binary_search(witness.baseline_roster->begin(),witness.baseline_roster->end(),id))continue;
            const auto value=Resolve(b,db::CMegaStructure,rt::CMegaStructure_id,id);
            Id owner{},system{},planet{},queue{};Address type{};std::int64_t x{},y{};
            if(!value||!Read(value+mega::owner,owner)||!Read(value+mega::coordinate+cc::origin,system))return out;
            if(owner!=country||system!=witness.system)continue;
            if(!Read(value+mega::planet,planet)||!Coordinates(value,x,y)||!Read(value+mega::type,type))return out;
            if(planet!=witness.planet||x!=witness.x||y!=witness.y)continue;
            const auto key=engine::DefinitionKey(type);
            if(key.empty())return out;
            if(key!=witness.target)continue;
            if(candidate!=InvalidId){out["reason"]="multiple_megastructure_replacement_candidates";return out;}
            candidate=id;
            if(witness.queue!=InvalidId&&Read(value+mega::build_queue,queue))queueMatched=queue==witness.queue;
        }
        if(candidate!=InvalidId){
            out["replacement_candidate_id"]=candidate;
            out["replacement_candidate_queue_matches"]=queueMatched?json(*queueMatched):json(nullptr);
            out["reason"]="new_owned_target_type_at_original_anchor_without_native_conversion_witness";
            if(event&&event->event==lifecycle::Event::Conversion&&event->created==candidate&&
               event->killed&&event->spawned&&!event->ambiguous&&queueMatched.value_or(false)){
                const auto replacement=View(b,country,candidate);
                if(replacement&&replacement->value==event->createdObject&&replacement->type==witness.target_type&&
                   SameSite(b,*replacement,witness,true)){
                    out.update({{"megastructure_state","completed"},{"current_type",replacement->key},
                        {"completion_confirmed",true},{"conversion_confirmed",true},{"successor_megastructure_id",candidate},
                        {"completion_basis","native_upgrade_nested_removal_creation_and_same_owned_queue"}});
                    out.erase("reason");
                }
            }
        }
        return out;
    }
    out["original_reference_state"]="present";
    const auto now=View(b,country,witness.id);
    if(!now||now->value!=witness.object||!SameSite(b,*now,witness,false)){
        out["reason"]="original_megastructure_or_queue_no_longer_readable_as_owned";return out;
    }
    const bool complete=now->type==witness.target_type&&now->key==witness.target&&witness.target!=witness.before&&
        (!event||event->event==lifecycle::Event::Finished);
    const bool running=!event&&now->type==witness.original_type&&now->key==witness.before&&
        now->next==witness.target_type&&now->target==witness.target;
    out.update({{"current_type",now->key},{"megastructure_state",complete?"completed":running?"executing":"outcome_unknown"},
        {"upgrade",State(*now)},{"completion_confirmed",complete}});
    if(complete&&witness.queue==InvalidId&&now->queue!=InvalidId)out["new_build_queue_id"]=now->queue;
    if(complete)out["completion_basis"]=event?"native_upgrade_finished_on_original_object":"original_megastructure_native_target_type";
    else if(!running)out["reason"]=now->key==witness.before&&now->target.empty()?
        "upgrade_stage_cleared_without_completion_or_cancellation_witness":"original_megastructure_stage_changed";
    return out;
}

bool Receipt(Address b,Id country,Witness& witness,json& effect){
    auto now=Follow(b,country,witness);
    if(witness.action=="abort_dismantle"){
        if(!now.is_object()||now.value("reason","")!="abort_requires_synchronous_clear"||
           now.at("dismantling")!=false||witness.dismantle_finish==InvalidId)return false;
        now.erase("reason");
        effect.update(now);
        effect.update({{"megastructure_state","completed"},{"completion_confirmed",true},{"completed",true},
            {"cancellation_confirmed",true},{"cancellation_basis","native_abort_cleared_actor_flag_and_progress"},
            {"aborted_finish_date_hours",witness.dismantle_finish}});
        const auto* event=witness.observation&&witness.observation->ready.load(std::memory_order_acquire)?
            &witness.observation->result:nullptr;
        if(event&&event->event==lifecycle::Event::Abort&&event->refund.is_object()&&
           event->refund.at("refund_quote_raw")==witness.quote)effect.update(event->refund);
        else effect.update(lifecycle::Refund(witness.funds,charge::Read(b,witness.world,country),witness.quote));
        return true;
    }
    if(witness.action=="dismantle"){
        if(!now.is_object()||now.at("megastructure_state")!="executing"||!now.at("dismantle").is_object()||
           now.at("dismantle").at("finish_date_hours").is_null()||now.at("dismantle").at("actor_id")!=country)return false;
        witness.dismantle_finish=now.at("dismantle").at("finish_date_hours").get<Id>();
        effect.update(now);
        const auto price=lifecycle::DismantlePrice(b,witness.object);
        const bool quoted=price.is_object();
        auto payment=charge::Compare(witness.funds,charge::Read(b,witness.world,country),quoted?price:json::object());
        if(!quoted)payment["charge_matches_quote"]=nullptr;
        effect.update(payment);
        effect.update({{"dismantle_started",true},{"completed",false},{"cost_raw",price},
            {"cost_source","native_dismantle_reserved_amounts"},{"native_dismantle_quote_raw",witness.quote},
            {"reservation_matches_dismantle_quote",quoted&&witness.quote.is_object()?json(witness.quote==price):json(nullptr)}});
        return true;
    }
    if(!now.is_object()||(now.at("megastructure_state")!="executing"&&now.at("megastructure_state")!="completed"))return false;
    effect.update(now);
    effect["upgrade_started"]=true;
    effect["completed"]=now.at("completion_confirmed");
    const bool quoted=witness.quote.is_object();
    effect["cost_raw"]=witness.quote;
    auto payment=charge::Compare(witness.funds,charge::Read(b,witness.world,country),quoted?witness.quote:json::object());
    if(!quoted)payment["charge_matches_quote"]=nullptr;
    effect.update(payment);
    return true;
}

json Watch::Start(Address b,Id country,std::uint64_t scope,std::string_view operation,const json& args,const std::function<bool()>& live){
    if(!scope||!live())return Reject("megastructure_authority_changed");
    const auto world=Pointer(b+glob::g_CurrentGameState);
    std::erase_if(orders_,[&](const Record& r){return r.witness.world!=world;});
    if(orders_.size()>=512)return Reject("megastructure_readback_capacity_reached");
    CommandOwner command{b};
    auto prepared=Prepare(b,country,args,command.pointer);
    if(!command.pointer)return prepared;
    command.method=&MethodFor(args.at("action").get_ref<const std::string&>());
    Witness witness;
    if(!Capture(b,country,args,witness)||command.Validate()!=1||!live())return Reject("native_megastructure_target_changed");
    const auto returned=command.Run();
    auto effect=prepared;
    effect.update({{"submitted",true},{"native_call_returned",returned},{"do_not_retry",true},
        {"status","outcome_unknown"},{"operation_phase","outcome_unknown"},{"country_id",country}});
    if(!Receipt(b,country,witness,effect)){
        auto initial=Follow(b,country,witness);
        if(initial.is_object())effect.update(initial);
        if(!effect.contains("reason"))effect["reason"]="megastructure_action_readback_unconfirmed";
        // Execute entered once. Retain the original witness even when the first
        // post-call sample cannot prove acceptance; never retry the command.
        if(witness.action!="abort_dismantle")
            orders_.push_back({scope,std::string(operation),std::move(witness),std::move(initial),{},0});
        return effect;
    }
    const bool complete=effect.at("completion_confirmed")==true;
    effect.update({{"status",complete?"completed":"accepted"},{"operation_phase",complete?"completed":"accepted"},
        {"native_accepted",true},{"readback_confirmed",complete}});
    if(!complete){
        auto first=Follow(b,country,witness);
        orders_.push_back({scope,std::string(operation),std::move(witness),std::move(first),{},0});
    }
    return effect;
}

void Watch::Sample(Address b,Id country,std::uint64_t scope,std::string_view date,json& events){
    std::erase_if(orders_,[&](Record& order){
        if(order.witness.world!=Pointer(b+glob::g_CurrentGameState))return true;
        if(!scope||order.scope!=scope||country!=order.witness.country)return false;
        auto view=Follow(b,country,order.witness);
        if(!view.is_object())return false;
        const auto state=view.at("megastructure_state").get<std::string>();
        if(state=="outcome_unknown"&&!date.empty()&&order.last_uncertain_day!=date){
            order.last_uncertain_day=date;++order.uncertain_days;
        }else if(state=="executing"){
            order.uncertain_days=0;order.last_uncertain_day.clear();
        }
        const bool expired=order.uncertain_days>=30;
        if(view==order.last&&!expired&&state!="completed"&&state!="cancelled"&&state!="interrupted")return false;
        order.last=view;
        if(expired)view["observation_window_ended"]=true;
        view.update({{"event","megastructure_"+order.witness.action+"_"+state},{"action",order.witness.action},
            {"method","order_build_special_expansion"},
            {"status",state},{"operation_id",order.operation},{"country_id",country},{"game_date",date},{"submitted",true},
            {"readback_confirmed",state=="completed"&&view.at("completion_confirmed")==true},{"urgent",state!="executing"}});
        events.push_back(std::move(view));
        return state=="completed"||state=="cancelled"||state=="interrupted"||expired;
    });
}
} // namespace ai_player::special_native::upgrade
