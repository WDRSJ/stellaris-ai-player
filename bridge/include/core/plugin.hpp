#pragma once

#include <windows.h>

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace ai_player {

enum class Mode { automatic, host, peer };

struct Settings {
    std::filesystem::path directory;
    std::string display_name = "DSH";
    std::chrono::milliseconds frame_budget{2};
    std::chrono::milliseconds request_timeout{10000};
    std::uint32_t page_size = 50;
    bool log_enabled = true;
    std::uint32_t tactical_days=10;
    bool reserved_wartime_pause = false;
    Mode mode = Mode::automatic;
};

Settings ReadSettings(HMODULE module);
bool MatchesBuild(std::uintptr_t image);
void Log(const Settings& settings, std::string_view line) noexcept;

}
