// PR 3 also reports ongoing edicts which later lost potential. Keep them
// observable, without manufacturing menu actions the native view omits.
J edictPage(Ptr image,Id c,const J& p){
    const bool single=image&&soloFrame(image);
    edicts::Catalog db;
    if(!image||(!single&&(image!=base||c!=targetCountry()))||!db.open(c)||
       !edicts::ready(EdictAdd)||!edicts::ready(EdictRemove))
        return {{"available",false},{"reason","edict_scope_or_profile_unavailable"}};
    for(auto& [key,value]:p.items())if(key!="edicts"&&key!="edict_key"&&key!="offset"&&key!="limit"&&
        !((key=="active_only"||key=="available_only")&&value.is_boolean()))
        return {{"available",false},{"reason","edict_filter_conflict"}};
    auto filter=p.value("edict_key","");
    const bool activeOnly=p.value("active_only",false),availableOnly=p.value("available_only",false);
    const Id offset=p.value("offset",0u),limit=(std::min)(p.value("limit",16u),32u);
    if(!limit)return {{"available",false},{"reason","edict_page_limit_invalid"}};
    const auto owner=actor(c);
    edicts::Budget budget;
    const bool prices=budget.open(c);
    auto summary=budget.summary(db);
    std::map<std::string,Id> matches;
    std::vector<Ptr> roster;
    std::set<Ptr> listed;
    for(Id i=0;i<db.count;++i){
        auto def=Pointer(db.defs+8*i);
        if(!def)continue;
        const auto key=engine::DefinitionKey(def);
        if(key.empty()||key.size()>256)continue;
        ++matches[key];
        if(listed.insert(def).second)roster.push_back(def);
    }
    for(Id i=0;i<db.n;++i){
        auto def=Pointer(db.active+0x20*i+0x10);
        if(def&&!listed.contains(def))roster.push_back(def);
    }
    J items=J::array();
    Id seen{};
    std::size_t bytes{};
    bool more=false;
    for(const auto def:roster){
        const auto key=engine::DefinitionKey(def);
        if(key.empty()||key.size()>256||(!filter.empty()&&filter!=key))continue;
        J s;
        if(!db.state(def,s,true))continue;
        const auto active=yes(s,"active");
        if(activeOnly&&!active)continue;
        const bool visible=listed.contains(def)&&!yes(s,"disabled")&&edicts::visible(c,def);
        if(!visible&&!active)continue;
        if(!availableOnly&&seen++<offset)continue;
        const auto k=active?EdictRemove:EdictAdd;
        CommandOwner obj{0,base+layouts[k].table};
        int check=-1;
        if(!visible)s["reason"]="active_outside_current_edict_menu";
        else if(matches[key]!=1)s["reason"]="ambiguous_edict_key";
        else if(!edicts::allocate(c,k,key.data(),key.size(),obj.cmd)||engine::String(obj.cmd+0x30)!=key)
            s["reason"]="edict_payload_unavailable";
        else if((check=civic_query::check(obj.cmd,k))<0)s["reason"]="native_validation_unavailable";
        if(availableOnly&&(check!=1||seen++<offset))continue;
        if(items.size()>=limit){more=true;break;}
        s["edict_key"]=key;
        s["visible_in_menu"]=visible;
        auto name=engine::Localize(base,"edict_"+key);
        if(name.empty()||name=="edict_"+key)name=engine::Localize(base,key);
        if(!name.empty())s["localized_name"]=std::move(name);
        if(!filter.empty())engine::Describe(base,"edict_"+key,s);
        if(check>=0)s["arguments"]={{"action",active?"edict_remove":"edict_add"},{"edict_key",key}};
        s["native_valid"]=check>=0?J(check==1):J(nullptr);
        s["selectable"]=check==1;
        if(!check){
            s["reason"]="native_validation_rejected";
            if(engine::semantic_detail::Profile(base)){
                choice_message::Buffer message(base);
                if(civic_query::check(obj.cmd,k,&message.data)==0){
                    auto text=message.text();
                    if(!text.empty())s["native_explanation"]=std::move(text);
                }
            }
        }
        if(!active&&visible)s["quote"]=edicts::quote(c,def);
        edicts::timing(def,owner,s);
        s["monthly_upkeep"]=prices&&budget.measure(def)?budget.amounts(budget.row):J(nullptr);
        bytes+=s.dump().size()+1;
        if(bytes>17500&&!items.empty()){more=true;break;}
        items.push_back(std::move(s));
    }
    edicts::Catalog after;
    if(!after.open(c)||actor(c)!=owner||db.defs!=after.defs||db.count!=after.count||db.active!=after.active||db.n!=after.n)
        return {{"available",false},{"reason","edict_scope_changed"}};
    const auto next=more?J(offset+items.size()):J(nullptr);
    return {{"available",true},{"country_id",c},{"edicts",std::move(items)},{"offset",offset},
        {"next_offset",next},{"summary",std::move(summary)},{"cost_scope","activation_and_separate_monthly_upkeep"},
        {"active_only",activeOnly},{"available_only",availableOnly},
        {"scope",filter.empty()?"player_menu_and_active_edicts":"requested_key"}};
}
