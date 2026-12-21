// Envoy work uses the standard appointment command, but its targets have
// different reference types. ACBCAB..ACBCC1 binds a spy master to a network,
// ACBE28 writes an attuned leader to one specific slot of a patron relation.
// The ordinary type-4 bilateral relationship command does neither.
namespace envoy {
namespace cmd=sdk::cmd::assign_leader_command;
namespace dt=diplomatic_terms;
namespace gc=sdk::ent::CGalacticCommunity;
namespace net=sdk::ent::CSpyNetwork;
namespace patron=sdk::ent::CPatronRelation;
constexpr Id noTask=10;
constexpr Ptr networks=cf::espionage_manager+sdk::ent::CCountryEspionageManager::spy_networks-sdk::rt::CPdxArray_count;
constexpr Ptr shroudModule=0x2F80,relations=sdk::ent::CShroudCountryModule::patron_relations-sdk::rt::CPdxArray_count;
static_assert(networks==0x30C0&&relations==0x30&&net::owner==0x18&&net::target==0x1C&&net::leader==0x20&&
    gc::emissaries==0x2B0&&patron::leaders==0xA0&&patron::contact==0x180&&patron::owner==0x18&&
    cmd::leader==0x20&&cmd::location==0x24&&cmd::reset_cooldown==0x34&&cmd::kSize==0x38&&
    std::size(sdk::enums::EnvoyAssignment)==noTask);
struct Seat {
    std::uint8_t type{};
    Id task{noTask},target{InvalidId},slot{};
    bool operator==(const Seat&)const=default;
    bool Open(Ptr at) noexcept {
        return at&&Read(at,type)&&Read(at+4,task)&&Read(at+8,target)&&Read(at+12,slot);
    }
    bool Supported() const noexcept {
        if(type==10)return task==9&&target!=InvalidId&&slot<=255;
        if(slot)return false;
        switch(type){
        case 0:return task==noTask&&target==InvalidId;
        case 5:return (task==2||task==6||task==7)&&target==InvalidId;
        case 6:return task==3&&target!=InvalidId;
        case 7:return task==8&&target!=InvalidId;
        default:return false;
        }
    }
    bool Prior() const noexcept {
        return Supported()||(type==4&&task<2&&target!=InvalidId&&!slot)||
            (type==8&&task==5&&target!=InvalidId&&!slot);
    }
    Id RequiredClass() const noexcept {
        return type==5?0x20000u:type==6?0x10000u:0x2000u;
    }
    J Snapshot() const {
        return {{"type",type},{"task",task},{"target",target},{"slot",slot}};
    }
    bool Restore(const J& state) {
        if(!state.is_object()||state.size()!=4)return false;
        type=state.value("type",std::uint8_t{255});task=state.value("task",InvalidId);
        target=state.value("target",InvalidId);slot=state.value("slot",InvalidId);
        return Prior();
    }
};
bool Requested(const J& p) {
    return p.is_object()&&p.contains("action")&&p.at("action").is_string()&&
        EnvoyAction(p.at("action").get_ref<const std::string&>());
}
}
bool EnvoyAction(std::string_view action) noexcept {
    return action==SharedAssignments[0]||action==SharedAssignments[1];
}
bool EnvoyPayload(Ptr at) noexcept {
    envoy::Seat s;
    return at&&s.Open(at+envoy::cmd::location)&&s.Supported()&&
        Is(at+envoy::cmd::reset_cooldown,std::uint8_t(s.type!=0));
}
bool EnvoyProfile(Ptr b) noexcept {
    const auto vt=b+envoy::cmd::kVtableRva;
    return diplomatic_action::EnvoyProfile(b)&&Pointer(vt+0xA0)==b+0x1ED5870&&Pointer(vt+0xA8)==b+0x1ED5950&&
        Pointer(b+0xD02B54)==0xC70000000A2840C7ULL&&Pointer(b+0x1ED5870)==0x83485708245C8948ULL&&
        Pointer(b+0x1ED5950)==0x8B4840EC83485340ULL&&Pointer(b+0xACDC7B)==0x2E00BAFF906E10E8ULL&&
        Pointer(b+0xACDCCD)==0x0000004CBA0C5E8BULL&&Pointer(b+0x1ED5ADD)==0x0FC084FEACB91EE8ULL&&
        Pointer(b+0x9A1400)==0x74894810245C8948ULL&&Pointer(b+0x1ED5B01)==0x74C084FEBF437AE8ULL&&
        Pointer(b+0xAC9E80)==0xFF01B60F28EC8348ULL&&Pointer(b+0x1ED5B52)==0x74C084FEBF4BA9E8ULL&&
        Pointer(b+0x1ED5B64)==0x75C084FEBF5037E8ULL&&Pointer(b+0x1ED5A49)==0xC48348FEBF53C2E8ULL&&
        Pointer(b+0xACB2AA)==0xC0334500000DE1E8ULL&&Pointer(b+0xACB3D7)==0x450000011087110FULL&&
        Pointer(b+0xACB3F0)==0x0F41000007488F89ULL&&Pointer(b+0xACB579)==0xEB0000011086110FULL;
}
namespace envoy {
bool Supports(Ptr b,std::uint8_t type) noexcept {
    if(!EnvoyProfile(b))return false;
    switch(type){
    case 0:return Pointer(b+0x1278287)==0x0FC084FF729174E8ULL&&Pointer(b+0x12782D2)==0x4801348C67058D48ULL&&
        Pointer(b+0x12782E6)==0x44C7CF8B48344F88ULL&&Pointer(b+0x1278318)==0x4103EB00C5D743E8ULL&&
        Pointer(b+0x144A802)==0xE82441110F345188ULL&&Pointer(b+0xACC3F1)==0x5C8B48FFFFEA1AE8ULL;
    case 5:return Pointer(b+0xACA1B8)==0x00AC9FDB00AC9F7EULL&&Pointer(b+0xACC4C6)==0xC4834800020000B8ULL&&
        Pointer(b+0xACAF12)==0x7400000110983844ULL&&Pointer(b+0xACBAA1)==0x44000002B0C18148ULL&&
        Pointer(b+0xACAD07)==0xD8B60FFFB6E4D4E8ULL&&Pointer(b+0xACADA4)==0xD8B60FFFB6E6B7E8ULL&&
        Pointer(b+0x1ED70C3)==0xFFFFFFFAA9FE418DULL&&Pointer(b+0x6CEDF6)==0x6D7401E38002EBC0ULL;
    case 6:return Pointer(b+0xACA1C0)==0x00ACA04C00ACA008ULL&&Pointer(b+0xACC4D0)==0xC4834800010000B8ULL&&
        Pointer(b+0xACAF12)==0x7400000110983844ULL&&Pointer(b+0xACBB7E)==0x44000002A8828B49ULL&&
        Pointer(b+0xACBBB7)==0x00030000011487C7ULL;
    case 7:return Pointer(b+0xD5C580)==0x08A445C707A045C6ULL&&Pointer(b+0xD5C5E1)==0x74C0840117947AE8ULL&&
        Pointer(b+0xAB4B64)==0x48000030C8B08B48ULL&&Pointer(b+0xAB4B6B)==0x4C000030D4806348ULL&&
        Pointer(b+0xACA3E3)==0x058B48FFC1F698E9ULL&&Pointer(b+0x6E9A80)==0x4802C708D1158B48ULL&&
        Pointer(b+0xACBCAB)==0x0FC084FFFB4850E8ULL&&Pointer(b+0xA80500)==0x74894818245C8948ULL&&
        Pointer(b+0xACBCBB)==0xBAE8CB8B48204389ULL;
    case 10:return Pointer(b+0xD5C930)==0x2444C70A202444C6ULL&&Pointer(b+0xD5C941)==0x000038B92C246C89ULL&&
        Pointer(b+0x6ACF77)==0x4800002F808B8B48ULL&&Pointer(b+0x6B984F)==0x85C0334544476348ULL&&
        Pointer(b+0xACAB41)==0x0FC084FFBE23CAE8ULL&&Pointer(b+0x6ACF2D)==0x0F0300000180B980ULL&&
        Pointer(b+0xACBDF5)==0x78DB85450C5F634DULL&&Pointer(b+0xACBE28)==0x000101E999048942ULL;
    default:return false;
    }
}
bool Param(const J& p,const char* name,Id& x) {
    if(!p.contains(name)||!p.at(name).is_number_integer()||p.at(name)<0||p.at(name)>=InvalidId)return false;
    x=p.at(name).get<Id>();return true;
}
struct Person {
    Id id{InvalidId},mask{};
    Ptr object{};
    Seat field,council;
    std::int32_t cooldown{},reset{};
    bool Open(const Frame& f,Id who,const std::vector<Id>& roster) {
        if(who==InvalidId||std::find(roster.begin(),roster.end(),who)==roster.end())return false;
        id=who;
        object=engine::Resolve(f.b,sdk::db::CLeader,sdk::rt::CLeader_id,who);
        const auto cls=object?Pointer(object+lf::class_):0;
        std::uint16_t flags{};
        return cls&&Is(object+lf::country,f.c)&&Read(object+lf::leader_flags,flags)&&!(flags&(Inactive|Departed))&&
            Read(cls+0x1A8,mask)&&Read(cls+0x1B0,reset)&&Read(object+lf::cooldown,cooldown)&&
            field.Open(object+lf::location)&&council.Open(object+lf::council_location);
    }
};
bool Matches(Ptr array,Id id,bool expected) {
    std::vector<Id> ids;
    return dt::Array(array,65536,ids)&&std::count(ids.begin(),ids.end(),id)==int(expected);
}
bool Imperium(Ptr b,Ptr community) noexcept {
    std::uint8_t flags{};Id leader{};
    return community&&Read(community+gc::empire,flags)&&(flags&4)&&Read(community+gc::leader,leader)&&
        diplomacy::relations::Country(b,leader)!=0;
}
Ptr Network(const Frame& f,Id ref,Id& country) {
    const auto object=engine::Resolve(f.b,sdk::db::CSpyNetwork,sdk::rt::CSpyNetwork_id,ref);
    if(!object||!Is(object+net::owner,f.c)||!Read(object+net::target,country)||
       !diplomacy::Known(f.b,f.c,country))return 0;
    return object;
}
bool NetworkFor(const Frame& f,Id target,Id& ref) {
    std::vector<Id> list;
    if(!Supports(f.b,7)||!dt::Array(f.actor+networks,4096,list))return false;
    ref=InvalidId;
    for(auto id:list){
        const auto network=engine::Resolve(f.b,sdk::db::CSpyNetwork,sdk::rt::CSpyNetwork_id,id);
        Id other{};
        if(!network||!Is(network+net::owner,f.c)||!Read(network+net::target,other))return false;
        if(other!=target)continue;
        if(ref!=InvalidId)return false;
        ref=id;
    }
    return ref!=InvalidId&&diplomacy::Known(f.b,f.c,target);
}
Ptr Shroud(const Frame& f) noexcept {
    const auto module=Pointer(f.actor+shroudModule);
    return module&&Is(module+0x10,f.actor)?module:0;
}
Ptr Relation(const Frame& f,Id ref) {
    const auto module=Shroud(f);
    if(!module||!Matches(module+relations,ref,true))return 0;
    const auto relation=engine::Resolve(f.b,sdk::db::CPatronRelation,sdk::rt::CPatronRelation_id,ref);
    return relation&&Is(relation+patron::owner,f.c)&&Is(relation+patron::contact,std::uint8_t{3})?relation:0;
}
struct Target {
    Seat seat;
    Ptr object{},list{};
    Id incumbent{InvalidId},country{InvalidId};
    bool Open(const Frame& f,const Seat& destination,const std::vector<Id>& roster) {
        seat=destination;
        if(!seat.Prior())return false;
        if(seat.type==0)return true;
        if(seat.type==4)return diplomacy::Known(f.b,f.c,seat.target);
        if(seat.type==8){
            object=first_contact::ResolveOwned(f.b,f.c,seat.target);
            return object&&Read(object+first_contact::fields::leader,incumbent);
        }
        if(!Supports(f.b,seat.type))return false;
        if(seat.type==7){
            object=Network(f,seat.target,country);
            return object&&Matches(f.actor+networks,seat.target,true)&&Read(object+net::leader,incumbent);
        }
        if(seat.type==10){
            object=Relation(f,seat.target);
            std::vector<Id> slots;
            if(!object||!dt::Array(object+patron::leaders,256,slots)||seat.slot>=slots.size())return false;
            incumbent=slots[seat.slot];
            return true;
        }
        if(seat.type==5){
            object=Pointer(f.world+sdk::ent::CGameState::galactic_community);
            if(!object||!Matches(object+gc::members,f.c,true))return false;
            list=object+gc::emissaries;
        }else if(seat.type==6){
            diplomatic_federation::Membership m;
            if(!m.Open(f.b,f.actor,f.c)||m.id!=seat.target)return false;
            object=m.object;
            list=m.progression+sdk::ent::CFederationProgression::envoy;
        }else return false;
        // ACAEBB..ACAF26 takes the first officer from *our* roster with
        // this location type, even if a different officer was requested.
        for(auto id:roster){
            const auto person=engine::Resolve(f.b,sdk::db::CLeader,sdk::rt::CLeader_id,id);
            std::uint8_t type{};
            if(!person||!Is(person+lf::country,f.c)||!Read(person+lf::location,type))return false;
            if(type!=seat.type)continue;
            if(incumbent!=InvalidId||!Matches(list,id,true))return false;
            incumbent=id;
        }
        return true;
    }
    bool OccupiedBy(Id who) const {
        return seat.type==4||seat.type==0||incumbent==who;
    }
};
#include "leader_orders_envoy_native.inc"
#include "leader_orders_envoy_receipt.inc"
} // namespace envoy
