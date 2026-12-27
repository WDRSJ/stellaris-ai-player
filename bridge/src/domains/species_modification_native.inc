// Included by economy_research.cpp after species_modification_read.inc.
// The 4.6.2 template editor assigns into a live, default-constructed private
// CSpecies (166D7BA). Never destroy that value to make a bytewise copy.
namespace modification {
namespace reforms=empire_reforms;
namespace create=sdk::cmd::create_species_mod_template_command;
namespace update=sdk::cmd::update_species_mod_template_command;
namespace apply=sdk::cmd::create_species_mod_special_project;
namespace persistent=sdk::ent::CPersistentName;
namespace pairFields=sdk::ent::NSpeciesModification_SSpeciesColonyPair;
constexpr Ptr SpeciesAssign=0x4FE2D0,NameEqual=0x3E92A0,SpeciesRoot=0x5040F0;
constexpr Ptr EditorVisible=0xA05050,EditorToggle=0xA05190,EditorDraft=0xA03A70;
constexpr Ptr SpeciesProjectCost=0xA05C00;
constexpr std::size_t MaxTraits=128,MaxTargets=256,MaxTraitBytes=256,MaxNameBytes=256;
static_assert(sdk::kExeTimestamp==0x6B12A621&&create::country==0x20&&create::species==0x24&&
    create::template_==0x28&&update::template_==create::template_&&apply::species==0x28&&
    update::country==create::country&&update::species==create::species&&apply::country==create::country&&
    apply::template_==create::species&&pairFields::species==8&&pairFields::planet==12&&
    rt::CTraitSet_traits_data==0x10&&rt::CTraitSet_traits_count==0x1C&&species::traits==0x1B0);

struct Profile {
    Ptr table,factory,destroy,check,execute;
    Ptr factoryBytes,destroyBytes,checkBytes,executeBytes;
    bool ready(Ptr image)const noexcept {
        return image&&engine::Pointer(image+table)==image+destroy&&
            engine::Pointer(image+table+0x40)==image+check&&engine::Pointer(image+table+0x48)==image+execute&&
            engine::Pointer(image+factory)==factoryBytes&&engine::Pointer(image+destroy)==destroyBytes&&
            engine::Pointer(image+check)==checkBytes&&m56::effects::entry(image,execute,executeBytes);
    }
};
constexpr std::array Profiles{
    Profile{create::kVtableRva,create::kFactoryRva,0xCC8FC0,0x1EDB4F0,0x1EDB5A0,
        0x70B920EC83485340ULL,0x83485708245C8948ULL,0x8B4820EC83485340ULL,0x6C894808245C8948ULL},
    Profile{update::kVtableRva,update::kFactoryRva,0xCC9040,0x1EDB720,0x1EDB960,
        0x68B920EC83485340ULL,0x83485708245C8948ULL,0x4C0147EAB9158B48ULL,0x74894810245C8948ULL},
    Profile{deletion::kVtableRva,deletion::kFactoryRva,DeleteDestroy,DeleteCheck,DeleteRun,
        0x0028B928EC8348ULL,0x8D4820EC83485340ULL,0x4C0147EAB9158B48ULL,0x8B4820EC83485340ULL},
    Profile{apply::kVtableRva,apply::kFactoryRva,0x1EDBAD0,0x1EDBD90,0x1EDBB40,
        0x0040B928EC8348ULL,0x74894808245C8948ULL,0x74894810246C8948ULL,0x74894808245C8948ULL}};
static_assert(Profiles.size()==reforms::Government);

bool EditorProfile(Ptr base)noexcept{
    return base&&engine::Pointer(base+SpeciesAssign)==0x6C894808245C8948ULL&&
        engine::Pointer(base+SpeciesAssign+8)==0x5718247489481024ULL&&
        engine::Pointer(base+sdk::fn::CTraitSet_SetTraits)==0x41C720EC83485340ULL&&
        engine::Pointer(base+NameEqual)==0x74894808245C8948ULL&&
        engine::Pointer(base+0x166F0DB)==0xC08548FEE95010E8ULL&&
        engine::Pointer(base+0x166E52D)==0x0FC084FF396B1EE8ULL&&
        engine::Pointer(base+0x166D6A8)==0x75C084FF397AE3E8ULL&&
        engine::Pointer(base+0x166EA07)==0x75C084FF395064E8ULL&&
        engine::Pointer(base+EditorVisible)==0x6C894808245C8948ULL&&
        engine::Pointer(base+EditorToggle)==0x44894C10245C8948ULL&&
        engine::Pointer(base+EditorDraft)==0x44894C20244C894CULL&&
        engine::Pointer(base+sdk::fn::CString_Free)==0x834820EC83485340ULL&&
        engine::Pointer(base+sdk::fn::NSpeciesModification_HasFreeSpeciesTraitPoints)==0x83485708245C8948ULL;
}

struct Message {
    Ptr base;
    engine::detail::CString data{};
    explicit Message(Ptr image):base(image){data.text.capacity=15;}
    ~Message(){
        if(data.text.capacity>=16&&data.text.heap_text>0x10000)
            engine::detail::FreeName(base+sdk::fn::CString_Free,&data);
    }
    Json text()const{return Text(engine::String(reinterpret_cast<Ptr>(&data.text)));}
};

bool Ref(const Json& value){
    return value.is_number_integer()&&value>=0&&value<engine::InvalidId;
}
bool Identifier(const std::string& text,std::size_t maximum){
    return !text.empty()&&text.size()<=maximum&&engine::IsUtf8(text)&&
        std::none_of(text.begin(),text.end(),[](unsigned char ch){return ch<32||ch==127;});
}
Ptr ResolveSpecies(Ptr image,Id id){
    return id!=engine::InvalidId?engine::Resolve(image,sdk::db::CSpecies,rt::CSpecies_id,id):0;
}
Id Root(Ptr image,Ptr object)noexcept{
    if(!object||engine::Pointer(image+SpeciesRoot)!=0x8B4820EC83485340ULL)return engine::InvalidId;
    __try {
        const auto root=reinterpret_cast<Ptr(*)(Ptr)>(image+SpeciesRoot)(object);
        Id id{};
        if(root&&engine::Read(root+rt::CSpecies_id,id)&&ResolveSpecies(image,id)==root)return id;
    } __except(EXCEPTION_EXECUTE_HANDLER){}
    return engine::InvalidId;
}

struct NativePair {Ptr table;Id speciesId,colony;};
struct TraitArray {Ptr table;const Ptr* data;Id capacity,size;};
static_assert(sizeof(NativePair)==0x10&&sizeof(TraitArray)==0x18);

// The species editor serializes three CPersistentNames. The historical
// single-name request still supplies all forms unless explicitly overridden.
using NameForms=std::array<std::string,3>;
constexpr std::array FormKeys{"name","plural","adjective"};
constexpr std::array FormOffsets{species::name,species::plural,species::adjective};
NameForms Forms(const Json& args){
    const auto name=args.value("name","");
    return {name,args.value("plural",name),args.value("adjective",name)};
}
void DescribeForms(const NameForms& names,Json& out){
    out["name"]=names[0];
    for(std::size_t i=1;i<names.size();++i)if(names[i]!=names[0])out[FormKeys[i]]=names[i];
}

struct Command {
    Ptr image{},object{};
    unsigned kind{};
    explicit Command(Ptr base,unsigned index):image(base),kind(index){}
    Command(const Command&)=delete;
    Command& operator=(const Command&)=delete;
    ~Command()noexcept{
        if(!object||kind>=Profiles.size()||engine::Pointer(object)!=image+Profiles[kind].table)return;
        __try {reinterpret_cast<Ptr(*)(Ptr,unsigned)>(image+Profiles[kind].destroy)(object,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool make(Id owner,Id target)noexcept{
        if(object||kind>=Profiles.size()||!Profiles[kind].ready(image))return false;
        __try {
            object=reinterpret_cast<Ptr(*)()>(image+Profiles[kind].factory)();
            if(!object||engine::Pointer(object)!=image+Profiles[kind].table||
               *reinterpret_cast<Id*>(object+create::country)!=engine::InvalidId||
               *reinterpret_cast<Id*>(object+create::species)!=engine::InvalidId)return false;
            *reinterpret_cast<Id*>(object+create::country)=owner;
            *reinterpret_cast<Id*>(object+create::species)=target;
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    Ptr draft()const noexcept{return object+create::template_;}
    bool assign(Ptr original,Id root)noexcept{
        if(!original||kind>reforms::Update||!EditorProfile(image))return false;
        __try {
            const auto value=draft();
            if(*reinterpret_cast<Id*>(value+rt::CSpecies_id)!=engine::InvalidId)return false;
            reinterpret_cast<void(*)(Ptr,Ptr)>(image+SpeciesAssign)(value,original);
            if(kind==reforms::Create){
                *reinterpret_cast<Id*>(value+species::base_ref)=root;
                *reinterpret_cast<std::uint8_t*>(object+create::apply_template)=0;
            }
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){
            // A partially assigned native value may no longer be destructible.
            object=0;return false;
        }
    }
    bool rename(const NameForms& names)noexcept{
        if(engine::Pointer(image+sdk::fn::CString_Assign)!=0x6C894810245C8948ULL)return false;
        __try {
            for(std::size_t i=0;i<names.size();++i){
                const auto to=draft()+FormOffsets[i];
                reinterpret_cast<void(*)(Ptr,const char*,std::size_t)>(image+sdk::fn::CString_Assign)(
                    to+persistent::key-0x10,names[i].data(),names[i].size());
                *reinterpret_cast<std::uint8_t*>(to+persistent::literal)=1;
            }
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){object=0;return false;}
    }
    bool traits(const Ptr* values,Id count)noexcept{
        TraitArray array{0,values,count,count};
        __try {
            reinterpret_cast<void(*)(Ptr,const TraitArray*)>(image+sdk::fn::CTraitSet_SetTraits)(draft()+species::traits,&array);
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){object=0;return false;}
    }
    bool pairs(Id source,const reforms::Target* targets,Id n)noexcept{
        if(kind!=reforms::Apply||!n||n>MaxTargets)return false;
        __try {
            const auto array=object+apply::species;
            if(engine::Pointer(array+0x08)||engine::Pointer(array+0x10))return false;
            auto rows=reinterpret_cast<NativePair*(*)(std::size_t)>(image+sdk::kRvaEngineAlloc)(n*sizeof(NativePair));
            if(!rows)return false;
            *reinterpret_cast<NativePair**>(array+0x08)=rows;
            *reinterpret_cast<Id*>(array+0x10)=n;
            for(Id i=0;i<n;++i){
                rows[i]={image+sdk::vt::NSpeciesModification_SSpeciesColonyPair,source,targets[i].colony};
                *reinterpret_cast<Id*>(array+0x14)=i+1;
            }
            return true;
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    int check(void* reason=nullptr)const noexcept{
        __try {return reinterpret_cast<bool(*)(Ptr,void*)>(image+Profiles[kind].check)(object,reason)?1:0;}
        __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool execute()const noexcept{
        __try {reinterpret_cast<void(*)(Ptr)>(image+Profiles[kind].execute)(object);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};

// The template command's IsValid only resolves references on create and
// reuses the delete predicate on update. Also use the editor's own catalog,
// per-toggle and final-combination gates (166E52D, 166D6A8, 166EA07).
int Visible(Ptr image,Ptr country,Ptr source,Ptr draft,Ptr trait)noexcept{
    std::uint8_t disabled{};Id flags{},type{};
    if(!engine::Read(trait+0x71,disabled)||!engine::Read(trait+0x218,flags)||
       !engine::Read(trait+0x24B8,type))return -1;
    if(disabled||(type==1&&(flags&(1u<<17))))return 0;
    __try {return reinterpret_cast<bool(*)(Ptr,Ptr,Ptr,Ptr)>(image+EditorVisible)(trait,country,source,draft)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
int Toggle(Ptr image,Ptr country,Ptr source,Ptr draft,Ptr trait,void* reason=nullptr)noexcept{
    __try {
        // The sixth argument holds the optional CString. Slot five is unused
        // by this PE, matching the native editor and AI callers.
        return reinterpret_cast<bool(*)(Ptr,Ptr,Ptr,Ptr,Ptr,void*)>(image+EditorToggle)(
            country,source,draft,trait,0,reason)?1:0;
    } __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
int Combined(Ptr image,Ptr country,Ptr source,Ptr draft,bool namesUnchanged,void* reason=nullptr)noexcept{
    __try {
        return reinterpret_cast<bool(*)(Ptr,Ptr,Ptr,Ptr,bool,void*)>(image+EditorDraft)(
            country,source,draft,draft+species::traits+8,namesUnchanged,reason)?1:0;
    } __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
int SameNames(Ptr image,Ptr original,Ptr other)noexcept{
    __try {
        for(const auto field:FormOffsets)
            if(!reinterpret_cast<bool(*)(Ptr,Ptr)>(image+NameEqual)(original+field,other+field))return 0;
        return 1;
    } __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
std::optional<NameForms> Literal(Ptr object){
    NameForms names;
    for(std::size_t i=0;i<names.size();++i){
        const auto field=FormOffsets[i];
        std::uint8_t literal{};
        if(!engine::Read(object+field+persistent::literal,literal)||literal!=1)return {};
        names[i]=engine::String(object+field+persistent::key);
        if(!Identifier(names[i],MaxNameBytes))return {};
    }
    return names;
}

struct Traits {
    std::vector<Ptr> defs;
    std::vector<std::string> keys;
    Ptr preference{};
    bool add(Ptr trait){
        Id type{};
        if(!trait||!engine::Read(trait+0x24B8,type)||defs.size()>=MaxTraits)return false;
        auto key=engine::String(trait+rt::CTrait_key);
        if(!Identifier(key,MaxTraitBytes)||std::find(keys.begin(),keys.end(),key)!=keys.end())return false;
        if(type==1){
            if(preference)return false;
            preference=trait;
        }
        defs.push_back(trait);keys.push_back(std::move(key));return true;
    }
    bool has(Ptr trait)const{return std::find(defs.begin(),defs.end(),trait)!=defs.end();}
    bool read(Ptr speciesObject){
        const auto array=speciesObject+species::traits+8;
        const auto rows=ReadArray(array,MaxTraits);
        if(!rows)return false;
        for(Id i=0;i<rows->size;++i){
            Ptr definition{};
            if(!rows->Read(i,definition)||!add(definition))return false;
        }
        const auto after=ReadArray(array,MaxTraits);
        return after&&after->data==rows->data&&after->size==rows->size;
    }
    bool write(Command& cmd)const{
        if(!cmd.traits(defs.data(),static_cast<Id>(defs.size())))return false;
        Traits check;
        return check.read(cmd.draft())&&check.defs==defs;
    }
};

const char* ResolveTraits(Ptr image,const Json& args,const Traits& current,Traits& desired){
    if(!args.contains("trait_keys")||args.at("trait_keys").empty()){
        desired=current;return nullptr;
    }
    const auto& keys=args.at("trait_keys");
    std::map<std::string,Ptr> lookup;
    for(const auto& key:keys){
        if(!key.is_string()||!Identifier(key.get_ref<const std::string&>(),MaxTraitBytes))return "invalid_trait_key";
        if(!lookup.emplace(key.get<std::string>(),Ptr{}).second)return "duplicate_trait_key";
    }
    const auto db=engine::Pointer(image+sdk::glob::TGameDatabase_CTraitDatabase_pInstance);
    const auto data=db?engine::Pointer(db+rt::CTraitDatabase_traits):0;
    Id count{},after{};
    if(!db||!data||!engine::Read(db+rt::CTraitDatabase_traits+12,count)||count>65536)return "trait_catalog_unavailable";
    for(Id i=0;i<count;++i){
        const auto trait=engine::Pointer(data+i*sizeof(Ptr));
        if(!trait)continue;
        auto it=lookup.find(engine::String(trait+rt::CTrait_key));
        if(it==lookup.end())continue;
        if(it->second)return "trait_key_ambiguous";
        it->second=trait;
    }
    if(engine::Pointer(image+sdk::glob::TGameDatabase_CTraitDatabase_pInstance)!=db||
       engine::Pointer(db+rt::CTraitDatabase_traits)!=data||
       !engine::Read(db+rt::CTraitDatabase_traits+12,after)||after!=count)return "trait_catalog_changed";
    for(const auto& key:keys){
        const auto trait=lookup.at(key.get_ref<const std::string&>());
        if(!trait)return "trait_key_not_found";
        if(!desired.add(trait))return "trait_set_invalid_or_multiple_preferences";
    }
    if(!desired.preference&&current.preference){
        if(desired.defs.size()>=MaxTraits)return "trait_set_too_large_with_preference";
        desired.preference=current.preference;
        desired.defs.insert(desired.defs.begin(),current.preference);
        desired.keys.insert(desired.keys.begin(),engine::String(current.preference+rt::CTrait_key));
    }
    return nullptr;
}

void DescribeTrait(Ptr base,Ptr country,Ptr source,Ptr trait,Json& row,bool explain){
    row.update({{"visible_in_editor",nullptr},{"native_toggle_valid",nullptr}});
    Traits current;
    if(!EditorProfile(base)||!current.read(source))return;
    Id type{};
    if(!engine::Read(trait+0x24B8,type))return;
    row["planet_preference"]=type==1;
    row["selected"]=current.has(trait);
    const auto visible=Visible(base,country,source,source,trait);
    if(visible<0)return;
    row["visible_in_editor"]=visible==1;
    if(!visible){row["reason"]="not_shown_in_species_editor";return;}
    if(type==1&&current.preference==trait){
        row.update({{"editor_action","selected_preference"},{"native_toggle_valid",false},
            {"reason","choose_a_replacement_preference"}});
        return;
    }
    row["editor_action"]=current.has(trait)?"remove":type==1&&current.preference?"replace_preference":"add";
    auto valid=Toggle(base,country,source,source,trait);
    Ptr blocked=trait;
    if(valid==1&&type==1&&current.preference){
        blocked=current.preference;
        valid=Toggle(base,country,source,source,current.preference);
    }
    if(valid>=0)row["native_toggle_valid"]=valid==1;
    if(valid==1)return;
    row["reason"]=valid<0?"species_editor_toggle_unavailable":
        blocked!=trait?"current_preference_removal_rejected":"species_editor_toggle_rejected";
    if(!valid&&explain){
        Message message(base);
        if(Toggle(base,country,source,source,blocked,&message.data)==0)row["native_explanation"]=message.text();
        row["blocked_trait_key"]=Text(engine::String(blocked+rt::CTrait_key));
    }
}

// Check each actual change against the intermediate private species. This
// lets a legal removal free points for an addition, while respecting scripted
// restrictions, prerequisites, mutually exclusive traits and preference swaps.
const char* Edit(Ptr image,Ptr actor,Ptr source,const Traits& current,const Traits& desired,
                 Command& command,Json& report){
    std::vector<Ptr> changes;
    for(auto def:current.defs)if(def!=current.preference&&!desired.has(def))changes.push_back(def);
    for(auto def:desired.defs)if(!current.has(def))changes.push_back(def);
    Traits working=current;
    unsigned probes=0;
    while(!changes.empty()){
        bool advanced=false;
        for(auto it=changes.begin();it!=changes.end();){
            const auto def=*it;
            if(++probes>2048)return "species_trait_transition_budget_exceeded";
            const bool removing=working.has(def);
            const bool replacing=def==desired.preference&&working.preference&&working.preference!=def;
            const auto visible=Visible(image,actor,source,command.draft(),def);
            if(visible<0)return "species_editor_visibility_unavailable";
            auto valid=visible?Toggle(image,actor,source,command.draft(),def):0;
            if(valid==1&&replacing)valid=Toggle(image,actor,source,command.draft(),working.preference);
            if(valid<0)return "species_editor_toggle_unavailable";
            if(!valid){++it;continue;}
            Traits next;
            for(const auto previous:working.defs){
                if((removing&&def==previous)||(replacing&&previous==working.preference))continue;
                if(!next.add(previous))return "species_intermediate_trait_set_unavailable";
            }
            if(!removing&&!next.add(def))return "species_intermediate_trait_set_unavailable";
            if(!next.write(command))return "species_draft_trait_assignment_unconfirmed";
            working=std::move(next);
            it=changes.erase(it);advanced=true;
        }
        if(advanced)continue;
        const auto def=changes.front();
        const auto visible=Visible(image,actor,source,command.draft(),def);
        report.update({{"trait_transition_confirmed",false},{"unresolved_trait_changes",changes.size()},
            {"blocked_trait_key",Text(engine::String(def+rt::CTrait_key))},
            {"blocked_change",working.has(def)?"remove":def==desired.preference?"replace_preference":"add"}});
        if(visible<0)return "species_editor_visibility_unavailable";
        if(!visible)return "trait_not_visible_in_intermediate_draft";
        Message reason(image);
        if(Toggle(image,actor,source,command.draft(),def,&reason.data)==1&&
           def==desired.preference&&working.preference)
            Toggle(image,actor,source,command.draft(),working.preference,&reason.data);
        report["native_explanation"]=reason.text();
        return "native_trait_transition_unconfirmed";
    }
    // Preserve the requested order exactly, including inherited preference.
    if(working.defs!=desired.defs&&!desired.write(command))return "species_final_trait_order_unconfirmed";
    report["trait_transition_confirmed"]=true;
    return nullptr;
}
} // namespace modification
