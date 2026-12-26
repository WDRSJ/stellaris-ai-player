// Included in government.cpp's private namespace. Ownership and catalogue
// are independent cursors. A menu row always retains the original DB key.
void DescribeTraditions(std::uintptr_t image,std::uintptr_t country,std::uint32_t actor,
    std::uint32_t offset,std::uint32_t limit,Json& page,const Json& params){
    namespace tq=tradition_quote;
    using engine::Pointer;
    using engine::DefinitionKey;
    using Id=std::uint32_t;
    using Ptr=std::uintptr_t;
    const auto keyFilter=params.value("definition_key","");
    const auto treeFilter=params.value("tree_key","");
    const auto kind=params.value("tradition_kind","");
    const bool exact=!keyFilter.empty(),available=params.value("available_only",false);
    const bool preOnly=params.value("prerequisite_only",false);
    const bool nativeDetail=params.value("native_detail",false);
    const bool probe=params.value("check_choices",false)||nativeDetail||available||preOnly||!kind.empty()||!treeFilter.empty()||exact;
    auto unavailable=[&](const char* why){
        page["eligibility_reason"]=why;
        page["next_definition_offset"]=nullptr;
        page["definition_keys"]=nullptr;
        if(probe)page["choices"]=nullptr;
    };
    if(!fleet_native::FrameReady(image)||!tq::Profile(image)||!authority::Actor(image,actor,country))
        return unavailable("native_profile_or_frame_unavailable");
    if(!kind.empty()&&kind!="tree"&&kind!="tradition"&&kind!="ascension_perk")
        return unavailable("unknown_tradition_kind");
    const auto db=Pointer(image+sdk::glob::TGameDatabase_CTraditionTypeDatabase_pInstance);
    tq::Roster roster;
    std::vector<Ptr> objects;
    if(!db||!tq::Snapshot(db+sdk::rt::TGameDatabase_items,objects)||objects.empty()||!roster.read(image,country))
        return unavailable("tradition_catalog_or_roster_unavailable");
    const auto now=CurrentHours(image);
    auto& summary=page["summary"];
    summary["max_trees_count"]=roster.maximum>=0?Json(roster.maximum):Json(nullptr);
    summary["finished_trees_count"]=std::count_if(roster.trees.begin(),roster.trees.end(),
        [&](Ptr tree){return roster.finished(tree);});
    if(roster.maximum>=0)summary["open_tree_slots"]=std::max(0,roster.maximum-static_cast<int>(roster.trees.size()));
    // This is the same native condition as the notification domain (AB5BE2),
    // independent of whether the alert has been dismissed in the local GUI.
    if(!offset||exact){
        const auto status=tq::UnlockCondition(image,country,db);
        summary["can_unlock_tradition"]=status>=0?Json(status==1):Json(nullptr);
    }
    if(!offset||probe){
        page["tradition_quote"]=tq::Describe(image,country,actor);
        page["ascension_slots"]=tq::Slots(image,country);
    }
    auto cursor=offset;
    for(auto& row:page["items"]){
        const auto heldKind=row.value("kind","");
        const auto& owned=heldKind=="tree"?roster.trees:heldKind=="tradition"?roster.nodes:roster.perks;
        const auto prior=kind.empty()&&heldKind!="tree"?
            roster.trees.size()+(heldKind=="ascension_perk"?roster.nodes.size():0):0;
        if(cursor<prior||cursor-prior>=owned.size())return unavailable("tradition_roster_changed");
        const auto target=owned[cursor++-prior];
        const auto key=DefinitionKey(target);
        if(key.empty()||row.at("key")!=key)return unavailable("tradition_roster_changed");
        const bool tree=heldKind=="tree";
        tq::Label(image,country,target,key,row,tree,tree);
        if(heldKind=="tree")row["tree_progress"]=roster.progress(target,false);
        if(heldKind=="tradition"){
            const auto group=Pointer(target+0x88);
            const auto name=DefinitionKey(group);
            if(!name.empty()&&roster.categories.contains(group)){
                row["tree_key"]=name;
                row["is_adoption"]=Pointer(group+0x190)==target;
                row["is_finisher"]=Pointer(group+0x198)==target;
            }
        }
    }
    std::map<std::string,Id> frequency;
    for(auto obj:objects){
        auto key=DefinitionKey(obj);
        if(!key.empty()&&key.size()<=256)++frequency[key];
    }
    const auto count=static_cast<Id>(objects.size());
    page["definition_count"]=count;
    Json keys=Json::array(),choices=Json::array();
    auto next=exact?0u:(std::min)(offset,count);
    const auto cap=std::clamp(limit,1u,nativeDetail&&!exact?8u:probe?24u:100u);
    const auto end=exact?count:(std::min)(count,next+(probe?192u:384u));
    bool found=false;
    std::size_t bytes{};
    for(;next<end&&keys.size()<cap;++next){
        const auto obj=objects[next];
        const auto key=DefinitionKey(obj);
        if(key.empty()||key.size()>256||(exact&&key!=keyFilter))continue;
        Id type{};
        if(!engine::Read(obj+0x80,type)||type>2)continue;
        const auto group=Pointer(obj+0x88);
        const bool perk=type==2;
        const bool opener=!perk&&roster.categories.contains(group)&&Pointer(group+0x190)==obj;
        if((kind=="ascension_perk"&&!perk)||(kind=="tree"&&!opener)||(kind=="tradition"&&perk))continue;
        if(!treeFilter.empty()&&(perk||DefinitionKey(group)!=treeFilter))continue;
        bool visible=false;
        const auto reason=roster.restriction(image,country,obj,perk,visible);
        if(!visible)continue;
        found=true;
        if(probe){
            auto choice=tq::Choice(image,country,obj,key,exact);
            tq::DescribeEligibility(choice,page.at("tradition_quote"),page.at("ascension_slots"),exact);
            if(reason||frequency[key]!=1){
                choice["selectable"]=false;
                choice["reason"]=frequency[key]!=1?"ambiguous_definition_key":reason;
            }
            if(available&&choice.at("selectable")!=true)continue;
            if(preOnly&&(choice.at("prerequisite_met")!=true||reason||frequency[key]!=1))continue;
            // Resolve country swaps and active modifier branches only after
            // visibility and the requested filters. Exact reads already did
            // this in Choice. Do not repeat rejection probes on a batch.
            if(nativeDetail&&!exact)tq::DetailText(image,country,obj,choice);
            if(!perk&&roster.categories.contains(group)){
                choice["automatic_reward"]=Pointer(group+0x198)==obj&&!roster.member(group,obj);
                if(opener||exact){
                    choice["tree_progress"]=roster.progress(group,exact);
                    Json label=Json::object();
                    tq::Label(image,country,group,DefinitionKey(group),label,nativeDetail||exact,true);
                    if(label.contains("name"))choice["tree_name"]=label.at("name");
                    if(label.contains("native_description"))choice["tree_description"]=label.at("native_description");
                }
            }
            bytes+=choice.dump().size()+key.size()+8;
            if(bytes>14500&&!keys.empty())break;
            choices.push_back(std::move(choice));
        }else{
            bytes+=key.size()+4;
            if(bytes>12000&&!keys.empty())break;
        }
        keys.push_back(key);
    }
    if(!authority::Actor(image,actor,country)||now!=CurrentHours(image)||
       Pointer(image+sdk::glob::TGameDatabase_CTraditionTypeDatabase_pInstance)!=db)
        return unavailable("tradition_scope_changed");
    if(exact)page["definition_found"]=found;
    if(nativeDetail)page["native_detail_requested"]=true;
    if(probe){
        page["choices"]=std::move(choices);
        page["choice_eligibility"]="native_and_player_menu_recheck_on_commit";
    }
    page["definition_keys"]=std::move(keys);
    page["next_definition_offset"]=!exact&&next<count?Json(next):Json(nullptr);
}
