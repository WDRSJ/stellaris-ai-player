// These are vanilla commands. The UI limits trait selection to the
// two pools on this hired officer. The network validator alone does not.
namespace ai_player::leader_orders {
namespace {
using engine::InvalidId;
using engine::Pointer;
using engine::Read;
namespace lf=sdk::ent::CLeader;
namespace cf=sdk::ent::CCountry;
namespace fire=sdk::cmd::fire_leader_command;
namespace pick=sdk::cmd::add_trait_from_pool_command;
namespace automatic=sdk::cmd::set_autopick_leader_traits_command;
namespace taskChange=sdk::cmd::change_leader_assignment_command;
constexpr Ptr AutoFlags=0x2F30;
constexpr std::uint16_t Departed=0x30, Inactive=0x800;
static_assert(sdk::kExeTimestamp==0x6B12A621&&lf::country==0xD8&&lf::leader_flags==0xB80&&
    lf::available_trait==0x758&&lf::available_trait_2==0x770&&lf::traits==0x900&&lf::available_trait_selections==0x74C&&
    fire::country==0x20&&fire::leader==0x24&&pick::country==0x24&&pick::leader==0x20&&pick::trait==0x38&&
    automatic::country==0x20&&cf::type+8==AutoFlags);
struct Layout {
    const char* name;
    Ptr vt,create,release,validate,execute,read,write,executeSignature;
};
constexpr std::array layouts{
    Layout{Actions[Dismiss],fire::kVtableRva,fire::kFactoryRva,0x1CAFD0,0x78E5B0,0x78E430,0x78DF70,0x78DFE0,0x83485708245C8948ULL},
    Layout{Actions[Pick],pick::kVtableRva,pick::kFactoryRva,0x792500,0x1ED6AB0,0x1ED65D0,0x1ED6BE0,0x1ED6C70,0x8B4830EC83485640ULL},
    Layout{Actions[Auto],automatic::kVtableRva,automatic::kFactoryRva,0x1CAFD0,0x78A5B0,0x78EA90,0x78CD10,0x78CD50,0x4802BCB751158B48ULL},
    Layout{Actions[ChangeTask],taskChange::kVtableRva,taskChange::kFactoryRva,0x1CAFD0,0x1ED7040,0x1ED6FE0,0x1ED6F10,0x1ED6F80,0x4801483371058B4CULL}
};
static_assert(layouts.size()==Actions.size()&&taskChange::leader==0x20&&taskChange::occupation==0x24);
bool PoolsProfile(Ptr b) noexcept {
    return b&&Pointer(b+0x99045C)==0x48000007709E8B48ULL&&Pointer(b+0x990553)==0x48000007589E8B48ULL&&
        Pointer(b+0x990643)==0x48000009009E8B48ULL&&Pointer(b+0x9A5D66)==0x850000074C878B41ULL;
}
bool AutoProfile(Ptr b) noexcept {
    return b&&Pointer(b+0x78EACD)==0xC18B00002F308A8BULL&&Pointer(b+0x78EAE6)==0xCCC300002F308289ULL;
}
}
std::optional<unsigned> Kind(std::string_view name) noexcept {
    for(unsigned i=0;i<layouts.size();++i)if(name==layouts[i].name)return i;
    return std::nullopt;
}
bool Profile(Ptr b,unsigned which) noexcept {
    if(!b||which>=layouts.size())return false;
    const auto& s=layouts[which];
    const auto vt=b+s.vt;
    if(Pointer(vt)!=b+s.release||Pointer(vt+0x40)!=b+s.validate||Pointer(vt+0x48)!=b+s.execute||
       Pointer(vt+0xA0)!=b+s.read||Pointer(vt+0xA8)!=b+s.write||
       Pointer(b+s.create)!=(which==Pick?0x58B928EC8348ULL:0x28B928EC8348ULL)||
       Pointer(b+s.validate)!=(which==Auto?0x2D158B4828EC8348ULL:which==ChangeTask?0x4C01483311158B48ULL:0x74894808245C8948ULL)||
       !m56::effects::entry(b,s.execute,s.executeSignature))return false;
    if(which==Auto)return AutoProfile(b)&&Pointer(b+0x7A1AA9)==0x48D23301A4B2F2E8ULL;
    if(which==ChangeTask)return Pointer(b+0x1ED73C9)==0x48D233003159D2E8ULL&&
        Pointer(b+0x1ED7401)==0x480000000A2440C7ULL&&Pointer(b+0x1ED6F49)==0x4172BAFE4FDB42E8ULL&&
        Pointer(b+0x1ED6FB7)==0x418941FE4FDB84E8ULL&&Pointer(b+0x1ED7035)==0xCCC3000001148889ULL&&
        Pointer(b+0x1ED70C3)==0xFFFFFFFAA9FE418DULL&&Pointer(b+0x109C733)==0x14BB3900000002B8ULL&&
        Pointer(b+0x109C763)==0x4C0154BB5E258D4CULL&&Pointer(b+0x109CA90)==0xFBB6E900000006B9ULL&&
        Pointer(b+0x109CAA0)==0xFBA6E900000007B9ULL&&Pointer(b+0x6D8727)==0x74000000D8803944ULL&&
        Pointer(b+0x109C6E0)==0x158B48FF63BFCBE8ULL&&Pointer(b+0xACABA0)==0x6C894808245C8948ULL;
    if(which==Dismiss)return Pointer(b+0x7A1A59)==0x48D23301A4B342E8ULL&&
       Pointer(b+0x78E486)==0x8B4890FFEAD995E8ULL&&Pointer(b+0x78E530)==0x158B48001535CBE8ULL&&
       Pointer(b+0x78E572)==0x1000000B80898366ULL&&Pointer(b+0x78E57C)==0x8B489000210FFFE8ULL&&
       Pointer(b+0x99F5C3)==0x808B896620C98366ULL;
    return PoolsProfile(b)&&Pointer(b+0xD02DD9)==0x448948014E9FC2E8ULL&&
        Pointer(b+0x1ED6ACD)==0x058B4CFE68204EE8ULL&&Pointer(b+0x1ED6B9A)==0x75C084FEACED31E8ULL&&
        Pointer(b+0x1ED6630)==0x08B841FE6824EBE8ULL&&Pointer(b+0x1ED6647)==0xBE8D4CFEACF364E8ULL&&
        Pointer(b+sdk::fn::CString_Assign)==0x6C894810245C8948ULL&&
        Pointer(b+sdk::fn::CTraitDatabase_FindByName)==0x8348531024548948ULL;
}

namespace {
template<class T> bool Is(Ptr at,T expected) noexcept {
    T current{};return Read(at,current)&&current==expected;
}
bool Key(const std::string& key) noexcept {
    return !key.empty()&&key.size()<=256&&key.find('\0')==std::string::npos&&engine::IsUtf8(key);
}
bool Reference(const J& p,Id& id) {
    if(!p.contains("leader_id")||!p.at("leader_id").is_number_integer()||
       p.at("leader_id")<0||p.at("leader_id")>=InvalidId)return false;
    id=p.at("leader_id").get<Id>();return true;
}
bool Roster(Ptr actor,std::vector<Id>& out) {
    if(!actor)return false;
    const auto a=actor+cf::owned_leaders;
    const auto data=Pointer(a+sdk::rt::CPdxArray_data);
    Id n{};
    if(!Read(a+sdk::rt::CPdxArray_count,n)||n>65536||(n&&!data))return false;
    out.resize(n);
    if((n&&!engine::Copy(out.data(),data,sizeof(Id)*n))||!Is(a+sdk::rt::CPdxArray_count,n)||
       !Is(a+sdk::rt::CPdxArray_data,data))return false;
    std::set<Id> unique;
    for(auto id:out)if(id==InvalidId||!unique.insert(id).second)return false;
    return true;
}
std::optional<bool> AutoPick(Ptr b,Ptr actor) noexcept {
    Id flags{};
    if(!actor||!AutoProfile(b)||!Read(actor+AutoFlags,flags))return std::nullopt;
    return (flags&0x40)!=0;
}
struct Offered {
    Ptr definition{};
    std::string key;
    unsigned sources{};
    bool operator==(const Offered&) const=default;
};
struct Pool {
    std::vector<std::string> acquired;
    std::vector<Offered> choices;
    std::int32_t remaining{};
    bool operator==(const Pool&) const=default;
    bool Open(Ptr b,Ptr person) {
        if(!person||!PoolsProfile(b)||!Read(person+lf::available_trait_selections,remaining)||remaining<0)return false;
        // Serializer 99045C/990553/990643 indexes data and count (data+C)
        // directly. No CPdxArray prefix is present at these SDK offsets.
        std::map<std::string,std::size_t> positions;
        for(auto field:{lf::traits,lf::available_trait,lf::available_trait_2}){
            const auto at=person+field;
            const auto data=Pointer(at);
            Id n{};
            if(!Read(at+12,n)||n>4096||(n&&!data))return false;
            for(Id i=0;i<n;++i){
                const auto def=Pointer(data+i*sizeof(Ptr));
                auto key=engine::DefinitionKey(def);
                if(!Key(key))return false;
                if(field==lf::traits){acquired.push_back(std::move(key));continue;}
                const auto source=field==lf::available_trait?1u:2u;
                const auto [where,fresh]=positions.emplace(key,choices.size());
                if(fresh)choices.push_back({def,std::move(key),source});
                else {
                    auto& prev=choices[where->second];
                    if(prev.definition!=def)return false;
                    prev.sources|=source;
                }
            }
            if(!Is(at,data)||!Is(at+12,n))return false;
        }
        return Is(person+lf::available_trait_selections,remaining);
    }
    bool Has(std::string_view key) const {
        return std::find(acquired.begin(),acquired.end(),key)!=acquired.end();
    }
    Ptr Available(std::string_view key) const {
        if(!remaining||Has(key))return 0;
        for(const auto& x:choices)if(x.key==key)return x.definition;
        return 0;
    }
};
struct Request {
    unsigned which{};
    Id who{InvalidId};
    std::string key;
    bool autopick{};
    bool Parse(const J& p) {
        if(!p.is_object()||!p.contains("commit")||p.at("commit")!=true||
           !p.contains("action")||!p.at("action").is_string())return false;
        const auto kind=Kind(p.at("action").get_ref<const std::string&>());
        if(!kind||*kind==ChangeTask||p.size()!=(*kind==Pick?4u:3u))return false;
        which=*kind;
        if(which==Auto){
            if(!p.contains("autopick")||!p.at("autopick").is_boolean())return false;
            autopick=p.at("autopick").get<bool>();
            return true;
        }
        if(!Reference(p,who))return false;
        if(which==Dismiss)return true;
        if(!p.contains("trait_key")||!p.at("trait_key").is_string())return false;
        key=p.at("trait_key").get<std::string>();
        return Key(key);
    }
};
struct Frame {
    Ptr b{},world{},actor{},idler{},person{},trait{};
    Id c{},hours{},ruler{};
    std::uint16_t flags{};
    std::uint8_t paired{};
    Pool pool;
    bool Stable(bool idle=false) const noexcept {
        Ptr load{};
        return world&&idler&&authority::Actor(b,c,actor)&&Is(b+sdk::glob::g_CurrentGameState,world)&&
            Is(b+sdk::glob::g_CurrentInGameIdler,idler)&&Is(idler+sdk::rt::CGameIdler_is_multiplayer,paired)&&
            Read(b+sdk::glob::s_pLoadGameProgress,load)&&!load&&Is(world+sdk::rt::CGameState_date_hours,hours)&&
            (!idle||fleet_native::FrameReady(b));
    }
    bool Open(Ptr image,Id country) noexcept {
        b=image;c=country;
        if(!b||c==InvalidId)return false;
        world=Pointer(b+sdk::glob::g_CurrentGameState);
        actor=engine::Resolve(b,sdk::db::CCountry,sdk::rt::CCountry_id,c);
        idler=Pointer(b+sdk::glob::g_CurrentInGameIdler);
        return actor&&world&&idler&&Read(idler+sdk::rt::CGameIdler_is_multiplayer,paired)&&paired<=1&&
            Read(world+sdk::rt::CGameState_date_hours,hours)&&Stable();
    }
    const char* Select(const Request& order) {
        if(!Profile(b,order.which)||!Stable())return "leader_command_profile_unavailable";
        if(order.which==Auto){
            const auto old=AutoPick(b,actor);
            if(!old)return "autopick_state_unavailable";
            return *old==order.autopick?"autopick_already_selected":nullptr;
        }
        std::vector<Id> roster;
        if(!Roster(actor,roster)||std::find(roster.begin(),roster.end(),order.who)==roster.end())return "leader_not_hired";
        person=engine::Resolve(b,sdk::db::CLeader,sdk::rt::CLeader_id,order.who);
        if(!person||!Is(person+lf::country,c)||!Read(person+lf::leader_flags,flags)||(flags&(Departed|Inactive))||
           !Read(actor+cf::ruler,ruler))return "leader_identity_unavailable";
        if(order.which==Dismiss)return ruler==order.who?"leader_is_ruler":nullptr;
        if(!pool.Open(b,person))return "trait_pool_unavailable";
        if(!pool.remaining)return "no_trait_selection_remaining";
        if(pool.Has(order.key))return "trait_already_owned";
        trait=pool.Available(order.key);
        return trait?nullptr:"trait_not_offered";
    }
};
#include "leader_orders_native.inc"
}
#include "leader_orders_envoy.inc"
#include "leader_orders_task.inc"
#include "leader_orders_fleet.inc"
#include "leader_orders_receipt.inc"
#include "leader_orders_recruitment.inc"
#include "leader_orders_read.inc"
#include "leader_orders_assignments.inc"
} // namespace ai_player::leader_orders
