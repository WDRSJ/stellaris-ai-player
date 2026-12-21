namespace ai_player::spy_event {
namespace {
using engine::Pointer;
using engine::Read;
using engine::InvalidId;
using diplomatic_terms::Is;
using spy_orders::Field;
using spy_orders::Frame;
using archive_choice::ChoiceCommand;
using archive_choice::SameScope;
using archive_choice::ReadArchiveText;
namespace archive=sdk::cmd::set_operation_event_expired_command;
namespace choose=sdk::cmd::select_event_option;
namespace chapter=sdk::ent::SOperationEventData;
namespace opened=sdk::ent::COpenPlayerEvent;
constexpr Ptr History=sdk::ent::CEspionageOperation::events,Stride=chapter::player_event+sizeof(Id);
constexpr Ptr ArchiveRun=0x1EE55D0,ArchiveCheck=0x1EE5620,ArchiveDestroy=0x79BDD0;
constexpr Ptr SelectRun=0xAAC680,SelectCheck=0xAAD360,SelectDestroy=0xAAC630;
static_assert(History==0x50&&Stride==0x258&&chapter::scope==0x18&&chapter::effect==0x200&&
    archive::event==0x20&&archive::event_effects==0x38&&archive::country==0x58&&archive::espionage_operation==0x5C);
struct Row {
    Ptr world{},networkObject{},operationObject{},eventRow{},open{},handle{},definition{};
    Id country{},network{},operation{},event{},definitionId{},history{};
    bool expired{};
    bool operator==(const Row&)const=default;
    Ptr Scope()const noexcept{return eventRow+chapter::scope;}
    PairedArchive Proof(std::string text)const{
        return {world,networkObject,operationObject,eventRow,open,handle,definition,country,network,operation,
            event,definitionId,std::move(text)};
    }
    bool Matches(const PairedArchive& p,bool immediate)const {
        if(!expired||world!=p.world||networkObject!=p.networkObject||operationObject!=p.operationObject||
           (immediate&&eventRow!=p.eventRow)||open!=p.open||handle!=p.handle||definition!=p.definition||
           country!=p.country||network!=p.network||operation!=p.operation||event!=p.event||definitionId!=p.definitionId)return false;
        const auto text=ReadArchiveText(eventRow+chapter::effect);
        return text&&*text==p.text;
    }
};
int ValidScope(Ptr b,Ptr scope)noexcept{
    if(Pointer(scope)!=b+0x255DDB8||Pointer(b+0x255DDB8+0x38)!=b+0x428F70||
       Pointer(b+0x428F70)!=0x08418B4828EC8348ULL)return -1;
    __try{return reinterpret_cast<bool(*)(Ptr)>(b+0x428F70)(scope)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
bool OpenEvents(Ptr b,Ptr world,Id c,Id wanted,Ptr& selected,std::set<Id>* ids=nullptr) {
    const auto data=Pointer(world+0x180);
    Id n{},capacity{};
    if(!world||!Read(world+0x188,capacity)||!Read(world+0x18c,n)||n>capacity||n>16384||(n&&!data))return false;
    for(Id i=0;i<n;++i) {
        const auto object=Pointer(data+i*sizeof(Ptr));
        Id id{},owner{};std::uint8_t closed{};
        if(!object||Pointer(object)!=b+0x2528DD0||!Read(object+opened::id,id))return false;
        if(!ids&&id!=wanted)continue;
        if(!Read(object+opened::country,owner))return false;
        if(owner!=c)continue;
        if(!Read(object+0x190,closed)||closed>1)return false;
        if(closed)continue;
        if(ids)ids->insert(id);
        if(id==wanted){
            if(selected)return false;
            selected=object;
        }
    }
    return Is(world+0x180,data)&&Is(world+0x18c,n)&&Is(b+sdk::glob::g_CurrentGameState,world);
}
// 89AB76 finds the first unexpired chapter with the requested handle.
// A player-event id or the chapter's ordinal alone cannot select it.
std::optional<Row> Find(Ptr b,Id c,Id network,Id operation,Id event,Ptr requiredHandle=0) {
    Frame frame;
    if((!requiredHandle&&(!event||event>INT32_MAX))||!frame.Open(b,c,network))return {};
    Row r;
    r.world=frame.world;r.country=c;r.network=network;r.networkObject=frame.network;
    r.operation=operation;r.operationObject=frame.Operation(operation);
    if(!r.operationObject)return {};
    const auto data=Pointer(r.operationObject+History);
    Id n{},capacity{};
    if(!data||!Read(r.operationObject+History+8,capacity)||!Read(r.operationObject+History+12,n)||
       n>capacity||!n||n>4096)return {};
    if(!requiredHandle) {
        if(!OpenEvents(b,r.world,c,event,r.open)||!r.open)return {};
        requiredHandle=Pointer(r.open+opened::event);
    }
    if(!requiredHandle)return {};
    r.handle=requiredHandle;
    Ptr first{};
    for(Id i=0;i<n;++i){
        const auto at=data+Stride*i;
        if(Pointer(at+chapter::event_id)!=r.handle)continue;
        std::uint8_t expired{};Id id{},owner{};
        if(!Read(at+chapter::expired,expired)||expired>1||!Read(at+chapter::player_event,id)||
           !Read(at+chapter::owner,owner))return {};
        if(!expired&&!first)first=at;
        if(event?id!=event:expired!=0)continue;
        if(r.eventRow||!id||id>INT32_MAX||(owner!=c&&owner!=InvalidId))return {};
        r.eventRow=at;r.event=id;r.expired=expired!=0;r.history=i;
    }
    if(!r.eventRow||(!r.expired&&first!=r.eventRow)||(!r.open&&!OpenEvents(b,r.world,c,r.event,r.open))||
       !r.open||!Is(r.open+opened::event,r.handle)||!Is(r.open+opened::country,c)||
       !Is(r.open+opened::id,r.event)||!Is(r.open+0x190,std::uint8_t{}))return {};
    r.definition=Pointer(r.handle);
    if(!r.definition||!Read(r.definition+8,r.definitionId)||r.definitionId>INT32_MAX||
       !Is(r.definition+0x6af,std::uint8_t{})||ValidScope(b,r.Scope())!=1||
       !SameScope(b,r.Scope(),r.open+opened::scope)||!Is(r.operationObject+History,data)||
       !Is(r.operationObject+History+12,n)||!Is(r.eventRow+chapter::event_id,r.handle)||
       !Is(r.eventRow+chapter::expired,std::uint8_t(r.expired))||!Is(r.eventRow+chapter::player_event,r.event)||
       frame.Operation(operation)!=r.operationObject||!frame.Stable())return {};
    return r;
}
bool ValidateAnswer(Ptr b,ChoiceCommand& answer,const Row& row,Id option) {
    return answer.Open()&&answer.FillSelection(row,row.event,option,row.Scope())&&
        SameScope(b,answer.value+choose::scope,row.Scope())&&answer.Valid();
}
bool ReadyAnswer(Ptr b,ChoiceCommand& answer,const Row& row,Id option) {
    return event_options::SpyLegal(b,row.definition,row.Scope(),option)&&ValidateAnswer(b,answer,row,option);
}
bool Log(ChoiceCommand& log,const Row& row,const std::string& text) {
    if(row.expired||!log.Open()||!log.FillArchive(row.operation,row.handle,text.data(),text.size(),row.country)||
       !log.Valid())return false;
    const auto native=ReadArchiveText(log.value+archive::event_effects);
    return native&&*native==text;
}
ChoiceCommand Answer(Ptr b)noexcept{
    return {b,choose::kVtableRva,choose::kFactoryRva,SelectCheck,SelectRun,SelectDestroy};
}
ChoiceCommand Archive(Ptr b)noexcept{
    return {b,archive::kVtableRva,archive::kFactoryRva,ArchiveCheck,ArchiveRun,ArchiveDestroy};
}
}
bool PairedChoiceProfile(Ptr b)noexcept {
    return b&&event_execution::Ready()&&event_options::Profile(b)&&
        Pointer(b+archive::kVtableRva)==b+ArchiveDestroy&&Pointer(b+archive::kVtableRva+0x40)==b+ArchiveCheck&&
        Pointer(b+archive::kVtableRva+0x48)==b+ArchiveRun&&Pointer(b+archive::kFactoryRva)==0x000060B928EC8348ULL&&
        Pointer(b+ArchiveCheck)==0x83485708245C8948ULL&&m56::effects::entry(b,ArchiveRun,0x4C01474B39158B48ULL)&&
        Pointer(b+0x1EE5BED)==0x0000000F5040C748ULL&&Pointer(b+0x1EE56B3)==0x137518413958478BULL&&
        Pointer(b+0x1EE5610)==0x28418D4D20518B49ULL&&Pointer(b+0x1EE5618)==0xCCCCCCFE9B5523E9ULL&&
        Pointer(b+0x89AB40)==0x0000B0840FD28548ULL&&Pointer(b+0x89ABB8)==0x8B4801080144C642ULL&&
        Pointer(b+0x89ABC2)==0x0348000001F00548ULL&&Pointer(b+0x89ABEA)==0x5C8B48FF8D9701E8ULL&&
        Pointer(b+0x1453F7B)==0x8900000254868B41ULL&&Pointer(b+0x1455E57)==0x28840FC0843850FFULL&&
        Pointer(b+0x1455EF1)==0x0FC084FF65746AE8ULL&&Pointer(b+0x1456139)==0x4D8D48FF23A5F2E8ULL&&
        Pointer(b+0x1456142)==0xC88B48FF5AB359E8ULL&&Pointer(b+0x145614C)==0x834890FF23A5DFE8ULL&&
        Pointer(b+choose::kVtableRva)==b+SelectDestroy&&Pointer(b+choose::kVtableRva+0x40)==b+SelectCheck&&
        Pointer(b+choose::kVtableRva+0x48)==b+SelectRun&&Pointer(b+choose::kFactoryRva)==0xA0B920EC83485340ULL&&
        Pointer(b+sdk::fn::CEventScope_Copy)==0x6C894810245C8948ULL&&Pointer(b+sdk::fn::CString_Assign)==0x6C894810245C8948ULL;
}
bool Unresolved(Ptr b,Id c,std::set<Id>& ids) {
    const auto world=Pointer(b+sdk::glob::g_CurrentGameState);
    Ptr ignored{};
    return world&&authority::Actor(b,c,diplomacy::relations::Country(b,c))&&
        OpenEvents(b,world,c,InvalidId,ignored,&ids);
}
void Pending(Ptr b,Id c,Id network,Id operation,Id history,Id event,bool archived,J& item) {
    const auto row=Find(b,c,network,operation,event);
    if(!row||row->history!=history||row->expired!=archived)return;
    item.update({{"event_instance_id",event},{"native_archived",archived},{"kind","espionage"},
        {"selection_available",!archived&&PairedChoiceProfile(b)}});
}
J Details(Ptr b,Id c,Id network,Id operation,Id event,Id offset,Id limit) {
    auto reject=[](const char* why){return J{{"available",false},{"readback_complete",false},{"reason",why}};};
    const auto row=Find(b,c,network,operation,event);
    if(!row||!fleet_native::FrameReady(b))return reject("spy_event_not_pending");
    const bool ready=PairedChoiceProfile(b)&&archive_choice::SelectionHistory(row->world,event,0,false);
    auto page=event_options::SpyDetails(b,row->definition,row->Scope(),offset,limit,[&](Id index){
        if(!ready)return true; // Native option visibility stays readable without a write profile.
        auto answer=Answer(b);
        return ValidateAnswer(b,answer,*row,index);
    });
    const auto script=engine::DefinitionKey(row->definition);
    if(!page.is_object()||script.empty())return reject("spy_event_options_unavailable");
    const bool selectable=ready&&page.at("terminal_choice_count")!=0;
    if(Find(b,c,network,operation,event)!=row||!fleet_native::FrameReady(b))return reject("spy_event_changed");
    page.update({{"available",true},{"readback_complete",true},{"options_available",true},{"country_id",c},
        {"network_id",network},{"spy_operation_id",operation},{"event_instance_id",event},{"event_definition",row->definitionId},
        {"history_index",row->history},{"script_key",script},{"kind","espionage"},{"native_archived",row->expired},
        {"selection_available",selectable&&!row->expired},{"choice_profile_ready",ready},{"archive_required",!row->expired}});
    return page;
}
#include "spy_event_paired.inc"
#include "spy_event_single.inc"
} // namespace ai_player::spy_event
