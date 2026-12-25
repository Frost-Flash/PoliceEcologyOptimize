#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include "FastMem.h"

// ============================================================================
// Coordinated Blue-Circle 2D Police Dispatch Scanner Audio Controller
// Shared across callVCPD, NpcCrimeReport, PoliceAiFix, and PursuitDispatch.
// ============================================================================
namespace bc_scanner {

// Verified GTA VI Xbox v1.0.2.1 (PE TimeDateStamp 1794606036) RVAs
static constexpr uintptr_t RVA_SCANNER_MODE        = 0x0A9FBDCC; // int32_t g_PoliceScannerModeOverride (0=auto, 1=localOnly, 2=force2D, 3=force3D)
static constexpr uintptr_t RVA_SCANNER_ENABLED     = 0x0A9FBDD0; // uint8_t g_PoliceScannerEnabled
static constexpr uintptr_t RVA_SCANNER_ONLY_PRIO2  = 0x0A9FBDD2; // uint8_t: when 1, drops all priorities except 2
static constexpr uintptr_t RVA_SCANNER_ALLOW_AMB   = 0x0A9FBDD4; // uint8_t: when 0, Update skips ambient/background scanner chatter
static constexpr uintptr_t RVA_SCANNER_UNLOCK_ALL  = 0x0A9FBDD5; // uint8_t: when 1, bypasses meta[0x20]&1 type filter in 0x140365FCE
static constexpr uintptr_t RVA_SET_SCANNER_MODE    = 0x0246CAA0; // void(int mode)
// Engine call site that periodically resets g_PoliceScannerModeOverride = 0:
//   141ca6b85: 31 c9             xor  ecx, ecx
//   141ca6b87: e8 14 5f 7c 00    call 0x14246caa0 (SetScannerMode(0))
static constexpr uintptr_t RVA_ENGINE_RESET_CALL   = 0x01CA6B87;
static constexpr uint8_t   ORIG_ENGINE_RESET[5]    = { 0xE8, 0x14, 0x5F, 0x7C, 0x00 };
static constexpr uint8_t   NOP_ENGINE_RESET[5]     = { 0x90, 0x90, 0x90, 0x90, 0x90 };

using FnSetScannerMode = void (*)(int mode);

struct SharedHold {
    volatile LONG64 holdUntilMs; // Process-wide GetTickCount64() deadline
};

struct SharedOverride {
    volatile LONG mode; // 0 = auto, 1 = force_on, -1 = force_off
};

struct Controller {
    HANDLE           hMap           = nullptr;
    SharedHold*      shared         = nullptr;
    HANDLE           hOverrideMap   = nullptr;
    SharedOverride*  overrideShared = nullptr;
    uintptr_t        gameBase       = 0;
    FnSetScannerMode fnSetMode      = nullptr;
    bool             boostActive    = false;
    ULONGLONG        localHoldUntil = 0;

    void Init(uintptr_t verifiedGameBase) {
        gameBase  = verifiedGameBase;
        fnSetMode = verifiedGameBase
            ? reinterpret_cast<FnSetScannerMode>(verifiedGameBase + RVA_SET_SCANNER_MODE)
            : nullptr;

        if (!hMap) {
            char name[96] = {};
            std::snprintf(name, sizeof(name), "Local\\GTAVI_BlueCircleScanner_%lu",
                          static_cast<unsigned long>(GetCurrentProcessId()));
            hMap = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                      0, sizeof(SharedHold), name);
            if (hMap) {
                shared = reinterpret_cast<SharedHold*>(
                    MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedHold)));
                if (!shared) { CloseHandle(hMap); hMap = nullptr; }
            }
        }
        if (!hOverrideMap) {
            char name[96] = {};
            std::snprintf(name, sizeof(name), "Local\\GTAVI_BlueCircleScannerOverride_%lu",
                          static_cast<unsigned long>(GetCurrentProcessId()));
            hOverrideMap = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                              0, sizeof(SharedOverride), name);
            if (hOverrideMap) {
                overrideShared = reinterpret_cast<SharedOverride*>(
                    MapViewOfFile(hOverrideMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedOverride)));
                if (!overrideShared) { CloseHandle(hOverrideMap); hOverrideMap = nullptr; }
            }
        }
    }

    int32_t ReadManualOverride() const {
        if (!overrideShared) return 0;
        return static_cast<int32_t>(InterlockedCompareExchange(&overrideShared->mode, 0, 0));
    }

    void SetManualOverride(int32_t mode) {
        if (!overrideShared) return;
        LONG v = (mode > 0) ? 1L : ((mode < 0) ? -1L : 0L);
        InterlockedExchange(&overrideShared->mode, v);
    }

    // Atomic 8-byte LOCK CMPXCHG (0x01CA6B87..0x01CA6B8E stays within one 64B cache line)
    // so live .text is never torn mid-patch by concurrent engine threads.
    void SetEngineResetSuppressed(bool suppress) const {
        if (!gameBase) return;
        const uintptr_t addr = gameBase + RVA_ENGINE_RESET_CALL;
        if (((addr ^ (addr + 7u)) & ~static_cast<uintptr_t>(63u)) != 0u) return;
        const uint8_t* expected = suppress ? ORIG_ENGINE_RESET : NOP_ENGINE_RESET;
        const uint8_t* patch    = suppress ? NOP_ENGINE_RESET  : ORIG_ENGINE_RESET;
        uint8_t cur8[8] = {};
        std::memcpy(cur8, reinterpret_cast<const void*>(addr), 8);
        if (std::memcmp(cur8, expected, 5) != 0) return;

        uint8_t next8[8] = {};
        std::memcpy(next8, cur8, 8);
        std::memcpy(next8, patch, 5);
        LONG64 expected64 = 0, desired64 = 0;
        std::memcpy(&expected64, cur8, 8);
        std::memcpy(&desired64, next8, 8);

        DWORD oldProt = 0;
        if (VirtualProtect(reinterpret_cast<LPVOID>(addr), 8, PAGE_EXECUTE_READWRITE, &oldProt)) {
            InterlockedCompareExchange64(reinterpret_cast<volatile LONG64*>(addr), desired64, expected64);
            FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(addr), 5);
            DWORD tmp = 0;
            VirtualProtect(reinterpret_cast<LPVOID>(addr), 8, oldProt, &tmp);
        }
    }

    void ApplyPlanAFlags(bool enable) const {
        if (!gameBase) return;
        if (enable) {
            uintptr_t pOnlyPrio2 = gameBase + RVA_SCANNER_ONLY_PRIO2;
            uintptr_t pAllowAmb  = gameBase + RVA_SCANNER_ALLOW_AMB;
            uintptr_t pUnlockAll = gameBase + RVA_SCANNER_UNLOCK_ALL;
            if (fast_mem::IsWritable(pOnlyPrio2, 1)) *reinterpret_cast<volatile uint8_t*>(pOnlyPrio2) = 0;
            if (fast_mem::IsWritable(pAllowAmb,  1)) *reinterpret_cast<volatile uint8_t*>(pAllowAmb)  = 1;
            if (fast_mem::IsWritable(pUnlockAll, 1)) *reinterpret_cast<volatile uint8_t*>(pUnlockAll) = 1;
        } else {
            uintptr_t pUnlockAll = gameBase + RVA_SCANNER_UNLOCK_ALL;
            if (fast_mem::IsWritable(pUnlockAll, 1)) *reinterpret_cast<volatile uint8_t*>(pUnlockAll) = 0;
        }
    }

    void Shutdown(bool hasActiveIncidents) {
        if (boostActive) {
            ULONGLONG now = GetTickCount64();
            if (!hasActiveIncidents && ReadManualOverride() <= 0 && now >= ReadSharedHold() && fnSetMode) {
                SetEngineResetSuppressed(false);
                ApplyPlanAFlags(false);
                int32_t curMode = ReadCurrentMode();
                if (curMode == 2) {
                    fnSetMode(0);
                }
            }
            boostActive = false;
        }
        if (overrideShared) {
            UnmapViewOfFile(overrideShared);
            overrideShared = nullptr;
        }
        if (hOverrideMap) {
            CloseHandle(hOverrideMap);
            hOverrideMap = nullptr;
        }
        if (shared) {
            UnmapViewOfFile(shared);
            shared = nullptr;
        }
        if (hMap) {
            CloseHandle(hMap);
            hMap = nullptr;
        }
    }

    int32_t ReadCurrentMode() const {
        if (!gameBase) return 0;
        int32_t curMode = 0;
        fast_mem::SafeReadT(gameBase + RVA_SCANNER_MODE, curMode);
        return curMode;
    }

    uint8_t ReadScannerEnabled() const {
        if (!gameBase) return 0;
        uint8_t enabled = 0;
        fast_mem::SafeReadT(gameBase + RVA_SCANNER_ENABLED, enabled);
        return enabled;
    }

    ULONGLONG ReadSharedHold() const {
        if (!shared) return localHoldUntil;
        LONG64 v = InterlockedCompareExchange64(&shared->holdUntilMs, 0, 0);
        ULONGLONG u = v > 0 ? static_cast<ULONGLONG>(v) : 0ULL;
        return u > localHoldUntil ? u : localHoldUntil;
    }

    void ExtendHold(ULONGLONG untilMs) {
        if (untilMs > localHoldUntil) localHoldUntil = untilMs;
        if (!shared) return;
        LONG64 target = static_cast<LONG64>(untilMs);
        for (;;) {
            LONG64 cur = InterlockedCompareExchange64(&shared->holdUntilMs, 0, 0);
            if (cur >= target) break;
            if (InterlockedCompareExchange64(&shared->holdUntilMs, target, cur) == cur) break;
        }
    }

    // Pre-arm or refresh 2D scanner mode (mode = 2).
    // Returns true if this call switched mode to 2 (or first took ownership).
    bool Arm(ULONGLONG nowMs, ULONGLONG holdMs,
             int32_t* outPrevMode = nullptr, uint8_t* outEnabled = nullptr) {
        if (!gameBase || !fnSetMode) return false;
        if (ReadManualOverride() < 0) {
            int32_t curMode = ReadCurrentMode();
            if (outPrevMode) *outPrevMode = curMode;
            if (outEnabled)  *outEnabled  = ReadScannerEnabled();
            SetEngineResetSuppressed(false);
            ApplyPlanAFlags(false);
            if (curMode == 2) fnSetMode(0);
            boostActive = false;
            return false;
        }
        ExtendHold(nowMs + holdMs);
        SetEngineResetSuppressed(true);
        ApplyPlanAFlags(true);

        int32_t curMode = ReadCurrentMode();
        if (outPrevMode) *outPrevMode = curMode;
        if (outEnabled)  *outEnabled  = ReadScannerEnabled();

        if (!boostActive || curMode != 2) {
            if (curMode != 2) {
                fnSetMode(2);
            }
            boostActive = true;
            return true;
        }
        return false;
    }

    // Maintain mode = 2 while active/pending, and restore mode = 0 once all
    // mods' shared hold deadlines have expired and no blue circle exists.
    // Manual override (SetManualOverride) has higher priority than automatic mode.
    // Returns: +1 if armed/transitioned to 2, -1 if restored to 0, 0 if unchanged.
    int Maintain(ULONGLONG nowMs, bool activeOrPending, ULONGLONG tailHoldMs = 3000ULL,
                 int32_t* outPrevMode = nullptr, uint8_t* outEnabled = nullptr) {
        if (!gameBase || !fnSetMode) return 0;
        const int32_t ov = ReadManualOverride();
        if (ov < 0) {
            int32_t curMode = ReadCurrentMode();
            if (outPrevMode) *outPrevMode = curMode;
            if (outEnabled)  *outEnabled  = ReadScannerEnabled();
            boostActive = false;
            SetEngineResetSuppressed(false);
            ApplyPlanAFlags(false);
            if (curMode == 2) {
                fnSetMode(0);
                return -1;
            }
            return 0;
        }
        if (ov > 0) {
            SetEngineResetSuppressed(true);
            ApplyPlanAFlags(true);
            int32_t curMode = ReadCurrentMode();
            if (outPrevMode) *outPrevMode = curMode;
            if (outEnabled)  *outEnabled  = ReadScannerEnabled();
            if (!boostActive || curMode != 2) {
                if (curMode != 2) {
                    fnSetMode(2);
                }
                boostActive = true;
                return 1;
            }
            return 0;
        }
        if (activeOrPending) {
            return Arm(nowMs, tailHoldMs, outPrevMode, outEnabled) ? 1 : 0;
        }
        if (boostActive && nowMs >= ReadSharedHold()) {
            SetEngineResetSuppressed(false);
            ApplyPlanAFlags(false);
            int32_t curMode = ReadCurrentMode();
            boostActive = false;
            if (curMode == 2) {
                fnSetMode(0);
                return -1;
            }
        }
        return 0;
    }
};

} // namespace bc_scanner
