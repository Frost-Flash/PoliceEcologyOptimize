// ============================================================================
// MissionGuard.h — shared 'player is doing a mission' suspend gate
//
// GTA VI v1.0.2.1 (PE TimeDateStamp 1794606036).
//
// Primary signal — real MISC::SET_MISSION_FLAG (0x37A6A63FE57FA549):
//   Handler at RVA 0x03E90DF0 -> 0x143E95DE0 writes a single byte global:
//     143e95de0: cmp BYTE PTR [rip+0x5fab052], cl  # 0x149e40e38
//     143e95de8: mov BYTE PTR [rip+0x5fab04a], cl  # 0x149e40e38
//   Preferred ImageBase 0x140000000 => RVA 0x09E40E38.
//
// Secondary signal — PLAYER::_SET_PED_SWAP_ACTIVE (0xA57D0A7C46C570F5):
//   Handler at RVA 0x03E90E40 -> 0x143E95DD0 writes:
//     143e95dd0: mov BYTE PTR [rip+0x5a626d2], cl  # 0x1498f84a8
//   Preferred ImageBase 0x140000000 => RVA 0x098F84A8.
//   (ViceHook's JSON previously mislabeled this as SET_MISSION_FLAG.)
//
// Tertiary signal — ANIMSCENE::_IS_CUTSCENE_PLAYING (0x5729033625EDA6F2,
//   RVA 0x04BF56C0): passed in optionally from each mod's ScriptMain fiber
//   so mission intro/outro cutscenes stay suspended even before/after
//   SET_MISSION_FLAG flips.
//
// The .data virtual section spans RVA 0x67E2000..0xABCE398 (VirtualSize 0x43EC398),
// so both 0x09E40E38 and 0x098F84A8 are mapped BSS bytes.
//
// All participating mods poll these in their ScriptMain loop. Suspension enters
// after enterConfirmMs and resumes only after all signals have been false for
// resumeDelayMs, avoiding flicker between mission phases and cutscenes.
//
// This header only reports transitions; each mod performs its own cleanup.
// ============================================================================
#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include "FastMem.h"

namespace mission_guard {

static constexpr uintptr_t RVA_MISSION_FLAG         = 0x09E40E38ULL; // MISC::SET_MISSION_FLAG (0x37A6A63FE57FA549)
static constexpr uintptr_t RVA_PED_SWAP_ACTIVE      = 0x098F84A8ULL; // PLAYER::_SET_PED_SWAP_ACTIVE (0xA57D0A7C46C570F5)
static constexpr uint64_t  HASH_IS_CUTSCENE_PLAYING = 0x5729033625EDA6F2ULL; // ANIMSCENE::_IS_CUTSCENE_PLAYING
static constexpr DWORD     ENTER_CONFIRM_MS         = 150;
static constexpr DWORD     DEFAULT_RESUME_DELAY_MS  = 2000;

enum Transition { kNone = 0, kEntered = 1, kExited = 2 };

// Safe read: region-cached VirtualQuery + memcpy (fallback to ReadProcessMemory)
// never raises 0xC0000005 and avoids per-tick kernel syscalls.
inline bool ReadByteFlag(uintptr_t gameBase, uintptr_t rva) {
    if (gameBase < 0x10000) return false;
    uint8_t flag = 0;
    if (!fast_mem::SafeReadT(gameBase + rva, flag)) return false;
    return flag != 0;
}

inline bool ReadMissionFlag(uintptr_t gameBase) {
    return ReadByteFlag(gameBase, RVA_MISSION_FLAG);
}

inline bool ReadPedSwapActive(uintptr_t gameBase) {
    return ReadByteFlag(gameBase, RVA_PED_SWAP_ACTIVE);
}

struct Guard {
    bool  enabled = true;
    DWORD enterConfirmMs = ENTER_CONFIRM_MS;
    DWORD resumeDelayMs = DEFAULT_RESUME_DELAY_MS;

    bool  initialized = false;
    bool  suspended = false;
    bool  lastMissionFlag = false;
    bool  lastPedSwap = false;
    bool  lastCutscene = false;
    bool  truePending = false;
    bool  falsePending = false;
    DWORD trueSinceMs = 0;
    DWORD falseSinceMs = 0;

    Transition Update(uintptr_t gameBase, DWORD nowMs, bool cutscenePlaying = false) {
        if (!enabled) {
            initialized = true;
            suspended = false;
            lastMissionFlag = false;
            lastPedSwap = false;
            lastCutscene = false;
            truePending = false;
            falsePending = false;
            return kNone;
        }
        const bool missionFlag = ReadMissionFlag(gameBase);
        const bool pedSwap = ReadPedSwapActive(gameBase);
        const bool flag = missionFlag || pedSwap || cutscenePlaying;
        lastMissionFlag = missionFlag;
        lastPedSwap = pedSwap;
        lastCutscene = cutscenePlaying;
        if (!initialized) {
            initialized = true;
            if (flag) {
                suspended = true;
                truePending = false;
                falsePending = false;
                return kEntered;
            }
            suspended = false;
            truePending = false;
            falsePending = false;
            return kNone;
        }
        if (flag) {
            falsePending = false;
            if (!suspended) {
                if (!truePending) {
                    truePending = true;
                    trueSinceMs = nowMs;
                }
                if (static_cast<DWORD>(nowMs - trueSinceMs) >= enterConfirmMs) {
                    suspended = true;
                    truePending = false;
                    return kEntered;
                }
            }
        } else {
            truePending = false;
            if (suspended) {
                if (!falsePending) {
                    falsePending = true;
                    falseSinceMs = nowMs;
                }
                if (static_cast<DWORD>(nowMs - falseSinceMs) >= resumeDelayMs) {
                    suspended = false;
                    falsePending = false;
                    return kExited;
                }
            } else {
                falsePending = false;
            }
        }
        return kNone;
    }

    bool IsSuspended() const { return enabled && suspended; }
};

} // namespace mission_guard
