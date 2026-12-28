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
        // Resolving every hull and its design here made the whole query fail
        // when an unrelated ship was moving between fleets. Check only the
        // requested references against this fleet's current member list.
        const auto roster=DeliveryMembers(b,country,fleet,{});
        if(!roster)continue;
        Frame frame;
        frame.fleet=roster->fleet;
        const bool haveTemplate=Template(b,country,fleet,frame);
        for(const auto& [id,index]:requested){
            if(!roster->members.contains(id))continue;
            const auto ship=Resolve(b,db::CShip,rt::CShip_id,id);
            if(!ship||!same(ship+ent::CShip::fleet,fleet))continue;
            const auto impl=ship+ent::CShip::ship_design_implementation;
            Id design=InvalidId,stage=InvalidId,target=InvalidId;
            const bool installed=Read(impl+rt::CShipDesignImplementation_design,design);
            const bool staged=Read(impl+0x52c,stage);
            const bool pending=Read(impl+0x534,target);
            if(Resolve(b,db::CShip,rt::CShip_id,id)!=ship||!same(ship+ent::CShip::fleet,fleet)||
               Resolve(b,db::CFleet,rt::CFleet_id,fleet)!=frame.fleet||!authority::OwnFleet(b,country,fleet))continue;
            rows[index].update({{"membership_verified",true},{"fleet_id",fleet},
                {"installed_design_id",installed?ref(design):J(nullptr)},
                {"stage_index",staged?ref(stage):J(nullptr)},{"upgrade_design_id",pending?ref(target):J(nullptr)},
                {"template_id",haveTemplate?ref(frame.model):J(nullptr)}});
            ++matched;
        }
    }
    return {{"country_id",country},{"ship_locations",true},{"offset",offset},{"total_count",ids.size()},
        {"page_unverified_count",rows.size()-matched},{"unverified_means","not_observed_in_owned_roster"},
        {"next_offset",end<ids.size()?J(end):J(nullptr)},{"rows",std::move(rows)}};
}
}
