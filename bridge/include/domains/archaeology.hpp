#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <vector>
#include <nlohmann/json.hpp>

namespace ai_player::archaeology {
bool Excavator(std::uintptr_t image,std::uint32_t country,std::uint32_t site,std::uint32_t& fleet) noexcept;
bool InstallReadback(std::uintptr_t image) noexcept;
void RemoveReadback() noexcept;
bool ReadArgument(const nlohmann::json& parameters,const std::string& key,const nlohmann::json& value);
// One country-scoped observation. No option rendering, command preparation
// or order validation. Only an exact visible site's own open events qualify.
nlohmann::json Attention(std::uintptr_t image,std::uint32_t country);
nlohmann::json Page(std::uintptr_t image,std::uint32_t country,const nlohmann::json& parameters,
    std::uint32_t offset,std::uint32_t limit,bool singlePlayer,bool pairedWrite=false,bool pairedChoice=false);

struct PairedExcavation {
    std::uintptr_t world{},siteObject{},fleetObject{},definition{};
    std::uint64_t firstWitness{};
    std::uint32_t country{},site{},fleet{},order{};
};
bool PairedProfile(std::uintptr_t image) noexcept;
bool PreparePaired(std::uintptr_t image,std::uint32_t country,const nlohmann::json& args,std::uintptr_t& prepared,
    nlohmann::json& canonical,nlohmann::json& result);
bool DecodePaired(std::uintptr_t image,std::uint32_t country,std::uintptr_t command,nlohmann::json& canonical);
bool CapturePaired(std::uintptr_t image,std::uint32_t country,const nlohmann::json& canonical,PairedExcavation& state);
nlohmann::json FollowPaired(std::uintptr_t image,const PairedExcavation& state);

struct PairedArchive {
    std::uintptr_t world{},siteObject{},eventRow{},open{},handle{},definition{};
    std::uint32_t country{},site{},event{},definitionId{};
    std::string text;
    bool rift{};
    bool operator==(const PairedArchive&) const = default;
};
bool PairedChoiceProfile(std::uintptr_t image) noexcept;
bool PairedRiftProfile(std::uintptr_t image) noexcept;
bool PreparePairedArchive(std::uintptr_t image,std::uint32_t country,const nlohmann::json& args,
    std::uintptr_t& command,nlohmann::json& canonical,PairedArchive& capture);
bool DecodePairedArchive(std::uintptr_t image,std::uint32_t country,std::uintptr_t command,nlohmann::json& canonical,
    PairedArchive* capture=nullptr);
bool ConfirmPairedArchive(std::uintptr_t image,const PairedArchive& state,std::uint32_t source,
    std::uint32_t sequence,nlohmann::json& result);
void ResetPairedArchive() noexcept;
bool PreparePairedSelection(std::uintptr_t image,std::uint32_t country,const nlohmann::json& args,
    std::uintptr_t& command,nlohmann::json& result);
bool PairedSelectionPayload(std::uintptr_t image,std::uint32_t country,std::uintptr_t command,std::uint32_t event,
    std::uint32_t definition,std::uint32_t option,std::uint32_t source,std::uint32_t& site,
    std::uint32_t& archiveSequence,bool& rift) noexcept;
std::uintptr_t PairedSelectionEvent(std::uintptr_t image,std::uint32_t country,std::uint32_t event,std::uint32_t definition,
    std::uint32_t option,std::uint32_t site,std::uint32_t source,std::uint32_t archiveSequence,bool rift) noexcept;

class Watch {
public:
    nlohmann::json Start(std::uintptr_t image,std::uint32_t country,std::uint64_t orderScope,const std::string& operationId,
        const nlohmann::json& parameters,const std::function<bool()>& stillAuthorized);
    nlohmann::json ResolveChoice(std::uintptr_t image,std::uint32_t country,std::uint64_t orderScope,
        const std::string& operationId,const nlohmann::json& parameters,const std::function<bool()>& stillAuthorized);
    void Sample(std::uintptr_t image,std::uint32_t country,std::uint64_t orderScope,const std::string& date,nlohmann::json& events);
private:
    struct Tracked {
        std::uint32_t country,fleet,site,order;
        std::uint64_t orderScope;
        std::uint64_t firstWitness;
        std::uintptr_t world;
        std::uintptr_t fleetObject,siteObject,definition;
        std::int32_t startChapter,chapter;
        std::int64_t days;
        std::string operationId;
        bool witnessed{},active{},assigned{},contributed{};
        unsigned missing{};
    };
    std::vector<Tracked> pending;
    struct Selection {
        std::uint32_t country,site,event,index;
        std::uint64_t orderScope;
        std::uintptr_t siteObject,open,handle;
        std::string archivedBy;
        bool archiveConfirmed{},attemptedSelection{},rift{};
    };
    std::vector<Selection> selections;
};
}
