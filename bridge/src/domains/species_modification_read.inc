// Included in economy_research.cpp. Native layouts/calls cross-checked with
// Yidhar/stellaris-mcp species_manager.cpp (MIT) and this exact-build SDK.
namespace modification {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
namespace rt=sdk::rt;
namespace species=sdk::ent::CSpecies;
namespace deletion=sdk::cmd::delete_species_mod_template_command;
constexpr Ptr DeleteDestroy=0x1CAFD0,DeleteCheck=0x1EDB720,DeleteRun=0x1EDB7B0;
bool DeleteProfile(Ptr base) noexcept {
    const auto table=base+deletion::kVtableRva;
    return base&&engine::Pointer(table)==base+DeleteDestroy&&engine::Pointer(table+8*sizeof(Ptr))==base+DeleteCheck&&
       engine::Pointer(table+9*sizeof(Ptr))==base+DeleteRun&&
       engine::Pointer(base+deletion::kFactoryRva)==0x0028b928ec8348ULL&&
       engine::Pointer(base+deletion::kFactoryRva+9)==0x48d233014ea332e8ULL&&
       engine::Pointer(base+DeleteCheck)==0x4c0147eab9158b48ULL&&
       m56::effects::entry(base,DeleteRun,0x8b4820ec83485340ULL)&&
       engine::Pointer(base+DeleteDestroy)==0x8d4820ec83485340ULL;
}
struct DeleteCommand {
    Ptr base,object{};
    bool Make(Id owner,Id target) noexcept {
        __try {
            object=reinterpret_cast<Ptr(*)()>(base+deletion::kFactoryRva)();
            if(!object||engine::Pointer(object)!=base+deletion::kVtableRva)return false;
            *reinterpret_cast<Id*>(object+deletion::country)=owner;
            *reinterpret_cast<Id*>(object+deletion::species)=target;
            return true;
        }
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    int Check() noexcept {
        // This validator tail-calls a boolean predicate, without producing
        // a native string. Report the verdict, not a fabricated explanation.
        __try {return reinterpret_cast<bool(*)(Ptr,Ptr)>(base+DeleteCheck)(object,0)?1:0;}
        __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool Execute() noexcept {
        __try {reinterpret_cast<void(*)(Ptr)>(base+DeleteRun)(object);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    ~DeleteCommand() noexcept {
        if(!object||engine::Pointer(object)!=base+deletion::kVtableRva)return;
        __try {reinterpret_cast<void(*)(Ptr,unsigned)>(base+DeleteDestroy)(object,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
};

std::optional<bool> Contains(Ptr array,Id id){
    const auto before=ReadArray(array,rt::TPdxRef_index_mask+1);
    if(!before)return {};
    unsigned count{};
    for(Id i=0;i<before->size;++i){Id ref{};if(!before->Read(i,ref))return {};count+=ref==id;}
    const auto after=ReadArray(array,rt::TPdxRef_index_mask+1);
    if(!after||before->size!=after->size||before->data!=after->data||count>1)return {};
    return count==1;
}

Json Delete(Ptr base,Id owner,Id id,const Json& args,const std::function<bool()>& live){
    Json out={{"status","unavailable_action"},{"submitted",false},{"species_id",id},{"country_id",owner},
        {"action","delete_species_template"}};
    const auto reject=[&](const char* reason){out["reason"]=reason;return out;};
    if(args.size()!=3||args.value("action","")!="delete_species_template"||args.value("commit",false)!=true||
       !args.contains("species_id")||!args.at("species_id").is_number_integer()||args.at("species_id")!=id||
       id==engine::InvalidId)return reject("species_delete_requires_exact_commit");
    if(!live()||!DeleteProfile(base))return reject("native_species_delete_unavailable");
    const auto country=engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,owner);
    const auto speciesObject=engine::Resolve(base,sdk::db::CSpecies,rt::CSpecies_id,id);
    Id founder{};
    const auto owned=country+country_fields::owned_species_refs,templates=country+country_fields::species_templates_ref;
    const auto current=[&]{Id ref{};return live()&&authority::Actor(base,owner,country)&&speciesObject&&
        engine::Read(country+country_fields::founder_species_ref,ref)&&ref==founder&&id!=ref&&
        engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,owner)==country&&
        engine::Resolve(base,sdk::db::CSpecies,rt::CSpecies_id,id)==speciesObject&&
        Contains(templates,id)==true&&Contains(owned,id)==true;};
    if(!country||!engine::Read(country+country_fields::founder_species_ref,founder)||!current())
        return reject("species_template_membership_unconfirmed");
    DeleteCommand cmd{base};
    if(!cmd.Make(owner,id))return reject("native_species_delete_command_unavailable");
    const auto valid=cmd.Check();
    if(valid!=1)return reject(valid==0?"native_species_delete_rejected":"native_species_delete_check_unavailable");
    if(!current())return reject("species_template_changed_before_execution");
    out.update({{"status","outcome_unknown"},{"submitted",nullptr},{"do_not_retry",true}});
    if(!cmd.Execute())return out;
    out["submitted"]=true;
    if(live()&&authority::Actor(base,owner,country)&&
       Contains(templates,id)==false&&Contains(owned,id)==false){
        out.update({{"status","completed"},{"completed",true},{"completion_confirmed",true},
            {"template_removed_from_empire",true},{"removed_from_owned_species",true},
            {"native_species_reference_retained",engine::Resolve(base,sdk::db::CSpecies,rt::CSpecies_id,id)?Json(true):Json(nullptr)}});
    }
    return out;
}

bool Cost(Ptr base,Ptr trait,Ptr country,std::int32_t& points) noexcept {
    if(engine::Pointer(base+sdk::fn::CTrait_GetCost)!=0x81485708245C8948ULL)return false;
    __try {points=reinterpret_cast<int(*)(Ptr,Ptr)>(base+sdk::fn::CTrait_GetCost)(trait,country);return true;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}

bool Remaining(Ptr base,Ptr country,Ptr target,std::int32_t& points,std::int32_t& picks) noexcept {
    // The native bool is not a call-success flag. Both out parameters must
    // have been written, including when the remaining budget is zero.
    points=picks=INT32_MIN;
    if(engine::Pointer(base+sdk::fn::NSpeciesModification_HasFreeSpeciesTraitPoints)!=0x83485708245C8948ULL)return false;
    __try {reinterpret_cast<bool(*)(Ptr,Ptr,int*,int*)>(base+sdk::fn::NSpeciesModification_HasFreeSpeciesTraitPoints)(country,target,&points,&picks);}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    return points!=INT32_MIN&&picks!=INT32_MIN;
}

Json Trait(Ptr base,Ptr trait,Ptr country){
    if(!trait)return nullptr;
    auto key=engine::String(trait+rt::CTrait_key);
    std::int32_t cost{};
    const bool priced=Cost(base,trait,country,cost);
    const auto name=key.size()<=256?engine::Localize(base,key):std::string{};
    return {{"key",key.size()<=256?Text(std::move(key)):Json(nullptr)},{"localized_name",Text(name)},
        {"point_cost",priced?Json(cost):Json(nullptr)}};
}

void DescribeTrait(Ptr base,Ptr country,Ptr source,Ptr trait,Json& row,bool explain);
Id Root(Ptr image,Ptr object)noexcept;

Json Page(Ptr base,Ptr country,Id owner,const Json& args,Id offset,Id limit){
    const auto reject=[](const char* reason){return Json{{"available",false},{"reason",reason},{"readback_complete",false}};};
    for(const auto& [k,v]:args.items()){
        if((k=="offset"||k=="limit")&&v.is_number_integer()&&v>=0&&v<=0x100000)continue;
        if(k=="modification"&&v==true)continue;
        if(k=="species_id"&&v.is_number_integer()&&v>=0&&v<engine::InvalidId)continue;
        if((k=="editor_only"||k=="available_only")&&v.is_boolean())continue;
        if(k=="trait_key"&&v.is_string()){
            const auto& key=v.get_ref<const std::string&>();
            if(!key.empty()&&key.size()<=256&&key.find('\0')==key.npos&&engine::IsUtf8(key))continue;
        }
        return reject("species_modification_query_fields");
    }
    if(!limit||!args.contains("species_id"))return reject("species_modification_requires_species_id");
    if(engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,owner)!=country)return reject("species_actor_unresolved");
    const auto id=args.at("species_id").get<Id>();
    const auto key=args.value("trait_key","");
    const bool availableOnly=args.value("available_only",false);
    const bool editorOnly=args.value("editor_only",false)||availableOnly;
    if(!key.empty()&&offset)return reject("single_trait_excludes_catalog_offset");
    Id founder{};
    const auto templates=ReadArray(country+country_fields::species_templates_ref,rt::TPdxRef_index_mask+1);
    if(!country||!engine::Read(country+country_fields::founder_species_ref,founder))return reject("species_identity_unavailable");
    bool isTemplate=false,templateComplete=templates.has_value();
    if(templates)for(Id i=0;i<templates->size;++i){
        Id ref{};
        if(!templates->Read(i,ref)){templateComplete=false;break;}
        if(ref==id){isTemplate=id!=founder;break;}
    }
    species_scope::Census census;
    const bool counted=census.read(base,owner,id,false)&&census.founder==founder;
    const bool resident=counted&&census.totals.contains(id);
    if(id!=founder&&!isTemplate&&!resident)
        return reject(templateComplete&&counted&&census.populationComplete?
            "species_not_founder_resident_or_owned_template":"species_membership_unconfirmed");
    const auto target=engine::Resolve(base,sdk::db::CSpecies,rt::CSpecies_id,id);
    if(!target)return reject("species_reference_unresolved");
    auto identity=ReadSpecies(base,id);
    if(identity.is_null())return reject("species_reference_unresolved");
    // Some inherited names have no key. The full reference, never the name
    // or a duplicate/empty key, determines which object is queried.
    identity["name_key"]=Text(engine::String(target+species::name+sdk::ent::CPersistentName::key));
    identity["subject_scope"]=id==founder?"founder":isTemplate?"owned_template":"resident";
    const auto root=Root(base,target);
    identity["root_species_id"]=root==engine::InvalidId?Json(nullptr):Json(root);
    identity["plural"]=Text(engine::PersistentName(base,target+species::plural));
    identity["adjective"]=Text(engine::PersistentName(base,target+species::adjective));
    const bool complete=counted&&census.populationComplete;
    identity["resident"]=complete||resident?Json(resident):Json(nullptr);
    identity["population"]=complete?Json(census.totals[id]):Json(nullptr);
    identity["colony_count"]=complete?Json(census.colonies[id]):Json(nullptr);
    Json locations=Json::array();
    for(const auto& location:census.locations){
        if(locations.size()==256)break;
        locations.push_back({{"colony_id",location.colony},{"population",location.amount}});
    }
    Json deleteCheck=nullptr;
    if(isTemplate){
        DeleteCommand cmd{base};
        const auto ownedMembership=Contains(country+country_fields::owned_species_refs,id);
        const auto decision=ownedMembership==true&&DeleteProfile(base)&&cmd.Make(owner,id)?cmd.Check():-1;
        Id currentFounder{};
        if(Contains(country+country_fields::species_templates_ref,id)!=true||
            Contains(country+country_fields::owned_species_refs,id)!=ownedMembership||
            !engine::Read(country+country_fields::founder_species_ref,currentFounder)||currentFounder!=founder||
            engine::Resolve(base,sdk::db::CSpecies,rt::CSpecies_id,id)!=target||
            engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,owner)!=country)return reject("species_template_changed_during_read");
        deleteCheck={{"species_id",id},{"native_valid",decision<0?Json(nullptr):Json(decision>0)},{"native_explanation",nullptr},
            {"reason",ownedMembership!=true?Json("species_template_membership_unconfirmed"):
                decision<0?Json("native_species_delete_check_unavailable"):decision==0?Json("native_species_delete_rejected"):Json(nullptr)},
            {"submitted",false}};
    }
    const auto set=target+species::traits;
    const auto current=engine::Pointer(set+rt::CTraitSet_traits_data);
    Id n{};
    bool valid=engine::Read(set+rt::CTraitSet_traits_count,n)&&n<=128&&(!n||current);
    std::int64_t used{},pickCount{};
    Json currentRows=Json::array();
    if(valid)for(Id i=0;i<n;++i){
        auto row=Trait(base,engine::Pointer(current+i*sizeof(Ptr)),country);
        if(!row.is_object()){valid=false;continue;}
        if(row.at("point_cost").is_null())valid=false;
        else {const auto cost=row.at("point_cost").get<int>();used+=cost;if(cost)++pickCount;}
        currentRows.push_back(std::move(row));
    }
    Id after{};
    valid=valid&&engine::Read(set+rt::CTraitSet_traits_count,after)&&after==n&&engine::Pointer(set+rt::CTraitSet_traits_data)==current;
    std::int32_t points{},picks{};
    const auto budget=Remaining(base,country,target,points,picks);
    const auto db=engine::Pointer(base+sdk::glob::TGameDatabase_CTraitDatabase_pInstance);
    const auto data=db?engine::Pointer(db+rt::CTraitDatabase_traits):0;
    Id count{};
    bool catalog=db&&engine::Read(db+rt::CTraitDatabase_traits+12,count)&&count<=65536&&(!count||data);
    auto i=offset;
    bool pageComplete=true;
    Json candidates=Json::array();
    // The cursor is the next database index, including skipped definitions.
    // Limit the work of a sparse page even when almost all MOD traits are
    // hidden, but scan all keys for an exact lookup to detect duplicates.
    const auto width=(std::min)(limit,16u);
    bool matched{};
    if(catalog)for(;i<count&&(!key.empty()||(candidates.size()<width&&i-offset<512));++i){
        const auto candidate=engine::Pointer(data+i*sizeof(Ptr));
        if(!key.empty()){
            if(!candidate||engine::String(candidate+rt::CTrait_key)!=key)continue;
            if(matched)return reject("trait_key_ambiguous");
            matched=true;
        }
        auto row=Trait(base,candidate,country);
        if(!row.is_object())row={{"key",nullptr},{"point_cost",nullptr}};
        if(candidate&&valid)DescribeTrait(base,country,target,candidate,row,!key.empty()||!availableOnly);
        if(row.at("key").is_null()||row.at("point_cost").is_null())pageComplete=false;
        if(editorOnly){
            if(!row.contains("visible_in_editor")||row.at("visible_in_editor").is_null())pageComplete=false;
            if(!row.contains("visible_in_editor")||row.at("visible_in_editor")!=true)continue;
            if(availableOnly&&row.at("native_toggle_valid").is_null())pageComplete=false;
            if(availableOnly&&row.at("native_toggle_valid")!=true)continue;
        }
        row["catalog_index"]=i;
        row["trait_key"]=row.at("key");
        candidates.push_back(std::move(row));
    }
    catalog=catalog&&engine::Pointer(base+sdk::glob::TGameDatabase_CTraitDatabase_pInstance)==db&&
        engine::Read(db+rt::CTraitDatabase_traits+12,after)&&after==count&&engine::Pointer(db+rt::CTraitDatabase_traits)==data;
    if(engine::Resolve(base,sdk::db::CCountry,rt::CCountry_id,owner)!=country||
       engine::Resolve(base,sdk::db::CSpecies,rt::CSpecies_id,id)!=target)
        return reject("species_reference_changed_during_read");
    return {{"available",true},{"species",std::move(identity)},{"country_id",owner},{"delete_check",std::move(deleteCheck)},
        {"resident_colonies",std::move(locations)},{"resident_colonies_complete",complete&&census.locations.size()<=256},
        {"population_readback_complete",complete},{"colony_count_observed",census.locations.size()},
        {"current_traits",std::move(currentRows)},{"current_traits_complete",valid},
        {"trait_points",{{"used",valid?Json(used):Json(nullptr)},{"free",budget?Json(points):Json(nullptr)},
            {"total",valid&&budget?Json(used+points):Json(nullptr)}}},
        {"trait_picks",{{"used",valid?Json(pickCount):Json(nullptr)},{"free",budget?Json(picks):Json(nullptr)},
            {"used_basis","current_traits_with_nonzero_native_cost"},
            {"total",valid&&budget?Json(pickCount+picks):Json(nullptr)}}},
        {"trait_found",key.empty()||!catalog?Json(nullptr):Json(matched)},{"editor_only",editorOnly},
        {"available_only",availableOnly},{"catalog_definition_count",catalog?Json(count):Json(nullptr)},
        {"trait_catalog",catalog?std::move(candidates):Json(nullptr)},{"catalog_scope","single_change_in_current_setup"},
        {"draft_query","get_species(modification=true,species_id,template_action=create|modify|apply)"},
        {"readback_complete",valid&&budget&&catalog&&pageComplete&&complete&&templateComplete&&root!=engine::InvalidId},
        {"total_count",catalog&&!editorOnly&&key.empty()?Json(count):Json(nullptr)},
        {"offset",offset},{"next_offset",catalog&&i<count?Json(i):Json(nullptr)}};
}
}
