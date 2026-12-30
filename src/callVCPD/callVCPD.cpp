// ============================================================================
// callVCPD.cpp (v7.0) — GTA VI v1.0.2.1 (PE TimeDateStamp 1794606036)
//   - Unified 911 Emergency Dispatch 3D-phone app ("紧急呼叫" / "911")
//     rendered via GDI+ onto the held 3D phone RenderTarget (App mode only).
//   - Dispatch architecture:
//       * Police: native v5.6 unknown-suspect crime report on stealth anchor
//       * Fire: 4-seat fire engine response (150-230m road spawn, fixed call
//         location, on-scene suppression & departure, auto-reset phone button)
//       * Medical: native _CREATE_INCIDENT_WITH_PED with dead stealth anchor
//         directly at the player's feet
//     with natural-departure & cancel support.
//   - 2D dispatch scanner radio includes Police (type=1), Fire (type=2), and
//     Medical (type=3) incidents, plus active 911 dispatches.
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
#include <cmath>
#include <cstddef>
#include <climits>
#include <atomic>
#include <vise.h>
#include <vise/game_ui.hpp>
#include "../common/BlueCircleScanner.h"
#include "../common/GameLanguage.h"
#include "../common/PeoSettingsCoord.h"
#include "../common/SafeEntityRelease.h"

// ============================================================================
// Basic Types
// ============================================================================
struct EntityRef {
    uint64_t lo = 0;
    uint64_t hi = 0;
    bool Valid() const { return (lo | hi) != 0; }
    bool operator==(const EntityRef& o) const { return lo == o.lo && hi == o.hi; }
    bool operator!=(const EntityRef& o) const { return !(*this == o); }
};

struct Vec3 { float x = 0.0f, y = 0.0f, z = 0.0f; };

struct VehSpatialEntry {
    uintptr_t nodePtr;
    float     distSq;
    uint32_t  pad;
};
static_assert(sizeof(VehSpatialEntry) == 16, "VehSpatialEntry size mismatch");

// ============================================================================
// ViceHook Dynamic Exports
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
    using NativeInitFn     = void (*)(uint64_t);
    using NativePush64Fn   = void (*)(uint64_t);
    using NativeCallFn     = uint64_t* (*)();
    using GetGameBaseFn    = uintptr_t (*)();
    using LogLineFn        = void (*)(const char* text);
    using SpawnPedFn       = int (*)(uint64_t modelKey, const float* pos4, float heading, EntityRef* outPed);
    using SpawnVehicleFn   = int (*)(uint64_t modelKey, const float* pos4, float heading, EntityRef* outVeh);
    using UnloadHandlerFn  = void (*)();
    using UnloadRegFn      = void (*)(HMODULE, UnloadHandlerFn);

    static ScriptRegisterFn scriptRegister            = nullptr;
    static ScriptUnregFn    scriptUnregister          = nullptr;
    static ScriptWaitFn     scriptWait                = nullptr;
    static KeyRegFn         keyboardHandlerRegister   = nullptr;
    static KeyUnregFn       keyboardHandlerUnregister = nullptr;
    static NativeInitFn     nativeInit                = nullptr;
    static NativePush64Fn   nativePush64              = nullptr;
    static NativeCallFn     nativeCall                = nullptr;
    static GetGameBaseFn    getGameBase               = nullptr;
    static LogLineFn        logLine                   = nullptr;
    static SpawnPedFn       spawnPed                  = nullptr;
    static SpawnVehicleFn   spawnVehicle              = nullptr;
    static UnloadRegFn      unloadHandlerRegister     = nullptr;

    static bool Init() {
        HMODULE h = GetModuleHandleA("ViceHook.dll");
        if (!h) return false;
        scriptRegister            = reinterpret_cast<ScriptRegisterFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptRegister")));
        scriptUnregister          = reinterpret_cast<ScriptUnregFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptUnregister")));
        scriptWait                = reinterpret_cast<ScriptWaitFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptWait")));
        keyboardHandlerRegister   = reinterpret_cast<KeyRegFn>(reinterpret_cast<void*>(GetProcAddress(h, "keyboardHandlerRegister")));
        keyboardHandlerUnregister = reinterpret_cast<KeyUnregFn>(reinterpret_cast<void*>(GetProcAddress(h, "keyboardHandlerUnregister")));
        nativeInit                = reinterpret_cast<NativeInitFn>(reinterpret_cast<void*>(GetProcAddress(h, "nativeInit")));
        nativePush64              = reinterpret_cast<NativePush64Fn>(reinterpret_cast<void*>(GetProcAddress(h, "nativePush64")));
        nativeCall                = reinterpret_cast<NativeCallFn>(reinterpret_cast<void*>(GetProcAddress(h, "nativeCall")));
        getGameBase               = reinterpret_cast<GetGameBaseFn>(reinterpret_cast<void*>(GetProcAddress(h, "getGameBase")));
        logLine                   = reinterpret_cast<LogLineFn>(reinterpret_cast<void*>(GetProcAddress(h, "logLine")));
        spawnPed                  = reinterpret_cast<SpawnPedFn>(reinterpret_cast<void*>(GetProcAddress(h, "spawnPed")));
        spawnVehicle              = reinterpret_cast<SpawnVehicleFn>(reinterpret_cast<void*>(GetProcAddress(h, "spawnVehicle")));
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
static constexpr uintptr_t RVA_LAW_INCIDENT_POOL   = 0x0A02CEB8; // CIncident pool (type at +0x2B58: 1=Law, 2=Fire, 3=Injury)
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
static constexpr uintptr_t RVA_ATTACH_PED_C4A        = 0x05D0E400;
static constexpr uintptr_t RVA_ATTACH_PED_C40        = 0x05DC3530;
static constexpr uintptr_t RVA_GET_PED_INCIDENT      = 0x00E4F330;
static constexpr uintptr_t RVA_RAISE_WANTED          = 0x02367480;
static constexpr uintptr_t RVA_CLEAR_WANTED          = 0x02367780;
static constexpr uintptr_t RVA_WANTED_THRESHOLD      = 0x009B1520;
static constexpr uintptr_t RVA_CRIME_DESC_HASH       = 0x00886630;
static constexpr uintptr_t RVA_CRIME_REPORT_INIT     = 0x05834D60;
static constexpr uintptr_t RVA_CRIME_REPORT_SETUP    = 0x05750F80;
static constexpr uintptr_t RVA_CONVERT_POS           = 0x04DC3790;
static constexpr uintptr_t RVA_CRIME_REPORT_FIN      = 0x05CB85F0;
static constexpr uintptr_t RVA_LAW_REPORT_CRIME      = 0x01DD72B0;
static constexpr uintptr_t RVA_VEH_SPATIAL_MGR       = 0x0A9EC940;
static constexpr uintptr_t RVA_VEH_SPATIAL_QUERY     = 0x04F8D270;
static constexpr uintptr_t RVA_VEH_RESOLVE_ENTRY     = 0x05310CD0;
static constexpr uintptr_t RVA_BUILD_VEH_REF         = 0x01FBBAC0;
static constexpr uintptr_t RVA_FIND_INCIDENT_BY_ID   = 0x01397390;
static constexpr uintptr_t RVA_GET_INCIDENT_ENTITIES = 0x05501E50;
static constexpr uintptr_t RVA_GET_PED_INJURY_COMP   = 0x04DB7B80;
static constexpr uintptr_t RVA_CFIRE_ARRAY         = 0x0AB83ED0;
static constexpr uintptr_t RVA_CFIRE_BITMASK       = 0x0AB83ED8;
static constexpr uintptr_t RVA_CFIRE_CAP           = 0x0AB83EF0;
static constexpr uintptr_t RVA_PATHFIND_PTR        = 0x0A9E88C0ULL;
static constexpr uintptr_t RVA_GET_EMERGENCY_SIREN_COMP = 0x04E9DBE0ULL;
static constexpr uintptr_t RVA_GET_SIREN_FLAG_COMP      = 0x04E24670ULL;

static constexpr uint64_t N_PLAYER_PED_ID                      = 0x6471F11FF69D8A77ULL;
static constexpr uint64_t N_SECONDARY_PLAYER_PED               = 0xDA47D31E9BE29968ULL;
static constexpr uint64_t N_FREEZE_ENTITY_POSITION             = 0x294E68AB82610485ULL;
static constexpr uint64_t N_IS_ENTITY_DEAD                     = 0x18AFB44582A4E077ULL;
static constexpr uint64_t N_DOES_ENTITY_EXIST                  = 0xD1F0E9882BD42914ULL;
static constexpr uint64_t N_GET_ENTITY_MODEL                   = 0x6DEF2C9A2589560CULL;
static constexpr uint64_t N_GET_ENTITY_COORDS                  = 0x6C660BB25792A0F9ULL;
static constexpr uint64_t N_GET_ENTITY_HEALTH                  = 0x158C3F087DC97878ULL;
static constexpr uint64_t N_GET_ENTITY_MAX_HEALTH              = 0x92E8F3C3EA28A89FULL;
static constexpr uint64_t N_SET_ENTITY_HEALTH                  = 0x742054EA53D89812ULL;
static constexpr uint64_t N_GET_ENTITY_SPEED                   = 0x5ACC207E04945AEFULL;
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
static constexpr uint64_t N_IS_PED_FATALLY_INJURED             = 0xA912A57F27C6BAF8ULL;
static constexpr uint64_t N_WAS_PED_KNOCKED_OUT                = 0x153112DE9E89808CULL;
static constexpr uint64_t N_IS_PED_RAGDOLL                     = 0xA7E3A4AAB81B1688ULL;
static constexpr uint64_t N_IS_PED_A_PLAYER                    = 0x73934974EDACB3CBULL;
static constexpr uint64_t N_IS_PED_A_COP                       = 0xCC532654BF7AE433ULL;
static constexpr uint64_t N_IS_PED_HUMAN                       = 0x566D8862467FF9E2ULL;
static constexpr uint64_t N_GET_PED_REL_GROUP_DEF              = 0xE84E1C71BD022F0FULL;
static constexpr uint64_t N_IS_ENTITY_ON_FIRE                  = 0x31DA83C1E4283C8EULL;
static constexpr uint64_t N_START_ENTITY_FIRE                  = 0x5BB297DD3B238BE7ULL;
static constexpr uint64_t N_STOP_ENTITY_FIRE                   = 0x3BF3E1677C6F8AE2ULL;
static constexpr uint64_t N_STOP_FIRE_IN_RANGE                 = 0x42BDE8F724C70DB8ULL;
static constexpr uint64_t N_GET_NUMBER_OF_FIRES_IN_RANGE       = 0x0519E1F7069E8439ULL;
static constexpr uint64_t N_GET_CLOSEST_FIRE_POS               = 0x80BB7D9E49B9049AULL;
static constexpr uint64_t N_SET_ENTITY_AS_NO_LONGER_NEEDED     = 0xE9D4698BB68E2D07ULL;
static constexpr uint64_t N_SET_PED_INTO_VEHICLE               = 0x61E3F9C208A4F29DULL;
static constexpr uint64_t N_SET_VEHICLE_ENGINE_ON              = 0x3465D18749B305EBULL;
static constexpr uint64_t N_SET_VEHICLE_ON_GROUND_PROPERLY     = 0xFE1F80AD8D9CCCDAULL;
static constexpr uint64_t N_SET_VEHICLE_FORWARD_SPEED          = 0x60ED09180606D50BULL;
static constexpr uint64_t N_GET_VEHICLE_MAX_PASSENGERS         = 0xEA19D1F9563AA0E3ULL;
static constexpr uint64_t N_CLEAR_PED_TASKS                    = 0xE9500D321E10C3EDULL;
static constexpr uint64_t N_TASK_LEAVE_ANY_VEHICLE             = 0xC090DDB8AFB2AB20ULL;
static constexpr uint64_t N_TASK_ENTER_VEHICLE                 = 0xB92F63573DF1AF55ULL;
static constexpr uint64_t N_TASK_GO_TO_COORD_ANY_MEANS         = 0x8705C177A43BB734ULL;
static constexpr uint64_t N_TASK_TURN_PED_TO_FACE_COORD        = 0xF53C7A8EE2256CF5ULL;
static constexpr uint64_t N_TASK_START_SCENARIO_IN_PLACE_HASH  = 0xEDD6EAB0ADB4ABC9ULL;
static constexpr uint64_t N_TASK_VEHICLE_DRIVE_WANDER          = 0x62CC82FFB7FEBD6AULL;
static constexpr uint64_t N_IS_LAW_INCIDENT_ACTIVE             = 0xEA75345552BFE39CULL;
static constexpr uint64_t N_DISABLE_CONTROL_ACTION             = 0xF863094301664992ULL;
static constexpr uint64_t N_IS_CONTROL_JUST_PRESSED            = 0xE224B6D0A7FBE8EFULL;
static constexpr uint64_t N_END_LAW_RESPONSE_FOR_PED           = 0x9016459C981FF906ULL;
static constexpr uint64_t N_CLEAR_CRIME_RECORD_FOR_PED         = 0xDE5E897C76041647ULL;
static constexpr uint64_t N_DELETE_INCIDENT                    = 0x9551F511A302F0F2ULL;
static constexpr uint64_t N_IS_INCIDENT_VALID                  = 0x2BEDDB95C60D4E45ULL;
static constexpr uint64_t N_SET_INCIDENT_DISPATCH_ENABLED      = 0x37C62CA51CFFFBFFULL;
static constexpr uint64_t N_CREATE_INCIDENT_FOR_ENTITY_FIRE    = 0x3C94A39B6A9AEF07ULL;
static constexpr uint64_t N_CREATE_INCIDENT_WITH_PED           = 0x4E6568CC610F8304ULL;
static constexpr uint64_t N_IS_PED_IN_ANY_VEHICLE              = 0xE2DA35F466854298ULL;
static constexpr uint64_t N_GET_VEHICLE_PED_IS_IN              = 0xE5D157829F6B52FEULL;
static constexpr uint64_t N_GET_PED_IN_VEHICLE_SEAT            = 0x8F49AC9944BF22DDULL;
static constexpr uint64_t N_GET_CLOSEST_VEHICLE_NODE_HEADING   = 0x34DBCCABDC3002B3ULL;
static constexpr uint64_t N_SET_VEHICLE_SIREN                  = 0xBF8DB1700AE93DC1ULL;
static constexpr uint64_t N_SET_VEHICLE_ACT_AS_IF_SIREN_ON     = 0x313396396BBC68B5ULL;
static constexpr uint64_t N_SET_VEHICLE_SPECIAL_LIGHTS         = 0x1B9107B9A2DDFF65ULL;
static constexpr uint64_t N_SET_EMERGENCY_VEHICLE_SIREN_STATE  = 0x23E82748BCEE97B8ULL;
static constexpr uint64_t N_IS_VEHICLE_SIREN_ON                = 0x2BD8340A7E0612F6ULL;
static constexpr uint64_t N_IS_VEHICLE_SIREN_AUDIO_ON          = 0xC32047AEEAF9E21BULL;
static constexpr uint64_t N_IS_VEHICLE_IN_SIREN_STATE          = 0x72108D977846C5D0ULL;
static constexpr uint64_t N_SET_VEHICLE_HAS_MUTED_SIRENS       = 0xA8F21F3C1960BF50ULL;
static constexpr uint64_t N_SET_SIREN_WITH_NO_DRIVER           = 0x4691430DE010F97CULL;
static constexpr uint64_t N_SET_SIREN_BYPASS_MP_DRIVER_CHECK   = 0x04D0F85B323D4C0BULL;
static constexpr uint64_t N_APPLY_VEHICLE_PRESET_BY_HASH       = 0x6641A3E95C5A9BCFULL;
static constexpr uint64_t N_SET_ENTITY_LOAD_COLLISION_FLAG     = 0x12B7F8D164611CE5ULL;
static constexpr uint64_t N_SET_ENTITY_SHOULD_FREEZE_WAITING_ON_COLL = 0x09FD360B8BF34B0CULL;
static constexpr uint64_t N_GET_NTH_CLOSEST_VEH_NODE_ID_WITH_HEADING = 0x58088992BEEB1557ULL;
static constexpr uint64_t N_GET_SPAWN_COORDS_FOR_VEHICLE_NODE  = 0xA4747B395C86E46EULL;
static constexpr uint64_t N_GET_VEHICLE_NODE_IS_GPS_ALLOWED    = 0xB3A68B1C60FDF6F6ULL;
static constexpr uint64_t N_GET_VEHICLE_NODE_IS_SWITCHED_OFF   = 0x2083D368D7ACC242ULL;
static constexpr uint64_t N_TASK_VEHICLE_DRIVE_TO_COORD        = 0x9A6288581D5D55D0ULL;

static constexpr uint32_t DRIVING_STYLE_EMERGENCY = 787004u;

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

static inline void PushInt(int v) {
    vh::nativePush64(static_cast<uint64_t>(static_cast<int64_t>(v)));
}

static inline void PushBool(bool v) {
    vh::nativePush64(v ? 1ULL : 0ULL);
}

static inline void PushFloat(float f) {
    uint32_t bits = 0;
    std::memcpy(&bits, &f, sizeof(bits));
    vh::nativePush64(static_cast<uint64_t>(bits));
}

static inline void PushVec3(const Vec3& v) {
    uint32_t ux = 0, uy = 0, uz = 0;
    std::memcpy(&ux, &v.x, 4);
    std::memcpy(&uy, &v.y, 4);
    std::memcpy(&uz, &v.z, 4);
    vh::nativePush64((static_cast<uint64_t>(uy) << 32) | static_cast<uint64_t>(ux));
    vh::nativePush64(static_cast<uint64_t>(uz));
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

static void DisableControlAction(int padIndex, uint32_t actionHash, bool disableRelated) {
    vh::nativeInit(N_DISABLE_CONTROL_ACTION);
    vh::nativePush64(static_cast<uint64_t>(padIndex));
    vh::nativePush64(static_cast<uint64_t>(actionHash));
    vh::nativePush64(disableRelated ? 1ULL : 0ULL);
    vh::nativeCall();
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

static inline void NativeDeleteIncident(int32_t incidentId) {
    if (incidentId < 0) return;
    vh::nativeInit(N_DELETE_INCIDENT);
    PushInt(incidentId);
    vh::nativeCall();
}

static inline bool NativeIsIncidentValid(int32_t incId, int32_t includeEnded = 0) {
    if (incId < 0) return false;
    vh::nativeInit(N_IS_INCIDENT_VALID);
    PushInt(incId);
    PushInt(includeEnded);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline void NativeSetIncidentDispatchEnabled(int32_t incId, bool enable) {
    if (incId < 0) return;
    vh::nativeInit(N_SET_INCIDENT_DISPATCH_ENABLED);
    PushInt(incId);
    PushInt(enable ? 1 : 0);
    vh::nativeCall();
}

static inline Vec3 NativeGetEntityCoords(const EntityRef& e) {
    Vec3 out{};
    if (!e.Valid()) return out;
    vh::nativeInit(N_GET_ENTITY_COORDS);
    PushEntity(e);
    vh::nativePush64(1ULL);
    uint64_t* r = vh::nativeCall();
    if (!r) return out;
    uint32_t ux = static_cast<uint32_t>(r[0] & 0xFFFFFFFFULL);
    uint32_t uy = static_cast<uint32_t>(r[0] >> 32);
    uint32_t uz = static_cast<uint32_t>(r[1] & 0xFFFFFFFFULL);
    std::memcpy(&out.x, &ux, 4);
    std::memcpy(&out.y, &uy, 4);
    std::memcpy(&out.z, &uz, 4);
    return out;
}

static inline int32_t NativeGetEntityHealth(const EntityRef& e) {
    if (!e.Valid()) return 0;
    vh::nativeInit(N_GET_ENTITY_HEALTH);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int32_t>(r[0]) : 0;
}

static inline int32_t NativeGetEntityMaxHealth(const EntityRef& e) {
    if (!e.Valid()) return 0;
    vh::nativeInit(N_GET_ENTITY_MAX_HEALTH);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int32_t>(r[0]) : 0;
}

static inline void NativeSetEntityHealth(const EntityRef& e, int32_t hp) {
    if (!e.Valid()) return;
    vh::nativeInit(N_SET_ENTITY_HEALTH);
    PushEntity(e);
    PushInt(hp);
    PushEntity({0, 0});
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    vh::nativeCall();
}

static inline bool NativeIsLawIncidentActive(const EntityRef& e) {
    if (!e.Valid()) return false;
    vh::nativeInit(N_IS_LAW_INCIDENT_ACTIVE);
    PushEntity(e);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline int NativeGetNumberOfFiresInRange(const Vec3& pos, float radius) {
    vh::nativeInit(N_GET_NUMBER_OF_FIRES_IN_RANGE);
    PushVec3(pos);
    PushFloat(radius);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int>(r[0]) : 0;
}

static inline bool NativeGetClosestFirePos(const Vec3& pos, Vec3& outPos) {
    alignas(16) float out4[4] = {};
    vh::nativeInit(N_GET_CLOSEST_FIRE_POS);
    vh::nativePush64(reinterpret_cast<uint64_t>(out4));
    PushVec3(pos);
    uint64_t* r = vh::nativeCall();
    bool ok = r && (r[0] & 0xFF) != 0;
    if (ok) {
        outPos = Vec3{out4[0], out4[1], out4[2]};
    }
    return ok;
}

static void SafeReleaseEntityFallback(uint64_t refLo, uint64_t refHi);

static inline void NativeSetEntityAsNoLongerNeeded(EntityRef e) {
    if (!e.Valid()) return;
    EntityRef copy = e;
    vh::nativeInit(N_SET_ENTITY_AS_NO_LONGER_NEEDED);
    vh::nativePush64(reinterpret_cast<uint64_t>(&copy));
    vh::nativeCall();
    if ((copy.lo | copy.hi) != 0ULL) {
        SafeReleaseEntityFallback(e.lo, e.hi);
    }
}

static inline void NativeSetEntityVisible(const EntityRef& e, bool vis) {
    if (!e.Valid()) return;
    vh::nativeInit(N_SET_ENTITY_VISIBLE);
    PushEntity(e);
    PushBool(vis);
    vh::nativeCall();
}

static inline void NativeSetEntityAlpha(const EntityRef& e, int alpha) {
    if (!e.Valid()) return;
    vh::nativeInit(N_SET_ENTITY_ALPHA);
    PushEntity(e);
    PushInt(alpha);
    vh::nativePush64(0ULL);
    vh::nativeCall();
}

static inline void NativeSetBlockingNonTempEvents(const EntityRef& e, bool on) {
    if (!e.Valid()) return;
    vh::nativeInit(N_SET_BLOCKING_NON_TEMP_EVENTS);
    PushEntity(e);
    PushBool(on);
    vh::nativeCall();
}

static inline void NativeSetPedIntoVehicle(const EntityRef& ped, const EntityRef& veh, int seat) {
    if (!ped.Valid() || !veh.Valid()) return;
    vh::nativeInit(N_SET_PED_INTO_VEHICLE);
    PushEntity(ped);
    PushEntity(veh);
    PushInt(seat);
    vh::nativeCall();
}

static inline void NativeSetVehicleEngineOn(const EntityRef& veh, bool on, bool instantly, bool disableAutoStart) {
    if (!veh.Valid()) return;
    vh::nativeInit(N_SET_VEHICLE_ENGINE_ON);
    PushEntity(veh);
    PushBool(on);
    PushBool(instantly);
    PushBool(disableAutoStart);
    vh::nativeCall();
}

static inline bool NativeSetVehicleOnGroundProperly(const EntityRef& veh) {
    if (!veh.Valid()) return false;
    vh::nativeInit(N_SET_VEHICLE_ON_GROUND_PROPERLY);
    PushEntity(veh);
    vh::nativePush64(0ULL);
    PushInt(0);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline void NativeSetVehicleForwardSpeed(const EntityRef& veh, float speed) {
    if (!veh.Valid()) return;
    vh::nativeInit(N_SET_VEHICLE_FORWARD_SPEED);
    PushEntity(veh);
    PushFloat(speed);
    vh::nativePush64(0ULL);
    vh::nativeCall();
}

static inline int NativeGetVehicleMaxPassengers(const EntityRef& veh) {
    if (!veh.Valid()) return 0;
    vh::nativeInit(N_GET_VEHICLE_MAX_PASSENGERS);
    PushEntity(veh);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int>(r[0]) : 0;
}

static inline void NativeClearPedTasks(const EntityRef& ped) {
    if (!ped.Valid()) return;
    vh::nativeInit(N_CLEAR_PED_TASKS);
    PushEntity(ped);
    vh::nativePush64(0ULL);
    vh::nativeCall();
}

static inline void NativeTaskLeaveAnyVehicle(const EntityRef& ped, int delayMs, int flags) {
    if (!ped.Valid()) return;
    vh::nativeInit(N_TASK_LEAVE_ANY_VEHICLE);
    PushEntity(ped);
    PushInt(delayMs);
    PushInt(flags);
    vh::nativeCall();
}

static inline void NativeTaskEnterVehicle(const EntityRef& ped, const EntityRef& veh,
                                          int timeoutMs, int seat, float speed, int flags) {
    if (!ped.Valid() || !veh.Valid()) return;
    vh::nativeInit(N_TASK_ENTER_VEHICLE);
    PushEntity(ped);
    PushEntity(veh);
    PushInt(timeoutMs);
    PushInt(seat);
    PushFloat(speed);
    PushInt(flags);
    vh::nativeCall();
}

static inline void NativeTaskGoToCoordAnyMeans(const EntityRef& ped, const Vec3& pos, float speed) {
    if (!ped.Valid()) return;
    vh::nativeInit(N_TASK_GO_TO_COORD_ANY_MEANS);
    PushEntity(ped);
    PushVec3(pos);
    PushFloat(speed);
    PushEntity({0, 0});
    vh::nativePush64(0ULL);
    PushInt(0);
    PushFloat(-1.0f);
    vh::nativeCall();
}

static inline void NativeTaskTurnPedToFaceCoord(const EntityRef& ped, const Vec3& pos, int durationMs) {
    if (!ped.Valid()) return;
    vh::nativeInit(N_TASK_TURN_PED_TO_FACE_COORD);
    PushEntity(ped);
    PushVec3(pos);
    PushInt(durationMs);
    vh::nativeCall();
}

static inline void NativeTaskStartScenarioInPlaceHash(const EntityRef& ped, uint32_t scenarioHash, float headingRad) {
    if (!ped.Valid()) return;
    vh::nativeInit(N_TASK_START_SCENARIO_IN_PLACE_HASH);
    PushEntity(ped);
    vh::nativePush64(static_cast<uint64_t>(scenarioHash));
    PushInt(-1);
    vh::nativePush64(1ULL);
    vh::nativePush64(0ULL);
    PushFloat(headingRad);
    vh::nativePush64(0ULL);
    vh::nativeCall();
}

static inline void NativeTaskVehicleDriveWander(const EntityRef& ped, const EntityRef& veh,
                                                float speed, uint32_t drivingStyle) {
    if (!ped.Valid() || !veh.Valid()) return;
    vh::nativeInit(N_TASK_VEHICLE_DRIVE_WANDER);
    PushEntity(ped);
    PushEntity(veh);
    PushFloat(speed);
    vh::nativePush64(static_cast<uint64_t>(drivingStyle));
    vh::nativePush64(0ULL);
    vh::nativeCall();
}

static inline bool NativeIsControlJustPressed(int padIndex, uint32_t controlHash) {
    vh::nativeInit(N_IS_CONTROL_JUST_PRESSED);
    PushInt(padIndex);
    vh::nativePush64(static_cast<uint64_t>(controlHash));
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline void NativeStartEntityFire(const EntityRef& e, float intensity = 0.0f,
                                         int32_t p2 = 0, int32_t p3 = 0) {
    if (!e.Valid()) return;
    vh::nativeInit(N_START_ENTITY_FIRE);
    PushEntity(e);
    PushFloat(intensity);
    PushInt(p2);
    PushInt(p3);
    vh::nativeCall();
}

static inline void NativeStopEntityFire(const EntityRef& e) {
    if (!e.Valid()) return;
    vh::nativeInit(N_STOP_ENTITY_FIRE);
    PushEntity(e);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    vh::nativeCall();
}

static inline void NativeStopFireInRange(const Vec3& pos, float radius) {
    vh::nativeInit(N_STOP_FIRE_IN_RANGE);
    PushVec3(pos);
    PushFloat(radius);
    vh::nativeCall();
}

static inline float NativeGetEntitySpeed(const EntityRef& e) {
    if (!e.Valid()) return 0.0f;
    vh::nativeInit(N_GET_ENTITY_SPEED);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    if (!r) return 0.0f;
    uint32_t u = static_cast<uint32_t>(r[0]);
    float f = 0.0f;
    std::memcpy(&f, &u, 4);
    return f;
}

static inline bool NativeIsEntityOnFire(const EntityRef& e) {
    if (!e.Valid()) return false;
    vh::nativeInit(N_IS_ENTITY_ON_FIRE);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline bool NativeIsPedFatallyInjured(const EntityRef& e) {
    if (!e.Valid()) return false;
    vh::nativeInit(N_IS_PED_FATALLY_INJURED);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline bool NativeWasPedKnockedOut(const EntityRef& e) {
    if (!e.Valid()) return false;
    vh::nativeInit(N_WAS_PED_KNOCKED_OUT);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline bool NativeIsPedRagdoll(const EntityRef& e) {
    if (!e.Valid()) return false;
    vh::nativeInit(N_IS_PED_RAGDOLL);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline bool NativeIsPedInAnyVehicle(const EntityRef& e, bool atGetIn = false) {
    if (!e.Valid()) return false;
    vh::nativeInit(N_IS_PED_IN_ANY_VEHICLE);
    PushEntity(e);
    vh::nativePush64(atGetIn ? 1ULL : 0ULL);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline EntityRef NativeGetVehiclePedIsIn(const EntityRef& ped, bool includeLast = false) {
    if (!ped.Valid()) return {0, 0};
    vh::nativeInit(N_GET_VEHICLE_PED_IS_IN);
    PushEntity(ped);
    vh::nativePush64(includeLast ? 1ULL : 0ULL);
    uint64_t* r = vh::nativeCall();
    return r ? EntityRef{r[0], r[1]} : EntityRef{0, 0};
}

static inline EntityRef NativeGetPedInVehicleSeat(const EntityRef& veh, int seat) {
    if (!veh.Valid()) return {0, 0};
    vh::nativeInit(N_GET_PED_IN_VEHICLE_SEAT);
    PushEntity(veh);
    PushInt(seat);
    uint64_t* r = vh::nativeCall();
    return r ? EntityRef{r[0], r[1]} : EntityRef{0, 0};
}

static inline bool NativeGetClosestVehicleNodeWithHeading(const Vec3& nearPos, Vec3& outPos,
                                                        float& outHeading, int nodeType = 1) {
    alignas(16) float pos4[4] = {};
    float hd = 0.0f;
    vh::nativeInit(N_GET_CLOSEST_VEHICLE_NODE_HEADING);
    PushVec3(nearPos);
    vh::nativePush64(reinterpret_cast<uint64_t>(pos4));
    vh::nativePush64(reinterpret_cast<uint64_t>(&hd));
    PushInt(nodeType);
    uint64_t* r = vh::nativeCall();
    bool ok = r && ((r[0] & 0xFF) != 0);
    if (ok) {
        outPos = Vec3{pos4[0], pos4[1], pos4[2]};
        outHeading = hd;
    }
    return ok;
}

static inline void NativeSetEmergencyVehicleSirenState(const EntityRef& veh, int state, int mode = 0, int param3 = 0) {
    if (!veh.Valid()) return;
    vh::nativeInit(N_SET_EMERGENCY_VEHICLE_SIREN_STATE);
    PushEntity(veh);
    PushInt(state);
    PushInt(mode);
    PushInt(param3);
    vh::nativeCall();
}

static inline bool NativeIsVehicleSirenOn(const EntityRef& veh) {
    if (!veh.Valid()) return false;
    vh::nativeInit(N_IS_VEHICLE_SIREN_ON);
    PushEntity(veh);
    uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}

static inline bool NativeIsVehicleSirenAudioOn(const EntityRef& veh) {
    if (!veh.Valid()) return false;
    vh::nativeInit(N_IS_VEHICLE_SIREN_AUDIO_ON);
    PushEntity(veh);
    uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}

static inline bool NativeIsVehicleInSirenState(const EntityRef& veh, bool flag) {
    if (!veh.Valid()) return false;
    vh::nativeInit(N_IS_VEHICLE_IN_SIREN_STATE);
    PushEntity(veh);
    PushBool(flag);
    uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}

static inline void NativeSetVehicleSiren(const EntityRef& veh, bool on, bool sound = true) {
    if (!veh.Valid()) return;
    vh::nativeInit(N_SET_VEHICLE_ACT_AS_IF_SIREN_ON);
    PushEntity(veh);
    PushBool(on);
    vh::nativeCall();

    vh::nativeInit(N_SET_VEHICLE_SIREN);
    PushEntity(veh);
    PushBool(on);
    vh::nativeCall();

    vh::nativeInit(N_SET_VEHICLE_SPECIAL_LIGHTS);
    PushEntity(veh);
    PushBool(on);
    vh::nativeCall();

    NativeSetEmergencyVehicleSirenState(veh, on ? (sound ? 3 : 2) : 0, 0, 0);

    vh::nativeInit(N_SET_VEHICLE_HAS_MUTED_SIRENS);
    PushEntity(veh);
    PushBool(!(on && sound));
    vh::nativeCall();

    vh::nativeInit(N_SET_SIREN_WITH_NO_DRIVER);
    PushEntity(veh);
    PushBool(on);
    vh::nativeCall();

    if (on && sound) {
        vh::nativeInit(N_SET_SIREN_BYPASS_MP_DRIVER_CHECK);
        PushEntity(veh);
        PushBool(true);
        vh::nativeCall();
    }
}

static inline void NativeApplyVehiclePresetByHash(const EntityRef& veh, uint32_t presetHash) {
    if (!veh.Valid()) return;
    vh::nativeInit(N_APPLY_VEHICLE_PRESET_BY_HASH);
    PushEntity(veh);
    vh::nativePush64(static_cast<uint64_t>(presetHash));
    vh::nativeCall();
}

static inline void NativeSetEntityLoadCollisionFlag(const EntityRef& e, bool load) {
    if (!e.Valid()) return;
    vh::nativeInit(N_SET_ENTITY_LOAD_COLLISION_FLAG);
    PushEntity(e);
    PushBool(load);
    vh::nativeCall();
}

static inline void NativeSetEntityShouldFreezeWaitingOnCollision(const EntityRef& e, bool freeze) {
    if (!e.Valid()) return;
    vh::nativeInit(N_SET_ENTITY_SHOULD_FREEZE_WAITING_ON_COLL);
    PushEntity(e);
    PushBool(freeze);
    vh::nativeCall();
}

static inline uint32_t NativeGetNthClosestVehicleNodeIdWithHeading(const Vec3& pos, int nth,
                                                                   int nodeType = 1) {
    alignas(16) float outHd[4] = {};
    alignas(16) int32_t outLanes[4] = {};
    vh::nativeInit(N_GET_NTH_CLOSEST_VEH_NODE_ID_WITH_HEADING);
    PushVec3(pos);
    PushInt(nth);
    vh::nativePush64(reinterpret_cast<uint64_t>(outHd));
    vh::nativePush64(reinterpret_cast<uint64_t>(outLanes));
    PushInt(nodeType);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<uint32_t>(r[0]) : 0u;
}

static inline bool NativeGetSpawnCoordsForVehicleNode(uint32_t nodeId, const Vec3& towardsPos,
                                                      Vec3& outPos, float& outHeading) {
    alignas(16) float outPos4[4] = {};
    alignas(16) float outHd4[4] = {};
    vh::nativeInit(N_GET_SPAWN_COORDS_FOR_VEHICLE_NODE);
    vh::nativePush64(static_cast<uint64_t>(nodeId));
    PushVec3(towardsPos);
    vh::nativePush64(reinterpret_cast<uint64_t>(outPos4));
    vh::nativePush64(reinterpret_cast<uint64_t>(outHd4));
    vh::nativeCall();
    if (!std::isfinite(outPos4[0]) || !std::isfinite(outPos4[1]) || !std::isfinite(outPos4[2])) {
        return false;
    }
    if (outPos4[0] == 0.0f && outPos4[1] == 0.0f && outPos4[2] == 0.0f) {
        return false;
    }
    outPos = Vec3{outPos4[0], outPos4[1], outPos4[2]};
    outHeading = std::isfinite(outHd4[0]) ? outHd4[0] : 0.0f;
    return true;
}

static inline bool NativeGetVehicleNodeIsGpsAllowed(uint32_t nodeId) {
    vh::nativeInit(N_GET_VEHICLE_NODE_IS_GPS_ALLOWED);
    vh::nativePush64(static_cast<uint64_t>(nodeId));
    uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}

static inline bool NativeGetVehicleNodeIsSwitchedOff(uint32_t nodeId) {
    vh::nativeInit(N_GET_VEHICLE_NODE_IS_SWITCHED_OFF);
    vh::nativePush64(static_cast<uint64_t>(nodeId));
    uint64_t* r = vh::nativeCall();
    return r && (static_cast<int32_t>(r[0]) != 0);
}

static inline void NativeTaskVehicleDriveToCoord(const EntityRef& ped, const EntityRef& veh,
                                                 const Vec3& coords, float speed,
                                                 uint32_t drivingStyle, float stopRange) {
    if (!ped.Valid() || !veh.Valid()) return;
    vh::nativeInit(N_TASK_VEHICLE_DRIVE_TO_COORD);
    PushEntity(ped);
    PushEntity(veh);
    PushVec3(coords);
    PushFloat(speed);
    PushInt(0);
    vh::nativePush64(0ULL);
    vh::nativePush64(static_cast<uint64_t>(drivingStyle));
    PushFloat(stopRange);
    PushFloat(0.0f);
    vh::nativeCall();
}

static inline void NativeSetEntityAsMissionEntity(const EntityRef& e, bool p1 = true, bool p2 = true) {
    if (!e.Valid()) return;
    vh::nativeInit(N_SET_ENTITY_AS_MISSION_ENTITY);
    PushEntity(e);
    vh::nativePush64(p1 ? 1ULL : 0ULL);
    vh::nativePush64(p2 ? 1ULL : 0ULL);
    vh::nativeCall();
}

static inline int32_t NativeCreateIncidentForEntityFire(const EntityRef& e,
                                                        int32_t p1 = 0, uint32_t p2 = 0) {
    if (!e.Valid()) return -1;
    vh::nativeInit(N_CREATE_INCIDENT_FOR_ENTITY_FIRE);
    PushEntity(e);
    PushInt(p1);
    vh::nativePush64(static_cast<uint64_t>(p2));
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int32_t>(r[0]) : -1;
}

static inline int32_t NativeCreateIncidentWithPed(const EntityRef& ped) {
    if (!ped.Valid()) return -1;
    vh::nativeInit(N_CREATE_INCIDENT_WITH_PED);
    PushEntity(ped);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int32_t>(r[0]) : -1;
}

static void MakeVirtualAnchorStealth(const EntityRef& e, bool invincible = true) {
    if (!e.Valid() || !DoesEntityExist(e)) return;
    NativeSetEntityAsMissionEntity(e, true, true);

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

    if (invincible) {
        vh::nativeInit(N_SET_ENTITY_INVINCIBLE);
        PushEntity(e);
        vh::nativePush64(1ULL);
        vh::nativeCall();
    }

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
        if (NativeIsEntityOnFire(e)) {
            NativeStopEntityFire(e);
        }
        NativeSetEntityAsMissionEntity(e, true, true);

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
        if (DoesEntityExist(e)) {
            SafeReleaseEntityFallback(e.lo, e.hi);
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
    if (!g_logFile && !vh::logLine) return;
    char buf[1024];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);

    AcquireSRWLockExclusive(&g_logLock);
    if (g_logFile) {
        if (vh::logLine) vh::logLine(buf);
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
    int   enabled                    = 1;
    int   startup_delay_ms           = 0;
    int   blue_circle_scanner_audio  = 1;
    int   scanner_radio_mode         = 0; // 0 = auto, 1 = force on, -1 = force off
    float anchor_z_offset            = -8.0f;
    float emergency_scan_radius      = 100.0f;
    int   police_stay_seconds        = 25;
    int   police_dispatch_level      = 1;
    int   debug                      = 1;
    char  icon_png[MAX_PATH]         = "Emercall_icon.png";
    char  police_icon_png[MAX_PATH]  = "Emercall_police.png";
    char  fire_icon_png[MAX_PATH]    = "Emercall_fire.png";
    char  medical_icon_png[MAX_PATH] = "Emercall_medical.png";
};

static Config g_cfg;
static char   g_config_path[MAX_PATH] = {};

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

    g_cfg.enabled                   = GetIniInt("enabled", g_cfg.enabled);
    g_cfg.startup_delay_ms          = GetIniInt("startup_delay_ms", g_cfg.startup_delay_ms);
    g_cfg.blue_circle_scanner_audio = GetIniInt("blue_circle_scanner_audio", g_cfg.blue_circle_scanner_audio);
    g_cfg.scanner_radio_mode        = GetIniInt("scanner_radio_mode", g_cfg.scanner_radio_mode);
    if (g_cfg.scanner_radio_mode > 0) g_cfg.scanner_radio_mode = 1;
    else if (g_cfg.scanner_radio_mode < 0) g_cfg.scanner_radio_mode = -1;
    g_cfg.anchor_z_offset           = GetIniFloat("anchor_z_offset", g_cfg.anchor_z_offset);
    if (g_cfg.anchor_z_offset < -30.0f) g_cfg.anchor_z_offset = -30.0f;
    if (g_cfg.anchor_z_offset > 0.0f)   g_cfg.anchor_z_offset = 0.0f;
    g_cfg.emergency_scan_radius     = GetIniFloat("emergency_scan_radius", g_cfg.emergency_scan_radius);
    if (g_cfg.emergency_scan_radius < 20.0f)  g_cfg.emergency_scan_radius = 20.0f;
    if (g_cfg.emergency_scan_radius > 250.0f) g_cfg.emergency_scan_radius = 250.0f;
    g_cfg.police_stay_seconds       = GetIniInt("police_stay_seconds", g_cfg.police_stay_seconds);
    if (g_cfg.police_stay_seconds < 5)   g_cfg.police_stay_seconds = 5;
    if (g_cfg.police_stay_seconds > 180) g_cfg.police_stay_seconds = 180;
    g_cfg.police_dispatch_level     = GetIniInt("police_dispatch_level", g_cfg.police_dispatch_level);
    if (g_cfg.police_dispatch_level < 1) g_cfg.police_dispatch_level = 1;
    if (g_cfg.police_dispatch_level > 5) g_cfg.police_dispatch_level = 5;
    g_cfg.debug                     = GetIniInt("debug", g_cfg.debug);

    if (g_config_path[0]) {
        GetPrivateProfileStringA("callVCPD", "icon_png", "Emercall_icon.png", g_cfg.icon_png, sizeof(g_cfg.icon_png), g_config_path);
        GetPrivateProfileStringA("callVCPD", "police_icon_png", "Emercall_police.png", g_cfg.police_icon_png, sizeof(g_cfg.police_icon_png), g_config_path);
        GetPrivateProfileStringA("callVCPD", "fire_icon_png", "Emercall_fire.png", g_cfg.fire_icon_png, sizeof(g_cfg.fire_icon_png), g_config_path);
        GetPrivateProfileStringA("callVCPD", "medical_icon_png", "Emercall_medical.png", g_cfg.medical_icon_png, sizeof(g_cfg.medical_icon_png), g_config_path);
    }

    if (g_cfg.debug) {
        char tmp[MAX_PATH] = {};
        if (GetTempPathA(MAX_PATH, tmp) > 0) {
            char logPath[MAX_PATH] = {};
            std::snprintf(logPath, sizeof(logPath), "%scallVCPD.log", tmp);
            g_logFile = std::fopen(logPath, "w");
        }
    }

    Log("callVCPD 6.4 (911 App) config: %s enabled=%d delay=%d scanner_audio=%d radio_mode=%d anchor_z=%.1fm scan_r=%.0fm police_lvl=%d police_stay=%ds icon=%s spawnPed=%d unloadReg=%d",
        g_config_path[0] ? g_config_path : "(defaults)",
        g_cfg.enabled, g_cfg.startup_delay_ms,
        g_cfg.blue_circle_scanner_audio, g_cfg.scanner_radio_mode,
        g_cfg.anchor_z_offset, g_cfg.emergency_scan_radius,
        g_cfg.police_dispatch_level, g_cfg.police_stay_seconds, g_cfg.icon_png,
        vh::spawnPed ? 1 : 0, vh::unloadHandlerRegister ? 1 : 0);
}

// ============================================================================
// Engine Function Pointers (verified build 1794606036)
// ============================================================================
using FnResolveEntity   = uintptr_t (*)(EntityRef*);
using FnBuildEntityRef  = EntityRef* (*)(void* pedObj, EntityRef* outRef, int mode);
using FnSlotBool        = uint8_t (*)(uint32_t pedHandle);
using FnSlotPtr         = void* (*)(uint32_t pedHandle);
using FnIsPedACopEng    = bool (*)(void* lawComp, uint8_t);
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
using FnVehSpatialQuery  = int (*)(void* mgr, const float* pos4, float radius, VehSpatialEntry* out, int maxOut, bool flag);
using FnVehResolveEntry  = void* (*)(uintptr_t key);
using FnBuildVehRef      = EntityRef* (*)(void* vehObj, EntityRef* outRef, int mode);
using FnFindIncById       = void* (*)(int32_t incId);
using FnGetIncEntities   = int (*)(void* incPtr, void** outEnts, int maxEnts);

static uintptr_t              g_gameBase            = 0;
static bool                   g_buildVerified       = false;
static FnResolveEntity        g_fnResolve           = nullptr;

static void SafeReleaseEntityFallback(uint64_t refLo, uint64_t refHi) {
    if (!g_buildVerified || g_gameBase <= 0x10000ULL) return;
    safe_entity_release::ReleaseIfStillMission(g_gameBase, refLo, refHi);
}
static FnBuildEntityRef       g_fnBuildRef          = nullptr;
static FnSlotPtr              g_fnGetLawComp        = nullptr;
static FnIsPedACopEng         g_fnIsPedACop         = nullptr;
static FnSlotBool             g_fnIsLocalPlayer     = nullptr;
static FnSlotBool             g_fnIsPlayerCompanion = nullptr;
static FnSlotBool             g_fnHasC4A            = nullptr;
static FnSlotPtr              g_fnGetC4A            = nullptr;
static FnSlotBool             g_fnHasC40            = nullptr;
static FnAttachPedComp        g_fnAttachC4A         = nullptr;
static FnAttachPedComp        g_fnAttachC40         = nullptr;
static FnGetPedIncident       g_fnGetIncident       = nullptr;
static FnRaiseWanted          g_fnRaiseWanted       = nullptr;
static FnClearWanted          g_fnClearWanted       = nullptr;
static FnWantedThreshold      g_fnThreshold         = nullptr;
static FnResolveCrimeHash     g_fnCrimeDescHash     = nullptr;
static FnCrimeReportInit      g_fnReportInit        = nullptr;
static FnCrimeReportSetup     g_fnReportSetup       = nullptr;
static FnConvertPos           g_fnConvertPos        = nullptr;
static FnCrimeReportFin       g_fnReportFin         = nullptr;
static FnLawReportCrime       g_fnReportCrime       = nullptr;
static FnVehSpatialQuery      g_fnVehSpatialQuery   = nullptr;
static FnVehResolveEntry      g_fnVehResolveEntry   = nullptr;
static FnBuildVehRef          g_fnBuildVehRef       = nullptr;
static FnFindIncById          g_fnFindIncById       = nullptr;
static FnGetIncEntities       g_fnGetIncEntities    = nullptr;
using FnGetPedInjuryComp = void* (*)(uint32_t handle);
static FnGetPedInjuryComp     g_fnGetPedInjuryComp  = nullptr;
static FnGetPedInjuryComp     g_fnGetEmergSirenComp = nullptr;
static FnGetPedInjuryComp     g_fnGetSirenFlagComp  = nullptr;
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

    g_fnResolve           = reinterpret_cast<FnResolveEntity>(g_gameBase + RVA_RESOLVE_ENTITY);
    g_fnBuildRef          = reinterpret_cast<FnBuildEntityRef>(g_gameBase + RVA_BUILD_ENTITY_REF);
    g_fnGetLawComp        = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_LAW_COMP);
    g_fnIsPedACop         = reinterpret_cast<FnIsPedACopEng>(g_gameBase + RVA_IS_PED_A_COP);
    g_fnIsLocalPlayer     = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_IS_LOCAL_PLAYER);
    g_fnIsPlayerCompanion = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_IS_PLAYER_COMPANION);
    g_fnHasC4A            = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_HAS_PED_C4A);
    g_fnGetC4A            = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_C4A);
    g_fnHasC40            = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_HAS_PED_C40);
    g_fnAttachC4A         = reinterpret_cast<FnAttachPedComp>(g_gameBase + RVA_ATTACH_PED_C4A);
    g_fnAttachC40         = reinterpret_cast<FnAttachPedComp>(g_gameBase + RVA_ATTACH_PED_C40);
    g_fnGetIncident       = reinterpret_cast<FnGetPedIncident>(g_gameBase + RVA_GET_PED_INCIDENT);
    g_fnGetPedInjuryComp  = reinterpret_cast<FnGetPedInjuryComp>(g_gameBase + RVA_GET_PED_INJURY_COMP);
    g_fnGetEmergSirenComp = reinterpret_cast<FnGetPedInjuryComp>(g_gameBase + RVA_GET_EMERGENCY_SIREN_COMP);
    g_fnGetSirenFlagComp  = reinterpret_cast<FnGetPedInjuryComp>(g_gameBase + RVA_GET_SIREN_FLAG_COMP);
    g_fnRaiseWanted       = reinterpret_cast<FnRaiseWanted>(g_gameBase + RVA_RAISE_WANTED);
    g_fnClearWanted       = reinterpret_cast<FnClearWanted>(g_gameBase + RVA_CLEAR_WANTED);
    g_fnThreshold         = reinterpret_cast<FnWantedThreshold>(g_gameBase + RVA_WANTED_THRESHOLD);
    g_fnCrimeDescHash     = reinterpret_cast<FnResolveCrimeHash>(g_gameBase + RVA_CRIME_DESC_HASH);
    g_fnReportInit        = reinterpret_cast<FnCrimeReportInit>(g_gameBase + RVA_CRIME_REPORT_INIT);
    g_fnReportSetup       = reinterpret_cast<FnCrimeReportSetup>(g_gameBase + RVA_CRIME_REPORT_SETUP);
    g_fnConvertPos        = reinterpret_cast<FnConvertPos>(g_gameBase + RVA_CONVERT_POS);
    g_fnReportFin         = reinterpret_cast<FnCrimeReportFin>(g_gameBase + RVA_CRIME_REPORT_FIN);
    g_fnReportCrime       = reinterpret_cast<FnLawReportCrime>(g_gameBase + RVA_LAW_REPORT_CRIME);
    g_fnVehSpatialQuery   = reinterpret_cast<FnVehSpatialQuery>(g_gameBase + RVA_VEH_SPATIAL_QUERY);
    g_fnVehResolveEntry   = reinterpret_cast<FnVehResolveEntry>(g_gameBase + RVA_VEH_RESOLVE_ENTRY);
    g_fnBuildVehRef       = reinterpret_cast<FnBuildVehRef>(g_gameBase + RVA_BUILD_VEH_REF);
    g_fnFindIncById       = reinterpret_cast<FnFindIncById>(g_gameBase + RVA_FIND_INCIDENT_BY_ID);
    g_fnGetIncEntities    = reinterpret_cast<FnGetIncEntities>(g_gameBase + RVA_GET_INCIDENT_ENTITIES);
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
            return key;
        }
        if (fallbackKey == 0) fallbackKey = key;
    }

    if (fallbackKey != 0) return fallbackKey;
    return GetEntityModel(playerRef);
}

// ============================================================================
// Emergency Dispatch Scanner Audio (mode=2 for Police=1, Fire=2, Medical=3)
// ============================================================================
static int CountActiveEmergencyIncidents() {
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
        int32_t incType = 0;
        if (SafeReadT(zone + 0x2B58, incType) && (incType == 1 || incType == 2 || incType == 3)) {
            ++active;
        }
    }
    return active;
}

static void EnableEmergencyScannerAudio(ULONGLONG now, ULONGLONG holdMs, const char* reason) {
    if (!g_cfg.blue_circle_scanner_audio || !g_buildVerified) return;
    int32_t prevMode = 0;
    uint8_t scannerEnabled = 0;
    if (g_scanner.Arm(now, holdMs, &prevMode, &scannerEnabled)) {
        Log("callVCPD: emergency scanner 2D audio ENABLED (mode %d -> 2, scannerEnabled=%u, hold=%llums, reason=%s)",
            prevMode, static_cast<unsigned>(scannerEnabled),
            static_cast<unsigned long long>(holdMs), reason ? reason : "?");
    }
}

static constexpr uintptr_t RVA_AMB_SUBMIT_CALL    = 0x0035E2DEULL;
static constexpr uintptr_t RVA_AMB_SUBMIT_TARGET  = 0x00365C60ULL;
static constexpr uintptr_t RVA_AMB_DIRECT_MOVR9   = 0x0035E62CULL;
static constexpr uintptr_t RVA_AMB_DIRECT_IMM     = 0x0035E62EULL;

static uint8_t* g_amb2dStub       = nullptr;
static bool     g_amb2dActive     = false;
static bool     g_amb2dInitFailed = false;
static uint8_t  g_ambOrigCall[5]  = { 0xE8, 0x7D, 0x79, 0x00, 0x00 };

static uint8_t* AllocNearExecutableStub(uintptr_t anchor, size_t size) {
    const uintptr_t gran = 0x10000ULL;
    const uintptr_t maxDelta = 0x60000000ULL;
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
            Log("callVCPD: ambient dispatch radio 3D->2D ENABLED");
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
        Log("callVCPD: ambient dispatch radio 3D->2D DISABLED");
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

static std::atomic<bool> g_stopRequested{false};

// ============================================================================
// Unified Native 911 Emergency Dispatch (Police Patrol / Fire / Medical)
// ============================================================================
namespace ems911 {
    enum ServiceIdx : int {
        SVC_POLICE  = 0,
        SVC_FIRE    = 1,
        SVC_MEDICAL = 2,
    };

    enum BtnState : int {
        BTN_NORMAL       = 0,
        BTN_EN_ROUTE     = 1,
        BTN_NO_EMERGENCY = 2,
    };

    struct PoliceState {
        bool      active            = false;
        EntityRef anchorRef{};
        uint32_t  anchorHandle      = 0;
        int32_t   incidentId        = -1;
        Vec3      targetPos{};
        ULONGLONG dispatchedMs      = 0;
        ULONGLONG lastPollMs        = 0;
        ULONGLONG lastDiagMs        = 0;
        ULONGLONG noEmergUntilMs    = 0;
        bool      sawIncidentActive = false;
    };

    struct IncidentState {
        bool      active         = false;
        int32_t   incidentId     = -1;
        EntityRef anchorRef{};
        Vec3      targetPos{};
        ULONGLONG dispatchedMs   = 0;
        ULONGLONG lastPollMs     = 0;
        ULONGLONG lastDiagMs     = 0;
        ULONGLONG lastNudgeMs    = 0;
        ULONGLONG lastImproveMs  = 0;
        float     bestUnitDist   = 9999.0f;
        ULONGLONG stalledSinceMs  = 0;
        ULONGLONG anchorRemovedMs = 0;
        ULONGLONG noEmergUntilMs  = 0;
        ULONGLONG lastFireKeepMs  = 0;
        ULONGLONG lastFirePollMs  = 0;
        bool      hasAccelerated  = false;
        bool      keepBurning     = false;
    };

    static constexpr uint64_t MODEL_FIRE_ENGINE        = 0x9F174535F0776A5BULL;
    static constexpr uint32_t MODEL_FIRE_ENGINE_PRESET = 0xC924537Cu;
    static constexpr uint64_t MODEL_FIRE_CREW[2]   = { 0x49CBEA11ECC603FCULL, 0x186203F95F2451F4ULL };
    static constexpr uint32_t SCENARIO_HOSE_WORK   = 0x15354050u;
    static constexpr uint32_t DRIVING_STYLE_NORMAL = 786603u;
    static constexpr int      MAX_FIRE_CREW        = 4;

    enum FirePhase : int {
        FIRE_IDLE     = 0,
        FIRE_EN_ROUTE = 1,
        FIRE_ON_SCENE = 2,
        FIRE_BOARDING = 3,
    };

    struct FireEngineState {
        bool      active         = false;
        FirePhase phase          = FIRE_IDLE;
        EntityRef truckRef{};
        EntityRef crew[MAX_FIRE_CREW]{};
        int       crewCount      = 0;
        bool      crewHosing[MAX_FIRE_CREW]{};
        Vec3      callPos{};
        Vec3      parkPos{};
        bool      hasFireTarget  = false;
        EntityRef targetEnt{};
        Vec3      targetFirePos{};
        int       suppressStep   = 0;
        bool      didExtinguish  = false;
        ULONGLONG dispatchedMs   = 0;
        ULONGLONG phaseStartMs   = 0;
        ULONGLONG lastPollMs     = 0;
        ULONGLONG lastDriveCmdMs = 0;
        ULONGLONG lastImproveMs  = 0;
        float     bestDist       = 9999.0f;
        ULONGLONG stalledSinceMs = 0;
        ULONGLONG targetStartMs  = 0;
        ULONGLONG lastSuppressMs = 0;
        ULONGLONG sceneQuietMs   = 0;
        ULONGLONG lastDiagMs         = 0;
        ULONGLONG lastSirenRefreshMs = 0;
        ULONGLONG noEmergUntilMs     = 0;
        bool      lightsRefreshed    = false;
    };

    static PoliceState     g_police{};
#if 0
    static FireEngineState g_fire{};
#endif
    static IncidentState   g_fireInc{};
    static IncidentState   g_med{};

    static inline float DistSq3(const Vec3& a, const Vec3& b) {
        float dx = a.x - b.x;
        float dy = a.y - b.y;
        float dz = a.z - b.z;
        return dx * dx + dy * dy + dz * dz;
    }

    static inline float Dist3(const Vec3& a, const Vec3& b) {
        return std::sqrt(DistSq3(a, b));
    }

    static bool IsAlivePed(const EntityRef& r) {
        return r.Valid() && DoesEntityExist(r) && !IsEntityDead(r) && !IsPedDeadOrDying(r);
    }

    static bool IsAliveVehicle(const EntityRef& r) {
        return r.Valid() && DoesEntityExist(r) && !IsEntityDead(r);
    }

    static int AccelerateIncidentResponse(int32_t incId, const char* tag) {
        if (!g_buildVerified || !g_fnFindIncById || incId < 0) return 0;
        void* inc = g_fnFindIncById(incId);
        uintptr_t p = reinterpret_cast<uintptr_t>(inc);
        if (p <= 0x10000) return 0;
        uintptr_t resp = 0;
        if (!SafeReadT(p + 0x2AB8, resp) || resp <= 0x10000) return 0;

        int zeroedCount = 0;
        float maxTimer = 0.0f;
        for (int k = 0; k < 14; ++k) {
            uintptr_t arrPtr = 0;
            uint16_t cnt = 0;
            if (!SafeReadT(resp + 0x10 + static_cast<uintptr_t>(k) * 0x10, arrPtr) || arrPtr <= 0x10000) continue;
            if (!SafeReadT(resp + 0x18 + static_cast<uintptr_t>(k) * 0x10, cnt) || cnt == 0) continue;
            if (cnt > 64) cnt = 64;
            for (uint16_t i = 0; i < cnt; ++i) {
                uintptr_t entry = arrPtr + static_cast<uintptr_t>(i) * 0x50;
                uint8_t active = 0;
                float timer = 0.0f;
                if (!SafeReadT(entry + 0x44, active) || active != 1) continue;
                if (!SafeReadT(entry + 0x2C, timer)) continue;
                if (std::isfinite(timer) && timer > 0.25f && timer < 600.0f &&
                    fast_mem::IsWritable(entry + 0x2C, sizeof(float))) {
                    *reinterpret_cast<float*>(entry + 0x2C) = 0.0f;
                    ++zeroedCount;
                    if (timer > maxTimer) maxTimer = timer;
                }
            }
        }
        if (zeroedCount > 0) {
            Log("callVCPD [911:%s]: accelerated dispatch (incId=%d zeroed=%d maxDelay=%.1fs)",
                tag, incId, zeroedCount, maxTimer);
        }
        return zeroedCount;
    }

    static int CountBlockingSameTypeIncidents(int32_t myIncId, int32_t myType) {
        if (!g_buildVerified || myType <= 0) return 0;
        PoolMeta lp{};
        if (!ReadPoolMeta(RVA_LAW_INCIDENT_POOL, lp) || lp.stride < 0x2C40) return 0;
        int blocking = 0;
        for (uint32_t i = 0; i < lp.count; ++i) {
            if (lp.flags > 0x10000ULL && lp.mask != 0) {
                uint32_t fl = 0;
                if (!SafeReadT(lp.flags + static_cast<uintptr_t>(i) * 4, fl)) continue;
                if ((fl & lp.mask) != lp.mask) continue;
            }
            uintptr_t zone = lp.base + static_cast<uintptr_t>(i) * lp.stride;
            int32_t zId = -1;
            int32_t zType = -1;
            if (!SafeReadT(zone + 0x2C2C, zId) || zId == myIncId) continue;
            if (!SafeReadT(zone + 0x2B58, zType) || zType != myType) continue;
            int32_t zSquad = -1;
            uint16_t zSpawn = 0;
            SafeReadT(zone + 0x2928, zSquad);
            SafeReadT(zone + 0x2918, zSpawn);
            if (zSquad != -1 || zSpawn != 0) {
                ++blocking;
            }
        }
        return blocking;
    }

    static void LogIncidentDiag(const char* tag, int32_t incId, ULONGLONG elapsedMs,
                                const Vec3* targetPos = nullptr) {
        if (!g_cfg.debug || !g_buildVerified || !g_fnFindIncById || incId < 0) return;
        void* inc = g_fnFindIncById(incId);
        uintptr_t p = reinterpret_cast<uintptr_t>(inc);
        if (p <= 0x10000) {
            Log("callVCPD [911:%s:diag] incId=%d elapsed=%llums ptr=NULL",
                tag, incId, static_cast<unsigned long long>(elapsedMs));
            return;
        }
        uint32_t flags = 0;
        int32_t incType = -1;
        uint16_t numUnits = 0;
        int32_t squad = -1;
        uintptr_t cfgPtr = 0, respPtr = 0, ctx2AA0 = 0;
        int32_t stage = -99;
        SafeReadT(p + 0x2C20, flags);
        SafeReadT(p + 0x2B58, incType);
        SafeReadT(p + 0x20, numUnits);
        SafeReadT(p + 0x2928, squad);
        SafeReadT(p + 0x2AA8, cfgPtr);
        SafeReadT(p + 0x2AB8, respPtr);
        SafeReadT(p + 0x2AA0, ctx2AA0);
        if (respPtr > 0x10000) SafeReadT(respPtr + 0x104, stage);
        int blkSame = CountBlockingSameTypeIncidents(incId, incType);
        Log("callVCPD [911:%s:diag] incId=%d elapsed=%llums type=%d flags=0x%08X numUnits=%u squad=%d stage=%d blkSame=%d cfg=0x%llX resp=0x%llX ctx2AA0=0x%llX",
            tag, incId, static_cast<unsigned long long>(elapsedMs),
            incType, flags, static_cast<unsigned>(numUnits), squad, stage, blkSame,
            static_cast<unsigned long long>(cfgPtr),
            static_cast<unsigned long long>(respPtr),
            static_cast<unsigned long long>(ctx2AA0));

        if (numUnits > 0 && g_fnGetIncEntities && g_fnBuildRef) {
            void* ents[16] = {};
            int n = g_fnGetIncEntities(inc, ents, 16);
            if (n > 0) {
                EntityRef player = GetPlayerPed();
                Vec3 pPos = (player.Valid() && DoesEntityExist(player))
                    ? NativeGetEntityCoords(player) : Vec3{};
                char line[512] = {};
                int off = std::snprintf(line, sizeof(line),
                                        "callVCPD [911:%s:units] incId=%d ents=%d",
                                        tag, incId, n);
                int logged = 0;
                for (int i = 0; i < n && logged < 4; ++i) {
                    uintptr_t eAddr = reinterpret_cast<uintptr_t>(ents[i]);
                    if (eAddr <= 0x10000) continue;
                    uint8_t etype = 0;
                    if (!SafeReadT(eAddr + 0x30, etype) || etype != 3) continue;
                    uint32_t h = 0;
                    SafeReadT(eAddr + 0x9C, h);
                    EntityRef pRef{};
                    g_fnBuildRef(ents[i], &pRef, 2);
                    if (!pRef.Valid() || !DoesEntityExist(pRef)) continue;
                    Vec3 uPos = NativeGetEntityCoords(pRef);
                    bool inVeh = NativeIsPedInAnyVehicle(pRef, false);
                    float spd = 0.0f;
                    if (inVeh) {
                        EntityRef v = NativeGetVehiclePedIsIn(pRef, false);
                        if (v.Valid()) spd = NativeGetEntitySpeed(v);
                    } else {
                        spd = NativeGetEntitySpeed(pRef);
                    }
                    float dTgt = targetPos ? Dist3(uPos, *targetPos) : -1.0f;
                    float dPlr = player.Valid() ? Dist3(uPos, pPos) : -1.0f;
                    if (off > 0 && off < static_cast<int>(sizeof(line)) - 16) {
                        off += std::snprintf(line + off, sizeof(line) - static_cast<size_t>(off),
                                             " u%d(h=0x%X inVeh=%d spd=%.1f dTgt=%.1fm dPlr=%.1fm)",
                                             logged, h, inVeh ? 1 : 0, spd, dTgt, dPlr);
                    }
                    ++logged;
                }
                if (logged > 0) {
                    Log("%s", line);
                }
            }
        }
    }

    static bool HasActiveDispatch() {
        return g_police.active || g_fireInc.active || g_med.active;
    }

    static bool IsOurVirtualAnchor(const EntityRef& ref) {
        return (g_police.anchorRef.Valid()  && ref == g_police.anchorRef) ||
               (g_fireInc.anchorRef.Valid() && ref == g_fireInc.anchorRef) ||
               (g_med.anchorRef.Valid()     && ref == g_med.anchorRef);
    }

    static Vec3 ComputeBuriedAnchorPos(const Vec3& basePos, bool forFire = false) {
        if (forFire) {
            // Bury ~2.6m underground so flame VFX stays hidden beneath road surface,
            // while clamping >= 1.2m above sea level so coastal water does not extinguish it.
            float anchorZ = basePos.z - 2.6f;
            if (anchorZ < 1.2f) {
                anchorZ = (basePos.z >= 1.2f) ? 1.2f : basePos.z;
            }
            return Vec3{ basePos.x, basePos.y, anchorZ };
        }
        float anchorZ = basePos.z + g_cfg.anchor_z_offset;
        if (basePos.z >= 2.5f && anchorZ < 0.5f) {
            anchorZ = 0.5f;
        } else if (basePos.z < 2.5f && anchorZ < basePos.z - 2.0f) {
            anchorZ = basePos.z - 2.0f;
        }
        return Vec3{ basePos.x, basePos.y, anchorZ };
    }

    static void CopyAnchorJurisdictionFromPlayer(uint32_t anchorHandle, uint32_t playerHandle) {
        if (!g_fnGetC4A || anchorHandle == 0 || playerHandle == 0) return;
        uintptr_t aC4a = reinterpret_cast<uintptr_t>(g_fnGetC4A(anchorHandle));
        uintptr_t pC4a = reinterpret_cast<uintptr_t>(g_fnGetC4A(playerHandle));
        if (aC4a <= 0x10000 || pC4a <= 0x10000) return;
        uint32_t aj0 = 0;
        SafeReadT(aC4a + 0xCC00, aj0);
        if (aj0 == 0) {
            uint32_t pj0 = 0, pj1 = 0;
            if (SafeReadT(pC4a + 0xCC00, pj0) && pj0 != 0) {
                *reinterpret_cast<uint32_t*>(aC4a + 0xCC00) = pj0;
            }
            if (SafeReadT(pC4a + 0xCC04, pj1) && pj1 != 0) {
                *reinterpret_cast<uint32_t*>(aC4a + 0xCC04) = pj1;
            }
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

        std::memcpy(report + 0x140, worldPos4, 16);
        *reinterpret_cast<uint32_t*>(report + 0xD8) = roomHash;

        report[0x15C] = 5;
        *reinterpret_cast<uint64_t*>(report + 0xE0) |= 0x8ULL;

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

    static bool SpawnAnchorPedAtPos(const EntityRef& player, const Vec3& spawnPos,
                                    bool invincible, EntityRef& outAnchor) {
        outAnchor = {0, 0};
        if (!g_buildVerified || !vh::spawnPed || !g_fnResolve || !player.Valid() || !DoesEntityExist(player)) {
            return false;
        }
        EntityRef playerCopy = player;
        uintptr_t playerObj = g_fnResolve(&playerCopy);
        uintptr_t playerVt = 0;
        if (playerObj > 0x10000) SafeReadT(playerObj, playerVt);

        uint64_t modelKey = PickLoadedCivilianModelKey(player, playerVt);
        if (modelKey == 0ULL) return false;

        alignas(16) float spawnPos4[4] = { spawnPos.x, spawnPos.y, spawnPos.z, 0.0f };
        EntityRef anchorRef{};
        if (!vh::spawnPed(modelKey, spawnPos4, 0.0f, &anchorRef) || !anchorRef.Valid() || !DoesEntityExist(anchorRef)) {
            return false;
        }
        MakeVirtualAnchorStealth(anchorRef, invincible);
        outAnchor = anchorRef;
        return true;
    }

#if 0
    static uintptr_t FindNearestActiveCFire(const Vec3& center, float maxRadius, float& outBestD2) {
        outBestD2 = maxRadius * maxRadius + 1.0f;
        uint64_t cap = 0;
        uintptr_t arrPtr = 0, maskPtr = 0;
        if (!SafeReadT(g_gameBase + RVA_CFIRE_CAP, cap) ||
            !SafeReadT(g_gameBase + RVA_CFIRE_ARRAY, arrPtr) ||
            !SafeReadT(g_gameBase + RVA_CFIRE_BITMASK, maskPtr) ||
            cap == 0 || cap > 2048 || arrPtr <= 0x10000 || maskPtr <= 0x10000) {
            return 0;
        }
        const float maxR2 = maxRadius * maxRadius;
        uintptr_t bestFire = 0;
        const uint32_t words = static_cast<uint32_t>((cap + 31ULL) >> 5);
        for (uint32_t w = 0; w < words; ++w) {
            uint32_t bits = 0;
            if (!SafeReadT(maskPtr + static_cast<uintptr_t>(w) * 4, bits) || bits == 0) continue;
            for (uint32_t b = 0; b < 32; ++b) {
                if ((bits & (1u << b)) == 0) continue;
                uint32_t idx = (w << 5) | b;
                if (idx >= cap) break;
                uintptr_t firePtr = arrPtr + static_cast<uintptr_t>(idx) * 0x250;
                uint8_t fl = 0;
                if (!SafeReadT(firePtr + 0x124, fl) || (fl & 1) == 0) continue;
                float fp[4] = {};
                if (!SafeRead(firePtr + 0x20, fp, 16)) continue;
                float d2 = DistSq3(Vec3{ fp[0], fp[1], fp[2] }, center);
                if (d2 <= maxR2 && d2 < outBestD2) {
                    outBestD2 = d2;
                    bestFire = firePtr;
                }
            }
        }
        return bestFire;
    }
#endif

    static void DispatchPolice(ULONGLONG now) {
        if (!g_buildVerified || !vh::spawnPed || !g_fnResolve || !g_fnReportInit ||
            !g_fnCrimeDescHash || !g_fnReportSetup || !g_fnConvertPos || !g_fnThreshold ||
            !g_fnReportFin || !g_fnReportCrime) {
            Log("callVCPD [911:police]: crime report pointers or spawnPed unavailable");
            g_police.noEmergUntilMs = now + 2500ULL;
            return;
        }

        EntityRef player = GetPlayerPed();
        if (!player.Valid() || !IsAlivePed(player)) {
            g_police.noEmergUntilMs = now + 2500ULL;
            return;
        }

        EntityRef playerCopy = player;
        uintptr_t playerObj = g_fnResolve(&playerCopy);
        if (!playerObj) {
            g_police.noEmergUntilMs = now + 2500ULL;
            return;
        }
        uintptr_t playerVt = 0;
        uint32_t playerHandle = 0;
        uint32_t playerRoom = 0;
        SafeReadT(playerObj, playerVt);
        SafeReadT(playerObj + 0x9C, playerHandle);
        SafeReadT(playerObj + 0xA0, playerRoom);

        alignas(16) float playerLocal4[4] = {};
        if (!SafeRead(playerObj + 0x70, playerLocal4, 16)) {
            g_police.noEmergUntilMs = now + 2500ULL;
            return;
        }
        alignas(16) float playerWorld4[4] = {};
        g_fnConvertPos(playerLocal4, playerWorld4);
        playerWorld4[3] = 0.0f;

        Vec3 rawPos{ playerWorld4[0], playerWorld4[1], playerWorld4[2] };
        Vec3 roadPos = rawPos;
        float roadHd = 0.0f;
        if (!NativeGetClosestVehicleNodeWithHeading(rawPos, roadPos, roadHd, 1)) {
            roadPos = rawPos;
        }

        uint64_t modelKey = PickLoadedCivilianModelKey(player, playerVt);
        if (modelKey == 0ULL) {
            g_police.noEmergUntilMs = now + 2500ULL;
            return;
        }

        float anchorZ = playerWorld4[2] + g_cfg.anchor_z_offset;
        if (playerWorld4[2] >= 1.5f && anchorZ < 0.5f) {
            anchorZ = 0.5f;
        } else if (playerWorld4[2] < 1.5f && anchorZ < playerWorld4[2] - 2.0f) {
            anchorZ = playerWorld4[2] - 2.0f;
        }
        alignas(16) float spawnPos4[4] = { playerWorld4[0], playerWorld4[1], anchorZ, 0.0f };

        EntityRef anchorRef{};
        if (!vh::spawnPed(modelKey, spawnPos4, 0.0f, &anchorRef) || !anchorRef.Valid() || !DoesEntityExist(anchorRef)) {
            Log("callVCPD [911:police]: spawnPed virtual anchor failed");
            g_police.noEmergUntilMs = now + 2500ULL;
            return;
        }
        MakeVirtualAnchorStealth(anchorRef, true);

        EntityRef aCopy = anchorRef;
        uintptr_t anchorObj = g_fnResolve(&aCopy);
        uint32_t anchorHandle = 0;
        void* c4a = nullptr;
        if (!anchorObj || !SafeReadT(anchorObj + 0x9C, anchorHandle) || anchorHandle == 0 ||
            !(c4a = EnsureNpcLawComponents(anchorObj, anchorHandle))) {
            Log("callVCPD [911:police]: failed to attach C4A/C40 to virtual anchor");
            DestroyVirtualAnchor(anchorRef);
            g_police.noEmergUntilMs = now + 2500ULL;
            return;
        }
        CopyAnchorJurisdictionFromPlayer(anchorHandle, playerHandle);

        EnableEmergencyScannerAudio(now, 6000ULL, "pre_911_police");

        uint32_t crimeHash = 0;
        int delta = 0;
        const int lvl = g_cfg.police_dispatch_level;
        SubmitUnknownSuspectCrimeAtPos(anchorObj, c4a, lvl, playerWorld4, playerRoom, crimeHash, delta);

        vh::scriptWait(250);
        if (g_stopRequested.load(std::memory_order_acquire) || !DoesEntityExist(anchorRef)) {
            DestroyVirtualAnchor(anchorRef);
            g_police.noEmergUntilMs = now + 2500ULL;
            return;
        }
        MakeVirtualAnchorStealth(anchorRef, true);

        bool anchorInc = NativeIsLawIncidentActive(anchorRef);
        bool usedFallback = false;
        if (!anchorInc && g_fnRaiseWanted) {
            usedFallback = true;
            g_fnRaiseWanted(reinterpret_cast<void*>(anchorObj), lvl, 0, 0, 0);
            vh::scriptWait(250);
            if (!DoesEntityExist(anchorRef)) {
                g_police.noEmergUntilMs = now + 2500ULL;
                return;
            }
            MakeVirtualAnchorStealth(anchorRef, true);
            anchorInc = NativeIsLawIncidentActive(anchorRef);
        }

        int32_t incId = -1;
        if (g_fnGetIncident && anchorHandle != 0) {
            void* inc = g_fnGetIncident(anchorHandle, 0, 0);
            if (reinterpret_cast<uintptr_t>(inc) > 0x10000) {
                SafeReadT(reinterpret_cast<uintptr_t>(inc) + 0x2C2C, incId);
            }
        }

        if (incId < 0 && !anchorInc) {
            Log("callVCPD [911:police]: virtual-anchor failed to create incident (fb=%d)", usedFallback ? 1 : 0);
            NativeEndLawResponseForPed(anchorRef);
            NativeClearCrimeRecordForPed(anchorRef);
            if (g_fnClearWanted && anchorObj > 0x10000) g_fnClearWanted(reinterpret_cast<void*>(anchorObj));
            DestroyVirtualAnchor(anchorRef);
            g_police.noEmergUntilMs = now + 2500ULL;
            return;
        }

        if (incId >= 0) {
            NativeSetIncidentDispatchEnabled(incId, true);
            AccelerateIncidentResponse(incId, "police");
        }

        g_police.active            = true;
        g_police.anchorRef         = anchorRef;
        g_police.anchorHandle      = anchorHandle;
        g_police.incidentId        = incId;
        g_police.targetPos         = roadPos;
        g_police.dispatchedMs      = now;
        g_police.lastPollMs        = now;
        g_police.lastDiagMs        = now;
        g_police.noEmergUntilMs    = 0;
        g_police.sawIncidentActive = (anchorInc || incId >= 0);

        Log("callVCPD [911:police]: virtual-anchor dispatch created lvl=%d incId=%d handle=0x%08X fb=%d crime=0x%08X delta=%d pos=(%.1f,%.1f,%.1f) anchorZ=%.1f",
            lvl, incId, anchorHandle, usedFallback ? 1 : 0, crimeHash, delta,
            roadPos.x, roadPos.y, roadPos.z, anchorZ);
        if (incId >= 0) {
            LogIncidentDiag("police", incId, 0, &g_police.targetPos);
        }
    }

    static void CancelPolice() {
        if (!g_police.active && !g_police.anchorRef.Valid() && g_police.incidentId < 0) return;
        const int32_t oldInc = g_police.incidentId;
        if (g_police.anchorRef.Valid() && DoesEntityExist(g_police.anchorRef)) {
            EntityRef copy = g_police.anchorRef;
            uintptr_t obj = g_fnResolve ? g_fnResolve(&copy) : 0;
            NativeEndLawResponseForPed(g_police.anchorRef);
            NativeClearCrimeRecordForPed(g_police.anchorRef);
            if (g_fnClearWanted && obj > 0x10000) {
                g_fnClearWanted(reinterpret_cast<void*>(obj));
            }
        }
        if (g_police.incidentId >= 0) {
            NativeDeleteIncident(g_police.incidentId);
            g_police.incidentId = -1;
        }
        DestroyVirtualAnchor(g_police.anchorRef);
        g_police.anchorHandle      = 0;
        g_police.active            = false;
        g_police.sawIncidentActive = false;
        Log("callVCPD [911:police]: cancelled virtual-anchor dispatch incId=%d", oldInc);
    }

    static void MaintainPolice(ULONGLONG now) {
        if (!g_police.active) return;

        const ULONGLONG elapsed = now - g_police.dispatchedMs;
        if ((now - g_police.lastPollMs) < 500ULL) return;
        g_police.lastPollMs = now;

        if (g_police.anchorRef.Valid() && DoesEntityExist(g_police.anchorRef)) {
            MakeVirtualAnchorStealth(g_police.anchorRef, true);
        }

        if (g_police.incidentId < 0 && g_fnGetIncident && g_police.anchorHandle != 0) {
            void* inc = g_fnGetIncident(g_police.anchorHandle, 0, 0);
            if (reinterpret_cast<uintptr_t>(inc) > 0x10000) {
                int32_t resolved = -1;
                SafeReadT(reinterpret_cast<uintptr_t>(inc) + 0x2C2C, resolved);
                if (resolved >= 0) {
                    g_police.incidentId = resolved;
                    NativeSetIncidentDispatchEnabled(resolved, true);
                    AccelerateIncidentResponse(resolved, "police");
                }
            }
        }

        uint16_t numUnits = 0;
        if (g_police.incidentId >= 0 && g_fnFindIncById) {
            void* inc = g_fnFindIncById(g_police.incidentId);
            if (reinterpret_cast<uintptr_t>(inc) > 0x10000) {
                SafeReadT(reinterpret_cast<uintptr_t>(inc) + 0x20, numUnits);
            }
        }
        if (g_police.incidentId >= 0 && (elapsed <= 15000ULL || numUnits == 0)) {
            AccelerateIncidentResponse(g_police.incidentId, "police");
        }

        bool incActive = (g_police.anchorRef.Valid() && DoesEntityExist(g_police.anchorRef) &&
                          NativeIsLawIncidentActive(g_police.anchorRef)) ||
                         (g_police.incidentId >= 0 && NativeIsIncidentValid(g_police.incidentId, 0));
        if (incActive) {
            g_police.sawIncidentActive = true;
        }

        bool expired = (g_police.sawIncidentActive && !incActive && elapsed > 4000ULL) ||
                       (!g_police.sawIncidentActive && elapsed > 20000ULL) ||
                       (elapsed > 180000ULL);
        if (expired) {
            Log("callVCPD [911:police]: incident ended naturally (incId=%d elapsed=%llums sawInc=%d active=%d)",
                g_police.incidentId, static_cast<unsigned long long>(elapsed),
                g_police.sawIncidentActive ? 1 : 0, incActive ? 1 : 0);
            CancelPolice();
            return;
        }

        if ((now - g_police.lastDiagMs) >= 5000ULL && g_police.incidentId >= 0) {
            g_police.lastDiagMs = now;
            LogIncidentDiag("police", g_police.incidentId, elapsed, &g_police.targetPos);
        }
    }

    struct EntityCand {
        EntityRef ref{};
        int       priority = 0;
        float     distSq   = 0.0f;
        uint32_t  handle   = 0;
        bool      isDead   = false;
    };

    static void SortCandidates(EntityCand* arr, int count) {
        for (int i = 0; i < count; ++i) {
            for (int j = i + 1; j < count; ++j) {
                if (arr[j].priority < arr[i].priority ||
                    (arr[j].priority == arr[i].priority && arr[j].distSq < arr[i].distSq)) {
                    EntityCand tmp = arr[i];
                    arr[i] = arr[j];
                    arr[j] = tmp;
                }
            }
        }
    }

#if 0 // Legacy manual 4-seat fire engine temporarily disabled for pure native fire incident test
    static bool ReadPathNodeInfo(uintptr_t pathFind, uint32_t nodeId, Vec3& outPos,
                                 uint16_t& outMyRegion, int16_t& outFirstLink, uint8_t& outNumLinks) {
        if (nodeId == 0 || nodeId == 0xFFFFFFFFu) return false;
        const uint32_t regionId = nodeId & 0xFFFFu;
        const uint32_t nodeIdx  = nodeId >> 16;
        if (regionId == 0xFFFFu || regionId > 0x12BFu) return false;

        uintptr_t region = 0;
        if (!SafeReadT(pathFind + 0xC30ULL + static_cast<uintptr_t>(regionId) * 8ULL, region) ||
            region <= 0x10000ULL) {
            return false;
        }
        uint16_t nodeCount = 0;
        if (!SafeReadT(region + 0x08ULL, nodeCount) || nodeCount == 0 || nodeIdx >= nodeCount) {
            return false;
        }
        uintptr_t nodesBase = 0;
        if (!SafeReadT(region + 0x00ULL, nodesBase) || nodesBase <= 0x10000ULL) {
            return false;
        }
        const uintptr_t nodeAddr = nodesBase + static_cast<uintptr_t>(nodeIdx) * 0x34ULL;
        float xyz[3] = {};
        if (!SafeRead(nodeAddr + 0x00ULL, xyz, sizeof(xyz))) return false;
        if (!std::isfinite(xyz[0]) || !std::isfinite(xyz[1]) || !std::isfinite(xyz[2])) return false;

        uint16_t myRegion = 0;
        int16_t firstLink = -1;
        uint8_t numLinks  = 0;
        if (!SafeReadT(nodeAddr + 0x14ULL, myRegion) ||
            !SafeReadT(nodeAddr + 0x26ULL, firstLink) ||
            !SafeReadT(nodeAddr + 0x2CULL, numLinks)) {
            return false;
        }
        outPos       = Vec3{xyz[0], xyz[1], xyz[2]};
        outMyRegion  = myRegion;
        outFirstLink = firstLink;
        outNumLinks  = numLinks;
        return true;
    }

    static bool PickFireSpawnNodeByNavDist(const Vec3& callPos, const Vec3& parkPos,
                                           Vec3& outPos, float& outHeading, float& outNavDist) {
        static constexpr float kPi = 3.14159265f;
        static constexpr int   kMaxNodes = 256;
        static constexpr float kMaxSearchDist = 260.0f;

        uintptr_t pathFind = 0;
        if (!SafeReadT(g_gameBase + RVA_PATHFIND_PTR, pathFind) || pathFind <= 0x10000ULL) {
            Log("callVCPD [911:fire:nav]: failed pathFind=0x%llX", (unsigned long long)pathFind);
            return false;
        }

        uint32_t destNodeId = 0;
        Vec3 destPos{};
        uint32_t fallbackDestId = 0;
        Vec3 fallbackDestPos{};
        for (int nth = 1; nth <= 6; ++nth) {
            uint32_t nid = NativeGetNthClosestVehicleNodeIdWithHeading(parkPos, nth, 1);
            if (nid == 0 || nid == 0xFFFFFFFFu) continue;
            Vec3 nPos{};
            uint16_t reg = 0;
            int16_t first = -1;
            uint8_t num = 0;
            if (!ReadPathNodeInfo(pathFind, nid, nPos, reg, first, num)) continue;
            if (fallbackDestId == 0) {
                fallbackDestId  = nid;
                fallbackDestPos = nPos;
            }
            if (std::fabs(nPos.z - callPos.z) <= 5.0f && Dist3(nPos, parkPos) <= 45.0f) {
                destNodeId = nid;
                destPos    = nPos;
                break;
            }
        }
        if (destNodeId == 0) {
            if (fallbackDestId == 0) {
                Log("callVCPD [911:fire:nav]: failed destNodeId=0 near (%.1f,%.1f,%.1f)", parkPos.x, parkPos.y, parkPos.z);
                return false;
            }
            destNodeId = fallbackDestId;
            destPos    = fallbackDestPos;
        }

        struct NodeRec {
            uint32_t id;
            uint32_t nextId;
            Vec3     pos;
            float    dist;
            bool     settled;
        };

        auto runSearch = [&](bool requireBackwardLanes) -> bool {
            NodeRec nodes[kMaxNodes]{};
            int count = 1;
            nodes[0] = { destNodeId, destNodeId, destPos, 0.0f, false };

            while (true) {
                int bestIdx = -1;
                float bestD = kMaxSearchDist + 1.0f;
                for (int i = 0; i < count; ++i) {
                    if (!nodes[i].settled && nodes[i].dist < bestD) {
                        bestD = nodes[i].dist;
                        bestIdx = i;
                    }
                }
                if (bestIdx < 0 || bestD > kMaxSearchDist) break;
                nodes[bestIdx].settled = true;

                Vec3 curPos{};
                uint16_t myRegion = 0;
                int16_t firstLink = -1;
                uint8_t numLinks = 0;
                if (!ReadPathNodeInfo(pathFind, nodes[bestIdx].id, curPos, myRegion, firstLink, numLinks)) {
                    continue;
                }
                if (firstLink < 0 || numLinks == 0 || numLinks > 32 || myRegion > 0x12BFu) {
                    continue;
                }
                uintptr_t myRegionPtr = 0;
                if (!SafeReadT(pathFind + 0xC30ULL + static_cast<uintptr_t>(myRegion) * 8ULL, myRegionPtr) ||
                    myRegionPtr <= 0x10000ULL) {
                    continue;
                }
                uintptr_t linksBase = 0;
                if (!SafeReadT(myRegionPtr + 0x10ULL, linksBase) || linksBase <= 0x10000ULL) {
                    continue;
                }

                for (uint8_t k = 0; k < numLinks; ++k) {
                    const uintptr_t linkAddr = linksBase + static_cast<uintptr_t>(firstLink + k) * 0x20ULL;
                    uint32_t nbId = 0;
                    uint8_t lanesFwd = 0, lanesBwd = 0;
                    if (!SafeReadT(linkAddr + 0x04ULL, nbId) ||
                        !SafeReadT(linkAddr + 0x1AULL, lanesFwd) ||
                        !SafeReadT(linkAddr + 0x1BULL, lanesBwd)) {
                        continue;
                    }
                    if (requireBackwardLanes) {
                        if (lanesBwd == 0) continue;
                    } else {
                        if (lanesFwd == 0 && lanesBwd == 0) continue;
                    }

                    Vec3 nbPos{};
                    uint16_t nbReg = 0;
                    int16_t nbFirst = -1;
                    uint8_t nbNum = 0;
                    if (!ReadPathNodeInfo(pathFind, nbId, nbPos, nbReg, nbFirst, nbNum)) continue;

                    const float edgeLen = Dist3(nodes[bestIdx].pos, nbPos);
                    if (edgeLen <= 0.1f || edgeLen >= 250.0f) continue;

                    const float nd = nodes[bestIdx].dist + edgeLen;
                    if (nd > kMaxSearchDist) continue;

                    int existing = -1;
                    for (int i = 0; i < count; ++i) {
                        if (nodes[i].id == nbId) {
                            existing = i;
                            break;
                        }
                    }
                    if (existing >= 0) {
                        if (!nodes[existing].settled && nd < nodes[existing].dist) {
                            nodes[existing].dist   = nd;
                            nodes[existing].nextId = nodes[bestIdx].id;
                        }
                    } else if (count < kMaxNodes) {
                        nodes[count++] = { nbId, nodes[bestIdx].id, nbPos, nd, false };
                    }
                }
            }

            const float targetNav = 170.0f + static_cast<float>((GetTickCount64() >> 4) % 41ULL);
            auto pickBand = [&](float minNav, float maxNav) -> int {
                int best = -1;
                float bestScore = 1e9f;
                for (int i = 1; i < count; ++i) {
                    if (!nodes[i].settled) continue;
                    if (nodes[i].dist < minNav || nodes[i].dist > maxNav) continue;
                    const float dx = nodes[i].pos.x - callPos.x;
                    const float dy = nodes[i].pos.y - callPos.y;
                    if ((dx * dx + dy * dy) < (75.0f * 75.0f)) continue;
                    if (!NativeGetVehicleNodeIsGpsAllowed(nodes[i].id)) continue;
                    if (NativeGetVehicleNodeIsSwitchedOff(nodes[i].id)) continue;

                    const float score = std::fabs(nodes[i].dist - targetNav) +
                                        (std::fabs(nodes[i].pos.z - callPos.z) > 15.0f ? 40.0f : 0.0f);
                    if (score < bestScore) {
                        bestScore = score;
                        best = i;
                    }
                }
                return best;
            };

            int winIdx = pickBand(150.0f, 230.0f);
            if (winIdx < 0) winIdx = pickBand(120.0f, 260.0f);
            if (winIdx < 0) {
                float maxD = 0.0f;
                for (int i = 0; i < count; ++i) {
                    if (nodes[i].settled && nodes[i].dist > maxD) maxD = nodes[i].dist;
                }
                Log("callVCPD [911:fire:nav]: no cand reqBwd=%d count=%d maxD=%.1fm destId=0x%08X",
                    requireBackwardLanes ? 1 : 0, count, maxD, destNodeId);
                return false;
            }

            const NodeRec& win = nodes[winIdx];
            Vec3 nextPos = destPos;
            for (int i = 0; i < count; ++i) {
                if (nodes[i].id == win.nextId) {
                    nextPos = nodes[i].pos;
                    break;
                }
            }

            float fbHeading = std::atan2(-(nextPos.x - win.pos.x), nextPos.y - win.pos.y) * (180.0f / kPi);
            if (fbHeading < 0.0f) fbHeading += 360.0f;

            Vec3 spPos{};
            float spHd = 0.0f;
            if (NativeGetSpawnCoordsForVehicleNode(win.id, nextPos, spPos, spHd) &&
                Dist3(spPos, win.pos) <= 35.0f) {
                outPos = spPos;
                outHeading = std::fmod(spHd, 360.0f);
                if (outHeading < 0.0f) outHeading += 360.0f;
            } else {
                outPos = win.pos;
                outHeading = fbHeading;
            }

            const float hRad = outHeading * (kPi / 180.0f);
            const float fx = -std::sin(hRad);
            const float fy =  std::cos(hRad);
            if ((fx * (nextPos.x - win.pos.x) + fy * (nextPos.y - win.pos.y)) < 0.0f) {
                outHeading = std::fmod(outHeading + 180.0f, 360.0f);
                if (outHeading < 0.0f) outHeading += 360.0f;
            }
            outNavDist = win.dist;
            return true;
        };

        if (runSearch(true)) return true;
        return runSearch(false);
    }

    static bool PickFireSpawnNode(const Vec3& origin, Vec3& outPos, float& outHeading) {
        static constexpr float kPi = 3.14159265f;
        static constexpr float kRadii[5] = { 190.0f, 170.0f, 210.0f, 160.0f, 220.0f };
        const int angleOffset = static_cast<int>(GetTickCount64() & 15ULL);

        auto searchPass = [&](float minDist, float maxDist) -> bool {
            bool found = false;
            float bestScore = 1e9f;
            for (int rIdx = 0; rIdx < 5; ++rIdx) {
                const float r = kRadii[rIdx];
                for (int k = 0; k < 16; ++k) {
                    const float angle = (static_cast<float>((k + angleOffset) & 15) / 16.0f) * (2.0f * kPi);
                    Vec3 sample{
                        origin.x + std::cos(angle) * r,
                        origin.y + std::sin(angle) * r,
                        origin.z
                    };
                    Vec3 nodePos{};
                    float nodeHd = 0.0f;
                    if (!NativeGetClosestVehicleNodeWithHeading(sample, nodePos, nodeHd, 1)) continue;
                    if (!std::isfinite(nodePos.x) || !std::isfinite(nodePos.y) || !std::isfinite(nodePos.z)) continue;
                    if (std::fabs(nodePos.z - origin.z) > 12.0f) continue;
                    const float dx = nodePos.x - origin.x;
                    const float dy = nodePos.y - origin.y;
                    const float d = std::sqrt(dx * dx + dy * dy);
                    if (d < minDist || d > maxDist) continue;
                    const float score = std::fabs(d - 190.0f);
                    if (score < bestScore) {
                        bestScore = score;
                        outPos = nodePos;
                        const float hRad = nodeHd * (kPi / 180.0f);
                        const float fx = -std::sin(hRad);
                        const float fy =  std::cos(hRad);
                        const float toOx = origin.x - nodePos.x;
                        const float toOy = origin.y - nodePos.y;
                        if ((fx * toOx + fy * toOy) < 0.0f) {
                            nodeHd = std::fmod(nodeHd + 180.0f, 360.0f);
                            if (nodeHd < 0.0f) nodeHd += 360.0f;
                        }
                        outHeading = nodeHd;
                        found = true;
                    }
                }
                if (found) return true;
            }
            return found;
        };

        if (searchPass(150.0f, 230.0f)) return true;
        return searchPass(120.0f, 260.0f);
    }

    static bool FindSceneFireTarget(const Vec3& center, float radius, Vec3& outPos, EntityRef& outEnt) {
        outPos = Vec3{};
        outEnt = {0, 0};
        const float maxR2 = radius * radius;
        float bestD2 = maxR2 + 1.0f;

        if (g_fnVehSpatialQuery && g_fnVehResolveEntry && g_fnBuildVehRef) {
            void* spatialMgr = nullptr;
            if (SafeReadT(g_gameBase + RVA_VEH_SPATIAL_MGR, spatialMgr) &&
                reinterpret_cast<uintptr_t>(spatialMgr) > 0x10000) {
                alignas(16) float pos4[4] = { center.x, center.y, center.z, 0.0f };
                static VehSpatialEntry s_entries[128];
                int n = g_fnVehSpatialQuery(spatialMgr, pos4, radius, s_entries, 128, false);
                if (n > 128) n = 128;
                for (int i = 0; i < n; ++i) {
                    if (s_entries[i].nodePtr <= 0x10000) continue;
                    uintptr_t key = 0;
                    if (!SafeReadT(s_entries[i].nodePtr - 0x6F4, key) || key == 0) continue;
                    void* vehObj = g_fnVehResolveEntry(key);
                    uintptr_t vehAddr = reinterpret_cast<uintptr_t>(vehObj);
                    if (vehAddr <= 0x10000) continue;
                    uint8_t etype = 0;
                    if (!SafeReadT(vehAddr + 0x30, etype) || etype != 2) continue;
                    EntityRef vRef{};
                    g_fnBuildVehRef(vehObj, &vRef, 2);
                    if (!vRef.Valid() || !DoesEntityExist(vRef) || vRef == g_fire.truckRef) continue;
                    if (!NativeIsEntityOnFire(vRef)) continue;
                    if (s_entries[i].distSq < bestD2) {
                        bestD2 = s_entries[i].distSq;
                        outEnt = vRef;
                        outPos = NativeGetEntityCoords(vRef);
                    }
                }
            }
        }

        PoolMeta pp{};
        if (g_fnBuildRef && ReadPoolMeta(RVA_PED_POOL, pp)) {
            const EntityRef player = GetPlayerPed();
            const uint32_t limit = pp.count < 1024u ? pp.count : 1024u;
            for (uint32_t i = 0; i < limit; ++i) {
                if (pp.flags > 0x10000ULL && pp.mask != 0) {
                    uint32_t fl = 0;
                    if (!SafeReadT(pp.flags + static_cast<uintptr_t>(i) * 4, fl)) continue;
                    if ((fl & pp.mask) != pp.mask) continue;
                }
                uintptr_t pedObj = pp.base + static_cast<uintptr_t>(i) * pp.stride;
                EntityRef pRef{};
                g_fnBuildRef(reinterpret_cast<void*>(pedObj), &pRef, 2);
                if (!pRef.Valid() || !DoesEntityExist(pRef)) continue;
                if (pRef == player || IsOurVirtualAnchor(pRef) || IsOurFireCrew(pRef)) continue;
                if (!NativeIsEntityOnFire(pRef)) continue;
                Vec3 pPos = NativeGetEntityCoords(pRef);
                float d2 = DistSq3(pPos, center);
                if (d2 <= maxR2 && d2 < bestD2) {
                    bestD2 = d2;
                    outEnt = pRef;
                    outPos = pPos;
                }
            }
        }

        if (outEnt.Valid()) return true;

        float cfD2 = 0.0f;
        uintptr_t firePtr = FindNearestActiveCFire(center, radius, cfD2);
        if (firePtr != 0) {
            float fp[4] = {};
            if (SafeRead(firePtr + 0x20, fp, 16)) {
                outPos = Vec3{ fp[0], fp[1], fp[2] };
                outEnt = {0, 0};
                return true;
            }
        }

        if (NativeGetNumberOfFiresInRange(center, radius) > 0) {
            Vec3 closest{};
            if (NativeGetClosestFirePos(center, closest) && Dist3(closest, center) <= (radius + 5.0f)) {
                outPos = closest;
                outEnt = {0, 0};
                return true;
            }
        }
        return false;
    }

    static void ReleaseAndDepartFireUnit(const char* reason, bool immediateWander) {
        if (g_fire.truckRef.Valid() && DoesEntityExist(g_fire.truckRef)) {
            NativeSetVehicleSiren(g_fire.truckRef, false, false);
            if (immediateWander && g_fire.crewCount > 0 &&
                IsAlivePed(g_fire.crew[0]) && IsAliveVehicle(g_fire.truckRef) &&
                NativeIsPedInAnyVehicle(g_fire.crew[0], false) &&
                NativeGetVehiclePedIsIn(g_fire.crew[0], false) == g_fire.truckRef) {
                NativeTaskVehicleDriveWander(g_fire.crew[0], g_fire.truckRef, 15.0f, DRIVING_STYLE_NORMAL);
            }
        }
        for (int i = 0; i < g_fire.crewCount && i < MAX_FIRE_CREW; ++i) {
            if (g_fire.crew[i].Valid() && DoesEntityExist(g_fire.crew[i])) {
                NativeSetBlockingNonTempEvents(g_fire.crew[i], false);
                NativeSetEntityAsNoLongerNeeded(g_fire.crew[i]);
            }
        }
        if (g_fire.truckRef.Valid() && DoesEntityExist(g_fire.truckRef)) {
            NativeSetEntityLoadCollisionFlag(g_fire.truckRef, false);
            NativeSetEntityAsNoLongerNeeded(g_fire.truckRef);
        }
        g_fire = {};
        Log("callVCPD [911:fire]: unit released (%s)", reason ? reason : "?");
    }

    static void LogFireSirenDiag(const char* tag, const EntityRef& veh) {
        if (!g_cfg.debug || !veh.Valid() || !DoesEntityExist(veh)) return;
        const int sirenOn = NativeIsVehicleSirenOn(veh) ? 1 : 0;
        const int audioOn = NativeIsVehicleSirenAudioOn(veh) ? 1 : 0;
        const int inSt0   = NativeIsVehicleInSirenState(veh, false) ? 1 : 0;
        const int inSt1   = NativeIsVehicleInSirenState(veh, true) ? 1 : 0;
        uintptr_t emergComp = 0;
        uint8_t b60 = 0;
        uintptr_t flagComp = 0;
        uint32_t f18 = 0;
        if (g_fnResolve) {
            EntityRef copy = veh;
            uintptr_t vehObj = g_fnResolve(&copy);
            uint32_t entId = 0;
            if (vehObj > 0x10000ULL && SafeReadT(vehObj + 0x9CULL, entId) && entId != 0) {
                if (g_fnGetEmergSirenComp) {
                    emergComp = reinterpret_cast<uintptr_t>(g_fnGetEmergSirenComp(entId));
                    if (emergComp > 0x10000ULL) SafeReadT(emergComp + 0x60ULL, b60);
                }
                if (g_fnGetSirenFlagComp) {
                    flagComp = reinterpret_cast<uintptr_t>(g_fnGetSirenFlagComp(entId));
                    if (flagComp > 0x10000ULL) SafeReadT(flagComp + 0x18ULL, f18);
                }
            }
        }
        Log("callVCPD [911:fire:siren:%s] sirenOn=%d audioOn=%d inSt0=%d inSt1=%d emergComp=0x%llX b60=0x%02X st=%u flagComp=0x%llX f18=0x%08X",
            tag ? tag : "?", sirenOn, audioOn, inSt0, inSt1,
            (unsigned long long)emergComp, (unsigned)b60, (unsigned)((b60 >> 3) & 7u),
            (unsigned long long)flagComp, (unsigned)f18);
    }

    static void DispatchFire(ULONGLONG now) {
        if (!vh::spawnVehicle || !vh::spawnPed || !g_buildVerified) {
            Log("callVCPD [911:fire]: spawnVehicle/spawnPed unavailable");
            g_fire.noEmergUntilMs = now + 2500ULL;
            return;
        }
        EntityRef player = GetPlayerPed();
        if (!player.Valid() || !IsAlivePed(player)) {
            g_fire.noEmergUntilMs = now + 2500ULL;
            return;
        }

        const Vec3 callPos = NativeGetEntityCoords(player);
        Vec3 parkPos = callPos;
        Vec3 nearRoad{};
        float nearHd = 0.0f;
        if (NativeGetClosestVehicleNodeWithHeading(callPos, nearRoad, nearHd, 1) &&
            Dist3(nearRoad, callPos) <= 35.0f &&
            std::fabs(nearRoad.z - callPos.z) <= 5.0f) {
            parkPos = nearRoad;
        }

        Vec3 spawnPos{};
        float spawnHeading = 0.0f;
        float spawnNavDist = -1.0f;
        if (!PickFireSpawnNodeByNavDist(callPos, parkPos, spawnPos, spawnHeading, spawnNavDist)) {
            if (!PickFireSpawnNode(callPos, spawnPos, spawnHeading)) {
                Log("callVCPD [911:fire]: no valid road spawn node within 150-230m");
                g_fire.noEmergUntilMs = now + 2500ULL;
                return;
            }
        }

        alignas(16) float truckPos4[4] = { spawnPos.x, spawnPos.y, spawnPos.z + 0.5f, 0.0f };
        EntityRef truckRef{};
        if (!vh::spawnVehicle(MODEL_FIRE_ENGINE, truckPos4, spawnHeading, &truckRef) ||
            !truckRef.Valid() || !DoesEntityExist(truckRef)) {
            Log("callVCPD [911:fire]: spawnVehicle failed for fire engine at (%.1f,%.1f,%.1f)",
                spawnPos.x, spawnPos.y, spawnPos.z);
            g_fire.noEmergUntilMs = now + 2500ULL;
            return;
        }

        NativeApplyVehiclePresetByHash(truckRef, MODEL_FIRE_ENGINE_PRESET);
        vh::scriptWait(50);
        if (g_stopRequested.load(std::memory_order_acquire) || !DoesEntityExist(truckRef)) {
            if (DoesEntityExist(truckRef)) NativeSetEntityAsNoLongerNeeded(truckRef);
            return;
        }

        NativeSetEntityLoadCollisionFlag(truckRef, true);
        NativeSetEntityShouldFreezeWaitingOnCollision(truckRef, false);
        NativeSetVehicleOnGroundProperly(truckRef);
        NativeSetEntityVisible(truckRef, true);
        NativeSetEntityAlpha(truckRef, 255);
        NativeSetEntityAsMissionEntity(truckRef, true, true);
        NativeSetVehicleEngineOn(truckRef, true, true, false);
        NativeSetVehicleSiren(truckRef, true);

        int maxPass = NativeGetVehicleMaxPassengers(truckRef);
        int targetCrew = maxPass + 1;
        if (targetCrew < MAX_FIRE_CREW) targetCrew = MAX_FIRE_CREW;
        if (targetCrew > MAX_FIRE_CREW) targetCrew = MAX_FIRE_CREW;

        uint64_t fallbackPedModel = 0ULL;
        if (g_fnResolve) {
            EntityRef playerCopy = player;
            uintptr_t playerObj = g_fnResolve(&playerCopy);
            uintptr_t playerVt = 0;
            if (playerObj > 0x10000) SafeReadT(playerObj, playerVt);
            fallbackPedModel = PickLoadedCivilianModelKey(player, playerVt);
        }

        EntityRef spawnedCrew[MAX_FIRE_CREW]{};
        int crewCount = 0;
        for (int i = 0; i < targetCrew; ++i) {
            const float offX = static_cast<float>(i - 1) * 1.4f;
            alignas(16) float pPos4[4] = { spawnPos.x + offX, spawnPos.y + 2.0f, spawnPos.z + 0.4f, 0.0f };
            EntityRef pRef{};
            uint64_t primaryModel = MODEL_FIRE_CREW[i & 1];
            bool ok = (vh::spawnPed(primaryModel, pPos4, spawnHeading, &pRef) != 0) &&
                      pRef.Valid() && DoesEntityExist(pRef);
            if (!ok && fallbackPedModel != 0ULL) {
                pRef = {0, 0};
                ok = (vh::spawnPed(fallbackPedModel, pPos4, spawnHeading, &pRef) != 0) &&
                     pRef.Valid() && DoesEntityExist(pRef);
            }
            if (!ok) continue;
            NativeSetEntityVisible(pRef, true);
            NativeSetEntityAlpha(pRef, 255);
            NativeSetEntityAsMissionEntity(pRef, true, true);
            NativeSetBlockingNonTempEvents(pRef, true);
            NativeSetPedIntoVehicle(pRef, truckRef, i - 1);
            spawnedCrew[crewCount++] = pRef;
        }

        if (crewCount == 0 || !spawnedCrew[0].Valid()) {
            NativeSetEntityLoadCollisionFlag(truckRef, false);
            NativeSetEntityAsNoLongerNeeded(truckRef);
            Log("callVCPD [911:fire]: failed to spawn fire crew");
            g_fire.noEmergUntilMs = now + 2500ULL;
            return;
        }

        vh::scriptWait(100);
        if (g_stopRequested.load(std::memory_order_acquire) || !DoesEntityExist(truckRef)) {
            for (int i = 0; i < crewCount; ++i) {
                if (spawnedCrew[i].Valid() && DoesEntityExist(spawnedCrew[i])) {
                    NativeSetEntityAsNoLongerNeeded(spawnedCrew[i]);
                }
            }
            if (DoesEntityExist(truckRef)) {
                NativeSetEntityLoadCollisionFlag(truckRef, false);
                NativeSetEntityAsNoLongerNeeded(truckRef);
            }
            return;
        }

        for (int i = 0; i < crewCount; ++i) {
            if (spawnedCrew[i].Valid() && DoesEntityExist(spawnedCrew[i]) &&
                !NativeIsPedInAnyVehicle(spawnedCrew[i], false)) {
                NativeSetPedIntoVehicle(spawnedCrew[i], truckRef, i - 1);
            }
        }

        NativeSetVehicleSiren(truckRef, true, true);
        LogFireSirenDiag("after_spawn", truckRef);
        NativeTaskVehicleDriveToCoord(spawnedCrew[0], truckRef, parkPos,
                                      28.0f, DRIVING_STYLE_EMERGENCY, 10.0f);
        NativeSetVehicleForwardSpeed(truckRef, 5.0f);

        const ULONGLONG curNow = GetTickCount64();
        EnableEmergencyScannerAudio(curNow, 6000ULL, "pre_911_fire");

        g_fire = {};
        g_fire.active         = true;
        g_fire.phase          = FIRE_EN_ROUTE;
        g_fire.truckRef       = truckRef;
        g_fire.crewCount      = crewCount;
        for (int i = 0; i < crewCount; ++i) g_fire.crew[i] = spawnedCrew[i];
        g_fire.callPos        = callPos;
        g_fire.parkPos        = parkPos;
        g_fire.dispatchedMs   = curNow;
        g_fire.phaseStartMs   = curNow;
        g_fire.lastPollMs     = curNow;
        g_fire.lastDriveCmdMs = curNow;
        g_fire.lastImproveMs  = curNow;
        g_fire.bestDist       = Dist3(spawnPos, parkPos);
        g_fire.lastDiagMs     = curNow;

        Log("callVCPD [911:fire]: dispatched 4-seat fire engine (crew=%d navDist=%.1fm straightDist=%.1fm callPos=(%.1f,%.1f,%.1f) parkPos=(%.1f,%.1f,%.1f))",
            crewCount, spawnNavDist, Dist3(spawnPos, callPos),
            callPos.x, callPos.y, callPos.z,
            parkPos.x, parkPos.y, parkPos.z);
    }

    static void CancelFire() {
        if (!g_fire.active) return;
        bool driverInTruck = (g_fire.crewCount > 0 && IsAlivePed(g_fire.crew[0]) &&
                              IsAliveVehicle(g_fire.truckRef) &&
                              NativeIsPedInAnyVehicle(g_fire.crew[0], false) &&
                              NativeGetVehiclePedIsIn(g_fire.crew[0], false) == g_fire.truckRef);
        ReleaseAndDepartFireUnit("cancelled", driverInTruck);
    }

    static void MaintainFire(ULONGLONG now) {
        if (!g_fire.active) return;
        if ((now - g_fire.lastPollMs) < 500ULL) return;
        g_fire.lastPollMs = now;

        const ULONGLONG totalElapsed = now - g_fire.dispatchedMs;
        if (totalElapsed >= 180000ULL) {
            ReleaseAndDepartFireUnit("max_lifetime", true);
            return;
        }
        if (!IsAliveVehicle(g_fire.truckRef)) {
            ReleaseAndDepartFireUnit("truck_lost", false);
            return;
        }
        int aliveCrew = 0;
        for (int i = 0; i < g_fire.crewCount; ++i) {
            if (IsAlivePed(g_fire.crew[i])) ++aliveCrew;
        }
        if (aliveCrew == 0) {
            ReleaseAndDepartFireUnit("crew_lost", false);
            return;
        }

        const Vec3 truckPos = NativeGetEntityCoords(g_fire.truckRef);
        const float dCall = Dist3(truckPos, g_fire.callPos);
        const float dPark = Dist3(truckPos, g_fire.parkPos);
        const float spd   = NativeGetEntitySpeed(g_fire.truckRef);

        if (g_fire.phase == FIRE_EN_ROUTE) {
            const ULONGLONG phaseElapsed = now - g_fire.phaseStartMs;
            if (!g_fire.lightsRefreshed && phaseElapsed >= 1500ULL) {
                NativeSetVehicleSiren(g_fire.truckRef, true, true);
                g_fire.lightsRefreshed = true;
                g_fire.lastSirenRefreshMs = now;
                LogFireSirenDiag("refresh_1500ms", g_fire.truckRef);
            } else if (g_fire.lightsRefreshed && !NativeIsVehicleSirenOn(g_fire.truckRef) && (now - g_fire.lastSirenRefreshMs) >= 2000ULL) {
                NativeSetVehicleSiren(g_fire.truckRef, true, true);
                g_fire.lastSirenRefreshMs = now;
                LogFireSirenDiag("reapply_off", g_fire.truckRef);
            }
            if (dCall <= 22.0f || dPark <= 14.0f ||
                (dCall <= 30.0f && spd < 0.8f && phaseElapsed >= 8000ULL)) {
                g_fire.phase        = FIRE_ON_SCENE;
                g_fire.phaseStartMs = now;
                g_fire.sceneQuietMs = 0;
                NativeSetVehicleSiren(g_fire.truckRef, true, false);
                for (int i = 0; i < g_fire.crewCount; ++i) {
                    if (IsAlivePed(g_fire.crew[i]) && NativeIsPedInAnyVehicle(g_fire.crew[i], false)) {
                        NativeTaskLeaveAnyVehicle(g_fire.crew[i], 0, 0);
                    }
                }
                Log("callVCPD [911:fire]: arrived at call location (dCall=%.1fm dPark=%.1fm)", dCall, dPark);
                return;
            }
            if (phaseElapsed >= 95000ULL) {
                ReleaseAndDepartFireUnit("route_timeout", true);
                return;
            }
            if (dPark + 2.0f < g_fire.bestDist) {
                const bool crossedNear = (g_fire.bestDist > 110.0f && dPark <= 110.0f);
                g_fire.bestDist = dPark;
                g_fire.lastImproveMs = now;
                if (crossedNear && IsAlivePed(g_fire.crew[0])) {
                    NativeTaskVehicleDriveToCoord(g_fire.crew[0], g_fire.truckRef, g_fire.parkPos,
                                                  28.0f, DRIVING_STYLE_EMERGENCY, 10.0f);
                    g_fire.lastDriveCmdMs = now;
                }
            }
            if (dPark > 20.0f && spd < 1.0f) {
                if (g_fire.stalledSinceMs == 0) g_fire.stalledSinceMs = now;
            } else {
                g_fire.stalledSinceMs = 0;
            }
            if (dPark > 20.0f && g_fire.stalledSinceMs != 0 &&
                (now - g_fire.stalledSinceMs) >= 7000ULL &&
                (now - g_fire.lastImproveMs) >= 7000ULL &&
                (now - g_fire.lastDriveCmdMs) >= 8000ULL &&
                IsAlivePed(g_fire.crew[0])) {
                NativeSetVehicleSiren(g_fire.truckRef, true, true);
                NativeTaskVehicleDriveToCoord(g_fire.crew[0], g_fire.truckRef, g_fire.parkPos,
                                              28.0f, DRIVING_STYLE_EMERGENCY, 10.0f);
                g_fire.lastDriveCmdMs = now;
                g_fire.stalledSinceMs = 0;
                Log("callVCPD [911:fire]: reissued drive command (dPark=%.1fm spd=%.1f)", dPark, spd);
            }
            if ((now - g_fire.lastDiagMs) >= 5000ULL) {
                g_fire.lastDiagMs = now;
                Log("callVCPD [911:fire:diag] phase=en_route dCall=%.1fm dPark=%.1fm spd=%.1f crew=%d sirenOn=%d audioOn=%d",
                    dCall, dPark, spd, aliveCrew,
                    NativeIsVehicleSirenOn(g_fire.truckRef) ? 1 : 0,
                    NativeIsVehicleSirenAudioOn(g_fire.truckRef) ? 1 : 0);
            }
            return;
        }

        if (g_fire.phase == FIRE_ON_SCENE) {
            const ULONGLONG sceneElapsed = now - g_fire.phaseStartMs;
            if (sceneElapsed < 2000ULL) return;

            if (g_fire.hasFireTarget) {
                bool stillBurning = false;
                if (g_fire.targetEnt.Valid()) {
                    stillBurning = DoesEntityExist(g_fire.targetEnt) && NativeIsEntityOnFire(g_fire.targetEnt);
                } else {
                    float dummyD2 = 0.0f;
                    stillBurning = (FindNearestActiveCFire(g_fire.targetFirePos, 6.0f, dummyD2) != 0) ||
                                   (NativeGetNumberOfFiresInRange(g_fire.targetFirePos, 6.0f) > 0);
                }
                if (!stillBurning || g_fire.suppressStep >= 4) {
                    g_fire.didExtinguish = true;
                    g_fire.hasFireTarget = false;
                    g_fire.targetEnt = {0, 0};
                    for (int i = 0; i < g_fire.crewCount; ++i) {
                        g_fire.crewHosing[i] = false;
                        if (IsAlivePed(g_fire.crew[i])) NativeClearPedTasks(g_fire.crew[i]);
                    }
                    Log("callVCPD [911:fire]: fire target suppressed (step=%d)", g_fire.suppressStep);
                }
            }

            if (!g_fire.hasFireTarget) {
                Vec3 fPos{};
                EntityRef fEnt{};
                if (FindSceneFireTarget(g_fire.callPos, 45.0f, fPos, fEnt)) {
                    g_fire.hasFireTarget  = true;
                    g_fire.targetEnt      = fEnt;
                    g_fire.targetFirePos  = fPos;
                    g_fire.suppressStep   = 0;
                    g_fire.targetStartMs  = now;
                    g_fire.lastSuppressMs = now;
                    g_fire.sceneQuietMs   = 0;
                    static constexpr float kAngles[4] = { 0.0f, 1.5707963f, 3.1415927f, 4.7123890f };
                    for (int i = 0; i < g_fire.crewCount; ++i) {
                        g_fire.crewHosing[i] = false;
                        if (!IsAlivePed(g_fire.crew[i]) || NativeIsPedInAnyVehicle(g_fire.crew[i], false)) continue;
                        Vec3 dest{
                            fPos.x + std::cos(kAngles[i & 3]) * 5.5f,
                            fPos.y + std::sin(kAngles[i & 3]) * 5.5f,
                            fPos.z
                        };
                        NativeTaskGoToCoordAnyMeans(g_fire.crew[i], dest, 2.0f);
                    }
                    Log("callVCPD [911:fire]: engaging fire target at (%.1f,%.1f,%.1f) ent=%d",
                        fPos.x, fPos.y, fPos.z, fEnt.Valid() ? 1 : 0);
                } else {
                    if (g_fire.sceneQuietMs == 0) g_fire.sceneQuietMs = now;
                    const ULONGLONG quietDur = now - g_fire.sceneQuietMs;
                    const ULONGLONG waitLimit = g_fire.didExtinguish ? 4000ULL : 6000ULL;
                    if (quietDur >= waitLimit || sceneElapsed >= 90000ULL) {
                        g_fire.phase        = FIRE_BOARDING;
                        g_fire.phaseStartMs = now;
                        for (int i = 0; i < g_fire.crewCount; ++i) {
                            g_fire.crewHosing[i] = false;
                            if (IsAlivePed(g_fire.crew[i])) {
                                NativeClearPedTasks(g_fire.crew[i]);
                                NativeTaskEnterVehicle(g_fire.crew[i], g_fire.truckRef, 12000, i - 1, 2.0f, 1);
                            }
                        }
                        Log("callVCPD [911:fire]: scene clear, crew boarding");
                        return;
                    }
                }
            } else {
                int hosingCount = 0;
                for (int i = 0; i < g_fire.crewCount; ++i) {
                    if (!IsAlivePed(g_fire.crew[i]) || NativeIsPedInAnyVehicle(g_fire.crew[i], false)) continue;
                    if (!g_fire.crewHosing[i]) {
                        Vec3 pPos = NativeGetEntityCoords(g_fire.crew[i]);
                        if (Dist3(pPos, g_fire.targetFirePos) <= 7.5f ||
                            (now - g_fire.targetStartMs) >= 12000ULL) {
                            g_fire.crewHosing[i] = true;
                            const float headingRad = std::atan2(-(g_fire.targetFirePos.x - pPos.x),
                                                                (g_fire.targetFirePos.y - pPos.y));
                            NativeTaskTurnPedToFaceCoord(g_fire.crew[i], g_fire.targetFirePos, 1000);
                            NativeTaskStartScenarioInPlaceHash(g_fire.crew[i], SCENARIO_HOSE_WORK, headingRad);
                        }
                    }
                    if (g_fire.crewHosing[i]) ++hosingCount;
                }
                if (hosingCount > 0 && (now - g_fire.lastSuppressMs) >= 3500ULL) {
                    g_fire.lastSuppressMs = now;
                    ++g_fire.suppressStep;
                    float rad = 2.5f * static_cast<float>(g_fire.suppressStep);
                    if (rad > 8.0f) rad = 8.0f;
                    NativeStopFireInRange(g_fire.targetFirePos, rad);
                    if (g_fire.suppressStep >= 2 && g_fire.targetEnt.Valid() && DoesEntityExist(g_fire.targetEnt)) {
                        NativeStopEntityFire(g_fire.targetEnt);
                    }
                }
            }
            return;
        }

        if (g_fire.phase == FIRE_BOARDING) {
            bool allSeated = true;
            for (int i = 0; i < g_fire.crewCount; ++i) {
                if (!IsAlivePed(g_fire.crew[i])) continue;
                if (!NativeIsPedInAnyVehicle(g_fire.crew[i], false) ||
                    NativeGetVehiclePedIsIn(g_fire.crew[i], false) != g_fire.truckRef) {
                    allSeated = false;
                    break;
                }
            }
            if (allSeated || (now - g_fire.phaseStartMs) >= 12000ULL) {
                if (g_fire.crewCount > 0 && IsAlivePed(g_fire.crew[0]) &&
                    (!NativeIsPedInAnyVehicle(g_fire.crew[0], false) ||
                     NativeGetVehiclePedIsIn(g_fire.crew[0], false) != g_fire.truckRef)) {
                    NativeSetPedIntoVehicle(g_fire.crew[0], g_fire.truckRef, -1);
                }
                ReleaseAndDepartFireUnit(g_fire.didExtinguish ? "extinguished" : "scene_clear", true);
            }
        }
    }
#endif

    static void DispatchFireNative(ULONGLONG now) {
        EntityRef player = GetPlayerPed();
        if (!player.Valid() || !DoesEntityExist(player) || !g_buildVerified) {
            g_fireInc.noEmergUntilMs = now + 2500ULL;
            return;
        }
        const Vec3 playerPos = NativeGetEntityCoords(player);
        const float maxR = g_cfg.emergency_scan_radius;
        const float maxR2 = maxR * maxR;

        EntityCand cands[64];
        int candCount = 0;

        if (g_fnVehSpatialQuery && g_fnVehResolveEntry && g_fnBuildVehRef) {
            void* spatialMgr = nullptr;
            if (SafeReadT(g_gameBase + RVA_VEH_SPATIAL_MGR, spatialMgr) &&
                reinterpret_cast<uintptr_t>(spatialMgr) > 0x10000) {
                alignas(16) float pos4[4] = { playerPos.x, playerPos.y, playerPos.z, 0.0f };
                static VehSpatialEntry s_entries[128];
                int n = g_fnVehSpatialQuery(spatialMgr, pos4, maxR, s_entries, 128, false);
                if (n > 128) n = 128;
                for (int i = 0; i < n && candCount < 64; ++i) {
                    if (s_entries[i].nodePtr <= 0x10000) continue;
                    uintptr_t key = 0;
                    if (!SafeReadT(s_entries[i].nodePtr - 0x6F4, key) || key == 0) continue;
                    void* vehObj = g_fnVehResolveEntry(key);
                    uintptr_t vehAddr = reinterpret_cast<uintptr_t>(vehObj);
                    if (vehAddr <= 0x10000) continue;
                    uint8_t etype = 0;
                    if (!SafeReadT(vehAddr + 0x30, etype) || etype != 2) continue;
                    EntityRef vRef{};
                    g_fnBuildVehRef(vehObj, &vRef, 2);
                    if (!vRef.Valid() || !DoesEntityExist(vRef)) continue;
                    if (!NativeIsEntityOnFire(vRef)) continue;
                    cands[candCount++] = { vRef, 0, s_entries[i].distSq, 0u, false };
                }
            }
        }

        PoolMeta pp{};
        if (g_fnBuildRef && ReadPoolMeta(RVA_PED_POOL, pp)) {
            const uint32_t limit = pp.count < 1024u ? pp.count : 1024u;
            for (uint32_t i = 0; i < limit && candCount < 64; ++i) {
                if (pp.flags > 0x10000ULL && pp.mask != 0) {
                    uint32_t fl = 0;
                    if (!SafeReadT(pp.flags + static_cast<uintptr_t>(i) * 4, fl)) continue;
                    if ((fl & pp.mask) != pp.mask) continue;
                }
                uintptr_t pedObj = pp.base + static_cast<uintptr_t>(i) * pp.stride;
                uint32_t handle = 0;
                if (!SafeReadT(pedObj + 0x9C, handle) || handle == 0) continue;
                if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(handle)) continue;
                if (g_fnIsPlayerCompanion && g_fnIsPlayerCompanion(handle)) continue;
                EntityRef pRef{};
                g_fnBuildRef(reinterpret_cast<void*>(pedObj), &pRef, 2);
                if (!pRef.Valid() || pRef == player || !DoesEntityExist(pRef) || IsOurVirtualAnchor(pRef)) continue;
                if (!NativeIsEntityOnFire(pRef)) continue;
                float d2 = DistSq3(NativeGetEntityCoords(pRef), playerPos);
                if (d2 > maxR2) continue;
                cands[candCount++] = { pRef, 1, d2, handle, false };
            }
        }

        SortCandidates(cands, candCount);
        if (candCount > 0) {
            EnableEmergencyScannerAudio(now, 6000ULL, "pre_911_fire");
        }
        for (int i = 0; i < candCount; ++i) {
            int32_t incId = NativeCreateIncidentForEntityFire(cands[i].ref, 0, 0);
            if (incId < 0) {
                Log("callVCPD [911:fire]: cand[%d] prio=%d dist=%.1fm rejected by CreateIncidentForEntityFire",
                    i, cands[i].priority, std::sqrt(cands[i].distSq));
                continue;
            }
            Vec3 rawPos = NativeGetEntityCoords(cands[i].ref);
            Vec3 roadPos = rawPos;
            float roadHd = 0.0f;
            if (!NativeGetClosestVehicleNodeWithHeading(rawPos, roadPos, roadHd, 1)) {
                roadPos = rawPos;
            }
            NativeSetIncidentDispatchEnabled(incId, true);
            bool accel = (AccelerateIncidentResponse(incId, "fire") > 0);
            g_fireInc = {};
            g_fireInc.active         = true;
            g_fireInc.incidentId     = incId;
            g_fireInc.targetPos      = roadPos;
            g_fireInc.dispatchedMs   = now;
            g_fireInc.lastPollMs     = now;
            g_fireInc.lastDiagMs     = now;
            g_fireInc.lastImproveMs  = now;
            g_fireInc.bestUnitDist   = 9999.0f;
            g_fireInc.hasAccelerated = accel;
            Log("callVCPD [911:fire]: native fire incident created incId=%d prio=%d dist=%.1fm",
                incId, cands[i].priority, std::sqrt(cands[i].distSq));
            LogIncidentDiag("fire", incId, 0, &g_fireInc.targetPos);
            return;
        }

        // Require a real burning entity nearby; do not spawn synthetic fire anchors.
        g_fireInc.noEmergUntilMs = now + 2500ULL;
        Log("callVCPD [911:fire]: no real fire nearby (cands=%d, r=%.0fm)", candCount, maxR);
    }

    static void DispatchMedical(ULONGLONG now) {
        EntityRef player = GetPlayerPed();
        if (!player.Valid() || !DoesEntityExist(player) || !g_buildVerified || !g_fnBuildRef) {
            g_med.noEmergUntilMs = now + 2500ULL;
            return;
        }
        Vec3 playerPos = NativeGetEntityCoords(player);
        const float maxR = g_cfg.emergency_scan_radius;
        const float maxR2 = maxR * maxR;

        EntityCand cands[64];
        int candCount = 0;

        PoolMeta pp{};
        if (ReadPoolMeta(RVA_PED_POOL, pp)) {
            const uint32_t limit = pp.count < 1024u ? pp.count : 1024u;
            for (uint32_t i = 0; i < limit && candCount < 64; ++i) {
                if (pp.flags > 0x10000ULL && pp.mask != 0) {
                    uint32_t fl = 0;
                    if (!SafeReadT(pp.flags + static_cast<uintptr_t>(i) * 4, fl)) continue;
                    if ((fl & pp.mask) != pp.mask) continue;
                }
                uintptr_t pedObj = pp.base + static_cast<uintptr_t>(i) * pp.stride;
                uint32_t handle = 0;
                if (!SafeReadT(pedObj + 0x9C, handle) || handle == 0) continue;
                if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(handle)) continue;
                if (g_fnIsPlayerCompanion && g_fnIsPlayerCompanion(handle)) continue;

                EntityRef pRef{};
                g_fnBuildRef(reinterpret_cast<void*>(pedObj), &pRef, 2);
                if (!pRef.Valid() || pRef == player || !DoesEntityExist(pRef) || IsOurVirtualAnchor(pRef)) continue;
                if (IsPedAPlayer(pRef) || !IsPedHuman(pRef)) continue;

                float d2 = DistSq3(NativeGetEntityCoords(pRef), playerPos);
                if (d2 > maxR2) continue;

                const bool isDeadPed = IsEntityDead(pRef) ||
                                       IsPedDeadOrDying(pRef) ||
                                       NativeIsPedFatallyInjured(pRef);
                bool prio0 = isDeadPed || NativeWasPedKnockedOut(pRef);
                int32_t hp = 0, maxHp = 0;
                bool prio1 = false;
                if (!prio0) {
                    hp = NativeGetEntityHealth(pRef);
                    maxHp = NativeGetEntityMaxHealth(pRef);
                    prio1 = NativeIsPedRagdoll(pRef) ||
                            (hp > 0 && maxHp > 0 && hp < maxHp);
                }
                if (!prio0 && !prio1) continue;

                cands[candCount++] = { pRef, prio0 ? 0 : 1, d2, handle, isDeadPed };
            }
        }

        SortCandidates(cands, candCount);
        if (candCount > 0) {
            EnableEmergencyScannerAudio(now, 6000ULL, "pre_911_medical");
        }
        int rejectedLogged = 0;
        for (int i = 0; i < candCount; ++i) {
            int32_t incId = NativeCreateIncidentWithPed(cands[i].ref);
            if (incId < 0 && g_fnGetPedInjuryComp && cands[i].handle != 0) {
                void* injComp = g_fnGetPedInjuryComp(cands[i].handle);
                uintptr_t compAddr = reinterpret_cast<uintptr_t>(injComp);
                if (compAddr > 0x10000ULL) {
                    uint8_t fl16 = 0;
                    if (SafeReadT(compAddr + 0x16ULL, fl16) && (fl16 & 0x10u) != 0 &&
                        fast_mem::IsWritable(compAddr + 0x16ULL, sizeof(uint8_t))) {
                        *reinterpret_cast<uint8_t*>(compAddr + 0x16ULL) = static_cast<uint8_t>(fl16 & ~0x10u);
                        incId = NativeCreateIncidentWithPed(cands[i].ref);
                        Log("callVCPD [911:med]: cleared stale injury flag 0x10 on cand handle=0x%X dead=%d dist=%.1fm -> incId=%d",
                            cands[i].handle, cands[i].isDead ? 1 : 0, std::sqrt(cands[i].distSq), incId);
                    }
                }
            }
            if (incId < 0) {
                if (rejectedLogged < 4) {
                    ++rejectedLogged;
                    Log("callVCPD [911:med]: cand[%d] handle=0x%X prio=%d dead=%d dist=%.1fm rejected by CreateIncidentWithPed",
                        i, cands[i].handle, cands[i].priority, cands[i].isDead ? 1 : 0, std::sqrt(cands[i].distSq));
                }
                continue;
            }
            Vec3 rawPos = NativeGetEntityCoords(cands[i].ref);
            Vec3 roadPos = rawPos;
            float roadHd = 0.0f;
            if (!NativeGetClosestVehicleNodeWithHeading(rawPos, roadPos, roadHd, 1)) {
                roadPos = rawPos;
            }
            NativeSetIncidentDispatchEnabled(incId, true);
            bool accel = (AccelerateIncidentResponse(incId, "med") > 0);
            g_med.active = true;
            g_med.incidentId = incId;
            g_med.targetPos = roadPos;
            g_med.dispatchedMs = now;
            g_med.lastPollMs = now;
            g_med.lastDiagMs = now;
            g_med.lastNudgeMs = 0;
            g_med.lastImproveMs = now;
            g_med.bestUnitDist = 9999.0f;
            g_med.stalledSinceMs = 0;
            g_med.anchorRemovedMs = 0;
            g_med.noEmergUntilMs = 0;
            g_med.hasAccelerated = accel;
            Log("callVCPD [911:med]: native injury incident created incId=%d prio=%d dead=%d dist=%.1fm",
                incId, cands[i].priority, cands[i].isDead ? 1 : 0, std::sqrt(cands[i].distSq));
            LogIncidentDiag("med", incId, 0, &g_med.targetPos);
            return;
        }

        // Virtual-anchor fallback for Medical (non-invincible dead stealth ped buried underground)
        Vec3 anchorPos = ComputeBuriedAnchorPos(playerPos);
        Vec3 roadPos = playerPos;
        float roadHd = 0.0f;
        if (!NativeGetClosestVehicleNodeWithHeading(playerPos, roadPos, roadHd, 1)) {
            roadPos = playerPos;
        }
        EntityRef anchorRef{};
        if (SpawnAnchorPedAtPos(player, anchorPos, /*invincible=*/false, anchorRef)) {
            NativeSetEntityHealth(anchorRef, 0);
            vh::scriptWait(50);
            if (g_stopRequested.load(std::memory_order_acquire) || !DoesEntityExist(anchorRef)) {
                DestroyVirtualAnchor(anchorRef);
                g_med.noEmergUntilMs = now + 2500ULL;
                return;
            }
            MakeVirtualAnchorStealth(anchorRef, false);
            EnableEmergencyScannerAudio(now, 6000ULL, "pre_911_medical");

            int32_t incId = NativeCreateIncidentWithPed(anchorRef);
            if (incId < 0) {
                vh::scriptWait(100);
                incId = NativeCreateIncidentWithPed(anchorRef);
            }
            if (incId >= 0) {
                NativeSetIncidentDispatchEnabled(incId, true);
                bool accel = (AccelerateIncidentResponse(incId, "med") > 0);
                g_med.active = true;
                g_med.incidentId = incId;
                g_med.anchorRef = anchorRef;
                g_med.targetPos = roadPos;
                g_med.dispatchedMs = now;
                g_med.lastPollMs = now;
                g_med.lastDiagMs = now;
                g_med.lastNudgeMs = 0;
                g_med.lastImproveMs = now;
                g_med.bestUnitDist = 9999.0f;
                g_med.stalledSinceMs = 0;
                g_med.anchorRemovedMs = 0;
                g_med.noEmergUntilMs = 0;
                g_med.hasAccelerated = accel;
                Log("callVCPD [911:med]: virtual-anchor injury incident created underground incId=%d cands=%d pos=(%.1f,%.1f,%.1f) anchorZ=%.1f",
                    incId, candCount, playerPos.x, playerPos.y, playerPos.z, anchorPos.z);
                LogIncidentDiag("med", incId, 0, &g_med.targetPos);
                return;
            }
            DestroyVirtualAnchor(anchorRef);
        }

        g_med.noEmergUntilMs = now + 2500ULL;
        Log("callVCPD [911:med]: no injured/dead NPC nearby and anchor fallback failed (cands=%d, r=%.0fm)", candCount, maxR);
    }

    static void CleanupIncidentAnchor(IncidentState& s) {
        if (s.anchorRef.Valid()) {
            DestroyVirtualAnchor(s.anchorRef);
        }
    }

    static void CancelIncident(IncidentState& s, const char* tag) {
        if (s.active && s.incidentId >= 0) {
            NativeDeleteIncident(s.incidentId);
            Log("callVCPD [911:%s]: cancelled incId=%d", tag, s.incidentId);
        }
        CleanupIncidentAnchor(s);
        s.active = false;
        s.incidentId = -1;
        s.anchorRemovedMs = 0;
        s.keepBurning = false;
    }

    static void MaintainIncident(IncidentState& s, ULONGLONG now, const char* tag) {
        if (!s.active) return;
        const ULONGLONG elapsed = now - s.dispatchedMs;

        // Fast 100ms fire-anchor keepalive (including during first 1500ms) so native
        // CFireIncident never closes due to fire burnout or anchor death.
        if (s.keepBurning && s.anchorRemovedMs == 0 && s.anchorRef.Valid() && DoesEntityExist(s.anchorRef)) {
            if ((now - s.lastFirePollMs) >= 100ULL) {
                s.lastFirePollMs = now;
                int32_t maxHp = NativeGetEntityMaxHealth(s.anchorRef);
                if (maxHp < 200) maxHp = 200;
                NativeSetEntityHealth(s.anchorRef, maxHp);
                if (!NativeIsEntityOnFire(s.anchorRef)) {
                    NativeStartEntityFire(s.anchorRef, 0.0f, 0, 0);
                    if (!NativeIsEntityOnFire(s.anchorRef)) {
                        NativeStartEntityFire(s.anchorRef, 1.0f, 0, 1);
                    }
                    s.lastFireKeepMs = now;
                    Log("callVCPD [911:%s]: re-ignited underground anchor (incId=%d elapsed=%llums onFire=%d)",
                        tag, s.incidentId, static_cast<unsigned long long>(elapsed),
                        NativeIsEntityOnFire(s.anchorRef) ? 1 : 0);
                } else if ((now - s.lastFireKeepMs) >= 1500ULL) {
                    NativeStartEntityFire(s.anchorRef, 0.0f, 0, 0);
                    s.lastFireKeepMs = now;
                }
            }
        }

        if (elapsed < 1500ULL) return;
        if ((now - s.lastPollMs) < 500ULL) return;
        s.lastPollMs = now;
        if (s.anchorRef.Valid() && DoesEntityExist(s.anchorRef)) {
            MakeVirtualAnchorStealth(s.anchorRef, s.keepBurning);
        }

        if (s.anchorRemovedMs != 0 && (now - s.anchorRemovedMs) >= 1500ULL) {
            if (s.incidentId >= 0 && NativeIsIncidentValid(s.incidentId, 0)) {
                NativeDeleteIncident(s.incidentId);
            }
            Log("callVCPD [911:%s]: closed virtual-anchor incident after arrival (incId=%d)",
                tag, s.incidentId);
            s.active = false;
            s.incidentId = -1;
            s.anchorRemovedMs = 0;
            s.keepBurning = false;
            return;
        }

        if (elapsed >= 180000ULL || !NativeIsIncidentValid(s.incidentId, 0)) {
            if (s.keepBurning) {
                const bool aExists = s.anchorRef.Valid() && DoesEntityExist(s.anchorRef);
                const bool aAlive  = aExists && !IsEntityDead(s.anchorRef);
                const bool aFire   = aExists && NativeIsEntityOnFire(s.anchorRef);
                Log("callVCPD [911:%s]: incident ended naturally (incId=%d elapsed=%llums anchorExists=%d alive=%d onFire=%d)",
                    tag, s.incidentId, static_cast<unsigned long long>(elapsed),
                    aExists ? 1 : 0, aAlive ? 1 : 0, aFire ? 1 : 0);
            } else {
                Log("callVCPD [911:%s]: incident ended naturally (incId=%d elapsed=%llums)",
                    tag, s.incidentId, static_cast<unsigned long long>(elapsed));
            }
            CleanupIncidentAnchor(s);
            s.active = false;
            s.incidentId = -1;
            s.anchorRemovedMs = 0;
            s.keepBurning = false;
            return;
        }

        uint16_t numUnits = 0;
        void* inc = (g_buildVerified && g_fnFindIncById && s.incidentId >= 0)
            ? g_fnFindIncById(s.incidentId) : nullptr;
        if (reinterpret_cast<uintptr_t>(inc) > 0x10000) {
            SafeReadT(reinterpret_cast<uintptr_t>(inc) + 0x20, numUnits);
        }

        if (elapsed <= 15000ULL || numUnits == 0) {
            if (AccelerateIncidentResponse(s.incidentId, tag) > 0) {
                s.hasAccelerated = true;
            }
        }

        if (numUnits > 0 && g_fnGetIncEntities && g_fnBuildRef && inc) {
            void* ents[16] = {};
            int n = g_fnGetIncEntities(inc, ents, 16);
            EntityRef drvRef{}, vehRef{};
            float dTarget = 0.0f, spd = 0.0f;
            bool foundDriver = false;
            bool anyResponderOnFootNear = false;
            for (int i = 0; i < n; ++i) {
                uintptr_t eAddr = reinterpret_cast<uintptr_t>(ents[i]);
                if (eAddr <= 0x10000) continue;
                uint8_t etype = 0;
                if (!SafeReadT(eAddr + 0x30, etype) || etype != 3) continue;
                EntityRef pRef{};
                g_fnBuildRef(ents[i], &pRef, 2);
                if (!pRef.Valid() || !IsAlivePed(pRef)) continue;
                if (!NativeIsPedInAnyVehicle(pRef, false)) {
                    if (Dist3(NativeGetEntityCoords(pRef), s.targetPos) <= 35.0f) {
                        anyResponderOnFootNear = true;
                    }
                    continue;
                }
                if (foundDriver) continue;
                EntityRef v = NativeGetVehiclePedIsIn(pRef, false);
                if (!v.Valid() || !IsAliveVehicle(v) || NativeGetPedInVehicleSeat(v, -1) != pRef) continue;
                drvRef = pRef;
                vehRef = v;
                dTarget = Dist3(NativeGetEntityCoords(v), s.targetPos);
                spd = NativeGetEntitySpeed(v);
                foundDriver = true;
            }

            if (s.anchorRef.Valid() &&
                (anyResponderOnFootNear || (foundDriver && dTarget <= 20.0f && spd < 0.8f))) {
                DestroyVirtualAnchor(s.anchorRef);
                s.anchorRemovedMs = now;
                Log("callVCPD [911:%s]: unit arrived on scene, removed virtual anchor before air-kneeling (incId=%d dTarget=%.1fm spd=%.1f onFoot=%d)",
                    tag, s.incidentId, dTarget, spd, anyResponderOnFootNear ? 1 : 0);
                return;
            }

            if (foundDriver) {
                if (dTarget + 2.0f < s.bestUnitDist) {
                    s.bestUnitDist = dTarget;
                    s.lastImproveMs = now;
                }
                if (dTarget > 30.0f && spd < 1.0f) {
                    if (s.stalledSinceMs == 0) s.stalledSinceMs = now;
                } else {
                    s.stalledSinceMs = 0;
                }
                if (dTarget > 30.0f && s.stalledSinceMs != 0 &&
                    (now - s.stalledSinceMs) >= 8000ULL &&
                    (now - s.lastImproveMs) >= 8000ULL &&
                    (now - s.lastNudgeMs) >= 10000ULL) {
                    NativeSetVehicleSiren(vehRef, true);
                    NativeTaskVehicleDriveToCoord(drvRef, vehRef, s.targetPos,
                                                  22.0f, DRIVING_STYLE_EMERGENCY, 12.0f);
                    s.lastNudgeMs = now;
                    s.stalledSinceMs = 0;
                    Log("callVCPD [911:%s:nudge] incId=%d dTarget=%.1fm best=%.1fm spd=%.1f",
                        tag, s.incidentId, dTarget, s.bestUnitDist, spd);
                }
            } else {
                s.stalledSinceMs = 0;
            }
        }

        if ((now - s.lastDiagMs) >= 5000ULL) {
            s.lastDiagMs = now;
            LogIncidentDiag(tag, s.incidentId, elapsed, &s.targetPos);
        }
    }

    static BtnState GetButtonState(int svcIdx, ULONGLONG now) {
        if (svcIdx == SVC_POLICE) {
            if (g_police.active) return BTN_EN_ROUTE;
            if (now < g_police.noEmergUntilMs) return BTN_NO_EMERGENCY;
            return BTN_NORMAL;
        }
        if (svcIdx == SVC_FIRE) {
            if (g_fireInc.active) return BTN_EN_ROUTE;
            if (now < g_fireInc.noEmergUntilMs) return BTN_NO_EMERGENCY;
            return BTN_NORMAL;
        }
        if (g_med.active) return BTN_EN_ROUTE;
        if (now < g_med.noEmergUntilMs) return BTN_NO_EMERGENCY;
        return BTN_NORMAL;
    }

    static void ToggleService(int svcIdx, ULONGLONG now) {
        if (svcIdx == SVC_POLICE) {
            if (g_police.active) CancelPolice();
            else DispatchPolice(now);
        } else if (svcIdx == SVC_FIRE) {
            if (g_fireInc.active) CancelIncident(g_fireInc, "fire");
            else DispatchFireNative(now);
        } else if (svcIdx == SVC_MEDICAL) {
            if (g_med.active) CancelIncident(g_med, "med");
            else DispatchMedical(now);
        }
    }

    static void Maintain(ULONGLONG now) {
        MaintainPolice(now);
        MaintainIncident(g_fireInc, now, "fire");
        MaintainIncident(g_med, now, "med");
    }

    static void Shutdown() {
        CancelPolice();
        CancelIncident(g_fireInc, "fire");
        CancelIncident(g_med, "med");
    }
}

static void MaintainEmergencyScanner(ULONGLONG now) {
    if (!g_buildVerified) return;
    const int32_t ov = g_scanner.ReadManualOverride();
    if (ov != 0) {
        int32_t prevMode = 0;
        uint8_t scannerEnabled = 0;
        int res = g_scanner.Maintain(now, ov > 0, 3000ULL, &prevMode, &scannerEnabled);
        if (res > 0) {
            Log("callVCPD: emergency scanner 2D audio ENABLED (mode %d -> 2, scannerEnabled=%u, reason=manual_force_on)",
                prevMode, static_cast<unsigned>(scannerEnabled));
        } else if (res < 0) {
            Log("callVCPD: emergency scanner 2D audio DISABLED (mode -> 0, reason=manual_force_off)");
        }
        SetAmbientScanner2D(ov > 0);
        return;
    }
    SetAmbientScanner2D(false);
    if (!g_cfg.blue_circle_scanner_audio) {
        if (g_scanner.boostActive) {
            int res = g_scanner.Maintain(now, false);
            if (res < 0) Log("callVCPD: emergency scanner 2D audio restored (mode -> 0, reason=disabled)");
        }
        return;
    }
    int activeIncidents = 0;
    const bool hasActiveDispatch = ems911::HasActiveDispatch();
    const bool holdWellAlive = g_scanner.boostActive && (g_scanner.localHoldUntil > now + 1000ULL);
    if (!hasActiveDispatch && !holdWellAlive) {
        activeIncidents = CountActiveEmergencyIncidents();
    }
    bool hasEmergency = hasActiveDispatch || holdWellAlive || (activeIncidents > 0);
    int32_t prevMode = 0;
    uint8_t scannerEnabled = 0;
    int res = g_scanner.Maintain(now, hasEmergency, 3000ULL, &prevMode, &scannerEnabled);
    if (res > 0) {
        Log("callVCPD: emergency scanner 2D audio ENABLED (mode %d -> 2, scannerEnabled=%u, reason=%s)",
            prevMode, static_cast<unsigned>(scannerEnabled),
            activeIncidents > 0 ? "active_emergency_incident" : "active_911_dispatch");
    } else if (res < 0) {
        Log("callVCPD: emergency scanner 2D audio restored (mode -> 0, reason=no_emergency)");
    }
}

// ============================================================================
// Input State (3D Phone App Mode Only: Arrows, Space=Confirm, Ctrl=Exit)
// ============================================================================
#ifndef VK_GAMEPAD_A
#define VK_GAMEPAD_A 0xC3
#endif
#ifndef VK_GAMEPAD_B
#define VK_GAMEPAD_B 0xC4
#endif
#ifndef VK_GAMEPAD_DPAD_UP
#define VK_GAMEPAD_DPAD_UP 0xCB
#endif
#ifndef VK_GAMEPAD_DPAD_DOWN
#define VK_GAMEPAD_DPAD_DOWN 0xCC
#endif

static volatile ULONGLONG g_ready_tick = 0;
static std::atomic<bool>  g_phone_app_open{false};
static std::atomic<bool>  g_phone_up_req{false};
static std::atomic<bool>  g_phone_down_req{false};
static std::atomic<bool>  g_phone_ok_req{false};
static std::atomic<bool>  g_phone_back_req{false};

static void OnKey(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL wasDownBefore, BOOL isUpNow) {
    if (!g_phone_app_open.load(std::memory_order_acquire)) return;
    if (wasDownBefore || isUpNow) return;
    if (g_ready_tick == 0) return;

    if (key == VK_UP || key == VK_GAMEPAD_DPAD_UP) {
        g_phone_up_req.store(true, std::memory_order_release);
    } else if (key == VK_DOWN || key == VK_GAMEPAD_DPAD_DOWN) {
        g_phone_down_req.store(true, std::memory_order_release);
    } else if (key == VK_SPACE || key == VK_GAMEPAD_A) {
        g_phone_ok_req.store(true, std::memory_order_release);
    } else if (key == VK_CONTROL || key == VK_LCONTROL || key == VK_RCONTROL || key == VK_GAMEPAD_B) {
        g_phone_back_req.store(true, std::memory_order_release);
    }
}

// ============================================================================
// VISE Independent 3D-Phone RenderTarget 911 App (App Mode Only)
// ============================================================================
namespace vphone {
    using GetGameUiApiFn = int (VISE_CALL*)(void* out_api, uint32_t api_size);

    static constexpr int       SCREEN_W        = 690;
    static constexpr int       SCREEN_H        = 1206;
    static constexpr int       RT_WARM_FRAMES  = 3;
    static constexpr uint32_t  OVERLAY_TOKEN   = 0x56435044u; // 'VCPD'
    static constexpr ULONGLONG SPLASH_HOLD_MS  = 850;
    static constexpr ULONGLONG SPLASH_FADE_MS  = 250;
    static constexpr ULONGLONG SPLASH_TOTAL_MS = SPLASH_HOLD_MS + SPLASH_FADE_MS;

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

    static constexpr uint8_t BRAND_R = 12;
    static constexpr uint8_t BRAND_G = 64;
    static constexpr uint8_t BRAND_B = 229;

    static uint8_t g_brandRedR = 229;
    static uint8_t g_brandRedG = 27;
    static uint8_t g_brandRedB = 37;

    struct RawIconBuf {
        uint8_t rgba[256 * 256 * 4] = {};
        int     w = 0;
        int     h = 0;
        bool    loaded = false;
    };
    static RawIconBuf g_svcIcons[3];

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
        Joaat("INPUT_JUMP"),
        Joaat("INPUT_VEH_HANDBRAKE"),
        Joaat("INPUT_DUCK"),
        Joaat("INPUT_VEH_DUCK"),
        Joaat("INPUT_SPRINT"),
    };

    static constexpr uint32_t kPhoneCancelControls[] = {
        Joaat("INPUT_FRONTEND_CANCEL"),
        Joaat("INPUT_GAME_MENU_CANCEL"),
        Joaat("INPUT_CELLPHONE_CANCEL"),
        Joaat("INPUT_DUCK"),
        Joaat("INPUT_VEH_DUCK"),
        Joaat("INPUT_JUMP"),
    };

    static vise_gameui_api_v1 g_ui{};
    static bool      g_uiBound          = false;
    static bool      g_uiWarned         = false;
    static bool      g_tileWarned       = false;
    static bool      g_iconWarned       = false;
    static bool      g_iconAttempted    = false;
    static uint64_t  g_iconKey          = 0;
    static uint32_t  g_tileId           = 0;
    static int       g_tileLang         = -1;
    static ULONGLONG g_nextBindTryMs    = 0;
    static ULONGLONG g_nextIconTryMs    = 0;
    static ULONGLONG g_nextTileTryMs    = 0;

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

    static int32_t   g_rtId             = -1;
    static int32_t   g_rtWas            = -1;
    static EntityRef g_rtPhone          = {0, 0};
    static bool      g_rtLinked         = false;
    static int       g_rtDrawnFrames    = 0;

    static bool      g_screenUp         = false;
    static bool      g_overlayClaimed   = false;
    static ULONGLONG g_screenAtMs       = 0;
    static ULONGLONG g_cancelGraceUntil = 0;
    static bool      g_waitCancelKeyUp  = false;
    static ULONGLONG g_cancelHardLimitMs = 0;
    static ULONGLONG g_lastClosedMs     = 0;
    static ULONGLONG g_desyncLoggedMs   = 0;
    static ULONGLONG g_tileMissingSinceMs = 0;
    static bool      g_tileMissingLogged = false;
    static ULONGLONG g_lastOkMs         = 0;
    static int       g_focusRow         = 0;

    static int       g_drawnFocusRow    = -1;
    static int       g_drawnLang        = -1;
    static int       g_drawnBtnState[3] = {-1, -1, -1};

    #define VPHONE_HAS(field) (vphone::g_ui.field != nullptr && vphone::g_ui.size >= offsetof(vise_gameui_api_v1, field) + sizeof(vphone::g_ui.field))

    static void EnsureGdipAndLut() {
        if (!g_gammaReady) {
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
        g_phone_ok_req.store(false, std::memory_order_release);
        g_phone_back_req.store(false, std::memory_order_release);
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

    static void DrawRawRgbaIcon(Gdiplus::Graphics& g, const uint8_t* rgba, int iw, int ih,
                                float dx, float dy, float dw, float dh) {
        if (!rgba || iw <= 0 || ih <= 0) return;
        Gdiplus::Bitmap iconBmp(iw, ih, PixelFormat32bppARGB);
        Gdiplus::Rect irc(0, 0, iw, ih);
        Gdiplus::BitmapData ibd{};
        if (iconBmp.LockBits(&irc, Gdiplus::ImageLockModeWrite, PixelFormat32bppARGB, &ibd) == Gdiplus::Ok) {
            uint8_t* dstBase = static_cast<uint8_t*>(ibd.Scan0);
            for (int y = 0; y < ih; ++y) {
                uint8_t* row = dstBase + y * ibd.Stride;
                const uint8_t* src = rgba + y * iw * 4;
                for (int x = 0; x < iw; ++x) {
                    row[x * 4 + 0] = src[x * 4 + 2];
                    row[x * 4 + 1] = src[x * 4 + 1];
                    row[x * 4 + 2] = src[x * 4 + 0];
                    row[x * 4 + 3] = src[x * 4 + 3];
                }
            }
            iconBmp.UnlockBits(&ibd);
            g.DrawImage(&iconBmp, dx, dy, dw, dh);
        }
    }

    static void DrawVectorPoliceShield(Gdiplus::Graphics& g, float cx, float cy, float size) {
        const float hs = size * 0.5f;
        Gdiplus::GraphicsPath path;
        path.AddLine(cx, cy - hs * 0.96f, cx + hs * 0.80f, cy - hs * 0.64f);
        path.AddLine(cx + hs * 0.80f, cy - hs * 0.64f, cx + hs * 0.72f, cy + hs * 0.08f);
        path.AddBezier(cx + hs * 0.72f, cy + hs * 0.08f,
                       cx + hs * 0.58f, cy + hs * 0.62f,
                       cx + hs * 0.24f, cy + hs * 0.86f,
                       cx, cy + hs * 0.98f);
        path.AddBezier(cx, cy + hs * 0.98f,
                       cx - hs * 0.24f, cy + hs * 0.86f,
                       cx - hs * 0.58f, cy + hs * 0.62f,
                       cx - hs * 0.72f, cy + hs * 0.08f);
        path.AddLine(cx - hs * 0.72f, cy + hs * 0.08f, cx - hs * 0.80f, cy - hs * 0.64f);
        path.CloseFigure();
        Gdiplus::SolidBrush white(Gdiplus::Color(255, 255, 255, 255));
        g.FillPath(&white, &path);

        Gdiplus::PointF star[10];
        const float rOut = hs * 0.36f;
        const float rIn = hs * 0.15f;
        for (int i = 0; i < 10; ++i) {
            float a = (-90.0f + i * 36.0f) * 0.0174532925f;
            float r = (i % 2 == 0) ? rOut : rIn;
            star[i] = Gdiplus::PointF(cx + std::cos(a) * r, cy + hs * 0.02f + std::sin(a) * r);
        }
        Gdiplus::SolidBrush accent(Gdiplus::Color(255, BRAND_R, BRAND_G, BRAND_B));
        g.FillPolygon(&accent, star, 10);
    }

    static void DrawVectorFireFlame(Gdiplus::Graphics& g, float cx, float cy, float size) {
        const float hs = size * 0.5f;
        Gdiplus::GraphicsPath outer;
        outer.AddBezier(cx + hs * 0.04f, cy - hs * 0.96f,
                        cx + hs * 0.52f, cy - hs * 0.42f,
                        cx + hs * 0.78f, cy + hs * 0.02f,
                        cx + hs * 0.66f, cy + hs * 0.46f);
        outer.AddBezier(cx + hs * 0.66f, cy + hs * 0.46f,
                        cx + hs * 0.54f, cy + hs * 0.88f,
                        cx + hs * 0.22f, cy + hs * 0.96f,
                        cx, cy + hs * 0.96f);
        outer.AddBezier(cx, cy + hs * 0.96f,
                        cx - hs * 0.26f, cy + hs * 0.96f,
                        cx - hs * 0.60f, cy + hs * 0.84f,
                        cx - hs * 0.68f, cy + hs * 0.40f);
        outer.AddBezier(cx - hs * 0.68f, cy + hs * 0.40f,
                        cx - hs * 0.74f, cy + hs * 0.06f,
                        cx - hs * 0.48f, cy - hs * 0.26f,
                        cx - hs * 0.34f, cy - hs * 0.38f);
        outer.AddBezier(cx - hs * 0.34f, cy - hs * 0.38f,
                        cx - hs * 0.30f, cy - hs * 0.14f,
                        cx - hs * 0.16f, cy - hs * 0.12f,
                        cx - hs * 0.12f, cy - hs * 0.32f);
        outer.AddBezier(cx - hs * 0.12f, cy - hs * 0.32f,
                        cx - hs * 0.08f, cy - hs * 0.58f,
                        cx - hs * 0.04f, cy - hs * 0.80f,
                        cx + hs * 0.04f, cy - hs * 0.96f);
        outer.CloseFigure();
        Gdiplus::SolidBrush white(Gdiplus::Color(255, 255, 255, 255));
        g.FillPath(&white, &outer);

        Gdiplus::GraphicsPath inner;
        inner.AddBezier(cx, cy + hs * 0.16f,
                        cx + hs * 0.30f, cy + hs * 0.40f,
                        cx + hs * 0.28f, cy + hs * 0.80f,
                        cx, cy + hs * 0.86f);
        inner.AddBezier(cx, cy + hs * 0.86f,
                        cx - hs * 0.28f, cy + hs * 0.80f,
                        cx - hs * 0.30f, cy + hs * 0.40f,
                        cx, cy + hs * 0.16f);
        inner.CloseFigure();
        Gdiplus::SolidBrush accent(Gdiplus::Color(255, g_brandRedR, g_brandRedG, g_brandRedB));
        g.FillPath(&accent, &inner);
    }

    static void DrawVectorMedicalCross(Gdiplus::Graphics& g, float cx, float cy, float size) {
        const float arm = size * 0.86f;
        const float thick = size * 0.30f;
        Gdiplus::Color white(255, 255, 255, 255);
        FillRoundedRect(g, cx - thick * 0.5f, cy - arm * 0.5f, thick, arm, 8.0f, white);
        FillRoundedRect(g, cx - arm * 0.5f, cy - thick * 0.5f, arm, thick, 8.0f, white);
    }

    static void BuildSplashTexture() {
        if (g_splashBuilt || !g_uiBound || !VPHONE_HAS(picture_rgba)) return;
        EnsureGdipAndLut();
        if (!g_gdipStarted) return;

        Gdiplus::Bitmap bmp(SCREEN_W, SCREEN_H, PixelFormat32bppARGB);
        if (bmp.GetLastStatus() != Gdiplus::Ok) return;
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);

        g.Clear(Gdiplus::Color(255, g_brandRedR, g_brandRedG, g_brandRedB));

        const float logoSize = 280.0f;
        const float logoX = (static_cast<float>(SCREEN_W) - logoSize) * 0.5f;
        const float logoY = (static_cast<float>(SCREEN_H) - logoSize) * 0.5f;
        if (g_iconHasPixels && g_iconW > 0 && g_iconH > 0) {
            DrawRawRgbaIcon(g, g_iconRgba, g_iconW, g_iconH, logoX, logoY, logoSize, logoSize);
        }

        if (UploadBitmapToVise(bmp, kSplashTexName, &g_splashTexKey)) {
            g_splashBuilt = true;
        }
    }

    static void BuildMainTexture(int focusRow, const int btnState[3], bool isZh) {
        if (!g_uiBound || !VPHONE_HAS(picture_rgba)) return;
        EnsureGdipAndLut();
        if (!g_gdipStarted) return;

        Gdiplus::Bitmap bmp(SCREEN_W, SCREEN_H, PixelFormat32bppARGB);
        if (bmp.GetLastStatus() != Gdiplus::Ok) return;
        Gdiplus::Graphics g(&bmp);
        g.SetSmoothingMode(Gdiplus::SmoothingModeHighQuality);
        g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
        g.SetInterpolationMode(Gdiplus::InterpolationModeHighQualityBicubic);

        const Gdiplus::Color colBg(255, 255, 255, 255);
        const Gdiplus::Color colRed(255, g_brandRedR, g_brandRedG, g_brandRedB);
        const Gdiplus::Color colBlue(255, BRAND_R, BRAND_G, BRAND_B);
        const Gdiplus::Color colGreen(255, 22, 163, 74);
        const Gdiplus::Color colGrayBtn(255, 134, 142, 156);
        const Gdiplus::Color colGrayHint(255, 114, 124, 142);
        const Gdiplus::Color colWhite(255, 255, 255, 255);
        const Gdiplus::Color colSubWhite(255, 232, 236, 244);

        const Gdiplus::Color btnFills[3] = { colBlue, colRed, colGreen };
        const Gdiplus::Color focusRings[3] = {
            Gdiplus::Color(255, 8, 46, 178),
            Gdiplus::Color(255, 153, 20, 20),
            Gdiplus::Color(255, 15, 118, 52),
        };
        const Gdiplus::Color grayRing(255, 72, 80, 94);

        g.Clear(colBg);

        Gdiplus::FontFamily ffYaHei(L"Microsoft YaHei UI");
        Gdiplus::FontFamily ffSegoe(L"Segoe UI");
        const Gdiplus::FontFamily* pFam = isZh
            ? (ffYaHei.IsAvailable() ? &ffYaHei : (ffSegoe.IsAvailable() ? &ffSegoe : Gdiplus::FontFamily::GenericSansSerif()))
            : (ffSegoe.IsAvailable() ? &ffSegoe : (ffYaHei.IsAvailable() ? &ffYaHei : Gdiplus::FontFamily::GenericSansSerif()));

        Gdiplus::Font titleFont(pFam, isZh ? 42.0f : 38.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font btnLabelFont(pFam, 48.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font activeMainFont(pFam, isZh ? 40.0f : 34.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font activeSubFont(pFam, isZh ? 26.0f : 24.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);
        Gdiplus::Font noEmergFont(pFam, isZh ? 42.0f : 36.0f, Gdiplus::FontStyleBold, Gdiplus::UnitPixel);
        Gdiplus::Font footerHintFont(pFam, isZh ? 24.0f : 22.0f, Gdiplus::FontStyleRegular, Gdiplus::UnitPixel);

        Gdiplus::StringFormat centerFmt;
        centerFmt.SetAlignment(Gdiplus::StringAlignmentCenter);
        centerFmt.SetLineAlignment(Gdiplus::StringAlignmentCenter);

        Gdiplus::SolidBrush redBrush(colRed);
        Gdiplus::SolidBrush whiteBrush(colWhite);
        Gdiplus::SolidBrush subWhiteBrush(colSubWhite);
        Gdiplus::SolidBrush grayHintBrush(colGrayHint);

        g.FillRectangle(&redBrush, 0.0f, 0.0f, static_cast<float>(SCREEN_W), 148.0f);
        g.DrawString(isZh ? L"选择您需要的服务" : L"Select a Service",
                     -1, &titleFont,
                     Gdiplus::RectF(16.0f, 26.0f, static_cast<float>(SCREEN_W) - 32.0f, 122.0f),
                     &centerFmt, &whiteBrush);

        static const wchar_t* const kLabelsZh[3] = { L"警察", L"消防", L"医疗" };
        static const wchar_t* const kLabelsEn[3] = { L"Police", L"Fire", L"Medical" };
        static const wchar_t* const kEnRouteZh[3] = { L"警方单位已在路上", L"消防单位已在路上", L"医疗单位已在路上" };
        static const wchar_t* const kEnRouteEn[3] = { L"Police Unit En Route", L"Fire Unit En Route", L"Medical Unit En Route" };

        const float padX = 38.0f;
        const float btnW = static_cast<float>(SCREEN_W) - padX * 2.0f;
        const float topY = 178.0f;
        const float btnH = 288.0f;
        const float btnGap = 26.0f;

        for (int i = 0; i < 3; ++i) {
            const float by = topY + static_cast<float>(i) * (btnH + btnGap);
            const int st = btnState[i];
            const bool isSel = (focusRow == i);

            const Gdiplus::Color fill = (st == ems911::BTN_NORMAL) ? btnFills[i] : colGrayBtn;
            const Gdiplus::Color ring = (st == ems911::BTN_NORMAL) ? focusRings[i] : grayRing;

            FillRoundedRect(g, padX, by, btnW, btnH, 28.0f, fill);
            if (isSel) {
                StrokeRoundedRect(g, padX - 6.0f, by - 6.0f, btnW + 12.0f, btnH + 12.0f, 34.0f, ring, 6.0f);
                StrokeRoundedRect(g, padX + 3.0f, by + 3.0f, btnW - 6.0f, btnH - 6.0f, 25.0f,
                                  Gdiplus::Color(180, 255, 255, 255), 3.0f);
            }

            if (st == ems911::BTN_EN_ROUTE) {
                g.DrawString(isZh ? kEnRouteZh[i] : kEnRouteEn[i], -1, &activeMainFont,
                             Gdiplus::RectF(padX + 20.0f, by + 92.0f, btnW - 40.0f, 68.0f),
                             &centerFmt, &whiteBrush);
                g.DrawString(isZh ? L"再次点按以取消" : L"Press again to cancel", -1, &activeSubFont,
                             Gdiplus::RectF(padX + 20.0f, by + 166.0f, btnW - 40.0f, 46.0f),
                             &centerFmt, &subWhiteBrush);
            } else if (st == ems911::BTN_NO_EMERGENCY) {
                if (i == ems911::SVC_FIRE) {
                    g.DrawString(isZh ? L"附近无火情" : L"No Fire Nearby", -1, &activeMainFont,
                                 Gdiplus::RectF(padX + 20.0f, by + 92.0f, btnW - 40.0f, 68.0f),
                                 &centerFmt, &whiteBrush);
                    g.DrawString(isZh ? L"请稍后再试" : L"Please try again later", -1, &activeSubFont,
                                 Gdiplus::RectF(padX + 20.0f, by + 166.0f, btnW - 40.0f, 46.0f),
                                 &centerFmt, &subWhiteBrush);
                } else {
                    g.DrawString(isZh ? L"附近无紧急情况" : L"No Emergency Nearby", -1, &noEmergFont,
                                 Gdiplus::RectF(padX + 20.0f, by + 108.0f, btnW - 40.0f, 72.0f),
                                 &centerFmt, &whiteBrush);
                }
            } else {
                const float iconSize = 86.0f;
                const float iconCx = padX + btnW * 0.5f;
                const float iconCy = by + 56.0f + iconSize * 0.5f;
                if (g_svcIcons[i].loaded) {
                    DrawRawRgbaIcon(g, g_svcIcons[i].rgba, g_svcIcons[i].w, g_svcIcons[i].h,
                                    iconCx - iconSize * 0.5f, by + 56.0f, iconSize, iconSize);
                } else if (i == 0) {
                    DrawVectorPoliceShield(g, iconCx, iconCy, iconSize);
                } else if (i == 1) {
                    DrawVectorFireFlame(g, iconCx, iconCy, iconSize);
                } else {
                    DrawVectorMedicalCross(g, iconCx, iconCy, iconSize);
                }
                g.DrawString(isZh ? kLabelsZh[i] : kLabelsEn[i], -1, &btnLabelFont,
                             Gdiplus::RectF(padX + 20.0f, by + 162.0f, btnW - 40.0f, 74.0f),
                             &centerFmt, &whiteBrush);
            }
        }

        g.DrawString(isZh ? L"↑↓选择  Space确定  Ctrl退出"
                          : L"↑↓ Select  Space: Confirm  Ctrl: Exit",
                     -1, &footerHintFont,
                     Gdiplus::RectF(16.0f, 1126.0f, static_cast<float>(SCREEN_W) - 32.0f, 56.0f),
                     &centerFmt, &grayHintBrush);

        if (UploadBitmapToVise(bmp, kMainTexName, &g_mainTexKey)) {
            g_drawnFocusRow    = focusRow;
            g_drawnBtnState[0] = btnState[0];
            g_drawnBtnState[1] = btnState[1];
            g_drawnBtnState[2] = btnState[2];
            g_drawnLang        = isZh ? 1 : 0;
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
                Log("callVCPD [phone]: vise_core.dll not loaded; native phone UI idle");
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

    static void SampleBrandRedFromIcon(const uint8_t* rgba, int w, int h) {
        if (!rgba || w <= 0 || h <= 0) return;
        uint64_t sumR = 0, sumG = 0, sumB = 0, cnt = 0;
        for (int y = 0; y < h; ++y) {
            for (int x = 0; x < w; ++x) {
                const uint8_t* p = rgba + (y * w + x) * 4;
                if (p[3] > 200 && p[0] > 150 && p[0] > static_cast<int>(p[1]) + 60 && p[0] > static_cast<int>(p[2]) + 60) {
                    sumR += p[0];
                    sumG += p[1];
                    sumB += p[2];
                    ++cnt;
                }
            }
        }
        if (cnt > 100) {
            g_brandRedR = static_cast<uint8_t>(sumR / cnt);
            g_brandRedG = static_cast<uint8_t>(sumG / cnt);
            g_brandRedB = static_cast<uint8_t>(sumB / cnt);
        }
    }

    static void EnsureIconLoaded(ULONGLONG now) {
        if (g_iconKey != 0 || !g_uiBound) return;
        if (!VPHONE_HAS(picture_rgba)) return;
        if (g_iconAttempted && now < g_nextIconTryMs) return;
        g_iconAttempted = true;
        g_nextIconTryMs = now + 3000ULL;

        if (!g_iconHasPixels) {
            int w = 0, h = 0;
            const char* usedName = g_cfg.icon_png;
            bool fromFile = LoadIconPngRgba(g_cfg.icon_png, g_iconRgba, 256, &w, &h);
            if (!fromFile && std::strcmp(g_cfg.icon_png, "callVCPD_icon.png") != 0) {
                usedName = "callVCPD_icon.png";
                fromFile = LoadIconPngRgba(usedName, g_iconRgba, 256, &w, &h);
            }
            if (!fromFile) {
                w = 128;
                h = 128;
                for (int i = 0; i < w * h; ++i) {
                    g_iconRgba[i * 4 + 0] = g_brandRedR;
                    g_iconRgba[i * 4 + 1] = g_brandRedG;
                    g_iconRgba[i * 4 + 2] = g_brandRedB;
                    g_iconRgba[i * 4 + 3] = 255;
                }
                Log("callVCPD [phone]: external icon '%s' not loaded; using 128x128 brand-red fallback", g_cfg.icon_png);
            } else {
                SampleBrandRedFromIcon(g_iconRgba, w, h);
                Log("callVCPD [phone]: loaded external icon '%s' (%dx%d)", usedName, w, h);
            }
            g_iconW = w;
            g_iconH = h;
            g_iconHasPixels = true;

            const char* svcIconNames[3] = { g_cfg.police_icon_png, g_cfg.fire_icon_png, g_cfg.medical_icon_png };
            for (int i = 0; i < 3; ++i) {
                int sw = 0, sh = 0;
                if (LoadIconPngRgba(svcIconNames[i], g_svcIcons[i].rgba, 256, &sw, &sh)) {
                    g_svcIcons[i].w = sw;
                    g_svcIcons[i].h = sh;
                    g_svcIcons[i].loaded = true;
                    Log("callVCPD [phone]: loaded custom service icon[%d] '%s' (%dx%d)", i, svcIconNames[i], sw, sh);
                }
            }
        }

        uint64_t key = 0;
        const size_t bytes = static_cast<size_t>(g_iconW) * static_cast<size_t>(g_iconH) * 4u;
        vise_status_t st = g_ui.picture_rgba(g_ui.ctx, "callvcpd_badge", static_cast<uint32_t>(g_iconW), static_cast<uint32_t>(g_iconH), g_iconRgba, bytes, &key);
        if (st == VISE_OK && key != 0) {
            g_iconKey = key;
            Log("callVCPD [phone]: registered %dx%d icon (brandRed=#%02X%02X%02X, key=0x%016llX)",
                g_iconW, g_iconH,
                g_brandRedR, g_brandRedG, g_brandRedB, (unsigned long long)key);
        } else if (!g_iconWarned) {
            g_iconWarned = true;
            Log("callVCPD [phone]: picture_rgba returned %d (key=0x%016llX), will retry", static_cast<int>(st), (unsigned long long)key);
        }
    }

    static void OpenAppScreen(ULONGLONG now, void* ctx, const char* trigger) {
        RefreshGameLanguage(now, true);
        g_screenUp = true;
        g_phone_app_open.store(true, std::memory_order_release);
        g_screenAtMs = now;
        g_focusRow = 0;
        g_drawnFocusRow = -1;
        ClearPendingNav();
        if (VPHONE_HAS(phone_overlay_set)) {
            g_overlayClaimed = (g_ui.phone_overlay_set(ctx, OVERLAY_TOKEN, 1,
                                IsUiChinese() ? "紧急呼叫" : "911") == VISE_OK);
        }
        BuildSplashTexture();
        Log("callVCPD [phone]: 911 app opened via %s (lang=%s)", trigger ? trigger : "?", IsUiChinese() ? "zh" : "en");
    }

    static void CloseAppScreen(ULONGLONG now, bool graceCancel, const char* reason) {
        if (!g_screenUp) return;
        g_screenUp = false;
        g_lastClosedMs = now;
        g_phone_app_open.store(false, std::memory_order_release);
        DetachRenderTarget();
        if (g_overlayClaimed && g_uiBound && VPHONE_HAS(phone_overlay_set)) {
            g_ui.phone_overlay_set(g_ui.ctx, OVERLAY_TOKEN, 0, nullptr);
            g_overlayClaimed = false;
        }
        ClearPendingNav();
        if (graceCancel) {
            g_cancelGraceUntil = now + 350ULL;
            g_waitCancelKeyUp = true;
            g_cancelHardLimitMs = now + 900ULL;
            DisableControlsList(kPhoneCancelControls, sizeof(kPhoneCancelControls) / sizeof(kPhoneCancelControls[0]));
        }
        Log("callVCPD [phone]: 911 app closed (%s)", reason ? reason : "?");
    }

    static void Tick(ULONGLONG now) {
        if (!TryBindViseGameUi(now)) return;
        void* ctx = g_ui.ctx;

        if (!VPHONE_HAS(phone_app_add) || !VPHONE_HAS(phone_app_poll) || !VPHONE_HAS(phone_screen_state)) {
            return;
        }

        if (g_tileId == 0) {
            EntityRef player = GetPlayerPed();
            if (!player.Valid() || !DoesEntityExist(player)) return;
            EnsureIconLoaded(now);
            if (g_iconKey == 0) return;
        } else if (g_iconKey == 0) {
            EnsureIconLoaded(now);
        }

        const int curTileLang = IsUiChinese() ? 1 : 0;
        if (g_tileId != 0 && !g_screenUp && g_tileLang >= 0 && g_tileLang != curTileLang &&
            VPHONE_HAS(phone_app_remove)) {
            g_ui.phone_app_remove(ctx, g_tileId);
            g_tileId = 0;
            g_tileMissingSinceMs = 0;
            g_tileMissingLogged = false;
            g_nextTileTryMs = 0;
        }

        if (g_tileId == 0) {
            if (now < g_nextTileTryMs) return;
            g_nextTileTryMs = now + 5000;
            RefreshGameLanguage(now, true);
            const bool isZhTile = IsUiChinese();
            const char* tileLabel = isZhTile ? "紧急呼叫" : "911";
            uint32_t tid = 0;
            vise_status_t st = g_ui.phone_app_add(ctx, "callvcpd", tileLabel, g_iconKey, &tid);
            if (tid != 0) {
                g_tileId = tid;
                g_tileLang = isZhTile ? 1 : 0;
                g_tileMissingSinceMs = 0;
                g_tileMissingLogged = false;
                Log("callVCPD [phone]: added standalone tile '%s' (id=0x%08X st=%d)", tileLabel, tid, static_cast<int>(st));
            } else if (!g_tileWarned) {
                g_tileWarned = true;
                Log("callVCPD [phone]: home tile not added yet (st=%d)", static_cast<int>(st));
            }
            return;
        }

        if (!g_screenUp && (now < g_cancelGraceUntil || (g_waitCancelKeyUp && now < g_cancelHardLimitMs))) {
            DisableControlsList(kPhoneCancelControls, sizeof(kPhoneCancelControls) / sizeof(kPhoneCancelControls[0]));
            if (now >= g_cancelGraceUntil) {
                const bool held = ((GetAsyncKeyState(VK_CONTROL) & 0x8000) != 0) ||
                                  ((GetAsyncKeyState(VK_ESCAPE) & 0x8000) != 0) ||
                                  ((GetAsyncKeyState(VK_BACK) & 0x8000) != 0);
                if (!held) {
                    g_waitCancelKeyUp = false;
                }
            }
        } else if (g_waitCancelKeyUp && now >= g_cancelHardLimitMs) {
            g_waitCancelKeyUp = false;
        }

        uint32_t openedId = 0;
        if (g_ui.phone_app_poll(ctx, g_tileId, &openedId) == VISE_OK && openedId != 0 && !g_screenUp) {
            OpenAppScreen(now, ctx, "poll");
        } else if (!g_screenUp && VPHONE_HAS(phone_grid_snapshot) && now > g_lastClosedMs + 400ULL) {
            vise_gameui_phone_state_v1 pst{};
            pst.size = static_cast<uint32_t>(sizeof(pst));
            if (g_ui.phone_screen_state(ctx, &pst) == VISE_OK &&
                pst.home_active != 0 && pst.home_fill_active == 0 && pst.native_overlay_busy == 0) {
                vise_gameui_phone_grid_v1 grid{};
                grid.size = static_cast<uint32_t>(sizeof(grid));
                if (g_ui.phone_grid_snapshot(ctx, &grid) == VISE_OK && grid.count > 0 && grid.count <= 64) {
                    bool tileFound = false;
                    for (uint32_t i = 0; i < grid.count; ++i) {
                        if (grid.tiles[i].app_id == g_tileId) {
                            tileFound = true;
                            break;
                        }
                    }
                    if (!tileFound) {
                        if (g_tileMissingSinceMs == 0) g_tileMissingSinceMs = now;
                        if (!g_tileMissingLogged && (now - g_tileMissingSinceMs) >= 1500ULL) {
                            g_tileMissingLogged = true;
                            Log("callVCPD [phone]: warning tile 0x%08X not present in grid count=%u", g_tileId, grid.count);
                        }
                    } else {
                        g_tileMissingSinceMs = 0;
                        g_tileMissingLogged = false;
                        if (grid.inputs_enabled != 0 &&
                            grid.focused_index >= 0 &&
                            static_cast<uint32_t>(grid.focused_index) < grid.count &&
                            grid.tiles[grid.focused_index].app_id == g_tileId &&
                            (pst.focused_app_kind != VISE_GAMEUI_PHONE_FOCUS_VISE_APP || pst.focused_app_id != g_tileId)) {
                            if ((now - g_desyncLoggedMs) >= 3000ULL) {
                                g_desyncLoggedMs = now;
                                Log("callVCPD [phone]: focus desync on tile slot=%d (pstKind=%u pstId=0x%X)",
                                    grid.focused_index, pst.focused_app_kind, pst.focused_app_id);
                            }
                            if (NativeIsControlJustPressed(0, Joaat("INPUT_CELLPHONE_SELECT")) ||
                                NativeIsControlJustPressed(0, Joaat("INPUT_FRONTEND_ACCEPT"))) {
                                DisableControlAction(0, Joaat("INPUT_CELLPHONE_SELECT"), true);
                                DisableControlAction(0, Joaat("INPUT_FRONTEND_ACCEPT"), true);
                                OpenAppScreen(now, ctx, "grid_failsafe");
                            }
                        }
                    }
                }
            } else {
                g_tileMissingSinceMs = 0;
            }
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

        const bool upReq   = g_phone_up_req.exchange(false, std::memory_order_acq_rel);
        const bool downReq = g_phone_down_req.exchange(false, std::memory_order_acq_rel);
        const bool okReq   = g_phone_ok_req.exchange(false, std::memory_order_acq_rel);
        const bool backReq = g_phone_back_req.exchange(false, std::memory_order_acq_rel);

        EntityRef player = GetPlayerPed();
        if (!phoneOpen || !player.Valid() || IsEntityDead(player)) {
            CloseAppScreen(now, false, "phone_closed");
            return;
        }

        DisableControlsList(kPhoneNavControls, sizeof(kPhoneNavControls) / sizeof(kPhoneNavControls[0]));

        const ULONGLONG elapsed = now - g_screenAtMs;
        if (elapsed > 200 && backReq) {
            CloseAppScreen(now, true, "back");
            return;
        }

        if (elapsed >= SPLASH_TOTAL_MS) {
            if (upReq) {
                g_focusRow = (g_focusRow + 2) % 3;
            } else if (downReq) {
                g_focusRow = (g_focusRow + 1) % 3;
            }
            if (okReq && (now - g_lastOkMs) >= 350ULL) {
                g_lastOkMs = now;
                ems911::ToggleService(g_focusRow, now);
            }
        }

        const bool isZh = IsUiChinese();
        const int curLang = isZh ? 1 : 0;
        const int curState[3] = {
            static_cast<int>(ems911::GetButtonState(0, now)),
            static_cast<int>(ems911::GetButtonState(1, now)),
            static_cast<int>(ems911::GetButtonState(2, now)),
        };
        static ULONGLONG s_lastMainTexFailMs = 0;
        static ULONGLONG s_lastSplashTexFailMs = 0;
        const bool needMain = (g_mainTexKey == 0ULL ||
                               g_drawnFocusRow != g_focusRow ||
                               g_drawnBtnState[0] != curState[0] ||
                               g_drawnBtnState[1] != curState[1] ||
                               g_drawnBtnState[2] != curState[2] ||
                               g_drawnLang != curLang);
        if (needMain && (g_mainTexKey != 0ULL || s_lastMainTexFailMs == 0 || (now - s_lastMainTexFailMs) >= 500ULL)) {
            BuildMainTexture(g_focusRow, curState, isZh);
            if (g_mainTexKey == 0ULL) s_lastMainTexFailMs = now;
            else s_lastMainTexFailMs = 0;
        }
        if (!g_splashBuilt && (s_lastSplashTexFailMs == 0 || (now - s_lastSplashTexFailMs) >= 500ULL)) {
            BuildSplashTexture();
            if (!g_splashBuilt) s_lastSplashTexFailMs = now;
            else s_lastSplashTexFailMs = 0;
        }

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

    static bool NeedsPerFrameTick(ULONGLONG now) {
        if (g_screenUp) return true;
        if (g_tileId == 0) return false;
        if (now < g_cancelGraceUntil) return true;
        if (g_waitCancelKeyUp && now < g_cancelHardLimitMs) return true;
        return false;
    }

    static std::atomic<bool> g_shutdownOnce{false};

    static void Shutdown() {
        if (g_shutdownOnce.exchange(true, std::memory_order_acq_rel)) return;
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
            if (g_iconKey != 0ULL && VPHONE_HAS(picture_release)) {
                g_ui.picture_release(ctx, g_iconKey);
                g_iconKey = 0ULL;
            }
            g_splashBuilt = false;
            if (g_tileId != 0 && VPHONE_HAS(phone_app_remove)) {
                g_ui.phone_app_remove(ctx, g_tileId);
                g_tileId = 0;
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
    g_stopRequested.store(true, std::memory_order_release);
}

// ============================================================================
// Main Script Fiber
// ============================================================================
static void ReloadRuntimeConfig() {
    g_cfg.blue_circle_scanner_audio = GetIniInt("blue_circle_scanner_audio", g_cfg.blue_circle_scanner_audio);
    g_cfg.scanner_radio_mode        = GetIniInt("scanner_radio_mode", g_cfg.scanner_radio_mode);
    if (g_cfg.scanner_radio_mode > 0) g_cfg.scanner_radio_mode = 1;
    else if (g_cfg.scanner_radio_mode < 0) g_cfg.scanner_radio_mode = -1;
    g_cfg.emergency_scan_radius     = GetIniFloat("emergency_scan_radius", g_cfg.emergency_scan_radius);
    if (g_cfg.emergency_scan_radius < 20.0f)  g_cfg.emergency_scan_radius = 20.0f;
    if (g_cfg.emergency_scan_radius > 250.0f) g_cfg.emergency_scan_radius = 250.0f;
    g_cfg.police_stay_seconds       = GetIniInt("police_stay_seconds", g_cfg.police_stay_seconds);
    if (g_cfg.police_stay_seconds < 5)   g_cfg.police_stay_seconds = 5;
    if (g_cfg.police_stay_seconds > 180) g_cfg.police_stay_seconds = 180;
    g_cfg.police_dispatch_level     = GetIniInt("police_dispatch_level", g_cfg.police_dispatch_level);
    if (g_cfg.police_dispatch_level < 1) g_cfg.police_dispatch_level = 1;
    if (g_cfg.police_dispatch_level > 5) g_cfg.police_dispatch_level = 5;
    const int newDebug              = GetIniInt("debug", g_cfg.debug);

    g_scanner.SetManualOverride(g_cfg.scanner_radio_mode);

    AcquireSRWLockExclusive(&g_logLock);
    if (newDebug && !g_logFile) {
        char tmp[MAX_PATH] = {};
        if (GetTempPathA(MAX_PATH, tmp) > 0) {
            char logPath[MAX_PATH] = {};
            std::snprintf(logPath, sizeof(logPath), "%scallVCPD.log", tmp);
            g_logFile = std::fopen(logPath, "a");
        }
    } else if (!newDebug && g_logFile) {
        std::fflush(g_logFile);
        std::fclose(g_logFile);
        g_logFile = nullptr;
    }
    g_cfg.debug = newDebug;
    ReleaseSRWLockExclusive(&g_logLock);

    Log("[SETTINGS] Hot-reloaded callVCPD.ini (scanner_audio=%d radio_mode=%d scan_r=%.0fm stay=%ds lvl=%d debug=%d)",
        g_cfg.blue_circle_scanner_audio, g_cfg.scanner_radio_mode,
        g_cfg.emergency_scan_radius, g_cfg.police_stay_seconds,
        g_cfg.police_dispatch_level, g_cfg.debug);
}

static void ScriptMain() {
    LoadConfig();
    InitEnginePointers();
    g_scanner.SetManualOverride(g_cfg.scanner_radio_mode);

    ULONGLONG start = GetTickCount64();
    g_ready_tick = start + static_cast<ULONGLONG>(g_cfg.startup_delay_ms);
    ULONGLONG lastLangMs    = 0;
    ULONGLONG lastScannerMs = 0;
    uint32_t  peoSettingsSeq = 0;

    while (!g_stopRequested.load(std::memory_order_acquire)) {
        if (PeoSettingsCoord::PollModuleChanged(PeoSettingsCoord::MOD_CALL_VCPD, peoSettingsSeq)) {
            ReloadRuntimeConfig();
        }
        if (!g_cfg.enabled) {
            vh::scriptWait(500);
            continue;
        }
        const ULONGLONG preNow = GetTickCount64();
        vh::scriptWait(vphone::NeedsPerFrameTick(preNow) ? 0u : 50u);
        ULONGLONG now = GetTickCount64();
        if (now < g_ready_tick) continue;

        if ((now - lastScannerMs) >= 150) {
            lastScannerMs = now;
            fast_mem::BeginTick(static_cast<DWORD>(now));
            ems911::Maintain(now);
            MaintainEmergencyScanner(now);
        }

        if ((now - lastLangMs) >= 1000) {
            lastLangMs = now;
            RefreshGameLanguage(now);
        }

        vphone::Tick(now);
    }

    ems911::Shutdown();
    vphone::Shutdown();
    ShutdownAmbientScanner2D(true);
    g_scanner.Shutdown(CountActiveEmergencyIncidents() > 0);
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
        Log("callVCPD 7.3 (911 App) loaded");
    } else if (reason == DLL_PROCESS_DETACH) {
        g_stopRequested.store(true, std::memory_order_release);
        if (g_owner) {
            if (vh::keyboardHandlerUnregister) vh::keyboardHandlerUnregister(OnKey);
            if (vh::scriptUnregister) vh::scriptUnregister(module);
            g_owner = false;
        }
        ShutdownAmbientScanner2D(false);
        g_scanner.Shutdown(false);
        PeoSettingsCoord::Shutdown();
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
