#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <cstdint>
#include <cstring>
#include "FastMem.h"

// ============================================================================
// GameLanguage.h — Shared GTA VI v1.0.2.1 Game-Language Auto-Detection Helper
//
// Policy:
//   - Follows GTA VI's configured game language ONLY via native
//     LOCALIZATION::GET_CURRENT_LANGUAGE (0x397CA033246E825A, RVA 0x03E93220).
//   - Simplified Chinese & Traditional Chinese -> Chinese (isChinese = true).
//   - All other languages -> English (isChinese = false).
//
// Disassembly-verified on game_scarlett_master.exe (PE TimeDateStamp 1794606036):
//   - 0x03E93220 -> 0x0195FAC0 returns a 32-bit JOAAT hash of the active
//     language tag (fallback default = 0x08659ED8 == Joaat("en")).
//   - 0x02217670 (`const char* GetLanguageIsoName(uint32_t langHash)`) resolves
//     the hash via the engine localization manager (0x074464C0 / vtbl 0x07453DE8)
//     into its BCP-47 tag (e.g. "en-US", "zh-CN", "zh-TW", "zh-Hans", "zh-Hant").
// ============================================================================
namespace game_lang {

static constexpr uint64_t  HASH_GET_CURRENT_LANGUAGE = 0x397CA033246E825AULL;
static constexpr uintptr_t RVA_GET_LANGUAGE_ISO      = 0x02217670ULL;
static constexpr uintptr_t RVA_LANG_MGR_PTR          = 0x074464C0ULL;
static constexpr uintptr_t RVA_LANG_MGR_VTBL         = 0x07453DE8ULL;

using FnNativeInit     = void (*)(uint64_t);
using FnNativeCall     = uint64_t* (*)();
using FnGetLanguageIso = const char* (*)(uint32_t);

static constexpr uint32_t JoaatLower(const char* s) {
    uint32_t h = 0u;
    while (*s) {
        char c = *s++;
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
        h += static_cast<uint8_t>(c);
        h += (h << 10);
        h ^= (h >> 6);
    }
    h += (h << 3);
    h ^= (h >> 11);
    h += (h << 15);
    return h;
}

inline bool IsChineseIsoTag(const char* iso) {
    if (!iso || iso[0] == '\0') return false;
    char low[32] = {};
    int len = 0;
    while (iso[len] != '\0' && len < 31) {
        char c = iso[len];
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + ('a' - 'A'));
        low[len++] = c;
    }
    low[len] = '\0';

    // Standard BCP-47 / ISO tags: "zh", "zh-cn", "zh-tw", "zh-hans", "zh-hant", "zh-hk", "zh-sg", "zh_cn", ...
    if (low[0] == 'z' && low[1] == 'h') {
        if (low[2] == '\0' || low[2] == '-' || low[2] == '_' || low[2] == 's' || low[2] == 't') {
            return true;
        }
    }
    // Named variants containing "chin" (e.g. "chinese", "chinesesimp", "chinesetrad")
    if (std::strstr(low, "chin") != nullptr) return true;
    // Short aliases
    if (std::strcmp(low, "chs") == 0 || std::strcmp(low, "cht") == 0 ||
        std::strcmp(low, "sc")  == 0 || std::strcmp(low, "tc")  == 0) {
        return true;
    }
    return false;
}

inline bool IsChineseLangHash(uint32_t h) {
    if (h == 0u) return false;
    // Legacy RAGE numeric IDs (9 = Traditional Chinese, 12 = Simplified Chinese)
    if (h == 9u || h == 12u) return true;

    switch (h) {
        case JoaatLower("zh"):
        case JoaatLower("zh-cn"):
        case JoaatLower("zh-tw"):
        case JoaatLower("zh-hans"):
        case JoaatLower("zh-hant"):
        case JoaatLower("zh-hk"):
        case JoaatLower("zh-mo"):
        case JoaatLower("zh-sg"):
        case JoaatLower("zh_cn"):
        case JoaatLower("zh_tw"):
        case JoaatLower("zh_hans"):
        case JoaatLower("zh_hant"):
        case JoaatLower("zh_hk"):
        case JoaatLower("zhs"):
        case JoaatLower("zht"):
        case JoaatLower("chs"):
        case JoaatLower("cht"):
        case JoaatLower("sc"):
        case JoaatLower("tc"):
        case JoaatLower("cn"):
        case JoaatLower("tw"):
        case JoaatLower("chinese"):
        case JoaatLower("chinesesimp"):
        case JoaatLower("chinesetrad"):
        case JoaatLower("chinese_simplified"):
        case JoaatLower("chinese_traditional"):
        case JoaatLower("simplified_chinese"):
        case JoaatLower("traditional_chinese"):
            return true;
        default:
            return false;
    }
}

inline bool SafeReadCString(uintptr_t addr, char* out, size_t cap) {
    if (!out || cap == 0) return false;
    out[0] = '\0';
    if (addr < 0x10000ULL) return false;
    for (size_t i = 0; i + 1 < cap; ++i) {
        char ch = '\0';
        if (!fast_mem::SafeReadT(addr + i, ch)) {
            out[i] = '\0';
            return i > 0;
        }
        out[i] = ch;
        if (ch == '\0') return true;
    }
    out[cap - 1] = '\0';
    return true;
}

inline bool ResolveIsoFromEngine(uintptr_t verifiedGameBase, uint32_t langHash, char* outIso, size_t cap) {
    if (!outIso || cap == 0) return false;
    outIso[0] = '\0';
    if (verifiedGameBase < 0x10000ULL || langHash == 0u) return false;

    // Pre-verify g_LangMgr and vtable[0x30] before invoking engine helper 0x02217670
    uintptr_t mgr = 0, vtbl = 0, fnSlot = 0;
    if (!fast_mem::SafeReadT(verifiedGameBase + RVA_LANG_MGR_PTR, mgr) || mgr < 0x10000ULL) {
        return false;
    }
    if (!fast_mem::SafeReadT(verifiedGameBase + RVA_LANG_MGR_VTBL, vtbl) || vtbl < 0x10000ULL) {
        return false;
    }
    if (!fast_mem::SafeReadT(vtbl + 0x30ULL, fnSlot) || fnSlot < 0x10000ULL) {
        return false;
    }

    auto fnGetIso = reinterpret_cast<FnGetLanguageIso>(verifiedGameBase + RVA_GET_LANGUAGE_ISO);
    const char* p = fnGetIso(langHash);
    if (!p) return false;
    return SafeReadCString(reinterpret_cast<uintptr_t>(p), outIso, cap) && outIso[0] != '\0';
}

struct Tracker {
    bool      initialized = false;
    bool      isChinese   = false;
    uint32_t  lastHash    = 0u;
    char      lastIso[32] = {};
    ULONGLONG lastPollMs  = 0ULL;

    // Polls LOCALIZATION::GET_CURRENT_LANGUAGE on the script fiber.
    // Returns true on initial valid detection or whenever language changes.
    bool Update(ULONGLONG nowMs, uintptr_t verifiedGameBase,
                FnNativeInit nativeInit, FnNativeCall nativeCall,
                bool force = false, ULONGLONG pollIntervalMs = 2000ULL) {
        if (!nativeInit || !nativeCall) return false;
        if (!force && initialized && (nowMs - lastPollMs) < pollIntervalMs) {
            return false;
        }
        lastPollMs = nowMs;

        nativeInit(HASH_GET_CURRENT_LANGUAGE);
        uint64_t* r = nativeCall();
        if (!r) return false;
        const uint32_t h = static_cast<uint32_t>(r[0] & 0xFFFFFFFFULL);
        if (h == 0u && !initialized) {
            return false;
        }
        if (initialized && h == lastHash) {
            return false;
        }

        char iso[32] = {};
        const bool haveIso = ResolveIsoFromEngine(verifiedGameBase, h, iso, sizeof(iso));
        const bool zh = haveIso ? (IsChineseIsoTag(iso) || IsChineseLangHash(h))
                                : IsChineseLangHash(h);

        initialized = true;
        lastHash    = h;
        isChinese   = zh;
        std::strncpy(lastIso, haveIso ? iso : "", sizeof(lastIso) - 1);
        lastIso[sizeof(lastIso) - 1] = '\0';
        return true;
    }

    bool IsChinese() const { return isChinese; }
};

} // namespace game_lang
