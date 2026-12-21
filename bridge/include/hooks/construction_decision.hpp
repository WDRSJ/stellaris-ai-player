#pragma once

#include <cstdint>
#include <string>

namespace ai_player::charge {struct ExecutionWindow;}
namespace ai_player::construction {
struct Planet;
struct Buildable;
}

namespace ai_player::construction_hooks {

enum class SubmitResult { Submitted, Rejected, Unavailable };

using LogicDayCallback = void (*)(std::uintptr_t game_state) noexcept;
bool Install(std::uintptr_t image, LogicDayCallback on_logic_day) noexcept;
bool Available() noexcept;
bool NextDayEnabled() noexcept;
bool WeeklyEnabled() noexcept;
bool SuppressionEnabled() noexcept;
bool IsLogicTickFor(std::uintptr_t game_state) noexcept;
void Remove() noexcept;

// Legacy controller entry retained for compatibility. Only the daily callback submits orders.
SubmitResult Submit(const construction::Planet& planet, const construction::Buildable& value);

// Valid only inside the serial post-DailyUpdate callback for the current singleplayer game.
SubmitResult SubmitOnLogicTick(const construction::Planet& planet, const construction::Buildable& value,
    std::uint32_t* item_id = nullptr, std::string* reason = nullptr, charge::ExecutionWindow* window = nullptr);

}
