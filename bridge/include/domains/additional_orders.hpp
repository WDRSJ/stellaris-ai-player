#pragma once
#include "core/additional_actions.hpp"
#include "domains/field_orders.hpp"
#include "domains/civic_action.hpp"
#include "domains/extra_fleet.hpp"
#include "domains/fleet_templates.hpp"
#include "domains/fleet_tasks.hpp"
#include "domains/bombardment.hpp"
#include "domains/ship_target.hpp"
#include "domains/observation_mission.hpp"
#include "domains/fleet_defaults.hpp"

namespace ai_player::additional {
using namespace native_setting;
using field_orders::Proof;
struct Entry {
    const char* action;
    Ptr table,check,run,bytes;
    bool (*profile)(Ptr,std::string_view);
    bool (*decode)(Ptr,Id,Ptr,J&);
    bool (*prepare)(Ptr,Id,const J&,Ptr&,J&);
    Proof (*observe)(Ptr,Id,const J&);
    std::string (*execute)(Ptr,Id,const J&,J&,const std::function<bool()>&);
};

template<class F>
constexpr Entry Fleet(){
    return {F::Action,F::cmd::kVtableRva,F::Check,F::Run,F::RunBytes,
        [](Ptr base,std::string_view){return F::Profile(base);},F::Decode,F::Prepare,
        [](Ptr base,Id c,const J& p)->Proof{
            auto s=F::Capture(base,c,p);
            if(!s)return {};
            return [base,c,p,s=*s](J& out){return F::Result(base,c,p,s,out);};
        },F::Execute};
}
inline Proof ObserveCivic(Ptr base,Id c,const J& p){
    auto s=civic::Capture(base,c,p);
    if(!s)return {};
    return [base,c,p,s=std::move(*s)](J& out){return civic::Result(base,c,p,s,out);};
}
inline constexpr auto entries=[]{
    constexpr std::array fleet{
        Fleet<downgrade_starbase>(),
        Fleet<dismantle_starbase>(),
        Fleet<disband_fleet>(),
        Fleet<set_force_evasive_pathfinding>(),
        Fleet<toggle_fleet_rally_troops>(),
        Fleet<activate_cloaking>(),
        Fleet<deactivate_cloaking>(),
        Fleet<set_space_fauna_growth_stance>(),
        Fleet<create_fleet_template>(), Fleet<copy_fleet_template>(),
        Fleet<overwrite_fleet_template>(), Fleet<destroy_fleet_template>(),
        Fleet<lock_bypass>(),
        Fleet<active_reconnaissance>(),
        Fleet<assist_detection>(),
        Fleet<terraform_fleet>(),
        Fleet<set_ship_design_upgrade_target>(),
        Fleet<switch_fleet_mission>(),
        Fleet<set_fleet_automation>(),
        Fleet<explore_astral_rift>(), Fleet<initiate_cosmic_storm>(),
        Fleet<sustain_cosmic_storm>(), Fleet<send_gravity_snare>(), Fleet<set_bombardment_stance>()
    };
    std::array<Entry,std::size(field_orders::Profiles)+std::size(civic::Profiles)+fleet.size()> all{};
    std::size_t i{};
    for(const auto& d:field_orders::Profiles)
        all[i++]={d.action,d.table,d.check,d.run,d.bytes,field_orders::Profile,field_orders::Decode,
            field_orders::Prepare,field_orders::Observe,field_orders::Execute};
    for(const auto& f:fleet)all[i++]=f;
    for(const auto& d:civic::Profiles)
        all[i++]={d.action,d.table,d.check,d.run,d.bytes,civic::Profile,civic::Decode,
            civic::Prepare,ObserveCivic,civic::Execute};
    return all;
}();
// This dispatch uses the existing native service queue. Registering a
// second listener for the same command table would intercept it twice.
inline constexpr auto killer=Fleet<use_planet_killer>();
constexpr const Entry* Find(std::string_view action){
    if(action==killer.action)return &killer;
    for(const auto& e:entries)if(action==e.action)return &e;
    return nullptr;
}
static_assert([]{
    if(entries.size()+1!=names.size())return false;
    for(auto name:names)if(!Find(name))return false;
    return true;
}());
inline std::string Execute(Ptr base,Id country,const J& p,J& out,const std::function<bool()>& live){
    const auto e=Find(p.value("action",""));
    if(!e||!e->profile(base,e->action)){out={{"submitted",false}};return "unavailable_action";}
    return e->execute(base,country,p,out,live);
}
}
