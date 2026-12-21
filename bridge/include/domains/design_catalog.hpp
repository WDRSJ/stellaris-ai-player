#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <nlohmann/json.hpp>
namespace ai_player::design_catalog {
struct HullAccess {
    std::uintptr_t object{};
    bool known{},designable{},unlocked{},eligible{},selectable{};
};
HullAccess Hull(std::uintptr_t base,std::uint32_t country,std::string_view key);
// Valid only for the current read callback. Never persist a template pointer.
std::map<std::string,std::uintptr_t,std::less<>> ComponentsByKey(std::uintptr_t base);
std::uintptr_t Component(std::uintptr_t base,std::string_view key);
nlohmann::json Options(std::uintptr_t base,std::uint32_t country,const nlohmann::json& params);
}
