// Included by government.cpp outside its anonymous namespace. Paired payloads
// retain the ordered final configuration, never UI strings or local addresses.
namespace empire_reforms::government {
namespace {
bool Keys(Ptr data,Id count,Json& out){
    if((count&&!data)||count>MaxCivics)return false;
    out=Json::array();
    std::set<std::string> unique;
    for(Id i=0;i<count;++i){
        auto key=engine::DefinitionKey(engine::Pointer(data+i*sizeof(Ptr)));
        if(key.empty()||key.size()>256||!unique.insert(key).second)return false;
        out.push_back(std::move(key));
    }
    return true;
}
bool State(Ptr image,Ptr country,Json& out){
    civic::Installed roster;
    if(!roster.open(country))return false;
    const auto authority=engine::Pointer(roster.gov+government_fields::authority);
    auto key=engine::DefinitionKey(authority);
    Json keys;
    if(key.empty()||key.size()>256||!Keys(roster.data,roster.count,keys))return false;
    out={{"authority_key",std::move(key)},{"civic_keys",std::move(keys)},
        {"government_type",Definition(roster.gov+government_fields::type)},
        {"cooldown",civic::Cooldown(image,country)}};
    return roster.same(country)&&engine::Pointer(roster.gov+government_fields::authority)==authority;
}
}

bool Decode(Ptr image,Id country,Ptr command,Json& canonical){
    namespace spec=sdk::cmd::change_government;
    Id actor{},count{},again{};
    if(!command||!civic::DraftProfile(image)||engine::Pointer(command)!=image+spec::kVtableRva||
       !engine::Read(command+spec::country,actor)||actor!=country||!engine::Read(command+0x44,count))return false;
    const auto authority=engine::Pointer(command+spec::government);
    const auto data=engine::Pointer(command+0x38);
    auto key=engine::DefinitionKey(authority);
    Json keys;
    if(key.empty()||key.size()>256||!Keys(data,count,keys)||engine::Pointer(command+spec::government)!=authority||
       engine::Pointer(command+0x38)!=data||!engine::Read(command+0x44,again)||again!=count)return false;
    canonical={{"action","reform_government_civics"},{"commit",true},
        {"authority_key",std::move(key)},{"civic_keys",std::move(keys)}};
    // Measure the same escaped representation as army_wire::Domestic.
    return canonical.dump(-1,' ',true).size()<=reform_limits::DraftBytes;
}

bool Prepare(Ptr image,Id country,const Json& request,Ptr& command,Json& canonical,Json& output){
    if(command||!request.contains("commit")||request.at("commit")!=true||
       request.value("action","")!="reform_government_civics")return false;
    auto args=request;
    args.erase("action");args.erase("commit");
    for(const auto& [key,value]:args.items())
        if(key!="add_civics"&&key!="remove_civics"&&key!="authority_key")return false;
    const auto actor=engine::Resolve(image,sdk::db::CCountry,sdk::rt::CCountry_id,country);
    if(!authority::Actor(image,country,actor))return false;
    civic::DraftOwner prepared{image};
    output=civic::Draft(image,actor,country,args,0,nullptr,&prepared.object);
    if(!prepared.object)return false;
    if(!Decode(image,country,prepared.object,canonical)||
       output.dump(-1,' ',true).size()>reform_limits::EvidenceBytes||
       canonical.at("authority_key")!=output.at("authority_requested")||
       canonical.at("civic_keys")!=output.at("civic_keys_requested")){
        output.update({{"status","unavailable_action"},{"reason","government_paired_payload_unconfirmed"}});
        return false;
    }
    output["cost_raw"]={{"unity",std::to_string(output.at("reform_cost_unity_raw").get<std::int64_t>())}};
    command=std::exchange(prepared.object,Ptr{});
    return true;
}

bool Capture(Ptr image,Id country,const Json& canonical,Witness& state){
    if(!State(image,state.actor,state.before)||!canonical.contains("authority_key")||!canonical.contains("civic_keys")||
       (canonical.at("authority_key")==state.before.at("authority_key")&&
        canonical.at("civic_keys")==state.before.at("civic_keys")))return false;
    std::int64_t price{};
    if(!civic::ReformCost(image,state.actor,&price))return false;
    state.before["price"]={{"unity",std::to_string(price)}};
    state.funds=charge::Read(image,state.world,country);
    return true;
}
bool Result(Ptr image,Id country,const Json& canonical,const Witness& state,Json& effect){
    Json after;
    const auto& before=state.before;
    if(!before.is_object()||!before.contains("price")||!State(image,state.actor,after)||
       after.at("authority_key")!=canonical.at("authority_key")||
       after.at("civic_keys")!=canonical.at("civic_keys"))return false;
    const auto paid=charge::Compare(state.funds,charge::Read(image,state.world,country),before.at("price"));
    effect.update({{"action","reform_government_civics"},{"government_configuration_confirmed",true},
        {"authority_before",before.at("authority_key")},{"authority_after",after.at("authority_key")},
        {"authority_changed",after.at("authority_key")!=before.at("authority_key")},
        {"government_type_before",before.at("government_type")},{"government_type_after",after.at("government_type")},
        {"civic_keys_before",before.at("civic_keys")},{"civic_keys_after",after.at("civic_keys")},
        {"reform_cooldown",before.at("cooldown")},{"reform_cooldown_after",after.at("cooldown")},
        {"cost_raw",before.at("price")},{"stockpile_delta_raw",paid.at("stockpile_delta_raw")},
        {"charge_matches_quote",paid.at("charge_matches_quote")},{"completed",true},
        {"completion_confirmed",true}});
    return true;
}
} // namespace empire_reforms::government
