// Internal to upstream_read.inc. Use the same ownership and identity
// checks for direct reads and the attention observer. No global operation
// scan, hidden target scopes, effect scripts, or pointers enter a reply.
struct OperationPage {
    Id offset{},operation{engine::InvalidId},assets{},events{};
    bool onlyOperations{},onlyStored{},assetsSpecified{},eventsSpecified{};
};
constexpr Id EventLimit=4096,AssetLimit=65536,OperationPageSize=6,EventPageSize=4;
struct NetworkBudget {
    std::int64_t power{},committed{},remaining{};
    int level{};
};
// The power field is serialized under token 2D42 at 6E807E. 6EA450
// obtains its adjusted level without a tooltip, subtracts active operation
// upkeep at 6EA622, and is compared to zero at AB4BD7.
bool Budget(Address image,Address network,NetworkBudget& budget) noexcept{
    using engine::Pointer;
    if(Pointer(image+0x6E807E)!=0xCF8B4800002D42BAULL||
       Pointer(image+0x6E9C20)!=0x4154415756535540ULL||
       Pointer(image+0x6EA310)!=0x6C894810245C8948ULL||
       Pointer(image+0x6EA450)!=0x6C894810245C8948ULL||
       Pointer(image+0x6EA622)!=0x182B48FFFFFCE9E8ULL||
       Pointer(image+0xAB4BD2)!=0x28394CFFC35879E8ULL||!engine::Read(network+0x28,budget.power))return false;
    using Amount=std::int64_t*(*)(Address,std::int64_t*);
    __try{
        budget.level=reinterpret_cast<int(*)(Address,void*)>(image+0x6E9C20)(network,nullptr);
        return reinterpret_cast<Amount>(image+0x6EA310)(network,&budget.committed)==&budget.committed&&
            reinterpret_cast<Amount>(image+0x6EA450)(network,&budget.remaining)==&budget.remaining;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}

bool BoundNetwork(Address image,Id country,Id id,Address object){
    Id owner{};
    return object&&engine::Resolve(image,db::CSpyNetwork,rt::CSpyNetwork_id,id)==object&&
        engine::Read(object+ent::CSpyNetwork::owner,owner)&&owner==country;
}
bool BoundOperation(Address image,Id network,Id id,Address object){
    Id back{};
    return object&&id!=engine::InvalidId&&engine::Resolve(image,OperationDb,OperationId,id)==object&&
        engine::Read(object+ent::CEspionageOperation::spy_network,back)&&back==network;
}
int ValidScope(Address image,Address scope) noexcept{
    using engine::Pointer;
    if(Pointer(image+0xAB4D44)!=0x481C74C0843850FFULL||Pointer(scope)!=image+0x255DDB8||
       Pointer(image+0x255DDB8+0x38)!=image+0x428F70||Pointer(image+0x428F70)!=0x08418B4828EC8348ULL)return -1;
    __try{return reinterpret_cast<bool(*)(Address)>(image+0x428F70)(scope)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}

// AB4D13 identifies the operation's owning network first. The event
// history uses 0x258-byte rows. Do not turn a stale or expired chapter
// into a pending decision, even if its old player_event id is still set.
bool PendingOperations(Address image,Id actor,Id network,Id operation,Address object,
                       const OperationPage& page,Json& result,Json* changes){
    namespace event=ent::SOperationEventData;
    constexpr auto stride=event::player_event+sizeof(Id);
    static_assert(stride==0x258&&event::scope==0x18);
    const auto at=object+ent::CEspionageOperation::events;
    Address data{};
    Id count{},capacity{};
    if(engine::Pointer(image+0xAB4D20)!=0x4C00000258F0694CULL||
       !engine::Read(at,data)||!engine::Read(at+8,capacity)||!engine::Read(at+12,count)||
       count>capacity||count>EventLimit||(count&&!data))return false;
    Json events=Json::array();
    Id pending{};
    std::optional<std::set<Id>> unresolved;
    for(Id i=0;i<count;++i){
        const auto row=data+i*stride;
        std::uint8_t expired{};
        Address handle{};
        if(!engine::Read(row+event::expired,expired)||expired>1||!engine::Read(row+event::event_id,handle))return false;
        if(!handle)continue;
        Id owner{};
        if(!engine::Read(row+event::owner,owner))return false;
        if(owner!=engine::InvalidId&&owner!=actor)continue;
        Id chapter{},player{};
        if(!engine::Read(row+event::index,chapter)||!engine::Read(row+event::player_event,player))return false;
        if(expired){
            if(!player||player>INT32_MAX)continue;
            if(!unresolved) {
                unresolved.emplace();
                if(!spy_event::Unresolved(image,actor,*unresolved))return false;
            }
            if(!unresolved->contains(player))continue;
        }
        const auto valid=ValidScope(image,row+event::scope);
        if(valid<0)return false;
        if(!valid)continue;
        const auto definition=engine::Pointer(handle);
        std::uint8_t hidden{};
        if(!definition||!engine::Read(definition+0x6AF,hidden)||hidden>1)return false;
        if(hidden)continue;
        Json item={{"network_id",network},{"spy_operation_id",operation},{"history_index",i},
            {"chapter_index",chapter==engine::InvalidId?Json(nullptr):Json(chapter)}};
        // Archive and selection are distinct commands. A chapter already
        // archived is actionable only while that exact player event is open.
        if(player&&player<=INT32_MAX){
            item["operation_event_id"]=player;
            if(expired||(!changes&&pending>=page.events&&events.size()<EventPageSize))
                spy_event::Pending(image,actor,network,operation,i,player,expired!=0,item);
        }
        if(expired&&!item.contains("event_instance_id"))continue;
        const auto n=pending++;
        if(!changes&&(n<page.events||events.size()>=EventPageSize))continue;
        if(!changes){
            item["event_key"]=TextOrNull(engine::DefinitionKey(definition));
            item["name"]=TextOrNull(engine::String(row+event::name));
            item["description"]=TextOrNull(engine::String(row+event::desc));
        }
        std::uint8_t again{};
        if(engine::Pointer(row+event::event_id)!=handle||engine::Pointer(handle)!=definition||
           !engine::Read(row+event::expired,again)||again!=expired)return false;
        events.push_back(std::move(item));
    }
    Id after{};
    if(engine::Pointer(at)!=data||!engine::Read(at+12,after)||after!=count||
       !BoundOperation(image,network,operation,object))return false;
    if(changes){
        for(auto& eventRow:events){
            eventRow["type"]="espionage_event";
            changes->push_back(std::move(eventRow));
        }
    }else{
        const auto end=page.events+events.size();
        result.update({{"pending_event_count",pending},{"operation_event_offset",page.events},
            {"next_operation_event_offset",end<pending?Json(end):Json(nullptr)},{"pending_events",std::move(events)}});
    }
    return true;
}

bool AssignedAssets(Address image,Address object,const OperationPage& page,Json& row,Json& gaps){
    const auto at=object+ent::CEspionageOperation::assigned_assets;
    RefSnapshot snapshot;
    std::vector<Id> ids;
    if(!ReadRefArray(at,AssetLimit,snapshot,ids))return false;
    std::sort(ids.begin(),ids.end());
    if(std::adjacent_find(ids.begin(),ids.end())!=ids.end()||(!ids.empty()&&ids.back()==engine::InvalidId))return false;
    Json assets=Json::array();
    const auto first=(std::min)(snapshot.count,page.assets);
    const auto last=(std::min)(snapshot.count,first+MaxAssetsListed);
    for(auto i=first;i<last;++i){
        auto asset=ReadAsset(image,ids[i],gaps,true);
        if(!asset.is_null())assets.push_back(std::move(asset));
    }
    if(!SameRefArray(at,snapshot))return false;
    row.update({{"assigned_asset_count",snapshot.count},{"assigned_assets",std::move(assets)},
        {"operation_asset_offset",first},{"next_operation_asset_offset",last<snapshot.count?Json(last):Json(nullptr)}});
    return true;
}

Json OperationFacts(Address object,Id id,bool exact){
    namespace operation=ent::CEspionageOperation;
    const auto type=engine::Pointer(object+operation::type);
    const auto key=type?TextOrNull(engine::DefinitionKey(type)):Json(nullptr);
    std::int32_t stage{};
    std::int64_t days{};
    if(key.is_null()||!engine::Read(object+operation::index,stage)||!engine::Read(object+operation::days_left,days))
        return nullptr;
    Json row={{"spy_operation_id",id},{"operation_key",key},{"stage",stage},{"days_left_raw",std::to_string(days)}};
    if(!exact)return row;
    std::int64_t difficulty{},info{};
    std::int32_t roll{};
    std::uint8_t automatic{};
    if(!engine::Read(object+operation::difficulty,difficulty)||!engine::Read(object+operation::info,info)||
       !engine::Read(object+operation::last_roll,roll)||!engine::Read(object+operation::auto_accept,automatic)||
       engine::Pointer(object+operation::type)!=type)return nullptr;
    // Both operation creation (1EE43EE) and the UI toggle (1EE58B0)
    // update only bit 1. Other flags share this byte.
    row.update({{"difficulty_raw",std::to_string(difficulty)},{"info_raw",std::to_string(info)},
        {"last_roll",roll},{"auto_accept",(automatic&2)!=0}});
    return row;
}

bool OperationRows(Address image,Id actor,Id network,Address object,bool exactNetwork,
                   const OperationPage& page,Json& result,Json& gaps,Json* changes){
    const auto at=object+Operations;
    RefSnapshot snapshot;
    std::vector<Id> references;
    if(!ReadRefArray(at,MaxOperationRefs,snapshot,references)){
        gaps.push_back(Gap("active_operations","array_unreadable"));
        result["active_operation_count"]=nullptr;
        return BoundNetwork(image,actor,network,object);
    }
    std::sort(references.begin(),references.end());
    if(std::adjacent_find(references.begin(),references.end())!=references.end()||
       (!references.empty()&&references.back()==engine::InvalidId))return false;
    result["active_operation_count"]=snapshot.count;
    NetworkBudget power{};
    if(!changes||snapshot.count){
        if(!Budget(image,object,power))gaps.push_back(Gap("network_power","native_budget_unavailable"));
        else if(changes){
            if(power.remaining<0)changes->push_back({{"type","network_lacking_power"},{"network_id",network},
                {"active_operation_count",snapshot.count},{"remaining_power_raw",std::to_string(power.remaining)}});
        }else result.update({{"power_raw",std::to_string(power.power)},{"network_level",power.level},
            {"committed_power_raw",std::to_string(power.committed)},{"remaining_power_raw",std::to_string(power.remaining)},
            {"lacking_power",snapshot.count&&power.remaining<0}});
    }
    const bool detail=page.operation!=engine::InvalidId;
    if(!changes&&(!exactNetwork||page.onlyStored)){
        result["active_operations_state"]=references.empty()?"empty":exactNetwork?"use_operation_offset":"exact_network_required";
        return SameRefArray(at,snapshot)&&BoundNetwork(image,actor,network,object);
    }
    const auto first=(std::min)(page.offset,snapshot.count);
    const auto last=changes||detail?snapshot.count:(std::min)(snapshot.count,first+OperationPageSize);
    Json rows=Json::array();
    bool present=false;
    for(auto i=first;i<last;++i){
        const auto id=references[i];
        if(detail&&id!=page.operation)continue;
        present=true;
        const auto op=engine::Resolve(image,OperationDb,OperationId,id);
        if(!BoundOperation(image,network,id,op)){gaps.push_back(Gap("active_operation",id,"network_backlink_unconfirmed"));continue;}
        if(changes){
            if(!PendingOperations(image,actor,network,id,op,page,result,changes))
                gaps.push_back(Gap("operation_events",id,"observation_interrupted"));
            continue;
        }
        auto row=OperationFacts(op,id,detail);
        if(!row.is_object()){gaps.push_back(Gap("active_operation",id,"facts_unreadable"));continue;}
        if(detail){
            if(!AssignedAssets(image,op,page,row,gaps)){
                row["assigned_asset_count"]=nullptr;gaps.push_back(Gap("operation_assets",id,"array_unreadable"));
            }
            if(!PendingOperations(image,actor,network,id,op,page,row,nullptr)){
                row["pending_event_count"]=nullptr;gaps.push_back(Gap("operation_events",id,"observation_interrupted"));
            }
            spy_orders::Controls(image,actor,network,id,row);
        }
        if(!BoundOperation(image,network,id,op))return false;
        rows.push_back(std::move(row));
    }
    if(!SameRefArray(at,snapshot)||!BoundNetwork(image,actor,network,object))return false;
    if(!changes){
        if(detail)result["spy_operation_found"]=present&&rows.empty()?Json(nullptr):Json(present);
        result.update({{"operation_offset",first},{"next_operation_offset",last<snapshot.count?Json(last):Json(nullptr)},
            {"active_operations_state",references.empty()?"empty":"present"},{"active_operations",std::move(rows)}});
    }
    return true;
}
