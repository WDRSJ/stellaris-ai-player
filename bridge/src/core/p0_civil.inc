// CIncreasePlanetaryAscensionTierCommand and CResettlePopCommand use the
// colony's actual carrier, including ships. Each quote uses the same native
// call as the executing command, immediately before the economy is debited.
namespace civil {
bool handles(unsigned k){return k==AscendColony||k==ResettlePop;}
Kind kind(const J& p){
    auto action=p.value("action","");
    return action=="ascend_colony"?AscendColony:action=="resettle_pop"?ResettlePop:Proposal;
}
Ptr factory(unsigned k){return k==AscendColony?cmd::increase_planetary_ascension_tier::kFactoryRva:cmd::resettle_pop_command::kFactoryRva;}
bool ready(unsigned k){
    if(!handles(k)||!localProfile(k))return false;
    if(k==AscendColony)return Pointer(base+layouts[k].table)==base+0x1cafd0&&
        Pointer(base+factory(k))==0x28b928ec8348ULL&&Pointer(base+0xf013a0)==0x57565510245c8948ULL&&
        Pointer(base+0x7862a5)==0x48f08b0077b0f6e8ULL;
    return Pointer(base+layouts[k].table)==base+0x1caf90&&Pointer(base+factory(k))==0x30b928ec8348ULL&&
        Pointer(base+0x1ed2b90)==0x74894808245c8948ULL&&Pointer(base+0x1ed1bf8)==0x158b4800000f93e8ULL&&
        Pointer(base+0x1ed1ceb)==0x44014887b23d3944ULL&&Pointer(base+0x1ed1da6)==0xe88b4cff005af5e8ULL;
}
struct Residents {
    Id id{InvalidId},amount{};
    bool read(const Planet& p,Id species,Ptr category){
        labor::Refs refs;
        if(!refs.open(p,false))return false;
        for(Id i=0;i<refs.count;++i){
            auto gid=refs.at(i);
            if(gid==InvalidId)continue;
            auto group=Resolve(base,sdk::db::CPopGroup,sdk::rt::CPopGroup_id,gid);
            std::uint16_t flags{};
            if(!group||!Read(group+0x188,flags))return false;
            if(flags&1)continue;
            if(get(group+CPopGroup::planet)!=p.colony_id)return false;
            auto key=group+CPopGroup::key;
            if(get(key+SPopGroupKey::species)!=species||Pointer(key+SPopGroupKey::category)!=category)continue;
            if(id!=InvalidId)return false;
            id=gid;amount=get(group+CPopGroup::size);
            if(amount>INT32_MAX)return false;
        }
        return true;
    }
};
struct Order {
    Id colony{InvalidId},country{InvalidId},tier{InvalidId},species{InvalidId},moving{};
    Ptr category{};
    Planet to;
    Residents source,destination;
    J cost;
    bool bind(const Planet& p,Kind k,Id group,Id target){
        colony=p.colony_id;country=p.country_id;
        if(k==AscendColony){
            tier=get(p.colony+CColony::ascension_tier);
            return tier<INT32_MAX;
        }
        if(colony==target||group==InvalidId||target==InvalidId)return false;
        auto g=labor::group(p,group);
        if(!g)return false;
        auto key=g+CPopGroup::key;
        species=get(key+SPopGroupKey::species);category=Pointer(key+SPopGroupKey::category);
        if(!category||species==InvalidId||!source.read(p,species,category)||source.id!=group||!source.amount)return false;
        auto dest=construction::ResolveColony(base,country,target);
        if(!dest.reason.empty())return false;
        to=dest.target;
        // 1ED1CE4 takes the smaller of the whole pop group and the
        // engine's current resettlement batch size, including partial moves.
        auto batch=get(base+0x335a4a4);
        if(!batch||batch>INT32_MAX)return false;
        moving=std::min(batch,source.amount);
        return destination.read(to,species,category)&&destination.amount<=INT32_MAX-moving;
    }
    J args(Kind k)const{
        J r={{"colony_id",colony},{"action",k==AscendColony?"ascend_colony":"resettle_pop"},{"commit",true}};
        if(k==ResettlePop){r["target_colony_id"]=to.colony_id;r["pop_group_id"]=source.id;}
        return r;
    }
};
bool allocate(const Order& o,Kind k,Ptr& command)noexcept{
    __try{
        command=reinterpret_cast<Ptr(*)()>(base+factory(k))();
        if(!command||Pointer(command)!=base+layouts[k].table||get(command+32)!=InvalidId)return false;
        auto f=reinterpret_cast<Id*>(command+32);
        if(k==AscendColony)*f=o.colony;
        else{
            if(f[1]!=InvalidId||f[2]!=InvalidId)return false;
            f[0]=o.source.id;f[1]=o.to.colony_id;f[2]=o.country;
        }
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool compute(const Planet& p,Kind k,Ptr command,Id tier,tradition_quote::Table& table)noexcept{
    __try{
        if(k==AscendColony)return reinterpret_cast<Id(*)(Ptr,tradition_quote::Table*,void*)>(base+0xf013a0)(p.colony,&table,nullptr)==tier+1;
        reinterpret_cast<void(*)(Ptr,tradition_quote::Table*,void*)>(base+0x1ed2b90)(command,&table,nullptr);
        return true;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
J quote(const Planet& p,const Order& o,Kind k,Ptr command){
    if(!ready(k)||!command||Pointer(command)!=base+layouts[k].table)return nullptr;
    auto q=tradition_quote::MeasurePrice(base,actor(o.country),o.country,[&](Ptr,Ptr,tradition_quote::Table& t){
        return compute(p,k,command,o.tier,t);
    },true);
    if(!yes(q,"available"))return nullptr;
    q["scope"]=k==AscendColony?"next_colony_tier":"one_native_resettlement_batch";
    return q;
}
bool validate(const Planet& p,const Order& o,Kind k,Ptr& command,J& info){
    if(!ready(k)||!allocate(o,k,command)){info["reason"]="colony_command_unavailable";return false;}
    auto q=quote(p,o,k,command);
    if(!q.is_null()){
        info["cost_raw"]=q.at("cost_raw");info["can_cover_price"]=q.at("can_cover_price");
        for(auto key:{"cost","deficit_raw","stockpile_raw","raw_per_unit","scope"})
            if(q.contains(key))info[key]=q.at(key);
        if(k==AscendColony)info["next_ascension_tier"]=o.tier+1;
    }
    if(!exchange::validate(command,k,info)){
        info["reason"]=info.at("native_valid").is_null()?"colony_validation_unavailable":"colony_native_rejection";
        return false;
    }
    if(q.is_null()){info["reason"]="colony_quote_unavailable";return false;}
    return true;
}
bool decode(Ptr command,Record& r){
    if(!ready(r.kind)||Pointer(command)!=base+layouts[r.kind].table)return false;
    auto f=get(command+32),colony=f;
    if(r.kind==ResettlePop){
        auto g=Resolve(base,sdk::db::CPopGroup,sdk::rt::CPopGroup_id,f);
        if(!g||get(command+40)!=r.country)return false;
        colony=get(g+CPopGroup::planet);
    }
    Order o;
    auto e=construction::ResolveColony(base,r.country,colony);
    if(!e.reason.empty()||!o.bind(e.target,r.kind,f,r.kind==ResettlePop?get(command+36):InvalidId))return false;
    r.method="set_domain_control";r.args=o.args(r.kind);
    return true;
}
bool result(const Planet& p,const Order& o,Kind k,const charge::Snapshot& funds,J& e){
    e["cost_raw"]=o.cost;
    auto charges=charge::Compare(funds,charge::Read(base,world(),o.country),o.cost);
    for(auto key:{"charge_matches_quote","stockpile_delta_raw","unquoted_delta_raw","charge_window"})
        if(charges.contains(key))e[key]=charges.at(key);
    if(k==AscendColony){
        auto tier=get(p.colony+CColony::ascension_tier);
        if(tier!=o.tier+1)return false;
        e.update({{"previous_ascension_tier",o.tier},{"ascension_tier",tier},{"completed",true}});
        return true;
    }
    auto check=construction::RevalidateColony(base,o.country,o.to.colony_id,o.to.owned_slot);
    if(!check.reason.empty()||check.target.colony!=o.to.colony||check.target.carrier!=o.to.carrier)return false;
    Residents from,to;
    if(!from.read(p,o.species,o.category)||!to.read(check.target,o.species,o.category)||
       (from.id!=InvalidId&&from.id!=o.source.id)||(o.destination.id!=InvalidId&&to.id!=o.destination.id)||
       from.amount+o.moving!=o.source.amount||to.amount!=o.destination.amount+o.moving)return false;
    e.update({{"pop_group_id",o.source.id},{"target_pop_group_id",to.id},{"target_colony_id",o.to.colony_id},
        {"species_id",o.species},{"category_key",engine::DefinitionKey(o.category)},{"moved",o.moving},
        {"source_size_before",o.source.amount},{"source_size",from.amount},{"target_size_before",o.destination.amount},
        {"target_size",to.amount},{"completed",true}});
    return true;
}
bool menu(const Planet& p,const J& query,Kind k,Id offset,Id limit,Id& count,Id& unreadable,J& rows){
    const auto group=num(query,"pop_group_id"),target=num(query,"target_colony_id");
    auto add=[&](Id dest){
        if(count++<offset||rows.size()>=limit)return;
        Order o;
        if(!o.bind(p,k,group,dest)){++unreadable;return;}
        auto a=o.args(k);a.erase("commit");
        J row=a;row["arguments"]=a;row["native_valid"]=nullptr;
        if(k==AscendColony)row["ascension_tier"]=o.tier;
        else{
            row.update({{"species_id",o.species},{"category_key",engine::DefinitionKey(o.category)},
                {"source_size",o.source.amount},{"target_size",o.destination.amount},{"move_size",o.moving},
                {"target_planet_id",o.to.planet_id},{"target_carrier_id",o.to.carrier_id}});
        }
        exchange::Preview probe{k};
        row["available"]=validate(p,o,k,probe.cmd,row);
        rows.push_back(std::move(row));
    };
    if(k==AscendColony){add(InvalidId);return true;}
    if(group==InvalidId||!labor::group(p,group))return false;
    auto owned=construction::OwnedColonies(base,p.country_id);
    if(!owned.readable)return false;
    for(auto& e:owned.entries){
        if(!e.reason.empty()){++unreadable;continue;}
        auto id=e.target.colony_id;
        if(id==p.colony_id||(query.contains("target_colony_id")&&id!=target))continue;
        add(id);
    }
    return true;
}
bool production(const Planet& p,Id offset,Id limit,Id& count,Id& unreadable,J& rows){
    const auto db=Pointer(base+sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    auto defs=Pointer(db+sdk::rt::TGameDatabase_items);
    auto n=get(db+sdk::rt::TGameDatabase_count);
    if(!defs||!n||n>65536)return false;
    for(Id i=0;i<n;++i){
        budget::Raw output{},cost{},net{};
        if(!budget::read(p.colony+CColony::produces,n,i,output)||!budget::read(p.colony+CColony::upkeep,n,i,cost)||
           !budget::read(p.colony+CColony::profits,n,i,net)){++unreadable;continue;}
        if(!output&&!cost&&!net)continue;
        auto def=Pointer(defs+i*8);
        auto key=engine::DefinitionKey(def);
        if(key.empty()||get(def+8)!=i){++unreadable;continue;}
        if(count++<offset||rows.size()>=limit)continue;
        rows.push_back({{"colony_id",p.colony_id},{"resource_key",key},{"produces",double(output)/exchange::unit},
            {"upkeep",double(cost)/exchange::unit},{"profits",double(net)/exchange::unit}});
    }
    return unreadable<n;
}
}
