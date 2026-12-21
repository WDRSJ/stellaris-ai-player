#include "core/plugin.hpp"

#include "sdk/access.hpp"
#include "sdk/stellaris_sdk.hpp"

#include <charconv>
#include <fstream>
#include <mutex>
#include <stdexcept>
#include <string>

namespace ai_player {
namespace {

std::string_view Trim(std::string_view text) {
    const auto begin = text.find_first_not_of(" \t\r");
    if (begin == text.npos) return {};
    return text.substr(begin, text.find_last_not_of(" \t\r") - begin + 1);
}

int BoundedInt(std::string_view text, int fallback, int lower, int upper) {
    int value = 0;
    const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
    if (error != std::errc{} || end != text.data() + text.size() || value < lower || value > upper) return fallback;
    return value;
}

}

Settings ReadSettings(HMODULE module) {
    std::wstring module_path(32768, L'\0');
    const DWORD length = GetModuleFileNameW(module, module_path.data(), static_cast<DWORD>(module_path.size()));
    if (!length || length == module_path.size()) throw std::runtime_error("Cannot locate plugin DLL directory");
    module_path.resize(length);

    Settings settings;
    settings.directory = std::filesystem::path(module_path).parent_path();
    const auto filename = settings.directory / L"config" / L"stellaris_ai_player.ini";
    std::ifstream file(filename, std::ios::binary);
    std::string line;
    std::string section;
    bool first = true;
    while (std::getline(file, line)) {
        if (first && line.starts_with("\xef\xbb\xbf")) line.erase(0, 3);
        first = false;
        const auto text = Trim(std::string_view(line).substr(0, line.find_first_of(";#")));
        if (text.empty()) continue;
        if (text.front() == '[' && text.back() == ']') {
            section = Trim(text.substr(1, text.size() - 2));
            continue;
        }
        const auto separator = text.find('=');
        if (separator == text.npos) continue;
        const auto key = Trim(text.substr(0, separator));
        const auto value = Trim(text.substr(separator + 1));
        if (section == "player" && key == "mode") {
            if (value == "auto") settings.mode = Mode::automatic;
            else if (value == "host") settings.mode = Mode::host;
            else if (value == "peer") settings.mode = Mode::peer;
            else throw std::runtime_error("Invalid [player] mode; expected auto, host or peer");
        } else if (section == "player" && key == "display_name" && !value.empty() && value.size() <= 120) {
            settings.display_name = value;
        } else if (section == "performance" && key == "main_thread_budget_ms") {
            settings.frame_budget = std::chrono::milliseconds(BoundedInt(value, 2, 1, 10));
        } else if (section == "performance" && key == "default_page_size") {
            settings.page_size = BoundedInt(value, 50, 1, 100);
        } else if (section == "connection" && key == "request_timeout_ms") {
            settings.request_timeout = std::chrono::milliseconds(BoundedInt(value, 10000, 1000, 30000));
        } else if (section == "clock" && key == "tactical_heartbeat_days") {
            settings.tactical_days=BoundedInt(value,10,1,90);
        } else if (section == "clock" && key == "wartime_micro_pause") {
            settings.reserved_wartime_pause = value == "true"; // Reserved, no time control in M4.1b.
        } else if (section == "log" && key == "enabled") {
            settings.log_enabled = value != "false";
        }
    }
    return settings;
}

bool MatchesBuild(std::uintptr_t image) {
    IMAGE_DOS_HEADER dos{};
    IMAGE_NT_HEADERS64 nt{};
    return image && engine::Read(image, dos) && dos.e_magic == IMAGE_DOS_SIGNATURE &&
           dos.e_lfanew > 0 && dos.e_lfanew < 65536 && engine::Read(image + dos.e_lfanew, nt) &&
           nt.Signature == IMAGE_NT_SIGNATURE && nt.FileHeader.Machine == IMAGE_FILE_MACHINE_AMD64 &&
           nt.OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC &&
           nt.FileHeader.TimeDateStamp == sdk::kExeTimestamp;
}

void Log(const Settings& settings, std::string_view line) noexcept {
    if (!settings.log_enabled) return;
    try {
        static std::mutex log_mutex;
        const std::lock_guard lock(log_mutex);
        const auto directory = settings.directory / L"logs";
        std::filesystem::create_directories(directory);
        std::ofstream file(directory / L"stellaris_ai_player.log", std::ios::app | std::ios::binary);
        file << line << '\n';
    } catch (const std::exception& error) {
        OutputDebugStringA(error.what());
    }
}

}
