#pragma once
#include <cstdint>
#include <nlohmann/json.hpp>

namespace ai_player::fleet_move {
// A CCelestialCoordinate relative to target_system_id, never galaxy XY.
// Use exact 1/100000 units through MCP. No float conversion or rounding
// between Host, native order, Peer and the completion callback.
struct Point {
    std::int64_t x{},y{};
    bool operator==(const Point&) const = default;
    // B53361 calls 3AA8F0 for x²/100000+y²/100000 using signed
    // fixed point. Bound each term before adding, leaving the actual
    // system radius check (B533E2..B53489) to native IsValid.
    static constexpr std::int64_t MaxExact = 960383883499; // floor(sqrt(INT64_MAX * 100000))
    bool valid() const noexcept {
        if(x < -MaxExact || x>MaxExact || y < -MaxExact || y>MaxExact)return false;
        auto square=[](std::int64_t v) { return (v/100000)*v+(v%100000)*v/100000; };
        return square(x)<=INT64_MAX-square(y);
    }
    static bool supplied(const nlohmann::json& row) {
        return row.contains("target_x_raw") || row.contains("target_y_raw");
    }
    static bool parse(const nlohmann::json& row,Point& point) {
        if (!supplied(row)) { point={}; return true; }
        auto axis=[&](const char* key,std::int64_t& value) {
            const auto it=row.find(key);
            if(it==row.end() || !it->is_number_integer() ||
               (it->is_number_unsigned() && it->get<std::uint64_t>()>std::uint64_t(MaxExact)))return false;
            value=it->get<std::int64_t>();
            return value>=-MaxExact && value<=MaxExact;
        };
        return axis("target_x_raw",point.x)&&axis("target_y_raw",point.y)&&point.valid();
    }
    bool matches(const nlohmann::json& row) const {
        Point other;
        return parse(row,other) && *this==other;
    }
    void describe(nlohmann::json& row) const {
        row["target_x_raw"]=x;
        row["target_y_raw"]=y;
    }
    // Only called on the engine's regular order-finish edge. Reject
    // discontinuities before subtracting or squaring game coordinates.
    bool reached(std::int64_t px,std::int64_t py) const noexcept {
        constexpr std::int64_t radius=100000;
        if(x < -MaxExact || x>MaxExact || y < -MaxExact || y>MaxExact ||
           px<x-radius || px>x+radius || py<y-radius || py>y+radius)return false;
        const auto dx=px-x,dy=py-y;
        return dx*dx+dy*dy<=radius*radius;
    }
};
}
