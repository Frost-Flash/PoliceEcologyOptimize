// ============================================================================
// callVCPD.cpp (v5.6) — GTA VI v1.0.2.1 (PE TimeDateStamp 1794606036)
//   - Standalone 3D-phone VCPD app (ui_mode=1) rendered via GDI+ onto the held
//     phone RenderTarget, Contacts 911 shortcut (ui_mode=2), and frame-gen-safe
//     Win32 layered 2D overlay (ui_mode=3).
//   - Dispatches unknown-suspect blue-circle incidents (1-5 stars) via stealth
//     underground virtual anchor peds (player stays 0 stars) or legacy wanted.
//   - Coordinates 2D police dispatch scanner audio via common/BlueCircleScanner.h
//     and routes ambient 3D chatter to 2D when manual radio override is ON.
//   - Follows game language (zh-CN/zh-TW -> Chinese, others -> English).
// ============================================================================

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <unknwn.h>
#include <objidl.h>
#include <gdiplus.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cstdlib>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <atomic>
#include <vise.h>
#include <vise/game_ui.hpp>
#include "../common/BlueCircleScanner.h"
#include "../common/GameLanguage.h"

// ============================================================================
// EntityRef (16-byte ViceHook Entity reference)
// ============================================================================
struct EntityRef {
    uint64_t lo;
    uint64_t hi;
    bool Valid() const { return (lo | hi) != 0; }
    bool operator==(const EntityRef& o) const { return lo == o.lo && hi == o.hi; }
    bool operator!=(const EntityRef& o) const { return !(*this == o); }
};

// ============================================================================
// ViceHook Dynamic Exports (no external SDK headers required)
// ============================================================================
namespace vh {
    using ScriptMainFn     = void (*)();
    using KeyHandlerFn     = void (*)(DWORD key, WORD repeats, BYTE scanCode,
                                      BOOL isExtended, BOOL isWithAlt,
                                      BOOL wasDownBefore, BOOL isUpNow);
    using ScriptRegisterFn = void (*)(HMODULE, ScriptMainFn);
    using ScriptUnregFn    = void (*)(HMODULE);
    using ScriptWaitFn     = void (*)(DWORD);
    using KeyRegFn         = void (*)(KeyHandlerFn);
    using KeyUnregFn       = void (*)(KeyHandlerFn);
    using BlockInputFn     = void (*)(uint32_t flags);
    using NativeInitFn     = void (*)(uint64_t);
    using NativePush64Fn   = void (*)(uint64_t);
    using NativeCallFn     = uint64_t* (*)();
    using GetGameBaseFn    = uintptr_t (*)();
    using ShowNotifFn      = void (*)(const char* text);
    using LogLineFn        = void (*)(const char* text);
    // Verified from ViceHook.dll @ 0x180020630:
    //   arg1 (rcx): uint64_t modelKey (64-bit model key, e.g. from GET_ENTITY_MODEL)
    //   arg2 (rdx): const float* pos4 (16-byte {x, y, z, 0} global world coords)
    //   arg3 (xmm2): float heading
    //   arg4 (r9):  EntityRef* outPed
    //   returns 1 on success, 0 on failure
    using SpawnPedFn       = int (*)(uint64_t modelKey, const float* pos4, float heading, EntityRef* outPed);
    using UnloadHandlerFn  = void (*)();
    using UnloadRegFn      = void (*)(HMODULE, UnloadHandlerFn);

    static constexpr uint32_t BLOCK_KEYBOARD = 0x1;
    static constexpr uint32_t BLOCK_PAD_NAV  = 0x2;

    static ScriptRegisterFn scriptRegister            = nullptr;
    static ScriptUnregFn    scriptUnregister          = nullptr;
    static ScriptWaitFn     scriptWait                = nullptr;
    static KeyRegFn         keyboardHandlerRegister   = nullptr;
    static KeyUnregFn       keyboardHandlerUnregister = nullptr;
    static BlockInputFn     blockGameInput            = nullptr;
    static NativeInitFn     nativeInit                = nullptr;
    static NativePush64Fn   nativePush64              = nullptr;
    static NativeCallFn     nativeCall                = nullptr;
    static GetGameBaseFn    getGameBase               = nullptr;
    static ShowNotifFn      showNotification          = nullptr;
    static LogLineFn        logLine                   = nullptr;
    static SpawnPedFn       spawnPed                  = nullptr;
    static UnloadRegFn      unloadHandlerRegister     = nullptr;

    static bool Init() {
        HMODULE h = GetModuleHandleA("ViceHook.dll");
        if (!h) return false;
        scriptRegister            = reinterpret_cast<ScriptRegisterFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptRegister")));
        scriptUnregister          = reinterpret_cast<ScriptUnregFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptUnregister")));
        scriptWait                = reinterpret_cast<ScriptWaitFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptWait")));
        keyboardHandlerRegister   = reinterpret_cast<KeyRegFn>(reinterpret_cast<void*>(GetProcAddress(h, "keyboardHandlerRegister")));
        keyboardHandlerUnregister = reinterpret_cast<KeyUnregFn>(reinterpret_cast<void*>(GetProcAddress(h, "keyboardHandlerUnregister")));
        blockGameInput            = reinterpret_cast<BlockInputFn>(reinterpret_cast<void*>(GetProcAddress(h, "blockGameInput")));
        nativeInit                = reinterpret_cast<NativeInitFn>(reinterpret_cast<void*>(GetProcAddress(h, "nativeInit")));
        nativePush64              = reinterpret_cast<NativePush64Fn>(reinterpret_cast<void*>(GetProcAddress(h, "nativePush64")));
        nativeCall                = reinterpret_cast<NativeCallFn>(reinterpret_cast<void*>(GetProcAddress(h, "nativeCall")));
        getGameBase               = reinterpret_cast<GetGameBaseFn>(reinterpret_cast<void*>(GetProcAddress(h, "getGameBase")));
        showNotification          = reinterpret_cast<ShowNotifFn>(reinterpret_cast<void*>(GetProcAddress(h, "showNotification")));
        logLine                   = reinterpret_cast<LogLineFn>(reinterpret_cast<void*>(GetProcAddress(h, "logLine")));
        spawnPed                  = reinterpret_cast<SpawnPedFn>(reinterpret_cast<void*>(GetProcAddress(h, "spawnPed")));
        unloadHandlerRegister     = reinterpret_cast<UnloadRegFn>(reinterpret_cast<void*>(GetProcAddress(h, "unloadHandlerRegister")));
        return scriptRegister && scriptUnregister && scriptWait &&
               keyboardHandlerRegister && keyboardHandlerUnregister &&
               nativeInit && nativePush64 && nativeCall && getGameBase;
    }
}

// ============================================================================
// Engine RVAs & Verified Native Hashes (GTA VI Xbox v1.0.2.1, TS 1794606036)
// ============================================================================
static constexpr uint32_t  EXPECTED_PE_TIMESTAMP   = 1794606036u;

static constexpr uintptr_t RVA_PED_POOL            = 0x0ABB6918;
static constexpr uintptr_t RVA_LAW_INCIDENT_POOL   = 0x0A02CEB8; // CLawIncident pool (stride 0xB2C0, active iff [zone+0x2B58]==1)
static constexpr uintptr_t RVA_C4A_POOL            = 0x099AB248;
static constexpr uintptr_t RVA_PED_ECS_MGR         = 0x0AB56E30;
static constexpr uintptr_t RVA_RESOLVE_ENTITY      = 0x0526E340;
static constexpr uintptr_t RVA_BUILD_ENTITY_REF    = 0x0512AEA0;
static constexpr uintptr_t RVA_GET_PED_LAW_COMP    = 0x04E59150;
static constexpr uintptr_t RVA_IS_PED_A_COP        = 0x04EF62D0;
static constexpr uintptr_t RVA_IS_LOCAL_PLAYER     = 0x04DA28F0;
static constexpr uintptr_t RVA_IS_PLAYER_COMPANION = 0x05226D60;
static constexpr uintptr_t RVA_HAS_PED_C4A         = 0x04FD55E0;
static constexpr uintptr_t RVA_GET_PED_C4A         = 0x00D01E10;
static constexpr uintptr_t RVA_HAS_PED_C40         = 0x050EA240;
static constexpr uintptr_t RVA_ATTACH_PED_C4A      = 0x05D0E400;
static constexpr uintptr_t RVA_ATTACH_PED_C40      = 0x05DC3530;
static constexpr uintptr_t RVA_GET_PED_INCIDENT    = 0x00E4F330;
static constexpr uintptr_t RVA_RAISE_WANTED        = 0x02367480;
static constexpr uintptr_t RVA_CLEAR_WANTED        = 0x02367780;
static constexpr uintptr_t RVA_WANTED_THRESHOLD    = 0x009B1520;
static constexpr uintptr_t RVA_CRIME_DESC_HASH     = 0x00886630;
static constexpr uintptr_t RVA_CRIME_REPORT_INIT   = 0x05834D60;
static constexpr uintptr_t RVA_CRIME_REPORT_SETUP  = 0x05750F80;
static constexpr uintptr_t RVA_CONVERT_POS         = 0x04DC3790;
static constexpr uintptr_t RVA_CRIME_REPORT_FIN    = 0x05CB85F0;
static constexpr uintptr_t RVA_LAW_REPORT_CRIME    = 0x01DD72B0;

static constexpr uint64_t N_PLAYER_PED_ID                      = 0x6471F11FF69D8A77ULL;
static constexpr uint64_t N_SECONDARY_PLAYER_PED               = 0xDA47D31E9BE29968ULL;
static constexpr uint64_t N_GET_PLAYER_INDEX                   = 0x26A8372BB81C7A4FULL;
static constexpr uint64_t N_GET_PLAYER_WANTED_LVL              = 0xF6740262543ACD06ULL;
static constexpr uint64_t N_DISABLE_PLAYER_FIRING              = 0x2A060376D68F6D60ULL;
static constexpr uint64_t N_SET_TIME_SCALE                     = 0xAF7AB7A9697D509FULL;
static constexpr uint64_t N_FREEZE_ENTITY_POSITION             = 0x294E68AB82610485ULL;
static constexpr uint64_t N_IS_ENTITY_DEAD                     = 0x18AFB44582A4E077ULL;
static constexpr uint64_t N_DOES_ENTITY_EXIST                  = 0xD1F0E9882BD42914ULL;
static constexpr uint64_t N_GET_ENTITY_MODEL                   = 0x6DEF2C9A2589560CULL;
static constexpr uint64_t N_SET_ENTITY_VISIBLE                 = 0x37B27ED0E86B4B03ULL;
static constexpr uint64_t N_SET_ENTITY_ALPHA                   = 0xE2618458F20896D4ULL;
static constexpr uint64_t N_SET_ENTITY_COLLISION               = 0xF6BAC47309907DF6ULL;
static constexpr uint64_t N_SET_ENTITY_COMPLETELY_DISABLE_COLL = 0xB7EC78A51FA7F137ULL;
static constexpr uint64_t N_SET_ENTITY_INVINCIBLE              = 0x3BD903475A3C78C9ULL;
static constexpr uint64_t N_SET_ENTITY_AS_MISSION_ENTITY       = 0xF7D1A79123E63D77ULL;
static constexpr uint64_t N_SET_BLOCKING_NON_TEMP_EVENTS       = 0x9268240B607556B2ULL;
static constexpr uint64_t N_DELETE_PED                         = 0x066C9A3A33F10EBFULL;
static constexpr uint64_t N_DELETE_ENTITY                      = 0x42E65B68B32C7387ULL;
static constexpr uint64_t N_IS_PED_DEAD_OR_DYING               = 0x7736AFC7CCE82124ULL;
static constexpr uint64_t N_IS_PED_A_PLAYER                    = 0x73934974EDACB3CBULL;
static constexpr uint64_t N_IS_PED_A_COP                       = 0xCC532654BF7AE433ULL;
static constexpr uint64_t N_IS_PED_HUMAN                       = 0x566D8862467FF9E2ULL;
static constexpr uint64_t N_GET_PED_REL_GROUP_DEF              = 0xE84E1C71BD022F0FULL;
static constexpr uint64_t N_IS_LAW_INCIDENT_ACTIVE             = 0xEA75345552BFE39CULL;
static constexpr uint64_t N_DISABLE_CONTROL_ACTION             = 0xF863094301664992ULL;
static constexpr uint64_t N_END_LAW_RESPONSE_FOR_PED           = 0x9016459C981FF906ULL;
static constexpr uint64_t N_CLEAR_CRIME_RECORD_FOR_PED         = 0xDE5E897C76041647ULL;
static constexpr uint64_t N_DELETE_INCIDENT                    = 0x9551F511A302F0F2ULL;
static constexpr uint64_t N_CANCEL_ALL_POLICE_REPORTS          = 0x898F4E904B06F050ULL;

static constexpr uint32_t Joaat(const char* s) {
    uint32_t h = 0;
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

static constexpr uint32_t HASH_REL_CIVMALE   = Joaat("CIVMALE");
static constexpr uint32_t HASH_REL_CIVFEMALE = Joaat("CIVFEMALE");

// ============================================================================
// Native Wrappers
// ============================================================================
static inline void PushEntity(const EntityRef& e) {
    vh::nativePush64(e.lo);
    vh::nativePush64(e.hi);
}

static inline void PushFloat(float f) {
    uint32_t bits = 0;
    std::memcpy(&bits, &f, sizeof(bits));
    vh::nativePush64(static_cast<uint64_t>(bits));
}

static inline void NativeEndLawResponseForPed(const EntityRef& e) {
    if (!e.Valid()) return;
    vh::nativeInit(N_END_LAW_RESPONSE_FOR_PED);
    PushEntity(e);
    vh::nativeCall();
}

static inline void NativeClearCrimeRecordForPed(const EntityRef& e) {
    if (!e.Valid()) return;
    vh::nativeInit(N_CLEAR_CRIME_RECORD_FOR_PED);
    PushEntity(e);
    vh::nativeCall();
}

static inline void NativeDeleteIncident(int incidentId) {
    if (incidentId <= 0) return;
    vh::nativeInit(N_DELETE_INCIDENT);
    vh::nativePush64(static_cast<uint64_t>(static_cast<int64_t>(incidentId)));
    vh::nativeCall();
}

static inline void NativeCancelAllPoliceReports() {
    vh::nativeInit(N_CANCEL_ALL_POLICE_REPORTS);
    vh::nativeCall();
}

static EntityRef GetPlayerPed() {
    vh::nativeInit(N_PLAYER_PED_ID);
    uint64_t* r = vh::nativeCall();
    return r ? EntityRef{r[0], r[1]} : EntityRef{0, 0};
}

static EntityRef GetSecondaryPlayerPed() {
    vh::nativeInit(N_SECONDARY_PLAYER_PED);
    uint64_t* r = vh::nativeCall();
    return r ? EntityRef{r[0], r[1]} : EntityRef{0, 0};
}

static uint64_t GetPlayerIndex() {
    vh::nativeInit(N_GET_PLAYER_INDEX);
    uint64_t* r = vh::nativeCall();
    return r ? r[0] : 0;
}

static int GetPedWantedLevel(const EntityRef& e) {
    vh::nativeInit(N_GET_PLAYER_WANTED_LVL);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int>(static_cast<int32_t>(r[0])) : 0;
}

static bool DoesEntityExist(const EntityRef& e) {
    vh::nativeInit(N_DOES_ENTITY_EXIST);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static uint64_t GetEntityModel(const EntityRef& e) {
    vh::nativeInit(N_GET_ENTITY_MODEL);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? r[0] : 0ULL;
}

static bool IsEntityDead(const EntityRef& e) {
    vh::nativeInit(N_IS_ENTITY_DEAD);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsPedDeadOrDying(const EntityRef& e) {
    vh::nativeInit(N_IS_PED_DEAD_OR_DYING);
    PushEntity(e);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsPedAPlayer(const EntityRef& e) {
    vh::nativeInit(N_IS_PED_A_PLAYER);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsPedACopNative(const EntityRef& e) {
    vh::nativeInit(N_IS_PED_A_COP);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsPedHuman(const EntityRef& e) {
    vh::nativeInit(N_IS_PED_HUMAN);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static uint32_t GetPedRelGroupDefault(const EntityRef& e) {
    vh::nativeInit(N_GET_PED_REL_GROUP_DEF);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<uint32_t>(r[0]) : 0;
}

static bool IsLawIncidentActive(const EntityRef& e) {
    vh::nativeInit(N_IS_LAW_INCIDENT_ACTIVE);
    PushEntity(e);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static void SetTimeScale(float scale) {
    vh::nativeInit(N_SET_TIME_SCALE);
    PushFloat(scale);
    vh::nativeCall();
}

static void FreezeEntityPosition(const EntityRef& e, bool frozen) {
    vh::nativeInit(N_FREEZE_ENTITY_POSITION);
    PushEntity(e);
    vh::nativePush64(frozen ? 1ULL : 0ULL);
    vh::nativeCall();
}

static void DisablePlayerFiring(uint64_t playerIdx, bool disable) {
    vh::nativeInit(N_DISABLE_PLAYER_FIRING);
    vh::nativePush64(playerIdx);
    vh::nativePush64(disable ? 1ULL : 0ULL);
    vh::nativeCall();
}

static void DisableControlAction(int padIndex, uint32_t actionHash, bool disableRelated) {
    vh::nativeInit(N_DISABLE_CONTROL_ACTION);
    vh::nativePush64(static_cast<uint64_t>(padIndex));
    vh::nativePush64(static_cast<uint64_t>(actionHash));
    vh::nativePush64(disableRelated ? 1ULL : 0ULL);
    vh::nativeCall();
}

// Verified GTA VI control action hashes (behaviour-checked PAD::DISABLE_CONTROL_ACTION @ 0x144BC94F0).
// Calling with disableRelated=true also disables any other gameplay actions bound to the same physical button.
static constexpr uint32_t kBlockedGameplayControls[] = {
    // GTA VI script-verified menu & context hashes
    Joaat("INPUT_GAME_MENU_ACCEPT"),
    Joaat("INPUT_GAME_MENU_CANCEL"),
    Joaat("INPUT_GAME_MENU_UP"),
    Joaat("INPUT_GAME_MENU_DOWN"),
    Joaat("INPUT_GAME_MENU_LEFT"),
    Joaat("INPUT_GAME_MENU_RIGHT"),
    Joaat("INPUT_CONTEXT_A"),
    Joaat("INPUT_CONTEXT_B"),
    // Standard frontend hashes
    Joaat("INPUT_FRONTEND_ACCEPT"),
    Joaat("INPUT_FRONTEND_CANCEL"),
    Joaat("INPUT_FRONTEND_UP"),
    Joaat("INPUT_FRONTEND_DOWN"),
    Joaat("INPUT_FRONTEND_LEFT"),
    Joaat("INPUT_FRONTEND_RIGHT"),
    Joaat("INPUT_FRONTEND_RDOWN"),
    Joaat("INPUT_FRONTEND_RRIGHT"),
    Joaat("INPUT_FRONTEND_PAUSE"),
    Joaat("INPUT_FRONTEND_PAUSE_ALTERNATE"),
    // Gameplay actions overlapping A / B / D-Pad / LT / RT / Esc / Enter / Backspace
    Joaat("INPUT_SPRINT"),
    Joaat("INPUT_MELEE_ATTACK"),
    Joaat("INPUT_MELEE_GRAPPLE"),
    Joaat("INPUT_ATTACK"),
    Joaat("INPUT_AIM"),
    Joaat("INPUT_SCRIPT_LT"),
    Joaat("INPUT_SCRIPT_RT"),
    Joaat("INPUT_ENTER"),
    Joaat("INPUT_VEH_EXIT"),
    Joaat("INPUT_PHONE"),
    Joaat("INPUT_DETONATE"),
    Joaat("INPUT_PICKUP"),
    Joaat("INPUT_SKIP_CUTSCENE"),
    Joaat("INPUT_MINIGAME_QUIT"),
    Joaat("INPUT_INTERACT_LOCKON"),
    Joaat("INPUT_RELOAD"),
    Joaat("INPUT_JUMP"),
    Joaat("INPUT_COVER"),
    Joaat("INPUT_VEH_CIN_CAM"),
    Joaat("INPUT_CHARACTER_WHEEL"),
    Joaat("INPUT_SELECT_WEAPON_UNARMED"),
};

static constexpr uint32_t kBlockedFrontendControls[] = {
    Joaat("INPUT_FRONTEND_PAUSE"),
    Joaat("INPUT_FRONTEND_PAUSE_ALTERNATE"),
    Joaat("INPUT_FRONTEND_CANCEL"),
    Joaat("INPUT_FRONTEND_ACCEPT"),
    Joaat("INPUT_GAME_MENU_CANCEL"),
    Joaat("INPUT_GAME_MENU_ACCEPT"),
};

static void DisableMenuGameControls() {
    for (uint32_t h : kBlockedGameplayControls) {
        DisableControlAction(0, h, true);
    }
    for (uint32_t h : kBlockedFrontendControls) {
        DisableControlAction(2, h, true);
    }
}

static void MakeVirtualAnchorStealth(const EntityRef& e) {
    if (!e.Valid() || !DoesEntityExist(e)) return;

    vh::nativeInit(N_SET_ENTITY_AS_MISSION_ENTITY);
    PushEntity(e);
    vh::nativePush64(1ULL);
    vh::nativePush64(1ULL);
    vh::nativeCall();

    vh::nativeInit(N_SET_ENTITY_VISIBLE);
    PushEntity(e);
    vh::nativePush64(0ULL);
    vh::nativeCall();

    vh::nativeInit(N_SET_ENTITY_ALPHA);
    PushEntity(e);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    vh::nativeCall();

    vh::nativeInit(N_SET_ENTITY_COLLISION);
    PushEntity(e);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    vh::nativeCall();

    vh::nativeInit(N_SET_ENTITY_COMPLETELY_DISABLE_COLL);
    PushEntity(e);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    vh::nativeCall();

    vh::nativeInit(N_SET_ENTITY_INVINCIBLE);
    PushEntity(e);
    vh::nativePush64(1ULL);
    vh::nativeCall();

    vh::nativeInit(N_FREEZE_ENTITY_POSITION);
    PushEntity(e);
    vh::nativePush64(1ULL);
    vh::nativeCall();

    vh::nativeInit(N_SET_BLOCKING_NON_TEMP_EVENTS);
    PushEntity(e);
    vh::nativePush64(1ULL);
    vh::nativeCall();
}

static void DestroyVirtualAnchor(EntityRef& e) {
    if (!e.Valid()) return;
    if (DoesEntityExist(e)) {
        vh::nativeInit(N_SET_ENTITY_AS_MISSION_ENTITY);
        PushEntity(e);
        vh::nativePush64(1ULL);
        vh::nativePush64(1ULL);
        vh::nativeCall();

        EntityRef tmp = e;
        vh::nativeInit(N_DELETE_PED);
        vh::nativePush64(reinterpret_cast<uint64_t>(&tmp));
        vh::nativeCall();

        if (DoesEntityExist(e)) {
            EntityRef tmp2 = e;
            vh::nativeInit(N_DELETE_ENTITY);
            vh::nativePush64(reinterpret_cast<uint64_t>(&tmp2));
            vh::nativeCall();
        }
    }
    e = {0, 0};
}

// ============================================================================
// Safe Memory & Logging
// ============================================================================
static FILE*   g_logFile = nullptr;
static SRWLOCK g_logLock = SRWLOCK_INIT;

static bool SafeRead(uintptr_t addr, void* dst, size_t len) {
    return fast_mem::SafeRead(addr, dst, len);
}

template <typename T>
static bool SafeReadT(uintptr_t addr, T& out) {
    return SafeRead(addr, &out, sizeof(T));
}

static bool ValidateGameTimestamp(uintptr_t base, uint32_t& outTs) {
    outTs = 0;
    IMAGE_DOS_HEADER dos{};
    if (!SafeReadT(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE) return false;
    IMAGE_NT_HEADERS64 nt{};
    if (!SafeReadT(base + static_cast<uintptr_t>(dos.e_lfanew), nt) || nt.Signature != IMAGE_NT_SIGNATURE) return false;
    outTs = nt.FileHeader.TimeDateStamp;
    return outTs == EXPECTED_PE_TIMESTAMP;
}

static void Log(const char* fmt, ...) {
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    if (vh::logLine) {
        vh::logLine(buf);
    }
    AcquireSRWLockExclusive(&g_logLock);
    if (g_logFile) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        std::fprintf(g_logFile, "[%02u:%02u:%02u.%03u] %s\n",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds, buf);
        std::fflush(g_logFile);
    }
    ReleaseSRWLockExclusive(&g_logLock);
}

// ============================================================================
// Configuration (callVCPD.ini)
// ============================================================================
struct Config {
    int   enabled              = 1;
    int   notify               = 0;    // 0 = 无文字提示(默认); 1 = ViceHook 系统通知
    int   debug                = 1;
    int   initial_level        = 2;
    int   startup_delay_ms     = 0;
    int   block_controls       = 1;
    int   close_block_grace_ms = 220;  // 关闭菜单且松开按键后的额外屏蔽尾时（毫秒），防止最后按键透传进游戏
    DWORD open_key             = VK_F8;
    int   dispatch_mode            = 1;    // 1 = 专用虚拟隐身锚点原地无目标调查蓝圈(玩家0星); 0 = 原版玩家通缉
    int   blue_circle_scanner_audio = 1;   // 1 = 场上存在调查蓝圈时启用警察调度电台语音（玩家0星也可听见）
    int   scanner_radio_mode       = 0;    // 0 = 自动, 1 = 常开, -1 = 关闭（局内切换时自动写回 callVCPD.ini）
    float anchor_z_offset          = -8.0f;// 虚拟隐身锚点相对玩家地面的高度偏移（默认地下 8 米）
    int   ui_mode                  = 1;    // 1 = 原生手机App图标[默认], 2 = 原生手机通讯录联系人, 3 = 原版2D覆盖菜单（三选一互斥）
    char  icon_png[MAX_PATH]       = "callVCPD_icon.png";
};

static Config g_cfg;
static char   g_config_path[MAX_PATH] = {};

static DWORD ParseKeyName(const char* raw, DWORD fallback) {
    if (!raw || !raw[0]) return fallback;
    char s[64] = {};
    size_t n = 0;
    for (size_t i = 0; raw[i] && n + 1 < sizeof(s); ++i) {
        unsigned char c = static_cast<unsigned char>(raw[i]);
        if (!std::isspace(c)) s[n++] = static_cast<char>(std::toupper(c));
    }
    s[n] = '\0';
    if (!s[0]) return fallback;

    if (s[0] == 'F' && std::isdigit(static_cast<unsigned char>(s[1]))) {
        int fn = std::atoi(s + 1);
        if (fn >= 1 && fn <= 24) return static_cast<DWORD>(VK_F1 + (fn - 1));
    }
    if (std::strcmp(s, "PAGEUP") == 0 || std::strcmp(s, "PGUP") == 0 || std::strcmp(s, "PRIOR") == 0) return VK_PRIOR;
    if (std::strcmp(s, "PAGEDOWN") == 0 || std::strcmp(s, "PGDN") == 0 || std::strcmp(s, "NEXT") == 0) return VK_NEXT;
    if (std::strcmp(s, "HOME") == 0) return VK_HOME;
    if (std::strcmp(s, "END") == 0) return VK_END;
    if (std::strcmp(s, "INSERT") == 0 || std::strcmp(s, "INS") == 0) return VK_INSERT;
    if (std::strcmp(s, "DELETE") == 0 || std::strcmp(s, "DEL") == 0) return VK_DELETE;
    if (std::strcmp(s, "SPACE") == 0) return VK_SPACE;
    if (std::strcmp(s, "TAB") == 0) return VK_TAB;
    if (std::strcmp(s, "ESC") == 0 || std::strcmp(s, "ESCAPE") == 0) return VK_ESCAPE;
    if (std::strcmp(s, "ENTER") == 0 || std::strcmp(s, "RETURN") == 0) return VK_RETURN;
    if (std::strcmp(s, "BACKSPACE") == 0 || std::strcmp(s, "BACK") == 0) return VK_BACK;
    if (n == 1 && ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= '0' && s[0] <= '9'))) {
        return static_cast<DWORD>(s[0]);
    }
    char* end = nullptr;
    unsigned long v = std::strtoul(s, &end, 0);
    if (end != s && v > 0 && v < 256) return static_cast<DWORD>(v);
    return fallback;
}

static HMODULE SelfModule() {
    HMODULE mod = nullptr;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCSTR>(&SelfModule), &mod);
    return mod;
}

static int GetIniInt(const char* key, int def) {
    if (!g_config_path[0]) return def;
    return static_cast<int>(GetPrivateProfileIntA("callVCPD", key, def, g_config_path));
}

static void SaveScannerRadioMode(int mode) {
    if (!g_config_path[0]) return;
    const char* val = (mode > 0) ? "1" : ((mode < 0) ? "-1" : "0");
    WritePrivateProfileStringA("callVCPD", "scanner_radio_mode", val, g_config_path);
}

static float GetIniFloat(const char* key, float def) {
    if (!g_config_path[0]) return def;
    char buf[64] = {};
    GetPrivateProfileStringA("callVCPD", key, "", buf, sizeof(buf), g_config_path);
    if (!buf[0]) return def;
    char* end = nullptr;
    float v = std::strtof(buf, &end);
    return (end != buf && std::isfinite(v)) ? v : def;
}

static void LoadConfig() {
    char path[MAX_PATH] = {};
    HMODULE mod = SelfModule();
    if (mod && GetModuleFileNameA(mod, path, MAX_PATH) > 0) {
        char* slash = std::strrchr(path, '\\');
        if (slash) *(slash + 1) = '\0';
        std::snprintf(g_config_path, sizeof(g_config_path), "%scallVCPD.ini", path);
    }

    g_cfg.enabled          = GetIniInt("enabled", g_cfg.enabled);
    g_cfg.notify           = GetIniInt("notify", g_cfg.notify);
    g_cfg.debug            = GetIniInt("debug", g_cfg.debug);
    g_cfg.initial_level    = GetIniInt("initial_level", g_cfg.initial_level);
    g_cfg.startup_delay_ms = GetIniInt("startup_delay_ms", g_cfg.startup_delay_ms);
    g_cfg.block_controls            = GetIniInt("block_controls", g_cfg.block_controls);
    g_cfg.close_block_grace_ms      = GetIniInt("close_block_grace_ms", g_cfg.close_block_grace_ms);
    g_cfg.dispatch_mode             = GetIniInt("dispatch_mode", g_cfg.dispatch_mode);
    g_cfg.blue_circle_scanner_audio = GetIniInt("blue_circle_scanner_audio", g_cfg.blue_circle_scanner_audio);
    g_cfg.scanner_radio_mode        = GetIniInt("scanner_radio_mode", g_cfg.scanner_radio_mode);
    if (g_cfg.scanner_radio_mode > 0) g_cfg.scanner_radio_mode = 1;
    else if (g_cfg.scanner_radio_mode < 0) g_cfg.scanner_radio_mode = -1;
    g_cfg.anchor_z_offset           = GetIniFloat("anchor_z_offset", g_cfg.anchor_z_offset);
    g_cfg.ui_mode                   = GetIniInt("ui_mode", g_cfg.ui_mode);
    if (g_cfg.ui_mode < 1 || g_cfg.ui_mode > 3) g_cfg.ui_mode = 1;

    if (g_config_path[0]) {
        char keyBuf[64] = {};
        GetPrivateProfileStringA("callVCPD", "open_key", "F8", keyBuf, sizeof(keyBuf), g_config_path);
        g_cfg.open_key = ParseKeyName(keyBuf, VK_F8);
        GetPrivateProfileStringA("callVCPD", "icon_png", "callVCPD_icon.png", g_cfg.icon_png, sizeof(g_cfg.icon_png), g_config_path);
    }
    if (g_cfg.initial_level < 1) g_cfg.initial_level = 1;
    if (g_cfg.initial_level > 5) g_cfg.initial_level = 5;
    if (g_cfg.close_block_grace_ms < 80)   g_cfg.close_block_grace_ms = 80;
    if (g_cfg.close_block_grace_ms > 1000) g_cfg.close_block_grace_ms = 1000;
    if (g_cfg.anchor_z_offset < -30.0f) g_cfg.anchor_z_offset = -30.0f;
    if (g_cfg.anchor_z_offset > 0.0f)   g_cfg.anchor_z_offset = 0.0f;

    if (g_cfg.debug) {
        char tmp[MAX_PATH] = {};
        if (GetTempPathA(MAX_PATH, tmp) > 0) {
            char logPath[MAX_PATH] = {};
            std::snprintf(logPath, sizeof(logPath), "%scallVCPD.log", tmp);
            g_logFile = std::fopen(logPath, "w");
        }
    }

    Log("callVCPD 5.6 config: %s enabled=%d notify=%d initial_level=%d delay=%d open_key=0x%02X block_controls=%d close_grace=%dms dispatch_mode=%d scanner_audio=%d anchor_z=%.1fm ui_mode=%d icon_png=%s spawnPed=%d unloadReg=%d",
        g_config_path[0] ? g_config_path : "(defaults)",
        g_cfg.enabled, g_cfg.notify, g_cfg.initial_level, g_cfg.startup_delay_ms,
        static_cast<unsigned>(g_cfg.open_key), g_cfg.block_controls,
        g_cfg.close_block_grace_ms, g_cfg.dispatch_mode, g_cfg.blue_circle_scanner_audio,
        g_cfg.anchor_z_offset, g_cfg.ui_mode, g_cfg.icon_png,
        vh::spawnPed ? 1 : 0, vh::unloadHandlerRegister ? 1 : 0);
}

// ============================================================================
// Engine Function Pointers (verified build 1794606036)
// ============================================================================
using FnResolveEntity    = uintptr_t (*)(EntityRef*);
using FnBuildEntityRef   = EntityRef* (*)(void* pedObj, EntityRef* outRef, int mode);
using FnSlotBool         = uint8_t (*)(uint32_t pedHandle);
using FnSlotPtr          = void* (*)(uint32_t pedHandle);
using FnIsPedACopEng     = bool (*)(void* lawComp, uint8_t);
using FnAttachPedComp    = void* (*)(void* ecsMgr, void* pedObj);
using FnGetPedIncident   = void* (*)(uint32_t pedHandle, int a2, int a3);
using FnRaiseWanted      = void (*)(void* pedObj, int level, int flagA, int flagB, uint8_t attachDesc);
using FnClearWanted      = void (*)(void* pedObj);
using FnWantedThreshold  = int (*)(int level);
using FnResolveCrimeHash = void (*)(uint32_t* outHash, const uint32_t* desc);
using FnCrimeReportInit  = void* (*)(void* report);
using FnCrimeReportSetup = void* (*)(void* report, uint32_t crimeHash, void* suspectPed, void* victimPed, void* a5, void* a6);
using FnConvertPos       = void (*)(const float* inPos4, float* outPos4);
using FnCrimeReportFin   = void (*)(void* report);
using FnLawReportCrime   = void (*)(void* report, void* witness);

static uintptr_t          g_gameBase          = 0;
static bool               g_buildVerified     = false;
static FnResolveEntity    g_fnResolve         = nullptr;
static FnBuildEntityRef   g_fnBuildRef        = nullptr;
static FnSlotPtr          g_fnGetLawComp      = nullptr;
static FnIsPedACopEng     g_fnIsPedACop       = nullptr;
static FnSlotBool         g_fnIsLocalPlayer   = nullptr;
static FnSlotBool         g_fnIsPlayerCompanion = nullptr;
static FnSlotBool         g_fnHasC4A          = nullptr;
static FnSlotPtr          g_fnGetC4A          = nullptr;
static FnSlotBool         g_fnHasC40          = nullptr;
static FnAttachPedComp    g_fnAttachC4A       = nullptr;
static FnAttachPedComp    g_fnAttachC40       = nullptr;
static FnGetPedIncident   g_fnGetIncident     = nullptr;
static FnRaiseWanted      g_fnRaiseWanted     = nullptr;
static FnClearWanted      g_fnClearWanted     = nullptr;
static FnWantedThreshold  g_fnThreshold       = nullptr;
static FnResolveCrimeHash g_fnCrimeDescHash   = nullptr;
static FnCrimeReportInit  g_fnReportInit      = nullptr;
static FnCrimeReportSetup g_fnReportSetup     = nullptr;
static FnConvertPos       g_fnConvertPos      = nullptr;
static FnCrimeReportFin   g_fnReportFin       = nullptr;
static FnLawReportCrime   g_fnReportCrime     = nullptr;
static bc_scanner::Controller g_scanner;
static game_lang::Tracker     g_lang;

static bool RefreshGameLanguage(ULONGLONG now, bool force = false) {
    const uintptr_t base = g_buildVerified ? g_gameBase : 0ULL;
    if (g_lang.Update(now, base, vh::nativeInit, vh::nativeCall, force)) {
        Log("callVCPD [lang]: hash=0x%08X iso='%s' -> %s",
            g_lang.lastHash, g_lang.lastIso, g_lang.IsChinese() ? "zh" : "en");
        return true;
    }
    return false;
}

static inline bool IsUiChinese() {
    return g_lang.IsChinese();
}

static void InitEnginePointers() {
    g_gameBase = vh::getGameBase ? vh::getGameBase() : 0;
    uint32_t ts = 0;
    g_buildVerified = (g_gameBase != 0 && ValidateGameTimestamp(g_gameBase, ts));
    if (!g_buildVerified) {
        Log("callVCPD: WARNING unsupported game build (base=0x%llX ts=%u expected=%u)",
            (unsigned long long)g_gameBase, ts, EXPECTED_PE_TIMESTAMP);
        return;
    }

    g_fnResolve       = reinterpret_cast<FnResolveEntity>(g_gameBase + RVA_RESOLVE_ENTITY);
    g_fnBuildRef      = reinterpret_cast<FnBuildEntityRef>(g_gameBase + RVA_BUILD_ENTITY_REF);
    g_fnGetLawComp    = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_LAW_COMP);
    g_fnIsPedACop     = reinterpret_cast<FnIsPedACopEng>(g_gameBase + RVA_IS_PED_A_COP);
    g_fnIsLocalPlayer = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_IS_LOCAL_PLAYER);
    g_fnIsPlayerCompanion = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_IS_PLAYER_COMPANION);
    g_fnHasC4A        = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_HAS_PED_C4A);
    g_fnGetC4A        = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_C4A);
    g_fnHasC40        = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_HAS_PED_C40);
    g_fnAttachC4A     = reinterpret_cast<FnAttachPedComp>(g_gameBase + RVA_ATTACH_PED_C4A);
    g_fnAttachC40     = reinterpret_cast<FnAttachPedComp>(g_gameBase + RVA_ATTACH_PED_C40);
    g_fnGetIncident   = reinterpret_cast<FnGetPedIncident>(g_gameBase + RVA_GET_PED_INCIDENT);
    g_fnRaiseWanted   = reinterpret_cast<FnRaiseWanted>(g_gameBase + RVA_RAISE_WANTED);
    g_fnClearWanted   = reinterpret_cast<FnClearWanted>(g_gameBase + RVA_CLEAR_WANTED);
    g_fnThreshold     = reinterpret_cast<FnWantedThreshold>(g_gameBase + RVA_WANTED_THRESHOLD);
    g_fnCrimeDescHash = reinterpret_cast<FnResolveCrimeHash>(g_gameBase + RVA_CRIME_DESC_HASH);
    g_fnReportInit    = reinterpret_cast<FnCrimeReportInit>(g_gameBase + RVA_CRIME_REPORT_INIT);
    g_fnReportSetup   = reinterpret_cast<FnCrimeReportSetup>(g_gameBase + RVA_CRIME_REPORT_SETUP);
    g_fnConvertPos    = reinterpret_cast<FnConvertPos>(g_gameBase + RVA_CONVERT_POS);
    g_fnReportFin      = reinterpret_cast<FnCrimeReportFin>(g_gameBase + RVA_CRIME_REPORT_FIN);
    g_fnReportCrime    = reinterpret_cast<FnLawReportCrime>(g_gameBase + RVA_LAW_REPORT_CRIME);
    g_scanner.Init(g_gameBase);

    Log("callVCPD: GTA VI v1.0.2.1 verified (base=0x%llX ts=%u)",
        (unsigned long long)g_gameBase, ts);
}

static bool IsPedACopFast(uint32_t pedHandle, const EntityRef& ref) {
    if (g_fnGetLawComp && g_fnIsPedACop && pedHandle != 0) {
        void* lawComp = g_fnGetLawComp(pedHandle);
        if (lawComp) return g_fnIsPedACop(lawComp, 0);
    }
    return IsPedACopNative(ref);
}

struct PoolMeta {
    uintptr_t base   = 0;
    uint32_t  stride = 0;
    uint32_t  count  = 0;
    uintptr_t flags  = 0;
    uint32_t  mask   = 0;
};

static bool ReadPoolMeta(uintptr_t poolPtrRva, PoolMeta& out) {
    out = {};
    uintptr_t poolObj = 0;
    if (!SafeReadT(g_gameBase + poolPtrRva, poolObj) || !poolObj) return false;
    if (!SafeReadT(poolObj + 0x00, out.base) || !out.base) return false;
    if (!SafeReadT(poolObj + 0x08, out.stride) || out.stride == 0) return false;
    if (!SafeReadT(poolObj + 0x0C, out.count) || out.count == 0 || out.count > 4096) return false;
    if (!SafeReadT(poolObj + 0x28, out.flags) || !out.flags) return false;
    SafeReadT(poolObj + 0x30, out.mask);
    return true;
}

static bool CheckC4APoolHasHeadroom() {
    PoolMeta mp{};
    if (!ReadPoolMeta(RVA_C4A_POOL, mp)) return true;
    uint32_t used = 0;
    for (uint32_t i = 0; i < mp.count; ++i) {
        uint32_t f = 0;
        if (SafeReadT(mp.flags + static_cast<uintptr_t>(i) * 4, f)) {
            if ((~f & mp.mask) == 0) ++used;
        }
    }
    return (used + 4) < mp.count;
}

static void* EnsureNpcLawComponents(uintptr_t pedObj, uint32_t pedHandle) {
    if (!pedObj || !pedHandle || !g_fnHasC4A || !g_fnGetC4A || !g_fnAttachC4A || !g_fnHasC40 || !g_fnAttachC40) {
        return nullptr;
    }
    if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(pedHandle)) return nullptr;
    if (g_fnIsPlayerCompanion && g_fnIsPlayerCompanion(pedHandle)) return nullptr;

    void* ecsMgr = nullptr;
    if (!SafeReadT(g_gameBase + RVA_PED_ECS_MGR, ecsMgr) || !ecsMgr) return nullptr;

    if (!g_fnHasC4A(pedHandle)) {
        if (!CheckC4APoolHasHeadroom()) {
            Log("callVCPD: C4A pool near capacity, skipping attach");
            return nullptr;
        }
        void* c4a = g_fnAttachC4A(ecsMgr, reinterpret_cast<void*>(pedObj));
        if (!c4a) return nullptr;
        *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(c4a) + 0xCC64) |= 0x02;
    }
    if (!g_fnHasC40(pedHandle)) {
        g_fnAttachC40(ecsMgr, reinterpret_cast<void*>(pedObj));
    }
    return g_fnGetC4A(pedHandle);
}

// ============================================================================
// Virtual Anchor Lifecycle Tracking (Zero Entity / C4A Leaks)
// ============================================================================
struct VirtualAnchor {
    EntityRef ref{};
    uint32_t  handle            = 0;
    ULONGLONG createdMs         = 0;
    bool      sawIncidentActive = false;
};

static constexpr int MAX_ANCHORS = 4;
static VirtualAnchor g_anchors[MAX_ANCHORS];

static void RegisterVirtualAnchor(const EntityRef& ref, uint32_t handle, bool incidentAlreadyActive) {
    // Clean any oldest/expired slot if full
    int slot = -1;
    for (int i = 0; i < MAX_ANCHORS; ++i) {
        if (!g_anchors[i].ref.Valid()) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        // Evict oldest anchor
        slot = 0;
        for (int i = 1; i < MAX_ANCHORS; ++i) {
            if (g_anchors[i].createdMs < g_anchors[slot].createdMs) slot = i;
        }
        Log("callVCPD: evicting oldest virtual anchor (slot %d)", slot);
        DestroyVirtualAnchor(g_anchors[slot].ref);
        g_anchors[slot] = {};
    }
    g_anchors[slot].ref               = ref;
    g_anchors[slot].handle            = handle;
    g_anchors[slot].createdMs         = GetTickCount64();
    g_anchors[slot].sawIncidentActive = incidentAlreadyActive;
}

static void MaintainVirtualAnchors(ULONGLONG now) {
    for (int i = 0; i < MAX_ANCHORS; ++i) {
        VirtualAnchor& a = g_anchors[i];
        if (!a.ref.Valid()) continue;

        if (!DoesEntityExist(a.ref)) {
            a = {};
            continue;
        }

        // Re-assert stealth flags periodically just in case the engine resets visibility/freeze
        MakeVirtualAnchorStealth(a.ref);

        bool active = IsLawIncidentActive(a.ref);
        if (active) {
            a.sawIncidentActive = true;
        }

        ULONGLONG age = now - a.createdMs;
        bool expired = (a.sawIncidentActive && !active && age > 3000) ||
                       (!a.sawIncidentActive && age > 15000) ||
                       (age > 300000);
        if (expired) {
            Log("callVCPD: cleaning up virtual anchor slot=%d (age=%llums sawInc=%d active=%d)",
                i, (unsigned long long)age, a.sawIncidentActive ? 1 : 0, active ? 1 : 0);
            DestroyVirtualAnchor(a.ref);
            a = {};
        }
    }
}

static void CancelVirtualAnchorIncident(VirtualAnchor& a) {
    if (!a.ref.Valid()) {
        a = {};
        return;
    }
    if (DoesEntityExist(a.ref)) {
        const bool beforeInc = IsLawIncidentActive(a.ref);
        EntityRef refCopy = a.ref;
        uintptr_t anchorObj = g_fnResolve ? g_fnResolve(&refCopy) : 0;
        int32_t incId = -1;
        if (g_fnGetIncident && a.handle != 0) {
            void* inc = g_fnGetIncident(a.handle, 0, 0);
            if (inc) {
                SafeReadT(reinterpret_cast<uintptr_t>(inc) + 0x2C2C, incId);
            }
        }

        NativeEndLawResponseForPed(a.ref);
        NativeClearCrimeRecordForPed(a.ref);
        if (g_fnClearWanted && anchorObj > 0x10000ULL) {
            g_fnClearWanted(reinterpret_cast<void*>(anchorObj));
        }
        if (incId > 0) {
            NativeDeleteIncident(incId);
        }

        const bool afterInc = IsLawIncidentActive(a.ref);
        Log("callVCPD: cancel anchor handle=0x%08X incId=%d beforeInc=%d afterInc=%d",
            a.handle, incId, beforeInc ? 1 : 0, afterInc ? 1 : 0);

        DestroyVirtualAnchor(a.ref);
    }
    a = {};
}

static void CleanupAllVirtualAnchors() {
    for (int i = 0; i < MAX_ANCHORS; ++i) {
        if (g_anchors[i].ref.Valid()) {
            CancelVirtualAnchorIncident(g_anchors[i]);
        }
    }
}

static int CountActiveLawIncidents();
static void MaintainBlueCircleScanner(ULONGLONG now);

static int CancelAllAlertsAndAnchors(ULONGLONG now) {
    int cleared = 0;
    for (int i = 0; i < MAX_ANCHORS; ++i) {
        if (g_anchors[i].ref.Valid()) {
            CancelVirtualAnchorIncident(g_anchors[i]);
            ++cleared;
        }
    }
    if (g_cfg.dispatch_mode == 0) {
        EntityRef player = GetPlayerPed();
        if (player.Valid() && GetPedWantedLevel(player) > 0) {
            NativeEndLawResponseForPed(player);
            NativeClearCrimeRecordForPed(player);
            EntityRef refCopy = player;
            uintptr_t pObj = g_fnResolve ? g_fnResolve(&refCopy) : 0;
            if (g_fnClearWanted && pObj > 0x10000ULL) {
                g_fnClearWanted(reinterpret_cast<void*>(pObj));
            }
            ++cleared;
        }
    }
    if (cleared > 0) {
        NativeCancelAllPoliceReports();
        MaintainBlueCircleScanner(now);
        Log("callVCPD: cancelled %d alert(s) (activeIncidents=%d)", cleared, CountActiveLawIncidents());
    }
    return cleared;
}

// ============================================================================
// Blue-Circle Police Dispatch Scanner Audio (mode=2 while any blue circle lives)
// ============================================================================
static int CountActiveLawIncidents() {
    if (!g_buildVerified) return 0;
    PoolMeta lp{};
    if (!ReadPoolMeta(RVA_LAW_INCIDENT_POOL, lp)) return 0;
    if (lp.stride < 0x2C00) return 0;
    int active = 0;
    for (uint32_t i = 0; i < lp.count; ++i) {
        if (lp.flags > 0x10000ULL && lp.mask != 0) {
            uint32_t fl = 0;
            if (!SafeReadT(lp.flags + static_cast<uintptr_t>(i) * 4, fl)) continue;
            if ((fl & lp.mask) != lp.mask) continue;
        }
        uintptr_t zone = lp.base + static_cast<uintptr_t>(i) * lp.stride;
        int32_t state = 0;
        if (SafeReadT(zone + 0x2B58, state) && state == 1) {
            ++active;
        }
    }
    return active;
}

static bool HasActiveOrPendingVirtualAnchor(ULONGLONG now) {
    for (int i = 0; i < MAX_ANCHORS; ++i) {
        const VirtualAnchor& a = g_anchors[i];
        if (!a.ref.Valid()) continue;
        if (!DoesEntityExist(a.ref)) continue;
        if (IsLawIncidentActive(a.ref)) return true;
        if ((now - a.createdMs) < 5000) return true;
    }
    return false;
}

static void EnableBlueCircleScannerAudio(ULONGLONG now, ULONGLONG holdMs, const char* reason) {
    if (!g_cfg.blue_circle_scanner_audio || !g_buildVerified) return;
    int32_t prevMode = 0;
    uint8_t scannerEnabled = 0;
    if (g_scanner.Arm(now, holdMs, &prevMode, &scannerEnabled)) {
        Log("callVCPD: police scanner 2D audio ENABLED (mode %d -> 2, scannerEnabled=%u, hold=%llums, reason=%s)",
            prevMode, static_cast<unsigned>(scannerEnabled),
            static_cast<unsigned long long>(holdMs), reason ? reason : "?");
    }
}

// Route UpdateAmbientScannerChatter (0x14035E1C0) 3D world chatter -> 2D player scanner
// when scanner_radio_mode=1 (manual force ON). Owned solely by callVCPD.asi.
static constexpr uintptr_t RVA_AMB_SUBMIT_CALL    = 0x0035E2DEULL; // E8 7D 79 00 00 -> call 0x140365C60
static constexpr uintptr_t RVA_AMB_SUBMIT_TARGET  = 0x00365C60ULL; // SubmitScannerReport
static constexpr uintptr_t RVA_AMB_DIRECT_MOVR9   = 0x0035E62CULL; // 41 B9 01 00 00 00 (mov r9d, 1)
static constexpr uintptr_t RVA_AMB_DIRECT_IMM     = 0x0035E62EULL; // 01=3D, 00=2D

static uint8_t* g_amb2dStub       = nullptr;
static bool     g_amb2dActive     = false;
static bool     g_amb2dInitFailed = false;
static uint8_t  g_ambOrigCall[5]  = { 0xE8, 0x7D, 0x79, 0x00, 0x00 };

static uint8_t* AllocNearExecutableStub(uintptr_t anchor, size_t size) {
    const uintptr_t gran = 0x10000ULL;
    const uintptr_t maxDelta = 0x60000000ULL; // +-1.5GB fits rel32 safely
    const uintptr_t loBound = (anchor > maxDelta) ? (anchor - maxDelta) : gran;
    const uintptr_t hiBound = anchor + maxDelta;

    for (int dir = 0; dir < 2; ++dir) {
        uintptr_t addr = (dir == 0)
            ? ((anchor + gran - 1ULL) & ~(gran - 1ULL))
            : ((anchor & ~(gran - 1ULL)) - gran);
        while (dir == 0 ? (addr < hiBound) : (addr > loBound)) {
            MEMORY_BASIC_INFORMATION mbi{};
            if (VirtualQuery(reinterpret_cast<LPCVOID>(addr), &mbi, sizeof(mbi)) == 0) break;
            if (mbi.State == MEM_FREE && mbi.RegionSize >= size) {
                uintptr_t regStart = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
                uintptr_t regEnd   = regStart + mbi.RegionSize;
                uintptr_t cand = (dir == 0)
                    ? ((regStart + gran - 1ULL) & ~(gran - 1ULL))
                    : ((regEnd - size) & ~(gran - 1ULL));
                if (cand >= regStart && cand + size <= regEnd && cand >= loBound && cand <= hiBound) {
                    void* p = VirtualAlloc(reinterpret_cast<LPVOID>(cand), size,
                                           MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
                    if (p) return static_cast<uint8_t*>(p);
                }
            }
            if (dir == 0) {
                uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
                if (next <= addr) break;
                addr = next;
            } else {
                uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
                if (base <= loBound + gran) break;
                addr = base - gran;
            }
        }
    }
    return nullptr;
}

static bool PatchCallRel32Atomic(uintptr_t callSite, int32_t rel32) {
    // 0x0035E2DF..0x0035E2E2 stays inside one 64B cache line; opcode 0xE8 at callSite is unchanged.
    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<LPVOID>(callSite + 1), 4, PAGE_EXECUTE_READWRITE, &oldProt)) {
        return false;
    }
    InterlockedExchange(reinterpret_cast<volatile LONG*>(callSite + 1), static_cast<LONG>(rel32));
    DWORD tmpProt = 0;
    VirtualProtect(reinterpret_cast<LPVOID>(callSite + 1), 4, oldProt, &tmpProt);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(callSite), 5);
    return true;
}

static bool PatchCodeByte(uintptr_t addr, uint8_t value) {
    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<LPVOID>(addr), 1, PAGE_EXECUTE_READWRITE, &oldProt)) {
        return false;
    }
    *reinterpret_cast<volatile uint8_t*>(addr) = value;
    DWORD tmpProt = 0;
    VirtualProtect(reinterpret_cast<LPVOID>(addr), 1, oldProt, &tmpProt);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(addr), 1);
    return true;
}

static void SetAmbientScanner2D(bool enable) {
    if (enable == g_amb2dActive) return;
    if (enable && g_amb2dInitFailed) return;

    const uintptr_t gb = g_scanner.gameBase
        ? g_scanner.gameBase
        : reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    if (!gb) return;

    const uintptr_t callSite   = gb + RVA_AMB_SUBMIT_CALL;
    const uintptr_t targetAddr = gb + RVA_AMB_SUBMIT_TARGET;
    const uintptr_t directMov  = gb + RVA_AMB_DIRECT_MOVR9;
    const uintptr_t directImm  = gb + RVA_AMB_DIRECT_IMM;

    if (enable) {
        uint8_t curCall[5] = {};
        uint8_t curDirect[6] = {};
        if (!fast_mem::SafeRead(callSite, curCall, 5) ||
            !fast_mem::SafeRead(directMov, curDirect, 6)) {
            g_amb2dInitFailed = true;
            Log("callVCPD: ambient 2D patch failed (unreadable code bytes)");
            return;
        }
        static const uint8_t kExpectedCall[5]   = { 0xE8, 0x7D, 0x79, 0x00, 0x00 };
        static const uint8_t kExpectedDirect[6] = { 0x41, 0xB9, 0x01, 0x00, 0x00, 0x00 };
        if (std::memcmp(curCall, kExpectedCall, 5) != 0 ||
            std::memcmp(curDirect, kExpectedDirect, 6) != 0) {
            g_amb2dInitFailed = true;
            Log("callVCPD: ambient 2D patch skipped (signature mismatch)");
            return;
        }
        if (!g_amb2dStub) {
            g_amb2dStub = AllocNearExecutableStub(callSite + 5ULL, 0x1000);
            if (!g_amb2dStub) {
                g_amb2dInitFailed = true;
                Log("callVCPD: ambient 2D patch failed (AllocNearExecutableStub)");
                return;
            }
            // mov DWORD PTR [rcx+0x40], 0 ; jmp QWORD PTR [rip+0] ; dq targetAddr
            uint8_t stubCode[21] = {
                0xC7, 0x41, 0x40, 0x00, 0x00, 0x00, 0x00,
                0xFF, 0x25, 0x00, 0x00, 0x00, 0x00,
                0, 0, 0, 0, 0, 0, 0, 0
            };
            uint64_t tgt64 = static_cast<uint64_t>(targetAddr);
            std::memcpy(stubCode + 13, &tgt64, 8);
            std::memcpy(g_amb2dStub, stubCode, sizeof(stubCode));
            FlushInstructionCache(GetCurrentProcess(), g_amb2dStub, sizeof(stubCode));
        }
        int64_t rel = static_cast<int64_t>(reinterpret_cast<uintptr_t>(g_amb2dStub)) -
                      static_cast<int64_t>(callSite + 5ULL);
        if (rel < INT32_MIN || rel > INT32_MAX) {
            g_amb2dInitFailed = true;
            Log("callVCPD: ambient 2D patch failed (rel32 out of range)");
            return;
        }
        int32_t rel32 = static_cast<int32_t>(rel);
        int32_t origRel32 = 0;
        std::memcpy(&origRel32, g_ambOrigCall + 1, 4);
        if (PatchCallRel32Atomic(callSite, rel32) && PatchCodeByte(directImm, 0x00)) {
            g_amb2dActive = true;
            Log("callVCPD: ambient dispatch radio 3D->2D ENABLED (ring+direct -> 2D player scanner)");
        } else {
            PatchCallRel32Atomic(callSite, origRel32);
            PatchCodeByte(directImm, 0x01);
            g_amb2dInitFailed = true;
            Log("callVCPD: ambient 2D patch failed (VirtualProtect)");
        }
    } else {
        int32_t origRel32 = 0;
        std::memcpy(&origRel32, g_ambOrigCall + 1, 4);
        PatchCallRel32Atomic(callSite, origRel32);
        PatchCodeByte(directImm, 0x01);
        g_amb2dActive = false;
        Log("callVCPD: ambient dispatch radio 3D->2D DISABLED (restored original 3D world audio)");
    }
}

static void ShutdownAmbientScanner2D(bool freeStub) {
    SetAmbientScanner2D(false);
    if (freeStub && g_amb2dStub) {
        Sleep(20);
        VirtualFree(g_amb2dStub, 0, MEM_RELEASE);
        g_amb2dStub = nullptr;
    }
}

static void MaintainBlueCircleScanner(ULONGLONG now) {
    if (!g_buildVerified) return;
    const int32_t ov = g_scanner.ReadManualOverride();
    if (ov != 0) {
        int32_t prevMode = 0;
        uint8_t scannerEnabled = 0;
        int res = g_scanner.Maintain(now, ov > 0, 3000ULL, &prevMode, &scannerEnabled);
        if (res > 0) {
            Log("callVCPD: police scanner 2D audio ENABLED (mode %d -> 2, scannerEnabled=%u, reason=manual_force_on)",
                prevMode, static_cast<unsigned>(scannerEnabled));
        } else if (res < 0) {
            Log("callVCPD: police scanner 2D audio DISABLED (mode -> 0, reason=manual_force_off)");
        }
        SetAmbientScanner2D(ov > 0);
        return;
    }
    SetAmbientScanner2D(false);
    if (!g_cfg.blue_circle_scanner_audio) {
        if (g_scanner.boostActive) {
            int res = g_scanner.Maintain(now, false);
            if (res < 0) Log("callVCPD: police scanner 2D audio restored to default (mode -> 0, reason=disabled)");
        }
        return;
    }
    int activeIncidents = CountActiveLawIncidents();
    bool hasBlueCircle = (activeIncidents > 0) || HasActiveOrPendingVirtualAnchor(now);
    int32_t prevMode = 0;
    uint8_t scannerEnabled = 0;
    int res = g_scanner.Maintain(now, hasBlueCircle, 3000ULL, &prevMode, &scannerEnabled);
    if (res > 0) {
        Log("callVCPD: police scanner 2D audio ENABLED (mode %d -> 2, scannerEnabled=%u, reason=%s)",
            prevMode, static_cast<unsigned>(scannerEnabled),
            activeIncidents > 0 ? "active_blue_circle" : "pending_anchor");
    } else if (res < 0) {
        Log("callVCPD: police scanner 2D audio restored to default (mode -> 0, reason=no_blue_circle)");
    }
}

// ============================================================================
// Input State (preserving full v2.6 gamepad + keyboard support)
// ============================================================================
#ifndef VK_GAMEPAD_A
#define VK_GAMEPAD_A 0xC3
#endif
#ifndef VK_GAMEPAD_B
#define VK_GAMEPAD_B 0xC4
#endif
#ifndef VK_GAMEPAD_LEFT_TRIGGER
#define VK_GAMEPAD_LEFT_TRIGGER 0xC9
#endif
#ifndef VK_GAMEPAD_DPAD_UP
#define VK_GAMEPAD_DPAD_UP 0xCB
#endif
#ifndef VK_GAMEPAD_DPAD_DOWN
#define VK_GAMEPAD_DPAD_DOWN 0xCC
#endif
#ifndef VK_GAMEPAD_DPAD_LEFT
#define VK_GAMEPAD_DPAD_LEFT 0xCD
#endif
#ifndef VK_GAMEPAD_DPAD_RIGHT
#define VK_GAMEPAD_DPAD_RIGHT 0xCE
#endif

static volatile ULONGLONG g_ready_tick = 0;
static std::atomic<bool>  g_menu_open{false};
static std::atomic<bool>  g_phone_app_open{false};
static std::atomic<bool>  g_drain_active{false};
static std::atomic<uint32_t> g_held_menu_mask{0};
static int                g_sel        = 1;
static std::atomic<bool>  g_lt_down{false};

static std::atomic<bool> g_open_req{false};
static std::atomic<bool> g_up_req{false};
static std::atomic<bool> g_down_req{false};
static std::atomic<bool> g_ok_req{false};
static std::atomic<bool> g_cancel_req{false};
static std::atomic<bool> g_phone_up_req{false};
static std::atomic<bool> g_phone_down_req{false};
static std::atomic<bool> g_phone_left_req{false};
static std::atomic<bool> g_phone_right_req{false};
static std::atomic<bool> g_phone_ok_req{false};
static std::atomic<bool> g_phone_back_req{false};
static std::atomic<bool> g_stopRequested{false};

static ULONGLONG g_drain_start_ms   = 0;
static ULONGLONG g_drain_release_ms = 0;
static constexpr ULONGLONG DRAIN_MAX_HOLD_MS = 1500;

static uint32_t MenuKeyBit(DWORD key) {
    uint32_t bit = 0;
    switch (key) {
        case VK_GAMEPAD_A:            bit |= (1u << 0);  break;
        case VK_GAMEPAD_B:            bit |= (1u << 1);  break;
        case VK_GAMEPAD_DPAD_UP:      bit |= (1u << 2);  break;
        case VK_GAMEPAD_DPAD_DOWN:    bit |= (1u << 3);  break;
        case VK_GAMEPAD_DPAD_LEFT:    bit |= (1u << 4);  break;
        case VK_GAMEPAD_LEFT_TRIGGER: bit |= (1u << 5);  break;
        case VK_RETURN:               bit |= (1u << 6);  break;
        case VK_BACK:                 bit |= (1u << 7);  break;
        case VK_ESCAPE:               bit |= (1u << 8);  break;
        case VK_UP:                   bit |= (1u << 9);  break;
        case VK_DOWN:                 bit |= (1u << 10); break;
        case VK_LEFT:                 bit |= (1u << 12); break;
        case VK_RIGHT:                bit |= (1u << 13); break;
        case VK_GAMEPAD_DPAD_RIGHT:   bit |= (1u << 14); break;
        default: break;
    }
    if (key != 0 && key == g_cfg.open_key) {
        bit |= (1u << 11);
    }
    return bit;
}

static void OnKey(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL wasDownBefore, BOOL isUpNow) {
    // Always track physical press/release state first (ViceHook dispatches OnKey from unhooked input)
    uint32_t kbit = MenuKeyBit(key);
    if (kbit != 0) {
        if (isUpNow) {
            g_held_menu_mask.fetch_and(~kbit, std::memory_order_release);
        } else {
            g_held_menu_mask.fetch_or(kbit, std::memory_order_release);
        }
    }
    if (key == VK_GAMEPAD_LEFT_TRIGGER) {
        g_lt_down.store(!isUpNow, std::memory_order_release);
    }

    const bool menuOpen = g_menu_open.load(std::memory_order_acquire);
    const bool phoneAppOpen = g_phone_app_open.load(std::memory_order_acquire);
    const bool draining = g_drain_active.load(std::memory_order_acquire);

    // Only call ViceHook's lightweight bitmask blockGameInput for legacy 2D overlay / drain.
    // Native Settings-clone phone screen (ui_mode=1) needs native Up/Down/Accept/Back input.
    if ((menuOpen || draining) && g_cfg.block_controls) {
        if (vh::blockGameInput) vh::blockGameInput(vh::BLOCK_KEYBOARD | vh::BLOCK_PAD_NAV);
    }

    if (key == VK_GAMEPAD_LEFT_TRIGGER) return;

    const bool fresh_press = (!wasDownBefore && !isUpNow);
    if (!fresh_press) return;
    if (g_ready_tick == 0) return;

    if (!menuOpen) {
        if (phoneAppOpen) {
            if (key == VK_UP || key == VK_GAMEPAD_DPAD_UP) {
                g_phone_up_req.store(true, std::memory_order_release);
            } else if (key == VK_DOWN || key == VK_GAMEPAD_DPAD_DOWN) {
                g_phone_down_req.store(true, std::memory_order_release);
            } else if (key == VK_LEFT || key == VK_GAMEPAD_DPAD_LEFT) {
                g_phone_left_req.store(true, std::memory_order_release);
            } else if (key == VK_RIGHT || key == VK_GAMEPAD_DPAD_RIGHT) {
                g_phone_right_req.store(true, std::memory_order_release);
            } else if (key == VK_RETURN || key == VK_GAMEPAD_A) {
                g_phone_ok_req.store(true, std::memory_order_release);
            } else if (key == VK_BACK || key == VK_ESCAPE || key == VK_GAMEPAD_B) {
                g_phone_back_req.store(true, std::memory_order_release);
            }
            return;
        }
        // Ignore re-open requests while post-close drain is still flushing the closing button
        if (draining) return;
        if (g_cfg.ui_mode != 3) return;
        if ((key == VK_GAMEPAD_DPAD_LEFT && g_lt_down.load(std::memory_order_acquire)) ||
            key == g_cfg.open_key) {
            g_open_req.store(true, std::memory_order_release);
            if (g_cfg.block_controls && vh::blockGameInput) {
                vh::blockGameInput(vh::BLOCK_KEYBOARD | vh::BLOCK_PAD_NAV);
            }
        }
        return;
    }

    if (key == VK_GAMEPAD_A || key == VK_RETURN) {
        g_ok_req.store(true, std::memory_order_release);
    } else if (key == VK_GAMEPAD_B || key == VK_BACK || key == VK_ESCAPE || key == g_cfg.open_key) {
        g_cancel_req.store(true, std::memory_order_release);
    } else if (key == VK_GAMEPAD_DPAD_UP || key == VK_UP) {
        g_up_req.store(true, std::memory_order_release);
    } else if (key == VK_GAMEPAD_DPAD_DOWN || key == VK_DOWN) {
        g_down_req.store(true, std::memory_order_release);
    }
}

// ============================================================================
// Dual-Layer Input Blocking & Post-Close Release Drain (Script Fiber Only)
// ============================================================================
static void ApplyInputBlockFrame() {
    if (!g_cfg.block_controls) return;
    if (vh::blockGameInput) vh::blockGameInput(vh::BLOCK_KEYBOARD | vh::BLOCK_PAD_NAV);
    DisableMenuGameControls();
    DisablePlayerFiring(GetPlayerIndex(), true);
}

static void StartInputDrain(ULONGLONG now) {
    if (!g_cfg.block_controls) {
        DisablePlayerFiring(GetPlayerIndex(), false);
        return;
    }
    g_drain_start_ms   = now;
    g_drain_release_ms = 0;
    g_drain_active.store(true, std::memory_order_release);
    // Keep blocking on the closing frame itself so zero unblocked frames slip between close and drain
    ApplyInputBlockFrame();
}

static bool TickInputDrain(ULONGLONG now) {
    if (!g_drain_active.load(std::memory_order_acquire)) return false;

    uint32_t held = g_held_menu_mask.load(std::memory_order_acquire);
    const ULONGLONG elapsed = now - g_drain_start_ms;

    if (held != 0 && elapsed < DRAIN_MAX_HOLD_MS) {
        // Closing key(s) still physically held — keep blocking and reset grace timer
        g_drain_release_ms = 0;
        ApplyInputBlockFrame();
        return true;
    }

    if (held != 0) {
        // Safety cap reached (e.g. Alt-Tab dropped a key-up) — clear stale held bits
        g_held_menu_mask.store(0, std::memory_order_release);
    }

    if (g_drain_release_ms == 0) {
        g_drain_release_ms = now;
    }

    if ((now - g_drain_release_ms) < static_cast<ULONGLONG>(g_cfg.close_block_grace_ms)) {
        // Post-release grace tail: flush ViceHook 1-frame buffer, VODKA 100ms latch, and CControl edge detector
        ApplyInputBlockFrame();
        return true;
    }

    g_drain_active.store(false, std::memory_order_release);
    DisablePlayerFiring(GetPlayerIndex(), false);
    if (g_cfg.debug) {
        Log("callVCPD: input drain finished (total=%llums, grace=%dms)",
            static_cast<unsigned long long>(now - g_drain_start_ms), g_cfg.close_block_grace_ms);
    }
    return false;
}

static void WaitFramesWithDrain(DWORD ms) {
    ULONGLONG start = GetTickCount64();
    do {
        if (g_drain_active.load(std::memory_order_acquire)) {
            TickInputDrain(GetTickCount64());
        }
        vh::scriptWait(0);
    } while (!g_stopRequested.load(std::memory_order_relaxed) &&
             (GetTickCount64() - start) < static_cast<ULONGLONG>(ms));
}

static void DrainBeforeBlockingCall(DWORD maxWaitMs) {
    if (!g_drain_active.load(std::memory_order_acquire)) return;
    ULONGLONG start = GetTickCount64();
    while (!g_stopRequested.load(std::memory_order_relaxed) &&
           g_drain_active.load(std::memory_order_acquire)) {
        if (!TickInputDrain(GetTickCount64())) break;
        if ((GetTickCount64() - start) >= static_cast<ULONGLONG>(maxWaitMs)) break;
        vh::scriptWait(0);
    }
}

// ============================================================================
// Pick an Already-Loaded Civilian Ped 64-bit Model Key (Zero Hardcoding)
// ============================================================================
static uint64_t PickLoadedCivilianModelKey(const EntityRef& playerRef, uintptr_t playerVt) {
    PoolMeta pp{};
    if (!ReadPoolMeta(RVA_PED_POOL, pp)) return GetEntityModel(playerRef);

    const EntityRef secondaryPed = GetSecondaryPlayerPed();
    uint64_t fallbackKey = 0;

    uint32_t limit = pp.count < 1024 ? pp.count : 1024;
    for (uint32_t i = 0; i < limit; ++i) {
        if (pp.flags > 0x10000ULL && pp.mask != 0) {
            uint32_t fl = 0;
            if (!SafeReadT(pp.flags + static_cast<uintptr_t>(i) * 4, fl)) continue;
            if ((fl & pp.mask) != pp.mask) continue;
        }
        uintptr_t pedObj = pp.base + static_cast<uintptr_t>(i) * pp.stride;
        if (playerVt != 0) {
            uintptr_t vt = 0;
            if (!SafeReadT(pedObj, vt) || vt != playerVt) continue;
        } else {
            uint8_t etype = 0;
            if (!SafeReadT(pedObj + 0x30, etype) || etype != 3) continue;
        }
        uint32_t handle = 0;
        if (!SafeReadT(pedObj + 0x9C, handle) || handle == 0) continue;
        if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(handle)) continue;
        if (g_fnIsPlayerCompanion && g_fnIsPlayerCompanion(handle)) continue;
        if (g_fnHasC4A && g_fnHasC4A(handle)) continue;

        EntityRef ref{0, 0};
        g_fnBuildRef(reinterpret_cast<void*>(pedObj), &ref, 2);
        if (!ref.Valid() || ref == playerRef) continue;
        if (secondaryPed.Valid() && ref == secondaryPed) continue;
        if (!DoesEntityExist(ref) || IsPedDeadOrDying(ref) || IsPedAPlayer(ref)) continue;
        if (IsPedACopFast(handle, ref) || !IsPedHuman(ref)) continue;

        uint64_t key = GetEntityModel(ref);
        if (key == 0) continue;

        uint32_t rel = GetPedRelGroupDefault(ref);
        if (rel == HASH_REL_CIVMALE || rel == HASH_REL_CIVFEMALE) {
            return key; // Ideal: already-loaded ordinary civilian model
        }
        if (fallbackKey == 0) fallbackKey = key;
    }

    if (fallbackKey != 0) return fallbackKey;
    return GetEntityModel(playerRef);
}

// ============================================================================
// Core Dispatch Logic
// ============================================================================
static void DispatchLegacyPlayerWanted(const EntityRef& player, int lvl) {
    EntityRef ref = player;
    uintptr_t pedObj = g_fnResolve(&ref);
    if (!pedObj) {
        Log("callVCPD: entity->ped resolve failed");
        return;
    }
    EnableBlueCircleScannerAudio(GetTickCount64(), 5000ULL, "pre_legacy_dispatch");
    g_fnRaiseWanted(reinterpret_cast<void*>(pedObj), lvl, 0, 0, 0);
    WaitFramesWithDrain(150);
    int wl = GetPedWantedLevel(player);
    Log("callVCPD [legacy]: player wanted set to %d (game reports %d)", lvl, wl);
    if (g_cfg.notify && vh::showNotification) {
        RefreshGameLanguage(GetTickCount64(), !g_lang.initialized);
        char msg[128];
        const int shownLvl = (wl > 0 ? wl : lvl);
        std::snprintf(msg, sizeof(msg),
                      IsUiChinese() ? "已上报：%d 星通缉" : "Reported: %d-Star Wanted",
                      shownLvl);
        vh::showNotification(msg);
    }
}

static bool SubmitUnknownSuspectCrimeAtPos(uintptr_t anchorObj, void* c4a, int lvl,
                                           const float worldPos4[4], uint32_t roomHash,
                                           uint32_t& outCrimeHash, int& outDelta) {
    alignas(16) uint8_t report[0x200] = {};
    g_fnReportInit(report);

    uint32_t desc[4] = { 0x1Eu, 0u, 0x8000u, 0u };
    outCrimeHash = 0;
    g_fnCrimeDescHash(&outCrimeHash, desc);

    g_fnReportSetup(report, outCrimeHash, reinterpret_cast<void*>(anchorObj), nullptr, nullptr, nullptr);

    // Override crime location & room to player's exact standing ground position
    std::memcpy(report + 0x140, worldPos4, 16);
    *reinterpret_cast<uint32_t*>(report + 0xD8) = roomHash;

    report[0x15C] = 5;
    *reinterpret_cast<uint64_t*>(report + 0xE0) |= 0x8ULL; // ONLY 0x08 (unknown suspect, NO 0x40!)

    int targetScore = g_fnThreshold(lvl);
    if (targetScore < 100) targetScore = 100;
    int curScore = 0;
    SafeReadT(reinterpret_cast<uintptr_t>(c4a) + 0x5F28, curScore);
    outDelta = targetScore - curScore;
    if (outDelta < 100) outDelta = 100;
    if (outDelta > 65535) outDelta = 65535;
    *reinterpret_cast<uint16_t*>(report + 0x158) = static_cast<uint16_t>(outDelta);

    g_fnReportFin(report);
    g_fnReportCrime(report, nullptr);
    return true;
}

static void DispatchVirtualAnchorBlueCircle(const EntityRef& player, int lvl) {
    if (!g_buildVerified || !vh::spawnPed || !g_fnResolve || !g_fnReportInit ||
        !g_fnCrimeDescHash || !g_fnReportSetup || !g_fnConvertPos || !g_fnThreshold ||
        !g_fnReportFin || !g_fnReportCrime) {
        Log("callVCPD: engine pointers or spawnPed unavailable");
        if (g_cfg.notify && vh::showNotification) {
            RefreshGameLanguage(GetTickCount64(), !g_lang.initialized);
            vh::showNotification(IsUiChinese()
                ? "报警失败：ViceHook spawnPed 不可用"
                : "Dispatch failed: ViceHook spawnPed unavailable");
        }
        return;
    }

    EntityRef playerRef = player;
    uintptr_t playerObj = g_fnResolve(&playerRef);
    if (!playerObj) {
        Log("callVCPD: player entity->ped resolve failed");
        return;
    }

    uintptr_t playerVt = 0;
    SafeReadT(playerObj, playerVt);

    // Convert player's local-cell position [playerObj+0x70] -> true global world coords!
    alignas(16) float playerLocal4[4] = {};
    if (!SafeRead(playerObj + 0x70, playerLocal4, 16)) {
        Log("callVCPD: failed to read player coords");
        return;
    }
    alignas(16) float playerWorld4[4] = {};
    g_fnConvertPos(playerLocal4, playerWorld4);
    playerWorld4[3] = 0.0f;

    uint32_t playerRoom = 0;
    SafeReadT(playerObj + 0xA0, playerRoom);

    uint64_t modelKey = PickLoadedCivilianModelKey(playerRef, playerVt);
    if (modelKey == 0) {
        Log("callVCPD: failed to pick loaded civilian model key");
        if (g_cfg.notify && vh::showNotification) {
            RefreshGameLanguage(GetTickCount64(), !g_lang.initialized);
            vh::showNotification(IsUiChinese()
                ? "报警失败：未找到可用模型"
                : "Dispatch failed: no loaded model found");
        }
        return;
    }

    // Spawn dedicated virtual anchor ped underground beneath the player
    alignas(16) float spawnPos4[4] = {
        playerWorld4[0],
        playerWorld4[1],
        playerWorld4[2] + g_cfg.anchor_z_offset,
        0.0f
    };

    EntityRef anchorRef{0, 0};
    int spawned = vh::spawnPed(modelKey, spawnPos4, 0.0f, &anchorRef);
    if (!spawned || !anchorRef.Valid() || !DoesEntityExist(anchorRef)) {
        Log("callVCPD [virtual-anchor]: spawnPed failed (key=0x%016llX pos=(%.1f,%.1f,%.1f) ret=%d)",
            (unsigned long long)modelKey, spawnPos4[0], spawnPos4[1], spawnPos4[2], spawned);
        if (g_cfg.notify && vh::showNotification) {
            RefreshGameLanguage(GetTickCount64(), !g_lang.initialized);
            vh::showNotification(IsUiChinese()
                ? "报警失败：虚拟锚点生成超时"
                : "Dispatch failed: virtual anchor spawn timed out");
        }
        return;
    }

    // Immediately make anchor completely invisible, collisionless, frozen, invincible, non-reactive
    MakeVirtualAnchorStealth(anchorRef);

    EntityRef anchorCopy = anchorRef;
    uintptr_t anchorObj = g_fnResolve(&anchorCopy);
    uint32_t anchorHandle = 0;
    if (!anchorObj || !SafeReadT(anchorObj + 0x9C, anchorHandle) || anchorHandle == 0) {
        Log("callVCPD [virtual-anchor]: failed to resolve spawned anchor ped");
        DestroyVirtualAnchor(anchorRef);
        return;
    }

    void* c4a = EnsureNpcLawComponents(anchorObj, anchorHandle);
    if (!c4a) {
        Log("callVCPD [virtual-anchor]: failed to attach C4A/C40 to virtual anchor");
        DestroyVirtualAnchor(anchorRef);
        if (g_cfg.notify && vh::showNotification) {
            RefreshGameLanguage(GetTickCount64(), !g_lang.initialized);
            vh::showNotification(IsUiChinese()
                ? "报警失败：无法初始化警情通道"
                : "Dispatch failed: unable to init law channel");
        }
        return;
    }

    // Pre-arm 2D police scanner BEFORE submitting the crime report so the very first initial dispatch voice plays
    EnableBlueCircleScannerAudio(GetTickCount64(), 6000ULL, "pre_dispatch");

    uint32_t crimeHash = 0;
    int delta = 0;
    SubmitUnknownSuspectCrimeAtPos(anchorObj, c4a, lvl, playerWorld4, playerRoom, crimeHash, delta);

    WaitFramesWithDrain(250);
    MakeVirtualAnchorStealth(anchorRef);

    int playerWL   = GetPedWantedLevel(playerRef);
    int anchorWL   = GetPedWantedLevel(anchorRef);
    bool anchorInc = IsLawIncidentActive(anchorRef);

    bool usedRaiseFallback = false;
    if (!anchorInc && anchorWL <= 0 && g_fnRaiseWanted) {
        usedRaiseFallback = true;
        EnableBlueCircleScannerAudio(GetTickCount64(), 6000ULL, "pre_dispatch_fallback");
        g_fnRaiseWanted(reinterpret_cast<void*>(anchorObj), lvl, 0, 0, 0);
        WaitFramesWithDrain(250);
        MakeVirtualAnchorStealth(anchorRef);
        playerWL  = GetPedWantedLevel(playerRef);
        anchorWL  = GetPedWantedLevel(anchorRef);
        anchorInc = IsLawIncidentActive(anchorRef);
    }

    float incPos[4] = {};
    bool hasIncPtr = false;
    if (g_fnGetIncident) {
        void* inc = g_fnGetIncident(anchorHandle, 0, 0);
        if (inc) {
            hasIncPtr = SafeRead(reinterpret_cast<uintptr_t>(inc) + 0x2B00, incPos, 16);
        }
    }

    alignas(16) float anchorLocal4[4] = {};
    alignas(16) float anchorWorld4[4] = {};
    if (SafeRead(anchorObj + 0x70, anchorLocal4, 16)) {
        g_fnConvertPos(anchorLocal4, anchorWorld4);
    }

    float incToPlayer = hasIncPtr
        ? std::sqrt((incPos[0] - playerWorld4[0]) * (incPos[0] - playerWorld4[0]) +
                    (incPos[1] - playerWorld4[1]) * (incPos[1] - playerWorld4[1]))
        : -1.0f;

    Log("callVCPD [virtual-anchor]: lvl=%d key=0x%016llX handle=0x%08X fb=%d | playerWorld=(%.1f,%.1f,%.1f) anchorWorld=(%.1f,%.1f,%.1f) incPos=(%.1f,%.1f,%.1f) incToPlayer=%.1fm | playerWL=%d anchorWL=%d anchorInc=%d",
        lvl, (unsigned long long)modelKey, anchorHandle, usedRaiseFallback ? 1 : 0,
        playerWorld4[0], playerWorld4[1], playerWorld4[2],
        anchorWorld4[0], anchorWorld4[1], anchorWorld4[2],
        incPos[0], incPos[1], incPos[2], incToPlayer,
        playerWL, anchorWL, anchorInc ? 1 : 0);

    if (anchorInc || anchorWL > 0) {
        RegisterVirtualAnchor(anchorRef, anchorHandle, anchorInc);
        if (g_cfg.notify && vh::showNotification) {
            RefreshGameLanguage(GetTickCount64(), !g_lang.initialized);
            char msg[128];
            std::snprintf(msg, sizeof(msg),
                          IsUiChinese() ? "已上报：%d 星调查蓝圈（无指定目标）"
                                        : "Reported: %d-Star Search Area (no target)",
                          lvl);
            vh::showNotification(msg);
        }
    } else {
        DestroyVirtualAnchor(anchorRef);
        if (g_cfg.notify && vh::showNotification) {
            RefreshGameLanguage(GetTickCount64(), !g_lang.initialized);
            vh::showNotification(IsUiChinese()
                ? "报警未生成蓝圈（请查看 callVCPD.log）"
                : "Report did not create search area (see callVCPD.log)");
        }
    }
}

static void FreezeWorld(bool frozen) {
    SetTimeScale(frozen ? 0.0f : 1.0f);
    EntityRef p = GetPlayerPed();
    if (p.Valid()) {
        FreezeEntityPosition(p, frozen);
        if (frozen || !g_drain_active.load(std::memory_order_acquire)) {
            DisablePlayerFiring(GetPlayerIndex(), frozen);
        }
    }
}

// ============================================================================
// Frame-Gen-Safe Win32 Layered Transparent Overlay Window (GDI+ PARGB)
// ============================================================================
namespace layered_ui {
    static constexpr const wchar_t* kWindowClass = L"callVCPD_LayeredOverlay_v56";

    struct OverlayState {
        bool     visible   = false;
        int      rowSel    = 0;
        bool     isChinese = false;
        uint64_t seq       = 0;
    };

    struct SrwGuard {
        SRWLOCK* lock;
        explicit SrwGuard(SRWLOCK* l) : lock(l) { AcquireSRWLockExclusive(lock); }
        ~SrwGuard() { ReleaseSRWLockExclusive(lock); }
    };

    static SRWLOCK           g_lock = SRWLOCK_INIT;
    static OverlayState      g_state{};
    static std::atomic<bool> g_stop{false};
    static std::atomic<bool> g_running{false};
    static DWORD             g_threadId = 0;
    static HANDLE            g_threadHandle = nullptr;

    static void PublishLegacy(bool visible, int sel, bool isChinese) {
        SrwGuard lock(&g_lock);
        if (g_state.visible == visible && g_state.rowSel == sel && g_state.isChinese == isChinese) return;
        g_state.visible = visible;
        g_state.rowSel = sel;
        g_state.isChinese = isChinese;
        ++g_state.seq;
    }

    static void Hide() {
        SrwGuard lock(&g_lock);
        if (!g_state.visible) return;
        g_state.visible = false;
        ++g_state.seq;
    }

    struct EnumGameCtx {
        DWORD pid;
        HWND  overlay;
        HWND  best;
        LONG  bestArea;
    };

    static BOOL CALLBACK EnumWindowsProc(HWND hwnd, LPARAM lParam) {
        auto* ctx = reinterpret_cast<EnumGameCtx*>(lParam);
        if (hwnd == ctx->overlay) return TRUE;
        DWORD pid = 0;
        GetWindowThreadProcessId(hwnd, &pid);
        if (pid != ctx->pid) return TRUE;
        if (!IsWindowVisible(hwnd) || IsIconic(hwnd)) return TRUE;
        LONG_PTR ex = GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
        if (ex & WS_EX_TOOLWINDOW) return TRUE;
        RECT rc{};
        if (!GetClientRect(hwnd, &rc)) return TRUE;
        LONG w = rc.right - rc.left;
        LONG h = rc.bottom - rc.top;
        if (w < 200 || h < 200) return TRUE;
        LONG area = w * h;
        if (area > ctx->bestArea) {
            ctx->bestArea = area;
            ctx->best = hwnd;
        }
        return TRUE;
    }

    static HWND FindGameWindow(HWND overlay) {
        EnumGameCtx ctx{ GetCurrentProcessId(), overlay, nullptr, 0 };
        EnumWindows(EnumWindowsProc, reinterpret_cast<LPARAM>(&ctx));
        return ctx.best;
    }

    static bool IsProcessForeground(HWND gameHwnd) {
        HWND fg = GetForegroundWindow();
        if (!fg) return false;
        if (fg == gameHwnd) return true;
        DWORD fgPid = 0;
        GetWindowThreadProcessId(fg, &fgPid);
        return fgPid == GetCurrentProcessId();
    }

    static int Utf8ToWide(const char* utf8, wchar_t* out, int cap) {
        if (!utf8 || !out || cap <= 0) return 0;
        out[0] = L'\0';
        int n = MultiByteToWideChar(CP_UTF8, 0, utf8, -1, out, cap);
        return n > 0 ? (n - 1) : 0;
    }

    static void DrawAlignedText(Gdiplus::Graphics& g,
                                const Gdiplus::FontFamily& ff,
                                float x, float y, float w, float h,
                                const char* utf8,
                                float fontPx,
                                const Gdiplus::Color& col,
                                Gdiplus::StringAlignment hAlign,
                                bool bold) {
        wchar_t wbuf[128];
        if (Utf8ToWide(utf8, wbuf, 128) <= 0) return;
        Gdiplus::Font font(&ff, fontPx, bold ? Gdiplus::FontStyleBold : Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush brush(col);
        Gdiplus::StringFormat fmt;
        fmt.SetAlignment(hAlign);
        fmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        fmt.SetFormatFlags(Gdiplus::StringFormatFlagsNoWrap);
        Gdiplus::RectF layout(x, y, w, h);
        g.DrawString(wbuf, -1, &font, layout, &fmt, &brush);
    }

    static void RenderLegacyMode(Gdiplus::Graphics& g, const Gdiplus::FontFamily& ff,
                                 int sel, int boxW, int boxH, bool isChinese) {
        const float w = static_cast<float>(boxW);
        const float h = static_cast<float>(boxH);

        Gdiplus::SolidBrush bg(Gdiplus::Color(238, 10, 10, 10));
        g.FillRectangle(&bg, 0.0f, 0.0f, w, h);

        const float headerH = h * 0.11f;
        Gdiplus::SolidBrush hdr(Gdiplus::Color(255, 24, 36, 46));
        g.FillRectangle(&hdr, 0.0f, 0.0f, w, headerH);

        DrawAlignedText(g, ff, w * 0.05f, 0.0f, w * 0.35f, headerH, "VCPD", h * 0.058f,
                        Gdiplus::Color(255, 255, 255, 255), Gdiplus::StringAlignmentNear, true);
        DrawAlignedText(g, ff, w * 0.36f, 0.0f, w * 0.40f, headerH, "REPORT CRIME", h * 0.032f,
                        Gdiplus::Color(255, 159, 212, 255), Gdiplus::StringAlignmentNear, false);
        DrawAlignedText(g, ff, w * 0.50f, headerH * 0.55f, w * 0.46f, headerH * 0.40f, "made by FrostFlash", h * 0.022f,
                        Gdiplus::Color(160, 255, 255, 255), Gdiplus::StringAlignmentFar, false);

        DrawAlignedText(g, ff, w * 0.05f, h * 0.12f, w * 0.90f, h * 0.06f,
                        isChinese ? "选择您的紧急情况" : "Select Your Emergency", h * 0.032f,
                        Gdiplus::Color(255, 176, 176, 176), Gdiplus::StringAlignmentNear, false);

        static const char* const kLabelsZh[5] = { "纠纷(1星)", "枪击(2星)", "抢劫(3星)", "骚乱(4星)", "恐怖活动(5星)" };
        static const char* const kLabelsEn[5] = { "Disturbance (1 Star)", "Shooting (2 Stars)", "Robbery (3 Stars)", "Riot (4 Stars)", "Terrorism (5 Stars)" };
        const char* const* labels = isChinese ? kLabelsZh : kLabelsEn;
        const float rowY0 = h * 0.19f;
        const float rowStep = h * 0.124f;
        const float rowH = rowStep * 0.84f;
        for (int i = 0; i < 5; ++i) {
            const float ry = rowY0 + i * rowStep;
            const bool isSel = (i == sel);
            Gdiplus::SolidBrush rb(isSel ? Gdiplus::Color(255, 255, 255, 255) : Gdiplus::Color(255, 28, 28, 28));
            g.FillRectangle(&rb, w * 0.05f, ry, w * 0.90f, rowH);
            DrawAlignedText(g, ff, w * 0.09f, ry, w * 0.82f, rowH, labels[i], h * 0.038f,
                            isSel ? Gdiplus::Color(255, 0, 0, 0) : Gdiplus::Color(255, 224, 224, 224),
                            Gdiplus::StringAlignmentNear, isSel);
        }

        const float footH = h * 0.10f;
        Gdiplus::SolidBrush ftr(Gdiplus::Color(255, 20, 20, 20));
        g.FillRectangle(&ftr, 0.0f, h - footH, w, footH);
        DrawAlignedText(g, ff, w * 0.06f, h - footH, w * 0.88f, footH,
                        isChinese ? "A 确定      B 退出" : "A Confirm      B Exit", h * 0.034f,
                        Gdiplus::Color(255, 159, 212, 255), Gdiplus::StringAlignmentNear, false);
    }

    static void ThreadMain() {
        g_threadId = GetCurrentThreadId();

        Gdiplus::GdiplusStartupInput gdipInput;
        ULONG_PTR gdipToken = 0;
        if (Gdiplus::GdiplusStartup(&gdipToken, &gdipInput, nullptr) != Gdiplus::Ok) {
            Log("callVCPD [overlay]: GdiplusStartup failed");
            g_running.store(false, std::memory_order_release);
            return;
        }

        HINSTANCE hInst = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = DefWindowProcW;
        wc.hInstance = hInst;
        wc.lpszClassName = kWindowClass;
        RegisterClassExW(&wc);

        HWND hwnd = CreateWindowExW(
            WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST | WS_EX_NOACTIVATE | WS_EX_TOOLWINDOW,
            kWindowClass, L"callVCPD", WS_POPUP,
            0, 0, 1, 1, nullptr, nullptr, hInst, nullptr);
        if (!hwnd) {
            Log("callVCPD [overlay]: CreateWindowExW failed (err=%lu)", GetLastError());
            UnregisterClassW(kWindowClass, hInst);
            Gdiplus::GdiplusShutdown(gdipToken);
            g_running.store(false, std::memory_order_release);
            return;
        }
        Gdiplus::FontFamily ffYaHei(L"Microsoft YaHei UI");
        Gdiplus::FontFamily ffSegoe(L"Segoe UI");
        const Gdiplus::FontFamily* pFamily = ffYaHei.IsAvailable()
            ? &ffYaHei
            : (ffSegoe.IsAvailable() ? &ffSegoe : Gdiplus::FontFamily::GenericSansSerif());

        HDC screenDc = GetDC(nullptr);
        HDC memDc = CreateCompatibleDC(screenDc);
        ReleaseDC(nullptr, screenDc);

        HBITMAP dib = nullptr;
        HGDIOBJ oldBmp = nullptr;
        void* dibBits = nullptr;
        int dibW = 0, dibH = 0;

        bool shown = false;
        uint64_t lastSeq = 0;
        int lastBoxX = -1, lastBoxY = -1, lastBoxW = -1, lastBoxH = -1;
        HWND cachedGame = nullptr;

        Log("callVCPD [overlay]: layered GDI+ overlay thread started (frame-gen safe)");

        while (!g_stop.load(std::memory_order_acquire)) {
            MSG msg;
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) {
                    g_stop.store(true, std::memory_order_release);
                    break;
                }
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (g_stop.load(std::memory_order_acquire)) break;

            OverlayState snap;
            {
                SrwGuard lock(&g_lock);
                snap = g_state;
            }

            if (!snap.visible) {
                if (shown) {
                    ShowWindow(hwnd, SW_HIDE);
                    shown = false;
                }
                Sleep(35);
                continue;
            }

            if (!cachedGame || !IsWindow(cachedGame) || !IsWindowVisible(cachedGame)) {
                cachedGame = FindGameWindow(hwnd);
            }

            const bool gameActive = (cachedGame != nullptr && IsWindowVisible(cachedGame) &&
                                     !IsIconic(cachedGame) && IsProcessForeground(cachedGame));

            if (!gameActive) {
                if (shown) {
                    ShowWindow(hwnd, SW_HIDE);
                    shown = false;
                }
                Sleep(35);
                continue;
            }

            RECT crc{};
            GetClientRect(cachedGame, &crc);
            const int winW = crc.right - crc.left;
            const int winH = crc.bottom - crc.top;
            if (winW < 200 || winH < 200) {
                Sleep(35);
                continue;
            }
            POINT origin{ 0, 0 };
            ClientToScreen(cachedGame, &origin);

            const int boxX = static_cast<int>(winW * 0.70f);
            const int boxY = static_cast<int>(winH * 0.44f);
            const int boxW = static_cast<int>(winW * 0.28f);
            const int boxH = static_cast<int>(winH * 0.50f);

            if (boxW < 32 || boxH < 32) {
                Sleep(20);
                continue;
            }

            const int screenX = origin.x + boxX;
            const int screenY = origin.y + boxY;

            if (shown && snap.seq == lastSeq &&
                screenX == lastBoxX && screenY == lastBoxY &&
                boxW == lastBoxW && boxH == lastBoxH) {
                Sleep(15);
                continue;
            }

            if (boxW != dibW || boxH != dibH || !dib) {
                if (oldBmp) { SelectObject(memDc, oldBmp); oldBmp = nullptr; }
                if (dib) { DeleteObject(dib); dib = nullptr; dibBits = nullptr; }
                BITMAPINFO bmi{};
                bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
                bmi.bmiHeader.biWidth = boxW;
                bmi.bmiHeader.biHeight = -boxH; // top-down DIB
                bmi.bmiHeader.biPlanes = 1;
                bmi.bmiHeader.biBitCount = 32;
                bmi.bmiHeader.biCompression = BI_RGB;
                dib = CreateDIBSection(memDc, &bmi, DIB_RGB_COLORS, &dibBits, nullptr, 0);
                if (!dib || !dibBits) {
                    Sleep(35);
                    continue;
                }
                oldBmp = SelectObject(memDc, dib);
                dibW = boxW;
                dibH = boxH;
            }

            std::memset(dibBits, 0, static_cast<size_t>(dibW) * static_cast<size_t>(dibH) * 4u);

            {
                Gdiplus::Bitmap bmp(dibW, dibH, dibW * 4, PixelFormat32bppPARGB, static_cast<BYTE*>(dibBits));
                Gdiplus::Graphics g(&bmp);
                g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
                g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

                RenderLegacyMode(g, *pFamily, snap.rowSel, boxW, boxH, snap.isChinese);
            }

            POINT dstPt{ screenX, screenY };
            SIZE  dstSz{ boxW, boxH };
            POINT srcPt{ 0, 0 };
            BLENDFUNCTION blend{ AC_SRC_OVER, 0, 255, AC_SRC_ALPHA };
            UpdateLayeredWindow(hwnd, nullptr, &dstPt, &dstSz, memDc, &srcPt, 0, &blend, ULW_ALPHA);

            if (!shown) {
                SetWindowPos(hwnd, HWND_TOPMOST, screenX, screenY, boxW, boxH,
                             SWP_NOACTIVATE | SWP_SHOWWINDOW);
                shown = true;
            }

            lastSeq = snap.seq;
            lastBoxX = screenX;
            lastBoxY = screenY;
            lastBoxW = boxW;
            lastBoxH = boxH;

            Sleep(15);
        }

        if (oldBmp && memDc) SelectObject(memDc, oldBmp);
        if (dib) DeleteObject(dib);
        if (memDc) DeleteDC(memDc);
        DestroyWindow(hwnd);
        UnregisterClassW(kWindowClass, hInst);
        Gdiplus::GdiplusShutdown(gdipToken);
        g_running.store(false, std::memory_order_release);
    }

    static DWORD WINAPI ThreadProc(LPVOID) {
        ThreadMain();
        return 0;
    }

    static void Start() {
        bool expected = false;
        if (!g_running.compare_exchange_strong(expected, true, std::memory_order_acq_rel)) return;
        g_stop.store(false, std::memory_order_release);
        g_threadHandle = CreateThread(nullptr, 0, ThreadProc, nullptr, 0, &g_threadId);
        if (!g_threadHandle) {
            g_threadId = 0;
            g_running.store(false, std::memory_order_release);
            Log("callVCPD [overlay]: CreateThread failed (err=%lu)", GetLastError());
        }
    }

    static void Stop() {
        if (!g_running.load(std::memory_order_acquire) && !g_threadHandle) return;
        g_stop.store(true, std::memory_order_release);
        if (g_threadId != 0) {
            PostThreadMessageW(g_threadId, WM_QUIT, 0, 0);
        }
        if (g_threadHandle) {
            WaitForSingleObject(g_threadHandle, 3000);
            CloseHandle(g_threadHandle);
            g_threadHandle = nullptr;
        }
        g_threadId = 0;
        g_running.store(false, std::memory_order_release);
    }
}

// ============================================================================
// VISE Independent 3D-Phone RenderTarget VCPD App (GTA VI 1.0.2.1)
// Uses non-clone phone_app_add (zero conflict with Settings-clone apps like Ober)
// and renders a crisp white-theme GDI+ UI directly onto the held 3D phone RT.
// ============================================================================
namespace vphone {
    using GetGameUiApiFn = int (VISE_CALL*)(void* out_api, uint32_t api_size);

    static constexpr int      SCREEN_W           = 690;
    static constexpr int      SCREEN_H           = 1206;
    static constexpr int      RT_WARM_FRAMES     = 3;
    static constexpr uint32_t OVERLAY_TOKEN      = 0x56435044u; // 'VCPD'
    static constexpr ULONGLONG SPLASH_HOLD_MS    = 850;
    static constexpr ULONGLONG SPLASH_FADE_MS    = 250;
    static constexpr ULONGLONG SPLASH_TOTAL_MS   = SPLASH_HOLD_MS + SPLASH_FADE_MS;

    // Verified GTA VI 1.0.2.1 native hashes for 3D phone entity RenderTarget
    static constexpr uint64_t N_GET_MOBILE_PHONE_MODEL = 0xC9C4698B309482AEULL;
    static constexpr uint64_t N_GET_ATTACHED_RIGHT     = 0x562E4C2A72A20A2FULL;
    static constexpr uint64_t N_GET_ATTACHED_LEFT      = 0xECDA45FE2912BC38ULL;
    static constexpr uint64_t N_ALLOC_RENDER_TARGET    = 0x1C97BB4B57671734ULL;
    static constexpr uint64_t N_FREE_RENDER_TARGET     = 0xB349B42239365CDFULL;
    static constexpr uint64_t N_GET_ENTITY_RT_ID       = 0x05DB53CE80F94EE6ULL;
    static constexpr uint64_t N_SET_TEXT_RENDER_ID     = 0xD72A98A81AAF321EULL;
    static constexpr uint64_t N_UPDATE_ENTITY_RT       = 0x8322B5196D98C143ULL;
    static constexpr uint64_t N_DRAW_SPRITE_UV         = 0x9F47B86CD5A28148ULL;

    static constexpr const char* kSplashTexName = "vcpd_splash_rt";
    static constexpr const char* kMainTexName   = "vcpd_main_rt";
    static constexpr uint32_t    kSplashTexHash = Joaat("vcpd_splash_rt");
    static constexpr uint32_t    kMainTexHash   = Joaat("vcpd_main_rt");

    // Brand blue matching VODKA\plugins\callVCPD_icon.png (RGB 12, 64, 229)
    static constexpr uint8_t BRAND_R = 12;
    static constexpr uint8_t BRAND_G = 64;
    static constexpr uint8_t BRAND_B = 229;

    static constexpr const wchar_t* kLevelLabelsW[5] = {
        L"普通斗殴(1级)",
        L"持械斗殴(2级)",
        L"枪击案件(3级)",
        L"群体暴乱(4级)",
        L"重大恐袭(5级)",
    };

    static constexpr const wchar_t* kLevelLabelsW_En[5] = {
        L"Brawl (Lv.1)",
        L"Armed Fight (Lv.2)",
        L"Shooting (Lv.3)",
        L"Riot (Lv.4)",
        L"Terrorism (Lv.5)",
    };

    static constexpr const wchar_t* kLevelShortW[5] = {
        L"1级 · 普通斗殴",
        L"2级 · 持械斗殴",
        L"3级 · 枪击案件",
        L"4级 · 群体暴乱",
        L"5级 · 重大恐袭",
    };

    static constexpr const wchar_t* kLevelShortW_En[5] = {
        L"Lv.1 · Brawl",
        L"Lv.2 · Armed Fight",
        L"Lv.3 · Shooting",
        L"Lv.4 · Riot",
        L"Lv.5 · Terrorism",
    };

    static constexpr uint32_t kPhoneNavControls[] = {
        Joaat("INPUT_FRONTEND_NAV_UP"),
        Joaat("INPUT_FRONTEND_NAV_DOWN"),
        Joaat("INPUT_FRONTEND_NAV_LEFT"),
        Joaat("INPUT_FRONTEND_NAV_RIGHT"),
        Joaat("INPUT_FRONTEND_UP"),
        Joaat("INPUT_FRONTEND_DOWN"),
        Joaat("INPUT_FRONTEND_LEFT"),
        Joaat("INPUT_FRONTEND_RIGHT"),
        Joaat("INPUT_FRONTEND_ACCEPT"),
        Joaat("INPUT_FRONTEND_CANCEL"),
        Joaat("INPUT_GAME_MENU_UP"),
        Joaat("INPUT_GAME_MENU_DOWN"),
        Joaat("INPUT_GAME_MENU_LEFT"),
        Joaat("INPUT_GAME_MENU_RIGHT"),
        Joaat("INPUT_GAME_MENU_ACCEPT"),
        Joaat("INPUT_GAME_MENU_CANCEL"),
        Joaat("INPUT_CELLPHONE_UP"),
        Joaat("INPUT_CELLPHONE_DOWN"),
        Joaat("INPUT_CELLPHONE_LEFT"),
        Joaat("INPUT_CELLPHONE_RIGHT"),
        Joaat("INPUT_CELLPHONE_SELECT"),
        Joaat("INPUT_CELLPHONE_CANCEL"),
        Joaat("INPUT_CELLPHONE_SCROLL_FORWARD"),
        Joaat("INPUT_CELLPHONE_SCROLL_BACKWARD"),
    };

    static constexpr uint32_t kPhoneCancelControls[] = {
        Joaat("INPUT_FRONTEND_CANCEL"),
        Joaat("INPUT_GAME_MENU_CANCEL"),
        Joaat("INPUT_CELLPHONE_CANCEL"),
    };

    static vise_gameui_api_v1 g_ui{};
    static bool      g_uiBound          = false;
    static bool      g_uiWarned         = false;
    static bool      g_tileWarned       = false;
    static bool      g_contactWarned    = false;
    static bool      g_iconAttempted    = false;
    static uint64_t  g_iconKey          = 0;
    static uint32_t  g_tileId           = 0;
    static uint32_t  g_contactId        = 0;
    static ULONGLONG g_nextBindTryMs    = 0;
    static ULONGLONG g_nextTileTryMs    = 0;
    static ULONGLONG g_nextContactTryMs = 0;

    static uint8_t   g_iconRgba[256 * 256 * 4] = {};
    static int       g_iconW            = 0;
    static int       g_iconH            = 0;
    static bool      g_iconHasPixels    = false;

    static bool      g_gdipStarted      = false;
    static ULONG_PTR g_gdipToken        = 0;
    static bool      g_gammaReady       = false;
    static uint8_t   g_srgbToLinear[256] = {};

    static uint8_t   g_canvasRgba[SCREEN_W * SCREEN_H * 4] = {};
    static uint64_t  g_splashTexKey     = 0;
    static uint64_t  g_mainTexKey       = 0;
    static bool      g_splashBuilt      = false;
    static int       g_splashLang       = -1; // 0 = en, 1 = zh

    // 3D Phone RenderTarget state
    static int32_t   g_rtId             = -1;
    static int32_t   g_rtWas            = -1;
    static EntityRef g_rtPhone          = {0, 0};
    static bool      g_rtLinked         = false;
    static int       g_rtDrawnFrames    = 0;

    // App state
    static bool      g_screenUp         = false;
    static bool      g_overlayClaimed   = false;
    static ULONGLONG g_screenAtMs       = 0;
    static ULONGLONG g_cancelGraceUntil = 0;
    static ULONGLONG g_lastDispatchMs   = 0;
    static int       g_level            = 2; // 1..5
    static int       g_reportedLevel    = 0; // 0 = none, 1..5 = last reported
    static int       g_focusRow         = 0; // 0 = level, 1 = report/cancel, 2 = radio
    static int       g_scannerOverride  = 0; // 0 = 自动, 1 = 开, -1 = 关

    // Dirty tracking for main screen re-rasterization
    static int       g_drawnFocusRow    = -1;
    static int       g_drawnLang        = -1; // 0 = en, 1 = zh
    static int       g_drawnLevel       = -1;
    static int       g_drawnReported    = -1;
    static int       g_drawnRadio       = 99;

    #define VPHONE_HAS(field) (vphone::g_ui.field != nullptr && vphone::g_ui.size >= offsetof(vise_gameui_api_v1, field) + sizeof(vphone::g_ui.field))

    static void EnsureGdipAndLut() {
        if (!g_gammaReady) {
            // Phone display decodes RT linearly; sRGB->linear LUT capped at 232 avoids HDR white blowout.
            for (int i = 0; i < 256; ++i) {
                double n = static_cast<double>(i) / 255.0;
                double lin = std::pow(n, 2.2) * 232.0;
                int v = static_cast<int>(lin + 0.5);
                if (v < 0) v = 0;
                if (v > 255) v = 255;
                g_srgbToLinear[i] = static_cast<uint8_t>(v);
            }
            g_gammaReady = true;
        }
        if (!g_gdipStarted) {
            Gdiplus::GdiplusStartupInput si{};
            if (Gdiplus::GdiplusStartup(&g_gdipToken, &si, nullptr) == Gdiplus::Ok) {
                g_gdipStarted = true;
            }
        }
    }

    static void ClearPendingNav() {
        g_phone_up_req.store(false, std::memory_order_release);
        g_phone_down_req.store(false, std::memory_order_release);
        g_phone_left_req.store(false, std::memory_order_release);
        g_phone_right_req.store(false, std::memory_order_release);
        g_phone_ok_req.store(false, std::memory_order_release);
        g_phone_back_req.store(false, std::memory_order_release);
    }

    static int CountActiveVirtualAnchors() {
        int n = 0;
        for (int i = 0; i < MAX_ANCHORS; ++i) {
            if (g_anchors[i].ref.Valid()) ++n;
        }
        return n;
    }

    static int GetActiveReportedStars() {
        if (g_cfg.dispatch_mode == 1) {
            if (CountActiveVirtualAnchors() <= 0) {
                g_reportedLevel = 0;
                return 0;
            }
            return (g_reportedLevel >= 1 && g_reportedLevel <= 5) ? g_reportedLevel : g_level;
        }
        EntityRef p = GetPlayerPed();
        int wl = p.Valid() ? GetPedWantedLevel(p) : 0;
        if (wl <= 0) {
            g_reportedLevel = 0;
            return 0;
        }
        return wl > 5 ? 5 : wl;
    }

    static void DisableControlsList(const uint32_t* ctrls, size_t count) {
        for (size_t i = 0; i < count; ++i) {
            DisableControlAction(0, ctrls[i], true);
        }
    }

    static uint32_t NativeGetMobilePhoneModel(const EntityRef& ped) {
        vh::nativeInit(N_GET_MOBILE_PHONE_MODEL);
        PushEntity(ped);
        uint64_t* r = vh::nativeCall();
        return r ? static_cast<uint32_t>(r[0]) : 0u;
    }

    static EntityRef NativeGetAttachedHand(uint64_t hash, const EntityRef& ped) {
        vh::nativeInit(hash);
        PushEntity(ped);
        uint64_t* r = vh::nativeCall();
        return r ? EntityRef{r[0], r[1]} : EntityRef{0, 0};
    }

    static EntityRef FindHeldPhoneEntity(const EntityRef& ped) {
        if (!ped.Valid()) return {0, 0};
        const uint32_t phoneModel = NativeGetMobilePhoneModel(ped);
        if (phoneModel == 0u) return {0, 0};
        const uint64_t hands[2] = { N_GET_ATTACHED_RIGHT, N_GET_ATTACHED_LEFT };
        for (int i = 0; i < 2; ++i) {
            EntityRef ent = NativeGetAttachedHand(hands[i], ped);
            if (ent.Valid() && DoesEntityExist(ent)) {
                const uint32_t m = static_cast<uint32_t>(GetEntityModel(ent));
                if (m == phoneModel) return ent;
            }
        }
        return {0, 0};
    }

    static int32_t NativeAllocRenderTarget(int w, int h) {
        vh::nativeInit(N_ALLOC_RENDER_TARGET);
        vh::nativePush64(static_cast<uint64_t>(w));
        vh::nativePush64(static_cast<uint64_t>(h));
        vh::nativePush64(28ULL);
        vh::nativePush64(0ULL);
        uint64_t* r = vh::nativeCall();
        return r ? static_cast<int32_t>(r[0]) : -1;
    }

    static void NativeFreeRenderTarget(int32_t rt) {
        vh::nativeInit(N_FREE_RENDER_TARGET);
        vh::nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(rt)));
        vh::nativeCall();
    }

    static int32_t NativeGetEntityRenderTargetId(const EntityRef& ent, int slot) {
        vh::nativeInit(N_GET_ENTITY_RT_ID);
        PushEntity(ent);
        vh::nativePush64(static_cast<uint64_t>(slot));
        uint64_t* r = vh::nativeCall();
        return r ? static_cast<int32_t>(r[0]) : -1;
    }

    static void NativeSetTextRenderId(int32_t rt) {
        vh::nativeInit(N_SET_TEXT_RENDER_ID);
        vh::nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(rt)));
        vh::nativeCall();
    }

    static void NativeUpdateEntityRenderTarget(const EntityRef& ent, int slot, int32_t rt) {
        vh::nativeInit(N_UPDATE_ENTITY_RT);
        PushEntity(ent);
        vh::nativePush64(static_cast<uint64_t>(slot));
        vh::nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(rt)));
        vh::nativeCall();
    }

    static void NativeDrawFullSprite(uint64_t texKey, uint32_t texHash, int alpha) {
        if (texKey == 0ULL || alpha <= 0) return;
        if (alpha > 255) alpha = 255;
        vh::nativeInit(N_DRAW_SPRITE_UV);
        vh::nativePush64(texKey);
        vh::nativePush64(texHash);
        PushFloat(0.5f);
        PushFloat(0.5f);
        PushFloat(1.0f);
        PushFloat(1.0f);
        PushFloat(0.0f);
        vh::nativePush64(255ULL);
        vh::nativePush64(255ULL);
        vh::nativePush64(255ULL);
        vh::nativePush64(static_cast<uint64_t>(alpha));
        PushFloat(0.0f);
        PushFloat(0.0f);
        PushFloat(1.0f);
        PushFloat(1.0f);
        vh::nativeCall();
    }

    static void DetachRenderTarget() {
        if (g_rtId >= 0) {
            if (g_rtLinked && g_rtPhone.Valid() && DoesEntityExist(g_rtPhone) && g_rtWas >= 0) {
                NativeUpdateEntityRenderTarget(g_rtPhone, 0, g_rtWas);
            }
            NativeFreeRenderTarget(g_rtId);
        }
        g_rtId = -1;
        g_rtWas = -1;
        g_rtPhone = {0, 0};
        g_rtLinked = false;
        g_rtDrawnFrames = 0;
    }

    static bool EnsureRenderTargetAttached(const EntityRef& ped) {
        if (g_rtId >= 0 && g_rtPhone.Valid() && DoesEntityExist(g_rtPhone)) {
            return true;
        }
        EntityRef phone = FindHeldPhoneEntity(ped);
        if (!phone.Valid()) return false;
        if (g_rtPhone.Valid() && phone != g_rtPhone) {
            DetachRenderTarget();
        }
        if (g_rtId < 0) {
            int32_t id = NativeAllocRenderTarget(SCREEN_W, SCREEN_H);
            if (id < 0) return false;
            g_rtId = id;
            g_rtPhone = phone;
            g_rtLinked = false;
            g_rtDrawnFrames = 0;
            g_rtWas = NativeGetEntityRenderTargetId(phone, 0);
        }
        return true;
    }

    // GDI+ vector drawing helpers
    static void AddRoundedRectPath(Gdiplus::GraphicsPath& path, float x, float y, float w, float h, float r) {
        const float maxR = (w < h ? w : h) * 0.5f;
        if (r > maxR) r = maxR;
        if (r < 1.0f) {
            path.AddRectangle(Gdiplus::RectF(x, y, w, h));
            return;
        }
        const float d = r * 2.0f;
        path.AddArc(x, y, d, d, 180.0f, 90.0f);
        path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
        path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
        path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
        path.CloseFigure();
    }

    static void FillRoundedRect(Gdiplus::Graphics& g, float x, float y, float w, float h, float r, const Gdiplus::Color& fill) {
        Gdiplus::GraphicsPath path;
        AddRoundedRectPath(path, x, y, w, h, r);
        Gdiplus::SolidBrush brush(fill);
        g.FillPath(&brush, &path);
    }

    static void StrokeRoundedRect(Gdiplus::Graphics& g, float x, float y, float w, float h, float r, const Gdiplus::Color& stroke, float width) {
        Gdiplus::GraphicsPath path;
        AddRoundedRectPath(path, x, y, w, h, r);
        Gdiplus::Pen pen(stroke, width);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        g.DrawPath(&pen, &path);
    }

    static void DrawChevron(Gdiplus::Graphics& g, float cx, float cy, float size, bool pointLeft, const Gdiplus::Color& col, float strokeW) {
        const float dir = pointLeft ? -1.0f : 1.0f;
        Gdiplus::PointF pts[3] = {
            Gdiplus::PointF(cx - dir * size * 0.35f, cy - size * 0.55f),
            Gdiplus::PointF(cx + dir * size * 0.35f, cy),
            Gdiplus::PointF(cx - dir * size * 0.35f, cy + size * 0.55f),
        };
        Gdiplus::Pen pen(col, strokeW);
        pen.SetStartCap(Gdiplus::LineCapRound);
        pen.SetEndCap(Gdiplus::LineCapRound);
        pen.SetLineJoin(Gdiplus::LineJoinRound);
        g.DrawLines(&pen, pts, 3);
    }

    static bool UploadBitmapToVise(Gdiplus::Bitmap& bmp, const char* texName, uint64_t* outKey) {
        if (!g_uiBound || !VPHONE_HAS(picture_rgba) || !outKey) return false;
        Gdiplus::Rect rc(0, 0, SCREEN_W, SCREEN_H);
        Gdiplus::BitmapData bd{};
        if (bmp.LockBits(&rc, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bd) != Gdiplus::Ok) {
            return false;
        }
        const uint8_t* srcBase = static_cast<const uint8_t*>(bd.Scan0);
        for (int y = 0; y < SCREEN_H; ++y) {
            const uint8_t* row = srcBase + y * bd.Stride;
            uint8_t* dst = g_canvasRgba + y * SCREEN_W * 4;
            for (int x = 0; x < SCREEN_W; ++x) {
                // PixelFormat32bppARGB in memory: B, G, R, A -> linear RGBA
                dst[x * 4 + 0] = g_srgbToLinear[row[x * 4 + 2]];
                dst[x * 4 + 1] = g_srgbToLinear[row[x * 4 + 1]];
                dst[x * 4 + 2] = g_srgbToLinear[row[x * 4 + 0]];
                dst[x * 4 + 3] = row[x * 4 + 3];
            }
        }
        bmp.UnlockBits(&bd);

        uint64_t key = 0;
        vise_status_t st = g_ui.picture_rgba(g_ui.ctx, texName, SCREEN_W, SCREEN_H, g_canvasRgba, sizeof(g_canvasRgba), &key);
        if (st == VISE_OK && key != 0ULL) {
            *outKey = key;
            return true;
        }
        return false;
    }

    static void BuildSplashTexture() {
        const bool isZh = IsUiChinese();
        const int wantLang = isZh ? 1 : 0;
        if ((g_splashBuilt && g_splashLang == wantLang) || !g_uiBound || !VPHONE_HAS(picture_rgba)) return;
        EnsureGdipAndLut();
        if (!g_gdipStarted) return;

        Gdiplus::Bitmap bmp(SCREEN_W, SCREEN_H, PixelFormat32bppARGB);
        if (bmp.GetLastStatus() != Gdiplus::Ok) return;
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);

        // Clean white background
        g.Clear(Gdiplus::Color(255, 250, 252, 255));

        const Gdiplus::Color brandBlue(255, BRAND_R, BRAND_G, BRAND_B);

        // Upper-center VCPD Logo (using loaded callVCPD_icon.png)
        const float logoSize = 236.0f;
        const float logoX = (static_cast<float>(SCREEN_W) - logoSize) * 0.5f;
        const float logoY = 300.0f;
        if (g_iconHasPixels && g_iconW > 0 && g_iconH > 0) {
            Gdiplus::Bitmap iconBmp(g_iconW, g_iconH, PixelFormat32bppARGB);
            Gdiplus::Rect irc(0, 0, g_iconW, g_iconH);
            Gdiplus::BitmapData ibd{};
            if (iconBmp.LockBits(&irc, Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB, &ibd) == Gdiplus::Ok) {
                uint8_t* dstBase = static_cast<uint8_t*>(ibd.Scan0);
                for (int y = 0; y < g_iconH; ++y) {
                    uint8_t* row = dstBase + y * ibd.Stride;
                    const uint8_t* src = g_iconRgba + y * g_iconW * 4;
                    for (int x = 0; x < g_iconW; ++x) {
                        row[x * 4 + 0] = src[x * 4 + 2];
                        row[x * 4 + 1] = src[x * 4 + 1];
                        row[x * 4 + 2] = src[x * 4 + 0];
                        row[x * 4 + 3] = src[x * 4 + 3];
                    }
                }
                iconBmp.UnlockBits(&ibd);
                Gdiplus::GraphicsPath clipPath;
                AddRoundedRectPath(clipPath, logoX, logoY, logoSize, logoSize, 46.0f);
                Gdiplus::GraphicsState st = g.Save();
                g.SetClip(&clipPath);
                g.DrawImage(&iconBmp, logoX, logoY, logoSize, logoSize);
                g.Restore(st);
            }
        } else {
            FillRoundedRect(g, logoX, logoY, logoSize, logoSize, 46.0f, brandBlue);
        }

        // Brand title "VCPD" and subtitle in icon blue
        Gdiplus::FontFamily ffYaHei(L"Microsoft YaHei UI");
        Gdiplus::FontFamily ffSegoe(L"Segoe UI");
        const Gdiplus::FontFamily* pFam = isZh
            ? (ffYaHei.IsAvailable() ? &ffYaHei : (ffSegoe.IsAvailable() ? &ffSegoe : Gdiplus::FontFamily::GenericSansSerif()))
            : (ffSegoe.IsAvailable() ? &ffSegoe : (ffYaHei.IsAvailable() ? &ffYaHei : Gdiplus::FontFamily::GenericSansSerif()));
        Gdiplus::Font titleFont(pFam, 82.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font subFont(pFam, 40.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::SolidBrush blueBrush(brandBlue);
        Gdiplus::StringFormat centerFmt;
        centerFmt.SetAlignment(Gdiplus::StringAlignmentCenter);
        centerFmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        g.DrawString(L"VCPD", -1, &titleFont, Gdiplus::RectF(0.0f, 580.0f, static_cast<float>(SCREEN_W), 104.0f), &centerFmt, &blueBrush);
        g.DrawString(isZh ? L"警务平台" : L"Police Portal", -1, &subFont, Gdiplus::RectF(0.0f, 692.0f, static_cast<float>(SCREEN_W), 62.0f), &centerFmt, &blueBrush);

        if (UploadBitmapToVise(bmp, kSplashTexName, &g_splashTexKey)) {
            g_splashBuilt = true;
            g_splashLang  = isZh ? 1 : 0;
        }
    }

    static void BuildMainTexture(int focusRow, int level, int reportedStars, int radioOv, bool isZh) {
        if (!g_uiBound || !VPHONE_HAS(picture_rgba)) return;
        EnsureGdipAndLut();
        if (!g_gdipStarted) return;

        Gdiplus::Bitmap bmp(SCREEN_W, SCREEN_H, PixelFormat32bppARGB);
        if (bmp.GetLastStatus() != Gdiplus::Ok) return;
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);

        // Palette
        const Gdiplus::Color colBg(255, 250, 252, 255);
        const Gdiplus::Color colCardBg(255, 236, 241, 249);
        const Gdiplus::Color colCardBorder(255, 206, 217, 235);
        const Gdiplus::Color colBrandBlue(255, BRAND_R, BRAND_G, BRAND_B);
        const Gdiplus::Color colFocusRing(255, 8, 46, 178);
        const Gdiplus::Color colSoftBlue(255, 224, 234, 255);
        const Gdiplus::Color colWhite(255, 255, 255, 255);
        const Gdiplus::Color colBlack(255, 20, 24, 34);
        const Gdiplus::Color colGrayLabel(255, 114, 124, 142);
        const Gdiplus::Color colRedBtn(255, 217, 42, 42);
        const Gdiplus::Color colRedRing(255, 165, 22, 22);
        const Gdiplus::Color colGrayBtn(255, 134, 142, 156);
        const Gdiplus::Color colGrayRing(255, 86, 94, 108);
        const Gdiplus::Color colCellBg(255, 239, 243, 250);
        const Gdiplus::Color colCellBorder(255, 204, 214, 232);

        g.Clear(colBg);

        Gdiplus::FontFamily ffYaHei(L"Microsoft YaHei UI");
        Gdiplus::FontFamily ffSegoe(L"Segoe UI");
        Gdiplus::FontFamily ffSym(L"Segoe UI Symbol");
        const Gdiplus::FontFamily* pFam = isZh
            ? (ffYaHei.IsAvailable() ? &ffYaHei : (ffSegoe.IsAvailable() ? &ffSegoe : Gdiplus::FontFamily::GenericSansSerif()))
            : (ffSegoe.IsAvailable() ? &ffSegoe : (ffYaHei.IsAvailable() ? &ffYaHei : Gdiplus::FontFamily::GenericSansSerif()));
        const Gdiplus::FontFamily* pStarFam = ffSym.IsAvailable()
            ? &ffSym
            : (ffYaHei.IsAvailable() ? &ffYaHei : pFam);

        Gdiplus::Font smallGrayFont(pFam, 29.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font footerHintFont(pFam, isZh ? 24.0f : 22.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font statusNoneFont(pFam, isZh ? 48.0f : 44.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font statusStarsFont(pStarFam, 74.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font statusSubFont(pFam, 34.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font levelFont(pFam, isZh ? 36.0f : 31.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font btnFont(pFam, 40.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font radioFont(pFam, isZh ? 34.0f : 32.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);

        Gdiplus::StringFormat centerFmt;
        centerFmt.SetAlignment(Gdiplus::StringAlignmentCenter);
        centerFmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);
        Gdiplus::StringFormat leftTopFmt;
        leftTopFmt.SetAlignment(Gdiplus::StringAlignmentNear);
        leftTopFmt.SetLineAlignment(Gdiplus::StringAlignmentNear);

        const float padX = 36.0f;
        const float fullW = static_cast<float>(SCREEN_W) - padX * 2.0f; // 618

        // --------------------------------------------------------------------
        // 1. Top Status Card (~half of screen height, non-selectable)
        // --------------------------------------------------------------------
        const float cardY = 48.0f;
        const float cardH = 548.0f;
        FillRoundedRect(g, padX, cardY, fullW, cardH, 34.0f, colCardBg);
        StrokeRoundedRect(g, padX, cardY, fullW, cardH, 34.0f, colCardBorder, 2.5f);

        Gdiplus::SolidBrush grayBrush(colGrayLabel);
        Gdiplus::SolidBrush blueBrush(colBrandBlue);
        Gdiplus::SolidBrush whiteBrush(colWhite);
        Gdiplus::SolidBrush blackBrush(colBlack);

        g.DrawString(isZh ? L"当前已上报警情:" : L"Active Report:", -1, &smallGrayFont,
                     Gdiplus::RectF(padX + 30.0f, cardY + 28.0f, fullW - 60.0f, 48.0f),
                     &leftTopFmt, &grayBrush);

        if (reportedStars <= 0) {
            g.DrawString(isZh ? L"暂无已上报警情" : L"No Active Report", -1, &statusNoneFont,
                         Gdiplus::RectF(padX + 20.0f, cardY + 220.0f, fullW - 40.0f, 120.0f),
                         &centerFmt, &blueBrush);
        } else {
            const int s = (reportedStars > 5) ? 5 : reportedStars;
            wchar_t starText[16] = {};
            for (int i = 0; i < s; ++i) starText[i] = L'★';
            starText[s] = L'\0';
            g.DrawString(starText, -1, &statusStarsFont,
                         Gdiplus::RectF(padX + 20.0f, cardY + 204.0f, fullW - 40.0f, 110.0f),
                         &centerFmt, &blueBrush);
            g.DrawString(isZh ? kLevelShortW[s - 1] : kLevelShortW_En[s - 1], -1, &statusSubFont,
                         Gdiplus::RectF(padX + 20.0f, cardY + 324.0f, fullW - 40.0f, 56.0f),
                         &centerFmt, &blueBrush);
        }

        // --------------------------------------------------------------------
        // 2. Row 0: Level Selector (3 cells, ~1 : 4 : 1)
        // --------------------------------------------------------------------
        const float rowH = 136.0f;
        const float rowGap = 28.0f;
        const float row0Y = cardY + cardH + 34.0f; // 630
        const float cellGap = 14.0f;
        const float sideW = 98.0f;
        const float midW = fullW - sideW * 2.0f - cellGap * 2.0f; // 394 -> 98:394:98 (~1:4:1)
        const float leftX = padX;
        const float midX  = leftX + sideW + cellGap;
        const float rightX = midX + midW + cellGap;
        const bool row0Sel = (focusRow == 0);

        const Gdiplus::Color arrowCellFill = row0Sel ? colSoftBlue : colCellBg;
        const Gdiplus::Color arrowCol      = row0Sel ? colBrandBlue : colGrayLabel;
        const Gdiplus::Color cellStroke    = row0Sel ? colBrandBlue : colCellBorder;
        const float cellStrokeW            = row0Sel ? 5.0f : 2.5f;

        FillRoundedRect(g, leftX, row0Y, sideW, rowH, 24.0f, arrowCellFill);
        StrokeRoundedRect(g, leftX, row0Y, sideW, rowH, 24.0f, cellStroke, cellStrokeW);
        DrawChevron(g, leftX + sideW * 0.5f, row0Y + rowH * 0.5f, 34.0f, true, arrowCol, 6.0f);

        FillRoundedRect(g, midX, row0Y, midW, rowH, 24.0f, colWhite);
        StrokeRoundedRect(g, midX, row0Y, midW, rowH, 24.0f, cellStroke, cellStrokeW);
        const int lvlIdx = (level >= 1 && level <= 5) ? (level - 1) : 1;
        g.DrawString(isZh ? kLevelLabelsW[lvlIdx] : kLevelLabelsW_En[lvlIdx], -1, &levelFont,
                     Gdiplus::RectF(midX + 10.0f, row0Y, midW - 20.0f, rowH),
                     &centerFmt, &blackBrush);

        FillRoundedRect(g, rightX, row0Y, sideW, rowH, 24.0f, arrowCellFill);
        StrokeRoundedRect(g, rightX, row0Y, sideW, rowH, 24.0f, cellStroke, cellStrokeW);
        DrawChevron(g, rightX + sideW * 0.5f, row0Y + rowH * 0.5f, 34.0f, false, arrowCol, 6.0f);

        // --------------------------------------------------------------------
        // 3. Row 1: Report / Cancel Action Button (full width)
        // --------------------------------------------------------------------
        const float row1Y = row0Y + rowH + rowGap; // 820
        const bool hasActive = (reportedStars > 0);
        const bool row1Sel   = (focusRow == 1);
        const Gdiplus::Color row1Fill = hasActive ? colRedBtn : colBrandBlue;
        FillRoundedRect(g, padX, row1Y, fullW, rowH, 26.0f, row1Fill);
        if (row1Sel) {
            StrokeRoundedRect(g, padX - 6.0f, row1Y - 6.0f, fullW + 12.0f, rowH + 12.0f, 32.0f,
                              hasActive ? colRedRing : colFocusRing, 5.5f);
        }
        g.DrawString(isZh ? (hasActive ? L"撤销上报" : L"立即上报")
                          : (hasActive ? L"Cancel Report" : L"Report Now"),
                     -1, &btnFont,
                     Gdiplus::RectF(padX + 16.0f, row1Y, fullW - 32.0f, rowH),
                     &centerFmt, &whiteBrush);

        // --------------------------------------------------------------------
        // 4. Row 2: Dispatch Radio Monitor Cycle Button (full width)
        //    auto -> white bg + blue text
        //    on   -> blue bg  + white text
        //    off  -> gray bg  + white text
        // --------------------------------------------------------------------
        const float row2Y = row1Y + rowH + rowGap; // 988
        const bool row2Sel = (focusRow == 2);
        Gdiplus::Color row2Fill = colWhite;
        Gdiplus::Color row2Text = colBrandBlue;
        Gdiplus::Color row2Border = colBrandBlue;
        const wchar_t* radioText = isZh ? L"调度电台监听：自动" : L"Dispatch Radio: Auto";
        if (radioOv > 0) {
            row2Fill = colBrandBlue;
            row2Text = colWhite;
            row2Border = colFocusRing;
            radioText = isZh ? L"调度电台监听：开" : L"Dispatch Radio: ON";
        } else if (radioOv < 0) {
            row2Fill = colGrayBtn;
            row2Text = colWhite;
            row2Border = colGrayRing;
            radioText = isZh ? L"调度电台监听：关" : L"Dispatch Radio: OFF";
        }
        FillRoundedRect(g, padX, row2Y, fullW, rowH, 26.0f, row2Fill);
        if (radioOv == 0) {
            StrokeRoundedRect(g, padX, row2Y, fullW, rowH, 26.0f, colBrandBlue, row2Sel ? 5.0f : 3.0f);
        }
        if (row2Sel) {
            StrokeRoundedRect(g, padX - 6.0f, row2Y - 6.0f, fullW + 12.0f, rowH + 12.0f, 32.0f, row2Border, 5.5f);
        }
        Gdiplus::SolidBrush row2TextBrush(row2Text);
        g.DrawString(radioText, -1, &radioFont,
                     Gdiplus::RectF(padX + 16.0f, row2Y, fullW - 32.0f, rowH),
                     &centerFmt, &row2TextBrush);

        // --------------------------------------------------------------------
        // 5. Bottom Control Hint (small gray centered text)
        // --------------------------------------------------------------------
        const float hintY = row2Y + rowH + 22.0f; // 1116
        g.DrawString(isZh ? L"↑↓←→选择 Enter确定 Backspace退出"
                          : L"Arrows: Select  Enter: OK  Backspace: Exit",
                     -1, &footerHintFont,
                     Gdiplus::RectF(16.0f, hintY, static_cast<float>(SCREEN_W) - 32.0f, 54.0f),
                     &centerFmt, &grayBrush);

        if (UploadBitmapToVise(bmp, kMainTexName, &g_mainTexKey)) {
            g_drawnFocusRow = focusRow;
            g_drawnLevel    = level;
            g_drawnReported = reportedStars;
            g_drawnRadio    = radioOv;
            g_drawnLang     = isZh ? 1 : 0;
        }
    }

    static bool TryBindViseGameUi(ULONGLONG now) {
        if (g_uiBound) return true;
        if (now < g_nextBindTryMs) return false;
        g_nextBindTryMs = now + 2000;

        HMODULE hCore = GetModuleHandleA("vise_core.dll");
        if (!hCore) {
            if (!g_uiWarned) {
                g_uiWarned = true;
                Log("callVCPD [phone]: vise_core.dll not loaded; native phone UI idle (legacy hotkey still available)");
            }
            return false;
        }
        auto fn = reinterpret_cast<GetGameUiApiFn>(reinterpret_cast<void*>(GetProcAddress(hCore, "vise_core_get_gameui_api")));
        if (!fn) {
            if (!g_uiWarned) {
                g_uiWarned = true;
                Log("callVCPD [phone]: vise_core_get_gameui_api export missing");
            }
            return false;
        }

        vise_gameui_api_v1 api{};
        if (!fn(&api, static_cast<uint32_t>(sizeof(api))) || !api.available || !api.ctx) {
            return false;
        }
        g_ui = api;
        g_uiBound = true;
        const char* stText = "(unknown)";
        if (g_ui.status) {
            g_ui.status(g_ui.ctx, &stText);
        }
        Log("callVCPD [phone]: bound VISE GameUI API v%u (size=%u) status=%s",
            g_ui.version, g_ui.size, stText ? stText : "?");
        return true;
    }

    static bool LoadIconPngRgba(const char* iconCfg, uint8_t* outBuf, int maxDim, int* outW, int* outH) {
        if (!iconCfg || !iconCfg[0] || !outBuf || !outW || !outH) return false;
        char fullPath[MAX_PATH] = {};
        if ((std::strchr(iconCfg, ':') != nullptr) || (iconCfg[0] == '\\' && iconCfg[1] == '\\')) {
            std::snprintf(fullPath, sizeof(fullPath), "%s", iconCfg);
        } else if (g_config_path[0]) {
            std::snprintf(fullPath, sizeof(fullPath), "%s", g_config_path);
            char* slash = std::strrchr(fullPath, '\\');
            if (slash) {
                std::snprintf(slash + 1, sizeof(fullPath) - static_cast<size_t>((slash + 1) - fullPath), "%s", iconCfg);
            } else {
                std::snprintf(fullPath, sizeof(fullPath), "%s", iconCfg);
            }
        } else {
            std::snprintf(fullPath, sizeof(fullPath), "%s", iconCfg);
        }

        wchar_t wpath[MAX_PATH] = {};
        if (MultiByteToWideChar(CP_UTF8, 0, fullPath, -1, wpath, MAX_PATH) <= 0) {
            MultiByteToWideChar(CP_ACP, 0, fullPath, -1, wpath, MAX_PATH);
        }
        if (wpath[0] == L'\0') return false;

        EnsureGdipAndLut();
        if (!g_gdipStarted) return false;

        bool ok = false;
        {
            Gdiplus::Bitmap src(wpath);
            if (src.GetLastStatus() == Gdiplus::Ok) {
                int sw = static_cast<int>(src.GetWidth());
                int sh = static_cast<int>(src.GetHeight());
                if (sw > 0 && sh > 0) {
                    Gdiplus::Bitmap* target = &src;
                    Gdiplus::Bitmap* scaled = nullptr;
                    int tw = sw, th = sh;
                    if (sw > maxDim || sh > maxDim) {
                        tw = 128;
                        th = 128;
                        scaled = new Gdiplus::Bitmap(tw, th, PixelFormat32bppARGB);
                        if (scaled && scaled->GetLastStatus() == Gdiplus::Ok) {
                            Gdiplus::Graphics g(scaled);
                            g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);
                            g.Clear(Gdiplus::Color(0, 0, 0, 0));
                            g.DrawImage(&src, 0, 0, tw, th);
                            target = scaled;
                        } else {
                            delete scaled;
                            scaled = nullptr;
                            tw = 0;
                            th = 0;
                        }
                    }
                    if (tw > 0 && th > 0 && tw <= maxDim && th <= maxDim) {
                        Gdiplus::Rect rc(0, 0, tw, th);
                        Gdiplus::BitmapData bd{};
                        if (target->LockBits(&rc, Gdiplus::ImageLockModeRead, PixelFormat32bppARGB, &bd) == Gdiplus::Ok) {
                            const uint8_t* srcBase = static_cast<const uint8_t*>(bd.Scan0);
                            for (int y = 0; y < th; ++y) {
                                const uint8_t* row = srcBase + y * bd.Stride;
                                uint8_t* dst = outBuf + y * tw * 4;
                                for (int x = 0; x < tw; ++x) {
                                    dst[x * 4 + 0] = row[x * 4 + 2];
                                    dst[x * 4 + 1] = row[x * 4 + 1];
                                    dst[x * 4 + 2] = row[x * 4 + 0];
                                    dst[x * 4 + 3] = row[x * 4 + 3];
                                }
                            }
                            target->UnlockBits(&bd);
                            *outW = tw;
                            *outH = th;
                            ok = true;
                        }
                    }
                    delete scaled;
                }
            }
        }
        return ok;
    }

    static void EnsureIconLoaded() {
        if (g_iconAttempted || !g_uiBound) return;
        g_iconAttempted = true;
        if (!VPHONE_HAS(picture_rgba)) return;
        int w = 0, h = 0;
        bool fromFile = LoadIconPngRgba(g_cfg.icon_png, g_iconRgba, 256, &w, &h);
        if (!fromFile) {
            w = 128;
            h = 128;
            for (int i = 0; i < w * h; ++i) {
                g_iconRgba[i * 4 + 0] = BRAND_R;
                g_iconRgba[i * 4 + 1] = BRAND_G;
                g_iconRgba[i * 4 + 2] = BRAND_B;
                g_iconRgba[i * 4 + 3] = 255;
            }
            Log("callVCPD [phone]: external icon '%s' not loaded; using 128x128 brand-blue fallback", g_cfg.icon_png);
        }
        g_iconW = w;
        g_iconH = h;
        g_iconHasPixels = true;

        uint64_t key = 0;
        const size_t bytes = static_cast<size_t>(w) * static_cast<size_t>(h) * 4u;
        vise_status_t st = g_ui.picture_rgba(g_ui.ctx, "callvcpd_badge", static_cast<uint32_t>(w), static_cast<uint32_t>(h), g_iconRgba, bytes, &key);
        if (st == VISE_OK && key != 0) {
            g_iconKey = key;
            Log("callVCPD [phone]: registered %dx%d icon (%s, key=0x%016llX)",
                w, h, fromFile ? g_cfg.icon_png : "fallback", (unsigned long long)key);
        } else {
            Log("callVCPD [phone]: picture_rgba returned %d (key=0x%016llX)", static_cast<int>(st), (unsigned long long)key);
        }
    }

    static void DispatchFromPhone(int level, const char* source, ULONGLONG now) {
        if ((now - g_lastDispatchMs) < 1500) {
            Log("callVCPD [phone:%s]: dispatch debounced", source);
            return;
        }
        EntityRef player = GetPlayerPed();
        if (!player.Valid() || IsEntityDead(player)) {
            return;
        }
        g_lastDispatchMs = now;
        g_reportedLevel = (level >= 1 && level <= 5) ? level : 2;
        Log("callVCPD [phone:%s]: dispatch %d stars (dispatch_mode=%d)", source, level, g_cfg.dispatch_mode);
        if (g_cfg.dispatch_mode == 1) {
            DispatchVirtualAnchorBlueCircle(player, level);
        } else {
            DispatchLegacyPlayerWanted(player, level);
        }
    }

    static void CloseAppScreen(ULONGLONG now, bool graceCancel, const char* reason) {
        if (!g_screenUp) return;
        g_screenUp = false;
        g_phone_app_open.store(false, std::memory_order_release);
        DetachRenderTarget();
        if (g_overlayClaimed && g_uiBound && VPHONE_HAS(phone_overlay_set)) {
            g_ui.phone_overlay_set(g_ui.ctx, OVERLAY_TOKEN, 0, nullptr);
            g_overlayClaimed = false;
        }
        ClearPendingNav();
        if (graceCancel) {
            g_cancelGraceUntil = now + 220;
        }
        Log("callVCPD [phone]: VCPD app closed (%s)", reason ? reason : "?");
    }

    static void Tick(ULONGLONG now) {
        if (g_cfg.ui_mode != 1 && g_cfg.ui_mode != 2) return;
        if (!TryBindViseGameUi(now)) return;
        EnsureIconLoaded();
        void* ctx = g_ui.ctx;

        // Mode 2: Native Contacts entry ("VCPD 911") for 1-click dispatch
        if (g_cfg.ui_mode == 2) {
            if (!VPHONE_HAS(phone_contact_add) || !VPHONE_HAS(phone_contact_poll)) return;
            if (g_contactId == 0 && now >= g_nextContactTryMs) {
                g_nextContactTryMs = now + 5000;
                uint32_t cid = 0;
                vise_status_t st = g_ui.phone_contact_add(ctx, 0, "VCPD 911", "Emergency dispatch", g_iconKey, &cid);
                if (cid != 0) {
                    g_contactId = cid;
                    Log("callVCPD [phone]: added contact 'VCPD 911' (id=0x%08X st=%d)", cid, static_cast<int>(st));
                } else if (!g_contactWarned) {
                    g_contactWarned = true;
                    Log("callVCPD [phone]: contact not added yet (st=%d)", static_cast<int>(st));
                }
            }
            if (g_contactId != 0) {
                uint32_t calledId = 0;
                if (g_ui.phone_contact_poll(ctx, g_contactId, &calledId) == VISE_OK && calledId != 0) {
                    DispatchFromPhone(g_level, "contact", now);
                }
            }
            return;
        }

        // Mode 1: Independent non-clone "VCPD" phone app drawn onto the held 3D phone RT
        if (!VPHONE_HAS(phone_app_add) || !VPHONE_HAS(phone_app_poll) || !VPHONE_HAS(phone_screen_state)) {
            return;
        }

        if (g_tileId == 0) {
            if (now < g_nextTileTryMs) return;
            g_nextTileTryMs = now + 5000;
            uint32_t tid = 0;
            vise_status_t st = g_ui.phone_app_add(ctx, "callvcpd", "VCPD", g_iconKey, &tid);
            if (tid != 0) {
                g_tileId = tid;
                Log("callVCPD [phone]: added standalone tile 'VCPD' (id=0x%08X st=%d)", tid, static_cast<int>(st));
            } else if (!g_tileWarned) {
                g_tileWarned = true;
                Log("callVCPD [phone]: home tile not added yet (st=%d)", static_cast<int>(st));
            }
            return;
        }

        if (now < g_cancelGraceUntil) {
            DisableControlsList(kPhoneCancelControls, sizeof(kPhoneCancelControls) / sizeof(kPhoneCancelControls[0]));
        }

        uint32_t openedId = 0;
        if (g_ui.phone_app_poll(ctx, g_tileId, &openedId) == VISE_OK && openedId != 0 && !g_screenUp) {
            RefreshGameLanguage(now, true);
            g_screenUp = true;
            g_phone_app_open.store(true, std::memory_order_release);
            g_screenAtMs = now;
            g_focusRow = 0;
            g_drawnFocusRow = -1;
            ClearPendingNav();
            if (VPHONE_HAS(phone_overlay_set)) {
                g_overlayClaimed = (g_ui.phone_overlay_set(ctx, OVERLAY_TOKEN, 1, "VCPD") == VISE_OK);
            }
            BuildSplashTexture();
            Log("callVCPD [phone]: standalone 3D VCPD app opened (level=%d lang=%s)",
                g_level, IsUiChinese() ? "zh" : "en");
        }

        if (!g_screenUp) {
            if (g_rtId >= 0) DetachRenderTarget();
            return;
        }

        int32_t openFlag = 0;
        if (VPHONE_HAS(phone_is_open)) {
            g_ui.phone_is_open(ctx, &openFlag);
        }
        vise_gameui_phone_state_v1 pst{};
        pst.size = static_cast<uint32_t>(sizeof(pst));
        bool haveState = (g_ui.phone_screen_state(ctx, &pst) == VISE_OK);
        bool phoneOpen = (openFlag != 0) || (haveState && pst.home_active != 0);

        // Consume navigation requests
        const bool upReq    = g_phone_up_req.exchange(false, std::memory_order_acq_rel);
        const bool downReq  = g_phone_down_req.exchange(false, std::memory_order_acq_rel);
        const bool leftReq  = g_phone_left_req.exchange(false, std::memory_order_acq_rel);
        const bool rightReq = g_phone_right_req.exchange(false, std::memory_order_acq_rel);
        const bool okReq    = g_phone_ok_req.exchange(false, std::memory_order_acq_rel);
        const bool backReq  = g_phone_back_req.exchange(false, std::memory_order_acq_rel);

        EntityRef player = GetPlayerPed();
        if (!phoneOpen || !player.Valid() || IsEntityDead(player)) {
            CloseAppScreen(now, false, "phone_closed");
            return;
        }

        // Suppress stock home-grid navigation/sounds/cancel while our 3D screen is active
        DisableControlsList(kPhoneNavControls, sizeof(kPhoneNavControls) / sizeof(kPhoneNavControls[0]));

        const ULONGLONG elapsed = now - g_screenAtMs;
        if (elapsed > 200 && backReq) {
            CloseAppScreen(now, true, "back");
            return;
        }

        const bool inSplash = (elapsed < SPLASH_TOTAL_MS);
        int reportedStars = GetActiveReportedStars();

        if (!inSplash) {
            if (upReq) {
                g_focusRow = (g_focusRow + 2) % 3;
            } else if (downReq) {
                g_focusRow = (g_focusRow + 1) % 3;
            }

            if (g_focusRow == 0) {
                if (leftReq) {
                    g_level = (g_level == 1) ? 5 : (g_level - 1);
                    g_sel = g_level - 1;
                } else if (rightReq || okReq) {
                    g_level = (g_level % 5) + 1;
                    g_sel = g_level - 1;
                }
            } else if (g_focusRow == 1) {
                if (okReq) {
                    if (reportedStars > 0) {
                        CancelAllAlertsAndAnchors(now);
                        g_reportedLevel = 0;
                        reportedStars = 0;
                        Log("callVCPD [phone]: cancelled active alerts");
                    } else {
                        DispatchFromPhone(g_level, "app", now);
                        reportedStars = GetActiveReportedStars();
                    }
                }
            } else if (g_focusRow == 2) {
                if (okReq || rightReq) {
                    if (g_scannerOverride == 0) g_scannerOverride = 1;
                    else if (g_scannerOverride > 0) g_scannerOverride = -1;
                    else g_scannerOverride = 0;
                    g_cfg.scanner_radio_mode = g_scannerOverride;
                    SaveScannerRadioMode(g_scannerOverride);
                    g_scanner.SetManualOverride(g_scannerOverride);
                    MaintainBlueCircleScanner(now);
                    Log("callVCPD [phone]: dispatch radio override -> %d (saved to ini)", g_scannerOverride);
                } else if (leftReq) {
                    if (g_scannerOverride == 0) g_scannerOverride = -1;
                    else if (g_scannerOverride < 0) g_scannerOverride = 1;
                    else g_scannerOverride = 0;
                    g_cfg.scanner_radio_mode = g_scannerOverride;
                    SaveScannerRadioMode(g_scannerOverride);
                    g_scanner.SetManualOverride(g_scannerOverride);
                    MaintainBlueCircleScanner(now);
                    Log("callVCPD [phone]: dispatch radio override -> %d (saved to ini)", g_scannerOverride);
                }
            }
        }

        // Re-rasterize main screen ONLY when visual state changes
        const bool isZh = IsUiChinese();
        const int curLang = isZh ? 1 : 0;
        if (g_mainTexKey == 0ULL ||
            g_drawnFocusRow != g_focusRow ||
            g_drawnLevel    != g_level ||
            g_drawnReported != reportedStars ||
            g_drawnRadio    != g_scannerOverride ||
            g_drawnLang     != curLang) {
            BuildMainTexture(g_focusRow, g_level, reportedStars, g_scannerOverride, isZh);
        }
        if (!g_splashBuilt || g_splashLang != curLang) {
            BuildSplashTexture();
        }

        // Render onto the 3D held phone entity's RenderTarget
        if (!EnsureRenderTargetAttached(player)) {
            return;
        }

        NativeSetTextRenderId(g_rtId);
        if (elapsed < SPLASH_HOLD_MS) {
            NativeDrawFullSprite(g_splashTexKey, kSplashTexHash, 255);
        } else if (elapsed < SPLASH_TOTAL_MS) {
            const float p = static_cast<float>(elapsed - SPLASH_HOLD_MS) / static_cast<float>(SPLASH_FADE_MS);
            int splashAlpha = static_cast<int>((1.0f - p) * 255.0f + 0.5f);
            if (splashAlpha < 0) splashAlpha = 0;
            if (splashAlpha > 255) splashAlpha = 255;
            NativeDrawFullSprite(g_mainTexKey, kMainTexHash, 255);
            NativeDrawFullSprite(g_splashTexKey, kSplashTexHash, splashAlpha);
        } else {
            NativeDrawFullSprite(g_mainTexKey, kMainTexHash, 255);
        }
        NativeSetTextRenderId(0);

        ++g_rtDrawnFrames;
        if (!g_rtLinked && g_rtDrawnFrames >= RT_WARM_FRAMES) {
            NativeUpdateEntityRenderTarget(g_rtPhone, 0, g_rtId);
            g_rtLinked = true;
        }
    }

    static std::atomic<bool> g_shutdownOnce{false};

    static void Shutdown() {
        if (g_shutdownOnce.exchange(true, std::memory_order_acq_rel)) return;
        layered_ui::Hide();
        CloseAppScreen(GetTickCount64(), false, "shutdown");
        if (g_uiBound) {
            void* ctx = g_ui.ctx;
            g_scanner.SetManualOverride(0);
            if (g_splashTexKey != 0ULL && VPHONE_HAS(picture_release)) {
                g_ui.picture_release(ctx, g_splashTexKey);
                g_splashTexKey = 0ULL;
            }
            if (g_mainTexKey != 0ULL && VPHONE_HAS(picture_release)) {
                g_ui.picture_release(ctx, g_mainTexKey);
                g_mainTexKey = 0ULL;
            }
            g_splashBuilt = false;
            if (g_tileId != 0 && VPHONE_HAS(phone_app_remove)) {
                g_ui.phone_app_remove(ctx, g_tileId);
                g_tileId = 0;
            }
            if (g_contactId != 0 && VPHONE_HAS(phone_contact_remove)) {
                g_ui.phone_contact_remove(ctx, g_contactId);
                g_contactId = 0;
            }
            g_uiBound = false;
        }
        if (g_gdipStarted) {
            Gdiplus::GdiplusShutdown(g_gdipToken);
            g_gdipToken = 0;
            g_gdipStarted = false;
        }
        Log("callVCPD [phone]: shut down cleanly");
    }

    #undef VPHONE_HAS
}

static void OnUnloadCallback() {
    // Only signal the script fiber to exit; vphone::Shutdown() invokes GTA VI natives and must run on ScriptMain.
    g_stopRequested.store(true, std::memory_order_release);
}

// ============================================================================
// Main Script Fiber
// ============================================================================
static void ScriptMain() {
    LoadConfig();
    g_sel = g_cfg.initial_level - 1;
    vphone::g_level = g_cfg.initial_level;
    InitEnginePointers();
    vphone::g_scannerOverride = g_cfg.scanner_radio_mode;
    g_scanner.SetManualOverride(g_cfg.scanner_radio_mode);
    if (g_cfg.ui_mode == 3) {
        layered_ui::Start();
    }

    ULONGLONG start = GetTickCount64();
    g_ready_tick = start + static_cast<ULONGLONG>(g_cfg.startup_delay_ms);
    ULONGLONG lastMaintainMs = 0;
    ULONGLONG lastScannerMs  = 0;

    while (!g_stopRequested.load(std::memory_order_acquire)) {
        if (!g_cfg.enabled) {
            vh::scriptWait(500);
            continue;
        }
        vh::scriptWait(0);
        ULONGLONG now = GetTickCount64();
        if (now < g_ready_tick) continue;

        bool menuOpen = g_menu_open.load(std::memory_order_acquire);

        // Keep post-close input drain running every frame until closing key is released + grace tail finishes
        if (!menuOpen && g_drain_active.load(std::memory_order_acquire)) {
            TickInputDrain(now);
        }

        if (!menuOpen && (now - lastScannerMs) >= 150) {
            lastScannerMs = now;
            fast_mem::BeginTick(static_cast<DWORD>(now));
            MaintainBlueCircleScanner(now);
        }

        if (!menuOpen && (now - lastMaintainMs) >= 1000) {
            lastMaintainMs = now;
            RefreshGameLanguage(now);
            MaintainVirtualAnchors(now);
        }

        if (!menuOpen && (g_cfg.ui_mode == 1 || g_cfg.ui_mode == 2)) {
            vphone::Tick(now);
        }

        if (g_cfg.ui_mode == 3 && !menuOpen && !g_drain_active.load(std::memory_order_acquire) &&
            g_open_req.load(std::memory_order_acquire) && now > g_ready_tick + 1500) {
            g_open_req.store(false, std::memory_order_release);
            g_up_req.store(false, std::memory_order_release);
            g_down_req.store(false, std::memory_order_release);
            g_ok_req.store(false, std::memory_order_release);
            g_cancel_req.store(false, std::memory_order_release);
            RefreshGameLanguage(now, true);
            g_menu_open.store(true, std::memory_order_release);
            menuOpen = true;
            FreezeWorld(true);
            ApplyInputBlockFrame();
            Log("callVCPD: overlay opened (world frozen, dual-layer input blocked)");
        }

        if (menuOpen) {
            ApplyInputBlockFrame();
            if (g_up_req.exchange(false, std::memory_order_acq_rel))   { g_sel = (g_sel + 4) % 5; }
            if (g_down_req.exchange(false, std::memory_order_acq_rel)) { g_sel = (g_sel + 1) % 5; }

            if (g_cancel_req.exchange(false, std::memory_order_acq_rel)) {
                g_up_req.store(false, std::memory_order_release);
                g_down_req.store(false, std::memory_order_release);
                g_ok_req.store(false, std::memory_order_release);
                g_menu_open.store(false, std::memory_order_release);
                layered_ui::Hide();
                StartInputDrain(now);
                FreezeWorld(false);
                Log("callVCPD: overlay closed (cancel, draining release + %dms grace)", g_cfg.close_block_grace_ms);
                continue;
            }
            if (g_ok_req.exchange(false, std::memory_order_acq_rel)) {
                g_up_req.store(false, std::memory_order_release);
                g_down_req.store(false, std::memory_order_release);
                g_cancel_req.store(false, std::memory_order_release);
                g_menu_open.store(false, std::memory_order_release);
                layered_ui::Hide();
                StartInputDrain(now);
                FreezeWorld(false);
                // Drain confirm key (A/Enter) BEFORE spawnPed so it cannot leak during multi-frame streaming
                DrainBeforeBlockingCall(900);
                EntityRef player = GetPlayerPed();
                if (player.Valid() && !IsEntityDead(player)) {
                    int lvl = g_sel + 1;
                    Log("callVCPD: overlay confirm %d stars (dispatch_mode=%d)", lvl, g_cfg.dispatch_mode);
                    if (g_cfg.dispatch_mode == 1) {
                        DispatchVirtualAnchorBlueCircle(player, lvl);
                    } else {
                        DispatchLegacyPlayerWanted(player, lvl);
                    }
                }
                continue;
            }
            layered_ui::PublishLegacy(true, g_sel, IsUiChinese());
        }
        g_up_req.store(false, std::memory_order_release);
        g_down_req.store(false, std::memory_order_release);
        g_ok_req.store(false, std::memory_order_release);
        g_cancel_req.store(false, std::memory_order_release);
    }

    if (g_menu_open.load(std::memory_order_acquire) || g_drain_active.load(std::memory_order_acquire)) {
        g_menu_open.store(false, std::memory_order_release);
        g_drain_active.store(false, std::memory_order_release);
        FreezeWorld(false);
    }
    vphone::Shutdown();
    layered_ui::Stop();
    ShutdownAmbientScanner2D(true);
    g_scanner.Shutdown(CountActiveLawIncidents() > 0);
    CleanupAllVirtualAnchors();
}

// ============================================================================
// DLL Entry Point
// ============================================================================
static HANDLE g_mutex = nullptr;
static bool   g_owner = false;

BOOL WINAPI DllMain(HMODULE module, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(module);
        g_mutex = CreateMutexA(nullptr, FALSE, "Local\\callVCPD_Instance_1");
        if (g_mutex && GetLastError() == ERROR_ALREADY_EXISTS) return TRUE;
        if (!vh::Init()) return TRUE;

        g_owner = true;
        vh::scriptRegister(module, ScriptMain);
        vh::keyboardHandlerRegister(OnKey);
        if (vh::unloadHandlerRegister) {
            vh::unloadHandlerRegister(module, OnUnloadCallback);
        }
        Log("callVCPD 5.6 loaded");
    } else if (reason == DLL_PROCESS_DETACH) {
        g_stopRequested.store(true, std::memory_order_release);
        if (g_owner) {
            if (vh::keyboardHandlerUnregister) vh::keyboardHandlerUnregister(OnKey);
            if (vh::scriptUnregister) vh::scriptUnregister(module);
            g_owner = false;
        }
        ShutdownAmbientScanner2D(false);
        g_scanner.Shutdown(false);
        if (g_mutex) {
            CloseHandle(g_mutex);
            g_mutex = nullptr;
        }
        AcquireSRWLockExclusive(&g_logLock);
        if (g_logFile) {
            std::fclose(g_logFile);
            g_logFile = nullptr;
        }
        ReleaseSRWLockExclusive(&g_logLock);
    }
    return TRUE;
}
