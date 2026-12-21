#pragma once
#include "sdk/access.hpp"

namespace ai_player::army_type {
// 4.6.2. 8F31B0 and 4684D2 test these two non-transportable flags.
// B2001C calls 467F60 for the build time. In the older layout +352
// was a flag. Here it is byte 2 of the fixed point morale multiplier.
static_assert(sdk::kExeTimestamp==0x6B12A621);
inline constexpr std::uintptr_t Occupation=0x339, Defense=0x33A, Days=0x340,
    Health=0x348, Morale=0x350, Damage=0x358, MoraleDamage=0x360;
struct Site { std::uintptr_t rva,bytes; };
inline constexpr Site layout[]={
    {0x8F31EE,0x0F000000033AB880ULL},{0x8F31FB,0x0F0000000339B880ULL},
    {0x467F8E,0x4800000340818B48ULL},{0x4683DD,0x4100000348898B4CULL},
    {0x4685FD,0x4100000350898B4CULL},{0x468821,0x4100000358918B4CULL},
    {0x469326,0xBD00000360898B4CULL}
};
inline bool Verified(std::uintptr_t base) noexcept {
    if (!base || base>UINTPTR_MAX-0x3500000) return false;
    for (auto s:layout) if (engine::Pointer(base+s.rva)!=s.bytes) return false;
    return true;
}
inline std::optional<bool> Candidate(std::uintptr_t type) noexcept {
    std::uint8_t occupation{},defense{};
    std::int64_t duration{};
    if (!type || !engine::Read(type+Occupation,occupation) || occupation>1 ||
        !engine::Read(type+Defense,defense) || defense>1 || !engine::Read(type+Days,duration)) return {};
    return !occupation && !defense && duration>0;
}
}
