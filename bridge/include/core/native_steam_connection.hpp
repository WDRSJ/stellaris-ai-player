#pragma once
#include "core/native_session.hpp"

namespace ai_player::m56::automatic {

// The native two-player game can outlive lobby membership. Sample only
// during the current CSession callback. An address is not a pairing grant.
inline std::uint64_t nativeSteamRemote(std::uintptr_t image, std::uintptr_t self,
                                       const session::Frame& f) noexcept {
    static_assert(sdk::kExeTimestamp == 0x6B12A621);
    using engine::Pointer;
    using engine::Read;
    if (!image || !self || !f.identified()) return 0;
    const auto other = f.members[f.local == f.members[0] ? 1 : 0];
    const auto transport = Pointer(self + 0x60);
    if (!transport) return 0;
    const auto net = Pointer(transport + 0x80);
    if (!net) return 0;
    const auto vt = image + 0x279ABB8;
    // 4.6.2: 1E61510 constructs this Steam transport. Slots 78/80
    // enumerate connection records, 90/98 return machine and live flag.
    if (Pointer(net) != vt || Pointer(vt + 0x78) != image + 0x1E62B90 ||
        Pointer(vt + 0x80) != image + 0x1E62BA0 ||
        Pointer(vt + 0x90) != image + 0x1E62C40 ||
        Pointer(vt + 0x98) != image + 0x1E62C50) return 0;
    const auto table = Pointer(net + 0x138);
    if (!table) return 0;
    const auto row = Pointer(table);
    if (!row) return 0;
    const auto stable = [&]() noexcept {
        std::uint8_t host{}, initialized{}, live{};
        session::Id local{}, machine{};
        std::int32_t count{}, capacity{};
        return Read(self + 0xA08, host) && host == (f.host ? 1 : 0) &&
               Read(self + 0x94, local) && local == f.local &&
               Pointer(self + 0x60) == transport &&
               Pointer(transport) == image + (f.host ? 0x2775A80 : 0x2775870) &&
               (!f.host || Pointer(transport + 0x88) == self) &&
               Pointer(transport + 0x80) == net && Pointer(net) == vt &&
               Pointer(net + 0x150) == transport &&
               Read(net + 0x170, initialized) && initialized == 1 &&
               Read(net + 0x144, count) && count == 1 &&
               Read(net + 0x140, capacity) && capacity >= count &&
               Pointer(net + 0x138) == table && Pointer(table) == row &&
               Read(row + 8, live) && live == 1 &&
               (!f.host || (Read(row + 0x14, machine) && machine == other));
    };
    // 1CAA211 -> 1E62440 copies the server SteamID into the Peer row.
    // Host rows instead address the remote individual (1E628D7).
    std::uint64_t id{}, again{};
    if (!stable() || !Read(row, id) || !id || !stable() || !Read(row, again) || again != id)
        return 0;
    const auto universe = id >> 56;
    const auto type = (id >> 52) & 15u;
    if (!universe || universe > 4) return 0;
    if (f.host)
        return type == 1 && ((id >> 32) & 0xFFFFFu) == 1 && std::uint32_t(id) ? id : 0;
    return type == 3 || type == 4 ? id : 0;
}

} // namespace ai_player::m56::automatic
