#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include "sdk/stellaris_sdk.hpp"

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <string>
#include <type_traits>
#include <utility>
#include <vector>

namespace ai_player::engine {

inline constexpr std::uint32_t InvalidId = 0xffffffffu;

inline bool Copy(void* destination, std::uintptr_t source, std::size_t size) noexcept {
    if (!source) return false;
    __try {
        std::memcpy(destination, reinterpret_cast<const void*>(source), size);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

template <class T>
bool Read(std::uintptr_t address, T& result) noexcept {
    static_assert(std::is_trivially_copyable_v<T>);
    T value{};
    if (!Copy(&value, address, sizeof(value))) return false;
    result = value;
    return true;
}

inline std::uintptr_t Pointer(std::uintptr_t address) noexcept {
    std::uintptr_t result = 0;
    Read(address, result);
    return result;
}

// 4.6.2's operator new is also used by the game's array-allocation thunk.
// Performance 0.8.1 forwards only the initial five bytes. Keep calling the
// game entry, including its active allocator, never the relay or its target.
inline bool EngineAllocatorProfile(std::uintptr_t image) noexcept {
    if(!image)return false;
    const auto entry=image+sdk::kRvaEngineAlloc;
    const auto prefix=Pointer(entry);
    if(prefix==0x8B4820EC83485340ULL)return true;
    if((prefix&0xff)!=0xe9 || Pointer(entry+5)!=0x8B480FEBD98B4820ULL ||
       Pointer(image+0x21ECDE4)!=0xCCCCCCFFFFFFB7E9ULL ||
       Pointer(image+0x21ECDDC)!=0xCCCCCCFFB3FF2FE9ULL)return false;
    const auto perf=reinterpret_cast<std::uintptr_t>(GetModuleHandleW(L"stellaris_perf.dll"));
    if(!perf)return false;
    std::int32_t delta{};
    if(!Read(entry+1,delta))return false;
    const auto relay=entry+5+static_cast<std::intptr_t>(delta);
    return (Pointer(relay)&0x0000FFFFFFFFFFFFULL)==0x25ff &&
           Pointer(relay+6)==perf+0x10400;
}

// MSVC x64 string payload used by the v0.8.3 ContactsManager to read game keys.
struct PdxString {
    union {
        char inline_text[16];
        std::uintptr_t heap_text;
    };
    std::uint64_t size;
    std::uint64_t capacity;
};
static_assert(sizeof(PdxString) == 0x20);

inline bool IsUtf8(const std::string& text) noexcept {
    return text.empty() || MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text.data(),
        static_cast<int>(text.size()), nullptr, 0) != 0;
}

inline std::string String(std::uintptr_t address) {
    PdxString raw{};
    if (!Read(address, raw) || raw.size == 0 || raw.size > 4096 || raw.size > raw.capacity) return {};

    std::string value(static_cast<std::size_t>(raw.size), '\0');
    if (raw.capacity < sizeof(raw.inline_text)) {
        std::memcpy(value.data(), raw.inline_text, value.size());
    } else if (!Copy(value.data(), raw.heap_text, value.size())) {
        return {};
    }
    return IsUtf8(value) ? value : std::string{};
}

inline std::string DefinitionKey(std::uintptr_t definition) {
    // Definition key field used by ContactsManager and GovernmentManager.
    return definition ? String(definition + 0x20) : std::string{};
}

inline std::optional<std::vector<std::string>> DefinitionArrayKeys(std::uintptr_t data_address,
    std::uintptr_t count_address) {
    std::uint32_t count = 0;
    if (!Read(count_address, count) || count > 64) return std::nullopt;
    const auto data = Pointer(data_address);
    if (count && !data) return std::nullopt;
    std::vector<std::string> keys;
    keys.reserve(count);
    for (std::uint32_t i = 0; i < count; ++i) {
        auto key = DefinitionKey(Pointer(data + i * sizeof(std::uintptr_t)));
        if (key.empty()) return std::nullopt;
        keys.push_back(std::move(key));
    }
    return keys;
}

namespace detail {

struct CString {
    std::uint64_t header[2];
    PdxString text;
};
static_assert(sizeof(CString) == 0x30);

inline bool BuildName(std::uintptr_t function, std::uintptr_t object, CString* result) noexcept {
    using Build = void* (*)(const void*, CString*);
    __try {
        reinterpret_cast<Build>(function)(reinterpret_cast<const void*>(object), result);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline void FreeName(std::uintptr_t function, CString* name) noexcept {
    using Free = void (*)(CString*);
    __try {
        reinterpret_cast<Free>(function)(name);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return;
    }
}

} // namespace detail

// The same output buffer and engine destructor used by the upstream fleet access helper.
inline std::string PersistentName(std::uintptr_t base, std::uintptr_t object) {
    if (!base || !object) return {};

    struct NameBuffer {
        std::uintptr_t free_address;
        detail::CString value{};
        bool built{};

        ~NameBuffer() {
            if (built && value.text.capacity > 15) detail::FreeName(free_address, &value);
        }
    } name{base + sdk::fn::CString_Free};
    name.value.text.capacity = 15;
    name.built = detail::BuildName(base + sdk::fn::CPersistentName_BuildString, object, &name.value);
    if (!name.built) return {};
    return String(reinterpret_cast<std::uintptr_t>(&name.value.text));
}

struct ReferenceTable {
    std::uintptr_t slots{};
    std::uint32_t capacity{};

    std::uintptr_t At(std::uint32_t index) const noexcept {
        using namespace sdk::rt;
        if (!slots || index >= capacity) return 0;
        return Pointer(slots + static_cast<std::uintptr_t>(index) * TPdxRefDatabase_slot_size
            + TPdxRefDatabase_slot_object);
    }
};

inline ReferenceTable OpenReferenceTable(std::uintptr_t base, std::uintptr_t database_rva) noexcept {
    using namespace sdk::rt;
    if (!base) return {};
    const auto table = Pointer(base + database_rva);
    ReferenceTable result{};
    if (!table || !Read(table + TPdxRefDatabase_capacity, result.capacity)
        || result.capacity > TPdxRef_index_mask + 1) {
        return {};
    }
    result.slots = Pointer(table + TPdxRefDatabase_slots);
    return result.slots ? result : ReferenceTable{};
}

inline std::uintptr_t Resolve(std::uintptr_t base, std::uintptr_t database_rva,
    std::ptrdiff_t id_offset, std::uint32_t id) noexcept {
    if (id == InvalidId) return 0;
    const auto object = OpenReferenceTable(base, database_rva).At(id & sdk::rt::TPdxRef_index_mask);
    std::uint32_t found = InvalidId;
    return object && Read(object + id_offset, found) && found == id ? object : 0;
}

} // namespace ai_player::engine
