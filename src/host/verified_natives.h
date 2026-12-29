#pragma once

#include <natives.h>

namespace shellco::host::verified {

// VISE 0.9.5 source and the 1.0.2.1 audit resolve holes in the generated ViceHook signatures.
inline constexpr std::uint64_t get_model = 0x6DEF2C9A2589560CULL;
// Named IS_THIS_MODEL_A_CAR in 0.37, unnamed in the 0.20 compatibility SDK.
inline constexpr std::uint64_t is_car = 0x53852E42645E00E9ULL;
inline constexpr std::uint64_t get_target = 0x6637598F5199C222ULL;
inline constexpr std::uint64_t get_closest_ped = 0x58807E9B3CC54789ULL;
inline constexpr std::uint64_t create_group = 0xF011E5C26FC8F141ULL;
inline constexpr std::uint64_t escort_teleport = 0x4C0DB9B8D1D0BDBFULL;
inline constexpr std::uint64_t set_waypoint = 0x43D5F41AED047FF0ULL;
inline constexpr std::uint64_t add_rel_group = 0xD6A6DBC9C781CF9AULL;
inline constexpr std::uint64_t get_selected_weapon = 0xA8FED2547BDA3A0FULL;
inline constexpr std::uint64_t give_item = 0x5649534547495631ULL;
inline constexpr std::uint32_t unarmed_weapon = 0xA2719263u;

struct alignas(16) EntityBuffer {
    Entity entity;
    [[nodiscard]] Any address() { return reinterpret_cast<Any>(&entity); }
};
static_assert(sizeof(EntityBuffer) == 16 && alignof(EntityBuffer) == 16);

}
