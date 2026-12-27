#pragma once

#include <cstdint>
#include <atomic>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <nlohmann/json.hpp>

namespace ai_player::host_session {
using Address = std::uintptr_t;
using Json = nlohmann::json;

// A new galaxy can briefly expose the final calendar before initialization.
// Compare independent host samples without advancing the simulation. Native
// addresses and local player identity stay here, never in a client receipt.
struct PausedOpening {
    struct Frame {
        std::string scope,campaign,date;
        std::uint64_t lifecycle{};
        Address state{},idler{},actor{},colony{},carrier{};
        std::uint32_t country{},capital{};
        bool operator==(const Frame&) const = default;
    };
    std::optional<Frame> candidate;
    std::uint64_t first{},last{};
    unsigned samples{};
    bool Observe(const std::optional<Frame>& frame,std::uint64_t now) {
        if(!frame){*this={};return false;}
        if(candidate!=frame||now<last||now-last>5000){
            candidate=frame;first=last=now;samples=1;
        }else if(now-last>=500){
            last=now;++samples;
        }
        return samples>=3&&last-first>=2000;
    }
};

// One host-owned clock run, observed on safe presentation frames. The
// operation outlives its MCP wait, but cannot cross worlds or host processes.
struct Advance {
    using Connection=std::shared_ptr<std::atomic_bool>;
    std::string operation;
    Connection client;
    Address state{},idler{};
    std::uint64_t generation{},started{},deadline{};
    std::uint32_t first{},last{},target{},speed{},requestedSpeed{},approachDays{};
    bool armed{},hasTarget{};
    Json Begin(Address image,const Json& params,std::uint64_t epoch,const std::string& id,
               const Connection& writer,bool pending);
    void Sample(Address image,std::uint64_t epoch,bool pending,bool interrupt,Json& receipt);
    void End();
};
Json ClockState(Address image);
Json State(Address image);
bool PublishRole(const std::filesystem::path& plugin,std::string_view role,
                 std::uint64_t generation,std::string_view build) noexcept;
Json GalaxyState(Address image);
Json PresetState(Address image,const Json& params);
bool InstallPresetHandoff(Address image) noexcept;
std::string PresetHandoffDiagnostic();
bool FinishPresetHandoff(std::string_view key,std::string_view source) noexcept;
void CancelPresetHandoff() noexcept;
bool FinishRandomStart(Address image) noexcept;
Json Execute(Address image, const Json& params, const std::atomic_bool* connection);
}
