// Rift stages share the two-command archive/choice lifecycle with digs,
// but the native target, effects encoding and option display flags differ.
namespace astral {
namespace cmd=sdk::cmd::set_astral_rift_event_effects_command;
namespace obj=sdk::ent::CAstralRift;
namespace entry=sdk::ent::SAstralRiftScopedEvent;
constexpr Ptr Check=0x1EE8F00,Run=0x1EE8CE0,Destroy=0x12835C0;
constexpr Ptr Stride=entry::player_event+sizeof(Id);
static_assert(obj::event==0x1F8&&obj::events==0x3E8&&Stride==0x1E8&&entry::effect==0x190&&
    obj::event+entry::effect==0x388&&sdk::rt::CAstralRift_id==8);
bool Profile(Ptr b){
    const auto table=b+cmd::kVtableRva;
    return b&&Pointer(table)==b+Destroy&&Pointer(table+64)==b+Check&&Pointer(table+72)==b+Run&&
        m56::effects::entry(b,Run,0x74894810245C8948ULL)&&Pointer(b+Check)==0x8B4820EC83485340ULL&&
        Pointer(b+cmd::kFactoryRva)==0x48B928EC8348ULL&&Pointer(b+0x12813DC)==0x8B4C9000A8DCBFE8ULL&&
        Pointer(b+0x1D0F0A0)==0x5C89486474C08545ULL&&Pointer(b+0x1EE8E6A)==0xE8000003788F8D48ULL&&
        Pointer(b+0x1EE8E80)==0x48000001E8C86948ULL&&Pointer(b+0x1EE8EA9)==0x4C000003E88F0348ULL;
}
Ptr Object(Ptr b,Id id){return Resolve(b,sdk::db::CAstralRift,sdk::rt::CAstralRift_id,id);}
bool Member(Ptr at,Id owner){
    const auto refs=Pointer(at+8);
    Id n{},after{};
    if(!refs||!engine::Read(at+20,n)||n>65536)return false;
    for(Id i=0;i<n;++i){
        Id ref{};
        if(!engine::Read(refs+4*i,ref))return false;
        if(ref==owner)return Pointer(at+8)==refs&&engine::Read(at+20,after)&&after==n;
    }
    return false;
}
// Match the visibility and pending-state checks in the game's rift alert.
// The stage window belongs to the explorer, not necessarily the system owner.
bool Pending(Ptr object,Id c){
    Id actor{};std::uint8_t killed{},status{};
    return object&&engine::Read(object+obj::explorer,actor)&&actor==c&&
        engine::Read(object+obj::killed,killed)&&!killed&&engine::Read(object+obj::status,status)&&status==2&&
        Member(object+obj::interactable_by,c)&&Member(object+obj::explorable_by,c);
}
Ptr Last(Ptr object,Id id,Ptr handle){
    // 1EE8E76..1EE8EB3 always writes the very last row. Never submit
    // for a historical event with the same script handle or an empty log.
    const auto current=object+obj::event,history=Pointer(object+obj::events);
    Id n{},again{};
    if(!history||!handle||!engine::Read(object+obj::events+12,n)||!n||n>65536)return 0;
    const auto last=history+Stride*(n-1);
    for(auto at:{current,last}){
        Id instance{};
        if(Pointer(at+entry::event_id)!=handle||!engine::Read(at+entry::player_event,instance)||instance!=id)return 0;
    }
    return Pointer(object+obj::events)==history&&engine::Read(object+obj::events+12,again)&&again==n?last:0;
}
std::optional<std::string> CommandText(Ptr command){
    Id size{},capacity{};
    const auto data=Pointer(command+0x38);
    if(!engine::Read(command+0x40,capacity)||!engine::Read(command+0x44,size)||size>capacity||size>4096)return {};
    std::string text(size,'\0');
    if(size&&(!engine::Copy(text.data(),data,size)||text.find('\0')!=text.npos))return {};
    return text;
}
} // namespace astral
constexpr const char* TargetKey(bool rift){return rift?"astral_rift_id":"site_id";}
using archive_choice::ChoiceCommand;
using archive_choice::SelectionHistory;
using archive_choice::SameScope;
using archive_choice::ReadArchiveText;

ChoiceCommand LogCommand(Ptr image,bool rift){
    if(rift)return ChoiceCommand{image,astral::cmd::kVtableRva,astral::cmd::kFactoryRva,
        astral::Check,astral::Run,astral::Destroy};
    return ChoiceCommand{image,archive::kVtableRva,archive::kFactoryRva,ArchiveCheck,ArchiveRun,ArchiveDestroy};
}
std::optional<std::string> ArchiveText(Ptr image,const ChoiceRow& row,Id index){
    if(row.rift)return event_options::RiftArchiveText(image,row.definition,row.Scope(),index);
    return event_options::SiteArchiveText(image,row.definition,row.Scope(),index);
}
bool Legal(Ptr image,const ChoiceRow& row,Id index){
    if(row.rift)return event_options::RiftLegal(image,row.definition,row.Scope(),index);
    return event_options::SiteLegal(image,row.definition,row.Scope(),index);
}
bool Recorded(const ChoiceRow& row,std::string expected){
    if(!row.rift)return ReadArchiveText(row.row+0x1a0)==expected;
    // 1D0F200 strips carriage returns. The native command updates the
    // current stage and the tail of its log, with no separate expired bit.
    std::erase(expected,'\r');
    return ReadArchiveText(row.row+astral::entry::effect)==expected&&
        ReadArchiveText(row.site+astral::obj::event+astral::entry::effect)==expected;
}
