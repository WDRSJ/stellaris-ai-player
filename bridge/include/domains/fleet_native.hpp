#pragma once

#include <cstdint>
#include "domains/move_point.hpp"
#include <nlohmann/json.hpp>
#include <vector>
#include <string>
#include <string_view>

namespace ai_player::fleet_native {

inline constexpr std::uint32_t QueueLimit = 100; // D8918B, active + queued
inline constexpr std::uint32_t ReplacedOnAppend = 0x3334; // D8930C cancels it even on tail insertion

using Locked = bool (*)(std::uint32_t country, std::uint32_t fleet) noexcept;
// Native AI workers own the command until the original post takes it. The
// callback must not wait, retain pointers or post commands. This is a pre-post
// observation, not an acknowledgement. Clearing it does not join active calls.
using EventPost = bool (*)(std::uintptr_t base, std::uintptr_t ai, std::uintptr_t command, bool choice) noexcept;
void SetEventPost(EventPost fn) noexcept;
bool EventPostAvailable() noexcept;
enum class AiAction { Move, Survey, Outpost, DisbandFleet, DisbandShip, ReassignShip, Colonize, BuildColonizer, Special, Military, BuildMilitary, Diplomacy, DiplomaticResponse, RecruitArmy, TransportMove };
// object is a complete fleet reference except for DisbandShip and ReassignShip (ship references)
// and BuildColonizer (country action before a ship exists, UINT32_MAX).
using Guard = bool (*)(std::uint32_t country, std::uint32_t object, AiAction action) noexcept;
enum class Result { Submitted, Rejected, Unavailable, OutcomeUnknown, CancelledWithoutReplacement };
using RunOutpost = Result (*)(std::uintptr_t base, std::uint32_t fleet, std::uint32_t system, bool append) noexcept;

// Install after the shared MinHook runtime has been initialized. Locked can be
// called concurrently by native AI workers and must not access frame-local views.
bool Install(std::uintptr_t base, Locked locked, Guard guard = nullptr, RunOutpost outpost = nullptr) noexcept;
void Remove() noexcept;
bool Available() noexcept;
bool FrameReady(std::uintptr_t base) noexcept;
// Uses a private CFleetPath and reads only systems visible to this actor.
nlohmann::json Route(std::uintptr_t base,std::uint32_t country,std::uint32_t fleet,
                     std::uint32_t destination,std::uint32_t offset,std::uint32_t limit,
                     const std::string& window);
// Survey validity is sampled on already visible targets for an owned science fleet.
// The survey check never calls Execute on the proposed order.
void SurveyChecks(std::uintptr_t base, std::uint32_t country, std::uint32_t fleet,
                  nlohmann::json& page, bool detailedRoute = false, bool pairedRead = false,
                  std::uint32_t planet = UINT32_MAX);

bool DisbandFleetAvailable() noexcept;
bool DisbandShipAvailable() noexcept;
bool ReassignShipAvailable() noexcept;
bool OutpostAvailable() noexcept;
bool ColonizationAvailable() noexcept;
bool ColonyBuildGuardAvailable() noexcept;
bool TransportGuardAvailable() noexcept;

// Called only by the window-owning thread's verified Present callback. Unavailable
// and Rejected precede execution. OutcomeUnknown must only be reconciled by reads.
// full is the native active + pending limit, not an estimate based on travel time.
Result Submit(std::uintptr_t state, std::uint32_t country, std::uint32_t fleet,
              std::uint32_t system, bool survey, bool append,
              std::uint32_t* accepted = nullptr,
              std::vector<std::uint32_t>* accepted_ids = nullptr,
              bool* full = nullptr, bool replace = false, std::uint32_t surveyPlanet = UINT32_MAX,
              fleet_move::Point point = {}) noexcept;

using SpecialRun = Result (*)(std::uintptr_t,std::uint32_t,std::uint32_t,std::uint32_t,
                              std::string_view,std::uint32_t,bool) noexcept;
struct SpecialRequest {
    std::string_view type;
    std::uint32_t toward, ship;
    SpecialRun run;
    std::uint32_t planet=UINT32_MAX;
};
Result SubmitSpecial(std::uintptr_t state, std::uint32_t country, std::uint32_t fleet,
                     std::uint32_t system, bool append, std::vector<std::uint32_t>* ids,
                     bool* full, bool replace, const SpecialRequest& special) noexcept;
Result SubmitOutpost(std::uintptr_t state, std::uint32_t country, std::uint32_t fleet,
                     std::uint32_t system, bool append, std::uint32_t* accepted = nullptr,
                     std::vector<std::uint32_t>* accepted_ids = nullptr,
                     bool* full = nullptr, bool replace = false) noexcept;

Result SubmitColonization(std::uintptr_t state, std::uint32_t country, std::uint32_t fleet,
                          std::uint32_t system, std::uint32_t planet, std::uint32_t species,
                          bool append, std::uint32_t* accepted = nullptr,
                          std::vector<std::uint32_t>* accepted_ids = nullptr,
                          bool* full = nullptr, bool replace = false) noexcept;

} // namespace ai_player::fleet_native
