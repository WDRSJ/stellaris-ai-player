#pragma once

#include "sdk/access.hpp"
#include <nlohmann/json.hpp>
#include <map>
#include <memory>
#include <set>

namespace ai_player::reinforcement {

// A complete template snapshot uses full ship and queue IDs, design and
// growth stage. Pending upgrades count for quota, never for physical delivery.
struct TemplateSnapshot {
    using Id=std::uint32_t;
    using Design=std::pair<Id,Id>;
    using Members=std::map<Id,Design>;
    using Counts=std::map<Design,Id>;
    Id model{};
    Counts goals;
    Members ships, queued, pendingUpgrades;
    Id incoming{};
};
inline bool MatchesQuota(const TemplateSnapshot& now,bool countQueue) {
    TemplateSnapshot::Counts counts;
    // F3FF75 and C15319 count the pending design for template
    // membership. Keep actual hulls in ships for separate verification.
    for (const auto& [sid,key]:now.ships){
        auto target=now.pendingUpgrades.find(sid);
        ++counts[target!=now.pendingUpgrades.end()?target->second:key];
    }
    if (countQueue) for (const auto& [ref,key]:now.queued) ++counts[key];
    return counts==now.goals;
}

// Observation only. Evidence is template fulfillment, never an assertion
// that an individual construction order produced a particular hull.
class Tracker {
    using Id = std::uint32_t;
    using Address = std::uintptr_t;
    using Design = std::pair<Id,Id>; // complete design ref and growth stage
    using Members = std::map<Id,Design>;
    using Counts = std::map<Design,Id>;
    using FleetIds = std::vector<Id>;
    using Json = nlohmann::json;
    using State=TemplateSnapshot;
    struct Watch {
        State start;
        std::shared_ptr<const std::set<Id>> prior;
    };
    std::map<Id,Watch> pending_;
    Id owner_ = engine::InvalidId;

    static bool matches(Address field, Id expected) {
        Id current{};
        return engine::Read(field,current) && current == expected;
    }

    static bool design(Address base, Address impl, Design& out) {
        return engine::Read(impl + sdk::rt::CShipDesignImplementation_design, out.first) &&
            engine::Read(impl + 0x52c, out.second) &&
            engine::Resolve(base,sdk::db::CShipDesign,sdk::rt::CShipDesign_id,out.first);
    }

    static Address owned(Address base, Id owner, Id id) {
        const auto fleet = engine::Resolve(base,sdk::db::CFleet,sdk::rt::CFleet_id,id);
        std::uint8_t cls{};
        return fleet && matches(fleet+0x448,owner) && matches(fleet+0x44c,owner) &&
            engine::Read(fleet+sdk::ent::CFleet::ship_class,cls) && (cls==0 || cls==11) ? fleet : 0;
    }

    // A partial or recycled roster cannot establish that a new ship joined.
    static bool roster(Address base, Address fleet, Id id, std::set<Id>& all, State& state) {
        using namespace sdk::ent;
        const auto array = fleet + CFleet::ships;
        const auto data = engine::Pointer(array);
        Id size{};
        if (!engine::Read(array+12,size) || !size || !data || size+std::uint64_t(all.size())>65536) return false;
        for (Id i=0; i<size; ++i) {
            Id sid{};
            if (!engine::Read(data+i*4,sid) || !all.insert(sid).second) return false;
            const auto ship = engine::Resolve(base,sdk::db::CShip,sdk::rt::CShip_id,sid);
            if (!ship || !matches(ship+CShip::fleet,id) ||
                !design(base,ship+CShip::ship_design_implementation,state.ships[sid])) return false;
            Id target{};
            if(!engine::Read(ship+CShip::ship_design_implementation+0x534,target))return false;
            if(target!=engine::InvalidId&&target!=state.ships[sid].first&&
               engine::Resolve(base,sdk::db::CShipDesign,sdk::rt::CShipDesign_id,target))
                state.pendingUpgrades[sid]={target,state.ships[sid].second};
        }
        return matches(array+12,size) && engine::Pointer(array)==data;
    }

    static bool targets(Address base, Address fleet, Id id, Id owner, State& out) {
        using namespace sdk::ent;
        if (!engine::Read(fleet+CFleet::fleet_template,out.model)) return false;
        const auto model = engine::Resolve(base,sdk::db::CFleetTemplate,sdk::rt::CFleetTemplate_id,out.model);
        std::uint8_t flags{};
        if (!model || !matches(model+CFleetTemplate::fleet,id) ||
            !engine::Read(model+CFleetTemplate::killed,flags) || (flags&2) ||
            !engine::Read(fleet+CFleet::incoming_merges+sdk::rt::CPdxArray_count,out.incoming) ||
            out.incoming>4096 || (out.incoming && !engine::Pointer(fleet+CFleet::incoming_merges+8))) return false;
        // F3F04D reads +24/+18 on the +10 serializer; F4011F/F40130
        // use +34/+28 on the model itself. F3F0A3 advances by 560h.
        const auto array = model + CFleetTemplate::fleet_template_design;
        const auto data = engine::Pointer(array);
        Id count{}, total{};
        if (!engine::Read(array+12,count) || !count || count>512 || !data) return false;
        for (Id i=0; i<count; ++i) {
            const auto entry = data + 0x560*i;
            Design key;
            Id target{}, queued{};
            // F40606..F40627 maps +550/+54C to the design and growth stage.
            if (!design(base,entry+CFleetTemplateDesign::ship_design_implementation,key) ||
                !engine::Read(entry+CFleetTemplateDesign::count,target) || !target ||
                target>65536-total || !out.goals.emplace(key,target).second) return false;
            total+=target;
            // F3EA4A..F3EAA7 resolves the full queue item ID from +10/+1C.
            const auto items = entry + CFleetTemplateDesign::items;
            const auto refs = engine::Pointer(items+8);
            if (!engine::Read(items+0x14,queued) || queued>target || (queued && !refs)) return false;
            for (Id j=0; j<queued; ++j) {
                Id ref{};
                if (!engine::Read(refs+4*j,ref) || !out.queued.emplace(ref,key).second) return false;
                const auto item = engine::Resolve(base,sdk::db::CConstructionQueueItem,8,ref);
                if (!item || !matches(item+CConstructionQueueItem::paying_country,owner)) return false;
            }
            if (!matches(items+0x14,queued) || engine::Pointer(items+8)!=refs) return false;
        }
        return matches(array+12,count) && engine::Pointer(array)==data &&
            matches(model+CFleetTemplate::fleet,id) && matches(fleet+CFleet::fleet_template,out.model);
    }

    static bool subset(const Members& small, const Members& large) {
        for (const auto& [id,key]:small) {
            auto it=large.find(id);
            if (it==large.end() || it->second!=key) return false;
        }
        return true;
    }

public:
    void Reset() { pending_.clear(); owner_=engine::InvalidId; }

    void Sample(Address base, Id country, const FleetIds& fleets, Json& events) {
        if (owner_!=country) Reset();
        owner_=country;
        if (fleets.size()>65536 || !engine::Resolve(base,sdk::db::CCountry,sdk::rt::CCountry_id,country))
            return Reset();
        std::map<Id,State> observed;
        auto all=std::make_shared<std::set<Id>>();
        for (Id id:fleets) {
            const auto fleet=owned(base,country,id);
            State now;
            if (!fleet || !roster(base,fleet,id,*all,now)) return Reset();
            if (targets(base,fleet,id,country,now) && owned(base,country,id)==fleet)
                observed.emplace(id,std::move(now));
        }
        Observe(country,std::move(observed),std::move(all),events);
    }

    // The census must cover all owned fleets, including those without a
    // readable template. An existing ship reassigned here is never a delivery.
    void Observe(Id country,std::map<Id,TemplateSnapshot> observed,
                 std::shared_ptr<const std::set<Id>> all,Json& events) {
        if(!all)return Reset();
        if(owner_!=country)Reset();
        owner_=country;
        std::map<Id,Watch> next;
        for (auto& [id,now]:observed) {
            const auto candidate=pending_.find(id);
            if (candidate!=pending_.end()) {
                auto& watch=candidate->second;
                const auto& start=watch.start;
                if (start.model==now.model && start.goals==now.goals &&
                    subset(start.ships,now.ships) && subset(now.queued,start.queued)) {
                    if (!now.queued.empty() || now.incoming) {
                        next.emplace(id,std::move(watch));
                        continue;
                    }
                    // Empty queue without target fulfillment ends this watch.
                    // Never reuse it for an unrelated future merge.
                    if (!MatchesQuota(now,false)) continue;
                    FleetIds added;
                    for (const auto& [sid,key]:now.ships)
                        if (!watch.prior->contains(sid)) added.push_back(sid);
                    if (added.size()==start.queued.size()){
                        FleetIds orders;
                        for(const auto& [item,_]:start.queued)orders.push_back(item);
                        events.push_back({{"event","fleet_reinforced"},{"urgent",true},{"fleet_id",id},
                            {"template_id",now.model},{"ship_ids",added},{"country_id",country},
                            {"evidence","template_queue_drained_new_hulls_at_target"},
                            {"queue_item_ids",orders},{"pending_upgrade_hulls",now.pendingUpgrades.size()},
                            {"individual_order_attribution",false}});
                    }
                    continue;
                }
            }
            // Each missing design and stage must be accounted for by an
            // own-country item before a watch can be armed.
            if (!now.queued.empty() && !now.incoming && MatchesQuota(now,true))
                next.emplace(id,Watch{std::move(now),all});
        }
        pending_.swap(next);
    }
};
} // namespace ai_player::reinforcement
