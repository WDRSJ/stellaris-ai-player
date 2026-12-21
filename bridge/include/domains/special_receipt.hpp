#pragma once
#include "domains/space.hpp"
#include <memory>

namespace ai_player::special_receipt {
using Ptr=std::uintptr_t;
using Id=std::uint32_t;
struct Entry;
using Watch=std::shared_ptr<Entry>;
bool Install(Ptr base) noexcept;
bool Ready(Ptr base) noexcept;
void Remove() noexcept;
// One watch per accepted intent. The registry stores weak references only.
Watch Arm(Ptr base, Id country, Id fleet, Id ship, Id system, const std::string& type);
Watch WatchExisting(Ptr base,Id country,Id fleet,Id ship,const space::OrderSnapshot& order);
struct Capture {
    explicit Capture(const Watch& next) noexcept;
    ~Capture();
    Capture(const Capture&)=delete;
    Capture& operator=(const Capture&)=delete;
private:
    Watch saved;
};
nlohmann::json Describe(const Watch& watch);
// Game-thread only. Reopen an originally returned station ship or confirm
// removal of the specific refunded order while its builder still exists.
void RefreshStation(const Watch& watch);
bool Matches(const Watch& watch,Id native) noexcept;
bool HasTerminalEvidence(const Watch& watch);
}
