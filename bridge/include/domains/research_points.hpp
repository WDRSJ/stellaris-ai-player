#pragma once
#include "domains/economy_research.hpp"
#include <limits>

namespace ai_player::research_points {
using Ptr=std::uintptr_t;
using Amount=std::int64_t;
using Json=nlohmann::json;
// Profile 4.6.2, CTechQueueItem::GetProgress (8F978F..8F97F0). Read the
// saved technology pool separately because after cancellation the queue
// item is no longer valid. The general area bank is a different balance.
static_assert(sdk::kExeTimestamp==0x6B12A621 && sdk::ent::CCountry::tech_status==0x1aa0);
inline std::optional<Amount> Saved(Ptr status,Ptr technology) {
    Ptr data{}; std::int32_t count{};
    if (!technology || !status || !engine::Read(status+0xbc,count) || count<0 || count>65536 ||
        !engine::Read(status+0xb0,data) || (count && !data)) return {};
    Amount saved{}; bool found=false;
    for (std::int32_t i=0;i<count;++i) {
        const auto row=data+16ull*i;
        Ptr key{};
        if (!engine::Read(row,key) || !key) return {};
        if (key!=technology) continue;
        if (found || !engine::Read(row+8,saved) || saved<0) return {};
        found=true;
    }
    std::int32_t size{};
    if (engine::Pointer(status+0xb0)!=data || !engine::Read(status+0xbc,size) || count!=size) return {};
    return saved;
}
struct Amounts {
    Amount queued{},saved{};
    Amount total() const {return queued+saved;}
    Json ToJson() const {
        return {{"queued_raw",queued},{"saved_raw",saved},{"progress_raw",total()},
            {"progress",total()/100000.0},{"scale",100000}};
    }
};
inline std::optional<Amounts> Active(Ptr status,Ptr item,Ptr technology) {
    const auto saved=Saved(status,technology);
    Amount queued{};
    if (!saved || !item || engine::Pointer(item+sdk::ent::CTechQueueItem::technology)!=technology ||
        !engine::Read(item+0x10,queued) || queued<0 ||
        queued>(std::numeric_limits<Amount>::max)()-*saved) return {};
    return Amounts{queued,*saved};
}
namespace detail {
using engine::Pointer;
using engine::Read;
using engine::InvalidId;
inline std::optional<std::int64_t> bank(Ptr status,unsigned area){
    std::int64_t value{};
    if(!Read(status+sdk::ent::CTechnologyStatus::stored_techpoints+8*area,value)||value<0)return {};
    return value;
}
// The native event may also carry projects. Save plain values, including
// each project's position and progress. No item address survives execution.
inline Json researchSlot(Ptr base,Ptr status,unsigned i){
    const auto invalid=Pointer(base+0x3358040);
    const auto q=ReadResearchQueue(status,i,invalid);
    const auto stored=bank(status,i);
    if(!q||!stored)return nullptr;
    const auto root=status+0x48+24*i;
    const auto data=Pointer(root+sdk::rt::CPdxArray_data);
    Json out={{"count",q->count},{"stored_raw",*stored},{"projects",Json::array()}};
    if(q->count&&(!data||!invalid))return nullptr;
    for(std::uint32_t j=0;j<q->count;++j){
        const auto item=data+0x28ull*j;
        const auto tech=Pointer(item+sdk::ent::CTechQueueItem::technology);
        std::uint32_t project{},start{};
        std::int64_t amount{};
        if(!Read(item+sdk::ent::CTechQueueItem::special_project,project)||
           !Read(item+0x24,start)||!Read(item+0x10,amount)||amount<0)return nullptr;
        if(tech==invalid){
            if(project==InvalidId)return nullptr;
            out["projects"].push_back(Json::array({j,project,start,amount}));
        }else{
            const auto key=engine::DefinitionKey(tech);
            const auto saved=research_points::Saved(status,tech);
            if(!tech||q->item!=item||tech!=q->technology||!saved||key.empty()||key.size()>256||project!=InvalidId)
                return nullptr;
            out.update({{"slot",j},{"tech_key",key},{"start",start},{"saved_raw",*saved},{"queued_raw",amount}});
        }
    }
    std::uint32_t count{};
    if(!Read(root+sdk::rt::CPdxArray_count,count)||count!=q->count||
       Pointer(root+sdk::rt::CPdxArray_data)!=data)return nullptr;
    return out;
}
}
using detail::bank;
using detail::researchSlot;
}
