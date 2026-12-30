// ============================================================================
// NpcCrimeReport.cpp — External ViceHook ASI Mod for GTA VI v1.0.2.1 (PE 1794606036)
//
// Layer 1 (Surgical 5-byte call redirects + EnqueuePedThreat inline hook):
//   - RVA 0x01DC6170: IsLocalPlayer -> HasPedWantedComp (C4A) for witness feed.
//   - RVAs 0x04EF4FB4, 0x04EF3BA1, 0x00080D72, 0x00080E40, 0x00080F5E, 0x00080909:
//     police visual recognition & cop-sight counter redirects via companion-safe stub.
//   - RVA 0x02DC4FA0: EnqueuePedThreat hook clamps 1-star unarmed NPCs to non-lethal.
//
// Layer 2 (ViceHook ScriptMain Fiber):
//   - Scans PedPool for witnessed non-player, non-cop, non-script NPC crimes,
//     attaches ECS C4A/C40 within pool headroom, submits fallback CCrimeReport /
//     LAW::REPORT_CRIME, renders dynamic dual-ring + star wanted map blips, and
//     suspends cleanly during missions/cutscenes/protagonist swaps (MissionGuard).
// ============================================================================

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <cmath>
#include <atomic>
#include <vise.h>
#include <vise/game_ui.hpp>
#include "../common/BlueCircleScanner.h"
#include "../common/NpcWantedReport.h"
#include "../common/MissionGuard.h"
#include "../common/GameLanguage.h"
#include "../common/EntityScriptGuard.h"
#include "../common/PeoSettingsCoord.h"

// ============================================================================
// ViceHook ABI (dynamically resolved from ViceHook.dll)
// ============================================================================
namespace vh {
    using ScriptMainFn     = void (*)();
    using ScriptRegisterFn = void (*)(HMODULE, ScriptMainFn);
    using ScriptUnregFn    = void (*)(HMODULE);
    using ScriptWaitFn     = void (*)(DWORD);
    using NativeInitFn     = void (*)(uint64_t);
    using NativePush64Fn   = void (*)(uint64_t);
    using NativeCallFn     = uint64_t* (*)();
    using NativeExistsFn   = int (*)(uint64_t);
    using GetGameBaseFn    = uintptr_t (*)();
    using HudNoticeFn      = uint32_t (*)(int type, const char* text, float seconds);

    static ScriptRegisterFn scriptRegister   = nullptr;
    static ScriptUnregFn    scriptUnregister = nullptr;
    static ScriptWaitFn     scriptWait       = nullptr;
    static NativeInitFn     nativeInit       = nullptr;
    static NativePush64Fn   nativePush64     = nullptr;
    static NativeCallFn     nativeCall       = nullptr;
    static NativeExistsFn   nativeExists     = nullptr;
    static GetGameBaseFn    getGameBase      = nullptr;
    static HudNoticeFn      hudNotice        = nullptr;

    static bool Init() {
        HMODULE h = GetModuleHandleA("ViceHook.dll");
        if (!h) return false;
        scriptRegister   = reinterpret_cast<ScriptRegisterFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptRegister")));
        scriptUnregister = reinterpret_cast<ScriptUnregFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptUnregister")));
        scriptWait       = reinterpret_cast<ScriptWaitFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptWait")));
        nativeInit       = reinterpret_cast<NativeInitFn>(reinterpret_cast<void*>(GetProcAddress(h, "nativeInit")));
        nativePush64     = reinterpret_cast<NativePush64Fn>(reinterpret_cast<void*>(GetProcAddress(h, "nativePush64")));
        nativeCall       = reinterpret_cast<NativeCallFn>(reinterpret_cast<void*>(GetProcAddress(h, "nativeCall")));
        nativeExists     = reinterpret_cast<NativeExistsFn>(reinterpret_cast<void*>(GetProcAddress(h, "nativeExists")));
        getGameBase      = reinterpret_cast<GetGameBaseFn>(reinterpret_cast<void*>(GetProcAddress(h, "getGameBase")));
        hudNotice        = reinterpret_cast<HudNoticeFn>(reinterpret_cast<void*>(GetProcAddress(h, "hudNotice")));
        return scriptRegister && scriptUnregister && scriptWait && nativeInit && nativePush64 && nativeCall && getGameBase;
    }
}

// ============================================================================
// Engine RVAs & Constants (GTA VI Xbox v1.0.2.1 — PE TimeDateStamp 1794606036)
// ============================================================================
static constexpr uint32_t EXPECTED_PE_TIMESTAMP = 1794606036u;

static constexpr uintptr_t RVA_PED_POOL              = 0x0ABB6918;
static constexpr uintptr_t RVA_LAW_INCIDENT_POOL     = 0x0A02CEB8; // CLawIncident pool (stride 0xB2C0, active iff [zone+0x2B58]==1)
static constexpr uintptr_t RVA_C4A_POOL              = 0x099AB248; // CPedWantedComponent ECS pool
static constexpr uintptr_t RVA_PED_ECS_MGR           = 0x0AB56E30; // g_PedECSManager
static constexpr uintptr_t RVA_RESOLVE_ENTITY        = 0x0526E340; // uintptr_t(EntityRef*)
static constexpr uintptr_t RVA_BUILD_ENTITY_REF      = 0x0512AEA0;
static constexpr uintptr_t RVA_GET_PED_LAW_COMP      = 0x04E59150; // void*(uint32_t pedHandle)
static constexpr uintptr_t RVA_GET_PED_LAW_ORDER     = 0x04EF6310; // void*(uint32_t pedHandle)
static constexpr uintptr_t RVA_GET_LAW_SQUAD         = 0x04FCE000; // void*(uint32_t squadId)
static constexpr uintptr_t RVA_GET_LAW_INCIDENT      = 0x00F371E0; // void*(uint32_t incidentId)
static constexpr uintptr_t RVA_IS_PED_A_COP          = 0x04EF62D0; // bool(void* lawComp, uint8_t)
static constexpr uintptr_t RVA_IS_LOCAL_PLAYER       = 0x04DA28F0; // bool(uint32_t pedHandle)
static constexpr uintptr_t RVA_IS_PLAYER_COMPANION   = 0x05226D60; // bool(uint32_t pedHandle)
static constexpr uintptr_t RVA_HAS_PED_C4A           = 0x04FD55E0; // bool(uint32_t pedHandle)
static constexpr uintptr_t RVA_GET_PED_C4A           = 0x00D01E10; // void*(uint32_t pedHandle)
static constexpr uintptr_t RVA_GET_PED_TARGETTING    = 0x04F20050; // void*(uint32_t pedRawSlot)
static constexpr uintptr_t RVA_FIND_TARGET_ENTRY     = 0x04FFA120; // void*(void* targetting, void* targetPedObj)
static constexpr uintptr_t RVA_HAS_PED_C40           = 0x050EA240; // bool(uint32_t pedHandle)
static constexpr uintptr_t RVA_ATTACH_PED_C4A        = 0x05D0E400; // void*(void* ecsMgr, void* pedObj)
static constexpr uintptr_t RVA_ATTACH_PED_C40        = 0x05DC3530; // void*(void* ecsMgr, void* pedObj)

// Direct CCrimeReport builder (PoliceAiFix's method, shared via common/NpcWantedReport.h)
static constexpr uintptr_t RVA_WANTED_THRESHOLD       = 0x009B1520; // int(int stars)
static constexpr uintptr_t RVA_CRIME_DESC_HASH       = 0x00886630;
static constexpr uintptr_t RVA_CRIME_REPORT_INIT     = 0x05834D60;
static constexpr uintptr_t RVA_CRIME_REPORT_SETUP    = 0x05750F80;
static constexpr uintptr_t RVA_CAPTURE_PED_DESC      = 0x04FD5630;
static constexpr uintptr_t RVA_CAPTURE_VEH_DESC      = 0x05BB3250;
static constexpr uintptr_t RVA_CRIME_REPORT_FIN      = 0x05CB85F0;
static constexpr uintptr_t RVA_LAW_REPORT_CRIME      = 0x01DD72B0;
static constexpr uintptr_t RVA_REPORT_PED_THREAT     = 0x0156DCF0; // uint64_t(void* suspectPed, int reqState, uint8_t isCop, void* witnessPed, uint8_t forceNoClamp)
static constexpr uintptr_t RVA_ENQUEUE_PED_THREAT    = 0x02DC4FA0; // void(void* suspectPed, void* witnessPed, int reqState, uint8_t isCop)
static constexpr uint8_t EXPECTED_ENQUEUE_PROLOGUE[15] = {
    0x41, 0x57,             // push r15
    0x41, 0x56,             // push r14
    0x56,                   // push rsi
    0x57,                   // push rdi
    0x55,                   // push rbp
    0x53,                   // push rbx
    0x48, 0x83, 0xEC, 0x28, // sub  rsp, 0x28
    0x49, 0x89, 0xCE        // mov  r14, rcx
};

// Patch site inside 0x01DC6140 (OnGlobalEventWitnessFeed):
//   141dc616e: 89 f1                mov  ecx, esi
//   141dc6170: e8 7b c7 fd 02       call 0x144da28f0   (IsLocalPlayer)
//   141dc6175: 84 c0                test al, al
//   141dc6177: 0f 84 db 08 00 00    je   0x141dc6a58
static constexpr uintptr_t RVA_WITNESS_FEED_CONTEXT  = 0x01DC616E;
static constexpr uintptr_t RVA_WITNESS_FEED_CALLSITE = 0x01DC6170;
static constexpr uint8_t EXPECTED_WITNESS_CONTEXT[15] = {
    0x89, 0xF1,
    0xE8, 0x7B, 0xC7, 0xFD, 0x02,
    0x84, 0xC0,
    0x0F, 0x84, 0xDB, 0x08, 0x00, 0x00
};

// Fix #1: Police visual recognition redirects (all redirect IsPlayer -> HasPedWantedComp C4A,
// identical `bool(uint32_t)` ABI; innocent NPCs without C4A stay 0 and unaffected).
//   Patch A — CEventTargetSpotted (0x26F) & cop focus gate (0x144EF4EF0):
//     144ef4fac: 8b 9f 9c 00 00 00    mov  ebx, [rdi+0x9c]
//     144ef4fb2: 89 d9                mov  ecx, ebx
//     144ef4fb4: e8 37 e9 f2 ff       call 0x144e238f0   (IsPlayerPed)
//     144ef4fb9: 84 c0                test al, al
//     144ef4fbb: 75 17                jne  0x144ef4fd4
static constexpr uintptr_t RVA_IS_PLAYER_PED           = 0x04E238F0;
static constexpr uintptr_t RVA_RECOG_EVENT_CONTEXT     = 0x04EF4FAC;
static constexpr uintptr_t RVA_RECOG_EVENT_CALLSITE    = 0x04EF4FB4;
static constexpr uint8_t EXPECTED_RECOG_EVENT_CONTEXT[17] = {
    0x8B, 0x9F, 0x9C, 0x00, 0x00, 0x00,
    0x89, 0xD9,
    0xE8, 0x37, 0xE9, 0xF2, 0xFF,
    0x84, 0xC0,
    0x75, 0x17
};

//   Patch B — UpdateTargetEntry cop-sight counter [C4A + 0xCCC8] (0x144EF3720):
//     144ef3b9a: 41 8b 8e 9c 00 00 00 mov  ecx, [r14+0x9c]
//     144ef3ba1: e8 4a ed ea ff       call 0x144da28f0   (IsLocalPlayer)
//     144ef3ba6: 84 c0                test al, al
//     144ef3ba8: 0f 85 a2 00 00 00    jne  0x144ef3c50
static constexpr uintptr_t RVA_RECOG_SIGHTCNT_CONTEXT  = 0x04EF3B9A;
static constexpr uintptr_t RVA_RECOG_SIGHTCNT_CALLSITE = 0x04EF3BA1;
static constexpr uint8_t EXPECTED_RECOG_SIGHTCNT_CONTEXT[20] = {
    0x41, 0x8B, 0x8E, 0x9C, 0x00, 0x00, 0x00,
    0xE8, 0x4A, 0xED, 0xEA, 0xFF,
    0x84, 0xC0,
    0x0F, 0x85, 0xA2, 0x00, 0x00, 0x00
};

//   Patch C — Phase-2 awareness target-visibility gate (0x140080D50):
//     140080d67: 8b b8 9c 00 00 00    mov  edi, [rax+0x9c]
//     140080d6d: 48 89 c6             mov  rsi, rax
//     140080d70: 89 f9                mov  ecx, edi
//     140080d72: e8 79 2b da 04       call 0x144e238f0   (IsPlayerPed)
//     140080d77: 84 c0                test al, al
static constexpr uintptr_t RVA_RECOG_PHASE2_CONTEXT    = 0x00080D67;
static constexpr uintptr_t RVA_RECOG_PHASE2_CALLSITE   = 0x00080D72;
static constexpr uint8_t EXPECTED_RECOG_PHASE2_CONTEXT[18] = {
    0x8B, 0xB8, 0x9C, 0x00, 0x00, 0x00,
    0x48, 0x89, 0xC6,
    0x89, 0xF9,
    0xE8, 0x79, 0x2B, 0xDA, 0x04,
    0x84, 0xC0
};

//   Patch D — Phase-2 awareness on-foot suspect gate (0x140080B90 -> 0x140080DF0):
static constexpr uintptr_t RVA_RECOG_PHASE2_FOOT_CONTEXT  = 0x00080BA6;
static constexpr uintptr_t RVA_RECOG_PHASE2_FOOT_CALLSITE = 0x00080BAE;
static constexpr uint8_t EXPECTED_RECOG_PHASE2_FOOT_CONTEXT[17] = {
    0x8B, 0xB8, 0x9C, 0x00, 0x00, 0x00,
    0x89, 0xF9,
    0xE8, 0x3D, 0x2D, 0xDA, 0x04,
    0x84, 0xC0,
    0x75, 0x0B
};

//   Patch E — Phase-2 awareness distance/height gate (0x140080C20 -> 0x140083CE0):
static constexpr uintptr_t RVA_RECOG_PHASE2_DIST_CONTEXT  = 0x00080C37;
static constexpr uintptr_t RVA_RECOG_PHASE2_DIST_CALLSITE = 0x00080C42;
static constexpr uint8_t EXPECTED_RECOG_PHASE2_DIST_CONTEXT[20] = {
    0x8B, 0x98, 0x9C, 0x00, 0x00, 0x00,
    0x48, 0x89, 0xC7,
    0x89, 0xD9,
    0xE8, 0xA9, 0x2C, 0xDA, 0x04,
    0x84, 0xC0,
    0x75, 0x0B
};

//   Patch F — Phase-2 awareness vehicle suspect gate (0x140080EB0 -> 0x140086200):
static constexpr uintptr_t RVA_RECOG_PHASE2_VEH_CONTEXT   = 0x00080F19;
static constexpr uintptr_t RVA_RECOG_PHASE2_VEH_CALLSITE  = 0x00080F21;
static constexpr uint8_t EXPECTED_RECOG_PHASE2_VEH_CONTEXT[17] = {
    0x8B, 0xBB, 0x9C, 0x00, 0x00, 0x00,
    0x89, 0xF9,
    0xE8, 0xCA, 0x29, 0xDA, 0x04,
    0x84, 0xC0,
    0x75, 0x0B
};

// Plan 1: Unlock dynamic wanted radii (on foot / vehicle / aircraft) for NPC CLawIncidents.
// Both getters test [CLawIncident + 0xB26E] bit 0 (0x01) and force (0, 0, 0) lookup args (30/100..300)
// when set. NOPing the 2-byte `jne +0x37` (75 37 -> 90 90) preserves bit 0 for NPC cleanup/timeout/priority
// while letting both visual circles and real engine escape checks use the live WantedLevelTuning radii.
static constexpr uintptr_t RVA_NPC_INNER_RADIUS_CTX   = 0x00F4BC47ULL;
static constexpr uintptr_t RVA_NPC_INNER_RADIUS_PATCH = 0x00F4BC50ULL;
static constexpr uintptr_t RVA_NPC_OUTER_RADIUS_CTX   = 0x00C22EB7ULL;
static constexpr uintptr_t RVA_NPC_OUTER_RADIUS_PATCH = 0x00C22EC0ULL;
static constexpr uint8_t EXPECTED_NPC_RADIUS_GATE_CTX[11] = {
    0x8A, 0x99, 0x6E, 0xB2, 0x00, 0x00, // mov bl, [rcx+0xB26E]
    0xF6, 0xC3, 0x01,                   // test bl, 0x01
    0x75, 0x37                          // jne +0x37
};

// Verified GTA VI Task IDs
static constexpr int TASK_ID_COMBAT = 0x192;

// Verified GTA VI Native Hashes (build 1.0.2.1 — verified against native_ids.json & ViceHook SDK)
static constexpr uint64_t N_PLAYER_PED_ID                      = 0x6471F11FF69D8A77ULL;
static constexpr uint64_t N_SECONDARY_PLAYER_PED               = 0xDA47D31E9BE29968ULL;
static constexpr uint64_t N_DOES_ENTITY_EXIST                  = 0xD1F0E9882BD42914ULL;
static constexpr uint64_t N_GET_ENTITY_COORDS                  = 0x6C660BB25792A0F9ULL; // h,b->vec3 (2 qwords: xy, z0)
static constexpr uint64_t N_IS_PED_A_PLAYER                    = 0x73934974EDACB3CBULL;
static constexpr uint64_t N_ARE_BOTH_PEDS_IN_SAME_BUDDY_GROUP  = 0xAB7822DC01A10F2DULL;
static constexpr uint64_t N_IS_PED_A_COP                       = 0xCC532654BF7AE433ULL;
static constexpr uint64_t N_IS_PED_HUMAN                       = 0x566D8862467FF9E2ULL;
static constexpr uint64_t N_IS_PED_DEAD_OR_DYING               = 0x7736AFC7CCE82124ULL;
static constexpr uint64_t N_IS_PED_SHOOTING                    = 0x32F80E5ECB9E97D7ULL;
static constexpr uint64_t N_IS_PED_IN_COMBAT                   = 0x9959D871B7A60E03ULL;
static constexpr uint64_t N_IS_PED_IN_ANY_VEHICLE              = 0xE2DA35F466854298ULL;
static constexpr uint64_t N_IS_PED_IN_MELEE_COMBAT             = 0xE152AEA6B1DF64D3ULL;
static constexpr uint64_t N_GET_MELEE_TARGET_FOR_PED           = 0xED6802C6E75C1611ULL;
static constexpr uint64_t N_HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY  = 0xEEBC537984918413ULL;
static constexpr uint64_t N_CLEAR_ENTITY_LAST_DAMAGE_ENTITY    = 0xB23102F044E65382ULL;
static constexpr uint64_t N_GET_ENTITY_HEALTH                  = 0x158C3F087DC97878ULL;
static constexpr uint64_t N_GET_PED_MAX_HEALTH                 = 0x17CDB10CB8FF5BE9ULL;
static constexpr uint64_t N_IS_PED_JACKING                     = 0xE2049E25B51B006EULL;
static constexpr uint64_t N_IS_PED_ARMED                       = 0xF5C1568E3496F097ULL;
static constexpr uint64_t N_IS_PED_FLEEING                     = 0xC7E07B7D44331FF4ULL;
static constexpr uint64_t N_GET_PED_RELATIONSHIP_GROUP_HASH    = 0x9D26A0FB82422FB7ULL;
static constexpr uint64_t N_GET_PED_RELATIONSHIP_GROUP_DEF     = 0xE84E1C71BD022F0FULL;
static constexpr uint64_t N_GET_IS_TASK_ACTIVE                 = 0x3855BEAA4F89FCCEULL;
static constexpr uint64_t N_ARE_WITNESSES_ACTIVE               = 0xD7790B74961E7E88ULL;
static constexpr uint64_t N_IS_LAW_INCIDENT_ACTIVE             = 0xEA75345552BFE39CULL;
static constexpr uint64_t N_GET_PLAYER_WANTED_LEVEL            = 0xF6740262543ACD06ULL;
static constexpr uint64_t N_GET_WANTED_SCORE                   = 0xB7E09B7422A029FEULL;
static constexpr uint64_t N_SET_CAN_LAW_ARREST_PED            = 0x3F4D07D3293F5738ULL;
static constexpr uint64_t N_GET_INTERIOR_FROM_ENTITY           = 0xA89B909E4BE89767ULL;
static constexpr uint64_t N_REPORT_POLICE_SPOTTED_PLAYER       = 0x05963394343308C0ULL;
static constexpr uint64_t N_GET_IS_PED_SPOTTED_BY_LAW          = 0xEF280E0ED5DFF234ULL;
static constexpr uint64_t N_LAW_REPORT_CRIME                   = 0xF787567009FC7988ULL; // ptr(buf+8)->
static constexpr uint64_t N_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS = 0x5B81B0768A340DF4ULL;
static constexpr uint64_t N_GET_WANTED_INCIDENT_FOR_PED        = 0xC6083B9EAAA46238ULL; // h,u32,b->i32
static constexpr uint64_t N_SET_WANTED_AI_COMBAT_INFO          = 0xC359E06DA2A87B62ULL; // i32,u32->
static constexpr uint64_t N_IS_PED_CUFFED                      = 0x436EF97A8B1AA64CULL; // h->b
static constexpr uint64_t N_IS_ENTITY_VISIBLE                  = 0x805BFB3500369134ULL; // h->b
static constexpr uint64_t N_IS_PED_BEING_STEALTH_KILLED        = 0x2163A20D79C4DC10ULL; // h->b
static constexpr uint64_t N_WAS_PED_KILLED_BY_STEALTH          = 0x588E4FFF067FF55EULL; // h->b
static constexpr uint64_t N_WAS_PED_KILLED_BY_TAKEDOWN         = 0xC638CB8380F71D9FULL; // h->b
static constexpr uint64_t N_WAS_PED_KNOCKED_OUT                = 0x153112DE9E89808CULL; // h->b
static constexpr uintptr_t RVA_BLIP_STYLE_TABLE_PTR         = 0x0999AA00; // uintptr_t array base (sorted by u32 key at +0x00, stride 0x28)
static constexpr uintptr_t RVA_BLIP_STYLE_TABLE_COUNT       = 0x0999AA08; // uint16_t count
static constexpr uintptr_t RVA_AREA_BLIP_STYLE_TABLE_PTR    = 0x07BC67E8; // fwuiAreaBlipStyle array base (stride 0xB0)
static constexpr uintptr_t RVA_AREA_BLIP_STYLE_TABLE_COUNT  = 0x07BC67F0; // uint16_t count
static constexpr uintptr_t RVA_VTABLE_AREA_BLIP_STYLE_COMP  = 0x06318F90; // AreaBlipStyleComp vtable (+0x08 = areaStyleHash)
static constexpr uintptr_t RVA_VTABLE_MAP_COLOUR_COMP       = 0x063163C0; // MapColourComp vtable (+0x08=mask, +0x10=colour, +0x14=raw)
static constexpr uintptr_t RVA_BLIP_POOL_PTR                = 0x07BC6828; // pool*: base=+0x00, stride=+0x08, count=+0x0C, flags=+0x28, mask=+0x30
static constexpr uintptr_t RVA_VTABLE_RADIUS_BLIP_TARGET    = 0x066247C0; // RadiusBlipTarget: coords float[3] @ +0x20, radius float @ +0x30
static constexpr uintptr_t RVA_GET_INCIDENT_SEARCH_RADIUS   = 0x00F4BC40; // float __fastcall (CLawIncident*)
static constexpr uintptr_t RVA_GET_INCIDENT_RADIUS          = 0x00C22EB0; // float __fastcall (CLawIncident*)
static constexpr uintptr_t RVA_LOOKUP_WANTED_TUNING         = 0x00F4BCE0; // void* __fastcall (int32_t stars)
static constexpr uintptr_t RVA_SCRIPT_NATIVE_LOCK         = 0x0AAD44E0; // lock object used by MAP::REMOVE_BLIP (0x1444C208F)
static constexpr uintptr_t RVA_SCRIPT_NATIVE_LOCK_ACQUIRE = 0x00004B40; // void __fastcall (void*)
static constexpr uintptr_t RVA_SCRIPT_NATIVE_LOCK_RELEASE = 0x04D9DAB0; // void __fastcall (void*)
static constexpr uintptr_t RVA_REMOVE_SCRIPT_RES_GLOBAL   = 0x00BD3130; // void __fastcall (uint16_t resType, int32_t handle)
static constexpr uintptr_t RVA_CBLIP_SET_STYLE            = 0x02A574D0; // void __fastcall (void* blipObj, uint32_t styleHash)
static constexpr uintptr_t RVA_CBLIP_ADD_MODIFIER         = 0x00C1BB10; // void __fastcall (void* blipObj, uint32_t modHash)
static constexpr uintptr_t RVA_MARK_BLIP_DIRTY            = 0x05867390; // void __fastcall (int32_t blipHandle)
static constexpr uintptr_t RVA_BLIP_GLOBAL_AB18             = 0x0999AB18;
static constexpr uintptr_t RVA_BLIP_GLOBAL_AB20        = 0x0999AB20;
static constexpr uintptr_t RVA_BLIP_GLOBAL_AB24        = 0x0999AB24;
static constexpr uintptr_t RVA_BLIP_GLOBAL_AB28        = 0x0999AB28;
static constexpr uintptr_t RVA_BLIP_GLOBAL_AB30        = 0x0999AB30;
static constexpr uintptr_t RVA_BLIP_GLOBAL_0A50        = 0x07C30A50;
static constexpr uintptr_t RVA_BLIP_GLOBAL_0A68        = 0x07C30A68;

static constexpr uint64_t N_MAP_BLIP_ADD_FOR_COORDS            = 0x09692FFDAAB262ACULL; // u32,xy,z0->i32
static constexpr uint64_t N_MAP_BLIP_ADD_FOR_RADIUS            = 0x15C345EFBC2ED6F4ULL; // u32,xy,z0,f32,b->i32
static constexpr uint64_t N_MAP_SET_BLIP_COORDS                = 0x1DC2B631B0098B0AULL; // i32,xy,z0->b
static constexpr uint64_t N_MAP_SET_BLIP_SPRITE                = 0xF812ADA38B08B2CDULL; // i32,u32,b->
static constexpr uint64_t N_MAP_BLIP_ADD_MODIFIER              = 0x40E921D099D2C9B5ULL; // i32,u32->b
static constexpr uint64_t N_MAP_BLIP_REMOVE_MODIFIER           = 0xC2873E904FA62842ULL; // i32,u32->b
static constexpr uint64_t N_MAP_BLIP_SET_STYLE                 = 0x67B53D6E12269B48ULL; // i32,u32->b
static constexpr uint64_t N_MAP_BLIP_SET_TEXT_BY_HASH          = 0xDDBB343E2839E45EULL; // i32,u32->
static constexpr uint64_t N_MAP_DOES_BLIP_EXIST                = 0xBF7F4C4E327D05E8ULL; // i32->b
static constexpr uint64_t N_MAP_REMOVE_BLIP                    = 0xB8555AB50D3C3625ULL; // i32*->
static constexpr uint64_t N_HUD_GET_COLOR_FROM_NAME            = 0x05064E36467E22D2ULL; // u32,i*,i*,i*,i*->

static constexpr uint32_t HASH_LAW_COMBAT_LETHAL               = 0x11CA4541u; // "LAW"
static constexpr uint32_t HASH_LAW_COMBAT_NONLETHAL            = 0xD09FF217u; // non-lethal response
static constexpr uint32_t HASH_CRIME_UNARMED_ASSAULT           = 0x5098CC5Au; // CRIME_UNARMED_ASSAULT
static constexpr uint32_t HASH_CRIME_ATTEMPTED_MURDER          = 0x123B539Fu; // CRIME_ATTEMPTED_MURDER
static constexpr uint32_t HASH_COLOR_BLUE                      = 0x20D8288Eu; // COLOR_BLUE
static constexpr uint32_t HASH_COLOR_RED                       = 0x333FC632u; // COLOR_RED

// Verified GTA VI blip style & modifier hashes (from game scripts / exe)
static constexpr uint32_t HASH_BLIP_STYLE_AREA                 = 0x4A60B7C0u; // blip_style_area (parent, comps=0)
static constexpr uint32_t HASH_BLIP_STYLE_AREA_PURE_30         = 0x10A213F3u; // parent=0, comps=2, area=0x6885CD14, layer=0, f5c=0.30 (dot-free candidate)
static constexpr uint32_t HASH_BLIP_STYLE_AREA_PURE_70         = 0xA2814CC7u; // parent=0, comps=3, area=0xE1BA874E, layer=0, f5c=0.70 (dot-free candidate)
static constexpr uint32_t HASH_BLIP_STYLE_AREA_PURE_30B        = 0x78130DFFu; // parent=0, comps=4, area=0x6885CD14, layer=0, f5c=0.30 (dot-free candidate)
static constexpr uint32_t HASH_BLIP_STYLE_AREA_PURE_25         = 0x45757068u; // parent=0, comps=5, area=0x8CC16802, layer=0, f5c=0.25 (dot-free candidate)
static constexpr uint32_t HASH_BLIP_STYLE_AREA_CHILD_5185      = 0x5185E4B4u; // child of blip_style_area (layer=0, f5c=0.25)
static constexpr uint32_t HASH_BLIP_STYLE_AREA_BOUNDS          = 0xEEF34897u; // BLIP_STYLE_AREA_BOUNDS (layer=0, f5c=0.25)
static constexpr uint32_t HASH_BLIP_STYLE_AREA_BOUNDS_OVERLAY  = 0xDE0E8279u; // BLIP_STYLE_AREA_BOUNDS_OVERLAY (layer=1, f5c=0.25)
static constexpr uint32_t HASH_BLIP_STYLE_OBJECTIVE            = 0x1857A152u; // blip_style_objective (script-verified, layer=0, f5c=0.70)
static constexpr uint32_t HASH_BLIP_STYLE_VOLUME               = 0x3ED1133Eu; // volume blip style (f5c=0.00 invisible!)
static constexpr uint32_t HASH_BLIP_MOD_HIDDEN                 = 0xB946AEF0u; // blip_modifier_hidden
static constexpr uint32_t HASH_BLIP_MOD_OBJECTIVE              = 0xE80A86F4u; // blip_modifier_objective

// ============================================================================
// EntityRef & Native Helpers
// ============================================================================
struct EntityRef {
    uint64_t lo;
    uint64_t hi;
    bool Valid() const { return (lo | hi) != 0; }
    bool operator==(const EntityRef& o) const { return lo == o.lo && hi == o.hi; }
    bool operator!=(const EntityRef& o) const { return !(*this == o); }
};

static inline void PushEntity(const EntityRef& e) {
    vh::nativePush64(e.lo);
    vh::nativePush64(e.hi);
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

static bool GetEntityCoords(const EntityRef& e, float outPos[3]) {
    outPos[0] = outPos[1] = outPos[2] = 0.0f;
    if (!e.Valid()) return false;
    vh::nativeInit(N_GET_ENTITY_COORDS);
    PushEntity(e);
    vh::nativePush64(1ULL);
    uint64_t* r = vh::nativeCall();
    if (!r) return false;
    uint32_t ux = static_cast<uint32_t>(r[0] & 0xFFFFFFFFULL);
    uint32_t uy = static_cast<uint32_t>(r[0] >> 32);
    uint32_t uz = static_cast<uint32_t>(r[1] & 0xFFFFFFFFULL);
    std::memcpy(&outPos[0], &ux, sizeof(float));
    std::memcpy(&outPos[1], &uy, sizeof(float));
    std::memcpy(&outPos[2], &uz, sizeof(float));
    return std::isfinite(outPos[0]) && std::isfinite(outPos[1]) && std::isfinite(outPos[2]);
}

static int32_t GetInteriorFromEntity(const EntityRef& e) {
    if (!e.Valid()) return 0;
    vh::nativeInit(N_GET_INTERIOR_FROM_ENTITY);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int32_t>(r[0] & 0xFFFFFFFFULL) : 0;
}

static void ReportPoliceSpottedPed(const EntityRef& e, int32_t incidentType = 0) {
    if (!e.Valid()) return;
    vh::nativeInit(N_REPORT_POLICE_SPOTTED_PLAYER);
    PushEntity(e);
    vh::nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(incidentType)));
    vh::nativeCall();
}

static bool GetIsPedSpottedByLaw(const EntityRef& e, int32_t incidentType = 0) {
    if (!e.Valid()) return false;
    vh::nativeInit(N_GET_IS_PED_SPOTTED_BY_LAW);
    PushEntity(e);
    vh::nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(incidentType)));
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static inline bool IsNativeAvailable(uint64_t hash) {
    return vh::nativeExists ? (vh::nativeExists(hash) != 0) : true;
}

static void Native_ReportCrime(const EntityRef& susRef, float x, float y, float z, uint32_t crimeHash) {
    if (!susRef.Valid() || !IsNativeAvailable(N_LAW_REPORT_CRIME)) return;
    alignas(16) uint8_t buf[0x110] = {};
    std::memcpy(buf + 0x20, &x, sizeof(float));
    std::memcpy(buf + 0x24, &y, sizeof(float));
    std::memcpy(buf + 0x28, &z, sizeof(float));
    std::memcpy(buf + 0x30, &crimeHash, sizeof(uint32_t));
    std::memcpy(buf + 0x34, &susRef, sizeof(susRef));
    int32_t mode = 2;
    std::memcpy(buf + 0x94, &mode, sizeof(int32_t));
    buf[0x9A] = 1;
    buf[0x9F] = 1;
    buf[0xA2] = 1;
    buf[0xA5] = 1;
    vh::nativeInit(N_LAW_REPORT_CRIME);
    vh::nativePush64(reinterpret_cast<uint64_t>(buf + 0x08));
    vh::nativeCall();
}

static void Native_SyncWantedCombatInfo(const EntityRef& susRef, bool isLethal, int32_t* outIncId = nullptr) {
    if (outIncId) *outIncId = -1;
    if (!susRef.Valid() ||
        !IsNativeAvailable(N_GET_WANTED_INCIDENT_FOR_PED) ||
        !IsNativeAvailable(N_SET_WANTED_AI_COMBAT_INFO)) {
        return;
    }
    vh::nativeInit(N_GET_WANTED_INCIDENT_FOR_PED);
    PushEntity(susRef);
    vh::nativePush64(static_cast<uint64_t>(HASH_LAW_COMBAT_LETHAL));
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    int32_t incId = r ? static_cast<int32_t>(r[0] & 0xFFFFFFFFULL) : -1;
    if (incId < 0) {
        vh::nativeInit(N_GET_WANTED_INCIDENT_FOR_PED);
        PushEntity(susRef);
        vh::nativePush64(0ULL);
        vh::nativePush64(0ULL);
        r = vh::nativeCall();
        incId = r ? static_cast<int32_t>(r[0] & 0xFFFFFFFFULL) : -1;
    }
    if (outIncId) *outIncId = incId;
    if (incId >= 0) {
        uint32_t targetHash = isLethal ? HASH_LAW_COMBAT_LETHAL : HASH_LAW_COMBAT_NONLETHAL;
        vh::nativeInit(N_SET_WANTED_AI_COMBAT_INFO);
        vh::nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(incId)));
        vh::nativePush64(static_cast<uint64_t>(targetHash));
        vh::nativeCall();
    }
}

static int32_t Native_CreateLawDispatchForCoords(const EntityRef& susRef, float x, float y, float z, uint32_t combatHash) {
    if (!susRef.Valid() || !IsNativeAvailable(N_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS)) return -1;
    uint64_t xy = 0, z0 = 0;
    std::memcpy(&xy, &x, sizeof(float));
    std::memcpy(reinterpret_cast<uint8_t*>(&xy) + 4, &y, sizeof(float));
    std::memcpy(&z0, &z, sizeof(float));
    vh::nativeInit(N_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS);
    PushEntity(susRef);
    vh::nativePush64(xy);
    vh::nativePush64(z0);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    vh::nativePush64(static_cast<uint64_t>(combatHash));
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int32_t>(r[0] & 0xFFFFFFFFULL) : -1;
}

static bool IsPedCuffed(const EntityRef& e) {
    if (!e.Valid() || !IsNativeAvailable(N_IS_PED_CUFFED)) return false;
    vh::nativeInit(N_IS_PED_CUFFED);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsEntityVisible(const EntityRef& e) {
    if (!e.Valid() || !IsNativeAvailable(N_IS_ENTITY_VISIBLE)) return true;
    vh::nativeInit(N_IS_ENTITY_VISIBLE);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static int32_t Map_BlipAddForRadius(uint32_t styleHash, float x, float y, float z, float radius, bool flag = false) {
    if (!IsNativeAvailable(N_MAP_BLIP_ADD_FOR_RADIUS)) return 0;
    uint64_t xy = 0, z0 = 0;
    uint32_t rBits = 0;
    std::memcpy(&xy, &x, sizeof(float));
    std::memcpy(reinterpret_cast<uint8_t*>(&xy) + 4, &y, sizeof(float));
    std::memcpy(&z0, &z, sizeof(float));
    std::memcpy(&rBits, &radius, sizeof(float));
    vh::nativeInit(N_MAP_BLIP_ADD_FOR_RADIUS);
    vh::nativePush64(static_cast<uint64_t>(styleHash));
    vh::nativePush64(xy);
    vh::nativePush64(z0);
    vh::nativePush64(static_cast<uint64_t>(rBits));
    vh::nativePush64(flag ? 1ULL : 0ULL);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int32_t>(r[0] & 0xFFFFFFFFULL) : 0;
}

static int32_t Map_BlipAddForCoords(uint32_t styleHash, float x, float y, float z) {
    if (styleHash == 0u || !IsNativeAvailable(N_MAP_BLIP_ADD_FOR_COORDS)) return 0;
    uint64_t xy = 0, z0 = 0;
    std::memcpy(&xy, &x, sizeof(float));
    std::memcpy(reinterpret_cast<uint8_t*>(&xy) + 4, &y, sizeof(float));
    std::memcpy(&z0, &z, sizeof(float));
    vh::nativeInit(N_MAP_BLIP_ADD_FOR_COORDS);
    vh::nativePush64(static_cast<uint64_t>(styleHash));
    vh::nativePush64(xy);
    vh::nativePush64(z0);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int32_t>(r[0] & 0xFFFFFFFFULL) : 0;
}

static void Map_SetBlipSprite(int32_t blip, uint32_t spriteHash, bool updateLabel = false) {
    if (blip == 0 || spriteHash == 0u || !IsNativeAvailable(N_MAP_SET_BLIP_SPRITE)) return;
    vh::nativeInit(N_MAP_SET_BLIP_SPRITE);
    vh::nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(blip)));
    vh::nativePush64(static_cast<uint64_t>(spriteHash));
    vh::nativePush64(updateLabel ? 1ULL : 0ULL);
    vh::nativeCall();
}

static bool Map_SetBlipCoords(int32_t blip, float x, float y, float z) {
    if (blip == 0 || !IsNativeAvailable(N_MAP_SET_BLIP_COORDS)) return false;
    uint64_t xy = 0, z0 = 0;
    std::memcpy(&xy, &x, sizeof(float));
    std::memcpy(reinterpret_cast<uint8_t*>(&xy) + 4, &y, sizeof(float));
    std::memcpy(&z0, &z, sizeof(float));
    vh::nativeInit(N_MAP_SET_BLIP_COORDS);
    vh::nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(blip)));
    vh::nativePush64(xy);
    vh::nativePush64(z0);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool Map_BlipAddModifier(int32_t blip, uint32_t modHash) {
    if (blip == 0 || modHash == 0u || !IsNativeAvailable(N_MAP_BLIP_ADD_MODIFIER)) return false;
    vh::nativeInit(N_MAP_BLIP_ADD_MODIFIER);
    vh::nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(blip)));
    vh::nativePush64(static_cast<uint64_t>(modHash));
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool Map_BlipRemoveModifier(int32_t blip, uint32_t modHash) {
    if (blip == 0 || modHash == 0u || !IsNativeAvailable(N_MAP_BLIP_REMOVE_MODIFIER)) return false;
    vh::nativeInit(N_MAP_BLIP_REMOVE_MODIFIER);
    vh::nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(blip)));
    vh::nativePush64(static_cast<uint64_t>(modHash));
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool Map_BlipSetStyle(int32_t blip, uint32_t styleHash) {
    if (blip == 0 || styleHash == 0u || !IsNativeAvailable(N_MAP_BLIP_SET_STYLE)) return false;
    vh::nativeInit(N_MAP_BLIP_SET_STYLE);
    vh::nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(blip)));
    vh::nativePush64(static_cast<uint64_t>(styleHash));
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static void Map_BlipSetTextByHash(int32_t blip, uint32_t labelHash) {
    if (blip == 0 || labelHash == 0u || !IsNativeAvailable(N_MAP_BLIP_SET_TEXT_BY_HASH)) return;
    vh::nativeInit(N_MAP_BLIP_SET_TEXT_BY_HASH);
    vh::nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(blip)));
    vh::nativePush64(static_cast<uint64_t>(labelHash));
    vh::nativeCall();
}

static bool Map_DoesBlipExist(int32_t blip) {
    if (blip == 0 || !IsNativeAvailable(N_MAP_DOES_BLIP_EXIST)) return false;
    vh::nativeInit(N_MAP_DOES_BLIP_EXIST);
    vh::nativePush64(static_cast<uint64_t>(static_cast<uint32_t>(blip)));
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static void Map_RemoveBlip(int32_t& blip) {
    if (blip != 0 && IsNativeAvailable(N_MAP_REMOVE_BLIP)) {
        vh::nativeInit(N_MAP_REMOVE_BLIP);
        vh::nativePush64(reinterpret_cast<uint64_t>(&blip));
        vh::nativeCall();
    }
    blip = 0;
}

static void Hud_GetColorFromName(uint32_t colorHash, int32_t& outR, int32_t& outG, int32_t& outB, int32_t& outA) {
    outR = outG = outB = outA = -1;
    if (!IsNativeAvailable(N_HUD_GET_COLOR_FROM_NAME)) return;
    vh::nativeInit(N_HUD_GET_COLOR_FROM_NAME);
    vh::nativePush64(static_cast<uint64_t>(colorHash));
    vh::nativePush64(reinterpret_cast<uint64_t>(&outR));
    vh::nativePush64(reinterpret_cast<uint64_t>(&outG));
    vh::nativePush64(reinterpret_cast<uint64_t>(&outB));
    vh::nativePush64(reinterpret_cast<uint64_t>(&outA));
    vh::nativeCall();
}

[[maybe_unused]] static bool IsPedAPlayer(const EntityRef& e) {
    vh::nativeInit(N_IS_PED_A_PLAYER);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool AreBothPedsInSameBuddyGroup(const EntityRef& a, const EntityRef& b) {
    if (!a.Valid() || !b.Valid()) return false;
    vh::nativeInit(N_ARE_BOTH_PEDS_IN_SAME_BUDDY_GROUP);
    PushEntity(a);
    PushEntity(b);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsPedACop(const EntityRef& e) {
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

static bool IsPedDeadOrDying(const EntityRef& e) {
    vh::nativeInit(N_IS_PED_DEAD_OR_DYING);
    PushEntity(e);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsPedStealthOrKnockedOut(const EntityRef& e) {
    static const uint64_t kNatives[4] = {
        N_IS_PED_BEING_STEALTH_KILLED,
        N_WAS_PED_KILLED_BY_STEALTH,
        N_WAS_PED_KILLED_BY_TAKEDOWN,
        N_WAS_PED_KNOCKED_OUT
    };
    for (uint64_t h : kNatives) {
        vh::nativeInit(h);
        PushEntity(e);
        uint64_t* r = vh::nativeCall();
        if (r && (r[0] & 0xFF) != 0) return true;
    }
    return false;
}

static bool IsPedShooting(const EntityRef& e) {
    vh::nativeInit(N_IS_PED_SHOOTING);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsPedInCombat(const EntityRef& e) {
    vh::nativeInit(N_IS_PED_IN_COMBAT);
    PushEntity(e);
    PushEntity(EntityRef{0, 0});
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsPedInCombatWith(const EntityRef& e, const EntityRef& target) {
    vh::nativeInit(N_IS_PED_IN_COMBAT);
    PushEntity(e);
    PushEntity(target);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsPedInAnyVehicle(const EntityRef& e) {
    vh::nativeInit(N_IS_PED_IN_ANY_VEHICLE);
    PushEntity(e);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsPedInMeleeCombat(const EntityRef& e) {
    vh::nativeInit(N_IS_PED_IN_MELEE_COMBAT);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static EntityRef GetMeleeTargetForPed(const EntityRef& e) {
    vh::nativeInit(N_GET_MELEE_TARGET_FOR_PED);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? EntityRef{r[0], r[1]} : EntityRef{0, 0};
}

static bool HasEntityBeenDamagedByEntity(const EntityRef& victim, const EntityRef& attacker) {
    vh::nativeInit(N_HAS_ENTITY_BEEN_DAMAGED_BY_ENTITY);
    PushEntity(victim);
    PushEntity(attacker);
    vh::nativePush64(1ULL);
    vh::nativePush64(1ULL);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static void ClearEntityLastDamageEntity(const EntityRef& e) {
    vh::nativeInit(N_CLEAR_ENTITY_LAST_DAMAGE_ENTITY);
    PushEntity(e);
    vh::nativeCall();
}

static int GetEntityHealth(const EntityRef& e) {
    vh::nativeInit(N_GET_ENTITY_HEALTH);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int>(static_cast<int32_t>(r[0] & 0xFFFFFFFFULL)) : 0;
}

static int GetPedMaxHealth(const EntityRef& e) {
    vh::nativeInit(N_GET_PED_MAX_HEALTH);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int>(static_cast<int32_t>(r[0] & 0xFFFFFFFFULL)) : 0;
}

static bool IsPedFleeing(const EntityRef& e) {
    vh::nativeInit(N_IS_PED_FLEEING);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsPedJacking(const EntityRef& e) {
    vh::nativeInit(N_IS_PED_JACKING);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsPedArmedFirearm(const EntityRef& e) {
    // Flag 4 = firearms (non-melee)
    vh::nativeInit(N_IS_PED_ARMED);
    PushEntity(e);
    vh::nativePush64(4ULL);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static uint32_t GetPedRelGroup(const EntityRef& e) {
    vh::nativeInit(N_GET_PED_RELATIONSHIP_GROUP_HASH);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<uint32_t>(r[0]) : 0;
}

static uint32_t GetPedRelGroupDefault(const EntityRef& e) {
    vh::nativeInit(N_GET_PED_RELATIONSHIP_GROUP_DEF);
    PushEntity(e);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<uint32_t>(r[0]) : 0;
}

static bool GetIsTaskActive(const EntityRef& ped, int taskId) {
    vh::nativeInit(N_GET_IS_TASK_ACTIVE);
    PushEntity(ped);
    vh::nativePush64(static_cast<uint64_t>(taskId));
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool AreWitnessesActive(const EntityRef& ped) {
    vh::nativeInit(N_ARE_WITNESSES_ACTIVE);
    PushEntity(ped);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static bool IsLawIncidentActive(const EntityRef& ped) {
    vh::nativeInit(N_IS_LAW_INCIDENT_ACTIVE);
    PushEntity(ped);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r && (r[0] & 0xFF) != 0;
}

static int GetPedWantedLevel(const EntityRef& ped) {
    vh::nativeInit(N_GET_PLAYER_WANTED_LEVEL);
    PushEntity(ped);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int>(static_cast<int32_t>(r[0])) : 0;
}

static int GetPedWantedScore(const EntityRef& ped) {
    vh::nativeInit(N_GET_WANTED_SCORE);
    PushEntity(ped);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int>(static_cast<int32_t>(r[0])) : -1;
}

static void SetCanLawArrest(const EntityRef& ped, bool canArrest) {
    vh::nativeInit(N_SET_CAN_LAW_ARREST_PED);
    PushEntity(ped);
    vh::nativePush64(canArrest ? 1ULL : 0ULL);
    vh::nativeCall();
}

// ============================================================================
// Safe Memory Reading & Logging
// ============================================================================
static HMODULE g_hModule = nullptr;
static HANDLE  g_hSelf   = nullptr;
static FILE*   g_logFile = nullptr;
static char    g_iniPath[MAX_PATH] = {};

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

// ============================================================================
// Configuration (NpcCrimeReport.ini)
// ============================================================================
struct Config {
    int   enabled                = 1;
    int   missionGuardEnabled    = 1;    // 1 = suspend all NpcCrimeReport features while SET_MISSION_FLAG is active
    int   missionGuardResumeDelayMs = 2000; // flag must stay false this long before resuming
    int   enableWitnessFeedPatch = 1;    // 5-byte call redirect at 0x01DC6170 (IsLocalPlayer -> HasPedWantedComp)
    int   enablePoliceRecogPatches = 1;  // 6 police visual-recognition redirects -> companion-safe HasPedWantedComp C4A
    int   enableNpcDynamicRadiusPatch = 1; // 2x 2-byte NOPs in GetInnerRadius/GetOuterRadius so NPCs use real dynamic radii
    int   clamp1StarNonLethal   = 1;     // Clamp EnqueuePedThreat req>=3 -> 2 for 1-star unarmed NPCs
    int   enableFallbackReport   = 1;    // If witness survives fallback_delay_ms without native report, trigger engine report on NPC
    int   useNativeReportCrime   = 0;    // 0=native CCrimeReport (with initial dispatch voice + ped/veh desc), 1=LAW::REPORT_CRIME
    int   nativeReportDispatchCoords = 1;// 1=also call LAW::_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS after REPORT_CRIME
    int   wantedMapBlipEnabled   = 1;    // 1=draw dynamic dual-ring radius + star blip on wanted NPC
    float wantedMapBlipRadius    = 22.5f;// Fallback radius (m)
    int   wantedBlipFlashMs      = 350;  // Fallback red/blue flash toggle interval (ms)
    int   wantedBlipLostGraceMs  = 1500; // Hysteresis before freezing back to solid blue (ms)
    uint32_t wantedBlipStyleHash = 0;    // Optional override style hash (0=auto-resolve)
    uint32_t wantedBlipAreaMod   = 0;    // Optional permanent area modifier hash (0=auto-resolve)
    uint32_t wantedBlipBlueMod   = 0;    // Optional override modifier hash for blue state
    uint32_t wantedBlipRedMod    = 0;    // Optional override modifier hash for red flash state
    int   wantedBlipFlag         = 0;    // 5th bool arg b3 passed to MAP::BLIP_ADD_FOR_RADIUS
    int   oneBlueCircleAtATime   = 1;    // 1 = never report a new NPC crime while any blue circle is active
    int   allowReportWhenPlayerWanted = 1; // 1 = ignore player's own wanted level/incident when gating NPC reports
    int   postCircleCooldownMs   = 15000;// Cooldown (ms) after previous blue circle clears before next NPC report
    int   logLevel               = 1;    // 0=off, 1=events, 2=verbose
    int   tickMs                 = 150;  // Fiber scan interval (ms)
    float witnessRadius          = 45.0f;// Max distance from brawling NPC to a civilian witness
    float gunWitnessRadius       = 70.0f;// Max distance from shooting NPC to a civilian witness
    int   witnessRequireLos      = 1;    // 1=require HAS_ENTITY_CLEAR_LOS_TO_ENTITY for civilian witnesses, 0=radius only
    float skipIfCopWithin        = 20.0f;// Don't report if police are already right next to the criminal
    float meleeMaxTargetDist     = 6.0f; // Max distance between brawling NPC and their melee target
    int   meleeConfirmMs         = 800;  // Legacy melee confirm duration (ms)
    int   meleeMinDamage         = 5;    // Minimum actual victim HP loss required to report melee (0=any hit flag)
    int   maxTrackedCriminals    = 4;    // Safety cap on simultaneous NPCs with C4A attached
    int   fallbackDelayMs        = 4000; // Legacy fixed delay (used only if report_delay_min_ms/max_ms omitted)
    int   reportDelayMinMs     = 3000; // Min witness report delay (ms)
    int   reportDelayMaxMs     = 10000;// Max witness report delay (ms)
    int   reportChancePercent  = 60;   // Probability (0..100%) that a witnessed crime event is reported
    int   reportMissCooldownMs = 15000;// Cooldown (ms) after a failed roll before re-rolling same NPC (unless crime escalates)
    int   reportCooldownMs       = 30000;// Cooldown per NPC between fallback reports
    int   reportShooting         = 1;    // Detect actual NPC gunfire (IS_PED_SHOOTING)
    int   reportArmedCombat      = 0;    // Off by default: only actual gunfire or real melee brawl
    int   reportMelee            = 1;    // Detect verified NPC-vs-NPC melee brawl
    int   reportCarjack          = 0;    // Off by default: only actual gunfire or real melee brawl
    int   starsShooting          = 3;    // Wanted level for gunfire (1..5)
    int   starsMelee             = 2;    // Wanted level for melee brawl (1..5)
    int   starsCarjack           = 2;    // Wanted level for carjacking (1..5)
    int   attachDescription      = 1;    // Attach suspect NPC clothing/appearance description when reporting
    int   notifyMode             = 1;    // 0=off, 1=native GTA VI HUD notice
    int   notifyHudType          = 11;   // Native hudNotice type when notify_mode=1 (11=toast, 4=tip)
    int   notifyDurationMs       = 3600; // Visible duration (ms)
    int   notifyShowDetail       = 0;    // Subtitle toggle (0=pure "他人犯罪行为已被上报")
    int   notifyCooldownMs       = 5000; // Anti-spam minimum interval between alerts (ms)
    float wantedMapBlipOpacity   = 0.55f;// Area fill opacity override for dot-free style (0=keep default 0.30, 0.15..0.90)
    int   blueCircleScannerAudio = 1;    // 1=pre-arm 2D police dispatch scanner before blue circle spawns
    int   copSpotAssist          = 1;    // 1=when a cop approaches a blue-circle NPC suspect with LOS, emit 0x40 spotted report
    float copSpotRadius          = 25.0f;// Distance (m) within which a cop (on foot or in vehicle) spots the suspect
    int   copSpotRequireLos      = 1;    // 1=require HAS_ENTITY_CLEAR_LOS_TO_ENTITY, 0=distance only
    int   filterPop7Peds         = 0;    // 1=strictly skip popType==7 (POPTYPE_MISSION), 0=allow freeroam popType==7 (still blocks popType==6 & c820)
    int   initialSpotUntilCopSight = 1;  // 1=keep newly wanted NPC spotted until first real cop sighting, then allow normal evasion
    int   initialSpotRefreshMs     = 500;// Refresh interval (ms) for REPORT_POLICE_SPOTTED_PLAYER while awaiting first cop sighting
};
static Config g_cfg;
static mission_guard::Guard g_missionGuard;

static SRWLOCK g_logLock = SRWLOCK_INIT;

static void Log(int level, const char* fmt, ...) {
    if (g_cfg.logLevel < level || !g_logFile) return;
    AcquireSRWLockExclusive(&g_logLock);
    if (g_logFile) {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        std::fprintf(g_logFile, "[%02u:%02u:%02u.%03u] ",
                     st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        va_list ap;
        va_start(ap, fmt);
        std::vfprintf(g_logFile, fmt, ap);
        va_end(ap);
        std::fputc('\n', g_logFile);
        static DWORD s_lastFlushMs = 0;
        const DWORD fn = GetTickCount();
        if (s_lastFlushMs == 0 || (fn - s_lastFlushMs) >= 500u) {
            std::fflush(g_logFile);
            s_lastFlushMs = fn;
        }
    }
    ReleaseSRWLockExclusive(&g_logLock);
}

static void InitPathsAndConfig() {
    char modPath[MAX_PATH] = {};
    if (GetModuleFileNameA(g_hModule, modPath, MAX_PATH) > 0) {
        char* slash = std::strrchr(modPath, '\\');
        if (slash) *(slash + 1) = '\0';
        std::snprintf(g_iniPath, sizeof(g_iniPath), "%sNpcCrimeReport.ini", modPath);
    }

    auto rdInt = [](const char* key, int def) -> int {
        return g_iniPath[0] ? static_cast<int>(GetPrivateProfileIntA("NpcCrimeReport", key, def, g_iniPath)) : def;
    };
    auto rdFloat = [](const char* key, float def) -> float {
        if (!g_iniPath[0]) return def;
        char buf[64] = {};
        GetPrivateProfileStringA("NpcCrimeReport", key, "", buf, sizeof(buf), g_iniPath);
        if (!buf[0]) return def;
        char* end = nullptr;
        float v = std::strtof(buf, &end);
        return (end != buf && std::isfinite(v)) ? v : def;
    };

    g_cfg.enabled                = rdInt("enabled", 1);
    g_cfg.missionGuardEnabled    = rdInt("mission_guard_enabled", 1);
    g_cfg.missionGuardResumeDelayMs = rdInt("mission_guard_resume_delay_ms", 2000);
    g_cfg.enableWitnessFeedPatch = rdInt("enable_witness_feed_patch", 1);
    g_cfg.enablePoliceRecogPatches = rdInt("enable_police_recog_patches", 1);
    g_cfg.enableNpcDynamicRadiusPatch = rdInt("enable_npc_dynamic_radius_patch", 1);
    g_cfg.clamp1StarNonLethal   = rdInt("clamp_1star_nonlethal", 1);
    g_cfg.enableFallbackReport   = rdInt("enable_fallback_report", 1);
    g_cfg.useNativeReportCrime   = rdInt("use_native_report_crime", 0);
    g_cfg.nativeReportDispatchCoords = rdInt("native_report_dispatch_coords", 1);
    g_cfg.wantedMapBlipEnabled   = rdInt("wanted_map_blip_enabled", 1);
    g_cfg.wantedMapBlipRadius    = rdFloat("wanted_map_blip_radius", 22.5f);
    g_cfg.wantedBlipFlashMs      = rdInt("wanted_map_blip_flash_ms", 350);
    g_cfg.wantedBlipLostGraceMs  = rdInt("wanted_map_blip_lost_grace_ms", 1500);
    {
        auto rdHexU32 = [&](const char* key) -> uint32_t {
            char buf[64] = {};
            GetPrivateProfileStringA("NpcCrimeReport", key, "0", buf, sizeof(buf), g_iniPath);
            char* end = nullptr;
            unsigned long parsed = std::strtoul(buf, &end, 0);
            return (end != buf) ? static_cast<uint32_t>(parsed) : 0u;
        };
        g_cfg.wantedBlipStyleHash = rdHexU32("wanted_map_blip_style_hash");
        g_cfg.wantedBlipAreaMod   = rdHexU32("wanted_map_blip_area_mod");
        g_cfg.wantedBlipBlueMod   = rdHexU32("wanted_map_blip_blue_mod");
        g_cfg.wantedBlipRedMod    = rdHexU32("wanted_map_blip_red_mod");
    }
    g_cfg.wantedBlipFlag         = rdInt("wanted_map_blip_flag", 0);
    g_cfg.wantedMapBlipOpacity   = rdFloat("wanted_map_blip_opacity", 0.55f);
    if (g_cfg.wantedMapBlipOpacity > 0.0f) {
        if (g_cfg.wantedMapBlipOpacity < 0.15f) g_cfg.wantedMapBlipOpacity = 0.15f;
        if (g_cfg.wantedMapBlipOpacity > 0.90f) g_cfg.wantedMapBlipOpacity = 0.90f;
    }
    if (g_cfg.wantedMapBlipRadius < 10.0f) g_cfg.wantedMapBlipRadius = 10.0f;
    if (g_cfg.wantedMapBlipRadius > 150.0f) g_cfg.wantedMapBlipRadius = 150.0f;
    if (g_cfg.wantedBlipFlashMs < 150) g_cfg.wantedBlipFlashMs = 150;
    if (g_cfg.wantedBlipFlashMs > 1500) g_cfg.wantedBlipFlashMs = 1500;
    if (g_cfg.wantedBlipLostGraceMs < 0) g_cfg.wantedBlipLostGraceMs = 0;
    if (g_cfg.wantedBlipLostGraceMs > 8000) g_cfg.wantedBlipLostGraceMs = 8000;
    g_cfg.oneBlueCircleAtATime   = rdInt("one_blue_circle_at_a_time", 1);
    g_cfg.allowReportWhenPlayerWanted = rdInt("allow_report_when_player_wanted", 1);
    g_cfg.postCircleCooldownMs   = rdInt("post_circle_cooldown_ms", 15000);
    g_cfg.logLevel               = rdInt("log_level", 1);
    g_cfg.tickMs                 = rdInt("tick_ms", 150);
    g_cfg.witnessRadius          = rdFloat("witness_radius", 45.0f);
    g_cfg.gunWitnessRadius       = rdFloat("gun_witness_radius", 70.0f);
    g_cfg.skipIfCopWithin        = rdFloat("skip_if_cop_within", 7.0f);
    g_cfg.meleeMaxTargetDist     = rdFloat("melee_max_target_dist", 6.0f);
    g_cfg.meleeConfirmMs         = rdInt("melee_confirm_ms", 800);
    g_cfg.meleeMinDamage         = rdInt("melee_min_damage", 5);
    if (g_cfg.meleeMinDamage < 0)   g_cfg.meleeMinDamage = 0;
    if (g_cfg.meleeMinDamage > 100) g_cfg.meleeMinDamage = 100;
    g_cfg.maxTrackedCriminals    = rdInt("max_tracked_criminals", 4);
    g_cfg.fallbackDelayMs        = rdInt("fallback_delay_ms", 4000);
    g_cfg.reportDelayMinMs     = rdInt("report_delay_min_ms", 3000);
    g_cfg.reportDelayMaxMs     = rdInt("report_delay_max_ms", 10000);
    g_cfg.reportChancePercent  = rdInt("report_chance_percent", 60);
    g_cfg.reportMissCooldownMs = rdInt("report_miss_cooldown_ms", 15000);
    if (g_cfg.reportDelayMinMs < 500)      g_cfg.reportDelayMinMs = 500;
    if (g_cfg.reportDelayMinMs > 30000)    g_cfg.reportDelayMinMs = 30000;
    if (g_cfg.reportDelayMaxMs < g_cfg.reportDelayMinMs) g_cfg.reportDelayMaxMs = g_cfg.reportDelayMinMs;
    if (g_cfg.reportDelayMaxMs > 60000)    g_cfg.reportDelayMaxMs = 60000;
    if (g_cfg.reportChancePercent < 0)     g_cfg.reportChancePercent = 0;
    if (g_cfg.reportChancePercent > 100)   g_cfg.reportChancePercent = 100;
    if (g_cfg.reportMissCooldownMs < 1000) g_cfg.reportMissCooldownMs = 1000;
    if (g_cfg.reportMissCooldownMs > 120000) g_cfg.reportMissCooldownMs = 120000;
    g_cfg.reportCooldownMs       = rdInt("report_cooldown_ms", 30000);
    g_cfg.reportShooting         = rdInt("report_shooting", 1);
    g_cfg.reportArmedCombat      = rdInt("report_armed_combat", 0);
    g_cfg.reportMelee            = rdInt("report_melee", 1);
    g_cfg.reportCarjack          = rdInt("report_carjack", 0);
    g_cfg.starsShooting          = rdInt("stars_shooting", 3);
    g_cfg.starsMelee             = rdInt("stars_melee", 2);
    g_cfg.starsCarjack           = rdInt("stars_carjack", 2);
    g_cfg.attachDescription      = rdInt("attach_description", 1);
    g_cfg.notifyMode             = (rdInt("notify_mode", 1) != 0) ? 1 : 0;
    g_cfg.notifyHudType          = rdInt("notify_hud_type", 11);
    if (g_cfg.notifyHudType != 4) g_cfg.notifyHudType = 11;
    g_cfg.notifyDurationMs       = rdInt("notify_duration_ms", 3600);
    g_cfg.notifyShowDetail       = rdInt("notify_show_detail", 0);
    g_cfg.notifyCooldownMs       = rdInt("notify_cooldown_ms", 5000);
    g_cfg.blueCircleScannerAudio = rdInt("blue_circle_scanner_audio", 1);
    g_cfg.witnessRequireLos      = rdInt("witness_require_los", 1);
    g_cfg.copSpotAssist          = rdInt("cop_spot_assist", 1);
    g_cfg.filterPop7Peds         = rdInt("filter_pop7_peds", 0);
    g_cfg.copSpotRadius          = rdFloat("cop_spot_radius", 25.0f);
    g_cfg.copSpotRequireLos      = rdInt("cop_spot_require_los", 1);
    g_cfg.initialSpotUntilCopSight = rdInt("initial_spot_until_cop_sight", 1);
    g_cfg.initialSpotRefreshMs     = rdInt("initial_spot_refresh_ms", 500);
    if (g_cfg.initialSpotRefreshMs < 100)  g_cfg.initialSpotRefreshMs = 100;
    if (g_cfg.initialSpotRefreshMs > 2000) g_cfg.initialSpotRefreshMs = 2000;

    if (g_cfg.copSpotRadius < 5.0f) g_cfg.copSpotRadius = 5.0f;
    if (g_cfg.copSpotRadius > 60.0f) g_cfg.copSpotRadius = 60.0f;
    if (g_cfg.tickMs < 33) g_cfg.tickMs = 33;
    if (g_cfg.tickMs > 1000) g_cfg.tickMs = 1000;
    if (g_cfg.missionGuardResumeDelayMs < 0) g_cfg.missionGuardResumeDelayMs = 0;
    if (g_cfg.missionGuardResumeDelayMs > 10000) g_cfg.missionGuardResumeDelayMs = 10000;
    g_missionGuard.enabled = g_cfg.missionGuardEnabled != 0;
    g_missionGuard.resumeDelayMs = static_cast<DWORD>(g_cfg.missionGuardResumeDelayMs);
    if (g_cfg.postCircleCooldownMs < 0) g_cfg.postCircleCooldownMs = 0;
    if (g_cfg.meleeConfirmMs < 200) g_cfg.meleeConfirmMs = 200;
    if (g_cfg.meleeMaxTargetDist < 2.0f) g_cfg.meleeMaxTargetDist = 2.0f;
    if (g_cfg.notifyDurationMs < 1000) g_cfg.notifyDurationMs = 1000;
    if (g_cfg.notifyDurationMs > 15000) g_cfg.notifyDurationMs = 15000;
    if (g_cfg.notifyCooldownMs < 500) g_cfg.notifyCooldownMs = 500;
    if (g_cfg.maxTrackedCriminals < 1) g_cfg.maxTrackedCriminals = 1;
    if (g_cfg.maxTrackedCriminals > 24) g_cfg.maxTrackedCriminals = 24;
    if (g_cfg.fallbackDelayMs < 1000) g_cfg.fallbackDelayMs = 1000;
    if (g_cfg.starsShooting < 1) g_cfg.starsShooting = 1;
    if (g_cfg.starsShooting > 5) g_cfg.starsShooting = 5;
    if (g_cfg.starsMelee < 1) g_cfg.starsMelee = 1;
    if (g_cfg.starsMelee > 5) g_cfg.starsMelee = 5;
    if (g_cfg.starsCarjack < 1) g_cfg.starsCarjack = 1;
    if (g_cfg.starsCarjack > 5) g_cfg.starsCarjack = 5;

    if (g_cfg.logLevel > 0) {
        char tmp[MAX_PATH] = {};
        if (GetTempPathA(MAX_PATH, tmp) > 0) {
            char logPath[MAX_PATH] = {};
            std::snprintf(logPath, sizeof(logPath), "%sNpcCrimeReport.log", tmp);
            g_logFile = std::fopen(logPath, "w");
        }
    }
}

// ============================================================================
// Engine Function Pointers & Surgical 5-Byte Call Redirect (0x01DC6170)
// ============================================================================
using FnResolveEntity   = uintptr_t (*)(EntityRef*);
using FnBuildEntityRef  = EntityRef* (*)(void* pedObj, EntityRef* outRef, int mode);
using FnSlotBool        = uint8_t (*)(uint32_t pedHandle);
using FnSlotPtr         = void* (*)(uint32_t pedHandle);
using FnIsPedACopEng    = bool (*)(void* lawComp, uint8_t);
using FnAttachPedComp    = void* (*)(void* ecsMgr, void* pedObj);
using FnGetPedLawOrder   = void* (*)(uint32_t pedHandle);
using FnGetLawSquad      = void* (*)(uint32_t squadId);
using FnGetLawIncident   = void* (*)(uint32_t incidentId);
using FnWantedThreshold  = int (*)(int);
using FnResolveCrimeHash = void (*)(uint32_t*, const uint32_t*);
using FnCrimeReportInit  = void* (*)(void*);
using FnCrimeReportSetup = void* (*)(void*, uint32_t, void*, void*, void*, void*);
using FnCapturePedDesc   = void (*)(void*, void*, int, uint8_t, uint8_t);
using FnCaptureVehDesc   = void (*)(void*, void*, int);
using FnCrimeReportFin   = void (*)(void*);
using FnLawReportCrime   = void (*)(void*, void*);
using FnReportPedThreat  = uint64_t (*)(void* suspectPed, int reqState, uint8_t isCop, void* witnessPed, uint8_t forceNoClamp);
using FnFindTargetEntry  = void* (*)(void* targetting, void* targetPedObj);
using FnEnqueuePedThreat = void (*)(void* suspectPed, void* witnessPed, int reqState, uint8_t isCop);
using FnScriptLockOp     = void (*)(void*);
using FnRemoveScriptResourceGlobal = void (*)(uint16_t resType, int32_t handle);
using FnCBlipSetStyle    = void (*)(void* blipObj, uint32_t styleHash);
using FnMarkBlipDirty    = void (*)(int32_t blipHandle);
using FnConvertPos       = void (*)(const float* local4, float* world4);

static constexpr uintptr_t RVA_CONVERT_POS     = 0x04DC3790;

static uintptr_t          g_gameBase           = 0;
static FnScriptLockOp     g_fnScriptLockAcquire = nullptr;
static FnScriptLockOp     g_fnScriptLockRelease = nullptr;
static FnRemoveScriptResourceGlobal g_fnRemoveScriptResourceGlobal = nullptr;
static FnCBlipSetStyle    g_fnCBlipSetStyle     = nullptr;
static FnCBlipSetStyle    g_fnCBlipAddModifier  = nullptr;
static FnMarkBlipDirty    g_fnMarkBlipDirty     = nullptr;
static FnResolveEntity    g_fnResolve          = nullptr;
static FnBuildEntityRef   g_fnBuildRef         = nullptr;
static FnConvertPos       g_fnConvertPos       = nullptr;

static inline bool ReadEntityWorldPosFast(uintptr_t pedObj, float outPos[3]) {
    if (!g_fnConvertPos || pedObj <= 0x10000ULL) return false;
    alignas(16) float local4[4] = {};
    if (!SafeRead(pedObj + 0x70, local4, sizeof(local4))) return false;
    alignas(16) float world4[4] = {};
    g_fnConvertPos(local4, world4);
    if (!std::isfinite(world4[0]) || !std::isfinite(world4[1]) || !std::isfinite(world4[2])) return false;
    outPos[0] = world4[0];
    outPos[1] = world4[1];
    outPos[2] = world4[2];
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
static FnSlotPtr          g_fnGetLawComp       = nullptr;
static FnIsPedACopEng     g_fnIsPedACop         = nullptr;
static FnSlotBool         g_fnIsLocalPlayer     = nullptr;
static FnSlotBool         g_fnIsPlayerCompanion = nullptr;
static FnSlotBool         g_fnHasC4A            = nullptr;
static std::atomic<uint32_t> g_partnerRawSlot{0};
static std::atomic<int>   g_companionGuardActive{0};
static void*              g_companionGuardStub  = nullptr;
static FnSlotPtr          g_fnGetC4A           = nullptr;
static FnSlotPtr          g_fnGetPedTargetting = nullptr;
static FnFindTargetEntry  g_fnFindTargetEntry  = nullptr;
static FnEnqueuePedThreat g_origEnqueuePedThreat = nullptr;
static void*              g_enqueueTrampoline    = nullptr;
static bool               g_enqueueHookInstalled = false;
static std::atomic<bool>  g_threatClampActive{false};
static std::atomic<int>   g_enqueueHookActive{0};
static std::atomic<bool>  g_slotArmedFirearm[1024];
static std::atomic<DWORD> g_slotClampLogMs[1024];
static FnSlotBool         g_fnHasC40           = nullptr;
static FnAttachPedComp    g_fnAttachC4A        = nullptr;
static FnAttachPedComp    g_fnAttachC40        = nullptr;
static FnGetPedLawOrder   g_fnGetLawOrder       = nullptr;
static FnGetLawSquad      g_fnGetLawSquad      = nullptr;
static FnGetLawIncident   g_fnGetIncident      = nullptr;
using FnGetIncidentRadius = float(__fastcall*)(void*);
static FnGetIncidentRadius g_fnGetIncidentSearchRadius = nullptr;
static FnGetIncidentRadius g_fnGetIncidentRadius       = nullptr;
using FnLookupWantedTuning = void*(__fastcall*)(int32_t);
static FnLookupWantedTuning g_fnLookupWantedTuning     = nullptr;
static FnWantedThreshold  g_fnThreshold        = nullptr;
static FnResolveCrimeHash g_fnCrimeDescHash    = nullptr;
static FnCrimeReportInit  g_fnReportInit       = nullptr;
static FnCrimeReportSetup g_fnReportSetup      = nullptr;
static FnCapturePedDesc   g_fnCapturePedDesc   = nullptr;
static FnCaptureVehDesc   g_fnCaptureVehDesc   = nullptr;
static FnCrimeReportFin   g_fnReportFin        = nullptr;
static FnLawReportCrime   g_fnReportCrime      = nullptr;
static FnReportPedThreat  g_fnReportPedThreat  = nullptr;
static bc_scanner::Controller g_scanner;

static void PreArmScannerAudio(ULONGLONG now64, ULONGLONG holdMs, const char* reason) {
    if (!g_cfg.blueCircleScannerAudio || !g_gameBase) return;
    int32_t prevMode = 0;
    uint8_t enabled  = 0;
    if (g_scanner.Arm(now64, holdMs, &prevMode, &enabled)) {
        Log(1, "[SCANNER] 2D police dispatch ENABLED (mode %d -> 2, scannerEnabled=%u, hold=%llums, reason=%s)",
            prevMode, static_cast<unsigned>(enabled),
            static_cast<unsigned long long>(holdMs), reason ? reason : "?");
    }
}

static void MaintainScannerAudio(ULONGLONG now64, bool activeOrPending) {
    if (!g_cfg.blueCircleScannerAudio || !g_gameBase) {
        if (g_scanner.boostActive && g_scanner.Maintain(now64, false) < 0) {
            Log(1, "[SCANNER] 2D police dispatch restored (mode -> 0, reason=disabled)");
        }
        return;
    }
    int32_t prevMode = 0;
    uint8_t enabled  = 0;
    int res = g_scanner.Maintain(now64, activeOrPending, 3000ULL, &prevMode, &enabled);
    if (res > 0) {
        Log(1, "[SCANNER] 2D police dispatch ENABLED (mode %d -> 2, scannerEnabled=%u, reason=active_blue_circle)",
            prevMode, static_cast<unsigned>(enabled));
    } else if (res < 0) {
        Log(1, "[SCANNER] 2D police dispatch restored (mode -> 0, reason=no_blue_circle)");
    }
}

static bool IsPedACopFast(uint32_t pedHandle, const EntityRef& ref) {
    if (g_fnGetLawComp && g_fnIsPedACop && pedHandle != 0) {
        void* lawComp = g_fnGetLawComp(pedHandle);
        if (lawComp) return g_fnIsPedACop(lawComp, 0);
    }
    return IsPedACop(ref);
}

// Mirror PoliceAiFix's law-order state helper: 0 = no active law order / off-duty,
// >=1 = on-duty, 2 = responding in a blue-circle incident.
static int GetCopLawOrderState(uint32_t pedHandle) {
    if (!g_fnGetLawOrder || pedHandle == 0) return 0;
    void* order = g_fnGetLawOrder(pedHandle);
    if (!order) return 0;
    if (!g_fnGetLawSquad || !g_fnGetIncident) return 1;
    uint32_t squadId = 0;
    if (!SafeReadT(reinterpret_cast<uintptr_t>(order) + 0x14, squadId)) return 1;
    void* squad = g_fnGetLawSquad(squadId);
    if (!squad) return 1;
    uint32_t incId = 0;
    if (!SafeReadT(reinterpret_cast<uintptr_t>(squad) + 0x88, incId)) return 1;
    void* incident = g_fnGetIncident(incId);
    if (!incident) return 1;
    int32_t state = 0;
    if (!SafeReadT(reinterpret_cast<uintptr_t>(incident) + 0x2B58, state) || state != 1) return 1;
    uint64_t zflags = 0;
    uint32_t b258 = 0;
    SafeReadT(reinterpret_cast<uintptr_t>(incident) + 0xB240, zflags);
    SafeReadT(reinterpret_cast<uintptr_t>(incident) + 0xB258, b258);
    if (((zflags >> 8) & 1ull) || (b258 >= 1 && b258 <= 4)) return 2;
    return 1;
}

struct CallRedirectPatch {
    uintptr_t patchAddr   = 0;
    uint8_t   origBytes[5] = {};
    bool      installed   = false;
};
static CallRedirectPatch g_witnessFeedPatch;
static CallRedirectPatch g_recogEventPatch;
static CallRedirectPatch g_recogSightCntPatch;
static CallRedirectPatch g_recogPhase2Patch;
static CallRedirectPatch g_recogPhase2FootPatch;
static CallRedirectPatch g_recogPhase2DistPatch;
static CallRedirectPatch g_recogPhase2VehPatch;
struct Nop2Patch {
    uintptr_t patchAddr    = 0;
    uint8_t   origBytes[2] = {};
    bool      installed    = false;
};
static Nop2Patch g_npcInnerRadiusPatch;
static Nop2Patch g_npcOuterRadiusPatch;
static bool  g_enginePatchRetryPending = false;
static DWORD g_lastEnginePatchRetryMs  = 0;

// Atomically replace a 5-byte rel32 call instruction without exposing a torn instruction
// when mission suspend/resume toggles redirects at runtime.
//   - If all 5 bytes lie inside one 8-byte aligned qword: atomic 64-bit store.
//   - Otherwise, if all 5 bytes lie inside one 16-byte aligned block: lock cmpxchg16b loop.
static bool WriteCallsite5Atomic(const char* name, uintptr_t callAddr, const uint8_t bytes5[5]) {
    const size_t off8 = static_cast<size_t>(callAddr & 7u);
    if (off8 + 5u <= 8u) {
        const uintptr_t aligned8 = callAddr & ~static_cast<uintptr_t>(7u);
        uint64_t oldBlock = 0;
        if (!SafeRead(aligned8, &oldBlock, sizeof(oldBlock))) {
            Log(1, "[PATCH:%s] Failed to read 8-byte block at 0x%llX", name, (unsigned long long)aligned8);
            return false;
        }
        uint8_t updated[8];
        std::memcpy(updated, &oldBlock, sizeof(updated));
        std::memcpy(updated + off8, bytes5, 5);
        uint64_t newBlock = 0;
        std::memcpy(&newBlock, updated, sizeof(newBlock));

        DWORD oldProt = 0;
        if (!VirtualProtect(reinterpret_cast<LPVOID>(aligned8), sizeof(newBlock),
                            PAGE_EXECUTE_READWRITE, &oldProt)) {
            Log(1, "[PATCH:%s] VirtualProtect failed at 0x%llX", name, (unsigned long long)aligned8);
            return false;
        }
        __atomic_store_n(reinterpret_cast<uint64_t*>(aligned8), newBlock, __ATOMIC_SEQ_CST);
        FlushInstructionCache(g_hSelf, reinterpret_cast<LPCVOID>(callAddr), 5);
        DWORD dummy = 0;
        VirtualProtect(reinterpret_cast<LPVOID>(aligned8), sizeof(newBlock), oldProt, &dummy);
        return true;
    }

    const size_t off16 = static_cast<size_t>(callAddr & 15u);
    if (off16 + 5u <= 16u) {
        const uintptr_t aligned16 = callAddr & ~static_cast<uintptr_t>(15u);
        uint8_t oldBuf[16] = {};
        if (!SafeRead(aligned16, oldBuf, sizeof(oldBuf))) {
            Log(1, "[PATCH:%s] Failed to read 16-byte block at 0x%llX", name, (unsigned long long)aligned16);
            return false;
        }

        DWORD oldProt = 0;
        if (!VirtualProtect(reinterpret_cast<LPVOID>(aligned16), sizeof(oldBuf),
                            PAGE_EXECUTE_READWRITE, &oldProt)) {
            Log(1, "[PATCH:%s] VirtualProtect failed at 0x%llX", name, (unsigned long long)aligned16);
            return false;
        }

        uint64_t expLo = 0, expHi = 0;
        std::memcpy(&expLo, oldBuf, 8);
        std::memcpy(&expHi, oldBuf + 8, 8);
        bool wrote = false;
        for (int attempt = 0; attempt < 8; ++attempt) {
            uint8_t newBuf[16];
            std::memcpy(newBuf, &expLo, 8);
            std::memcpy(newBuf + 8, &expHi, 8);
            std::memcpy(newBuf + off16, bytes5, 5);
            uint64_t desLo = 0, desHi = 0;
            std::memcpy(&desLo, newBuf, 8);
            std::memcpy(&desHi, newBuf + 8, 8);
            uint8_t ok = 0;
            __asm__ __volatile__(
                "lock cmpxchg16b (%[ptr])\n\t"
                "sete %[ok]"
                : "+a"(expLo), "+d"(expHi), [ok] "=q"(ok)
                : "b"(desLo), "c"(desHi), [ptr] "r"(aligned16)
                : "cc", "memory"
            );
            if (ok) {
                wrote = true;
                break;
            }
        }
        if (wrote) {
            FlushInstructionCache(g_hSelf, reinterpret_cast<LPCVOID>(callAddr), 5);
        } else {
            Log(1, "[PATCH:%s] cmpxchg16b failed after retries at 0x%llX", name, (unsigned long long)aligned16);
        }
        DWORD dummy = 0;
        VirtualProtect(reinterpret_cast<LPVOID>(aligned16), sizeof(oldBuf), oldProt, &dummy);
        return wrote;
    }

    // Fallback when a 5-byte call rel32 crosses a 16-byte boundary (e.g. 0x...AE..B2):
    // opcode byte 0 (0xE8) is unchanged and the 4-byte rel32 at callAddr+1..callAddr+4
    // stays within one 64-byte cache line, so LOCK XCHG updates rel32 atomically.
    uint8_t curOpcode = 0;
    if (SafeRead(callAddr, &curOpcode, 1) && curOpcode == bytes5[0] &&
        (((callAddr + 1u) ^ (callAddr + 4u)) & ~static_cast<uintptr_t>(63u)) == 0u) {
        DWORD oldProt = 0;
        if (!VirtualProtect(reinterpret_cast<LPVOID>(callAddr + 1u), 4u,
                            PAGE_EXECUTE_READWRITE, &oldProt)) {
            Log(1, "[PATCH:%s] VirtualProtect failed at 0x%llX", name, (unsigned long long)(callAddr + 1u));
            return false;
        }
        LONG newRel32 = 0;
        std::memcpy(&newRel32, bytes5 + 1, sizeof(newRel32));
        InterlockedExchange(reinterpret_cast<volatile LONG*>(callAddr + 1u), newRel32);
        FlushInstructionCache(g_hSelf, reinterpret_cast<LPCVOID>(callAddr), 5);
        DWORD dummy = 0;
        VirtualProtect(reinterpret_cast<LPVOID>(callAddr + 1u), 4u, oldProt, &dummy);
        return true;
    }

    Log(1, "[PATCH:%s] Callsite 0x%llX crosses 16-byte boundary; refusing non-atomic write",
        name, (unsigned long long)callAddr);
    return false;
}

static bool IsCompanionSlotFast(uint32_t rawSlot) {
    if (rawSlot == 0) return false;
    const uint32_t pSlot = g_partnerRawSlot.load(std::memory_order_relaxed);
    if (pSlot != 0 && rawSlot == pSlot) return true;
    if (g_fnIsPlayerCompanion && g_fnIsPlayerCompanion(rawSlot) != 0) return true;
    return false;
}

static uint8_t HookCompanionSafeHasC4A(uint32_t rawSlot) {
    g_companionGuardActive.fetch_add(1, std::memory_order_acq_rel);
    uint8_t ret = 0;
    if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(rawSlot) != 0) {
        ret = 1;
    } else if (IsCompanionSlotFast(rawSlot)) {
        ret = 0;
    } else if (g_fnHasC4A) {
        ret = g_fnHasC4A(rawSlot);
    }
    g_companionGuardActive.fetch_sub(1, std::memory_order_acq_rel);
    return ret;
}

static void* AllocNearExecutablePage(uintptr_t centerAddr) {
    const uintptr_t gran = 0x10000ULL;
    const uintptr_t maxSpan = 0x60000000ULL; // 1.5 GB keeps all callsites within rel32
    const uintptr_t minAddr = (centerAddr > maxSpan + 0x100000ULL) ? (centerAddr - maxSpan) : 0x100000ULL;
    const uintptr_t maxAddr = centerAddr + maxSpan;
    for (uintptr_t probe = (centerAddr & ~(gran - 1)); probe < maxAddr; ) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<LPCVOID>(probe), &mbi, sizeof(mbi))) break;
        if (mbi.State == MEM_FREE && mbi.RegionSize >= gran) {
            uintptr_t cand = (reinterpret_cast<uintptr_t>(mbi.BaseAddress) + gran - 1) & ~(gran - 1);
            if (cand >= minAddr && cand + 0x1000ULL <= reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) {
                void* p = VirtualAlloc(reinterpret_cast<LPVOID>(cand), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
                if (p) return p;
            }
        }
        uintptr_t next = reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize;
        if (next <= probe) break;
        probe = next;
    }
    for (uintptr_t probe = (centerAddr & ~(gran - 1)); probe > minAddr; ) {
        uintptr_t back = (probe > gran) ? (probe - gran) : 0;
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<LPCVOID>(back), &mbi, sizeof(mbi))) break;
        if (mbi.State == MEM_FREE && mbi.RegionSize >= gran) {
            uintptr_t cand = (reinterpret_cast<uintptr_t>(mbi.BaseAddress) + gran - 1) & ~(gran - 1);
            if (cand >= minAddr && cand + 0x1000ULL <= reinterpret_cast<uintptr_t>(mbi.BaseAddress) + mbi.RegionSize) {
                void* p = VirtualAlloc(reinterpret_cast<LPVOID>(cand), 0x1000, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
                if (p) return p;
            }
        }
        uintptr_t base = reinterpret_cast<uintptr_t>(mbi.BaseAddress);
        if (base >= probe) break;
        probe = base;
    }
    return nullptr;
}

static uintptr_t EnsureCompanionSafeHasC4AStub() {
    if (g_companionGuardStub) return reinterpret_cast<uintptr_t>(g_companionGuardStub);
    if (!g_gameBase) return 0;
    void* page = AllocNearExecutablePage(g_gameBase + 0x02800000ULL);
    if (!page) {
        Log(1, "[PATCH:COMPANION-GUARD] Near stub alloc failed — falling back to raw HasPedWantedComp C4A");
        return 0;
    }
    uint8_t* code = static_cast<uint8_t*>(page);
    code[0] = 0xFF;
    code[1] = 0x25;
    std::memset(code + 2, 0, 4);
    const uint64_t fnAddr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&HookCompanionSafeHasC4A));
    std::memcpy(code + 6, &fnAddr, sizeof(fnAddr));
    FlushInstructionCache(GetCurrentProcess(), page, 14);
    g_companionGuardStub = page;
    Log(1, "[PATCH:COMPANION-GUARD] Allocated near stub at 0x%llX -> HookCompanionSafeHasC4A (0x%llX)",
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(page)),
        static_cast<unsigned long long>(fnAddr));
    return reinterpret_cast<uintptr_t>(page);
}

static void FreeCompanionSafeHasC4AStub() {
    if (!g_companionGuardStub) return;
    for (int i = 0; i < 200 && g_companionGuardActive.load(std::memory_order_acquire) > 0; ++i) {
        Sleep(1);
    }
    if (g_companionGuardActive.load(std::memory_order_acquire) == 0) {
        VirtualFree(g_companionGuardStub, 0, MEM_RELEASE);
        g_companionGuardStub = nullptr;
    }
}

static bool InstallCallRedirect(CallRedirectPatch& slot, const char* name,
                                uintptr_t ctxRva, uintptr_t callRva,
                                const uint8_t* expectedCtx, size_t expectedLen,
                                size_t callOffInCtx, uintptr_t origTargetRva,
                                const char* origTargetName, uintptr_t newTargetAddr,
                                const char* newTargetName) {
    if (slot.installed) return true;
    if (!g_gameBase || !newTargetAddr) return false;

    const uintptr_t ctxAddr  = g_gameBase + ctxRva;
    const uintptr_t callAddr = g_gameBase + callRva;

    uint8_t cur[32] = {};
    if (expectedLen > sizeof(cur) || callOffInCtx + 5 > expectedLen) {
        Log(1, "[PATCH:%s] Invalid expected context specification", name);
        return false;
    }
    if (!SafeRead(ctxAddr, cur, expectedLen)) {
        Log(1, "[PATCH:%s] Failed to read 0x%llX", name, (unsigned long long)ctxAddr);
        return false;
    }
    if (std::memcmp(cur, expectedCtx, expectedLen) != 0) {
        Log(1, "[PATCH:%s] Byte mismatch at 0x%llX — skipping redirect", name, (unsigned long long)ctxAddr);
        return false;
    }

    int64_t disp64 = static_cast<int64_t>(newTargetAddr) - static_cast<int64_t>(callAddr + 5);
    if (disp64 < INT32_MIN || disp64 > INT32_MAX) {
        Log(1, "[PATCH:%s] Displacement out of rel32 range", name);
        return false;
    }
    int32_t disp32 = static_cast<int32_t>(disp64);

    uint8_t newBytes[5] = { 0xE8 };
    std::memcpy(newBytes + 1, &disp32, 4);
    std::memcpy(slot.origBytes, cur + callOffInCtx, 5);

    slot.patchAddr = callAddr;
    if (!WriteCallsite5Atomic(name, callAddr, newBytes)) {
        slot.patchAddr = 0;
        Log(1, "[PATCH:%s] Failed to install redirect at 0x%llX", name, (unsigned long long)callAddr);
        return false;
    }
    slot.installed = true;
    Log(1, "[PATCH:%s] Redirected 0x%llX (RVA 0x%llX): %s (0x%llX) -> %s (0x%llX)",
        name, (unsigned long long)callAddr, (unsigned long long)callRva,
        origTargetName, (unsigned long long)(g_gameBase + origTargetRva),
        newTargetName ? newTargetName : "target", (unsigned long long)newTargetAddr);
    return true;
}

static void UninstallCallRedirect(CallRedirectPatch& slot, const char* name) {
    if (!slot.installed) return;
    if (!WriteCallsite5Atomic(name, slot.patchAddr, slot.origBytes)) {
        Log(1, "[PATCH:%s] FAILED to restore bytes at 0x%llX — keeping installed state for retry",
            name, (unsigned long long)slot.patchAddr);
        return; // installed stays true: never claim restored when bytes were not written
    }
    slot.installed = false;
    Log(1, "[PATCH:%s] Restored original bytes at 0x%llX", name, (unsigned long long)slot.patchAddr);
}

static bool WriteBytes2Atomic(const char* name, uintptr_t addr, const uint8_t bytes2[2]) {
    const size_t off8 = static_cast<size_t>(addr & 7u);
    if (off8 + 2u > 8u) {
        Log(1, "[PATCH:%s] Address 0x%llX crosses 8-byte boundary; refusing non-atomic write",
            name, (unsigned long long)addr);
        return false;
    }
    const uintptr_t aligned8 = addr & ~static_cast<uintptr_t>(7u);
    uint64_t oldBlock = 0;
    if (!SafeRead(aligned8, &oldBlock, sizeof(oldBlock))) {
        Log(1, "[PATCH:%s] Failed to read 8-byte block at 0x%llX", name, (unsigned long long)aligned8);
        return false;
    }
    uint8_t updated[8];
    std::memcpy(updated, &oldBlock, sizeof(updated));
    std::memcpy(updated + off8, bytes2, 2);
    uint64_t newBlock = 0;
    std::memcpy(&newBlock, updated, sizeof(newBlock));

    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<LPVOID>(aligned8), sizeof(newBlock),
                        PAGE_EXECUTE_READWRITE, &oldProt)) {
        Log(1, "[PATCH:%s] VirtualProtect failed at 0x%llX", name, (unsigned long long)aligned8);
        return false;
    }
    __atomic_store_n(reinterpret_cast<uint64_t*>(aligned8), newBlock, __ATOMIC_SEQ_CST);
    FlushInstructionCache(g_hSelf, reinterpret_cast<LPCVOID>(addr), 2);
    DWORD dummy = 0;
    VirtualProtect(reinterpret_cast<LPVOID>(aligned8), sizeof(newBlock), oldProt, &dummy);
    return true;
}

static bool InstallNop2Patch(Nop2Patch& slot, const char* name,
                             uintptr_t ctxRva, uintptr_t patchRva,
                             const uint8_t* expectedCtx, size_t expectedLen,
                             size_t patchOffInCtx) {
    if (slot.installed) return true;
    if (!g_gameBase) return false;
    const uintptr_t ctxAddr   = g_gameBase + ctxRva;
    const uintptr_t patchAddr = g_gameBase + patchRva;
    uint8_t cur[32] = {};
    if (expectedLen > sizeof(cur) || patchOffInCtx + 2 > expectedLen) {
        Log(1, "[PATCH:%s] Invalid expected context specification", name);
        return false;
    }
    if (!SafeRead(ctxAddr, cur, expectedLen)) {
        Log(1, "[PATCH:%s] Failed to read 0x%llX", name, (unsigned long long)ctxAddr);
        return false;
    }
    if (std::memcmp(cur, expectedCtx, expectedLen) != 0) {
        Log(1, "[PATCH:%s] Byte mismatch at 0x%llX — skipping patch", name, (unsigned long long)ctxAddr);
        return false;
    }
    std::memcpy(slot.origBytes, cur + patchOffInCtx, 2);
    const uint8_t nops[2] = { 0x90, 0x90 };
    slot.patchAddr = patchAddr;
    if (!WriteBytes2Atomic(name, patchAddr, nops)) {
        slot.patchAddr = 0;
        Log(1, "[PATCH:%s] Failed to install patch at 0x%llX", name, (unsigned long long)patchAddr);
        return false;
    }
    slot.installed = true;
    Log(1, "[PATCH:%s] NOP'd 2-byte NPC radius gate at 0x%llX (RVA 0x%llX)",
        name, (unsigned long long)patchAddr, (unsigned long long)patchRva);
    return true;
}

static void UninstallNop2Patch(Nop2Patch& slot, const char* name) {
    if (!slot.installed) return;
    if (!WriteBytes2Atomic(name, slot.patchAddr, slot.origBytes)) {
        Log(1, "[PATCH:%s] FAILED to restore bytes at 0x%llX — keeping installed state for retry",
            name, (unsigned long long)slot.patchAddr);
        return;
    }
    slot.installed = false;
    Log(1, "[PATCH:%s] Restored original bytes at 0x%llX", name, (unsigned long long)slot.patchAddr);
}

static void HookEnqueuePedThreat(void* suspectPed, void* witnessPed, int reqState, uint8_t isCop) {
    g_enqueueHookActive.fetch_add(1, std::memory_order_acq_rel);
    if (g_threatClampActive.load(std::memory_order_acquire) &&
        suspectPed != nullptr && reqState >= 3 && isCop == 0) {
        const uintptr_t pedAddr = reinterpret_cast<uintptr_t>(suspectPed);
        // Engine thread: read live CPed / C4A fields directly (never call fast_mem from engine threads).
        if (!entity_script_guard::IsBlockedScriptPedDirect(pedAddr, g_cfg.filterPop7Peds != 0)) {
            const uint32_t rawSlot = *reinterpret_cast<const uint32_t*>(pedAddr + 0x9C);
            if (rawSlot != 0 && !(g_fnIsLocalPlayer && g_fnIsLocalPlayer(rawSlot)) &&
                !IsCompanionSlotFast(rawSlot)) {
                void* c4a = g_fnGetC4A ? g_fnGetC4A(rawSlot) : nullptr;
                if (c4a) {
                    const uintptr_t c4aAddr = reinterpret_cast<uintptr_t>(c4a);
                    const int32_t  c4aWL  = *reinterpret_cast<const int32_t*>(c4aAddr + 0x5F2C);
                    const uint32_t c4aF10 = *reinterpret_cast<const uint32_t*>(c4aAddr + 0x10);
                    const uint32_t slot   = rawSlot & 0x1FFFFu;
                    const bool armed = (slot < 1024u) ? g_slotArmedFirearm[slot].load(std::memory_order_relaxed) : false;
                    if (c4aWL >= 0 && c4aWL <= 1 && (c4aF10 & 0x20u) == 0 && !armed) {
                        const int origReq = reqState;
                        reqState = 2;
                        if (slot < 1024u) {
                            DWORD now = GetTickCount();
                            DWORD prev = g_slotClampLogMs[slot].load(std::memory_order_relaxed);
                            if (prev == 0 || (now - prev) >= 2000u) {
                                g_slotClampLogMs[slot].store(now, std::memory_order_relaxed);
                                Log(1, "[THREAT-CLAMP] slot=%u req=%d->2 isCop=%u c4aWL=%d f10=0x%08X armed=0",
                                    slot, origReq, static_cast<unsigned>(isCop), c4aWL, c4aF10);
                            }
                        }
                    }
                }
            }
        }
    }
    if (g_origEnqueuePedThreat) {
        g_origEnqueuePedThreat(suspectPed, witnessPed, reqState, isCop);
    }
    g_enqueueHookActive.fetch_sub(1, std::memory_order_acq_rel);
}

static bool InstallEnqueueThreatHook() {
    if (g_enqueueHookInstalled || g_gameBase == 0 || g_cfg.clamp1StarNonLethal == 0) return g_enqueueHookInstalled;
    const uintptr_t target = g_gameBase + RVA_ENQUEUE_PED_THREAT;
    if (std::memcmp(reinterpret_cast<const void*>(target), EXPECTED_ENQUEUE_PROLOGUE, sizeof(EXPECTED_ENQUEUE_PROLOGUE)) != 0) {
        Log(1, "[HOOK:THREAT-CLAMP] Prologue mismatch at 0x%llX (RVA 0x%llX) — skipped",
            static_cast<unsigned long long>(target), static_cast<unsigned long long>(RVA_ENQUEUE_PED_THREAT));
        return false;
    }
    void* tramp = VirtualAlloc(nullptr, 64, MEM_COMMIT | MEM_RESERVE, PAGE_EXECUTE_READWRITE);
    if (!tramp) {
        Log(1, "[HOOK:THREAT-CLAMP] VirtualAlloc failed (err=%lu)", GetLastError());
        return false;
    }
    uint8_t* t = static_cast<uint8_t*>(tramp);
    std::memcpy(t, EXPECTED_ENQUEUE_PROLOGUE, 15);
    t[15] = 0xFF;
    t[16] = 0x25;
    std::memset(t + 17, 0, 4);
    const uint64_t retAddr = static_cast<uint64_t>(target + 15);
    std::memcpy(t + 21, &retAddr, sizeof(retAddr));
    FlushInstructionCache(GetCurrentProcess(), tramp, 29);

    g_origEnqueuePedThreat = reinterpret_cast<FnEnqueuePedThreat>(tramp);
    g_enqueueTrampoline = tramp;

    uint8_t patch[15];
    patch[0] = 0xFF;
    patch[1] = 0x25;
    std::memset(patch + 2, 0, 4);
    const uint64_t hookAddr = static_cast<uint64_t>(reinterpret_cast<uintptr_t>(&HookEnqueuePedThreat));
    std::memcpy(patch + 6, &hookAddr, sizeof(hookAddr));
    patch[14] = 0x90;

    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<LPVOID>(target), sizeof(patch), PAGE_EXECUTE_READWRITE, &oldProt)) {
        Log(1, "[HOOK:THREAT-CLAMP] VirtualProtect failed (err=%lu)", GetLastError());
        VirtualFree(tramp, 0, MEM_RELEASE);
        g_enqueueTrampoline = nullptr;
        g_origEnqueuePedThreat = nullptr;
        return false;
    }
    std::memcpy(reinterpret_cast<void*>(target), patch, sizeof(patch));
    DWORD dummy = 0;
    VirtualProtect(reinterpret_cast<LPVOID>(target), sizeof(patch), oldProt, &dummy);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(target), sizeof(patch));

    g_enqueueHookInstalled = true;
    g_threatClampActive.store(true, std::memory_order_release);
    Log(1, "[HOOK:THREAT-CLAMP] Installed EnqueuePedThreat hook at 0x%llX (RVA 0x%llX, tramp=0x%llX)",
        static_cast<unsigned long long>(target), static_cast<unsigned long long>(RVA_ENQUEUE_PED_THREAT),
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(tramp)));
    return true;
}

static void UninstallEnqueueThreatHook() {
    g_threatClampActive.store(false, std::memory_order_release);
    if (!g_enqueueHookInstalled) return;
    const uintptr_t target = g_gameBase + RVA_ENQUEUE_PED_THREAT;
    DWORD oldProt = 0;
    if (VirtualProtect(reinterpret_cast<LPVOID>(target), sizeof(EXPECTED_ENQUEUE_PROLOGUE), PAGE_EXECUTE_READWRITE, &oldProt)) {
        std::memcpy(reinterpret_cast<void*>(target), EXPECTED_ENQUEUE_PROLOGUE, sizeof(EXPECTED_ENQUEUE_PROLOGUE));
        DWORD dummy = 0;
        VirtualProtect(reinterpret_cast<LPVOID>(target), sizeof(EXPECTED_ENQUEUE_PROLOGUE), oldProt, &dummy);
        FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(target), sizeof(EXPECTED_ENQUEUE_PROLOGUE));
    }
    for (int i = 0; i < 200 && g_enqueueHookActive.load(std::memory_order_acquire) > 0; ++i) {
        Sleep(1);
    }
    if (g_enqueueTrampoline && g_enqueueHookActive.load(std::memory_order_acquire) == 0) {
        VirtualFree(g_enqueueTrampoline, 0, MEM_RELEASE);
        g_enqueueTrampoline = nullptr;
    }
    g_origEnqueuePedThreat = nullptr;
    g_enqueueHookInstalled = false;
    Log(1, "[HOOK:THREAT-CLAMP] Restored EnqueuePedThreat prologue at 0x%llX", static_cast<unsigned long long>(target));
}

static __attribute__((noinline)) bool InstallAllEnginePatches() {
    bool allOk = true;
    uintptr_t targetAddr = EnsureCompanionSafeHasC4AStub();
    const char* targetName = "CompanionSafeHasC4A";
    if (!targetAddr) {
        targetAddr = g_gameBase + RVA_HAS_PED_C4A;
        targetName = "HasPedWantedComp C4A";
    }
    if (g_cfg.enableWitnessFeedPatch) {
        if (!InstallCallRedirect(g_witnessFeedPatch, "WITNESS",
                                 RVA_WITNESS_FEED_CONTEXT, RVA_WITNESS_FEED_CALLSITE,
                                 EXPECTED_WITNESS_CONTEXT, sizeof(EXPECTED_WITNESS_CONTEXT), 2,
                                 RVA_IS_LOCAL_PLAYER, "IsLocalPlayer", targetAddr, targetName)) {
            allOk = false;
        }
    }
    if (g_cfg.enablePoliceRecogPatches) {
        if (!InstallCallRedirect(g_recogEventPatch, "RECOG-EVENT",
                                 RVA_RECOG_EVENT_CONTEXT, RVA_RECOG_EVENT_CALLSITE,
                                 EXPECTED_RECOG_EVENT_CONTEXT, sizeof(EXPECTED_RECOG_EVENT_CONTEXT), 8,
                                 RVA_IS_PLAYER_PED, "IsPlayerPed", targetAddr, targetName)) {
            allOk = false;
        }
        if (!InstallCallRedirect(g_recogSightCntPatch, "RECOG-SIGHT",
                                 RVA_RECOG_SIGHTCNT_CONTEXT, RVA_RECOG_SIGHTCNT_CALLSITE,
                                 EXPECTED_RECOG_SIGHTCNT_CONTEXT, sizeof(EXPECTED_RECOG_SIGHTCNT_CONTEXT), 7,
                                 RVA_IS_LOCAL_PLAYER, "IsLocalPlayer", targetAddr, targetName)) {
            allOk = false;
        }
        if (!InstallCallRedirect(g_recogPhase2Patch, "RECOG-PHASE2",
                                 RVA_RECOG_PHASE2_CONTEXT, RVA_RECOG_PHASE2_CALLSITE,
                                 EXPECTED_RECOG_PHASE2_CONTEXT, sizeof(EXPECTED_RECOG_PHASE2_CONTEXT), 11,
                                 RVA_IS_PLAYER_PED, "IsPlayerPed", targetAddr, targetName)) {
            allOk = false;
        }
        if (!InstallCallRedirect(g_recogPhase2FootPatch, "RECOG-PHASE2-FOOT",
                                 RVA_RECOG_PHASE2_FOOT_CONTEXT, RVA_RECOG_PHASE2_FOOT_CALLSITE,
                                 EXPECTED_RECOG_PHASE2_FOOT_CONTEXT, sizeof(EXPECTED_RECOG_PHASE2_FOOT_CONTEXT), 8,
                                 RVA_IS_PLAYER_PED, "IsPlayerPed", targetAddr, targetName)) {
            allOk = false;
        }
        if (!InstallCallRedirect(g_recogPhase2DistPatch, "RECOG-PHASE2-DIST",
                                 RVA_RECOG_PHASE2_DIST_CONTEXT, RVA_RECOG_PHASE2_DIST_CALLSITE,
                                 EXPECTED_RECOG_PHASE2_DIST_CONTEXT, sizeof(EXPECTED_RECOG_PHASE2_DIST_CONTEXT), 11,
                                 RVA_IS_PLAYER_PED, "IsPlayerPed", targetAddr, targetName)) {
            allOk = false;
        }
        if (!InstallCallRedirect(g_recogPhase2VehPatch, "RECOG-PHASE2-VEH",
                                 RVA_RECOG_PHASE2_VEH_CONTEXT, RVA_RECOG_PHASE2_VEH_CALLSITE,
                                 EXPECTED_RECOG_PHASE2_VEH_CONTEXT, sizeof(EXPECTED_RECOG_PHASE2_VEH_CONTEXT), 8,
                                 RVA_IS_PLAYER_PED, "IsPlayerPed", targetAddr, targetName)) {
            allOk = false;
        }
    }
    if (g_cfg.enableNpcDynamicRadiusPatch) {
        if (!InstallNop2Patch(g_npcInnerRadiusPatch, "NPC-RADIUS-IN",
                              RVA_NPC_INNER_RADIUS_CTX, RVA_NPC_INNER_RADIUS_PATCH,
                              EXPECTED_NPC_RADIUS_GATE_CTX, sizeof(EXPECTED_NPC_RADIUS_GATE_CTX), 9)) {
            allOk = false;
        }
        if (!InstallNop2Patch(g_npcOuterRadiusPatch, "NPC-RADIUS-OUT",
                              RVA_NPC_OUTER_RADIUS_CTX, RVA_NPC_OUTER_RADIUS_PATCH,
                              EXPECTED_NPC_RADIUS_GATE_CTX, sizeof(EXPECTED_NPC_RADIUS_GATE_CTX), 9)) {
            allOk = false;
        }
    }
    return allOk;
}

static __attribute__((noinline)) void UninstallAllEnginePatches() {
    UninstallNop2Patch(g_npcOuterRadiusPatch, "NPC-RADIUS-OUT");
    UninstallNop2Patch(g_npcInnerRadiusPatch, "NPC-RADIUS-IN");
    UninstallCallRedirect(g_recogPhase2VehPatch, "RECOG-PHASE2-VEH");
    UninstallCallRedirect(g_recogPhase2DistPatch, "RECOG-PHASE2-DIST");
    UninstallCallRedirect(g_recogPhase2FootPatch, "RECOG-PHASE2-FOOT");
    UninstallCallRedirect(g_recogPhase2Patch, "RECOG-PHASE2");
    UninstallCallRedirect(g_recogSightCntPatch, "RECOG-SIGHT");
    UninstallCallRedirect(g_recogEventPatch, "RECOG-EVENT");
    UninstallCallRedirect(g_witnessFeedPatch, "WITNESS");
}

static bool AnyEnginePatchInstalled() {
    return g_witnessFeedPatch.installed ||
           g_recogEventPatch.installed ||
           g_recogSightCntPatch.installed ||
           g_recogPhase2Patch.installed ||
           g_recogPhase2FootPatch.installed ||
           g_recogPhase2DistPatch.installed ||
           g_recogPhase2VehPatch.installed ||
           g_npcInnerRadiusPatch.installed ||
           g_npcOuterRadiusPatch.installed;
}

// ============================================================================
// Pool Helpers (Dynamically Read at Runtime)
// ============================================================================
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

static bool ReadC4APoolUsage(uint32_t& outUsed, uint32_t& outCap) {
    outUsed = 0;
    outCap  = 0;
    PoolMeta mp{};
    if (!ReadPoolMeta(RVA_C4A_POOL, mp)) return false;
    outCap = mp.count;
    // Notice 0x3FECAA0 uses uint32 flags array at +0x28 with mask at +0x30:
    // entry is occupied when (~flags[i] & mask) == 0
    for (uint32_t i = 0; i < mp.count; ++i) {
        uint32_t f = 0;
        if (SafeReadT(mp.flags + static_cast<uintptr_t>(i) * 4, f)) {
            if ((~f & mp.mask) == 0) ++outUsed;
        }
    }
    return true;
}

static int CountActiveLawIncidents(bool excludePlayer = false, uint32_t playerRaw = 0) {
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
            // [zone+0xB26E] bit 2 (0x04) clears as soon as the suspect escapes / wanted ends,
            // while the CLawIncident pool slot lingers in cooldown (state==1, b26e=0x31/0x21).
            if (lp.stride >= 0xB270) {
                uint8_t b26e = 0;
                if (!SafeReadT(zone + 0xB26Eu, b26e) || (b26e & 0x04u) == 0u) continue;
            }
            if (excludePlayer) {
                uint32_t susHandle = 0;
                if (SafeReadT(zone + 0x2A78, susHandle) && susHandle != 0) {
                    if ((g_fnIsLocalPlayer && g_fnIsLocalPlayer(susHandle)) ||
                        (playerRaw != 0 && susHandle == playerRaw)) {
                        continue;
                    }
                }
            }
            ++active;
        }
    }
    return active;
}

static uintptr_t FindActiveLawIncidentForSuspect(uint32_t rawSlot, uint32_t slot) {
    PoolMeta lp{};
    if (!ReadPoolMeta(RVA_LAW_INCIDENT_POOL, lp)) return 0;
    if (lp.stride < 0xB270) return 0;
    uintptr_t fallbackZone = 0;
    for (uint32_t i = 0; i < lp.count; ++i) {
        if (lp.flags > 0x10000ULL && lp.mask != 0) {
            uint32_t fl = 0;
            if (!SafeReadT(lp.flags + static_cast<uintptr_t>(i) * 4, fl)) continue;
            if ((fl & lp.mask) != lp.mask) continue;
        }
        uintptr_t zone = lp.base + static_cast<uintptr_t>(i) * lp.stride;
        int32_t state = 0;
        if (!SafeReadT(zone + 0x2B58, state) || state != 1) continue;
        uint8_t b26e = 0;
        if (!SafeReadT(zone + 0xB26Eu, b26e) || (b26e & 0x04u) == 0u) continue;
        uint32_t susHandle = 0;
        if (!SafeReadT(zone + 0x2A78, susHandle)) continue;
        if (susHandle == rawSlot) return zone;
        if (fallbackZone == 0 && (susHandle & 0x1FFFFu) == slot) fallbackZone = zone;
    }
    return fallbackZone;
}

// ============================================================================
// Crime Types & Per-Ped Tracking
// ============================================================================
enum CrimeKind : uint8_t {
    CRIME_NONE         = 0,
    CRIME_MELEE        = 1,
    CRIME_CARJACK      = 2,
    CRIME_ARMED_COMBAT = 3,
    CRIME_SHOOTING     = 4
};

static const char* CrimeName(CrimeKind k) {
    switch (k) {
        case CRIME_SHOOTING:     return "SHOOTING";
        case CRIME_ARMED_COMBAT: return "ARMED_COMBAT";
        case CRIME_CARJACK:      return "CARJACK";
        case CRIME_MELEE:        return "MELEE";
        default:                 return "NONE";
    }
}

static const char* CrimeDetailZh(CrimeKind k) {
    switch (k) {
        case CRIME_SHOOTING:     return "路人举报了NPC枪击";
        case CRIME_ARMED_COMBAT: return "路人举报了NPC交火";
        case CRIME_CARJACK:      return "路人举报了NPC劫车";
        case CRIME_MELEE:        return "路人举报了NPC斗殴";
        default:                 return "路人举报了NPC犯罪";
    }
}

static const char* CrimeDetailEn(CrimeKind k) {
    switch (k) {
        case CRIME_SHOOTING:     return "Civilian reported NPC gunfire";
        case CRIME_ARMED_COMBAT: return "Civilian reported NPC shootout";
        case CRIME_CARJACK:      return "Civilian reported NPC carjacking";
        case CRIME_MELEE:        return "Civilian reported NPC fight";
        default:                 return "Civilian reported NPC crime";
    }
}

static game_lang::Tracker g_lang;

static bool RefreshGameLanguage(ULONGLONG now, bool force = false) {
    if (g_lang.Update(now, g_gameBase, vh::nativeInit, vh::nativeCall, force)) {
        Log(1, "[LANG] hash=0x%08X iso='%s' -> %s",
            g_lang.lastHash, g_lang.lastIso, g_lang.IsChinese() ? "zh" : "en");
        return true;
    }
    return false;
}

// ============================================================================
// HUD Alert Notification ("他人犯罪行为已被上报" / "NPC Crime Reported")
//   - notify_mode=1: Native GTA VI HUD notice via ViceHook hudNotice
//     (renders inside the game's Scaleform/GFx HUD even under frame-gen safe mode)
//   - notify_mode=0: Off
// ============================================================================
static DWORD g_lastNotifyTriggerMs = 0;

static void TriggerCrimeReportedAlert(CrimeKind crime, DWORD now) {
    if (g_cfg.notifyMode == 0 || vh::hudNotice == nullptr) return;
    if (g_lastNotifyTriggerMs != 0 &&
        (now - g_lastNotifyTriggerMs) < static_cast<DWORD>(g_cfg.notifyCooldownMs)) {
        return;
    }
    g_lastNotifyTriggerMs = now;
    RefreshGameLanguage(GetTickCount64(), !g_lang.initialized);
    const bool isZh = g_lang.IsChinese();
    const char* title = isZh ? "他人犯罪行为已被上报" : "NPC Crime Reported";
    const char* detail = isZh ? CrimeDetailZh(crime) : CrimeDetailEn(crime);

    char msg[160] = {};
    if (g_cfg.notifyShowDetail != 0 && crime != CRIME_NONE) {
        std::snprintf(msg, sizeof(msg), isZh ? "%s（%s）" : "%s (%s)", title, detail);
    } else {
        std::snprintf(msg, sizeof(msg), "%s", title);
    }

    float durSec = static_cast<float>(g_cfg.notifyDurationMs) / 1000.0f;
    if (durSec < 1.0f) durSec = 1.0f;
    if (durSec > 15.0f) durSec = 15.0f;
    int reqType  = (g_cfg.notifyHudType == 4) ? 4 : 11;
    int usedType = reqType;
    uint32_t msgId = vh::hudNotice(reqType, msg, durSec);
    if (msgId == 0) {
        int altType = (reqType == 11) ? 4 : 11;
        msgId = vh::hudNotice(altType, msg, durSec);
        usedType = altType;
    }
    if (msgId != 0) {
        Log(1, "[ALERT] Native HUD notice (type=%d id=%u dur=%.1fs): %s (%s)",
            usedType, msgId, durSec, msg, CrimeName(crime));
    } else {
        Log(1, "[ALERT] Native hudNotice returned 0 (types 11/4): %s (%s)", msg, CrimeName(crime));
    }
}

static int StarsForCrime(CrimeKind k) {
    switch (k) {
        case CRIME_SHOOTING:
        case CRIME_ARMED_COMBAT: return g_cfg.starsShooting;
        case CRIME_CARJACK:      return g_cfg.starsCarjack;
        case CRIME_MELEE:        return g_cfg.starsMelee;
        default:                 return 1;
    }
}

static uint32_t CrimeHashForKind(CrimeKind k, bool* outLethal = nullptr) {
    bool lethal = (k == CRIME_SHOOTING || k == CRIME_ARMED_COMBAT);
    if (outLethal) *outLethal = lethal;
    return lethal ? HASH_CRIME_ATTEMPTED_MURDER : HASH_CRIME_UNARMED_ASSAULT;
}

struct PedSnap {
    uint32_t  slot          = 0;
    uint32_t  rawSlot       = 0;
    uintptr_t pedObj        = 0;
    EntityRef ref           = {0, 0};
    float     x = 0.0f, y = 0.0f, z = 0.0f;
    uint32_t  relCur        = 0;
    uint32_t  relDef        = 0;
    int       lawOrderState = 0;
    bool      isCop         = false;
    bool      hasC4A        = false;
    bool      isScriptPed   = false;
    bool      inMeleePass2  = false; // True only when Pass 1 saw on-foot unarmed melee without matched target
    CrimeKind crime         = CRIME_NONE;
};

struct CriminalTrack {
    EntityRef ref{};
    bool      attachedByMod      = false;
    bool      nativeLogged       = false;
    bool      nativeAlerted      = false;
    CrimeKind pendingCrime       = CRIME_NONE;
    CrimeKind lastCrimeKind      = CRIME_NONE;
    DWORD     meleeFirstSeenMs   = 0;
    DWORD     meleeLastSeenMs    = 0;
    uint32_t  meleeTicks         = 0;
    DWORD     firstWitnessMs     = 0;
    DWORD     chosenDelayMs      = 0;     // Per-sighting rolled delay in [reportDelayMinMs, reportDelayMaxMs]
    DWORD     witnessDeclineUntilMs = 0;  // Suppress re-rolling until this time after a failed probability roll
    CrimeKind declinedCrime      = CRIME_NONE; // Crime severity that was declined
    static constexpr int MAX_WITNESS_REFS = 4;
    EntityRef witnessRefs[MAX_WITNESS_REFS] = {}; // Witnesses present at crime scene (kept alive across fleeing countdown)
    int       witnessRefCount    = 0;
    DWORD     lastCrimeMs        = 0;
    DWORD     lastFallbackMs     = 0;
    uint32_t  fallbackReports    = 0;
    DWORD     lastSpotAssistMs   = 0;
    uint32_t  spotAssistCount    = 0;
    DWORD     lastRecogDiagMs    = 0;
    DWORD     lastRecogSyncMs    = 0;
    uintptr_t initSpotIncAddr    = 0;     // Active CLawIncident* currently tracked for initial-spot hold
    bool      everSpottedByCop   = false; // Latched true after first genuine cop sighting in this incident
    bool      initSpotHoldActive = false; // True while holding spotted state prior to first real cop sighting
    DWORD     lastInitialSpotMs  = 0;
    uint32_t  initSpotRefreshes  = 0;
};

static constexpr int MAX_PEDS  = 640;
static constexpr int MAX_SLOTS = 1024;

struct PedHealthTrack {
    EntityRef ref{};
    int       lastHp    = 0;
    int       recentDmg = 0;
    DWORD     lastDmgMs = 0;
};
static PedHealthTrack g_hpTrack[MAX_SLOTS] = {};
static PedHealthTrack g_playerHpTrack{};

static bool UpdatePedHealthTrack(PedHealthTrack& t, const EntityRef& ref, int curHp, DWORD now) {
    if (t.ref != ref) {
        t.ref       = ref;
        t.lastHp    = curHp;
        t.recentDmg = 0;
        t.lastDmgMs = 0;
        return true;
    }
    if (curHp < t.lastHp) {
        int drop = t.lastHp - curHp;
        if (t.lastDmgMs == 0 || (now - t.lastDmgMs) > 3000u) t.recentDmg = drop;
        else t.recentDmg += drop;
        t.lastDmgMs = now;
        t.lastHp    = curHp;
    } else if (curHp > t.lastHp) {
        t.lastHp = curHp;
    } else if (t.lastDmgMs != 0 && (now - t.lastDmgMs) > 3000u) {
        t.recentDmg = 0;
        t.lastDmgMs = 0;
    }
    return false;
}

static bool VerifyRealMeleeDamage(const EntityRef& victimRef, uint32_t slotHint,
                                  const EntityRef& playerPed, DWORD now, bool victimDeadOrDying) {
    if (victimDeadOrDying || g_cfg.meleeMinDamage <= 0) return true;
    int curHp = GetEntityHealth(victimRef);
    PedHealthTrack* ht = nullptr;
    if (playerPed.Valid() && victimRef == playerPed) {
        ht = &g_playerHpTrack;
    } else if (slotHint < MAX_SLOTS) {
        ht = &g_hpTrack[slotHint];
    } else if (g_fnResolve) {
        EntityRef copy = victimRef;
        uintptr_t obj = g_fnResolve(&copy);
        uint32_t rawSlot = 0;
        if (obj > 0x10000ULL && SafeReadT(obj + 0x9C, rawSlot)) {
            uint32_t sIdx = rawSlot & 0x1FFFFu;
            if (sIdx < MAX_SLOTS) ht = &g_hpTrack[sIdx];
        }
    }
    if (ht != nullptr) {
        bool firstSeen = UpdatePedHealthTrack(*ht, victimRef, curHp, now);
        if (!firstSeen) return (ht->recentDmg >= g_cfg.meleeMinDamage);
    }
    int maxHp = GetPedMaxHealth(victimRef);
    return (maxHp > 0 && curHp > 0 && (maxHp - curHp) >= g_cfg.meleeMinDamage);
}

static PedSnap       g_snaps[MAX_PEDS];
static CriminalTrack g_track[MAX_SLOTS];

// ============================================================================
// Dynamic Wanted-Zone Map Blip Controller (v1.12.2)
//   - Introspects BOTH live engine tables:
//       1) fwuiAreaBlipStyle (g_gameBase + 0x07BC67E8, count u16 @ 0x07BC67F0, stride 0xB0)
//       2) BlipStyle/Modifier (g_gameBase + 0x0999AA00, count u16 @ 0x0999AA08, stride 0x28)
//          scanning for AreaBlipStyleComp (vtable RVA 0x06318F90, hash @ +0x08).
//   - Picks an area-capable style and skips color modifiers whose exclusiveGroup
//     matches the style/area modifier so color overrides never evict the circle.
//   - Wanted, not seen by cops: solid blue, stationary at initial / last-seen coords.
//   - Seen by cops: flashes red/blue (or blue/objective|hidden fallback) and tracks NPC.
//   - Lost sight (after grace): returns to solid blue and freezes at last-seen coords.
//   - Cuffed / dead / no longer wanted / suspend / exit: removed cleanly.
// ============================================================================
static constexpr uint32_t HASH_PLAYER_WANTED_STYLE_PRIMARY = 0x914F7B04u; // Player native red-blue flashing wanted circle (areaStyle=0xA1446A84)
static constexpr uint32_t HASH_PLAYER_WANTED_STYLE_SEARCH  = 0xBA51183Du; // Player native outer search circle (areaStyle=0x499D7583, paired with 0x291894AD)
static constexpr uint32_t HASH_PLAYER_WANTED_MOD_SEARCH    = 0x291894ADu; // Native player search/evading modifier (applied to 0xBA51183D outer & 0x914F7B04 inner)
static constexpr uint32_t HASH_NPC_INCIDENT_STYLE_DEFAULT  = 0x3ED1133Eu; // Engine's default stationary NPC crime-scene blip

struct WantedZoneBlip {
    EntityRef ref{};
    uint32_t  slot             = 0;
    int32_t   blip             = 0;     // Outer ring (0x3ED1133E -> 0x914F7B04) or fallback radius blip
    int32_t   innerBlip        = 0;     // Inner ring (0x3ED1133E -> 0x914F7B04 red-blue flashing)
    int32_t   starBlip         = 0;
    int       starLevel        = 0;
    uint32_t  styleHash        = 0;
    uint32_t  activeMod        = 0;
    int       activeColorState = -1;    // -1=unset, 0=blue, 1=red
    bool      spotted          = false;
    bool      flashRed         = false;
    DWORD     lastSpottedMs    = 0;
    DWORD     lastFlashMs      = 0;
    float     lastX            = 0.0f;
    float     lastY            = 0.0f;
    float     lastZ            = 0.0f;
    float     lastRadius       = 0.0f;  // Outer ring radius
    float     lastInnerRadius  = 0.0f;  // Inner red-blue ring radius
    float     targetRadius      = 0.0f; // Real engine outer radius target
    float     targetInnerRadius = 0.0f; // Real engine inner radius target
    DWORD     lastRadiusTickMs  = 0;    // Timestamp for smooth radius interpolation
    bool      loggedBlipIcon   = false;
    uint32_t  initIncTime      = 0;     // Engine last-known timestamp when blip was created
    uint32_t  lastIncTime      = 0;     // Most recently observed engine last-known timestamp
    float     lastIncX         = 0.0f;  // Most recently observed engine last-known coords
    float     lastIncY         = 0.0f;
    float     lastIncZ         = 0.0f;
    bool      hasLastIncPos    = false;
};
static constexpr int MAX_WANTED_BLIPS = 8;
static WantedZoneBlip g_zoneBlips[MAX_WANTED_BLIPS] = {};
static constexpr int MAX_SUPPRESSED_NATIVE_BLIPS = 16;
static int32_t        g_suppressedNativeBlips[MAX_SUPPRESSED_NATIVE_BLIPS] = {};
struct AlertedIncidentEntry {
    EntityRef ref{};
    uintptr_t incAddr   = 0;
    DWORD     alertedMs = 0;
};
static constexpr int MAX_ALERTED_INCIDENTS = 8;
static AlertedIncidentEntry g_alertedIncidents[MAX_ALERTED_INCIDENTS] = {};
static int                  g_alertedIncidentNext = 0;

static bool HasAlertedIncident(const EntityRef& ref, uintptr_t incAddr, DWORD now) {
    for (int i = 0; i < MAX_ALERTED_INCIDENTS; ++i) {
        const AlertedIncidentEntry& e = g_alertedIncidents[i];
        if (e.ref == ref && ((incAddr != 0u && e.incAddr == incAddr) || (now - e.alertedMs) < 120000u)) {
            return true;
        }
    }
    return false;
}

static void MarkAlertedIncident(const EntityRef& ref, uintptr_t incAddr, DWORD now) {
    for (int i = 0; i < MAX_ALERTED_INCIDENTS; ++i) {
        AlertedIncidentEntry& e = g_alertedIncidents[i];
        if (e.ref == ref && (incAddr == 0u || e.incAddr == incAddr || e.incAddr == 0u)) {
            e.incAddr   = (incAddr != 0u) ? incAddr : e.incAddr;
            e.alertedMs = now;
            return;
        }
    }
    AlertedIncidentEntry& dst = g_alertedIncidents[g_alertedIncidentNext % MAX_ALERTED_INCIDENTS];
    ++g_alertedIncidentNext;
    dst.ref       = ref;
    dst.incAddr   = incAddr;
    dst.alertedMs = now;
}

static void ClearAlertedIncidents() {
    for (int i = 0; i < MAX_ALERTED_INCIDENTS; ++i) {
        g_alertedIncidents[i] = AlertedIncidentEntry{};
    }
    g_alertedIncidentNext = 0;
}
static bool           g_blipStylesResolved          = false;
static bool           g_blipStyleTableReadable      = false;
static uint32_t       g_resolvedRadiusBlipStyle     = HASH_BLIP_STYLE_AREA;
static uint32_t       g_resolvedAreaMod             = 0u;
static uint32_t       g_resolvedBlueMod             = 0u;
static uint32_t       g_resolvedRedMod              = 0u;
static bool           g_loggedBlipColors            = false;

// Tagless pure-colour area modifier (0x2CB39D87: comps=1, mask=0x00, zero faction/friendly label)
// + VISE GameUI hover labels ("搜索中"/"Searching", "追捕中"/"In Pursuit")
static constexpr uint32_t HASH_BLIP_MOD_PURE_COLOR  = 0x2CB39D87u;
static constexpr uint32_t WANTED_BLUE_RGB           = 0x265CD4u; // Royal police blue
static constexpr uint32_t WANTED_RED_RGB            = 0xD23034u; // Crimson police red
static uintptr_t      g_pureColorCompAddr           = 0;
static uint32_t       g_origPureColorVal            = 0u;
static uint8_t        g_origPureColorRaw            = 0u;
static bool           g_pureColorPatched            = false;
using GetGameUiApiFn = int (VISE_CALL*)(vise_gameui_api_v1*, uint32_t);
static vise_gameui_api_v1 g_viseUi{};
static bool           g_viseUiBound                 = false;
static bool           g_viseUiWarned                = false;
static uint32_t       g_searchAreaLabelHash         = 0u; // "搜索中" / "Searching" (blue unspotted)
static uint32_t       g_pursuitLabelHash            = 0u; // "追捕中" / "In Pursuit" (red-blue flashing spotted)
static int            g_blipLabelsLang              = -1; // -1=unregistered, 0=en, 1=zh
static uint32_t       g_starSpriteHashes[6]         = {}; // 1..5 stars
static uint32_t       g_starStyleHashes[6]          = {}; // 1..5 stars
static bool           g_starBlipsRegistered         = false;

static bool BindViseGameUi() {
    if (g_viseUiBound) return true;
    HMODULE hCore = GetModuleHandleA("vise_core.dll");
    if (!hCore) {
        if (!g_viseUiWarned) {
            g_viseUiWarned = true;
            Log(1, "[WANTED-BLIP-UI] vise_core.dll not loaded; custom style/label unavailable");
        }
        return false;
    }
    auto fn = reinterpret_cast<GetGameUiApiFn>(reinterpret_cast<void*>(GetProcAddress(hCore, "vise_core_get_gameui_api")));
    if (!fn) {
        if (!g_viseUiWarned) {
            g_viseUiWarned = true;
            Log(1, "[WANTED-BLIP-UI] vise_core_get_gameui_api export missing");
        }
        return false;
    }
    vise_gameui_api_v1 api{};
    if (!fn(&api, static_cast<uint32_t>(sizeof(api))) || !api.available || !api.ctx) {
        return false;
    }
    g_viseUi = api;
    g_viseUiBound = true;
    return true;
}

static inline uint32_t RgbToTitleBgr(uint32_t rgb) {
    return ((rgb & 0xFFu) << 16) | (rgb & 0xFF00u) | ((rgb >> 16) & 0xFFu);
}

static bool SetPureColorModRgb(uint32_t rgb) {
    if (g_pureColorCompAddr == 0) return false;
    const uintptr_t colAddr = g_pureColorCompAddr + 0x10u;
    const uintptr_t rawAddr = g_pureColorCompAddr + 0x14u;
    bool writable = fast_mem::IsWritable(colAddr, 8);
    DWORD oldProt = 0;
    if (!writable) {
        if (!fast_mem::IsReadable(colAddr, 8)) return false;
        if (!VirtualProtect(reinterpret_cast<LPVOID>(colAddr), 8, PAGE_READWRITE, &oldProt)) return false;
    }
    if (!g_pureColorPatched) {
        SafeReadT(colAddr, g_origPureColorVal);
        SafeReadT(rawAddr, g_origPureColorRaw);
        g_pureColorPatched = true;
    }
    *reinterpret_cast<uint32_t*>(colAddr) = RgbToTitleBgr(rgb);
    *reinterpret_cast<uint8_t*>(rawAddr)  = 1u;
    if (!writable) {
        VirtualProtect(reinterpret_cast<LPVOID>(colAddr), 8, oldProt, &oldProt);
    }
    return true;
}

static void RestorePureColorMod() {
    if (!g_pureColorPatched || g_pureColorCompAddr == 0) return;
    const uintptr_t colAddr = g_pureColorCompAddr + 0x10u;
    const uintptr_t rawAddr = g_pureColorCompAddr + 0x14u;
    bool writable = fast_mem::IsWritable(colAddr, 8);
    DWORD oldProt = 0;
    if (writable || (fast_mem::IsReadable(colAddr, 8) &&
                     VirtualProtect(reinterpret_cast<LPVOID>(colAddr), 8, PAGE_READWRITE, &oldProt))) {
        *reinterpret_cast<uint32_t*>(colAddr) = g_origPureColorVal;
        *reinterpret_cast<uint8_t*>(rawAddr)  = g_origPureColorRaw;
        if (!writable) VirtualProtect(reinterpret_cast<LPVOID>(colAddr), 8, oldProt, &oldProt);
    }
    g_pureColorPatched = false;
}

static void EnsureViseSearchAreaLabel() {
    if (!BindViseGameUi()) return;
    if (g_viseUi.size < offsetof(vise_gameui_api_v1, text_key) + sizeof(g_viseUi.text_key) || !g_viseUi.text_key) {
        return;
    }
    const bool isZh = g_lang.IsChinese();
    const int wantLang = isZh ? 1 : 0;
    const char* searchText  = isZh ? "\xE6\x90\x9C\xE7\xB4\xA2\xE4\xB8\xAD" : "Searching";
    const char* pursuitText = isZh ? "\xE8\xBF\xBD\xE6\x8D\x95\xE4\xB8\xAD" : "In Pursuit";

    bool langChanged = (g_blipLabelsLang != -1 && g_blipLabelsLang != wantLang);
    if (langChanged && g_viseUi.text_key_release) {
        if (g_searchAreaLabelHash != 0u) {
            g_viseUi.text_key_release(g_viseUi.ctx, g_searchAreaLabelHash);
            g_searchAreaLabelHash = 0u;
        }
        if (g_pursuitLabelHash != 0u) {
            g_viseUi.text_key_release(g_viseUi.ctx, g_pursuitLabelHash);
            g_pursuitLabelHash = 0u;
        }
    }

    if (g_searchAreaLabelHash == 0u) {
        uint32_t h = 0u;
        vise_status_t st = g_viseUi.text_key(g_viseUi.ctx, searchText, &h);
        if (st == VISE_OK && h != 0u) {
            g_searchAreaLabelHash = h;
            Log(1, "[WANTED-BLIP-UI] Registered hover label '%s' -> hash=0x%08X", searchText, h);
        } else {
            Log(1, "[WANTED-BLIP-UI] WARNING: text_key(%s) failed (status=%d)", searchText, static_cast<int>(st));
        }
    }
    if (g_pursuitLabelHash == 0u) {
        uint32_t h = 0u;
        vise_status_t st = g_viseUi.text_key(g_viseUi.ctx, pursuitText, &h);
        if (st == VISE_OK && h != 0u) {
            g_pursuitLabelHash = h;
            Log(1, "[WANTED-BLIP-UI] Registered hover label '%s' -> hash=0x%08X", pursuitText, h);
        } else {
            Log(1, "[WANTED-BLIP-UI] WARNING: text_key(%s) failed (status=%d)", pursuitText, static_cast<int>(st));
        }
    }
    if (g_searchAreaLabelHash != 0u || g_pursuitLabelHash != 0u) {
        g_blipLabelsLang = wantLang;
    }
    if (langChanged) {
        for (int i = 0; i < MAX_WANTED_BLIPS; ++i) {
            if (g_zoneBlips[i].blip == 0 && g_zoneBlips[i].innerBlip == 0 && g_zoneBlips[i].starBlip == 0) continue;
            const uint32_t lh = (g_zoneBlips[i].activeColorState == 1 && g_pursuitLabelHash != 0u)
                ? g_pursuitLabelHash
                : g_searchAreaLabelHash;
            if (lh == 0u) continue;
            if (g_zoneBlips[i].blip != 0)      Map_BlipSetTextByHash(g_zoneBlips[i].blip, lh);
            if (g_zoneBlips[i].innerBlip != 0) Map_BlipSetTextByHash(g_zoneBlips[i].innerBlip, lh);
            if (g_zoneBlips[i].starBlip != 0)  Map_BlipSetTextByHash(g_zoneBlips[i].starBlip, lh);
        }
    }
}

static float PointToSegmentDistSq(float px, float py, float ax, float ay, float bx, float by) {
    const float dx = bx - ax;
    const float dy = by - ay;
    const float lenSq = dx * dx + dy * dy;
    float t = (lenSq > 1e-6f) ? ((px - ax) * dx + (py - ay) * dy) / lenSq : 0.0f;
    if (t < 0.0f) t = 0.0f;
    else if (t > 1.0f) t = 1.0f;
    const float cx = ax + t * dx;
    const float cy = ay + t * dy;
    const float rx = px - cx;
    const float ry = py - cy;
    return rx * rx + ry * ry;
}

// Signed distance to a 5-pointed star centered at (cx, cy) with outer radius R (< 0 inside).
static float StarSignedDist(float px, float py, float cx, float cy, float R) {
    const float dx0 = px - cx;
    const float dy0 = py - cy;
    const float bound = R + 6.0f;
    if (dx0 * dx0 + dy0 * dy0 > bound * bound) return 100.0f;

    constexpr float kPi = 3.14159265358979323846f;
    const float r = R * 0.42f;
    float vx[10], vy[10];
    for (int i = 0; i < 10; ++i) {
        const float ang = -0.5f * kPi + static_cast<float>(i) * (kPi / 5.0f);
        const float rad = (i & 1) ? r : R;
        vx[i] = cx + rad * std::cos(ang);
        vy[i] = cy + rad * std::sin(ang);
    }
    bool inside = false;
    float minDistSq = 1e9f;
    for (int i = 0, j = 9; i < 10; j = i++) {
        const float d2 = PointToSegmentDistSq(px, py, vx[j], vy[j], vx[i], vy[i]);
        if (d2 < minDistSq) minDistSq = d2;
        if (((vy[i] > py) != (vy[j] > py)) &&
            (px < (vx[j] - vx[i]) * (py - vy[i]) / (vy[j] - vy[i]) + vx[i])) {
            inside = !inside;
        }
    }
    const float dist = std::sqrt(minDistSq);
    return inside ? -dist : dist;
}

static void GenerateStarBadgeRgba(int stars, uint8_t* outRgba) {
    struct StarSpec { float cx, cy, r; };
    StarSpec specs[5] = {};
    int count = 1;
    float outlineW = 3.2f;
    switch (stars) {
        case 1:
            count = 1;
            specs[0] = { 64.0f, 64.0f, 26.0f };
            outlineW = 3.4f;
            break;
        case 2:
            count = 2;
            specs[0] = { 41.0f, 64.0f, 21.0f };
            specs[1] = { 87.0f, 64.0f, 21.0f };
            outlineW = 3.0f;
            break;
        case 3:
            count = 3;
            specs[0] = { 24.0f, 64.0f, 18.0f };
            specs[1] = { 64.0f, 64.0f, 18.0f };
            specs[2] = { 104.0f, 64.0f, 18.0f };
            outlineW = 2.7f;
            break;
        case 4:
            count = 4;
            specs[0] = { 18.0f,  64.0f, 14.5f };
            specs[1] = { 48.67f, 64.0f, 14.5f };
            specs[2] = { 79.33f, 64.0f, 14.5f };
            specs[3] = { 110.0f, 64.0f, 14.5f };
            outlineW = 2.4f;
            break;
        default:
            count = 5;
            specs[0] = { 14.5f,  64.0f, 12.0f };
            specs[1] = { 39.25f, 64.0f, 12.0f };
            specs[2] = { 64.0f,  64.0f, 12.0f };
            specs[3] = { 88.75f, 64.0f, 12.0f };
            specs[4] = { 113.5f, 64.0f, 12.0f };
            outlineW = 2.0f;
            break;
    }
    for (int y = 0; y < 128; ++y) {
        for (int x = 0; x < 128; ++x) {
            float accR = 0.0f, accG = 0.0f, accB = 0.0f, accA = 0.0f;
            for (int sy = 0; sy < 4; ++sy) {
                const float py = static_cast<float>(y) + (static_cast<float>(sy) + 0.5f) * 0.25f;
                for (int sx = 0; sx < 4; ++sx) {
                    const float px = static_cast<float>(x) + (static_cast<float>(sx) + 0.5f) * 0.25f;
                    float d = 100.0f;
                    for (int k = 0; k < count; ++k) {
                        const float dk = StarSignedDist(px, py, specs[k].cx, specs[k].cy, specs[k].r);
                        if (dk < d) d = dk;
                    }
                    if (d <= 0.0f) {
                        // Crisp white star fill
                        accR += 255.0f; accG += 255.0f; accB += 255.0f; accA += 1.0f;
                    } else if (d <= outlineW) {
                        // Dark outline for high contrast over both blue and red circles
                        const float oa = 0.94f;
                        accR += 14.0f * oa; accG += 17.0f * oa; accB += 24.0f * oa; accA += oa;
                    }
                }
            }
            const float inv = 1.0f / 16.0f;
            const float a = accA * inv;
            uint8_t* dst = outRgba + (y * 128 + x) * 4;
            if (a > 1e-4f) {
                const float rVal = (accR * inv) / a;
                const float gVal = (accG * inv) / a;
                const float bVal = (accB * inv) / a;
                dst[0] = static_cast<uint8_t>(rVal > 255.0f ? 255.0f : (rVal < 0.0f ? 0.0f : rVal + 0.5f));
                dst[1] = static_cast<uint8_t>(gVal > 255.0f ? 255.0f : (gVal < 0.0f ? 0.0f : gVal + 0.5f));
                dst[2] = static_cast<uint8_t>(bVal > 255.0f ? 255.0f : (bVal < 0.0f ? 0.0f : bVal + 0.5f));
                dst[3] = static_cast<uint8_t>(a * 255.0f + 0.5f);
            } else {
                dst[0] = 0; dst[1] = 0; dst[2] = 0; dst[3] = 0;
            }
        }
    }
}

static void EnsureViseStarBlipsRegistered() {
    if (g_starBlipsRegistered) return;
    if (!BindViseGameUi()) return;
    if (g_viseUi.size < offsetof(vise_gameui_api_v1, map_sprite_remove) + sizeof(g_viseUi.map_sprite_remove) ||
        !g_viseUi.map_sprite_add || !g_viseUi.map_style_add) {
        return;
    }
    static uint8_t rgbaBuf[128 * 128 * 4];
    int okCount = 0;
    for (int s = 1; s <= 5; ++s) {
        GenerateStarBadgeRgba(s, rgbaBuf);
        char spriteName[48];
        char styleName[48];
        std::snprintf(spriteName, sizeof(spriteName), "npccrime_wanted_stars_%d", s);
        std::snprintf(styleName, sizeof(styleName), "npccrime_wanted_stars_style_%d", s);

        vise_gameui_map_sprite_v1 sp{};
        sp.size   = sizeof(sp);
        sp.flags  = 0u;
        sp.name   = spriteName;
        sp.rgba   = rgbaBuf;
        sp.width  = 128u;
        sp.height = 128u;
        sp.shape  = VISE_GAMEUI_MAP_SPRITE_FRAME_NONE;
        sp.fit    = VISE_GAMEUI_MAP_SPRITE_FIT_CONTAIN;
        uint32_t spriteHash = 0u;
        vise_status_t stSp = g_viseUi.map_sprite_add(g_viseUi.ctx, &sp, &spriteHash);
        if (stSp != VISE_OK || spriteHash == 0u) {
            Log(1, "[WANTED-BLIP-STAR] WARNING: map_sprite_add(%s) failed (status=%d)", spriteName, static_cast<int>(stSp));
            continue;
        }
        g_starSpriteHashes[s] = spriteHash;

        vise_gameui_map_style_v1 ms{};
        ms.size         = sizeof(ms);
        ms.flags        = VISE_GAMEUI_MAP_STYLE_SPRITE_COLOR | VISE_GAMEUI_MAP_STYLE_SCALE;
        ms.name         = styleName;
        ms.parent_style = HASH_BLIP_STYLE_AREA_PURE_30; // Map+radar only (0x10A213F3), no 3D in-world marker
        ms.sprite       = spriteHash;
        ms.sprite_color = 0xFFFFFFu;
        ms.scale        = 1.40f;
        uint32_t styleHash = 0u;
        vise_status_t stMs = g_viseUi.map_style_add(g_viseUi.ctx, &ms, &styleHash);
        if (stMs != VISE_OK || styleHash == 0u) {
            Log(1, "[WANTED-BLIP-STAR] WARNING: map_style_add(%s, parent=0x%08X) failed (status=%d)",
                styleName, ms.parent_style, static_cast<int>(stMs));
            continue;
        }
        g_starStyleHashes[s] = styleHash;
        ++okCount;
    }
    g_starBlipsRegistered = (okCount > 0);
    if (g_starBlipsRegistered) {
        Log(1, "[WANTED-BLIP-STAR] Registered %d/5 center star badges (1*=0x%08X 5*=0x%08X)",
            okCount, g_starStyleHashes[1], g_starStyleHashes[5]);
    }
}

static void CleanupViseBlipResources() {
    RestorePureColorMod();
    if (!g_viseUiBound) return;
    for (int s = 1; s <= 5; ++s) {
        if (g_starStyleHashes[s] != 0u && g_viseUi.map_style_remove) {
            g_viseUi.map_style_remove(g_viseUi.ctx, g_starStyleHashes[s]);
            g_starStyleHashes[s] = 0u;
        }
        if (g_starSpriteHashes[s] != 0u && g_viseUi.map_sprite_remove) {
            g_viseUi.map_sprite_remove(g_viseUi.ctx, g_starSpriteHashes[s]);
            g_starSpriteHashes[s] = 0u;
        }
    }
    g_starBlipsRegistered = false;
    if (g_searchAreaLabelHash != 0u && g_viseUi.text_key_release) {
        g_viseUi.text_key_release(g_viseUi.ctx, g_searchAreaLabelHash);
        g_searchAreaLabelHash = 0u;
    }
    if (g_pursuitLabelHash != 0u && g_viseUi.text_key_release) {
        g_viseUi.text_key_release(g_viseUi.ctx, g_pursuitLabelHash);
        g_pursuitLabelHash = 0u;
    }
    g_blipLabelsLang = -1;
}

struct AreaStyleEntryInfo {
    bool     valid  = false;
    int      index  = -1;
    uint32_t hash   = 0;
    uint8_t  layer  = 0;
    float    c40[4] = {};
    float    f5c    = 0.0f;
    float    f68    = 0.0f;
    float    f80    = 0.0f;
};

struct BlipStyleEntryMeta {
    bool      found               = false;
    uint32_t  hash                = 0;
    uint32_t  parentHash          = 0;
    uint32_t  exclGroup           = 0;
    uint32_t  numComps            = 0;
    uintptr_t compPtrs            = 0;
    uint32_t  directAreaStyleHash = 0;
};

static bool ReadBlipStyleTableInfo(uintptr_t& outBase, uint16_t& outCount) {
    outBase  = 0;
    outCount = 0;
    if (!g_gameBase) return false;
    uintptr_t ptr = 0;
    uint16_t  cnt = 0;
    if (!SafeReadT(g_gameBase + RVA_BLIP_STYLE_TABLE_PTR, ptr) || !ptr) return false;
    if (!SafeReadT(g_gameBase + RVA_BLIP_STYLE_TABLE_COUNT, cnt) || cnt == 0 || cnt > 16384) return false;
    outBase  = ptr;
    outCount = cnt;
    return true;
}

static bool ReadAreaBlipStyleTableInfo(uintptr_t& outBase, uint16_t& outCount) {
    outBase  = 0;
    outCount = 0;
    if (!g_gameBase) return false;
    uintptr_t ptr = 0;
    uint16_t  cnt = 0;
    if (!SafeReadT(g_gameBase + RVA_AREA_BLIP_STYLE_TABLE_PTR, ptr) || !ptr) return false;
    if (!SafeReadT(g_gameBase + RVA_AREA_BLIP_STYLE_TABLE_COUNT, cnt) || cnt == 0 || cnt > 2048) return false;
    outBase  = ptr;
    outCount = cnt;
    return true;
}

static AreaStyleEntryInfo LookupAreaBlipStyle(uint32_t areaHash) {
    AreaStyleEntryInfo info{};
    if (areaHash == 0u) return info;
    uintptr_t base = 0;
    uint16_t  cnt  = 0;
    if (!ReadAreaBlipStyleTableInfo(base, cnt)) return info;
    for (uint16_t i = 0; i < cnt; ++i) {
        uintptr_t entry = base + static_cast<uintptr_t>(i) * 0xB0u;
        uint32_t key = 0;
        if (!SafeReadT(entry, key)) break;
        if (key == areaHash) {
            info.valid = true;
            info.index = static_cast<int>(i);
            info.hash  = key;
            SafeReadT(entry + 0x88u, info.layer);
            SafeRead(entry + 0x40u, info.c40, sizeof(info.c40));
            SafeReadT(entry + 0x5Cu, info.f5c);
            SafeReadT(entry + 0x68u, info.f68);
            SafeReadT(entry + 0x80u, info.f80);
            return info;
        }
    }
    return info;
}

static BlipStyleEntryMeta ReadBlipStyleEntryAt(uintptr_t entryAddr) {
    BlipStyleEntryMeta m{};
    if (!entryAddr) return m;
    if (!SafeReadT(entryAddr + 0x00u, m.hash)) return m;
    m.found = true;
    SafeReadT(entryAddr + 0x08u, m.parentHash);
    SafeReadT(entryAddr + 0x0Cu, m.exclGroup);
    SafeReadT(entryAddr + 0x14u, m.numComps);
    SafeReadT(entryAddr + 0x18u, m.compPtrs);

    if (m.numComps > 0u && m.numComps <= 64u && m.compPtrs != 0u && g_gameBase != 0u) {
        const uintptr_t areaVt = g_gameBase + RVA_VTABLE_AREA_BLIP_STYLE_COMP;
        for (uint32_t ci = 0; ci < m.numComps; ++ci) {
            uintptr_t comp = 0;
            if (!SafeReadT(m.compPtrs + static_cast<uintptr_t>(ci) * 8u, comp) || !comp) continue;
            uintptr_t vt = 0;
            if (!SafeReadT(comp, vt)) continue;
            if (vt == areaVt) {
                uint32_t ah = 0;
                if (SafeReadT(comp + 0x08u, ah)) {
                    m.directAreaStyleHash = ah;
                    break;
                }
            }
        }
    }
    return m;
}

static BlipStyleEntryMeta LookupBlipStyleEntry(uint32_t hash) {
    BlipStyleEntryMeta m{};
    if (hash == 0u) return m;
    uintptr_t base = 0;
    uint16_t  cnt  = 0;
    if (!ReadBlipStyleTableInfo(base, cnt)) return m;
    int lo = 0;
    int hi = static_cast<int>(cnt) - 1;
    while (lo <= hi) {
        int mid = lo + ((hi - lo) >> 1);
        uintptr_t entry = base + static_cast<uintptr_t>(mid) * 0x28u;
        uint32_t key = 0;
        if (!SafeReadT(entry, key)) return m;
        if (key == hash) return ReadBlipStyleEntryAt(entry);
        if (key < hash) lo = mid + 1;
        else            hi = mid - 1;
    }
    return m;
}



struct AreaStyleCacheEntry {
    uint32_t styleHash;
    uint32_t areaHash;
    bool     valid;
};
static constexpr int AREA_STYLE_CACHE_SIZE = 256;
static AreaStyleCacheEntry g_areaStyleCache[AREA_STYLE_CACHE_SIZE] = {};

static uint32_t ResolveInheritedAreaStyleHash(uint32_t hash, int maxDepth = 8) {
    if (hash == 0u) return 0u;
    const int startSlot = static_cast<int>(hash & (AREA_STYLE_CACHE_SIZE - 1));
    if (g_blipStyleTableReadable) {
        for (int probe = 0; probe < AREA_STYLE_CACHE_SIZE; ++probe) {
            const AreaStyleCacheEntry& e = g_areaStyleCache[(startSlot + probe) & (AREA_STYLE_CACHE_SIZE - 1)];
            if (!e.valid) break;
            if (e.styleHash == hash) return e.areaHash;
        }
    }

    uint32_t result = 0u;
    uint32_t cur = hash;
    for (int d = 0; d < maxDepth && cur != 0u; ++d) {
        BlipStyleEntryMeta m = LookupBlipStyleEntry(cur);
        if (!m.found) break;
        if (m.directAreaStyleHash != 0u) {
            result = m.directAreaStyleHash;
            break;
        }
        if (m.parentHash == cur) break;
        cur = m.parentHash;
    }

    if (g_blipStyleTableReadable) {
        for (int probe = 0; probe < AREA_STYLE_CACHE_SIZE; ++probe) {
            AreaStyleCacheEntry& e = g_areaStyleCache[(startSlot + probe) & (AREA_STYLE_CACHE_SIZE - 1)];
            if (!e.valid || e.styleHash == hash) {
                e.styleHash = hash;
                e.areaHash  = result;
                e.valid     = true;
                break;
            }
        }
    }
    return result;
}

static uint32_t ReadGlobalU32(uintptr_t rva) {
    uint32_t v = 0;
    if (g_gameBase) SafeReadT(g_gameBase + rva, v);
    return v;
}

static void ResolveBlipStylesFromTable() {
    if (g_blipStylesResolved) return;
    g_blipStylesResolved = true;

    uintptr_t tableBase  = 0;
    uint16_t  tableCount = 0;
    g_blipStyleTableReadable = ReadBlipStyleTableInfo(tableBase, tableCount);

    uintptr_t areaBase  = 0;
    uint16_t  areaCount = 0;
    bool areaReadable   = ReadAreaBlipStyleTableInfo(areaBase, areaCount);

    const bool doDiagLog = (g_cfg.logLevel >= 1 && g_logFile != nullptr);
    const uint32_t g0A50 = doDiagLog ? ReadGlobalU32(RVA_BLIP_GLOBAL_0A50) : 0u;
    const uint32_t g0A68 = doDiagLog ? ReadGlobalU32(RVA_BLIP_GLOBAL_0A68) : 0u;

    if (doDiagLog) {
        const uint32_t gAB18 = ReadGlobalU32(RVA_BLIP_GLOBAL_AB18);
        const uint32_t gAB20 = ReadGlobalU32(RVA_BLIP_GLOBAL_AB20);
        const uint32_t gAB24 = ReadGlobalU32(RVA_BLIP_GLOBAL_AB24);
        const uint32_t gAB28 = ReadGlobalU32(RVA_BLIP_GLOBAL_AB28);
        const uint32_t gAB30 = ReadGlobalU32(RVA_BLIP_GLOBAL_AB30);

        Log(1, "[WANTED-BLIP-TABLE] readable=%d base=0x%llX count=%u globals=[AB18=0x%08X AB20=0x%08X AB24=0x%08X AB28=0x%08X AB30=0x%08X 0A50=0x%08X 0A68=0x%08X]",
            g_blipStyleTableReadable ? 1 : 0,
            static_cast<unsigned long long>(tableBase),
            static_cast<unsigned>(tableCount),
            gAB18, gAB20, gAB24, gAB28, gAB30, g0A50, g0A68);

        // 1. Dump fwuiAreaBlipStyle table (up to 48 entries)
        Log(1, "[WANTED-AREA-STYLE] readable=%d base=0x%llX count=%u",
            areaReadable ? 1 : 0,
            static_cast<unsigned long long>(areaBase),
            static_cast<unsigned>(areaCount));
        if (areaReadable) {
            const uint16_t dumpMax = (areaCount > 48u) ? 48u : areaCount;
            for (uint16_t i = 0; i < dumpMax; ++i) {
                uintptr_t entry = areaBase + static_cast<uintptr_t>(i) * 0xB0u;
                uint32_t h = 0;
                uint8_t layer = 0;
                float c40[4] = {}, f5c = 0.0f, f68 = 0.0f, f80 = 0.0f;
                if (!SafeReadT(entry, h)) break;
                SafeReadT(entry + 0x88u, layer);
                SafeRead(entry + 0x40u, c40, sizeof(c40));
                SafeReadT(entry + 0x5Cu, f5c);
                SafeReadT(entry + 0x68u, f68);
                SafeReadT(entry + 0x80u, f80);
                Log(1, "[WANTED-AREA-STYLE] [%u] hash=0x%08X layer=%u f40=(%.2f,%.2f,%.2f,%.2f) f5c=%.2f f68=%.2f f80=%.2f",
                    static_cast<unsigned>(i), h, static_cast<unsigned>(layer),
                    c40[0], c40[1], c40[2], c40[3], f5c, f68, f80);
            }
        }
    }

    // 2. Scan all entries in 0x0999AA00 for AreaBlipStyleComp (vtable 0x06318F90)
    uint32_t bestScannedAreaStyle    = 0u;
    int      bestScannedScore        = -1;
    uint32_t fallbackValidAreaMod    = 0u;
    if (g_blipStyleTableReadable) {
        int loggedAreaComps = 0;
        for (uint16_t i = 0; i < tableCount; ++i) {
            BlipStyleEntryMeta m = ReadBlipStyleEntryAt(tableBase + static_cast<uintptr_t>(i) * 0x28u);
            if (!m.found || m.directAreaStyleHash == 0u) continue;
            AreaStyleEntryInfo ai = LookupAreaBlipStyle(m.directAreaStyleHash);
            if (doDiagLog && loggedAreaComps < 40) {
                Log(1, "[WANTED-BLIP-AREA-COMP] styleOrMod=0x%08X parent=0x%08X excl=0x%08X comps=%u -> areaHash=0x%08X (inTable=%d layer=%u f40=%.2f,%.2f,%.2f,%.2f)",
                    m.hash, m.parentHash, m.exclGroup, m.numComps, m.directAreaStyleHash,
                    ai.valid ? 1 : 0, static_cast<unsigned>(ai.layer),
                    ai.c40[0], ai.c40[1], ai.c40[2], ai.c40[3]);
                ++loggedAreaComps;
            }
            if (ai.valid && ai.f5c > 0.05f) {
                int score = 10 + static_cast<int>(ai.f5c * 10.0f);
                if (ai.layer == 0u) score += 3;
                if (m.parentHash == HASH_BLIP_STYLE_AREA) score += 10;
                if (m.hash == HASH_BLIP_STYLE_OBJECTIVE ||
                    m.hash == HASH_BLIP_STYLE_AREA_CHILD_5185 ||
                    m.hash == HASH_BLIP_STYLE_AREA_BOUNDS ||
                    m.hash == HASH_BLIP_STYLE_AREA_BOUNDS_OVERLAY) {
                    score += 20;
                }
                if (score > bestScannedScore) {
                    bestScannedScore     = score;
                    bestScannedAreaStyle = m.hash;
                }
                if (fallbackValidAreaMod == 0u) {
                    fallbackValidAreaMod = m.hash;
                }
            }
        }
        Log(1, "[WANTED-BLIP-AREA-COMP] scan complete: logged=%d bestStyle=0x%08X fallbackAreaMod=0x%08X",
            loggedAreaComps, bestScannedAreaStyle, fallbackValidAreaMod);
    }

    // 3. Log metadata for key known hashes
    if (doDiagLog && g_blipStyleTableReadable) {
        struct KeyProbe { const char* name; uint32_t hash; };
        const KeyProbe kKeys[] = {
            { "blip_style_area",        HASH_BLIP_STYLE_AREA },
            { "volStyle",               HASH_BLIP_STYLE_VOLUME },
            { "player_wanted_primary",    HASH_PLAYER_WANTED_STYLE_PRIMARY },
            { "player_wanted_search",     HASH_PLAYER_WANTED_STYLE_SEARCH },
            { "mod_player_wanted_search", HASH_PLAYER_WANTED_MOD_SEARCH },
            { "parent_primary_AC3A2A2B",  0xAC3A2A2Bu },
            { "parent_search_113D8BA9",   0x113D8BA9u },
            { "blip_style_objective",     HASH_BLIP_STYLE_OBJECTIVE },
            { "BLIP_MODIFIER_FRIENDLY", 0x6414AA9Au },
            { "BLIP_MODIFIER_ENEMY",    0x382616F3u },
            { "blip_modifier_objective",HASH_BLIP_MOD_OBJECTIVE },
            { "mod_826769AC",           0x826769ACu },
            { "mod_DA5E1F53",           0xDA5E1F53u },
            { "mod_EDF7D6CB",           0xEDF7D6CBu },
            { "mod_9EA8A46C",           0x9EA8A46Cu },
            { "style_4A05FDF3",         0x4A05FDF3u },
            { "g0A50",                  g0A50 },
            { "g0A68",                  g0A68 },
        };
        for (const auto& k : kKeys) {
            if (k.hash == 0u) continue;
            BlipStyleEntryMeta m = LookupBlipStyleEntry(k.hash);
            if (!m.found) {
                Log(1, "[WANTED-BLIP-META] %s(0x%08X): NOT FOUND", k.name, k.hash);
            } else {
                uint32_t inhArea = ResolveInheritedAreaStyleHash(k.hash);
                AreaStyleEntryInfo ai = LookupAreaBlipStyle(inhArea);
                Log(1, "[WANTED-BLIP-META] %s(0x%08X): parent=0x%08X excl=0x%08X comps=%u directArea=0x%08X inhArea=0x%08X(inTable=%d)",
                    k.name, k.hash, m.parentHash, m.exclGroup, m.numComps,
                    m.directAreaStyleHash, inhArea, ai.valid ? 1 : 0);
                if (k.hash == HASH_PLAYER_WANTED_MOD_SEARCH ||
                    k.hash == HASH_PLAYER_WANTED_STYLE_PRIMARY ||
                    k.hash == HASH_PLAYER_WANTED_STYLE_SEARCH ||
                    k.hash == 0xAC3A2A2Bu || k.hash == 0x113D8BA9u) {
                    const uintptr_t colVt = g_gameBase ? (g_gameBase + RVA_VTABLE_MAP_COLOUR_COMP) : 0u;
                    for (uint32_t ci = 0; ci < m.numComps && ci < 16u && m.compPtrs != 0u; ++ci) {
                        uintptr_t comp = 0, vt = 0;
                        if (SafeReadT(m.compPtrs + static_cast<uintptr_t>(ci) * 8u, comp) && comp && SafeReadT(comp, vt)) {
                            const unsigned long long vtRva = (g_gameBase && vt >= g_gameBase) ? (vt - g_gameBase) : vt;
                            if (colVt != 0u && vt == colVt) {
                                uint32_t cVal = 0;
                                uint8_t cMask = 0, cRaw = 0;
                                SafeReadT(comp + 0x08u, cMask);
                                SafeReadT(comp + 0x10u, cVal);
                                SafeReadT(comp + 0x14u, cRaw);
                                Log(1, "[WANTED-BLIP-COMP] %s(0x%08X) [%u] MapColourComp vtRva=0x%llX mask=0x%02X col=0x%08X raw=%u",
                                    k.name, k.hash, ci, vtRva, static_cast<unsigned>(cMask), cVal, static_cast<unsigned>(cRaw));
                            } else {
                                Log(1, "[WANTED-BLIP-COMP] %s(0x%08X) [%u] vtRva=0x%llX", k.name, k.hash, ci, vtRva);
                            }
                        }
                    }
                }
            }
        }
    }

    // 4. Smart selection of visible dot-free radius style (require f5c > 0.05f so invisible trigger zones like 0x3ED1133E are skipped)
    uint32_t chosenStyle = 0u;
    if (g_cfg.wantedBlipStyleHash != 0u) {
        chosenStyle = g_cfg.wantedBlipStyleHash;
    } else if (g_blipStyleTableReadable) {
        const uint32_t kPreferredStyles[] = {
            HASH_BLIP_STYLE_AREA_PURE_30,
            HASH_BLIP_STYLE_AREA_PURE_70,
            HASH_BLIP_STYLE_AREA_PURE_30B,
            HASH_BLIP_STYLE_AREA_PURE_25,
            HASH_BLIP_STYLE_AREA_CHILD_5185,
            HASH_BLIP_STYLE_AREA_BOUNDS,
            HASH_BLIP_STYLE_AREA_BOUNDS_OVERLAY,
            HASH_BLIP_STYLE_OBJECTIVE,
        };
        for (uint32_t h : kPreferredStyles) {
            if (h == 0u) continue;
            uint32_t ah = ResolveInheritedAreaStyleHash(h);
            AreaStyleEntryInfo ai = LookupAreaBlipStyle(ah);
            if (ai.valid && ai.f5c > 0.05f) {
                chosenStyle = h;
                break;
            }
        }
        if (chosenStyle == 0u && bestScannedAreaStyle != 0u) {
            chosenStyle = bestScannedAreaStyle;
        }
        if (chosenStyle == 0u) {
            chosenStyle = HASH_BLIP_STYLE_AREA_PURE_30;
            Log(1, "[WANTED-BLIP-TABLE] WARNING: no visible area style (f5c>0.05) found; falling back to 0x%08X", chosenStyle);
        }
    } else {
        chosenStyle = HASH_BLIP_STYLE_AREA_PURE_30;
    }
    g_resolvedRadiusBlipStyle = chosenStyle;

    // 5. Optional permanent area modifier if chosen style still lacks a visible fwuiAreaBlipStyle
    const BlipStyleEntryMeta styleMeta = LookupBlipStyleEntry(g_resolvedRadiusBlipStyle);
    const uint32_t styleAreaHash = g_blipStyleTableReadable ? ResolveInheritedAreaStyleHash(g_resolvedRadiusBlipStyle) : 0u;
    const AreaStyleEntryInfo styleAreaInfo = LookupAreaBlipStyle(styleAreaHash);
    const bool styleHasValidArea = (styleAreaInfo.valid && styleAreaInfo.f5c > 0.05f);

    if (g_cfg.wantedBlipAreaMod != 0u) {
        g_resolvedAreaMod = g_cfg.wantedBlipAreaMod;
    } else if (!styleHasValidArea && fallbackValidAreaMod != 0u) {
        BlipStyleEntryMeta am = LookupBlipStyleEntry(fallbackValidAreaMod);
        if (am.exclGroup == 0u || am.exclGroup != styleMeta.exclGroup) {
            g_resolvedAreaMod = fallbackValidAreaMod;
        }
    } else {
        g_resolvedAreaMod = 0u;
    }
    const BlipStyleEntryMeta areaModMeta = g_resolvedAreaMod ? LookupBlipStyleEntry(g_resolvedAreaMod) : BlipStyleEntryMeta{};

    // 6. Never auto-apply faction modifiers (BLIP_MODIFIER_FRIENDLY / BLIP_MODIFIER_ENEMY)
    //    because they attach "Friendly/Enemy" hover tags and green Focus Mode semantics.
    //    Use native dual-ring styles or tagless colour mod + VISE localized hover labels instead.
    g_resolvedBlueMod = g_cfg.wantedBlipBlueMod;
    g_resolvedRedMod  = g_cfg.wantedBlipRedMod;
    uint32_t foundBlueExcl = g_resolvedBlueMod ? LookupBlipStyleEntry(g_resolvedBlueMod).exclGroup : 0u;
    uint32_t foundRedExcl  = g_resolvedRedMod  ? LookupBlipStyleEntry(g_resolvedRedMod).exclGroup  : 0u;

    // Do NOT mutate shared global fwuiAreaBlipStyle entries (e.g. 0x6885CD14): native dual-ring
    // wanted circles use 0x3ED1133E/0xBA51183D/0x914F7B04, and flattening 0x6885CD14 strips
    // screen-space borders from vanilla evasion/red zone map areas.

    // Locate tagless single-component area colour modifier (0x2CB39D87: comps=1, mask=0x00)
    g_pureColorCompAddr = 0;
    if (g_blipStyleTableReadable && g_gameBase != 0u) {
        const uintptr_t colVt = g_gameBase + RVA_VTABLE_MAP_COLOUR_COMP;
        BlipStyleEntryMeta pm = LookupBlipStyleEntry(HASH_BLIP_MOD_PURE_COLOR);
        if (pm.found && pm.numComps == 1u && pm.compPtrs != 0u) {
            uintptr_t comp = 0, vt = 0;
            if (SafeReadT(pm.compPtrs, comp) && comp && SafeReadT(comp, vt) && vt == colVt) {
                uint8_t cMask = 0xFFu, cRaw = 0u;
                uint32_t cVal = 0u;
                SafeReadT(comp + 0x08u, cMask);
                SafeReadT(comp + 0x10u, cVal);
                SafeReadT(comp + 0x14u, cRaw);
                if (cMask == 0x00u) {
                    g_pureColorCompAddr = comp;
                    Log(1, "[WANTED-BLIP-PURE] Bound tagless colour mod 0x%08X comp=0x%llX (mask=0x%02X origCol=0x%08X origRaw=%u)",
                        HASH_BLIP_MOD_PURE_COLOR, static_cast<unsigned long long>(comp),
                        static_cast<unsigned>(cMask), cVal, static_cast<unsigned>(cRaw));
                }
            }
        }
    }

    EnsureViseSearchAreaLabel();

    Log(1, "[WANTED-BLIP-TABLE] Resolved style=0x%08X(excl=0x%08X area=0x%08X valid=%d f5c=%.2f layer=%u) pureMod=0x%08X(bound=%d) label=0x%08X areaMod=0x%08X(excl=0x%08X) blueMod=0x%08X(excl=0x%08X) redMod=0x%08X(excl=0x%08X) flag=%d",
        g_resolvedRadiusBlipStyle, styleMeta.exclGroup, styleAreaHash, styleHasValidArea ? 1 : 0,
        styleAreaInfo.f5c, static_cast<unsigned>(styleAreaInfo.layer),
        HASH_BLIP_MOD_PURE_COLOR, g_pureColorCompAddr != 0 ? 1 : 0, g_searchAreaLabelHash,
        g_resolvedAreaMod, areaModMeta.exclGroup,
        g_resolvedBlueMod, foundBlueExcl,
        g_resolvedRedMod, foundRedExcl,
        g_cfg.wantedBlipFlag);
}

static inline uint32_t GetWantedBlipLabelHash(bool wantRed) {
    if (wantRed && g_pursuitLabelHash != 0u) return g_pursuitLabelHash;
    return g_searchAreaLabelHash;
}

// Cross-script-safe blip lookup directly against the global Blip Pool.
// Returns the live CBlip* address where *(int32_t*)(blip + 0x140) == blipHandle, or 0.
static uintptr_t FindBlipPtrInPool(int32_t blipHandle) {
    if (blipHandle == 0 || !g_gameBase) return 0;
    uintptr_t pool = 0;
    if (!SafeReadT(g_gameBase + RVA_BLIP_POOL_PTR, pool) || pool <= 0x10000ULL) return 0;
    uintptr_t base = 0, flags = 0;
    uint32_t stride = 0, count = 0, mask = 0;
    if (!SafeReadT(pool + 0x00u, base)   || base <= 0x10000ULL) return 0;
    if (!SafeReadT(pool + 0x08u, stride) || stride < 0x150u || stride > 0x1000u) return 0;
    if (!SafeReadT(pool + 0x0Cu, count)  || count == 0u || count > 4096u) return 0;
    if (!SafeReadT(pool + 0x28u, flags)  || flags <= 0x10000ULL) return 0;
    SafeReadT(pool + 0x30u, mask);

    struct BlipCacheEntry { int32_t handle; uint32_t idx; uintptr_t ptr; };
    static uintptr_t s_cachedPool = 0, s_cachedBase = 0;
    static uint32_t  s_cachedStride = 0;
    static BlipCacheEntry s_cache[32] = {};
    static uint32_t  s_next = 0;
    if (s_cachedPool != pool || s_cachedBase != base || s_cachedStride != stride) {
        s_cachedPool = pool; s_cachedBase = base; s_cachedStride = stride;
        std::memset(s_cache, 0, sizeof(s_cache));
    } else {
        for (int k = 0; k < 32; ++k) {
            if (s_cache[k].handle == blipHandle && s_cache[k].idx < count) {
                uint32_t slotFlag = 0;
                int32_t curHandle = 0;
                if (SafeReadT(flags + static_cast<uintptr_t>(s_cache[k].idx) * 4u, slotFlag) &&
                    (mask == 0u || (slotFlag & mask) == mask) &&
                    SafeReadT(s_cache[k].ptr + 0x140u, curHandle) && curHandle == blipHandle) {
                    return s_cache[k].ptr;
                }
                s_cache[k].handle = 0;
                break;
            }
        }
    }

    for (uint32_t i = 0; i < count; ++i) {
        uint32_t slotFlag = 0;
        if (!SafeReadT(flags + static_cast<uintptr_t>(i) * 4u, slotFlag)) continue;
        if (mask != 0u && (slotFlag & mask) != mask) continue;
        const uintptr_t blip = base + static_cast<uintptr_t>(i) * stride;
        int32_t handle = 0;
        if (SafeReadT(blip + 0x140u, handle) && handle == blipHandle) {
            s_cache[s_next & 31u] = { blipHandle, i, blip };
            ++s_next;
            return blip;
        }
    }
    return 0;
}

// Cross-script-safe blip existence check directly against the global Blip Pool.
// MAP::DOES_BLIP_EXIST checks GetCurrentScriptHandler()->GetScriptResource(0x10, handle),
// which falsely returns false when VISE ticks on a different game script than the creator.
static bool IsBlipHandleAliveInPool(int32_t blipHandle) {
    if (blipHandle == 0) return false;
    if (!g_gameBase) return Map_DoesBlipExist(blipHandle);
    return FindBlipPtrInPool(blipHandle) != 0;
}

// Cross-script-safe blip style switch: tries MAP::_BLIP_SET_STYLE first, and if it fails
// (because the blip belongs to a different CGameScriptHandler), falls back directly to
// CBlip::SetStyle + MarkBlipDirty under the native lock.
static bool SafeSetBlipStyle(int32_t blipHandle, uint32_t styleHash) {
    if (blipHandle == 0 || styleHash == 0u) return false;
    if (Map_BlipSetStyle(blipHandle, styleHash)) return true;
    uintptr_t blipPtr = FindBlipPtrInPool(blipHandle);
    if (blipPtr != 0 && g_fnCBlipSetStyle && g_fnMarkBlipDirty) {
        void* lockObj = reinterpret_cast<void*>(g_gameBase + RVA_SCRIPT_NATIVE_LOCK);
        if (g_fnScriptLockAcquire) g_fnScriptLockAcquire(lockObj);
        g_fnCBlipSetStyle(reinterpret_cast<void*>(blipPtr), styleHash);
        g_fnMarkBlipDirty(blipHandle);
        if (g_fnScriptLockRelease) g_fnScriptLockRelease(lockObj);
        Log(1, "[WANTED-BLIP] Cross-script SetStyle blip=%d style=0x%08X", blipHandle, styleHash);
        return true;
    }
    return false;
}

static bool SafeAddBlipModifier(int32_t blipHandle, uint32_t modHash) {
    if (blipHandle == 0 || modHash == 0u) return false;
    if (Map_BlipAddModifier(blipHandle, modHash)) return true;
    uintptr_t blipPtr = FindBlipPtrInPool(blipHandle);
    if (blipPtr != 0 && g_fnCBlipAddModifier && g_fnMarkBlipDirty) {
        void* lockObj = reinterpret_cast<void*>(g_gameBase + RVA_SCRIPT_NATIVE_LOCK);
        if (g_fnScriptLockAcquire) g_fnScriptLockAcquire(lockObj);
        g_fnCBlipAddModifier(reinterpret_cast<void*>(blipPtr), modHash);
        g_fnMarkBlipDirty(blipHandle);
        if (g_fnScriptLockRelease) g_fnScriptLockRelease(lockObj);
        Log(1, "[WANTED-BLIP] Cross-script AddModifier blip=%d mod=0x%08X", blipHandle, modHash);
        return true;
    }
    return false;
}

// Cross-script-safe blip removal: tries MAP::REMOVE_BLIP first, and if the blip is still alive
// in the global pool (because a different CGameScriptHandler created it), falls back to
// Rockstar's global RemoveScriptResourceFromAllHandlers(0x10, handle) under the native lock.
static void SafeRemoveBlip(int32_t& blip) {
    if (blip == 0) return;
    const int32_t savedHandle = blip;
    Map_RemoveBlip(blip);
    if (savedHandle != 0 && IsBlipHandleAliveInPool(savedHandle) &&
        g_gameBase && g_fnRemoveScriptResourceGlobal) {
        void* lockObj = reinterpret_cast<void*>(g_gameBase + RVA_SCRIPT_NATIVE_LOCK);
        if (g_fnScriptLockAcquire) g_fnScriptLockAcquire(lockObj);
        g_fnRemoveScriptResourceGlobal(0x10u, savedHandle);
        if (g_fnScriptLockRelease) g_fnScriptLockRelease(lockObj);
        Log(1, "[WANTED-BLIP] Global-removed cross-script blip=%d (aliveAfter=%d)",
            savedHandle, IsBlipHandleAliveInPool(savedHandle) ? 1 : 0);
    }
}

static constexpr float RADIUS_BLIP_3D_HEIGHT_Z = 2000.0f; // >= 1000.0f triggers ground-projected 3D occlusion in 0x1414120E8

static bool EnableRadiusBlip3DOcclusion(int32_t blipHandle, float radius) {
    if (blipHandle == 0 || !g_gameBase || !std::isfinite(radius) || radius < 1.0f) return false;
    const uintptr_t blip = FindBlipPtrInPool(blipHandle);
    if (blip == 0) return false;
    const uintptr_t radiusVt = g_gameBase + RVA_VTABLE_RADIUS_BLIP_TARGET;
    void* lockObj = reinterpret_cast<void*>(g_gameBase + RVA_SCRIPT_NATIVE_LOCK);
    if (g_fnScriptLockAcquire) g_fnScriptLockAcquire(lockObj);
    bool ok = false;
    uintptr_t target = 0;
    uintptr_t tvt = 0;
    if (SafeReadT(blip + 0xB0u, target) && target > 0x10000ULL &&
        SafeReadT(target, tvt) && tvt == radiusVt) {
        const float r4[4] = { radius, radius, RADIUS_BLIP_3D_HEIGHT_Z, radius };
        std::memcpy(reinterpret_cast<void*>(target + 0x30u), r4, sizeof(r4));
        *reinterpret_cast<uint8_t*>(target + 0x42u) = 1u; // 0x00010302 lookup -> shapeType 3 (3D depth-occluded pass)
        uint32_t rev = 0;
        if (SafeReadT(target + 0x14u, rev)) {
            *reinterpret_cast<uint32_t*>(target + 0x14u) = rev + 1u;
        }
        if (g_fnMarkBlipDirty) g_fnMarkBlipDirty(blipHandle);
        ok = true;
    }
    if (g_fnScriptLockRelease) g_fnScriptLockRelease(lockObj);
    return ok;
}

static void ApplyWantedBlipVisual(WantedZoneBlip& b, bool wantRed) {
    if (b.blip == 0) return;
    EnsureViseSearchAreaLabel();
    const uint32_t labelHash = GetWantedBlipLabelHash(wantRed);
    // Dual-ring native player wanted circle (verified from live player 2-star session):
    //   Unspotted / searching (wantRed=false): outer=0xBA51183D+0x291894AD, inner=0x914F7B04+0x291894AD (native dual-red search circle), label "搜索中"
    //   Spotted / pursuit     (wantRed=true):  outer=0x914F7B04, inner=0x914F7B04 (native red-blue flashing in sync), label "追捕中"
    if (b.styleHash == HASH_NPC_INCIDENT_STYLE_DEFAULT || b.styleHash == HASH_PLAYER_WANTED_STYLE_SEARCH || b.styleHash == HASH_PLAYER_WANTED_STYLE_PRIMARY) {
        const uint32_t outerStyle    = wantRed ? HASH_PLAYER_WANTED_STYLE_PRIMARY : HASH_PLAYER_WANTED_STYLE_SEARCH;
        const uint32_t innerStyle    = HASH_PLAYER_WANTED_STYLE_PRIMARY;
        const bool     wantSearchMod = !wantRed;
        const int      desiredState  = wantRed ? 1 : 0;

        bool innerRecreated = false;
        if (b.innerBlip == 0 || !IsBlipHandleAliveInPool(b.innerBlip)) {
            b.innerBlip = Map_BlipAddForRadius(innerStyle, b.lastX, b.lastY, b.lastZ, b.lastInnerRadius, g_cfg.wantedBlipFlag != 0);
            if (b.innerBlip != 0) EnableRadiusBlip3DOcclusion(b.innerBlip, b.lastInnerRadius);
            innerRecreated = (b.innerBlip != 0);
        }
        if (!innerRecreated && b.activeColorState == desiredState && b.styleHash == outerStyle) {
            return;
        }
        if (b.styleHash != outerStyle || b.activeColorState != desiredState) {
            if (SafeSetBlipStyle(b.blip, outerStyle)) {
                b.styleHash = outerStyle;
            } else {
                SafeRemoveBlip(b.blip);
                b.blip = Map_BlipAddForRadius(outerStyle, b.lastX, b.lastY, b.lastZ, b.lastRadius, g_cfg.wantedBlipFlag != 0);
                if (b.blip != 0) {
                    EnableRadiusBlip3DOcclusion(b.blip, b.lastRadius);
                    b.styleHash = outerStyle;
                } else {
                    if (b.innerBlip != 0) { SafeRemoveBlip(b.innerBlip); b.innerBlip = 0; }
                    if (b.starBlip != 0)  { SafeRemoveBlip(b.starBlip);  b.starBlip = 0; }
                    b.activeColorState = -1;
                    return;
                }
            }
            if (wantSearchMod && b.blip != 0) {
                SafeAddBlipModifier(b.blip, HASH_PLAYER_WANTED_MOD_SEARCH);
            }
        }
        if (b.innerBlip != 0) {
            if (!SafeSetBlipStyle(b.innerBlip, innerStyle)) {
                SafeRemoveBlip(b.innerBlip);
                b.innerBlip = Map_BlipAddForRadius(innerStyle, b.lastX, b.lastY, b.lastZ, b.lastInnerRadius, g_cfg.wantedBlipFlag != 0);
                if (b.innerBlip != 0) EnableRadiusBlip3DOcclusion(b.innerBlip, b.lastInnerRadius);
            }
            if (wantSearchMod && b.innerBlip != 0) {
                SafeAddBlipModifier(b.innerBlip, HASH_PLAYER_WANTED_MOD_SEARCH);
            }
        }
        b.activeColorState = desiredState;
        if (labelHash != 0u) {
            if (b.blip != 0) Map_BlipSetTextByHash(b.blip, labelHash);
            if (b.innerBlip != 0) Map_BlipSetTextByHash(b.innerBlip, labelHash);
            if (b.starBlip != 0) Map_BlipSetTextByHash(b.starBlip, labelHash);
        }
        return;
    }
    if (g_resolvedBlueMod == 0u && g_resolvedRedMod == 0u && g_pureColorCompAddr != 0) {
        const int desiredState = wantRed ? 1 : 0;
        if (b.activeColorState == desiredState) return;
        const uint32_t rgb = wantRed ? WANTED_RED_RGB : WANTED_BLUE_RGB;
        SetPureColorModRgb(rgb);
        if (b.activeMod != 0u) {
            Map_BlipRemoveModifier(b.blip, b.activeMod);
        }
        Map_BlipAddModifier(b.blip, HASH_BLIP_MOD_PURE_COLOR);
        b.activeMod        = HASH_BLIP_MOD_PURE_COLOR;
        b.activeColorState = desiredState;
        if (labelHash != 0u) {
            Map_BlipSetTextByHash(b.blip, labelHash);
            if (b.starBlip != 0) Map_BlipSetTextByHash(b.starBlip, labelHash);
        }
        return;
    }
    uint32_t desired = wantRed ? g_resolvedRedMod : g_resolvedBlueMod;
    if (b.activeMod == desired) return;
    if (b.activeMod != 0u) {
        Map_BlipRemoveModifier(b.blip, b.activeMod);
    }
    if (desired != 0u) {
        Map_BlipAddModifier(b.blip, desired);
    }
    b.activeMod = desired;
    if (labelHash != 0u) {
        Map_BlipSetTextByHash(b.blip, labelHash);
        if (b.starBlip != 0) Map_BlipSetTextByHash(b.starBlip, labelHash);
    }
}

static int32_t CreateRadiusBlip(float x, float y, float z, float radius, uint32_t* outStyle) {
    if (!g_blipStylesResolved) ResolveBlipStylesFromTable();
    EnsureViseSearchAreaLabel();

    // Prefer native player wanted-circle styles: start with native search style (0xBA51183D + 0x291894AD),
    // and switch both outer & inner to 0x914F7B04 for synchronized red-blue flashing when spotted.
    if (g_cfg.wantedBlipStyleHash == 0u) {
        int32_t nativeStyled = Map_BlipAddForRadius(HASH_PLAYER_WANTED_STYLE_SEARCH, x, y, z, radius, g_cfg.wantedBlipFlag != 0);
        if (nativeStyled != 0) {
            EnableRadiusBlip3DOcclusion(nativeStyled, radius);
            SafeAddBlipModifier(nativeStyled, HASH_PLAYER_WANTED_MOD_SEARCH);
            if (outStyle) *outStyle = HASH_PLAYER_WANTED_STYLE_SEARCH;
            if (g_searchAreaLabelHash != 0u) {
                Map_BlipSetTextByHash(nativeStyled, g_searchAreaLabelHash);
            }
            return nativeStyled;
        }
        nativeStyled = Map_BlipAddForRadius(HASH_PLAYER_WANTED_STYLE_PRIMARY, x, y, z, radius, g_cfg.wantedBlipFlag != 0);
        if (nativeStyled != 0) {
            EnableRadiusBlip3DOcclusion(nativeStyled, radius);
            if (outStyle) *outStyle = HASH_PLAYER_WANTED_STYLE_PRIMARY;
            if (g_searchAreaLabelHash != 0u) {
                Map_BlipSetTextByHash(nativeStyled, g_searchAreaLabelHash);
            }
            return nativeStyled;
        }
    }

    uint32_t style = g_resolvedRadiusBlipStyle ? g_resolvedRadiusBlipStyle : HASH_BLIP_STYLE_AREA;
    if (outStyle) *outStyle = style;
    int32_t b = Map_BlipAddForRadius(style, x, y, z, radius, g_cfg.wantedBlipFlag != 0);
    if (b == 0) {
        static DWORD s_lastFailLog = 0;
        DWORD now = GetTickCount();
        if (now - s_lastFailLog >= 5000u) {
            s_lastFailLog = now;
            Log(1, "[WANTED-BLIP] WARNING: BLIP_ADD_FOR_RADIUS failed for style=0x%08X", style);
        }
        return 0;
    }
    EnableRadiusBlip3DOcclusion(b, radius);
    if (g_resolvedAreaMod != 0u) {
        Map_BlipAddModifier(b, g_resolvedAreaMod);
    }
    if (g_searchAreaLabelHash != 0u) {
        Map_BlipSetTextByHash(b, g_searchAreaLabelHash);
    }
    return b;
}

static int ClampWantedStars(int wl) {
    if (wl < 1) return 1;
    if (wl > 5) return 5;
    return wl;
}

static void SyncWantedStarBlip(WantedZoneBlip& b, int rawStars, float x, float y, float z) {
    EnsureViseStarBlipsRegistered();
    EnsureViseSearchAreaLabel();
    const int stars = ClampWantedStars(rawStars);
    const uint32_t styleHash = g_starStyleHashes[stars];
    const uint32_t spriteHash = g_starSpriteHashes[stars];
    if (styleHash == 0u || spriteHash == 0u) return;
    const uint32_t labelHash = GetWantedBlipLabelHash(b.activeColorState == 1);

    if (b.starBlip == 0 || !IsBlipHandleAliveInPool(b.starBlip)) {
        b.starBlip = Map_BlipAddForCoords(styleHash, x, y, z);
        if (b.starBlip != 0) {
            b.starLevel = stars;
            if (labelHash != 0u) {
                Map_BlipSetTextByHash(b.starBlip, labelHash);
            }
            Log(1, "[WANTED-BLIP-STAR] Created slot=%u starBlip=%d stars=%d style=0x%08X",
                b.slot, b.starBlip, stars, styleHash);
        }
    } else if (b.starLevel != stars) {
        Map_SetBlipSprite(b.starBlip, spriteHash, false);
        if (labelHash != 0u) {
            Map_BlipSetTextByHash(b.starBlip, labelHash);
        }
        Log(1, "[WANTED-BLIP-STAR] Updated slot=%u starBlip=%d stars=%d->%d",
            b.slot, b.starBlip, b.starLevel, stars);
        b.starLevel = stars;
    }
}

static void RemoveZoneBlipEntry(WantedZoneBlip& b) {
    if (b.innerBlip != 0) SafeRemoveBlip(b.innerBlip);
    if (b.blip != 0) SafeRemoveBlip(b.blip);
    if (b.starBlip != 0) SafeRemoveBlip(b.starBlip);
    b = WantedZoneBlip{};
}

static void ClearAllWantedZoneBlips(const char* reason) {
    int removed = 0;
    for (int i = 0; i < MAX_WANTED_BLIPS; ++i) {
        if (g_zoneBlips[i].blip != 0 || g_zoneBlips[i].innerBlip != 0 || g_zoneBlips[i].starBlip != 0) {
            RemoveZoneBlipEntry(g_zoneBlips[i]);
            ++removed;
        }
    }
    for (int i = 0; i < MAX_SUPPRESSED_NATIVE_BLIPS; ++i) {
        g_suppressedNativeBlips[i] = 0;
    }
    ClearAlertedIncidents();
    if (removed > 0) {
        Log(1, "[WANTED-BLIP] Cleared %d blip(s) (reason=%s)", removed, reason ? reason : "?");
    }
}

static bool IsSuppressedNativeBlip(int32_t h) {
    if (h == 0) return false;
    for (int i = 0; i < MAX_SUPPRESSED_NATIVE_BLIPS; ++i) {
        if (g_suppressedNativeBlips[i] == h) return true;
    }
    return false;
}

static int RecordSuppressedNativeBlip(int32_t h) {
    if (h == 0) return -1;
    for (int i = 0; i < MAX_SUPPRESSED_NATIVE_BLIPS; ++i) {
        if (g_suppressedNativeBlips[i] == h) return i;
        if (g_suppressedNativeBlips[i] == 0) {
            g_suppressedNativeBlips[i] = h;
            return i;
        }
    }
    g_suppressedNativeBlips[0] = h;
    return 0;
}

// Hide the engine's stationary NPC crime-scene blip (style=0x3ED1133E, isRadTgt=0)
// near our active dual-ring wanted circle so the two blips never overlap on the map.
static void SuppressNativeNpcCrimeSceneBlips(int playerWL, DWORD now) {
    static DWORD s_lastScanMs = 0;
    bool anyActive = false;
    for (int k = 0; k < MAX_WANTED_BLIPS; ++k) {
        if (g_zoneBlips[k].blip != 0) {
            anyActive = true;
            break;
        }
    }
    if (!anyActive || !g_gameBase) {
        s_lastScanMs = 0;
        return;
    }
    if (s_lastScanMs != 0 && (now - s_lastScanMs) < 250u) return;
    s_lastScanMs = now;

    uintptr_t pool = 0;
    if (!SafeReadT(g_gameBase + RVA_BLIP_POOL_PTR, pool) || pool <= 0x10000ULL) return;
    uintptr_t base = 0, flags = 0;
    uint32_t stride = 0, count = 0, mask = 0;
    if (!SafeReadT(pool + 0x00u, base)   || base <= 0x10000ULL)  return;
    if (!SafeReadT(pool + 0x08u, stride) || stride < 0x150u || stride > 0x1000u) return;
    if (!SafeReadT(pool + 0x0Cu, count)  || count == 0u || count > 4096u) return;
    if (!SafeReadT(pool + 0x28u, flags)  || flags <= 0x10000ULL) return;
    SafeReadT(pool + 0x30u, mask);

    const uintptr_t radiusVt = g_gameBase + RVA_VTABLE_RADIUS_BLIP_TARGET;
    const float maxMatchDistSq = 35.0f * 35.0f;
    bool seenSuppressed[MAX_SUPPRESSED_NATIVE_BLIPS] = {};

    for (uint32_t i = 0; i < count; ++i) {
        uint32_t slotFlag = 0;
        if (!SafeReadT(flags + static_cast<uintptr_t>(i) * 4u, slotFlag)) continue;
        if (mask != 0u && (slotFlag & mask) != mask) continue;

        const uintptr_t blip = base + static_cast<uintptr_t>(i) * stride;
        int32_t handle = 0;
        if (!SafeReadT(blip + 0x140u, handle) || handle == 0) continue;

        for (int j = 0; j < MAX_SUPPRESSED_NATIVE_BLIPS; ++j) {
            if (g_suppressedNativeBlips[j] == handle) {
                seenSuppressed[j] = true;
            }
        }

        uint32_t style = 0;
        uintptr_t target = 0;
        SafeReadT(blip + 0x88u, style);
        SafeReadT(blip + 0xB0u, target);

        int oursIdx = -1;
        bool isOwnChild = false;
        for (int k = 0; k < MAX_WANTED_BLIPS; ++k) {
            if (g_zoneBlips[k].blip == handle) {
                oursIdx = k;
                break;
            }
            if (g_zoneBlips[k].innerBlip == handle || g_zoneBlips[k].starBlip == handle) {
                isOwnChild = true;
                break;
            }
        }
        if (isOwnChild) continue;
        if (oursIdx >= 0) {
            WantedZoneBlip& own = g_zoneBlips[oursIdx];
            if (!own.loggedBlipIcon) {
                uint8_t ready = 0;
                SafeReadT(blip + 0x14Bu, ready);
                if (ready == 1u) {
                    uint32_t iconHash = 0;
                    uintptr_t iconDesc = 0;
                    SafeReadT(blip + 0x100u, iconHash);
                    SafeReadT(blip + 0xE0u, iconDesc);
                    Log(1, "[WANTED-BLIP-ICON] slot=%u blip=%d style=0x%08X iconHash=0x%08X hasIconDesc=%d",
                        own.slot, own.blip, style, iconHash, iconDesc != 0u ? 1 : 0);
                    own.loggedBlipIcon = true;
                }
            }
            continue;
        }

        // Never touch native blips while the player themselves is wanted.
        if (playerWL > 0) {
            continue;
        }
        if (IsSuppressedNativeBlip(handle)) continue;

        bool isRadTgt = false;
        if (target > 0x10000ULL) {
            uintptr_t tvt = 0;
            if (SafeReadT(target, tvt) && tvt == radiusVt) {
                isRadTgt = true;
            }
        }
        if (isRadTgt || style != HASH_NPC_INCIDENT_STYLE_DEFAULT) continue;

        float bx[3] = {};
        if (!SafeRead(blip + 0xD0u, bx, sizeof(bx))) continue;
        if (!std::isfinite(bx[0]) || !std::isfinite(bx[1])) continue;

        for (int k = 0; k < MAX_WANTED_BLIPS; ++k) {
            const WantedZoneBlip& own = g_zoneBlips[k];
            if (own.blip == 0) continue;
            float dx = bx[0] - own.lastX;
            float dy = bx[1] - own.lastY;
            float d2 = dx * dx + dy * dy;
            if (d2 <= maxMatchDistSq) {
                Map_BlipAddModifier(handle, HASH_BLIP_MOD_HIDDEN);
                int recIdx = RecordSuppressedNativeBlip(handle);
                if (recIdx >= 0 && recIdx < MAX_SUPPRESSED_NATIVE_BLIPS) {
                    seenSuppressed[recIdx] = true;
                }
                Log(1, "[WANTED-BLIP-SUPPRESS] Hid stationary crime-scene blip=%d style=0x%08X near slot=%u (d=%.1fm)",
                    handle, style, own.slot, std::sqrt(d2));
                break;
            }
        }
    }

    for (int j = 0; j < MAX_SUPPRESSED_NATIVE_BLIPS; ++j) {
        if (g_suppressedNativeBlips[j] != 0 && !seenSuppressed[j]) {
            g_suppressedNativeBlips[j] = 0;
        }
    }
}

// Use real engine CLawIncident radii directly without star-level floor overrides.
static void ResolveRealWantedZoneRadii(
        bool hasInc, float nativeInnerR, float nativeOuterR,
        float fallbackInR, float fallbackOutR,
        float& outInnerR, float& outOuterR) {
    auto validR = [](float v) { return std::isfinite(v) && v >= 5.0f && v <= 2500.0f; };
    float inner = fallbackInR;
    float outer = fallbackOutR;
    if (hasInc) {
        const bool hasIn  = validR(nativeInnerR);
        const bool hasOut = validR(nativeOuterR);
        if (hasIn && hasOut) {
            inner = nativeInnerR;
            outer = nativeOuterR;
        } else if (hasOut) {
            inner = nativeOuterR;
            outer = nativeOuterR;
        } else if (hasIn) {
            inner = nativeInnerR;
            outer = nativeInnerR;
        }
    }
    if (!validR(inner)) inner = g_cfg.wantedMapBlipRadius;
    if (!validR(outer)) outer = inner;
    outInnerR = inner;
    outOuterR = outer;
}

// Smoothly step current blip radius toward target radius (exponential ease-out with bounded speed).
static float StepRadiusSmooth(float cur, float target, float dtSec) {
    if (!std::isfinite(cur) || cur < 5.0f) return target;
    if (!std::isfinite(target) || target < 5.0f) return cur;
    const float diff = target - cur;
    const float absDiff = std::fabs(diff);
    if (absDiff <= 0.25f || dtSec <= 0.0f) return target;
    float step = absDiff * (1.0f - std::exp(-4.0f * dtSec));
    const float minStep = 12.0f * dtSec;
    const float maxStep = 300.0f * dtSec;
    if (step < minStep) step = minStep;
    if (step > maxStep) step = maxStep;
    if (step >= absDiff) return target;
    return cur + ((diff > 0.0f) ? step : -step);
}

struct NpcIncidentCircleInfo {
    uintptr_t incAddr       = 0;
    float    posX           = 0.0f; // Real engine last-known coords ([inc+0x3020] or [inc+0x2AD0])
    float    posY           = 0.0f;
    float    posZ           = 0.0f;
    float    innerRadius    = 0.0f;
    float    outerRadius    = 0.0f;
    int      stars          = 0;
    uint32_t lastUpdateTime = 0;    // Engine timestamp ([inc+0xB180] or [inc+0x2C40])
    bool     fromLastSpot   = false;// true=[inc+0x3020] (last spotted), false=[inc+0x2AD0] (search center)
    uint8_t  b26e           = 0;
    uint8_t  b26f           = 0;
    int32_t  b238           = 0;
};

// Query live CLawIncident (+0x3020 exact last-spotted coords / +0x2AD0 official search center,
// timestamps +0xB180 / +0x2C40, inner wanted radius 0x00F4BC40, and outer search radius 0x00C22EB0).
static bool QueryNpcLawIncidentCircle(uint32_t pedSlot, NpcIncidentCircleInfo& out) {
    out = NpcIncidentCircleInfo{};
    if (!g_gameBase) return false;
    uintptr_t pool = 0;
    if (!SafeReadT(g_gameBase + RVA_LAW_INCIDENT_POOL, pool) || pool <= 0x10000ULL) return false;
    uintptr_t base = 0, flags = 0;
    uint32_t stride = 0, count = 0, mask = 0;
    if (!SafeReadT(pool + 0x00u, base)   || base <= 0x10000ULL) return false;
    if (!SafeReadT(pool + 0x08u, stride) || stride < 0xB270u || stride > 0x40000u) return false;
    if (!SafeReadT(pool + 0x0Cu, count)  || count == 0u || count > 256u) return false;
    if (!SafeReadT(pool + 0x28u, flags)  || flags <= 0x10000ULL) return false;
    SafeReadT(pool + 0x30u, mask);

    for (uint32_t i = 0; i < count; ++i) {
        uint32_t slotFlag = 0;
        if (!SafeReadT(flags + static_cast<uintptr_t>(i) * 4u, slotFlag)) continue;
        if (mask != 0u && (slotFlag & mask) != mask) continue;

        const uintptr_t inc = base + static_cast<uintptr_t>(i) * stride;
        int32_t incType = 0;
        if (!SafeReadT(inc + 0x2B58u, incType) || incType != 1) continue;
        uint8_t b26e = 0;
        if (!SafeReadT(inc + 0xB26Eu, b26e) || (b26e & 0x04u) == 0u) continue;
        uint32_t suspectHandle = 0;
        if (!SafeReadT(inc + 0x2A78u, suspectHandle)) continue;
        if ((suspectHandle & 0x1FFFFu) != (pedSlot & 0x1FFFFu)) continue;

        float pos2AD0[3] = {};
        const bool valid2AD0 = SafeRead(inc + 0x2AD0u, pos2AD0, sizeof(pos2AD0)) &&
            std::isfinite(pos2AD0[0]) && std::isfinite(pos2AD0[1]) && std::isfinite(pos2AD0[2]) &&
            (std::fabs(pos2AD0[0]) >= 0.01f || std::fabs(pos2AD0[1]) >= 0.01f);

        float pos3020[3] = {};
        const bool valid3020 = SafeRead(inc + 0x3020u, pos3020, sizeof(pos3020)) &&
            std::isfinite(pos3020[0]) && std::isfinite(pos3020[1]) && std::isfinite(pos3020[2]) &&
            (std::fabs(pos3020[0]) >= 0.01f || std::fabs(pos3020[1]) >= 0.01f);

        if (!valid2AD0 && !valid3020) continue;

        uint32_t t2C40 = 0, tB180 = 0;
        SafeReadT(inc + 0x2C40u, t2C40);
        SafeReadT(inc + 0xB180u, tB180);

        int32_t stars = 0;
        SafeReadT(inc + 0xB224u, stars);

        float rIn = 0.0f, rOut = 0.0f;
        if (g_fnGetIncidentSearchRadius) {
            float v = g_fnGetIncidentSearchRadius(reinterpret_cast<void*>(inc));
            if (std::isfinite(v) && v >= 5.0f && v <= 1000.0f) rIn = v;
        }
        if (g_fnGetIncidentRadius) {
            float v = g_fnGetIncidentRadius(reinterpret_cast<void*>(inc));
            if (std::isfinite(v) && v <= 2500.0f && v >= 5.0f) rOut = v;
        }
        if (rIn < 5.0f && rOut < 5.0f) continue;

        // Prefer [inc+0x3020] (exact last-spotted world pos written by CLawIncident::OnSpotted)
        // when valid and at least as recent as [inc+0x2AD0]; otherwise use [inc+0x2AD0].
        const bool use3020 = valid3020 &&
            (!valid2AD0 || (tB180 != 0u && (t2C40 == 0u || static_cast<int32_t>(tB180 - t2C40) >= 0)));
        if (use3020) {
            out.posX           = pos3020[0];
            out.posY           = pos3020[1];
            out.posZ           = pos3020[2];
            out.lastUpdateTime = (tB180 != 0u) ? tB180 : t2C40;
            out.fromLastSpot   = true;
        } else {
            out.posX           = pos2AD0[0];
            out.posY           = pos2AD0[1];
            out.posZ           = pos2AD0[2];
            out.lastUpdateTime = (t2C40 != 0u) ? t2C40 : tB180;
            out.fromLastSpot   = false;
        }
        out.incAddr     = inc;
        out.innerRadius = rIn;
        out.outerRadius = rOut;
        out.stars       = static_cast<int>(stars);
        out.b26e        = b26e;
        SafeReadT(inc + 0xB26Fu, out.b26f);
        SafeReadT(inc + 0xB238u, out.b238);
        return true;
    }
    return false;
}

// Plan B diagnostic: dump real WantedLevelTuning table (1*..5*) once after world load.
static void DumpWantedTuningTableOnce() {
    static bool s_dumped = false;
    if (s_dumped || !g_fnLookupWantedTuning) return;
    s_dumped = true;
    for (int s = 1; s <= 5; ++s) {
        void* t = g_fnLookupWantedTuning(s);
        if (!t) {
            Log(2, "[WANTED-TUNING] stars=%d ptr=NULL", s);
            continue;
        }
        const uintptr_t addr = reinterpret_cast<uintptr_t>(t);
        float f04 = 0.0f;
        float f24 = 0.0f, f28 = 0.0f, f2c = 0.0f, f30 = 0.0f, f34 = 0.0f, f38 = 0.0f;
        float f3c = 0.0f, f40 = 0.0f, f44 = 0.0f, f48 = 0.0f, f4c = 0.0f, f50 = 0.0f;
        SafeReadT(addr + 0x04u, f04);
        SafeReadT(addr + 0x24u, f24); SafeReadT(addr + 0x28u, f28);
        SafeReadT(addr + 0x2Cu, f2c); SafeReadT(addr + 0x30u, f30);
        SafeReadT(addr + 0x34u, f34); SafeReadT(addr + 0x38u, f38);
        SafeReadT(addr + 0x3Cu, f3c); SafeReadT(addr + 0x40u, f40);
        SafeReadT(addr + 0x44u, f44); SafeReadT(addr + 0x48u, f48);
        SafeReadT(addr + 0x4Cu, f4c); SafeReadT(addr + 0x50u, f50);
        Log(2, "[WANTED-TUNING] stars=%d base04=%.1f | act(air=%.1f/%.1f veh=%.1f/%.1f foot=%.1f/%.1f) | srch(air=%.1f/%.1f veh=%.1f/%.1f foot=%.1f/%.1f)",
            s, f04, f24, f28, f2c, f30, f34, f38, f3c, f40, f44, f48, f4c, f50);
    }
}

// Plan B diagnostic: sample live CLawIncident radius flags for both PLAYER and NPC.
static void SampleActiveIncidentRadiiDiag(uint32_t playerRaw, const EntityRef& playerPed, int nSnaps, DWORD now) {
    if (g_cfg.logLevel < 2 || !g_logFile || !g_gameBase) return;
    static constexpr int MAX_INC_DIAG = 16;
    struct IncDiagPrev {
        uint32_t sus       = 0;
        int32_t  stars     = -1;
        int32_t  b238      = -1;
        uint8_t  b26e      = 0;
        uint8_t  b26f      = 0;
        int      rIn10     = -1;
        int      rOut10    = -1;
        int      inVeh     = -1;
        DWORD    lastLogMs = 0;
    };
    static IncDiagPrev s_prev[MAX_INC_DIAG] = {};

    uintptr_t pool = 0;
    if (!SafeReadT(g_gameBase + RVA_LAW_INCIDENT_POOL, pool) || pool <= 0x10000ULL) return;
    uintptr_t base = 0, flags = 0;
    uint32_t stride = 0, count = 0, mask = 0;
    if (!SafeReadT(pool + 0x00u, base)   || base <= 0x10000ULL) return;
    if (!SafeReadT(pool + 0x08u, stride) || stride < 0xB270u || stride > 0x40000u) return;
    if (!SafeReadT(pool + 0x0Cu, count)  || count == 0u || count > 256u) return;
    if (!SafeReadT(pool + 0x28u, flags)  || flags <= 0x10000ULL) return;
    SafeReadT(pool + 0x30u, mask);

    const uint32_t limit = (count < static_cast<uint32_t>(MAX_INC_DIAG)) ? count : static_cast<uint32_t>(MAX_INC_DIAG);
    for (uint32_t i = 0; i < limit; ++i) {
        IncDiagPrev& prev = s_prev[i];
        uint32_t slotFlag = 0;
        if (!SafeReadT(flags + static_cast<uintptr_t>(i) * 4u, slotFlag) ||
            (mask != 0u && (slotFlag & mask) != mask)) {
            prev = IncDiagPrev{};
            continue;
        }
        const uintptr_t inc = base + static_cast<uintptr_t>(i) * stride;
        int32_t incType = 0;
        uint8_t b26e = 0;
        if (!SafeReadT(inc + 0x2B58u, incType) || incType != 1 ||
            !SafeReadT(inc + 0xB26Eu, b26e) || (b26e & 0x04u) == 0u) {
            prev = IncDiagPrev{};
            continue;
        }
        uint32_t suspectHandle = 0;
        int32_t stars = 0, b238 = 0;
        uint8_t b26f = 0;
        SafeReadT(inc + 0x2A78u, suspectHandle);
        SafeReadT(inc + 0xB224u, stars);
        SafeReadT(inc + 0xB238u, b238);
        SafeReadT(inc + 0xB26Fu, b26f);

        float rIn = 0.0f, rOut = 0.0f;
        if (g_fnGetIncidentSearchRadius) rIn = g_fnGetIncidentSearchRadius(reinterpret_cast<void*>(inc));
        if (g_fnGetIncidentRadius)       rOut = g_fnGetIncidentRadius(reinterpret_cast<void*>(inc));
        const int rIn10  = std::isfinite(rIn)  ? static_cast<int>(rIn * 10.0f + 0.5f)  : -1;
        const int rOut10 = std::isfinite(rOut) ? static_cast<int>(rOut * 10.0f + 0.5f) : -1;

        const bool isPlayer = (g_fnIsLocalPlayer && g_fnIsLocalPlayer(suspectHandle)) ||
                              (playerRaw != 0u && suspectHandle == playerRaw);
        int inVehPed = -1;
        if (isPlayer) {
            if (playerPed.Valid()) inVehPed = IsPedInAnyVehicle(playerPed) ? 1 : 0;
        } else {
            const uint32_t susSlot = suspectHandle & 0x1FFFFu;
            for (int si = 0; si < nSnaps; ++si) {
                if (g_snaps[si].rawSlot == suspectHandle || g_snaps[si].slot == susSlot) {
                    inVehPed = IsPedInAnyVehicle(g_snaps[si].ref) ? 1 : 0;
                    break;
                }
            }
        }

        const bool changed = (prev.sus != suspectHandle) || (prev.stars != stars) || (prev.b238 != b238) ||
                             (prev.b26e != b26e) || (prev.b26f != b26f) ||
                             (prev.rIn10 != rIn10) || (prev.rOut10 != rOut10) || (prev.inVeh != inVehPed);
        if (changed || prev.lastLogMs == 0u || (now - prev.lastLogMs) >= 5000u) {
            Log(2, "[RADIUS-DIAG] inc=%u kind=%s slot=%u stars=%d b238=%d b26e=0x%02X(srch=%d,act=%d) b26f=0x%02X(veh=%d,air=%d) rIn=%.1f rOut=%.1f inVehPed=%d",
                i, isPlayer ? "PLAYER" : "NPC", suspectHandle & 0x1FFFFu, stars, b238,
                static_cast<unsigned>(b26e), (b26e & 0x01u) ? 1 : 0, (b26e & 0x04u) ? 1 : 0,
                static_cast<unsigned>(b26f), (b26f & 0x80u) ? 1 : 0, (b26f & 0x20u) ? 1 : 0,
                rIn, rOut, inVehPed);
            prev.sus       = suspectHandle;
            prev.stars     = stars;
            prev.b238      = b238;
            prev.b26e      = b26e;
            prev.b26f      = b26f;
            prev.rIn10     = rIn10;
            prev.rOut10    = rOut10;
            prev.inVeh     = inVehPed;
            prev.lastLogMs = now;
        }
    }
}

// Update RadiusBlipTarget+0x30 (broadcast float4 radius) in place without blip flicker.
static bool UpdateRadiusBlipInPlace(int32_t blipHandle, float newRadius) {
    if (blipHandle == 0 || !g_gameBase || !std::isfinite(newRadius) || newRadius < 5.0f) return false;
    const uintptr_t blip = FindBlipPtrInPool(blipHandle);
    if (blip == 0) return false;
    const uintptr_t radiusVt = g_gameBase + RVA_VTABLE_RADIUS_BLIP_TARGET;
    uintptr_t target = 0;
    if (!SafeReadT(blip + 0xB0u, target) || target <= 0x10000ULL) return false;
    uintptr_t tvt = 0;
    if (!SafeReadT(target, tvt) || tvt != radiusVt) return false;
    float r4[4] = { newRadius, newRadius, RADIUS_BLIP_3D_HEIGHT_Z, newRadius };
    std::memcpy(reinterpret_cast<void*>(target + 0x30u), r4, sizeof(r4));
    *reinterpret_cast<uint8_t*>(target + 0x42u) = 1u;
    return true;
}

// Pure native wanted-state sight check: queries CPedWantedComponent (C4A) + 0xCCC8
// (engine's live count of cops actively spotting the suspect). No manual LOS fallback.
static bool IsSuspectSpottedByCopsForBlip(const PedSnap& crim, uint8_t* outCcc8) {
    uint8_t ccc8 = 0;
    if (g_fnGetC4A) {
        void* c4a = g_fnGetC4A(crim.rawSlot);
        if (c4a) SafeReadT(reinterpret_cast<uintptr_t>(c4a) + 0xCCC8, ccc8);
    }
    if (outCcc8) *outCcc8 = ccc8;
    return ccc8 > 0;
}

static void MaintainInitialCopSpotHold(int nSnaps, DWORD now) {
    if (g_cfg.initialSpotUntilCopSight == 0) {
        for (int i = 0; i < MAX_SLOTS; ++i) {
            g_track[i].initSpotHoldActive = false;
        }
        return;
    }

    for (int si = 0; si < nSnaps; ++si) {
        const PedSnap& crim = g_snaps[si];
        if (crim.isCop || crim.slot >= static_cast<uint32_t>(MAX_SLOTS)) continue;

        CriminalTrack& tr = g_track[crim.slot];
        if (tr.ref != crim.ref) {
            tr = {};
            tr.ref = crim.ref;
        }
        tr.initSpotHoldActive = false;

        if (!crim.hasC4A || (g_fnIsLocalPlayer && g_fnIsLocalPlayer(crim.rawSlot))) {
            tr.initSpotIncAddr   = 0;
            tr.everSpottedByCop  = false;
            tr.lastInitialSpotMs = 0;
            tr.initSpotRefreshes = 0;
            continue;
        }

        const uintptr_t activeIncAddr = FindActiveLawIncidentForSuspect(crim.rawSlot, crim.slot);
        if (activeIncAddr == 0 || IsPedCuffed(crim.ref) || !IsEntityVisible(crim.ref)) {
            tr.initSpotIncAddr   = 0;
            tr.everSpottedByCop  = false;
            tr.lastInitialSpotMs = 0;
            tr.initSpotRefreshes = 0;
            continue;
        }

        if (activeIncAddr != tr.initSpotIncAddr) {
            tr.initSpotIncAddr   = activeIncAddr;
            tr.everSpottedByCop  = false;
            tr.lastInitialSpotMs = 0;
            tr.initSpotRefreshes = 0;
        }

        if (tr.everSpottedByCop) continue;

        // Check genuine police visual sighting BEFORE refreshing ReportPoliceSpottedPed
        // (since REPORT_POLICE_SPOTTED_PLAYER clears [inc+0xAC24] to 0x1FFFF and never sets [C4A+0xCCC8]).
        uint8_t ccc8 = 0;
        const bool realCcc8 = IsSuspectSpottedByCopsForBlip(crim, &ccc8);

        uint32_t ac24 = 0x1FFFFu;
        bool ac24IsRealCop = false;
        if (SafeReadT(activeIncAddr + 0xAC24u, ac24) && ac24 != 0x1FFFFu && ac24 != 0u) {
            const uint32_t ac24Slot = ac24 & 0x1FFFFu;
            for (int wi = 0; wi < nSnaps; ++wi) {
                const PedSnap& cop = g_snaps[wi];
                if (!cop.isCop) continue;
                if (cop.rawSlot == ac24 || cop.slot == ac24Slot) {
                    ac24IsRealCop = true;
                    break;
                }
            }
        }

        if (realCcc8 || ac24IsRealCop) {
            tr.everSpottedByCop   = true;
            tr.initSpotHoldActive = false;
            Log(1, "[INIT-SPOT] slot=%u FIRST cop sighting confirmed (ccc8=%u ac24=0x%X ac24Cop=%d refreshes=%u) — releasing hold; suspect can now evade normally",
                crim.slot, static_cast<unsigned>(ccc8), ac24, ac24IsRealCop ? 1 : 0, tr.initSpotRefreshes);
            continue;
        }

        // Not yet spotted by any real cop: keep spotted state refreshed so police can locate suspect initially.
        tr.initSpotHoldActive = true;
        if (tr.lastInitialSpotMs == 0 || (now - tr.lastInitialSpotMs) >= static_cast<DWORD>(g_cfg.initialSpotRefreshMs)) {
            ReportPoliceSpottedPed(crim.ref, 0);
            tr.lastInitialSpotMs = now;
            ++tr.initSpotRefreshes;
            if (tr.initSpotRefreshes == 1u) {
                Log(1, "[INIT-SPOT] slot=%u ACTIVE (inc=0x%llX wl=%d) — holding spotted state until first real cop sighting",
                    crim.slot, (unsigned long long)activeIncAddr, GetPedWantedLevel(crim.ref));
            }
        }
    }
}

static bool MoveWantedBlipCluster(WantedZoneBlip& b, float x, float y, float z) {
    b.lastX = x;
    b.lastY = y;
    b.lastZ = z;
    bool ok = Map_SetBlipCoords(b.blip, x, y, z);
    if (b.innerBlip != 0) Map_SetBlipCoords(b.innerBlip, x, y, z);
    if (b.starBlip != 0)  Map_SetBlipCoords(b.starBlip, x, y, z);
    return ok;
}

static void MaintainWantedZoneBlips(int nSnaps, DWORD now) {
    if (!g_cfg.wantedMapBlipEnabled) {
        ClearAllWantedZoneBlips("disabled");
        return;
    }

    struct CachedInc { uint32_t slot; bool has; NpcIncidentCircleInfo info; };
    CachedInc cachedIncs[MAX_WANTED_BLIPS] = {};
    int cachedIncCount = 0;

    // 1. Prune / validate existing blips
    for (int i = 0; i < MAX_WANTED_BLIPS; ++i) {
        WantedZoneBlip& b = g_zoneBlips[i];
        if (b.blip == 0) continue;

        if (!IsBlipHandleAliveInPool(b.blip)) {
            Log(1, "[WANTED-BLIP] Removed slot=%u reason=blip_gone", b.slot);
            RemoveZoneBlipEntry(b);
            continue;
        }

        int foundIdx = -1;
        for (int si = 0; si < nSnaps; ++si) {
            if (g_snaps[si].ref == b.ref) {
                foundIdx = si;
                break;
            }
        }
        if (foundIdx < 0) {
            Log(1, "[WANTED-BLIP] Removed slot=%u reason=missing_or_dead", b.slot);
            RemoveZoneBlipEntry(b);
            continue;
        }

        NpcIncidentCircleInfo activeIncInfo{};
        const bool hasActiveInc = QueryNpcLawIncidentCircle(b.slot, activeIncInfo);
        if (cachedIncCount < MAX_WANTED_BLIPS) {
            cachedIncs[cachedIncCount++] = { b.slot, hasActiveInc, activeIncInfo };
        }

        const PedSnap& crim = g_snaps[foundIdx];
        const char* removeReason = nullptr;
        if (!IsEntityVisible(crim.ref)) removeReason = "invisible";
        else if (IsPedCuffed(crim.ref)) removeReason = "cuffed";
        else if (!IsLawIncidentActive(crim.ref) && GetPedWantedLevel(crim.ref) <= 0 && !hasActiveInc) removeReason = "wanted_cleared";

        if (removeReason) {
            Log(1, "[WANTED-BLIP] Removed slot=%u reason=%s", b.slot, removeReason);
            RemoveZoneBlipEntry(b);
        }
    }

    // 2. Create / update blips for all visible, uncuffed, wanted NPCs (including active search-phase CLawIncidents)
    for (int si = 0; si < nSnaps; ++si) {
        const PedSnap& crim = g_snaps[si];
        if (crim.isCop || !crim.hasC4A) continue;
        if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(crim.rawSlot)) continue;
        const int liveStars = GetPedWantedLevel(crim.ref);
        NpcIncidentCircleInfo incInfo{};
        bool hasInc = false;
        bool incFoundInCache = false;
        for (int ci = 0; ci < cachedIncCount; ++ci) {
            if (cachedIncs[ci].slot == crim.slot) {
                hasInc = cachedIncs[ci].has;
                incInfo = cachedIncs[ci].info;
                incFoundInCache = true;
                break;
            }
        }
        if (!incFoundInCache) {
            hasInc = QueryNpcLawIncidentCircle(crim.slot, incInfo);
        }
        if (!IsLawIncidentActive(crim.ref) && liveStars <= 0 && !hasInc) continue;
        if (IsPedCuffed(crim.ref)) continue;
        if (!IsEntityVisible(crim.ref)) continue;

        int slotIdx = -1;
        for (int i = 0; i < MAX_WANTED_BLIPS; ++i) {
            if (g_zoneBlips[i].blip != 0 && g_zoneBlips[i].ref == crim.ref) {
                slotIdx = i;
                break;
            }
        }

        if (slotIdx < 0) {
            for (int i = 0; i < MAX_WANTED_BLIPS; ++i) {
                if (g_zoneBlips[i].blip == 0) {
                    slotIdx = i;
                    break;
                }
            }
            if (slotIdx < 0) continue;

            const float initX = hasInc ? incInfo.posX : crim.x;
            const float initY = hasInc ? incInfo.posY : crim.y;
            const float initZ = hasInc ? incInfo.posZ : crim.z;
            const int initStars = (incInfo.stars > 0) ? incInfo.stars : liveStars;
            float initInR = 0.0f, initOutR = 0.0f;
            ResolveRealWantedZoneRadii(hasInc, incInfo.innerRadius, incInfo.outerRadius,
                                       g_cfg.wantedMapBlipRadius, g_cfg.wantedMapBlipRadius,
                                       initInR, initOutR);

            uint32_t chosenStyle = 0u;
            int32_t blip = CreateRadiusBlip(initX, initY, initZ, initOutR, &chosenStyle);
            if (blip == 0) continue;

            WantedZoneBlip& b = g_zoneBlips[slotIdx];
            b = WantedZoneBlip{};
            b.ref               = crim.ref;
            b.slot              = crim.slot;
            b.blip              = blip;
            b.styleHash         = chosenStyle;
            b.lastX             = initX;
            b.lastY             = initY;
            b.lastZ             = initZ;
            b.lastRadius        = initOutR;
            b.targetRadius      = initOutR;
            b.lastInnerRadius   = initInR;
            b.targetInnerRadius = initInR;
            b.lastRadiusTickMs  = now;
            b.initIncTime       = hasInc ? incInfo.lastUpdateTime : 0u;
            b.lastIncTime       = b.initIncTime;
            if (hasInc) {
                b.lastIncX      = incInfo.posX;
                b.lastIncY      = incInfo.posY;
                b.lastIncZ      = incInfo.posZ;
                b.hasLastIncPos = true;
            }
            ApplyWantedBlipVisual(b, false);
            SyncWantedStarBlip(b, initStars, initX, initY, initZ);
            Log(1, "[WANTED-BLIP] Created slot=%u blip=%d starBlip=%d stars=%d style=0x%08X rIn=%.1f rOut=%.1f (b26e=0x%02X b26f=0x%02X inc=%d src=%s) pos=(%.1f,%.1f,%.1f) state=BLUE_STATIC",
                crim.slot, blip, b.starBlip, b.starLevel, chosenStyle,
                initInR, initOutR, static_cast<unsigned>(incInfo.b26e), static_cast<unsigned>(incInfo.b26f),
                hasInc ? 1 : 0, (hasInc && incInfo.fromLastSpot) ? "3020" : "2AD0", initX, initY, initZ);
            const uintptr_t incAddr = hasInc ? incInfo.incAddr : 0u;
            if (!HasAlertedIncident(crim.ref, incAddr, now)) {
                CrimeKind alertCrime = (crim.slot < MAX_SLOTS) ? g_track[crim.slot].lastCrimeKind : CRIME_NONE;
                TriggerCrimeReportedAlert(alertCrime, now);
                MarkAlertedIncident(crim.ref, incAddr, now);
            }
        }

        WantedZoneBlip& b = g_zoneBlips[slotIdx];
        const int effStars = (incInfo.stars > 0) ? incInfo.stars : ((liveStars > 0) ? liveStars : b.starLevel);

        float tgtInR = 0.0f, tgtOutR = 0.0f;
        ResolveRealWantedZoneRadii(hasInc, incInfo.innerRadius, incInfo.outerRadius,
                                   b.targetInnerRadius, b.targetRadius,
                                   tgtInR, tgtOutR);
        if (std::fabs(tgtInR - b.targetInnerRadius) > 0.5f || std::fabs(tgtOutR - b.targetRadius) > 0.5f) {
            Log(1, "[WANTED-BLIP-RADIUS] slot=%u stars=%d target rIn=%.1f->%.1f rOut=%.1f->%.1f (b26e=0x%02X b26f=0x%02X b238=%d)",
                b.slot, effStars, b.targetInnerRadius, tgtInR, b.targetRadius, tgtOutR,
                static_cast<unsigned>(incInfo.b26e), static_cast<unsigned>(incInfo.b26f), incInfo.b238);
            b.targetInnerRadius = tgtInR;
            b.targetRadius      = tgtOutR;
        }
        float dtSec = (b.lastRadiusTickMs != 0u && now >= b.lastRadiusTickMs)
            ? static_cast<float>(now - b.lastRadiusTickMs) / 1000.0f
            : 0.05f;
        if (dtSec > 0.25f) dtSec = 0.25f;
        b.lastRadiusTickMs = now;
        const float newOutR = StepRadiusSmooth(b.lastRadius, b.targetRadius, dtSec);
        const float newInR  = StepRadiusSmooth(b.lastInnerRadius, b.targetInnerRadius, dtSec);
        if (std::fabs(newOutR - b.lastRadius) > 0.1f) {
            if (UpdateRadiusBlipInPlace(b.blip, newOutR)) {
                b.lastRadius = newOutR;
            }
        }
        if (std::fabs(newInR - b.lastInnerRadius) > 0.1f) {
            if (b.innerBlip == 0 || UpdateRadiusBlipInPlace(b.innerBlip, newInR)) {
                b.lastInnerRadius = newInR;
            }
        }

        bool incPosChanged = false;
        if (hasInc) {
            const float dIx = incInfo.posX - b.lastIncX;
            const float dIy = incInfo.posY - b.lastIncY;
            const float incMoveD2 = dIx * dIx + dIy * dIy;
            incPosChanged = (!b.hasLastIncPos) ||
                            (incInfo.lastUpdateTime != 0u && incInfo.lastUpdateTime != b.lastIncTime && incMoveD2 > 0.25f) ||
                            (incMoveD2 > 2.25f);
        }

        uint8_t ccc8 = 0;
        bool realSpottedNow = IsSuspectSpottedByCopsForBlip(crim, &ccc8);
        bool initHoldNow = (crim.slot < static_cast<uint32_t>(MAX_SLOTS) &&
                            g_track[crim.slot].ref == crim.ref &&
                            g_track[crim.slot].initSpotHoldActive);
        bool isSpottedNow = realSpottedNow || initHoldNow;

        if (isSpottedNow) {
            // While cops have eyes on the suspect (or during initial pre-sighting hold),
            // track the suspect's live coordinates smoothly.
            const float tgtX = crim.x;
            const float tgtY = crim.y;
            const float tgtZ = crim.z;
            b.lastSpottedMs = now;
            bool moveOk = MoveWantedBlipCluster(b, tgtX, tgtY, tgtZ);
            SyncWantedStarBlip(b, effStars, tgtX, tgtY, tgtZ);

            const bool isNativeDual = (b.styleHash == HASH_NPC_INCIDENT_STYLE_DEFAULT || b.styleHash == HASH_PLAYER_WANTED_STYLE_SEARCH || b.styleHash == HASH_PLAYER_WANTED_STYLE_PRIMARY);
            if (!b.spotted) {
                b.spotted     = true;
                b.flashRed    = true;
                b.lastFlashMs = now;
                ApplyWantedBlipVisual(b, true);
                Log(1, "[WANTED-BLIP] slot=%u state=SPOTTED_FLASHING (ccc8=%u initHold=%d innerBlip=%d moveOk=%d rIn=%.1f rOut=%.1f) pos=(%.1f,%.1f,%.1f)",
                    b.slot, static_cast<unsigned>(ccc8), initHoldNow ? 1 : 0, b.innerBlip, moveOk ? 1 : 0, b.lastInnerRadius, b.lastRadius, tgtX, tgtY, tgtZ);
            } else if (!isNativeDual && (now - b.lastFlashMs) >= static_cast<DWORD>(g_cfg.wantedBlipFlashMs)) {
                b.flashRed    = !b.flashRed;
                b.lastFlashMs = now;
                ApplyWantedBlipVisual(b, b.flashRed);
            }
        } else {
            const bool isNativeDual = (b.styleHash == HASH_NPC_INCIDENT_STYLE_DEFAULT || b.styleHash == HASH_PLAYER_WANTED_STYLE_SEARCH || b.styleHash == HASH_PLAYER_WANTED_STYLE_PRIMARY);
            if (b.spotted) {
                if ((now - b.lastSpottedMs) < static_cast<DWORD>(g_cfg.wantedBlipLostGraceMs)) {
                    // Grace period: track real engine last-known updates without flickering
                    if (hasInc && incPosChanged) {
                        MoveWantedBlipCluster(b, incInfo.posX, incInfo.posY, incInfo.posZ);
                    }
                    if (!isNativeDual && (now - b.lastFlashMs) >= static_cast<DWORD>(g_cfg.wantedBlipFlashMs)) {
                        b.flashRed    = !b.flashRed;
                        b.lastFlashMs = now;
                        ApplyWantedBlipVisual(b, b.flashRed);
                    }
                } else {
                    // Lost sight: switch both inner & outer rings to native solid blue and snap to real engine last-known pos
                    bool engineSnapped = false;
                    if (hasInc) {
                        const float dSx = incInfo.posX - b.lastX;
                        const float dSy = incInfo.posY - b.lastY;
                        const float snapD2 = dSx * dSx + dSy * dSy;
                        const bool enginePosFresh =
                            (incInfo.lastUpdateTime != 0u && incInfo.lastUpdateTime != b.initIncTime) ||
                            (snapD2 <= 45.0f * 45.0f);
                        if (enginePosFresh && snapD2 > 0.25f) {
                            MoveWantedBlipCluster(b, incInfo.posX, incInfo.posY, incInfo.posZ);
                            engineSnapped = true;
                        }
                    }
                    b.spotted  = false;
                    b.flashRed = false;
                    ApplyWantedBlipVisual(b, false);
                    Log(1, "[WANTED-BLIP] slot=%u state=LOST_SIGHT_BLUE rIn=%.1f rOut=%.1f pos=(%.1f,%.1f,%.1f) (engineSnap=%d src=%s)",
                        b.slot, b.lastInnerRadius, b.lastRadius, b.lastX, b.lastY, b.lastZ,
                        engineSnapped ? 1 : 0, (hasInc && incInfo.fromLastSpot) ? "3020" : "2AD0");
                }
            } else if (hasInc && incPosChanged) {
                MoveWantedBlipCluster(b, incInfo.posX, incInfo.posY, incInfo.posZ);
                Log(1, "[WANTED-BLIP] slot=%u synced search center to real last-known pos=(%.1f,%.1f,%.1f) (src=%s t=%u)",
                    b.slot, incInfo.posX, incInfo.posY, incInfo.posZ,
                    incInfo.fromLastSpot ? "3020" : "2AD0", incInfo.lastUpdateTime);
            }
            SyncWantedStarBlip(b, effStars, b.lastX, b.lastY, b.lastZ);
        }

        if (hasInc) {
            b.lastIncTime   = incInfo.lastUpdateTime;
            b.lastIncX      = incInfo.posX;
            b.lastIncY      = incInfo.posY;
            b.lastIncZ      = incInfo.posZ;
            b.hasLastIncPos = true;
        }
    }
}

// Safely attach C4A + C40 to a non-player NPC using Rockstar's exact LAW::REPORT_CRIME sequence (0x03E99C8E)
static bool EnsureNpcLawComponents(uintptr_t pedObj, uint32_t rawSlot) {
    if (!pedObj || !g_fnHasC4A || !g_fnAttachC4A || !g_fnHasC40 || !g_fnAttachC40) return false;
    // Hard safety guard: never attach to local player
    if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(rawSlot)) return false;

    void* ecsMgr = nullptr;
    if (!SafeReadT(g_gameBase + RVA_PED_ECS_MGR, ecsMgr) || !ecsMgr) return false;

    if (!g_fnHasC4A(rawSlot)) {
        uint32_t c4aUsedNow = 0, c4aCapNow = 0;
        if (ReadC4APoolUsage(c4aUsedNow, c4aCapNow) && c4aCapNow > 4u && (c4aUsedNow + 4u) >= c4aCapNow) {
            Log(1, "[ATTACH-C4A] Skip attach slot=%u: C4A pool near capacity (%u/%u)",
                rawSlot & 0x1FFFFu, c4aUsedNow, c4aCapNow);
            return false;
        }
        void* c4a = g_fnAttachC4A(ecsMgr, reinterpret_cast<void*>(pedObj));
        if (!c4a) return false;
        // Exact flag set by LAW::REPORT_CRIME @ 0x143E99CA2
        *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(c4a) + 0xCC64) |= 0x02;
    }

    if (!g_fnHasC40(rawSlot)) {
        g_fnAttachC40(ecsMgr, reinterpret_cast<void*>(pedObj));
    }

    return g_fnHasC4A(rawSlot) != 0;
}

// Build the shared API table once per report call; all pointers are bound in DllMain.
static npc_wanted_report::Api MakeNpcWantedReportApi() {
    npc_wanted_report::Api api{};
    api.reportInit     = g_fnReportInit;
    api.reportSetup    = g_fnReportSetup;
    api.crimeDescHash  = g_fnCrimeDescHash;
    api.threshold      = g_fnThreshold;
    api.capturePedDesc = g_fnCapturePedDesc;
    api.captureVehDesc = g_fnCaptureVehDesc;
    api.reportFin      = g_fnReportFin;
    api.reportCrime    = g_fnReportCrime;
    return api;
}

// Unified NPC wanted method (v6): C4A/C40 already attached by
// EnsureNpcLawComponents + NpcCrimeReport's witness-feed patch; now the wanted
// report itself is built and submitted by the shared direct CCrimeReport builder
// (same code as PoliceAiFix Fix2/Fix3) instead of RaiseWantedLevel.
static bool SubmitNpcWantedReport(const PedSnap& crim, int stars, int* outDelta = nullptr) {
    if (crim.pedObj == 0 || !crim.hasC4A || !g_fnGetC4A) return false;
    if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(crim.rawSlot)) return false; // NEVER target the local player
    void* c4a = g_fnGetC4A(crim.rawSlot);
    if (!c4a) return false;
    // Same pre-step as PoliceAiFix's report path: allow arrest only for 1-2 star suspects.
    SetCanLawArrest(crim.ref, stars <= 2);
    return npc_wanted_report::SubmitBlueCircleReportWithNpcDesc(
        MakeNpcWantedReportApi(), reinterpret_cast<void*>(crim.pedObj), c4a, stars,
        g_cfg.attachDescription != 0, outDelta);
}


// ============================================================================
// Main Script Fiber
// ============================================================================
static std::atomic<bool> g_stopRequested{false};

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
static constexpr uint32_t HASH_REL_NO_REL    = Joaat("NO_RELATIONSHIP");

static inline bool IsCivilianRelGroup(uint32_t h) {
    return h == 0 || h == HASH_REL_CIVMALE || h == HASH_REL_CIVFEMALE || h == HASH_REL_NO_REL;
}

static uint64_t g_reportRngState = 0;

static uint64_t NextReportRand64() {
    if (g_reportRngState == 0) {
        LARGE_INTEGER qpc{};
        QueryPerformanceCounter(&qpc);
        g_reportRngState = static_cast<uint64_t>(qpc.QuadPart) ^
                           (static_cast<uint64_t>(GetTickCount64()) << 17) ^
                           (static_cast<uint64_t>(GetCurrentProcessId()) * 0x9E3779B97F4A7C15ULL);
        if (g_reportRngState == 0) g_reportRngState = 0xD1B54A32D192ED03ULL;
    }
    uint64_t z = (g_reportRngState += 0x9E3779B97F4A7C15ULL);
    z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
    z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
    return z ^ (z >> 31);
}

static int RandIntInclusive(int lo, int hi) {
    if (hi <= lo) return lo;
    const uint64_t span = static_cast<uint64_t>(hi - lo) + 1ULL;
    return lo + static_cast<int>(NextReportRand64() % span);
}

static void ReloadRuntimeConfig() {
    if (!g_iniPath[0]) return;
    auto rdInt = [](const char* key, int def) -> int {
        return static_cast<int>(GetPrivateProfileIntA("NpcCrimeReport", key, def, g_iniPath));
    };
    auto rdFloat = [](const char* key, float def) -> float {
        char buf[64] = {};
        GetPrivateProfileStringA("NpcCrimeReport", key, "", buf, sizeof(buf), g_iniPath);
        if (!buf[0]) return def;
        char* end = nullptr;
        float v = std::strtof(buf, &end);
        return (end != buf && std::isfinite(v)) ? v : def;
    };

    g_cfg.reportShooting           = rdInt("report_shooting", g_cfg.reportShooting);
    g_cfg.reportMelee              = rdInt("report_melee", g_cfg.reportMelee);
    g_cfg.reportCarjack            = rdInt("report_carjack", g_cfg.reportCarjack);
    g_cfg.allowReportWhenPlayerWanted = rdInt("allow_report_when_player_wanted", g_cfg.allowReportWhenPlayerWanted);
    g_cfg.oneBlueCircleAtATime     = rdInt("one_blue_circle_at_a_time", g_cfg.oneBlueCircleAtATime);
    g_cfg.reportChancePercent      = rdInt("report_chance_percent", g_cfg.reportChancePercent);
    g_cfg.reportDelayMinMs         = rdInt("report_delay_min_ms", g_cfg.reportDelayMinMs);
    g_cfg.reportDelayMaxMs         = rdInt("report_delay_max_ms", g_cfg.reportDelayMaxMs);
    g_cfg.postCircleCooldownMs     = rdInt("post_circle_cooldown_ms", g_cfg.postCircleCooldownMs);
    g_cfg.starsShooting            = rdInt("stars_shooting", g_cfg.starsShooting);
    g_cfg.starsMelee               = rdInt("stars_melee", g_cfg.starsMelee);
    g_cfg.starsCarjack             = rdInt("stars_carjack", g_cfg.starsCarjack);
    g_cfg.witnessRadius            = rdFloat("witness_radius", g_cfg.witnessRadius);
    g_cfg.gunWitnessRadius         = rdFloat("gun_witness_radius", g_cfg.gunWitnessRadius);
    g_cfg.witnessRequireLos        = rdInt("witness_require_los", g_cfg.witnessRequireLos);
    g_cfg.wantedMapBlipEnabled     = rdInt("wanted_map_blip_enabled", g_cfg.wantedMapBlipEnabled);
    g_cfg.wantedMapBlipRadius      = rdFloat("wanted_map_blip_radius", g_cfg.wantedMapBlipRadius);
    g_cfg.wantedMapBlipOpacity     = rdFloat("wanted_map_blip_opacity", g_cfg.wantedMapBlipOpacity);
    g_cfg.notifyMode               = (rdInt("notify_mode", g_cfg.notifyMode) != 0) ? 1 : 0;
    g_cfg.notifyHudType            = rdInt("notify_hud_type", g_cfg.notifyHudType);
    if (g_cfg.notifyHudType != 4) g_cfg.notifyHudType = 11;
    g_cfg.notifyShowDetail         = rdInt("notify_show_detail", g_cfg.notifyShowDetail);
    g_cfg.blueCircleScannerAudio   = rdInt("blue_circle_scanner_audio", g_cfg.blueCircleScannerAudio);
    g_cfg.missionGuardEnabled      = rdInt("mission_guard_enabled", g_cfg.missionGuardEnabled);
    g_cfg.missionGuardResumeDelayMs = rdInt("mission_guard_resume_delay_ms", g_cfg.missionGuardResumeDelayMs);
    g_cfg.filterPop7Peds           = rdInt("filter_pop7_peds", g_cfg.filterPop7Peds);
    g_cfg.meleeMinDamage           = rdInt("melee_min_damage", g_cfg.meleeMinDamage);
    const int newLogLevel          = rdInt("log_level", g_cfg.logLevel);

    if (g_cfg.reportChancePercent < 0)   g_cfg.reportChancePercent = 0;
    if (g_cfg.reportChancePercent > 100) g_cfg.reportChancePercent = 100;
    if (g_cfg.reportDelayMinMs < 500)    g_cfg.reportDelayMinMs = 500;
    if (g_cfg.reportDelayMinMs > 30000)  g_cfg.reportDelayMinMs = 30000;
    if (g_cfg.reportDelayMaxMs < g_cfg.reportDelayMinMs) g_cfg.reportDelayMaxMs = g_cfg.reportDelayMinMs;
    if (g_cfg.reportDelayMaxMs > 60000)  g_cfg.reportDelayMaxMs = 60000;
    if (g_cfg.postCircleCooldownMs < 0)  g_cfg.postCircleCooldownMs = 0;
    if (g_cfg.wantedMapBlipRadius < 10.0f)  g_cfg.wantedMapBlipRadius = 10.0f;
    if (g_cfg.wantedMapBlipRadius > 150.0f) g_cfg.wantedMapBlipRadius = 150.0f;
    if (g_cfg.wantedMapBlipOpacity > 0.0f) {
        if (g_cfg.wantedMapBlipOpacity < 0.15f) g_cfg.wantedMapBlipOpacity = 0.15f;
        if (g_cfg.wantedMapBlipOpacity > 0.90f) g_cfg.wantedMapBlipOpacity = 0.90f;
    }
    if (g_cfg.meleeMinDamage < 0)   g_cfg.meleeMinDamage = 0;
    if (g_cfg.meleeMinDamage > 100) g_cfg.meleeMinDamage = 100;
    if (g_cfg.missionGuardResumeDelayMs < 0)     g_cfg.missionGuardResumeDelayMs = 0;
    if (g_cfg.missionGuardResumeDelayMs > 10000) g_cfg.missionGuardResumeDelayMs = 10000;
    g_missionGuard.enabled = g_cfg.missionGuardEnabled != 0;
    g_missionGuard.resumeDelayMs = static_cast<DWORD>(g_cfg.missionGuardResumeDelayMs);

    AcquireSRWLockExclusive(&g_logLock);
    if (newLogLevel > 0 && !g_logFile) {
        char tmp[MAX_PATH] = {};
        if (GetTempPathA(MAX_PATH, tmp) > 0) {
            char logPath[MAX_PATH] = {};
            std::snprintf(logPath, sizeof(logPath), "%sNpcCrimeReport.log", tmp);
            g_logFile = std::fopen(logPath, "a");
        }
    } else if (newLogLevel <= 0 && g_logFile) {
        std::fflush(g_logFile);
        std::fclose(g_logFile);
        g_logFile = nullptr;
    }
    g_cfg.logLevel = newLogLevel;
    ReleaseSRWLockExclusive(&g_logLock);

    Log(1, "[SETTINGS] Hot-reloaded NpcCrimeReport.ini (pop7=%d guard=%d chance=%d%% blip=%d logLevel=%d)",
        g_cfg.filterPop7Peds, g_cfg.missionGuardEnabled, g_cfg.reportChancePercent,
        g_cfg.wantedMapBlipEnabled, g_cfg.logLevel);
}

static void ScriptMain() {
    Log(1, "=== NpcCrimeReport v1.20.3 started (witnessR=%.0fm gunR=%.0fm witLos=%d oneCircle=%d postCD=%dms meleeConfirm=%dms meleeMinDmg=%d stars=%d/%d patch=%d recogPatch=%d clamp1Star=%d nativeReport=%d dispCoords=%d fallback=%d delay=%d-%dms chance=%d%% missCD=%dms notify=%d hudNotice=%d hudType=%d scanner=%d copSpot=%d/%.0fm/los=%d initSpot=%d/%dms mapBlip=%d/%.1fm/%dms/%dms flag=%d blipOp=%.2f filterPop7=%d) ===",
        g_cfg.witnessRadius, g_cfg.gunWitnessRadius, g_cfg.witnessRequireLos,
        g_cfg.oneBlueCircleAtATime, g_cfg.postCircleCooldownMs, g_cfg.meleeConfirmMs, g_cfg.meleeMinDamage,
        g_cfg.starsShooting, g_cfg.starsMelee,
        g_cfg.enableWitnessFeedPatch, g_cfg.enablePoliceRecogPatches, g_cfg.clamp1StarNonLethal,
        g_cfg.useNativeReportCrime, g_cfg.nativeReportDispatchCoords, g_cfg.enableFallbackReport,
        g_cfg.reportDelayMinMs, g_cfg.reportDelayMaxMs, g_cfg.reportChancePercent, g_cfg.reportMissCooldownMs,
        g_cfg.notifyMode, vh::hudNotice != nullptr ? 1 : 0, g_cfg.notifyHudType,
        g_cfg.blueCircleScannerAudio,
        g_cfg.copSpotAssist, g_cfg.copSpotRadius, g_cfg.copSpotRequireLos,
        g_cfg.initialSpotUntilCopSight, g_cfg.initialSpotRefreshMs,
        g_cfg.wantedMapBlipEnabled, g_cfg.wantedMapBlipRadius, g_cfg.wantedBlipFlashMs, g_cfg.wantedBlipLostGraceMs,
        g_cfg.wantedBlipFlag, g_cfg.wantedMapBlipOpacity, g_cfg.filterPop7Peds);
    RefreshGameLanguage(GetTickCount64(), true);
    if (!g_loggedBlipColors && g_cfg.wantedMapBlipEnabled) {
        int32_t br = 0, bg = 0, bb = 0, ba = 0;
        int32_t rr = 0, rg = 0, rb = 0, ra = 0;
        Hud_GetColorFromName(HASH_COLOR_BLUE, br, bg, bb, ba);
        Hud_GetColorFromName(HASH_COLOR_RED, rr, rg, rb, ra);
        Log(1, "[WANTED-BLIP-INIT] COLOR_BLUE=(%d,%d,%d,%d) COLOR_RED=(%d,%d,%d,%d)",
            br, bg, bb, ba, rr, rg, rb, ra);
        ResolveBlipStylesFromTable();
        g_loggedBlipColors = true;
    }
    Log(1, "[COLLISION-GUARD] Vehicle contacts excluded from melee; actual melee evidence required (cop/witness policy unchanged)");
    Log(1, "[MISSION-GUARD] enabled=%d resumeDelayMs=%d flag=%d",
        g_cfg.missionGuardEnabled, g_cfg.missionGuardResumeDelayMs, mission_guard::ReadMissionFlag(g_gameBase) ? 1 : 0);

    bool loggedPools          = false;
    bool loggedFirstPeds      = false;
    bool wasBlueCircleBusy    = false;
    uintptr_t playerVt        = 0;
    DWORD lastStatsLog        = GetTickCount();
    DWORD lastBlueCircleClear = 0;
    DWORD reportLockUntilMs   = 0;
    uint32_t totalAttached    = 0;
    uint32_t totalNativeWit   = 0;
    uint32_t totalFallbacks   = 0;

    while (!g_stopRequested.load(std::memory_order_acquire)) {
        // Shared mission gate: while SET_MISSION_FLAG is active, stop ALL NpcCrimeReport
        // behaviour, including the global witness-feed patch and HUD scanner hold.
        if (g_cfg.enabled) {
            if (RefreshGameLanguage(GetTickCount64()) && g_cfg.wantedMapBlipEnabled) {
                EnsureViseSearchAreaLabel();
            }
            const DWORD guardNow = GetTickCount();
            bool cutscenePlaying = false;
            {
                vh::nativeInit(mission_guard::HASH_IS_CUTSCENE_PLAYING);
                uint64_t* r = vh::nativeCall();
                cutscenePlaying = r && ((r[0] & 0xFF) != 0);
            }
            const mission_guard::Transition mt = g_missionGuard.Update(g_gameBase, guardNow, cutscenePlaying);
            if (mt == mission_guard::kEntered) {
                Log(1, "[MISSION-GUARD] SUSPEND mission=%d pedSwap=%d cutscene=%d — NpcCrimeReport off (engine patches uninstalled, pending state cleared)",
                    g_missionGuard.lastMissionFlag ? 1 : 0,
                    g_missionGuard.lastPedSwap ? 1 : 0,
                    g_missionGuard.lastCutscene ? 1 : 0);
                g_lastNotifyTriggerMs = 0;
                ClearAllWantedZoneBlips("mission_suspend");
                UninstallAllEnginePatches();
                g_threatClampActive.store(false, std::memory_order_release);
                g_enginePatchRetryPending = false;
                for (int i = 0; i < MAX_SLOTS; ++i) g_track[i] = CriminalTrack{};
                for (int i = 0; i < MAX_SLOTS; ++i) g_hpTrack[i] = PedHealthTrack{};
                g_playerHpTrack = PedHealthTrack{};
                loggedPools = false;
                loggedFirstPeds = false;
                wasBlueCircleBusy = false;
                reportLockUntilMs = 0;
                lastBlueCircleClear = 0;
                lastStatsLog = GetTickCount();
            } else if (mt == mission_guard::kExited) {
                Log(1, "[MISSION-GUARD] RESUME flag=0 — NpcCrimeReport resuming fresh");
                g_lastNotifyTriggerMs = 0;
                if (g_cfg.enableWitnessFeedPatch || g_cfg.enablePoliceRecogPatches || g_cfg.enableNpcDynamicRadiusPatch) {
                    if (!InstallAllEnginePatches()) {
                        g_enginePatchRetryPending = true;
                        g_lastEnginePatchRetryMs = GetTickCount();
                    }
                }
                g_threatClampActive.store(g_cfg.clamp1StarNonLethal != 0 && g_enqueueHookInstalled, std::memory_order_release);
                for (int i = 0; i < MAX_SLOTS; ++i) g_track[i] = CriminalTrack{};
                for (int i = 0; i < MAX_SLOTS; ++i) g_hpTrack[i] = PedHealthTrack{};
                g_playerHpTrack = PedHealthTrack{};
                loggedFirstPeds = false;
                wasBlueCircleBusy = false;
                reportLockUntilMs = 0;
                lastBlueCircleClear = 0;
                lastStatsLog = GetTickCount();
            }
            if (g_missionGuard.IsSuspended()) {
                // If an atomic uninstall failed at the entry edge (e.g. transient
                // VirtualProtect failure), retry about once per second while suspended.
                if (AnyEnginePatchInstalled()) {
                    const DWORD retryNow = GetTickCount();
                    if ((retryNow - g_lastEnginePatchRetryMs) >= 1000u) {
                        g_lastEnginePatchRetryMs = retryNow;
                        UninstallAllEnginePatches();
                    }
                }
                MaintainScannerAudio(GetTickCount64(), false);
                vh::scriptWait(static_cast<DWORD>(g_cfg.tickMs));
                continue;
            }
        }
        // If any engine patch failed to re-install at RESUME (transient VirtualProtect
        // failure / context mismatch), retry about once per second while active.
        if (g_enginePatchRetryPending && (g_cfg.enableWitnessFeedPatch || g_cfg.enablePoliceRecogPatches || g_cfg.enableNpcDynamicRadiusPatch)) {
            const DWORD retryNow = GetTickCount();
            if ((retryNow - g_lastEnginePatchRetryMs) >= 1000u) {
                g_lastEnginePatchRetryMs = retryNow;
                if (InstallAllEnginePatches()) g_enginePatchRetryPending = false;
            }
        }
        vh::scriptWait(static_cast<DWORD>(g_cfg.tickMs));
        if (!g_cfg.enabled) continue;
        static LARGE_INTEGER s_qpcFreq{};
        if (s_qpcFreq.QuadPart == 0) QueryPerformanceFrequency(&s_qpcFreq);
        LARGE_INTEGER qpcTickStart{};
        QueryPerformanceCounter(&qpcTickStart);
        fast_mem::BeginTick(GetTickCount());
        static uint32_t s_peoSettingsSeq = 0;
        if (PeoSettingsCoord::PollModuleChanged(PeoSettingsCoord::MOD_NPC_CRIME, s_peoSettingsSeq)) {
            ReloadRuntimeConfig();
        }

        PoolMeta pp{};
        if (!ReadPoolMeta(RVA_PED_POOL, pp)) continue;

        uint32_t c4aUsed = 0, c4aCap = 0;
        bool hasC4AMeta = ReadC4APoolUsage(c4aUsed, c4aCap);

        if (!loggedPools) {
            Log(1, "[POOL] PedPool base=0x%llX stride=0x%X count=%u | C4APool used=%u cap=%u",
                (unsigned long long)pp.base, pp.stride, pp.count, c4aUsed, c4aCap);
            DumpWantedTuningTableOnce();
            loggedPools = true;
        }

        EntityRef playerPed    = GetPlayerPed();
        EntityRef secondaryPed = GetSecondaryPlayerPed();
        uintptr_t playerObj    = 0;
        uintptr_t secondaryObj = 0;
        uint32_t  secondaryRaw = 0;
        uint32_t  playerRelGrp = 0;
        float playerPos[3]     = {};
        bool  hasPlayerPos     = false;
        if (playerPed.Valid() && g_fnResolve) {
            EntityRef pCopy = playerPed;
            playerObj = g_fnResolve(&pCopy);
            if (playerObj > 0x10000ULL && playerVt == 0) {
                SafeReadT(playerObj, playerVt);
            }
            hasPlayerPos = GetEntityCoords(playerPed, playerPos);
            playerRelGrp = GetPedRelGroup(playerPed);
        }
        if (secondaryPed.Valid() && g_fnResolve) {
            EntityRef sCopy = secondaryPed;
            secondaryObj = g_fnResolve(&sCopy);
            if (secondaryObj > 0x10000ULL) {
                SafeReadT(secondaryObj + 0x9C, secondaryRaw);
            }
        }
        g_partnerRawSlot.store(secondaryRaw, std::memory_order_relaxed);
        const DWORD now = GetTickCount();

        // Check global blue-circle / LawIncident state BEFORE scanning crimes
        const bool ignorePlayerWanted = (g_cfg.allowReportWhenPlayerWanted != 0);
        uint32_t playerRaw = 0;
        if (playerObj > 0x10000ULL) SafeReadT(playerObj + 0x9C, playerRaw);
        int activeLawZones = CountActiveLawIncidents(ignorePlayerWanted, playerRaw);
        int playerWL       = playerPed.Valid() ? GetPedWantedLevel(playerPed) : 0;
        const bool reportLocked = (reportLockUntilMs != 0 && static_cast<int32_t>(now - reportLockUntilMs) < 0);
        bool blueCircleNow = (activeLawZones > 0 || (!ignorePlayerWanted && playerWL > 0) || reportLocked);

        // Allow native witness alert ONLY on the exact transition where a fresh native incident appears
        bool allowNativeAlertThisTick = !wasBlueCircleBusy && !reportLocked;

        if (wasBlueCircleBusy && !blueCircleNow) {
            lastBlueCircleClear = now;
            for (int i = 0; i < MAX_SLOTS; ++i) {
                g_track[i].lastSpotAssistMs = 0;
                g_track[i].spotAssistCount  = 0;
            }
            Log(1, "[BLUE-CIRCLE] Previous blue circle cleared — cooldown %dms before next NPC report",
                g_cfg.postCircleCooldownMs);
        }
        if (blueCircleNow) {
            wasBlueCircleBusy = true;
        } else {
            wasBlueCircleBusy = false;
        }

        bool inPostCircleCooldown = (g_cfg.oneBlueCircleAtATime != 0 &&
                                     lastBlueCircleClear != 0 &&
                                     (now - lastBlueCircleClear) < static_cast<DWORD>(g_cfg.postCircleCooldownMs));
        bool reportingBlocked = (g_cfg.oneBlueCircleAtATime != 0 && (blueCircleNow || inPostCircleCooldown));

        int nSnaps     = 0;
        int nCops      = 0;
        int nCriminals = 0;
        int nNpcWithC4A  = 0;
        int nActiveNpcC4A = 0;

        uint8_t seenSlot[MAX_SLOTS] = {};
        uint32_t limit = pp.count < MAX_SLOTS ? pp.count : MAX_SLOTS;
        const float meleeMaxDistSq = g_cfg.meleeMaxTargetDist * g_cfg.meleeMaxTargetDist;

        // Collision hardening (melee only; cop / witness / blue-circle policy unchanged):
        // vehicle contact is never a melee attack. Damage evidence is consumed after
        // reading so a collision record cannot surface later as a melee report.
        bool playerInVehicleForMelee = false;
        if (!reportingBlocked && g_cfg.reportMelee && playerPed.Valid()) {
            playerInVehicleForMelee = IsPedInAnyVehicle(playerPed);
            UpdatePedHealthTrack(g_playerHpTrack, playerPed, GetEntityHealth(playerPed), now);
        }
        bool clearPlayerLastDamageThisScan = false;

        float maxScanR = (g_cfg.gunWitnessRadius > g_cfg.witnessRadius) ? g_cfg.gunWitnessRadius : g_cfg.witnessRadius;
        maxScanR += 20.0f;
        if (maxScanR < 65.0f) maxScanR = 65.0f;
        if (maxScanR > 120.0f) maxScanR = 120.0f;
        const float maxScanR2 = maxScanR * maxScanR;

        bool anyMeleePass2Candidate = false;
        for (uint32_t i = 0; i < limit && nSnaps < MAX_PEDS; ++i) {
            // GTA VI PedPool flags at +0x28 is uint32_t[count]; occupied iff (fl & mask) == mask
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

            uint32_t rawSlot = 0;
            if (!SafeReadT(pedObj + 0x9C, rawSlot) || rawSlot == 0) continue;

            // Never touch local player or protagonist companion (Jason/Lucia / buddy group)
            if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(rawSlot)) continue;
            if (playerObj != 0 && pedObj == playerObj) continue;
            if (secondaryObj != 0 && pedObj == secondaryObj) continue;
            if (IsCompanionSlotFast(rawSlot)) continue;

            const bool hasC4AFast = (g_fnHasC4A && g_fnHasC4A(rawSlot) != 0);
            const bool isScriptPed = entity_script_guard::IsBlockedScriptPed(pedObj, g_cfg.filterPop7Peds != 0);
            // Skip mission/permanent/random-event peds unless they already carry C4A
            // (e.g. mod-spawned test suspects that still need wanted blips & copSpot).
            if (isScriptPed && !hasC4AFast) {
                if (i < 1024u) g_slotArmedFirearm[i].store(false, std::memory_order_relaxed);
                continue;
            }
            uint8_t f37 = 0;
            if (SafeReadT(pedObj + 0x37, f37) && (f37 & 1u) != 0) {
                if (i < 1024u) g_slotArmedFirearm[i].store(false, std::memory_order_relaxed);
                continue;
            }
            bool preCop = false;
            bool preCopKnown = false;
            if (g_fnGetLawComp && g_fnIsPedACop) {
                void* lawCompFast = g_fnGetLawComp(rawSlot);
                preCop = (lawCompFast && g_fnIsPedACop(lawCompFast, 0));
                preCopKnown = true;
            }
            if (reportingBlocked && !hasC4AFast && !g_track[i].attachedByMod && preCopKnown && !preCop) {
                if (i < 1024u) {
                    g_slotArmedFirearm[i].store(false, std::memory_order_relaxed);
                }
                continue;
            }

            // Zero-native memory position read + 120m distance gate for innocent ambient peds.
            float pos[3] = {};
            const bool gotFastPos = ReadEntityWorldPosFast(pedObj, pos);
            if (!preCop && !hasC4AFast && !g_track[i].attachedByMod && hasPlayerPos && gotFastPos) {
                const float pdx = pos[0] - playerPos[0];
                const float pdy = pos[1] - playerPos[1];
                const float pdz = pos[2] - playerPos[2];
                if ((pdx * pdx + pdy * pdy + pdz * pdz) > maxScanR2) {
                    if (i < 1024u) g_slotArmedFirearm[i].store(false, std::memory_order_relaxed);
                    continue;
                }
            }

            EntityRef ref{0, 0};
            g_fnBuildRef(reinterpret_cast<void*>(pedObj), &ref, 2); // mode=2 required for ambient peds
            if (!ref.Valid()) continue;
            if (ref == playerPed) continue;
            if (secondaryPed.Valid() && ref == secondaryPed) continue;
            if (IsPedDeadOrDying(ref)) continue;

            bool cop = preCopKnown ? preCop : IsPedACopFast(rawSlot, ref);
            uint32_t relCur = 0;
            bool relCurFetched = false;
            if (cop) {
                if (isScriptPed || entity_script_guard::IsScriptLockedPed(g_gameBase, rawSlot)) continue;
            } else {
                PedMetaCache& mc = g_pedMeta[i < 1024u ? i : 0u];
                if (i < 1024u && mc.valid && mc.ref == ref) {
                    if (mc.sameBuddy) {
                        if (secondaryRaw == 0) g_partnerRawSlot.store(rawSlot, std::memory_order_relaxed);
                        continue;
                    }
                    if (!mc.isHuman) continue;
                    if ((now - mc.relStampMs) >= 4000u) {
                        mc.relCur = GetPedRelGroup(ref);
                        mc.relStampMs = now;
                    }
                    relCur = mc.relCur;
                    relCurFetched = true;
                    if (playerRelGrp != 0 && relCur == playerRelGrp) {
                        if (secondaryRaw == 0) g_partnerRawSlot.store(rawSlot, std::memory_order_relaxed);
                        continue;
                    }
                } else {
                    const bool sameBuddy = playerPed.Valid() && AreBothPedsInSameBuddyGroup(playerPed, ref);
                    const bool isHuman   = sameBuddy ? true : IsPedHuman(ref);
                    relCur = (sameBuddy || !isHuman) ? 0u : GetPedRelGroup(ref);
                    relCurFetched = (!sameBuddy && isHuman);
                    if (i < 1024u) {
                        mc.ref        = ref;
                        mc.valid      = 1;
                        mc.sameBuddy  = sameBuddy ? 1 : 0;
                        mc.isHuman    = isHuman ? 1 : 0;
                        mc.relCur     = relCur;
                        mc.relStampMs = now;
                    }
                    if (sameBuddy) {
                        if (secondaryRaw == 0) g_partnerRawSlot.store(rawSlot, std::memory_order_relaxed);
                        continue;
                    }
                    if (!isHuman) continue;
                    if (playerRelGrp != 0 && relCur == playerRelGrp) {
                        if (secondaryRaw == 0) g_partnerRawSlot.store(rawSlot, std::memory_order_relaxed);
                        continue;
                    }
                }
            }

            if (!gotFastPos && !GetEntityCoords(ref, pos)) continue;

            seenSlot[i] = 1;

            PedSnap& s = g_snaps[nSnaps];
            s = {};
            s.slot    = i;
            s.rawSlot = rawSlot;
            s.pedObj  = pedObj;
            s.ref     = ref;
            s.x       = pos[0];
            s.y       = pos[1];
            s.z       = pos[2];
            s.isCop       = cop;
            s.isScriptPed = isScriptPed;

            if (cop) {
                s.lawOrderState = GetCopLawOrderState(rawSlot);
                ++nCops;
                ++nSnaps;
                continue;
            }

            s.relCur = relCurFetched ? relCur : GetPedRelGroup(ref);
            s.relDef = 0; // fetched lazily only when a crime triggers witness filtering
            s.hasC4A = hasC4AFast;
            bool armedChecked = false;
            bool armedFirearm = false;
            auto getArmedFirearm = [&]() -> bool {
                if (!armedChecked) {
                    armedFirearm = IsPedArmedFirearm(ref);
                    armedChecked = true;
                }
                return armedFirearm;
            };
            if (i < 1024u) {
                g_slotArmedFirearm[i].store(s.hasC4A && getArmedFirearm(), std::memory_order_relaxed);
            }
            if (s.hasC4A) {
                ++nNpcWithC4A;
                const bool hasPendingWit = (g_track[i].ref == ref && g_track[i].firstWitnessMs != 0 &&
                                            (now - g_track[i].lastCrimeMs) <= 20000u);
                if (hasPendingWit || GetPedWantedLevel(ref) > 0 || IsLawIncidentActive(ref)) {
                    ++nActiveNpcC4A;
                }
            }

            CriminalTrack& tr = g_track[i];
            if (tr.ref != ref) {
                tr = {};
                tr.ref = ref;
            }

            // Detect verified criminal behavior (gunfire, carjack, or confirmed on-foot melee assault)
            CrimeKind ck = CRIME_NONE;
            bool activeMelee = false;
            if (!reportingBlocked && !s.isScriptPed) {
                if (g_cfg.reportShooting && IsPedShooting(ref)) {
                    ck = CRIME_SHOOTING;
                } else if (g_cfg.reportCarjack && IsPedJacking(ref)) {
                    ck = CRIME_CARJACK;
                } else if (g_cfg.reportArmedCombat && getArmedFirearm() &&
                           (IsPedInCombat(ref) || GetIsTaskActive(ref, TASK_ID_COMBAT))) {
                    ck = CRIME_ARMED_COMBAT;
                } else if (g_cfg.reportMelee) {
                    // Check melee combat FIRST so 98%+ peaceful peds skip IsPedFleeing & IsPedInAnyVehicle.
                    const bool inMeleeCombat = IsPedInMeleeCombat(ref);
                    float dPlayerSq = 1e30f;
                    if (hasPlayerPos && playerPed.Valid()) {
                        float dx = playerPos[0] - pos[0], dy = playerPos[1] - pos[1], dz = playerPos[2] - pos[2];
                        dPlayerSq = dx * dx + dy * dy + dz * dz;
                    }
                    const bool checkPlayerNoise = (!playerInVehicleForMelee && hasPlayerPos &&
                                                   playerPed.Valid() && dPlayerSq <= (5.0f * 5.0f));
                    if ((inMeleeCombat || checkPlayerNoise) &&
                        !IsPedFleeing(ref) && !IsPedInAnyVehicle(ref)) {
                        // Signal A: active melee combat lock against ANY human non-cop target (NPC or player)
                        bool hitConfirmed = false;
                        // INVARIANT: GET_MELEE_TARGET_FOR_PED faults (0xC0000005) unless IS_PED_IN_MELEE_COMBAT is true.
                        EntityRef meleeTarget{};
                        if (inMeleeCombat) {
                            meleeTarget = GetMeleeTargetForPed(ref);
                            EntityRef mTarget = meleeTarget;
                            if (!(mTarget == playerPed && playerInVehicleForMelee) &&
                                mTarget.Valid() && mTarget != ref && DoesEntityExist(mTarget) &&
                                !IsPedACop(mTarget) && IsPedHuman(mTarget)) {
                                bool targetAlive = !IsPedDeadOrDying(mTarget);
                                bool targetHit   = HasEntityBeenDamagedByEntity(mTarget, ref);
                                if (targetAlive || targetHit) {
                                    bool closeEnough = true;
                                    float tPos[3] = {};
                                    if (GetEntityCoords(mTarget, tPos)) {
                                        float dx = tPos[0] - pos[0], dy = tPos[1] - pos[1], dz = tPos[2] - pos[2];
                                        if ((dx * dx + dy * dy + dz * dz) > meleeMaxDistSq) {
                                            closeEnough = false;
                                        }
                                    }
                                    if (closeEnough && targetHit) {
                                        bool realDmg = VerifyRealMeleeDamage(mTarget, UINT32_MAX, playerPed, now, !targetAlive);
                                        if (mTarget != playerPed) {
                                            ClearEntityLastDamageEntity(mTarget);
                                        }
                                        if (realDmg) {
                                            activeMelee  = true;
                                            hitConfirmed = true;
                                        }
                                    }
                                }
                            }
                        }

                        // Signal B (player target): require active melee state pointing at the player;
                        // ignore bare damage/combat records (vehicle collisions).
                        if (!activeMelee && !playerInVehicleForMelee && hasPlayerPos &&
                            playerPed.Valid() && !getArmedFirearm()) {
                            if (dPlayerSq <= meleeMaxDistSq) {
                                bool meleeTargetsPlayer = inMeleeCombat && meleeTarget.Valid() && meleeTarget == playerPed;
                                bool inCombatPlayer = inMeleeCombat && IsPedInCombatWith(ref, playerPed);
                                bool hitPlayer = (dPlayerSq <= 5.0f * 5.0f) && HasEntityBeenDamagedByEntity(playerPed, ref);
                                bool meleeEvidenceOnPlayer =
                                    meleeTargetsPlayer ||
                                    (inMeleeCombat && dPlayerSq <= 4.5f * 4.5f && inCombatPlayer);
                                bool realDmg = hitPlayer && VerifyRealMeleeDamage(playerPed, UINT32_MAX, playerPed, now, IsPedDeadOrDying(playerPed));
                                // Clear non-melee damage noise and 0-HP shoves; leave verified real melee hits for PoliceAiFix.
                                if (hitPlayer && (!meleeEvidenceOnPlayer || !realDmg)) clearPlayerLastDamageThisScan = true;
                                if (meleeEvidenceOnPlayer && realDmg) {
                                    activeMelee  = true;
                                    hitConfirmed = true;
                                }
                            }
                        }

                        if (activeMelee) {
                            if (tr.meleeFirstSeenMs == 0 || (now - tr.meleeLastSeenMs) > 2500) {
                                tr.meleeFirstSeenMs = now;
                                tr.meleeTicks = 1;
                            } else {
                                ++tr.meleeTicks;
                            }
                            tr.meleeLastSeenMs = now;

                            // Require confirmed melee hit with actual victim HP loss (ignore non-damaging shoves / sports).
                            if (hitConfirmed) {
                                ck = CRIME_MELEE;
                            }
                        } else if (inMeleeCombat && !getArmedFirearm()) {
                            // Candidate for NPC-vs-NPC melee fallback when meleeTarget was empty
                            s.inMeleePass2 = true;
                            anyMeleePass2Candidate = true;
                        }
                    }
                }
            }
            if (!activeMelee && !s.inMeleePass2 &&
                tr.meleeFirstSeenMs != 0 && (now - tr.meleeLastSeenMs) > 2500) {
                tr.meleeFirstSeenMs = 0;
                tr.meleeTicks = 0;
            }
            if (ck != CRIME_NONE && IsPedStealthOrKnockedOut(ref)) {
                ck = CRIME_NONE;
            }
            s.crime = ck;
            if (ck != CRIME_NONE) ++nCriminals;

            ++nSnaps;
        }

        // Pass 2: only runs for on-foot unarmed NPCs that were in active melee combat in Pass 1
        // without a resolved melee target (handles NPC-vs-NPC brawl when GET_MELEE_TARGET_FOR_PED is empty).
        if (anyMeleePass2Candidate) {
            for (int ai = 0; ai < nSnaps; ++ai) {
                PedSnap& a = g_snaps[ai];
                if (!a.inMeleePass2 || a.crime != CRIME_NONE) continue;
                CriminalTrack& tr = g_track[a.slot];
                bool matchedNpcMelee = false;
                bool hitNpc = false;
                for (int vi = 0; vi < nSnaps; ++vi) {
                    if (vi == ai) continue;
                    const PedSnap& v = g_snaps[vi];
                    if (v.isCop) continue;
                    float dx = v.x - a.x, dy = v.y - a.y, dz = v.z - a.z;
                    if ((dx * dx + dy * dy + dz * dz) > meleeMaxDistSq) continue;
                    if (IsPedInAnyVehicle(v.ref)) continue;
                    if (!IsPedInCombatWith(a.ref, v.ref)) continue;
                    bool hitV = HasEntityBeenDamagedByEntity(v.ref, a.ref);
                    if (hitV) {
                        bool realDmg = VerifyRealMeleeDamage(v.ref, v.slot, playerPed, now, false);
                        ClearEntityLastDamageEntity(v.ref);
                        matchedNpcMelee = true;
                        hitNpc = realDmg;
                        break;
                    }
                    matchedNpcMelee = true;
                    break;
                }
                if (matchedNpcMelee) {
                    if (tr.meleeFirstSeenMs == 0 || (now - tr.meleeLastSeenMs) > 2500) {
                        tr.meleeFirstSeenMs = now;
                        tr.meleeTicks = 1;
                    } else {
                        ++tr.meleeTicks;
                    }
                    tr.meleeLastSeenMs = now;
                    if (hitNpc) {
                        a.crime = CRIME_MELEE;
                        ++nCriminals;
                    }
                } else if (tr.meleeFirstSeenMs != 0 && (now - tr.meleeLastSeenMs) > 2500) {
                    tr.meleeFirstSeenMs = 0;
                    tr.meleeTicks = 0;
                }
            }
        }

        if (clearPlayerLastDamageThisScan && playerPed.Valid()) {
            // Consume last-damage evidence so a collision/non-melee hit cannot
            // re-trigger later as a melee report.
            ClearEntityLastDamageEntity(playerPed);
        }

        // Clear tracking for dead/despawned ped slots
        for (uint32_t i = 0; i < limit; ++i) {
            if (!seenSlot[i] && g_track[i].ref.Valid()) {
                g_track[i] = {};
            }
        }

        // Compute dynamic C4A safety cap (never exceed half the C4A pool capacity)
        int safeNpcC4ACap = g_cfg.maxTrackedCriminals;
        if (hasC4AMeta && c4aCap > 4) {
            int halfPool = static_cast<int>(c4aCap / 2);
            if (safeNpcC4ACap > halfPool) safeNpcC4ACap = halfPool;
        }

        const float witSq    = g_cfg.witnessRadius * g_cfg.witnessRadius;
        const float gunWitSq = g_cfg.gunWitnessRadius * g_cfg.gunWitnessRadius;
        const float copSkipSq = g_cfg.skipIfCopWithin * g_cfg.skipIfCopWithin;

        LARGE_INTEGER qpcAfterScan{};
        QueryPerformanceCounter(&qpcAfterScan);
        bool triggeredReportThisTick = false;
        bool anyScannerPreArmThisTick = false;
        ULONGLONG now64 = GetTickCount64();

        for (int ci = 0; ci < nSnaps; ++ci) {
            PedSnap& crim = g_snaps[ci];
            if (crim.isCop) continue;

            CriminalTrack& tr = g_track[crim.slot];
            if (tr.ref != crim.ref) {
                tr = {};
                tr.ref = crim.ref;
            }

            // While a blue circle is already active (or in post-circle cooldown):
            //   - NEVER attach new C4A or trigger new NPC reports!
            //   - Keep native state synchronized on already-attached NPCs so no stale alert fires later.
            if (reportingBlocked) {
                tr.pendingCrime   = CRIME_NONE;
                tr.firstWitnessMs = 0;

                if (crim.hasC4A && tr.attachedByMod) {
                    bool nativeIncident = IsLawIncidentActive(crim.ref);
                    int  npcWantedLvl   = GetPedWantedLevel(crim.ref);
                    if (nativeIncident || npcWantedLvl > 0) {
                        if (!tr.nativeAlerted && allowNativeAlertThisTick) {
                            tr.nativeLogged  = true;
                            tr.nativeAlerted = true;
                            allowNativeAlertThisTick = false;
                            ++totalNativeWit;
                            CrimeKind reportedKind = (tr.lastCrimeKind != CRIME_NONE) ? tr.lastCrimeKind : CRIME_SHOOTING;
                            int targetStars = StarsForCrime(reportedKind);
                            if (npcWantedLvl < targetStars &&
                                !(g_fnIsLocalPlayer && g_fnIsLocalPlayer(crim.rawSlot))) {
                                if (g_cfg.useNativeReportCrime != 0) {
                                    bool isLethal = false;
                                    CrimeHashForKind(reportedKind, &isLethal);
                                    Native_SyncWantedCombatInfo(crim.ref, isLethal, nullptr);
                                } else {
                                    PreArmScannerAudio(now64, 5000ULL, "pre_native_law_boost");
                                    int boostDelta = 0;
                                    if (SubmitNpcWantedReport(crim, targetStars, &boostDelta)) {
                                        npcWantedLvl = targetStars;
                                        Log(1, "[NATIVE-LAW-BOOST] slot=%u crime=%s direct-report %d stars delta=%d (blocked-sync)",
                                            crim.slot, CrimeName(reportedKind), targetStars, boostDelta);
                                    }
                                }
                            }
                            Log(1, "[NATIVE-LAW] slot=%u incident=%d wanted=%d (target=%d) score=%d crime=%s",
                                crim.slot, nativeIncident ? 1 : 0, npcWantedLvl, targetStars,
                                GetPedWantedScore(crim.ref), CrimeName(reportedKind));
                            if (g_cfg.wantedMapBlipEnabled == 0) {
                                TriggerCrimeReportedAlert(reportedKind, now);
                            }
                        } else {
                            tr.nativeLogged  = true;
                            tr.nativeAlerted = true;
                        }
                    } else {
                        tr.nativeLogged  = false;
                        tr.nativeAlerted = false;
                    }

                    // Gate RECOG-SYNC, RECOG-DIAG, and COP-SPOT strictly on this suspect's own
                    // active CIncident so stale C4A NPCs from earlier rounds (inc=0) are ignored.
                    const uintptr_t activeIncAddr =
                        (activeLawZones > 0 && (tr.nativeAlerted || tr.lastFallbackMs != 0) &&
                         !(g_fnIsLocalPlayer && g_fnIsLocalPlayer(crim.rawSlot)))
                        ? FindActiveLawIncidentForSuspect(crim.rawSlot, crim.slot)
                        : 0;

                    // Fast recognition -> threat state sync (v1.10-iter3):
                    // Once native recognition sets [inc+0xACA8] bit 0 while cc80==0 && b268==0,
                    // immediately sync threat state so responding units engage without waiting 27-47s.
                    if (activeIncAddr != 0 && g_fnReportPedThreat &&
                        (tr.lastRecogSyncMs == 0 || (now - tr.lastRecogSyncMs) >= 2000u)) {
                        uint8_t sAca8 = 0;
                        int32_t sB268 = -1;
                        uint32_t sAc24 = 0x1FFFFu;
                        int32_t sCc80 = -1;
                        void* sC4a = g_fnGetC4A ? g_fnGetC4A(crim.rawSlot) : nullptr;
                        if (sC4a) SafeReadT(reinterpret_cast<uintptr_t>(sC4a) + 0xCC80, sCc80);
                        SafeReadT(activeIncAddr + 0xACA8, sAca8);
                        SafeReadT(activeIncAddr + 0xB268, sB268);
                        SafeReadT(activeIncAddr + 0xAC24, sAc24);
                        if ((sAca8 & 0x01u) != 0 && sCc80 == 0 && sB268 == 0) {
                            void* witCopObj = nullptr;
                            if (sAc24 != 0x1FFFFu) {
                                for (int wi = 0; wi < nSnaps; ++wi) {
                                    const PedSnap& cop = g_snaps[wi];
                                    if (!cop.isCop || cop.pedObj == 0) continue;
                                    if (cop.rawSlot == sAc24 || cop.slot == (sAc24 & 0x1FFFFu)) {
                                        witCopObj = reinterpret_cast<void*>(cop.pedObj);
                                        break;
                                    }
                                }
                            }
                            if (!witCopObj) {
                                float bestD2 = 40.0f * 40.0f;
                                for (int wi = 0; wi < nSnaps; ++wi) {
                                    const PedSnap& cop = g_snaps[wi];
                                    if (!cop.isCop || cop.pedObj == 0) continue;
                                    float dx = cop.x - crim.x, dy = cop.y - crim.y, dz = cop.z - crim.z;
                                    float d2 = dx * dx + dy * dy + dz * dz;
                                    if (d2 < bestD2) {
                                        bestD2 = d2;
                                        witCopObj = reinterpret_cast<void*>(cop.pedObj);
                                    }
                                }
                            }
                            CrimeKind ckSync = (tr.lastCrimeKind != CRIME_NONE) ? tr.lastCrimeKind : CRIME_MELEE;
                            int targetStars = StarsForCrime(ckSync);
                            bool armedNow = IsPedArmedFirearm(crim.ref);
                            int reqState = (ckSync == CRIME_SHOOTING || ckSync == CRIME_ARMED_COMBAT || targetStars >= 2 || armedNow) ? 3 : 2;
                            SetCanLawArrest(crim.ref, targetStars <= 2 && !armedNow);
                            g_fnReportPedThreat(reinterpret_cast<void*>(crim.pedObj), reqState, 0, witCopObj, 0);
                            tr.lastRecogSyncMs = now;
                            Log(1, "[RECOG-SYNC] slot=%u aca8=0x%02X ac24=0x%X req=%d armed=%d witCop=%d",
                                crim.slot, static_cast<unsigned>(sAca8), sAc24, reqState,
                                armedNow ? 1 : 0, witCopObj ? 1 : 0);
                        }
                    }

                    // Read-only recognition diagnostic log (gated on active log file and timer)
                    if (activeIncAddr != 0 && g_cfg.logLevel >= 1 && g_logFile &&
                        (tr.lastRecogDiagMs == 0 || (now - tr.lastRecogDiagMs) >= 1500u)) {
                        int diagCopIdx = -1;
                        int diagCopLawOrd = -1;
                        float diagCopD2 = 40.0f * 40.0f;
                        for (int wi = 0; wi < nSnaps; ++wi) {
                            const PedSnap& cop = g_snaps[wi];
                            if (!cop.isCop || cop.pedObj == 0) continue;
                            float dx = cop.x - crim.x, dy = cop.y - crim.y, dz = cop.z - crim.z;
                            float d2 = dx * dx + dy * dy + dz * dz;
                            if (d2 > 40.0f * 40.0f) continue;
                            int lawOrd = cop.lawOrderState;
                            bool isOnDuty = (lawOrd >= 1);
                            bool prevOnDuty = (diagCopLawOrd >= 1);
                            if (diagCopIdx < 0 ||
                                (isOnDuty && !prevOnDuty) ||
                                (isOnDuty == prevOnDuty && d2 < diagCopD2)) {
                                diagCopIdx = wi;
                                diagCopLawOrd = lawOrd;
                                diagCopD2 = d2;
                            }
                        }
                        const DWORD diagInterval = (diagCopIdx >= 0) ? 1500u : 3000u;
                        if (tr.lastRecogDiagMs == 0 || (now - tr.lastRecogDiagMs) >= diagInterval) {
                            int32_t cc80 = -1;
                            uint8_t cc8c = 0, ccc8 = 0;
                            void* c4aDiag = g_fnGetC4A ? g_fnGetC4A(crim.rawSlot) : nullptr;
                            if (c4aDiag) {
                                uintptr_t c4aAddr = reinterpret_cast<uintptr_t>(c4aDiag);
                                SafeReadT(c4aAddr + 0xCC80, cc80);
                                SafeReadT(c4aAddr + 0xCC8C, cc8c);
                                SafeReadT(c4aAddr + 0xCCC8, ccc8);
                            }
                            uint8_t aca8 = 0, b26d = 0, b26e = 0;
                            int32_t b258 = -1, b25c = -1, b268 = -1;
                            uint32_t ac24 = 0;
                            SafeReadT(activeIncAddr + 0xACA8, aca8);
                            SafeReadT(activeIncAddr + 0xB258, b258);
                            SafeReadT(activeIncAddr + 0xB25C, b25c);
                            SafeReadT(activeIncAddr + 0xB268, b268);
                            SafeReadT(activeIncAddr + 0xB26D, b26d);
                            SafeReadT(activeIncAddr + 0xB26E, b26e);
                            SafeReadT(activeIncAddr + 0xAC24, ac24);
                            if (diagCopIdx >= 0) {
                                const PedSnap& cop = g_snaps[diagCopIdx];
                                void* tgt = (g_fnGetPedTargetting && cop.rawSlot != 0) ? g_fnGetPedTargetting(cop.rawSlot) : nullptr;
                                int32_t tgtCount = -1;
                                void* ent = nullptr;
                                float p1 = -1.0f, p2 = -1.0f;
                                int32_t losSt = -1;
                                uint8_t f215 = 0;
                                if (tgt) {
                                    SafeReadT(reinterpret_cast<uintptr_t>(tgt) + 0x570, tgtCount);
                                    if (g_fnFindTargetEntry && crim.pedObj != 0) {
                                        ent = g_fnFindTargetEntry(tgt, reinterpret_cast<void*>(crim.pedObj));
                                    }
                                    if (ent) {
                                        uintptr_t entAddr = reinterpret_cast<uintptr_t>(ent);
                                        SafeReadT(entAddr + 0x1E8, p1);
                                        SafeReadT(entAddr + 0x1F4, p2);
                                        SafeReadT(entAddr + 0x208, losSt);
                                        SafeReadT(entAddr + 0x215, f215);
                                    }
                                }
                                Log(1, "[RECOG-DIAG] slot=%u cop=%u d=%.1fm veh=%d ord=%d | tgt=%d(n=%d) ent=%d p1=%.2f p2=%.2f los=%d f215=0x%02X | c4a cc80=%d cc8c=0x%02X ccc8=%u | inc=1 aca8=0x%02X b258=%d b25c=%d b268=%d b26d=%u b26e=0x%02X ac24=0x%X",
                                    crim.slot, cop.slot, std::sqrt(diagCopD2),
                                    IsPedInAnyVehicle(cop.ref) ? 1 : 0, diagCopLawOrd,
                                    tgt ? 1 : 0, tgtCount, ent ? 1 : 0, p1, p2, losSt, static_cast<unsigned>(f215),
                                    cc80, static_cast<unsigned>(cc8c), static_cast<unsigned>(ccc8),
                                    static_cast<unsigned>(aca8), b258, b25c, b268,
                                    static_cast<unsigned>(b26d), static_cast<unsigned>(b26e), ac24);
                            } else {
                                Log(1, "[RECOG-DIAG] slot=%u cop=NONE | c4a cc80=%d cc8c=0x%02X ccc8=%u | inc=1 aca8=0x%02X b258=%d b25c=%d b268=%d b26d=%u b26e=0x%02X ac24=0x%X",
                                    crim.slot, cc80, static_cast<unsigned>(cc8c), static_cast<unsigned>(ccc8),
                                    static_cast<unsigned>(aca8), b258, b25c, b268,
                                    static_cast<unsigned>(b26d), static_cast<unsigned>(b26e), ac24);
                            }
                            tr.lastRecogDiagMs = now;
                        }
                    }

                    // Cop Spot Assist (v1.9): while an NPC blue circle is active and this reported
                    // suspect is unspotted (m_threatState == 0 or !_GET_IS_PED_SPOTTED_BY_LAW), when
                    // an ON-DUTY cop (lawOrd >= 1) comes within cop_spot_radius with clear LOS, raise
                    // m_threatState via ReportPedThreat (0x0156DCF0) and report visual sighting to
                    // the active CIncident via PLAYER::REPORT_POLICE_SPOTTED_PLAYER (0x05963394343308C0).
                    if (g_cfg.copSpotAssist != 0 && activeIncAddr != 0 && playerWL == 0 && nCops > 0 &&
                        tr.spotAssistCount < 5 &&
                        (tr.lastSpotAssistMs == 0 || (now - tr.lastSpotAssistMs) >= 3000u) &&
                        g_fnGetC4A && g_fnReportPedThreat) {
                        void* c4a = g_fnGetC4A(crim.rawSlot);
                        int32_t mThreat = -1;
                        bool spottedBefore = GetIsPedSpottedByLaw(crim.ref, 0);
                        if (c4a && SafeReadT(reinterpret_cast<uintptr_t>(c4a) + 0xCC80, mThreat) &&
                            (mThreat == 0 || !spottedBefore)) {
                            const float spotRadSq = g_cfg.copSpotRadius * g_cfg.copSpotRadius;
                            const int32_t crimIntSpot = (g_cfg.copSpotRequireLos != 0) ? GetInteriorFromEntity(crim.ref) : 0;
                            int bestCopIdx = -1;
                            int bestCopLawOrd = 0;
                            float bestCopD2 = spotRadSq;
                            for (int wi = 0; wi < nSnaps; ++wi) {
                                const PedSnap& cop = g_snaps[wi];
                                if (!cop.isCop || cop.pedObj == 0) continue;
                                int lawOrd = cop.lawOrderState;
                                if (lawOrd < 1) continue;
                                float dx = cop.x - crim.x, dy = cop.y - crim.y, dz = cop.z - crim.z;
                                float d2 = dx * dx + dy * dy + dz * dz;
                                if (d2 > bestCopD2) continue;
                                if (g_cfg.copSpotRequireLos != 0) {
                                    if (std::fabs(dz) > 6.0f || GetInteriorFromEntity(cop.ref) != crimIntSpot) continue;
                                }
                                bestCopD2 = d2;
                                bestCopIdx = wi;
                                bestCopLawOrd = lawOrd;
                            }
                            if (bestCopIdx >= 0) {
                                const PedSnap& cop = g_snaps[bestCopIdx];
                                CrimeKind ckSpot = (tr.lastCrimeKind != CRIME_NONE) ? tr.lastCrimeKind : CRIME_MELEE;
                                int targetStars = StarsForCrime(ckSpot);
                                int reqState = (ckSpot == CRIME_SHOOTING || ckSpot == CRIME_ARMED_COMBAT || targetStars >= 2) ? 3 : 2;
                                SetCanLawArrest(crim.ref, targetStars <= 2);
                                if (mThreat == 0) {
                                    g_fnReportPedThreat(reinterpret_cast<void*>(crim.pedObj), reqState, 0,
                                                        reinterpret_cast<void*>(cop.pedObj), 0);
                                }
                                ReportPoliceSpottedPed(crim.ref, 0);
                                int32_t mThreatAfter = -1;
                                SafeReadT(reinterpret_cast<uintptr_t>(c4a) + 0xCC80, mThreatAfter);
                                bool spottedAfter = GetIsPedSpottedByLaw(crim.ref, 0);
                                tr.lastSpotAssistMs = now;
                                ++tr.spotAssistCount;
                                Log(1, "[COP-SPOT] slot=%u copSlot=%u dist=%.1fm inVeh=%d los=%d lawOrd=%d req=%d mThreat=%d->%d spotted=%d->%d (count=%u)",
                                    crim.slot, cop.slot, std::sqrt(bestCopD2),
                                    IsPedInAnyVehicle(cop.ref) ? 1 : 0,
                                    g_cfg.copSpotRequireLos != 0 ? 1 : 0,
                                    bestCopLawOrd, reqState, mThreat, mThreatAfter,
                                    spottedBefore ? 1 : 0, spottedAfter ? 1 : 0, tr.spotAssistCount);
                            }
                        }
                    }
                }
                continue;
            }

            if (triggeredReportThisTick) {
                tr.pendingCrime     = CRIME_NONE;
                tr.firstWitnessMs   = 0;
                tr.chosenDelayMs    = 0;
                tr.witnessRefCount  = 0;
                tr.meleeFirstSeenMs = 0;
                tr.meleeTicks       = 0;
                continue;
            }

            // Skip completely innocent NPCs who neither committed a crime nor are being tracked
            if (crim.crime == CRIME_NONE && !crim.hasC4A && tr.pendingCrime == CRIME_NONE) {
                continue;
            }

            // Count living, non-cop, non-ally civilian witnesses within appropriate radius
            float activeRadSq = (crim.crime == CRIME_SHOOTING || crim.crime == CRIME_ARMED_COMBAT ||
                                 tr.pendingCrime == CRIME_SHOOTING || tr.pendingCrime == CRIME_ARMED_COMBAT)
                                ? gunWitSq : witSq;

            int witnessCount = 0;
            EntityRef curWitnessRefs[CriminalTrack::MAX_WITNESS_REFS] = {};
            int curWitnessRefCount = 0;
            int inVehicleWitnessCount = 0;
            int witInRange = 0;
            int witRelSkip = 0;
            int witLosFail = 0;
            float witMinD2 = 999.0f * 999.0f;
            bool copRightHere = false;
            const int32_t crimInterior = (g_cfg.witnessRequireLos != 0) ? GetInteriorFromEntity(crim.ref) : 0;
            if (crim.relDef == 0) crim.relDef = GetPedRelGroupDefault(crim.ref);
            const bool crimNonCivDef = !IsCivilianRelGroup(crim.relDef);

            for (int wi = 0; wi < nSnaps; ++wi) {
                if (wi == ci) continue;
                PedSnap& w = g_snaps[wi];
                float dx = w.x - crim.x, dy = w.y - crim.y, dz = w.z - crim.z;
                float d2 = dx * dx + dy * dy + dz * dz;

                if (w.isCop) {
                    // Defer to police only when the nearby officer is on duty (lawOrd >= 1).
                    if (d2 <= copSkipSq && w.lawOrderState >= 1) copRightHere = true;
                    continue;
                }

                if (d2 > activeRadSq) continue;
                ++witInRange;
                if (d2 < witMinD2) witMinD2 = d2;

                // Exclude fellow gang/faction allies, script peds, knocked-out peds, and other active criminals.
                if (w.isScriptPed || w.crime != CRIME_NONE || IsPedStealthOrKnockedOut(w.ref)) continue;
                if (crimNonCivDef) {
                    if (w.relDef == 0) w.relDef = GetPedRelGroupDefault(w.ref);
                    if (w.relDef == crim.relDef || w.relCur == crim.relDef) { ++witRelSkip; continue; }
                }
                if (!IsCivilianRelGroup(crim.relCur) && (w.relCur == crim.relCur)) { ++witRelSkip; continue; }
                if (g_cfg.witnessRequireLos != 0) {
                    if (witnessCount >= 4) continue;
                    // INVARIANT: interior + dz gate replaces HAS_ENTITY_CLEAR_LOS_TO_ENTITY, which
                    // faults at 0x144EF4B4F on unstreamed/LOD peds while holding an engine lock (deadlock).
                    if (std::fabs(dz) > 5.0f || GetInteriorFromEntity(w.ref) != crimInterior) { ++witLosFail; continue; }
                }

                if (curWitnessRefCount < CriminalTrack::MAX_WITNESS_REFS) {
                    curWitnessRefs[curWitnessRefCount++] = w.ref;
                }
                ++witnessCount;
                if (g_cfg.logLevel >= 1 && g_logFile && IsPedInAnyVehicle(w.ref)) ++inVehicleWitnessCount;
            }

            // Step 1: If this NPC is actively committing a verified crime in front of >= 1 civilian witness
            //         and no cop is already right next to them, attach C4A + C40.
            if (crim.crime != CRIME_NONE && (witnessCount == 0 || copRightHere)) {
                static DWORD s_lastSkipLogMs = 0;
                if (crim.crime == CRIME_MELEE && (now - s_lastSkipLogMs) >= 5000) {
                    s_lastSkipLogMs = now;
                    Log(1, "[MELEE-SKIP] slot=%u skipped (witnesses=%d inR=%d relSkip=%d losFail=%d minD=%.1fm rel=0x%08X/0x%08X inVeh=%d copRightHere=%d)",
                        crim.slot, witnessCount, witInRange, witRelSkip, witLosFail, std::sqrt(witMinD2),
                        crim.relDef, crim.relCur, inVehicleWitnessCount, copRightHere ? 1 : 0);
                }
            }
            if (crim.crime != CRIME_NONE && witnessCount > 0 && !copRightHere) {
                // Roll report probability ONCE when a fresh witness sighting begins.
                // Skipping before attaching C4A ensures native witness feed does not bypass a failed roll.
                if (tr.firstWitnessMs == 0) {
                    if (tr.witnessDeclineUntilMs != 0 &&
                        static_cast<int32_t>(now - tr.witnessDeclineUntilMs) < 0 &&
                        crim.crime <= tr.declinedCrime) {
                        continue;
                    }
                    const int roll = RandIntInclusive(1, 100);
                    if (roll > g_cfg.reportChancePercent) {
                        tr.witnessDeclineUntilMs = now + static_cast<DWORD>(g_cfg.reportMissCooldownMs);
                        tr.declinedCrime         = crim.crime;
                        tr.pendingCrime          = CRIME_NONE;
                        tr.firstWitnessMs        = 0;
                        tr.chosenDelayMs         = 0;
                        tr.witnessRefCount       = 0;
                        Log(1, "[WITNESS-ROLL] slot=%u crime=%s witnesses=%d roll=%d/%d -> SKIP (cooldown=%dms)",
                            crim.slot, CrimeName(crim.crime), witnessCount, roll, g_cfg.reportChancePercent,
                            g_cfg.reportMissCooldownMs);
                        continue;
                    }
                    tr.chosenDelayMs         = static_cast<DWORD>(RandIntInclusive(g_cfg.reportDelayMinMs, g_cfg.reportDelayMaxMs));
                    tr.witnessDeclineUntilMs = 0;
                    tr.declinedCrime         = CRIME_NONE;
                    Log(1, "[WITNESS-ROLL] slot=%u crime=%s witnesses=%d roll=%d/%d -> REPORT (delay=%ums)",
                        crim.slot, CrimeName(crim.crime), witnessCount, roll, g_cfg.reportChancePercent,
                        static_cast<unsigned>(tr.chosenDelayMs));
                }

                const DWORD effDelay = (tr.chosenDelayMs > 0) ? tr.chosenDelayMs : static_cast<DWORD>(g_cfg.reportDelayMinMs);
                tr.witnessRefCount = curWitnessRefCount;
                for (int k = 0; k < curWitnessRefCount; ++k) {
                    tr.witnessRefs[k] = curWitnessRefs[k];
                }
                tr.lastCrimeMs = now;
                if (crim.crime > tr.pendingCrime) tr.pendingCrime = crim.crime;
                if (crim.crime >= tr.lastCrimeKind) tr.lastCrimeKind = crim.crime;

                // Pre-arm 2D scanner BEFORE attaching C4A / native report so even an instant native witness report
                // broadcasts the very first initial dispatch voice immediately.
                anyScannerPreArmThisTick = true;
                PreArmScannerAudio(now64, static_cast<ULONGLONG>(effDelay) + 4000ULL,
                                   crim.hasC4A ? "witness_crime_pending" : "pre_attach_c4a");

                if (g_cfg.useNativeReportCrime != 0) {
                    if (tr.firstWitnessMs == 0) {
                        tr.firstWitnessMs = now;
                        Log(1, "[WITNESS-TRACK] slot=%u crime=%s witnesses=%d inVeh=%d (delay=%ums, method=native_report_crime)",
                            crim.slot, CrimeName(crim.crime), witnessCount, inVehicleWitnessCount,
                            static_cast<unsigned>(effDelay));
                    }
                } else if (!crim.hasC4A && nActiveNpcC4A < safeNpcC4ACap) {
                    if (EnsureNpcLawComponents(crim.pedObj, crim.rawSlot)) {
                        crim.hasC4A = true;
                        tr.attachedByMod  = true;
                        tr.firstWitnessMs = now; // Wait the rolled random delay before fallback report
                        ++nNpcWithC4A;
                        ++nActiveNpcC4A;
                        ++totalAttached;
                        Log(1, "[ATTACH-C4A] slot=%u crime=%s witnesses=%d inVeh=%d rel=0x%08X npcC4A=%d/%d(total=%d) delay=%ums",
                            crim.slot, CrimeName(crim.crime), witnessCount, inVehicleWitnessCount, crim.relDef,
                            nActiveNpcC4A, safeNpcC4ACap, nNpcWithC4A, static_cast<unsigned>(effDelay));
                    } else {
                        tr.chosenDelayMs   = 0;
                        tr.witnessRefCount = 0;
                    }
                } else if (crim.hasC4A && tr.firstWitnessMs == 0) {
                    tr.firstWitnessMs = now;
                }
            }

            if (!crim.hasC4A && g_cfg.useNativeReportCrime == 0) continue;

            // Step 2: Check whether GTA VI's native Witness or Law Incident system is already handling this NPC!
            bool nativeWitness  = AreWitnessesActive(crim.ref);
            bool nativeIncident = IsLawIncidentActive(crim.ref);
            int  npcWantedLvl   = GetPedWantedLevel(crim.ref);

            if (nativeWitness) {
                anyScannerPreArmThisTick = true;
                PreArmScannerAudio(now64, 5000ULL, "native_witness_active");
            }

            if (nativeWitness || nativeIncident || npcWantedLvl > 0) {
                CrimeKind reportedKind = (tr.pendingCrime != CRIME_NONE)
                    ? tr.pendingCrime
                    : ((tr.lastCrimeKind != CRIME_NONE) ? tr.lastCrimeKind : crim.crime);
                if (!tr.nativeLogged) {
                    tr.nativeLogged = true;
                    ++totalNativeWit;
                    Log(1, "[NATIVE-LAW] slot=%u witness=%d incident=%d wanted=%d score=%d crime=%s",
                        crim.slot, nativeWitness ? 1 : 0, nativeIncident ? 1 : 0,
                        npcWantedLvl, GetPedWantedScore(crim.ref), CrimeName(reportedKind));
                }
                if ((nativeIncident || npcWantedLvl > 0) && !tr.nativeAlerted) {
                    int targetStars = StarsForCrime(reportedKind);
                    if (!crim.isScriptPed && npcWantedLvl < targetStars &&
                        !(g_fnIsLocalPlayer && g_fnIsLocalPlayer(crim.rawSlot))) {
                        if (g_cfg.useNativeReportCrime != 0) {
                            bool isLethal = false;
                            CrimeHashForKind(reportedKind, &isLethal);
                            Native_SyncWantedCombatInfo(crim.ref, isLethal, nullptr);
                        } else {
                            PreArmScannerAudio(now64, 5000ULL, "pre_native_law_boost");
                            int boostDelta = 0;
                            if (SubmitNpcWantedReport(crim, targetStars, &boostDelta)) {
                                Log(1, "[NATIVE-LAW-BOOST] slot=%u crime=%s raised %d -> %d stars (direct-report delta=%d)",
                                    crim.slot, CrimeName(reportedKind), npcWantedLvl, targetStars, boostDelta);
                            }
                        }
                    }
                    tr.nativeAlerted        = true;
                    triggeredReportThisTick = true;
                    wasBlueCircleBusy       = true;
                    reportLockUntilMs       = now + 5000;
                    if (g_cfg.wantedMapBlipEnabled == 0) {
                        TriggerCrimeReportedAlert(reportedKind, now);
                    }
                }
                tr.pendingCrime    = CRIME_NONE;
                tr.firstWitnessMs  = 0;
                tr.chosenDelayMs   = 0;
                tr.witnessRefCount = 0;
                continue;
            } else {
                tr.nativeLogged  = false;
                tr.nativeAlerted = false;
            }

            // Step 3: Realistic fallback for one-shot crimes or missed witness rolls (strictly 1 report per blue circle)
            if (g_cfg.enableFallbackReport && tr.pendingCrime != CRIME_NONE) {
                const DWORD effDelay = (tr.chosenDelayMs > 0) ? tr.chosenDelayMs : static_cast<DWORD>(g_cfg.reportDelayMinMs);
                const DWORD staleTimeout = (effDelay + 2500u > 10000u) ? (effDelay + 2500u) : 10000u;
                bool anyOriginalWitnessAlive = false;
                for (int k = 0; k < tr.witnessRefCount; ++k) {
                    const EntityRef& wr = tr.witnessRefs[k];
                    if (wr.Valid() && DoesEntityExist(wr) &&
                        !IsPedDeadOrDying(wr) && !IsPedStealthOrKnockedOut(wr)) {
                        anyOriginalWitnessAlive = true;
                        break;
                    }
                }
                const bool hasLivingWitness = (witnessCount > 0) || anyOriginalWitnessAlive;
                if ((now - tr.lastCrimeMs) > staleTimeout || !hasLivingWitness || copRightHere ||
                    IsPedDeadOrDying(crim.ref) || IsPedStealthOrKnockedOut(crim.ref)) {
                    tr.pendingCrime    = CRIME_NONE;
                    tr.firstWitnessMs  = 0;
                    tr.chosenDelayMs   = 0;
                    tr.witnessRefCount = 0;
                    continue;
                }

                anyScannerPreArmThisTick = true;

                if (tr.firstWitnessMs != 0 &&
                    (now - tr.firstWitnessMs) >= effDelay &&
                    (tr.lastFallbackMs == 0 || (now - tr.lastFallbackMs) >= static_cast<DWORD>(g_cfg.reportCooldownMs))) {

                    // Triple-check we are NEVER touching the local player
                    if (!(g_fnIsLocalPlayer && g_fnIsLocalPlayer(crim.rawSlot))) {
                        if (g_cfg.useNativeReportCrime != 0) {
                            bool isLethal = false;
                            uint32_t crimeHash = CrimeHashForKind(tr.pendingCrime, &isLethal);
                            uint32_t combatHash = isLethal ? HASH_LAW_COMBAT_LETHAL : HASH_LAW_COMBAT_NONLETHAL;
                            PreArmScannerAudio(now64, 5000ULL, "pre_native_report_crime");
                            SetCanLawArrest(crim.ref, !isLethal && StarsForCrime(tr.pendingCrime) <= 2);
                            Native_ReportCrime(crim.ref, crim.x, crim.y, crim.z, crimeHash);
                            int32_t incId = -1;
                            Native_SyncWantedCombatInfo(crim.ref, isLethal, &incId);
                            int32_t dispRet = -1;
                            if (g_cfg.nativeReportDispatchCoords != 0) {
                                dispRet = Native_CreateLawDispatchForCoords(crim.ref, crim.x, crim.y, crim.z, combatHash);
                            }
                            bool postHasC4A = g_fnHasC4A && g_fnHasC4A(crim.rawSlot) != 0;
                            int  postWL     = GetPedWantedLevel(crim.ref);
                            bool postInc    = IsLawIncidentActive(crim.ref);
                            crim.hasC4A             = postHasC4A;
                            tr.attachedByMod        = true;
                            tr.lastFallbackMs       = now;
                            ++tr.fallbackReports;
                            ++totalFallbacks;
                            tr.nativeLogged         = true;
                            tr.nativeAlerted        = true;
                            triggeredReportThisTick = true;
                            wasBlueCircleBusy       = true;
                            reportLockUntilMs       = now + 5000;

                            Log(1, "[REPORT-NPC-NATIVE] slot=%u crime=%s hash=0x%08X lethal=%d disp=%d(ret=%d) delay=%ums | post: hasC4A=%d wl=%d inc=%d incId=%d witnesses=%d origWit=%d",
                                crim.slot, CrimeName(tr.pendingCrime), crimeHash, isLethal ? 1 : 0,
                                g_cfg.nativeReportDispatchCoords ? 1 : 0, dispRet, static_cast<unsigned>(effDelay),
                                postHasC4A ? 1 : 0, postWL, postInc ? 1 : 0, incId, witnessCount, tr.witnessRefCount);
                            if (g_cfg.wantedMapBlipEnabled == 0 && (postWL > 0 || postInc)) {
                                TriggerCrimeReportedAlert(tr.pendingCrime, now);
                            }

                            tr.pendingCrime    = CRIME_NONE;
                            tr.firstWitnessMs  = 0;
                            tr.chosenDelayMs   = 0;
                            tr.witnessRefCount = 0;
                        } else {
                            int stars = StarsForCrime(tr.pendingCrime);
                            int delta = 0;
                            // Pre-arm 2D scanner synchronously BEFORE submitting the report so initial dispatch plays
                            PreArmScannerAudio(now64, 5000ULL, "pre_fallback_report");
                            if (SubmitNpcWantedReport(crim, stars, &delta)) {
                                tr.lastFallbackMs       = now;
                                ++tr.fallbackReports;
                                ++totalFallbacks;
                                tr.nativeLogged         = true;
                                tr.nativeAlerted        = true;
                                triggeredReportThisTick = true;
                                wasBlueCircleBusy       = true;
                                reportLockUntilMs       = now + 5000;

                                Log(1, "[REPORT-NPC] slot=%u crime=%s witnesses=%d origWit=%d inVeh=%d stars=%d delta=%d delay=%ums method=CCrimeReport (reports=%u) — locking until blue circle clears",
                                    crim.slot, CrimeName(tr.pendingCrime), witnessCount, tr.witnessRefCount, inVehicleWitnessCount, stars, delta, static_cast<unsigned>(effDelay), tr.fallbackReports);
                                if (g_cfg.wantedMapBlipEnabled == 0 &&
                                    (IsLawIncidentActive(crim.ref) || GetPedWantedLevel(crim.ref) > 0)) {
                                    TriggerCrimeReportedAlert(tr.pendingCrime, now);
                                }

                                tr.pendingCrime    = CRIME_NONE;
                                tr.firstWitnessMs  = 0;
                                tr.chosenDelayMs   = 0;
                                tr.witnessRefCount = 0;
                            }
                        }
                    }
                }
            }
        }

        LARGE_INTEGER qpcAfterCrime{};
        QueryPerformanceCounter(&qpcAfterCrime);
        MaintainInitialCopSpotHold(nSnaps, now);
        MaintainWantedZoneBlips(nSnaps, now);
        SampleActiveIncidentRadiiDiag(playerRaw, playerPed, nSnaps, now);
        SuppressNativeNpcCrimeSceneBlips(playerWL, now);
        MaintainScannerAudio(now64, (activeLawZones > 0) || triggeredReportThisTick || anyScannerPreArmThisTick);

        LARGE_INTEGER qpcTickEnd{};
        QueryPerformanceCounter(&qpcTickEnd);
        if (s_qpcFreq.QuadPart > 0) {
            const double invFreqMs = 1000.0 / static_cast<double>(s_qpcFreq.QuadPart);
            const double totalMs   = static_cast<double>(qpcTickEnd.QuadPart - qpcTickStart.QuadPart) * invFreqMs;
            if (totalMs >= 15.0) {
                const double scanMs  = static_cast<double>(qpcAfterScan.QuadPart  - qpcTickStart.QuadPart) * invFreqMs;
                const double crimeMs = static_cast<double>(qpcAfterCrime.QuadPart - qpcAfterScan.QuadPart) * invFreqMs;
                const double postMs  = static_cast<double>(qpcTickEnd.QuadPart    - qpcAfterCrime.QuadPart) * invFreqMs;
                Log(1, "[SLOW-TICK] total=%.1fms (scan=%.1f crime=%.1f post=%.1f) peds=%d cops=%d lawZones=%d blocked=%d",
                    totalMs, scanMs, crimeMs, postMs, nSnaps, nCops, activeLawZones, reportingBlocked ? 1 : 0);
            }
        }

        if ((!loggedFirstPeds && nSnaps > 0) || (now - lastStatsLog) >= 15000) {
            if (nSnaps > 0) loggedFirstPeds = true;
            Log(1, "[STATS] peds=%d cops=%d activeCrim=%d lawZones=%d blocked=%d npcC4A=%d/%d (c4aPool=%u/%u) attached=%u nativeLaw=%u fallback=%u",
                nSnaps, nCops, nCriminals, activeLawZones, reportingBlocked ? 1 : 0,
                nNpcWithC4A, safeNpcC4ACap,
                c4aUsed, c4aCap, totalAttached, totalNativeWit, totalFallbacks);
            lastStatsLog = now;
        }
    }
    ClearAllWantedZoneBlips("script_exit");
    CleanupViseBlipResources();
}

// ============================================================================
// DLL Entry Point
// ============================================================================
BOOL WINAPI DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hMod);
        g_hModule = hMod;
        g_hSelf   = GetCurrentProcess();
        InitPathsAndConfig();

        if (!vh::Init()) {
            Log(1, "[INIT] ViceHook.dll exports not found — mod disabled");
            return TRUE;
        }

        g_gameBase = vh::getGameBase();
        uint32_t ts = 0;
        if (!g_gameBase || !ValidateGameTimestamp(g_gameBase, ts)) {
            Log(1, "[INIT] Unsupported game build (base=0x%llX timestamp=%u, expected=%u) — mod disabled",
                (unsigned long long)g_gameBase, ts, EXPECTED_PE_TIMESTAMP);
            return TRUE;
        }

        g_fnResolve       = reinterpret_cast<FnResolveEntity>(g_gameBase + RVA_RESOLVE_ENTITY);
        g_fnBuildRef      = reinterpret_cast<FnBuildEntityRef>(g_gameBase + RVA_BUILD_ENTITY_REF);
        g_fnConvertPos    = reinterpret_cast<FnConvertPos>(g_gameBase + RVA_CONVERT_POS);
        g_fnGetLawComp    = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_LAW_COMP);
        g_fnIsPedACop         = reinterpret_cast<FnIsPedACopEng>(g_gameBase + RVA_IS_PED_A_COP);
        g_fnIsLocalPlayer     = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_IS_LOCAL_PLAYER);
        g_fnIsPlayerCompanion = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_IS_PLAYER_COMPANION);
        g_fnHasC4A            = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_HAS_PED_C4A);
        g_fnGetC4A        = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_C4A);
        g_fnGetPedTargetting = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_TARGETTING);
        g_fnFindTargetEntry  = reinterpret_cast<FnFindTargetEntry>(g_gameBase + RVA_FIND_TARGET_ENTRY);
        g_fnHasC40        = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_HAS_PED_C40);
        g_fnAttachC4A     = reinterpret_cast<FnAttachPedComp>(g_gameBase + RVA_ATTACH_PED_C4A);
        g_fnAttachC40     = reinterpret_cast<FnAttachPedComp>(g_gameBase + RVA_ATTACH_PED_C40);
        g_fnGetLawOrder   = reinterpret_cast<FnGetPedLawOrder>(g_gameBase + RVA_GET_PED_LAW_ORDER);
        g_fnGetLawSquad   = reinterpret_cast<FnGetLawSquad>(g_gameBase + RVA_GET_LAW_SQUAD);
        g_fnGetIncident             = reinterpret_cast<FnGetLawIncident>(g_gameBase + RVA_GET_LAW_INCIDENT);
        g_fnGetIncidentSearchRadius = reinterpret_cast<FnGetIncidentRadius>(g_gameBase + RVA_GET_INCIDENT_SEARCH_RADIUS);
        g_fnGetIncidentRadius       = reinterpret_cast<FnGetIncidentRadius>(g_gameBase + RVA_GET_INCIDENT_RADIUS);
        g_fnLookupWantedTuning      = reinterpret_cast<FnLookupWantedTuning>(g_gameBase + RVA_LOOKUP_WANTED_TUNING);
        g_fnScriptLockAcquire       = reinterpret_cast<FnScriptLockOp>(g_gameBase + RVA_SCRIPT_NATIVE_LOCK_ACQUIRE);
        g_fnScriptLockRelease       = reinterpret_cast<FnScriptLockOp>(g_gameBase + RVA_SCRIPT_NATIVE_LOCK_RELEASE);
        g_fnRemoveScriptResourceGlobal = reinterpret_cast<FnRemoveScriptResourceGlobal>(g_gameBase + RVA_REMOVE_SCRIPT_RES_GLOBAL);
        g_fnCBlipSetStyle              = reinterpret_cast<FnCBlipSetStyle>(g_gameBase + RVA_CBLIP_SET_STYLE);
        g_fnCBlipAddModifier           = reinterpret_cast<FnCBlipSetStyle>(g_gameBase + RVA_CBLIP_ADD_MODIFIER);
        g_fnMarkBlipDirty              = reinterpret_cast<FnMarkBlipDirty>(g_gameBase + RVA_MARK_BLIP_DIRTY);
        g_fnThreshold               = reinterpret_cast<FnWantedThreshold>(g_gameBase + RVA_WANTED_THRESHOLD);
        g_fnCrimeDescHash = reinterpret_cast<FnResolveCrimeHash>(g_gameBase + RVA_CRIME_DESC_HASH);
        g_fnReportInit    = reinterpret_cast<FnCrimeReportInit>(g_gameBase + RVA_CRIME_REPORT_INIT);
        g_fnReportSetup   = reinterpret_cast<FnCrimeReportSetup>(g_gameBase + RVA_CRIME_REPORT_SETUP);
        g_fnCapturePedDesc = reinterpret_cast<FnCapturePedDesc>(g_gameBase + RVA_CAPTURE_PED_DESC);
        g_fnCaptureVehDesc = reinterpret_cast<FnCaptureVehDesc>(g_gameBase + RVA_CAPTURE_VEH_DESC);
        g_fnReportFin     = reinterpret_cast<FnCrimeReportFin>(g_gameBase + RVA_CRIME_REPORT_FIN);
        g_fnReportCrime   = reinterpret_cast<FnLawReportCrime>(g_gameBase + RVA_LAW_REPORT_CRIME);
        g_fnReportPedThreat = reinterpret_cast<FnReportPedThreat>(g_gameBase + RVA_REPORT_PED_THREAT);
        g_scanner.Init(g_gameBase);

        Log(1, "[INIT] GTA VI v1.0.2.1 verified (base=0x%llX ts=%u)",
            (unsigned long long)g_gameBase, ts);

        if (g_cfg.enabled) {
            InstallAllEnginePatches();
            InstallEnqueueThreatHook();
            vh::scriptRegister(hMod, ScriptMain);
        } else {
            Log(1, "[INIT] Disabled via NpcCrimeReport.ini");
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        g_stopRequested.store(true, std::memory_order_release);
        if (vh::scriptUnregister) {
            vh::scriptUnregister(hMod);
        }
        g_scanner.Shutdown(false);
        PeoSettingsCoord::Shutdown();
        UninstallEnqueueThreatHook();
        UninstallAllEnginePatches();
        FreeCompanionSafeHasC4AStub();
        RestorePureColorMod();
        AcquireSRWLockExclusive(&g_logLock);
        if (g_logFile) {
            std::fclose(g_logFile);
            g_logFile = nullptr;
        }
        ReleaseSRWLockExclusive(&g_logLock);
    }
    return TRUE;
}
