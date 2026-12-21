namespace preset_files {
using Id = std::uint32_t;

Json UserNames(Address image) {
    const auto array=image+sdk::glob::UserDesignsFileNames;
    const auto data=Pointer(array+8);
    std::uint32_t count{};
    Json rows=Json::array();
    if(!data||!Read(array+0x14,count)||count>32)return rows;
    for(std::uint32_t i=0;i<count;++i){
        auto name=engine::String(data+i*sizeof(Text)+0x10);
        if(SaveName(name)&&name.ends_with(".txt"))rows.push_back(std::move(name));
    }
    return rows;
}

// The parser (1D7B610) opens its VFS path with mode 0. 1CFE4F0 reads
// the archive-backed handle using the same size and byte-read primitives.
// Never accept a caller's filesystem path or reconstruct precedence from
// dlc_load.json: the loaded design itself owns the selected virtual file.
constexpr Address OpenVfs=0x1CFCF10, CloseVfs=0x1CFE380, SizeVfs=0x1CFE4C0, ReadVfs=0x1D2C260;
struct VfsFile { Address opened{}; Text filename; std::uint32_t mode{}; };
static_assert(offsetof(VfsFile,filename)==8&&offsetof(VfsFile,mode)==0x38);

std::size_t ReadVirtual(Address image,const char* name,char* bytes,std::size_t capacity) noexcept {
    if(Pointer(image+OpenVfs)!=0x74894808245C8948ULL||Pointer(image+CloseVfs)!=0x81485708245C8948ULL||
       Pointer(image+SizeVfs)!=0x48018B4828EC8348ULL||Pointer(image+ReadVfs)!=0xEC83485641565340ULL)return 0;
    VfsFile file;
    std::size_t count{};
    __try {
        file.opened=reinterpret_cast<Address(*)(const char*,unsigned)>(image+OpenVfs)(name,0);
        const auto handle=Pointer(file.opened);
        if(handle){
            const auto size=reinterpret_cast<std::uint64_t(*)(VfsFile*)>(image+SizeVfs)(&file);
            if(size&&size<=capacity&&
               reinterpret_cast<std::int64_t(*)(Address,char*,std::uint64_t)>(image+ReadVfs)(handle,bytes,size)
                   ==static_cast<std::int64_t>(size))count=static_cast<std::size_t>(size);
        }
    } __except(EXCEPTION_EXECUTE_HANDLER){count=0;}
    if(file.opened){
        __try {reinterpret_cast<void(*)(VfsFile*)>(image+CloseVfs)(&file);}
        __except(EXCEPTION_EXECUTE_HANDLER){count=0;}
    }
    return count;
}

bool AllowedPath(Address image,const std::string& path,std::string_view source) {
    if(path.empty()||path.size()>512||path.find_first_of(":*?\"<>|")!=path.npos||
       std::ranges::any_of(path,[](unsigned char c){return c<32;}))return false;
    if(source=="user"){
        const auto known=UserNames(image);
        return std::ranges::any_of(known,[&](const Json& value){return value==path;});
    }
    auto normalized=galaxy::Lower(path);
    std::ranges::replace(normalized,'\\','/');
    if(!normalized.starts_with("prescripted_countries/")||!normalized.ends_with(".txt"))return false;
    for(std::size_t i=0;i<normalized.size();){
        auto pos=normalized.find('/',i);
        if(pos==normalized.npos)pos=normalized.size();
        if(pos==i||normalized[pos-1]=='.'||normalized[pos-1]==' ')return false;
        i=pos+1;
    }
    return true;
}

// Read exactly the named block from a single bounded source. Preserve all
// original spelling, quoted braces, comments and nested MOD fields.
std::optional<std::string_view> SourceBlock(std::string_view file,std::string_view wanted){
    std::optional<std::string_view> found;
    std::size_t pos=file.starts_with("\xef\xbb\xbf")?3:0,begin{};
    bool malformed{};
    auto token=[&]()->std::string_view{
        while(pos<file.size()){
            const char c=file[pos];
            if(c=='#'){while(pos<file.size()&&file[pos]!='\n')++pos;continue;}
            if(c==' '||c=='\n'||c=='\r'||c=='\t'){++pos;continue;}
            break;
        }
        if(pos==file.size())return {};
        begin=pos++;
        if(file[begin]=='"'){
            while(pos<file.size()){
                const char c=file[pos++];
                if(c=='"')return file.substr(begin,pos-begin);
                if(c=='\\'&&pos<file.size())++pos;
            }
            malformed=true;
            return {};
        }
        if(file[begin]!='{'&&file[begin]!='}'&&file[begin]!='='){
            pos=file.find_first_of(" \t\r\n{}=#\"",pos);
            if(pos==file.npos)pos=file.size();
        }
        return file.substr(begin,pos-begin);
    };
    while(pos<file.size()){
        auto key=token();
        if(key.empty())break;
        const auto start=begin;
        if(key.front()=='"'){key.remove_prefix(1);key.remove_suffix(1);}
        if(token()!="=")return {};
        const auto value=token();
        if(value.empty()||value=="}"||value=="=")return {};
        if(value!="{")continue;
        unsigned depth=1;
        while(depth){
            const auto part=token();
            if(part.empty())return {};
            if(part=="{"){if(++depth>128)return {};}
            else if(part=="}")--depth;
        }
        if(key==wanted){
            if(found)return {};
            found=file.substr(start,pos-start);
        }
    }
    if(malformed)return {};
    return found;
}

Json ReadSource(Address image,const Json& params) {
    if(params.size()!=4||params.at("text")!=true||!params.contains("source")||
       !params.at("source").is_string()||!params.contains("key")||!params.at("key").is_string())
        return Error("invalid_request","preset_text_requires_exact_key_and_source");
    const auto source=params.value("source",""),key=params.value("key","");
    if((source!="user"&&source!="prescripted")||key.empty()||key.size()>192||key.find('\0')!=key.npos)
        return Error("invalid_request","invalid_preset_text_selector");
    const auto rows=presets::All(image);
    if(!rows)return Error("unavailable_action","native_preset_roster_unavailable");
    Address design{};
    for(const auto& row:*rows)if(row.key==key&&row.source==source){
        if(design)return Error("invalid_target","ambiguous_preset_identity");
        design=row.object;
    }
    if(!design)return Error("invalid_target","preset_not_found");
    const auto path=engine::String(design+presets::SourcePath);
    if(!AllowedPath(image,path,source))return Error("unavailable_action","native_preset_source_path_unavailable");
    std::string bytes(1024u*1024u,'\0');
    const auto length=ReadVirtual(image,path.c_str(),bytes.data(),bytes.size());
    bytes.resize(length);
    if(!length||bytes.find('\0')!=bytes.npos||!engine::IsUtf8(bytes))
        return Error("unavailable_action","native_preset_source_read_unconfirmed");
    const auto block=SourceBlock(bytes,key);
    if(!block)return Error("unavailable_action","native_preset_block_missing_or_ambiguous");
    if(!presets::DesignObject(image,design)||engine::String(design+presets::design::key)!=key||
       engine::String(design+presets::SourcePath)!=path)
        return Error("unavailable_action","native_preset_identity_changed");
    Json result={{"status","ok"},{"source",source},{"key",key},{"file",path},{"text",std::string(*block)},
        {"source_resolution","native_vfs"},{"formal_source_read_only",true},{"raw_file_bytes",length},
        {"loaded_bytes_identical",nullptr}};
    if(result.dump().size()>2u*1024u*1024u-4096u)return Error("unavailable_action","preset_text_response_limit");
    return result;
}

bool ArtifactName(std::string_view name) {
    if(!name.ends_with(".txt")||(!name.starts_with("stage-")&&!name.starts_with("preset-"))||name.size()>512)return false;
    name.remove_suffix(4);
    return std::ranges::all_of(name,[](unsigned char c){
        return (c>='0'&&c<='9')||(c>='a'&&c<='z')||(c>='A'&&c<='Z')||c=='_'||c=='-';
    });
}

bool Append(Address image,Address database,const char* vfs) noexcept {
    __try {
        reinterpret_cast<void(*)(Address,const char*,Address,bool)>(image+fn::CEmpireDesignDatabase_InitFromFile)(database,vfs,0,true);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}

bool Fix(Address image,Address design) noexcept {
    __try {
        reinterpret_cast<bool(*)(Address)>(image+fn::CEmpireDesign_PostReadInit)(design);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}

bool Delete(Address image,Address object) noexcept {
    if(!presets::DesignObject(image,object))return false;
    __try {
        reinterpret_cast<void(*)(Address,unsigned)>(image+presets::DesignDelete)(object,1);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}

// Native parsing appends temporary rows. The original prefix and original
// objects remain untouched. Reject a changed registry before truncating it.
class Borrowed {
    Address image{};
    Address database{},array{};
    std::vector<Address> before;
    bool changed{};
    FileLease file;
public:
    const char* error="isolated_preset_unavailable";
    presets::Row row{};
    explicit Borrowed(Address image):image(image) {}
    void Open(const std::string& filename,const std::string& key) {
        if(!ArtifactName(filename)||key.empty()||key.size()>192||!engine::IsUtf8(key)||
            key.find('\0')!=std::string::npos){
            error="invalid_isolated_preset_fields";
            return;
        }
        if(Pointer(image+fn::CEmpireDesignDatabase_InitFromFile)!=0x4808588948C48B48ULL||
            Pointer(image+fn::CEmpireDesign_PostReadInit)!=0x6C894818245C8948ULL||
            Pointer(image+Exists)!=0x1879834810C18348ULL){
            error="native_preset_import_profile_unavailable";
            return;
        }
        if(!FileUnderIsolation(Utf8Path(UserRoot()),IsolatedPresets,filename,file))return;
        database=Pointer(image+sdk::glob::CEmpireDesignDatabase_pInstance);
        if(!database){error="native_preset_roster_unavailable";return;}
        array=database+rt::CEmpireDesignDatabase_user;
        auto snapshot=presets::Array(array);
        if(!snapshot){error="native_preset_roster_unavailable";return;}
        before=std::move(*snapshot);
        if(const auto all=presets::All(image);!all||
            std::ranges::any_of(*all,[&](const presets::Row& existing){return existing.key==key;})){
            error="isolated_preset_key_conflicts_with_game_preset";
            return;
        }
        const auto path=std::string(IsolatedPresets)+'/'+filename;
        changed=true;
        const bool returned=Append(image,database,path.c_str());
        const auto with=presets::Array(array);
        if(!returned||!with||with->size()!=before.size()+1||!Prefix(*with)){
            error="native_preset_parser_result_unconfirmed";
            return;
        }
        const auto design=with->back();
        if(!presets::DesignObject(image,design)||engine::String(design+presets::design::key)!=key||!Fix(image,design)){
            error="native_preset_import_identity_unconfirmed";
            return;
        }
        row={design,"isolated",key};
        error=nullptr;
    }
    ~Borrowed(){try { Release(); } catch (...) {}}
    Borrowed(const Borrowed&)=delete;
    Borrowed& operator=(const Borrowed&)=delete;

    bool Prefix(const std::vector<Address>& rows) const {
        return rows.size()>=before.size()&&std::equal(before.begin(),before.end(),rows.begin());
    }

    bool Release() {
        if(!changed)return true;
        if(Pointer(image+sdk::glob::CEmpireDesignDatabase_pInstance)!=database)return false;
        const auto after=presets::Array(array);
        if(!after||!Prefix(*after))return false;
        std::vector<Address> added;
        for(std::size_t i=before.size();i<after->size();++i){
            const auto object=after->at(i);
            if(!presets::DesignObject(image,object)||std::ranges::find(before,object)!=before.end()||
                std::ranges::find(added,object)!=added.end())return false;
            added.push_back(object);
        }
        if(!galaxy::WriteScalar(array+presets::ArrayCount,static_cast<Id>(before.size())))return false;
        changed=false;
        bool deleted=true;
        for(auto object:added)if(!Delete(image,object))deleted=false;
        const auto restored=presets::Array(array);
        return deleted&&restored&&*restored==before;
    }
};

Json Inspect(Address image,const Json& params) {
    if(params.size()!=3||!params.contains("key")||!params.at("key").is_string()||
        !params.at("isolated_file").is_string())return Error("invalid_request","isolated_preset_fields");
    Borrowed borrow(image);
    borrow.Open(params.at("isolated_file").get_ref<const std::string&>(),params.at("key").get_ref<const std::string&>());
    Json result=borrow.error?Error("unavailable_action",borrow.error):
        Json{{"status","ok"},{"submitted",false},{"design",presets::Describe(image,borrow.row,true)}};
    if(!borrow.Release())return Error("outcome_unknown","isolated_preset_cleanup_unconfirmed",nullptr);
    return result;
}
} // namespace preset_files
