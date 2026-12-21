#pragma once
#include <cstdint>
#include <functional>
#include <nlohmann/json.hpp>

namespace ai_player::design_component_edit { struct Prepared; }
namespace ai_player::design_draft {
using Callback=std::function<nlohmann::json(std::uintptr_t,const design_component_edit::Prepared*)>;
const char* ProfileFailure(std::uintptr_t base) noexcept;
bool Available(std::uintptr_t base) noexcept;
// Callback borrows an isolated command only for its synchronous invocation.
// The caller must check the entire collection for replacement conflicts,
// and enforce write permission and post-submit readback if submitting.
nlohmann::json Validate(std::uintptr_t base,std::uint32_t country,const nlohmann::json& params,
    const Callback& commit={});
// ValidatePaired never transfers ownership. PreparePaired transfers only a
// validated native heap clone. The caller retains ownership until submission.
nlohmann::json ValidatePaired(std::uintptr_t base,std::uint32_t country,const nlohmann::json& params);
nlohmann::json PreparePaired(std::uintptr_t base,std::uint32_t country,const nlohmann::json& params,std::uintptr_t& command);
bool CloneProfile(std::uintptr_t base) noexcept;
}

