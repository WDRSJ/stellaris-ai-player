#pragma once
#include "core/native_session.hpp"
#include <filesystem>
namespace ai_player::m56::automatic {
void enable(const std::filesystem::path& path,bool construction,bool research) noexcept;
bool enabled() noexcept;
void poll(std::uintptr_t image,std::uintptr_t nativeSession) noexcept;
void discovery() noexcept;
void soloControl(const J& receipt,Operations& operations) noexcept;
void soloObserve(const std::string& session,const std::string& date) noexcept;
void soloActivity(const J& request) noexcept;
void soloEnd(const char* reason) noexcept;
J status();
J prepare(std::uintptr_t image,std::uint32_t id);
void configure(const J& config,const session::Frame& f);
void deactivate();
void checkpoint() noexcept;
void requestCheckpoint() noexcept;
void leave() noexcept;
bool writeBlocked() noexcept;
void noteLocalRandomDelta(const J& sample) noexcept;
void observeCommand(std::uintptr_t image,std::uintptr_t command) noexcept;
void watchLegacy(const std::filesystem::path& path) noexcept;
void stop() noexcept;
}
