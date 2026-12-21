#pragma once

#include <cstdint>

namespace ai_player {

using ResearchChoiceCallback = std::uintptr_t (*)(std::uintptr_t status, std::uint8_t area,
    std::uintptr_t native_technology) noexcept;
void SetResearchChoiceCallback(ResearchChoiceCallback callback) noexcept;
bool IsValidResearchChoice(std::uintptr_t technology) noexcept;
std::uintptr_t NativeInvalidResearchChoice() noexcept;
bool CanQueueTechnology(std::uintptr_t image, std::uintptr_t status, std::uintptr_t technology) noexcept;
bool ResearchAreaMatches(std::uintptr_t image, std::uintptr_t country, std::uintptr_t technology,
    std::uint8_t area) noexcept;
enum class ResearchSubmitResult { submitted, rejected, unavailable };
ResearchSubmitResult SubmitResearchOnLogicThread(std::uintptr_t image, std::uintptr_t status,
    std::uintptr_t technology) noexcept;

struct EngineHook {
    void* target;
    void* detour;
    void** original;
};

// The serial changes on a new/load transition, with zero reserved for a transition in progress.
using ResearchSessionSerial = std::uint64_t (*)() noexcept;
EngineHook PrepareResearchPickerHook(std::uintptr_t image, ResearchSessionSerial serial) noexcept;

} // namespace ai_player
