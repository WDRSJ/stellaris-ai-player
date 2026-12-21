#pragma once

#include <nlohmann/json.hpp>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace ai_player::colonizer_build {
using Id = std::uint32_t;
using Address = std::uintptr_t;
using Json = nlohmann::json;

struct Launch;
bool Launched(const std::shared_ptr<Launch>& ticket) noexcept;
struct Order {
    Id country{UINT32_MAX}, starbase{UINT32_MAX}, design{UINT32_MAX}, species{UINT32_MAX};
    Id queue{UINT32_MAX}, item{UINT32_MAX}, system{UINT32_MAX}, ship{UINT32_MAX}, fleet{UINT32_MAX};
    std::vector<Id> previous_items, previous_ships;
    bool observed{}, conflict{}, submitted{}, military{};
    std::shared_ptr<Launch> launch;
    // military selects the standard factory, as distinct from colony data.
    // The native standard factory also builds non-colonizer civilian ships.
    std::uint8_t ordinaryClass{};
};

inline std::uint8_t OrdinaryClass(std::string_view role) noexcept{
    return role.empty()?0:role=="science"?3:role=="constructor"?1:
        role=="military_special"?11:role=="cultural_envoy"?14:255;
}
inline const char* OrdinaryRole(std::uint8_t cls) noexcept{
    return !cls?"military":cls==3?"science":cls==1?"constructor":
        cls==11?"military_special":cls==14?"cultural_envoy":"unsupported";
}
inline bool StandardHull(std::uint8_t cls) noexcept {return cls==0||cls==1||cls==3||cls==11||cls==14;}
bool OrdinaryPayload(Address base,Address buildable,std::uint8_t cls) noexcept;
void BindPairedValidation(Address image) noexcept;
bool PreparePaired(Address base,Id country,Id starbase,Id design,Id species,Address& command,Json& quote,std::string_view role={});
bool MatchPaired(Address base,Address buildable,Id starbase,Id design,Id species,std::uint8_t cls=0) noexcept;
bool WatchPaired(Address base,Order& order);
Json ReadPaired(Address base,Order& order);
bool Available(Address base) noexcept;
bool Install(Address base) noexcept;
bool DeliveryHookAvailable() noexcept;
bool MilitaryAvailable(Address base) noexcept;
bool MilitaryDeliveryAvailable() noexcept;
bool MilitaryPayload(Address base, Address buildable) noexcept;
Json MilitaryOptions(Address base, Id country, Id offset, Id limit,
                     Id starbase = UINT32_MAX, Id design = UINT32_MAX,std::string_view role={},Id system=UINT32_MAX);
std::optional<bool> CanBuildMilitary(Address base, Id country);
std::string SubmitMilitary(Address base, Id country, Id starbase, Id design, Order& order, Json& receipt, std::string_view role={});
void Remove() noexcept;
Json Options(Address base, Id country, const std::vector<Id>& species, Id offset, Id limit,
             Id starbase = UINT32_MAX, Id design = UINT32_MAX, Id only_species = UINT32_MAX,Id system=UINT32_MAX);
std::optional<bool> CanBuild(Address base, Id country, const std::vector<Id>& species);

// Store orders when Submit returns "ok" or "outcome_unknown". Neither can be resubmitted.
// Reconcile never writes to the game. Only "completed" and "interrupted" are terminal.
std::string Submit(Address base, Id country, const std::vector<Id>& species,
                   Id starbase, Id design, Id species_id, Order& order, Json& receipt);
std::string Reconcile(Address base, Order& order, Json& receipt);
} // namespace ai_player::colonizer_build
