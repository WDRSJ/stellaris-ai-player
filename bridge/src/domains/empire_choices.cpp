#include "domains/empire_choices.hpp"
#include "core/p0_effects.hpp"
#include "domains/choice_message.hpp"
#include "domains/country_flag.hpp"
#include "domains/tradition_quote.hpp"
#include <algorithm>
#include <array>
#include <iterator>
#include <map>
#include <set>
#include <vector>

namespace ai_player::empire_choices {
namespace {
using engine::Pointer;
using engine::Read;
using engine::InvalidId;
namespace cmd=sdk::cmd;
namespace fields=sdk::ent;
namespace rt=sdk::rt;
static_assert(sdk::kExeTimestamp==0x6B12A621);
constexpr std::array profiles{
    Profile{"shroud_delve",cmd::shroud_delve::kSpec,0x1CAFD0,0x1ED7740,0x1ED76B0,
        0x83485708245C8948ULL,0x8B4820EC83485340ULL,0x000028B928EC8348ULL,0x20},
    Profile{"select_active_tenet",cmd::select_active_tenet::kSpec,0x781640,0x1ED9AB0,0x1ED9920,
        0x5541544157565540ULL,0x8D4860EC83485540ULL,0x000038B928EC8348ULL,0x24},
    Profile{"reroll_tenets",cmd::reroll_tenets::kSpec,0x781640,0x1EDA710,0x1EDA540,
        0x5641554154415540ULL,0x8D4860EC83485540ULL,0x000038B928EC8348ULL,0x24},
    Profile{"ideology_action",cmd::ideology_action_command::kSpec,0x1CAF90,0x1ED8030,0x1ED7F70,
        0x74894810246C8948ULL,0x83485708245C8948ULL,0x000030B928EC8348ULL,0x28},
    Profile{"cancel_ideology_action",cmd::cancel_ideology_action_command::kSpec,0x1CAF90,0x1ED8930,0x1ED8240,
        0xEC83485741575540ULL,0x74894808245C8948ULL,0x000030B928EC8348ULL,0x28}
};
constexpr Ptr Ideologies=0x335A390,Tenets=0x335A0F8;
constexpr Ptr TenetTypes=sdk::glob::TGameDatabase_CTenetTypeDatabase_pInstance;
constexpr Ptr Actions=sdk::glob::TGameDatabase_CIdeologyActionDatabase_pInstance;
constexpr Id MaxSlots=1024;
template<class T> bool At(Ptr address,T expected){
    T actual{};
    return Read(address,actual)&&actual==expected;
}
bool Key(const J& v){
    if(!v.is_string())return false;
    const auto& s=v.get_ref<const std::string&>();
    return !s.empty()&&s.size()<=256&&s.find('\0')==s.npos;
}
bool Number(const J& v,Id upper=InvalidId){
    return v.is_number_integer()&&v>=0&&v<upper;
}
bool Input(Action k,const J& p){
    if(!p.is_object()||!p.contains("action")||!p.at("action").is_string()||
       p.at("action").get_ref<const std::string&>()!=Spec(k).action||
       !p.contains("commit")||p.at("commit")!=true)return false;
    if(k==Action::Delve)return p.size()==2;
    if(!p.contains("ideology_id")||!Number(p.at("ideology_id")))return false;
    if(k==Action::Start||k==Action::Cancel)return p.size()==4&&p.contains("action_key")&&Key(p.at("action_key"));
    if(!p.contains("tenet_slot")||!Number(p.at("tenet_slot"),MaxSlots)||
       !p.contains("tenet_index")||!Number(p.at("tenet_index"),MaxSlots+1)||p.at("tenet_index")==0)return false;
    if(k==Action::Select)return p.size()==6&&p.contains("tenet_key")&&Key(p.at("tenet_key"));
    return p.size()==5||(p.size()==6&&p.contains("initial_draw")&&p.at("initial_draw")==true);
}

struct List {
    Ptr data{};
    Id capacity{},count{};
    bool operator==(const List&)const=default;
};
std::optional<List> Array(Ptr at,Id max=MaxSlots){
    List v;
    if(!at||!Read(at+8,v.data)||!Read(at+16,v.capacity)||!Read(at+20,v.count)||
       v.count>v.capacity||v.count>max||(v.count&&!v.data))return {};
    return v;
}
struct Catalogue {
    std::map<std::string,Ptr> byKey;
    std::vector<std::string> keys;
    bool open(Ptr b,Ptr slot){
        const auto db=Pointer(b+slot);
        if(!db)return false;
        const auto data=Pointer(db+rt::TGameDatabase_items);
        Id count{};
        if(!Read(db+rt::TGameDatabase_count,count)||count>65536||(count&&!data))return false;
        for(Id i=0;i<count;++i){
            const auto def=Pointer(data+i*sizeof(Ptr));
            auto key=engine::DefinitionKey(def);
            if(key.empty()||key.size()>256||!byKey.emplace(key,def).second)return false;
            keys.push_back(std::move(key));
        }
        return Pointer(b+slot)==db&&Pointer(db+rt::TGameDatabase_items)==data&&At(db+rt::TGameDatabase_count,count);
    }
    Ptr find(const std::string& key)const{
        const auto i=byKey.find(key);
        return i==byKey.end()?0:i->second;
    }
    std::string name(Ptr definition)const{
        const auto key=engine::DefinitionKey(definition);
        return definition&&find(key)==definition?key:std::string{};
    }
};

// 817D50 / 817DA0 explicitly check the DLC mask and the module's +88h
// validity bit. A null module cannot stand in for a real country's module.
struct Context {
    Ptr image{},world{},actor{},module{},ideology{};
    Id country{InvalidId},hours{},id{InvalidId};
    bool shroud{};
    bool open(Ptr b,Id c,bool veil){
        image=b;country=c;shroud=veil;
        world=Pointer(b+sdk::glob::g_CurrentGameState);
        actor=engine::Resolve(b,sdk::db::CCountry,rt::CCountry_id,c);
        std::uint64_t mask{};
        if(!world||!authority::Actor(b,c,actor)||!Read(world+rt::CGameState_date_hours,hours)||
           !Read(b+0x3350420,mask)||Pointer(b+0x1C9600)!=0xCCCCCCCCCCC301B0ULL)return false;
        if(!(mask&(1ULL<<(veil?30:35))))return true;
        const auto value=Pointer(actor+(veil?0x2F80:0x2F88));
        const auto table=Pointer(value);
        if(!value||!table)return false;
        const auto valid=Pointer(table+0x88);
        if(valid==b+0x16E4B0)return true;
        if(valid!=b+0x1C9600||Pointer(value+0x10)!=actor)return false;
        module=value;
        if(veil)return Pointer(table+0x10)==b+0x6B86F0;
        if(Pointer(b+0x817DA0)!=0x8B4820EC83485340ULL||!Read(module+0x20,id))return false;
        if(id==InvalidId)return true;
        const auto object=engine::Resolve(b,Ideologies,8,id);
        std::uint8_t killed{};
        if(!object||!Read(object+0x318,killed)||killed>1)return false;
        if(!killed)ideology=object;
        return true;
    }
    bool stable()const{
        Context now;
        return now.open(image,country,shroud)&&now.world==world&&now.hours==hours&&now.actor==actor&&
            now.module==module&&now.ideology==ideology&&now.id==id;
    }
};

// 14A4260 supplies the local country/module to 14A42E0. Substitute only
// the authorized country, then follow the same two-stage visibility path:
// 6969D0 enumerates that module's known references. 946AF0 tests each
// foreign entry. No global ideology database enumeration.
int VisibleIdeology(Ptr image,Ptr ideology,Ptr actor) noexcept{
    if(Pointer(image+0x946AF0)!=0x83485708245C8948ULL)return -1;
    __try{return reinterpret_cast<bool(*)(Ptr,Ptr)>(image+0x946AF0)(ideology,actor)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
struct Known {
    std::map<Id,Ptr> objects;
    bool complete{true};
    bool open(const Context& c){
        if(!c.module||c.shroud||Pointer(c.image+0x14A43C8)!=0x8B4890FF1F2603E8ULL||
           Pointer(c.image+0x14A447F)!=0x0FC084FF4A266CE8ULL||
           Pointer(c.image+0x696A29)!=0x44DA8B4858558B48ULL||
           Pointer(c.image+0x696BE3)!=0x00047B8028C38348ULL)return false;
        if(c.ideology)objects.emplace(c.id,c.ideology);
        const auto data=Pointer(c.module+0x58);
        Id count{},mask{};
        std::uint8_t overflow{};
        if(!Read(c.module+0x60,count)||count>16384)return false;
        if(!count)return c.stable();
        if(!data||!Read(c.module+0x64,mask)||mask>65535||!Read(c.module+0x68,overflow))return false;
        const auto n=mask+1u+overflow;
        std::set<Id> observed;
        for(Id i=0;i<n;++i){
            const auto cell=data+0x28ull*i;
            std::uint8_t state{};
            if(!Read(cell+4,state))return false;
            if(!state)continue;
            Id id{};
            if(state==UINT8_MAX||!Read(cell+8,id)||id==InvalidId||!observed.insert(id).second)return false;
            if(id==c.id)continue;
            const auto value=engine::Resolve(c.image,Ideologies,8,id);
            std::uint8_t killed{};
            if(!value||!Read(value+0x318,killed)||killed>1){complete=false;continue;}
            if(killed)continue;
            const auto visible=VisibleIdeology(c.image,value,c.actor);
            if(visible<0){complete=false;continue;}
            if(visible)objects.emplace(id,value);
            if(!At(cell+4,state)||!At(cell+8,id))return false;
        }
        return observed.size()==count&&At(c.module+0x58,data)&&At(c.module+0x60,count)&&At(c.module+0x64,mask)&&
            At(c.module+0x68,overflow)&&c.stable();
    }
};
Ptr VisibleTarget(const Context& c,Id requested){
    if(requested==InvalidId)return 0;
    if(requested==c.id)return c.ideology;
    Known list;
    if(!list.open(c))return 0;
    const auto i=list.objects.find(requested);
    return i==list.objects.end()?0:i->second;
}

// 69A7A0, 948920 and the tenet dialogue (1465350). Tier is a
// game-defined attribute of the slot, never an arbitrary player input.
struct Selection {
    List active{},draws{};
    Id unlocked{},ceiling{};
    bool open(const Context& c){
        const auto present=Array(c.ideology+0x300),choices=Array(c.ideology+0x460);
        if(!c.ideology||!present||!choices||!At(c.ideology+0x24,c.country)||
           !Read(c.module+0xE0,unlocked)||unlocked>MaxSlots||!Read(c.image+0x335A86C,ceiling)||
           !ceiling||ceiling>MaxSlots)return false;
        active=*present;draws=*choices;
        return true;
    }
    Id tier(Id slot)const{return std::min(slot+1,ceiling);}
    bool offered(Id slot,const Catalogue& book,J& keys,Id& counter)const{
        keys=J::array();counter=0;
        if(slot>=draws.count)return true;
        const auto item=draws.data+0x28ull*slot;
        const auto choices=Array(item+8);
        if(!choices||!Read(item+0x20,counter))return false;
        std::set<std::string> seen;
        for(Id i=0;i<choices->count;++i){
            auto key=book.name(Pointer(choices->data+i*sizeof(Ptr)));
            if(key.empty()||!seen.insert(key).second)return false;
            keys.push_back(std::move(key));
        }
        return Array(item+8)==choices&&At(item+0x20,counter);
    }
    Ptr installed(const Context& c,Id slot,Id& id)const{
        if(slot>=active.count||!Read(active.data+0x10ull*slot+8,id)||id==InvalidId)return 0;
        const auto object=engine::Resolve(c.image,Tenets,8,id);
        return object?Pointer(object+0x18):0;
    }
};

int Running(Ptr b,Ptr module,Id ideology,Ptr def) noexcept {
    if(Pointer(b+0x69DCF0)!=0xD98B4808245C8948ULL||Pointer(b+0x1ED8A13)!=0x74C084FE7C52D8E8ULL)return -1;
    __try{return reinterpret_cast<bool(*)(Ptr,Id,Ptr)>(b+0x69DCF0)(module,ideology,def)?1:0;}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}

// Recreate the stack-local CEventScope from 6040B0 and run the same
// potential gate as 603D99. Passing a script key alone never unveils a
// hidden ideology action. Do not mutate an interaction's stored scope.
int Potential(Ptr b,Ptr actor,Ptr ideology,Ptr def) noexcept {
    if(!actor||!ideology||!def||Pointer(b+0x604450)!=0x4C894818245C8948ULL||
       Pointer(b+0x603B20)!=0x74894810245C8948ULL||Pointer(b+0x2D00B0)!=0x8B4820EC83485340ULL)return -1;
    alignas(16) std::uint64_t scope[0x170/8]{};
    int result=-1;
    __try{
        reinterpret_cast<void*(*)(void*,Ptr,Ptr)>(b+0x604450)(scope,actor,ideology);
        __try{
            if(scope[0]==b+0x255DDB8)
                result=reinterpret_cast<bool(*)(Ptr,void*,void*)>(b+0x603B20)(def,scope,nullptr)?1:0;
        }__finally{reinterpret_cast<void(*)(void*)>(b+0x2D00B0)(scope);}
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    return result;
}

struct Command {
    Ptr image{};
    Action kind{};
    Ptr at{};
    ~Command() noexcept {
        if(!at||Pointer(at)!=image+Spec(kind).spec.vtable_rva)return;
        __try{reinterpret_cast<void(*)(Ptr,unsigned)>(image+Spec(kind).drop)(at,1);}
        __except(EXCEPTION_EXECUTE_HANDLER){}
    }
    bool build(Id country,const Witness& w) noexcept{
        const auto& p=Spec(kind);
        if(at||!Ready(image,kind))return false;
        __try{
            at=reinterpret_cast<Ptr(*)()>(image+p.spec.factory_rva)();
            if(!at||Pointer(at)!=image+p.spec.vtable_rva||!At(at+p.country,InvalidId))return false;
            *reinterpret_cast<Id*>(at+p.country)=country;
            if(kind==Action::Delve)return true;
            if(kind==Action::Start||kind==Action::Cancel){
                if(!w.definition||!At(at+0x2C,InvalidId)||!At(at+0x20,Pointer(image+0x3359AB8)))return false;
                *reinterpret_cast<Ptr*>(at+0x20)=w.definition;
                *reinterpret_cast<Id*>(at+0x2C)=w.ideology;
            }else{
                if(!At(at+0x20,InvalidId))return false;
                *reinterpret_cast<Id*>(at+0x20)=w.ideology;
                if(kind==Action::Select){
                    if(!w.definition)return false;
                    *reinterpret_cast<Ptr*>(at+0x28)=w.definition;
                    *reinterpret_cast<Id*>(at+0x30)=w.tier;
                    *reinterpret_cast<Id*>(at+0x34)=w.slot;
                }else{
                    if(!At(at+0x30,std::uint8_t{}))return false;
                    *reinterpret_cast<Id*>(at+0x28)=w.tier;
                    *reinterpret_cast<Id*>(at+0x2C)=w.slot;
                    *reinterpret_cast<std::uint8_t*>(at+0x30)=w.initial?1:0;
                }
            }
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    int check(void* why=nullptr)const noexcept{
        __try{return reinterpret_cast<bool(*)(Ptr,void*)>(image+Spec(kind).check)(at,why)?1:0;}
        __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
    }
    bool run()const noexcept{
        __try{reinterpret_cast<void(*)(Ptr)>(image+Spec(kind).run)(at);return true;}
        __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
};
}

const Profile& Spec(Action kind) noexcept{return profiles[static_cast<unsigned>(kind)];}
std::optional<Action> Kind(std::string_view value) noexcept{
    for(unsigned i=0;i<profiles.size();++i)if(profiles[i].action==value)return Action(i);
    return {};
}
bool Ready(Ptr image,Action k) noexcept{
    if(!image||static_cast<unsigned>(k)>=profiles.size())return false;
    const auto& p=Spec(k);
    const auto table=image+p.spec.vtable_rva;
    if(Pointer(table)!=image+p.drop||Pointer(table+0x40)!=image+p.check||
       Pointer(table+0x48)!=image+p.run||Pointer(image+p.check)!=p.checkBytes||
       Pointer(image+p.spec.factory_rva)!=p.makeBytes||!m56::effects::entry(image,p.run,p.runBytes))return false;
    if(k==Action::Delve)return Pointer(image+0x6BCA96)==0x107E8B4D48568941ULL;
    if(k==Action::Start||k==Action::Cancel)return Pointer(image+0x1ED8A13)==0x74C084FE7C52D8E8ULL;
    return Pointer(image+0x14653DD)==0x8B4801EF54893539ULL&&Pointer(image+0x16F2573)==0x48D23301502444C6ULL&&
        Pointer(image+0x1ED9977)==0x463900000314838BULL&&Pointer(image+0x9480C2)==0x75894C200244FF42ULL;
}
bool ReadArgument(const J& p,const std::string& key,const J& v){
    if(!p.contains("empire_choices")||!p.at("empire_choices").is_string())return false;
    const auto& view=p.at("empire_choices");
    if(key=="empire_choices")return view=="shroud"||view=="ideology"||view=="tenets";
    if(key=="ideology_id")return (view=="ideology"||view=="tenets")&&Number(v);
    return ((view=="tenets"&&key=="tenet_key")||(view=="ideology"&&key=="action_key"))&&Key(v);
}

#include "empire_choice_execution.inc"
#include "empire_choice_menu.inc"
}
