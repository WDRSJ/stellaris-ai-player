#pragma once
#include <array>
#include <cstdint>
#include <string_view>
#include <nlohmann/json.hpp>

namespace ai_player::fleet_automation {
using J=nlohmann::json;
using Settings=std::uint16_t;
// CAutomateFleetOrder::Write (E104AC..E10685). Each row denotes one
// native setting, in bit order, not an action selection or priority.
inline constexpr std::array<std::string_view,10> names{
    "explore","survey","anomalies","astral_rifts","digsites","gravity_snares","special_projects",
    "mining_stations","research_stations","observation_posts"
};
// 13A5545..13A55D2 and 13A4A12 insert the same Special Projects
// checkbox on both science and construction ships.
inline constexpr Settings Survey=2,Projects=0x40,Science=0x7F,Construction=0x380|Projects,All=Science|Construction;
inline Settings Mask(const J& args) {
    const auto list=args.find("automation_options");
    if(list==args.end())return Survey;
    if(!list->is_array()||list->empty()||list->size()>names.size())return 0;
    Settings settings{};
    for(const auto& item:*list){
        if(!item.is_string())return 0;
        const auto& text=item.get_ref<const std::string&>();
        size_t bit{};
        while(bit<names.size()&&names[bit]!=text)++bit;
        if(bit==names.size()||(settings&(1u<<bit)))return 0;
        settings|=static_cast<Settings>(1u<<bit);
    }
    return settings;
}
inline J Options(Settings settings) {
    J selected=J::array();
    for(size_t bit=0;bit<names.size();++bit)if(settings&(1u<<bit))selected.push_back(names[bit]);
    return selected;
}
}
