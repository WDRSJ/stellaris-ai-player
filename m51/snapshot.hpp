#pragma once

#include <cstdint>
#include <nlohmann/json.hpp>

namespace m51 {
// Serial game thread only. Readability is NOT authorization or proof of MP health.
nlohmann::json capture_snapshot(std::uintptr_t base, std::uint32_t country, std::uint32_t colony, std::uint32_t queue,bool army=false,std::uint32_t station=UINT32_MAX);
nlohmann::json snapshot(std::uintptr_t base, std::uint32_t country, std::uint32_t colony, std::uint32_t queue,bool army=false,std::uint32_t station=UINT32_MAX);
}
