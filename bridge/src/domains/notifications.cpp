#include "domains/notifications.hpp"
#include "core/authority.hpp"
#include "domains/archaeology.hpp"
#include "domains/armies.hpp"
#include "domains/colony_resolver.hpp"
#include "domains/country_flag.hpp"
#include "domains/diplomatic_inbox.hpp"
#include "domains/diplomatic_action.hpp"
#include "domains/discoveries.hpp"
#include "domains/economy_research.hpp"
#include "domains/empire_choices.hpp"
#include "domains/event_options.hpp"
#include "domains/event_source.hpp"
#include "domains/military.hpp"
#include "domains/species_scope.hpp"
#include "domains/tradition_quote.hpp"
#include "domains/event_chains.hpp"
#include "domains/upstream_read.hpp"
#include "domains/wars.hpp"
#include "domains/world.hpp"
#include "sdk/semantics.hpp"
#include <algorithm>
#include <array>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <optional>
#include <set>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

namespace ai_player::notifications {
namespace {
using engine::Pointer;
using engine::InvalidId;
namespace rt=sdk::rt;
namespace ent=sdk::ent;
namespace msg=sdk::ent::CMessage;
constexpr Id Invalid=InvalidId;
constexpr std::size_t MaxItems=8192;

struct Frame {
    Address image{},game{},idler{},actor{};
    Id country{},hours{};
    bool multiplayer{};
    bool operator==(const Frame&) const = default;
};
std::optional<Frame> Capture(Address image,Id country,bool multiplayer) {
    Frame f{image,Pointer(image+sdk::glob::g_CurrentGameState),
        Pointer(image+sdk::glob::g_CurrentInGameIdler),
        engine::Resolve(image,sdk::db::CCountry,rt::CCountry_id,country),country,0,multiplayer};
    Address loading{};
    std::uint8_t paired{},busy{};
    if(!image||!f.game||!f.idler||!authority::Actor(image,country,f.actor)||
       !engine::Read(image+sdk::glob::s_pLoadGameProgress,loading)||loading||
       !engine::Read(f.idler+rt::CInGameIdler_busy,busy)||busy||
       !engine::Read(f.idler+rt::CGameIdler_is_multiplayer,paired)||paired!=static_cast<unsigned>(multiplayer)||
       !engine::Read(f.game+rt::CGameState_date_hours,f.hours)||f.hours==Invalid)return {};
    return f;
}
bool Current(const Frame& f){
    return Capture(f.image,f.country,f.multiplayer)==f;
}
struct Item {
    std::string id;
    Json row;
    Address native{}; // never serialized or retained by Tracker
};
struct Source {
    std::string name,kind;
    bool available{true},complete{true};
    std::string reason;
    std::vector<Item> rows;
    std::set<std::string> ids;
    explicit Source(const char* key,const char* type="alert"):name(key),kind(type){}
    void unavailable(std::string issue){
        rows.clear();ids.clear();available=complete=false;reason=std::move(issue);
    }
    void partial(const char* issue){
        complete=false;
        if(reason.empty())reason=issue;
    }
    Json report() const{
        Json out={{"source",name},{"kind",kind},{"available",available},{"complete",complete},
                  {"observed",available?Json(rows.size()):Json(nullptr)}};
        if(!reason.empty())out["reason"]=reason;
        return out;
    }
    void add(const Frame& f,const std::string& type,const std::string& key,Json row,Address native=0){
        if(!available)return;
        const auto id=(kind=="notification"?"n-":"a-")+std::to_string(f.country)+"-"+type+"-"+key;
        if(id.size()>96||id.find_first_not_of("ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789_-")!=std::string::npos){
            partial("attention_identity_invalid");return;
        }
        if(rows.size()>=MaxItems){partial("attention_source_limit");return;}
        if(!ids.insert(id).second){unavailable("ambiguous_attention_identity");return;}
        row.update({{"attention_id",id},{"kind",kind},{"source",name},{"country_id",f.country},{"type",type}});
        rows.push_back({id,std::move(row),native});
    }
};
std::string Date(Id hours){
    constexpr Id start=0x029C55C0;
    if(hours<start||hours==Invalid)return {};
    const auto day=(hours-start)/24u;
    char text[32]{};
    std::snprintf(text,sizeof text,"%04u.%02u.%02u",day/360u,day%360u/30u+1u,day%30u+1u);
    return text;
}
struct List {
    Address data{};
    Id count{},capacity{};
    bool operator==(const List&) const = default;
};
std::optional<List> Array(Address address,bool compact=false,Id maximum=65536u){
    List out;
    const auto data=address+(compact?0:rt::CPdxArray_data);
    if(!engine::Read(data,out.data)||!engine::Read(data+8,out.capacity)||!engine::Read(data+12,out.count)||
       out.count>out.capacity||out.count>maximum||(out.count&&!out.data))return {};
    return out;
}
template<class T>
bool At(Address address,T expected){
    T value{};
    return engine::Read(address,value)&&value==expected;
}

// Only fixed, reviewed, read-only predicates with pointer arguments. Keep
// SEH outside all functions owning C++ objects. An unreadable ABI is not a
// negative verdict.
template<Address RVA,Address Signature,class... Args>
int Predicate(Address image,Args... objects) noexcept{
    static_assert((std::is_same_v<Args,Address>&&...));
    if(Pointer(image+RVA)!=Signature)return -1;
    __try{return reinterpret_cast<bool(*)(Args...)>(image+RVA)(objects...)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}

// 4.6.2 6B12A621. CGameState loads token DD at 2E4DBC into a CMessage,
// appends at 2E4E33, and serializes the same list at 2E3CFC. 3C3F2F
// assigns the new message id and 3C3F79 inserts.  AB44B8..AB44EA verifies
// the complete receiver id, including its generation. The older upstream
// +498 array, +18 type key and virtual "can click" query are not this ABI.
constexpr Address MessageTable=0x2539F58,Messages=0x280;
bool MessageProfile(Address image){
    return Pointer(image+0x3C3EC7)==0x4800000288988B48ULL&&
        Pointer(image+0x3C3ECE)==0x4800000294806348ULL&&
        Pointer(image+0x3C3F2F)==0x808B0000016C80FFULL&&
        Pointer(image+0x3C3F3B)==0x3D80000000B08789ULL&&
        Pointer(image+0xAB44B8)==0x25C18B41104E8B44ULL&&
        Pointer(image+MessageTable+16)==image+0x3BC5D0&&
        Pointer(image+0x3BC5D0)==0x6C894808245C8948ULL;
}
bool SameMessage(const Frame& f,Address object,Id number,Id date,Address type){
    return object&&Pointer(object)==f.image+MessageTable&&At(object+msg::receiver,f.country)&&
        At(object+msg::notification,number)&&At(object+msg::date,date)&&At(object+msg::type,type);
}
std::optional<bool> Member(Address roster,Id id);
void MessageTechnology(const Frame& f,Address object,Json& row){
    // 3BB3D0 sets the CTechnology* at +358 to the sentinel. +360 is its
    // serializer, not the technology. 3C1D06 (this=message+8) uses +350 for
    // TECHNOLOGY_TOOLTIP_DELAYED. Only link an exact entry in C's ledger.
    constexpr auto at=msg::technology-8;
    if(Pointer(f.image+0x3BB3D0)!=0x4802f9cc69058b48ULL||Pointer(f.image+0x3BB3D7)!=0x4800000358838948ULL||
       Pointer(f.image+0x3BCA86)!=0x48000003588e8b48ULL||Pointer(f.image+0x3C1D06)!=0x48000003508e8b48ULL)return;
    const auto tech=Pointer(object+at),status=f.actor+ent::CCountry::tech_status;
    if(!tech||tech==Pointer(f.image+0x3358040))return;
    const auto owned=ReadTechnologyLevel(status,tech);
    if(!owned||owned->level<=0||!At(status+0x10,f.actor)){row["targets_incomplete"]=true;return;}
    const auto key=engine::DefinitionKey(tech);
    if(key.empty()||key.size()>256||key.find('\0')!=key.npos||!At(object+at,tech)){
        row["targets_incomplete"]=true;return;
    }
    row["tech_key"]=key;
    row["current_completed_level"]=owned->level;
}
void MessagesFor(const Frame& f,Source& out){
    if(!MessageProfile(f.image))return out.unavailable("message_profile_unavailable");
    const auto at=f.game+Messages;
    const auto list=Array(at);
    Id last{};
    if(!list||!engine::Read(f.game+ent::CGameState::last_notification_id,last))
        return out.unavailable("receiver_message_list_unavailable");
    std::vector<Address> slots(list->count);
    if(list->count&&!engine::Copy(slots.data(),list->data,slots.size()*sizeof(Address)))
        return out.unavailable("receiver_message_list_unreadable");
    std::optional<std::set<Id>> contacts;
    for(auto it=slots.rbegin();it!=slots.rend();++it){
        const auto object=*it;
        Id receiver{};
        if(!object||Pointer(object)!=f.image+MessageTable||!engine::Read(object+msg::receiver,receiver)){
            out.partial("message_receiver_unverified");continue;
        }
        if(receiver!=f.country)continue;
        Id number{},date{},event{};
        const auto type=Pointer(object+msg::type);
        if(!type||type==Pointer(f.image+0x3358B58)||!engine::Read(object+msg::notification,number)||
           !number||number>last||number>INT32_MAX||!engine::Read(object+msg::date,date)||
           !engine::Read(object+msg::event,event)){
            out.partial("message_identity_unavailable");continue;
        }
        const auto key=engine::DefinitionKey(type);
        if(key.empty()||key.size()>256){out.partial("message_type_unavailable");continue;}
        Json row={{"notification_id",number},{"message_type",key},{"date_hours",date},
            {"receiver_id",f.country},{"basis","native_receiver_queue"}};
        const auto rendered=Date(date);
        if(!rendered.empty())row["date"]=rendered;
        // 3C1161 looks up +BE8 in the open event manager. The message can
        // outlive that event. An exact read must still match our recipient.
        if(event&&event<=INT32_MAX){
            row["event_instance_id"]=event;
            row["event_reference"]="historical";
        }
        // Only expose native jump references used by CMessage::LeftClick.
        // Never invoke that handler. A stale id is a historical observation,
        // not a fresh object observation or an authorization.
        struct Field {const char* name;std::ptrdiff_t offset;};
        constexpr Field targets[]={{"system_id",msg::target_system},{"planet_id",msg::target_planet},
            {"fleet_id",msg::target_fleet},{"war_id",msg::target_war},{"leader_id",msg::target_leader},
            {"site_id",msg::target_site},{"first_contact_id",msg::target_first_contact},
            {"situation_id",msg::target_situation},{"astral_rift_id",msg::target_astral_rift},
            {"storm_id",msg::cosmic_storm},{"faction_id",msg::target_faction},{"target_country_id",msg::target_country},
            {"megastructure_id",msg::megastructure},{"federation_id",msg::target_federation}};
        for(const auto& target:targets){
            Id id{};
            if(!engine::Read(object+target.offset,id)){row["targets_incomplete"]=true;continue;}
            if(id==Invalid)continue;
            if(target.offset==msg::target_country&&id!=f.country){
                if(!contacts){
                    contacts.emplace();
                    if(!wars::detail::readContacts(f.image,f.actor,f.country,*contacts))contacts->clear();
                }
                if(!contacts->contains(id)){row["targets_incomplete"]=true;continue;}
            }
            if(target.offset==msg::target_fleet&&!authority::OwnFleet(f.image,f.country,id)){
                row["targets_incomplete"]=true;continue;
            }
            if(target.offset==msg::megastructure){
                const auto structure=engine::Resolve(f.image,sdk::db::CMegaStructure,rt::CMegaStructure_id,id);
                if(!structure||!At(structure+ent::CMegaStructure::owner,f.country)||
                   !At(structure+ent::CMegaStructure::killed,std::uint8_t{})){
                    row["targets_incomplete"]=true;continue;
                }
            }
            if(target.offset==msg::target_federation){
                const auto group=engine::Resolve(f.image,sdk::db::CFederation,rt::CFederation_id,id);
                if(!group||!At(f.actor+ent::CCountry::federation,id)||
                   Member(group+ent::CFederation::members,f.country)!=true){
                    row["targets_incomplete"]=true;continue;
                }
            }
            row[target.name]=id;
        }
        MessageTechnology(f,object,row);
        if(!SameMessage(f,object,number,date,type)||!At(object+msg::event,event))return out.unavailable("message_changed_during_read");
        out.add(f,"message",std::to_string(number),std::move(row),object);
    }
    if(!At(f.game+ent::CGameState::last_notification_id,last)||Array(at)!=list)
        return out.unavailable("message_list_changed_during_read");
    for(std::size_t i=0;i<slots.size();++i)if(!At(list->data+i*sizeof(Address),slots[i]))
        return out.unavailable("message_membership_changed_during_read");
}

// 3C1137 builds the receiver's body with 3BE270(message, CString*).
// 3BE330 reads the message's own two variable lists, then appends the peace
// text and custom text. Do not call 3C0EB0 (the local client's tooltip), run
// an onclick or export the variable tables as if they were visible data.
bool MessageString(Address address,Id maximum,bool required=false){
    engine::PdxString value{};
    if(!engine::Read(address,value)||value.size>maximum||value.size>value.capacity||
       (required&&!value.size))return false;
    const auto data=value.capacity>15?value.heap_text:address;
    if(!data||!At(data+value.size,char{}))return false;
    if(!value.size)return true;
    const auto text=engine::String(address);
    return text.size()==value.size&&text.find('\0')==text.npos;
}
void MessageBody(const Frame& f,Address object,Json& row){
    row["template_variables_resolved"]=false;
    const auto image=f.image;
    if(!engine::semantic_detail::Profile(image)||Pointer(image+0x3C112F)!=0x10558d48f84e8d48ULL||
       Pointer(image+0x3C1137)!=0x8d4890ffffd134e8ULL||
       Pointer(image+0x3BE270)!=0x74894808245c8948ULL||Pointer(image+0x3BE2B3)!=0x868b4c00000078e8ULL||
       Pointer(image+0x3BE330)!=0x74894810245c8948ULL||Pointer(image+0x3BE380)!=0x6441634858598b48ULL||
       Pointer(image+0x3BE3B9)!=0xc383480000aa42e8ULL||Pointer(image+0x3BE405)!=0x100f900000ac76e8ULL||
       Pointer(image+0x3BE45D)!=0x7c466348705e8b48ULL||Pointer(image+0x3BE492)!=0xc3834801933659e8ULL||
       Pointer(image+0x3BE4D0)!=0x968d48fff183ebe8ULL||Pointer(image+0x3BE30D)!=0xc38b480193437ee8ULL){
        row["render_reason"]="message_renderer_profile_unavailable";return;
    }
    const auto variables=Array(object+msg::variables,false,256);
    const auto replacements=Array(object+msg::game_text_variables,false,256);
    const auto valid=[](const std::optional<List>& list){
        if(!list)return false;
        for(Id index=0;index<list->count;++index){
            const auto entry=list->data+index*0x68;
            if(!MessageString(entry+0x18,512,true)||!MessageString(entry+0x48,4096))return false;
        }
        return true;
    };
    if(!valid(variables)||!valid(replacements)||!MessageString(object+msg::localization,4096)||
       !MessageString(object+msg::peace_offer,4096)||!MessageString(object+msg::custom_message_text,4096)){
        row["render_reason"]="message_arguments_unavailable";return;
    }
    struct Body {
        Address image{};
        engine::detail::CString value{};
        bool built{};
        ~Body(){
            if(built&&value.text.capacity>15)engine::detail::FreeName(image+sdk::fn::CString_Free,&value);
        }
    } body{image};
    body.value.text.capacity=15;
    body.built=engine::detail::BuildName(image+0x3BE270,object,&body.value);
    if(!body.built||Array(object+msg::variables,false,256)!=variables||
       Array(object+msg::game_text_variables,false,256)!=replacements){
        row["render_reason"]="message_render_unavailable";return;
    }
    const auto text=engine::String(reinterpret_cast<Address>(&body.value.text));
    if(text.empty()||text.find('\0')!=text.npos){
        row["render_reason"]=body.value.text.size>4096?"message_body_exceeds_budget":"message_body_unavailable";return;
    }
    row["rendered_message"]=text;
    row["rendering"]="native_receiver_message_body";
    const auto key=row.find("localization");
    row["template_variables_resolved"]=text.find_first_of("$[]")==text.npos&&
        (key==row.end()||!key->is_string()||text.find(key->get_ref<const std::string&>())==text.npos);
}

// Read user-facing strings only for a freshly matched recipient and an
// explicit detail request. Localized templates may still contain variables.
bool MessageDetail(const Frame& f,Item& item){
    const auto object=item.native,type=Pointer(object+msg::type);
    const Id number=item.row.at("notification_id"),date=item.row.at("date_hours");
    if(!SameMessage(f,object,number,date,type)||engine::DefinitionKey(type)!=item.row.value("message_type",""))return false;
    const auto label=engine::Localize(f.image,engine::DefinitionKey(type));
    if(!label.empty())item.row["localized_type"]=label;
    struct Field {const char* name;std::ptrdiff_t offset;};
    constexpr Field fields[]={{"localization",msg::localization},{"text",msg::text},
        {"custom_message_text",msg::custom_message_text},{"peace_offer",msg::peace_offer},
        {"specimen_name",msg::specimen_name},{"specimen_description",msg::specimen_desc}};
    for(const auto& [name,offset]:fields){
        engine::PdxString field{};
        if(!engine::Read(object+offset,field)){item.row["text_incomplete"]=true;continue;}
        if(!field.size)continue;
        auto text=engine::String(object+offset);
        if(text.empty()){item.row["text_incomplete"]=true;continue;}
        if(offset==msg::localization&&text.size()<=256){
            const auto value=engine::Localize(f.image,text);
            if(!value.empty())item.row["localized_template"]=value;
        }
        item.row[name]=std::move(text);
    }
    if(!SameMessage(f,object,number,date,type))return false;
    MessageBody(f,object,item.row);
    return SameMessage(f,object,number,date,type);
}

#include "notification_territory.inc"
#include "notification_government.inc"
#include "notification_intel.inc"
#include "notification_empire.inc"
#include "notification_sources.inc"
}
#include "notification_window.inc"
} // namespace ai_player::notifications
