#pragma once
#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <nlohmann/json.hpp>

namespace ai_player::template_retrofit {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
using J=nlohmann::json;
struct Evidence;
using Witness=std::shared_ptr<const Evidence>;

inline constexpr char Action[]="retrofit_fleet_template";
bool Profile(Ptr image) noexcept;
bool ValidRead(const J& args);
J Options(Ptr image,Id country,const J& args);
bool Prepare(Ptr image,Id country,const J& args,Ptr& command);
bool Decode(Ptr image,Ptr command,Id country,J& args);
bool Capture(Ptr image,Id country,const J& args,Witness& before);
bool Result(Ptr image,Id country,const J& args,const Witness& before,J& data);
std::string Execute(Ptr image,Id country,const J& args,J& data,const std::function<bool()>& live);
} // namespace ai_player::template_retrofit
