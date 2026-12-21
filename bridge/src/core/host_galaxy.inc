// Field definitions and setting encodings adapted from Yidhar/stellaris-mcp (MIT).
namespace galaxy {
constexpr auto kSpOff=sdk::ent::CSettings::galaxy_config_sp;
namespace gs = sdk::ent::SGalaxyConfigSettings;
constexpr std::int64_t FixedScale=100000;
enum class Kind { Str, Int, Fixed, Enum, Bool };
struct EnumNames { const char* const* keys{}; std::size_t count{}; std::uint32_t unset{}; };

template<std::size_t N>
constexpr EnumNames Names(const char* const (&keys)[N],std::uint32_t unset) {
    return {keys,N,unset};
}

struct Field { std::string_view name; Kind kind; std::ptrdiff_t offset; EnumNames names{}; };
constexpr Field Fields[]{
    { "template", Kind::Str, gs::template_ },
    { "shape", Kind::Str, gs::shape },
    { "num_empires", Kind::Int, gs::num_empires },
    { "num_advanced_empires", Kind::Int, gs::num_advanced_empires },
    { "num_fallen_empires", Kind::Int, gs::num_fallen_empires },
    { "num_marauder_empires", Kind::Int, gs::num_marauder_empires },
    { "num_nomad_empires", Kind::Int, gs::num_nomad_empires },
    { "num_guaranteed_colonies", Kind::Int, gs::num_guaranteed_colonies },
    { "mid_game_start", Kind::Int, gs::mid_game_start },
    { "end_game_start", Kind::Int, gs::end_game_start },
    { "victory_year", Kind::Int, gs::victory_year },
    { "colonizable_planet_odds", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_colonizable_planet_odds },
    { "resource_abundance", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_resource_abundance },
    { "primitive_odds", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_primitive_odds },
    { "crises", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_crises },
    { "technology", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_technology },
    { "traditions", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_traditions },
    { "naval_capacity_mult", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_naval_capacity_mult },
    { "command_limit_galaxy_mult", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_command_limit_galaxy_mult },
    { "logistic_ceiling_v2", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_logistic_ceiling_v2 },
    { "growth_scale", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_growth_scale },
    { "logistics_fleet_upkeep_costs", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_logistics_fleet_upkeep_costs },
    { "logistics_planet_deficit_costs", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_logistics_planet_deficit_costs },
    { "num_wormhole_pairs", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_num_wormhole_pairs },
    { "num_gateways", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_num_gateways },
    { "num_hyperlanes", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_num_hyperlanes },
    { "fallen_empire_strength_scale", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_fallen_empire_strength_scale },
    { "voidworms_scaling", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_voidworms_scaling },
    { "cutholoids_scaling", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_cutholoids_scaling },
    { "cosmic_storm_devastation", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_cosmic_storm_devastation },
    { "cosmic_storm_spawn_cooldown_scale", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_cosmic_storm_spawn_cooldown_scale },
    { "cosmic_storm_early_game_spawn_chance_scale", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_cosmic_storm_early_game_spawn_chance_scale },
    { "cosmic_storm_mid_game_spawn_chance_scale", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_cosmic_storm_mid_game_spawn_chance_scale },
    { "cosmic_storm_late_game_spawn_chance_scale", Kind::Fixed, sdk::rt::SGalaxyConfigSettings_cosmic_storm_late_game_spawn_chance_scale },
    { "cosmic_storm_early_game_spawn_max_cap", Kind::Int, gs::cosmic_storm_early_game_spawn_max_cap },
    { "cosmic_storm_mid_game_spawn_max_cap", Kind::Int, gs::cosmic_storm_mid_game_spawn_max_cap },
    { "cosmic_storm_late_game_spawn_max_cap", Kind::Int, gs::cosmic_storm_late_game_spawn_max_cap },
    // the serializer's unset values: difficulty 2 (ensign) and tech scaling 2 (normal), else 0
    { "difficulty", Kind::Enum, gs::difficulty, Names(sdk::enums::Difficulty, 2) },
    { "aggressiveness", Kind::Enum, gs::aggressiveness, Names(sdk::enums::Aggressiveness, 0) },
    { "crisis_type", Kind::Enum, gs::crisis_type, Names(sdk::enums::CrisisType, 0) },
    { "scaling", Kind::Enum, gs::scaling, Names(sdk::enums::Scaling, 0) },
    { "technology_difficulty_scale", Kind::Enum, gs::technology_difficulty_scale, Names(sdk::enums::TechScaling, 2) },
    { "advanced_starts_near_player", Kind::Bool, gs::advanced_starts_near_player },
    { "random_empires", Kind::Bool, gs::random_empires },
    { "random_advanced_empires", Kind::Bool, gs::random_advanced_empires },
    { "random_fallen_empires", Kind::Bool, gs::random_fallen_empires },
    { "random_marauder_empires", Kind::Bool, gs::random_marauder_empires },
    { "random_nomad_empires", Kind::Bool, gs::random_nomad_empires },
    { "caravaneers_enabled", Kind::Bool, gs::caravaneers_enabled },
    { "lgate_enabled", Kind::Bool, gs::lgate_enabled },
    { "difficulty_adjusted_ai_modifiers", Kind::Bool, gs::difficulty_adjusted_ai_modifiers },
    { "clustered", Kind::Bool, sdk::ent::SGalaxyConfigSettingsSP::clustered - kSpOff },
    { "ironman", Kind::Bool, sdk::ent::SGalaxyConfigSettingsSP::ironman - kSpOff },
    { "ideologies_enabled", Kind::Bool, gs::ideologies_enabled },
};

Address Settings(Address image) {
    const auto settings=Pointer(image+sdk::glob::CSettings_pInstance);
    return settings?settings+kSpOff:0;
}

std::string Lower(std::string_view value) {
    std::string result(value);
    for(auto& c:result)if(c>='A'&&c<='Z')c=static_cast<char>(c-'A'+'a');
    return result;
}

std::string Choice(const EnumNames& names,std::size_t index) {
    std::string_view prefix=names.keys[0];
    for(std::size_t i=1;i<names.count;++i){
        const std::string_view key=names.keys[i];
        std::size_t equal{};
        while(equal<prefix.size()&&equal<key.size()&&prefix[equal]==key[equal])++equal;
        prefix=prefix.substr(0,equal);
    }
    const auto end=prefix.rfind('_');
    return Lower(std::string_view(names.keys[index]).substr(end==std::string_view::npos?0:end+1));
}

template<class T>
std::optional<Json> Scalar(Address address) {
    T value{};
    if(!Read(address,value))return {};
    return Json(value);
}

std::optional<Json> ReadRaw(Address config,const Field& field) {
    const auto address=config+field.offset;
    switch(field.kind){
    case Kind::Str:{
        engine::PdxString native{};
        if(!Read(address,native)||native.size>native.capacity||native.size>4096)return {};
        auto value=engine::String(address);
        if(native.size&&value.empty())return {};
        return Json(std::move(value));
    }
    case Kind::Int:return Scalar<std::int32_t>(address);
    case Kind::Fixed:return Scalar<std::int64_t>(address);
    case Kind::Enum:return Scalar<std::uint32_t>(address);
    case Kind::Bool:{
        std::uint8_t value{};
        if(!Read(address,value)||value>1)return {};
        return Json(value!=0);
    }
    }
    return {};
}

Json Decode(const Field& field,const Json& raw) {
    switch(field.kind){
    case Kind::Str:return raw.get_ref<const std::string&>().empty()?Json(nullptr):raw;
    case Kind::Int:return raw==-1?Json(nullptr):raw;
    case Kind::Fixed:return raw==-FixedScale?Json(nullptr):Json(raw.get<double>()/FixedScale);
    case Kind::Enum:{
        const auto value=raw.get<std::uint32_t>();
        return value<field.names.count?Json(Choice(field.names,value)):raw;
    }
    case Kind::Bool:return raw;
    }
    return nullptr;
}

std::optional<Json> Encode(const Field& field,const Json& value) {
    switch(field.kind){
    case Kind::Str:{
        if(value.is_null())return Json("");
        if(!value.is_string())return {};
        const auto& name=value.get_ref<const std::string&>();
        if(name.size()>192||name.find('\0')!=std::string::npos||!engine::IsUtf8(name))return {};
        return value;
    }
    case Kind::Int:
        if(value.is_null())return Json(-1);
        if(value.is_number_unsigned())return value.get<std::uint64_t>()<=100000?std::optional<Json>(value):std::nullopt;
        if(value.is_number_integer()&&value.get<std::int64_t>()>=-1&&value.get<std::int64_t>()<=100000)return value;
        return {};
    case Kind::Fixed:{
        if(value.is_null())return Json(-FixedScale);
        if(!value.is_number())return {};
        const auto number=value.get<double>();
        if(!std::isfinite(number)||number<0||number>1000)return {};
        return Json(std::llround(number*FixedScale));
    }
    case Kind::Enum:{
        if(value.is_null())return Json(field.names.unset);
        if(value.is_number_integer()&&value>=0&&value<field.names.count)return value;
        if(!value.is_string())return {};
        const auto choice=Lower(value.get_ref<const std::string&>());
        for(std::size_t i=0;i<field.names.count;++i){
            if(choice==Choice(field.names,i)||choice==Lower(field.names.keys[i]))return Json(i);
        }
        return {};
    }
    case Kind::Bool:
        if(value.is_null())return Json(false);
        if(value.is_boolean())return value;
        return {};
    }
    return {};
}

template<class T>
bool WriteScalar(Address address,T value) noexcept {
    __try {
        *reinterpret_cast<volatile T*>(address)=value;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}

bool WriteString(Address image,Address address,const char* data,std::size_t size) noexcept {
    __try {
        SetText(image,*reinterpret_cast<Text*>(address-0x10),data,size);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}

bool Write(Address image,Address config,const Field& field,const Json& value) {
    const auto address=config+field.offset;
    switch(field.kind){
    case Kind::Str:{
        const auto& text=value.get_ref<const std::string&>();
        return WriteString(image,address,text.c_str(),text.size());
    }
    case Kind::Int:return WriteScalar(address,value.get<std::int32_t>());
    case Kind::Fixed:return WriteScalar(address,value.get<std::int64_t>());
    case Kind::Enum:return WriteScalar(address,value.get<std::uint32_t>());
    case Kind::Bool:return WriteScalar(address,std::uint8_t(value.get<bool>()));
    }
    return false;
}

Json ReadPage(Address image) {
    const auto config=Settings(image);
    if(!config)return Error("unavailable_action","galaxy_settings_unavailable");
    Json values=Json::object(), choices=Json::object(), unavailable=Json::array();
    for(const auto& field:Fields){
        const auto raw=ReadRaw(config,field);
        if(raw)values[std::string(field.name)]=Decode(field,*raw);
        else unavailable.push_back(field.name);
        if(field.kind==Kind::Enum){
            auto& entries=choices[std::string(field.name)]=Json::array();
            for(std::size_t i=0;i<field.names.count;++i){
                const auto display=engine::Localize(image,field.names.keys[i]);
                entries.push_back({{"value",Choice(field.names,i)},{"localization_key",field.names.keys[i]},
                                   {"localized_name",display.empty()?Json(nullptr):Json(display)}});
            }
        }
    }
    return {{"status","ok"},{"settings",std::move(values)},{"choices",std::move(choices)},
        {"unreadable_fields",std::move(unavailable)}};
}

Json Apply(Address image,Address front,const Json& requested,const std::atomic_bool* connection) {
    const auto config=Settings(image);
    if(!config)return Error("unavailable_action","galaxy_settings_unavailable");
    struct Change { const Field* field; Json before, after; };
    std::vector<Change> changes;
    Json previous=Json::object();
    for(const auto& [key,value]:requested.items()){
        const auto field=std::ranges::find_if(Fields,[&](const Field& item){return item.name==key;});
        auto invalid=[&](const char* reason){
            auto result=Error("invalid_request",reason);result["field"]=key;return result;
        };
        if(field==std::end(Fields))return invalid("unknown_galaxy_setting");
        const auto after=Encode(*field,value);
        if(!after)return invalid("invalid_galaxy_setting_value");
        const auto before=ReadRaw(config,*field);
        if(!before){
            auto result=Error("unavailable_action","galaxy_setting_prior_value_unreadable");
            result["field"]=key;return result;
        }
        previous[key]=Decode(*field,*before);
        if(*before!=*after)changes.push_back({field,*before,*after});
    }
    auto current=[&] {return MenuReady(image,front)&&FrontEnd(image)==front&&Settings(image)==config;};
    const auto matches=[&](const Change& change,const Json& expected) {
        const auto read=ReadRaw(config,*change.field);
        return read&&*read==expected;
    };
    if(!current()||!Live(connection))return Error("not_bound","host_menu_scope_changed");
    std::size_t written{};
    for(;written<changes.size();++written){
        const auto& change=changes[written];
        if(!current()||!Live(connection)||!matches(change,change.before))break;
        if(Write(image,config,*change.field,change.after)&&matches(change,change.after))continue;
        ++written;
        break;
    }
    const bool complete=written==changes.size()&&current()&&
        std::ranges::all_of(changes,[&](const auto& change){return matches(change,change.after);});
    if(!complete){
        bool restored=current();
        if(restored)while(written){
            const auto& change=changes[--written];
            const auto found=ReadRaw(config,*change.field);
            if(!found||(*found!=change.before&&*found!=change.after)){restored=false;continue;}
            if(*found==change.after&&(!Write(image,config,*change.field,change.before)||!matches(change,change.before)))restored=false;
        }
        auto result=Error(restored?"unavailable_action":"outcome_unknown",
            restored?"galaxy_setting_change_rolled_back":"galaxy_setting_rollback_unconfirmed",restored?Json(false):Json(nullptr));
        result["previous_settings"]=std::move(previous);
        result["rollback_confirmed"]=restored;
        return result;
    }
    Json overview=ReadPage(image);
    overview.erase("choices");
    overview["changed"]=changes.size();
    overview["previous_settings"]=std::move(previous);
    overview["completion_confirmed"]=true;
    overview["submitted"]=!changes.empty();
    return overview;
}
} // namespace galaxy
