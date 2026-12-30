#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>

// ============================================================================
// PeoSettingsCoord.h — Process-Scoped Shared Memory for PEO Hot-Reload Settings
//
// Schema v2: Per-module atomic version counters.
// Named mapping: "Local\\GTAVI_PEO_SettingsCoord_<PID>"
// Published by PEO_Settings.asi (native VISE Settings Page UI) and polled
// lock-free by ArrestNPC, callVCPD, NpcCrimeReport, PoliceAiFix, and
// PursuitDispatch with a single atomic load in the steady-state fast path.
// ============================================================================
namespace PeoSettingsCoord {

static_assert(std::atomic<uint32_t>::is_always_lock_free, "atomic<uint32_t> must be lock-free");

static constexpr uint32_t MAGIC          = 0x50454F53u; // 'PEOS'
static constexpr uint32_t SCHEMA_VERSION = 2u;

enum ModuleId : uint32_t {
    MOD_ARREST_NPC       = 0u,
    MOD_CALL_VCPD        = 1u,
    MOD_NPC_CRIME        = 2u,
    MOD_POLICE_AI_FIX    = 3u,
    MOD_PURSUIT_DISPATCH = 4u,
    MOD_COUNT            = 5u
};

struct SharedState {
    std::atomic<uint32_t> magic;
    std::atomic<uint32_t> schemaVersion;
    std::atomic<uint32_t> modSeq[MOD_COUNT];
};

namespace detail {
    inline HANDLE                    g_hMap   = nullptr;
    inline std::atomic<SharedState*> g_shared{nullptr};
}

inline bool Init() {
    if (detail::g_shared.load(std::memory_order_acquire)) return true;

    char name[96] = {};
    std::snprintf(name, sizeof(name), "Local\\GTAVI_PEO_SettingsCoord_%lu",
                  static_cast<unsigned long>(GetCurrentProcessId()));

    HANDLE hMap = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE,
                                     0, sizeof(SharedState), name);
    if (!hMap) return false;

    SharedState* ptr = reinterpret_cast<SharedState*>(
        MapViewOfFile(hMap, FILE_MAP_ALL_ACCESS, 0, 0, sizeof(SharedState)));
    if (!ptr) {
        CloseHandle(hMap);
        return false;
    }

    uint32_t expected = 0;
    if (ptr->magic.load(std::memory_order_acquire) != MAGIC) {
        ptr->schemaVersion.store(SCHEMA_VERSION, std::memory_order_release);
        ptr->magic.compare_exchange_strong(expected, MAGIC, std::memory_order_acq_rel);
    }
    if (ptr->magic.load(std::memory_order_acquire) != MAGIC ||
        ptr->schemaVersion.load(std::memory_order_acquire) != SCHEMA_VERSION) {
        UnmapViewOfFile(ptr);
        CloseHandle(hMap);
        return false;
    }

    detail::g_hMap = hMap;
    detail::g_shared.store(ptr, std::memory_order_release);
    return true;
}

inline void Shutdown() {
    SharedState* s = detail::g_shared.exchange(nullptr, std::memory_order_acq_rel);
    if (s) {
        UnmapViewOfFile(s);
    }
    if (detail::g_hMap) {
        CloseHandle(detail::g_hMap);
        detail::g_hMap = nullptr;
    }
}

inline void PublishModuleChanged(uint32_t modMask) {
    if (modMask == 0u) return;
    SharedState* s = detail::g_shared.load(std::memory_order_acquire);
    if (!s && !Init()) return;
    s = detail::g_shared.load(std::memory_order_acquire);
    if (!s) return;

    for (uint32_t i = 0u; i < MOD_COUNT; ++i) {
        if ((modMask & (1u << i)) != 0u) {
            s->modSeq[i].fetch_add(1u, std::memory_order_acq_rel);
        }
    }
}

inline bool PollModuleChanged(ModuleId mod, uint32_t& lastSeq) {
    if (static_cast<uint32_t>(mod) >= MOD_COUNT) return false;
    SharedState* s = detail::g_shared.load(std::memory_order_acquire);
    if (!s) {
        if (!Init()) return false;
        s = detail::g_shared.load(std::memory_order_acquire);
        if (!s) return false;
    }

    const uint32_t seq = s->modSeq[mod].load(std::memory_order_acquire);
    if (seq == 0u || seq == lastSeq) return false;

    if (s->magic.load(std::memory_order_acquire) != MAGIC ||
        s->schemaVersion.load(std::memory_order_acquire) != SCHEMA_VERSION) {
        return false;
    }

    lastSeq = seq;
    return true;
}

} // namespace PeoSettingsCoord
