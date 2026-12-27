// Included by economy_research.cpp. Both the isolated editor quote and the
// write path construct a new native command. No quote object is cached or
// allowed to authorize a later commit against an older game state.
namespace modification {
struct Roster {
    Id founder{engine::InvalidId};
    std::set<Id> templates,owned;
    bool operator==(const Roster&)const=default;

    static bool refs(Ptr at,std::set<Id>& out){
        const auto view=ReadArray(at,65536);
        if(!view)return false;
        for(Id i=0;i<view->size;++i){
            Id ref{};
            if(!view->Read(i,ref)||ref==engine::InvalidId||!out.insert(ref).second)return false;
        }
        const auto after=ReadArray(at,65536);
        return after&&view->size==after->size&&view->data==after->data;
    }
    bool read(Ptr actor){
        return actor&&engine::Read(actor+country_fields::founder_species_ref,founder)&&
            refs(actor+country_fields::species_templates_ref,templates)&&
            refs(actor+country_fields::owned_species_refs,owned);
    }
    bool allows(Ptr image,Id c,Id id,unsigned kind)const{
        if(kind==reforms::Update||kind==reforms::Delete)
            return id!=founder&&templates.contains(id)&&owned.contains(id);
        return id==founder||templates.contains(id)||Resident(image,c,id);
    }
};

Json List(Ptr image,Ptr actor,Id c,const Json& request,Id offset,Id limit){
    const auto reject=[](const char* reason){return Json{{"available",false},{"readback_complete",false},{"reason",reason}};};
    for(const auto& [k,v]:request.items()){
        if((k=="offset"||k=="limit")&&v.is_number_integer()&&v>=0&&v<=1048576)continue;
        if(k=="modification"&&v==true)continue;
        return reject("species_list_fields");
    }
    if(!limit||!authority::Actor(image,c,actor))return reject("species_actor_unresolved");
    species_scope::Census census;
    Roster roster;
    if(!census.read(image,c)||!roster.read(actor)||roster.founder!=census.founder)
        return reject("empire_species_roster_unavailable");
    census.ids.insert(roster.templates.begin(),roster.templates.end());
    const auto page=GetPage(static_cast<Id>(census.ids.size()),offset,(std::min)(limit,16u));
    unsigned index{},unreadable=census.unreadable;
    Json rows=Json::array();
    for(const auto id:census.ids){
        if(index>=page.end)break;
        if(index++<page.begin)continue;
        const auto object=ResolveSpecies(image,id);
        auto row=ReadSpecies(image,id);
        if(!object||!row.is_object()){
            ++unreadable;
            rows.push_back({{"species_id",id},{"available",false},{"reason","species_reference_unresolved"}});
            continue;
        }
        const auto root=Root(image,object);
        const bool resident=census.totals.contains(id);
        Traits traits;
        const auto complete=traits.read(object);
        if(!complete||root==engine::InvalidId)++unreadable;
        row.update({{"available",true},{"founder",roster.founder==id},{"owned_template",roster.templates.contains(id)},
            {"owned_species_reference",roster.owned.contains(id)},{"root_species_id",root!=engine::InvalidId?Json(root):Json(nullptr)},
            {"resident",resident||census.populationComplete?Json(resident):Json(nullptr)},
            {"population",census.populationComplete?Json(census.totals[id]):Json(nullptr)},
            {"colony_count",census.populationComplete?Json(census.colonies[id]):Json(nullptr)},
            {"explicit_rights_record",census.rightsComplete?Json(census.records.contains(id)):Json(nullptr)},
            {"name_key",Text(engine::String(object+species::name+persistent::key))},
            {"plural",Text(engine::PersistentName(image,object+species::plural))},
            {"adjective",Text(engine::PersistentName(image,object+species::adjective))},
            {"trait_keys",complete?Json(traits.keys):Json(nullptr)},
            {"modification_subject",roster.founder==id||roster.templates.contains(id)||resident}});
        if(ResolveSpecies(image,id)!=object)return reject("species_reference_changed_during_read");
        rows.push_back(std::move(row));
    }
    Roster after;
    if(!authority::Actor(image,c,actor)||!after.read(actor)||after!=roster)return reject("species_roster_changed_during_read");
    return {{"available",true},{"country_id",c},{"modification",true},{"species",std::move(rows)},
        {"subject_scope","founder_owned_templates_residents_and_explicit_rights"},
        {"population_readback_complete",census.populationComplete},{"rights_roster_complete",census.rightsComplete},
        {"readback_complete",unreadable==0},{"unreadable",unreadable},{"total_count",page.total},
        {"offset",page.begin},{"next_offset",page.end<page.total?Json(page.end):Json(nullptr)}};
}

bool ReadText(Ptr field,std::string& out){
    engine::PdxString raw{};
    if(!engine::Read(field,raw)||raw.size>4096||raw.size>raw.capacity)return false;
    out=engine::String(field);
    return out.size()==raw.size;
}
bool Appearance(Ptr object,Json& result){
    if(!object)return false;
    const auto type=engine::Pointer(object+species::class_);
    const auto key=engine::DefinitionKey(type);
    std::string portrait;
    if(!Identifier(key,256)||!ReadText(object+species::portrait,portrait))return false;
    Json names=Json::array();
    for(const auto field:{species::name,species::plural,species::adjective}){
        std::uint8_t literal{};
        std::string name;
        if(!engine::Read(object+field+persistent::literal,literal)||literal>1||
           !ReadText(object+field+persistent::key,name))return false;
        names.push_back({{"key",std::move(name)},{"literal",bool(literal)}});
    }
    result={{"class_key",key},{"portrait",std::move(portrait)},{"names",std::move(names)}};
    return true;
}
int Equivalent(Ptr image,Ptr draft,Ptr existing)noexcept{
    // The species registrar (303F1D) can reuse an equal species instead of
    // allocating a new reference. Detect coalescing *before* replacing one.
    if(!existing||engine::Pointer(image+0x4FE5A0)!=0x4828EC8348575640ULL)return -1;
    __try {return reinterpret_cast<bool(*)(Ptr,Ptr)>(image+0x4FE5A0)(existing,draft)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}

const char* Fields(const Json& args,unsigned kind){
    if(kind>=Profiles.size()||!args.is_object()||!args.contains("action")||args.at("action")!=std::string(reforms::Actions[kind])||
       !args.contains("commit")||args.at("commit")!=true)return "species_template_requires_exact_commit";
    if(!args.contains("species_id")||!Ref(args.at("species_id")))return "species_template_requires_species_id";
    for(const auto& [key,value]:args.items()){
        if(key=="species_id"||key=="action"||key=="commit")continue;
        if(kind==reforms::Apply){
            if(key=="source_species_id"&&Ref(value))continue;
            if(key=="colony_ids"&&value.is_array()&&!value.empty()&&value.size()<=MaxTargets)continue;
        }
        if(kind==reforms::Create||kind==reforms::Update){
            if(key=="trait_keys"&&value.is_array()&&value.size()<=MaxTraits)continue;
            if((key=="plural"||key=="adjective")&&value.is_string()&&Identifier(value.get_ref<const std::string&>(),MaxNameBytes)){
                if(!args.contains("name")||!args.at("name").is_string()||args.at("name")=="")
                    return "species_name_forms_require_name";
                continue;
            }
            if(key=="name"&&value.is_string()&&(value==""||Identifier(value.get_ref<const std::string&>(),MaxNameBytes)))continue;
        }
        return "species_template_invalid_field_or_size";
    }
    return nullptr;
}

// Recover the actual serialized operation from the native command. Omitted
// names are inheritance, including localized names with native variables.
// A new literal is accepted only when all three name forms round-trip.
bool Canonical(Ptr image,Id c,Ptr command,Json& result){
    const auto table=engine::Pointer(command);
    unsigned kind=0;
    while(kind<Profiles.size()&&table!=image+Profiles[kind].table)++kind;
    Id actor{},id{};
    if(kind>=Profiles.size()||!Profiles[kind].ready(image)||
       !engine::Read(command+create::country,actor)||actor!=c||
       !engine::Read(command+create::species,id)||id==engine::InvalidId)return false;
    result={{"action",reforms::Actions[kind]},{"species_id",id},{"commit",true}};
    if(kind==reforms::Delete)return true;
    const auto original=ResolveSpecies(image,id);
    if(!original)return false;
    if(kind==reforms::Apply){
        Id source{};
        Json colonies;
        if(!ProjectProfile(image)||!ReadPairs(image,command+apply::species,source,colonies)||source==id)return false;
        result.update({{"source_species_id",source},{"colony_ids",std::move(colonies)}});
        return true;
    }
    if(!EditorProfile(image))return false;
    Id expected{},observed{};
    const auto draft=command+create::template_;
    if(kind==reforms::Create){
        std::uint8_t autoApply{};
        expected=Root(image,original);
        if(expected==engine::InvalidId||!engine::Read(command+create::apply_template,autoApply)||autoApply)return false;
    }else if(!engine::Read(original+species::base_ref,expected))return false;
    Json before,after;
    Traits desired;
    if(!engine::Read(draft+species::base_ref,observed)||expected!=observed||
       !Appearance(original,before)||!Appearance(draft,after)||
       engine::Pointer(original+species::class_)!=engine::Pointer(draft+species::class_)||
       before.at("class_key")!=after.at("class_key")||before.at("portrait")!=after.at("portrait")||
       !desired.read(draft))return false;
    const auto same=SameNames(image,original,draft);
    if(same<0)return false;
    if(!same||before.at("names")!=after.at("names")){
        const auto names=Literal(draft);
        if(!names)return false;
        DescribeForms(*names,result);
    }
    result["trait_keys"]=std::move(desired.keys);
    return true;
}

const char* Build(Ptr image,Ptr actor,Id c,const Json& args,Command& cmd,Json& canonical,Json& out){
    if(const auto reason=Fields(args,cmd.kind))return reason;
    const auto kind=cmd.kind;
    const auto id=args.at("species_id").get<Id>();
    out.update({{"species_id",id},{"country_id",c},{"action",reforms::Actions[kind]}});
    Roster roster;
    const auto world=engine::Pointer(image+sdk::glob::g_CurrentGameState);
    Id hours{};
    if(!world||!engine::Read(world+rt::CGameState_date_hours,hours)||!authority::Actor(image,c,actor))
        return "species_actor_unresolved";
    if(!roster.read(actor)||!roster.allows(image,c,id,kind))return "species_template_membership_unconfirmed";
    const auto original=ResolveSpecies(image,id);
    if(!original)return "species_reference_unresolved";
    const auto root=Root(image,original);
    if(root==engine::InvalidId)return "species_base_reference_unresolved";
    out["base_species_id"]=root;
    if(!cmd.make(c,id))return "native_species_template_command_unavailable";
    Targets targets;
    Id source=engine::InvalidId;
    if(kind==reforms::Create||kind==reforms::Update){
        Traits current,desired;
        if(!EditorProfile(image)||!current.read(original))return "species_editor_or_current_traits_unavailable";
        if(const auto reason=ResolveTraits(image,args,current,desired))return reason;
        out.update({{"trait_keys_before",current.keys},{"trait_keys",desired.keys},
            {"preference_key_before",current.preference?Text(engine::String(current.preference+rt::CTrait_key)):Json(nullptr)},
            {"preference_key",desired.preference?Text(engine::String(desired.preference+rt::CTrait_key)):Json(nullptr)}});
        if(!cmd.assign(original,root))return "species_private_draft_unavailable";
        const auto names=Forms(args);
        out["name_inherited"]=names[0].empty();
        if(!names[0].empty()){
            if(!cmd.rename(names)||Literal(cmd.draft())!=names)return "species_literal_assignment_unconfirmed";
            DescribeForms(names,out);
        }
        if(const auto reason=Edit(image,actor,original,current,desired,cmd,out))return reason;
        const auto same=SameNames(image,original,cmd.draft());
        if(same<0)return "species_name_comparison_unavailable";
        std::int32_t points{},picks{};
        if(!Remaining(image,actor,cmd.draft(),points,picks))return "species_draft_budget_unavailable";
        out.update({{"remaining_trait_points",points},{"remaining_trait_picks",picks}});
        const auto valid=Combined(image,actor,original,cmd.draft(),same!=0);
        if(valid<0)return "species_editor_combination_unavailable";
        out["native_combination_valid"]=bool(valid);
        if(!valid){
            Message reason(image);
            Combined(image,actor,original,cmd.draft(),same!=0,&reason.data);
            out["native_explanation"]=reason.text();
            return "native_species_editor_combination_rejected";
        }
        auto candidates=roster.templates;
        candidates.insert(id);
        if(roster.founder!=engine::InvalidId)candidates.insert(roster.founder);
        for(const auto existing:candidates){
            const auto equivalent=Equivalent(image,cmd.draft(),ResolveSpecies(image,existing));
            if(equivalent<0)return "species_template_comparison_unavailable";
            if(equivalent){
                out["matching_species_id"]=existing;
                return "species_template_already_present";
            }
        }
    }else if(kind==reforms::Apply){
        if(!ProjectProfile(image))return "species_project_profile_unavailable";
        source=args.value("source_species_id",root);
        bool all{};
        if(const auto reason=Select(image,actor,c,source,id,args,targets,all))return reason;
        if(Root(image,ResolveSpecies(image,source))!=root)return "species_source_and_template_different_base";
        Id next{};
        if(!NextProject(actor,next))return "species_project_identity_unavailable";
        if(!cmd.pairs(source,targets.data(),static_cast<Id>(targets.size())))return "species_project_pair_assignment_failed";
        out.update({{"source_species_id",source},{"colony_ids",ColonyIds(targets)},
            {"selection",args.contains("colony_ids")?"exact_colonies":"all_owned_source_colonies"},
            {"target_colony_count",targets.size()},{"all_source_colonies",all},
            {"population_before",Total(targets,true)},{"destination_population_before",Total(targets,false)},
            {"target_populations",PopulationRows(targets)}});
    }
    if(!Canonical(image,c,cmd.object,canonical))return "species_native_payload_unconfirmed";
    if(kind==reforms::Apply&&(canonical.at("source_species_id")!=source||canonical.at("colony_ids")!=out.at("colony_ids")))
        return "species_project_pairs_changed";
    if(kind==reforms::Create||kind==reforms::Update){
        if(canonical.at("trait_keys")!=out.at("trait_keys")||
           (canonical.contains("name")&&Forms(canonical)!=Forms(args)))
            return "species_template_payload_changed";
    }
    const auto valid=cmd.check();
    if(valid<0)return "native_species_template_validation_unavailable";
    out["native_command_valid"]=bool(valid);
    if(!valid){
        if(kind==reforms::Apply&&engine::Pointer(image+sdk::fn::CString_Free)==0x834820EC83485340ULL){
            Message reason(image);
            cmd.check(&reason.data);
            out["native_explanation"]=reason.text();
        }
        return "native_species_template_command_rejected";
    }
    if(kind==reforms::Apply){
        std::int64_t price{};
        if(!Price(image,actor,original,cmd.object+apply::species,price))return "species_project_research_cost_unavailable";
        out["project_cost_raw"]=std::to_string(price);
        out["project_cost"]=price/100000.0;
    }
    Id finalHours{};
    Roster after;
    if(engine::Pointer(image+sdk::glob::g_CurrentGameState)!=world||!engine::Read(world+rt::CGameState_date_hours,finalHours)||
       finalHours!=hours||!authority::Actor(image,c,actor)||ResolveSpecies(image,id)!=original||
       !after.read(actor)||after!=roster)return "species_context_changed_during_validation";
    out.update({{"native_valid",true},{"selectable",true},{"reason",nullptr}});
    return nullptr;
}

Json Preview(Ptr image,Ptr actor,Id c,const Json& request,Id offset){
    Json report{{"available",false},{"native_valid",nullptr},{"selectable",false},{"submitted",false},
        {"readback_complete",false},{"next_offset",nullptr}};
    if(offset||request.contains("offset")||request.contains("limit")||!request.contains("modification")||
       request.at("modification")!=true||!request.contains("template_action")||!request.at("template_action").is_string()||
       request.contains("action")||request.contains("commit")){
        report["reason"]="species_draft_requires_unpaged_exact_arguments";return report;
    }
    const auto verb=request.at("template_action").get<std::string>();
    const auto kind=reforms::Kind(verb+"_species_template");
    if(!kind||(*kind!=reforms::Create&&*kind!=reforms::Update&&*kind!=reforms::Apply)){
        report["reason"]="unknown_species_template_action";return report;
    }
    auto args=request;
    args.erase("template_action");args.erase("modification");
    args["action"]=reforms::Actions[*kind];args["commit"]=true;
    report["template_action"]=verb;
    Command command(image,*kind);
    Json canonical;
    if(const auto reason=Build(image,actor,c,args,command,canonical,report)){
        report["reason"]=reason;
        if(report.value("native_combination_valid",true)==false||report.value("native_command_valid",true)==false){
            report.update({{"native_valid",false},{"readback_complete",true},{"available",true}});
        }
    }else report.update({{"available",true},{"readback_complete",true}});
    return report;
}
} // namespace modification
