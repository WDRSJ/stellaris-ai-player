// Included inside p0_effects.cpp. Wire designs have no source ID, version
// or recipe: compare the actual complete ordered layout on both machines.
// Keep host-only recipe, version and preconditions separate from that wire.
namespace pairedDesign {
namespace cu=sdk::cmd::create_or_update_ship_design;
namespace rt=sdk::rt;
using References=std::array<design_pair::Links,3>;
using Implementations=std::array<design_pair::Details,3>;
struct Input {
    design_commit::Book before;
    Id replaced=InvalidId;
    References links;
    Implementations implementations;
    J projects=J::array();
    J witness;
    charge::Snapshot stock;
    std::optional<design_migration::Snapshot> migration;
};
bool links(Id c,References& refs,Implementations& full){
    const Ptr owner=actor(c);
    if(!authority::Actor(base,c,owner)||
       design_pair::fleetReferences(base,owner,c,InvalidId,false,&refs[0],nullptr,&full[0]).at("state")=="unknown"||
       design_pair::fleetReferences(base,owner,c,InvalidId,true,&refs[1],nullptr,&full[1]).at("state")=="unknown"||
       design_pair::yardReferences(base,c,InvalidId,nullptr,false,&full[2]).at("state")=="unknown"||
       !authority::Actor(base,c,owner))return false;
    for(const auto& row:full[2])if(!refs[2].insert({row.object,row.parent,row.which}).second)return false;
    for(auto& entries:full)std::ranges::sort(entries,{},[](const design_pair::Link& v){return std::pair(v.object,v.parent);});
    return true;
}
J counts(const Implementations& links,Id design){
    J result=J::object();
    constexpr std::array keys{"active_ships","fleet_template_entries","shipyard_items"};
    for(unsigned i=0;i<keys.size();++i){
        auto n=std::ranges::count_if(links[i],[&](const auto& item){return item.which==design&&(i!=2||!item.platform);});
        result[keys[i]]=n;
    }
    result.update({{"ship_upgrade_targets",std::ranges::count(links[0],design,&design_pair::Link::upgrade)},
        {"template_upgrade_targets",std::ranges::count(links[1],design,&design_pair::Link::upgrade)},
        {"yard_upgrade_targets",std::ranges::count(links[2],design,&design_pair::Link::upgrade)},
        {"reinforcement_delivery_targets",std::ranges::count(links[2],design,&design_pair::Link::reinforcementTarget)},
        {"station_platform_references",std::ranges::count_if(links[2],[&](const auto& item){return item.platform&&item.matches(design);})}});
    return result;
}
bool referenced(const Implementations& links,Id id){
    for(const auto& group:links)for(const auto& ref:group)if(ref.matches(id))return true;
    return false;
}
J layout(const J& stages){
    if(!stages.is_array()||stages.empty())return nullptr;
    J result=J::array();
    for(const auto& stage:stages){
        J cores=J::array(),sections=J::array();
        for(const auto& part:stage.at("core_components"))cores.push_back(part.at("component_key"));
        for(const auto& section:stage.at("sections")){
            J slots=J::array();
            for(const auto& pos:section.at("slots"))
                slots.push_back(J::array({pos.at("slot_key"),pos.at("component_key")}));
            sections.push_back(J::array({section.at("section_key"),section.at("section_slot"),slots}));
        }
        result.push_back(J::array({stage.at("hull_key"),cores,sections}));
    }
    // Keep the usual small layout readable. Larger growth designs repeat
    // many keys and sometimes entire stages. Encode every string losslessly
    // by first-use ordinal, keeping null slots, order and stage count.
    if(result.dump().size()>2752){
        J keys=J::array(),packed=J::array();
        std::map<std::string,Id> dictionary;
        auto encode=[&](auto&& self,J& value)->void{
            if(value.is_string()){
                auto [it,added]=dictionary.emplace(value.get_ref<const std::string&>(),Id(keys.size()));
                if(added)keys.push_back(value);
                value=it->second;
            }else if(value.is_array())for(auto& part:value)self(self,part);
        };
        for(size_t i=0;i<result.size();++i){
            size_t original=0;
            while(original<i&&result.at(original)!=result.at(i))++original;
            if(original<i)packed.push_back({{"stage_ref",original}});
            else{
                auto stage=result.at(i);
                encode(encode,stage);
                packed.push_back(std::move(stage));
            }
        }
        J first=std::move(packed.at(0));
        packed.at(0)={{"keys",std::move(keys)},{"stage",std::move(first)}};
        if(packed.dump().size()<result.dump().size())return packed;
    }
    return result;
}
bool decode(Ptr cmd,Record& r){
    auto d=cmd+cu::design;
    std::uint16_t flags{};
    if(get(cmd+0x228)!=r.country||get(cmd+cu::alliance)!=InvalidId||get(cmd+cu::ship_owner_type)||
       !Read(cmd+cu::ignore_auto_gen,flags)||flags||get(d+rt::CShipDesign_id)!=InvalidId)return false;
    const auto name=engine::String(d+CShipDesign::name+CPersistentName::key);
    if(name.empty()||name.size()>96||!engine::IsUtf8(name))return false;
    auto shape=layout(designs::DraftLayout(base,d));
    if(shape.is_null())return false;
    r.method="create_ship_design";
    const auto automatic=design_commit::Upgrade(d);
    if(!automatic)return false;
    std::uint8_t literal{};
    if(!Read(d+CShipDesign::name+CPersistentName::literal,literal)||literal>1)return false;
    r.args={{"name",name},{"literal_name",literal!=0},{"layout",std::move(shape)},{"auto_upgrade",*automatic}};
    if(r.args.at("layout").at(0).is_object())r.args["layout_encoding"]="ordered_string_table_and_stage_refs";
    return r.args.dump(-1,' ',true).size()<=designs::PairedLayoutBytes;
}
// Session-local draft tokens are not meaningful on the other computer.
// Compare the exact retired layout and all affected implementation IDs,
// stages, paid records and successors instead. Neither a display name nor
// an aggregate count can stand in for this evidence.
bool sourceWitness(Id country,Input& input){
    input.witness={{"schema",1},{"source",nullptr}};
    const auto source=input.replaced;
    if(source==InvalidId)return true;
    const auto current=designs::CurrentSource(base,country,source);
    auto oldLayout=layout(designs::LiveLayout(base,source));
    if(!current.is_object()||!oldLayout.is_array()||current.at("name_variable_count")!=0||
       current.at("stage_count")!=oldLayout.size())return false;
    auto& proof=input.witness;
    proof["source"]={{"design_id",source},{"flags",current.at("flags")},{"name_key",current.at("name_key")},
        {"literal_name",current.at("literal_name")},{"layout",std::move(oldLayout)}};
    J ships=J::array(),models=J::array(),yards=J::array(),incoming=J::array();
    auto paid=input.projects;
    std::set<Id> observed;
    for(const auto& order:paid)observed.insert(order.at("queue_item_id").get<Id>());
    design_migration::Selection plan;
    if(input.migration){
        const auto& m=*input.migration;
        if(!design_migration::Select(m,source,plan))return false;
        for(const auto& [id,order]:m.paidOrders)if(observed.insert(id).second)paid.push_back(order);
        for(const auto& [key,ids]:m.incoming)incoming.push_back(J::array({key.first,key.second,ids}));
    }
    for(const auto& row:input.implementations[0])if(row.matches(source)){
        const auto found=plan.modelForShip.find(row.object);
        Id station=InvalidId;
        if(row.platform){
            if(!input.migration||!input.migration->platformStations.contains(row.object))return false;
            station=input.migration->platformStations.at(row.object);
        }
        ships.push_back(J::array({row.object,row.parent,row.which,row.stage,row.upgrade,
            found!=plan.modelForShip.end()?found->second:InvalidId,station}));
    }
    for(const auto& row:input.implementations[1])if(row.matches(source))
        models.push_back(J::array({row.object,row.extra,row.which,row.stage,row.wanted,row.queued,row.upgrade}));
    for(const auto& row:input.implementations[2])if(row.matches(source)){
        if(!observed.contains(row.object))return false;
        yards.push_back(J::array({row.object,row.parent,row.which,row.stage,row.upgrade,row.extra,row.refitShip,
                                row.reinforcement,row.reinforcementTarget,row.platform}));
    }
    proof["ships"]=std::move(ships);
    proof["templates"]=std::move(models);
    proof["yard_links"]=std::move(yards);
    proof["paid_orders"]=std::move(paid);
    proof["incoming"]=std::move(incoming);
    return proof.dump(-1,' ',true).size()<=designs::PairedReferenceBytes;
}
bool snapshot(Record& r,Input& input);
bool record(Record& r,Ptr command){
    auto recipe=r.args;
    const auto method=r.method;
    if(!decode(command,r)||r.args.at("name")!=recipe.at("name")||
       (recipe.contains("auto_upgrade")&&r.args.at("auto_upgrade")!=recipe.at("auto_upgrade")))return false;
    r.method=method;
    r.designRequest=std::move(recipe);
    if(r.designRequest.contains("hull_key")){
        const auto shape=designs::DraftLayout(base,command+cu::design);
        if(!shape.is_array()||shape.empty()||shape.at(0).at("hull_key")!=r.designRequest.at("hull_key"))return false;
        r.designSource={{"new_hull_key",r.designRequest.at("hull_key")}};
    }else r.designSource=designs::DraftSource(base,r.country,num(r.designRequest,"base_design_id"));
    Input preflight;
    return !r.designSource.is_null()&&r.designRequest.dump(-1,' ',true).size()<=designs::PairedRecipeBytes&&snapshot(r,preflight);
}
bool snapshot(Record& r,Input& input){
    auto book=designs::Names(base,r.country);
    if(!book||!links(r.country,input.links,input.implementations))return false;
    const auto& name=r.args.at("name").get_ref<const std::string&>();
    for(const auto& [id,entry]:*book){
        if(entry.key!=name&&entry.display!=name)continue;
        if(input.replaced!=InvalidId||entry.literal!=r.args.at("literal_name")||entry.key!=name||entry.owner_type||
           (layout(designs::LiveLayout(base,id))==r.args.at("layout")&&
            designs::CurrentSource(base,r.country,id).at("auto_upgrade")==r.args.at("auto_upgrade")))return false;
        input.projects=design_migration::Projects(base,r.country,id,input.links[2]);
        if(input.projects.is_null())return false;
        if(!input.projects.empty())input.stock=charge::Read(base,world(),r.country);
        if(std::ranges::any_of(input.implementations[0],[id](const auto& row){return row.matches(id);})||
           std::ranges::any_of(input.implementations[1],[id](const auto& row){return row.matches(id);})){
            if(design_migration::Validate(base,r.country,id,input.migration.emplace()))return false;
        }
        input.replaced=id;
    }
    if(input.replaced==InvalidId&&!r.args.at("literal_name").get<bool>())return false;
    if(host&&r.designRequest.contains("hull_key")){
        const auto& recipe=r.designRequest;
        if(input.replaced!=InvalidId||input.migration||r.method!="create_ship_design"||
           !recipe.at("hull_key").is_string()||recipe.contains("base_design_id")||
           recipe.contains("revision_mode")||recipe.contains("expected_version")||
           !r.designSource.contains("new_hull_key")||r.designSource.at("new_hull_key")!=recipe.at("hull_key"))return false;
        const auto access=design_blank::Lookup(base,r.country,recipe.at("hull_key").get_ref<const std::string&>());
        if(!access.selectable)return false;
        r.sourceLinks=nullptr;
    }else if(host){
        const auto source=num(r.designRequest,"base_design_id");
        auto mode=r.designRequest.value("revision_mode","save_as_new_design");
        if((mode==design_migration::Mode)!=input.migration.has_value())return false;
        const bool replace=mode=="native_replace"||mode==design_migration::Mode;
        const bool referenced=r.designSource.contains("referenced_only");
        if(referenced){
            if(replace||r.designRequest.contains("expected_version"))return false;
            bool direct=false;
            for(const auto& group:input.implementations)
                if(std::ranges::any_of(group,[source](const auto& entry){return entry.which==source;}))direct=true;
            if(!direct)return false;
        }
        if(book->contains(source)==referenced||!r.designSource.is_object()||
           r.designSource!=designs::CurrentSource(base,r.country,source)||
           (replace?source!=input.replaced:input.replaced!=InvalidId))return false;
        r.sourceLinks=counts(input.implementations,source);
    }else if(input.replaced!=InvalidId)r.method="update_ship_design";
    input.before=std::move(*book);
    return sourceWitness(r.country,input);
}
bool result(Record& r,const Input& input){
    auto book=designs::Names(base,r.country);
    References refs;
    Implementations full;
    const bool replace=input.replaced!=InvalidId;
    if(!book||book->size()!=input.before.size()+!replace||!links(r.country,refs,full)||
       (!input.migration&&full!=input.implementations))return false;
    if(input.migration){
        auto platforms=[](const design_pair::Details& all){
            design_pair::Details rows;
            for(const auto& entry:all)if(entry.platform)rows.push_back(entry);
            return rows;
        };
        if(platforms(full[2])!=platforms(input.implementations[2]))return false;
    }
    for(const auto& [id,name]:input.before){
        if(input.replaced==id){if(book->contains(id))return false;}
        else if(!book->contains(id)||book->at(id)!=name)return false;
    }
    Id added=InvalidId;
    for(const auto& [id,name]:*book){
        if(input.before.contains(id))continue;
        if(added!=InvalidId||id==InvalidId||name.owner_type||name.literal!=r.args.at("literal_name")||
           name.key!=r.args.at("name").get_ref<const std::string&>()||(!input.migration&&referenced(full,id))||
           layout(designs::LiveLayout(base,id))!=r.args.at("layout"))return false;
        added=id;
    }
    if(added==InvalidId||designs::Names(base,r.country)!=book)return false;
    const auto current=designs::CurrentSource(base,r.country,added);
    if(!current.is_object()||current.at("auto_generated")!=false||
        current.at("auto_upgrade")!=r.args.at("auto_upgrade"))return false;
    r.effect["auto_generated"]=false;
    r.effect["name_kind"]=r.args.at("literal_name")==true?"literal":"localization_key";
    r.effect["auto_upgrade"]=current.at("auto_upgrade");
    r.effect["auto_upgrade_confirmed"]=true;
    r.effect["native_design_witness"]=input.witness;
    r.effect["installed_design_flags"]=current.at("flags");
    r.effect["new_reference_generation"]=added>>24;
    r.effect["physical_refit_confirmed"]=false;
    if(replace){
        r.effect["old_reference_generation"]=input.replaced>>24;
        r.effect["old_design_id"]=input.replaced;
        r.effect["source_reference_counts"]=counts(input.implementations,input.replaced);
    }
    if(input.migration){
        design_migration::Snapshot after;
        std::set<Id> rebound;
        if(!design_migration::Capture(base,r.country,added,after,input.replaced)||
           !design_migration::Verify(*input.migration,after,input.replaced,added,r.effect,&rebound))return false;
        // The peer must agree on every native rebind, including those
        // beyond the display sample. The optional suffix is one bit of
        // evidence on the existing pre-command ship/selection identity.
        if(!rebound.empty()){
            auto& proof=r.effect.at("native_design_witness");
            for(auto& row:proof.at("ships"))if(rebound.erase(row.at(0).get<Id>()))row.push_back(true);
            if(!rebound.empty()||proof.dump(-1,' ',true).size()>designs::PairedReferenceBytes)return false;
        }
    }
    if(!input.projects.empty()){
        if(design_migration::Projects(base,r.country,input.replaced,refs[2])!=input.projects)return false;
        design_migration::ReportProjects(input.projects,r.effect);
        const auto balance=charge::Compare(input.stock,charge::Read(base,world(),r.country),J::object());
        r.effect["stockpile_delta_raw"]=balance.at("stockpile_delta_raw");
        r.effect["charge_window"]="design_command_only_not_original_payment";
    }
    if(host&&!replace&&!r.designRequest.contains("hull_key")&&
       designs::CurrentSource(base,r.country,num(r.designRequest,"base_design_id"))!=r.designSource)
        return false;
    r.effect.update({{"completed",true},{"design_id",added},{"new_design_id",added},
        {"replaces_existing",replace},{"replaced_design_id",replace?J(input.replaced):J(nullptr)},
        {"revision_mode",input.migration?design_migration::Mode:replace?"native_replace":"save_as_new_design"},{"native_in_place",false},
         {"source_preserved",!replace},{"other_designs_preserved",true},{"references_preserved",!input.migration},
         {"station_platform_references_preserved",true},{"reference_proof_includes_upgrade_targets",true},
        {"design_stage_count",r.args.at("layout").size()},{"active_ships_checked",refs[0].size()},
        {"template_entries_checked",refs[1].size()},{"shipyard_items_checked",refs[2].size()}});
    r.designSource=nullptr;
    return true;
}
}

// Domestic CAutoGenerateShipDesignCommand. Its native execute writes the
// country setting and optionally invokes the same refresh as the designer.
// Changing the setting cannot restore designs previously replaced.
namespace autoDesign {
namespace command=cmd::auto_ship_design_command;
static_assert(command::kSize==0x30&&command::setting==0x24&&command::ship_owner_type==0x28);
bool ready(){
    return localProfile(AutoDesign)&&Pointer(base+command::kVtableRva)==base+0x1caf90&&
        Pointer(base+command::kFactoryRva)==0x000030b928ec8348ULL&&
        Pointer(base+0x1ed0980)==0x83485708245c8948ULL&&
        Pointer(base+0x1ed0940)==0x57b60ffe90f40be8ULL&&
        Pointer(base+0x1ed0949)==0x7400247f80205088ULL&&
        Pointer(base+0x1ed095c)==0x287f83fe8e6a4fe8ULL&&
        Pointer(base+0x1ed09df)==0xc08548fe90f2fce8ULL;
}
bool state(Id c,J& out){
    const auto owner=actor(c);
    if(!authority::Actor(base,c,owner))return false;
    const auto at=owner+CCountry::ship_design_collection+CShipDesignCollection::auto_gen_design;
    std::uint8_t setting{};
    auto roster=designs::Names(base,c);
    if(!roster||!Read(at,setting)||setting>1)return false;
    std::set<Id> ids;
    for(const auto& [id,n]:*roster)if(!n.owner_type)ids.insert(id);
    out={{"auto_generate",setting!=0},{"ids",ids}};
    return true;
}
bool prior(Id c,const J& p,J& out){
    return ready()&&yes(p,"commit")&&p.contains("auto_generate")&&p.at("auto_generate").is_boolean()&&
        state(c,out)&&out.at("auto_generate")!=p.at("auto_generate");
}
bool allocate(Id c,bool value,Ptr& out)noexcept{
    __try{
        out=reinterpret_cast<Ptr(*)()>(base+command::kFactoryRva)();
        if(!out||Pointer(out)!=base+command::kVtableRva||get(out+0x20)!=InvalidId||
            get(out+command::ship_owner_type)||*reinterpret_cast<const std::uint8_t*>(out+command::setting))return false;
        *reinterpret_cast<Id*>(out+0x20)=c;
        *reinterpret_cast<std::uint8_t*>(out+command::setting)=std::uint8_t(value);
        return domestic::valid(out,AutoDesign);
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
bool prepare(Id c,const J& p,Ptr& out){
    J before;
    return prior(c,p,before)&&allocate(c,yes(p,"auto_generate"),out);
}
bool decode(Ptr obj,Record& r){
    std::uint8_t setting{};
    if(!ready()||get(obj+0x20)!=r.country||get(obj+command::ship_owner_type)||
        !Read(obj+command::setting,setting)||setting>1)return false;
    r.method="set_domain_control";
    r.args={{"action","auto_ship_design"},{"auto_generate",setting!=0},{"commit",true}};
    return true;
}
bool result(Record& r,const J& before){
    J after;
    if(!state(r.country,after)||after.at("auto_generate")!=r.args.at("auto_generate")||
       after.at("auto_generate")==before.at("auto_generate"))return false;
    auto old=before.at("ids").get<std::set<Id>>(),fresh=after.at("ids").get<std::set<Id>>();
    J removed=J::array(),added=J::array();
    Id nr{},na{};
    for(auto id:old)if(!fresh.contains(id)&&++nr<=64)removed.push_back(id);
    for(auto id:fresh)if(!old.contains(id)&&++na<=64)added.push_back(id);
    r.effect.update({{"completed",true},{"auto_generate_before",before.at("auto_generate")},
        {"auto_generate_designs",after.at("auto_generate")},{"designs_left_roster",removed},
        {"designs_entered_roster",added},{"removed_count",nr},{"added_count",na},
        {"truncated",nr>64||na>64},{"scope","country_generation_switch_and_immediate_roster_only"}});
    return true;
}
}
