#pragma once
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>
#include <nlohmann/json.hpp>
namespace ai_player::designs {
// The host recipe and the native command layout are measured separately.
// Paired evidence also carries an independent source/reference snapshot.
inline constexpr unsigned PairedRecipeBytes=64u*1024;
inline constexpr unsigned PairedLayoutBytes=96u*1024;
inline constexpr unsigned PairedReferenceBytes=256u*1024;
inline constexpr unsigned PairedWitnessBytes=512u*1024;
struct Name {
    std::string key,display;
    std::uint32_t owner_type{};
    std::string issue;
    bool literal{},verified_empty{};
    bool operator==(const Name&) const = default;
};
// Every full reference, even an unnamed design, must reach native comparison.
std::optional<std::map<std::uint32_t,Name>> Names(std::uintptr_t base,std::uint32_t country,
    nlohmann::json* diagnostics=nullptr);
bool MatchesNameStorage(std::uintptr_t object,const Name& expected);
nlohmann::json DraftSource(std::uintptr_t base,std::uint32_t country,std::uint32_t id);
// Plain data only. A draft's address never escapes the lifetime of its command.
nlohmann::json DraftLayout(std::uintptr_t base,std::uintptr_t object);
nlohmann::json LiveLayout(std::uintptr_t base,std::uint32_t id);
nlohmann::json CurrentSource(std::uintptr_t base,std::uint32_t country,std::uint32_t id);
std::optional<double> Power(std::uintptr_t base,std::uintptr_t stage);
void BindVersions(std::string_view session,std::string_view player);
bool MatchesVersion(std::uintptr_t base,std::uint32_t country,std::uint32_t id,std::string_view expected);
// Internal consistency checks must not replace a quotation already issued
// to a player, especially when the same design ID has changed its layout.
nlohmann::json CheckMilitaryQuote(std::uintptr_t base,std::uint32_t country,std::uint32_t yard,std::uint32_t id);
void RememberBuild(std::uintptr_t base,std::uint32_t country,std::uint32_t yard,std::uint32_t species,
                   std::uint32_t id,nlohmann::json& quote);
std::uint32_t ResolveBuild(std::uintptr_t base,std::uint32_t country,std::uint32_t yard,std::uint32_t species,
                           std::uint32_t id,nlohmann::json& receipt);
using HullsByClass=std::map<std::string,std::vector<std::uint32_t>>;
std::optional<HullsByClass> OwnedHulls(std::uintptr_t base,std::uint32_t country);
// Full ID authorization is established by design_pair::survey.
nlohmann::json LayoutPage(std::uintptr_t base,std::uint32_t country,std::uint32_t design,
    const nlohmann::json& params,bool current);
nlohmann::json List(std::uintptr_t base,std::uint32_t country,const nlohmann::json& params);
// Caller must first establish a live link to this full ID from an owned
// ship, template or queue. This function never grants write authority.
nlohmann::json ReferencedDesign(std::uintptr_t base,std::uint32_t country,std::uint32_t id);
bool InstallHistory(std::uintptr_t base) noexcept;
void ObserveCountry(std::string_view session,std::uint32_t country);
nlohmann::json Lineage(std::uintptr_t base,std::uint32_t country,std::uint32_t id);
struct ReplacementCursor { std::uint64_t generation{},position{}; };
ReplacementCursor MarkReplacements(std::uintptr_t base,std::uint32_t country);
bool AutomaticSuccessor(std::uintptr_t base,std::uint32_t country,ReplacementCursor checkpoint,
                        std::uint32_t ordered,std::uint32_t installed);
class Watch {
    std::uint32_t country_=UINT32_MAX;
    std::optional<std::map<std::uint32_t,nlohmann::json>> previous_;
public:
    void Sample(std::uintptr_t base,std::uint32_t country,const std::string& date,nlohmann::json& events);
};
} // namespace ai_player::designs
