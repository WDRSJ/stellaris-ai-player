// Included by p0_effects.cpp after the verified command slot helpers.
// These are new, engine-owned command objects. All game state is read-only.
namespace domestic {
constexpr std::array verbs{"policy","hire_leader","cancel_queue","raise_queue","lower_queue","tradition","situation","ascension_perk"};
constexpr std::array<Ptr,8> factories{0x7a1d30,0x7a19a0,0xbde380,0xbde3d0,0xbde470,0x25b2f0,0x7a2a10,cmd::activate_ascension_perk_command::kFactoryRva};
constexpr std::array<unsigned,8> sizes{0x38,0x28,0x28,0x28,0x28,0x30,0x58,0x30};
bool ready(unsigned kind){
    if(kind<Policy||kind>Perk||!localProfile(kind))return false;
    auto index=kind-Policy;
    return Pointer(base+factories[index])==(0xb928ec8348ULL|(Ptr(sizes[index])<<40))&&
        (kind!=Situation||Pointer(base+sdk::fn::CString_Assign)==0x6c894810245c8948ULL);
}
bool unique(Ptr array,Id n,unsigned limit,const std::string& key,Ptr& target,Id& index,unsigned offset=0x20){
    target=0;
    if(key.empty()||!n||n>limit||!array)return false;
    for(Id i=0;i<n;++i){
        auto v=Pointer(array+8*i);
        if(!v)return false;
        if(engine::String(v+offset)!=key)continue;
        if(target)return false;
        target=v;index=i;
    }
    return target!=0;
}
struct Choice { Ptr group{},target{};Id position{};J state; };
bool policy(Id c,const J& p,Choice& out){
    auto country=actor(c);
    const auto database=Pointer(base+sdk::glob::TGameDatabase_CPoliciesDatabase_pInstance);
    Ptr expected{};Id groupIndex{};
    if(!database||!unique(Pointer(database+sdk::rt::TGameDatabase_items),get(database+sdk::rt::TGameDatabase_count),
                          65536,p.at("group_key"),expected,groupIndex))return false;
    auto list=Pointer(country+0x2038);
    const auto count=get(country+0x2044);
    if(!country||!list||!count||count>65536)return false;
    for(Id i=0;i<count;++i){
        const auto row=list+i*0x20;
        auto group=Pointer(row+8),old=Pointer(row+16);
        if(!group||!old||engine::DefinitionKey(group)!=p.at("group_key").get<std::string>())continue;
        Id changed{},priorIndex{};Ptr prior{};
        auto options=Pointer(group+0x320);Id n=get(group+0x32c);
        if(out.group||group!=expected||!Read(row+24,changed)||!unique(options,n,65536,p.at("option_key"),out.target,out.position)||
            !unique(options,n,65536,engine::DefinitionKey(old),prior,priorIndex)||prior!=old)return false;
        out.group=group;
        out.state={{"group_key",p.at("group_key")},{"group_index",groupIndex},{"current",engine::DefinitionKey(old)},
            {"changed_hours",changed},{"index",priorIndex},{"target_index",out.position}};
    }
    return out.group&&Pointer(country+0x2038)==list&&get(country+0x2044)==count;
}
bool situation(Id c,const J& p,Choice& out){
    auto s=Resolve(base,sdk::db::CSituation,sdk::rt::CSituation_id,num(p,"situation_id"));
    std::uint8_t dead{},locked{};
    if(!situation_log::Active(base,c,num(p,"situation_id"),s)||get(s+0x204)!=c||
       !Read(s+0x660,dead)||dead||!Read(s+0x661,locked)||locked>1)return false;
    auto type=Pointer(s+0x208);auto old=Pointer(s+0x210);
    if(!type||!old||!unique(Pointer(type+0xa10),get(type+0xa1c),65536,p.at("approach_key"),out.target,out.position,0x18))return false;
    std::int32_t stage{};
    const auto key=engine::DefinitionKey(type);
    if(key.empty()||key.size()>256||!Read(s+sdk::ent::CSituation::stage,stage))return false;
    out.state={{"current",engine::String(old+0x18)},{"locked",locked!=0},
        {"situation_id",p.at("situation_id")},{"situation_key",key},{"stage",stage}};
    return !out.state.at("current").get<std::string>().empty()&&
        (out.state.at("current")!=p.at("approach_key")||old==out.target);
}
bool tradition(Id c,const J& p,Choice& out){
    auto db=Pointer(base+sdk::glob::TGameDatabase_CTraditionTypeDatabase_pInstance);
    if(!db||!unique(Pointer(db+sdk::rt::TGameDatabase_items),get(db+sdk::rt::TGameDatabase_count),65536,
            p.at("tradition_key"),out.target,out.position))return false;
    // Same IsValid, different execution. 796A90 pays and adds to +34C8.
    // 796CA0 must be used for perks, adding to +34E0 without that debit.
    const auto type=get(out.target+0x80);
    const bool perk=p.value("action","")=="ascension_perk";
    const auto owner=actor(c);
    if(!owner||type>2||perk!=(type==2))return false;
    const auto h=owner+CCountry::last_picked_tradition;
    auto n=get(h+(perk?0x4c:0x34));auto a=Pointer(h+(perk?0x40:0x28));
    if(n>65536||(!a&&n))return false;
    Id matches{};
    for(Id i=0;i<n;++i){
        const auto held=Pointer(a+8*i);
        if(!held)return false;
        matches+=held==out.target;
    }
    out.state={{"count",n},{"matches",matches},{"target_index",out.position},{"kind",perk?"ascension_perk":"tradition"},{"key",p.at("tradition_key")}};
    return matches<=1&&get(h+(perk?0x4c:0x34))==n&&Pointer(h+(perk?0x40:0x28))==a;
}
const char* blockedTradition(Id c,const Choice& x){
    tradition_quote::Roster roster;
    const auto owner=actor(c);
    if(!owner||!x.target||!tradition_quote::Profile(base)||!roster.read(base,owner))return "tradition_menu_unverified";
    bool visible=false;
    return roster.restriction(base,owner,x.target,x.state.at("kind")=="ascension_perk",visible);
}
// 51918C..5191C1 can grant the finisher during the same purchase. Verify
// it independently. Never infer a reward from a guessed tree size.
void traditionState(Id c,Ptr target,J& state){
    const auto owner=actor(c);
    if(!owner||!target)return;
    state["ascension_slots"]=tradition_quote::Slots(base,owner);
    if(state.at("kind")=="ascension_perk")return;
    tradition_quote::Roster roster;
    const auto tree=Pointer(target+0x88);
    if(!roster.read(base,owner)||!roster.categories.contains(tree))return;
    state["tree_key"]=engine::DefinitionKey(tree);
    state["tree_progress"]=roster.progress(tree,false);
}
bool leader(Id c,const J& p,Choice& out){
    auto id=num(p,"leader_id");
    auto leader=Resolve(base,sdk::db::CLeader,sdk::rt::CLeader_id,id);
    auto h=actor(c)+CCountry::owned_leaders;
    const auto a=Pointer(h+sdk::rt::CPdxArray_data);
    auto n=get(h+sdk::rt::CPdxArray_count);
    if(!leader||n>4096||(!a&&n))return false;
    Id matches{},owner{};
    if(!Read(leader+CLeader::country,owner))return false;
    for(Id i=0;i<n;++i)matches+=get(a+i*4)==id;
    std::vector<Id> candidates;
    if(matches>1||!leader_orders::Recruitment(base,actor(c),candidates))return false;
    const bool offered=std::find(candidates.begin(),candidates.end(),id)!=candidates.end();
    std::uint16_t flags{};
    if(offered==bool(matches)||!Read(leader+CLeader::leader_flags,flags)||
       (owner!=c&&!(offered&&(flags&0x400))))return false;
    out.state={{"owner",owner},{"matches",matches},{"leader_id",id},{"in_recruitment_pool",offered}};
    return true;
}
bool queue(Id c,const J& p,Choice& out,Id previous=InvalidId){
    auto item=num(p,"queue_item_id");
    if(item==InvalidId)return false;
    auto obj=Resolve(base,sdk::db::CConstructionQueueItem,8,item);
    if(previous==InvalidId&&!obj)return false;
    auto id=previous==InvalidId?get(obj+CConstructionQueueItem::queue):previous;
    if(obj&&(get(obj+CConstructionQueueItem::paying_country)!=c||get(obj+CConstructionQueueItem::queue)!=id))return false;
    auto q=Resolve(base,sdk::db::CConstructionQueue,sdk::rt::CConstructionQueue_id,id);
    if(!q||get(q+CConstructionQueue::owner)!=c)return false;
    auto h=q+CConstructionQueue::items;
    auto n=get(h+sdk::rt::CPdxArray_count);auto a=Pointer(h+sdk::rt::CPdxArray_data);
    if(n>65536||(n&&!a))return false;
    J ids=J::array();
    std::set<Id> uniqueIds;
    for(Id i=0;i<n;++i){
        auto entry=get(a+4*i);
        if(entry==InvalidId||!uniqueIds.insert(entry).second)return false;
        ids.push_back(entry);
    }
    const auto pos=std::find(ids.begin(),ids.end(),item);
    if((pos!=ids.end())!=bool(obj)||get(h+sdk::rt::CPdxArray_count)!=n||Pointer(h+sdk::rt::CPdxArray_data)!=a)return false;
    out.state={{"queue_id",id},{"queue_item_id",item},{"item_exists",bool(obj)},
               {"position",obj?J(pos-ids.begin()):J(nullptr)},{"queue_length",n}};
    out.state["items"]=std::move(ids);
    return true;
}
// Validate the complete ordered arrays locally. A long colony, army or
// shipyard queue must not exceed a paired control frame just to prove one
// adjacent swap. Keep the affected indices and their neighbours on wire.
J queueWindow(const J& state,Id focus){
    J r={{"queue_id",state.at("queue_id")},{"queue_item_id",state.at("queue_item_id")},
         {"item_exists",state.at("item_exists")},{"position",state.at("position")},
         {"queue_length",state.at("queue_length")}};
    const auto& ids=state.at("items");
    if(ids.size()<=64)r["items"]=ids;
    else{
        const auto start=focus>2?focus-2:0;
        const auto end=std::min<std::size_t>(ids.size(),focus+3);
        r["context_offset"]=start;
        r["context_items"]=J(ids.begin()+start,ids.begin()+end);
    }
    return r;
}
void refund(const charge::Snapshot& before,const charge::Snapshot& after,J& effect){
    // 89E0B8 calls 89F420. It credits the table at item+38 before the
    // item is destroyed. Item+58 is separate and is NOT the refund.
    const auto& reserved=effect.at("reserved_resources_raw");
    const auto delta=charge::Compare(before,after,J::object());
    effect["stockpile_delta_raw"]=delta.at("stockpile_delta_raw");
    effect["refund_raw"]=nullptr;
    effect["refund_matches_reserved"]=nullptr;
    effect["refund_confirmed"]=nullptr;
    if(!effect.at("stockpile_delta_raw").is_object())return;
    auto changes=charge::Compare(after,before,J::object()).at("stockpile_delta_raw");
    if(!changes.is_object())return;
    for(const auto& amount:changes)if(!amount.is_string()||amount.get_ref<const std::string&>().starts_with("-"))return;
    effect["refund_raw"]=changes;
    if(!reserved.is_object())return;
    effect["refund_matches_reserved"]=changes==reserved;
    if(!reserved.empty())effect["refund_confirmed"]=changes==reserved;
}
bool prior(unsigned kind,Id c,const J& p,Choice& x){
    switch(kind){
    case Policy:return policy(c,p,x)&&x.state.at("current")!=p.at("option_key");
    case Hire:return leader(c,p,x)&&x.state.at("matches")==0;
    case Perk:case Tradition:return tradition(c,p,x)&&x.state.at("matches")==0;
    case Situation:return situation(c,p,x)&&!yes(x.state,"locked")&&x.state.at("current")!=p.at("approach_key");
    case Cancel:case Raise:case Lower:{
        if(!queue(c,p,x))return false;
        auto& q=x.state.at("items");
        return !q.empty()&&(kind!=Raise||q.front()!=p.at("queue_item_id"))&&(kind!=Lower||q.back()!=p.at("queue_item_id"));
    }
    default:return false;
    }
}
bool decode(Ptr at,Record& r){
    auto k=r.kind;
    if(!ready(k)||(k!=Situation&&get(at+(k==Policy?0x30:0x20))!=r.country))return false;
    r.method="set_domain_control";
    r.args={{"commit",true},{"action",verbs[k-Policy]}};
    if(k==Policy){
        r.args["group_key"]=engine::DefinitionKey(Pointer(at+0x20));
        r.args["option_key"]=engine::DefinitionKey(Pointer(at+0x28));
    }else if(k==Situation){
        r.args["situation_id"]=get(at+0x20);r.args["approach_key"]=engine::String(at+0x38);
    }else if(k==Tradition||k==Perk)r.args["tradition_key"]=engine::DefinitionKey(Pointer(at+0x28));
    else r.args[k==Hire?"leader_id":"queue_item_id"]=get(at+0x24);
    Choice x;
    if(!prior(k,r.country,r.args,x))return false;
    if(k==Policy&&Pointer(at+0x20)!=x.group)return false;
    return (k!=Policy&&k!=Tradition&&k!=Perk)||Pointer(at+0x28)==x.target;
}
bool result(Record& r,const J& before,Id now){
    auto c=r.country;auto& p=r.args;auto k=r.kind;
    Choice x;
    switch(k){
    case Policy:
        if(!policy(c,p,x)||before.at("current")==p.at("option_key")||x.state.at("current")!=p.at("option_key")||
           x.state.at("changed_hours")!=now||x.state.at("group_key")!=before.at("group_key")||
           x.state.at("group_index")!=before.at("group_index")||x.state.at("index")!=before.at("target_index"))return false;
        r.effect.update({{"action","policy"},{"group_key",p.at("group_key")},{"option_key",p.at("option_key")},
            {"previous_option_key",before.at("current")},{"policy_change_confirmed",true}});
        break;
    case Hire:
        if(!leader(c,p,x)||x.state.at("owner")!=c||x.state.at("matches")!=1||
           !yes(before,"in_recruitment_pool")||yes(x.state,"in_recruitment_pool")||
           before.at("leader_id")!=p.at("leader_id"))return false;
        r.effect.update({{"action","hire_leader"},{"leader_id",p.at("leader_id")},{"hired",true},
            {"left_recruitment_pool",true}});
        break;
    case Perk:case Tradition:{
        if(!tradition(c,p,x)||x.state.at("matches")!=1||before.at("matches")!=0||before.at("key")!=x.state.at("key")||
           before.at("target_index")!=x.state.at("target_index")||before.at("kind")!=x.state.at("kind"))return false;
        traditionState(c,x.target,x.state);
        r.effect.update({{"action",p.at("action")},{"tradition_key",p.at("tradition_key")},{"owned",true},
            {"adoption_confirmed",true}});
        if(k==Tradition&&before.contains("tree_key")&&x.state.contains("tree_key")&&
           before.at("tree_key")==x.state.at("tree_key")){
            const auto& previous=before.at("tree_progress");
            const auto& current=x.state.at("tree_progress");
            r.effect["tree_key"]=x.state.at("tree_key");
            r.effect["tree_newly_adopted"]=!yes(previous,"adopted")&&yes(current,"adopted");
            if(previous.contains("finisher_key")&&current.contains("finisher_key")&&
               previous.at("finisher_key")==current.at("finisher_key")){
                r.effect["tree_finished_now"]=!yes(previous,"is_finished")&&yes(current,"is_finished");
                if(!yes(previous,"finisher_owned")&&yes(current,"finisher_owned")&&current.at("finisher_key")!=p.at("tradition_key"))
                    r.effect["additional_finisher_key"]=current.at("finisher_key");
            }
        }
        break;
    }
    case Situation:
        if(!situation(c,p,x)||before.at("current")==p.at("approach_key")||x.state.at("current")!=p.at("approach_key")||
           before.at("situation_id")!=x.state.at("situation_id")||before.at("situation_key")!=x.state.at("situation_key"))return false;
        r.effect.update({{"action","situation"},{"country_id",c},{"situation_id",p.at("situation_id")},
            {"situation_key",x.state.at("situation_key")},{"approach_key",p.at("approach_key")},
            {"previous_approach_key",before.at("current")},{"approach_change_confirmed",true},
            {"stage_before",before.at("stage")},{"stage_after",x.state.at("stage")},
            {"completion_basis","same_owned_situation_active_approach_changed"}});
        break;
    case Cancel:case Raise:case Lower:{
        if(!queue(c,p,x,num(before,"queue_id")))return false;
        auto ids=before.at("items");auto it=std::find(ids.begin(),ids.end(),p.at("queue_item_id"));
        if(it==ids.end())return false;
        if(k==Cancel)ids.erase(it);
        else if(k==Raise&&it!=ids.begin())std::iter_swap(it,it-1);
        else if(k==Lower&&it+1!=ids.end())std::iter_swap(it,it+1);
        else return false;
        if(ids!=x.state.at("items"))return false;
        auto from=num(before,"position");
        if(from==InvalidId)return false;
        r.effect.update({{"action",p.at("action")},{"before",queueWindow(before,from)},
            {"after",queueWindow(x.state,from)},{"full_queue_transition_verified",true},
            {"queue_id",before.at("queue_id")},{"queue_item_id",p.at("queue_item_id")},{"completed",true}});
        if(k==Cancel)r.effect.update({{"cancellation_confirmed",true},
            {"reserved_resources_raw",before.value("reserved_resources_raw",J(nullptr))}});
        return true;
    }
    default:return false;
    }
    r.effect.update({{"before",before},{"after",x.state},{"completed",true}});
    return true;
}
bool allocate(unsigned k,Ptr& out) noexcept {
    __try{out=reinterpret_cast<Ptr(*)()>(base+factories[k-Policy])();return out&&Pointer(out)==base+layouts[k].table;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool valid(Ptr cmd,unsigned k) noexcept{
    __try{return reinterpret_cast<bool(*)(Ptr,void*)>(base+layouts[k].check)(cmd,nullptr);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool assign(Ptr cmd,const char* text,size_t n) noexcept{
    __try{return reinterpret_cast<Ptr(*)(Ptr,const char*,size_t)>(base+sdk::fn::CString_Assign)(cmd+0x28,text,n)==cmd+0x28;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool queueCommand(Id c,Id item,unsigned k,Ptr& out){
    if(k<Cancel||k>Lower||item==InvalidId||!ready(k)||!allocate(k,out))return false;
    std::memcpy(reinterpret_cast<void*>(out+0x20),&c,sizeof(c));
    std::memcpy(reinterpret_cast<void*>(out+0x24),&item,sizeof(item));
    return true;
}
bool prepare(Id c,const J& p,Ptr& out){
    if(!yes(p,"commit")||!p.contains("action"))return false;
    auto verb=std::find(verbs.begin(),verbs.end(),p.at("action").get<std::string>());
    if(verb==verbs.end())return false;
    auto k=unsigned(Policy+(verb-verbs.begin()));
    Choice x;
    if(!ready(k)||!prior(k,c,p,x))return false;
    if((k==Tradition||k==Perk)&&blockedTradition(c,x))return false;
    if(k>=Cancel&&k<=Lower)return queueCommand(c,num(p,"queue_item_id"),k,out)&&valid(out,k);
    if(!allocate(k,out))return false;
    auto put=[&](unsigned offset,const auto& value){std::memcpy(reinterpret_cast<void*>(out+offset),&value,sizeof(value));};
    if(k==Policy){put(0x20,x.group);put(0x28,x.target);put(0x30,c);}
    else if(k==Situation){
        auto key=p.at("approach_key").get<std::string>();
        if(key.empty()||key.size()>256||!assign(out,key.c_str(),key.size()))return false;
        put(0x20,num(p,"situation_id"));
    }else{
        put(0x20,c);
        if(k==Tradition||k==Perk)put(0x28,x.target);
        else put(0x24,num(p,k==Hire?"leader_id":"queue_item_id"));
    }
    return valid(out,k);
}
}
