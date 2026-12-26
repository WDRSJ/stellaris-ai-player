#include "hooks/present_hook.hpp"
#include "hooks/research_picker.hpp"
#include "sdk/stellaris_sdk.hpp"

#include <windows.h>
#include <d3d11.h>
#include <MinHook.h>
#include <wrl/client.h>

#include <atomic>
#include <array>
#include <cstring>

namespace ai_player {
namespace {

using Present = HRESULT (STDMETHODCALLTYPE*)(IDXGISwapChain*, UINT, UINT);
using SessionStart = void (*)(void*);
using Microsoft::WRL::ComPtr;

constexpr wchar_t window_class[] = L"StellarisAiPlayerD3D11Probe";
std::atomic<FrameCallback> frame_callback{nullptr};
std::atomic<FrameCallback> session_callback{nullptr};
Present original_present = nullptr;
using GamePresent = bool (*)(void*);
GamePresent original_game_present = nullptr;
SessionStart original_new_game = nullptr;
SessionStart original_saved_game = nullptr;
std::atomic_flag processing = ATOMIC_FLAG_INIT;
std::atomic<unsigned> session_updates{0};
std::atomic<std::uint64_t> session_serial{1};

std::uint64_t CurrentResearchSerial() noexcept {
    return session_updates.load() ? 0 : session_serial.load();
}

void OnNewGame(void* state) {
    ++session_updates;
    ++session_serial;
    if (const auto callback = session_callback.load()) callback();
    original_new_game(state);
    if (const auto callback = session_callback.load()) callback();
    --session_updates;
}

void OnSavedGame(void* state) {
    ++session_updates;
    ++session_serial;
    if (const auto callback = session_callback.load()) callback();
    original_saved_game(state);
    if (const auto callback = session_callback.load()) callback();
    --session_updates;
}

void DispatchFrame(IDXGISwapChain* chain) noexcept {
    const auto callback = frame_callback.load();
    if (chain && callback && !session_updates && !processing.test_and_set()) {
        DXGI_SWAP_CHAIN_DESC desc{};
        DWORD process_id = 0;
        if (SUCCEEDED(chain->GetDesc(&desc)) && desc.OutputWindow &&
            GetWindowThreadProcessId(desc.OutputWindow, &process_id) == GetCurrentThreadId() &&
            process_id == GetCurrentProcessId()) {
            callback();
        }
        processing.clear();
    }
}

// Yidhar SDK 20fc03fb, GfxPresentDX11. On 4.6.2 the engine loads
// [context+48h] at 1EB5614 and presents via slot 8 with flags=0.
// 1EB567D returns the success bit. The engine wrapper stays in place
// when a different swap chain implementation takes over after loading.
bool OnGamePresent(void* context) {
    IDXGISwapChain* chain{};
    std::memcpy(&chain, static_cast<const unsigned char*>(context) + 0x48, sizeof(chain));
    DispatchFrame(chain);
    return original_game_present(context);
}

HRESULT STDMETHODCALLTYPE OnPresent(IDXGISwapChain* chain, UINT interval, UINT flags) {
    if (!(flags & DXGI_PRESENT_TEST)) DispatchFrame(chain);
    return original_present(chain, interval, flags);
}

void* FindPresentTarget() {
    // Use the COM vtable of a temporary DX11 swap chain, as in v0.8.3 HookManager.
    HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW info{};
    info.lpfnWndProc = DefWindowProcW;
    info.hInstance = instance;
    info.lpszClassName = window_class;
    if (!RegisterClassW(&info)) return nullptr;
    HWND window = CreateWindowExW(0, window_class, window_class, WS_POPUP,
                                  0, 0, 2, 2, nullptr, nullptr, instance, nullptr);
    void* target = nullptr;
    if (window) {
        DXGI_SWAP_CHAIN_DESC desc{};
        desc.BufferDesc.Width = 2;
        desc.BufferDesc.Height = 2;
        desc.BufferDesc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.SampleDesc.Count = 1;
        desc.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
        desc.BufferCount = 2;
        desc.OutputWindow = window;
        desc.Windowed = TRUE;

        ComPtr<IDXGISwapChain> chain;
        HRESULT status = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, 0,
            nullptr, 0, D3D11_SDK_VERSION, &desc, chain.GetAddressOf(), nullptr, nullptr, nullptr);
        if (FAILED(status)) {
            status = D3D11CreateDeviceAndSwapChain(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, 0,
                nullptr, 0, D3D11_SDK_VERSION, &desc, chain.ReleaseAndGetAddressOf(), nullptr, nullptr, nullptr);
        }
        if (SUCCEEDED(status) && chain) target = (*reinterpret_cast<void***>(chain.Get()))[8];
        chain.Reset();
        DestroyWindow(window);
    }
    UnregisterClassW(window_class, instance);
    return target;
}

}

bool StartEngineHooks(std::uintptr_t image, FrameCallback frame, FrameCallback session_changed, bool& picker_ready) {
    const auto research = PrepareResearchPickerHook(image, &CurrentResearchSerial);
    picker_ready = false;
    // Install exactly one scheduler. Keep the shared DXGI fallback for
    // builds with a different backend or an existing wrapper detour.
    auto* present = reinterpret_cast<unsigned char*>(image + 0x1EB5520);
    constexpr unsigned char entry[]{0x40,0x53,0x57,0x48,0x83,0xec,0x28,0x48,0x8b,0x41,0x08};
    constexpr unsigned char submit[]{0x48,0x8b,0x4b,0x48,0x44,0x38,0x7b,0x50,0x41,0x0f,0x95,0xc7,
                                     0x45,0x33,0xc0,0x48,0x8b,0x01,0x41,0x8b,0xd7,0xff,0x50,0x40};
    const bool native = !std::memcmp(present,entry,sizeof(entry)) &&
                        !std::memcmp(present+0xf4,submit,sizeof(submit));
    const std::array hooks{
        native ? EngineHook{present, reinterpret_cast<void*>(&OnGamePresent), reinterpret_cast<void**>(&original_game_present)}
               : EngineHook{FindPresentTarget(), reinterpret_cast<void*>(&OnPresent), reinterpret_cast<void**>(&original_present)},
        EngineHook{reinterpret_cast<void*>(image + sdk::fn::CGameState_OnNewGameStarted),
             reinterpret_cast<void*>(&OnNewGame), reinterpret_cast<void**>(&original_new_game)},
        EngineHook{reinterpret_cast<void*>(image + sdk::fn::CGameState_OnSavedGameStarted),
             reinterpret_cast<void*>(&OnSavedGame), reinterpret_cast<void**>(&original_saved_game)}
    };
    if (!hooks.front().target || MH_Initialize() != MH_OK) return false;
    for (const auto& hook : hooks) {
        if (MH_CreateHook(hook.target, hook.detour, hook.original) != MH_OK ||
            MH_QueueEnableHook(hook.target) != MH_OK) {
            MH_Uninitialize();
            return false;
        }
    }
    if (MH_ApplyQueued() != MH_OK) {
        // A partial enable can have callbacks in flight. Keep the original trampolines resident.
        for (const auto& hook : hooks) MH_DisableHook(hook.target);
        return false;
    }
    // Research picking is optional. A changed picker must not break frame
    // dispatch, observation, or unrelated operations on a reviewed image.
    picker_ready = research.target &&
        MH_CreateHook(research.target, research.detour, research.original) == MH_OK &&
        MH_EnableHook(research.target) == MH_OK;
    session_callback.store(session_changed);
    frame_callback.store(frame);
    return true;
}

void DeactivateEngineCallbacks() {
    SetResearchChoiceCallback(nullptr);
    frame_callback.store(nullptr);
    session_callback.store(nullptr);
}

}
