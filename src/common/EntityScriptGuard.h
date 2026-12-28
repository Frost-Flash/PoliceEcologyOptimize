// ============================================================================
// EntityScriptGuard.h — shared mission / random-event / script-ped filter
//
// GTA VI v1.0.2.1 (PE TimeDateStamp 1794606036).
//
// Verified directly from game_scarlett_master.exe disassembly:
//   1. ENTITY::IS_ENTITY_A_MISSION_ENTITY (0xB24B442EEC7E6F09, RVA 0x03C0D820 -> 0x1420843F0):
//        142084419: mov ecx, 0x380000
//        14208441e: and ecx, DWORD PTR [rax+0xe8]
//        142084424: cmp ecx, 0x180000
//        14208442a: sete al
//      Bits 18..21 of [entity+0xE8] store ePopType:
//        1..5 = ambient / parked / patrol / scenario / dispatch population
//        6    = POPTYPE_PERMANENT (persistent / story / special NPCs)
//        7    = POPTYPE_MISSION   (mission & random-event / world-script entities)
//      ((e8 & 0x380000) == 0x180000) is true iff popType == 6 || popType == 7.
//
//   2. SUB_B2F490 (0x140B2F4F8..0x140B2F521) native script/world-event lock check ("c820"):
//        p20 = 0x144EDA820(rawSlot)   // Ped ECS component 0x20 (config/state flags)
//        if (p20 != nullptr) {
//            x10 = *(uint32_t*)(p20 + 0x10);
//            x14 = *(uint32_t*)(p20 + 0x14);
//            locked = 0x145478B60(x10, x14, 0, 0, 1);
//        }
//      Catches ambient cops (popType 1..5) temporarily locked by world events / scripts.
//
// Thread safety:
//   - ScriptMain helpers use fast_mem::SafeReadT.
//   - Engine-thread hook helpers (*Direct) read validated engine pointers directly
//     without touching fast_mem's static per-thread cache.
// ============================================================================
#pragma once

#include <cstdint>
#include "FastMem.h"

namespace entity_script_guard {

static constexpr uintptr_t RVA_GET_PED_COMP20  = 0x04EDA820ULL;
static constexpr uintptr_t RVA_CHECK_PED_LOCK  = 0x05478B60ULL;
static constexpr uint32_t  POPTYPE_MISSION_MASK = 0x00380000u;
static constexpr uint32_t  POPTYPE_MISSION_VAL  = 0x00180000u; // popType == 6 || popType == 7

using FnGetPedComp20 = void* (*)(uint32_t rawSlot);
using FnCheckPedLock = bool  (*)(uint32_t x10, uint32_t x14, uint32_t a3, uint32_t a4, uint8_t a5);

// Read ePopType (bits 18..21 of [entity+0xE8]).
inline uint32_t GetPopTypeDirect(uintptr_t pedObj) {
    if (pedObj <= 0x10000ULL) return 0u;
    const uint32_t e8 = *reinterpret_cast<const uint32_t*>(pedObj + 0xE8);
    return (e8 >> 18) & 0xFu;
}

inline uint32_t GetPopType(uintptr_t pedObj) {
    if (pedObj <= 0x10000ULL) return 0u;
    uint32_t e8 = 0u;
    if (!fast_mem::SafeReadT(pedObj + 0xE8, e8)) return 0u;
    return (e8 >> 18) & 0xFu;
}

// Configurable guard: always blocks POPTYPE_PERMANENT (6); optionally blocks POPTYPE_MISSION (7).
inline bool IsBlockedScriptPedDirect(uintptr_t pedObj, bool blockPop7) {
    const uint32_t pop = GetPopTypeDirect(pedObj);
    return (pop == 6u) || (blockPop7 && pop == 7u);
}

inline bool IsBlockedScriptPed(uintptr_t pedObj, bool blockPop7) {
    const uint32_t pop = GetPopType(pedObj);
    return (pop == 6u) || (blockPop7 && pop == 7u);
}

// Exact equivalent of ENTITY::IS_ENTITY_A_MISSION_ENTITY (popType == 6 || popType == 7).
inline bool IsMissionOrPermanentPedDirect(uintptr_t pedObj) {
    return IsBlockedScriptPedDirect(pedObj, true);
}

inline bool IsMissionOrPermanentPed(uintptr_t pedObj) {
    return IsBlockedScriptPed(pedObj, true);
}

// Native SUB_B2F490 c820 check: true when ped's ECS comp 0x20 carries script/world-event lock bits.
inline bool IsScriptLockedPed(uintptr_t gameBase, uint32_t rawSlot) {
    if (gameBase <= 0x10000ULL || rawSlot == 0u) return false;
    auto fnComp20 = reinterpret_cast<FnGetPedComp20>(gameBase + RVA_GET_PED_COMP20);
    void* p20 = fnComp20(rawSlot);
    if (!p20) return false;
    uint64_t x1014 = 0u;
    if (!fast_mem::SafeReadT(reinterpret_cast<uintptr_t>(p20) + 0x10, x1014)) return false;
    const uint32_t x10 = static_cast<uint32_t>(x1014 & 0xFFFFFFFFULL);
    const uint32_t x14 = static_cast<uint32_t>(x1014 >> 32);
    auto fnCheck = reinterpret_cast<FnCheckPedLock>(gameBase + RVA_CHECK_PED_LOCK);
    return fnCheck(x10, x14, 0u, 0u, 1u);
}

// Full guard for cop peds (permanent / optional popType=7 entity OR script/world-event lock).
inline bool IsProtectedCopPed(uintptr_t gameBase, uintptr_t pedObj, uint32_t rawSlot, bool blockPop7 = true) {
    return IsBlockedScriptPed(pedObj, blockPop7) || IsScriptLockedPed(gameBase, rawSlot);
}

} // namespace entity_script_guard
