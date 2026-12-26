#pragma once
#include "sdk/access.hpp"
#include <algorithm>
#include <nlohmann/json.hpp>
#include <optional>
#include <vector>

namespace ai_player::space {
// One snapshot per authorized page on the game thread. Never return the raw
// list, its size or a hash. The caller first checks the country's visibility
// and resolves the full system reference, including its generation.
class SystemRestrictions {
    using Id = std::uint32_t;
    using Address = std::uintptr_t;
    Id country_ = engine::InvalidId;
    std::vector<Id> restricted_;

public:
    SystemRestrictions(Address actor, Id country) {
        // 4.6.2, CCountry serializer RVA 7B3DFF..7B3E17. Token 3BC2
        // uses the same CPdxArray reference writer as owned_armies and
        // owned_planets. A mismatched SDK must be reviewed on adaptation.
        constexpr auto member = sdk::ent::CCountry::restricted_systems;
        static_assert(member == 0x2C08 && sdk::rt::CPdxArray_data == 8 &&
                      sdk::rt::CPdxArray_count == 0x14);
        if (!actor || country == engine::InvalidId ||
            actor > UINTPTR_MAX - member - sdk::rt::CPdxArray_count - sizeof(Id)) return;
        const auto read = [&](Address& data, Id& count) {
            Id actual{};
            return engine::Read(actor + sdk::rt::CCountry_id, actual) && actual == country &&
                engine::Read(actor + member + sdk::rt::CPdxArray_count, count) &&
                engine::Read(actor + member + sdk::rt::CPdxArray_data, data);
        };
        Address data{}, after{};
        Id count{}, remaining{};
        if (!read(data, count) || count > 65536) return;
        if (count) {
            const auto bytes = sizeof(Id) * count;
            if (!data || data % alignof(Id) || data > UINTPTR_MAX - bytes) return;
            restricted_.resize(count);
            if (!engine::Copy(restricted_.data(), data, bytes)) return;
        }
        if (!read(after, remaining) || count != remaining || data != after) return;
        std::sort(restricted_.begin(), restricted_.end());
        if ((!restricted_.empty() && restricted_.back() == engine::InvalidId) ||
            std::adjacent_find(restricted_.begin(), restricted_.end()) != restricted_.end()) return;
        country_ = country;
    }

    std::optional<bool> selected(Id country, Id system) const {
        if (country == engine::InvalidId || country_ != country || system == engine::InvalidId) return {};
        return std::binary_search(restricted_.begin(), restricted_.end(), system);
    }

    // Both snapshots stay local. Confirm precisely one addition or removal
    // without putting the set or its size in a receipt.
    bool changedOnly(const SystemRestrictions& after, Id country, Id system, bool desired) const {
        if (selected(country, system) != !desired || after.selected(country, system) != desired) return false;
        const auto& larger = desired ? after.restricted_ : restricted_;
        const auto& smaller = desired ? restricted_ : after.restricted_;
        return larger.size() == smaller.size() + 1 &&
            std::includes(larger.begin(), larger.end(), smaller.begin(), smaller.end());
    }

    // Not a route predicate. A fleet may have other pathfinding constraints.
    void describe(nlohmann::json& row, Id country, Id system, bool known) const {
        if (!known || country == engine::InvalidId || system == engine::InvalidId ||
            !row.is_object() || !row.contains("system_id") || row.at("system_id") != system) return;
        const auto value = selected(country, system);
        row["restricted_by_empire"] = value ? nlohmann::json(*value) : nlohmann::json(nullptr);
    }
};
} // namespace ai_player::space
