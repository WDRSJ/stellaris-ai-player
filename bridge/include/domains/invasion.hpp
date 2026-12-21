#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <set>
#include <nlohmann/json.hpp>
namespace ai_player::invasion {
struct Trace;
using Watch=std::shared_ptr<Trace>;
bool InstallObservers(std::uintptr_t base);
void DisableObservers();
// Classification is based on today's controller, including occupied colonies.
bool Action(std::uintptr_t base,std::uint32_t country,std::uint32_t planet,bool& invade);
Watch Capture(std::uintptr_t base,std::uint32_t country,std::uint32_t fleet,std::uint32_t planet,
    bool invade,bool append,bool replace,const std::set<std::uint32_t>& manifest,const Watch& prior={});
bool Accept(std::uintptr_t base,const Watch&,nlohmann::json& receipt);
nlohmann::json Observe(std::uintptr_t base,const Watch&);
nlohmann::json Options(std::uintptr_t base,std::uint32_t country,const nlohmann::json& params);
bool SubmissionProfile(std::uintptr_t base) noexcept;
nlohmann::json Submit(std::uintptr_t base,std::uint32_t country,std::uint32_t army,std::uint32_t fleet,
    std::uint32_t planet,bool invade,const std::function<bool()>& live,
    bool append=false,bool replace=false,Watch* watch=nullptr);
}
