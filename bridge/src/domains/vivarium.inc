// 4.6.2 Grand Archive. B9CA7D validates only a global critter ref.
// Membership in the actor's actual vivarium is independently required:
// B9CB80 -> 87E7FE -> 345B10 removes that ref from the +58 array before
// granting any rewards. Storage exhibits and living fauna are separate.
namespace live_archive {
namespace critter=sdk::ent::CVivariumCritter;
static_assert(cmd::cull_vivarium_critter::country==0x20&&cmd::cull_vivarium_critter::vivarium_critter==0x24&&
    sdk::db::CVivariumCritter==0x335A140&&sdk::rt::CVivariumCritter_id==0x10&&
    critter::ship_design_implementation==0x20&&critter::rarity==0x18);
struct Roster {
    Ptr actor{},module{},data{};
    std::vector<Id> ids;
    bool stable(Ptr base,Id country) const {
        Id n{};
        return authority::Actor(base,country,actor)&&archiveModule(base,actor)==module&&
            Pointer(module+0x60)==data&&Read(module+0x6C,n)&&n==ids.size();
    }
    bool open(Ptr base,Id country) {
        actor=engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country);
        if(!authority::Actor(base,country,actor)||!(module=archiveModule(base,actor))||
           Pointer(base+0xB9CB80)!=0xCCCCCCFFCE1C4BE9ULL||Pointer(base+0x87E7FE)!=0xA8958D4858C18348ULL||
           Pointer(base+0x345B10)!=0x14418B08245C8948ULL)return false;
        Id n{};
        data=Pointer(module+0x60);
        if(!Read(module+0x6C,n)||n>65536||(n&&!data))return false;
        ids.resize(n);
        for(Id i=0;i<n;++i)if(!Read(data+sizeof(Id)*i,ids[i]))return false;
        return stable(base,country);
    }
    Ptr resolve(Ptr base,Id id) const {
        if(id==InvalidId)return 0;
        return engine::Resolve(base,sdk::db::CVivariumCritter,sdk::rt::CVivariumCritter_id,id);
    }
};
// 87E00D..87E020 compares these two integer results. Capacity can be
// overcommitted and critters do not necessarily occupy one unit each.
bool Capacity(Ptr base,Ptr module,int& maxUnits,int& used) noexcept {
    if(Pointer(base+0x87E00D)!=0x89D88BFFFFF80EE8ULL||Pointer(base+0x87E01B)!=0x0FD83BFFFFF780E8ULL||
       Pointer(base+0x87D820)!=0x57565518245C8948ULL||Pointer(base+0x87D7A0)!=0x74894808245C8948ULL)return false;
    __try{
        maxUnits=reinterpret_cast<int(*)(Ptr,void*)>(base+0x87D820)(module,nullptr);
        used=reinterpret_cast<int(*)(Ptr)>(base+0x87D7A0)(module);
        return maxUnits>=0&&used>=0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void Summary(Ptr base,const Roster& roster,J& out){
    int maxUnits{},used{};
    out["vivarium_available"]=true;
    out["vivarium_count"]=roster.ids.size();
    if(Capacity(base,roster.module,maxUnits,used)){
        out["vivarium_capacity"]=maxUnits;
        out["vivarium_used"]=used;
    }
}
// 87F0B8..87F0FB and A117A0 select the same stage, falling back to
// stage zero. 2A0370 resolves the implementation's design at +530.
struct Animal {
    Ptr hull{},shipCategory{},rewardDefinition{};
    Id design{},stage{};
    Byte rarity{};
    bool load(Ptr base,Ptr object){
        const auto impl=object+critter::ship_design_implementation;
        if(!object||Pointer(impl)!=base+sdk::vt::CShipDesignImplementation||
           Pointer(Pointer(impl)+0x10)!=base+0x2A0370||
           !Read(object+critter::rarity,rarity)||!Read(impl+0x52C,stage)||
           !Read(impl+sdk::rt::CShipDesignImplementation_design,design))return false;
        const auto model=engine::Resolve(base,sdk::db::CShipDesign,sdk::rt::CShipDesign_id,design);
        Id n{};
        if(!model||!Read(model+0x2C,n)||!n||n>65536)return false;
        const auto parts=Pointer(model+0x20);
        if(stage>=n)stage=0;
        if(!parts||!(hull=Pointer(parts+0x110ull*stage+8)))return false;
        // 87E1A8 indexes the per-category culling switch. 87F0F4
        // reads a separate definition on the same hull for resources.
        if(Pointer(base+0x87E1A8)==0x4800000090888B48ULL)shipCategory=Pointer(hull+0x90);
        rewardDefinition=Pointer(hull+0xF70);
        return true;
    }
    // E44E10 is the same country/rarity quote as in 87F010. Manual cull
    // supplies 1.0 at 87E859. Never call the payout or genetic unlock code.
    bool measure(Ptr base,Ptr actor,Table& table) const noexcept {
        if(!rewardDefinition||Pointer(base+0x87F0FB)!=0x958D48005C5D10E8ULL||
           Pointer(base+0xE44E10)!=0x6C894810245C8948ULL||Pointer(base+0x87F13C)!=0x068B4800062C2FE8ULL)return false;
        __try{
            reinterpret_cast<void(*)(Ptr,Table*,Ptr,Byte)>(base+0xE44E10)(rewardDefinition,&table,actor,rarity);
            return true;
        }__except(EXCEPTION_EXECUTE_HANDLER){return false;}
    }
    J reward(Ptr base,Id c,Ptr actor) const {
        diplomatic_terms::Registry resources;
        if(!resources.Open(base))return nullptr;
        return ReadTable(base,c,actor,resources,[&](Table& table){return measure(base,actor,table);});
    }
    void describe(J& row) const {
        row.update({{"rarity_raw",rarity},{"design_id",design},{"stage_index",stage},
                    {"hull_key",engine::DefinitionKey(hull)}});
        std::int64_t units{};
        if(Read(hull+0x6A8,units)&&units>=0)row["capacity_units"]=units/100000+(units%100000!=0);
    }
};
bool Before(Ptr base,Id c,State& s,bool witness){
    Roster roster;
    if(!roster.open(base,c)||std::count(roster.ids.begin(),roster.ids.end(),s.target)!=1)return false;
    const auto object=roster.resolve(base,s.target);
    if(!object)return false;
    if(witness){
        Animal animal;
        if(animal.load(base,object))s.quote=animal.reward(base,c,roster.actor);
        s.balances=charge::Read(base,Pointer(base+sdk::glob::g_CurrentGameState),c);
        s.type=roster.module;
        s.remaining=std::move(roster.ids);
        std::erase(s.remaining,s.target);
        std::ranges::sort(s.remaining);
    }
    return true;
}
bool Removed(Ptr base,Id c,const State& s,J& out){
    Roster after;
    if(!after.open(base,c)||after.module!=s.type||after.ids.size()!=s.remaining.size())return false;
    // Native removal may compact the roster. Compare full references,
    // retaining multiplicity without depending on UI order.
    std::ranges::sort(after.ids);
    if(after.ids!=s.remaining)return false;
    out.update({{"critter_removed",true},{"previous_vivarium_count",s.remaining.size()+1},
                {"vivarium_count",after.ids.size()}});
    return true;
}
} // namespace live_archive
