#pragma once
#include "domains/space.hpp"
#include <memory>
#include <set>

namespace ai_player::fleets::survey_receipt {
struct Run;
using Watch=std::shared_ptr<Run>;
using Holder=std::pair<std::uint32_t,std::uint32_t>;
Watch Bind(std::uintptr_t image,std::uint32_t country,std::uint32_t fleet,std::uint32_t ship,
           std::uint32_t system,std::uint32_t planet,const std::vector<std::uint32_t>& native) noexcept;
// The active batch has at most 100 entries. The caller retains committed
// references across native batches when the original system has more bodies.
nlohmann::json Read(const Watch& watch,std::set<Holder>* accumulated=nullptr,std::uint32_t* last=nullptr);
}
