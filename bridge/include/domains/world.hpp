#pragma once

#include <nlohmann/json.hpp>

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ai_player {

namespace event_source { struct Page; }
nlohmann::json ReadOpenPlayerEventState(const event_source::Page& page, std::uint32_t country_id);
nlohmann::json ReadOpenPlayerEventState(std::uintptr_t base, std::uint32_t country_id);

// Main-thread queries for a country resolved in the active game session.
nlohmann::json QueryWorld(std::uintptr_t base, std::uintptr_t country,
    std::uint32_t country_id, std::string_view method, std::uint32_t offset, std::uint32_t limit,
    bool projects_only = false, std::uint32_t project_id = UINT32_MAX,
    bool check_choices = false, bool paired = false, bool pairedNationalProject = false, bool pairedFleetProject = false);

namespace projects {

nlohmann::json TimedAlert(std::uintptr_t image,std::uintptr_t actor,std::uint32_t country,
    std::uintptr_t instance,std::uint32_t project,std::int32_t daysLeft,bool multiplayer);
std::uint64_t ObserveProject(std::uintptr_t image,std::uintptr_t world,std::uintptr_t actor,
    std::uint32_t country,std::uintptr_t instance,std::uint32_t project) noexcept;
std::optional<std::uint32_t> TerminalState(std::uintptr_t image,std::uintptr_t world,std::uintptr_t actor,
    std::uint32_t country,std::uintptr_t instance,std::uint32_t project,std::uint64_t ticket) noexcept;
void ClearProjectObservations() noexcept;

struct PairedResearch {
    std::uintptr_t world{},countryObject{},instance{};
    std::uint32_t country{},project{};
    std::string key;
    nlohmann::json upfrontCost;
    std::uint64_t ticket{};
    std::uintptr_t definition{};
};
bool ResearchProfile(std::uintptr_t base) noexcept;
std::optional<bool> ResearchQueued(std::uintptr_t base,std::uint32_t country,std::uint32_t id,
    std::uintptr_t& instance,std::string& key);
bool PreparePairedResearch(std::uintptr_t base,std::uint32_t country,const nlohmann::json& args,
    std::uintptr_t& command,nlohmann::json& canonical,nlohmann::json& result);
bool DecodePairedResearch(std::uintptr_t base,std::uint32_t country,std::uintptr_t command,nlohmann::json& canonical);
bool CapturePairedResearch(std::uintptr_t base,std::uint32_t country,const nlohmann::json& canonical,PairedResearch& state);
nlohmann::json ReadPairedResearch(std::uintptr_t base,const PairedResearch& state);

bool InstallCollectReadback(std::uintptr_t base) noexcept;
void RemoveCollectReadback() noexcept;

struct PairedCollect {
    std::uintptr_t world{},actor{},fleetObject{};
    std::uint64_t firstEffect{};
    std::uint32_t country{},fleet{};
    struct Project {
        std::uint32_t id{},order{UINT32_MAX};
        std::uintptr_t instance{};
        std::uintptr_t definition{};
        std::uint32_t locationKind{UINT32_MAX},location{UINT32_MAX},debris{UINT32_MAX};
        bool effectReturned{},activeSeen{};
    };
    std::vector<Project> targets;
    std::vector<std::uint32_t> precedingOrders;
    std::vector<std::uint32_t> precedingTokens;
    std::uint32_t mode{},system{UINT32_MAX},requested{UINT32_MAX},candidateCount{},missing{};
    bool accepted{};
};
nlohmann::json SystemProjects(std::uintptr_t base,std::uint32_t country,const nlohmann::json& params,
                              std::uint32_t hours,bool paired,bool pairedCollect);
nlohmann::json DescribeCollect(const nlohmann::json& compact);
bool CollectReadbackProfile(std::uintptr_t base) noexcept;
bool PreparePairedCollect(std::uintptr_t base,std::uint32_t country,const nlohmann::json& args,
    std::uintptr_t& command,nlohmann::json& canonical,nlohmann::json& result);
bool DecodePairedCollect(std::uintptr_t base,std::uint32_t country,std::uintptr_t command,nlohmann::json& canonical);
bool CapturePairedCollect(std::uintptr_t base,std::uint32_t country,const nlohmann::json& canonical,PairedCollect& state);
bool AcceptPairedCollect(std::uintptr_t base,PairedCollect& state,nlohmann::json& effect);
nlohmann::json FollowPairedCollect(std::uintptr_t base,PairedCollect& state);

// CollectData uses a fleet order. A national research project uses Watch below.
class CollectWatch {
public:
    nlohmann::json Start(std::uintptr_t base, std::uint32_t country, std::uint64_t orderScope,
        const std::string& operation, const nlohmann::json& arguments, const std::function<bool()>& live);
    void Sample(std::uintptr_t base, std::uint32_t country, std::uint64_t orderScope,
        std::string_view date, nlohmann::json& events);
private:
    struct Entry {
        std::uint64_t orderScope{};
        std::string operation;
        PairedCollect state;
        nlohmann::json receipt,last;
    };
    static nlohmann::json Observe(std::uintptr_t base, Entry& entry);
    std::vector<Entry> entries;
};

class Watch {
public:
    nlohmann::json Start(std::uintptr_t base, std::uint32_t country, std::uint64_t order_scope,
        const std::string& operation, const nlohmann::json& arguments, const std::function<bool()>& live);
    nlohmann::json Read(std::uintptr_t base, std::uint32_t country, std::uint64_t order_scope,
        std::string_view operation) const;
    void Sample(std::uintptr_t base, std::uint32_t country, std::uint64_t order_scope,
        std::string_view date, nlohmann::json& events);
private:
    struct Entry {
        std::uint32_t country{}, project{}, previous_status{};
        std::uint64_t order_scope{};
        std::uintptr_t instance{};
        std::string operation, key;
        std::string emitted_phase;
        nlohmann::json last_sample;
        std::uintptr_t world{},actor{};
        std::uint64_t ticket{};
        std::uintptr_t definition{};
    };
    std::vector<Entry> entries;
};

} // namespace projects

} // namespace ai_player
