// Preset field layout adapted from Yidhar/stellaris-mcp (MIT).
namespace presets {
namespace design = sdk::ent::CEmpireDesign;
namespace species = sdk::ent::CSpeciesDesign;
constexpr auto ArrayCount=0x14;
constexpr auto Ethics=design::ethic-ArrayCount;
constexpr auto Civics=Ethics+0x18;
constexpr auto Traits=species::trait-ArrayCount;
// 9D2F91 tests this predicate before using a preset. 586030 assigns one design to another.
constexpr Address IsPlayable=0x586A80;
// 583A37 constructs the database row with vtable 25238B8. Both the
// full constructor (583A3D) and copy (588F2D) subsequently replace it.
constexpr Address DesignTable=0x256D3B0,DesignDelete=0x583920,SourcePath=0x50;
bool DesignObject(Address image,Address object) {
    return object&&Pointer(object)==image+DesignTable&&Pointer(image+DesignTable)==image+DesignDelete;
}
struct Row { Address object; std::string_view source; std::string key; };

std::optional<std::vector<Address>> Array(Address address) {
    auto data=Pointer(address+0x8);
    std::uint32_t count{};
    if(!Read(address+ArrayCount,count)||count>4096||(!data&&count))return {};
    std::vector<Address> values;
    values.reserve(count);
    for(std::uint32_t i=0;i<count;++i){
        const auto item=Pointer(data+i*sizeof(Address));
        if(!item)return {};
        values.push_back(item);
    }
    if(Pointer(address+8)!=data)return {};
    std::uint32_t current{};
    if(!Read(address+ArrayCount,current)||current!=count)return {};
    return values;
}

std::optional<std::vector<Row>> All(Address image) {
    const auto db=Pointer(image+sdk::glob::CEmpireDesignDatabase_pInstance);
    if(!db)return {};
    std::vector<Row> rows;
    for(const auto [offset,source]:{std::pair{rt::CEmpireDesignDatabase_prescripted,std::string_view("prescripted")},
            std::pair{rt::CEmpireDesignDatabase_user,std::string_view("user")}}){
        auto designs=Array(db+offset);
        if(!designs)return {};
        for(auto object:*designs){
            if(!DesignObject(image,object))return {};
            auto key=engine::String(object+design::key);
            if(!key.empty())rows.push_back({object,source,std::move(key)});
        }
    }
    return rows;
}

int Playable(Address image,Address design) noexcept {
    if(Pointer(image+IsPlayable)!=0x4856415756535540ULL)return -1;
    __try {return reinterpret_cast<bool(*)(Address)>(image+IsPlayable)(design)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER) {return -1;}
}

int Validate(Address image,Address design,Text* reason,std::int32_t* civicBudget=nullptr) noexcept {
    if(Pointer(image+fn::SScopedFakeCountry_Create)!=0x74894818245C8948ULL||
        Pointer(image+fn::SScopedFakeCountry_SetDesign)!=0x44884408245C8948ULL||
        Pointer(image+fn::SScopedFakeCountry_Destroy)!=0x49085B8949DC8B4CULL||
        Pointer(image+fn::IsEmpireDesignValid)!=0x44894C10245C8948ULL)return -1;
    alignas(16) std::byte scratch[0x400]{};
    bool created{};
    int valid=-1;
    __try {
        reinterpret_cast<void(*)(void*)>(image+fn::SScopedFakeCountry_Create)(scratch);
        created=true;
        reinterpret_cast<void(*)(void*,Address,bool)>(image+fn::SScopedFakeCountry_SetDesign)(scratch,design,true);
        std::uint32_t id{};
        if(Read(reinterpret_cast<Address>(scratch)+8,id)){
            const auto actor=engine::Resolve(image,sdk::db::CCountry,rt::CCountry_id,id);
            if(actor){
                valid=reinterpret_cast<bool(*)(std::uint8_t,Address,Address,Text*)>(image+fn::IsEmpireDesignValid)(3,design,actor,reason);
                // Quote in the preset's temporary country, not the live empire.
                if(civicBudget&&Pointer(image+fn::CCountry_CalcTotalCivicPoints)==0x450000368C818B44ULL)
                    *civicBudget=reinterpret_cast<int(*)(Address)>(image+fn::CCountry_CalcTotalCivicPoints)(actor);
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
    if(created){
        __try {reinterpret_cast<void(*)(void*)>(image+fn::SScopedFakeCountry_Destroy)(scratch);}
        __except(EXCEPTION_EXECUTE_HANDLER) {if(civicBudget)*civicBudget=INT32_MIN;return -1;}
    }
    return valid;
}

void ClearReason(Address image,Text& text) noexcept {
    __try {FreeText(image,text);}
    __except(EXCEPTION_EXECUTE_HANDLER) {}
}

Json Keys(Address address,std::ptrdiff_t keyOffset,bool civics=false) {
    const auto entries=Array(address);
    if(!entries)return nullptr;
    Json out=Json::array();
    for(auto item:*entries){
        auto key=engine::String(item+keyOffset);
        if(key.empty()&&!civics)continue;
        if(!civics){out.push_back(std::move(key));continue;}
        std::int32_t points{};
        const bool read=Read(item+0x80,points);
        out.push_back({{"key",key.empty()?Json(nullptr):Json(std::move(key))},{"point_cost",read?Json(points):Json(nullptr)}});
    }
    return out;
}

Json Species(Address image,Address object) {
    auto cls=engine::DefinitionKey(Pointer(object+species::class_));
    if(cls.empty())return nullptr;
    return {{"class",std::move(cls)},{"portrait",engine::String(object+species::portrait)},
        {"name",engine::PersistentName(image,object+species::species_name)},
        {"plural",engine::PersistentName(image,object+species::species_plural)},
        {"adjective",engine::PersistentName(image,object+species::species_adjective)},
        {"biography",engine::String(object+species::species_bio)},{"name_list",engine::String(object+species::name_list)},
        {"gender",galaxy::Scalar<std::uint32_t>(object+species::gender).value_or(nullptr)},
        {"traits",Keys(object+Traits,rt::CTrait_key)}};
}

Json Ruler(Address image,Address object) {
    namespace ruler=sdk::ent::CLeaderDesign;
    return {{"class",engine::DefinitionKey(Pointer(object+ruler::leader_class))},
        {"portrait",engine::String(object+ruler::portrait)},
        {"gender_raw",galaxy::Scalar<std::uint32_t>(object+ruler::gender).value_or(nullptr)},
        {"randomized",galaxy::Scalar<std::uint8_t>(object+ruler::randomized).value_or(nullptr)},
        {"title",engine::PersistentName(image,object+ruler::ruler_title)},
        {"title_female",engine::PersistentName(image,object+ruler::ruler_title_female)},
        {"heir_title",engine::PersistentName(image,object+ruler::heir_title)},
        {"heir_title_female",engine::PersistentName(image,object+ruler::heir_title_female)},
        {"biography",engine::PersistentName(image,object+ruler::custom_biography)}};
}

Json Describe(Address image,const Row& row,bool detail) {
    const auto object=row.object;
    const auto playable=Playable(image,object);
    Text reason;
    std::int32_t civicBudget=INT32_MIN;
    const auto valid=Validate(image,object,&reason,detail?&civicBudget:nullptr);
    const auto explanation=valid==0?engine::String(reinterpret_cast<Address>(&reason)+0x10):std::string{};
    ClearReason(image,reason);
    Json data={{"key",row.key},{"source",row.source},{"name",engine::PersistentName(image,object+design::name)},
        {"species",engine::PersistentName(image,object+design::species+species::species_name)},
        {"origin",engine::DefinitionKey(Pointer(object+design::origin))},{"ethics",Keys(object+Ethics,0x20)},
        {"playable",playable<0?Json(nullptr):Json(playable!=0)},{"valid",valid<0?Json(nullptr):Json(valid!=0)}};
    if(!detail)return data;
    if(!explanation.empty())data["invalid_reason"]=explanation;
    if(playable<0)data["playable_error"]="native_preset_playability_unavailable";
    if(valid<0)data["validation_error"]="native_preset_validation_unavailable";
    data.update({{"adjective",engine::PersistentName(image,object+design::adjective)},
        {"species",Species(image,object+design::species)},{"secondary_species",Species(image,object+design::secondary_species)},
        {"authority",engine::DefinitionKey(Pointer(object+design::authority))},{"ruler",Ruler(image,object+design::ruler)},
        {"government",engine::DefinitionKey(Pointer(object+design::government))},
        {"civics",Keys(object+Civics,0x20,true)},{"ship_prefix",engine::PersistentName(image,object+design::ship_prefix)},
        {"ship_set",engine::String(object+design::graphical_culture)},{"city_set",engine::String(object+design::city_graphical_culture)},
        {"room",engine::String(object+design::room)},{"advisor_voice",engine::String(object+design::advisor_voice_type)},
        {"home",{{"planet_class",engine::DefinitionKey(Pointer(object+design::planet_class))},
            {"planet_name",engine::PersistentName(image,object+design::planet_name)},
            {"system_name",engine::PersistentName(image,object+design::system_name)},
            {"initializer",engine::String(object+design::initializer)}}},
        {"disallow_editing",galaxy::Scalar<std::uint8_t>(object+design::disallow_editing).value_or(nullptr)}});
    Json labels=Json::object();
    const auto label=[&](const Json& value){
        if(!value.is_string())return;
        const auto& key=value.get_ref<const std::string&>();
        if(key.empty()||labels.contains(key))return;
        auto name=engine::Localize(image,key);
        if(!name.empty())labels[key]=std::move(name);
    };
    for(const char* field:{"authority","government","origin","advisor_voice","ship_set","city_set"})label(data.at(field));
    label(data.at("home").at("planet_class"));label(data.at("ruler").at("class"));
    for(const auto& key:data.at("ethics"))label(key);
    for(const auto& civic:data.at("civics"))label(civic.at("key"));
    for(const char* field:{"species","secondary_species"})if(data.at(field).is_object()){
        label(data.at(field).at("class"));
        for(const auto& key:data.at(field).at("traits"))label(key);
    }
    data["localized_names"]=std::move(labels);
    if(row.source=="user")data["spawn_raw"]=galaxy::Scalar<std::int32_t>(object+design::spawn_enabled).value_or(nullptr);
    bool costComplete=data.at("civics").is_array();
    std::int64_t used{};
    if(costComplete)for(const auto& civic:data.at("civics")){
        if(civic.at("point_cost").is_null()){costComplete=false;break;}
        used+=civic.at("point_cost").get<std::int32_t>();
    }
    data["civic_points"]={{"total",civicBudget!=INT32_MIN?Json(civicBudget):Json(nullptr)},
        {"used",costComplete?Json(used):Json(nullptr)},
        {"free",costComplete&&civicBudget!=INT32_MIN?Json(civicBudget-used):Json(nullptr)}};
    return data;
}

Json ReadPage(Address image,const Json& args) {
    for(const auto& [key,_]:args.items()){
        if(key!="section"&&key!="key"&&key!="source"&&key!="offset"&&key!="limit")
            return Error("invalid_request","preset_query_fields");
    }
    for(const auto name:{"key","source"})if(args.contains(name)&&!args.at(name).is_string())
        return Error("invalid_request","preset_identifier_required");
    for(const auto name:{"offset","limit"})if(args.contains(name)&&
        (!args.at(name).is_number_integer()||args.at(name)<0||args.at(name)>8192))
        return Error("invalid_request","preset_paging_fields");
    const auto exact=args.value("key",""),source=args.value("source","");
    const auto offset=args.value("offset",std::size_t{}),limit=args.value("limit",std::size_t{8});
    if(!limit||limit>32||(args.contains("key")&&(exact.empty()||exact.size()>192||offset||args.contains("limit")))||
        (!source.empty()&&source!="user"&&source!="prescripted"))return Error("invalid_request","preset_query_fields");
    auto rows=All(image);
    if(!rows)return Error("unavailable_action","native_preset_roster_unavailable");
    std::erase_if(*rows,[&](const Row& row){
        return (!exact.empty()&&row.key!=exact)||(!source.empty()&&row.source!=source);
    });
    if(!exact.empty()){
        if(rows->size()!=1)return Error("invalid_target",rows->empty()?"preset_not_found":"preset_source_required");
        return {{"status","ok"},{"design",Describe(image,rows->front(),true)}};
    }
    const auto end=(std::min)(rows->size(),offset+limit);
    Json page=Json::array();
    for(auto i=offset;i<end;++i)page.push_back(Describe(image,rows->at(i),false));
    return {{"status","ok"},{"designs",std::move(page)},{"count",rows->size()},{"offset",offset},
        {"next_offset",end<rows->size()?Json(end):Json(nullptr)}};
}
} // namespace presets
