namespace {
bool Current(const Frame& f,const Request& r,Operation& op) {
    return op.Open(f,r.operation)&&(r.which!=Auto||op.accept!=r.accept);
}
bool Resolve(const Frame& f,const Request& r,Selection& selected,Operation& op) {
    return Profile(f.b,r.which)&&(r.which==Start?selected.Pick(f,r):Current(f,r,op))&&f.Stable();
}
bool Released(Ptr b,Id id)noexcept {
    // A73FA5 clears the exact manager slot. A failed Resolve alone may
    // instead mean the database was unavailable or an id was recycled.
    const auto table=engine::OpenReferenceTable(b,Operations);
    const auto index=id&rt::TPdxRef_index_mask;
    return table.slots&&index<table.capacity&&
        Is(table.slots+index*rt::TPdxRefDatabase_slot_size+rt::TPdxRefDatabase_slot_object,Ptr{});
}
bool Moved(const Frame& f,const Refs& stored,const Refs& assigned,bool returned) {
    std::set<Id> expected(stored.begin(),stored.end());
    for(const auto id:assigned) {
        if(!engine::Resolve(f.b,sdk::db::CEspionageAsset,rt::CEspionageAsset_id,id))return false;
        if(returned?!expected.insert(id).second:expected.erase(id)!=1)return false;
    }
    return expected==std::set<Id>(f.stored.begin(),f.stored.end());
}
void Payment(const Frame& f,const J& before,J& out) {
    out["charge_matches_quote"]=nullptr;
    if(!before.contains("cost_raw"))return;
    out["cost_raw"]=before.at("cost_raw");
    if(!before.contains("balances"))return;
    const charge::Snapshot initial{f.hours,f.c,before.at("balances"),before.at("mirror")};
    const auto after=charge::Read(f.b,f.world,f.c);
    const auto result=charge::Compare(initial,after,before.at("cost_raw"));
    out["charge_matches_quote"]=result.at("charge_matches_quote");
    const auto& changes=result.at("stockpile_delta_raw");
    if(changes.is_object()){
        J prices=J::object();
        for(const auto& [name,price]:before.at("cost_raw").items())
            if(changes.contains(name))prices[name]=changes.at(name);
        out["quoted_resource_delta_raw"]=std::move(prices);
    }
}
}
bool Decode(Ptr b,Ptr command,Id c,J& request) {
    if(!b||!command||c==InvalidId)return false;
    const auto vt=Pointer(command);
    Request r;
    while(r.which<layouts.size()&&b+layouts[r.which].vt!=vt)++r.which;
    if(!Profile(b,r.which)||!Is(command+(r.which==Start?create::country:cancel::country),c))return false;
    if(r.which!=Start&&!Read(command+(r.which==Cancel?cancel::espionage_operation:automatic::espionage_operation),r.operation))
        return false;
    if(r.which==Auto) {
        const auto at=engine::Resolve(b,Operations,8,r.operation);
        if(!at||!Read(at+op::spy_network,r.network))return false;
    }else if(!Read(command+(r.which==Start?create::spy_network:cancel::spy_network),r.network))return false;
    Frame f;
    if(!f.Open(b,c,r.network))return false;
    if(r.which!=Cancel) {
        std::uint8_t value{};
        if(!Read(command+(r.which==Start?create::auto_accept:automatic::auto_accept),value)||value>1)return false;
        r.accept=value!=0;
    }
    Selection selection;
    Operation operation;
    if(r.which==Start){
        const auto type=Pointer(command+create::espionage_operation);
        dt::Registry db;
        Id index{};
        if(!type||!db.Open(b,sdk::glob::TGameDatabase_CEspionageOperationTypeDatabase_pInstance)||
           !Read(type+8,index)||db.At(index)!=type||!List(command+create::espionage_assets,MaxAssets,r.assets)||
           !Read(command+create::target+0x10,r.target))return false;
        r.key=db.Name(index);
    }
    if(!Resolve(f,r,selection,operation)||!Matches(command,f,r,&selection)||!f.Stable())return false;
    request=r.Args();
    return true;
}
bool Prepare(Ptr b,Id c,const J& p,Ptr& command) {
    Request r;Frame f;Selection selection;Operation operation;
    if(command||!r.Parse(p)||!f.Open(b,c,r.network)||!f.paired||!f.Stable(true)||!Resolve(f,r,selection,operation))
        return false;
    Order order(b);J quote,decoded;
    if(!Check(f,r,r.which==Start?&selection:nullptr,order,quote,false)||!Decode(b,order.at,c,decoded)||decoded!=p||
       !f.Stable(true))return false;
    command=std::exchange(order.at,Ptr{});
    return true;
}
bool Capture(Ptr b,Id c,const J& p,J& before) {
    Request r;Frame f;Selection s;Operation current;
    if(!r.Parse(p)||!f.Open(b,c,r.network)||!Resolve(f,r,s,current))return false;
    before={{"request",p},{"country",c},{"actor",f.owner},{"world",f.world},{"hours",f.hours},
        {"network",f.network},{"target_country_id",f.partner},{"active",f.active},{"stored",f.stored}};
    if(r.which==Start){
        before["type"]=s.type;
        before["kind"]=masks[s.mode];
        Order order(b);
        if(order.Init(f.c,r,&s)&&Matches(order.at,f,r,&s)){
            const auto price=Price(f,s,order);
            if(price.value("available",false)){
                before["cost_raw"]=price.at("cost_raw");
                const auto balances=charge::Read(b,f.world,c);
                if(balances.hours==f.hours&&balances.country==c&&balances.balances.is_object()){
                    before["balances"]=balances.balances;before["mirror"]=balances.research_mirror;
                }
            }
        }
    }else{
        before.update({{"object",current.object},{"type",current.type},{"key",current.key},
            {"assigned",current.assigned},{"auto_accept",current.accept}});
    }
    return f.Stable();
}
bool Result(Ptr b,Id c,const J& p,const J& before,J& effect) {
    Frame f;Request r;
    if(!r.Parse(p)||!Profile(b,r.which)||!before.is_object()||!before.contains("request")||before.at("request")!=p||
       before.value("country",InvalidId)!=c||!f.Open(b,c,r.network)||before.value("world",Ptr{})!=f.world||
       before.value("actor",Ptr{})!=f.owner||before.value("network",Ptr{})!=f.network||
       before.value("target_country_id",InvalidId)!=f.partner||before.at("hours")!=f.hours)return false;
    auto active=before.at("active").get<Refs>();
    const auto stored=before.at("stored").get<Refs>();
    J out=p;
    out.erase("commit");
    out.update({{"country_id",c},{"target_country_id",f.partner},{"espionage_outcome_confirmed",nullptr}});
    if(r.which==Start){
        if(f.active.size()!=active.size()+1||!Moved(f,stored,r.assets,false))return false;
        const std::set<Id> prior(active.begin(),active.end());
        Id created=InvalidId;
        for(auto id:f.active)if(!prior.contains(id)){
            if(created!=InvalidId)return false;
            created=id;
        }
        Operation fresh;Target target;
        if(created==InvalidId||!fresh.Open(f,created)||fresh.type!=before.at("type").get<Ptr>()||fresh.key!=r.key||
           fresh.accept!=r.accept||fresh.assigned!=r.assets||!Read(fresh.object+op::target,target)||
           target.table!=b+TargetTable||target.kind!=before.at("kind").get<native_scope::Kind>()||
           target.id!=r.target||target.direct||target.reserved)return false;
        out.update({{"spy_operation_id",created},{"operation_key",fresh.key},{"operation_created",true},
            {"operation_state","active"},{"completion_scope","operation_started"},{"assigned_assets_confirmed",true},
            {"effect_source","new_network_operation_type_target_assets_and_auto_accept"}});
        Payment(f,before,out);
    }else if(r.which==Cancel){
        const auto reverse=before.at("assigned").get<Refs>();
        const auto match=std::find(active.begin(),active.end(),r.operation);
        if(match==active.end())return false;
        active.erase(match);
        if(active!=f.active||!Released(b,r.operation)||!Moved(f,stored,reverse,true))return false;
        out.update({{"operation_key",before.at("key")},{"operation_cancelled",true},{"operation_state","cancelled"},
            {"returned_asset_count",reverse.size()},{"assets_returned",true},{"completion_scope","operation_cancelled"},
            {"effect_source","network_removed_manager_slot_cleared_and_assets_returned"}});
    }else{
        Operation now;
        if(active!=f.active||stored!=f.stored||!now.Open(f,r.operation)||before.at("object")!=now.object||
           before.at("type")!=now.type||before.at("assigned")!=now.assigned||before.at("key")!=now.key||
           before.at("auto_accept")!=!r.accept||now.accept!=r.accept)return false;
        out.update({{"operation_key",now.key},{"auto_accept_before",!r.accept},{"operation_state","active"},
            {"completion_scope","auto_accept_changed"},{"effect_source","same_network_operation_auto_accept_bit_changed"}});
    }
    if(!f.Stable())return false;
    out.update({{"completed",true},{"completion_confirmed",true},{"readback_confirmed",true}});
    effect=std::move(out);
    return true;
}
std::string Execute(Ptr b,Id c,const J& p,J& data,const std::function<bool()>& live) {
    data={{"submitted",false},{"native_valid",nullptr},{"completion_confirmed",false}};
    Request r;Frame f;Selection selection;Operation operation;
    if(!r.Parse(p)){data["reason"]="spy_operation_fields";return "invalid_request";}
    data["action"]=p.at("action");
    if(!live||!live()||!f.Open(b,c,r.network)||f.paired||!f.Stable(true)||!Resolve(f,r,selection,operation)){
        data["reason"]="spy_operation_scope_unavailable";return "unavailable_action";
    }
    Order command(b);
    if(!Check(f,r,r.which==Start?&selection:nullptr,command,data,true))return "unavailable_action";
    J decoded,before;
    if(!Decode(b,command.at,c,decoded)||decoded!=p||!Capture(b,c,p,before)||!f.Stable(true)||command.Check()!=1||!live()){
        data["reason"]="spy_operation_changed";return "unavailable_action";
    }
    data.update({{"submitted",nullptr},{"do_not_retry",true},{"reason","spy_operation_outcome_unconfirmed"}});
    if(!command.Run())return "outcome_unknown";
    data["submitted"]=true;
    J effect;
    if(!live()||!Result(b,c,p,before,effect))return "outcome_unknown";
    data.erase("reason");
    data.update(effect);
    return "ok";
}
