// The UI may hide a banner while the corresponding panel is open. Derive
// the underlying condition on C. Never call the local GUI or its dismissals.
void Traditions(const Frame& f,Source& out){
    constexpr auto database=sdk::glob::TGameDatabase_CTraditionTypeDatabase_pInstance;
    const auto db=Pointer(f.image+database);
    const auto list=db?Array(db+0x50):std::nullopt;
    if(!list||!list->count||Pointer(f.image+0xAB5BE2)!=0xD8B60FFFD6CD49E8ULL)
        return out.unavailable("tradition_database_unavailable");
    // AB5BD4..AB5BE7 passes the live tradition array. 822930 tests
    // prerequisites and affordability before returning one boolean.
    const auto unlock=Predicate<0x822930,0x6C894810245C8948ULL>(f.image,f.actor,db+0x50);
    if(unlock<0)out.partial("tradition_readiness_unavailable");
    if(unlock>0)out.add(f,"tradition_available","country",{{"basis","native_tradition_unlock_condition"},
        {"native_alert_key","alert_unlock_tradition"},{"review_method","get_traditions"}});
    const auto slots=tradition_quote::Slots(f.image,f.actor);
    if(!slots.is_object())out.partial("ascension_slot_count_unavailable");
    else if(slots.at("open")>0)out.add(f,"ascension_slot","country",{{"ascension_slots",slots},
        {"open_slots",slots.at("open")},{"basis","native_unused_ascension_slots"},
        {"native_alert_key","alert_unlock_ascension_perk"},{"review_method","get_traditions"}});
    if(Pointer(f.image+database)!=db||Array(db+0x50)!=list)out.unavailable("tradition_database_changed");
}

// AB5C4A..AB5D21. The UI checks *installed* civics in condition mode
// zero. Prospective reform and remove checks use different predicates.
int CivicBudget(Address image,Address actor) noexcept{
    constexpr auto fn=sdk::fn::CCountry_CalcTotalCivicPoints;
    if(Pointer(image+fn)!=0x450000368C818B44ULL)return -1;
    __try{return reinterpret_cast<int(*)(Address)>(image+fn)(actor);}
    __except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
bool CivicFlags(Address image,Address actor,const Address* definitions,Id count,std::uint8_t* active) noexcept{
    namespace fn=sdk::fn;
    constexpr auto make=fn::SEthicGovernmentConfiguration_ctor_country,drop=fn::SEthicGovernmentConfiguration_dtor;
    constexpr auto check=fn::CGovernmentCivicType_IsPossible;
    if(Pointer(image+0xAB5CD9)!=0x75C084FFAE8042E8ULL||Pointer(image+make)!=0x8B4C20EC83485340ULL||
       Pointer(image+drop)!=0x83485708245C8948ULL||Pointer(image+check)!=0x56415618246C8948ULL)return false;
    alignas(16) std::byte configuration[0x100]{};
    bool made=false,ok=false;
    __try{
        reinterpret_cast<Address(*)(void*,Address)>(image+make)(configuration,actor);
        made=true;
        using Check=bool(*)(Address,const void*,std::uint16_t,Address,void*);
        for(Id i=0;i<count;++i)active[i]=reinterpret_cast<Check>(image+check)(definitions[i],configuration,0,actor,nullptr);
        ok=true;
    }__except(EXCEPTION_EXECUTE_HANDLER){ok=false;}
    if(made){
        __try{reinterpret_cast<void(*)(void*)>(image+drop)(configuration);}
        __except(EXCEPTION_EXECUTE_HANDLER){ok=false;}
    }
    return ok;
}
void Civics(const Frame& f,Source& out){
    const auto gov=Pointer(f.actor+ent::CCountry::government);
    if(!gov||!At(gov+8,f.actor))return out.unavailable("government_owner_unconfirmed");
    const auto list=Array(gov+0x20,false,4096);
    if(!list)return out.unavailable("civic_roster_unavailable");
    const auto budget=CivicBudget(f.image,f.actor);
    std::int64_t used{};
    std::vector<Address> definitions;
    std::vector<std::uint8_t> active(list->count);
    std::set<Address> seen;
    for(Id index=0;index<list->count;++index){
        const auto civic=Pointer(list->data+index*sizeof(Address));
        std::int32_t points{};
        if(!civic||!seen.insert(civic).second||!engine::Read(civic+0x80,points))
            return out.unavailable("installed_civic_unverified");
        used+=points;
        definitions.push_back(civic);
    }
    if(budget<0)out.partial("civic_points_unavailable");
    else if(used<budget)out.add(f,"civic_points","country",{{"points_used",used},{"points_total",budget},
        {"points_remaining",budget-used},{"basis","native_civic_points_unspent"},
        {"native_alert_key","alert_can_upgrade_government"},{"review_method","get_government"}});
    if(list->count&&!CivicFlags(f.image,f.actor,definitions.data(),list->count,active.data()))
        out.partial("installed_civic_conditions_unavailable");
    else for(Id index=0;index<list->count;++index){
        const auto civic=definitions[index];
        if(!At(list->data+index*sizeof(Address),civic))return out.unavailable("installed_civics_changed");
        if(active[index])continue;
        const auto key=engine::DefinitionKey(civic);
        Id id{};
        if(key.empty()||!engine::Read(civic+8,id)||id==Invalid){out.partial("installed_civic_key_unknown");continue;}
        out.add(f,"inactive_civic",std::to_string(id),{{"civic_key",key},{"basis","installed_civic_condition_failed"},
            {"native_alert_key","alert_inactive_civics"},{"review_method","get_government"}});
    }
    if(Array(gov+0x20,false,4096)!=list||!At(f.actor+ent::CCountry::government,gov)||!At(gov+8,f.actor))
        out.unavailable("government_changed_during_read");
}

void Council(const Frame& f,Source& out){
    namespace office=ent::CCouncilPosition;
    namespace government=ent::CGovernment;
    const auto gov=Pointer(f.actor+ent::CCountry::government);
    if(!gov||!At(gov+8,f.actor))return out.unavailable("council_owner_unconfirmed");
    // AB6A76..AB6A89 counts unfilled civic slots, whereas 82CC20
    // traverses actual council position references looking for a vacancy.
    Id unlocked{},occupied{};
    if(Pointer(f.image+0xAB6A83)!=0x367D000000A48139ULL||
       !engine::Read(gov+government::unlocked_civic_council_slots,unlocked)||unlocked>4096||
       !engine::Read(gov+0xA4,occupied)||occupied>4096)out.partial("civic_council_slots_unavailable");
    else if(unlocked>occupied)out.add(f,"council_slot","country",{{"open_slots",unlocked-occupied},
        {"unlocked_slots",unlocked},{"assigned_slots",occupied},{"basis","unfilled_civic_council_slots"},
        {"native_alert_key","alert_available_council_position"},{"review_method","get_government"}});
    const auto at=gov+government::council_positions;
    const auto positions=Array(at,true,4096);
    if(!positions)out.partial("council_positions_unavailable");
    else for(Id i=0;i<positions->count;++i){
        Id id{},leader{};
        const auto slot=positions->data+sizeof(Id)*i;
        if(!engine::Read(slot,id)||id==Invalid){out.partial("council_position_id_unreadable");continue;}
        const auto seat=engine::Resolve(f.image,sdk::db::CCouncilPosition,rt::CCouncilPosition_id,id);
        if(!seat||!At(seat+office::country,f.country)||!engine::Read(seat+office::leader,leader)){
            out.partial("council_position_unconfirmed");continue;
        }
        if(leader!=Invalid){
            if(!engine::Resolve(f.image,sdk::db::CLeader,rt::CLeader_id,leader))out.partial("council_holder_unresolved");
            continue;
        }
        const auto key=engine::DefinitionKey(Pointer(seat+office::type));
        if(!At(slot,id)||!At(seat+office::country,f.country)||!At(seat+office::leader,leader))
            return out.unavailable("council_position_changed");
        out.add(f,"council_vacancy",std::to_string(id),{{"position_id",id},{"position_key",key},
            {"basis","country_council_position_has_no_leader"},{"native_alert_key","alert_open_council_position"},
            {"review_method","get_government"}});
    }
    const auto agenda=Pointer(gov+government::council_agenda);
    const auto none=Pointer(f.image+0x3358230);
    if(!agenda||!none)out.partial("council_agenda_unavailable");
    else if(agenda==none){
        const auto allowed=Predicate<0x804CD0,0x74894808245C8948ULL>(f.image,f.actor);
        if(allowed<0)out.partial("agenda_availability_unknown");
        if(allowed>0)out.add(f,"council_agenda_available","country",{{"basis","no_agenda_and_native_selection_available"},
            {"native_alert_key","alert_available_council_agenda"},{"review_method","get_government"}});
    }else{
        const auto ready=Predicate<0x6F7CD0,0x8B4820EC83485340ULL>(f.image,gov);
        if(ready<0)out.partial("agenda_readiness_unknown");
        if(ready>0){
            Id id{};
            std::int64_t progress{};
            const auto key=engine::DefinitionKey(agenda);
            if(key.empty()||!engine::Read(agenda+8,id)||id==Invalid||
               !engine::Read(gov+government::council_agenda_progress,progress))out.partial("active_agenda_identity_unknown");
            else out.add(f,"council_agenda_ready",std::to_string(id),{{"agenda_key",key},
                {"progress_raw",std::to_string(progress)},{"basis","native_agenda_progress_reached_cost"},
                {"native_alert_key","alert_council_agenda_ready_for_activation"},{"review_method","get_government"}});
        }
    }
    Address election{};
    if(Pointer(f.image+0xAB7607)!=0x4100001DC0AE394DULL||!engine::Read(f.actor+0x1DC0,election))
        out.partial("election_status_unavailable");
    else if(election)out.add(f,"election","country",{{"basis","native_election_present"},
        {"native_alert_key","alert_election"},{"review_method","get_government"}});
    if(Array(at,true,4096)!=positions||!At(f.actor+ent::CCountry::government,gov)||!At(gov+8,f.actor)||
       !At(gov+government::council_agenda,agenda))out.unavailable("council_changed_during_read");
}

// 82C850 checks the country cooldown first. 82BE10 then verifies that
// exact relic with no output string. Never activate it from a read.
void Relics(const Frame& f,Source& out){
    const auto at=f.actor+rt::CCountry_relics;
    const auto list=Array(at,false,4096);
    if(!list||Pointer(f.image+0xAB61F9)!=0xB60F44FFD76652E8ULL)return out.unavailable("relic_roster_unavailable");
    if(!list->count)return;
    const auto cooldown=Predicate<0x82BD10,0x8B4820EC83485340ULL>(f.image,f.actor);
    if(cooldown<0)return out.unavailable("relic_cooldown_unknown");
    if(cooldown)return;
    for(Id i=0;i<list->count;++i){
        const auto slot=list->data+sizeof(Address)*i;
        const auto relic=Pointer(slot);
        if(!relic){out.partial("relic_definition_unavailable");continue;}
        const auto usable=Predicate<0x82BE10,0x565355182444894CULL>(f.image,f.actor,relic,Address{});
        if(usable<0){out.partial("relic_activation_unknown");continue;}
        if(!usable)continue;
        Id id{};
        const auto key=engine::DefinitionKey(relic);
        if(key.empty()||!engine::Read(relic+8,id)||id==Invalid){out.partial("relic_identity_unknown");continue;}
        if(!At(slot,relic))return out.unavailable("relic_changed_during_read");
        out.add(f,"relic_available",std::to_string(id),{{"relic_key",key},{"basis","owned_relic_native_ready"},
            {"native_alert_key","alert_activate_relic"},{"review_method","get_government"}});
    }
    if(Array(at,false,4096)!=list)out.unavailable("relic_roster_changed");
}

// AB61CB..AB61E3. This active market predicate checks the authoritative
// monthly trades. It does not post an order or register an observer.
void MonthlyTrade(const Frame& f,Source& out){
    const auto market=Pointer(f.game+ent::CGameState::market);
    if(!market||Pointer(f.image+0xAB61DC)!=0x41C084FFF574CFE8ULL)
        return out.unavailable("monthly_trade_profile_unavailable");
    const auto at=market+ent::CMarket::monthly_trades;
    const auto list=Array(at,true);
    if(!list)return out.unavailable("monthly_trade_roster_unavailable");
    Id owned{};
    for(Id i=0;i<list->count;++i){
        Id actor{};
        if(!engine::Read(list->data+i*0x30+0x1C,actor))return out.unavailable("monthly_trade_owner_unknown");
        if(actor==f.country)++owned;
    }
    if(!owned)return;
    const auto affordable=Predicate<0xA0D6B0,0x6C894808245C8948ULL>(f.image,market,f.actor);
    if(affordable<0)return out.unavailable("monthly_trade_affordability_unknown");
    if(!affordable)out.add(f,"monthly_trade_unaffordable","country",{{"monthly_trade_count",owned},
        {"basis","native_monthly_trade_affordability_failed"},{"native_alert_key","alert_cannot_afford_monthly_trade"},
        {"review_method","get_economy"},{"market",true}});
    if(Array(at,true)!=list||!At(f.game+ent::CGameState::market,market))out.unavailable("monthly_orders_changed");
}

// AB7617..AB7735 queries seven cached static modifier definitions. The
// serialized flag list is separate. 7DA300 compares timed modifiers only.
void Cycles(const Frame& f,Source& out){
    constexpr std::array names{"fortune","omens","growth","prosperity","conflict","harmony","knowledge"};
    constexpr auto database=sdk::glob::TGameDatabase_CStaticModifierDatabase_pInstance;
    const auto db=Pointer(f.image+database);
    const auto at=f.actor+0x1EB0;
    const auto effects=Array(at,true);
    if(!effects||!db||Pointer(f.image+0xAB7623)!=0x4900000420928B48ULL||
       Pointer(f.image+0xAB7719)!=0x4900000450928B48ULL||Pointer(f.image+0x7DA300)!=0x4500001EBC816348ULL)
        return out.unavailable("cycle_modifier_profile_unavailable");
    std::set<Address> running;
    for(Id index=0;index<effects->count;++index){
        const auto effect=Pointer(effects->data+index*0x28+8);
        if(effect)running.insert(effect);
        else out.partial("country_modifier_unavailable");
    }
    for(std::size_t n=0;n<names.size();++n){
        const auto def=Pointer(db+0x420+n*sizeof(Address));
        if(!def||!running.contains(def))continue;
        const auto key=engine::DefinitionKey(def);
        if(key.empty()){out.partial("cycle_modifier_key_unknown");continue;}
        out.add(f,"cycle",names[n],{{"cycle",names[n]},{"modifier_key",key},
            {"native_alert_key",std::string("alert_cycle_of_")+names[n]},
            {"basis","country_has_native_cycle_modifier"},{"review_method","get_status"}});
    }
    if(!At(f.image+database,db)||Array(at,true)!=effects)out.unavailable("country_modifiers_changed");
}

int CouncilElectionClock(Address image,Address community) noexcept{
    if(Pointer(image+0xAB6476)!=0x7EC085FFC22355E8ULL||Pointer(image+0x6D87D0)!=0xB98350EC83485340ULL)
        return INT32_MIN;
    __try{return reinterpret_cast<int(*)(Address)>(image+0x6D87D0)(community);}
    __except(EXCEPTION_EXECUTE_HANDLER){return INT32_MIN;}
}
void Community(const Frame& f,Source& out){
    namespace community=ent::CGalacticCommunity;
    const auto at=f.game+ent::CGameState::galactic_community;
    const auto assembly=Pointer(at);
    if(!assembly||Pointer(f.image+0x6D42A0)!=0x4500000194816348ULL)return out.unavailable("community_unavailable");
    const auto member=Member(assembly+community::members,f.country);
    if(!member)return out.unavailable("community_membership_unconfirmed");
    if(!*member)return;
    Id rules{};
    if(!engine::Read(f.actor+0x2F30,rules))out.partial("community_breach_state_unknown");
    else if(rules&0x10)out.add(f,"community_breach","country",{{"native_alert_key","alert_in_breach"},
        {"basis","member_with_active_breach_flag"},{"review_method","get_diplomacy"},{"resolutions",true}});
    const auto clock=CouncilElectionClock(f.image,assembly);
    int notice{};
    if(clock==INT32_MIN||!engine::Read(f.image+0x335AA34,notice))out.partial("council_election_clock_unknown");
    else if(clock>0&&clock<notice)out.add(f,"council_election","community",{{"election_clock_raw",clock},
        {"notice_threshold_raw",notice},{"native_alert_key","alert_council_election"},
        {"basis","member_with_election_clock_inside_native_notice_period"},{"review_method","get_diplomacy"},
        {"resolutions",true}});
    if(!At(at,assembly)||Member(assembly+community::members,f.country)!=true)
        out.unavailable("community_membership_changed");
}

bool FederationRate(Address image,Address federation,Address progression,bool experience,std::int64_t* rate) noexcept{
    const auto rva=experience?0xB3C880:0xB3CF90;
    const auto bytes=experience?0x74894810245C8948ULL:0x4C8948182444894CULL;
    if(Pointer(image+rva)!=bytes||Pointer(image+0xAB7B60)!=0x28394C00084D1BE8ULL||
       Pointer(image+0xAB7B86)!=0x28394C00085405E8ULL)return false;
    using Rate=std::int64_t*(*)(Address,std::int64_t*,Address,void*);
    __try{return reinterpret_cast<Rate>(image+rva)(progression,rate,federation+0x160,nullptr)==rate;}
    __except(EXCEPTION_EXECUTE_HANDLER){return false;}
}
void Federation(const Frame& f,Source& out){
    namespace federation=ent::CFederation;
    const auto at=f.actor+ent::CCountry::federation;
    Id id{};
    if(!engine::Read(at,id))return out.unavailable("federation_identity_unknown");
    if(id==Invalid)return;
    const auto object=engine::Resolve(f.image,sdk::db::CFederation,rt::CFederation_id,id);
    if(!object||Member(object+federation::members,f.country)!=true)
        return out.unavailable("federation_membership_unconfirmed");
    const auto progress=Pointer(object+federation::federation_progression);
    if(!progress)return out.unavailable("federation_progress_unavailable");
    auto report=[&](const char* type,Json data){
        data.update({{"federation_id",id},{"review_method","get_diplomacy"},{"diplomatic_view","federation"},
            {"basis","current_federation_progression"},{"native_alert_key",std::string("alert_")+type}});
        out.add(f,type,std::to_string(id),std::move(data));
    };
    std::int32_t down{};
    if(Pointer(f.image+0xAB644A)!=0x44000002B8A83944ULL||!engine::Read(progress+0x2B8,down))
        out.partial("federation_level_change_unknown");
    else if(down)report("federation_losing_level",{{"level_change_clock_raw",down}});
    std::int64_t xp{},change{};
    if(!FederationRate(f.image,object,progress,true,&xp))out.partial("federation_xp_rate_unknown");
    else if(xp<0)report("federation_losing_xp",{{"xp_change_raw",std::to_string(xp)}});
    else if(!FederationRate(f.image,object,progress,false,&change))out.partial("cohesion_change_unknown");
    else if(change<0){
        std::int64_t current{},a{},b{};
        // AB7B94..AB7C4F multiplies these two loaded fixed-point values.
        // Outside its direct-product range omit the derived threshold.
        constexpr std::int64_t bound=3037000499LL;
        if(!engine::Read(progress+ent::CFederationProgression::cohesion,current)||
           !engine::Read(f.image+0x3397638,a)||!engine::Read(f.image+0x33970E0,b)||
           a < -bound||a>bound||b < -bound||b>bound)out.partial("cohesion_threshold_unknown");
        else if(current<a*b/100000)report("federation_low_cohesion",{{"cohesion_raw",std::to_string(current)},
            {"cohesion_change_raw",std::to_string(change)},{"threshold_raw",std::to_string(a*b/100000)}});
    }
    if(!At(at,id)||!At(object+federation::federation_progression,progress)||
       Member(object+federation::members,f.country)!=true)out.unavailable("federation_changed_during_read");
}
