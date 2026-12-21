#pragma once

#include "sdk/access.hpp"
#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string_view>

namespace ai_player {

namespace empire_reforms {class Watch;}

struct ResearchQueueView {
    std::uintptr_t technology{}, item{};
    std::uint32_t count{}, index{};
};

// Native 0x8FF190 walks 0x28-byte records. A special project can precede the
// selected technology. A queue containing only projects must not look empty.
inline std::optional<ResearchQueueView> ReadResearchQueue(std::uintptr_t status, std::size_t area,
    std::uintptr_t invalid_technology) {
    if (area >= 3) return {};
    ResearchQueueView result;
    const auto queue = status + 0x48 + area * 24;
    if (!engine::Read(queue + sdk::rt::CPdxArray_count, result.count) || result.count > 4096) return {};
    if (!result.count) return result;
    const auto data = engine::Pointer(queue + sdk::rt::CPdxArray_data);
    if (!data || !invalid_technology) return {};
    for (std::uint32_t i = 0; i < result.count; ++i) {
        const auto item = data + i * 0x28;
        const auto tech = engine::Pointer(item + sdk::ent::CTechQueueItem::technology);
        if (!tech) return {};
        if (tech == invalid_technology) {
            std::uint32_t project{};
            if (!engine::Read(item + sdk::ent::CTechQueueItem::special_project, project)
                || project == engine::InvalidId) return {};
            continue;
        }
        if (result.technology) return {}; // cannot attribute multiple valid technologies
        result.technology = tech;
        result.item = item;
        result.index = i;
    }
    return result;
}

// Read-only explanation of the finite-level branch at 0x8FF0EE..0x8FF13E.
// 0x8F9D62/80/84 and 0x8F9E20 establish the count, data, technology and level.
// This is diagnostic only. A false or unknown value never authorizes selection.
struct TechnologyLevel {
    std::int32_t level{},maximum{};
    bool capped() const {return maximum>=0&&level>=maximum;}
};
inline std::optional<TechnologyLevel> ReadTechnologyLevel(std::uintptr_t status,std::uintptr_t technology) {
    std::int32_t index{},entries{},slot{},count{};
    TechnologyLevel result;
    if(!status||!technology||!engine::Read(technology+0x528,result.maximum)||
       !engine::Read(technology+8,index)||index<0||
       !engine::Read(status+0x44,entries)||entries<0||entries>1000000)return {};
    if(index>=entries)return result;
    const auto lookup=engine::Pointer(status+0x38);
    if(!lookup||!engine::Read(lookup+4ull*index,slot))return {};
    if(slot<0)return result;
    const auto data=engine::Pointer(status+0x20);
    if(!data||!engine::Read(status+0x2c,count)||slot>=count||count>1000000)return {};
    const auto entry=data+0x28ull*slot;
    if(engine::Pointer(entry+0x10)!=technology||!engine::Read(entry+8,result.level)||result.level<0)return {};
    return result;
}
inline std::optional<bool> ResearchLevelCapReached(std::uintptr_t status, std::uintptr_t technology) {
    std::int32_t maximum{};
    if(!status||!technology||!engine::Read(technology+0x528,maximum))return {};
    if(maximum<0)return false;
    const auto level=ReadTechnologyLevel(status,technology);
    if(!level)return {};
    return level->capped();
}

// The queue predicate is for immediate submission. A failure with a busy
// queue says nothing about selection at the next open slot.
inline std::string_view ResearchBlocker(int valid, int met, int matching_area, bool busy, bool capped = false) {
    if (matching_area == 0) return "technology_area_mismatch";
    if (valid < 0 || matching_area < 0) return "native_validation_unavailable";
    if (valid == 1) return busy ? "research_slot_busy" : std::string_view{};
    if (capped) return "technology_level_cap_reached";
    if (met == 0) return "unmet_prerequisites";
    if (busy) return "research_slot_busy";
    return "native_research_validation_rejected";
}

// Busy slots fail the immediate queue predicate. A replacement is considered
// independently, and still needs an empty slot and a new native queue check
// after cancellation. Missing evidence never means "requirements met".
inline std::string_view ReplacementBlocker(std::string_view current,std::string_view key,
    bool ordinary,bool inPool,int matching,int met,std::optional<bool> capped,bool points) {
    if(!ordinary)return "ordinary_single_research_required";
    if(current.empty()||key.empty()||current==key)return "different_technology_required";
    if(!inPool)return "replacement_candidate_changed";
    if(matching!=1)return matching<0?"technology_area_unknown":"technology_area_mismatch";
    if(met!=1)return met<0?"prerequisites_unknown":"unmet_prerequisites";
    if(!capped)return "technology_level_unknown";
    if(*capped)return "technology_level_cap_reached";
    if(!points)return "research_points_unavailable";
    return {};
}

inline std::uintptr_t UniqueResearchCard(std::uintptr_t status,unsigned area,std::string_view key){
    if(area>=3||key.empty())return 0;
    const auto pool=status+0x108+24*area;
    const auto data=engine::Pointer(pool+sdk::rt::CPdxArray_data);
    std::uint32_t count{},again{};
    if(!data||!engine::Read(pool+sdk::rt::CPdxArray_count,count)||!count||count>4096)return 0;
    std::uintptr_t found{};
    for(std::uint32_t i=0;i<count;++i){
        const auto card=engine::Pointer(data+i*sizeof(std::uintptr_t));
        if(!card)return 0;
        if(engine::DefinitionKey(card)!=key)continue;
        if(found)return 0;
        found=card;
    }
    if(data!=engine::Pointer(pool+sdk::rt::CPdxArray_data)||
       !engine::Read(pool+sdk::rt::CPdxArray_count,again)||again!=count)return 0;
    return found;
}

nlohmann::json QueryOwnedColony(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id,
    std::uint32_t planet, std::uint32_t colony_id);

nlohmann::json ResearchLedger(std::uintptr_t base,std::uintptr_t country,std::uint32_t country_id,
    const nlohmann::json& filters,std::uint32_t offset,std::uint32_t limit);
bool ValidResearchLedger(const nlohmann::json& filters);

nlohmann::json QueryEconomyResearch(std::uintptr_t base, std::uintptr_t country,
    std::uint32_t country_id, std::string_view method, std::uint32_t offset, std::uint32_t limit,
    bool include_resource_capacity = true);

bool ReadResearchItemAmounts(std::uintptr_t base, std::uintptr_t item, std::uintptr_t country,
    std::uint32_t country_id, std::int64_t& progress, std::int64_t& total_cost) noexcept;

nlohmann::json QueryResourceDeficits(std::uintptr_t base, std::uintptr_t country, std::uint32_t country_id);
nlohmann::json QuerySpeciesBrowser(std::uintptr_t base,std::uintptr_t country,std::uint32_t country_id,
    const nlohmann::json& parameters,std::uint32_t offset,std::uint32_t limit,bool default_enabled,bool uplift_enabled);
nlohmann::json QuerySpeciesModification(std::uintptr_t base,std::uintptr_t country,std::uint32_t country_id,
    const nlohmann::json& parameters,std::uint32_t offset,std::uint32_t limit);
nlohmann::json ExecuteDeleteSpeciesTemplate(std::uintptr_t base,std::uint32_t country_id,std::uint32_t species_id,
    const nlohmann::json& parameters,const std::function<bool()>& live);
nlohmann::json ExecuteSpeciesTemplate(std::uintptr_t base,std::uint32_t country_id,std::uint32_t species_id,
    const nlohmann::json& parameters,const std::function<bool()>& live,empire_reforms::Watch* watch=nullptr,
    std::uint64_t order_scope=0,std::string_view operation={});

nlohmann::json ResourceStorage(std::uintptr_t base,std::uintptr_t country,std::uintptr_t definition,
    std::optional<std::int64_t> balance);

} // namespace ai_player
