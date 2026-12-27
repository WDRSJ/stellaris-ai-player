// The player's own observation post can expose a pre-FTL contact before
// diplomatic communication. This narrow exception never makes an empire
// a general diplomatic, war, intel or trade target.
namespace ai_player::diplomatic_preftl {
namespace {
namespace ent=sdk::ent;
using engine::Resolve;
using engine::InvalidId;
struct Homeworld {
    Ptr other{},colony{},body{};
    Id target{InvalidId},capital{InvalidId},planet{InvalidId},system{InvalidId};
    Id observation{InvalidId},waystation{InvalidId};
    bool contacted{};
    bool Stable(Ptr b)const noexcept{
        return other&&colony&&body&&diplomacy::relations::Country(b,target)==other&&
            Is(other+nation::capital,capital)&&Resolve(b,sdk::db::CColony,sdk::rt::CColony_id,capital)==colony&&
            Is(colony+ent::CColony::carrier,planet)&&Is(colony+ent::CColony::carrier+4,std::uint8_t{})&&
            Resolve(b,sdk::db::CPlanet,sdk::rt::CPlanet_id,planet)==body&&Is(body+ent::CPlanet::colony,capital)&&
            Is(body+ent::CPlanet::owner,target)&&Is(body+ent::CPlanet::coordinate+ent::CCelestialCoordinate::origin,system);
    }
    bool Open(Ptr b,Id actor,Id who,bool known){
        if(who==actor||who==InvalidId)return false;
        target=who;contacted=known;other=diplomacy::relations::Country(b,target);
        if(!other||!Read(other+nation::capital,capital)||capital==InvalidId||
           !(colony=Resolve(b,sdk::db::CColony,sdk::rt::CColony_id,capital))||
           !Read(colony+ent::CColony::carrier,planet)||planet==InvalidId||
           !Is(colony+ent::CColony::carrier+4,std::uint8_t{})||
           !(body=Resolve(b,sdk::db::CPlanet,sdk::rt::CPlanet_id,planet))||
           !Read(body+ent::CPlanet::coordinate+ent::CCelestialCoordinate::origin,system)||
           system==InvalidId||!Stable(b))return false;
        if(engine::DefinitionKey(Pointer(other+nation::type))!="primitive")return false;
        Id station{};
        if(!Read(body+ent::CPlanet::shipclass_orbital_station,station))return false;
        bool occupied=false;
        if(station!=InvalidId){
            const auto fleet=Resolve(b,sdk::db::CFleet,sdk::rt::CFleet_id,station);
            Id owner{};
            std::uint8_t cls{};
            if(!fleet||!Read(fleet+ent::CFleet::ship_class,cls)||!Read(fleet+0x44C,owner))return false;
            occupied=space::OrbitalClass(b,cls)=="shipclass_observation_station";
            if(occupied&&owner==actor&&Is(body+ent::CPlanet::shipclass_orbital_station,station))observation=station;
        }
        // observation_owner_is_actor in First Contact also permits the
        // observer's own waystation when there is no observation outpost.
        if(!occupied){
            const auto chart=space::ReadSurveyState(b,actor,system);
            if(chart.known&&chart.readable){
                auto owned=special_entity::Find(b,chart,"waystation_megastructure");
                if(owned&&*owned!=InvalidId&&chart.SurveyGoal(planet))waystation=*owned;
            }
        }
        if(observation==InvalidId&&waystation==InvalidId&&
           (!known||space::VisibleBodySystem(b,actor,planet)!=system))return false;
        return Is(body+ent::CPlanet::shipclass_orbital_station,station)&&Stable(b);
    }
    J Describe(Ptr b,Id actor)const{
        auto text=engine::PersistentName(b,other+nation::name);
        auto planetName=engine::PersistentName(b,body+ent::CPlanet::name);
        auto klass=engine::DefinitionKey(Pointer(body+ent::CPlanet::planet_class));
        J row={{"target_country_id",target},{"pre_ftl_country_id",target},{"communications_established",contacted},
            {"name",text.empty()?J(nullptr):J(text)},{"planet_id",planet},{"system_id",system},
            {"planet_name",planetName.empty()?J(nullptr):J(planetName)},{"planet_class",klass.empty()?J(nullptr):J(klass)},
            {"pre_ftl_pacts",nullptr},{"pre_ftl_age",nullptr},{"homeworld_visible",true},
            {"action_query",{{"target_country_id",target}}},{"review_method","get_star_systems"},
            {"review_arguments",{{"system_id",system}}}};
        if(observation!=InvalidId){
            row["observation_fleet_id"]=observation;
            observation_mission::Describe(b,actor,observation,row);
        }
        if(waystation!=InvalidId)row["waystation_id"]=waystation;
        dt::Registry ages;
        const auto era=Pointer(other+nation::preftl_age);
        Id index{};
        if(era&&ages.Open(b,sdk::glob::TGameDatabase_CPreFTLTechAgesTypeDatabase_pInstance)&&
           Read(era+8,index)&&ages.At(index)==era&&ages.Stable()){
            const auto age=ages.Name(index);
            if(!age.empty()){
                row["pre_ftl_age"]=age;
                auto localized=engine::Localize(b,age);
                if(!localized.empty())row["pre_ftl_age_name"]=std::move(localized);
            }
        }
        Pair status;
        if(status.Open(b,actor,target)){
            auto active=J::object();
            for(const auto& rule:rules)if(rule.enable)active[std::string(rule.effect)]=status.Active(rule);
            row["pre_ftl_pacts"]=std::move(active);
        }
        return row;
    }
};
}
bool Accessible(Ptr b,Id actor,Id target,std::string_view key)noexcept{
    try{
        if(!Action(key)||!authority::Actor(b,actor,diplomacy::relations::Country(b,actor)))return false;
        Homeworld home;
        return home.Open(b,actor,target,false);
    }catch(...){return false;}
}
J Directory(Ptr b,Ptr actor,Id country,Id target,Id offset,Id limit){
    auto deny=[](const char* reason){return J{{"section","pre_ftl"},{"available",false},
        {"reason",reason},{"readback_complete",false},{"rows",J::array()},{"next_offset",nullptr}};};
    diplomacy::relations::List list;
    if(!authority::Actor(b,country,actor)||!limit||limit>32||offset>1048576||
       (target!=InvalidId&&offset)||!list.Open(actor))return deny("pre_ftl_contact_list_unavailable");
    auto rows=J::array();
    Id visible{};
    auto append=[&](Id id,bool known){
        Homeworld home;
        if(!home.Open(b,country,id,known))return true;
        if(visible++<offset||rows.size()>=limit)return true;
        auto row=home.Describe(b,country);
        if(!home.Stable(b))return false;
        rows.push_back(std::move(row));
        return true;
    };
    if(target!=InvalidId){
        if(!append(target,diplomacy::Known(b,country,target))||rows.empty())return deny("pre_ftl_contact_not_visible");
    }else{
        // Only inspect the actor's own relation references. Do not enumerate
        // all countries in the galaxy to find uncontacted pre-FTL worlds.
        std::set<Id> seen;
        for(Id i=0;i<list.count;++i){
            const auto row=list.At(i,country);
            if(!row.relation)continue;
            if(!seen.insert(row.target).second||!append(row.target,row.Communicated()))return deny("pre_ftl_contact_list_changed");
        }
    }
    if(!list.Stable(actor)||!authority::Actor(b,country,actor))return deny("pre_ftl_contact_list_changed");
    const auto next=offset+static_cast<Id>(rows.size());
    return {{"section","pre_ftl"},{"available",true},{"country_id",country},{"offset",offset},{"limit",limit},
        {"readback_complete",true},{"cursor_basis","visible_pre_ftl_contacts"},{"total_count",visible},
        {"returned_count",rows.size()},{"next_offset",next<visible?J(next):J(nullptr)},{"rows",std::move(rows)}};
}
} // namespace ai_player::diplomatic_preftl
