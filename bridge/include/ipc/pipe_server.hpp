#pragma once

#include <windows.h>

#include "core/authority.hpp"
#include <functional>
#include <nlohmann/json.hpp>

namespace ai_player {

struct PipeConnected {
    std::function<bool()> probe;
    authority::Connection lease;
    bool operator()() const { return authority::Live(lease) && probe(); }
};
using RequestHandler = std::function<nlohmann::json(nlohmann::json, const PipeConnected&)>;

// Each client occupies a worker. Stop and suspension cancel pending read I/O.
void ServePipe(HANDLE stop_event, HANDLE suspended_event, const RequestHandler& handler);

}
