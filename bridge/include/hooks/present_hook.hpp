#pragma once

#include <cstdint>

namespace ai_player {

using FrameCallback = void (*)() noexcept;

// The launcher keeps a loaded plugin resident. Hook installation and removal run outside DllMain.
bool StartEngineHooks(std::uintptr_t image, FrameCallback frame, FrameCallback session_changed, bool& picker_ready);
void DeactivateEngineCallbacks();

}
