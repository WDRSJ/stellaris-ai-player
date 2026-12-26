#include "core/p0_effects.hpp"
#include "core/authority.hpp"
#include "domains/military.hpp"
#include "domains/home_base.hpp"
#include "domains/design_template.hpp"
#include "domains/design_reason.hpp"
#include "domains/space.hpp"
#include "domains/starbase.hpp"
#ifdef M56_PRODUCTION
#include "core/p0_business.hpp"
#include "domains/design_cancellation.hpp"
#include "domains/fleet_composition.hpp"
#include "fleet_battle.inc"
#endif

#include <array>

namespace ai_player::military {
namespace {
using engine::Read;
using engine::Pointer;
using engine::Resolve;
using engine::InvalidId;
using fleet_native::Result;
namespace db=sdk::db;
namespace rt=sdk::rt;
namespace ent=sdk::ent;
namespace glob=sdk::glob;

enum class Kind { Retreat, Stance, Reinforce, Split, SplitShip, Merge, Upgrade, Repair, Return, AddOne, RemoveOne, HomeBase };
constexpr bool Edit(Kind k) noexcept {return k==Kind::AddOne||k==Kind::RemoveOne;}
constexpr Address orderFactory=0xDF6B60, nullOrder=0x3358200;
constexpr bool Service(Kind k) noexcept { return k==Kind::Repair || k==Kind::Return; }
constexpr Address OrderTable(Kind k) noexcept { return k==Kind::Repair?0x25C6520:0x25C1C00; }
constexpr Id OrderToken(Kind k) noexcept { return k==Kind::Repair?0x3052:0x32C9; }
struct Profile {
    std::string_view name;
    Kind kind;
    sdk::CmdSpec spec;
    Address destroy, check, execute;
    std::uint64_t check_prefix, execute_prefix;
    Address check_site, check_target, execute_site, execute_target;
};
using namespace sdk::cmd;
static_assert(add_design_to_fleet_template_command::tok_c==0x568&&
              remove_design_from_fleet_template_command::tok_c==0x564);
constexpr Profile Profiles[] {
    {"set_home_base",Kind::HomeBase,set_home_base_command::kSpec,0xA2C680,0xB65CF0,0xB65E50,
        0x74894808245c8948ULL,0x8b4c20ec83485340ULL,0xB65D9A,0xF60BF0,0,0},
    {"template_add_one",Kind::AddOne,add_design_to_fleet_template_command::kSpec,0x1721FF0,0x1EE3270,0x1EE31D0,
        0x8348554154415640ULL,0x74894810245c8948ULL,0x1EE33C8,0xF3F650,0x1EE323D,0xF3F5A0},
    {"template_remove_one",Kind::RemoveOne,remove_design_from_fleet_template_command::kSpec,0x1721FA0,0x1EE3690,0x1EE35F0,
        0x74894808245c8948ULL,0x74894810245c8948ULL,0x1EE3789,0xF41770,0x1EE3657,0xF3FDE0},
    {"retreat",Kind::Retreat,fleet_combat_emergency_ftl_command::kSpec,0x1CAFD0,0xB5A510,0xB5A4C0,
        0x83485708245c8948ULL,0x48027fd6d9158b48ULL,0xB5A57F,0xF5C950,0xB5A504,0xF5D420},
    {"stance",Kind::Stance,switch_fleet_stance_command::kSpec,0x1CAFD0,0xB5EBB0,0xB5EB60,
        0x8b4820ec83485340ULL,0x4c027f9039158b48ULL,0xD929EB,0xD89120,0xB5EBA4,0xD92960},
    {"reinforce",Kind::Reinforce,reinforce_fleet_command::kSpec,0x1CAFD0,0xB64540,0xB64AE0,
        0x8148574156415540ULL,0x5541544157565540ULL,0xB64776,0xF78B10,0xB64C5D,0xF78B10},
    // CCreateFleetCommand accepts exactly one ship ID. B59266 creates a
    // new fleet, B59282 removes this ship, B59296 installs it in the new fleet.
    {"split_ship",Kind::SplitShip,create_fleet_command::kSpec,0x1CAFD0,0xB59350,0xB59160,
        0x74894808245c8948ULL,0x74894808245c8948ULL,0xB5941F,0xD9D3A0,0xB59282,0xD867A0},
    {"split_template",Kind::Split,split_fleet_template_command::kSpec,0x1CAFD0,0xB64F70,0xB65020,
        0x8b4820ec83485340ULL,0x41575608244c8948ULL,0xB65162,0xD78C80,0xB652BE,0xD867A0},
    {"merge",Kind::Merge,merge_fleets_command::kSpec,0x792A80,0xB5C620,0xB5C4C0,
        0x4810508948c48b48ULL,0x4156415441575540ULL,0xB5CF54,0xD899A0,0xB5C5E6,0xB5C260},
    {"upgrade",Kind::Upgrade,fleet_upgrade_design_command::kSpec,0x1CAF90,0xB54620,0xB54370,
        0x57565508245c8948ULL,0x74894810245c8948ULL,0xB547ED,0xC1AEF0,0xB54457,0xD89120},
    {"repair",Kind::Repair,queue_fleet_order_command::kSpec,0xB5EFE0,0xB5F180,0xB5F0A0,
        0x74894808245c8948ULL,0x83485708245c8948ULL,0xE3C094,0xE3C5E0,0xB5F16D,0xD89120},
    {"return_to_base",Kind::Return,queue_fleet_order_command::kSpec,0xB5EFE0,0xB5F180,0xB5F0A0,
        0x74894808245c8948ULL,0x83485708245c8948ULL,0xE3B7A4,0xE3BCB0,0xB5F16D,0xD89120}
};
bool Branch(Address base, Address at, Address target, std::uint8_t expected=0xe8) noexcept {
    std::uint8_t opcode{};
    std::int32_t delta{};
    return Read(base+at,opcode) && opcode==expected && Read(base+at+1,delta) &&
        std::int64_t(at+5)+delta==std::int64_t(target);
}

const Profile* Find(Address base,std::string_view action) noexcept {
    if (!base) return nullptr;
    for (const auto& p:Profiles) {
        if (p.name!=action) continue;
        const auto vt=base+p.spec.vtable_rva;
        const auto factory=p.spec.factory_rva;
        const auto jump=p.kind==Kind::Retreat || p.kind==Kind::Stance;
        bool entryOK=m56::effects::entry(base,p.execute,p.execute_prefix);
#ifdef M56_PRODUCTION
        // A P0 load observes the very same slot 9. Preserve the native menu
        // check only for this process's verified entry and trampoline.
        if(!entryOK&&p.kind==Kind::Stance)entryOK=m56::missions::observingStance(base);
#endif
        if (Pointer(vt)!=base+p.destroy || Pointer(vt+64)!=base+p.check || Pointer(vt+72)!=base+p.execute ||
            Pointer(base+p.check)!=p.check_prefix || !entryOK ||
            !Branch(base,factory+(Edit(p.kind)?11:9),sdk::kRvaEngineAlloc) || !Branch(base,p.check_site,p.check_target) ||
            (p.kind==Kind::HomeBase?(!home_base::Profile(base)||!Branch(base,0xB65E20,0xA14A90)):
                !Branch(base,p.execute_site,p.execute_target,jump?0xe9:0xe8))) return nullptr;
        if(Edit(p.kind)&&(!Branch(base,factory+0x4a,0xDF4CE0)||!Branch(base,0xDF4DC2,0xDF1C90)||
            Pointer(base+0xDF1C90)!=0x4154415756535540ULL||!Branch(base,0xF3FDFF,0xF41770)||
            !Branch(base,0xF3F5C1,0xF41770)))return nullptr;
        if (p.kind==Kind::SplitShip&&(!Branch(base,0xB59266,0x3067B0)||
            !Branch(base,0xB59296,0xD85BD0)||!Branch(base,0xB5940C,0xDC4380)))return nullptr;
        if (p.kind==Kind::Merge && (!Branch(base,0xB6C57D,0x21D6C0) ||
            Pointer(base+0x21D6C0)!=0x6c894818245c8948ULL)) return nullptr;
        if(p.kind==Kind::Upgrade&&(!Branch(base,0xB543D8,0xD88AB0)||!Branch(base,0xB543E0,0xD88DF0)||
           !Branch(base,0xB5443E,0xDFB9A0)||!Branch(base,0xD89399,0x297A40)))return nullptr;
        if (p.kind==Kind::Reinforce && (!Branch(base,0xB64D6F,0xBB3200) ||
            !Branch(base,0xB64DB9,0xBDC3B0) || !Branch(base,0xB64DCD,0xBDC5B0))) return nullptr;
        if (Service(p.kind)) {
            const auto v=base+OrderTable(p.kind);
            const bool repair=p.kind==Kind::Repair;
            // +40 forwards to +A0 for a non-replacing queue command. Both
            // validation and execution use the native destination resolver.
            if (Pointer(base+orderFactory)!=0x83485718245c8948ULL ||
                Pointer(base+0xB5F26F)!=0x48e774c0844050ffULL ||
                Pointer(base+0xD891AC)!=0xf9830000125c8f8bULL ||
                Pointer(base+0xD891C2)!=0x1268878b124e89ULL ||
                Pointer(base+0x1CBDB0)!=0xa0a0ff48018b48ULL ||
                Pointer(v+0x10)!=base+0xE3B630 || Pointer(v+0x40)!=base+0x1CBDB0 ||
                Pointer(v+0x68)!=base+(repair?0xE3C0A0:0xE3B7B0) ||
                Pointer(v+0xA0)!=base+(repair?0xE3C080:0xE3B790) ||
                Pointer(v+0x100)!=base+(repair?0xE3B140:0xD37CD0) ||
                !Branch(base,repair?0xDF6FFA:0xDF6FA5,sdk::kRvaEngineAlloc) ||
                !Branch(base,repair?0xE3C633:0xE3BD03,repair?0xFB0010:0xFB0330) ||
                !Branch(base,repair?0xE3C16E:0xE3B86E,repair?0xFB0010:0xFB0330) ||
                (repair && (!Branch(base,0xE078CA,0xD947D0) ||
                    Pointer(base+0xD9482E)!=0x7c00000b00883948ULL ||
                    Pointer(base+0xD9483E)!=0x7c00000b10883948ULL))) return nullptr;
        }
        return &p;
    }
    return nullptr;
}

struct Request {
    Address base,state,idler;
    Id country,fleet,arg;
    const Profile* profile;
    DWORD thread;
    Address object{}, empire{}, dependent{};
    Id template_id{InvalidId};
    bool paired{};
    design_template::Quantity baseline;
    TemplateEdit edit;
    std::vector<Id> pending;
    const char* failure{"fleet_unreadable_or_not_owned_by_actor"};
    fleet_merge::Selection merge;
    std::array<Address,32> mergeObjects{};
    home_base::Link home;
    bool reject(const char* message) noexcept {failure=message;return false;}
};

// The bridge calls only from its window-owning Present callback. Validate the
// same state again after IsValid, before any order can be changed.
bool Safe(const Request& r) noexcept {
    std::uint8_t mp{},busy{};
    Address loading{};
    return r.thread==GetCurrentThreadId() && r.state && r.idler &&
        r.state==Pointer(r.base+glob::g_CurrentGameState) && r.idler==Pointer(r.base+glob::g_CurrentInGameIdler) &&
        Read(r.base+glob::s_pLoadGameProgress,loading) && !loading &&
        Read(r.idler+rt::CGameIdler_is_multiplayer,mp) && mp==std::uint8_t(r.paired) &&
        Read(r.idler+rt::CInGameIdler_busy,busy) && !busy;
}

bool Own(const Request& r,Address fleet,Id id) noexcept {
    Id owner{},controller{};
    return fleet && Resolve(r.base,db::CFleet,rt::CFleet_id,id)==fleet &&
        (r.profile->kind==Kind::Merge||r.profile->kind==Kind::Stance||r.profile->kind==Kind::SplitShip||IsMilitary(fleet)) &&
        Read(fleet+0x448,controller) && controller==r.country &&
        Read(fleet+0x44c,owner) && owner==r.country;
}

Address Template(const Request& r) noexcept {
    Id id{},back{},count{};
    if (!Read(r.object+ent::CFleet::fleet_template,id) || id!=r.template_id) return 0;
    auto object=Resolve(r.base,db::CFleetTemplate,rt::CFleetTemplate_id,id);
    if (!object || !Read(object+ent::CFleetTemplate::fleet,back) || back!=r.fleet) return 0;
    // F77420/F77427: full IDs in this country's template manager.
    const auto manager=r.empire+ent::CCountry::fleet_template_manager;
    const auto items=Pointer(manager+0x10);
    if (!items || !Read(manager+0x1c,count) || count>65536) return 0;
    for (Id i=0;i<count;++i) {
        Id candidate{};
        if (!Read(items+i*4,candidate)) return 0;
        if (candidate==id) return object;
    }
    return 0;
}

Address Queue(const Request& r) noexcept {
    const auto queue=Resolve(r.base,db::CConstructionQueue,rt::CConstructionQueue_id,r.arg);
    Id owner{};
    std::uint8_t disabled{};
    std::int32_t slots{};
    // B54715 checks the actual orbitable location. No supplied location is
    // trusted and only queues owned by the bound country may be used.
    return queue && Read(queue+ent::CConstructionQueue::owner,owner) && owner==r.country &&
        Read(queue+ent::CConstructionQueue::disabled,disabled) && !disabled &&
        Read(queue+ent::CConstructionQueue::simultaneous,slots) && slots>0 ? queue : 0;
}

bool ServiceReady(const Request& r) noexcept {
    const auto empty=Pointer(r.base+nullOrder);
    Id count{};
    if (!empty || Pointer(r.object+0x2C8)!=empty || !Read(r.object+0x2E4,count) ||
        count || InCombat(r.object)!=false) return false;
    if (r.profile->kind!=Kind::Repair) return true;
    // The native repair completion predicate E078CA -> D947D0 compares
    // hull and armor, not shields. Never start another active repair.
    const auto ships=Pointer(r.object+0x320);
    if (!ships || !Read(r.object+0x32C,count) || !count || count>65536) return false;
    bool damaged=false;
    for (Id i=0;i<count;++i) {
        Id id{},fleet{};
        if (!Read(ships+i*4,id)) return false;
        const auto ship=Resolve(r.base,db::CShip,rt::CShip_id,id);
        std::uint8_t flags{};
        std::int64_t hull{},armor{},maxHull{},maxArmor{};
        if (!ship || !Read(ship+ent::CShip::fleet,fleet) || fleet!=r.fleet ||
            !Read(ship+ent::CShip::is_being_repaired,flags) || (flags&1) ||
            !Read(ship+0xB00,hull) || !Read(ship+0xB10,armor) ||
            !Read(ship+0xFB8,maxHull) || !Read(ship+0xFC8,maxArmor)) return false;
        if (!(flags&2) && (hull<maxHull || armor<maxArmor)) damaged=true;
    }
    return damaged;
}

Address SelectedShip(const Request& r) noexcept {
    const auto ship=Resolve(r.base,db::CShip,rt::CShip_id,r.arg);
    const auto at=r.object+ent::CFleet::ships;
    const auto data=Pointer(at);
    Id owner{},count{},matches{};
    std::uint8_t cls{};
    if(!ship||!data||!Read(ship+ent::CShip::fleet,owner)||owner!=r.fleet||
       !Read(r.object+ent::CFleet::ship_class,cls)||(cls!=0&&cls!=4&&cls!=11)||
       !Read(at+12,count)||count<2||count>65536)return 0;
    for(Id i=0;i<count;++i){
        Id id{};
        if(!Read(data+4*i,id))return 0;
        matches+=id==r.arg;
    }
    Id current{};
    return matches==1&&Read(at+12,current)&&current==count&&Pointer(at)==data?ship:0;
}
bool Stable(const Request& r) noexcept {
    if (!Safe(r) || !r.empire || !authority::Actor(r.base,r.country,r.empire) ||
        !Own(r,r.object,r.fleet)) return false;
    switch (r.profile->kind) {
    case Kind::AddOne: case Kind::RemoveOne:{
        design_template::Quantity now;
        if(!design_template::Ready(r.base,r.country,r.fleet,r.arg,r.profile->kind==Kind::AddOne,now,r.edit)||
           now!=r.baseline)return false;
        if(!now.queued)return true;
        try {
            std::vector<Id> pending;
            return design_template::QueuedItems(r.base,now,pending)&&pending==r.pending;
        }catch(...){return false;}
    }
    case Kind::HomeBase:{
        home_base::Link current;
        return home_base::Inspect(r.base,r.country,r.fleet,r.arg,current)&&current==r.home&&
            !home_base::Selected(current,r.arg);
    }
    case Kind::Repair: case Kind::Return: return ServiceReady(r);
    case Kind::Stance:{Id before{};return StanceTransition(r.object,r.arg,before);}
    case Kind::SplitShip: return r.dependent&&SelectedShip(r)==r.dependent;
    case Kind::Merge:
        for(unsigned i=0;i<r.merge.count;++i)if(!Own(r,r.mergeObjects[i],r.merge.fleets[i]))return false;
        return r.merge.count>=2;
    case Kind::Split: case Kind::Reinforce: return r.dependent && Template(r)==r.dependent;
    case Kind::Upgrade: return r.dependent && Queue(r)==r.dependent;
    default: return true;
    }
}

bool Prepare(Request& r) {
    const auto f=space::ReadFleet(r.base,r.country,r.fleet);
    if (!f.readable || !f.owned || !f.controlled || !f.country || f.fleet_id!=r.fleet ||
        f.country_id!=r.country || !Own(r,f.fleet,r.fleet)) return false;
    r.object=f.fleet;
    r.empire=f.country;
    if(r.profile->kind==Kind::HomeBase){
        if(!home_base::Inspect(r.base,r.country,r.fleet,r.arg,r.home))
            return r.reject("owned_home_starbase_or_template_unverified");
        if(home_base::Selected(r.home,r.arg))return r.reject("home_starbase_already_selected");
        if(home_base::Pending(r.base,r.country,r.fleet,r.home.model).is_null())
            return r.reject("home_base_template_or_paid_orders_unverified");
        return true;
    }
    const auto combat=InCombat(f.fleet);
    if (!combat) return r.reject("combat_state_unavailable");
    const auto idle=[&]{
        if (*combat)return r.reject("fleet_in_combat");
        if (!f.orders_readable)return r.reject("fleet_orders_unavailable");
        if (!f.idle)return r.reject("fleet_has_active_or_queued_orders");
        return true;
    };
    if (Service(r.profile->kind)){
        if (!idle())return false;
        if (f.in_ftl)return r.reject("fleet_in_ftl");
        r.failure=r.profile->kind==Kind::Repair?"hull_or_armor_damage_not_confirmed":"base_order_not_ready";
        return r.arg==InvalidId && ServiceReady(r);
    }
    // Retreat is the only command here that can interrupt combat. The native
    // checker F5C950 owns the emergency FTL clock, ship rules and exceptions.
    if (r.profile->kind==Kind::Retreat) return (*combat && r.arg==InvalidId)||r.reject("fleet_not_in_combat");
    if(r.profile->kind==Kind::Merge){
        if(!r.merge.count){
            r.merge.add(r.fleet);
            r.merge.add(r.arg);
        }
        if(r.merge.count<2||r.merge.fleets[0]!=r.fleet)return r.reject("distinct_merge_fleets_required");
        std::uint8_t primaryClass{};
        if(!Read(f.fleet+ent::CFleet::ship_class,primaryClass)||(primaryClass!=0&&primaryClass!=4))
            return r.reject("merge_fleet_class_not_supported");
        for(unsigned i=0;i<r.merge.count;++i){
            const auto id=r.merge.fleets[i];
            const auto view=space::ReadFleet(r.base,r.country,id);
            std::uint8_t shipClass{};
            if(!view.readable||!view.controlled||view.country!=r.empire||!Own(r,view.fleet,id)||
               !Read(view.fleet+ent::CFleet::ship_class,shipClass)||shipClass!=primaryClass)
                return r.reject("merge_fleet_not_owned_or_wrong_class");
            r.mergeObjects[i]=view.fleet;
        }
        return true;
    }
    if (r.profile->kind==Kind::Stance) {
        Id current{};
        if(!Read(r.object+ent::CFleet::fleet_stance,current)||r.arg>2)return r.reject("stance_unavailable");
        if(current==r.arg)return r.reject("stance_already_selected");
        return StanceTransition(r.object,r.arg,current)||r.reject("stance_unsupported_by_fleet_class");
    }
    if (r.profile->kind==Kind::Reinforce || r.profile->kind==Kind::Split) {
        Id members{};
        r.failure="fleet_template_unavailable";
        if (r.arg!=InvalidId || !Read(r.object+ent::CFleet::fleet_template,r.template_id)) return false;
        if (r.profile->kind==Kind::Split){
            if (!idle())return false;
            if (!Read(f.fleet+ent::CFleet::ships+12,members)||members<2)return r.reject("split_requires_multiple_ships");
        }
        r.dependent=Template(r);
        return r.dependent!=0;
    }
    if(r.arg==InvalidId)return r.reject("missing_action_argument");
    if(Edit(r.profile->kind)){
        // This command changes a template, never the fleet order queue.
        const bool add=r.profile->kind==Kind::AddOne;
        if(!design_template::Ready(r.base,r.country,r.fleet,r.arg,add,r.baseline,r.edit)){
            if(r.baseline.model==InvalidId)return r.reject("template_or_design_row_unavailable");
            if(r.edit.model!=InvalidId&&r.edit.model!=r.baseline.model)return r.reject("fleet_template_changed");
            if(r.edit.expected!=InvalidId&&r.edit.expected!=r.baseline.desired)return r.reject("template_desired_changed");
            if(!r.baseline.desired&&r.profile->kind==Kind::RemoveOne)return r.reject("design_absent_from_template");
            if(design_template::RemovesPaidRow(r.baseline,add,r.edit.amount)&&!design_template::RemovalProfile(r.base))
                return r.reject("template_native_cancellation_unverified");
            if(!design_template::Fits(r.baseline,add,r.edit.amount))return r.reject("template_amount_out_of_range");
            return r.reject("template_count_or_current_design_unavailable");
        }
        if(!design_template::QueuedItems(r.base,r.baseline,r.pending))return r.reject("template_queued_items_unverified");
        r.template_id=r.baseline.model;
        return true;
    }
    if(r.profile->kind==Kind::Upgrade&&r.edit.upgrade!=UpgradeMode::Idle){
        if(*combat)return r.reject("fleet_in_combat");
        if(!f.orders_readable||f.order_count!=f.orders.size()||f.order_count>fleet_native::QueueLimit)
            return r.reject("fleet_orders_unavailable");
        if(r.edit.upgrade==UpgradeMode::Append&&f.order_count>=fleet_native::QueueLimit)
            return r.reject("fleet_queue_full");
    }else if(!idle())return false;
    if (r.profile->kind==Kind::SplitShip) {
        if(f.in_ftl)return r.reject("fleet_in_ftl");
        Id members{};
        if(!Read(f.fleet+ent::CFleet::ships+12,members)||members<2)return r.reject("split_requires_multiple_ships");
        r.failure="ship_not_in_selected_military_fleet";
        r.dependent=SelectedShip(r);
        return r.dependent!=0;
    }
    if (r.profile->kind==Kind::Upgrade) {
        r.failure="owned_active_upgrade_queue_required";
        r.dependent=Queue(r);
        return r.dependent!=0;
    }
    return false;
}

struct Native {
    Address (*make)();
    bool (*check)(Address,void*);
    void (*run)(Address);
    Address (*destroy)(Address,unsigned);
    void (*insert)(Address,Id,const Id*,Id);
    Address (*new_order)(Id);
};
Native Functions(const Request& r) {
    const auto p=r.profile;
    return {reinterpret_cast<decltype(Native::make)>(r.base+p->spec.factory_rva),
        reinterpret_cast<decltype(Native::check)>(r.base+p->check),
        reinterpret_cast<decltype(Native::run)>(r.base+p->execute),
        reinterpret_cast<decltype(Native::destroy)>(r.base+p->destroy),
        reinterpret_cast<decltype(Native::insert)>(r.base+0x21D6C0),
        reinterpret_cast<decltype(Native::new_order)>(r.base+orderFactory)};
}

bool OrderMatches(const Request& r,Address order) noexcept {
    Id token{};
    std::uint16_t flags{};
    return order && Pointer(order)==r.base+OrderTable(r.profile->kind) &&
        Read(order+0x18,token) && token==OrderToken(r.profile->kind) &&
        Read(order+0x28,flags) && flags==0;
}
bool Queued(const Request& r,Address payload,Id expected) noexcept {
    if (!Safe(r) || !Own(r,r.object,r.fleet)) return false;
    Address active{};
    Id count{};
    if (!Read(r.object+0x2C8,active) || !active || !Read(r.object+0x2E4,count)) return false;
    const auto empty=Pointer(r.base+nullOrder);
    if (!empty) return false;
    if (active==empty) {
        if (count!=1) return false;
        active=Pointer(Pointer(r.object+0x2D8));
    } else if (count) return false;
    // B5F155 clones the private payload. Its destructor still belongs to
    // the wrapper, and only a distinct native order is receipt evidence.
    Id number{};
    return active!=payload && OrderMatches(r,active) &&
        Read(active+ent::CFleetOrder::order_id,number) && number==expected;
}

bool PayloadStable(const Request& r,Address cmd,Address order,Id& expected) noexcept {
    std::array<Id,3> fields{};
    if (Pointer(cmd)!=r.base+r.profile->spec.vtable_rva || !Read(cmd+0x20,fields) ||
        fields!=std::array<Id,3>{1,r.country,r.fleet} || Pointer(cmd+0x30)!=order ||
        !OrderMatches(r,order) || !Read(r.object+0x125C,expected)) return false;
    // D891AC..D891C2 skips the invalid sequence sentinel and writes the
    // original number into the clone before attempting to enqueue it.
    if (expected==InvalidId) expected=0;
    return true;
}

// Only initialize the fresh factory command. Never edit a live fleet, queue,
// ship, resource table or template. Merge's array is allocated by its own
// native CPdxArray insertion routine and released by the command destructor.
bool Fill(const Request& r,const Native& api,Address cmd) noexcept {
    auto first=reinterpret_cast<Id*>(cmd+0x20);
    if (Service(r.profile->kind)) {
        const auto empty=Pointer(r.base+nullOrder);
        if (!empty || first[0]!=2 || first[1]!=InvalidId || first[2]!=InvalidId ||
            Pointer(cmd+0x30)!=empty) return false;
        const auto order=api.new_order(OrderToken(r.profile->kind));
        if (!order || order==empty) return false;
        *reinterpret_cast<Address*>(cmd+0x30)=order; // B5EFE0 owns the order
        if (Pointer(order)!=r.base+OrderTable(r.profile->kind) || Pointer(order+8)!=empty) return false;
        // exclude_allied=false, home_base=false. The native resolver may
        // choose an eligible allied destination. No manual point movement.
        *reinterpret_cast<std::uint16_t*>(order+0x28)=0;
        first[0]=1; first[1]=r.country; first[2]=r.fleet;
        return OrderMatches(r,order);
    }
    if (*first!=InvalidId) return false;
    switch (r.profile->kind) {
    case Kind::AddOne: case Kind::RemoveOne:{
        // Factory DF4CE0 already initialized the implementation. Do the
        // same final field assignment and native recalculation as DF4D9F
        // through DF4DC2 without constructing over an existing instance.
        const bool add=r.profile->kind==Kind::AddOne;
        const auto impl=cmd+0x28;
        Id v{};
        if(Pointer(impl)!=r.base+sdk::vt::CShipDesignImplementation||
           Pointer(impl+8)||!Read(impl+0x530,v)||v!=InvalidId||
           !Read(impl+0x534,v)||v!=InvalidId||!Read(cmd+(add?0x568:0x564),v)||v!=1)return false;
        first[0]=r.template_id;
        if(add)*reinterpret_cast<Id*>(cmd+0x560)=r.country;
        *reinterpret_cast<std::uint8_t*>(cmd+(add?0x564:0x560))=1;
        // 1EE323D / 1EE3657 loop inside a single Execute. The serialized
        // count belongs to the new command, never to the live template.
        *reinterpret_cast<Id*>(cmd+(add?0x568:0x564))=r.edit.amount;
        *reinterpret_cast<Id*>(impl+0x52c)=r.baseline.stage;
        *reinterpret_cast<Id*>(impl+0x530)=r.arg;
        reinterpret_cast<void(*)(Address)>(r.base+0xDF1C90)(impl);
        if(!design_template::Match(r.base,cmd,r.country,r.baseline,add,r.edit.amount))return false;
        const auto model=Template(r);
        if(!model)return false;
        const auto index=reinterpret_cast<int(*)(Address,Address)>(r.base+0xF41770)(model+0x20,impl);
        if(!r.baseline.desired)return add&&index==-1;
        const auto entries=Pointer(model+ent::CFleetTemplate::fleet_template_design);
        const auto match=entries+0x560*Id(index)+ent::CFleetTemplateDesign::ship_design_implementation;
        return entries&&index>=0&&Id(index)<r.baseline.rows&&Read(match+0x530,v)&&v==r.arg&&
            Read(match+0x52c,v)&&v==r.baseline.stage;
    }
    case Kind::HomeBase:return home_base::Fill(r.base,cmd,r.country,r.arg,r.home);
    case Kind::Repair: case Kind::Return: return false;
    case Kind::Retreat: first[0]=r.fleet; break;
    case Kind::SplitShip: first[0]=r.arg; break;
    case Kind::Stance: first[0]=r.fleet; first[1]=r.arg; break;
    case Kind::Split: case Kind::Reinforce: first[0]=r.country; first[1]=r.template_id; break;
    case Kind::Upgrade:
        first[0]=r.country; first[1]=r.fleet; first[2]=r.arg;
        // B543BF conditionally clears the current and queued orders.
        // +2D controls insertion at the front; keep ordinary tail insertion.
        *reinterpret_cast<std::uint8_t*>(cmd+0x2c)=r.edit.upgrade==UpgradeMode::Replace?0:1;
        *reinterpret_cast<std::uint8_t*>(cmd+0x2d)=0;
        break;
    case Kind::Merge: {
        if (Pointer(cmd+0x28)!=r.base+0x24E8370 || Pointer(cmd+0x30) || Pointer(cmd+0x38)) return false;
        first[0]=r.country;
        api.insert(cmd+0x28,0,r.merge.fleets.data(),r.merge.count);
        Id count{};
        if (!Read(cmd+0x3c,count) || count!=r.merge.count || !Pointer(cmd+0x30)) return false;
        *reinterpret_cast<std::uint16_t*>(cmd+0x40)=r.merge.cancel?0x100:0;
        break;
    }
    }
    return true;
}

Result Invoke(const Request& r,const Native& api,bool submit,bool& valid,Address* detach=nullptr,void* rejection=nullptr) noexcept {
    valid=false;
    if (!Stable(r)) return Result::Unavailable;
    Address command{};
    auto status=Result::Unavailable;
    const auto table=r.base+r.profile->spec.vtable_rva;
    __try {
        command=api.make();
        if (command && Pointer(command)==table && Fill(r,api,command)) {
            const bool service=Service(r.profile->kind);
            const Address order=service?Pointer(command+0x30):0;
            Id expected{};
            if (!api.check(command,nullptr)){
                status=Result::Rejected;
                if(!submit&&rejection)api.check(command,rejection);
            }
            else if (Stable(r) && (!service || PayloadStable(r,command,order,expected))&&
                (r.profile->kind!=Kind::HomeBase||home_base::Match(r.base,command,r.country,r.arg,r.home))&&
                (!Edit(r.profile->kind)||design_template::Match(r.base,command,r.country,r.baseline,
                                                             r.profile->kind==Kind::AddOne,r.edit.amount))) {
                valid=true;
                if(r.paired&&detach&&!*detach){
                    *detach=command;command=0;status=Result::Submitted;
                }else if (submit&&!r.paired) {
                    status=Result::OutcomeUnknown;
                    api.run(command);
                    if (!service || Queued(r,order,expected)) status=Result::Submitted;
                    if(r.profile->kind==Kind::HomeBase&&(!Safe(r)||
                        !home_base::Applied(r.base,r.country,r.fleet,r.arg,r.home)))status=Result::OutcomeUnknown;
                    Id stance{};
                    if (r.profile->kind==Kind::Stance &&
                        (!Read(r.object+ent::CFleet::fleet_stance,stance) || stance!=r.arg))
                        status=Result::OutcomeUnknown;
                }
            }
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) { valid=false; }
    __try {
        if (command && Pointer(command)==table) api.destroy(command,1);
    } __except(EXCEPTION_EXECUTE_HANDLER) {
        valid=false;
        if (status==Result::Submitted) status=Result::OutcomeUnknown;
    }
    return status;
}

// CSplitFleetTemplateCommand::Execute B65162..B6519B only detaches
// *surplus* ships of a template design. IsValid alone will accept a fleet
// already matching its template and Execute then creates no new fleet.
// Use the same two read-only lookups, including growth/upgrade matching.
using CountDesign=int(*)(Address,Address,bool);
using FindDesign=int(*)(Address,Address);
bool Surplus(Address fleet,Address model,CountDesign count,FindDesign find) noexcept {
    const auto at=model+ent::CFleetTemplate::fleet_template_design;
    const auto entries=Pointer(at);
    Id n{};
    if(!fleet||!model||!entries||!Read(at+12,n)||!n||n>512)return false;
    __try {
        for(Id i=0;i<n;++i){
            const auto design=entries+0x560*i+ent::CFleetTemplateDesign::ship_design_implementation;
            const auto actual=count(fleet+0x318,design,true);
            const auto row=find(model+0x20,design);
            Id requested{};
            if(row<0||Id(row)>=n||actual<0||actual>65536||
               !Read(entries+0x560*Id(row)+ent::CFleetTemplateDesign::count,requested))return false;
            if(Id(actual)>requested)return Pointer(at)==entries;
        }
    } __except(EXCEPTION_EXECUTE_HANDLER) {return false;}
    return false;
}
bool CanApply(const Request& r) noexcept {
    if(r.profile->kind!=Kind::Split)return true;
    return Branch(r.base,0xB65162,0xD78C80)&&Branch(r.base,0xB65172,0xF41770)&&
        Surplus(r.object,r.dependent,reinterpret_cast<CountDesign>(r.base+0xD78C80),
            reinterpret_cast<FindDesign>(r.base+0xF41770))&&Stable(r);
}
Result Call(Address base,Address state,Id country,Id fleet,std::string_view action,
            Id argument,bool submit,bool& valid,nlohmann::json* diagnostic=nullptr,
            const fleet_merge::Selection* merge=nullptr,TemplateEdit edit={}) noexcept {
    valid=false;
    const auto p=Find(base,action);
    if (!p) return Result::Unavailable;
    Request r{base,state,Pointer(base+glob::g_CurrentInGameIdler),country,fleet,argument,p,GetCurrentThreadId()};
    if(merge)r.merge=*merge;
    r.edit=edit;
    std::uint8_t mp{};
    r.paired=!submit&&Read(r.idler+rt::CGameIdler_is_multiplayer,mp)&&mp==1;
    if (!Safe(r)) return Result::Unavailable;
    try {
        const bool ready=Prepare(r);
#ifdef M56_PRODUCTION
        if(diagnostic&&ready&&p->kind==Kind::Reinforce&&!submit){
            // The player's native command remains authoritative. An
            // incomplete informational census must not suppress it.
            try {(*diagnostic)["reinforcement"]=fleet_composition::Reinforcement(base,country,fleet,r.template_id);}
            catch(...){(*diagnostic)["reinforcement"]=nullptr;}
        }
#endif
        if(diagnostic&&p->kind==Kind::HomeBase&&r.home.model!=InvalidId){
            const auto prior=empire_settings::HomeStarbase(base,country,fleet,r.home.model);
            const auto port=fleet_composition::ref(prior);
            diagnostic->update({{"template_id",r.home.model},{"starbase_id",argument},{"home_starbase_id",port},
                {"previous_home_starbase_id",port},{"manual_template_before",r.home.manual!=0},
                {"manual_template_if_applied",r.home.manual!=0}});
            if(ready)(*diagnostic)["arguments"]={{"action",action},{"fleet_id",fleet},{"starbase_id",argument}};
        }
        if(diagnostic&&Edit(p->kind)&&r.baseline.model!=InvalidId){
            (*diagnostic).update({{"template_id",r.baseline.model},{"fleet_id",r.fleet},{"design_id",r.arg},{"stage_index",r.baseline.stage},
                {"desired_before",r.baseline.desired},{"amount",r.edit.amount},{"reinforcements_queued",r.baseline.queued}});
            if(r.baseline.pending!=InvalidId)(*diagnostic)["template_upgrade_design_id"]=r.baseline.pending;
            if(edit.expected!=InvalidId)(*diagnostic)["expected_desired"]=edit.expected;
            if(edit.model!=InvalidId)(*diagnostic)["expected_template_id"]=edit.model;
            if(ready)(*diagnostic)["desired_if_applied"]=p->kind==Kind::AddOne?
                r.baseline.desired+edit.amount:r.baseline.desired-edit.amount;
            if(ready)(*diagnostic)["arguments"]={{"action",action},{"fleet_id",fleet},{"design_id",argument},
                {"expected_template_id",r.baseline.model},{"expected_desired",r.baseline.desired},
                {"stage_index",r.baseline.stage},{"amount",edit.amount}};
#ifdef M56_PRODUCTION
            if(ready&&design_template::RemovesPaidRow(r.baseline,p->kind==Kind::AddOne,r.edit.amount)){
                const auto plan=design_cancellation::Before(base,country,fleet,r.baseline,r.pending);
                if(!plan){
                    diagnostic->update({{"reason","template_paid_queue_identity_unverified"},{"native_checked",false},
                        {"native_valid",nullptr},{"failure_stage","preflight"}});
                    return Result::Rejected;
                }
                design_cancellation::Describe(*plan,*diagnostic);
            }
#endif
        }
        if(!ready||!CanApply(r)){
            if(diagnostic){
                diagnostic->update({{"failure_stage","preflight"},{"native_checked",false},{"native_valid",nullptr},
                    {"reason",ready?"template_surplus_not_confirmed":r.failure}});
                if(ready&&p->kind==Kind::Split)diagnostic->update({{"alternative_action","split_ship"},{"required_argument","ship_id"}});
            }
            return Result::Rejected;
        }
        if(!diagnostic)return Invoke(r,Functions(r),submit,valid);
        design_reason::NativeText text(base);
        const auto status=Invoke(r,Functions(r),submit,valid,nullptr,text.output());
        if(valid)(*diagnostic)["native_checked"]=true;
        else if(status==Result::Rejected){
            diagnostic->update({{"failure_stage","native_validation"},{"native_checked",true},{"reason","military_command_rejected"}});
            text.report(*diagnostic);
        }else (*diagnostic)["reason"]="command_or_snapshot_changed";
        return status;
    } catch (...) { return Result::Unavailable; }
}
} // namespace

bool Available(Address base,std::string_view action) noexcept { return Find(base,action)!=nullptr; }
// CFleetUpgradeDesignCommand +28 names an actual construction queue.
// B546B4..B54722 resolves a live queue and its orbitable before validating
// any hull. An omitted queue asks for choices, never a guessed destination.
nlohmann::json UpgradeSites(Address b,Id country,const nlohmann::json& p){
    using J=nlohmann::json;
    if(!p.is_object()||p.value("action","")!="upgrade"||!p.contains("fleet_id"))return nullptr;
    const auto options=design_template::ParseEdit(p);
    if(!options)return nullptr;
    for(const auto& [key,value]:p.items()){
        if(key=="action"||key=="append_queue"||key=="replace_current")continue;
        if((key!="fleet_id"&&key!="starbase_id"&&key!="system_id"&&key!="offset"&&key!="limit")||
           !value.is_number_integer()||value<0||value>=InvalidId)return nullptr;
    }
    const auto fleet=p.at("fleet_id").get<Id>(),station=p.value("starbase_id",InvalidId),system=p.value("system_id",InvalidId);
    const auto offset=p.value("offset",0u),limit=p.value("limit",16u);
    if(!limit||limit>32||!authority::OwnFleet(b,country,fleet))return nullptr;
    const auto state=Pointer(b+glob::g_CurrentGameState);
    if(!state)return nullptr;
    bool complete{};
    const auto sites=starbase::Owned(b,country,station,complete,system);
    J rows=J::array();
    Id total{};
    for(const auto& s:sites){
        if(s.yard==InvalidId)continue;
        const auto q=Resolve(b,db::CConstructionQueue,rt::CConstructionQueue_id,s.yard);
        std::int32_t slots{};
        std::uint8_t disabled{};
        Id actor{},length{};
        if(!q||!Read(q+ent::CConstructionQueue::owner,actor)||actor!=country||
           !Read(q+ent::CConstructionQueue::simultaneous,slots)||slots<0||
           !Read(q+ent::CConstructionQueue::disabled,disabled)||disabled>1||
           !Read(q+ent::CConstructionQueue::items+rt::CPdxArray_count,length)||length>65536){
            complete=false;continue;
        }
        if(total++<offset||rows.size()>=limit)continue;
        J row={{"starbase_id",s.id},{"system_id",s.system},{"system_station_index",s.position},
               {"construction_queue_id",s.yard},{"queue_source",s.carrierQueue?"station_ship":"starbase_shipyard"},
               {"parallel_slots",slots},{"disabled",bool(disabled)},{"queue_length",length},{"fleet_id",fleet},
               {"action","upgrade"},{"native_valid",nullptr},{"native_checked",false}};
        const auto valid=Legal(b,state,country,fleet,"upgrade",s.yard,&row,*options);
        starbase::Queues checked;
        if(Pointer(b+glob::g_CurrentGameState)!=state||!authority::OwnFleet(b,country,fleet)||
           !starbase::EffectiveQueues(b,s.object,checked)||checked.ships!=s.yard||
           Resolve(b,db::CConstructionQueue,rt::CConstructionQueue_id,s.yard)!=q)return nullptr;
        if(row.value("native_checked",false)&&valid)row["native_valid"]=*valid;
        row["currently_available"]=valid?J(*valid):J(nullptr);
        if(valid.value_or(false)){
            row["arguments"]={{"action","upgrade"},{"fleet_id",fleet},{"construction_queue_id",s.yard}};
            if(options->upgrade==UpgradeMode::Replace)row["arguments"]["replace_current"]=true;
            if(options->upgrade==UpgradeMode::Append)row["arguments"]["append_queue"]=true;
        }
        rows.push_back(std::move(row));
    }
    const auto count=static_cast<Id>(rows.size());
    J result={{"action","upgrade"},{"country_id",country},{"fleet_id",fleet},{"upgrade_sites",true},
        {"offset",offset},{"next_offset",offset<total&&count<total-offset?J(offset+count):J(nullptr)},
        {"total_count",total},{"returned_count",count},{"complete",complete},{"rows",std::move(rows)}};
    if(!total)result["reason"]=complete?"no_matching_owned_shipyard":"shipyard_catalog_incomplete";
    return result;
}
std::optional<bool> Legal(Address base,Address state,Id country,Id fleet,std::string_view action,Id argument,
                          nlohmann::json* diagnostic,TemplateEdit edit) noexcept {
#ifdef M56_PRODUCTION
    if(action=="stance"&&m56::missions::observingStance(base))
        return m56::missions::stanceMenu(base,state,country,fleet,argument);
#endif
    bool valid{};
    const auto status=Call(base,state,country,fleet,action,argument,false,valid,diagnostic,nullptr,edit);
    if (valid || status==Result::Rejected) return valid;
    return {};
}
fleet_native::Result Execute(Address base,Address state,Id country,Id fleet,std::string_view action,Id argument,TemplateEdit edit) noexcept {
    bool valid{};
    return Call(base,state,country,fleet,action,argument,true,valid,nullptr,nullptr,edit);
}
std::optional<bool> LegalMerge(Address base,Address state,Id country,const fleet_merge::Selection& merge,
                               nlohmann::json* diagnostic) noexcept {
    bool valid{};
    const auto status=Call(base,state,country,merge.fleets[0],"merge",InvalidId,false,valid,diagnostic,&merge);
    return valid||status==Result::Rejected?std::optional<bool>(valid):std::nullopt;
}
fleet_native::Result ExecuteMerge(Address base,Address state,Id country,const fleet_merge::Selection& merge) noexcept {
    bool valid{};
    return Call(base,state,country,merge.fleets[0],"merge",InvalidId,true,valid,nullptr,&merge);
}
bool PreparePairedMerge(Address b,Id c,const fleet_merge::Selection& merge,Address& out) {
    auto p=Find(b,"merge");
    if(!p||out)return false;
    Request r{b,Pointer(b+glob::g_CurrentGameState),Pointer(b+glob::g_CurrentInGameIdler),c,merge.fleets[0],InvalidId,p,GetCurrentThreadId()};
    r.paired=true;
    r.merge=merge;
    bool valid{};
    return Safe(r)&&Prepare(r)&&Invoke(r,Functions(r),false,valid,&out)==Result::Submitted&&valid&&out;
}

bool PreparePairedEdit(Address b,Id c,Id fleet,std::string_view action,Id design,
                       TemplateEdit edit,Address& out,nlohmann::json& nativeArgs){
    auto p=Find(b,action);
    if(!p||!Edit(p->kind)||out)return false;
    Request r{b,Pointer(b+glob::g_CurrentGameState),Pointer(b+glob::g_CurrentInGameIdler),c,fleet,design,p,GetCurrentThreadId()};
    r.paired=true;
    r.edit=edit;
    bool valid{};
    if(!Safe(r)||!Prepare(r)||Invoke(r,Functions(r),false,valid,&out)!=Result::Submitted||!valid||!out)return false;
    nativeArgs={{"action",action},{"fleet_id",fleet},{"design_id",design},{"amount",r.edit.amount},
        {"expected_desired",r.baseline.desired},{"stage_index",r.baseline.stage},{"expected_template_id",r.baseline.model}};
    return true;
}
bool PreparePairedUpgrade(Address b,Id c,Id fleet,Id queue,UpgradeMode mode,Address& out){
    const auto p=Find(b,"upgrade");
    if(!p||out||queue==InvalidId)return false;
    Request r{b,Pointer(b+glob::g_CurrentGameState),Pointer(b+glob::g_CurrentInGameIdler),c,fleet,queue,p,GetCurrentThreadId()};
    r.paired=true;r.edit.upgrade=mode;
    bool valid{};
    return Safe(r)&&Prepare(r)&&CanApply(r)&&Invoke(r,Functions(r),false,valid,&out)==Result::Submitted&&valid&&out;
}
bool PreparePaired(Address b,Id c,Id fleet,std::string_view action,Id arg,Address& out){
    auto p=Find(b,action);
    if(!p||p->kind==Kind::Stance||Edit(p->kind)||out)return false;
    Request r{b,Pointer(b+glob::g_CurrentGameState),Pointer(b+glob::g_CurrentInGameIdler),c,fleet,arg,p,GetCurrentThreadId()};
    r.paired=true;
    bool valid{};
    return Safe(r)&&Prepare(r)&&CanApply(r)&&Invoke(r,Functions(r),false,valid,&out)==Result::Submitted&&valid&&out;
}
} // namespace ai_player::military
