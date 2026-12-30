// ============================================================================
// SafeEntityRelease.h — cross-script safe mission-entity release helper
//
// GTA VI Xbox v1.0.2.1 (PE TimeDateStamp 1794606036).
//
// Background:
//   ENTITY::SET_ENTITY_AS_NO_LONGER_NEEDED (RVA 0x03C13010 -> 0x141556AA0 ->
//   0x141556B00) checks `entity->GetScriptHandler() == GetCurrentScriptHandler()`
//   at 0x141556B55..63. Under VISE, tick borrowed script threads vary, so
//   calling the native from a different script thread silently returns false
//   without zeroing the EntityRef pointer, leaving the entity permanently
//   pinned as POPTYPE_MISSION (popType == 7).
//
//   CEntity::ReleaseFromScript (RVA 0x05253D10) resolves the entity's own
//   CScriptHandler directly and detaches it regardless of the current script
//   thread.
//
// Performance:
//   Zero hot-path overhead — call ReleaseIfStillMission ONLY on the cold path
//   when the native SET_*_AS_NO_LONGER_NEEDED did not zero out the EntityRef.
// ============================================================================
#pragma once

#include <cstdint>
#include "FastMem.h"

namespace safe_entity_release {

static constexpr uintptr_t RVA_SCRIPT_NATIVE_LOCK         = 0x0AAD44E0ULL;
static constexpr uintptr_t RVA_SCRIPT_NATIVE_LOCK_ACQUIRE = 0x00004B40ULL;
static constexpr uintptr_t RVA_SCRIPT_NATIVE_LOCK_RELEASE = 0x04D9DAB0ULL;
static constexpr uintptr_t RVA_RESOLVE_CENTITY            = 0x007BA630ULL; // RTTI 0x291DD2F1 (any CEntity*)
static constexpr uintptr_t RVA_IS_PLAYER_PED_SLOT         = 0x04E238F0ULL; // uint8_t(uint32_t rawSlot)
static constexpr uintptr_t RVA_ENTITY_RELEASE_FROM_SCRIPT = 0x05253D10ULL; // void(void* entityObj, uint8_t markNoLongerNeeded)

struct RawEntityRef {
    uint64_t lo;
    uint64_t hi;
};

struct ReleaseOutcome {
    bool     released     = false; // true if already gone, already non-mission, or successfully released
    bool     usedFallback = false; // true if cross-script CEntity::ReleaseFromScript was invoked
    uint32_t popBefore    = 0;
    uint32_t popAfter     = 0;
};

// Cold-path fallback called ONLY when native SET_*_AS_NO_LONGER_NEEDED did NOT
// zero out the passed EntityRef copy.
inline ReleaseOutcome ReleaseIfStillMission(uintptr_t gameBase, uint64_t refLo, uint64_t refHi) {
    ReleaseOutcome out{};
    if (gameBase <= 0x10000ULL || (refLo | refHi) == 0ULL) {
        return out;
    }

    using FnLockOp            = void (*)(void*);
    using FnResolveCEntity    = uintptr_t (*)(const RawEntityRef*);
    using FnIsPlayerPedSlot   = uint8_t (*)(uint32_t);
    using FnReleaseFromScript = void (*)(void*, uint8_t);

    auto fnAcquire = reinterpret_cast<FnLockOp>(gameBase + RVA_SCRIPT_NATIVE_LOCK_ACQUIRE);
    auto fnRelease = reinterpret_cast<FnLockOp>(gameBase + RVA_SCRIPT_NATIVE_LOCK_RELEASE);
    void* lockObj  = reinterpret_cast<void*>(gameBase + RVA_SCRIPT_NATIVE_LOCK);

    fnAcquire(lockObj);

    auto fnResolve = reinterpret_cast<FnResolveCEntity>(gameBase + RVA_RESOLVE_CENTITY);
    RawEntityRef rawRef{ refLo, refHi };
    const uintptr_t obj = fnResolve(&rawRef);
    if (obj <= 0x10000ULL) {
        fnRelease(lockObj);
        out.released = true;
        return out;
    }

    uint32_t e8 = 0u;
    if (!fast_mem::SafeReadT(obj + 0xE8, e8)) {
        fnRelease(lockObj);
        return out;
    }
    const uint32_t popBefore = (e8 >> 18) & 0xFu;
    out.popBefore = popBefore;
    out.popAfter  = popBefore;

    // Only release POPTYPE_MISSION (7). Never forcibly strip POPTYPE_PERMANENT (6)
    // or touch already-ambient (1..5) entities.
    if (popBefore != 7u) {
        fnRelease(lockObj);
        out.released = (popBefore != 6u);
        return out;
    }

    // Mirror engine's player-ped guard from 0x141556B06..1C.
    uint8_t entType = 0u;
    if (fast_mem::SafeReadT(obj + 0x30, entType) && entType == 3u) {
        uint32_t rawSlot = 0u;
        if (fast_mem::SafeReadT(obj + 0x9C, rawSlot)) {
            auto fnIsPlayerPed = reinterpret_cast<FnIsPlayerPedSlot>(gameBase + RVA_IS_PLAYER_PED_SLOT);
            if (fnIsPlayerPed(rawSlot) != 0u) {
                fnRelease(lockObj);
                return out;
            }
        }
    }

    auto fnReleaseFromScript = reinterpret_cast<FnReleaseFromScript>(gameBase + RVA_ENTITY_RELEASE_FROM_SCRIPT);
    fnReleaseFromScript(reinterpret_cast<void*>(obj), 1u);
    out.usedFallback = true;

    uint32_t e8After = 0u;
    if (fast_mem::SafeReadT(obj + 0xE8, e8After)) {
        out.popAfter = (e8After >> 18) & 0xFu;
        out.released = (out.popAfter != 7u);
    }
    fnRelease(lockObj);
    return out;
}

} // namespace safe_entity_release
