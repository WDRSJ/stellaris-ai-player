#include "ipc/pipe_server.hpp"
#include "ipc/wire_config.hpp"

#include <sddl.h>

#include <algorithm>
#include <array>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace ai_player {
namespace {

using nlohmann::json;

struct HandleCloser {
    void operator()(void* handle) const noexcept { CloseHandle(handle); }
};
struct LocalFreeDeleter {
    void operator()(void* allocation) const noexcept { LocalFree(allocation); }
};
using Handle = std::unique_ptr<void, HandleCloser>;
using LocalAllocation = std::unique_ptr<void, LocalFreeDeleter>;

LocalAllocation UserPipeSecurity() {
    HANDLE token_handle = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token_handle)) {
        throw std::runtime_error("Cannot query game process token");
    }
    const Handle token{token_handle};
    DWORD capacity = 0;
    GetTokenInformation(token.get(), TokenUser, nullptr, 0, &capacity);
    if (!capacity) throw std::runtime_error("Cannot read game process token size");
    std::vector<std::byte> token_user(capacity);
    if (!GetTokenInformation(token.get(), TokenUser, token_user.data(), capacity, &capacity)) {
        throw std::runtime_error("Cannot read game process user SID");
    }

    LPWSTR sid = nullptr;
    if (!ConvertSidToStringSidW(reinterpret_cast<const TOKEN_USER*>(token_user.data())->User.Sid, &sid)) {
        throw std::runtime_error("Cannot encode game process user SID");
    }
    const LocalAllocation sid_storage{sid};
    std::wstring sddl = L"D:P(A;;GA;;;SY)(A;;GA;;;";
    sddl.append(sid).append(L")");
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &descriptor, nullptr)) {
        throw std::runtime_error("Cannot create named pipe security descriptor");
    }
    return LocalAllocation{descriptor};
}

using StopEvents = std::array<HANDLE, 2>;

bool Serving(const StopEvents& stop) {
    return WaitForMultipleObjects(2, stop.data(), FALSE, 0) == WAIT_TIMEOUT;
}

bool CompleteIo(HANDLE pipe, const StopEvents& stop, OVERLAPPED& op, BOOL done, DWORD& count, DWORD timeout) {
    if (done) return true;
    if (GetLastError() != ERROR_IO_PENDING) return false;
    const HANDLE events[]{stop[0], op.hEvent, stop[1]};
    if (WaitForMultipleObjects(stop[1] ? 3 : 2, events, FALSE, timeout) == WAIT_OBJECT_0 + 1) {
        return GetOverlappedResult(pipe, &op, &count, FALSE) != FALSE;
    }
    CancelIoEx(pipe, &op);
    GetOverlappedResult(pipe, &op, &count, TRUE);
    return false;
}

bool Send(HANDLE pipe, const StopEvents& stop, HANDLE event, std::string_view bytes) {
    while (!bytes.empty()) {
        OVERLAPPED op{};
        op.hEvent = event;
        ResetEvent(event);
        DWORD sent = 0;
        const DWORD part = static_cast<DWORD>(std::min<std::size_t>(bytes.size(), 65536));
        const BOOL done = WriteFile(pipe, bytes.data(), part, &sent, &op);
        if (!CompleteIo(pipe, stop, op, done, sent, 5000) || !sent) return false;
        bytes.remove_prefix(sent);
    }
    return true;
}

bool WithinJsonDepth(std::string_view line) {
    unsigned depth = 0;
    bool in_string = false;
    bool escape = false;
    for (const char c : line) {
        if (in_string) {
            if (escape) escape = false;
            else if (c == '\\') escape = true;
            else if (c == '"') in_string = false;
        } else if (c == '"') {
            in_string = true;
        } else if (c == '[' || c == '{') {
            if (++depth > 32) return false;
        } else if (c == ']' || c == '}') {
            if (!depth) return false;
            --depth;
        }
    }
    return depth == 0 && !in_string;
}

json WireError(std::string_view status, std::string_view message, json id = nullptr) {
    return {{"protocol_version", wire::version}, {"request_id", std::move(id)}, {"status", status},
            {"session_id", nullptr}, {"player_id", nullptr}, {"country_id", nullptr}, {"game_date", nullptr},
            {"revision", 0}, {"data", {{"message", message}}}};
}

void ServeClient(HANDLE pipe, const StopEvents& stop, HANDLE event, const RequestHandler& handler) {
    authority::Lifetime connection;
    const PipeConnected connected{[pipe, &stop] {
        return WaitForSingleObject(stop[0], 0) == WAIT_TIMEOUT
            && PeekNamedPipe(pipe, nullptr, 0, nullptr, nullptr, nullptr);
    },connection.open};
    std::array<char, 4096> chunk{};
    std::string pending;
    while (Serving(stop)) {
        OVERLAPPED op{};
        op.hEvent = event;
        ResetEvent(event);
        DWORD received = 0;
        const BOOL done = ReadFile(pipe, chunk.data(), static_cast<DWORD>(chunk.size()), &received, &op);
        if (!CompleteIo(pipe, stop, op, done, received, INFINITE) || !received) return;
        pending.append(chunk.data(), received);
        std::size_t consumed = 0;
        for (auto newline = pending.find('\n'); newline != pending.npos; newline = pending.find('\n', consumed)) {
            if (newline - consumed >= wire::max_request_bytes) return;
            const std::string_view line(pending.data() + consumed, newline - consumed);
            consumed = newline + 1;
            if (line.empty() || line == "\r") continue;
            json request;
            if (WithinJsonDepth(line)) request = json::parse(line.begin(), line.end(), nullptr, false);
            auto response = request.is_object()
                ? handler(std::move(request), connected)
                : WireError("invalid_request", "Expected a UTF-8 JSON request object");
            auto bytes = response.dump(-1, ' ', false, json::error_handler_t::replace);
            if (bytes.size() >= wire::max_response_bytes) {
                bytes = WireError("error", "Response exceeds the pipe limit; use a smaller page",
                                  response.at("request_id")).dump();
            }
            bytes.push_back('\n');
            // Let an in-flight wait report a session transition before closing.
            if (!Send(pipe, {stop[0], nullptr}, event, bytes)) return;
        }
        pending.erase(0, consumed);
        if (pending.size() >= wire::max_request_bytes) return;
    }
}

void ServeInstance(const Handle& pipe, const Handle& event, const StopEvents& stop, const RequestHandler& handler) {
    while (Serving(stop)) {
        OVERLAPPED op{};
        op.hEvent = event.get();
        ResetEvent(event.get());
        DWORD connected = 0;
        const BOOL immediate = ConnectNamedPipe(pipe.get(), &op);
        const DWORD status = immediate ? ERROR_SUCCESS : GetLastError();
        if (status == ERROR_PIPE_CONNECTED || CompleteIo(pipe.get(), stop, op, immediate, connected, INFINITE)) {
            try {
                ServeClient(pipe.get(), stop, event.get(), handler);
            } catch (const std::exception& error) {
                OutputDebugStringA(error.what());
            }
        } else if (status != ERROR_NO_DATA && status != ERROR_IO_PENDING) return;
        DisconnectNamedPipe(pipe.get());
    }
}

} // namespace

void ServePipe(HANDLE stop_event, HANDLE suspended_event, const RequestHandler& handler) {
    constexpr std::size_t worker_count = 8;
    const StopEvents stop{stop_event, suspended_event};
    if (!Serving(stop)) return;
    const auto descriptor = UserPipeSecurity();
    SECURITY_ATTRIBUTES security{sizeof(SECURITY_ATTRIBUTES), descriptor.get(), FALSE};
    std::array<Handle, worker_count> pipes, io_events;
    for (std::size_t i = 0; i < worker_count; ++i) {
        const auto access = PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | (i == 0 ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0);
        const HANDLE raw_pipe = CreateNamedPipeW(wire::pipe_path, access,
            PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
            PIPE_UNLIMITED_INSTANCES, 65536, 65536, 0, &security);
        if (raw_pipe == INVALID_HANDLE_VALUE)
            throw std::runtime_error("CreateNamedPipeW failed with error " + std::to_string(GetLastError()));
        pipes[i].reset(raw_pipe);
        io_events[i].reset(CreateEventW(nullptr, TRUE, FALSE, nullptr));
        if (!io_events[i]) throw std::runtime_error("Cannot allocate pipe I/O event");
    }
    std::array<std::jthread, worker_count - 1> workers;
    try {
        for (std::size_t i = 0; i < workers.size(); ++i) {
            workers[i] = std::jthread([&, i] { ServeInstance(pipes[i], io_events[i], stop, handler); });
        }
    } catch (...) {
        SetEvent(stop_event);
        throw;
    }
    ServeInstance(pipes.back(), io_events.back(), stop, handler);
}

}
