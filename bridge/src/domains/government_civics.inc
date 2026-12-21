// Native current-configuration checks adapted from the upstream MIT
// GovernmentManager and PR #5. Read-only probes never post a reform.
namespace civic {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
namespace fn=sdk::fn;
namespace rt=sdk::rt;
constexpr std::ptrdiff_t Key=0x20, Cost=0x80;
struct NativeText {std::uint64_t head[2]{};char data[16]{};std::uint64_t size{},capacity{15};};
static_assert(sizeof(NativeText)==0x30);

void Free(Ptr base,NativeText* text) noexcept {
    if(!text||text->capacity<16||engine::Pointer(base+fn::CString_Free)!=0x834820EC83485340ULL)return;
    __try {reinterpret_cast<void(*)(NativeText*)>(base+fn::CString_Free)(text);}
    __except(EXCEPTION_EXECUTE_HANDLER) {}
}
int Budget(Ptr base,Ptr country,bool& success) noexcept {
    success=false;
    if(engine::Pointer(base+fn::CCountry_CalcTotalCivicPoints)!=0x450000368C818B44ULL)return 0;
    __try {const auto n=reinterpret_cast<int(*)(Ptr)>(base+fn::CCountry_CalcTotalCivicPoints)(country);success=true;return n;}
    __except(EXCEPTION_EXECUTE_HANDLER) {return 0;}
}
int CanReform(Ptr base,Ptr country,NativeText* text) noexcept {
    if(engine::Pointer(base+fn::CCountry_CanChangeGovernment)!=0x57565508245c8948ULL)return -1;
    __try {
        const auto check=reinterpret_cast<bool(*)(Ptr,NativeText*)>(base+fn::CCountry_CanChangeGovernment);
        const bool valid=check(country,nullptr);
        if(!valid&&text)check(country,text);
        return valid?1:0;
    }
    __except(EXCEPTION_EXECUTE_HANDLER) {return -1;}
}
bool ReformCost(Ptr base,Ptr country,std::int64_t* cost) noexcept {
    if(!cost||engine::Pointer(base+fn::CCountry_CalcGovernmentReformCost)!=0x83485708245c8948ULL)return false;
    *cost=INT64_MIN;
    __try {return reinterpret_cast<std::int64_t*(*)(Ptr,std::int64_t*)>(base+fn::CCountry_CalcGovernmentReformCost)(country,cost)==cost&&*cost>=0;}
    __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
// 78B90F, 7F1C3C and 7F23B2 consult the same country rule for free
// reforms and the date exception. Zero price by itself is not evidence.
int ReformExemption(Ptr base,Ptr actor) noexcept {
    constexpr Ptr rule=0x629840,manager=0x3357A00;
    const auto registry=engine::Pointer(base+manager);
    if(!registry||engine::Pointer(base+rule)!=0x74894808245C8948ULL||
       engine::Pointer(base+0x78B90F)!=0x75C084FFE9DF2CE8ULL||
       engine::Pointer(base+0x7F1C3C)!=0x0FC084FFE37BFFE8ULL||
       engine::Pointer(base+0x7F23B2)!=0x74C084FFE37489E8ULL)return -1;
    __try {return reinterpret_cast<bool(*)(Ptr,unsigned,Ptr,Ptr)>(base+rule)(registry,0xD9,actor,0)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
const char* Probe(Ptr base,Ptr country,Ptr def,bool installed,NativeText* text,int& verdict) noexcept {
    alignas(16) std::byte configuration[0x100]{};
    bool constructed=false;
    const char* reason=nullptr;
    verdict=-1;
    // CChangeGovernmentCommand::IsValid 78C487 checks CanRemove directly.
    if(installed){
        constexpr Ptr CanRemove=0x59E050;
        if(engine::Pointer(base+CanRemove)!=0xe900000248c18148ULL)return "native_civic_remove_unavailable";
        __try {
            const auto check=reinterpret_cast<bool(*)(Ptr,Ptr,NativeText*)>(base+CanRemove);
            verdict=check(def,country,nullptr)?1:0;
            if(!verdict&&text)check(def,country,text);
        }
        __except(EXCEPTION_EXECUTE_HANDLER) {return "native_civic_remove_unavailable";}
        return nullptr;
    }
    if(engine::Pointer(base+fn::SEthicGovernmentConfiguration_ctor_country)!=0x8B4C20EC83485340ULL||
       engine::Pointer(base+fn::SEthicGovernmentConfiguration_dtor)!=0x83485708245C8948ULL||
       engine::Pointer(base+fn::CGovernmentCivicType_IsPossible)!=0x56415618246C8948ULL)
        return "native_civic_configuration_profile_unavailable";
    __try {
        reinterpret_cast<Ptr(*)(void*,Ptr)>(base+fn::SEthicGovernmentConfiguration_ctor_country)(configuration,country);
        constructed=true;
        const auto check=reinterpret_cast<bool(*)(Ptr,const void*,std::uint16_t,Ptr,NativeText*)>(base+fn::CGovernmentCivicType_IsPossible);
        verdict=check(def,configuration,1,country,nullptr)?1:0;
        if(!verdict&&text)check(def,configuration,1,country,text);
    } __except(EXCEPTION_EXECUTE_HANDLER) {reason="native_civic_condition_unavailable";}
    if(constructed){
        __try {reinterpret_cast<void(*)(void*)>(base+fn::SEthicGovernmentConfiguration_dtor)(configuration);}
        __except(EXCEPTION_EXECUTE_HANDLER) {verdict=-1;return "native_civic_configuration_cleanup_unconfirmed";}
    }
    return reason;
}
Json Truth(int value){return value<0?Json(nullptr):Json(value!=0);}
Json Points(Ptr def){int n{};return def&&engine::Read(def+Cost,n)?Json(n):Json(nullptr);}

Json AuthorityChangeFlag(Ptr base,Ptr definition){
    std::uint8_t value{};
    if(!definition||engine::Pointer(base+0x78BEBE)!=0x0F00000418A83844ULL||
       !engine::Read(definition+0x418,value)||value>1)return nullptr;
    return bool(value);
}
Json ExcludedFromCivics(Ptr base,Ptr definition){
    std::uint8_t value{};
    if(!definition||engine::Pointer(base+0x78C214)!=0x0F01000008A486F6ULL||
       !engine::Read(definition+0x8A4,value))return nullptr;
    return bool(value&1);
}

// 7F1E0E compares the country's government_date with the current CDate.
// An exemption can bypass this date, so only CanChangeGovernment answers
// whether a reform is actually permitted right now.
Json Cooldown(Ptr base,Ptr country){
    static_assert(fields::government_date==0x1DB8 && rt::CGameState_date_hours==0xC0);
    const auto world=engine::Pointer(base+sdk::glob::g_CurrentGameState);
    std::int32_t until{},now{};
    if(!world||engine::Pointer(base+0x7F1E0E)!=0x8B00001DB8C38148ULL||
       !engine::Read(country+fields::government_date,until)||
       !engine::Read(world+rt::CGameState_date_hours,now)||until<0||now<0||
       engine::Pointer(base+sdk::glob::g_CurrentGameState)!=world)return nullptr;
    return {{"until_hours",until?Json(until):Json(nullptr)},{"observed_hours",now},
            {"remaining_hours",until>now?until-now:0},{"date_pending",until>now},
            {"native_reform_exemption",Truth(ReformExemption(base,country))}};
}

struct AuthorityCatalog {
    static constexpr Ptr Database=sdk::glob::TGameDatabase_CGovernmentAuthorityTypeDatabase_pInstance;
    Ptr base{},db{},data{};
    Id count{};
    bool open(Ptr image){
        base=image;
        db=engine::Pointer(base+Database);
        if(!db||!engine::Read(db+rt::TGameDatabase_count,count)||!count||count>65536)return false;
        data=engine::Pointer(db+rt::TGameDatabase_items);
        return data!=0;
    }
    bool same()const{
        Id after{};
        return db&&data&&db==engine::Pointer(base+Database)&&data==engine::Pointer(db+rt::TGameDatabase_items)&&
            engine::Read(db+rt::TGameDatabase_count,after)&&count==after;
    }
    Ptr at(Id index)const{return index<count?engine::Pointer(data+index*sizeof(Ptr)):0;}
    const char* find(const std::string& key,Ptr& result,Id& index)const{
        result=0;
        bool complete=true;
        for(Id i=0;i<count;++i){
            const auto def=at(i);
            const auto value=engine::DefinitionKey(def);
            if(value.empty()){complete=false;continue;}
            if(value!=key)continue;
            if(result)return "government_authority_ambiguous";
            index=i;result=def;
        }
        if(!same()||!complete)return "government_authority_resolution_unconfirmed";
        return result?nullptr:"government_authority_not_found";
    }
};

struct Installed {
    Ptr gov{},data{};Id count{};
    bool open(Ptr country){
        gov=engine::Pointer(country+fields::government);
        if(!gov||!engine::Read(gov+0x34,count)||count>empire_reforms::MaxCivics)return false;
        data=engine::Pointer(gov+0x28);
        return !count||data;
    }
    bool same(Ptr country)const{
        Id current{};
        return gov==engine::Pointer(country+fields::government)&&data==engine::Pointer(gov+0x28)&&
            engine::Read(gov+0x34,current)&&count==current;
    }
};

// CChangeGovernmentCommand on the target PE: factory 7A1790, native
// IsValid 78BBF0, scalar deleting destructor 78B7F0. Execute 78B860
// reads the selected authority at +28 and ordered civic slots at +38/+44.
// The same private command layout is used for read preflight and for the
// explicitly authorized synchronous solo Execute. It is never posted here.
namespace change=sdk::cmd::change_government;
constexpr Ptr DraftCheck=0x78BBF0,DraftDelete=0x78B7F0,DraftExecute=0x78B860;

const char* DraftProfileError(Ptr base,bool execution) noexcept {
    const auto table=base+change::kVtableRva;
    if(!engine::EngineAllocatorProfile(base))
        return "government_command_allocator_profile_unavailable";
    if(engine::Pointer(table)!=base+DraftDelete||engine::Pointer(table+8*sizeof(Ptr))!=base+DraftCheck||
       engine::Pointer(table+9*sizeof(Ptr))!=base+DraftExecute)return "government_command_table_unavailable";
    if(engine::Pointer(base+change::kFactoryRva)!=0x000048B928EC8348ULL||
       engine::Pointer(base+change::kFactoryRva+9)!=0xC88B4801A4B602E8ULL)
        return "government_command_factory_profile_unavailable";
    if(engine::Pointer(base+DraftCheck)!=0x4810588948C48B48ULL)return "government_command_check_profile_unavailable";
    if(engine::Pointer(base+DraftDelete)!=0x83485708245C8948ULL)return "government_command_delete_profile_unavailable";
    if(execution&&!m56::effects::entry(base,DraftExecute,0x83485708245C8948ULL))
        return "government_command_execute_profile_unavailable";
    return nullptr;
}
bool DraftProfile(Ptr base) noexcept {return !DraftProfileError(base,true);}

// The no-text IsValid calls CanChangeGovernment before it examines a single
// proposed civic. Its false branch jumps straight to xor al,al. This is
// sufficient for today's availability but says nothing about compatibility
// once the country restriction expires.
bool ReformGateBlocks(Ptr base,int reform) noexcept {
    static_assert(fn::CCountry_CanChangeGovernment==0x7F1BF0);
    return reform==0&&engine::Pointer(base+0x78BC95)==0x75C08400065F56E8ULL&&
        engine::Pointer(base+0x78BC9C)==0x8C840FE4854D1075ULL&&
        engine::Pointer(base+0x78BCA1)==0x88400000098C840FULL&&
        engine::Pointer(base+0x78C633)==0x02D8249C8B48C032ULL;
}

const char* PrepareDraft(Ptr base,Id country,Ptr authority,const Ptr* entries,Id n,Ptr& cmd,bool execution) noexcept {
    if(const auto error=DraftProfileError(base,execution))return error;
    if(!authority||cmd||n>empire_reforms::MaxCivics||(n&&!entries))return "government_command_arguments_invalid";
    __try {
        cmd=reinterpret_cast<Ptr(*)()>(base+change::kFactoryRva)();
        if(!cmd||engine::Pointer(cmd)!=base+change::kVtableRva)return "government_command_factory_failed";
        auto& data=*reinterpret_cast<Ptr*>(cmd+0x38);
        auto& capacity=*reinterpret_cast<Id*>(cmd+0x40);
        auto& size=*reinterpret_cast<Id*>(cmd+0x44);
        if(data||capacity||size)return "government_command_civics_not_empty";
        if(n)data=reinterpret_cast<Ptr(*)(std::size_t)>(base+sdk::kRvaEngineAlloc)(n*sizeof(Ptr));
        if(n&&!data)return "government_command_civic_allocation_failed";
        for(Id i=0;i<n;++i)reinterpret_cast<Ptr*>(data)[i]=entries[i];
        capacity=size=n;
        *reinterpret_cast<Id*>(cmd+change::country)=country;
        *reinterpret_cast<Ptr*>(cmd+change::government)=authority;
        return nullptr;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return "government_command_construction_exception";}
}
void DestroyDraft(Ptr base,Ptr cmd) noexcept {
    if(!cmd||engine::Pointer(cmd)!=base+change::kVtableRva)return;
    __try {reinterpret_cast<Ptr(*)(Ptr,unsigned)>(base+DraftDelete)(cmd,1);}
    __except(EXCEPTION_EXECUTE_HANDLER) {}
}
int CheckDraft(Ptr base,Ptr cmd,NativeText* text) noexcept {
    __try {return reinterpret_cast<bool(*)(Ptr,NativeText*)>(base+DraftCheck)(cmd,text)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER) { return -1; }
}
// A reason buffer enables an engine path that reports multiple failed
// clauses. Preserve the no-text gate even if that diagnostic call differs.
int CheckWithReason(Ptr base,Ptr cmd,std::string& reason){
    const auto valid=CheckDraft(base,cmd,nullptr);
    if(valid==0){
        NativeText detail;
        CheckDraft(base,cmd,&detail);
        reason=engine::String(reinterpret_cast<Ptr>(&detail)+0x10);
        Free(base,&detail);
    }
    return valid;
}
Json Selectable(int verdict,int reform,bool priced,bool enough,bool quoted){
    if(verdict==0||reform==0||(priced&&!enough))return false;
    return verdict==1&&reform==1&&priced&&quoted?Json(true):Json(nullptr);
}
bool ExecuteDraft(Ptr base,Ptr cmd) noexcept {
    __try {reinterpret_cast<void(*)(Ptr)>(base+DraftExecute)(cmd);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}

Json CivicKeys(const std::vector<Ptr>& roster){
    Json values=Json::array();
    for(const auto def:roster)values.push_back(StringOrNull(engine::String(def+Key)));
    return values;
}

struct DraftOwner {
    Ptr base,object{};
    ~DraftOwner(){DestroyDraft(base,object);}
};

Json Draft(Ptr base,Ptr country,Id owner,const Json& params,Id offset,const std::function<bool()>* live=nullptr,
           Ptr* paired=nullptr){
    const auto fail=[](const char* reason){return Json{{"available",false},{"native_valid",nullptr},
        {"readback_complete",false},{"submitted",false},{"reason",reason}};};
    if(offset||params.contains("offset")||params.contains("limit"))return fail("civic_draft_not_paged");
    if(!country||engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,owner)!=country)return fail("civic_actor_unavailable");
    std::string authorityKey;
    std::map<std::string,Ptr> add;
    std::set<std::string> remove;
    std::vector<std::string> addOrder;
    for(const auto& [k,v]:params.items()){
        if(k=="civics"&&v==true)continue;
        if(k=="authority_key"&&v.is_string()){
            authorityKey=v.get<std::string>();
            if(authorityKey.empty()||authorityKey.size()>256||authorityKey.find('\0')!=authorityKey.npos||
               !engine::IsUtf8(authorityKey))return fail("government_authority_key_invalid");
            continue;
        }
        if((k!="add_civics"&&k!="remove_civics")||!v.is_array()||v.size()>empire_reforms::MaxCivics)
            return fail("civic_draft_fields");
        for(const auto& key:v){
            if(!key.is_string())return fail("civic_draft_fields");
            const auto& text=key.get_ref<const std::string&>();
            if(text.empty()||text.size()>256||text.find('\0')!=text.npos||!engine::IsUtf8(text))return fail("civic_draft_fields");
            if(k=="add_civics") {if(!add.emplace(text,0).second)return fail("duplicate_civic_key");addOrder.push_back(text);}
            else if(!remove.insert(text).second)return fail("duplicate_civic_key");
        }
    }
    if(add.empty()&&remove.empty()&&authorityKey.empty())return fail("civic_draft_requires_changes");
    for(const auto& key:addOrder)if(remove.contains(key))return fail("civic_add_remove_conflict");
    Installed roster;
    if(!roster.open(country))return fail("civic_roster_unavailable");
    const auto authority=engine::Pointer(roster.gov+sdk::ent::CGovernment::authority);
    if(!authority)return fail("civic_authority_unavailable");
    AuthorityCatalog authorities;
    Ptr selected=authority;Id selectedIndex{};
    if(!authorityKey.empty()){
        if(!authorities.open(base))return fail("government_authority_catalog_unavailable");
        if(const auto why=authorities.find(authorityKey,selected,selectedIndex))return fail(why);
        if(selected==authority&&add.empty()&&remove.empty())return fail("government_reform_no_change");
    }
    const auto previousAuthority=engine::DefinitionKey(authority);
    const auto previousType=Definition(roster.gov+government_fields::type);
    std::vector<Ptr> original,requested;
    std::set<Ptr> unique;
    for(Id i=0;i<roster.count;++i){
        const auto def=engine::Pointer(roster.data+i*sizeof(Ptr));
        if(!def||!unique.insert(def).second)return fail("civic_roster_unavailable");
        original.push_back(def);
        requested.push_back(def);
    }
    const auto db=engine::Pointer(base+sdk::glob::TGameDatabase_CGovernmentCivicTypeDatabase_pInstance);
    const auto data=db?engine::Pointer(db+rt::TGameDatabase_items):0;
    Id total{};
    if(!db||!engine::Read(db+rt::TGameDatabase_count,total)||total>65536||(total&&!data))return fail("civic_catalog_unavailable");
    std::map<std::string,Ptr> removed;
    bool complete=true;
    for(Id i=0;i<total;++i){
        const auto def=engine::Pointer(data+i*sizeof(Ptr));
        const auto key=def?engine::String(def+Key):std::string{};
        if(key.empty()){complete=false;continue;}
        if(auto it=add.find(key);it!=add.end()){
            if(it->second)return fail("civic_key_ambiguous");
            it->second=def;
        }
        if(remove.contains(key)&&!removed.emplace(key,def).second)return fail("civic_key_ambiguous");
    }
    for(const auto& [key,def]:removed){
        if(!unique.contains(def))return fail("civic_not_adopted");
        std::erase(requested,def);
    }
    if(removed.size()!=remove.size())return fail(complete?"civic_key_not_found":"civic_key_resolution_unconfirmed");
    for(const auto& key:addOrder){
        const auto def=add.at(key);
        if(!def)return fail(complete?"civic_key_not_found":"civic_key_resolution_unconfirmed");
        if(unique.contains(def))return fail("civic_already_adopted");
        requested.push_back(def);
    }
    if(requested.size()>empire_reforms::MaxCivics)return fail("civic_draft_capacity_unverified");
    const auto stable=[&]{
        Id after{};
        if(engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,owner)!=country||
            !roster.same(country)||engine::Pointer(roster.gov+sdk::ent::CGovernment::authority)!=authority||
            (!authorityKey.empty()&&(!authorities.same()||authorities.at(selectedIndex)!=selected||
               engine::DefinitionKey(selected)!=authorityKey))||
            engine::Pointer(base+sdk::glob::TGameDatabase_CGovernmentCivicTypeDatabase_pInstance)!=db||
            engine::Pointer(db+rt::TGameDatabase_items)!=data||!engine::Read(db+rt::TGameDatabase_count,after)||after!=total)return false;
        for(Id i=0;i<roster.count;++i)if(engine::Pointer(roster.data+i*sizeof(Ptr))!=original[i])return false;
        return true;
    };
    if(!stable())return fail("civic_configuration_changed_during_read");
    if(live&&!(*live)())return fail("full_strategy_required");
    bool priced=false,costComplete=true;
    const auto budget=Budget(base,country,priced);
    std::int64_t used{},quote{};
    for(const auto def:requested){int cost{};if(engine::Read(def+Cost,cost))used+=cost;else costComplete=false;}
    const auto quoted=ReformCost(base,country,&quote);
    DraftOwner command{base};
    std::string explanation;
    const auto prepareError=PrepareDraft(base,owner,selected,requested.data(),static_cast<Id>(requested.size()),
        command.object,live||paired);
    const auto verdict=prepareError?-1:CheckWithReason(base,command.object,explanation);
    const auto probeError=prepareError?prepareError:verdict<0?"government_command_check_exception":nullptr;
    if(!stable())return fail("civic_configuration_changed_during_read");
    const bool pointsKnown=priced&&costComplete&&used>=INT32_MIN&&used<=INT32_MAX;
    const bool enough=used<=budget;
    NativeText why;
    const auto reform=CanReform(base,country,&why);
    auto reformReason=engine::String(reinterpret_cast<Ptr>(&why)+0x10);
    Free(base,&why);
    if(!stable())return fail("civic_configuration_changed_during_read");
    const auto beforeKeys=CivicKeys(original),requestedKeys=CivicKeys(requested);
    const auto targetAuthority=engine::DefinitionKey(selected);
    const auto executionError=DraftProfileError(base,true);
    Json result={{"available",verdict>=0},{"native_valid",Truth(verdict)},
        {"command_probe_error",probeError?Json(probeError):Json(nullptr)},
        {"command_constructed",!prepareError},{"native_command_valid",Truth(verdict)},
        {"command_execute_profile_error",executionError?Json(executionError):Json(nullptr)},
        {"country_reform_gate_blocked",ReformGateBlocks(base,reform)},
        {"can_reform",Truth(reform)},{"reform_reason",StringOrNull(std::move(reformReason))},
        {"government_type_before",previousType},{"authority_before",StringOrNull(previousAuthority)},
        {"authority_requested",StringOrNull(targetAuthority)},{"authority_change_requested",selected!=authority},
        {"current_authority_change_enabled",AuthorityChangeFlag(base,authority)},
        {"requested_authority_change_enabled",AuthorityChangeFlag(base,selected)},
        {"civic_keys_before",beforeKeys},{"civic_keys_requested",requestedKeys},
        {"reform_cooldown",Cooldown(base,country)},
        {"points_sufficient",pointsKnown?Json(enough):Json(nullptr)},
        {"selectable",Selectable(verdict,reform,pointsKnown,enough,quoted)},
        {"native_explanation",StringOrNull(std::move(explanation))},
        {"reason",probeError?Json(probeError):verdict==0?Json("native_civic_draft_rejected"):
            reform<0?Json("government_reform_check_unavailable"):reform==0?Json("government_reform_blocked"):
            !quoted?Json("government_reform_cost_unavailable"):!pointsKnown?Json("civic_points_unavailable"):
            !enough?Json("insufficient_civic_points"):Json(nullptr)},
        {"points_total",priced?Json(budget):Json(nullptr)},{"draft_points_used",costComplete?Json(used):Json(nullptr)},
         {"reform_cost_unity_raw",quoted?Json(quote):Json(nullptr)},
        {"draft_civic_count",requested.size()},{"authority_changed",false},{"check_scope","exact_authority_and_civic_draft"},
         {"readback_complete",verdict>=0&&pointsKnown&&quoted&&reform>=0},{"submitted",false}};
    if(!live&&!paired)return result;
    result["status"]="unavailable_action";
    // The command validates special authority, civic and removal conditions,
    // but never sums the civic point budget. Unknown cost cannot authorize it.
    if(verdict!=1||reform!=1||!quoted||!pointsKnown||!enough)return result;
    if(paired){
        if(*paired||live||!ai_player::authority::Actor(base,owner,country)||!stable()||targetAuthority.empty())
            return fail("government_paired_context_unconfirmed");
        result["status"]="prepared";
        *paired=std::exchange(command.object,Ptr{});
        return result;
    }
    const auto world=engine::Pointer(base+sdk::glob::g_CurrentGameState);
    const auto before=charge::Read(base,world,owner);
    std::int64_t finalCost{};
    if(!world||!(*live)()||engine::Pointer(base+sdk::glob::g_CurrentGameState)!=world||
        !ai_player::authority::Actor(base,owner,country)||!stable()||!ReformCost(base,country,&finalCost)||
        finalCost!=quote||CheckDraft(base,command.object,nullptr)!=1)
        return fail("civic_configuration_changed_before_execute");
    // No retry after entering Execute. An exception can follow a real debit.
    result.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true},
        {"completion_confirmed",false},{"readback_complete",false},{"authority_changed",nullptr},
        {"reason","government_reform_execute_unconfirmed"}});
    if(!ExecuteDraft(base,command.object))return result;
    result["submitted"]=true;
    if(!(*live)()||engine::Pointer(base+sdk::glob::g_CurrentGameState)!=world||
        engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,owner)!=country)return result;
    const auto after=charge::Read(base,world,owner);
    const auto price=Json{{"unity",std::to_string(quote)}};
    result["cost_raw"]=price;
    result.update(charge::Compare(before,after,price));
    Installed landed;
    if(!landed.open(country))return result;
    const auto actualAuthority=engine::Pointer(landed.gov+sdk::ent::CGovernment::authority);
    result["authority_after"]=StringOrNull(engine::DefinitionKey(actualAuthority));
    result["authority_changed"]=actualAuthority?Json(actualAuthority!=authority):Json(nullptr);
    result["government_type_after"]=Definition(landed.gov+government_fields::type);
    result["reform_cooldown_after"]=Cooldown(base,country);
    if(landed.count!=requested.size()||actualAuthority!=selected)return result;
    for(Id i=0;i<landed.count;++i)if(engine::Pointer(landed.data+i*sizeof(Ptr))!=requested[i])return result;
    if(!landed.same(country)||engine::Pointer(landed.gov+government_fields::authority)!=selected||
       engine::Pointer(base+sdk::glob::g_CurrentGameState)!=world||!(*live)())return result;
    result.update({{"status","completed"},{"completed",true},{"government_configuration_confirmed",true},
        {"completion_confirmed",true},{"readback_complete",true},{"reason",nullptr},
        {"civic_keys_after",requestedKeys}});
    return result;
}

Json Authorities(Ptr base,Ptr country,Id owner,const Json& params,Id offset,Id limit){
    const auto fail=[](const char* reason){return Json{{"available",false},{"readback_complete",false},{"reason",reason}};};
    for(const auto& [k,v]:params.items()){
        if((k=="offset"||k=="limit")&&v.is_number_integer()&&v>=0&&v<=0x100000)continue;
        if((k=="civics"||k=="authorities")&&v==true)continue;
        return fail("government_authority_query_fields");
    }
    Installed roster;
    AuthorityCatalog catalog;
    if(!limit||!country||engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,owner)!=country||
       !roster.open(country)||!catalog.open(base))return fail("government_authority_catalog_unavailable");
    const auto active=engine::Pointer(roster.gov+government_fields::authority);
    if(!active)return fail("civic_authority_unavailable");
    std::vector<Ptr> current;
    std::int64_t used{},quote{};
    bool priced=false,costComplete=true;
    for(Id i=0;i<roster.count;++i){
        const auto def=engine::Pointer(roster.data+i*sizeof(Ptr));
        if(!def||std::find(current.begin(),current.end(),def)!=current.end())return fail("civic_roster_unavailable");
        current.push_back(def);
        int cost{};
        if(engine::Read(def+Cost,cost))used+=cost;else costComplete=false;
    }
    const auto budget=Budget(base,country,priced);
    const auto quoted=ReformCost(base,country,&quote);
    NativeText why;
    const auto reform=CanReform(base,country,&why);
    auto reformReason=engine::String(reinterpret_cast<Ptr>(&why)+0x10);
    Free(base,&why);
    Json rows=Json::array();
    bool complete=true;
    const bool blocked=ReformGateBlocks(base,reform);
    const auto profileError=DraftProfileError(base,false);
    const char* firstError=nullptr;
    auto i=offset;
    for(;i<catalog.count&&i-offset<(std::min)(limit,8u);++i){
        const auto def=catalog.at(i);
        auto key=engine::DefinitionKey(def);
        if(!def||key.empty()||key.size()>256){complete=false;continue;}
        const bool installed=def==active;
        int valid=-1;
        std::string reason;
        const char* probeError=nullptr;
        // A known country-wide prohibition establishes selectability only.
        // Preserve a failed individual read instead of substituting that
        // prohibition for the missing per-authority IsValid result.
        if(!installed){
            DraftOwner command{base};
            probeError=PrepareDraft(base,owner,def,current.data(),roster.count,command.object,false);
            if(!probeError){
                valid=CheckWithReason(base,command.object,reason);
                if(valid<0)probeError="government_command_check_exception";
            }
            if(valid<0){
                complete=false;
                if(!firstError)firstError=probeError;
            }
        }
        const auto localized=engine::Localize(base,key);
        rows.push_back({{"catalog_index",i},{"authority_key",key},{"key",std::move(key)},
            {"localized_name",StringOrNull(localized)},{"adopted",installed},
            {"authority_change_enabled",AuthorityChangeFlag(base,def)},
            {"native_check_scope",installed?"current_authority":"exact_authority_draft"},
            {"command_probe_error",probeError?Json(probeError):Json(nullptr)},
            {"native_command_valid",Truth(valid)},
            {"native_valid",Truth(valid)},{"native_explanation",StringOrNull(std::move(reason))},
            {"selectable",installed?Json(false):Selectable(valid,reform,priced&&costComplete,used<=budget,quoted)}});
    }
    if(!roster.same(country)||!catalog.same()||engine::Pointer(roster.gov+government_fields::authority)!=active||
       engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,owner)!=country)return fail("civic_configuration_changed_during_read");
    for(Id j=0;j<roster.count;++j)if(engine::Pointer(roster.data+j*sizeof(Ptr))!=current[j])
        return fail("civic_configuration_changed_during_read");
    return {{"available",true},{"authority",StringOrNull(engine::DefinitionKey(active))},
        {"authority_options",std::move(rows)},{"current_civic_keys",CivicKeys(current)},
        {"country_reform_gate_blocked",blocked},
        {"reason",firstError?Json(firstError):Json(nullptr)},
        {"command_probe_profile_error",profileError?Json(profileError):Json(nullptr)},
        {"authority_drafts_checked",complete},
        {"current_authority_change_enabled",AuthorityChangeFlag(base,active)},
        {"check_scope","authority_change_keep_current_civics"},{"can_reform",Truth(reform)},
        {"reform_reason",StringOrNull(std::move(reformReason))},{"reform_cooldown",Cooldown(base,country)},
        {"reform_cost_unity_raw",quoted?Json(quote):Json(nullptr)},
        {"points_total",priced?Json(budget):Json(nullptr)},{"points_used",costComplete?Json(used):Json(nullptr)},
        {"readback_complete",complete&&priced&&costComplete&&reform>=0&&quoted},
        {"total_count",catalog.count},{"offset",offset},{"next_offset",i<catalog.count?Json(i):Json(nullptr)}};
}

Json Page(Ptr base,Ptr country,Id owner,const Json& params,Id offset,Id limit){
    const auto fail=[](const char* reason){return Json{{"available",false},{"readback_complete",false},{"reason",reason}};};
    for(const auto& [k,v]:params.items()){
        if((k=="offset"||k=="limit")&&v.is_number_integer()&&v>=0&&v<=0x100000)continue;
        if(k=="civics"&&v==true)continue;
        if(k=="civic_key"&&v.is_string()&&!v.get_ref<const std::string&>().empty()&&v.get_ref<const std::string&>().size()<=256)continue;
        return fail("civic_query_fields");
    }
    const auto exact=params.value("civic_key","");
    if(!limit||(!exact.empty()&&offset))return fail("civic_query_fields");
    Installed roster;
    if(!roster.open(country)||engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,owner)!=country)
        return fail("civic_roster_unavailable");
    const auto active=engine::Pointer(roster.gov+government_fields::authority);
    if(!active)return fail("civic_authority_unavailable");
    std::set<Ptr> owned;
    std::vector<Ptr> current;
    std::int64_t used{};
    bool costComplete=true,priced=false;
    Json adopted=Json::array();
    for(Id i=0;i<roster.count;++i){
        const auto def=engine::Pointer(roster.data+i*sizeof(Ptr));
        if(!def||!owned.insert(def).second)return fail("civic_roster_unavailable");
        current.push_back(def);
        auto cost=Points(def);
        if(cost.is_null())costComplete=false;else used+=cost.get<int>();
        adopted.push_back({{"key",StringOrNull(engine::String(def+Key))},{"point_cost",std::move(cost)}});
    }
    const auto budget=Budget(base,country,priced);
    std::int64_t reformCost{};
    const bool reformPriced=ReformCost(base,country,&reformCost);
    NativeText why;
    const auto reform=CanReform(base,country,&why);
    auto reformReason=engine::String(reinterpret_cast<Ptr>(&why)+0x10);
    Free(base,&why);
    Json rows=Json::array();
    const auto db=engine::Pointer(base+sdk::glob::TGameDatabase_CGovernmentCivicTypeDatabase_pInstance);
    const auto data=engine::Pointer(db+rt::TGameDatabase_items);
    Id total{},after{};
    if(!db||!engine::Read(db+rt::TGameDatabase_count,total)||total>65536||(total&&!data))return fail("civic_catalog_unavailable");
    auto i=offset;
    bool complete=true;
    for(;i<total&&(exact.empty()?i-offset<(std::min)(limit,12u):true);++i){
        const auto def=engine::Pointer(data+i*sizeof(Ptr));
        const auto key=def?engine::String(def+Key):std::string{};
        if(key.empty()||key.size()>256){complete=false;continue;}
        if(!exact.empty()&&exact!=key)continue;
        if(!exact.empty()&&!rows.empty())return fail("civic_key_ambiguous");
        const bool installed=owned.contains(def);
        NativeText condition;
        int native{};
        const auto error=Probe(base,country,def,installed,exact.empty()?nullptr:&condition,native);
        auto reason=exact.empty()?std::string{}:engine::String(reinterpret_cast<Ptr>(&condition)+0x10);
        Free(base,&condition);
        if(native<0)complete=false;
        const auto cost=Points(def);
        if(cost.is_null())complete=false;
        // CanRemove/IsPossible describe the individual rule. Probe the
        // resulting ordered configuration separately, including restrictions
        // on any remaining civics and the empire's present authority.
        auto next=current;
        if(installed)std::erase(next,def);else next.push_back(def);
        const auto draftCost=used+(installed?-1LL:1LL)*(cost.is_null()?0:cost.get<int>());
        const bool pointsKnown=priced&&costComplete&&!cost.is_null()&&draftCost>=INT32_MIN&&draftCost<=INT32_MAX;
        DraftOwner command{base};
        std::string draftReason;
        int draft=-1;
        auto commandError=PrepareDraft(base,owner,active,next.data(),static_cast<Id>(next.size()),command.object,false);
        if(!commandError){
            draft=exact.empty()?CheckDraft(base,command.object,nullptr):CheckWithReason(base,command.object,draftReason);
            if(draft<0)commandError="government_command_check_exception";
        }
        if(draft<0)complete=false;
        rows.push_back({{"key",key},{"civic_key",key},{"localized_name",StringOrNull(engine::Localize(base,key))},
            {"adopted",installed},{"point_cost",cost},{"catalog_index",i},
            {"check",installed?"remove_from_current_configuration":"add_to_current_configuration"},
            {"native_condition_met",Truth(native)},{"native_explanation",StringOrNull(std::move(reason))},
            {"excluded_from_reform_civics",ExcludedFromCivics(base,def)},
            {"probe_error",error?Json(error):Json(nullptr)},{"points_sufficient",pointsKnown?Json(draftCost<=budget):Json(nullptr)},
            {"command_probe_error",commandError?Json(commandError):Json(nullptr)},
            {"draft_points_used",pointsKnown?Json(draftCost):Json(nullptr)},{"native_valid",Truth(draft)},
            {"draft_explanation",StringOrNull(std::move(draftReason))},
            {"selectable",Selectable(draft,reform,pointsKnown,draftCost<=budget,reformPriced)}});
    }
    if(!roster.same(country)||engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,owner)!=country||
        engine::Pointer(roster.gov+government_fields::authority)!=active||
        engine::Pointer(base+sdk::glob::TGameDatabase_CGovernmentCivicTypeDatabase_pInstance)!=db||
        engine::Pointer(db+rt::TGameDatabase_items)!=data||!engine::Read(db+rt::TGameDatabase_count,after)||after!=total)
        return fail("civic_configuration_changed_during_read");
    for(Id j=0;j<roster.count;++j)if(engine::Pointer(roster.data+j*sizeof(Ptr))!=current[j])
        return fail("civic_configuration_changed_during_read");
    if(!exact.empty()&&rows.empty())return fail(complete?"civic_key_not_found":"civic_key_resolution_unconfirmed");
    return {{"available",true},{"current_civics",std::move(adopted)},{"civic_options",std::move(rows)},
        {"authority",Definition(roster.gov+government_fields::authority)},{"reform_cooldown",Cooldown(base,country)},
        {"check_scope","one_civic_change_keep_current_authority"},
        {"points_total",priced?Json(budget):Json(nullptr)},{"points_used",costComplete?Json(used):Json(nullptr)},
        {"points_free",priced&&costComplete?Json(budget-used):Json(nullptr)},
        {"can_reform",Truth(reform)},{"reform_reason",StringOrNull(std::move(reformReason))},
        {"reform_cost_unity_raw",reformPriced?Json(reformCost):Json(nullptr)},
        {"readback_complete",complete&&priced&&costComplete&&reform>=0&&reformPriced},
        {"total_count",exact.empty()?Json(total):Json(1)},{"offset",offset},{"next_offset",i<total?Json(i):Json(nullptr)}};
}
}
