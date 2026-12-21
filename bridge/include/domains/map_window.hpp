#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

namespace ai_player::map_window {
using Member=std::array<std::uint32_t,3>;
// A cursor pins the order of the known systems, never their intel or legal
// actions. A new read rebuilds the graph and must still pass country checks.
struct Window {
    std::uintptr_t world{},actor{};
    std::uint32_t country{};
    std::string filters;
    std::vector<Member> order;

    bool operator==(const Window&) const = default;
};
inline std::string Bind(Window value,const std::string& prior){
    struct Entry {std::string token;Window value;};
    static std::mutex lock;
    static std::deque<Entry> windows;
    static std::uint64_t sequence{};
    std::lock_guard guard(lock);
    for(auto it=windows.begin();it!=windows.end();++it){
        if(!prior.empty()&&it->token!=prior)continue;
        if(it->value!=value)continue;
        std::rotate(it,it+1,windows.end());
        return windows.back().token;
    }
    if(!prior.empty()||value.order.size()>65536)return {};
    const auto now=std::chrono::steady_clock::now().time_since_epoch().count();
    auto token="map-"+std::to_string(static_cast<std::uint64_t>(now))+"-"+std::to_string(++sequence);
    if(windows.size()>=12)windows.pop_front();
    windows.push_back({token,std::move(value)});
    return token;
}
} // namespace ai_player::map_window
