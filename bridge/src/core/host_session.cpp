#include "core/host_session.hpp"
#include "sdk/access.hpp"
#include "sdk/semantics.hpp"
#include <ShlObj.h>
#include <algorithm>
#include <cstddef>
#include <cstdio>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <intrin.h>
#include <memory>
#include <MinHook.h>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// The menu and clock profiles are adapted from Yidhar/stellaris-mcp (MIT).
namespace ai_player::host_session {
namespace {
using engine::Pointer;
using engine::Read;
namespace rt = sdk::rt;
namespace fn = sdk::fn;
constexpr char IsolatedCampaign[]="stellaris-ai-player-isolated";
constexpr char IsolatedPresets[]="stellaris-ai-player-presets";
constexpr Address LaunchSave=0x9D5490, LoadDataCreate=0x9D0C60, LoadDataFree=0x1C9150;
constexpr Address SaveInfoCreate=0x9D36E0, SaveInfoFree=0x9D3880, SaveInfoLoad=0xA84700;
constexpr Address NewGameUpdate=0x9D2460, Exists=0x1CFDC20;

struct Text {
    std::uint64_t header[2]{};
    char bytes[16]{};
    std::uint64_t length{};
    std::uint64_t capacity{15};
};
struct Pause {
    Text issuer;
    std::uint8_t paused{};
    std::uint8_t mode{2};  // normal unlocked clock change, preserving the native lock
    std::uint8_t reserved[14]{};
};
static_assert(sizeof(Text)==0x30 && offsetof(Pause,paused)==0x30);

struct TextView { const char* data; std::uint32_t length; std::uint32_t reserved{}; };
struct SaveReference { Text file; Address cloud{}; Text folder; };
struct SaveData { Text path, content; std::uint64_t cloud{}; };
static_assert(offsetof(SaveReference,folder)==0x38&&sizeof(SaveReference)==0x68&&offsetof(SaveData,cloud)==0x60);

bool Loading(Address image) {
    Address progress{};
    return !Read(image+sdk::glob::s_pLoadGameProgress,progress)||progress;
}
Address ActiveIdler(Address image) {
    return Pointer(image+sdk::glob::g_CurrentInGameIdler);
}
Address FrontEnd(Address image) {
    return Pointer(image+sdk::glob::g_CurrentFrontEndIdler);
}
bool MenuReady(Address image,Address front) {
    std::uint16_t launch{};
    std::uint8_t quick{},popup{};
    return front&&!ActiveIdler(image)&&!Loading(image)&&Pointer(image+sdk::glob::g_CurrentGameState)&&
        Read(front+rt::CFrontEndIdler_launch,launch)&&!launch&&Read(front+0x21B,popup)&&!popup&&
        Read(image+sdk::glob::g_bQuickStart,quick)&&!quick;
}
bool Live(const std::atomic_bool* connection) {
    return connection&&connection->load(std::memory_order_acquire);
}
bool LocalFrame(Address image, Address idler) {
    std::uint8_t multiplayer{},busy{},resigning{},resigned{};
    return idler&&!Loading(image)&&
        Read(idler+rt::CGameIdler_is_multiplayer,multiplayer)&&!multiplayer&&
        Read(idler+rt::CInGameIdler_busy,busy)&&!busy&&
        Read(idler+rt::CInGameIdler_resign_pending,resigning)&&!resigning&&
        Read(idler+rt::CInGameIdler_resigned,resigned)&&!resigned;
}
Json Error(const char* status, const char* reason, Json submitted = false) {
    return {{"status",status},{"reason",reason},{"submitted",std::move(submitted)}};
}
bool WritePause(Address image,Address idler,bool paused) noexcept {
    Pause settings;
    settings.paused=paused;
    __try {
        reinterpret_cast<void(*)(Address,const Pause*)>(image+fn::CInGameIdler_SetPaused)(idler,&settings);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
bool WriteSpeed(Address image,Address idler,int index) noexcept {
    __try {
        reinterpret_cast<void(*)(Address,int)>(image+fn::CInGameIdler_SetGameSpeed)(idler,index);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
}
int Save(Address image,Address idler,const char* name,std::size_t length) noexcept {
    Text text;
    int status=-1;
    __try {
        reinterpret_cast<void(*)(Text*,const char*,std::size_t)>(image+fn::CString_Assign)(&text,name,length);
        status=reinterpret_cast<int(*)(Address,const Text*,bool,bool)>(image+fn::CInGameIdler_SaveGame)(idler,&text,false,false);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    __try {
        reinterpret_cast<void(*)(Text*)>(image+fn::CString_Free)(&text);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return status;
}
void SetText(Address image,Text& text,const char* value,std::size_t length) {
    reinterpret_cast<void(*)(Text*,const char*,std::size_t)>(image+fn::CString_Assign)(&text,value,length);
}
void FreeText(Address image,Text& text) {
    reinterpret_cast<void(*)(Text*)>(image+fn::CString_Free)(&text);
}

enum class LoadResult { missing, incompatible, disconnected, unconfirmed, rejected, accepted };
LoadResult Load(Address image,Address front,const char* folder,std::size_t folderLength,
                const char* name,std::size_t nameLength,const char* exact,std::size_t exactLength,
                const std::atomic_bool* connection) noexcept {
    alignas(16) std::byte metadata[0x400]{};
    SaveReference reference;
    SaveData data;
    Text path;
    bool metaCreated{},dataCreated{};
    auto result=LoadResult::unconfirmed;
    __try {
        SetText(image,path,exact,exactLength);
        if(!reinterpret_cast<bool(*)(const Text*)>(image+Exists)(&path))result=LoadResult::missing;
        else {
            SetText(image,reference.file,name,nameLength);
            SetText(image,reference.folder,folder,folderLength);
            reinterpret_cast<void*(*)(void*)>(image+SaveInfoCreate)(metadata);
            metaCreated=true;
            const bool compatible=reinterpret_cast<bool(*)(void*,const SaveReference*)>(image+SaveInfoLoad)(metadata,&reference)&&
                !reinterpret_cast<bool(*)(void*)>(image+0xA839F0)(metadata)&&
                !reinterpret_cast<bool(*)(void*,void*)>(image+0xA83620)(metadata,nullptr)&&
                !reinterpret_cast<bool(*)(void*,void*)>(image+0xA835D0)(metadata,nullptr);
            if(!compatible)result=LoadResult::incompatible;
            else if(!Live(connection)||!MenuReady(image,front)||FrontEnd(image)!=front)result=LoadResult::disconnected;
            else {
                const TextView file{exact,static_cast<std::uint32_t>(exactLength)}, content{"",0};
                reinterpret_cast<SaveData*(*)(SaveData*,const TextView*,const TextView*,bool)>(image+LoadDataCreate)(&data,&file,&content,false);
                dataCreated=true;
                result=reinterpret_cast<bool(*)(Address,const SaveData*,Address)>(image+LaunchSave)(front,&data,front+0x250)?
                    LoadResult::accepted:LoadResult::rejected;
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    __try {
        if(dataCreated)reinterpret_cast<void(*)(SaveData*)>(image+LoadDataFree)(&data);
        if(metaCreated)reinterpret_cast<void(*)(void*)>(image+SaveInfoFree)(metadata);
        FreeText(image,path);
        FreeText(image,reference.file);
        FreeText(image,reference.folder);
    } __except (EXCEPTION_EXECUTE_HANDLER) {}
    return result;
}
bool LoadProfile(Address image) {
    return Pointer(image+LaunchSave)==0x4808588948C48B48ULL&&Pointer(image+LoadDataCreate)==0x6C894810245C8948ULL&&
        Pointer(image+LoadDataFree)==0x834820EC83485340ULL&&Pointer(image+SaveInfoCreate)==0x4C894810245C8948ULL&&
        Pointer(image+SaveInfoLoad)==0x74894808245C8948ULL&&Pointer(image+SaveInfoFree)==0x74894808245C8948ULL&&
        Pointer(image+Exists)==0x1879834810C18348ULL&&
        Pointer(image+0x301E60)==0x74894808245C8948ULL;
}
bool StartRandom(Address image) noexcept {
    // 9D3075 skips the save selection entirely for an empty quick-start name.
    __try {
        auto* name=reinterpret_cast<Text*>(image+sdk::glob::g_QuickStartSave);
        SetText(image,*name,"",0);
        if(name->length)return false;
        *reinterpret_cast<volatile std::uint8_t*>(image+sdk::glob::g_bQuickStart)=1;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
std::optional<bool> HasLaunchPresetOverride(Address image) noexcept {
    constexpr Address parameterRoot=0x339B3F8, readParameter=0x1CEEC80;
    const auto settings=Pointer(image+parameterRoot);
    if(!settings||Pointer(image+readParameter)!=0x74894808245C8948ULL)return {};
    Text value;
    bool found{};
    __try {
        found=reinterpret_cast<bool(*)(Address,const char*,Text*)>(image+readParameter)(settings,"empire",&value);
        FreeText(image,value);
    } __except(EXCEPTION_EXECUTE_HANDLER) {return {};}
    return found;
}
bool QueueMenu(Address idler) noexcept {
    __try {
        *reinterpret_cast<volatile std::uint8_t*>(idler+rt::CInGameIdler_resign_pending)=1;
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
std::optional<Address> StartScreen(Address image,Address idler) {
    Address view{},window{};
    if(!Read(idler+rt::CInGameIdler_CStartScreenWindow,view))return {};
    if(!view)return Address{};
    if(Pointer(view)!=image+sdk::vt::CStartScreenWindow||!Read(view+0x78,window))return {};
    if(!window)return Address{};
    std::uint8_t shown{};
    if(!Read(window+0x41,shown)||shown>1)return {};
    return shown?view:Address{};
}
bool CloseStartScreen(Address image,Address view) noexcept {
    __try {
        reinterpret_cast<void(*)(Address)>(image+fn::CStartScreenWindow_Close)(view);
        return true;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
std::optional<bool> ExitWritesSave(Address image) {
    if(Pointer(image+0xA44330)!=0x81485708245C8948ULL)return {};
    const auto state=Pointer(image+sdk::glob::g_CurrentGameState);
    const auto settings=Pointer(state+0x7D0);
    std::uint8_t autoSave{};
    if(!settings||!Read(settings+0x110,autoSave)||autoSave>1)return {};
    return autoSave!=0;
}
bool SaveName(const std::string& name) {
    if(name.empty()||name.size()>120||name.back()=='.'||name.back()==' ')return false;
    auto stem=name.substr(0,name.find('.'));
    while(!stem.empty()&&stem.back()==' ')stem.pop_back();
    for(auto& c:stem)if(c>='a'&&c<='z')c=static_cast<char>(c-'a'+'A');
    return !stem.empty()&&stem!="CON"&&stem!="AUX"&&stem!="PRN"&&stem!="NUL"&&stem!="CONIN$"&&stem!="CONOUT$"&&
        !((stem.starts_with("COM")||stem.starts_with("LPT"))&&((stem.size()==4&&stem[3]>='0'&&stem[3]<='9')||
          stem.substr(3)=="\xC2\xB9"||stem.substr(3)=="\xC2\xB2"||stem.substr(3)=="\xC2\xB3"))&&
        name.find_first_of("/\\:*?\"<>|")==std::string::npos&&
        std::ranges::none_of(name,[](unsigned char c){return c<32;});
}
// B84A17 chooses the persisted campaign directory only if both bits are set.
// Before the first save, ask the same native formatter for its output without
// changing either the save manager or the campaign's persistent directory.
bool GeneratedCampaign(Address image,Address manager,Address game,Text* out) noexcept {
    if(!manager||Pointer(image+0x310AB0)!=0x44894C20245C8948ULL)return false;
    __try {
        return reinterpret_cast<Text*(*)(Address,Text*,Address)>(image+0x310AB0)(manager,out,game+0x238)==out;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}
void ClearCampaign(Address image,Text& value) noexcept {
    __try {FreeText(image,value);}
    __except(EXCEPTION_EXECUTE_HANDLER) {}
}
std::string SaveCampaign(Address image,Address idler,bool& persisted) {
    const auto game=Pointer(image+sdk::glob::g_CurrentGameState);
    std::uint8_t loaded{},directorySet{};
    persisted=false;
    if(!game||!Read(game+0xA1,loaded)||loaded>1||!Read(game+0x948,directorySet)||directorySet>1)return {};
    if(loaded&&directorySet){
        persisted=true;
        return engine::String(game+0x928);
    }
    Text name;
    if(!GeneratedCampaign(image,Pointer(idler+0x1080),game,&name))return {};
    auto output=engine::String(reinterpret_cast<Address>(&name)+0x10);
    ClearCampaign(image,name);
    return output;
}
// Match content-files.ts and the engine's userdir.txt convention. Resolve
// once per process. An unreadable override must not send an isolated save
// request into the default Documents profile.
std::filesystem::path LocateUserRoot() {
    namespace fs=std::filesystem;
    wchar_t exe[32768]{};
    const auto length=GetModuleFileNameW(nullptr,exe,static_cast<DWORD>(std::size(exe)));
    if(!length||length>=std::size(exe))return {};
    const auto game=fs::path(exe).parent_path();
    const auto redirect=game/L"userdir.txt";
    std::error_code ec;
    if(fs::exists(redirect,ec)){
        const auto bytes=fs::file_size(redirect,ec);
        if(ec||bytes>65536)return {};
        std::ifstream input(redirect,std::ios::binary);
        std::string target(static_cast<std::size_t>(bytes),'\0');
        if(!input.read(target.data(),static_cast<std::streamsize>(bytes)))return {};
        if(target.starts_with("\xEF\xBB\xBF"))target.erase(0,3);
        if(const auto first=target.find_first_not_of(" \t\r\n");first!=std::string::npos){
            target=target.substr(first,target.find_last_not_of(" \t\r\n")-first+1);
            if(target.find_first_of("\r\n\0",0,3)!=std::string::npos)return {};
            try{return (game/fs::u8path(target)).lexically_normal();}
            catch(const std::exception&){return {};}
        }
    }else if(ec)return {};
    PWSTR raw{};
    if(FAILED(SHGetKnownFolderPath(FOLDERID_Documents,0,nullptr,&raw))||!raw)return {};
    std::filesystem::path root(raw);
    CoTaskMemFree(raw);
    return root/L"Paradox Interactive"/L"Stellaris";
}
const std::filesystem::path& UserRoot() {
    static const auto root=LocateUserRoot();
    return root;
}
std::string Utf8Path(const std::filesystem::path& path) {
    const auto bytes=path.u8string();
    return {bytes.begin(),bytes.end()};
}
std::string SaveRoot() {
    const auto root=UserRoot();
    return root.empty()?std::string{}:Utf8Path(root/L"save games");
}
bool StagedName(const std::string& name) {
    constexpr std::string_view prefix="sap-isolated-";
    std::string_view text=name;
    if(!text.starts_with(prefix)||!text.ends_with(".sav")||text.size()!=prefix.size()+36+4)return false;
    text.remove_prefix(prefix.size());
    text.remove_suffix(4);
    for(std::size_t i=0;i<text.size();++i){
        if(i==8||i==13||i==18||i==23){if(text[i]!='-')return false;}
        else if(std::string_view("0123456789abcdef").find(text[i])==std::string_view::npos)return false;
    }
    return true;
}
struct FileLease {
    HANDLE handle=INVALID_HANDLE_VALUE;
    ~FileLease() { if(handle!=INVALID_HANDLE_VALUE)CloseHandle(handle); }
};
bool FileUnderIsolation(const std::string& rootText,const char* directory,const std::string& name,FileLease& lease) {
    if(rootText.empty())return false;
    const auto root=std::filesystem::u8path(rootText);
    const auto folder=root/directory;
    for(const auto& dir:{root,folder}){
        const auto attributes=GetFileAttributesW(dir.c_str());
        if(attributes==INVALID_FILE_ATTRIBUTES||!(attributes&FILE_ATTRIBUTE_DIRECTORY)||
            (attributes&FILE_ATTRIBUTE_REPARSE_POINT))return false;
    }
    const auto file=folder/std::filesystem::u8path(name);
    lease.handle=CreateFileW(file.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_FLAG_OPEN_REPARSE_POINT,nullptr);
    FILE_ATTRIBUTE_TAG_INFO attributes{};
    return lease.handle!=INVALID_HANDLE_VALUE&&GetFileInformationByHandleEx(lease.handle,FileAttributeTagInfo,
        &attributes,sizeof(attributes))&&!(attributes.FileAttributes&(FILE_ATTRIBUTE_REPARSE_POINT|FILE_ATTRIBUTE_DIRECTORY));
}

#include "host_galaxy.inc"
#include "host_presets.inc"
#include "host_preset_files.inc"
#include "host_preset_launch.inc"
}

bool PublishRole(const std::filesystem::path& plugin,std::string_view role,
                 std::uint64_t generation,std::string_view build) noexcept {
    // A helper may outlive the lobby that launched it. Publish only role
    // transitions, keyed by game process, never a save name or player ID.
    try {
        if(role!="sp"&&role!="host"&&role!="peer"&&role!="menu"&&role!="unknown")return false;
        const auto logs=plugin/L"logs";
        std::error_code ec;
        std::filesystem::create_directory(logs,ec);
        const auto attrs=GetFileAttributesW(logs.c_str());
        if(ec||attrs==INVALID_FILE_ATTRIBUTES||!(attrs&FILE_ATTRIBUTE_DIRECTORY)||
            (attrs&FILE_ATTRIBUTE_REPARSE_POINT))return false;
        const auto pid=GetCurrentProcessId();
        const auto path=logs/(L"DSH-role-"+std::to_wstring(pid)+L".json");
        const auto temp=logs/(path.filename().wstring()+L"."+std::to_wstring(GetTickCount64())+L".new");
        const auto data=Json{{"role",std::string(role)},{"pid",pid},{"generation",std::to_string(generation)},
                             {"build",std::string(build)}}.dump();
        if(data.size()>1024)return false;
        const auto file=CreateFileW(temp.c_str(),GENERIC_WRITE,0,nullptr,CREATE_NEW,FILE_ATTRIBUTE_NORMAL,nullptr);
        if(file==INVALID_HANDLE_VALUE)return false;
        DWORD count{};
        const bool written=WriteFile(file,data.data(),static_cast<DWORD>(data.size()),&count,nullptr)&&
            count==data.size();
        const auto closed=CloseHandle(file);
        if(written&&closed&&MoveFileExW(temp.c_str(),path.c_str(),MOVEFILE_REPLACE_EXISTING))return true;
        DeleteFileW(temp.c_str());
        return false;
    } catch (...) {return false;}
}

Json State(Address image) {
    const auto idler=ActiveIdler(image);
    const auto loading=Loading(image);
    const bool active=!loading&&idler!=0;
    const char* screen=loading?"loading":active?"in_game":
        Pointer(image+sdk::glob::g_CurrentFrontEndIdler)?"main_menu":"unknown";
    Json state={{"screen",screen},{"save_root",SaveRoot()},{"local_session_controls",active&&LocalFrame(image,idler)},
        {"local_menu_controls",MenuReady(image,FrontEnd(image))},{"isolated_campaign",IsolatedCampaign},
        {"isolated_presets",IsolatedPresets},{"host_process",nullptr}};
    FILETIME created{},exited{},kernel{},user{};
    if(GetProcessTimes(GetCurrentProcess(),&created,&exited,&kernel,&user)){
        const auto birth=(std::uint64_t(created.dwHighDateTime)<<32)|created.dwLowDateTime;
        state["host_process"]=std::to_string(GetCurrentProcessId())+"."+std::to_string(birth);
    }
    if(screen==std::string_view("main_menu")){
        state["preset_selection_hook_ready"]=preset_launch::installedImage.load()==image;
        state["preset_selection_diagnostic"]=preset_launch::Diagnostic();
        state["user_root"]=Utf8Path(UserRoot());
        wchar_t executable[32768]{};
        const auto count=GetModuleFileNameW(nullptr,executable,std::size(executable));
        if(count&&count<std::size(executable))
            state["game_root"]=Utf8Path(std::filesystem::path(executable).parent_path());
        state["user_preset_files"]=preset_files::UserNames(image);
    }
    if(active&&LocalFrame(image,idler)){
        bool persisted{};
        const auto directory=SaveCampaign(image,idler,persisted);
        if(!directory.empty()){
            state["save_campaign"]=directory;
            state["save_campaign_source"]=persisted?"native_existing_directory":"native_generated_directory";
            state["isolated_save_destination"]=persisted&&directory==IsolatedCampaign;
        }
    }
    int speed{};
    if(active&&Read(idler+rt::CInGameIdler_speed,speed)&&speed>=0&&speed<=4)state["game_speed"]=speed+1;
    std::uint8_t paused{},popup{};
    if(active&&Read(idler+rt::CInGameIdler_paused,paused)&&paused<=1)state["is_paused"]=paused!=0;
    if(active&&Read(idler+rt::CInGameIdler_auto_paused_by_popup,popup)&&popup<=1)state["paused_by_popup"]=popup!=0;
    if(active)if(const auto intro=StartScreen(image,idler))state["start_screen_shown"]=*intro!=0;
    return state;
}

Json GalaxyState(Address image) {
    if(!FrontEnd(image)||ActiveIdler(image)||Loading(image))return Error("unavailable_action","local_main_menu_required");
    return galaxy::ReadPage(image);
}

Json PresetState(Address image,const Json& params) {
    const auto front=FrontEnd(image);
    if(!MenuReady(image,front))return Error("unavailable_action","local_main_menu_required");
    if(params.contains("text"))return preset_files::ReadSource(image,params);
    if(params.contains("isolated_file"))return preset_files::Inspect(image,params);
    return presets::ReadPage(image,params);
}

bool InstallPresetHandoff(Address image) noexcept {return preset_launch::Install(image);}
std::string PresetHandoffDiagnostic() {return preset_launch::Diagnostic();}

bool FinishPresetHandoff(std::string_view key,std::string_view source) noexcept {
    const auto opening=preset_launch::pending.exchange(nullptr);
    return opening&&opening->key==key&&opening->source==source&&opening->observed.load(std::memory_order_acquire);
}

void CancelPresetHandoff() noexcept {preset_launch::pending.store(nullptr);}

bool FinishRandomStart(Address image) noexcept {
    const auto idler=ActiveIdler(image);
    if(!LocalFrame(image,idler))return false;
    __try {
        const auto* name=reinterpret_cast<const Text*>(image+sdk::glob::g_QuickStartSave);
        if(name->length)return false;
        auto* pending=reinterpret_cast<volatile std::uint8_t*>(image+sdk::glob::g_bQuickStart);
        *pending=0;
        return *pending==0;
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
}

Json Execute(Address image,const Json& params,const std::atomic_bool* connection) {
    const auto action=params.value("action","");
    const auto idler=ActiveIdler(image);
    if(!Live(connection))return Error("not_bound","host_connection_closed");
    if(action=="validate_preset_file"){
        if(!MenuReady(image,FrontEnd(image)))return Error("unavailable_action","local_main_menu_required");
        return preset_files::Inspect(image,params);
    }
    if(action=="set_galaxy"){
        const auto front=FrontEnd(image);
        if(!MenuReady(image,front))return Error("unavailable_action","local_main_menu_required");
        if(params.size()!=2||!params.contains("settings")||!params.at("settings").is_object()||params.at("settings").empty())
            return Error("invalid_request","galaxy_settings_object_required");
        return galaxy::Apply(image,front,params.at("settings"),connection);
    }
    if(action=="load"||action=="start_random"||action=="start_preset"){
        const auto front=FrontEnd(image);
        if(!MenuReady(image,front))return Error("unavailable_action","local_main_menu_required");
        if(action=="start_random"||action=="start_preset"){
            if(Pointer(image+NewGameUpdate)!=0x57565510245C8948ULL)
                return Error("unavailable_action","random_start_profile_unavailable");
            const auto override=HasLaunchPresetOverride(image);
            if(!override||*override)return Error("unavailable_action",override?"native_launch_preset_argument_present":"launch_argument_state_unavailable");
            if(action=="start_preset")return preset_launch::Start(image,front,params,connection);
            if(params.size()!=1)return Error("invalid_request","random_start_fields");
            if(!Live(connection))return Error("not_bound","host_connection_closed");
            if(!StartRandom(image)){
                auto reply=Error("outcome_unknown","random_start_submission_unconfirmed",nullptr);
                reply["expected_screen"]="in_game";
                return reply;
            }
            return {{"status","pending"},{"submitted",true},{"completion_confirmed",false},{"expected_screen","in_game"}};
        }
        if(params.size()!=2||!params.contains("file")||!params.at("file").is_string()||
            !StagedName(params.at("file").get_ref<const std::string&>()))return Error("invalid_request","staged_save_filename_required");
        if(!LoadProfile(image))return Error("unavailable_action","exact_save_load_profile_unavailable");
        const auto name=params.at("file").get<std::string>();
        FileLease file;
        if(!FileUnderIsolation(SaveRoot(),IsolatedCampaign,name,file))return Error("invalid_target","isolated_save_unavailable");
        const std::string folder="save games/"+std::string(IsolatedCampaign);
        const auto path=folder+'/'+name;
        switch(Load(image,front,folder.c_str(),folder.size(),name.c_str(),name.size(),path.c_str(),path.size(),connection)){
        case LoadResult::missing:return Error("invalid_target","exact_save_not_resolvable");
        case LoadResult::incompatible:return Error("unavailable_action","native_save_version_dlc_or_metadata_rejected");
        case LoadResult::disconnected:return Error("not_bound","host_menu_scope_changed");
        case LoadResult::unconfirmed:{
            auto reply=Error("outcome_unknown","native_exact_load_result_unconfirmed",nullptr);
            reply.update({{"expected_screen","in_game"},{"file",name},{"campaign",IsolatedCampaign}});
            return reply;
        }
        case LoadResult::rejected:return Error("unavailable_action","native_exact_load_rejected");
        case LoadResult::accepted:return {{"status","pending"},{"file",name},{"campaign",IsolatedCampaign},
            {"submitted",true},{"completion_confirmed",false},{"expected_screen","in_game"}};
        }
    }
    if(!LocalFrame(image,idler))return Error("unavailable_action","host_local_session_required");
    if(action=="close_start_screen"){
        if(params.size()!=1)return Error("invalid_request","close_start_screen_fields");
        const auto intro=StartScreen(image,idler);
        if(!intro)return Error("unavailable_action","start_screen_state_unreadable");
        if(!*intro)return {{"status","ok"},{"start_screen_shown",false},{"submitted",false},{"completion_confirmed",true}};
        if(Pointer(image+fn::CStartScreenWindow_Close)!=0x74894818245C8948ULL)
            return Error("unavailable_action","start_screen_profile_unavailable");
        if(!Live(connection)||ActiveIdler(image)!=idler)return Error("not_bound","host_scope_changed");
        if(!CloseStartScreen(image,*intro))return Error("outcome_unknown","native_intro_close_unconfirmed",nullptr);
        const bool closed=StartScreen(image,idler)==Address{};
        return {{"status",closed?"ok":"outcome_unknown"},{"start_screen_shown",closed?Json(false):Json(nullptr)},
            {"submitted",true},{"completion_confirmed",closed}};
    }
    if(action=="return_to_menu"){
        if(params.size()!=1)return Error("invalid_request","return_to_menu_fields");
        if(ExitWritesSave(image)!=false)return Error("unavailable_action","resign_autosave_not_ruled_out");
        if(!Live(connection))return Error("not_bound","host_connection_closed");
        if(!QueueMenu(idler)){
            auto reply=Error("outcome_unknown","native_resign_result_unconfirmed",nullptr);
            reply["expected_screen"]="main_menu";
            return reply;
        }
        return {{"status","pending"},{"submitted",true},{"completion_confirmed",false},{"expected_screen","main_menu"}};
    }
    if((action=="pause"||action=="speed")&&!Pointer(idler+0xf08))
        return Error("unavailable_action","clock_context_unavailable");
    if(action=="pause"){
        if(params.size()!=2||!params.contains("paused")||!params.at("paused").is_boolean())
            return Error("invalid_request","paused_boolean_required");
        const auto desired=params.at("paused").get<bool>();
        std::uint8_t before{},lock{},popup{};
        if(!Read(idler+rt::CInGameIdler_paused,before)||before>1||!Read(idler+0x595,lock)||
           !Read(idler+rt::CInGameIdler_auto_paused_by_popup,popup))
            return Error("unavailable_action","pause_state_unavailable");
        if((before!=0)==desired)return {{"status","ok"},{"submitted",false},{"is_paused",desired},{"completion_confirmed",true}};
        if(lock||(!desired&&popup))return Error("unavailable_action",popup?"pause_owned_by_event":"native_pause_lock");
        if(Pointer(image+fn::CInGameIdler_SetPaused)!=0x83485710245C8948ULL)
            return Error("unavailable_action","pause_profile_unavailable");
        if(!Live(connection)||ActiveIdler(image)!=idler||!LocalFrame(image,idler))return Error("not_bound","host_scope_changed");
        if(!WritePause(image,idler,desired))return Error("outcome_unknown","native_pause_call_incomplete",nullptr);
        auto after=State(image);
        after["previous_paused"]=before!=0;
        after["completion_confirmed"]=ActiveIdler(image)==idler&&after.contains("is_paused")&&after.at("is_paused")==desired;
        after["status"]=after.at("completion_confirmed")==true?"ok":"outcome_unknown";
        after["submitted"]=true;
        return after;
    }
    if(action=="speed"){
        if(params.size()!=2||!params.contains("game_speed")||!params.at("game_speed").is_number_integer()||
            params.at("game_speed")<1||params.at("game_speed")>5)return Error("invalid_request","game_speed_1_to_5_required");
        const int desired=params.at("game_speed").get<int>();
        int speed{};
        if(!Read(idler+rt::CInGameIdler_speed,speed)||speed<0||speed>4)
            return Error("unavailable_action","speed_state_unavailable");
        if(speed+1==desired)return {{"status","ok"},{"submitted",false},{"game_speed",desired},{"completion_confirmed",true}};
        if(Pointer(image+fn::CInGameIdler_SetGameSpeed)!=0x83485708245C8948ULL)
            return Error("unavailable_action","speed_profile_unavailable");
        if(!Live(connection)||ActiveIdler(image)!=idler||!LocalFrame(image,idler))return Error("not_bound","host_scope_changed");
        if(!WriteSpeed(image,idler,desired-1))return Error("outcome_unknown","native_speed_call_incomplete",nullptr);
        auto after=State(image);
        after["previous_speed"]=speed+1;
        after["completion_confirmed"]=ActiveIdler(image)==idler&&after.contains("game_speed")&&after.at("game_speed")==desired;
        after["status"]=after.at("completion_confirmed")==true?"ok":"outcome_unknown";
        after["submitted"]=true;
        return after;
    }
    if(action=="save"){
        if(params.size()!=(params.contains("campaign")?3u:2u)||!params.contains("name")||!params.at("name").is_string()||
            !SaveName(params.at("name").get_ref<const std::string&>()))
            return Error("invalid_request","save_stem_required");
        auto name=params.at("name").get<std::string>();
        if(name.size()>=4&&_stricmp(name.c_str()+name.size()-4,".sav")==0)name.resize(name.size()-4);
        if(!SaveName(name)||SaveRoot().empty())return Error("invalid_request","save_name_or_root_unavailable");
        if(Pointer(image+fn::CInGameIdler_SaveGame)!=0xE900001080898B48ULL||!Pointer(idler+0x1080))
            return Error("unavailable_action","save_profile_unavailable");
        bool persisted{};
        const auto campaign=SaveCampaign(image,idler,persisted);
        if(!SaveName(campaign))return Error("unavailable_action","native_campaign_destination_unavailable");
        if(params.contains("campaign")&&params.at("campaign")!=campaign)
            return Error("not_bound","native_campaign_destination_changed");
        const auto folder=std::filesystem::u8path(SaveRoot())/std::filesystem::u8path(campaign);
        for(const auto& dir:{folder.parent_path(),folder}){
            const auto attrs=GetFileAttributesW(dir.c_str());
            if(attrs==INVALID_FILE_ATTRIBUTES){
                const auto code=GetLastError();
                if(code==ERROR_FILE_NOT_FOUND||code==ERROR_PATH_NOT_FOUND)continue;
                return Error("unavailable_action","save_destination_unreadable");
            }
            if((attrs&FILE_ATTRIBUTE_REPARSE_POINT)||!(attrs&FILE_ATTRIBUTE_DIRECTORY))
                return Error("unavailable_action","save_destination_not_regular_directory");
        }
        const auto target=folder/std::filesystem::u8path(name+".sav");
        if(GetFileAttributesW(target.c_str())!=INVALID_FILE_ATTRIBUTES)
            return Error("invalid_target","save_exists");
        const auto error=GetLastError();
        if(error!=ERROR_FILE_NOT_FOUND&&error!=ERROR_PATH_NOT_FOUND)
            return Error("unavailable_action","save_destination_unreadable");
        if(!Live(connection)||ActiveIdler(image)!=idler||!LocalFrame(image,idler))return Error("not_bound","host_scope_changed");
        switch(Save(image,idler,name.data(),name.size())){
        case 0:return {{"status","pending"},{"file",name+".sav"},{"campaign",campaign},
            {"submitted",true},{"completion_confirmed",false}};
        case 1:return Error("invalid_target","save_exists");
        case 2:return Error("unavailable_action","campaign_save_limit");
        default:{
            auto result=Error("outcome_unknown","native_save_result_unknown",nullptr);
            result.update({{"file",name+".sav"},{"campaign",campaign}});
            return result;
        }
        }
    }
    return Error("invalid_request","unknown_host_action");
}

#include "host_advance.inc"
}
