// Included by spy_event.inc. The archive command identifies a chapter by
// handle. The selection carries only its original player event and scope.
// Keep the exact command receipt on each machine to join these two identities.
namespace {
enum class Stage { Single,Archive,Select };
struct ChoiceArgs {
    Id network{},operation{},event{},option{},source{},sequence{};
    bool Parse(const J& args,Stage stage) {
        if(!args.is_object()||!args.contains("commit")||args.at("commit")!=true||
           !Field(args,"network_id",network)||!Field(args,"spy_operation_id",operation)||
           !Field(args,"event_instance_id",event,INT32_MAX)||!event||!Field(args,"option_index",option,63))return false;
        if(stage==Stage::Single)return args.size()==5;
        if(!args.contains("spy_stage"))return false;
        if(stage==Stage::Archive)return args.size()==6&&args.at("spy_stage")=="archive";
        return args.size()==8&&args.at("spy_stage")=="select"&&Field(args,"archive_source",source)&&
            Field(args,"archive_sequence",sequence)&&sequence;
    }
};
struct ProofRecord {
    PairedArchive original;
    Id source{},sequence{};
};
std::mutex proofLock;
std::vector<ProofRecord> proofs;
std::optional<Row> Confirmed(Ptr b,Id c,Id event,Id source,ProofRecord& proof){
    const auto world=Pointer(b+sdk::glob::g_CurrentGameState);
    if(!world||source==InvalidId||!event||event>INT32_MAX)return {};
    {
        std::lock_guard lock(proofLock);
        const auto it=std::find_if(proofs.begin(),proofs.end(),[&](const auto& x){
            return x.original.world==world&&x.original.country==c&&x.original.event==event;
        });
        if(it==proofs.end()||it->source!=source)return {};
        proof=*it;
    }
    auto row=Find(b,c,proof.original.network,proof.original.operation,event);
    if(!row||!row->Matches(proof.original,false))return {};
    return row;
}
}
bool DecodePairedArchive(Ptr b,Id c,Ptr command,J& canonical,PairedArchive* capture){
    if(!PairedChoiceProfile(b)||!command||Pointer(command)!=b+archive::kVtableRva||!Is(command+archive::country,c))return false;
    Id network{},operation{};
    if(!Read(command+archive::espionage_operation,operation)||operation==InvalidId)return false;
    const auto object=engine::Resolve(b,spy_orders::Operations,8,operation);
    const auto handle=Pointer(command+archive::event);
    if(!object||!handle||!Read(object+sdk::ent::CEspionageOperation::spy_network,network))return false;
    const auto row=Find(b,c,network,operation,0,handle);
    if(!row||row->expired||row->operationObject!=object)return false;
    const auto text=ReadArchiveText(command+archive::event_effects);
    if(!text||Find(b,c,network,operation,row->event)!=row)return false;
    canonical={{"network_id",network},{"spy_operation_id",operation},{"event_instance_id",row->event},
        {"spy_stage","archive"},{"commit",true}};
    if(capture)*capture=row->Proof(*text);
    return true;
}

bool PreparePairedArchive(Ptr b,Id c,const J& args,Ptr& command,J& canonical,PairedArchive& capture){
    ChoiceArgs p;
    if(command||!p.Parse(args,Stage::Archive)||!PairedChoiceProfile(b))return false;
    const auto row=Find(b,c,p.network,p.operation,p.event);
    if(!row||row->expired)return false;
    auto answer=Answer(b);
    auto log=Archive(b);
    if(!ReadyAnswer(b,answer,*row,p.option))return false;
    const auto text=event_options::SpyArchiveText(b,row->definition,row->Scope(),p.option);
    if(!text||!Log(log,*row,*text)||!DecodePairedArchive(b,c,log.value,canonical,&capture)||
       capture!=row->Proof(*text))return false;
    command=std::exchange(log.value,Ptr{});
    return true;
}

void ResetPairedArchive() noexcept {
    std::lock_guard lock(proofLock);
    proofs.clear();
}
bool ConfirmPairedArchive(Ptr b,const PairedArchive& state,Id source,Id sequence,J& result){
    if(source==InvalidId||!sequence||sequence==InvalidId)return false;
    const auto row=Find(b,state.country,state.network,state.operation,state.event);
    if(!row||!row->Matches(state,true))return false;
    {
        std::lock_guard lock(proofLock);
        const auto existing=std::find_if(proofs.begin(),proofs.end(),[&](const auto& x){
            return x.original.world==state.world&&x.original.country==state.country&&x.original.event==state.event;
        });
        if(existing!=proofs.end()){
            if(existing->source!=source||existing->sequence!=sequence||existing->original!=state)return false;
        } else {
            if(proofs.size()>=16384)return false;
            proofs.push_back({state,source,sequence});
        }
    }
    result.update({{"network_id",state.network},{"spy_operation_id",state.operation},{"event_instance_id",state.event},
        {"event_definition",state.definitionId},{"spy_archive_confirmed",true},{"completed",true}});
    return true;
}

bool PreparePairedSelection(Ptr b,Id c,const J& args,Ptr& command,J& result){
    ChoiceArgs p;
    if(command||!p.Parse(args,Stage::Select)||!PairedChoiceProfile(b))return false;
    ProofRecord proof,again;
    const auto row=Confirmed(b,c,p.event,p.source,proof);
    if(!row||proof.sequence!=p.sequence||row->network!=p.network||row->operation!=p.operation)return false;
    auto answer=Answer(b);
    if(!ReadyAnswer(b,answer,*row,p.option)||Confirmed(b,c,p.event,p.source,again)!=row||
       again.sequence!=proof.sequence||again.original!=proof.original)return false;
    result={{"network_id",p.network},{"spy_operation_id",p.operation},{"event_instance_id",p.event},
        {"event_definition",row->definitionId},{"option_index",p.option},{"selection_kind","resolve"}};
    command=std::exchange(answer.value,Ptr{});
    return true;
}

bool PairedSelectionPayload(Ptr b,Id c,Ptr command,Id event,Id definition,Id option,Id source,
    Id& network,Id& operation,Id& archiveSequence) noexcept{
    try {
        if(!command||option>=64||!PairedChoiceProfile(b)||Pointer(command)!=b+choose::kVtableRva||
           !Is(command+choose::event,definition)||!Is(command+choose::option,option)||
           !Is(command+choose::id,event)||!Is(command+choose::human,InvalidId))return false;
        ProofRecord proof;
        const auto row=Confirmed(b,c,event,source,proof);
        if(!row||row->definitionId!=definition||!SameScope(b,command+choose::scope,row->Scope()))return false;
        network=row->network;operation=row->operation;archiveSequence=proof.sequence;
        return true;
    }catch(...){return false;}
}

Ptr PairedSelectionEvent(Ptr b,Id c,Id event,Id definition,Id option,Id network,Id operation,
    Id source,Id archiveSequence) noexcept{
    try {
        if(option>=64||!PairedChoiceProfile(b))return 0;
        ProofRecord proof;
        const auto row=Confirmed(b,c,event,source,proof);
        return row&&row->network==network&&row->operation==operation&&proof.sequence==archiveSequence&&
            row->definitionId==definition&&event_options::SpyLegal(b,row->definition,row->Scope(),option)?row->definition:0;
    }catch(...){return 0;}
}
