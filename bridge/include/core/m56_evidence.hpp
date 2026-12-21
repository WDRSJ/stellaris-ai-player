#pragma once
#include <windows.h>
#include <filesystem>
#include <optional>
#include <array>
#include "core/operations.hpp"
namespace ai_player::m56 {
// An open destination with FILE_SHARE_DELETE can still prevent a replacing
// MoveFileEx on Windows. ReplaceFile honors that reader and preserves ACLs.
// Move without replace is reserved for first publication in the same folder.
inline bool commitSnapshot(const std::filesystem::path& tmp,const std::filesystem::path& dest) noexcept {
    if(ReplaceFileW(dest.c_str(),tmp.c_str(),nullptr,0,nullptr,nullptr))return true;
    if(GetLastError()!=ERROR_FILE_NOT_FOUND)return false;
    return MoveFileExW(tmp.c_str(),dest.c_str(),0)!=FALSE;
}
bool start(const std::filesystem::path&,bool peer) noexcept;
bool p0Round() noexcept;
J p0Frame(const char** reason=nullptr,bool releaseOnly=false);
bool captureHealthy() noexcept;
bool capturing() noexcept;
void signalStop() noexcept;
bool shutdown(DWORD timeoutMs) noexcept;
bool openRaw(const std::filesystem::path&) noexcept;
void raw(J row) noexcept;
void fault() noexcept;
void nativeSession(bool host,std::uint32_t local,std::uint64_t epoch,bool valid,std::array<std::uint32_t,2> members,const char* source="CSession_Update") noexcept;
J statistics();
std::uint32_t targetCountry() noexcept;
std::uint32_t peerCountry() noexcept;
J qualification();
using Diagnostics=J(*)();
void observerDiagnostics(Diagnostics fn) noexcept;
void sessionDiagnostics(Diagnostics fn) noexcept;
void sample(std::uintptr_t,const std::string&,std::uint64_t,const std::string&) noexcept;
void trace(const char*,const J&) noexcept;
void native(const J&) noexcept;
void observeRow(const J&) noexcept;
void observePair(const J& before,const J& after) noexcept;
void nativeFrom(std::uintptr_t image,const J&) noexcept;
std::optional<std::uint32_t> pairedRead(std::uintptr_t,const std::string&,std::uint64_t epoch=0,std::uint32_t local=UINT32_MAX,std::array<std::uint32_t,2> members={}) noexcept;
}
