#pragma once
#include "domains/fleet_composition.hpp"

namespace ai_player::fleet_composition {
// Accept full, generation-bearing references. Never distinguish a foreign
// ship from a retired or otherwise unobservable one.
inline bool LocationFields(const J& p){
    const auto it=p.find("ship_ids");
    if(it==p.end()||!it->is_array()||it->empty()||it->size()>128)return false;
    for(const auto& [k,v]:p.items())
        if(k!="ship_ids"&&k!="offset"&&k!="limit"&&!(k=="detail"&&v.is_boolean()))return false;
    std::set<Id> ids;
    for(const auto& id:*it)
        if(!id.is_number_integer()||id<0||id>=InvalidId||!ids.insert(id.get<Id>()).second)return false;
    return true;
}

// Look up the current roster even when the old fleet, template or operation
// no longer exists. Capture each owned fleet only once for this page.
inline J Locations(Ptr b,Id country,const J& ids,Id offset,Id limit){
    J rows=J::array();
    std::map<Id,std::map<Id,std::size_t>> wanted;
    const auto end=(std::min)(ids.size(),std::size_t(offset)+limit);
    for(std::size_t n=offset;n<end;++n){
        const Id id=ids.at(n).get<Id>();
        const auto ship=Resolve(b,db::CShip,rt::CShip_id,id);
        Id fleet{};
        if(ship&&Read(ship+ent::CShip::fleet,fleet)&&fleet!=InvalidId)
            wanted[fleet].emplace(id,rows.size());
        rows.push_back({{"ship_id",id},{"membership_verified",false}});
    }
    std::size_t matched{};
    for(const auto& [fleet,requested]:wanted){
        Frame frame;
        if(!Capture(b,country,fleet,frame))continue;
        for(const auto& hull:frame.hulls){
            auto pos=requested.find(hull.id);
            if(pos==requested.end())continue;
            auto& row=rows.at(pos->second);
            row.update({{"membership_verified",true},{"fleet_id",fleet},{"installed_design_id",ref(hull.design)},
                {"stage_index",hull.stage},{"upgrade_design_id",ref(hull.target)},
                {"template_id",frame.templateReadable?ref(frame.model):J(nullptr)}});
            ++matched;
        }
    }
    return {{"country_id",country},{"ship_locations",true},{"offset",offset},{"total_count",ids.size()},
        {"page_unverified_count",rows.size()-matched},{"unverified_means","not_observed_in_owned_roster"},
        {"next_offset",end<ids.size()?J(end):J(nullptr)},{"rows",std::move(rows)}};
}
}
