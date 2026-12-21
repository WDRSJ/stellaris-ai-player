// The UI targets a fleet by its first CShip. CAssignLeaderCommand with
// a null CLeader and the same concrete location vacates that post (136F2DF).
// Transports with an army instead redirect to CArmy at ACB8E4..ACB912.
namespace fleet_post {
namespace cmd=sdk::cmd::assign_leader_command;
namespace ff=sdk::ent::CFleet;
namespace fs=sdk::ent::CShip;
constexpr Ptr registry=sdk::ent::CCountryFleetsManager::owned_fleets;
constexpr Ptr entry=sdk::ent::CCountryFleetsManager_SOwnedFleetEntry::fleet;
static_assert(registry==0x3178&&entry==8&&ff::ships==0x320&&ff::ship_class==0x1280&&fs::army==0xB28&&fs::leader==0xD58);
constexpr Id entrySize=0x20;
bool Requested(const J& p) {
    return p.is_object()&&p.contains("action")&&p.at("action").is_string()&&
        FleetAction(p.at("action").get_ref<const std::string&>());
}
bool ShipClass(std::uint8_t cls) noexcept {
    // 3D325C maps these to mobile classes. 14 is the cultural envoy.
    return cls<=3||cls==11||cls==14;
}
bool ReadRegistry(Ptr actor,std::vector<Id>& ids) {
    if(!actor)return false;
    const auto source=actor+registry,items=Pointer(source);
    Id n{};
    if(!Read(source+12,n)||n>65536||(n&&!items))return false;
    ids.resize(n);
    std::set<Id> unique;
    for(Id i=0;i<n;++i){
        if(!Read(items+i*entrySize+entry,ids[i])||ids[i]==InvalidId||!unique.insert(ids[i]).second)return false;
    }
    return Is(source,items)&&Is(source+12,n);
}
Ptr Effective(Ptr b,Ptr fleet) noexcept {
    __try {return reinterpret_cast<Ptr(*)(Ptr)>(b+0xD94D80)(fleet);}
    __except(EXCEPTION_EXECUTE_HANDLER){return 0;}
}
bool LegacyScientist(Ptr b,Id c,Id fleet,Id who) noexcept {
    // A vacant science post and a previously unassigned scientist are
    // reserved for the established survey API, including scripted hulls.
    if(who==InvalidId)return false;
    const auto leader=engine::Resolve(b,sdk::db::CLeader,sdk::rt::CLeader_id,who);
    if(!leader||!Is(leader+lf::country,c)||!Is(leader+lf::location,std::uint8_t{}))return false;
    const auto cls=Pointer(leader+lf::class_);
    Id mask{};
    if(!cls||!Read(cls+0x1A8,mask)||!(mask&16))return false;
    const auto ship=science_leader::First(b,c,{fleet});
    if(!ship||ship->leader.value!=InvalidId)return false;
    const auto object=engine::Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,fleet);
    if(!object||Is(object+ff::ship_class,std::uint8_t{3}))return true;
    __try {return reinterpret_cast<bool(*)(Ptr,Id)>(b+0xDA3840)(object,0x4643);}
    __except(EXCEPTION_EXECUTE_HANDLER){return true;}
}
}
bool FleetAction(std::string_view name) noexcept {
    return name==FleetAssignments[0]||name==FleetAssignments[1];
}
bool FleetProfile(Ptr b) noexcept {
    return b&&science_leader::Profile(b)&&Pointer(b+0x136F2DF)==0x2444C702202444C6ULL&&
        Pointer(b+0x136F306)==0x8901FE8B73058B48ULL&&Pointer(b+0x136F341)==0x40C6412440110F41ULL&&
        Pointer(b+0x1ED5ADD)==0x0FC084FEACB91EE8ULL&&Pointer(b+0x9A1400)==0x74894810245C8948ULL&&
        Pointer(b+0x1ED5B01)==0x74C084FEBF437AE8ULL&&Pointer(b+0xAC9E80)==0xFF01B60F28EC8348ULL&&
        Pointer(b+0xACAC05)==0x75C084003075D6E8ULL&&Pointer(b+0xDD21E0)==0x54894808245C8948ULL&&
        Pointer(b+0xACC4AB)==0xC88B48002F7ED0E8ULL&&Pointer(b+0xD948E0)==0xB98020EC83485640ULL&&
        Pointer(b+0xACB2AA)==0xC0334500000DE1E8ULL&&Pointer(b+0xACB3D7)==0x450000011087110FULL&&
        Pointer(b+0xACB579)==0xEB0000011086110FULL&&Pointer(b+0xACB91D)==0x060BE900306C4EE8ULL&&
        Pointer(b+0xDD2625)==0x50E800000D588789ULL&&Pointer(b+0xD94D80)==0x74894808245C8948ULL&&
        Pointer(b+0xDA3840)==0x6C894808245C8948ULL;
}
bool FleetPayload(Ptr b,Ptr at,Id c) noexcept {
    using namespace fleet_post;
    Id who{},target{},fleet{};
    if(!b||!at||Pointer(at)!=b+cmd::kVtableRva||!Is(at+cmd::location,std::uint8_t{2})||
       !Is(at+cmd::location+4,envoy::noTask)||!Is(at+cmd::location+12,Id{})||
       !Is(at+cmd::reset_cooldown,std::uint8_t{1})||!Read(at+cmd::leader,who)||
       !Read(at+cmd::location+8,target)||!FleetProfile(b))return false;
    const auto ship=engine::Resolve(b,sdk::db::CShip,sdk::rt::CShip_id,target);
    return ship&&Read(ship+fs::fleet,fleet)&&authority::OwnFleet(b,c,fleet)&&!LegacyScientist(b,c,fleet,who);
}
namespace fleet_post {
struct Post {
    Id id{InvalidId},ship{InvalidId},incumbent{InvalidId};
    Ptr object{},vessel{};
    std::uint8_t cls{};
    bool Open(const Frame& f,Id fleet,const std::vector<Id>& ids) {
        if(fleet==InvalidId||std::find(ids.begin(),ids.end(),fleet)==ids.end())return false;
        id=fleet;
        object=engine::Resolve(f.b,sdk::db::CFleet,sdk::rt::CFleet_id,id);
        const auto first=science_leader::First(f.b,f.c,{id});
        if(!object||!first||!Read(object+ff::ship_class,cls)||!ShipClass(cls))return false;
        ship=first->ship.value;vessel=first->object;incumbent=first->leader.value;
        return Is(vessel+fs::army,InvalidId);
    }
    bool Holds(const Frame& f,Id who) const noexcept {
        const auto expected=who==InvalidId?Pointer(f.b+sdk::glob::TPdxNullObject_CLeader_pInstance):
            engine::Resolve(f.b,sdk::db::CLeader,sdk::rt::CLeader_id,who);
        return expected&&who==incumbent&&Is(vessel+fs::leader,who)&&Effective(f.b,object)==expected;
    }
    bool Same(const J& prior) const {
        return prior.is_object()&&prior.value("fleet",Ptr{})==object&&prior.value("ship",Ptr{})==vessel&&
            prior.value("fleet_id",InvalidId)==id&&prior.value("ship_id",InvalidId)==ship&&prior.at("class")==cls;
    }
    J Identity() const {
        return {{"fleet",object},{"ship",vessel},{"fleet_id",id},{"ship_id",ship},{"class",cls}};
    }
    envoy::Seat Location() const noexcept {return {2,envoy::noTask,ship};}
};
struct Appointment {
    Frame frame;
    envoy::Person person,other;
    Post target,source;
    bool remove{},science{};
    bool Open(Ptr b,Id c,Id fleet,Id who,bool vacate) {
        remove=vacate;
        std::vector<Id> ids,roster;
        if(!FleetProfile(b)||!frame.Open(b,c)||!ReadRegistry(frame.actor,ids)||!target.Open(frame,fleet,ids)||
           !Roster(frame.actor,roster)||!person.Open(frame,who,roster))return false;
        if(remove)return target.incumbent==who&&person.field==target.Location()&&frame.Stable();
        if(target.incumbent==who)return false;
        if(target.incumbent!=InvalidId&&(!other.Open(frame,target.incumbent,roster)||!(other.field==target.Location())))
            return false;
        if(person.field.type==2){
            const auto first=science_leader::Assignment(b,c,person.object,{who});
            if(!first||first->fleet.value==fleet||!source.Open(frame,first->fleet.value,ids)||
               source.incumbent!=who||!(source.Location()==person.field))return false;
        }
        science=LegacyScientist(b,c,fleet,who);
        return frame.Stable();
    }
    J Args() const {
        J p={{"action",science?"assign_scientist":FleetAssignments[unsigned(remove)]},
            {"fleet_id",target.id},{"leader_id",person.id},{"commit",true}};
        if(other.id!=InvalidId)p["replace_leader_id"]=other.id;
        if(source.id!=InvalidId)p["previous_fleet_id"]=source.id;
        return p;
    }
    bool Parse(Ptr b,Id c,const J& p) {
        Id who{},fleet{};
        return Requested(p)&&Reference(p,who)&&envoy::Param(p,"fleet_id",fleet)&&
            Open(b,c,fleet,who,p.at("action")==FleetAssignments[1])&&!science&&Args()==p;
    }
    bool Prior() const noexcept {
        return (remove||person.field.type==0||person.field.type==2)&&target.Holds(frame,target.incumbent)&&
            (source.id==InvalidId||source.Holds(frame,person.id));
    }
    bool Init(envoy::Payload& order) const noexcept {
        if(order.value||order.b!=frame.b)return false;
        const auto who=remove?InvalidId:person.id;
        __try {
            order.value=reinterpret_cast<Ptr(*)()>(frame.b+cmd::kFactoryRva)();
            const auto command=order.value;
            envoy::Seat empty;
            if(!command||Pointer(command)!=frame.b+cmd::kVtableRva||!Is(command+cmd::leader,InvalidId)||
               !empty.Open(command+cmd::location)||!(empty==envoy::Seat{})||
               !Is(command+cmd::reset_cooldown,std::uint8_t{1}))return false;
            std::memcpy(reinterpret_cast<void*>(command+cmd::leader),&who,sizeof(who));
            *reinterpret_cast<std::uint8_t*>(command+cmd::location)=2;
            std::memcpy(reinterpret_cast<void*>(command+cmd::location+8),&target.ship,sizeof(Id));
            return Is(command+cmd::leader,who)&&Is(command+cmd::location+8,target.ship)&&
                envoy::Location(frame.b,command+cmd::location);
        } __except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    bool Verify(envoy::Payload& order,J& out,bool explain) {
        out.update({{"native_valid",nullptr},{"selectable",false},{"assignment_type",2},{"ship_id",target.ship},
            {"ship_class",target.cls},{"assignment_cooldown",person.cooldown},{"previous_location_type",person.field.type},
            {"cooldown_after",remove?person.cooldown:person.reset},{"quote_source","first_ship_leader_assignment"}});
        if(person.field.type&&person.field.type!=2){out["reason"]="vacate_current_field_post_first";return false;}
        if(!frame.Stable(true)||!Prior()||!Init(order)){out["reason"]="fleet_post_unavailable";return false;}
        if(remove||other.id!=InvalidId){
            const auto& leaving=remove?person:other;
            out["incumbent_cooldown"]=leaving.cooldown;
            if(!envoy::Gate(frame,[&](void* message){return envoy::CanLeave(frame.b,leaving.object,message);},
               out,"incumbent_cannot_leave",explain))return false;
        }
        if(science){
            const auto f=space::ReadFleet(frame.b,frame.c,target.id);
            if(!f.readable||!f.science||!f.owned||!f.controlled||!f.orders_readable||!f.idle||f.in_ftl||
               f.has_leader||!f.leader_readable||f.ship_id!=target.ship){
                out["reason"]="science_post_requires_idle_fleet";return false;
            }
        }
        if(!envoy::Gate(frame,[&](void* message){return order.Check(message);},out,"native_fleet_post_rejected",explain)){
            if(out.at("reason")=="native_fleet_post_rejected")out["native_valid"]=false;
            return false;
        }
        if(!frame.Stable(true))return false;
        out["native_valid"]=true;out["selectable"]=true;
        return true;
    }
};
#include "leader_orders_fleet_receipt.inc"
} // namespace fleet_post
