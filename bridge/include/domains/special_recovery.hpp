#pragma once
#include "core/operations.hpp"

namespace ai_player::special_receipt {
// Operations remains the sole receipt store. This index only links a
// witnessed native build to the original SP observer within one live world.
// Never use it for begin(), deduplication, command validation, or execution.
class Readback {
    using J=nlohmann::json;
    std::string world;
    std::map<std::string,J> fingerprint;
    std::map<std::string,std::string> owner;
    bool valid(const std::string& actor,const J& f) const {
        if(!world.starts_with("sp-")||!m56::yes(f,"bound")||f.value("session_id","")!=world||
            !f.contains("country_id")||!f.at("country_id").is_number_integer()||
            !f.contains("session_generation")||!f.at("session_generation").is_string()||
            !f.contains("founder_species")||!f.at("founder_species").contains("species_id")||
            !f.at("founder_species").at("species_id").is_number_integer())return false;
        auto prefix="observer-"+world+"-"+f.at("country_id").dump()+"-";
        return actor.starts_with(prefix)&&actor.size()>prefix.size()&&
            actor.find_first_not_of("0123456789",prefix.size())==std::string::npos;
    }
public:
    void Bind(const std::string& session){
        if(world!=session){world=session;owner.clear();fingerprint.clear();}
    }
    void Remember(const std::string& actor,const J& f,const std::string& op,const J& data){
        const auto action=data.value("action","");
        const bool fleet=(action=="build_special_expansion"||action=="build_orbital_station")&&data.contains("order_id");
        const bool build=data.value("original_player_id","")==actor&&data.contains("construction_key")&&data.contains("order_id")&&
            data.contains("colony_id")&&data.contains("carrier_id")&&data.contains("queue_id");
        const bool decision=action=="enact_decision"&&m56::yes(data,"queue_append_confirmed")&&
            data.contains("queue_id")&&data.contains("queue_item_id")&&data.contains("decision_key");
        if(!valid(actor,f)||(!fleet&&!build&&!decision)||!data.contains("country_id")||
            data.at("country_id")!=f.at("country_id")||data.value("operation_id","")!=op||
            m56::yes(data,"deduplicated"))return;
        auto [it,_]=fingerprint.try_emplace(actor,f);
        if(it->second==f)owner.try_emplace(op,actor);
    }
    template<class Current>
    void Recover(m56::Operations& ledger,const std::string& actor,const std::string& op,J& page,Current current) const {
        if(!page.at("operations").empty())return;
        const auto it=owner.find(op);
        if(it==owner.end()||it->second==actor)return;
        const auto f=current();
        if(!valid(actor,f)||fingerprint.at(it->second)!=f)return;
        auto prior=ledger.list(it->second,op);
        if(prior.at("operations").size()!=1)return;
        auto& r=prior.at("operations").at(0);
        const bool orbital=r.value("method","")=="order_build_outpost"&&r.value("action","")=="build_orbital_station"&&
            r.contains("type")&&r.contains("planet_id");
        const bool build=r.value("method","")=="queue_construction"&&r.contains("construction_key")&&
            r.contains("order_id")&&r.contains("carrier_id")&&r.contains("colony_id")&&r.contains("queue_id");
        const bool decision=r.value("method","")=="set_domain_control"&&r.value("action","")=="enact_decision"&&
            m56::yes(r,"queue_append_confirmed")&&r.contains("queue_item_id")&&r.contains("queue_id")&&r.contains("decision_key");
        if(r.value("operation_id","")!=op||!r.contains("country_id")||r.at("country_id")!=f.at("country_id"))return;
        if(build||decision)r["same_country_colony_reobserved"]=true;
        else{
            if((!orbital&&r.value("method","")!="order_build_special_expansion")||
                !r.contains("native_order_id")||!r.contains("order_id"))return;
            r["same_country_fleet_reobserved"]=true;
        }
        r["original_player_id"]=it->second;
        r["do_not_retry"]=true;
        page=std::move(prior);
    }
};
} // namespace ai_player::special_receipt
