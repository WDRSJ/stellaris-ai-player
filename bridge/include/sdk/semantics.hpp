#pragma once
#include "sdk/access.hpp"
#include <nlohmann/json.hpp>

namespace ai_player::engine {
namespace semantic_detail {
// PdxLocalize takes a borrowed {ptr, size} and constructs its result in the caller's CString.
// Never pass an MSVC std::string to the game allocator or free the engine's heap ourselves.
struct View { const char* data; std::uint64_t size; };
static_assert(sizeof(View) == 16);

inline bool Lookup(std::uintptr_t base, detail::CString* out, const View* key) noexcept {
    using Fn = void* (*)(void*, const void*);
    __try {
        return reinterpret_cast<Fn>(base + sdk::fn::PdxLocalize)(out, key) == out;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool Profile(std::uintptr_t base) noexcept {
    std::uint64_t localize{}, free_string{};
    return base && Read(base + sdk::fn::PdxLocalize, localize) && localize == 0x8b4840ec83485340ULL
        && Read(base + sdk::fn::CString_Free, free_string) && free_string == 0x834820ec83485340ULL;
}
} // namespace semantic_detail

inline std::string Localize(std::uintptr_t base, const std::string& key) {
    if (key.empty() || key.size() > 4096 || key.find('\0') != key.npos || !semantic_detail::Profile(base)) return {};
    struct Result {
        std::uintptr_t base;
        detail::CString buffer{};
        bool constructed{};
        ~Result() {
            if (constructed && buffer.text.capacity >= 16 && buffer.text.heap_text > 0x10000)
                detail::FreeName(base + sdk::fn::CString_Free, &buffer);
        }
    } out{base};
    out.buffer.text.capacity = 15;
    const semantic_detail::View view{key.data(), key.size()};
    out.constructed = semantic_detail::Lookup(base, &out.buffer, &view);
    if (!out.constructed) return {};
    auto text = String(reinterpret_cast<std::uintptr_t>(&out.buffer.text));
    if (text == key || text == "$" + key + "$") return {};
    // Keep numeric substitutions, icons and line breaks. Strip in-band colour delimiters.
    std::string plain;
    for (std::size_t i = 0; i < text.size(); ++i) {
        auto c = static_cast<unsigned char>(text[i]);
        if (c == 0xc2 && i + 2 < text.size() && static_cast<unsigned char>(text[i+1]) == 0xa7
            && static_cast<unsigned char>(text[i+2]) < 128) { i += 2; continue; }
        if (c == 0x13) plain += " ";
        else if (c >= 32 || c == '\n') plain += text[i];
    }
    return plain;
}

// Use null for missing data. A missing description, unavailable cost or unreadable
// modifier list is not an empty effect or a free action. Keys remain verbatim.
inline void Describe(std::uintptr_t base, const std::string& key, nlohmann::json& row) {
    using nlohmann::json;
    const auto name = Localize(base, key);
    const auto description = key.empty() ? std::string{} : Localize(base, key + "_desc");
    row["internal_key"] = key.empty() ? json(nullptr) : json(key);
    if (!row.contains("localized_name"))
        row["localized_name"] = name.empty() ? json(nullptr) : json(name);
    if (!row.contains("localized_description"))
        row["localized_description"] = description.empty() ? json(nullptr) : json(description);
    if (!row.contains("display_name")) row["display_name"] = row.at("localized_name");
    if (!row.contains("description")) row["description"] = row.at("localized_description");
    for (const auto* field : {"effective_cost", "effective_modifiers", "requirements", "availability", "unavailable_reason"})
        if (!row.contains(field)) row[field] = nullptr;
}
} // namespace ai_player::engine
