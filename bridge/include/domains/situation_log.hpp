#pragma once
#include <cstdint>
#include <nlohmann/json.hpp>

namespace ai_player::situation_log {
using Id=std::uint32_t;
using Address=std::uintptr_t;
using Json=nlohmann::json;
// A full reference must still belong to this country's active roster.
bool Active(Address image,Id country,Id id,Address instance)noexcept;
Json Summary(Address image,Id country,Id id,bool detail);
Json Exact(Address image,Id country,Id id);
void Approaches(Address image,Id country,Json& row,const Json& params);
}
