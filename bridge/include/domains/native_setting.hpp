#pragma once
#include "core/p0_effects.hpp"
#include <utility>

namespace ai_player::native_setting {
using Ptr = std::uintptr_t;
using Id = std::uint32_t;
using J = nlohmann::json;
// The game owns the command after Prepare transfers it to the paired channel.
// For validation probes and single-player execution, release it on every exit.
template<Ptr Table, Ptr Factory, Ptr Destroy, Ptr Check, Ptr Run>
struct Command {
    explicit Command(Ptr image) noexcept : base(image) {}
    Command(const Command&) = delete;
    Command& operator=(const Command&) = delete;
    Ptr base, value{};
    ~Command() noexcept {
        if (value && engine::Pointer(value) == base + Table) {
            __try { reinterpret_cast<Ptr(*)(Ptr,unsigned)>(base + Destroy)(value, 1); }
            __except (EXCEPTION_EXECUTE_HANDLER) {}
        }
    }
    bool allocate() noexcept {
        __try {
            value = reinterpret_cast<Ptr(*)()>(base + Factory)();
            return value && engine::Pointer(value) == base + Table;
        } __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
    int valid() const noexcept {
        __try { return reinterpret_cast<bool(*)(Ptr,void*)>(base + Check)(value, nullptr) ? 1 : 0; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return -1; }
    }
    bool run() const noexcept {
        __try { reinterpret_cast<void(*)(Ptr)>(base + Run)(value); return true; }
        __except (EXCEPTION_EXECUTE_HANDLER) { return false; }
    }
};

template<class Owner, class Prepare, class Capture, class Result>
std::string Execute(Ptr base, Id country, const J& args, J& out, const std::function<bool()>& live,
                    Prepare prepare, Capture capture, Result result) {
    out = {{"submitted",false}};
    Owner command{base};
    if (!live() || !prepare(base, country, args, command.value, out)) return "unavailable_action";
    const auto before = capture(base, country, args);
    if (!before || !live()) return "unavailable_action";
    out.update({{"submitted",nullptr},{"do_not_retry",true}});
    if (!command.run()) return "outcome_unknown";
    out["submitted"] = true;
    if (!live() || !result(base, country, args, *before, out)) return "outcome_unknown";
    out["do_not_retry"] = false;
    return "completed";
}
} // namespace ai_player::native_setting
