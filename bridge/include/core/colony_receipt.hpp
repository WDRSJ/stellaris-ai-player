#pragma once
#include "core/operations.hpp"

// Called only after the two native decoders and observations agree. The
// command identifies the intended change. Independently bind the observed
// transition to the same subject and absolute value.
namespace ai_player::m56::colony_receipt {
inline bool Handles(std::string_view action){
    return action=="set_job_limit"||action=="set_automated_job_limit"||action=="set_favorite_job"||
        action=="toggle_building"||action=="destroy_building"||action=="downgrade_building"||
        action=="destroy_district"||action=="ascend_colony"||action=="resettle_pop"||
        action=="set_colony_designation"||action=="clear_colony_designation";
}
inline bool Transition(const J& request,const J& e){
    auto bound=[&](const char* key){return request.contains(key)&&e.contains(key)&&request.at(key)==e.at(key);};
    auto ref=[&](const char* key){return e.contains(key)&&e.at(key).is_number_integer()&&e.at(key)>=0&&e.at(key)<UINT32_MAX;};
    auto named=[&](const char* key){return e.contains(key)&&e.at(key).is_string()&&!e.at(key).get_ref<const std::string&>().empty();};
    auto changed=[&](const char* a,const char* b){
        return e.contains(a)&&e.contains(b)&&e.at(a).is_boolean()&&e.at(b).is_boolean()&&e.at(a)!=e.at(b);
    };
    auto increased=[&](const char* a,const char* b,std::uint32_t n=1){
        return ref(a)&&ref(b)&&e.at(a).get<std::uint64_t>()+n==e.at(b).get<std::uint64_t>();
    };
    if(!bound("action")||!bound("colony_id")||!ref("colony_id")||!ref("carrier_id")||!ref("carrier_type")||
       e.at("carrier_type")>1||!yes(e,"completed"))return false;
    const auto action=request.value("action","");
    if(action=="set_job_limit"||action=="set_automated_job_limit"||action=="set_favorite_job"){
        if(!ref("job_id")||!bound("job_id")||!named("job_key")||e.value("confirmed_scope","")!="job_setting"||
           !e.contains("workforce_reallocation_verified")||e.at("workforce_reallocation_verified")!=false)return false;
        if(action=="set_favorite_job")return bound("favorite")&&changed("favorite_before","favorite")&&e.contains("previous_favorite_key");
        const bool automated=action=="set_automated_job_limit";
        if(!bound("workforce_limit_raw")||!e.at("workforce_limit_raw").is_number_integer()||e.at("workforce_limit_raw")<0||
           e.at("workforce_limit_raw")>9007199254740991LL||!e.contains("previous_workforce_limit_raw")||
           !e.at("previous_workforce_limit_raw").is_number_integer()||e.at("workforce_limit_raw")==e.at("previous_workforce_limit_raw")||
           e.value("limit_kind","")!=(automated?"automated":"regular"))return false;
        return !automated||(e.contains("previous_automated_workforce_limit_raw")&&e.contains("automated_workforce_limit_raw")&&
            e.at("previous_automated_workforce_limit_raw")==e.at("previous_workforce_limit_raw")&&
            e.at("automated_workforce_limit_raw")==e.at("workforce_limit_raw"));
    }
    if(action=="ascend_colony")return increased("previous_ascension_tier","ascension_tier");
    if(action=="resettle_pop"){
        if(!ref("target_colony_id")||!bound("target_colony_id")||e.at("target_colony_id")==e.at("colony_id")||
           !ref("pop_group_id")||!bound("pop_group_id")||!ref("target_pop_group_id")||!ref("species_id")||
           !ref("moved")||e.at("moved")==0)return false;
        const auto n=e.at("moved").get<std::uint32_t>();
        return increased("source_size","source_size_before",n)&&increased("target_size_before","target_size",n);
    }
    if(action=="set_colony_designation"||action=="clear_colony_designation"){
        if(!named("designation_key")||!e.contains("automatic")||!e.at("automatic").is_boolean()||
           !e.contains("previous_automatic")||!e.at("previous_automatic").is_boolean())return false;
        if(action=="clear_colony_designation")return yes(e,"automatic")&&!yes(e,"previous_automatic");
        return !yes(e,"automatic")&&bound("designation_key")&&
            (yes(e,"previous_automatic")||(named("previous_designation_key")&&e.at("previous_designation_key")!=e.at("designation_key")));
    }
    if(action=="destroy_district")return bound("district_id")&&ref("district_id")&&named("district_key")&&increased("level","previous_level");
    if(!bound("building_id")||!ref("building_id")||!ref("zone_id")||!ref("building_index")||!named("building_key"))return false;
    if(action=="toggle_building")return bound("building_enabled")&&changed("enabled_before","building_enabled");
    if(!yes(e,"other_zone_buildings_preserved"))return false;
    if(action=="destroy_building")return !e.contains("result_building_id")&&!e.contains("result_building_key");
    return action=="downgrade_building"&&ref("result_building_id")&&e.at("building_id")!=e.at("result_building_id")&&
        named("result_building_key")&&e.at("building_key")!=e.at("result_building_key");
}
}
