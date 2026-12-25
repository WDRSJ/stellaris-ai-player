#include "snapshot.hpp"
#include "observed_build.hpp"
#include "domains/colony_resolver.hpp"
#ifdef M56_PRODUCTION
#include "domains/starbase.hpp"
#include "domains/charge_readback.hpp"
#endif
#include "sdk/access.hpp"

#include <set>
#include <string>
#include <utility>

namespace m51 {
namespace {
using Id = std::uint32_t;
using Address = std::uintptr_t;
using Json = nlohmann::json;
using namespace ai_player::engine;
namespace rt = sdk::rt;
namespace ent = sdk::ent;
using ai_player::construction::Planet;

// PLY-02/03 and OWN-03/05. Compare the actual machine keys in both directions.
// CHuman+60 is an observation target, not a controller. Do not log names or keys.
bool membership(Address base, Address state, const Planet& p, Json& result) {
    const Address members = p.country + 0x3608;
    Id count{}, rows{};
    if (!Read(members + rt::CPdxArray_count, count) || count > 256 ||
        !Read(state + 0x24, rows) || !rows || rows > 256) return false;
    result["humans"] = count;
    const auto keys = Pointer(members + rt::CPdxArray_data);
    const auto roster = Pointer(state + 0x18);
    if (!roster || (count && !keys)) return false;
    std::set<Id> reverse, seen, forward;
    for (Id i = 0; i < count; ++i) {
        Id key{};
        if (!Read(keys + sizeof(Id)*i, key) || key == InvalidId || !reverse.insert(key).second) return false;
    }
    for (Id i = 0; i < rows; ++i) {
        const auto human = roster + 0x68*i;
        Id key{}, country{};
        if (Pointer(human) != base + 0x2537F30 || !Read(human + ent::CHuman::machine, key) ||
            key == InvalidId || !seen.insert(key).second || !Read(human + 0x5C, country)) return false;
        if (country == p.country_id) forward.insert(key);
        // A different generation of the same slot is inconsistent, not negative evidence.
        else if (country != InvalidId && ((country ^ p.country_id) & rt::TPdxRef_index_mask) == 0) return false;
    }
    result["roster_humans"] = static_cast<Id>(forward.size());
    return forward == reverse;
}

// AI-02/06, C91910 and C919A0. These are local, country-specific counters.
// A Peer need not materialize the same AI implementation. Absence stays explicit.
Json random_state(Address base, const Planet& p) {
    const auto ai = Pointer(p.country + 0x1FA8);
    Id country{}, count{}, seed{};
    if (!ai || Pointer(ai) != base + 0x25BF310 || Pointer(ai + 0x380) != base + 0x25BF3A8 ||
        Pointer(ai + 0x320) != p.country || !Read(ai + 0x3A0, country) || country != p.country_id ||
        !Read(ai + ent::CCountryAI::synced_random_count, count) ||
        !Read(ai + ent::CCountryAI::synced_random_seed, seed)) return Json::object();
    return {{"count", count}, {"seed", seed}};
}

const char* queue_items(Address base, const Planet& p, Json& items,bool army,Id station) {
    const auto list=p.queue+ent::CConstructionQueue::items;
    Id count{},id{},parent{},payer{};
    if(!Read(list+rt::CPdxArray_count,count)||count>(station==InvalidId?64u:4096u))return "queue_count_unverified";
    const auto ptr=Pointer(list+rt::CPdxArray_data);
    if(count&&!ptr)return "queue_items_unreadable";
    std::set<Id> seen;
    for(Id i=0;i<count;++i){
        if(!Read(ptr+i*sizeof(Id),id)||id==InvalidId||!seen.insert(id).second)return "queue_duplicate_or_stale";
        const auto item=Resolve(base,sdk::db::CConstructionQueueItem,8,id);
        if(!item||!Read(item+ent::CConstructionQueueItem::queue,parent)||parent!=p.queue_id||
           !Read(item+ent::CConstructionQueueItem::paying_country,payer)||payer!=p.country_id)
            return "item_owner_or_backlink_changed";
        const auto action=Pointer(item+ent::CConstructionQueueItem::back);
        Json row{{"id",id},{"payer",payer}};
        if(auto reason=payload::inspect(base,action,row,true)){
#ifdef M56_PRODUCTION
            if(station==InvalidId)return reason;
            // A station queue can already contain paid reinforcements,
            // refits or construction when the new ship enters it. Match the
            // full references of those earlier items before and afterwards.
            Json prior=Json::object();
            ai_player::design_pair::Link link{id,p.queue_id,InvalidId,InvalidId,0};
            if(ai_player::starbase::Payload(base,action,prior)){
                if(prior.at("starbase_id")!=station)return "station_order_target_changed";
                prior["build_type"]="station_order";
            }else if(ai_player::design_pair::yardPayload(base,p.country_id,action,link)&&link.extra==station&&
                     (link.reinforcement!=InvalidId||link.refitShip!=InvalidId)){
                prior={{"build_type","yard_refit_or_reinforcement"},{"starbase_id",station},{"design_id",link.which},
                    {"stage_index",link.stage},{"upgrade_design_id",link.upgrade},{"template_id",link.reinforcement},
                    {"refit_ship_id",link.refitShip}};
            }else return reason;
            prior.update({{"id",id},{"payer",payer}});
            row=std::move(prior);
#else
            return reason;
#endif
        }
        if(station!=InvalidId){
            if(!row.contains("starbase_id")||row.at("starbase_id")!=station)return "item_station_changed";
        }else if(!row.contains("colony")||row.at("colony")!=p.colony_id||
                 (row.at("build_type")=="army")!=army)return "item_target_changed";
        items.push_back(std::move(row));
    }
    Id end{};
    if(!Read(list+rt::CPdxArray_count,end)||end!=count||Pointer(list+rt::CPdxArray_data)!=ptr)
        return "queue_changed";
    return nullptr;
}

// 89F3D4 -> 8E1B00. 8E27B5 -> 465780 copies the resource table at
// balance+28 through its array pointer (data +0, count +C, eight-byte slots).
// This observes the underlying inventory, not estimated production or UI totals.
bool inventory(Address base, const Planet& p, Json& balances) {
    const auto balance = Pointer(p.country + ent::CCountry::type + 0x18);
    const auto db = Pointer(base + sdk::glob::TGameDatabase_CStrategicResourceDatabase_pInstance);
    // 8E3384..8E3396 installs this concrete table and country backlink.
    // Only this type has the +98/+A0 readers/writers audited here.
    if (!balance || !db || Pointer(balance) != base + 0x2590CB8 ||
        Pointer(balance + 0x10) != p.country) return false;
    const auto array = Pointer(balance + 0x28);
    const auto definitions = Pointer(db + rt::TGameDatabase_items);
    Id size{}, slots{};
    if (array != balance + 0x30 || !definitions || !Read(db + rt::TGameDatabase_count, size) || !size || size > 4096 ||
        !Read(array + 0xC, slots) || slots != size) return false;
    const auto stock = Pointer(array);
    if (!stock) return false;
    Json local = Json::object();
    for (Id i = 0; i < size; ++i) {
        const auto resource = Pointer(definitions + sizeof(Address)*i);
        const auto key = DefinitionKey(resource);
        Id slot{};
        std::int64_t raw{};
        if (key.empty() || key.size() > 256 || key.find('\0') != std::string::npos || local.contains(key) ||
            !Read(resource + 8, slot) || slot != i || !Read(stock + sizeof(raw)*i, raw)) return false;
        local[key] = raw;
    }
    if (!local.contains("minerals")) return false;
    balances = std::move(local);
    return true;
}
}

Json capture_snapshot(Address base, Id country, Id colony, Id queue,bool army,Id station) {
    Json result{{"valid", false}, {"reason", ""}, {"planet", InvalidId},
        {"humans", InvalidId}, {"roster_humans", InvalidId}, {"items", Json::array()},
        {"balances", Json::object()}, {"rng", Json::object()}};
    auto reject = [&](const std::string& reason) {
        result["reason"] = reason;
        return std::move(result);
    };
    if (!base || country == InvalidId || (colony==InvalidId)==(station==InvalidId) || queue == InvalidId)
        return reject("invalid_reference");
    const auto state = Pointer(base + sdk::glob::g_CurrentGameState);
    if (!state) return reject("no_game_state");
    Planet p{};
    Id owner{};
    if(station!=InvalidId){
        if(army)return reject("army_station_unverified");
        p.country_id=country;
        p.country=Resolve(base,sdk::db::CCountry,rt::CCountry_id,country);
        const auto yard=Resolve(base,sdk::db::CStarbase,rt::CStarbase_id,station);
#ifdef M56_PRODUCTION
        ai_player::starbase::Queues selected;
        if(!p.country||!ai_player::starbase::EffectiveQueues(base,yard,selected)||selected.ships!=queue)
            return reject("shipyard_queue_mismatch");
        p.queue_id=selected.ships;
#else
        if(!p.country||!yard||!Read(yard+ent::CStarbase::shipyard_build_queue,p.queue_id)||
           p.queue_id!=queue)return reject("shipyard_queue_mismatch");
#endif
        p.queue=Resolve(base,sdk::db::CConstructionQueue,rt::CConstructionQueue_id,p.queue_id);
        if(!p.queue||!Read(p.queue+ent::CConstructionQueue::owner,owner)||owner!=country)
            return reject("shipyard_payer_unverified");
        result["starbase_id"]=station;
    }else{
        const auto entry = ai_player::construction::RevalidateColony(base, country, colony, 0);
        if (!entry.reason.empty()) return reject(entry.reason);
        p = entry.target;
        if(p.carrier_type==0&&p.planet&&Read(p.planet+ent::CPlanet::owner,owner)&&owner==country)
            result["planet"]=p.carrier_id;
        else if(p.carrier_type==1&&p.ship)result["ship_id"]=p.carrier_id;
        else return reject("carrier_unverified");
        if(army){
            if(!Read(p.colony+ent::CColony::army_build_queue,p.queue_id)||p.queue_id!=queue)
                return reject("army_queue_mismatch");
            p.queue=Resolve(base,sdk::db::CConstructionQueue,rt::CConstructionQueue_id,p.queue_id);
            if(!p.queue||!Read(p.queue+ent::CConstructionQueue::owner,owner)||owner!=country)
                return reject("army_queue_unverified");
        }
    }
    if (!p.queue || p.queue_id != queue) return reject("queue_unresolved_or_foreign");
    // 0xBDC8FC..0xBDC90A can select a payer other than queue.owner.
    std::uint8_t custom{};
    Id payer{};
    if (!Read(p.queue + 0x50, custom) || custom > 1 ||
        !Read(p.queue + (custom ? 0x58 : 0x30), payer) || payer != country)
        return reject("payer_unverified");
    if (!membership(base, state, p, result)) return reject("controller_roster_unverified");
    if(auto why=queue_items(base,p,result["items"],army,station))return reject(why);
#ifdef M56_PRODUCTION
    // A ship purchase can refresh the three stale research mirrors even
    // when it only spends alloys. Capture the effective banks on both sides
    // of Execute, just like solo shipbuilding and template reinforcement.
    if (station!=InvalidId && result.at("humans")==0 && result.at("roster_humans")==0) {
        auto funds=ai_player::charge::Read(base,state,country);
        if (funds.balances.is_object()) {
            result["balances"]=std::move(funds.balances);
            result["balance_hours"]=funds.hours;
            result["research_mirror"]=std::move(funds.research_mirror);
        }
        // Missing funds evidence must not discard an observed queue insertion.
    } else
#endif
    if (!inventory(base, p, result["balances"])) return reject("inventory_unverified");
    result["rng"] = random_state(base, p);
    if (Pointer(base + sdk::glob::g_CurrentGameState) != state) return reject("game_state_changed");
    result["valid"] = true;
    return result;
}

// Preserve the original API for isolated snapshot consumers. The live callback
// uses capture_snapshot and the writer serializes signed raw balances exactly.
Json snapshot(Address base, Id country, Id colony, Id queue,bool army,Id station) {
    Json result=capture_snapshot(base,country,colony,queue,army,station);
    for (auto& amount : result.at("balances")) amount=std::to_string(amount.get<std::int64_t>());
    return result;
}
}
