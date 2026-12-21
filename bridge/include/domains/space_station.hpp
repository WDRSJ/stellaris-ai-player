#pragma once
#include "domains/special_receipt.hpp"
#include "domains/fleet_native.hpp"

namespace ai_player::space {
std::string OrbitalClass(Address base,std::uint8_t value);
}
namespace ai_player::special_receipt {
bool StationReady(Ptr base) noexcept;
Watch ArmStation(Ptr base,Id country,Id fleet,Id ship,Id system,Id planet,const std::string& type,Id cls);
}
namespace ai_player::outpost::orbital {
using J=nlohmann::json;
using space::Address;
using space::Id;
J Discover(Address base,Id country,const J& params);
J Site(Address base,Id country,Id fleet,Id system,Id planet,std::string_view type,bool append,bool replace);
fleet_native::Result Submit(Address base,Id country,Id fleet,Id ship,Id system,Id planet,
                          bool append,bool replace,const J& quote,std::vector<Id>& ids,bool& full);
}
