#include "hooks/research_picker.hpp"

#include "core/plugin.hpp"
#ifdef M56_PRODUCTION
#include "core/p0.hpp"
#include "core/strategy.hpp"
#endif
#include "sdk/access.hpp"

#include <intrin.h>

#include <array>
#include <atomic>

namespace ai_player {
namespace {

// Verified in the 4.6.2 image: RCX = status, DL = area, R8D = random draw.
// Both native callers consume RAX as a CTechnology pointer (including the invalid sentinel).
using Picker = std::uintptr_t (*)(std::uintptr_t, std::uint8_t, std::int32_t);
constexpr std::uintptr_t PickerRva = 0x902D50;
constexpr std::uintptr_t AiCallRva = 0xCC9BC7;
constexpr std::uintptr_t AutoResearchCallRva = 0x7C3029;
constexpr std::uintptr_t CanQueueRva = 0x8FF0C0;
constexpr std::uintptr_t QueueResearchRva = 0x8FF1E0;
constexpr std::uintptr_t ResearchAreaRva = 0x85B820;
constexpr std::uintptr_t InvalidTechnologyGlobal = 0x3358040;

Picker original_picker{};
std::uintptr_t picker_image{};
ResearchSessionSerial session_serial{};
std::atomic<ResearchChoiceCallback> choice_callback{};

__declspec(noinline) std::uintptr_t OnPick(std::uintptr_t status, std::uint8_t area, std::int32_t draw) {
    const auto caller = reinterpret_cast<std::uintptr_t>(_ReturnAddress()) - picker_image;
    const bool decision = caller == AiCallRva + 5 || caller == AutoResearchCallRva + 5;
    const auto serial = decision && area < 3 ? session_serial() : 0;
    const auto native = original_picker(status, area, draw);
#ifdef M56_PRODUCTION
    if(decision&&area<3&&IsValidResearchChoice(native)){
        auto country=engine::Pointer(status+0x10);
        std::uint32_t id{};
        if(country&&status==country+sdk::ent::CCountry::tech_status&&
           engine::Read(country+sdk::rt::CCountry_id,id)){
            const bool full=m56::strategy::autonomous_actor(picker_image,country,id)
                &&m56::p0::held(id,m56::strategy::permission);
            if(full||m56::p0::held(id,2)){
                if(auto invalid=NativeInvalidResearchChoice();invalid&&
                   (full?m56::strategy::suppress(id,"research"):m56::p0::intercept(id,2)))return invalid;
            }
        }
    }
#endif
    const auto callback = choice_callback.load();
    if (!serial || !callback || session_serial() != serial) return native;
    // Callback matches the live solo session and bound country's SDK technology status, then
    // revalidates the target and the engine's own predicate.
    return callback(status, area, native);
}

template<std::size_t N>
bool MatchesCode(std::uintptr_t address, const std::array<std::uint8_t, N>& expected) noexcept {
    std::array<std::uint8_t, N> bytes{};
    return engine::Read(address, bytes) && bytes == expected;
}

} // namespace

void SetResearchChoiceCallback(ResearchChoiceCallback callback) noexcept {
    choice_callback.store(callback);
}

bool IsValidResearchChoice(std::uintptr_t technology) noexcept {
    if (!technology) return false;
    using Valid = bool (*)(std::uintptr_t);
    __try {
        const auto vtable = *reinterpret_cast<const std::uintptr_t* const*>(technology);
        return reinterpret_cast<Valid>(vtable[1])(technology);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::uintptr_t NativeInvalidResearchChoice() noexcept {
    const auto invalid = engine::Pointer(picker_image + InvalidTechnologyGlobal);
    if (!invalid) return 0;
    using Valid = bool (*)(std::uintptr_t);
    __try {
        const auto vtable = *reinterpret_cast<const std::uintptr_t* const*>(invalid);
        return reinterpret_cast<Valid>(vtable[1])(invalid) ? 0 : invalid;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return 0;
    }
}

bool CanQueueTechnology(std::uintptr_t image, std::uintptr_t status, std::uintptr_t technology) noexcept {
    if (!image || image != picker_image || !status || !technology) return false;
    // The candidate loop passes no failure-description buffer and branches on AL.
    using CanQueue = bool (*)(std::uintptr_t, std::uintptr_t, void*);
    __try {
        return reinterpret_cast<CanQueue>(image + CanQueueRva)(status, technology, nullptr);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool ResearchAreaMatches(std::uintptr_t image, std::uintptr_t country, std::uintptr_t technology,
    std::uint8_t area) noexcept {
    if (!image || image != picker_image || !technology || !country) return false;
    using GetArea = std::uint8_t (*)(std::uintptr_t, std::uintptr_t);
    __try {
        return reinterpret_cast<GetArea>(image + ResearchAreaRva)(technology, country) == area;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

ResearchSubmitResult SubmitResearchOnLogicThread(std::uintptr_t image, std::uintptr_t status,
    std::uintptr_t technology) noexcept {
    if (!image || image != picker_image || !technology || !status) return ResearchSubmitResult::unavailable;
    using CanQueue = bool (*)(std::uintptr_t, std::uintptr_t, void*);
    using Queue = void (*)(std::uintptr_t, std::uintptr_t);
    __try {
        if (!reinterpret_cast<CanQueue>(image + CanQueueRva)(status, technology, nullptr))
            return ResearchSubmitResult::rejected;
        // CResearchTechnologyCommand::Execute and the human auto-research caller both use this
        // void engine method. It validates again, inserts the native queue item, and notifies the UI.
        reinterpret_cast<Queue>(image + QueueResearchRva)(status, technology);
        return ResearchSubmitResult::submitted;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return ResearchSubmitResult::unavailable;
    }
}

EngineHook PrepareResearchPickerHook(std::uintptr_t image, ResearchSessionSerial serial) noexcept {
    constexpr std::array<std::uint8_t, 10> entry{0x44,0x89,0x44,0x24,0x18, 0x48,0x89,0x4C,0x24,0x08};
    constexpr std::array<std::uint8_t, 10> ai_call{0xE8,0x84,0x91,0xC3,0xFF, 0x48,0x8B,0xC8,0x4C,0x8B};
    constexpr std::array<std::uint8_t, 7> can_queue_call{0xE8,0x66,0xC0,0xFF,0xFF,0x84,0xC0};
    constexpr std::array<std::uint8_t, 5> auto_pick{0xE8,0x22,0xFD,0x13,0x00};
    constexpr std::array<std::uint8_t, 5> auto_submit{0xE8,0x97,0xC1,0x13,0x00};
    constexpr std::array<std::uint8_t, 5> command_execute{0xE9,0xD0,0x51,0x17,0x00};
    constexpr std::array<std::uint8_t, 7> submit_gate{0xE8,0xC3,0xFE,0xFF,0xFF,0x84,0xC0};
    constexpr std::array<std::uint8_t, 5> submit_area{0xE8,0x0F,0xC6,0xF5,0xFF};
    // R12 starts at the native invalid technology global. An empty card list jumps
    // to cleanup without changing it, and the epilogue returns R12 in RAX.
    constexpr std::array<std::uint8_t, 7> invalid_load{0x4C,0x8B,0x25,0xBB,0x52,0xA5,0x02};
    constexpr std::array<std::uint8_t, 3> invalid_return{0x49,0x8B,0xC4};
    if (!serial || !MatchesBuild(image) || !MatchesCode(image + PickerRva, entry)
        || !MatchesCode(image + AiCallRva, ai_call) || !MatchesCode(image + 0x903055, can_queue_call)
        || !MatchesCode(image + AutoResearchCallRva, auto_pick) || !MatchesCode(image + 0x7C3044, auto_submit)
        || !MatchesCode(image + 0x78A00B, command_execute) || !MatchesCode(image + 0x8FF1F8, submit_gate)
        || !MatchesCode(image + 0x8FF20C, submit_area)) {
        return {};
    }
    if (!MatchesCode(image + 0x902D7E, invalid_load) || !MatchesCode(image + 0x9031E5, invalid_return)) return {};
    picker_image = image;
    session_serial = serial;
    return {reinterpret_cast<void*>(image + PickerRva), reinterpret_cast<void*>(&OnPick),
            reinterpret_cast<void**>(&original_picker)};
}

} // namespace ai_player
