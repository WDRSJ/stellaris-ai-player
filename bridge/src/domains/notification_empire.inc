void IdeologyEvents(const Frame& f,Source& out){
    const auto page=empire_choices::Attention(f.image,f.country);
    if(!page.is_object()||page.at("country_id")!=f.country||!page.value("available",false)||!page.at("rows").is_array())
        return out.unavailable("country_ideology_unavailable");
    if(!page.value("readback_complete",false))out.partial("country_ideology_incomplete");
    for(auto row:page.at("rows")){
        const auto type=row.at("type").get<std::string>();
        auto identity=std::to_string(row.at("ideology_id").get<Id>());
        if(row.contains("tenet_slot"))identity+="-"+std::to_string(row.at("tenet_slot").get<Id>());
        if(!row.contains("basis"))row["basis"]="active_country_ideology";
        out.add(f,type,identity,std::move(row));
    }
}

// AB5D47 / AB5DF5 / AB6F4A pass pre-existing game strings to 1C407C0,
// which returns an existing 16-bit id or FFFF. No flag is added. The
// membership comparison at 3B0280 uses the country's +1EC8 flag list.
int MarkedCountry(const Frame& f,Address literal) noexcept{
    try{return country_flag::Present(f.image,f.country,f.actor,engine::String(f.image+literal));}
    catch(...){return -1;}
}
int ShroudSituation(const Frame& f,Id* id) noexcept{
    if(Pointer(f.image+0x6BE590)!=0x83485720246C8948ULL)return -1;
    __try{
        if(reinterpret_cast<Id*(*)(Id*,Address)>(f.image+0x6BE590)(id,f.actor)!=id)return -1;
        return *id==Invalid?0:1;
    }__except(EXCEPTION_EXECUTE_HANDLER){return -1;}
}
void ShroudAccess(const Frame& f,Source& out){
    std::uint64_t features{};
    if(Pointer(f.image+0xAB5E40)!=0x74C084FF8FA43BE8ULL||
       Pointer(f.image+0xAB5DA5)!=0x49000002F8938B48ULL||
       !engine::Read(f.image+0x3350420,features))return out.unavailable("shroud_alert_profile_unavailable");
    const auto enabled=MarkedCountry(f,0x2A47BA8);
    if(enabled<0)return out.unavailable("shroud_access_flag_unavailable");
    if(!enabled)return;
    if(!(features&(1ull<<30))){
        const auto db=Pointer(f.image+0x3357AE8);
        const auto a=Pointer(db+0x2F8),b=Pointer(db+0x300);
        if(!db||!a||!b)return out.unavailable("shroud_modifier_profile_unavailable");
        const auto first=Predicate<0x7DA300,0x4500001EBC816348ULL>(f.image,f.actor,a);
        const auto second=Predicate<0x7DA300,0x4500001EBC816348ULL>(f.image,f.actor,b);
        if(first<0||second<0)return out.unavailable("shroud_modifiers_unavailable");
        if(!first&&!second)out.add(f,"can_enter_shroud","access",{{"basis","country_flag_without_shroud_cooldown"},
            {"native_alert_key","alert_can_enter_shroud"},{"review_method","get_pending_events"}});
        return;
    }
    const auto module=Pointer(f.actor+0x2F80);
    if(!module||Pointer(module+0x10)!=f.actor||Pointer(Pointer(module)+0x10)!=f.image+0x6B86F0||
       Pointer(Pointer(module)+0x88)!=f.image+0x1C9600)return out.unavailable("country_shroud_module_unavailable");
    const auto ready=Predicate<0x6BC810,0x57565510245C8948ULL>(f.image,module,Address{});
    if(ready<0)return out.unavailable("shroud_delve_predicate_unavailable");
    if(!ready)return;
    Id id=Invalid;
    const auto status=ShroudSituation(f,&id);
    if(status<0)return out.unavailable("shroud_situation_unknown");
    if(status){
        const auto situation=engine::Resolve(f.image,sdk::db::CSituation,rt::CSituation_id,id);
        if(!situation||!At(situation+ent::CSituation::country,f.country))
            return out.unavailable("shroud_situation_owner_unconfirmed");
        if(At(situation+ent::CSituation::killed,std::uint8_t{}))return;
    }
    out.add(f,"can_delve_shroud","delve",{{"basis","country_shroud_module_ready_without_active_delve"},
        {"native_alert_key","alert_can_delve_shroud"},{"review_method","get_government"},{"empire_choices","shroud"}});
}

void Discoveries(const Frame& f,Source& out){
    const auto reward=Pointer(f.image+0xAB6F95)==0xB60F44FF8F92E6E8ULL?MarkedCountry(f,0x2A47D88):-1;
    if(reward<0)out.partial("formless_reward_flag_unknown");
    if(reward==1)out.add(f,"formless_reward_available","reward",{{"basis","native_country_reward_flag"},
        {"native_alert_key","alert_formless_reward_available"},{"review_method","get_pending_events"}});
    for(const bool astral:{true,false}){
        const auto menu=discoveries::Menu(f.image,f.country,astral);
        if(!menu.is_object()||!menu.value("available",false)||!menu.contains("rows")||!menu.at("rows").is_array()||
           (menu.contains("country_id")&&menu.at("country_id")!=f.country)){
            out.partial(astral?"astral_actions_unknown":"artifact_actions_unknown");continue;
        }
        if(!menu.value("readback_complete",false))out.partial("discovery_menu_incomplete");
        for(const auto& entry:menu.at("rows")){
            const auto key=entry.value("action_key","");
            const bool targeting=entry.value("requires_system",false);
            const auto field=targeting?"can_start_targeting":"native_valid";
            if(!entry.contains(field)||!entry.at(field).is_boolean()){
                out.partial("discovery_action_state_unknown");continue;
            }
            if(entry.at(field)!=true)continue;
            // Bind arbitrary MOD keys using the game's definition index.
            // Only already visible, validated entries may reach this point.
            const auto id=entry.value("source_offset",Invalid);
            if(id==Invalid||key.empty()){out.partial("discovery_definition_unverified");continue;}
            Json row={{"action_key",key},{"basis",targeting?"native_targeting_available":"native_activation_available"},
                {"requires_system",targeting},{"review_method","get_government"},
                {"discoveries",astral?"astral_actions":"artifact_actions"}};
            if(astral)row["native_alert_key"]="alert_astral_action_available";
            out.add(f,astral?"astral_action_available":"artifact_action_available",std::to_string(id),std::move(row));
        }
    }
}
