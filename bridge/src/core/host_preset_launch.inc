// Native Quick Start builds a local CHuman first and calls SetDesign before LaunchGame.
namespace preset_launch {
constexpr Address Clone=0x588E60, Allocate=sdk::kRvaEngineAlloc, Free=0x21ECDDC;
constexpr Address Handoff=0x9D35E4;
using Setter=void(*)(Address,Address);
Setter setDesign{};
std::atomic<Address> installedImage;
std::atomic<const char*> installReason{"not_attempted"};
std::atomic<MH_STATUS> hookStatus{MH_OK};

std::string Diagnostic() {
    const auto reason=installReason.load(std::memory_order_acquire);
    const auto status=hookStatus.load(std::memory_order_relaxed);
    if(status==MH_OK)return reason;
    return std::string(reason)+" "+MH_StatusToString(status);
}

Address Copy(Address image,Address source) noexcept {
    Address object{};
    __try {
        object=reinterpret_cast<Address(*)(std::size_t)>(image+Allocate)(0xCC0);
        if(object&&reinterpret_cast<Address(*)(Address,Address)>(image+Clone)(object,source)==object)return object;
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
    if(object){
        __try {reinterpret_cast<void(*)(Address)>(image+Free)(object);}
        __except(EXCEPTION_EXECUTE_HANDLER) {}
    }
    return 0;
}

void Delete(Address image,Address object) noexcept {
    if(!object)return;
    __try {
        if(presets::DesignObject(image,object))
            reinterpret_cast<void(*)(Address,unsigned)>(image+presets::DesignDelete)(object,1);
    } __except(EXCEPTION_EXECUTE_HANDLER) {}
}

struct Opening {
    Address image{},front{},object{};
    std::string key,source;
    std::atomic_bool observed{};
    ~Opening(){Delete(image,object);}
};
std::atomic<std::shared_ptr<Opening>> pending;

void SetDesign(Address human,Address design) {
    const auto image=installedImage.load(std::memory_order_acquire);
    auto opening=pending.load();
    if(!opening||opening->image!=image||opening->front!=FrontEnd(image)||
        reinterpret_cast<Address>(_ReturnAddress())!=image+Handoff+5){
        setDesign(human,design);
        return;
    }
    setDesign(human,opening->object);
    const auto result=Pointer(human+0x38);
    try {
        if(result!=opening->object&&presets::DesignObject(image,result)&&
           engine::String(result+presets::design::key)==opening->key)opening->observed.store(true,std::memory_order_release);
    } catch (...) {}
}

bool Install(Address image) noexcept {
    const auto fail=[](const char* reason,MH_STATUS status=MH_OK) noexcept {
        hookStatus.store(status,std::memory_order_relaxed);
        installReason.store(reason,std::memory_order_release);
        return false;
    };
    if(Pointer(image+Clone)!=0x6C894810245C8948ULL)return fail("clone_signature_mismatch");
    if(!engine::EngineAllocatorProfile(image))return fail("allocator_signature_mismatch");
    if(Pointer(image+Free)!=0xCCCCCCFFB3FF2FE9ULL)return fail("deallocator_signature_mismatch");
    if(Pointer(image+Handoff)!=0xCF8B48FFC46787E8ULL)return fail("quick_start_call_signature_mismatch");
    if(Pointer(image+fn::CHuman_SetDesign)!=0x83485708245C8948ULL)return fail("set_design_signature_mismatch");
    const auto address=reinterpret_cast<void*>(image+fn::CHuman_SetDesign);
    const auto created=MH_CreateHook(address,reinterpret_cast<void*>(&SetDesign),reinterpret_cast<void**>(&setDesign));
    if(created!=MH_OK)return fail("create_hook_failed",created);
    installedImage.store(image,std::memory_order_release);
    const auto enabled=MH_EnableHook(address);
    if(enabled==MH_OK){
        hookStatus.store(MH_OK,std::memory_order_relaxed);
        installReason.store("ready",std::memory_order_release);
        return true;
    }
    installedImage.store(0);
    MH_RemoveHook(address);
    return fail("enable_hook_failed",enabled);
}

Json Start(Address image,Address front,const Json& params,const std::atomic_bool* connection) {
    if(!params.contains("key")||!params.at("key").is_string()||
        (params.contains("source")&&!params.at("source").is_string())||
        (params.contains("isolated_file")&&!params.at("isolated_file").is_string())||
        params.size()!=2+params.contains("source")+params.contains("isolated_file"))
        return Error("invalid_request","preset_start_fields");
    const auto key=params.at("key").get<std::string>();
    const auto source=params.value("source","");
    if(key.empty()||key.size()>192||(!source.empty()&&source!="user"&&source!="prescripted"&&source!="isolated")||
        ((source=="isolated")!=params.contains("isolated_file")))
        return Error("invalid_request","preset_start_fields");
    if(installedImage.load()!=image){
        auto result=Error("unavailable_action","native_preset_handoff_not_installed");
        result["preset_selection_diagnostic"]=Diagnostic();
        return result;
    }
    if(pending.load())return Error("operation_pending","preset_handoff_pending");
    preset_files::Borrowed borrow(image);
    presets::Row row{};
    if(source=="isolated"){
        borrow.Open(params.at("isolated_file").get_ref<const std::string&>(),key);
        if(borrow.error){
            if(!borrow.Release())return Error("outcome_unknown","isolated_preset_cleanup_unconfirmed",nullptr);
            return Error("unavailable_action",borrow.error);
        }
        row=borrow.row;
    }else{
        auto rows=presets::All(image);
        if(!rows)return Error("unavailable_action","native_preset_roster_unavailable");
        std::erase_if(*rows,[&](const presets::Row& item){
            return item.key!=key||(!source.empty()&&item.source!=source);
        });
        if(rows->size()!=1)return Error("invalid_target",rows->empty()?"preset_not_found":"preset_source_required");
        row=rows->front();
    }
    const auto playable=presets::Playable(image,row.object);
    if(playable<=0)return Error("unavailable_action",playable==0?"native_preset_unplayable":"native_preset_playability_unavailable");
    Text reason;
    const auto valid=presets::Validate(image,row.object,&reason);
    const auto explanation=valid==0?engine::String(reinterpret_cast<Address>(&reason)+0x10):std::string{};
    presets::ClearReason(image,reason);
    if(valid<=0){
        auto result=Error("unavailable_action",valid==0?"native_preset_invalid":"native_preset_validation_unavailable");
        if(!explanation.empty())result["native_explanation"]=explanation;
        return result;
    }
    auto opening=std::make_shared<Opening>();
    opening->image=image;opening->front=front;opening->key=key;opening->source=row.source;
    if(!Live(connection)||!MenuReady(image,front))return Error("not_bound","host_menu_scope_changed");
    opening->object=Copy(image,row.object);
    if(!borrow.Release())return Error("outcome_unknown","isolated_preset_cleanup_unconfirmed",nullptr);
    if(!presets::DesignObject(image,opening->object)||
        engine::String(opening->object+presets::design::key)!=key)
        return Error("unavailable_action","native_preset_clone_unavailable");
    if(!Live(connection)||!MenuReady(image,front))return Error("not_bound","host_menu_scope_changed");
    pending.store(opening);
    const bool queued=StartRandom(image);
    if(!queued)pending.store(nullptr);
    return {{"status",queued?"pending":"outcome_unknown"},{"submitted",queued?Json(true):Json(nullptr)},
        {"completion_confirmed",false},{"key",opening->key},{"source",opening->source},{"expected_screen","in_game"}};
}
} // namespace preset_launch
