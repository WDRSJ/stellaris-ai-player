// AB4952..AB4AB1 uses the carrier's owner, excludes colonies that still
// have a colonising species and compares fixed point values against the
// loaded define. This also preserves thresholds supplied by a mod.
void Stability(const Frame& f,Source& out){
    constexpr Address threshold=0x3397A60;
    std::int64_t cutoff{};
    if(Pointer(f.image+0xAB4A70)!=0x48028E2FE9058B48ULL||
       Pointer(f.image+0xAB4A77)!=0x7D00001138833948ULL||
       !engine::Read(f.image+threshold,cutoff))return out.unavailable("stability_threshold_unavailable");
    const auto at=f.actor+ent::CCountry::owned_planets;
    const auto list=Array(at);
    const auto owned=construction::OwnedColonies(f.image,f.country);
    if(!list||!owned.readable||owned.entries.size()!=list->count)return out.unavailable("colony_roster_unavailable");
    for(const auto& row:owned.entries){
        const auto& p=row.target;
        Id forming{};
        if(!row.reason.empty()||p.country!=f.actor||!p.colony||
           !engine::Read(p.colony+ent::CColony::colonizing_species,forming)){
            out.partial("colony_identity_unavailable");continue;
        }
        if(forming!=Invalid){
            if(!engine::Resolve(f.image,sdk::db::CSpecies,rt::CSpecies_id,forming))
                out.partial("colonization_in_progress_unconfirmed");
            continue;
        }
        std::int64_t value{};
        if(!engine::Read(p.colony+ent::CColony::stability,value)){out.partial("colony_stability_unreadable");continue;}
        if(value>=cutoff)continue;
        Id fleet{};
        const bool owner=p.planet?At(p.planet+ent::CPlanet::owner,f.country):
            p.ship&&engine::Read(p.ship+ent::CShip::fleet,fleet)&&authority::OwnFleet(f.image,f.country,fleet);
        if(!owner){out.partial("colony_carrier_owner_unconfirmed");continue;}
        if(p.owned_slot>=list->count||!At(list->data+sizeof(Id)*p.owned_slot,p.colony_id)||
           !At(p.colony+rt::CColony_id,p.colony_id)||!At(p.carrier+ent::CColonyCarrier::colony,p.colony_id))
            return out.unavailable("colony_changed_during_read");
        Json fact={{"colony_id",p.colony_id},{"planet_id",p.planet_id},{"carrier_id",p.carrier_id},
            {"carrier_type",p.ship?"ship":"planet"},{"stability_raw",std::to_string(value)},
            {"threshold_raw",std::to_string(cutoff)},{"basis","owned_colony_below_loaded_stability_threshold"},
            {"native_alert_key","alert_low_stability"},{"review_method","get_colonies"}};
        if(p.ship)fact["ship_id"]=p.carrier_id;
        out.add(f,"low_stability",std::to_string(p.colony_id),std::move(fact));
    }
    if(Array(at)!=list||!At(f.image+threshold,cutoff))out.unavailable("colony_roster_or_threshold_changed");
}

// The 4.6.2 slot 28h calls F8BC70 on CColony+1100. Its loop only needs
// the first hit. Apply its two read-only predicates to each validated
// group so the player can open the affected group, including on a ship.
int Decline(Address image,Address growth,Address group,std::int64_t* raw) noexcept{
    if(Pointer(image+0xF8DC80)!=0x74894808245C8948ULL||
       Pointer(image+0xF8D740)!=0x4C894820245C8948ULL)return -1;
    __try{
        const auto eligible=reinterpret_cast<bool(*)(Address,Address,bool)>(image+0xF8DC80);
        const auto amount=reinterpret_cast<std::int64_t*(*)(Address,std::int64_t*,Address,Address)>(image+0xF8D740);
        if(!eligible(growth,group,true))return 0;
        if(amount(growth,raw,group,0)!=raw)return -1;
        // F8BD09..F8BD22 divides signed fixed-point by 100000 before
        // testing for a positive integer. Zero and tiny fractions do not
        // cause the game to raise the warning.
        return *raw/100000>0?1:0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}

void PopulationWarnings(const Frame& f,Source& out){
    namespace group=ent::CPopGroup;
    const auto address=f.actor+ent::CCountry::owned_planets;
    const auto list=Array(address);
    const auto owned=construction::OwnedColonies(f.image,f.country);
    if(!list||!owned.readable||owned.entries.size()!=list->count)return out.unavailable("colony_roster_unavailable");
    const auto rules=Pointer(f.image+0x3357A00);
    const bool population=Pointer(f.image+0xAB67B1)==0xE8000011008B8D48ULL&&
        Pointer(f.image+0xAB67B8)==0x74C084004D54B3E8ULL&&
        Pointer(f.image+0xF8BC70)==0x6C894810245C8948ULL;
    const bool necrophage=rules&&Pointer(f.image+0xAB6C64)==0xE8028A0D950D8B48ULL&&
        Pointer(f.image+0xAB6C6B)==0x74C084FFB80580E8ULL;
    if(!necrophage&&!population)return out.unavailable("population_warning_profile_unavailable");
    if(!necrophage||!population)out.partial("population_warning_profile_incomplete");
    for(const auto& entry:owned.entries){
        const auto& p=entry.target;
        Id fleet{};
        if(!entry.reason.empty()||p.country!=f.actor||!p.colony||!p.carrier||p.owned_slot>=list->count||
           !At(list->data+sizeof(Id)*p.owned_slot,p.colony_id)||!At(p.carrier+ent::CColonyCarrier::colony,p.colony_id)||
           !(p.planet?At(p.planet+ent::CPlanet::owner,f.country):
             p.ship&&engine::Read(p.ship+ent::CShip::fleet,fleet)&&authority::OwnFleet(f.image,f.country,fleet))){
            out.partial("population_colony_identity_unavailable");continue;
        }
        const auto forming=Predicate<0xEE4160,0x4802476079158B48ULL>(f.image,p.colony);
        if(forming<0){out.partial("colonization_state_unverified");continue;}
        if(forming)continue;
        const auto key=std::to_string(p.colony_id);
        Json colony={{"colony_id",p.colony_id},{"planet_id",p.planet_id},{"carrier_id",p.carrier_id},
            {"carrier_type",p.ship?"ship":"planet"},{"review_method","get_planets"}};
        if(p.ship)colony["ship_id"]=p.carrier_id;
        // AB6C61..AB6C82 uses the loaded game rule 57h in colony scope,
        // including any MOD definition. No species or job keys are guessed.
        if(necrophage){
            const auto warning=Predicate<0x6371F0,0x74894808245C8948ULL>(f.image,rules,p.colony);
            if(warning<0)out.partial("necrophage_rule_unavailable");
            else if(warning){
                auto row=colony;
                row.update({{"native_alert_key","alert_necrophage_low_pops"},{"basis","owned_colony_necrophage_rule"}});
                out.add(f,"necrophage_low_pops",key,std::move(row));
            }
        }
        if(!population)continue;
        const auto at=p.colony+ent::CColony::pop_groups;
        const auto groups=Array(at,false,16384);
        const auto growth=p.colony+0x1100;
        if(!groups||!At(growth,p.colony)){out.partial("colony_growth_state_unavailable");continue;}
        for(Id i=0;i<groups->count;++i){
            const auto slot=groups->data+sizeof(Id)*i;
            Id id{},species{};
            std::uint16_t flags{};
            if(!engine::Read(slot,id)||id==Invalid){out.partial("decline_group_unavailable");continue;}
            const auto g=engine::Resolve(f.image,sdk::db::CPopGroup,rt::CPopGroup_id,id);
            if(!g||!At(g+group::planet,p.colony_id)||!engine::Read(g+0x188,flags)||(flags&1)||
               !engine::Read(g+group::key+ent::SPopGroupKey::species,species)||species==Invalid){
                out.partial("decline_group_identity_unavailable");continue;
            }
            std::int64_t amount{};
            const auto state=Decline(f.image,growth,g,&amount);
            if(state<0){out.partial("decline_amount_unavailable");continue;}
            if(!state)continue;
            if(!At(slot,id)||!At(g+rt::CPopGroup_id,id)||!At(g+group::planet,p.colony_id)||
               !At(g+group::key+ent::SPopGroupKey::species,species))return out.unavailable("decline_group_changed");
            auto row=colony;
            row.update({{"pop_group_id",id},{"species_id",species},{"decline_raw",std::to_string(amount)},
                {"native_alert_key","alert_declining_pops"},{"basis","owned_population_group_native_decline"}});
            out.add(f,"declining_pops",key+"-"+std::to_string(id),std::move(row));
        }
        if(Array(at,false,16384)!=groups||!At(p.colony+rt::CColony_id,p.colony_id)||
           !At(list->data+sizeof(Id)*p.owned_slot,p.colony_id))return out.unavailable("population_roster_changed");
    }
    if(Array(address)!=list||!At(f.image+0x3357A00,rules))out.unavailable("population_sources_changed");
}

// AB73B1..AB74E9 scans controlled colonies, even during an occupation.
// The alert predicate uses CPlanet's carrier vtable, not a ship's. The
// attacking country's private fleet references never enter the response.
int FaunaAttacker(Address b,Address carrier) noexcept{
    if(!carrier||Pointer(carrier)!=b+0x25D0DE8||Pointer(b+0x25D1010)!=b+0xF261A0||
       Pointer(b+0x25D1020)!=b+0xF26260||Pointer(b+0xF261A0)!=0x83485708245C8948ULL||
       Pointer(b+0xF26260)!=0x894820EC83485740ULL)return -1;
    __try{
        if(!reinterpret_cast<bool(*)(Address,bool)>(b+0xF261A0)(carrier,false))return 0;
        const auto attacker=reinterpret_cast<Address(*)(Address)>(b+0xF26260)(carrier);
        if(!attacker||attacker==Pointer(b+0x3358118))return -1;
        const auto type=Pointer(attacker+ent::CCountry::type);
        Id flags{};
        if(!type||!engine::Read(type+0x80,flags))return -1;
        return (flags&(1u<<12))?1:0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
void Fauna(const Frame& f,Source& out){
    if(Pointer(f.image+0xAB7484)!=0xC0840000022890FFULL||
       Pointer(f.image+0xAB7494)!=0x8B480000023890FFULL||
       Pointer(f.image+0xAB74A1)!=0xC14800000080818BULL)return out.unavailable("fauna_profile_unavailable");
    const auto at=f.actor+ent::CCountry::controlled_colonies;
    const auto list=Array(at);
    if(!list)return out.unavailable("controlled_colony_roster_unavailable");
    for(Id i=0;i<list->count;++i){
        const auto slot=list->data+sizeof(Id)*i;
        Id id{},planet{};
        std::uint8_t tag{};
        if(!engine::Read(slot,id)||id==Invalid){out.partial("controlled_colony_unknown");continue;}
        const auto colony=engine::Resolve(f.image,sdk::db::CColony,rt::CColony_id,id);
        if(!colony||!engine::Read(colony+ent::CColony::carrier,planet)||
           !engine::Read(colony+ent::CColony::carrier+4,tag)||tag>1){
            out.partial("controlled_carrier_unknown");continue;
        }
        if(tag)continue;
        const auto object=engine::Resolve(f.image,sdk::db::CPlanet,rt::CPlanet_id,planet);
        Id owner{},controller{};
        if(!object||!At(object+ent::CPlanet::colony,id)||
           !engine::Read(object+ent::CPlanet::controller,controller)||!engine::Read(object+ent::CPlanet::owner,owner)||
           (controller!=f.country&&(controller!=Invalid||owner!=f.country))){
            out.partial("controlled_planet_unverified");continue;
        }
        const auto carrier=object+0x20;
        if(!Array(carrier+0x530,true,16384)){out.partial("bombardment_roster_unavailable");continue;}
        const auto state=FaunaAttacker(f.image,carrier);
        if(state<0){out.partial("bombardment_attacker_unknown");continue;}
        if(!state)continue;
        if(!At(slot,id)||!At(colony+ent::CColony::carrier,planet)||!At(object+ent::CPlanet::controller,controller)||
           !At(object+ent::CPlanet::colony,id)||!At(object+ent::CPlanet::owner,owner))
            return out.unavailable("controlled_colony_changed");
        Json row={{"planet_id",planet},{"native_alert_key","alert_space_fauna_bombardment"},
            {"basis","native_fauna_bombarding_controlled_planet"},{"review_method","get_planets"}};
        if(owner==f.country)row["colony_id"]=id;
        out.add(f,"space_fauna_bombardment",std::to_string(id),std::move(row));
    }
    if(Array(at)!=list)out.unavailable("controlled_colony_roster_changed");
}

// 14DC1ED selects the *detector's* dedicated list only for cases 3 and 5.
// The localized alert promises "at least one". Disclose the two presence
// bits, never names, exact counts, routes, strength, or locations.
void Detected(const Frame& f,Source& out){
    const auto at=f.actor+0x3188;
    const auto list=Array(at,false,16384);
    if(!list||Pointer(f.image+0x14DC1F7)!=0x4900003188888D4DULL||
       Pointer(f.image+0x14DC2EE)!=0xEB0400001078BB83ULL||
       Pointer(f.image+0x14DC2F7)!=0x7400000012E0BB80ULL||
       Pointer(f.image+0x14DC30D)!=0x740400001078BB83ULL)
        return out.unavailable("detected_fleets_profile_unavailable");
    bool visible=false,missing=false;
    for(Id i=0;i<list->count;++i){
        const auto slot=list->data+sizeof(Id)*i;
        Id id{},flags{},reason{};
        std::uint8_t forced{};
        if(!engine::Read(slot,id)||id==Invalid){out.partial("detection_record_unknown");continue;}
        const auto fleet=engine::Resolve(f.image,sdk::db::CFleet,rt::CFleet_id,id);
        if(!fleet||!engine::Read(fleet+ent::TFleetFlags::mia,flags)||
           !engine::Read(fleet+0x12E0,forced)||forced>1||
           ((flags&0x20)&&!engine::Read(fleet+ent::CFleet::mia_type,reason))){
            out.partial("detected_fleet_state_unknown");continue;
        }
        if(!At(slot,id)||!At(fleet+rt::CFleet_id,id))return out.unavailable("detection_changed");
        if((flags&0x20)&&reason==4)missing=true;
        else if(forced)visible=true;
    }
    if(Array(at,false,16384)!=list)return out.unavailable("detected_fleet_roster_changed");
    for(const bool mia:{true,false}){
        if(!(mia?missing:visible))continue;
        out.add(f,"decloaked_by_us",mia?"missing":"detected",
            {{"basis","own_detection_array_alert"},{"missing_in_action",mia},
             {"native_alert_key",mia?"alert_mia_forced_to_decloak_by_us":"alert_forced_to_decloak_by_us"}});
    }
}

// AB4DAF..AB52AC, active species on owned colonies only. The banner
// always includes its primary group. It suppresses the entire secondary
// group when one applicable species has no trait points or picks left.
// A04D90 is the typed wrapper of the same A04E20 calculation.
int SpeciesRoom(Address image,Address actor,Address species,int* points,int* picks) noexcept{
    if(Pointer(image+sdk::fn::NSpeciesModification_HasFreeSpeciesTraitPoints)!=0x83485708245C8948ULL||
       Pointer(image+sdk::fn::NSpeciesModification_CalcFreeTraitPoints)!=0x6C894810245C8948ULL)return -1;
    __try{
        using Fn=bool(*)(Address,Address,int*,int*);
        return reinterpret_cast<Fn>(image+sdk::fn::NSpeciesModification_HasFreeSpeciesTraitPoints)(
            actor,species,points,picks)?1:0;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
void SpeciesModifications(const Frame& f,Source& out){
    if(Pointer(f.image+0xAB5141)!=0x74C084FFF4F53AE8ULL||
       Pointer(f.image+0xAB517A)!=0x0FC084FFF4E6F1E8ULL||
       Pointer(f.image+0xAB51D7)!=0x74C084FFA4CE04E8ULL||
       Pointer(f.image+0xAB522D)!=0x48BD83FFF4FBEEE8ULL)
        return out.unavailable("species_alert_profile_unavailable");
    species_scope::Census roster;
    if(!roster.read(f.image,f.country,Invalid,false))
        return out.unavailable("species_census_unavailable");
    bool secondary=roster.populationComplete;
    if(!secondary)out.partial("species_census_incomplete");
    std::vector<std::pair<Id,Json>> conditional;
    const auto unknown=[&](){secondary=false;out.partial("species_alert_predicate_unknown");};
    for(const auto& [id,count]:roster.totals){
        if(!count)continue;
        const auto species=engine::Resolve(f.image,sdk::db::CSpecies,rt::CSpecies_id,id);
        const auto cls=species?Pointer(species+0x18):0;
        if(!cls||!Array(species+0x1B8,false,16384)){unknown();continue;}
        const auto direct=Predicate<0xA04680,0x57565508245C8948ULL>(f.image,f.actor,species,Address{});
        if(direct<0){unknown();continue;}
        if(!direct){
            // A03870 receives an explicit false byte and null explanation.
            const auto eligible=Predicate<0xA03870,0x6C894810245C8948ULL>(f.image,f.actor,species,Address{},Address{});
            if(eligible<0){unknown();continue;}
            if(!eligible)continue;
            const auto blocked=Predicate<0xA04D00,0x6C894808245C8948ULL>(f.image,f.actor,cls);
            if(blocked<0){unknown();continue;}
            if(blocked)continue;
        }
        Json row={{"species_id",id},{"basis","native_owned_species_selection"},
            {"review_method","get_species"},{"native_alert_key","alert_can_modify_species"},
            {"modification",true},{"selection_group",direct?"primary":"conditional"}};
        int points{},picks{};
        const auto budget=SpeciesRoom(f.image,f.actor,species,&points,&picks);
        if(budget>=0)row.update({{"free_trait_points",points},{"free_trait_picks",picks}});
        else row["trait_budget_available"]=false;
        if(!At(species+rt::CSpecies_id,id)||!At(species+0x18,cls))return out.unavailable("species_reference_changed");
        if(direct)out.add(f,"can_modify_species",std::to_string(id),std::move(row));
        else if(secondary){
            const auto applies=Predicate<0x501FE0,0x74894808245C8948ULL>(f.image,species,f.actor,Address{});
            if(applies<0||(applies&&budget<0)){unknown();continue;}
            if(applies&&!budget)secondary=false;
            else conditional.emplace_back(id,std::move(row));
        }
    }
    if(secondary)for(auto& [id,row]:conditional)
        out.add(f,"can_modify_species",std::to_string(id),std::move(row));
}

// AB52E1..AB53D6 groups active land battles by colony. Check both the
// delegated roster and the combat's participant lists through ReadManifest.
// No opposing army id is exposed, even on a confirmed foreign landing.
void LandBattles(const Frame& f,Source& out){
    const auto at=f.actor+ent::CCountry::owned_armies;
    const auto list=Array(at);
    if(!list)return out.unavailable("army_roster_unavailable");
    std::set<Id> candidates;
    for(Id i=0;i<list->count;++i){
        Id id{},combat{};
        if(!engine::Read(list->data+sizeof(Id)*i,id)||id==Invalid){out.partial("army_id_unavailable");continue;}
        const auto army=engine::Resolve(f.image,sdk::db::CArmy,rt::CArmy_id,id);
        if(!army||!At(army+ent::CArmy::owner,f.country)||!engine::Read(army+ent::CArmy::ground_combat,combat)){
            out.partial("army_combat_unavailable");continue;
        }
        if(combat!=Invalid)candidates.insert(id);
    }
    if(Array(at)!=list)return out.unavailable("army_roster_changed");
    if(candidates.empty())return;
    const auto roster=armies::ReadManifest(f.image,f.country,candidates);
    if(!roster||!roster->absent.empty())return out.unavailable("combat_roster_changed");
    if(!roster->unverified.empty())out.partial("army_combat_membership_unconfirmed");
    struct Battle { Id army{},combat{},colony{},planet{},count{}; bool attacking{}; };
    std::map<Id,Battle> active;
    for(const auto& [army,p]:roster->located){
        if(p.combat==Invalid||p.colony==Invalid)return out.unavailable("combat_changed_during_read");
        auto& battle=active[p.combat];
        if(!battle.count)battle={army,p.combat,p.colony,p.planet,0,p.attacker};
        else if(battle.colony!=p.colony||battle.attacking!=p.attacker||battle.planet!=p.planet)
            return out.unavailable("combat_position_conflict");
        ++battle.count;
    }
    for(const auto& [id,battle]:active){
        out.add(f,"army_combat",std::to_string(id),{{"ground_combat_id",id},{"army_id",battle.army},
            {"owned_armies_observed",battle.count},{"colony_id",battle.colony},
            {"planet_id",battle.planet==Invalid?Json(nullptr):Json(battle.planet)},
            {"combat_side",battle.attacking?"attacker":"defender"},{"basis","owned_army_active_in_ground_combat"},
            {"native_alert_key","alert_army_combat"},{"review_method","get_armies"}});
    }
}

void Threats(const Frame& f,Source& out){
    const auto observation=military::Observe(f.image,f.country);
    if(!observation)return out.unavailable("military_system_observation_unavailable");
    if(!observation->intel_complete)out.partial("hostile_intel_incomplete");
    if(!observation->combat_complete)out.partial("combat_positions_incomplete");
    std::set<Id> active(observation->threatened_owned_systems.begin(),observation->threatened_owned_systems.end());
    std::set<Id> reports(observation->hostile_systems.begin(),observation->hostile_systems.end());
    for(const auto id:active)out.add(f,"domestic_space_combat",std::to_string(id),{{"system_id",id},
        {"basis","own_military_fleet_engaged_in_owned_system"},{"review_method","get_fleets"}});
    // The country intel record can outlive a contact. Never turn a sighting
    // into a claim that the hostile fleet is still present.
    for(const auto id:reports)if(!active.contains(id))out.add(f,"hostile_report",std::to_string(id),{{"system_id",id},
        {"may_be_stale",true},{"basis","country_hostile_intel"},{"review_method","get_fleets"}});
}

std::optional<bool> Member(Address roster,Id id){
    const auto list=Array(roster);
    if(!list)return {};
    bool found=false;
    for(Id i=0;i<list->count;++i){
        Id value{};
        if(!engine::Read(list->data+sizeof(Id)*i,value))return {};
        if(value==id){found=true;break;}
    }
    if(Array(roster)!=list)return {};
    return found;
}

// AB6EFE..AB6F16 passes mask 0xB to F65E10. Country membership in
// both lists is required (E7CF2C and F65F9B). AC88C7 accepts status 2.
// No local-human fallback, foreign event or unobserved rift is returned.
void AstralRifts(const Frame& f,Source& out){
    namespace rift=ent::CAstralRift;
    if(Pointer(f.image+0xAB6EFE)!=0x4800000750898B48ULL||
       Pointer(f.image+0xAB6F05)!=0x4100000A90C18148ULL||
       Pointer(f.image+0xAB6F0C)!=0x8D48C68B4D0BB141ULL||
       Pointer(f.image+0xF65E1E)!=0x4100000098B18B4CULL||
       Pointer(f.image+0xE7CF2C)!=0x3300000524836348ULL||
       Pointer(f.image+0xF65F9B)!=0x330000053C876348ULL||
       Pointer(f.image+0xAC88C7)!=0x750200000410B880ULL)return out.unavailable("astral_rift_profile_unavailable");
    const auto systems=Pointer(f.game+0x750);
    if(!systems)return out.unavailable("astral_rift_manager_unavailable");
    const auto roster=systems+0xA90+0x98;
    const auto list=Array(roster,true);
    if(!list)return out.unavailable("astral_rift_roster_unavailable");
    for(Id i=0;i<list->count;++i){
        const auto slot=list->data+sizeof(Id)*i;
        Id id{},explorer{};
        if(!engine::Read(slot,id)||id==Invalid){out.partial("astral_rift_id_unreadable");continue;}
        const auto object=engine::Resolve(f.image,sdk::db::CAstralRift,rt::CAstralRift_id,id);
        if(!object||!engine::Read(object+rift::explorer,explorer)){out.partial("astral_rift_explorer_unknown");continue;}
        if(explorer!=Invalid&&explorer!=f.country)continue;
        const auto visible=Member(object+rift::interactable_by,f.country);
        if(!visible){out.partial("astral_rift_visibility_unknown");continue;}
        if(!*visible)continue;
        const auto allowed=Member(object+rift::explorable_by,f.country);
        if(!allowed){out.partial("astral_rift_exploration_unknown");continue;}
        if(!*allowed)continue;
        std::uint8_t killed{},status{};
        if(!engine::Read(object+rift::killed,killed)||killed>1||!engine::Read(object+rift::status,status)){
            out.partial("astral_rift_status_unknown");continue;
        }
        if(killed||status!=2)continue;
        Json fact={{"astral_rift_id",id},{"rift_status_raw",status},{"native_alert_key","alert_astral_rift_event"},
            {"basis","visible_explorable_rift_pending_event"},{"review_method","get_star_systems"}};
        Id system{},fleet{},leader{};
        if(engine::Read(object+rift::coordinate+ent::CCelestialCoordinate::origin,system)&&system!=Invalid)
            fact["system_id"]=system;
        if(explorer==f.country){
            fact["review_method"]="get_situations";
            fact["review_parameters"]={{"astral_rifts",true},{"astral_rift_id",id}};
            if(engine::Read(object+rift::explorer_fleet,fleet)&&fleet!=Invalid&&authority::OwnFleet(f.image,f.country,fleet))
                fact["fleet_id"]=fleet;
            if(engine::Read(object+rift::leader,leader)&&leader!=Invalid){
                const auto person=engine::Resolve(f.image,sdk::db::CLeader,rt::CLeader_id,leader);
                if(person&&At(person+ent::CLeader::country,f.country))fact["leader_id"]=leader;
            }
            std::int32_t clues{},difficulty{};
            if(engine::Read(object+rift::clues,clues))fact["clues"]=clues;
            if(engine::Read(object+rift::difficulty,difficulty))fact["difficulty"]=difficulty;
        }
        if(!At(slot,id)||!At(object+rt::CAstralRift_id,id)||!At(object+rift::status,status)||
           !At(object+rift::explorer,explorer)||Member(object+rift::interactable_by,f.country)!=true||
           Member(object+rift::explorable_by,f.country)!=true)return out.unavailable("astral_rift_changed_during_read");
        out.add(f,"astral_rift_event",std::to_string(id),std::move(fact));
    }
    if(!At(f.game+0x750,systems)||Array(roster,true)!=list)out.unavailable("astral_rift_roster_changed");
}
