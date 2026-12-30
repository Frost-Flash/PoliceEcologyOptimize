#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>

// ============================================================================
// Coordinated Arrest Ownership Shared State
// Process-scoped named shared memory ("Local\GTAVI_ArrestNPC_<PID>") shared
// across ArrestNPC, PoliceAiFix, and PursuitDispatch (lock-free readers).
// ============================================================================
namespace ArrestCoord {

static_assert(std::atomic<uint32_t>::is_always_lock_free, "atomic<uint32_t> must be lock-free");
static_assert(std::atomic<uint64_t>::is_always_lock_free, "atomic<uint64_t> must be lock-free");

static constexpr uint32_t MAGIC        = 0x41525243u; // 'ARRC'
static constexpr uint32_t VERSION      = 1u;
static constexpr int      MAX_COPS     = 16;
static constexpr int      MAX_SUSPECTS = 16;
static constexpr uint64_t STALE_MS     = 3000ULL;

struct SharedState {
    std::atomic<uint32_t> magic;
    std::atomic<uint32_t> version;
    std::atomic<uint64_t> lastHeartbeatMs;
    std::atomic<uint32_t> copHandles[MAX_COPS];
    std::atomic<uint32_t> suspectHandles[MAX_SUSPECTS];
};

namespace detail {
    inline HANDLE                    g_hMap   = nullptr;
    inline std::atomic<SharedState*> g_shared{nullptr};
}

inline bool Init() {
    if (detail::g_shared.load(std::memory_order_acquire)) return true;

    char name[96] = {};
    std::snprintf(name, sizeof(name), "Local\\GTAVI_ArrestNPC_%lu",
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

    // Tag magic/version once; zero-init guarantees clean baseline.
    uint32_t expected = 0;
    if (ptr->magic.load(std::memory_order_acquire) != MAGIC) {
        ptr->version.store(VERSION, std::memory_order_release);
        ptr->magic.compare_exchange_strong(expected, MAGIC, std::memory_order_acq_rel);
    }

    detail::g_hMap = hMap;
    detail::g_shared.store(ptr, std::memory_order_release);
    return true;
}

inline void Clear() {
    SharedState* s = detail::g_shared.load(std::memory_order_acquire);
    if (!s) return;
    for (int i = 0; i < MAX_COPS; ++i) {
        s->copHandles[i].store(0, std::memory_order_relaxed);
    }
    for (int i = 0; i < MAX_SUSPECTS; ++i) {
        s->suspectHandles[i].store(0, std::memory_order_relaxed);
    }
    s->lastHeartbeatMs.store(0ULL, std::memory_order_release);
}

inline void Shutdown(bool clearSlots = false) {
    if (clearSlots) {
        Clear();
    }
    SharedState* s = detail::g_shared.exchange(nullptr, std::memory_order_acq_rel);
    if (s) {
        UnmapViewOfFile(s);
    }
    if (detail::g_hMap) {
        CloseHandle(detail::g_hMap);
        detail::g_hMap = nullptr;
    }
}

inline void Publish(const uint32_t* cops, int copCount,
                    const uint32_t* suspects, int suspectCount,
                    uint64_t nowMs) {
    SharedState* s = detail::g_shared.load(std::memory_order_acquire);
    if (!s && !Init()) return;
    s = detail::g_shared.load(std::memory_order_acquire);
    if (!s) return;

    const int nCops = (copCount > MAX_COPS) ? MAX_COPS : (copCount < 0 ? 0 : copCount);
    for (int i = 0; i < MAX_COPS; ++i) {
        uint32_t h = (cops && i < nCops) ? cops[i] : 0u;
        s->copHandles[i].store(h, std::memory_order_relaxed);
    }

    const int nSus = (suspectCount > MAX_SUSPECTS) ? MAX_SUSPECTS : (suspectCount < 0 ? 0 : suspectCount);
    for (int i = 0; i < MAX_SUSPECTS; ++i) {
        uint32_t h = (suspects && i < nSus) ? suspects[i] : 0u;
        s->suspectHandles[i].store(h, std::memory_order_relaxed);
    }

    s->lastHeartbeatMs.store((nCops > 0 || nSus > 0) ? nowMs : 0ULL, std::memory_order_release);
}

inline bool IsActiveSnapshot(const SharedState* s, uint64_t nowMs) {
    if (!s) return false;
    if (s->magic.load(std::memory_order_acquire) != MAGIC) return false;
    if (s->version.load(std::memory_order_acquire) != VERSION) return false;
    uint64_t hb = s->lastHeartbeatMs.load(std::memory_order_acquire);
    if (hb == 0ULL) return false;
    if (nowMs > hb && (nowMs - hb) > STALE_MS) return false;
    return true;
}

inline bool IsCopOwned(uint32_t handle, uint64_t nowMs) {
    if (handle == 0u) return false;
    const SharedState* s = detail::g_shared.load(std::memory_order_acquire);
    if (!IsActiveSnapshot(s, nowMs)) return false;
    for (int i = 0; i < MAX_COPS; ++i) {
        if (s->copHandles[i].load(std::memory_order_relaxed) == handle) {
            return true;
        }
    }
    return false;
}

inline bool IsCopOwnedNow(uint32_t handle) {
    if (handle == 0u) return false;
    const SharedState* s = detail::g_shared.load(std::memory_order_acquire);
    if (!s || s->lastHeartbeatMs.load(std::memory_order_acquire) == 0ULL) return false;
    return IsCopOwned(handle, GetTickCount64());
}

inline bool IsSuspectOwned(uint32_t handle, uint64_t nowMs) {
    if (handle == 0u) return false;
    const SharedState* s = detail::g_shared.load(std::memory_order_acquire);
    if (!IsActiveSnapshot(s, nowMs)) return false;
    for (int i = 0; i < MAX_SUSPECTS; ++i) {
        if (s->suspectHandles[i].load(std::memory_order_relaxed) == handle) {
            return true;
        }
    }
    return false;
}

} // namespace ArrestCoord
