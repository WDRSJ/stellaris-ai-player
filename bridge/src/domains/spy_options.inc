namespace {
J Rejected(const char* reason){
    return {{"available",false},{"readback_complete",false},{"reason",reason},{"rows",J::array()},{"next_offset",nullptr}};
}
J Description(const Frame& f,const Selection& s) {
    const auto localized=engine::Localize(f.b,s.key);
    J row={{"network_id",f.ref},{"target_country_id",f.partner},{"operation_key",s.key},
        {"localized_name",localized.empty()?J(nullptr):J(localized)},{"native_visible",true},
        {"spy_target_type",targetNames[s.mode]},{"selectable",false},{"native_valid",nullptr}};
    DescribeType(f.b,s.type,row);
    return row;
}
int Allowed(const Frame& f,const Selection& s,void* why=nullptr)noexcept{
    __try{return reinterpret_cast<bool(*)(Ptr,Ptr,void*)>(f.b+0x5C1CB0)(s.type,f.network,why)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
void NetworkCheck(const Frame& f,const Selection& s,J& row){
    const int valid=Allowed(f,s);
    row["network_allowed"]=valid<0?J(nullptr):J(bool(valid));
    if(valid!=0)return;
    row["reason"]="network_requirements_not_met";
    if(engine::semantic_detail::Profile(f.b)){
        choice_message::Buffer why(f.b);
        if(Allowed(f,s,&why.data)==0){
            auto text=why.text();
            if(!text.empty())row["native_explanation"]=std::move(text);
        }
    }
}
// The target button (17550C1..175512D) builds a fresh scope from the
// offered reference, then calls the generic name formatter on that scope.
// Never dereference an arbitrary caller-supplied target to obtain a name.
J TargetName(Ptr b,const Target& candidate){
    if(Pointer(b+0x17550C1)!=0x08458B49104D8B41ULL||Pointer(b+0x17550D0)!=0x5C65894C5465894CULL||
       Pointer(b+0x1755121)!=0x8B4890FECD8A7AE8ULL||Pointer(b+0x42DBA0)!=0x8B4830EC83485340ULL||
       !engine::semantic_detail::Profile(b)||!ValidTarget(b,candidate))return nullptr;
    native_scope::Pair scope;
    if(!scope.Open(b,{candidate.kind,candidate.id}))return nullptr;
    choice_message::Buffer name(b);
    if(!engine::detail::BuildName(b+0x42DBA0,scope.Root(),&name.data)||!scope.Stable())return nullptr;
    auto text=name.text();
    return text.empty()?J(nullptr):J(std::move(text));
}
int AllowedTarget(Ptr b,Ptr type,const Target* target,void* why=nullptr)noexcept{
    __try{return reinterpret_cast<bool(*)(Ptr,const Target*,void*)>(b+0x5C2910)(type,target,why)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
void TargetDetails(const Frame& f,const Selection& s,const Target& candidate,J& row){
    row["spy_target_name"]=TargetName(f.b,candidate);
    // 16E54D4 enables the selector using +6B8, independently of the
    // network prerequisites. 1EE4CA3 consults the same trigger with text.
    const int valid=AllowedTarget(f.b,s.type,&candidate);
    row["target_allowed"]=valid<0?J(nullptr):J(bool(valid));
    if(valid==0&&engine::semantic_detail::Profile(f.b)){
        choice_message::Buffer why(f.b);
        if(AllowedTarget(f.b,s.type,&candidate,&why.data)==0){
            auto text=why.text();
            if(!text.empty())row["target_explanation"]=std::move(text);
        }
    }
}
// The active-operation panel evaluates the operation's own economic
// template (+18) and active modifiers (+140). Do not reuse the setup fee.
bool ActiveUpkeep(Ptr b,Ptr operation,tradition_quote::Table& table)noexcept {
    if(Pointer(b+0x1450CED)!=0x8548000186A0B841ULL||Pointer(b+0x1450CFB)!=0xC9334518244C8D49ULL||
       Pointer(b+0x1450D07)!=0x1F8B48000097A4E8ULL||Pointer(b+0x145A4B0)!=0x5756551024548948ULL||
       Pointer(b+0x145A86B)!=0x000008B9F0458D49ULL||Pointer(b+0x145A8A8)!=0xB900000094858D49ULL||
       Pointer(b+0x145A94F)!=0x000078B960458D49ULL)return false;
    __try{
        reinterpret_cast<void(*)(Ptr,tradition_quote::Table*,std::int64_t,void*)>(b+0x145A4B0)(
            operation+0x18,&table,100000,nullptr);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool ActivePower(Ptr b,Ptr operation,std::int64_t& power)noexcept{
    if(Pointer(b+0x1450D0F)!=0x4800000140858D4DULL||Pointer(b+0x1450D20)!=0x458D4CFF4494ABE8ULL||
       Pointer(b+0x89A1D0)!=0x8B4C30EC83485340ULL||Pointer(b+0x89A274)!=0xC38B48FFD28AC7E8ULL||
       Pointer(b+0x5C2D40)!=0x74894810245C8948ULL)return false;
    __try{
        return reinterpret_cast<std::int64_t*(*)(Ptr,std::int64_t*,Ptr)>(b+0x89A1D0)(
            operation,&power,operation+0x140)==&power;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
J ActiveFacts(const Frame& f,const Operation& current){
    J facts={{"spy_target_id",nullptr},{"spy_target_type",nullptr},{"spy_target_name",nullptr}};
    DescribeType(f.b,current.type,facts);
    auto name=engine::Localize(f.b,current.key);
    if(!name.empty())facts["localized_name"]=std::move(name);
    auto upkeep=tradition_quote::MeasurePrice(f.b,f.owner,f.c,[&](Ptr,Ptr,tradition_quote::Table& table){
        return ActiveUpkeep(f.b,current.object,table);
    },true);
    if(upkeep.value("available",false)){
        facts["upkeep"]=upkeep.at("cost");
        facts["upkeep_raw"]=upkeep.at("cost_raw");
    }
    facts["upkeep_available"]=upkeep.value("available",false);
    std::int64_t power{};
    facts["network_required_power_raw"]=ActivePower(f.b,current.object,power)?J(std::to_string(power)):J(nullptr);
    std::int64_t difficulty{};
    choice_message::Buffer hover(f.b);
    if(Difficulty(f,current.type,current.object+0x140,current.object,difficulty,
        engine::semantic_detail::Profile(f.b)?&hover.data:nullptr)){
        facts["adjusted_difficulty_raw"]=std::to_string(difficulty);
        const auto text=hover.text();
        if(!text.empty())facts["difficulty_explanation"]=text;
    }
    Target t;Id mode{};
    if(!TargetProfile(f.b)||!Read(current.object+op::target,t)||!Read(current.type+0x7E0,mode)||
       mode>=masks.size()||t.kind!=masks[mode]||!ValidTarget(f.b,t))return facts;
    facts["spy_target_type"]=targetNames[mode];
    // For external references whose visibility may have changed since
    // startup, require a current appearance in the native target browser.
    if(t.kind!=native_scope::Country||t.id!=f.partner){
        dt::Registry defs;
        Selection s;
        Id index{};
        if(!defs.Open(f.b,sdk::glob::TGameDatabase_CEspionageOperationTypeDatabase_pInstance)||
           !defs.Resolve(current.key,index)||s.Open(f,defs,index)!=1||s.type!=current.type||
           !s.Targets(f)||!s.Find(t.id)||!s.Stable())return facts;
    }
    facts["spy_target_id"]=t.id;
    facts["spy_target_name"]=TargetName(f.b,t);
    return facts;
}
}
J Options(Ptr b,Id c,const J& args) {
    Id network{},offset{},limit=6,wanted=InvalidId;
    Request draft;
    if(!args.is_object()||!args.contains("operation_options")||args.at("operation_options")!=true||
       !Field(args,"network_id",network)||(args.contains("offset")&&!Field(args,"offset",offset,MaxTargets))||
       (args.contains("limit")&&(!Field(args,"limit",limit,8)||!limit))||
       (args.contains("spy_target_id")&&(!args.contains("operation_key")||!Field(args,"spy_target_id",wanted)))||
       (args.contains("operation_key")&&(!args.at("operation_key").is_string()||
           !dt::Key(args.at("operation_key").get_ref<const std::string&>())))||
       (args.contains("auto_accept")&&!args.at("auto_accept").is_boolean())||
       (args.contains("asset_ids")&&!Assets(args,draft.assets)))return Rejected("spy_operation_option_fields");
    draft.which=Start;draft.network=network;
    draft.accept=args.value("auto_accept",false);
    Frame f;dt::Registry types;int maxAssets{};
    if(!Profile(b,Start)||!f.Open(b,c,network)||!f.Stable(true)||
       !types.Open(b,sdk::glob::TGameDatabase_CEspionageOperationTypeDatabase_pInstance)||
       !Read(b+AssetLimit,maxAssets)||maxAssets<0)return Rejected("spy_operation_scope_unavailable");
    if(!f.Available(draft.assets))return Rejected("spy_operation_asset_limit_or_ownership");
    const bool exact=args.contains("operation_key");
    J result={{"available",true},{"country_id",c},{"network_id",network},{"target_country_id",f.partner},
        {"section",exact?"spy_operation_targets":"spy_operation_types"},{"offset",offset},{"limit",limit},
        {"asset_ids",draft.assets},{"auto_accept",draft.accept},{"auto_accept_explicit",args.contains("auto_accept")},
        {"native_asset_limit",maxAssets},{"stored_asset_count",f.stored.size()},
        {"transport_asset_limit",MaxAssets},{"operation_options",true}};
    auto rows=J::array();
    if(!exact) {
        // Bounded scan over potentially sparse mod registries. The cursor
        // always advances over scanned definitions, including hidden ones.
        Id i=(std::min)(offset,types.count);
        const auto stop=(std::min)(types.count,i+64);
        bool complete=true;
        for(;i<stop&&rows.size()<limit;++i) {
            Selection selected;
            const int shown=selected.Open(f,types,i);
            if(shown<0){complete=false;continue;}
            if(!shown)continue;
            auto row=Description(f,selected);
            row["requires_target_quote"]=true;
            NetworkCheck(f,selected,row);
            if(!selected.Stable())return Rejected("spy_operation_definition_changed");
            rows.push_back(std::move(row));
        }
        result.update({{"readback_complete",complete},{"next_offset",i<types.count?J(i):J(nullptr)},
            {"cursor_scope","definition_index"},{"total_count",nullptr}});
    } else {
        draft.key=args.at("operation_key").get<std::string>();
        Id index{};
        Selection selected;
        if(!types.Resolve(draft.key,index)||selected.Open(f,types,index)!=1)
            return Rejected("spy_operation_not_offered");
        if(!selected.Targets(f))return Rejected("spy_operation_target_list_unavailable");
        result["operation_key"]=draft.key;
        result["spy_target_type"]=targetNames[selected.mode];
        NetworkCheck(f,selected,result);
        const auto count=wanted==InvalidId?selected.targets.size():(selected.Find(wanted)?1u:0u);
        if(wanted!=InvalidId)result["spy_target_found"]=count!=0;
        const auto first=(std::min)(std::size_t(offset),count),last=(std::min)(count,first+limit);
        bool complete=true;
        for(auto i=first;i<last;++i){
            draft.target=wanted==InvalidId?selected.targets[i].id:wanted;
            auto row=Description(f,selected);
            row["spy_target_id"]=draft.target;
            const auto target=selected.Find(draft.target);
            if(!target)return Rejected("spy_operation_target_changed");
            TargetDetails(f,selected,*target,row);
            Order command(b);
            Check(f,draft,&selected,command,row,true);
            if(row.at("native_valid").is_null())complete=false;
            rows.push_back(std::move(row));
        }
        if(!selected.Stable())return Rejected("spy_operation_definition_changed");
        result.update({{"total_count",count},{"readback_complete",complete},
            {"next_offset",last<count?J(last):J(nullptr)},{"cursor_scope","target"}});
    }
    if(!types.Stable()||!f.Stable(true)||!Is(b+AssetLimit,maxAssets))return Rejected("spy_operation_scope_changed");
    result.update({{"returned_count",rows.size()},{"rows",std::move(rows)}});
    return result;
}
void Controls(Ptr b,Id c,Id network,Id operation,J& row) {
    Frame f;Operation current;
    if(!f.Open(b,c,network)||!f.Stable(true)||!current.Open(f,operation)||
       !row.contains("operation_key")||row.at("operation_key")!=current.key||
       !row.contains("auto_accept")||row.at("auto_accept")!=current.accept)return;
    row["network_id"]=network;
    row["target_country_id"]=f.partner;
    auto facts=ActiveFacts(f,current);
    if(!f.Stable(true)||f.Operation(operation)!=current.object||!Is(current.object+op::type,current.type))return;
    row.update(facts);
    for(unsigned i:{Cancel,Auto}){
        Request r;r.which=i;r.network=network;r.operation=operation;r.accept=!current.accept;
        J check={{"native_valid",nullptr},{"selectable",false}};
        if(Profile(b,i)){
            Order command(b);
            Check(f,r,nullptr,command,check,true);
        }else check["reason"]="spy_command_profile_unavailable";
        if(!f.Stable(true)||f.Operation(operation)!=current.object)return;
        row[i==Cancel?"cancel_check":"auto_accept_check"]=std::move(check);
    }
}
