#pragma once

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>

// Shared by the native bridge and the platform-independent paired ledger.
// The caller has already compared actor, source, serial, payload and effect
// from independent Host and Peer executions. Bind these facts to the request.
namespace ai_player::empire_reforms {
// A replacement can change every slot in the same command. Use the same
// bound for the raw delta, the native ordered roster and paired validation.
inline constexpr std::size_t MaxCivics=128;
enum Action:unsigned {Create,Update,Delete,Apply,Government};
inline constexpr std::array<std::string_view,5> Actions{
    "create_species_template","modify_species_template","delete_species_template",
    "apply_species_template","reform_government_civics"};
inline std::optional<unsigned> Kind(std::string_view action){
    for(unsigned i=0;i<Actions.size();++i)if(Actions[i]==action)return i;
    return {};
}

inline bool Reconcile(const nlohmann::json& request,const nlohmann::json& native,
                      const nlohmann::json& effect,nlohmann::json& out){
    using J=nlohmann::json;
    const auto yes=[](const J& j,const char* key){return j.contains(key)&&j.at(key)==true;};
    const auto id=[](const J& j,const char* key){return j.contains(key)&&j.at(key).is_number_integer()&&
        j.at(key)>=0&&j.at(key)<UINT32_MAX;};
    const auto same=[](const J& a,const J& b,const char* key){return a.contains(key)&&b.contains(key)&&a.at(key)==b.at(key);};
    if(!request.is_object()||!native.is_object()||!effect.is_object()||!request.contains("action")||
       !request.at("action").is_string()||!same(request,native,"action")||!same(request,effect,"action")||
       !yes(request,"commit")||!yes(native,"commit")||!yes(effect,"observed")||
       !effect.contains("hours")||!effect.at("hours").is_number_integer()||
       !effect.contains("step")||!effect.at("step").is_number_integer())return false;
    const auto kind=Kind(request.at("action").get_ref<const std::string&>());
    if(!kind||(*kind!=Apply&&!yes(effect,"completed")))return false;
    for(const auto& [key,value]:request.items()){
        if(key=="action"||key=="commit")continue;
        if(*kind==Government&&(key=="authority_key"||key=="add_civics"||key=="remove_civics"))continue;
        if(*kind!=Government&&key=="species_id")continue;
        if((*kind==Create||*kind==Update)&&(key=="name"||key=="plural"||key=="adjective"||key=="trait_keys"))continue;
        if(*kind==Apply&&(key=="source_species_id"||key=="colony_ids"))continue;
        return false;
    }
    if(*kind==Government){
        if(!yes(effect,"government_configuration_confirmed")||!native.contains("authority_key")||
           !native.at("authority_key").is_string()||!effect.contains("authority_before")||
           !effect.contains("authority_after")||native.at("authority_key")!=effect.at("authority_after")||
           native.at("authority_key")!=(request.contains("authority_key")?request.at("authority_key"):effect.at("authority_before"))||
           !effect.contains("civic_keys_before")||!effect.at("civic_keys_before").is_array()||
           effect.at("civic_keys_before").size()>MaxCivics||!effect.contains("civic_keys_after")||
           !native.contains("civic_keys")||!native.at("civic_keys").is_array()||
           native.at("civic_keys").size()>MaxCivics)return false;
        auto expected=effect.at("civic_keys_before");
        std::set<std::string> changed;
        for(const auto key:{"remove_civics","add_civics"}){
            if(!request.contains(key))continue;
            const auto& keys=request.at(key);
            if(!keys.is_array()||keys.size()>MaxCivics)return false;
            for(const auto& civic:keys){
                if(!civic.is_string()||!changed.insert(civic.get<std::string>()).second)return false;
                const auto it=std::find(expected.begin(),expected.end(),civic);
                if(std::string_view(key)=="remove_civics"){
                    if(it==expected.end())return false;
                    expected.erase(it);
                }else{
                    if(it!=expected.end())return false;
                    expected.push_back(civic);
                }
            }
        }
        if(expected!=native.at("civic_keys")||expected!=effect.at("civic_keys_after")||
           (changed.empty()&&effect.at("authority_before")==effect.at("authority_after")))return false;
    }else{
        if(!id(request,"species_id")||!same(request,native,"species_id")||!same(request,effect,"species_id"))return false;
        if(*kind==Delete){
            if(!yes(effect,"template_removed_from_empire")||!yes(effect,"removed_from_owned_species"))return false;
        }else if(*kind==Apply){
            if(!id(native,"source_species_id")||!same(native,effect,"source_species_id")||
               native.at("species_id")==native.at("source_species_id")||
               !id(effect,"project_id")||!yes(effect,"project_created")||!yes(effect,"project_pairs_confirmed")||
               !native.contains("colony_ids")||!native.at("colony_ids").is_array()||native.at("colony_ids").empty()||
               native.at("colony_ids").size()>256||!effect.contains("completed")||effect.at("completed")!=false||
               !effect.contains("target_colony_count")||effect.at("target_colony_count")!=native.at("colony_ids").size()||
               (request.contains("source_species_id")&&!same(request,native,"source_species_id"))||
               (!request.contains("source_species_id")&&(!effect.contains("base_species_id")||
                  effect.at("base_species_id")!=native.at("source_species_id")))||
               (request.contains("colony_ids")&&!same(request,native,"colony_ids"))||
               (!request.contains("colony_ids")&&!yes(effect,"all_source_colonies")))return false;
            std::set<std::uint32_t> unique;
            for(const auto& ref:native.at("colony_ids"))
                if(!ref.is_number_integer()||ref<0||ref>=UINT32_MAX||!unique.insert(ref.get<std::uint32_t>()).second)
                    return false;
            out.update({{"status","accepted"},{"native_accepted",true},{"readback_confirmed",false},
                {"colony_ids",native.at("colony_ids")}});
        }else{
            if(!id(effect,"new_species_id")||effect.at("new_species_id")==request.at("species_id")||
               !yes(effect,"template_configuration_confirmed")||!yes(effect,"unrelated_templates_preserved")||
               (*kind==Update&&!yes(effect,"previous_template_removed"))||
               !native.contains("trait_keys")||!native.at("trait_keys").is_array()||
               !effect.contains("trait_keys_before")||!effect.at("trait_keys_before").is_array())return false;
            if(request.contains("name")&&!request.at("name").is_string())return false;
            if(request.contains("name")&&request.at("name")!=""){
                const bool changed=native.contains("name");
                if(!changed&&(native.contains("plural")||native.contains("adjective")))return false;
                const auto& evidence=changed?native:effect;
                for(const auto key:{"name","plural","adjective"}){
                    const auto& expected=request.contains(key)?request.at(key):request.at("name");
                    const auto observed=changed?std::string(key):std::string("unchanged_literal_")+key;
                    const auto fallback=changed?"name":"unchanged_literal_name";
                    if(!expected.is_string()||expected==""||!evidence.contains(fallback)||
                       evidence.at(evidence.contains(observed)?observed:fallback)!=expected)return false;
                    if(request.contains(key))out[key]=expected;
                }
            }else if(native.contains("name")||native.contains("plural")||native.contains("adjective")||
                     request.contains("plural")||request.contains("adjective"))return false;
            if(request.contains("trait_keys")&&(!request.at("trait_keys").is_array()||request.at("trait_keys").size()>128))return false;
            const bool inherit=!request.contains("trait_keys")||request.at("trait_keys").empty();
            auto expected=inherit?effect.at("trait_keys_before"):request.at("trait_keys");
            if(!expected.is_array())return false;
            if(!inherit&&expected!=native.at("trait_keys")){
                const auto& prior=effect.at("trait_keys_before");
                if(!effect.contains("preference_key_before")||!effect.at("preference_key_before").is_string()||
                   std::count(prior.begin(),prior.end(),effect.at("preference_key_before"))!=1)return false;
                expected.insert(expected.begin(),effect.at("preference_key_before"));
            }
            if(expected!=native.at("trait_keys"))return false;
            out["trait_keys"]=native.at("trait_keys");
        }
    }
    for(const auto key:{"action","species_id","source_species_id","base_species_id","new_species_id","template_configuration_confirmed",
                        "previous_template_removed","template_removed_from_empire","removed_from_owned_species",
                        "unrelated_templates_preserved","project_created","project_id","project_state","project_status_raw",
                        "project_pairs_confirmed","target_colony_count","research_area","project_cost_raw","population_before",
                        "all_source_colonies","destination_population_before","project_queue_index","native_research_queued",
                        "authority_before","authority_after","authority_changed","government_type_before","government_type_after",
                        "civic_keys_before","civic_keys_after","government_configuration_confirmed","reform_cooldown","reform_cooldown_after",
                        "cost_raw","stockpile_delta_raw","charge_matches_quote"})
        if(effect.contains(key))out[key]=effect.at(key);
    out.update({{"paired_action",native},{"effect",effect},{"completion_confirmed",*kind!=Apply},
        {"execution_stage",*kind==Apply?"dual_species_project_created":"dual_native_effect"}});
    return true;
}
} // namespace ai_player::empire_reforms
