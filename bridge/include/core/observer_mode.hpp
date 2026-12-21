#pragma once
#include <Windows.h>
#include <string>
#include <cstdint>

namespace m51::observer {
enum class Mode { normal, observe, disabled };
constexpr Mode select(DWORD attr,DWORD error,bool legacy_loaded) noexcept {
    if(legacy_loaded) return Mode::disabled;
    if(attr==INVALID_FILE_ATTRIBUTES)
        return error==ERROR_FILE_NOT_FOUND ? Mode::normal : Mode::disabled;
    return attr & (FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT) ? Mode::disabled : Mode::observe;
}
// Evaluate once, before opening a pipe, reading driver settings or installing AI hooks.
// An unreadable marker or a failed observer must never fall through to normal control.
inline Mode mode(HMODULE module) noexcept {
    try {
        wchar_t path[MAX_PATH]{};
        const auto n=GetModuleFileNameW(module,path,MAX_PATH);
        if(!n || n>=MAX_PATH) return Mode::disabled;
        std::wstring dir(path);
        const auto sep=dir.find_last_of(L"\\/");
        if(sep==std::wstring::npos) return Mode::disabled;
        dir.resize(sep+1);
        const bool legacy=GetModuleHandleW(L"m51_observer.dll")!=nullptr;
        const auto marker=dir+L"M51-OBSERVE.enabled";
        const DWORD attributes=GetFileAttributesW(marker.c_str());
        const auto error=GetLastError();
        return select(attributes,error,legacy);
    } catch(...) { return Mode::disabled; }
}
bool preflight() noexcept;
void boundary() noexcept;
void candidate_sample(std::uintptr_t,std::uintptr_t,std::uintptr_t) noexcept;
void automation_sample(std::uintptr_t,std::uintptr_t,std::uintptr_t,std::uintptr_t,bool) noexcept;
DWORD init(void*,bool shared,bool paired) noexcept;
}
