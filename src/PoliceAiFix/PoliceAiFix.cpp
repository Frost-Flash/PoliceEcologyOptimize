// ============================================================================
// PoliceAiFix.asi (v2.9.1) — GTA VI v1.0.2.1 (PE TimeDateStamp 1794606036)
//   1. Blue-circle anti-shooter fix: selectively suppresses LawOrderComponent::Tick
//      (RVA 0x100FF10) for engaged cops and issues TASK_COMBAT_HATED_TARGETS once.
//   2. Cop direct LOS witness (melee on player/NPC/cop + gunfire) -> LAW::REPORT_CRIME
//      (on-foot melee evidence required; vehicle collisions excluded).
//   3. Cop-vs-NPC combat outside active law zones -> native wanted report.
// ============================================================================

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cstdlib>
#include <cmath>
#include <atomic>
#include "../common/BlueCircleScanner.h"
#include "../common/ArrestCoordination.h"
#include "../common/NpcWantedReport.h"
#include "../common/MissionGuard.h"
#include "../common/EntityScriptGuard.h"
#include "../common/PeoSettingsCoord.h"

// ============================================================================
// Compile-time JOAAT hash
// ============================================================================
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

// ============================================================================
// Verified Engine Offsets — GTA VI Xbox Build v1.0.2.1 (TimeDateStamp 1794606036)
// ============================================================================
static constexpr uint32_t EXPECTED_PE_TIMESTAMP = 1794606036u;

static constexpr uintptr_t RVA_PED_POOL          = 0x0ABB6918;
static constexpr uintptr_t RVA_LAW_INCIDENT_POOL = 0x0A02CEB8;
static constexpr uintptr_t RVA_C4A_POOL          = 0x099AB248;
static constexpr uintptr_t RVA_PED_ECS_MGR       = 0x0AB56E30;
static constexpr uintptr_t RVA_RESOLVE_ENTITY    = 0x0526E340;
static constexpr uintptr_t RVA_BUILD_ENTITY_REF  = 0x0512AEA0; // mode=2
static constexpr uintptr_t RVA_GET_PED_LAW_COMP  = 0x04E59150;
static constexpr uintptr_t RVA_IS_PED_A_COP      = 0x04EF62D0;
static constexpr uintptr_t RVA_IS_LOCAL_PLAYER   = 0x04DA28F0;
static constexpr uintptr_t RVA_IS_PLAYER_COMPANION = 0x05226D60;
static constexpr uintptr_t RVA_HAS_PED_C4A        = 0x04FD55E0;
static constexpr uintptr_t RVA_GET_PED_C4A        = 0x00D01E10;
static constexpr uintptr_t RVA_HAS_PED_C40        = 0x050EA240;
static constexpr uintptr_t RVA_ATTACH_PED_C4A     = 0x05D0E400;
static constexpr uintptr_t RVA_ATTACH_PED_C40     = 0x05DC3530;
static constexpr uintptr_t RVA_WANTED_THRESHOLD   = 0x009B1520;
static constexpr uintptr_t RVA_CRIME_DESC_HASH    = 0x00886630;
static constexpr uintptr_t RVA_CRIME_REPORT_INIT  = 0x05834D60;
static constexpr uintptr_t RVA_CRIME_REPORT_SETUP = 0x05750F80;
static constexpr uintptr_t RVA_CAPTURE_PED_DESC   = 0x04FD5630;
static constexpr uintptr_t RVA_CAPTURE_VEH_DESC   = 0x05BB3250;
static constexpr uintptr_t RVA_CRIME_REPORT_FIN   = 0x05CB85F0;
static constexpr uintptr_t RVA_LAW_REPORT_CRIME   = 0x01DD72B0;
static constexpr uintptr_t RVA_GET_PED_LAW_ORDER  = 0x04EF6310;
static constexpr uintptr_t RVA_GET_LAW_SQUAD      = 0x04FCE000;
static constexpr uintptr_t RVA_GET_LAW_INCIDENT   = 0x00F371E0;
static constexpr uintptr_t RVA_LAW_ORDER_TICK     = 0x0100FF10;

static constexpr uint8_t EXPECTED_LAW_TICK_PROLOGUE[16] = {
    0x41, 0x56,                   // push r14
    0x56,                         // push rsi
    0x57,                         // push rdi
    0x53,                         // push rbx
    0x48, 0x83, 0xEC, 0x28,       // sub rsp, 0x28
    0x48, 0x89, 0xCF,             // mov rdi, rcx
    0x48, 0x8B, 0x49, 0x08        // mov rcx, [rcx+0x8]
};

// ============================================================================
// Verified GTA VI Native Hashes (from ViceHook SDK & game binary)
// ============================================================================
static constexpr uint64_t N_PLAYER_PED_ID                      = 0x6471F11FF69D8A77ull;
static constexpr uint64_t N_SECONDARY_PLAYER_PED               = 0xDA47D31E9BE29968ull;
static constexpr uint64_t N_DOES_ENTITY_EXIST                  = 0xD1F0E9882BD42914ull;
static constexpr uint64_t N_IS_PED_DEAD_OR_DYING               = 0x7736AFC7CCE82124ull;
static constexpr uint64_t N_IS_PED_A_PLAYER                    = 0x73934974EDACB3CBull;
static constexpr uint64_t N_ARE_BOTH_PEDS_IN_SAME_BUDDY_GROUP  = 0xAB7822DC01A10F2Dull;
static constexpr uint64_t N_IS_PED_A_COP                       = 0xCC532654BF7AE433ull;
static constexpr uint64_t N_IS_PED_HUMAN                       = 0x566D8862467FF9E2ull;
static constexpr uint64_t N_IS_PED_SHOOTING                    = 0x32F80E5ECB9E97D7ull;
static constexpr uint64_t N_IS_PED_IN_COMBAT                   = 0x9959D871B7A60E03ull;
static constexpr uint64_t N_IS_PED_IN_MELEE_COMBAT             = 0xE152AEA6B1DF64D3ull;
static constexpr uint64_t N_GET_MELEE_TARGET_FOR_PED           = 0xED6802C6E75C1611ull;
static constexpr uint64_t N_HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY  = 0xEEBC537984918413ull;
static constexpr uint64_t N_GET_ENTITY_HEALTH                  = 0x158C3F087DC97878ull;
static constexpr uint64_t N_GET_PED_MAX_HEALTH                 = 0x17CDB10CB8FF5BE9ull;
static constexpr uint64_t N_HAS_ENTITY_CLEAR_LOS_TO_ENTITY            = 0xD2DC5E5303200848ull;
static constexpr uint64_t N_GET_ENTITY_COORDS                         = 0x6C660BB25792A0F9ull;
static constexpr uint64_t N_IS_PED_FACING_PED                         = 0xF5ABA55C28E9B624ull;
static constexpr uint64_t N_LAW_REPORT_CRIME                          = 0xF787567009FC7988ull;
static constexpr uint64_t N_GET_WANTED_INCIDENT_FOR_PED               = 0xC6083B9EAAA46238ull;
static constexpr uint64_t N_SET_WANTED_AI_COMBAT_INFO                 = 0xC359E06DA2A87B62ull;
static constexpr uint64_t N_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS   = 0x5B81B0768A340DF4ull;
static constexpr uint64_t N_REPORT_POLICE_SPOTTED_PLAYER              = 0x05963394343308C0ull;
static constexpr uint64_t N_CLEAR_ENTITY_LAST_DAMAGE_ENTITY    = 0xB23102F044E65382ull;
static constexpr uint64_t N_IS_PED_IN_ANY_VEHICLE              = 0xE2DA35F466854298ull;
static constexpr uint64_t N_IS_PED_FLEEING                     = 0xC7E07B7D44331FF4ull;
static constexpr uint64_t N_IS_PED_ARMED                       = 0xF5C1568E3496F097ull;
static constexpr uint64_t N_IS_PED_WEAPON_READY_TO_SHOOT       = 0x0D0D98B647F35D6Bull;
static constexpr uint64_t N_GET_PLAYER_WANTED_LEVEL            = 0xF6740262543ACD06ull;
static constexpr uint64_t N_IS_LAW_INCIDENT_ACTIVE             = 0xEA75345552BFE39Cull;
static constexpr uint64_t N_GET_WANTED_LEVEL_RADIUS            = 0x3D2CC1941DB023F0ull;
static constexpr uint64_t N_GET_PED_RELATIONSHIP_GROUP_HASH    = 0x9D26A0FB82422FB7ull;
static constexpr uint64_t N_SET_PED_RELATIONSHIP_GROUP_HASH    = 0x7D62226D37F58B53ull;
static constexpr uint64_t N_ADD_RELATIONSHIP_GROUP             = 0xD6A6DBC9C781CF9Aull;
static constexpr uint64_t N_SET_RELATIONSHIP_BETWEEN_GROUPS    = 0xC8A5C85240DA1476ull;
static constexpr uint64_t N_SET_DECISION_MAKER_TO_DEFAULT      = 0x7C7049199463A3C7ull;
static constexpr uint64_t N_SET_PED_COMBAT_INFO                = 0x65906998C42CE8FFull;
static constexpr uint64_t N_SET_PED_COMBAT_ATTRIBUTES          = 0xF86A1FE660886B8Cull;
static constexpr uint64_t N_SET_PED_CONFIG_FLAG                = 0x40BE3B9CE6EC01B3ull;
static constexpr uint64_t N_SET_CAN_LAW_ARREST_PED             = 0x3F4D07D3293F5738ull;
static constexpr uint64_t N_SET_PED_KEEP_TASK                  = 0xF043FD1068E2C789ull;
static constexpr uint64_t N_REGISTER_TARGET                    = 0x05CB045DD0DA2651ull; // 3 args
static constexpr uint64_t N_TASK_COMBAT_PED                    = 0xF8453B7B0E991B7Bull; // 6 args
static constexpr uint64_t N_TASK_COMBAT_HATED_TARGETS          = 0x5D642A687E7D4A9Eull; // 10 slots (verified 0x44C4890)
static constexpr uint64_t N_GET_SCRIPT_TASK_STATUS             = 0x79CD772A880E4147ull; // 3 args
static constexpr uint64_t N_GET_IS_TASK_ACTIVE                 = 0x3855BEAA4F89FCCEull; // 2 args
static constexpr uint64_t N_CLEAR_PED_TASKS                    = 0xE9500D321E10C3EDull; // 2 args

static constexpr uint32_t HASH_REL_COP                    = Joaat("COP");                   // 0xA49E591C
static constexpr uint32_t HASH_CI_AGGRESSIVE              = 0xC91D8B07u;                    // StandardPedAggressive
static constexpr uint32_t HASH_CI_POLICE                  = Joaat("Police");                // 0x79FBB0C5
static constexpr uint32_t HASH_SCRIPT_COMBAT              = 0x00000015u;                    // SCRIPT_TASK_COMBAT
static constexpr uint32_t HASH_CRIME_UNARMED_ASSAULT      = 0x5098CC5Au;
static constexpr uint32_t HASH_CRIME_UNARMED_ASSAULT_LAW  = 0x1D8A80B3u;
static constexpr uint32_t HASH_CRIME_ATTEMPTED_MURDER     = 0x123B539Fu;
static constexpr uint32_t HASH_CRIME_ATTEMPTED_MURDER_LAW = 0x201B821Eu;
static constexpr uint32_t HASH_LAW_COMBAT_NONLETHAL       = 0xD09FF217u;
static constexpr uint32_t HASH_LAW_COMBAT_LETHAL          = 0x11CA4541u;
static constexpr int      TASK_ID_COMBAT                  = 0x192;                          // CTaskCombat verified ID

// ============================================================================
// ViceHook Dynamic Imports
// ============================================================================
struct EntityRef {
    uint64_t lo;
    uint64_t hi;
    bool valid() const { return lo != 0 || hi != 0; }
    bool operator==(const EntityRef& o) const { return lo == o.lo && hi == o.hi; }
};

using FnScriptRegister   = void (*)(HMODULE, void (*)());
using FnScriptUnregister = void (*)(HMODULE);
using FnScriptWait       = void (*)(DWORD);
using FnNativeInit       = void (*)(uint64_t);
using FnNativePush64     = void (*)(uint64_t);
using FnNativeCall       = uint64_t* (*)();
using FnNativeExists     = int (*)(uint64_t);
using FnGetGameBase      = uintptr_t (*)();

static FnScriptRegister   vh_scriptRegister   = nullptr;
static FnScriptUnregister vh_scriptUnregister = nullptr;
static FnScriptWait       vh_scriptWait       = nullptr;
static FnNativeInit       vh_nativeInit       = nullptr;
static FnNativePush64     vh_nativePush64     = nullptr;
static FnNativeCall       vh_nativeCall       = nullptr;
static FnNativeExists     vh_nativeExists     = nullptr;
static FnGetGameBase      vh_getGameBase      = nullptr;

using FnResolveEntity    = uintptr_t (*)(EntityRef*);
using FnBuildEntityRef   = void (*)(void*, EntityRef*, int);
using FnGetPedLawComp    = void* (*)(uint32_t);
using FnIsPedACop        = bool (*)(void*, uint8_t);
using FnSlotBool         = uint8_t (*)(uint32_t);
using FnSlotPtr          = void* (*)(uint32_t);
using FnAttachPedComp    = void* (*)(void*, void*);
using FnWantedThreshold  = int (*)(int);
using FnResolveCrimeHash = void (*)(uint32_t*, const uint32_t*);
using FnCrimeReportInit  = void* (*)(void*);
using FnCrimeReportSetup = void* (*)(void*, uint32_t, void*, void*, void*, void*);
using FnCapturePedDesc   = void (*)(void*, void*, int, uint8_t, uint8_t);
using FnCaptureVehDesc   = void (*)(void*, void*, int);
using FnCrimeReportFin   = void (*)(void*);
using FnLawReportCrime   = void (*)(void*, void*);
using FnGetPedLawOrder   = void* (*)(uint32_t);
using FnGetLawSquad      = void* (*)(uint32_t);
using FnGetLawIncident   = void* (*)(uint32_t);
using FnLawOrderTick     = void (*)(void*);
using FnConvertPos       = void (*)(const float* local4, float* world4);

static constexpr uintptr_t RVA_CONVERT_POS   = 0x04DC3790;

static FnResolveEntity    g_fnResolve        = nullptr;
static FnBuildEntityRef   g_fnBuildRef       = nullptr;
static FnConvertPos       g_fnConvertPos     = nullptr;

static inline bool ReadEntityWorldPosFast(uintptr_t pedObj, float& outX, float& outY, float& outZ) {
    if (!g_fnConvertPos || pedObj <= 0x10000ULL) return false;
    alignas(16) float local4[4] = {};
    if (!fast_mem::SafeRead(pedObj + 0x70, local4, sizeof(local4))) return false;
    alignas(16) float world4[4] = {};
    g_fnConvertPos(local4, world4);
    if (!std::isfinite(world4[0]) || !std::isfinite(world4[1]) || !std::isfinite(world4[2])) return false;
    outX = world4[0];
    outY = world4[1];
    outZ = world4[2];
    return true;
}

struct PedMetaCache {
    EntityRef ref{};
    uint32_t  relCur     = 0;
    DWORD     relStampMs = 0;
    uint8_t   valid      = 0;
    uint8_t   isHuman    = 0;
    uint8_t   sameBuddy  = 0;
};
static PedMetaCache g_pedMeta[1024];
static FnGetPedLawComp    g_fnGetLawComp     = nullptr;
static FnIsPedACop        g_fnIsPedACop      = nullptr;
static FnSlotBool         g_fnIsLocalPlayer  = nullptr;
static FnSlotBool         g_fnIsPlayerCompanion = nullptr;
static FnSlotBool         g_fnHasC4A         = nullptr;
static FnSlotPtr          g_fnGetC4A         = nullptr;
static FnSlotBool         g_fnHasC40         = nullptr;
static FnAttachPedComp    g_fnAttachC4A      = nullptr;
static FnAttachPedComp    g_fnAttachC40      = nullptr;
static FnWantedThreshold  g_fnThreshold      = nullptr;
static FnResolveCrimeHash g_fnCrimeDescHash  = nullptr;
static FnCrimeReportInit  g_fnReportInit     = nullptr;
static FnCrimeReportSetup g_fnReportSetup    = nullptr;
static FnCapturePedDesc   g_fnCapturePedDesc = nullptr;
static FnCaptureVehDesc   g_fnCaptureVehDesc = nullptr;
static FnCrimeReportFin   g_fnReportFin      = nullptr;
static FnLawReportCrime   g_fnReportCrime    = nullptr;
static FnGetPedLawOrder   g_fnGetLawOrder    = nullptr;
static FnGetLawSquad      g_fnGetLawSquad    = nullptr;
static FnGetLawIncident   g_fnGetIncident    = nullptr;
static bc_scanner::Controller g_scanner;

static HMODULE   g_hModule        = nullptr;
static uintptr_t g_gameBase       = 0;
static bool      g_buildVerified  = false;
static std::atomic<bool> g_shutdown{false};

// ============================================================================
// Safe Memory Read Helper
// ============================================================================
template <typename T>
static bool SafeRead(uintptr_t addr, T* out) {
    return fast_mem::SafeReadPtr(addr, out);
}

// ============================================================================
// Configuration (PoliceAiFix.ini)
// ============================================================================
struct Config {
    bool  enabled                  = true;
    // Fix 1: Blue-Circle Anti-Shooter Fix
    bool  fixBlueCircleShooters    = true;
    bool  onlyInBlueCircle         = true;
    bool  useEngineHook            = true;
    int   combatMode               = 0;      // 0 = TASK_COMBAT_HATED_TARGETS (native multi-target AI), 1 = locked single-target TASK_COMBAT_PED
    bool  overrideCombatInfo       = true;   // Temporarily use StandardPedAggressive while fighting threats (restored to Police on disengage)
    float reactRadius              = 85.0f;
    float disengageRadius          = 130.0f;
    int   threatMemoryMs           = 15000;
    int   reissueCooldownMs        = 2000;   // Base backoff when a cop's task is dropped
    int   maxEngagedCops           = 16;
    // Fix 2: Police React to NPC Melee Attacks Against Player
    bool  fixNpcMeleePlayer        = true;
    bool  meleeIgnoreWhenWanted    = true;   // If player already has wanted stars (>0), don't divert cops away from hunting the player
    float meleeReactRadius         = 30.0f;  // Max distance from melee attacker for nearby cops (foot & vehicle) to respond
    float meleeDisengageRadius     = 75.0f;  // Distance at which cops disengage a melee threat
    int   meleeThreatMemoryMs      = 15000;  // How long a melee attacker stays hostile after last swing/hit
    // Pure native LAW::REPORT_CRIME reporting mode (Fix 2 & Fix 3)
    bool  useNativeReportCrime       = false;  // 0 = CCrimeReport (with initial dispatch voice + ped/veh desc), 1 = LAW::REPORT_CRIME
    bool  nativeReportDispatchCoords = true;   // 1 = call _CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS after REPORT_CRIME
    // Realistic cop direct LOS witness policy (Fix 2)
    float meleeWitnessRadius         = 25.0f;  // Effective max melee witness distance; min(melee_react_radius, this)
    float meleeCloseWitnessRadius    = 5.0f;   // <= this distance: close peripheral/auditory awareness (no facing required)
    float meleeWitnessFovDeg         = 150.0f; // Total FOV cone in degrees (converted to half-angle radians for IS_PED_FACING_PED)
    bool  meleeRequireOnDutyCop      = false;  // false = any cop can witness, true = only lawOrderState >= 1
    bool  meleeWitnessOnFootOnly     = false;  // false = driving/in-vehicle cops can witness too
    bool  meleeWitnessRequireLos     = true;   // 1 = verify HAS_ENTITY_CLEAR_LOS_TO_ENTITY direct line of sight
    bool  copWitnessNpcCrimes        = true;   // 1 = cops also directly witness NPC-vs-NPC/cop melee & NPC gunfire
    float copGunWitnessRadius        = 45.0f;  // Max distance for cop directly witnessing NPC gunfire
    int   meleeMinDamage             = 5;      // Minimum actual HP loss required to confirm a melee assault (0=any hit flag)
    // Fix 3: When no blue circle exists, cop shooting/attacking NPC makes NPC wanted + spawns blue circle
    bool  copAttackNpcBlueCircle   = true;
    int   copAttackMeleeStars      = 2;      // Melee attack -> 2 stars
    int   copAttackGunStars        = 3;      // Gunfire -> 3 stars
    int   copAttackCooldownMs      = 15000;  // Cooldown after previous blue circle clears before next trigger
    bool  blueCircleScannerAudio   = true;   // Pre-arm 2D police dispatch scanner before creating blue circle
    // Mission guard: suspend all PoliceAiFix features while the player is in a mission
    bool  missionGuardEnabled      = true;
    int   missionGuardResumeDelayMs = 2000;
    bool  filterPop7Peds           = false;  // 1=strictly skip popType==7 (POPTYPE_MISSION), 0=allow freeroam popType==7
    // Performance throttling
    int   activeTickMs             = 50;
    // Diagnostics
    bool  debugLog                 = true;
    int   logIntervalMs            = 2000;
};

static Config g_cfg;
static mission_guard::Guard g_missionGuard;
static std::atomic<bool> g_missionSuspended{false};
static char   g_iniPath[MAX_PATH] = {};
static char   g_logPath[MAX_PATH] = {};
static FILE*  g_logFile           = nullptr;

static void LogMsg(const char* fmt, ...) {
    if (!g_cfg.debugLog || !g_logFile) return;
    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(g_logFile, "[%02u:%02u:%02u.%03u] ",
            st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_logFile, fmt, ap);
    va_end(ap);
    fputc('\n', g_logFile);
    static DWORD s_lastFlushMs = 0;
    const DWORD fn = GetTickCount();
    if (s_lastFlushMs == 0 || (fn - s_lastFlushMs) >= 500u) {
        fflush(g_logFile);
        s_lastFlushMs = fn;
    }
}

static void InitPathsAndLog() {
    GetModuleFileNameA(g_hModule, g_iniPath, MAX_PATH);
    char* dot = strrchr(g_iniPath, '.');
    if (dot) strcpy(dot, ".ini");
    else strcat(g_iniPath, ".ini");

    char tempDir[MAX_PATH] = {};
    if (GetTempPathA(MAX_PATH, tempDir) > 0) {
        snprintf(g_logPath, MAX_PATH, "%sPoliceAiFix.log", tempDir);
    } else {
        strcpy(g_logPath, "PoliceAiFix.log");
    }

    auto readInt = [](const char* key, int defVal) -> int {
        return GetPrivateProfileIntA("Settings", key, defVal, g_iniPath);
    };
    auto readFloat = [](const char* key, float defVal) -> float {
        char buf[64] = {};
        char defBuf[64] = {};
        snprintf(defBuf, sizeof(defBuf), "%.2f", defVal);
        GetPrivateProfileStringA("Settings", key, defBuf, buf, sizeof(buf), g_iniPath);
        return static_cast<float>(atof(buf));
    };

    g_cfg.enabled               = readInt("enabled", 1) != 0;
    g_cfg.missionGuardEnabled   = readInt("mission_guard_enabled", 1) != 0;
    g_cfg.missionGuardResumeDelayMs = readInt("mission_guard_resume_delay_ms", 2000);
    g_cfg.filterPop7Peds        = readInt("filter_pop7_peds", 0) != 0;
    g_cfg.fixBlueCircleShooters = readInt("fix_blue_circle_shooters", 1) != 0;
    g_cfg.onlyInBlueCircle      = readInt("only_in_blue_circle", 1) != 0;
    g_cfg.useEngineHook         = readInt("use_engine_hook", 1) != 0;
    g_cfg.combatMode            = readInt("combat_mode", 0);
    g_cfg.overrideCombatInfo    = readInt("override_combat_info", 1) != 0;
    g_cfg.reactRadius           = readFloat("react_radius", 85.0f);
    g_cfg.disengageRadius       = readFloat("disengage_radius", 130.0f);
    g_cfg.threatMemoryMs        = readInt("threat_memory_ms", 15000);
    g_cfg.reissueCooldownMs     = readInt("reissue_cooldown_ms", 2000);
    g_cfg.maxEngagedCops        = readInt("max_engaged_cops", 16);

    g_cfg.fixNpcMeleePlayer     = readInt("fix_npc_melee_player", 1) != 0;
    g_cfg.meleeIgnoreWhenWanted = readInt("melee_ignore_when_player_wanted", 1) != 0;
    g_cfg.meleeReactRadius      = readFloat("melee_react_radius", 30.0f);
    g_cfg.meleeDisengageRadius  = readFloat("melee_disengage_radius", 75.0f);
    g_cfg.meleeThreatMemoryMs   = readInt("melee_threat_memory_ms", 15000);
    g_cfg.useNativeReportCrime       = readInt("use_native_report_crime", 0) != 0;
    g_cfg.nativeReportDispatchCoords = readInt("native_report_dispatch_coords", 1) != 0;
    g_cfg.meleeCloseWitnessRadius    = readFloat("melee_close_witness_radius", 5.0f);
    g_cfg.meleeWitnessRadius         = readFloat("melee_witness_radius", 25.0f);
    g_cfg.meleeWitnessFovDeg         = readFloat("melee_witness_fov_deg", 150.0f);
    g_cfg.meleeRequireOnDutyCop      = readInt("melee_require_on_duty_cop", 0) != 0;
    g_cfg.meleeWitnessOnFootOnly     = readInt("melee_witness_on_foot_only", 0) != 0;
    g_cfg.meleeWitnessRequireLos     = readInt("melee_witness_require_los", 1) != 0;
    g_cfg.copWitnessNpcCrimes        = readInt("cop_witness_npc_crimes", 1) != 0;
    g_cfg.copGunWitnessRadius        = readFloat("cop_gun_witness_radius", 45.0f);
    g_cfg.meleeMinDamage             = readInt("melee_min_damage", 5);
    if (g_cfg.meleeMinDamage < 0)   g_cfg.meleeMinDamage = 0;
    if (g_cfg.meleeMinDamage > 100) g_cfg.meleeMinDamage = 100;

    g_cfg.copAttackNpcBlueCircle = readInt("cop_attack_npc_create_blue_circle", 1) != 0;
    g_cfg.copAttackMeleeStars    = readInt("cop_attack_melee_stars", 2);
    g_cfg.copAttackGunStars      = readInt("cop_attack_gun_stars", 3);
    g_cfg.copAttackCooldownMs    = readInt("cop_attack_incident_cooldown_ms", 15000);
    g_cfg.blueCircleScannerAudio = readInt("blue_circle_scanner_audio", 1) != 0;
    g_cfg.activeTickMs           = readInt("active_tick_ms", 50);

    g_cfg.debugLog              = readInt("debug_log", 1) != 0;
    g_cfg.logIntervalMs         = readInt("log_interval_ms", 2000);

    if (g_cfg.maxEngagedCops < 1)      g_cfg.maxEngagedCops = 1;
    if (g_cfg.maxEngagedCops > 120)    g_cfg.maxEngagedCops = 120;
    if (g_cfg.reissueCooldownMs < 1000) g_cfg.reissueCooldownMs = 1000;
    if (g_cfg.reactRadius < 10.0f)     g_cfg.reactRadius = 10.0f;
    if (g_cfg.disengageRadius < g_cfg.reactRadius + 15.0f) {
        g_cfg.disengageRadius = g_cfg.reactRadius + 15.0f;
    }
    if (g_cfg.meleeReactRadius < 8.0f) g_cfg.meleeReactRadius = 8.0f;
    if (g_cfg.meleeWitnessRadius < 2.0f) g_cfg.meleeWitnessRadius = 2.0f;
    if (g_cfg.meleeWitnessRadius > g_cfg.meleeReactRadius) {
        g_cfg.meleeWitnessRadius = g_cfg.meleeReactRadius;
    }
    if (g_cfg.meleeCloseWitnessRadius < 2.0f) g_cfg.meleeCloseWitnessRadius = 2.0f;
    if (g_cfg.meleeCloseWitnessRadius > g_cfg.meleeWitnessRadius) {
        g_cfg.meleeCloseWitnessRadius = g_cfg.meleeWitnessRadius;
    }
    if (g_cfg.meleeWitnessFovDeg < 40.0f) g_cfg.meleeWitnessFovDeg = 40.0f;
    if (g_cfg.meleeWitnessFovDeg > 360.0f) g_cfg.meleeWitnessFovDeg = 360.0f;
    if (g_cfg.copGunWitnessRadius < 10.0f) g_cfg.copGunWitnessRadius = 10.0f;
    if (g_cfg.copGunWitnessRadius > 100.0f) g_cfg.copGunWitnessRadius = 100.0f;
    if (g_cfg.meleeDisengageRadius < g_cfg.meleeReactRadius + 10.0f) {
        g_cfg.meleeDisengageRadius = g_cfg.meleeReactRadius + 10.0f;
    }
    if (g_cfg.meleeThreatMemoryMs < 3000) g_cfg.meleeThreatMemoryMs = 3000;
    if (g_cfg.copAttackMeleeStars < 1) g_cfg.copAttackMeleeStars = 1;
    if (g_cfg.copAttackMeleeStars > 5) g_cfg.copAttackMeleeStars = 5;
    if (g_cfg.copAttackGunStars < 1)   g_cfg.copAttackGunStars = 1;
    if (g_cfg.copAttackGunStars > 5)   g_cfg.copAttackGunStars = 5;
    if (g_cfg.copAttackCooldownMs < 3000) g_cfg.copAttackCooldownMs = 3000;
    if (g_cfg.missionGuardResumeDelayMs < 0) g_cfg.missionGuardResumeDelayMs = 0;
    if (g_cfg.missionGuardResumeDelayMs > 10000) g_cfg.missionGuardResumeDelayMs = 10000;
    if (g_cfg.activeTickMs < 16) g_cfg.activeTickMs = 16;
    if (g_cfg.activeTickMs > 250) g_cfg.activeTickMs = 250;
    g_missionGuard.enabled = g_cfg.missionGuardEnabled;
    g_missionGuard.resumeDelayMs = static_cast<DWORD>(g_cfg.missionGuardResumeDelayMs);

    if (g_cfg.debugLog) {
        g_logFile = fopen(g_logPath, "w");
    }
}

// ============================================================================
// Lock-Free Suppressed Cop Handle Set (Shared Between Script Thread & AI Hook)
// ============================================================================
static constexpr int MAX_SUPPRESSED = 128;
static std::atomic<uint32_t> g_suppressedHandles[MAX_SUPPRESSED];
static std::atomic<int32_t>  g_suppressedCount{0};
static std::atomic<uint64_t> g_hookSuppressedTicks{0};
static std::atomic<uint64_t> g_hookTotalTicks{0};

static void ClearAllSuppressed() {
    g_suppressedCount.store(0, std::memory_order_release);
    for (int i = 0; i < MAX_SUPPRESSED; ++i) {
        g_suppressedHandles[i].store(0, std::memory_order_release);
    }
}

static bool IsHandleSuppressed(uint32_t pedHandle) {
    if (pedHandle == 0 || g_suppressedCount.load(std::memory_order_acquire) <= 0) return false;
    for (int i = 0; i < MAX_SUPPRESSED; ++i) {
        if (g_suppressedHandles[i].load(std::memory_order_relaxed) == pedHandle) {
            return true;
        }
    }
    return false;
}

static void SetHandleSuppressed(uint32_t pedHandle, bool suppress) {
    if (pedHandle == 0) return;
    if (suppress) {
        int freeSlot = -1;
        for (int i = 0; i < MAX_SUPPRESSED; ++i) {
            uint32_t cur = g_suppressedHandles[i].load(std::memory_order_relaxed);
            if (cur == pedHandle) return;
            if (cur == 0 && freeSlot < 0) freeSlot = i;
        }
        if (freeSlot >= 0) {
            g_suppressedHandles[freeSlot].store(pedHandle, std::memory_order_release);
            g_suppressedCount.fetch_add(1, std::memory_order_release);
        }
    } else {
        for (int i = 0; i < MAX_SUPPRESSED; ++i) {
            if (g_suppressedHandles[i].load(std::memory_order_relaxed) == pedHandle) {
                g_suppressedHandles[i].store(0, std::memory_order_release);
                if (g_suppressedCount.fetch_sub(1, std::memory_order_release) <= 1) {
                    g_suppressedCount.store(0, std::memory_order_release);
                }
            }
        }
    }
}

// ============================================================================
// Layer 1: Clean 64-bit Trampoline Hook on LawOrderComponent::Tick (0x100FF10)
// ============================================================================
static uint8_t*             g_trampoline     = nullptr;
static FnLawOrderTick       g_origLawTick    = nullptr;
static bool                 g_hookInstalled  = false;
static uint8_t              g_savedBytes[16] = {};
static std::atomic<int32_t> g_hookActiveCalls{0};

static void __fastcall Hook_LawOrderTick(void* lawOrder) {
    g_hookActiveCalls.fetch_add(1, std::memory_order_acq_rel);
    g_hookTotalTicks.fetch_add(1, std::memory_order_relaxed);

    bool suppress = false;
    // Mission guard: while SET_MISSION_FLAG is active, never intercept native law
    // order ticks — pass straight through to the original function.
    // Keep bypassing for the whole suspended window (including the resume-delay tail)
    // via the atomic mirror set by ScriptMain; raw flag is checked for the fast entry
    // edge. disabled mod or disabled guard never bypasses.
    const bool rawMissionFlag = (g_gameBase > 0x10000ULL) &&
        ((*reinterpret_cast<const volatile uint8_t*>(g_gameBase + mission_guard::RVA_MISSION_FLAG) != 0) ||
         (*reinterpret_cast<const volatile uint8_t*>(g_gameBase + mission_guard::RVA_PED_SWAP_ACTIVE) != 0));
    const bool missionBypass = g_buildVerified && g_cfg.enabled && g_cfg.missionGuardEnabled &&
        (g_missionSuspended.load(std::memory_order_acquire) || rawMissionFlag);
    if (!missionBypass && !g_shutdown.load(std::memory_order_acquire) && lawOrder != nullptr) {
        uintptr_t rawPed = *reinterpret_cast<uintptr_t*>(
            reinterpret_cast<uint8_t*>(lawOrder) + 0x8);
        uintptr_t pedAddr = rawPed & ~static_cast<uintptr_t>(0xF);
        if (pedAddr > 0x10000) {
            uint8_t entityType = *reinterpret_cast<uint8_t*>(pedAddr + 0x30);
            if (entityType == 3) {
                uint32_t pedHandle = *reinterpret_cast<uint32_t*>(pedAddr + 0x9C);
                if (IsHandleSuppressed(pedHandle) ||
                    ArrestCoord::IsCopOwnedNow(pedHandle)) {
                    suppress = true;
                    g_hookSuppressedTicks.fetch_add(1, std::memory_order_relaxed);
                }
            }
        }
    }

    if (!suppress && g_origLawTick) {
        g_origLawTick(lawOrder);
    }

    g_hookActiveCalls.fetch_sub(1, std::memory_order_acq_rel);
}

static bool VerifyGameBuild(uintptr_t base) {
    if (base < 0x10000) return false;
    IMAGE_DOS_HEADER dos{};
    if (!SafeRead(base, &dos) || dos.e_magic != IMAGE_DOS_SIGNATURE) return false;
    IMAGE_NT_HEADERS64 nt{};
    if (!SafeRead(base + static_cast<uintptr_t>(dos.e_lfanew), &nt) ||
        nt.Signature != IMAGE_NT_SIGNATURE) return false;
    uint32_t ts = nt.FileHeader.TimeDateStamp;
    LogMsg("Game PE base=0x%llX TimeDateStamp=%u (expected %u)",
           static_cast<unsigned long long>(base), ts, EXPECTED_PE_TIMESTAMP);
    return ts == EXPECTED_PE_TIMESTAMP;
}

static bool InstallLawOrderHook() {
    if (!g_cfg.useEngineHook || !g_buildVerified || g_hookInstalled) return false;

    uint8_t* target = reinterpret_cast<uint8_t*>(g_gameBase + RVA_LAW_ORDER_TICK);
    if (memcmp(target, EXPECTED_LAW_TICK_PROLOGUE, 16) != 0) {
        LogMsg("[HOOK] Prologue mismatch at RVA 0x%llX — skipping hook safely",
               static_cast<unsigned long long>(RVA_LAW_ORDER_TICK));
        return false;
    }

    g_trampoline = static_cast<uint8_t*>(
        VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE));
    if (!g_trampoline) {
        LogMsg("[HOOK] VirtualAlloc failed (%lu)", GetLastError());
        return false;
    }

    memcpy(g_savedBytes, target, 16);

    memcpy(g_trampoline, g_savedBytes, 16);
    uint8_t jmpBack[14] = { 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
    uint64_t resumeAddr = reinterpret_cast<uint64_t>(target + 16);
    memcpy(jmpBack + 6, &resumeAddr, 8);
    memcpy(g_trampoline + 16, jmpBack, 14);
    FlushInstructionCache(GetCurrentProcess(), g_trampoline, 64);

    g_origLawTick = reinterpret_cast<FnLawOrderTick>(g_trampoline);

    uint8_t patch[16] = { 0xFF, 0x25, 0x00, 0x00, 0x00, 0x00 };
    uint64_t detourAddr = reinterpret_cast<uint64_t>(&Hook_LawOrderTick);
    memcpy(patch + 6, &detourAddr, 8);
    patch[14] = 0x90;
    patch[15] = 0x90;

    DWORD oldProt = 0;
    if (!VirtualProtect(target, 16, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogMsg("[HOOK] VirtualProtect failed (%lu)", GetLastError());
        VirtualFree(g_trampoline, 0, MEM_RELEASE);
        g_trampoline = nullptr;
        g_origLawTick = nullptr;
        return false;
    }

    memcpy(target, patch, 16);
    VirtualProtect(target, 16, oldProt, &oldProt);
    FlushInstructionCache(GetCurrentProcess(), target, 16);

    g_hookInstalled = true;
    LogMsg("[HOOK] Installed LawOrderComponent::Tick hook at 0x%llX -> 0x%llX (trampoline 0x%llX)",
           reinterpret_cast<unsigned long long>(target),
           static_cast<unsigned long long>(detourAddr),
           reinterpret_cast<unsigned long long>(g_trampoline));
    return true;
}

static void RemoveLawOrderHook() {
    if (!g_hookInstalled) return;
    g_shutdown.store(true, std::memory_order_release);
    ClearAllSuppressed();

    uint8_t* target = reinterpret_cast<uint8_t*>(g_gameBase + RVA_LAW_ORDER_TICK);
    DWORD oldProt = 0;
    if (VirtualProtect(target, 16, PAGE_EXECUTE_READWRITE, &oldProt)) {
        memcpy(target, g_savedBytes, 16);
        VirtualProtect(target, 16, oldProt, &oldProt);
        FlushInstructionCache(GetCurrentProcess(), target, 16);
    }

    for (int i = 0; i < 50 && g_hookActiveCalls.load(std::memory_order_acquire) > 0; ++i) {
        Sleep(1);
    }

    if (g_hookActiveCalls.load(std::memory_order_acquire) == 0) {
        if (g_trampoline) {
            VirtualFree(g_trampoline, 0, MEM_RELEASE);
            g_trampoline = nullptr;
        }
        g_origLawTick = nullptr;
    }
    g_hookInstalled = false;
    LogMsg("[HOOK] Restored LawOrderComponent::Tick bytes cleanly");
}

// ============================================================================
// Native Invocation Wrappers (Exact Verified GTA VI Signatures)
// ============================================================================
static inline void PushEntity(const EntityRef& e) {
    vh_nativePush64(e.lo);
    vh_nativePush64(e.hi);
}

static inline void PushFloat(float f) {
    uint32_t u = 0;
    memcpy(&u, &f, sizeof(u));
    vh_nativePush64(static_cast<uint64_t>(u));
}

static inline EntityRef CallEntity0(uint64_t hash) {
    vh_nativeInit(hash);
    uint64_t* r = vh_nativeCall();
    return r ? EntityRef{r[0], r[1]} : EntityRef{0, 0};
}

static inline EntityRef CallEntityE(uint64_t hash, const EntityRef& e) {
    vh_nativeInit(hash);
    PushEntity(e);
    uint64_t* r = vh_nativeCall();
    return r ? EntityRef{r[0], r[1]} : EntityRef{0, 0};
}

static inline bool CallBoolE(uint64_t hash, const EntityRef& e) {
    vh_nativeInit(hash);
    PushEntity(e);
    uint64_t* r = vh_nativeCall();
    return r && (static_cast<int32_t>(r[0]) != 0);
}

static inline bool CallBoolEE(uint64_t hash, const EntityRef& e0, const EntityRef& e1) {
    vh_nativeInit(hash);
    PushEntity(e0);
    PushEntity(e1);
    uint64_t* r = vh_nativeCall();
    return r && (static_cast<int32_t>(r[0]) != 0);
}

static inline bool CallBoolEI(uint64_t hash, const EntityRef& e, int p1) {
    vh_nativeInit(hash);
    PushEntity(e);
    vh_nativePush64(static_cast<uint64_t>(static_cast<int64_t>(p1)));
    uint64_t* r = vh_nativeCall();
    return r && (static_cast<int32_t>(r[0]) != 0);
}

static inline int CallIntE(uint64_t hash, const EntityRef& e) {
    vh_nativeInit(hash);
    PushEntity(e);
    uint64_t* r = vh_nativeCall();
    return r ? static_cast<int>(static_cast<int32_t>(r[0])) : -1;
}

static inline uint32_t CallU32E(uint64_t hash, const EntityRef& e) {
    vh_nativeInit(hash);
    PushEntity(e);
    uint64_t* r = vh_nativeCall();
    return r ? static_cast<uint32_t>(r[0]) : 0u;
}

static inline bool Native_HasEntityBeenDamagedByEntity(const EntityRef& victim, const EntityRef& attacker) {
    vh_nativeInit(N_HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY);
    PushEntity(victim);
    PushEntity(attacker);
    vh_nativePush64(1ull);
    vh_nativePush64(1ull);
    uint64_t* r = vh_nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline bool Native_IsPedInAnyVehicle(const EntityRef& ped, bool atGetIn = false) {
    if (!ped.valid()) return false;
    vh_nativeInit(N_IS_PED_IN_ANY_VEHICLE);
    PushEntity(ped);
    vh_nativePush64(atGetIn ? 1ull : 0ull);
    uint64_t* r = vh_nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline bool IsNativeAvailable(uint64_t hash) {
    return vh_nativeExists ? (vh_nativeExists(hash) != 0) : true;
}

// Verified against game_scarlett_master.exe 0x144BE7BE0:
// angle parameter is half-angle in RADIANS (0..pi), returns (maxHalfAngleRad >= fabs(diffRad)).
static inline bool Native_IsPedFacingPed(const EntityRef& ped, const EntityRef& target, float maxHalfAngleRad) {
    if (!ped.valid() || !target.valid() || !IsNativeAvailable(N_IS_PED_FACING_PED)) return true;
    vh_nativeInit(N_IS_PED_FACING_PED);
    PushEntity(ped);
    PushEntity(target);
    PushFloat(maxHalfAngleRad);
    uint64_t* r = vh_nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

// Clear line-of-sight check (world raycast). ONLY call with two valid, alive ped refs
// after interior and distance/FOV gates.
static inline bool Native_HasEntityClearLosToEntity(const EntityRef& viewer, const EntityRef& target) {
    if (!viewer.valid() || !target.valid() || !IsNativeAvailable(N_HAS_ENTITY_CLEAR_LOS_TO_ENTITY)) return false;
    vh_nativeInit(N_HAS_ENTITY_CLEAR_LOS_TO_ENTITY);
    PushEntity(viewer);
    PushEntity(target);
    vh_nativePush64(1ull);
    vh_nativePush64(1ull);
    uint64_t* r = vh_nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline void Native_ReportPoliceSpottedPed(const EntityRef& susRef, int32_t incidentType = 0) {
    if (!susRef.valid() || !IsNativeAvailable(N_REPORT_POLICE_SPOTTED_PLAYER)) return;
    vh_nativeInit(N_REPORT_POLICE_SPOTTED_PLAYER);
    PushEntity(susRef);
    vh_nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(incidentType)));
    vh_nativeCall();
}

static inline void Native_ReportCrime(const EntityRef& susRef, float x, float y, float z, uint32_t crimeHash) {
    if (!susRef.valid() || !IsNativeAvailable(N_LAW_REPORT_CRIME)) return;
    alignas(16) uint8_t buf[0x110] = {};
    memcpy(buf + 0x20, &x, sizeof(float));
    memcpy(buf + 0x24, &y, sizeof(float));
    memcpy(buf + 0x28, &z, sizeof(float));
    memcpy(buf + 0x30, &crimeHash, sizeof(uint32_t));
    memcpy(buf + 0x34, &susRef, sizeof(susRef));
    int32_t mode = 2;
    memcpy(buf + 0x94, &mode, sizeof(int32_t));
    buf[0x9A] = 1;
    buf[0x9F] = 1;
    buf[0xA2] = 1;
    buf[0xA5] = 1;
    vh_nativeInit(N_LAW_REPORT_CRIME);
    vh_nativePush64(reinterpret_cast<uint64_t>(buf + 0x08));
    vh_nativeCall();
}

static inline void Native_SyncWantedCombatInfo(const EntityRef& susRef, bool isLethal, int32_t* outIncId = nullptr) {
    if (outIncId) *outIncId = -1;
    if (!susRef.valid() ||
        !IsNativeAvailable(N_GET_WANTED_INCIDENT_FOR_PED) ||
        !IsNativeAvailable(N_SET_WANTED_AI_COMBAT_INFO)) {
        return;
    }
    vh_nativeInit(N_GET_WANTED_INCIDENT_FOR_PED);
    PushEntity(susRef);
    vh_nativePush64(static_cast<uint64_t>(HASH_LAW_COMBAT_LETHAL));
    vh_nativePush64(0ull);
    uint64_t* r = vh_nativeCall();
    int32_t incId = r ? static_cast<int32_t>(r[0] & 0xFFFFFFFFull) : -1;
    if (incId < 0) {
        vh_nativeInit(N_GET_WANTED_INCIDENT_FOR_PED);
        PushEntity(susRef);
        vh_nativePush64(0ull);
        vh_nativePush64(0ull);
        r = vh_nativeCall();
        incId = r ? static_cast<int32_t>(r[0] & 0xFFFFFFFFull) : -1;
    }
    if (outIncId) *outIncId = incId;
    if (incId >= 0) {
        uint32_t targetHash = isLethal ? HASH_LAW_COMBAT_LETHAL : HASH_LAW_COMBAT_NONLETHAL;
        vh_nativeInit(N_SET_WANTED_AI_COMBAT_INFO);
        vh_nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(incId)));
        vh_nativePush64(static_cast<uint64_t>(targetHash));
        vh_nativeCall();
    }
}

static inline int32_t Native_CreateLawDispatchForCoords(const EntityRef& susRef, float x, float y, float z, uint32_t combatHash) {
    if (!susRef.valid() || !IsNativeAvailable(N_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS)) return -1;
    uint64_t xy = 0, z0 = 0;
    memcpy(&xy, &x, sizeof(float));
    memcpy(reinterpret_cast<uint8_t*>(&xy) + 4, &y, sizeof(float));
    memcpy(&z0, &z, sizeof(float));
    vh_nativeInit(N_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS);
    PushEntity(susRef);
    vh_nativePush64(xy);
    vh_nativePush64(z0);
    vh_nativePush64(0ull);
    vh_nativePush64(0ull);
    vh_nativePush64(static_cast<uint64_t>(combatHash));
    vh_nativePush64(0ull);
    vh_nativePush64(0ull);
    uint64_t* r = vh_nativeCall();
    return r ? static_cast<int32_t>(r[0] & 0xFFFFFFFFull) : -1;
}

static inline void Native_ClearEntityLastDamageEntity(const EntityRef& e) {
    vh_nativeInit(N_CLEAR_ENTITY_LAST_DAMAGE_ENTITY);
    PushEntity(e);
    vh_nativeCall();
}

static inline bool Native_IsLawIncidentActive(const EntityRef& e) {
    vh_nativeInit(N_IS_LAW_INCIDENT_ACTIVE);
    PushEntity(e);
    vh_nativePush64(0ull);
    vh_nativePush64(0ull);
    uint64_t* r = vh_nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline float Native_GetWantedRadius() {
    vh_nativeInit(N_GET_WANTED_LEVEL_RADIUS);
    vh_nativePush64(0ull);
    uint64_t* r = vh_nativeCall();
    if (!r) return 0.0f;
    uint32_t u = static_cast<uint32_t>(r[0]);
    float f = 0.0f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

static inline void Native_SetPedRelGroup(const EntityRef& ped, uint32_t groupHash) {
    vh_nativeInit(N_SET_PED_RELATIONSHIP_GROUP_HASH);
    PushEntity(ped);
    vh_nativePush64(static_cast<uint64_t>(groupHash));
    vh_nativeCall();
}

static inline bool Native_AddRelGroup(uint32_t nameHash, uint32_t* outHash) {
    vh_nativeInit(N_ADD_RELATIONSHIP_GROUP);
    vh_nativePush64(static_cast<uint64_t>(nameHash));
    vh_nativePush64(reinterpret_cast<uint64_t>(outHash));
    uint64_t* r = vh_nativeCall();
    return r && (static_cast<int32_t>(r[0]) != 0);
}

static inline void Native_SetRelBetweenGroups(int rel, uint32_t g1, uint32_t g2) {
    vh_nativeInit(N_SET_RELATIONSHIP_BETWEEN_GROUPS);
    vh_nativePush64(static_cast<uint64_t>(rel));
    vh_nativePush64(static_cast<uint64_t>(g1));
    vh_nativePush64(static_cast<uint64_t>(g2));
    vh_nativeCall();
}

static inline void Native_SetDecisionMakerToDefault(const EntityRef& ped) {
    vh_nativeInit(N_SET_DECISION_MAKER_TO_DEFAULT);
    PushEntity(ped);
    vh_nativeCall();
}

static inline void Native_SetCombatInfo(const EntityRef& ped, uint32_t hash) {
    vh_nativeInit(N_SET_PED_COMBAT_INFO);
    PushEntity(ped);
    vh_nativePush64(static_cast<uint64_t>(hash));
    vh_nativeCall();
}

static inline void Native_SetCombatAttribute(const EntityRef& ped, int attr, bool val) {
    vh_nativeInit(N_SET_PED_COMBAT_ATTRIBUTES);
    PushEntity(ped);
    vh_nativePush64(static_cast<uint64_t>(attr));
    vh_nativePush64(val ? 1ull : 0ull);
    vh_nativeCall();
}

static inline void Native_SetConfigFlag(const EntityRef& ped, int flag, bool val) {
    vh_nativeInit(N_SET_PED_CONFIG_FLAG);
    PushEntity(ped);
    vh_nativePush64(static_cast<uint64_t>(flag));
    vh_nativePush64(val ? 1ull : 0ull);
    vh_nativeCall();
}

static inline void Native_SetCanLawArrest(const EntityRef& ped, bool canArrest) {
    vh_nativeInit(N_SET_CAN_LAW_ARREST_PED);
    PushEntity(ped);
    vh_nativePush64(canArrest ? 1ull : 0ull);
    vh_nativeCall();
}

static inline void Native_SetKeepTask(const EntityRef& ped, bool val) {
    vh_nativeInit(N_SET_PED_KEEP_TASK);
    PushEntity(ped);
    vh_nativePush64(val ? 1ull : 0ull);
    vh_nativeCall();
}

static inline void Native_ClearPedTasks(const EntityRef& ped, bool immediately) {
    vh_nativeInit(N_CLEAR_PED_TASKS);
    PushEntity(ped);
    vh_nativePush64(immediately ? 1ull : 0ull);
    vh_nativeCall();
}

static inline void Native_RegisterTarget(const EntityRef& ped, const EntityRef& target, bool force) {
    vh_nativeInit(N_REGISTER_TARGET);
    PushEntity(ped);
    PushEntity(target);
    vh_nativePush64(force ? 1ull : 0ull);
    vh_nativeCall();
}

static inline void Native_TaskCombatPed(const EntityRef& ped, const EntityRef& target,
                                        uint32_t combatFlags, int threatFlags,
                                        uint32_t durationMs, int extra) {
    vh_nativeInit(N_TASK_COMBAT_PED);
    PushEntity(ped);
    PushEntity(target);
    vh_nativePush64(static_cast<uint64_t>(combatFlags));
    vh_nativePush64(static_cast<uint64_t>(threatFlags));
    vh_nativePush64(static_cast<uint64_t>(durationMs));
    vh_nativePush64(static_cast<uint64_t>(extra));
    vh_nativeCall();
}

// Verified exact 10-slot layout at 0x44C4890 -> 0x44EAD90:
//   [+0x00] Entity ped (2 slots)
//   [+0x10] Vector3 center={0,0,0} (2 slots, all-zero -> auto-centers on ped)
//   [+0x20] float radius
//   [+0x28] int durationMs (0xFFFFFFFF -> infinite)
//   [+0x30] int combatFlags (0)
//   [+0x38] int usePedCenter (1)
//   [+0x40] int extra (0)
//   [+0x48] float unk (-1.0f)
static inline void Native_TaskCombatHatedTargets(const EntityRef& ped, float radius) {
    vh_nativeInit(N_TASK_COMBAT_HATED_TARGETS);
    PushEntity(ped);
    vh_nativePush64(0ull);
    vh_nativePush64(0ull);
    PushFloat(radius);
    vh_nativePush64(0xFFFFFFFFull);
    vh_nativePush64(0ull);
    vh_nativePush64(1ull);
    vh_nativePush64(0ull);
    PushFloat(-1.0f);
    vh_nativeCall();
}

static inline int Native_GetScriptTaskStatus(const EntityRef& ped, uint32_t taskHash) {
    vh_nativeInit(N_GET_SCRIPT_TASK_STATUS);
    PushEntity(ped);
    vh_nativePush64(static_cast<uint64_t>(taskHash));
    vh_nativePush64(0ull);
    uint64_t* r = vh_nativeCall();
    return r ? static_cast<int>(static_cast<int32_t>(r[0])) : 7;
}

// ============================================================================
// Engine Pool & Law State Readers (Safe Read-Only Memory Inspection)
// ============================================================================
struct Vec3 {
    float x, y, z;
};

static bool Native_GetEntityCoords(const EntityRef& e, Vec3& out) {
    out = Vec3{0.0f, 0.0f, 0.0f};
    if (!e.valid()) return false;
    vh_nativeInit(N_GET_ENTITY_COORDS);
    PushEntity(e);
    vh_nativePush64(1ULL);
    uint64_t* r = vh_nativeCall();
    if (!r) return false;
    uint32_t ux = static_cast<uint32_t>(r[0] & 0xFFFFFFFFULL);
    uint32_t uy = static_cast<uint32_t>(r[0] >> 32);
    uint32_t uz = static_cast<uint32_t>(r[1] & 0xFFFFFFFFULL);
    memcpy(&out.x, &ux, sizeof(float));
    memcpy(&out.y, &uy, sizeof(float));
    memcpy(&out.z, &uz, sizeof(float));
    return std::isfinite(out.x) && std::isfinite(out.y) && std::isfinite(out.z);
}

static inline float DistSq(const Vec3& a, const Vec3& b) {
    float dx = a.x - b.x;
    float dy = a.y - b.y;
    float dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz;
}

struct LawPoolInfo {
    uintptr_t poolPtr      = 0;
    uintptr_t base         = 0;
    uint32_t  stride       = 0;
    uint32_t  count        = 0;
    uint32_t  mask         = 0;
    int       activeZones  = 0;
    int       blueBit8     = 0;
    int       blueB258     = 0;
    uint64_t  sampleZFlags = 0;
    uint32_t  sampleB258   = 0;
};

static LawPoolInfo InspectLawIncidentPool() {
    LawPoolInfo info{};
    if (!g_buildVerified) return info;

    if (!SafeRead(g_gameBase + RVA_LAW_INCIDENT_POOL, &info.poolPtr) || info.poolPtr <= 0x10000) {
        return info;
    }

    uintptr_t flagsPtr = 0;
    SafeRead(info.poolPtr + 0x00, &info.base);
    SafeRead(info.poolPtr + 0x08, &info.stride);
    SafeRead(info.poolPtr + 0x0C, &info.count);
    SafeRead(info.poolPtr + 0x28, &flagsPtr);
    SafeRead(info.poolPtr + 0x30, &info.mask);

    if (info.base <= 0x10000 || info.stride < 0x2C00 || info.count == 0 || info.count > 4096) {
        return info;
    }

    for (uint32_t i = 0; i < info.count; ++i) {
        if (flagsPtr > 0x10000 && info.mask != 0) {
            uint32_t fl = 0;
            if (!SafeRead(flagsPtr + static_cast<uintptr_t>(i) * 4, &fl)) continue;
            if ((fl & info.mask) != info.mask) continue;
        }
        uintptr_t zone = info.base + static_cast<uintptr_t>(i) * info.stride;
        int32_t state = 0;
        if (!SafeRead(zone + 0x2B58, &state)) continue;
        if (state == 1) {
            // [zone+0xB26E] bit 2 (0x04) clears as soon as the suspect escapes / wanted ends,
            // while the CLawIncident pool slot lingers in cooldown (state==1, b26e=0x31/0x21).
            if (info.stride >= 0xB270) {
                uint8_t b26e = 0;
                if (!SafeRead(zone + 0xB26Eu, &b26e) || (b26e & 0x04u) == 0u) continue;
            }
            info.activeZones++;
            uint64_t zflags = 0;
            uint32_t b258 = 0;
            if (info.stride >= 0xB248) SafeRead(zone + 0xB240, &zflags);
            if (info.stride >= 0xB25C) SafeRead(zone + 0xB258, &b258);
            if (info.activeZones == 1) {
                info.sampleZFlags = zflags;
                info.sampleB258 = b258;
            }
            if ((zflags >> 8) & 1ull) info.blueBit8++;
            if (b258 >= 1 && b258 <= 4) info.blueB258++;
        }
    }
    return info;
}

static bool IsPedACopFast(uint32_t pedHandle, const EntityRef& ref) {
    if (g_fnGetLawComp && g_fnIsPedACop && pedHandle != 0) {
        void* lawComp = g_fnGetLawComp(pedHandle);
        if (lawComp) return g_fnIsPedACop(lawComp, 0);
    }
    return CallBoolE(N_IS_PED_A_COP, ref);
}

static int GetCopLawOrderState(uint32_t pedHandle) {
    if (!g_fnGetLawOrder || pedHandle == 0) return 0;
    void* order = g_fnGetLawOrder(pedHandle);
    if (!order) return 0;
    if (!g_fnGetLawSquad || !g_fnGetIncident) return 1;
    uint32_t squadId = 0;
    if (!SafeRead(reinterpret_cast<uintptr_t>(order) + 0x14, &squadId)) return 1;
    void* squad = g_fnGetLawSquad(squadId);
    if (!squad) return 1;
    uint32_t incId = 0;
    if (!SafeRead(reinterpret_cast<uintptr_t>(squad) + 0x88, &incId)) return 1;
    void* incident = g_fnGetIncident(incId);
    if (!incident) return 1;
    int32_t state = 0;
    if (!SafeRead(reinterpret_cast<uintptr_t>(incident) + 0x2B58, &state) || state != 1) return 1;
    uint64_t zflags = 0;
    uint32_t b258 = 0;
    SafeRead(reinterpret_cast<uintptr_t>(incident) + 0xB240, &zflags);
    SafeRead(reinterpret_cast<uintptr_t>(incident) + 0xB258, &b258);
    if (((zflags >> 8) & 1ull) || (b258 >= 1 && b258 <= 4)) return 2;
    return 1;
}

static void PreArmScannerAudio(ULONGLONG now64, ULONGLONG holdMs, const char* reason) {
    if (!g_cfg.blueCircleScannerAudio || !g_buildVerified) return;
    int32_t prevMode = 0;
    uint8_t enabled  = 0;
    if (g_scanner.Arm(now64, holdMs, &prevMode, &enabled)) {
        LogMsg("[SCANNER] 2D police dispatch ENABLED (mode %d -> 2, scannerEnabled=%u, hold=%llums, reason=%s)",
               prevMode, static_cast<unsigned>(enabled),
               static_cast<unsigned long long>(holdMs), reason ? reason : "?");
    }
}

static void MaintainScannerAudio(ULONGLONG now64, bool activeOrPending) {
    if (!g_cfg.blueCircleScannerAudio || !g_buildVerified) {
        if (g_scanner.boostActive && g_scanner.Maintain(now64, false) < 0) {
            LogMsg("[SCANNER] 2D police dispatch restored (mode -> 0, reason=disabled)");
        }
        return;
    }
    int32_t prevMode = 0;
    uint8_t enabled  = 0;
    int res = g_scanner.Maintain(now64, activeOrPending, 3000ULL, &prevMode, &enabled);
    if (res > 0) {
        LogMsg("[SCANNER] 2D police dispatch ENABLED (mode %d -> 2, scannerEnabled=%u, reason=active_blue_circle)",
               prevMode, static_cast<unsigned>(enabled));
    } else if (res < 0) {
        LogMsg("[SCANNER] 2D police dispatch restored (mode -> 0, reason=no_blue_circle)");
    }
}

static bool ReadC4APoolUsage(uint32_t& outUsed, uint32_t& outCap) {
    outUsed = 0;
    outCap  = 0;
    if (!g_buildVerified) return false;

    uintptr_t poolPtr = 0;
    if (!SafeRead(g_gameBase + RVA_C4A_POOL, &poolPtr) || poolPtr <= 0x10000) return false;

    uint32_t  count    = 0;
    uintptr_t flagsPtr = 0;
    uint32_t  mask     = 0;
    if (!SafeRead(poolPtr + 0x0C, &count) || count == 0 || count > 4096) return false;
    if (!SafeRead(poolPtr + 0x28, &flagsPtr) || flagsPtr <= 0x10000) return false;
    SafeRead(poolPtr + 0x30, &mask);

    outCap = count;
    for (uint32_t i = 0; i < count; ++i) {
        uint32_t fl = 0;
        if (SafeRead(flagsPtr + static_cast<uintptr_t>(i) * 4, &fl)) {
            if ((~fl & mask) == 0) ++outUsed;
        }
    }
    return true;
}

// Safely attach C4A + C40 to a non-player NPC using Rockstar's exact LAW::REPORT_CRIME sequence
static void* EnsureNpcLawComponents(uintptr_t pedObj, uint32_t rawHandle,
                                    uint32_t* outUsed = nullptr, uint32_t* outCap = nullptr) {
    if (!g_buildVerified || pedObj <= 0x10000 || rawHandle == 0) return nullptr;
    if (!g_fnHasC4A || !g_fnGetC4A || !g_fnAttachC4A || !g_fnHasC40 || !g_fnAttachC40) return nullptr;

    // Hard safety guard: NEVER attach NPC law components to local player
    if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(rawHandle)) return nullptr;

    void* ecsMgr = nullptr;
    if (!SafeRead(g_gameBase + RVA_PED_ECS_MGR, &ecsMgr) || !ecsMgr) return nullptr;

    uint32_t used = 0, cap = 0;
    ReadC4APoolUsage(used, cap);
    if (outUsed) *outUsed = used;
    if (outCap)  *outCap  = cap;

    if (!g_fnHasC4A(rawHandle)) {
        // Reserve headroom in the C4A pool (default cap=32) so player/mission law never starves
        if (cap > 0 && used >= (cap * 3u) / 4u) {
            LogMsg("[COP-ATTACK-LAW] Skip attach: C4A pool high (%u/%u)", used, cap);
            return nullptr;
        }
        void* c4a = g_fnAttachC4A(ecsMgr, reinterpret_cast<void*>(pedObj));
        if (!c4a) return nullptr;
        *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(c4a) + 0xCC64) |= 0x02;
        ++used;
        if (outUsed) *outUsed = used;
    }

    if (!g_fnHasC40(rawHandle)) {
        g_fnAttachC40(ecsMgr, reinterpret_cast<void*>(pedObj));
    }

    return g_fnGetC4A(rawHandle);
}

static bool SubmitBlueCircleReportWithNpcDesc(uintptr_t pedObj, void* c4a, int stars, int* outDelta = nullptr) {
    // Shared builder (common/NpcWantedReport.h) — submits a 0x08 blue-circle report with ped/vehicle desc.
    npc_wanted_report::Api api{};
    api.reportInit     = g_fnReportInit;
    api.reportSetup    = g_fnReportSetup;
    api.crimeDescHash  = g_fnCrimeDescHash;
    api.threshold      = g_fnThreshold;
    api.capturePedDesc = g_fnCapturePedDesc;
    api.captureVehDesc = g_fnCaptureVehDesc;
    api.reportFin      = g_fnReportFin;
    api.reportCrime    = g_fnReportCrime;
    return npc_wanted_report::SubmitBlueCircleReportWithNpcDesc(
        api, reinterpret_cast<void*>(pedObj), c4a, stars, true, outDelta);
}

// ============================================================================
// Dedicated Custom Hostile Relationship Groups (Isolate Threats From Civs)
// ============================================================================
static constexpr int NUM_HOSTILE_GROUPS = 4;
static uint32_t g_hostileGroups[NUM_HOSTILE_GROUPS] = {};
static bool     g_relGroupsReady = false;

static void EnsureHostileGroups() {
    if (g_relGroupsReady) return;
    static const uint32_t kSeeds[NUM_HOSTILE_GROUPS] = {
        0x51A1C001u, 0x51A1C002u, 0x51A1C003u, 0x51A1C004u
    };
    bool anyOk = false;
    for (int i = 0; i < NUM_HOSTILE_GROUPS; ++i) {
        uint32_t out = 0;
        if (Native_AddRelGroup(kSeeds[i], &out) && out != 0) {
            g_hostileGroups[i] = out;
            anyOk = true;
        } else {
            g_hostileGroups[i] = kSeeds[i];
        }
    }
    for (int i = 0; i < NUM_HOSTILE_GROUPS; ++i) {
        Native_SetRelBetweenGroups(5, HASH_REL_COP, g_hostileGroups[i]);
        Native_SetRelBetweenGroups(5, g_hostileGroups[i], HASH_REL_COP);
        for (int j = 0; j < NUM_HOSTILE_GROUPS; ++j) {
            if (i != j) {
                Native_SetRelBetweenGroups(5, g_hostileGroups[i], g_hostileGroups[j]);
            }
        }
    }
    g_relGroupsReady = true;
    LogMsg("Initialized %d isolated hostile relationship groups (created=%d): "
           "0x%08X 0x%08X 0x%08X 0x%08X (COP=0x%08X, PoliceCI=0x%08X)",
           NUM_HOSTILE_GROUPS, anyOk ? 1 : 0,
           g_hostileGroups[0], g_hostileGroups[1], g_hostileGroups[2], g_hostileGroups[3],
           HASH_REL_COP, HASH_CI_POLICE);
}

static bool IsOneOfHostileGroups(uint32_t h) {
    for (int i = 0; i < NUM_HOSTILE_GROUPS; ++i) {
        if (g_hostileGroups[i] == h) return true;
    }
    return false;
}

// ============================================================================
// Per-Handle State Tables (Threats & Engaged Cops)
// ============================================================================
enum ThreatFlags : uint8_t {
    THREAT_NONE    = 0,
    THREAT_SHOOTER = 1 << 0 // NPC shooting / armed combat (Fix 1)
};

struct PedSnapshot {
    uintptr_t obj;
    uint32_t  handle;
    EntityRef ref;
    Vec3      pos;
    bool      isCop;
    int       lawOrderState;
    bool      isShooting;
    bool      isArmedCombat;
    uint8_t   meleeSignal;     // 1=MELEE_LOCK, 2=MELEE_HIT_PLAYER, 3=MELEE_COMBAT_PLAYER
    uint8_t   directCrimeKind; // 0=NONE, 1=MELEE_PLAYER, 2=MELEE_NPC, 3=MELEE_COP, 4=GUNFIRE
    EntityRef victimRef;
    Vec3      victimPos;
};

struct ThreatState {
    uint32_t  handle;
    EntityRef ref;
    Vec3      pos;
    DWORD     lastThreatMs;
    uint32_t  origRelGroup;
    uint32_t  generation;        // Monotonic ID so engaged cops register each new threat once
    uint8_t   flags;             // Bitmask of ThreatFlags
    bool      relGroupOverridden;
    bool      aliveThisFrame;
};

struct CopEngageState {
    uint32_t  copHandle;
    EntityRef copRef;
    uint32_t  targetHandle;      // Only used in combat_mode=1 (locked single-target fallback)
    DWORD     lastCommandMs;
    uint32_t  lastRegisteredGen; // Last threat generation registered via REGISTER_TARGET
    int       reissueCount;      // Backoff counter for unreachable/busy cops
    bool      configured;
    bool      taskIssuedOnce;
    bool      aliveThisFrame;
};

static constexpr int MAX_PEDS    = 384;
static constexpr int MAX_THREATS = 64;
static constexpr int MAX_ENGAGED = 128;

static PedSnapshot    g_peds[MAX_PEDS];
static ThreatState    g_threats[MAX_THREATS];
static int            g_threatCount = 0;
static CopEngageState g_engaged[MAX_ENGAGED];
static int            g_engagedCount = 0;
static uint32_t       g_nextThreatGen = 1;

static ThreatState* FindThreat(uint32_t handle) {
    for (int i = 0; i < g_threatCount; ++i) {
        if (g_threats[i].handle == handle) return &g_threats[i];
    }
    return nullptr;
}

static CopEngageState* FindEngagedCop(uint32_t copHandle) {
    for (int i = 0; i < g_engagedCount; ++i) {
        if (g_engaged[i].copHandle == copHandle) return &g_engaged[i];
    }
    return nullptr;
}

static inline float ThreatReactRadius(const ThreatState& /*t*/) {
    return g_cfg.reactRadius;
}

static inline float ThreatDisengageRadius(const ThreatState& /*t*/) {
    return g_cfg.disengageRadius;
}

static inline DWORD ThreatMemoryMs(const ThreatState& /*t*/) {
    return static_cast<DWORD>(g_cfg.threatMemoryMs);
}

struct MeleeReportEntry {
    uint32_t handle = 0;
    DWORD    lastReportedMs = 0;
};
static constexpr int MAX_MELEE_REPORTED = 32;
static MeleeReportEntry g_meleeReported[MAX_MELEE_REPORTED] = {};

static bool WasMeleeRecentlyReported(uint32_t handle, DWORD nowMs) {
    if (handle == 0) return false;
    for (int i = 0; i < MAX_MELEE_REPORTED; ++i) {
        if (g_meleeReported[i].handle == handle &&
            (nowMs - g_meleeReported[i].lastReportedMs) < static_cast<DWORD>(g_cfg.meleeThreatMemoryMs)) {
            return true;
        }
    }
    return false;
}

struct PedHealthTrack {
    EntityRef ref{};
    int       lastHp    = 0;
    int       recentDmg = 0;
    DWORD     lastDmgMs = 0;
};
static constexpr int MAX_HP_SLOTS = 1024;
static PedHealthTrack g_hpTrack[MAX_HP_SLOTS] = {};
static PedHealthTrack g_playerHpTrack{};

static bool UpdatePedHealthTrack(PedHealthTrack& t, const EntityRef& ref, int curHp, DWORD nowMs) {
    if (!(t.ref == ref)) {
        t.ref       = ref;
        t.lastHp    = curHp;
        t.recentDmg = 0;
        t.lastDmgMs = 0;
        return true;
    }
    if (curHp < t.lastHp) {
        int drop = t.lastHp - curHp;
        if (t.lastDmgMs == 0 || (nowMs - t.lastDmgMs) > 3000u) t.recentDmg = drop;
        else t.recentDmg += drop;
        t.lastDmgMs = nowMs;
        t.lastHp    = curHp;
    } else if (curHp > t.lastHp) {
        t.lastHp = curHp;
    } else if (t.lastDmgMs != 0 && (nowMs - t.lastDmgMs) > 3000u) {
        t.recentDmg = 0;
        t.lastDmgMs = 0;
    }
    return false;
}

static bool VerifyRealMeleeDamage(const EntityRef& victimRef, uint32_t slotHint,
                                  const EntityRef& playerRef, DWORD nowMs, bool victimDeadOrDying) {
    if (victimDeadOrDying || g_cfg.meleeMinDamage <= 0) return true;
    int curHp = CallIntE(N_GET_ENTITY_HEALTH, victimRef);
    PedHealthTrack* ht = nullptr;
    if (playerRef.valid() && victimRef == playerRef) {
        ht = &g_playerHpTrack;
    } else if (slotHint < MAX_HP_SLOTS) {
        ht = &g_hpTrack[slotHint];
    } else if (g_fnResolve) {
        EntityRef copy = victimRef;
        uintptr_t obj = g_fnResolve(&copy);
        uint32_t rawSlot = 0;
        if (obj > 0x10000ULL && SafeRead(obj + 0x9C, &rawSlot)) {
            uint32_t sIdx = rawSlot & 0x1FFFFu;
            if (sIdx < MAX_HP_SLOTS) ht = &g_hpTrack[sIdx];
        }
    }
    if (ht != nullptr) {
        bool firstSeen = UpdatePedHealthTrack(*ht, victimRef, curHp, nowMs);
        if (!firstSeen) return (ht->recentDmg >= g_cfg.meleeMinDamage);
    }
    int maxHp = CallIntE(N_GET_PED_MAX_HEALTH, victimRef);
    return (maxHp > 0 && curHp > 0 && (maxHp - curHp) >= g_cfg.meleeMinDamage);
}

static void StampMeleeReported(uint32_t handle, DWORD nowMs) {
    if (handle == 0) return;
    int emptySlot = -1;
    int oldestSlot = 0;
    DWORD oldestMs = g_meleeReported[0].lastReportedMs;
    for (int i = 0; i < MAX_MELEE_REPORTED; ++i) {
        if (g_meleeReported[i].handle == handle) {
            g_meleeReported[i].lastReportedMs = nowMs;
            return;
        }
        if (g_meleeReported[i].handle == 0 && emptySlot < 0) emptySlot = i;
        if (g_meleeReported[i].lastReportedMs < oldestMs) {
            oldestMs = g_meleeReported[i].lastReportedMs;
            oldestSlot = i;
        }
    }
    int slot = (emptySlot >= 0) ? emptySlot : oldestSlot;
    g_meleeReported[slot].handle = handle;
    g_meleeReported[slot].lastReportedMs = nowMs;
}

static void DisengageCopAt(int idx, bool clearTasks = false) {
    CopEngageState& c = g_engaged[idx];
    SetHandleSuppressed(c.copHandle, false);
    if (c.aliveThisFrame && c.copRef.valid()) {
        if (g_cfg.overrideCombatInfo) {
            Native_SetCombatInfo(c.copRef, HASH_CI_POLICE);
        }
        Native_SetKeepTask(c.copRef, false);
        if (clearTasks) {
            Native_ClearPedTasks(c.copRef, true);
        }
    }
    g_engaged[idx] = g_engaged[g_engagedCount - 1];
    g_engagedCount--;
}

static void RemoveThreatAt(int idx) {
    ThreatState& t = g_threats[idx];
    if (t.aliveThisFrame && t.relGroupOverridden && t.ref.valid() && t.origRelGroup != 0) {
        Native_SetPedRelGroup(t.ref, t.origRelGroup);
    }
    g_threats[idx] = g_threats[g_threatCount - 1];
    g_threatCount--;
}

static void ResetAllState() {
    for (int i = g_engagedCount - 1; i >= 0; --i) {
        SetHandleSuppressed(g_engaged[i].copHandle, false);
    }
    g_engagedCount = 0;
    g_threatCount  = 0;
    for (auto& entry : g_meleeReported) {
        entry = MeleeReportEntry{};
    }
    for (auto& h : g_hpTrack) {
        h = PedHealthTrack{};
    }
    g_playerHpTrack = PedHealthTrack{};
    ClearAllSuppressed();
}

// Mission guard entry: release every cop/threat we were controlling and restore
// vanilla state before the hook starts passing LawOrder ticks through untouched.
static void SuspendForMission() {
    for (int i = g_engagedCount - 1; i >= 0; --i) {
        DisengageCopAt(i, true);
    }
    for (int i = g_threatCount - 1; i >= 0; --i) {
        RemoveThreatAt(i);
    }
    ResetAllState();
}
// ============================================================================
// Ped Pool Enumeration (Safe Read-Only, Uses Verified fnBuildRef mode=2)
// ============================================================================
struct PedPoolInfo {
    uintptr_t poolPtr = 0;
    uintptr_t base    = 0;
    uint32_t  stride  = 0;
    uint32_t  count   = 0;
    uint32_t  mask    = 0;
};

static int ScanPedPool(const EntityRef& playerRef, const EntityRef& secondaryRef,
                       uintptr_t playerVt, const Vec3& playerPos,
                       bool scanShooters, bool scanMeleeOnPlayer,
                       bool scanDirectNpcCrimes, PedPoolInfo* outPool) {
    if (!g_buildVerified || !g_fnBuildRef) return 0;

    PedPoolInfo pi{};
    uintptr_t flagsPtr = 0;
    if (!SafeRead(g_gameBase + RVA_PED_POOL, &pi.poolPtr) || pi.poolPtr <= 0x10000) {
        if (outPool) *outPool = pi;
        return 0;
    }
    SafeRead(pi.poolPtr + 0x00, &pi.base);
    SafeRead(pi.poolPtr + 0x08, &pi.stride);
    SafeRead(pi.poolPtr + 0x0C, &pi.count);
    SafeRead(pi.poolPtr + 0x28, &flagsPtr);
    SafeRead(pi.poolPtr + 0x30, &pi.mask);
    if (outPool) *outPool = pi;

    if (pi.base <= 0x10000 || pi.stride < 0x100 || pi.count == 0 || pi.count > 4096) return 0;

    // Collision hardening (Fix2 only; cop witness eligibility is intentionally unchanged):
    // never classify vehicle contact as a melee attack. Damage evidence is consumed
    // after reading so a stale collision record cannot resurface later.
    const bool playerInVehicle = scanMeleeOnPlayer &&
                                 Native_IsPedInAnyVehicle(playerRef, false);
    const DWORD nowMs = GetTickCount();
    if ((scanMeleeOnPlayer || scanDirectNpcCrimes) && playerRef.valid()) {
        UpdatePedHealthTrack(g_playerHpTrack, playerRef, CallIntE(N_GET_ENTITY_HEALTH, playerRef), nowMs);
    }
    bool clearPlayerLastDamageThisScan = false;
    uintptr_t playerObj = 0;
    uintptr_t secondaryObj = 0;
    uint32_t secondaryRaw = 0;
    if (g_fnResolve) {
        if (playerRef.valid()) {
            EntityRef pr = playerRef;
            playerObj = reinterpret_cast<uintptr_t>(g_fnResolve(&pr));
        }
        if (secondaryRef.valid()) {
            EntityRef sr = secondaryRef;
            secondaryObj = reinterpret_cast<uintptr_t>(g_fnResolve(&sr));
            if (secondaryObj > 0x10000) SafeRead(secondaryObj + 0x9C, &secondaryRaw);
        }
    }
    const uint32_t playerRelGrp = playerRef.valid() ? CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, playerRef) : 0u;

    // Pass 0 (pure memory, 0 Natives): gather living cop positions for Fix2 proximity culling.
    static constexpr int MAX_COP_FAST = 64;
    Vec3 copFastPos[MAX_COP_FAST] = {};
    int copFastCount = 0;
    const bool useFastCopCull = (g_fnGetLawComp != nullptr && g_fnIsPedACop != nullptr);
    if (useFastCopCull) {
        for (uint32_t i = 0; i < pi.count && copFastCount < MAX_COP_FAST; ++i) {
            if (flagsPtr > 0x10000 && pi.mask != 0) {
                uint32_t fl = 0;
                if (!SafeRead(flagsPtr + static_cast<uintptr_t>(i) * 4, &fl)) continue;
                if ((fl & pi.mask) != pi.mask) continue;
            }
            uintptr_t pedObj = pi.base + static_cast<uintptr_t>(i) * pi.stride;
            if (playerVt != 0) {
                uintptr_t vt = 0;
                if (!SafeRead(pedObj, &vt) || vt != playerVt) continue;
            } else {
                uint8_t etype = 0;
                if (!SafeRead(pedObj + 0x30, &etype) || etype != 3) continue;
            }
            uint32_t handle = 0;
            if (!SafeRead(pedObj + 0x9C, &handle) || handle == 0) continue;
            if (playerObj != 0 && pedObj == playerObj) continue;
            if (secondaryObj != 0 && pedObj == secondaryObj) continue;
            if (secondaryRaw != 0 && handle == secondaryRaw) continue;
            if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(handle)) continue;
            if (entity_script_guard::IsBlockedScriptPed(pedObj, g_cfg.filterPop7Peds)) continue;
            uint8_t f37 = 0;
            if (SafeRead(pedObj + 0x37, &f37) && (f37 & 1u) != 0) continue;
            void* lawComp = g_fnGetLawComp(handle);
            if (!lawComp || !g_fnIsPedACop(lawComp, 0)) continue;
            Vec3 cpos{0.0f, 0.0f, 0.0f};
            if (ReadEntityWorldPosFast(pedObj, cpos.x, cpos.y, cpos.z)) {
                copFastPos[copFastCount++] = cpos;
            }
        }
    }
    const float maxMeleeR  = (g_cfg.meleeWitnessRadius < g_cfg.meleeReactRadius)
                             ? g_cfg.meleeWitnessRadius : g_cfg.meleeReactRadius;
    const float copMeleeR2 = (maxMeleeR + 6.0f) * (maxMeleeR + 6.0f);
    const float copGunR2   = (g_cfg.copGunWitnessRadius + 8.0f) * (g_cfg.copGunWitnessRadius + 8.0f);
    const float copF3R2    = 90.0f * 90.0f;
    auto minCopDistSq = [&](const Vec3& p) -> float {
        float best = 1e30f;
        for (int c = 0; c < copFastCount; ++c) {
            float d2 = DistSq(p, copFastPos[c]);
            if (d2 < best) best = d2;
        }
        return best;
    };

    int found = 0;
    for (uint32_t i = 0; i < pi.count && found < MAX_PEDS; ++i) {
        if (flagsPtr > 0x10000 && pi.mask != 0) {
            uint32_t fl = 0;
            if (!SafeRead(flagsPtr + static_cast<uintptr_t>(i) * 4, &fl)) continue;
            if ((fl & pi.mask) != pi.mask) continue;
        }
        uintptr_t pedObj = pi.base + static_cast<uintptr_t>(i) * pi.stride;

        if (playerVt != 0) {
            uintptr_t vt = 0;
            if (!SafeRead(pedObj, &vt) || vt != playerVt) continue;
        } else {
            uint8_t etype = 0;
            if (!SafeRead(pedObj + 0x30, &etype) || etype != 3) continue;
        }

        uint32_t handle = 0;
        if (!SafeRead(pedObj + 0x9C, &handle) || handle == 0) continue;
        if (playerObj != 0 && pedObj == playerObj) continue;
        if (secondaryObj != 0 && pedObj == secondaryObj) continue;
        if (secondaryRaw != 0 && handle == secondaryRaw) continue;
        if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(handle)) continue;
        if (g_fnIsPlayerCompanion && g_fnIsPlayerCompanion(handle)) continue;
        // Skip permanent (popType==6) and optionally mission/random-event (popType==7) script entities.
        if (entity_script_guard::IsBlockedScriptPed(pedObj, g_cfg.filterPop7Peds)) continue;
        uint8_t f37 = 0;
        if (SafeRead(pedObj + 0x37, &f37) && (f37 & 1u) != 0) continue;

        bool preCop = false;
        bool preCopKnown = false;
        if (useFastCopCull) {
            void* lawComp = g_fnGetLawComp(handle);
            preCop = (lawComp && g_fnIsPedACop(lawComp, 0));
            preCopKnown = true;
        }

        Vec3 pos{0.0f, 0.0f, 0.0f};
        const bool gotFastPos = ReadEntityWorldPosFast(pedObj, pos.x, pos.y, pos.z);
        const bool isTrackedThreat = (g_threatCount > 0 && FindThreat(handle) != nullptr);
        float copD2 = 1e30f;
        if (preCopKnown && !preCop && gotFastPos && !isTrackedThreat) {
            if (DistSq(pos, playerPos) > (120.0f * 120.0f)) {
                continue;
            }
            copD2 = minCopDistSq(pos);
            if (!scanShooters) {
                if (copFastCount == 0) continue;
                const float keepR2 = g_cfg.copAttackNpcBlueCircle
                    ? (copGunR2 > copF3R2 ? copGunR2 : copF3R2)
                    : copGunR2;
                if (copD2 > keepR2) continue;
            }
        }

        EntityRef ref = {0, 0};
        g_fnBuildRef(reinterpret_cast<void*>(pedObj), &ref, 2);
        if (!ref.valid() || ref == playerRef) continue;
        if (secondaryRef.valid() && ref == secondaryRef) continue;
        if (CallBoolEI(N_IS_PED_DEAD_OR_DYING, ref, 0)) continue;

        bool isCop = preCopKnown ? preCop : IsPedACopFast(handle, ref);
        if (isCop) {
            if (entity_script_guard::IsScriptLockedPed(g_gameBase, handle)) continue;
        } else {
            PedMetaCache& mc = g_pedMeta[i < 1024u ? i : 0u];
            if (i < 1024u && mc.valid && mc.ref == ref) {
                if (mc.sameBuddy || !mc.isHuman) continue;
                if (playerRelGrp != 0u) {
                    if ((nowMs - mc.relStampMs) >= 4000u) {
                        mc.relCur = CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, ref);
                        mc.relStampMs = nowMs;
                    }
                    if (mc.relCur == playerRelGrp) continue;
                }
            } else {
                const bool sameBuddy = playerRef.valid() && CallBoolEE(N_ARE_BOTH_PEDS_IN_SAME_BUDDY_GROUP, playerRef, ref);
                const bool isHuman   = sameBuddy ? true : CallBoolE(N_IS_PED_HUMAN, ref);
                const uint32_t relCur = (sameBuddy || !isHuman || playerRelGrp == 0u) ? 0u : CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, ref);
                if (i < 1024u) {
                    mc.ref        = ref;
                    mc.valid      = 1;
                    mc.sameBuddy  = sameBuddy ? 1 : 0;
                    mc.isHuman    = isHuman ? 1 : 0;
                    mc.relCur     = relCur;
                    mc.relStampMs = nowMs;
                }
                if (sameBuddy || !isHuman) continue;
                if (playerRelGrp != 0u && relCur == playerRelGrp) continue;
            }
        }

        if (!gotFastPos && !Native_GetEntityCoords(ref, pos)) continue;
        if (!isCop && !gotFastPos) {
            copD2 = minCopDistSq(pos);
        }
        const bool nearCopMelee = (!useFastCopCull) || (copFastCount > 0 && copD2 <= copMeleeR2);
        const bool nearCopGun   = (!useFastCopCull) || (copFastCount > 0 && copD2 <= copGunR2);

        bool shooting    = false;
        bool armedCombat = false;
        bool hasFirearm  = false;
        bool firearmChecked = false;

        if (isCop) {
            shooting = CallBoolE(N_IS_PED_SHOOTING, ref);
        } else if (scanShooters || (scanDirectNpcCrimes && nearCopGun)) {
            shooting = CallBoolE(N_IS_PED_SHOOTING, ref);
            if (!shooting && scanShooters && isTrackedThreat) {
                hasFirearm = CallBoolEI(N_IS_PED_ARMED, ref, 4);
                firearmChecked = true;
                if (hasFirearm) {
                    if (CallBoolEE(N_IS_PED_IN_COMBAT, ref, EntityRef{0, 0}) ||
                        CallBoolEI(N_GET_IS_TASK_ACTIVE, ref, TASK_ID_COMBAT)) {
                        armedCombat = true;
                    } else {
                        int st = Native_GetScriptTaskStatus(ref, HASH_SCRIPT_COMBAT);
                        if (st == 0 || st == 1) armedCombat = true;
                    }
                }
            }
        }

        bool meleeOnPlayer  = false;
        uint8_t meleeSignal = 0;
        bool inVehChecked   = false;
        bool inVehCached    = false;
        bool meleeChecked   = false;
        bool inMeleeCached  = false;
        EntityRef meleeTgtCached{};

        if (!isCop && scanMeleeOnPlayer && nearCopMelee && !playerInVehicle) {
            float dPlayerSq = DistSq(pos, playerPos);
            if (dPlayerSq <= 12.0f * 12.0f) {
                inVehCached  = Native_IsPedInAnyVehicle(ref, false);
                inVehChecked = true;
                if (inVehCached) {
                    // Consume vehicle-contact damage so it never resurfaces as melee after exiting vehicle.
                    if (Native_HasEntityBeenDamagedByEntity(playerRef, ref)) {
                        clearPlayerLastDamageThisScan = true;
                    }
                } else {
                    inMeleeCached = CallBoolE(N_IS_PED_IN_MELEE_COMBAT, ref);
                    meleeChecked  = true;
                    // INVARIANT: GET_MELEE_TARGET_FOR_PED faults (0xC0000005) unless IS_PED_IN_MELEE_COMBAT is true.
                    bool inCombatWithPlayer = false;
                    if (inMeleeCached) {
                        meleeTgtCached = CallEntityE(N_GET_MELEE_TARGET_FOR_PED, ref);
                        inCombatWithPlayer = CallBoolEE(N_IS_PED_IN_COMBAT, ref, playerRef);
                    }
                    const bool meleeTargetsPlayer = meleeTgtCached.valid() && meleeTgtCached == playerRef;
                    const bool meleeLockOnPlayer =
                        inMeleeCached &&
                        (meleeTargetsPlayer ||
                         (dPlayerSq <= 4.5f * 4.5f && inCombatWithPlayer));

                    bool hitPlayer = false;
                    bool realPlayerDmg = false;
                    if (dPlayerSq <= 5.0f * 5.0f) {
                        if (!firearmChecked) {
                            hasFirearm = CallBoolEI(N_IS_PED_ARMED, ref, 4);
                            firearmChecked = true;
                        }
                        if (!hasFirearm &&
                            Native_HasEntityBeenDamagedByEntity(playerRef, ref)) {
                            hitPlayer = true;
                            realPlayerDmg = VerifyRealMeleeDamage(
                                playerRef, UINT32_MAX, playerRef, nowMs,
                                CallBoolEI(N_IS_PED_DEAD_OR_DYING, playerRef, 0));
                            clearPlayerLastDamageThisScan = true;
                        }
                    }

                    // Require confirmed melee hit with actual HP loss (ignore non-damaging shoves / sports).
                    if (meleeLockOnPlayer && hitPlayer && realPlayerDmg) {
                        meleeOnPlayer = true;
                        meleeSignal   = 2;
                    }
                }
            }
        }

        uint8_t   directCrimeKind = 0;
        EntityRef victimRef{0, 0};
        Vec3      victimPos{0.0f, 0.0f, 0.0f};
        if (!isCop) {
            if (meleeOnPlayer) {
                directCrimeKind = 1; // MELEE_PLAYER
                victimRef       = playerRef;
                victimPos       = playerPos;
            } else if (scanDirectNpcCrimes && shooting) {
                directCrimeKind = 4; // GUNFIRE
            } else if (scanDirectNpcCrimes && nearCopMelee) {
                if (!meleeChecked) {
                    inMeleeCached = CallBoolE(N_IS_PED_IN_MELEE_COMBAT, ref);
                    meleeChecked  = true;
                }
                if (inMeleeCached) {
                    if (!inVehChecked) {
                        inVehCached  = Native_IsPedInAnyVehicle(ref, false);
                        inVehChecked = true;
                    }
                    if (!inVehCached) {
                        if (!meleeTgtCached.valid()) {
                            meleeTgtCached = CallEntityE(N_GET_MELEE_TARGET_FOR_PED, ref);
                        }
                        if (meleeTgtCached.valid() && !(meleeTgtCached == playerRef) &&
                            !(secondaryRef.valid() && meleeTgtCached == secondaryRef) &&
                            CallBoolE(N_DOES_ENTITY_EXIST, meleeTgtCached)) {
                            const bool targetDead = CallBoolEI(N_IS_PED_DEAD_OR_DYING, meleeTgtCached, 0);
                            Vec3 tp{0.0f, 0.0f, 0.0f};
                            if (Native_GetEntityCoords(meleeTgtCached, tp) &&
                                DistSq(pos, tp) <= 6.0f * 6.0f) {
                                if (Native_HasEntityBeenDamagedByEntity(meleeTgtCached, ref)) {
                                    bool realDmg = VerifyRealMeleeDamage(meleeTgtCached, UINT32_MAX, playerRef, nowMs, targetDead);
                                    Native_ClearEntityLastDamageEntity(meleeTgtCached);
                                    if (realDmg) {
                                        directCrimeKind = CallBoolE(N_IS_PED_A_COP, meleeTgtCached) ? 3 : 2;
                                        victimRef       = meleeTgtCached;
                                        victimPos       = tp;
                                        meleeSignal     = 2;
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }

        PedSnapshot& p = g_peds[found++];
        p.obj             = pedObj;
        p.handle          = handle;
        p.ref             = ref;
        p.pos             = pos;
        p.isCop           = isCop;
        p.lawOrderState   = isCop ? GetCopLawOrderState(handle) : 0;
        p.isShooting      = shooting;
        p.isArmedCombat   = armedCombat;
        p.meleeSignal     = meleeSignal;
        p.directCrimeKind = directCrimeKind;
        p.victimRef       = victimRef;
        p.victimPos       = victimPos;
    }

    if (clearPlayerLastDamageThisScan) {
        // Consume last-damage evidence so a past melee hit or vehicle collision cannot
        // re-trigger forever after the fight ends.
        Native_ClearEntityLastDamageEntity(playerRef);
    }

    return found;
}

static const char* MeleeSignalName(uint8_t sig) {
    switch (sig) {
        case 1:  return "MELEE_LOCK";
        case 2:  return "MELEE_HIT_PLAYER";
        case 3:  return "MELEE_COMBAT_PLAYER";
        default: return "MELEE";
    }
}

static const char* DirectCrimeKindName(uint8_t kind) {
    switch (kind) {
        case 1:  return "MELEE_PLAYER";
        case 2:  return "MELEE_NPC";
        case 3:  return "MELEE_COP";
        case 4:  return "GUNFIRE";
        default: return "NONE";
    }
}

static bool SubmitNativeNpcCrimeReport(const PedSnapshot& sus, uint32_t crimeHash, bool isLethal,
                                       bool notifySpotted, int32_t* outIncId, int32_t* outDispRet,
                                       int* outPostWL, bool* outPostInc) {
    if (outIncId)   *outIncId   = -1;
    if (outDispRet) *outDispRet = -1;
    if (outPostWL)  *outPostWL  = 0;
    if (outPostInc) *outPostInc = false;

    if (!g_buildVerified || !sus.ref.valid()) return false;
    if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(sus.handle)) return false;
    if (g_fnIsPlayerCompanion && g_fnIsPlayerCompanion(sus.handle)) return false;

    Native_SetCanLawArrest(sus.ref, !isLethal);
    Native_ReportCrime(sus.ref, sus.pos.x, sus.pos.y, sus.pos.z, crimeHash);

    int32_t incId = -1;
    Native_SyncWantedCombatInfo(sus.ref, isLethal, &incId);

    int32_t dispRet = -1;
    if (g_cfg.nativeReportDispatchCoords) {
        uint32_t combatHash = isLethal ? HASH_LAW_COMBAT_LETHAL : HASH_LAW_COMBAT_NONLETHAL;
        dispRet = Native_CreateLawDispatchForCoords(sus.ref, sus.pos.x, sus.pos.y, sus.pos.z, combatHash);
    }

    if (notifySpotted) {
        Native_ReportPoliceSpottedPed(sus.ref, 0);
    }

    int  postWL  = CallIntE(N_GET_PLAYER_WANTED_LEVEL, sus.ref);
    bool postInc = Native_IsLawIncidentActive(sus.ref);

    if (outIncId)   *outIncId   = incId;
    if (outDispRet) *outDispRet = dispRet;
    if (outPostWL)  *outPostWL  = postWL;
    if (outPostInc) *outPostInc = postInc;
    return (postWL > 0 || postInc || dispRet >= 0);
}

// Native cop direct witness check: interior separation pre-gate + close peripheral
// awareness + IS_PED_FACING_PED (half-angle radians) + HAS_ENTITY_CLEAR_LOS_TO_ENTITY.
// Tests either the suspect or the crime victim so a cop looking at the victim being
// attacked still qualifies as a direct witness.
static bool CanCopDirectlyWitness(const PedSnapshot& cop, const PedSnapshot& suspect,
                                  float dist, float maxWitnessR, float closeRadius,
                                  bool requireLos, int* outCopIndoor, int* outSusIndoor,
                                  const char** outMode) {
    if (cop.obj <= 0x10000 || suspect.obj <= 0x10000) return false;
    if (outMode) *outMode = "NONE";

    uint32_t copA4 = 0x7FFEu, susA4 = 0x7FFEu;
    SafeRead(cop.obj + 0xA4, &copA4);
    SafeRead(suspect.obj + 0xA4, &susA4);
    uint32_t copIntBits = copA4 & 0x7FFEu;
    uint32_t susIntBits = susA4 & 0x7FFEu;
    bool copIndoor = (copIntBits != 0x7FFEu);
    bool susIndoor = (susIntBits != 0x7FFEu);
    if (outCopIndoor) *outCopIndoor = copIndoor ? 1 : 0;
    if (outSusIndoor) *outSusIndoor = susIndoor ? 1 : 0;

    if (copIndoor != susIndoor) return false;
    if (copIndoor && copIntBits != susIntBits) return false;

    const bool hasVictim = suspect.victimRef.valid() &&
                           fabsf(cop.pos.z - suspect.victimPos.z) <= 4.5f;

    // Close-range peripheral/auditory awareness: no facing cone needed, still check LOS if enabled.
    if (dist <= closeRadius) {
        if (requireLos) {
            bool clearLos = Native_HasEntityClearLosToEntity(cop.ref, suspect.ref);
            if (!clearLos && hasVictim && DistSq(cop.pos, suspect.victimPos) <= (closeRadius + 3.0f) * (closeRadius + 3.0f)) {
                clearLos = Native_HasEntityClearLosToEntity(cop.ref, suspect.victimRef);
            }
            if (!clearLos) return false;
            if (outMode) *outMode = "CLOSE_LOS";
        } else {
            if (outMode) *outMode = "CLOSE";
        }
        return true;
    }

    if (dist > maxWitnessR) return false;

    const float halfFovRad = g_cfg.meleeWitnessFovDeg * (3.14159265f / 360.0f);
    bool sawSuspect = Native_IsPedFacingPed(cop.ref, suspect.ref, halfFovRad) &&
                      (!requireLos || Native_HasEntityClearLosToEntity(cop.ref, suspect.ref));
    bool sawVictim = false;
    if (!sawSuspect && hasVictim && DistSq(cop.pos, suspect.victimPos) <= maxWitnessR * maxWitnessR) {
        sawVictim = Native_IsPedFacingPed(cop.ref, suspect.victimRef, halfFovRad) &&
                    (!requireLos || Native_HasEntityClearLosToEntity(cop.ref, suspect.victimRef));
    }
    if (!sawSuspect && !sawVictim) return false;
    if (outMode) *outMode = requireLos ? "FACING_LOS" : "FACING";
    return true;
}

// ============================================================================
// Fix 2: Cop Direct LOS Witness Reporting (Melee on Player/NPC/Cop + Gunfire)
// ============================================================================
static bool TryReportCopWitnessedCrimes(int pedCount, const Vec3& playerPos,
                                        int activeLawZones,
                                        DWORD nowMs, uint64_t nowMs64,
                                        DWORD& copIncidentLockUntilMs,
                                        uint32_t& totalMeleeBlueCircles) {
    if (!g_buildVerified) return false;
    if (!g_cfg.useNativeReportCrime && !g_fnReportCrime) return false;

    const float maxMeleeR = (g_cfg.meleeWitnessRadius < g_cfg.meleeReactRadius)
                            ? g_cfg.meleeWitnessRadius : g_cfg.meleeReactRadius;
    const float maxGunR   = g_cfg.copGunWitnessRadius;

    for (int i = 0; i < pedCount; ++i) {
        const PedSnapshot& p = g_peds[i];
        if (p.isCop || p.directCrimeKind == 0) continue;
        if (!g_cfg.copWitnessNpcCrimes && p.directCrimeKind != 1) continue;
        if (ArrestCoord::IsSuspectOwned(p.handle, nowMs64)) continue;
        if (WasMeleeRecentlyReported(p.handle, nowMs)) continue;

        const bool isGunfire = (p.directCrimeKind == 4);
        if (activeLawZones >= (isGunfire ? 3 : 2)) continue;

        if (CallIntE(N_GET_PLAYER_WANTED_LEVEL, p.ref) > 0 ||
            Native_IsLawIncidentActive(p.ref)) {
            continue;
        }

        if (!isGunfire && p.meleeSignal != 2) {
            continue;
        }

        const float maxR  = isGunfire ? maxGunR : maxMeleeR;
        const float maxR2 = maxR * maxR;
        const float maxDz = isGunfire ? 15.0f : 4.5f;

        float bestCopD2        = 1e30f;
        float bestCopDz        = 0.0f;
        int   bestCopIn        = 0;
        int   bestSusIn        = 0;
        int   bestCopIdx       = -1;
        uint32_t bestCopHandle = 0;
        int   bestCopLawState  = -1;
        const char* bestWitnessMode = "NONE";

        for (int ci = 0; ci < pedCount; ++ci) {
            const PedSnapshot& cop = g_peds[ci];
            if (!cop.isCop) continue;
            if (g_cfg.meleeRequireOnDutyCop && cop.lawOrderState < 1) continue;

            float d2 = DistSq(cop.pos, p.pos);
            if (d2 > maxR2 || d2 >= bestCopD2) continue;

            float dz = fabsf(cop.pos.z - p.pos.z);
            if (dz > maxDz) continue;

            if (!isGunfire && g_cfg.meleeWitnessOnFootOnly && Native_IsPedInAnyVehicle(cop.ref, false)) continue;

            float dist = sqrtf(d2);
            int copIn = 0, susIn = 0;
            const char* mode = "NONE";
            if (isGunfire) {
                uint32_t copA4 = 0x7FFEu, susA4 = 0x7FFEu;
                SafeRead(cop.obj + 0xA4, &copA4);
                SafeRead(p.obj + 0xA4, &susA4);
                uint32_t copIntBits = copA4 & 0x7FFEu;
                uint32_t susIntBits = susA4 & 0x7FFEu;
                bool copIndoor = (copIntBits != 0x7FFEu);
                bool susIndoor = (susIntBits != 0x7FFEu);
                copIn = copIndoor ? 1 : 0;
                susIn = susIndoor ? 1 : 0;

                if (dist <= 30.0f) {
                    mode = "GUNFIRE_HEARD";
                } else {
                    const bool sameSpace = (copIndoor == susIndoor && (!copIndoor || copIntBits == susIntBits));
                    if (!sameSpace && g_cfg.meleeWitnessRequireLos &&
                        !Native_HasEntityClearLosToEntity(cop.ref, p.ref)) {
                        continue;
                    }
                    mode = "GUNFIRE_RANGE";
                }
            } else {
                if (!CanCopDirectlyWitness(cop, p, dist, maxR, g_cfg.meleeCloseWitnessRadius,
                                           g_cfg.meleeWitnessRequireLos, &copIn, &susIn, &mode)) {
                    continue;
                }
            }

            bestCopD2       = d2;
            bestCopDz       = dz;
            bestCopIn       = copIn;
            bestSusIn       = susIn;
            bestCopIdx      = ci;
            bestCopHandle   = cop.handle;
            bestCopLawState = cop.lawOrderState;
            bestWitnessMode = mode;
        }
        if (bestCopIdx < 0) continue;
        const bool bestCopInVeh = (!g_cfg.meleeWitnessOnFootOnly && g_logFile)
            ? Native_IsPedInAnyVehicle(g_peds[bestCopIdx].ref, false)
            : false;

        uint32_t crimeHash = HASH_CRIME_UNARMED_ASSAULT;
        bool     isLethal  = false;
        int      stars     = g_cfg.copAttackMeleeStars;
        switch (p.directCrimeKind) {
            case 1: // MELEE_PLAYER
            case 2: // MELEE_NPC
                crimeHash = HASH_CRIME_UNARMED_ASSAULT;
                isLethal  = false;
                stars     = g_cfg.copAttackMeleeStars;
                break;
            case 3: // MELEE_COP
                crimeHash = HASH_CRIME_UNARMED_ASSAULT_LAW;
                isLethal  = false;
                stars     = g_cfg.copAttackMeleeStars;
                break;
            case 4: // GUNFIRE
                crimeHash = HASH_CRIME_ATTEMPTED_MURDER;
                isLethal  = true;
                stars     = g_cfg.copAttackGunStars;
                break;
            default:
                break;
        }

        PreArmScannerAudio(nowMs64, 1500ULL, "pre_cop_witness_law");

        if (g_cfg.useNativeReportCrime) {
            int32_t incId = -1, dispRet = -1;
            int postWL = 0;
            bool postInc = false;
            if (!SubmitNativeNpcCrimeReport(p, crimeHash, isLethal, true,
                                            &incId, &dispRet, &postWL, &postInc)) {
                continue;
            }
            StampMeleeReported(p.handle, nowMs);
            copIncidentLockUntilMs = nowMs + 5000u;
            totalMeleeBlueCircles++;

            LogMsg("[COP-WITNESS-NATIVE] npc=0x%X kind=%s signal=%s hash=0x%08X lethal=%d "
                   "cop=0x%X law=%d witness=%s(in=%d/%d) dist=%.1fm dPlayer=%.1fm dz=%.1f copInVeh=%d "
                   "disp=%d(ret=%d) wl=%d inc=%d incId=%d pos=(%.1f,%.1f,%.1f)",
                   p.handle, DirectCrimeKindName(p.directCrimeKind), MeleeSignalName(p.meleeSignal),
                   crimeHash, isLethal ? 1 : 0,
                   bestCopHandle, bestCopLawState, bestWitnessMode, bestCopIn, bestSusIn,
                   sqrtf(bestCopD2), sqrtf(DistSq(p.pos, playerPos)), bestCopDz, bestCopInVeh ? 1 : 0,
                   g_cfg.nativeReportDispatchCoords ? 1 : 0, dispRet, postWL, postInc ? 1 : 0, incId,
                   p.pos.x, p.pos.y, p.pos.z);
            return true;
        }

        uint32_t c4aUsed = 0, c4aCap = 0;
        void* c4a = EnsureNpcLawComponents(p.obj, p.handle, &c4aUsed, &c4aCap);
        if (!c4a) continue;
        Native_SetCanLawArrest(p.ref, !isLethal);
        int delta = 0;
        if (!SubmitBlueCircleReportWithNpcDesc(p.obj, c4a, stars, &delta)) {
            continue;
        }
        StampMeleeReported(p.handle, nowMs);
        copIncidentLockUntilMs = nowMs + 5000u;
        totalMeleeBlueCircles++;

        LogMsg("[MELEE-LAW] npc=0x%X kind=%s signal=%s stars=%d(delta=%d,desc=1,flags=0x08) "
               "distToPlayer=%.1fm nearestCop=%.1fm cop=0x%X law=%d witness=%s(in=%d/%d) dz=%.1f copInVeh=%d pos=(%.1f,%.1f,%.1f) c4a=%u/%u",
               p.handle, DirectCrimeKindName(p.directCrimeKind), MeleeSignalName(p.meleeSignal), stars, delta,
               sqrtf(DistSq(p.pos, playerPos)), sqrtf(bestCopD2),
               bestCopHandle, bestCopLawState, bestWitnessMode, bestCopIn, bestSusIn,
               bestCopDz, bestCopInVeh ? 1 : 0,
               p.pos.x, p.pos.y, p.pos.z, c4aUsed, c4aCap);
        return true;
    }

    return false;
}

// ============================================================================
// Fix 3: When NO blue circle / law incident is active, if a cop fires on or
// melee-attacks a non-cop, non-player NPC, make that NPC wanted (2★ melee,
// 3★ gunfire) so the engine spawns a genuine Blue Search Circle on that NPC.
// ============================================================================
static bool TryTriggerBlueCircleFromCopAttack(int pedCount, DWORD nowMs, uint64_t nowMs64,
                                              bool& outAnyCopInCombat,
                                              DWORD& copIncidentLockUntilMs,
                                              uint32_t& totalCopBlueCircles) {
    outAnyCopInCombat = false;
    if (!g_buildVerified) return false;
    if (!g_cfg.useNativeReportCrime && !g_fnReportCrime) return false;

    for (int i = 0; i < pedCount; ++i) {
        const PedSnapshot& cop = g_peds[i];
        if (!cop.isCop) continue;
        if (ArrestCoord::IsCopOwned(cop.handle, nowMs64)) continue;

        bool copShooting = cop.isShooting;
        bool copInMelee  = !copShooting && CallBoolE(N_IS_PED_IN_MELEE_COMBAT, cop.ref);
        bool copInCombat = copShooting || copInMelee ||
                           CallBoolEE(N_IS_PED_IN_COMBAT, cop.ref, EntityRef{0, 0});
        if (!copInCombat) continue;

        outAnyCopInCombat = true;
        bool copHasFirearm = copShooting || CallBoolEI(N_IS_PED_ARMED, cop.ref, 4);

        int   targetIdx    = -1;
        float targetDistSq = 1e30f;
        bool  hitConfirmed = false;
        bool  meleeLocked  = false;

        // Priority 1: Direct melee target lock while cop is in melee combat
        if (copInMelee) {
            EntityRef mTgt = CallEntityE(N_GET_MELEE_TARGET_FOR_PED, cop.ref);
            if (mTgt.valid()) {
                for (int j = 0; j < pedCount; ++j) {
                    if (g_peds[j].isCop) continue;
                    if (ArrestCoord::IsSuspectOwned(g_peds[j].handle, nowMs64)) continue;
                    if (g_peds[j].ref == mTgt) {
                        float d2 = DistSq(cop.pos, g_peds[j].pos);
                        if (d2 <= 12.0f * 12.0f) {
                            targetIdx    = j;
                            targetDistSq = d2;
                            meleeLocked  = true;
                        }
                        break;
                    }
                }
            }
        }

        // Priority 2: Confirmed damage inflicted by this cop on a living non-cop NPC
        // (require cop to be actively shooting, meleeing, or in combat with that target so stale hits never trigger)
        float hitMaxR = copHasFirearm ? 85.0f : 10.0f;
        float hitMaxR2 = hitMaxR * hitMaxR;
        if (targetIdx < 0) {
            for (int j = 0; j < pedCount; ++j) {
                const PedSnapshot& v = g_peds[j];
                if (v.isCop) continue;
                if (ArrestCoord::IsSuspectOwned(v.handle, nowMs64)) continue;
                float d2 = DistSq(cop.pos, v.pos);
                if (d2 > hitMaxR2) continue;
                if (Native_HasEntityBeenDamagedByEntity(v.ref, cop.ref)) {
                    if (copShooting || copInMelee || CallBoolEE(N_IS_PED_IN_COMBAT, cop.ref, v.ref)) {
                        if (d2 < targetDistSq) {
                            targetIdx    = j;
                            targetDistSq = d2;
                            hitConfirmed = true;
                        }
                    } else {
                        Native_ClearEntityLastDamageEntity(v.ref);
                    }
                }
            }
        }

        // Priority 3: Active combat target (ONLY when cop is actually shooting or in melee combat)
        if (targetIdx < 0 && (copShooting || copInMelee)) {
            float combatMaxR  = copShooting ? 85.0f : 8.0f;
            float combatMaxR2 = combatMaxR * combatMaxR;
            bool  bestIsThreat = false;

            for (int j = 0; j < pedCount; ++j) {
                const PedSnapshot& v = g_peds[j];
                if (v.isCop) continue;
                if (ArrestCoord::IsSuspectOwned(v.handle, nowMs64)) continue;
                float d2 = DistSq(cop.pos, v.pos);
                if (d2 > combatMaxR2) continue;
                if (CallBoolEE(N_IS_PED_IN_COMBAT, cop.ref, v.ref)) {
                    bool isKnownThreat = (FindThreat(v.handle) != nullptr);
                    if (targetIdx < 0 ||
                        (isKnownThreat && !bestIsThreat) ||
                        (isKnownThreat == bestIsThreat && d2 < targetDistSq)) {
                        targetIdx    = j;
                        targetDistSq = d2;
                        bestIsThreat = isKnownThreat;
                    }
                }
            }

            // Fallback for shooting cop engaged by PoliceAiFix against a tracked threat
            if (targetIdx < 0 && copShooting && g_threatCount > 0) {
                for (int j = 0; j < pedCount; ++j) {
                    const PedSnapshot& v = g_peds[j];
                    if (v.isCop || !FindThreat(v.handle)) continue;
                    if (ArrestCoord::IsSuspectOwned(v.handle, nowMs64)) continue;
                    float d2 = DistSq(cop.pos, v.pos);
                    if (d2 <= 85.0f * 85.0f && d2 < targetDistSq) {
                        targetIdx    = j;
                        targetDistSq = d2;
                    }
                }
            }
        }

        if (targetIdx < 0) continue;

        // Classify gunfire (3 stars) vs melee (2 stars):
        // Require actual gunfire/bullet-hit for gun, or actual melee combat/hit for melee
        // (never treat a cop who is still drawing his weapon at close range as melee).
        int         stars      = 0;
        const char* attackType = nullptr;
        if (copShooting) {
            stars      = g_cfg.copAttackGunStars;
            attackType = "GUNFIRE";
        } else if (hitConfirmed && copHasFirearm) {
            stars      = g_cfg.copAttackGunStars;
            attackType = "GUN_HIT";
        } else if (copInMelee) {
            stars      = g_cfg.copAttackMeleeStars;
            attackType = meleeLocked ? "MELEE_LOCK" : "MELEE_COMBAT";
        } else if (hitConfirmed && !copHasFirearm) {
            stars      = g_cfg.copAttackMeleeStars;
            attackType = "MELEE_HIT";
        } else {
            // Cop is only approaching/drawing weapon — wait until he actually shoots or melees
            continue;
        }

        const PedSnapshot& target = g_peds[targetIdx];
        if (hitConfirmed) {
            Native_ClearEntityLastDamageEntity(target.ref);
        }

        // Skip if target NPC already has wanted stars or an active law incident
        if (CallIntE(N_GET_PLAYER_WANTED_LEVEL, target.ref) > 0 ||
            Native_IsLawIncidentActive(target.ref)) {
            continue;
        }

        const bool isLethal = (copShooting || (hitConfirmed && copHasFirearm));

        // Pre-arm 2D police dispatch scanner synchronously BEFORE submitting the crime report
        PreArmScannerAudio(nowMs64, 1500ULL, "pre_cop_attack_law");

        if (g_cfg.useNativeReportCrime) {
            uint32_t crimeHash = isLethal ? HASH_CRIME_ATTEMPTED_MURDER_LAW : HASH_CRIME_UNARMED_ASSAULT_LAW;
            int32_t incId = -1, dispRet = -1;
            int postWL = 0;
            bool postInc = false;
            if (!SubmitNativeNpcCrimeReport(target, crimeHash, isLethal, true,
                                            &incId, &dispRet, &postWL, &postInc)) {
                continue;
            }
            copIncidentLockUntilMs = nowMs + 5000u;
            totalCopBlueCircles++;

            LogMsg("[COP-ATTACK-NATIVE] cop=0x%X -> npc=0x%X type=%s hash=0x%08X lethal=%d "
                   "disp=%d(ret=%d) wl=%d inc=%d incId=%d dist=%.1fm pos=(%.1f,%.1f,%.1f)",
                   cop.handle, target.handle, attackType, crimeHash, isLethal ? 1 : 0,
                   g_cfg.nativeReportDispatchCoords ? 1 : 0, dispRet, postWL, postInc ? 1 : 0, incId,
                   sqrtf(targetDistSq), target.pos.x, target.pos.y, target.pos.z);
            return true;
        }

        uint32_t c4aUsed = 0, c4aCap = 0;
        void* c4a = EnsureNpcLawComponents(target.obj, target.handle, &c4aUsed, &c4aCap);
        if (!c4a) {
            continue;
        }

        Native_SetCanLawArrest(target.ref, !isLethal);

        int delta = 0;
        if (!SubmitBlueCircleReportWithNpcDesc(target.obj, c4a, stars, &delta)) {
            continue;
        }
        copIncidentLockUntilMs = nowMs + 5000u;
        totalCopBlueCircles++;

        LogMsg("[COP-ATTACK-LAW] cop=0x%X -> npc=0x%X type=%s stars=%d(delta=%d,desc=1,flags=0x08) dist=%.1fm "
               "pos=(%.1f,%.1f,%.1f) c4a=%u/%u",
               cop.handle, target.handle, attackType, stars, delta, sqrtf(targetDistSq),
               target.pos.x, target.pos.y, target.pos.z, c4aUsed, c4aCap);
        return true;
    }

    return false;
}

// ============================================================================
// Main Script Fiber (Runs Every Frame via ViceHook)
// ============================================================================
static void SuspendForMission();

static void ReloadRuntimeConfig() {
    auto readInt = [](const char* key, int defVal) -> int {
        return GetPrivateProfileIntA("Settings", key, defVal, g_iniPath);
    };
    auto readFloat = [](const char* key, float defVal) -> float {
        char buf[64] = {}, defBuf[64] = {};
        snprintf(defBuf, sizeof(defBuf), "%.2f", defVal);
        GetPrivateProfileStringA("Settings", key, defBuf, buf, sizeof(buf), g_iniPath);
        return static_cast<float>(atof(buf));
    };

    const bool oldEnabled        = g_cfg.enabled;
    g_cfg.enabled                = readInt("enabled", g_cfg.enabled ? 1 : 0) != 0;
    g_cfg.fixBlueCircleShooters  = readInt("fix_blue_circle_shooters", g_cfg.fixBlueCircleShooters ? 1 : 0) != 0;
    g_cfg.onlyInBlueCircle       = readInt("only_in_blue_circle", g_cfg.onlyInBlueCircle ? 1 : 0) != 0;
    g_cfg.fixNpcMeleePlayer      = readInt("fix_npc_melee_player", g_cfg.fixNpcMeleePlayer ? 1 : 0) != 0;
    g_cfg.copWitnessNpcCrimes    = readInt("cop_witness_npc_crimes", g_cfg.copWitnessNpcCrimes ? 1 : 0) != 0;
    g_cfg.meleeIgnoreWhenWanted  = readInt("melee_ignore_when_player_wanted", g_cfg.meleeIgnoreWhenWanted ? 1 : 0) != 0;
    g_cfg.copAttackNpcBlueCircle = readInt("cop_attack_npc_create_blue_circle", g_cfg.copAttackNpcBlueCircle ? 1 : 0) != 0;
    g_cfg.reactRadius            = readFloat("react_radius", g_cfg.reactRadius);
    g_cfg.meleeWitnessRadius     = readFloat("melee_witness_radius", g_cfg.meleeWitnessRadius);
    g_cfg.copGunWitnessRadius    = readFloat("cop_gun_witness_radius", g_cfg.copGunWitnessRadius);
    g_cfg.meleeWitnessRequireLos = readInt("melee_witness_require_los", g_cfg.meleeWitnessRequireLos ? 1 : 0) != 0;
    g_cfg.maxEngagedCops         = readInt("max_engaged_cops", g_cfg.maxEngagedCops);
    g_cfg.combatMode             = readInt("combat_mode", g_cfg.combatMode);
    g_cfg.copAttackMeleeStars    = readInt("cop_attack_melee_stars", g_cfg.copAttackMeleeStars);
    g_cfg.copAttackGunStars      = readInt("cop_attack_gun_stars", g_cfg.copAttackGunStars);
    g_cfg.blueCircleScannerAudio = readInt("blue_circle_scanner_audio", g_cfg.blueCircleScannerAudio ? 1 : 0) != 0;
    g_cfg.missionGuardEnabled    = readInt("mission_guard_enabled", g_cfg.missionGuardEnabled ? 1 : 0) != 0;
    g_cfg.missionGuardResumeDelayMs = readInt("mission_guard_resume_delay_ms", g_cfg.missionGuardResumeDelayMs);
    g_cfg.filterPop7Peds         = readInt("filter_pop7_peds", g_cfg.filterPop7Peds ? 1 : 0) != 0;
    g_cfg.meleeMinDamage         = readInt("melee_min_damage", g_cfg.meleeMinDamage);
    const bool newDebugLog       = readInt("debug_log", g_cfg.debugLog ? 1 : 0) != 0;

    if (g_cfg.maxEngagedCops < 1)   g_cfg.maxEngagedCops = 1;
    if (g_cfg.maxEngagedCops > 120) g_cfg.maxEngagedCops = 120;
    if (g_cfg.reactRadius < 10.0f)  g_cfg.reactRadius = 10.0f;
    if (g_cfg.disengageRadius < g_cfg.reactRadius + 15.0f) {
        g_cfg.disengageRadius = g_cfg.reactRadius + 15.0f;
    }
    if (g_cfg.meleeWitnessRadius < 2.0f) g_cfg.meleeWitnessRadius = 2.0f;
    if (g_cfg.meleeReactRadius < g_cfg.meleeWitnessRadius) {
        g_cfg.meleeReactRadius = g_cfg.meleeWitnessRadius;
    }
    if (g_cfg.meleeMinDamage < 0)   g_cfg.meleeMinDamage = 0;
    if (g_cfg.meleeMinDamage > 100) g_cfg.meleeMinDamage = 100;
    if (g_cfg.missionGuardResumeDelayMs < 0)     g_cfg.missionGuardResumeDelayMs = 0;
    if (g_cfg.missionGuardResumeDelayMs > 10000) g_cfg.missionGuardResumeDelayMs = 10000;
    g_missionGuard.enabled = g_cfg.missionGuardEnabled;
    g_missionGuard.resumeDelayMs = static_cast<DWORD>(g_cfg.missionGuardResumeDelayMs);

    if (newDebugLog && !g_logFile && g_logPath[0]) {
        g_logFile = fopen(g_logPath, "a");
    } else if (!newDebugLog && g_logFile) {
        fflush(g_logFile);
        fclose(g_logFile);
        g_logFile = nullptr;
    }
    g_cfg.debugLog = newDebugLog;

    if (oldEnabled && !g_cfg.enabled) {
        SuspendForMission();
    }
    LogMsg("[SETTINGS] Hot-reloaded PoliceAiFix.ini (enabled=%d pop7=%d guard=%d debugLog=%d)",
           g_cfg.enabled ? 1 : 0, g_cfg.filterPop7Peds ? 1 : 0,
           g_cfg.missionGuardEnabled ? 1 : 0, g_cfg.debugLog ? 1 : 0);
}

static void ScriptMain() {
    LogMsg("ScriptMain v2.9.1 (PoliceAiFix) started. enabled=%d "
           "fixShooters=%d onlyInBlue=%d useHook=%d combatMode=%d overrideCI=%d "
           "reactR=%.1f disengR=%.1f memMs=%d reissueMs=%d maxCops=%d | "
           "fixMeleeBC=%d meleeIgnoreWanted=%d meleeReactR=%.1f meleeDisengR=%.1f meleeMemMs=%d | "
           "copAttackBC=%d(melee=%d,gun=%d,cdMs=%d) nativeReport=%d dispCoords=%d scanner=%d filterPop7=%d",
           g_cfg.enabled ? 1 : 0,
           g_cfg.fixBlueCircleShooters ? 1 : 0, g_cfg.onlyInBlueCircle ? 1 : 0,
           g_cfg.useEngineHook ? 1 : 0, g_cfg.combatMode,
           g_cfg.overrideCombatInfo ? 1 : 0, g_cfg.reactRadius, g_cfg.disengageRadius,
           g_cfg.threatMemoryMs, g_cfg.reissueCooldownMs, g_cfg.maxEngagedCops,
           g_cfg.fixNpcMeleePlayer ? 1 : 0, g_cfg.meleeIgnoreWhenWanted ? 1 : 0,
           g_cfg.meleeReactRadius, g_cfg.meleeDisengageRadius, g_cfg.meleeThreatMemoryMs,
           g_cfg.copAttackNpcBlueCircle ? 1 : 0, g_cfg.copAttackMeleeStars,
           g_cfg.copAttackGunStars, g_cfg.copAttackCooldownMs,
           g_cfg.useNativeReportCrime ? 1 : 0, g_cfg.nativeReportDispatchCoords ? 1 : 0,
           g_cfg.blueCircleScannerAudio ? 1 : 0, g_cfg.filterPop7Peds ? 1 : 0);
    LogMsg("[FIX2] Collision guard active: on-foot melee evidence required; vehicle contacts excluded");
    LogMsg("[FIX2] Direct witness policy: closeR=%.1fm maxMeleeR=%.1fm gunR=%.1fm fov=%.0fdeg requireOnDuty=%d onFootOnly=%d requireLOS=%d npcCrimes=%d minDmg=%d",
           g_cfg.meleeCloseWitnessRadius, g_cfg.meleeWitnessRadius, g_cfg.copGunWitnessRadius,
           g_cfg.meleeWitnessFovDeg,
           g_cfg.meleeRequireOnDutyCop ? 1 : 0, g_cfg.meleeWitnessOnFootOnly ? 1 : 0,
           g_cfg.meleeWitnessRequireLos ? 1 : 0, g_cfg.copWitnessNpcCrimes ? 1 : 0,
           g_cfg.meleeMinDamage);
    LogMsg("[MISSION-GUARD] enabled=%d resumeDelayMs=%d flag=%d",
           g_cfg.missionGuardEnabled ? 1 : 0, g_cfg.missionGuardResumeDelayMs,
           (g_buildVerified && mission_guard::ReadMissionFlag(g_gameBase)) ? 1 : 0);

    ArrestCoord::Init();

    bool     loggedPools            = false;
    bool     prevBlueActive         = false;
    bool     prevAnyLawZone         = false;
    bool     needFlushStaleDamage   = true;
    DWORD    lastLogMs              = 0;
    DWORD    lastBlueCircleClearMs  = 0;
    DWORD    copIncidentLockUntilMs = 0;
    DWORD    lastArrestRemovalMs    = 0;
    uint32_t totalShotsDetected     = 0;
    uint32_t totalMeleeBlueCircles  = 0;
    uint32_t totalTasksIssued       = 0;
    uint32_t totalCopBlueCircles    = 0;

    while (!g_shutdown.load(std::memory_order_acquire)) {
        static uint32_t s_peoSettingsSeq = 0;
        if (PeoSettingsCoord::PollModuleChanged(PeoSettingsCoord::MOD_POLICE_AI_FIX, s_peoSettingsSeq)) {
            ReloadRuntimeConfig();
        }
        if (!g_cfg.enabled || !g_buildVerified) {
            vh_scriptWait(250);
            continue;
        }

        // Shared mission gate: while the player is in a mission, drop all PoliceAiFix
        // control and let the original law order tick run untouched (hook also bypasses).
        {
            const DWORD guardNow = GetTickCount();
            fast_mem::BeginTick(guardNow);
            bool cutscenePlaying = false;
            {
                vh_nativeInit(mission_guard::HASH_IS_CUTSCENE_PLAYING);
                uint64_t* r = vh_nativeCall();
                cutscenePlaying = r && ((r[0] & 0xFF) != 0);
            }
            const mission_guard::Transition mt = g_missionGuard.Update(g_gameBase, guardNow, cutscenePlaying);
            if (mt == mission_guard::kEntered) {
                LogMsg("[MISSION-GUARD] SUSPEND mission=%d pedSwap=%d cutscene=%d — releasing engaged=%d threats=%d; PoliceAiFix off",
                       g_missionGuard.lastMissionFlag ? 1 : 0,
                       g_missionGuard.lastPedSwap ? 1 : 0,
                       g_missionGuard.lastCutscene ? 1 : 0,
                       g_engagedCount, g_threatCount);
                g_missionSuspended.store(true, std::memory_order_release);
                SuspendForMission();
                loggedPools = false;
                prevBlueActive = false;
                prevAnyLawZone = false;
                needFlushStaleDamage = true;
                lastLogMs = 0;
                lastBlueCircleClearMs = 0;
                copIncidentLockUntilMs = 0;
                lastArrestRemovalMs = 0;
            } else if (mt == mission_guard::kExited) {
                LogMsg("[MISSION-GUARD] RESUME flag=0 — PoliceAiFix resuming fresh");
                ResetAllState();
                g_missionSuspended.store(false, std::memory_order_release);
                loggedPools = false;
                prevBlueActive = false;
                prevAnyLawZone = false;
                needFlushStaleDamage = true;
                lastLogMs = 0;
                lastBlueCircleClearMs = 0;
                copIncidentLockUntilMs = 0;
                lastArrestRemovalMs = 0;
            }
            if (g_missionGuard.IsSuspended()) {
                MaintainScannerAudio(GetTickCount64(), false);
                vh_scriptWait(100);
                continue;
            }
        }

        static LARGE_INTEGER s_qpcFreq{};
        if (s_qpcFreq.QuadPart == 0) QueryPerformanceFrequency(&s_qpcFreq);
        LARGE_INTEGER qpcTickStart{};
        QueryPerformanceCounter(&qpcTickStart);

        EntityRef playerRef = CallEntity0(N_PLAYER_PED_ID);
        if (!playerRef.valid()) {
            ResetAllState();
            vh_scriptWait(250);
            continue;
        }

        uintptr_t playerObj = g_fnResolve ? g_fnResolve(&playerRef) : 0;
        uintptr_t playerVt = 0;
        Vec3 playerPos{0.0f, 0.0f, 0.0f};
        if (playerObj > 0x10000) {
            SafeRead(playerObj, &playerVt);
        }
        Native_GetEntityCoords(playerRef, playerPos);

        EntityRef secondaryRef = CallEntity0(N_SECONDARY_PLAYER_PED);

        int playerWL = CallIntE(N_GET_PLAYER_WANTED_LEVEL, playerRef);
        LawPoolInfo lp = InspectLawIncidentPool();

        bool meleeFixActive = g_cfg.fixNpcMeleePlayer &&
                              !(g_cfg.meleeIgnoreWhenWanted && playerWL > 0);
        // Estimate blueActive pre-scan (refined after scanning cops' lawOrderState)
        bool preBlue = (lp.blueBit8 > 0) ||
                       (lp.blueB258 > 0) ||
                       (playerWL == 0 && lp.activeZones > 0);
        bool scanShootersNow = g_cfg.fixBlueCircleShooters &&
                               (!g_cfg.onlyInBlueCircle || preBlue);

        bool scanDirectNpcCrimes = meleeFixActive && g_cfg.copWitnessNpcCrimes;
        PedPoolInfo pp{};
        int pedCount = ScanPedPool(playerRef, secondaryRef, playerVt, playerPos,
                                   scanShootersNow, meleeFixActive, scanDirectNpcCrimes, &pp);
        LARGE_INTEGER qpcAfterScan{};
        QueryPerformanceCounter(&qpcAfterScan);

        if (!loggedPools) {
            loggedPools = true;
            LogMsg("[POOL] playerObj=0x%llX vt=0x%llX | lawPool=0x%llX base=0x%llX stride=0x%X count=%u mask=0x%X | "
                   "pedPool=0x%llX base=0x%llX stride=0x%X count=%u mask=0x%X",
                   static_cast<unsigned long long>(playerObj),
                   static_cast<unsigned long long>(playerVt),
                   static_cast<unsigned long long>(lp.poolPtr),
                   static_cast<unsigned long long>(lp.base), lp.stride, lp.count, lp.mask,
                   static_cast<unsigned long long>(pp.poolPtr),
                   static_cast<unsigned long long>(pp.base), pp.stride, pp.count, pp.mask);
        }

        int copCount = 0;
        int lawOrderCops = 0;
        int blueOrderCops = 0;
        int copShootingCount = 0;
        int copReadyCount = 0;

        for (int i = 0; i < pedCount; ++i) {
            if (g_peds[i].isCop) {
                copCount++;
                if (g_peds[i].lawOrderState >= 1) lawOrderCops++;
                if (g_peds[i].lawOrderState == 2) blueOrderCops++;
                if (g_peds[i].isShooting) copShootingCount++;
            }
        }

        // Exact lifespan match to active Blue Search Circle (no lingering after zone clears)
        bool blueActive = (lp.blueBit8 > 0) ||
                          (lp.blueB258 > 0) ||
                          (blueOrderCops > 0) ||
                          (playerWL == 0 && lp.activeZones > 0);

        if (blueActive != prevBlueActive) {
            const float wantedR = g_logFile ? Native_GetWantedRadius() : 0.0f;
            LogMsg("BlueSearchCircle state changed: %d -> %d "
                   "(activeZones=%d blueBit8=%d blueB258=%d sampleFlags=0x%llX sampleB258=%u "
                   "wl=%d wr=%.1f cops=%d lawOrd=%d blueOrd=%d)",
                   prevBlueActive ? 1 : 0, blueActive ? 1 : 0,
                   lp.activeZones, lp.blueBit8, lp.blueB258,
                   static_cast<unsigned long long>(lp.sampleZFlags), lp.sampleB258,
                   playerWL, wantedR, copCount, lawOrderCops, blueOrderCops);
            prevBlueActive = blueActive;
        }

        DWORD nowMs = GetTickCount();

        bool anyLawZone = (lp.activeZones > 0) || blueActive;
        if (prevAnyLawZone && !anyLawZone) {
            lastBlueCircleClearMs = nowMs;
        }
        prevAnyLawZone = anyLawZone;

        // Feature 3: When NO blue circle / law incident is active, if a cop attacks a non-cop NPC,
        // submit a blue-circle crime report with that NPC's appearance description (2 stars melee, 3 stars gunfire).
        bool anyCopInCombatForF3 = false;
        bool f3Allowed = g_cfg.copAttackNpcBlueCircle && !anyLawZone && playerWL == 0 && copCount > 0;
        if (f3Allowed) {
            bool lockActive = (copIncidentLockUntilMs != 0) &&
                              (static_cast<int32_t>(nowMs - copIncidentLockUntilMs) < 0);
            bool postClearCooldown = (lastBlueCircleClearMs != 0) &&
                                     ((nowMs - lastBlueCircleClearMs) < static_cast<DWORD>(g_cfg.copAttackCooldownMs));
            if (lockActive || postClearCooldown) {
                needFlushStaleDamage = true;
            } else if (needFlushStaleDamage) {
                // Flush any residual damage records left over from previous fights / blue circles
                for (int j = 0; j < pedCount; ++j) {
                    if (!g_peds[j].isCop) {
                        Native_ClearEntityLastDamageEntity(g_peds[j].ref);
                    }
                }
                needFlushStaleDamage = false;
            } else {
                TryTriggerBlueCircleFromCopAttack(pedCount, nowMs, GetTickCount64(),
                                                  anyCopInCombatForF3,
                                                  copIncidentLockUntilMs,
                                                  totalCopBlueCircles);
            }
        } else {
            needFlushStaleDamage = true;
        }

        // Feature 2: Cop direct LOS witness reporting (melee on player/NPC/cop + gunfire)
        const uint64_t nowMs64 = GetTickCount64();
        if (meleeFixActive && copCount > 0) {
            TryReportCopWitnessedCrimes(pedCount, playerPos, lp.activeZones, nowMs, nowMs64,
                                        copIncidentLockUntilMs, totalMeleeBlueCircles);
        }

        MaintainScannerAudio(nowMs64, anyLawZone);

        bool shooterFixActive = g_cfg.fixBlueCircleShooters &&
                                (!g_cfg.onlyInBlueCircle || blueActive);

        // Mark alive flags for existing threats & engaged cops
        for (int i = 0; i < g_threatCount; ++i) g_threats[i].aliveThisFrame = false;
        for (int i = 0; i < g_engagedCount; ++i) g_engaged[i].aliveThisFrame = false;

        for (int i = 0; i < pedCount; ++i) {
            PedSnapshot& p = g_peds[i];
            if (p.isCop) {
                if (CopEngageState* ce = FindEngagedCop(p.handle)) {
                    ce->aliveThisFrame = true;
                    ce->copRef = p.ref;
                }
            } else {
                if (ThreatState* t = FindThreat(p.handle)) {
                    t->aliveThisFrame = true;
                    t->ref = p.ref;
                    t->pos = p.pos;
                }
            }
        }

        // Strip shooter threats cleanly if BlueSearchCircle / shooter fix ended
        if (!shooterFixActive) {
            for (int i = g_threatCount - 1; i >= 0; --i) {
                g_threats[i].flags &= static_cast<uint8_t>(~THREAT_SHOOTER);
                if (g_threats[i].flags == THREAT_NONE) {
                    LogMsg("[THREAT] Cleared handle=0x%X (shooter fix scope ended)",
                           g_threats[i].handle);
                    RemoveThreatAt(i);
                }
            }
        }

        // Fast idle path when shooter fix is inactive and no engaged shooter/cop exists
        if (!shooterFixActive && g_threatCount == 0 && g_engagedCount == 0) {
            if (g_cfg.debugLog && (nowMs - lastLogMs >= 5000)) {
                lastLogMs = nowMs;
                LogMsg("[IDLE] blue=0 activeZones=%d wl=%d peds=%d cops=%d lawOrd=%d meleeWatch=%d meleeBC=%u copBCWatch=%d copBC=%u hookAll=%llu",
                       lp.activeZones, playerWL, pedCount, copCount, lawOrderCops,
                       meleeFixActive ? 1 : 0, totalMeleeBlueCircles,
                       g_cfg.copAttackNpcBlueCircle ? 1 : 0,
                       totalCopBlueCircles,
                       static_cast<unsigned long long>(g_hookTotalTicks.load(std::memory_order_relaxed)));
            }
            LARGE_INTEGER qpcTickEnd{};
            QueryPerformanceCounter(&qpcTickEnd);
            if (s_qpcFreq.QuadPart > 0) {
                const double invMs   = 1000.0 / static_cast<double>(s_qpcFreq.QuadPart);
                const double totalMs = static_cast<double>(qpcTickEnd.QuadPart - qpcTickStart.QuadPart) * invMs;
                if (totalMs >= 15.0) {
                    const double scanMs = static_cast<double>(qpcAfterScan.QuadPart - qpcTickStart.QuadPart) * invMs;
                    const double postMs = static_cast<double>(qpcTickEnd.QuadPart - qpcAfterScan.QuadPart) * invMs;
                    LogMsg("[SLOW-TICK] total=%.1fms (scan=%.1f post=%.1f) peds=%d cops=%d idle=1", totalMs, scanMs, postMs, pedCount, copCount);
                }
            }
            if (anyCopInCombatForF3) {
                // Cop is actively in combat right now — poll at activeTickMs (damage record persists until cleared)
                const bool stayHot = blueActive || (g_threatCount > 0) || (g_engagedCount > 0) || anyCopInCombatForF3;
        vh_scriptWait(stayHot ? static_cast<DWORD>(g_cfg.activeTickMs) : 150u);
            } else {
                vh_scriptWait(150);
            }
            continue;
        }

        EnsureHostileGroups();

        // 1. Detect new / ongoing gunfire threats ONLY (melee-on-player handled non-lethally via Fix 2 above)
        for (int i = 0; i < pedCount; ++i) {
            PedSnapshot& p = g_peds[i];
            if (p.isCop) continue;
            if (ArrestCoord::IsSuspectOwned(p.handle, nowMs64)) continue;

            // Only an actual shot (or an already-known shooter still in armed combat)
            // creates/keeps a SHOOTER threat; non-shooting armed NPCs are left to ArrestNPC.
            ThreatState* existing = FindThreat(p.handle);
            const bool recentShooter = existing &&
                (nowMs - existing->lastThreatMs) <= static_cast<DWORD>(g_cfg.threatMemoryMs);
            uint8_t detectedFlags = THREAT_NONE;
            if (shooterFixActive && (p.isShooting || (recentShooter && p.isArmedCombat))) {
                detectedFlags |= THREAT_SHOOTER;
            }

            if (existing) {
                if (detectedFlags != THREAT_NONE) {
                    existing->flags |= detectedFlags;
                    if (p.isShooting) {
                        existing->lastThreatMs = nowMs;
                        totalShotsDetected++;
                    } else if (p.isArmedCombat) {
                        DWORD halfMem = static_cast<DWORD>(g_cfg.threatMemoryMs / 2);
                        if (nowMs - existing->lastThreatMs > halfMem) {
                            existing->lastThreatMs = nowMs - halfMem;
                        }
                    }
                }
            } else if (detectedFlags != THREAT_NONE && g_threatCount < MAX_THREATS) {
                uint32_t origGroup = CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, p.ref);
                if (origGroup == HASH_REL_COP) continue;

                int bucket = static_cast<int>((origGroup ^ (origGroup >> 16)) % NUM_HOSTILE_GROUPS);
                uint32_t targetGroup = g_hostileGroups[bucket];

                ThreatState& t = g_threats[g_threatCount++];
                t.handle             = p.handle;
                t.ref                = p.ref;
                t.pos                = p.pos;
                t.lastThreatMs       = nowMs;
                t.origRelGroup       = origGroup;
                t.generation         = g_nextThreatGen++;
                t.flags              = detectedFlags;
                t.relGroupOverridden = false;
                t.aliveThisFrame     = true;

                // Minimal threat flags: prevent arrest hesitation & clear CanAttackPed flag 50
                Native_SetCanLawArrest(p.ref, false);
                Native_SetConfigFlag(p.ref, 50, false);
                if (!IsOneOfHostileGroups(origGroup)) {
                    Native_SetPedRelGroup(p.ref, targetGroup);
                    t.relGroupOverridden = true;
                }

                totalShotsDetected++;
                LogMsg("[SHOOTER] Detected NPC shooter handle=0x%X gen=%u reason=%s pos=(%.1f,%.1f,%.1f) "
                       "origRel=0x%08X -> hostileRel=0x%08X",
                       p.handle, t.generation, p.isShooting ? "SHOOTING" : "ARMED_COMBAT",
                       p.pos.x, p.pos.y, p.pos.z, origGroup, targetGroup);
            }
        }

        // 2. Expire dead, missing, ArrestNPC-owned, or timed-out threats
        for (int i = g_threatCount - 1; i >= 0; --i) {
            ThreatState& t = g_threats[i];
            DWORD memMs = ThreatMemoryMs(t);
            bool ownedByArrest = ArrestCoord::IsSuspectOwned(t.handle, nowMs64);
            bool expired = !t.aliveThisFrame || ownedByArrest || (nowMs - t.lastThreatMs > memMs);
            if (expired) {
                if (ownedByArrest) {
                    lastArrestRemovalMs = nowMs;
                }
                LogMsg("[THREAT] Removed handle=0x%X flags=0x%X (reason=%s alive=%d ageMs=%lu)",
                       t.handle, static_cast<unsigned>(t.flags),
                       ownedByArrest ? "arrested_by_ArrestNPC" : (!t.aliveThisFrame ? "gone" : "timeout"),
                       t.aliveThisFrame ? 1 : 0,
                       static_cast<unsigned long>(nowMs - t.lastThreatMs));
                RemoveThreatAt(i);
            }
        }

        // 3. Reconcile engaged cops (disengage when NO threat remains or cop owned by ArrestNPC)
        for (int i = g_engagedCount - 1; i >= 0; --i) {
            CopEngageState& ce = g_engaged[i];
            if (!ce.aliveThisFrame) {
                DisengageCopAt(i);
                continue;
            }
            if (ArrestCoord::IsCopOwned(ce.copHandle, nowMs64)) {
                LogMsg("[COP] Disengaging cop=0x%X -> handed off to ArrestNPC", ce.copHandle);
                DisengageCopAt(i);
                continue;
            }
            const PedSnapshot* copSnap = nullptr;
            for (int k = 0; k < pedCount; ++k) {
                if (g_peds[k].handle == ce.copHandle) {
                    copSnap = &g_peds[k];
                    break;
                }
            }
            if (!copSnap) {
                DisengageCopAt(i);
                continue;
            }

            ThreatState* closestInDisengage = nullptr;
            float bestD2 = 1e30f;
            for (int s = 0; s < g_threatCount; ++s) {
                float disR = ThreatDisengageRadius(g_threats[s]);
                float d2 = DistSq(copSnap->pos, g_threats[s].pos);
                if (d2 < disR * disR && d2 < bestD2) {
                    bestD2 = d2;
                    closestInDisengage = &g_threats[s];
                }
            }

            if (!closestInDisengage) {
                bool clearForArrest = (lastArrestRemovalMs != 0 && (nowMs - lastArrestRemovalMs) <= 2000u);
                LogMsg("[COP] Disengaging cop=0x%X -> returning to native patrol/search (clear=%d)",
                       ce.copHandle, clearForArrest ? 1 : 0);
                DisengageCopAt(i, clearForArrest);
                continue;
            }

            // In combat_mode=1 (single-target fallback), ONLY retarget if current target died/left
            if (g_cfg.combatMode == 1) {
                ThreatState* curTgt = FindThreat(ce.targetHandle);
                bool curValid = false;
                if (curTgt) {
                    float curDisR = ThreatDisengageRadius(*curTgt);
                    curValid = DistSq(copSnap->pos, curTgt->pos) <= curDisR * curDisR;
                }
                if (!curValid) {
                    ce.targetHandle   = closestInDisengage->handle;
                    ce.taskIssuedOnce = false;
                    ce.reissueCount   = 0;
                }
            }
        }

        // 4. Engage nearby cops — ZERO target ping-pong, native AI drives multi-target combat
        if (g_threatCount > 0) {
            for (int i = 0; i < pedCount; ++i) {
                PedSnapshot& cop = g_peds[i];
                if (!cop.isCop) continue;
                if (ArrestCoord::IsCopOwned(cop.handle, nowMs64)) continue;

                ThreatState* nearest = nullptr;
                float nearestD2 = 1e30f;
                float maxDisengageRForCop = g_cfg.meleeDisengageRadius;
                for (int s = 0; s < g_threatCount; ++s) {
                    float reactR = ThreatReactRadius(g_threats[s]);
                    float disR   = ThreatDisengageRadius(g_threats[s]);
                    float d2 = DistSq(cop.pos, g_threats[s].pos);
                    if (d2 < reactR * reactR && d2 < nearestD2) {
                        nearestD2 = d2;
                        nearest = &g_threats[s];
                    }
                    if (d2 < disR * disR && disR > maxDisengageRForCop) {
                        maxDisengageRForCop = disR;
                    }
                }
                if (!nearest) continue;

                CopEngageState* ce = FindEngagedCop(cop.handle);
                if (!ce) {
                    if (g_engagedCount >= g_cfg.maxEngagedCops) continue;
                    ce = &g_engaged[g_engagedCount++];
                    ce->copHandle         = cop.handle;
                    ce->copRef            = cop.ref;
                    ce->targetHandle      = nearest->handle;
                    ce->lastCommandMs     = 0;
                    ce->lastRegisteredGen = 0;
                    ce->reissueCount      = 0;
                    ce->configured        = false;
                    ce->taskIssuedOnce    = false;
                    ce->aliveThisFrame    = true;

                    SetHandleSuppressed(cop.handle, true);
                    LogMsg("[COP] Engaging cop=0x%X (lawState=%d) -> threat=0x%X(flags=0x%X) dist=%.1fm (mode=%d)",
                           cop.handle, cop.lawOrderState, nearest->handle,
                           static_cast<unsigned>(nearest->flags), sqrtf(nearestD2), g_cfg.combatMode);
                }

                // Minimal one-time setup — no CLEAR_PED_TASKS, no extra attribute spam
                if (!ce->configured) {
                    Native_SetDecisionMakerToDefault(cop.ref);
                    if (g_cfg.overrideCombatInfo) {
                        Native_SetCombatInfo(cop.ref, HASH_CI_AGGRESSIVE);
                    }
                    Native_SetConfigFlag(cop.ref, 50, false);
                    Native_SetCombatAttribute(cop.ref, 88, false); // Clear CanAttackPed 0x58 gate
                    Native_SetKeepTask(cop.ref, true);
                    ce->configured = true;
                }

                // Register each newly detected nearby threat ONCE (non-disruptive awareness update)
                uint32_t maxGenSeen = ce->lastRegisteredGen;
                for (int s = 0; s < g_threatCount; ++s) {
                    float disR = ThreatDisengageRadius(g_threats[s]);
                    if (g_threats[s].generation > ce->lastRegisteredGen &&
                        DistSq(cop.pos, g_threats[s].pos) <= disR * disR) {
                        Native_RegisterTarget(cop.ref, g_threats[s].ref, true);
                        if (g_threats[s].generation > maxGenSeen) {
                            maxGenSeen = g_threats[s].generation;
                        }
                    }
                }
                ce->lastRegisteredGen = maxGenSeen;

                // Never interrupt a cop who is ALREADY running CTaskCombat (0x192) or script combat!
                bool combatActive = CallBoolEI(N_GET_IS_TASK_ACTIVE, cop.ref, TASK_ID_COMBAT) ||
                                    CallBoolEE(N_IS_PED_IN_COMBAT, cop.ref, EntityRef{0, 0});
                if (!combatActive) {
                    int scriptStatus = Native_GetScriptTaskStatus(cop.ref, HASH_SCRIPT_COMBAT);
                    combatActive = (scriptStatus == 0 || scriptStatus == 1);
                }
                if (combatActive) {
                    ce->reissueCount = 0; // Running cleanly under native AI
                    continue;
                }

                // Exponential backoff (2s -> 4s -> 8s -> 15s), max 4 retries for blocked/busy cops
                bool needIssue = false;
                if (!ce->taskIssuedOnce) {
                    needIssue = true;
                } else if (ce->reissueCount < 4) {
                    DWORD shift = static_cast<DWORD>(ce->reissueCount < 3 ? ce->reissueCount : 3);
                    DWORD backoffMs = static_cast<DWORD>(g_cfg.reissueCooldownMs) << shift;
                    if (backoffMs > 15000u) backoffMs = 15000u;
                    if (nowMs - ce->lastCommandMs >= backoffMs) {
                        needIssue = true;
                        ce->reissueCount++;
                    }
                }

                if (needIssue) {
                    if (g_cfg.combatMode == 0) {
                        // Native multi-target combat: AI autonomously picks/switches targets without jitter
                        Native_TaskCombatHatedTargets(cop.ref, maxDisengageRForCop);
                    } else {
                        ThreatState* tgt = FindThreat(ce->targetHandle);
                        if (!tgt) tgt = nearest;
                        ce->targetHandle = tgt->handle;
                        Native_TaskCombatPed(cop.ref, tgt->ref, 0u, 16, 0xFFFFFFFFu, 0);
                    }
                    ce->taskIssuedOnce = true;
                    ce->lastCommandMs  = nowMs;
                    totalTasksIssued++;
                }
            }
        }

        // 5. Periodic diagnostic telemetry
        if (g_cfg.debugLog && (nowMs - lastLogMs >= static_cast<DWORD>(g_cfg.logIntervalMs))) {
            lastLogMs = nowMs;
            int activeCombat = 0;
            int st0 = 0, st1 = 0, st7 = 0;
            int shooterThreats = 0;
            for (int s = 0; s < g_threatCount; ++s) {
                if (g_threats[s].flags & THREAT_SHOOTER) shooterThreats++;
            }
            for (int i = 0; i < g_engagedCount; ++i) {
                if (!g_engaged[i].aliveThisFrame) continue;
                if (CallBoolEI(N_GET_IS_TASK_ACTIVE, g_engaged[i].copRef, TASK_ID_COMBAT)) activeCombat++;
                if (CallBoolE(N_IS_PED_WEAPON_READY_TO_SHOOT, g_engaged[i].copRef)) copReadyCount++;
                int st = Native_GetScriptTaskStatus(g_engaged[i].copRef, HASH_SCRIPT_COMBAT);
                if (st == 0) st0++;
                else if (st == 1) st1++;
                else st7++;
            }
            LogMsg("[STAT] blue=%d zones=%d wl=%d peds=%d cops=%d(law=%d) "
                   "threats=%d(sht=%d) engaged=%d inCombat192=%d st(0=%d,1=%d,7=%d) rdy=%d copSht=%d "
                   "shots=%u meleeBC=%u tasks=%u copBC=%u hookSup=%llu/%llu",
                   blueActive ? 1 : 0, lp.activeZones, playerWL, pedCount, copCount, lawOrderCops,
                   g_threatCount, shooterThreats, g_engagedCount, activeCombat, st0, st1, st7,
                   copReadyCount, copShootingCount, totalShotsDetected, totalMeleeBlueCircles, totalTasksIssued,
                   totalCopBlueCircles,
                   static_cast<unsigned long long>(g_hookSuppressedTicks.load(std::memory_order_relaxed)),
                   static_cast<unsigned long long>(g_hookTotalTicks.load(std::memory_order_relaxed)));
        }

        LARGE_INTEGER qpcTickEnd{};
        QueryPerformanceCounter(&qpcTickEnd);
        if (s_qpcFreq.QuadPart > 0) {
            const double invMs   = 1000.0 / static_cast<double>(s_qpcFreq.QuadPart);
            const double totalMs = static_cast<double>(qpcTickEnd.QuadPart - qpcTickStart.QuadPart) * invMs;
            if (totalMs >= 15.0) {
                const double scanMs = static_cast<double>(qpcAfterScan.QuadPart - qpcTickStart.QuadPart) * invMs;
                const double postMs = static_cast<double>(qpcTickEnd.QuadPart - qpcAfterScan.QuadPart) * invMs;
                LogMsg("[SLOW-TICK] total=%.1fms (scan=%.1f post=%.1f) peds=%d cops=%d idle=0", totalMs, scanMs, postMs, pedCount, copCount);
            }
        }
        const bool stayHot = blueActive || (g_threatCount > 0) || (g_engagedCount > 0) || anyCopInCombatForF3;
        vh_scriptWait(stayHot ? static_cast<DWORD>(g_cfg.activeTickMs) : 150u);
    }

    g_scanner.Shutdown(false);
    ArrestCoord::Shutdown(false);
    ResetAllState();
    LogMsg("ScriptMain exiting cleanly");
}

// ============================================================================
// Initialization & DLL Entry Point
// ============================================================================
static bool BindViceHook() {
    HMODULE hVH = GetModuleHandleA("ViceHook.dll");
    if (!hVH) hVH = LoadLibraryA("ViceHook.dll");
    if (!hVH) {
        LogMsg("ERROR: ViceHook.dll not found");
        return false;
    }

    auto resolve = [&](const char* name) -> void* {
        return reinterpret_cast<void*>(GetProcAddress(hVH, name));
    };

    vh_scriptRegister   = reinterpret_cast<FnScriptRegister>(resolve("scriptRegister"));
    vh_scriptUnregister = reinterpret_cast<FnScriptUnregister>(resolve("scriptUnregister"));
    vh_scriptWait       = reinterpret_cast<FnScriptWait>(resolve("scriptWait"));
    vh_nativeInit       = reinterpret_cast<FnNativeInit>(resolve("nativeInit"));
    vh_nativePush64     = reinterpret_cast<FnNativePush64>(resolve("nativePush64"));
    vh_nativeCall       = reinterpret_cast<FnNativeCall>(resolve("nativeCall"));
    vh_nativeExists     = reinterpret_cast<FnNativeExists>(resolve("nativeExists"));
    vh_getGameBase      = reinterpret_cast<FnGetGameBase>(resolve("getGameBase"));

    if (!vh_scriptRegister || !vh_scriptUnregister || !vh_scriptWait ||
        !vh_nativeInit || !vh_nativePush64 || !vh_nativeCall || !vh_getGameBase) {
        LogMsg("ERROR: Missing required ViceHook.dll exports");
        return false;
    }

    g_gameBase = vh_getGameBase();
    if (!g_gameBase) {
        g_gameBase = reinterpret_cast<uintptr_t>(GetModuleHandleA(nullptr));
    }

    g_buildVerified = VerifyGameBuild(g_gameBase);
    if (g_buildVerified) {
        g_fnResolve        = reinterpret_cast<FnResolveEntity>(g_gameBase + RVA_RESOLVE_ENTITY);
        g_fnBuildRef       = reinterpret_cast<FnBuildEntityRef>(g_gameBase + RVA_BUILD_ENTITY_REF);
        g_fnConvertPos     = reinterpret_cast<FnConvertPos>(g_gameBase + RVA_CONVERT_POS);
        g_fnGetLawComp     = reinterpret_cast<FnGetPedLawComp>(g_gameBase + RVA_GET_PED_LAW_COMP);
        g_fnIsPedACop      = reinterpret_cast<FnIsPedACop>(g_gameBase + RVA_IS_PED_A_COP);
        g_fnIsLocalPlayer  = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_IS_LOCAL_PLAYER);
        g_fnIsPlayerCompanion = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_IS_PLAYER_COMPANION);
        g_fnHasC4A         = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_HAS_PED_C4A);
        g_fnGetC4A         = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_C4A);
        g_fnHasC40         = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_HAS_PED_C40);
        g_fnAttachC4A      = reinterpret_cast<FnAttachPedComp>(g_gameBase + RVA_ATTACH_PED_C4A);
        g_fnAttachC40      = reinterpret_cast<FnAttachPedComp>(g_gameBase + RVA_ATTACH_PED_C40);
        g_fnThreshold      = reinterpret_cast<FnWantedThreshold>(g_gameBase + RVA_WANTED_THRESHOLD);
        g_fnCrimeDescHash  = reinterpret_cast<FnResolveCrimeHash>(g_gameBase + RVA_CRIME_DESC_HASH);
        g_fnReportInit     = reinterpret_cast<FnCrimeReportInit>(g_gameBase + RVA_CRIME_REPORT_INIT);
        g_fnReportSetup    = reinterpret_cast<FnCrimeReportSetup>(g_gameBase + RVA_CRIME_REPORT_SETUP);
        g_fnCapturePedDesc = reinterpret_cast<FnCapturePedDesc>(g_gameBase + RVA_CAPTURE_PED_DESC);
        g_fnCaptureVehDesc = reinterpret_cast<FnCaptureVehDesc>(g_gameBase + RVA_CAPTURE_VEH_DESC);
        g_fnReportFin      = reinterpret_cast<FnCrimeReportFin>(g_gameBase + RVA_CRIME_REPORT_FIN);
        g_fnReportCrime    = reinterpret_cast<FnLawReportCrime>(g_gameBase + RVA_LAW_REPORT_CRIME);
        g_fnGetLawOrder    = reinterpret_cast<FnGetPedLawOrder>(g_gameBase + RVA_GET_PED_LAW_ORDER);
        g_fnGetLawSquad    = reinterpret_cast<FnGetLawSquad>(g_gameBase + RVA_GET_LAW_SQUAD);
        g_fnGetIncident    = reinterpret_cast<FnGetLawIncident>(g_gameBase + RVA_GET_LAW_INCIDENT);
        g_scanner.Init(g_gameBase);
    } else {
        LogMsg("WARNING: Game PE timestamp mismatch — engine memory access & hook disabled");
    }
    return true;
}

BOOL APIENTRY DllMain(HMODULE hModule, DWORD ul_reason_for_call, LPVOID /*lpReserved*/) {
    switch (ul_reason_for_call) {
    case DLL_PROCESS_ATTACH:
        DisableThreadLibraryCalls(hModule);
        g_hModule = hModule;
        ClearAllSuppressed();
        InitPathsAndLog();
        LogMsg("=== PoliceAiFix v2.9.1 loaded (formerly BlueCirclePoliceFix) ===");
        LogMsg("INI: %s | LOG: %s", g_iniPath, g_logPath);
        if (BindViceHook()) {
            InstallLawOrderHook();
            vh_scriptRegister(hModule, ScriptMain);
            LogMsg("Registered script fiber with ViceHook successfully");
        }
        break;

    case DLL_PROCESS_DETACH:
        g_shutdown.store(true, std::memory_order_release);
        g_scanner.Shutdown(false);
        PeoSettingsCoord::Shutdown();
        if (vh_scriptUnregister) {
            vh_scriptUnregister(hModule);
        }
        RemoveLawOrderHook();
        if (g_logFile) {
            LogMsg("=== PoliceAiFix v2.9.1 unloaded ===");
            fclose(g_logFile);
            g_logFile = nullptr;
        }
        break;
    }
    return TRUE;
}
