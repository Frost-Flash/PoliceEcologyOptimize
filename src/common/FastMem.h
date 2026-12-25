#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <cstring>

// ============================================================================
// FastMem.h — VirtualQuery region-cached safe memory reader (ScriptMain ONLY)
//
// Eliminates ~99% of ReadProcessMemory / VirtualQuery syscalls in hot loops:
//   - Verified regions are cached for 30s (avoids VAD-lock contention with game
//     streaming threads) with O(1) last-hit fast path.
//   - Falls back to ReadProcessMemory ONLY when a read straddles two adjacent
//     committed regions (not for invalid/unmapped addresses).
//   - WARNING: DefaultCache() is unsynchronized; NEVER call from engine-thread
//     hooks or concurrent threads (use direct reads on validated pointers there).
//   - No <mutex>, no heap allocations, no extra CRT/TLS imports.
// ============================================================================
namespace fast_mem {

struct RegionEntry {
    uintptr_t base;
    uintptr_t end;
    bool      writable;
};

struct Cache {
    static constexpr int   kCapacity  = 32;
    static constexpr DWORD kRefreshMs = 30000u; // 30s TTL: avoids per-tick VirtualQuery VAD-lock contention with game streaming threads
    RegionEntry entries[kCapacity]{};
    int         count       = 0;
    int         nextEvict   = 0;
    int         lastHit     = 0;
    DWORD       tickStampMs = 0;

    inline void BeginTick(DWORD nowMs = 0) {
        if (count == 0) return;
        DWORD now = nowMs ? nowMs : GetTickCount();
        if ((now - tickStampMs) >= kRefreshMs) {
            count       = 0;
            nextEvict   = 0;
            lastHit     = 0;
            tickStampMs = now;
        }
    }

    inline void EnsureFresh() {
        if (count > 0) {
            DWORD now = GetTickCount();
            if ((now - tickStampMs) >= kRefreshMs) {
                count       = 0;
                nextEvict   = 0;
                lastHit     = 0;
                tickStampMs = now;
            }
        }
    }

    inline bool QueryAndCache(uintptr_t addr, size_t size, bool needWrite, bool* outStraddled = nullptr) {
        if (outStraddled) *outStraddled = false;
        if (addr < 0x10000ULL || size == 0 || (addr + size) < addr) return false;
        EnsureFresh();

        const uintptr_t reqEnd = addr + size;
        if (lastHit < count) {
            const RegionEntry& e = entries[lastHit];
            if (addr >= e.base && addr < e.end) {
                if (reqEnd <= e.end) return !needWrite || e.writable;
                if (outStraddled) *outStraddled = (!needWrite || e.writable);
                return false;
            }
        }
        for (int i = 0; i < count; ++i) {
            const RegionEntry& e = entries[i];
            if (addr >= e.base && addr < e.end) {
                lastHit = i;
                if (reqEnd <= e.end) return !needWrite || e.writable;
                if (outStraddled) *outStraddled = (!needWrite || e.writable);
                return false;
            }
        }

        MEMORY_BASIC_INFORMATION mbi{};
        if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) != sizeof(mbi)) {
            return false;
        }
        if (mbi.State != MEM_COMMIT) return false;
        if (mbi.Protect & PAGE_GUARD) return false;
        const DWORD p = mbi.Protect & 0xFFu;
        if (p == PAGE_NOACCESS) return false;

        const bool writable = (p == PAGE_READWRITE || p == PAGE_EXECUTE_READWRITE);
        const bool readable = writable || (p == PAGE_READONLY || p == PAGE_WRITECOPY ||
                                           p == PAGE_EXECUTE_READ || p == PAGE_EXECUTE_WRITECOPY);
        if (!readable) return false;

        const uintptr_t regBase = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        const uintptr_t regEnd  = regBase + mbi.RegionSize;
        if (regEnd <= regBase) return false;

        if (count == 0) {
            tickStampMs = GetTickCount();
        }
        int slot = 0;
        if (count < kCapacity) {
            slot = count++;
            entries[slot] = RegionEntry{ regBase, regEnd, writable };
        } else {
            slot = nextEvict;
            entries[slot] = RegionEntry{ regBase, regEnd, writable };
            nextEvict = (nextEvict + 1) % kCapacity;
        }
        lastHit = slot;

        if (needWrite && !writable) return false;
        if (reqEnd <= regEnd) return true;
        if (outStraddled) *outStraddled = true;
        return false;
    }

    inline bool IsReadable(uintptr_t addr, size_t size) {
        return QueryAndCache(addr, size, false);
    }

    inline bool IsWritable(uintptr_t addr, size_t size) {
        return QueryAndCache(addr, size, true);
    }

    inline bool SafeRead(uintptr_t addr, void* dst, size_t len) {
        if (!dst || addr < 0x10000ULL || len == 0 || (addr + len) < addr) return false;
        bool straddled = false;
        if (QueryAndCache(addr, len, false, &straddled)) {
            std::memcpy(dst, reinterpret_cast<const void*>(addr), len);
            return true;
        }
        if (!straddled) return false;
        // Fallback only when a read spans two adjacent committed regions.
        SIZE_T got = 0;
        return ReadProcessMemory(GetCurrentProcess(),
                                 reinterpret_cast<LPCVOID>(addr),
                                 dst, len, &got) && (got == len);
    }
};

inline Cache& DefaultCache() {
    static Cache s_cache;
    return s_cache;
}

inline void BeginTick(DWORD nowMs = 0) {
    DefaultCache().BeginTick(nowMs);
}

inline bool IsReadable(uintptr_t addr, size_t size) {
    return DefaultCache().IsReadable(addr, size);
}

inline bool IsWritable(uintptr_t addr, size_t size) {
    return DefaultCache().IsWritable(addr, size);
}

inline bool SafeRead(uintptr_t addr, void* dst, size_t len) {
    return DefaultCache().SafeRead(addr, dst, len);
}

template <typename T>
inline bool SafeReadT(uintptr_t addr, T& out) {
    return DefaultCache().SafeRead(addr, &out, sizeof(T));
}

template <typename T>
inline bool SafeReadPtr(uintptr_t addr, T* out) {
    if (!out) return false;
    return DefaultCache().SafeRead(addr, out, sizeof(T));
}

} // namespace fast_mem
