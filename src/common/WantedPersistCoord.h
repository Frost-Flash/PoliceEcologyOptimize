#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <atomic>
#include <cstdint>
#include <cstdio>

// ============================================================================
// Wanted NPC Persistence Shared Whitelist
// Process-scoped named shared memory ("Local\GTAVI_WantedPersist_<PID>")
// published by PursuitDispatch so other mods can distinguish freeroam wanted
// NPCs promoted to persistent entities from real mission/story entities.
// ============================================================================
namespace WantedPersistCoord {

static_assert(std::atomic<uint32_t>::is_always_lock_free, "atomic<uint32_t> must be lock-free");
static_assert(std::atomic<uint64_t>::is_always_lock_free, "atomic<uint64_t> must be lock-free");

static constexpr uint32_t MAGIC     = 0x57505253u; // 'WPRS'
static constexpr uint32_t VERSION   = 1u;
static constexpr int      MAX_SLOTS = 16;
static constexpr uint64_t STALE_MS  = 3000ULL;

struct SharedState {
    std::atomic<uint32_t> magic;
    std::atomic<uint32_t> version;
    std::atomic<uint64_t> lastHeartbeatMs;
    std::atomic<uint32_t> suspectHandles[MAX_SLOTS];
};

namespace detail {
    inline HANDLE                    g_hMap   = nullptr;
    inline std::atomic<SharedState*> g_shared{nullptr};
}

inline bool Init() {
    if (detail::g_shared.load(std::memory_order_acquire)) return true;

    char name[96] = {};
    std::snprintf(name, sizeof(name), "Local\\GTAVI_WantedPersist_%lu",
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
    for (int i = 0; i < MAX_SLOTS; ++i) {
        s->suspectHandles[i].store(0u, std::memory_order_relaxed);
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

inline void Publish(const uint32_t* handles, int count, uint64_t nowMs) {
    SharedState* s = detail::g_shared.load(std::memory_order_acquire);
    if (!s && !Init()) return;
    s = detail::g_shared.load(std::memory_order_acquire);
    if (!s) return;

    const int n = (count > MAX_SLOTS) ? MAX_SLOTS : (count < 0 ? 0 : count);
    for (int i = 0; i < MAX_SLOTS; ++i) {
        uint32_t h = (handles && i < n) ? handles[i] : 0u;
        s->suspectHandles[i].store(h, std::memory_order_relaxed);
    }
    s->lastHeartbeatMs.store(nowMs, std::memory_order_release);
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

inline bool IsPersisted(uint32_t handle, uint64_t nowMs) {
    if (handle == 0u) return false;
    const SharedState* s = detail::g_shared.load(std::memory_order_acquire);
    if (!IsActiveSnapshot(s, nowMs)) return false;
    for (int i = 0; i < MAX_SLOTS; ++i) {
        if (s->suspectHandles[i].load(std::memory_order_relaxed) == handle) {
            return true;
        }
    }
    return false;
}

} // namespace WantedPersistCoord
