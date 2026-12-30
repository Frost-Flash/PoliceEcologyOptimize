// ============================================================================
// PursuitDispatch v1.32 — NPC auto-dispatch & freeroam cop recruitment patches,
// dynamic patrol quota scaling, tiered star escalation, smooth MISSION_FLEE,
// wanted NPC distance persistence, and armed NPC no-flee.
// GTA VI Xbox v1.0.2.1 (PE TimeDateStamp 1794606036)
// ============================================================================
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <cmath>
#include <atomic>
#include "../common/NpcWantedReport.h"
#include "../common/MissionGuard.h"
#include "../common/ArrestCoordination.h"
#include "../common/BlueCircleScanner.h"
#include "../common/GameLanguage.h"
#include "../common/EntityScriptGuard.h"
#include "../common/WantedPersistCoord.h"
#include "../common/PeoSettingsCoord.h"
#include "../common/SafeEntityRelease.h"

struct EntityRef;

namespace vh {
    using ScriptMainFn     = void (*)();
    using ScriptRegisterFn = void (*)(HMODULE, ScriptMainFn);
    using ScriptUnregFn    = void (*)(HMODULE);
    using ScriptWaitFn     = void (*)(DWORD);
    using NativeInitFn     = void (*)(uint64_t);
    using NativePush64Fn   = void (*)(uint64_t);
    using NativeCallFn     = uint64_t* (*)();
    using GetGameBaseFn    = uintptr_t (*)();
    using SpawnPedFn       = int (*)(uint64_t modelKey, const float* pos4, float heading, ::EntityRef* outPed);
    using SpawnVehicleFn   = int (*)(uint64_t modelKey, const float* pos4, float heading, ::EntityRef* outVeh);
    using NativeExistsFn   = int (*)(uint64_t hash);
    using HudNoticeFn      = uint32_t (*)(int type, const char* text, float seconds);
    using ShowNotifFn      = void (*)(const char* text);
    static ScriptRegisterFn scriptRegister = nullptr;
    static ScriptUnregFn    scriptUnregister = nullptr;
    static ScriptWaitFn     scriptWait = nullptr;
    static NativeInitFn     nativeInit = nullptr;
    static NativePush64Fn   nativePush64 = nullptr;
    static NativeCallFn     nativeCall = nullptr;
    static GetGameBaseFn    getGameBase = nullptr;
    static SpawnPedFn       spawnPed = nullptr;
    static SpawnVehicleFn   spawnVehicle = nullptr;
    static NativeExistsFn   nativeExists = nullptr;
    static HudNoticeFn      hudNotice = nullptr;
    static ShowNotifFn      showNotification = nullptr;
    static bool Init() {
        HMODULE h = GetModuleHandleA("ViceHook.dll");
        if (!h) return false;
        scriptRegister   = reinterpret_cast<ScriptRegisterFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptRegister")));
        scriptUnregister = reinterpret_cast<ScriptUnregFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptUnregister")));
        scriptWait       = reinterpret_cast<ScriptWaitFn>(reinterpret_cast<void*>(GetProcAddress(h, "scriptWait")));
        nativeInit       = reinterpret_cast<NativeInitFn>(reinterpret_cast<void*>(GetProcAddress(h, "nativeInit")));
        nativePush64     = reinterpret_cast<NativePush64Fn>(reinterpret_cast<void*>(GetProcAddress(h, "nativePush64")));
        nativeCall       = reinterpret_cast<NativeCallFn>(reinterpret_cast<void*>(GetProcAddress(h, "nativeCall")));
        getGameBase      = reinterpret_cast<GetGameBaseFn>(reinterpret_cast<void*>(GetProcAddress(h, "getGameBase")));
        spawnPed         = reinterpret_cast<SpawnPedFn>(reinterpret_cast<void*>(GetProcAddress(h, "spawnPed")));
        spawnVehicle     = reinterpret_cast<SpawnVehicleFn>(reinterpret_cast<void*>(GetProcAddress(h, "spawnVehicle")));
        nativeExists     = reinterpret_cast<NativeExistsFn>(reinterpret_cast<void*>(GetProcAddress(h, "nativeExists")));
        hudNotice        = reinterpret_cast<HudNoticeFn>(reinterpret_cast<void*>(GetProcAddress(h, "hudNotice")));
        showNotification = reinterpret_cast<ShowNotifFn>(reinterpret_cast<void*>(GetProcAddress(h, "showNotification")));
        return scriptRegister && scriptUnregister && scriptWait && nativeInit && nativePush64 && nativeCall && getGameBase;
    }
}

static constexpr uint32_t EXPECTED_PE_TIMESTAMP = 1794606036u;
static constexpr uintptr_t RVA_PED_POOL          = 0x0ABB6918;
static constexpr uintptr_t RVA_PED_ECS_MGR       = 0x0AB56E30;
static constexpr uintptr_t RVA_RESOLVE_ENTITY    = 0x0526E340;
static constexpr uintptr_t RVA_BUILD_ENTITY_REF  = 0x0512AEA0;
static constexpr uintptr_t RVA_GET_PED_LAW_COMP  = 0x04E59150;
static constexpr uintptr_t RVA_IS_PED_A_COP      = 0x04EF62D0;
static constexpr uintptr_t RVA_IS_LOCAL_PLAYER   = 0x04DA28F0;
static constexpr uintptr_t RVA_IS_PLAYER_COMPANION = 0x05226D60;
static constexpr uintptr_t RVA_HAS_PED_C4A       = 0x04FD55E0;
static constexpr uintptr_t RVA_GET_PED_C4A       = 0x00D01E10;
static constexpr uintptr_t RVA_HAS_PED_C40       = 0x050EA240;
static constexpr uintptr_t RVA_ATTACH_PED_C4A    = 0x05D0E400;
static constexpr uintptr_t RVA_ATTACH_PED_C40    = 0x05DC3530;
static constexpr uintptr_t RVA_WANTED_THRESHOLD  = 0x009B1520;
static constexpr uintptr_t RVA_CRIME_DESC_HASH   = 0x00886630;
static constexpr uintptr_t RVA_CRIME_REPORT_INIT = 0x05834D60;
static constexpr uintptr_t RVA_CRIME_REPORT_SETUP= 0x05750F80;
static constexpr uintptr_t RVA_CAPTURE_PED_DESC  = 0x04FD5630;
static constexpr uintptr_t RVA_CAPTURE_VEH_DESC  = 0x05BB3250;
static constexpr uintptr_t RVA_CRIME_REPORT_FIN  = 0x05CB85F0;
static constexpr uintptr_t RVA_LAW_REPORT_CRIME  = 0x01DD72B0;
static constexpr uintptr_t RVA_RAISE_WANTED      = 0x02367480;
static constexpr uintptr_t RVA_CLEAR_WANTED      = 0x02367780;
static constexpr uintptr_t RVA_LAW_INCIDENT_POOL = 0x0A02CEB8;
static constexpr uintptr_t RVA_DISPATCH_SERVICES = 0x0A9515B8;
static constexpr uintptr_t RVA_AMBIENT_LAW_POOL  = 0x099AB140;
static constexpr uintptr_t RVA_GET_PED_LAW_ORDER = 0x04EF6310;
static constexpr uintptr_t RVA_GET_CORDER        = 0x04FCE000;
static constexpr uintptr_t RVA_CAN_RECRUIT_PED   = 0x05322540;
static constexpr uintptr_t RVA_CAN_RECRUIT_0F20  = 0x005E0F20;
static constexpr uintptr_t RVA_CAN_RECRUIT_1040  = 0x005E1040;
static constexpr uintptr_t RVA_RECRUIT_DIST_OK   = 0x058D2110;
static constexpr uintptr_t RVA_GET_ORDER_CRIT_A        = 0x0588B5B0;
static constexpr uintptr_t RVA_EVAL_CRITERIA           = 0x0519FAE0;
static constexpr uintptr_t RVA_SET_FILTER_ENTITY       = 0x04ED0120;
static constexpr uintptr_t RVA_GET_INCIDENT_BY_ID      = 0x04FCDFB0;
static constexpr uintptr_t RVA_RESOLVE_PED_BY_RAW      = 0x051AD2B0;
static constexpr uintptr_t RVA_GET_PERCEPTION_COMP     = 0x04F20050;
static constexpr uintptr_t RVA_GET_PERCEPTION_ENTRY    = 0x04FFA120;
static constexpr uintptr_t RVA_LOCAL_TO_WORLD          = 0x04DC3790;
static constexpr uintptr_t RVA_ORIG_CHECK_DISP_TYPE    = 0x05125400;
static constexpr uintptr_t RVA_ORIG_CAN_REASSIGN       = 0x005E0F70;
static constexpr uintptr_t RVA_ORIG_GET_LAW_COMP_B2    = 0x04EF6280;

// Native CLawIncident NPC auto-dispatch gates (redirect IsPlayerPed 0x04E238F0 / IsLocalPlayer 0x04DA28F0 -> HasPedWantedComp 0x04FD55E0):
// Gate 1: CLawIncident::CanActivateDispatch (0x02F482D0, called by 0x02F483A0):
//   142f482fa: 8b b8 9c 00 00 00   mov  0x9c(%rax),%edi
//   142f48300: 89 f9               mov  %edi,%ecx
//   142f48302: e8 e9 b5 ed 01      call 0x144e238f0   (IsPlayerPed)
//   142f48307: 84 c0               test %al,%al
//   142f48309: 74 7e               je   0x142f48389
static constexpr uint8_t EXPECTED_GATE1_CAN_ACTIVATE[17] = {
    0x8B, 0xB8, 0x9C, 0x00, 0x00, 0x00,
    0x89, 0xF9,
    0xE8, 0xE9, 0xB5, 0xED, 0x01,
    0x84, 0xC0,
    0x74, 0x7E
};

// Gate 2: CLawIncident response/search radius wanted-level scaling (0x00B94700):
//   140b9473f: 8b 88 9c 00 00 00   mov  0x9c(%rax),%ecx
//   140b94745: e8 a6 f1 28 04      call 0x144e238f0   (IsPlayerPed)
//   140b9474a: 84 c0               test %al,%al
//   140b9474c: 74 2f               je   0x140b9477d
static constexpr uint8_t EXPECTED_GATE2_RADIUS_SCALE[15] = {
    0x8B, 0x88, 0x9C, 0x00, 0x00, 0x00,
    0xE8, 0xA6, 0xF1, 0x28, 0x04,
    0x84, 0xC0,
    0x74, 0x2F
};

// Gate 3: Nearby ambient cop reaction event emission (0x00D37F5E):
//   140d37f81: 44 89 f9            mov  %r15d,%ecx
//   140d37f84: e8 67 b9 0e 04      call 0x144e238f0   (IsPlayerPed)
//   140d37f89: 48 8b 4c 24 28      mov  0x28(%rsp),%rcx
//   140d37f8e: 84 c0               test %al,%al
//   140d37f90: 75 15               jne  0x140d37fa7
static constexpr uint8_t EXPECTED_GATE3_AMBIENT_COP[17] = {
    0x44, 0x89, 0xF9,
    0xE8, 0x67, 0xB9, 0x0E, 0x04,
    0x48, 0x8B, 0x4C, 0x24, 0x28,
    0x84, 0xC0,
    0x75, 0x15
};

// Gate 4: CanRecruitPedToIncident -> 0x005E0EF0 (allow reassigning cops holding an existing COrder to NPC pursuits):
//   1405e0f02: 8b 88 9c 00 00 00   mov  0x9c(%rax),%ecx
//   1405e0f08: e8 e3 19 7c 04      call 0x144da28f0   (IsLocalPlayer)
//   1405e0f0d: 89 c1               mov  %eax,%ecx
//   1405e0f0f: b0 01               mov  $0x1,%al
//   1405e0f11: 84 c9               test %cl,%cl
//   1405e0f13: 74 05               je   0x1405e0f1a
static constexpr uint8_t EXPECTED_GATE4_CAN_RECRUIT_REASSIGN[19] = {
    0x8B, 0x88, 0x9C, 0x00, 0x00, 0x00,
    0xE8, 0xE3, 0x19, 0x7C, 0x04,
    0x89, 0xC1,
    0xB0, 0x01,
    0x84, 0xC9,
    0x74, 0x05
};

struct NativeAutoDispatchGateSpec {
    const char* name;
    uintptr_t contextRva;
    uintptr_t callsiteRva;
    const uint8_t* expectedContext;
    size_t expectedLen;
};

static constexpr size_t kAutoDispatchGateCount = 4;
static constexpr NativeAutoDispatchGateSpec kAutoDispatchGates[kAutoDispatchGateCount] = {
    { "CanActivateDispatch",  0x02F482FA, 0x02F48302, EXPECTED_GATE1_CAN_ACTIVATE,        sizeof(EXPECTED_GATE1_CAN_ACTIVATE)        },
    { "IncidentRadiusScale",  0x00B9473F, 0x00B94745, EXPECTED_GATE2_RADIUS_SCALE,        sizeof(EXPECTED_GATE2_RADIUS_SCALE)        },
    { "AmbientCopRecruit",    0x00D37F81, 0x00D37F84, EXPECTED_GATE3_AMBIENT_COP,         sizeof(EXPECTED_GATE3_AMBIENT_COP)         },
    { "CanRecruitReassign",   0x005E0F02, 0x005E0F08, EXPECTED_GATE4_CAN_RECRUIT_REASSIGN,sizeof(EXPECTED_GATE4_CAN_RECRUIT_REASSIGN)},
};

// Gate 5 (v1.26): SUB_B2F490 -> 0x145125400 (allow idle t940==4 dispatched cops with hasOrd==0 to re-enter
// freeroam recruitment while still passing through the engine's native popType (1..5) and c820 script/world-event guards):
//   140b2f4c4: e8 77 44 2f 04    call 0x144e23940
//   140b2f4c9: 48 89 f1          mov  %rsi,%rcx
//   140b2f4cc: 89 c2             mov  %eax,%edx
//   140b2f4ce: 89 c7             mov  %eax,%edi
//   140b2f4d0: e8 2b 5f 5f 04    call 0x145125400   <-- callsite (offset +12)
//   140b2f4d5: 84 c0             test %al,%al
//   140b2f4d7: 75 51             jne  0x140b2f52a
static constexpr uintptr_t RVA_CTX_IDLE_COP_RECRUIT  = 0x00B2F4C4;
static constexpr uintptr_t RVA_CALL_IDLE_COP_RECRUIT = 0x00B2F4D0;
static constexpr uint8_t EXPECTED_GATE5_IDLE_COP_RECRUIT[21] = {
    0xE8, 0x77, 0x44, 0x2F, 0x04,
    0x48, 0x89, 0xF1,
    0x89, 0xC2,
    0x89, 0xC7,
    0xE8, 0x2B, 0x5F, 0x5F, 0x04,
    0x84, 0xC0,
    0x75, 0x51
};

// Gate 6 (v1.26): CanRecruitPedToIncident -> 0x1405E0F70 (allow cops stuck on stale/ended/searching/distant
// COrders to switch to a closer active freeroam incident; still flows through SUB_B2F490 popType + c820 guards):
//   1453225bf: 45 8b 86 88 00 00 00  mov  0x88(%r14),%r8d
//   1453225c6: 48 89 f9              mov  %rdi,%rcx
//   1453225c9: 89 da                 mov  %ebx,%edx
//   1453225cb: e8 a0 e9 2b fb        call 0x1405e0f70   <-- callsite (offset +12)
//   1453225d0: 84 c0                 test %al,%al
//   1453225d2: 74 ab                 je   0x14532257f
//   1453225d4: eb 8b                 jmp  0x145322561
static constexpr uintptr_t RVA_CTX_STALE_ORD_REASSIGN  = 0x053225BF;
static constexpr uintptr_t RVA_CALL_STALE_ORD_REASSIGN = 0x053225CB;
static constexpr uint8_t EXPECTED_GATE6_STALE_ORD_REASSIGN[23] = {
    0x45, 0x8B, 0x86, 0x88, 0x00, 0x00, 0x00,
    0x48, 0x89, 0xF9,
    0x89, 0xDA,
    0xE8, 0xA0, 0xE9, 0x2B, 0xFB,
    0x84, 0xC0,
    0x74, 0xAB,
    0xEB, 0x8B
};

// Gate 7: SUB_B2F490 -> 0x144EF6280 (when filter_pop7_peds=0, allow freeroam popType==7 patrol cops past
// the l22/lAE gate at 0x140B2F5E1 while STILL enforcing the engine's native c820 world-event lock at 0x140B2F4F8):
//   140b2f5d1: 89 ce                   mov  %ecx,%esi
//   140b2f5d3: e8 a8 6c 3c 04          call 0x144ef6280   <-- callsite (offset +2)
//   140b2f5d8: 48 85 c0                test %rax,%rax
//   140b2f5db: 0f 84 4e ff ff ff       je   0x140b2f52f
//   140b2f5e1: f6 40 22 04             testb $0x4,0x22(%rax)
//   140b2f5e5: 89 f1                   mov  %esi,%ecx
static constexpr uintptr_t RVA_CTX_POP7_PATROL_RECRUIT  = 0x00B2F5D1;
static constexpr uintptr_t RVA_CALL_POP7_PATROL_RECRUIT = 0x00B2F5D3;
static constexpr uint8_t EXPECTED_GATE7_POP7_PATROL_RECRUIT[22] = {
    0x89, 0xCE,
    0xE8, 0xA8, 0x6C, 0x3C, 0x04,
    0x48, 0x85, 0xC0,
    0x0F, 0x84, 0x4E, 0xFF, 0xFF, 0xFF,
    0xF6, 0x40, 0x22, 0x04,
    0x89, 0xF1
};

static constexpr uint64_t N_PLAYER_PED_ID            = 0x6471F11FF69D8A77ULL;
static constexpr uint64_t N_SECONDARY_PLAYER_PED     = 0xDA47D31E9BE29968ULL;
static constexpr uint64_t N_DOES_ENTITY_EXIST        = 0xD1F0E9882BD42914ULL;
static constexpr uint64_t N_IS_PED_A_PLAYER          = 0x73934974EDACB3CBULL;
static constexpr uint64_t N_ARE_BOTH_PEDS_IN_SAME_BUDDY_GROUP = 0xAB7822DC01A10F2DULL;
static constexpr uint64_t N_GET_PED_RELATIONSHIP_GROUP_HASH   = 0x9D26A0FB82422FB7ULL;
static constexpr uint64_t N_IS_PED_A_COP             = 0xCC532654BF7AE433ULL;
static constexpr uint64_t N_IS_PED_HUMAN             = 0x566D8862467FF9E2ULL;
static constexpr uint64_t N_IS_PED_DEAD_OR_DYING     = 0x7736AFC7CCE82124ULL;
static constexpr uint64_t N_IS_PED_FLEEING           = 0xC7E07B7D44331FF4ULL;
static constexpr uint64_t N_IS_PED_RUNNING           = 0xE890D75D3AD79003ULL;
static constexpr uint64_t N_IS_PED_SPRINTING         = 0xD3F03E97A81BA832ULL;
static constexpr uint64_t N_IS_PED_CUFFED            = 0x436EF97A8B1AA64CULL;
static constexpr uint64_t N_IS_PED_FATALLY_INJURED   = 0xA912A57F27C6BAF8ULL;
static constexpr uint64_t N_WAS_PED_KNOCKED_OUT      = 0x153112DE9E89808CULL;
static constexpr uint64_t N_IS_PED_RAGDOLL           = 0xA7E3A4AAB81B1688ULL;
static constexpr uint64_t N_IS_PED_BEING_STUNNED     = 0x4BEC7117B045331CULL; // h,i32->b
static constexpr uint64_t N_GET_ENTITY_SPEED         = 0x5ACC207E04945AEFULL;
static constexpr uint64_t N_GET_ENTITY_COORDS        = 0x6C660BB25792A0F9ULL;
static constexpr uint64_t N_IS_LAW_INCIDENT_ACTIVE   = 0xEA75345552BFE39CULL;
static constexpr uint64_t N_GET_PLAYER_WANTED_LEVEL  = 0xF6740262543ACD06ULL;
static constexpr uint64_t N_GET_WANTED_SCORE         = 0xB7E09B7422A029FEULL;
static constexpr uint64_t N_SET_CAN_LAW_ARREST_PED   = 0x3F4D07D3293F5738ULL;
static constexpr uint64_t N_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS = 0x5B81B0768A340DF4ULL;
static constexpr uint64_t N_IS_PED_IN_ANY_VEHICLE    = 0xE2DA35F466854298ULL;
static constexpr uint64_t N_GET_VEHICLE_PED_IS_IN    = 0xE5D157829F6B52FEULL;
static constexpr uint64_t N_GET_PED_IN_VEHICLE_SEAT  = 0x8F49AC9944BF22DDULL;
static constexpr uint64_t N_TASK_VEHICLE_MISSION_PED_TARGET       = 0x0EA29A856BABAD72ULL; // h,h,h,i32,f32,u32,f32,f32,b-> (12 cells)
static constexpr uint64_t N_GET_ACTIVE_VEHICLE_MISSION_TYPE   = 0x1A12B354ACB51459ULL; // h->i32
static constexpr uint64_t N_SET_DRIVER_AGGRESSIVENESS         = 0x35EFB1C358CE09F7ULL; // h,f32->
static constexpr uint64_t N_SET_DRIVER_ABILITY                = 0xFBD03A3C4E6A0057ULL; // h,f32->
static constexpr uint64_t N_SET_PED_COMBAT_ATTRIBUTES         = 0xF86A1FE660886B8CULL; // h,i32,b->
static constexpr uint64_t N_GET_ENTITY_MODEL                  = 0x6DEF2C9A2589560CULL; // h->u64
static constexpr uint64_t N_GET_ENTITY_FORWARD_VECTOR         = 0xA44F6468DBED263FULL; // h->v3
static constexpr uint64_t N_GET_ENTITY_HEADING                = 0x91D0AAF83DCF226AULL; // h->f32
static constexpr uint64_t N_SET_ENTITY_VISIBLE                = 0x37B27ED0E86B4B03ULL; // h,b->
static constexpr uint64_t N_SET_ENTITY_ALPHA                  = 0xE2618458F20896D4ULL; // h,i32,b->
static constexpr uint64_t N_SET_PED_INTO_VEHICLE              = 0x61E3F9C208A4F29DULL; // h,h,i32->
static constexpr uint64_t N_GET_CLOSEST_VEHICLE_NODE_HEADING  = 0x34DBCCABDC3002B3ULL; // v3,u64,u64,i32->b
static constexpr uint64_t N_IS_THIS_MODEL_A_CAR               = 0x53852E42645E00E9ULL; // u64->b
static constexpr uint64_t N_SET_VEHICLE_ENGINE_ON             = 0x3465D18749B305EBULL; // h,b,b,b->
static constexpr uint64_t N_SET_VEHICLE_ON_GROUND_PROPERLY    = 0xFE1F80AD8D9CCCDAULL; // h,b,i32,b->b
static constexpr uint64_t N_SET_VEHICLE_FORWARD_SPEED         = 0x60ED09180606D50BULL; // h,f32,b->
static constexpr uint64_t N_LAW_REPORT_CRIME                  = 0xF787567009FC7988ULL; // ptr(buf+8)->
static constexpr uint64_t N_GET_WANTED_INCIDENT_FOR_PED       = 0xC6083B9EAAA46238ULL; // h,u32,b->i32
static constexpr uint64_t N_SET_WANTED_AI_COMBAT_INFO         = 0xC359E06DA2A87B62ULL; // i32,u32->
static constexpr uint64_t N_IS_ENTITY_A_MISSION_ENTITY        = 0xB24B442EEC7E6F09ULL; // h->b
static constexpr uint64_t N_SET_ENTITY_AS_MISSION_ENTITY      = 0xF7D1A79123E63D77ULL; // h,b,b->
static constexpr uint64_t N_SET_ENTITY_AS_NO_LONGER_NEEDED    = 0xE9D4698BB68E2D07ULL; // ptr(h*)->
static constexpr uint64_t N_SET_ENTITY_LOAD_COLLISION_FLAG    = 0x12B7F8D164611CE5ULL; // h,b->
static constexpr uint64_t N_SET_ENTITY_SHOULD_FREEZE_WAITING_ON_COLLISION = 0x09FD360B8BF34B0CULL; // h,b->
static constexpr uint64_t N_IS_PED_ARMED                      = 0xF5C1568E3496F097ULL; // h,i32->b
static constexpr uint64_t N_GET_BEST_PED_WEAPON               = 0x7477751D7B7C1671ULL; // h,b,b->u32
static constexpr uint64_t N_GET_PED_CURRENT_HELD_WEAPON       = 0xA8FED2547BDA3A0FULL; // h->u32
static constexpr uint64_t N_GET_DEFAULT_UNARMED_WEAPON_HASH   = 0x12D191DEF700EF66ULL; // h->u32
static constexpr uint64_t N_IS_WEAPON_A_GUN                   = 0x114246A28FA41D68ULL; // u32->b
static constexpr uint64_t N_IS_WEAPON_MELEE_WEAPON            = 0x2BDFBF256A6C7C23ULL; // u32->b
static constexpr uint64_t N_SET_CURRENT_PED_WEAPON            = 0xAB6883F352096D4DULL; // 8 slots
static constexpr uint64_t N_CLEAR_PED_TASKS                   = 0xE9500D321E10C3EDULL; // h,b->
static constexpr uint64_t N_TASK_COMBAT_PED                   = 0xF8453B7B0E991B7BULL; // h,h,u32,i32,u32,i32->
static constexpr uint64_t N_TASK_COMBAT_HATED_TARGETS         = 0x5D642A687E7D4A9EULL; // 10 slots
static constexpr uint64_t N_SET_PED_FLEE_ATTRIBUTES           = 0x837128368F5D2EECULL; // h,i32,b->

static constexpr uint32_t WEAPON_UNARMED_FALLBACK             = 0xA2719263u;
static constexpr int      COMBAT_ATTR_ALWAYS_FIGHT            = 7;
static constexpr int      COMBAT_ATTR_ALWAYS_FLEE             = 8;
static constexpr int      COMBAT_ATTR_CHASE_ON_FOOT           = 17;
static constexpr int      COMBAT_ATTR_FIGHT_ARMED_WHEN_UNARMED = 23;
static constexpr int      COMBAT_ATTR_USE_COVER               = 102;
static constexpr int      COMBAT_ATTR_DISABLE_FLEE            = 141;
static constexpr int      FLEE_ATTR_NEVER_FLEE                = 2;

static constexpr uint32_t HASH_LAW_COMBAT_LETHAL              = 0x11CA4541u;
static constexpr uint32_t HASH_LAW_COMBAT_NONLETHAL           = 0xD09FF217u;
static constexpr uint32_t HASH_CRIME_UNARMED_ASSAULT          = 0x5098CC5Au;

struct EntityRef {
    uint64_t lo = 0, hi = 0;
    bool Valid() const { return (lo | hi) != 0; }
    bool operator==(const EntityRef& o) const { return lo == o.lo && hi == o.hi; }
    bool operator!=(const EntityRef& o) const { return !(*this == o); }
};
struct Vec3 { float x = 0.0f, y = 0.0f, z = 0.0f; };

static inline void PushEntity(const EntityRef& e) { vh::nativePush64(e.lo); vh::nativePush64(e.hi); }
static inline void PushInt(int v) { vh::nativePush64(static_cast<uint64_t>(static_cast<int64_t>(v))); }
static inline void PushFloat(float v) { uint32_t u = 0; memcpy(&u, &v, 4); vh::nativePush64(static_cast<uint64_t>(u)); }
static inline void PushVec3(const Vec3& v) {
    uint32_t ux = 0, uy = 0, uz = 0;
    memcpy(&ux, &v.x, 4); memcpy(&uy, &v.y, 4); memcpy(&uz, &v.z, 4);
    vh::nativePush64((static_cast<uint64_t>(uy) << 32) | static_cast<uint64_t>(ux));
    vh::nativePush64(static_cast<uint64_t>(uz));
}
static inline EntityRef CallEntity0(uint64_t h) {
    vh::nativeInit(h); uint64_t* r = vh::nativeCall();
    return r ? EntityRef{r[0], r[1]} : EntityRef{};
}
static inline bool CallBoolE(uint64_t h, const EntityRef& e) {
    vh::nativeInit(h); PushEntity(e); uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}
static inline bool CallBoolEE(uint64_t h, const EntityRef& e0, const EntityRef& e1) {
    vh::nativeInit(h); PushEntity(e0); PushEntity(e1); uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}
static inline bool CallBoolEI(uint64_t h, const EntityRef& e, int p1) {
    vh::nativeInit(h); PushEntity(e); PushInt(p1); uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}
static inline int CallIntE(uint64_t h, const EntityRef& e) {
    vh::nativeInit(h); PushEntity(e); uint64_t* r = vh::nativeCall();
    return r ? static_cast<int>(static_cast<int32_t>(r[0])) : 0;
}
static inline uint32_t CallU32E(uint64_t h, const EntityRef& e) {
    vh::nativeInit(h); PushEntity(e); uint64_t* r = vh::nativeCall();
    return r ? static_cast<uint32_t>(r[0] & 0xFFFFFFFFULL) : 0u;
}
static inline float CallFloatE(uint64_t h, const EntityRef& e) {
    vh::nativeInit(h); PushEntity(e); uint64_t* r = vh::nativeCall();
    if (!r) return 0.0f;
    uint32_t u = static_cast<uint32_t>(r[0]);
    float f = 0.0f;
    memcpy(&f, &u, 4);
    return f;
}
static inline uint64_t CallU64E(uint64_t h, const EntityRef& e) {
    vh::nativeInit(h); PushEntity(e); uint64_t* r = vh::nativeCall();
    return r ? r[0] : 0ULL;
}
static inline bool IsNativeAvailable(uint64_t h) {
    if (!vh::nativeExists) return true;
    struct CacheEntry { uint64_t hash; uint8_t valid; uint8_t exists; };
    static CacheEntry s_cache[64] = {};
    static uint32_t   s_next = 0;
    for (int i = 0; i < 64; ++i) {
        if (s_cache[i].valid && s_cache[i].hash == h) return s_cache[i].exists != 0;
    }
    const bool ex = (vh::nativeExists(h) != 0);
    s_cache[s_next & 63u] = { h, 1u, static_cast<uint8_t>(ex ? 1u : 0u) };
    ++s_next;
    return ex;
}
static inline Vec3 Native_GetEntityForwardVector(const EntityRef& e) {
    vh::nativeInit(N_GET_ENTITY_FORWARD_VECTOR); PushEntity(e);
    uint64_t* r = vh::nativeCall(); Vec3 out{0.0f, 1.0f, 0.0f}; if (!r) return out;
    uint32_t ux = (uint32_t)(r[0] & 0xFFFFFFFFULL), uy = (uint32_t)(r[0] >> 32), uz = (uint32_t)(r[1] & 0xFFFFFFFFULL);
    memcpy(&out.x, &ux, 4); memcpy(&out.y, &uy, 4); memcpy(&out.z, &uz, 4); return out;
}
static inline float Native_GetEntityHeading(const EntityRef& e) {
    return CallFloatE(N_GET_ENTITY_HEADING, e);
}
static inline void Native_SetEntityVisible(const EntityRef& e, bool visible) {
    if (!e.Valid()) return;
    vh::nativeInit(N_SET_ENTITY_VISIBLE); PushEntity(e);
    vh::nativePush64(visible ? 1ULL : 0ULL); vh::nativeCall();
}
static inline void Native_SetEntityAlpha(const EntityRef& e, int alpha, bool skin = false) {
    if (!e.Valid()) return;
    vh::nativeInit(N_SET_ENTITY_ALPHA); PushEntity(e); PushInt(alpha);
    vh::nativePush64(skin ? 1ULL : 0ULL); vh::nativeCall();
}
static inline void Native_SetPedIntoVehicle(const EntityRef& ped, const EntityRef& veh, int seat) {
    if (!ped.Valid() || !veh.Valid()) return;
    vh::nativeInit(N_SET_PED_INTO_VEHICLE); PushEntity(ped); PushEntity(veh); PushInt(seat); vh::nativeCall();
}
static inline bool Native_GetClosestVehicleNodeWithHeading(const Vec3& nearPos, Vec3& outPos, float& outHeading, int nodeType = 1) {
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
static inline bool Native_IsThisModelACar(uint64_t modelKey) {
    if (modelKey == 0ULL) return false;
    vh::nativeInit(N_IS_THIS_MODEL_A_CAR); vh::nativePush64(modelKey);
    uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}
static inline void Native_SetVehicleEngineOn(const EntityRef& veh, bool value, bool instantly, bool disableAutoStart) {
    if (!veh.Valid()) return;
    vh::nativeInit(N_SET_VEHICLE_ENGINE_ON); PushEntity(veh);
    vh::nativePush64(value ? 1ULL : 0ULL);
    vh::nativePush64(instantly ? 1ULL : 0ULL);
    vh::nativePush64(disableAutoStart ? 1ULL : 0ULL);
    vh::nativeCall();
}
static inline bool Native_SetVehicleOnGroundProperly(const EntityRef& veh) {
    if (!veh.Valid()) return false;
    vh::nativeInit(N_SET_VEHICLE_ON_GROUND_PROPERLY); PushEntity(veh);
    vh::nativePush64(0ULL); PushInt(0); vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}
static inline void Native_SetVehicleForwardSpeed(const EntityRef& veh, float speed) {
    if (!veh.Valid()) return;
    // GTA VI 1.0.2.1 layout: (h, f32, b)->
    vh::nativeInit(N_SET_VEHICLE_FORWARD_SPEED); PushEntity(veh); PushFloat(speed);
    vh::nativePush64(0ULL); vh::nativeCall();
}
static inline void Native_ReportCrime(const EntityRef& susRef, const Vec3& pos, uint32_t crimeHash, bool attachDesc = true) {
    if (!susRef.Valid() || !IsNativeAvailable(N_LAW_REPORT_CRIME)) return;
    alignas(16) uint8_t buf[0x110] = {};
    memcpy(buf + 0x20, &pos.x, sizeof(float));
    memcpy(buf + 0x24, &pos.y, sizeof(float));
    memcpy(buf + 0x28, &pos.z, sizeof(float));
    memcpy(buf + 0x30, &crimeHash, sizeof(uint32_t));
    memcpy(buf + 0x34, &susRef, sizeof(susRef));
    int32_t mode = 2;
    memcpy(buf + 0x94, &mode, sizeof(int32_t));
    if (attachDesc) {
        buf[0x97] = 1; // script obj +0x8F -> CapturePedDesc(report+0x10, pedObj, 1, 1, 1) (ped appearance/outfit/identity)
        buf[0x98] = 1; // script obj +0x90 -> CaptureVehDesc(report+0x70, pedObj, 1) (vehicle model/colour/plate)
    }
    buf[0x9A] = 1;
    buf[0x9F] = 1;
    buf[0xA2] = 1;
    buf[0xA5] = 1;
    vh::nativeInit(N_LAW_REPORT_CRIME);
    vh::nativePush64(reinterpret_cast<uint64_t>(buf + 0x08));
    vh::nativeCall();
}
static inline void Native_SyncWantedCombatInfo(const EntityRef& susRef, bool isLethal, int32_t* outIncId = nullptr) {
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
static inline int32_t Native_CreateLawDispatchForCoordsWithCombat(const EntityRef& susRef, const Vec3& coords, uint32_t combatHash) {
    if (!susRef.Valid() || !IsNativeAvailable(N_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS)) return -1;
    vh::nativeInit(N_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS);
    PushEntity(susRef);
    PushVec3(coords);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    vh::nativePush64(static_cast<uint64_t>(combatHash));
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int32_t>(r[0] & 0xFFFFFFFFULL) : -1;
}
static inline void ShowTestNotice(const char* text) {
    if (!text) return;
    if (vh::hudNotice) {
        if (vh::hudNotice(11, text, 3.5f) != 0u) return;
        if (vh::hudNotice(4, text, 3.5f) != 0u) return;
    }
    if (vh::showNotification) {
        vh::showNotification(text);
    }
}
static inline Vec3 Native_GetEntityCoords(const EntityRef& e) {
    vh::nativeInit(N_GET_ENTITY_COORDS); PushEntity(e); vh::nativePush64(1ULL);
    uint64_t* r = vh::nativeCall(); Vec3 out{}; if (!r) return out;
    uint32_t ux = (uint32_t)(r[0] & 0xFFFFFFFFULL), uy = (uint32_t)(r[0] >> 32), uz = (uint32_t)(r[1] & 0xFFFFFFFFULL);
    memcpy(&out.x, &ux, 4); memcpy(&out.y, &uy, 4); memcpy(&out.z, &uz, 4); return out;
}
static inline int Native_CreateLawDispatchResponseForCoords(const EntityRef& anchor, const Vec3& coords) {
    vh::nativeInit(N_CREATE_LAW_DISPATCH_RESPONSE_FOR_COORDS);
    PushEntity(anchor); PushVec3(coords);
    PushInt(0); PushInt(0); PushInt(0); PushInt(0); PushInt(0);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<int>(static_cast<int32_t>(r[0])) : -1;
}
static inline bool Native_IsEntityAMissionEntity(const EntityRef& e) {
    if (!e.Valid() || !IsNativeAvailable(N_IS_ENTITY_A_MISSION_ENTITY)) return false;
    return CallBoolE(N_IS_ENTITY_A_MISSION_ENTITY, e);
}
static inline void Native_SetEntityAsMissionEntity(const EntityRef& e, bool p1 = true, bool p2 = true) {
    if (!e.Valid() || !IsNativeAvailable(N_SET_ENTITY_AS_MISSION_ENTITY)) return;
    vh::nativeInit(N_SET_ENTITY_AS_MISSION_ENTITY);
    PushEntity(e);
    vh::nativePush64(p1 ? 1ULL : 0ULL);
    vh::nativePush64(p2 ? 1ULL : 0ULL);
    vh::nativeCall();
}
static inline safe_entity_release::ReleaseOutcome Native_SetEntityAsNoLongerNeeded(
    const EntityRef& e, uintptr_t gameBaseForFallback = 0) {
    safe_entity_release::ReleaseOutcome out{};
    if (!e.Valid() || !IsNativeAvailable(N_SET_ENTITY_AS_NO_LONGER_NEEDED)) return out;
    EntityRef copy = e;
    vh::nativeInit(N_SET_ENTITY_AS_NO_LONGER_NEEDED);
    vh::nativePush64(reinterpret_cast<uint64_t>(&copy));
    vh::nativeCall();
    if ((copy.lo | copy.hi) == 0ULL) {
        out.released = true;
        return out;
    }
    if (gameBaseForFallback > 0x10000ULL) {
        return safe_entity_release::ReleaseIfStillMission(gameBaseForFallback, e.lo, e.hi);
    }
    return out;
}
static inline void Native_SetEntityLoadCollisionFlag(const EntityRef& e, bool enable) {
    if (!e.Valid() || !IsNativeAvailable(N_SET_ENTITY_LOAD_COLLISION_FLAG)) return;
    vh::nativeInit(N_SET_ENTITY_LOAD_COLLISION_FLAG);
    PushEntity(e);
    vh::nativePush64(enable ? 1ULL : 0ULL);
    vh::nativeCall();
}
static inline void Native_SetEntityShouldFreezeWaitingOnCollision(const EntityRef& e, bool enable) {
    if (!e.Valid() || !IsNativeAvailable(N_SET_ENTITY_SHOULD_FREEZE_WAITING_ON_COLLISION)) return;
    vh::nativeInit(N_SET_ENTITY_SHOULD_FREEZE_WAITING_ON_COLLISION);
    PushEntity(e);
    vh::nativePush64(enable ? 1ULL : 0ULL);
    vh::nativeCall();
}
static inline bool Native_IsPedArmed(const EntityRef& ped, int flags) {
    if (!ped.Valid() || !IsNativeAvailable(N_IS_PED_ARMED)) return false;
    return CallBoolEI(N_IS_PED_ARMED, ped, flags);
}
static inline uint32_t Native_GetBestPedWeapon(const EntityRef& ped) {
    if (!ped.Valid() || !IsNativeAvailable(N_GET_BEST_PED_WEAPON)) return 0u;
    vh::nativeInit(N_GET_BEST_PED_WEAPON);
    PushEntity(ped);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall();
    return r ? static_cast<uint32_t>(r[0] & 0xFFFFFFFFULL) : 0u;
}
static inline uint32_t Native_GetPedCurrentHeldWeapon(const EntityRef& ped) {
    if (!ped.Valid() || !IsNativeAvailable(N_GET_PED_CURRENT_HELD_WEAPON)) return 0u;
    return CallU32E(N_GET_PED_CURRENT_HELD_WEAPON, ped);
}
static inline uint32_t Native_GetDefaultUnarmedWeaponHash(const EntityRef& ped) {
    if (!ped.Valid() || !IsNativeAvailable(N_GET_DEFAULT_UNARMED_WEAPON_HASH)) return WEAPON_UNARMED_FALLBACK;
    uint32_t h = CallU32E(N_GET_DEFAULT_UNARMED_WEAPON_HASH, ped);
    return (h != 0u) ? h : WEAPON_UNARMED_FALLBACK;
}
static inline bool Native_IsWeaponAGun(uint32_t weaponHash) {
    if (weaponHash == 0u || !IsNativeAvailable(N_IS_WEAPON_A_GUN)) return false;
    vh::nativeInit(N_IS_WEAPON_A_GUN);
    vh::nativePush64(static_cast<uint64_t>(weaponHash));
    uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}
static inline bool Native_IsWeaponMeleeWeapon(uint32_t weaponHash) {
    if (weaponHash == 0u || !IsNativeAvailable(N_IS_WEAPON_MELEE_WEAPON)) return false;
    vh::nativeInit(N_IS_WEAPON_MELEE_WEAPON);
    vh::nativePush64(static_cast<uint64_t>(weaponHash));
    uint64_t* r = vh::nativeCall();
    return r && ((r[0] & 0xFF) != 0);
}
static inline void Native_SetCurrentPedWeapon(const EntityRef& ped, uint32_t weaponHash, bool forceInHand) {
    if (!ped.Valid() || weaponHash == 0u || !IsNativeAvailable(N_SET_CURRENT_PED_WEAPON)) return;
    vh::nativeInit(N_SET_CURRENT_PED_WEAPON);
    PushEntity(ped);
    vh::nativePush64(static_cast<uint64_t>(weaponHash));
    vh::nativePush64(forceInHand ? 1ULL : 0ULL);
    PushInt(0);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    PushInt(0);
    vh::nativeCall();
}
static inline void Native_ClearPedTasks(const EntityRef& ped, bool immediately) {
    if (!ped.Valid() || !IsNativeAvailable(N_CLEAR_PED_TASKS)) return;
    vh::nativeInit(N_CLEAR_PED_TASKS);
    PushEntity(ped);
    vh::nativePush64(immediately ? 1ULL : 0ULL);
    vh::nativeCall();
}
static inline void Native_TaskCombatPed(const EntityRef& ped, const EntityRef& target,
                                        uint32_t combatFlags, int threatFlags,
                                        uint32_t durationMs, int extra) {
    if (!ped.Valid() || !target.Valid() || !IsNativeAvailable(N_TASK_COMBAT_PED)) return;
    vh::nativeInit(N_TASK_COMBAT_PED);
    PushEntity(ped);
    PushEntity(target);
    vh::nativePush64(static_cast<uint64_t>(combatFlags));
    vh::nativePush64(static_cast<uint64_t>(threatFlags));
    vh::nativePush64(static_cast<uint64_t>(durationMs));
    vh::nativePush64(static_cast<uint64_t>(extra));
    vh::nativeCall();
}
static inline void Native_TaskCombatHatedTargets(const EntityRef& ped, float radius) {
    if (!ped.Valid() || !IsNativeAvailable(N_TASK_COMBAT_HATED_TARGETS)) return;
    vh::nativeInit(N_TASK_COMBAT_HATED_TARGETS);
    PushEntity(ped);
    vh::nativePush64(0ULL);
    vh::nativePush64(0ULL);
    PushFloat(radius);
    vh::nativePush64(0xFFFFFFFFULL);
    vh::nativePush64(0ULL);
    vh::nativePush64(1ULL);
    vh::nativePush64(0ULL);
    PushFloat(-1.0f);
    vh::nativeCall();
}
static inline bool IsCombatWeaponHash(uint32_t h, uint32_t unarmedHash) {
    return h != 0u && h != unarmedHash && (Native_IsWeaponAGun(h) || Native_IsWeaponMeleeWeapon(h));
}
static inline uint32_t GetPedArmedWeapon(const EntityRef& ped) {
    if (!ped.Valid()) return 0u;
    const uint32_t unarmedHash = Native_GetDefaultUnarmedWeaponHash(ped);
    const uint32_t heldHash = Native_GetPedCurrentHeldWeapon(ped);
    if (IsCombatWeaponHash(heldHash, unarmedHash)) return heldHash;
    const uint32_t bestHash = Native_GetBestPedWeapon(ped);
    if (IsCombatWeaponHash(bestHash, unarmedHash)) return bestHash;
    return 0u;
}
static HMODULE g_hModule = nullptr;
static FILE* g_logFile = nullptr;
static char g_iniPath[MAX_PATH] = {};
static uintptr_t g_gameBase = 0;
static std::atomic<bool> g_stopRequested{false};
static bc_scanner::Controller g_scanner;
static game_lang::Tracker     g_lang;

struct Config {
    bool enabled = true;
    bool missionGuardEnabled = true;
    int missionGuardResumeDelayMs = 2000;
    int tickMs = 250;
    bool requireFleeing = true;
    float fleeSpeedMin = 1.5f;
    int minStars = 1;
    int star1To2Sec = 45;  // Tiered +1 star chase intervals (0 = disable step)
    int star2To3Sec = 100;
    int star3To4Sec = 120;
    int star4To5Sec = 150;
    bool nativeAutoDispatchPatch = true; // 4 IsPlayerPed/IsLocalPlayer -> HasPedWantedComp gates
    bool freeroamIdleCopRecruit = true;  // Unlock idle t940==3/4 cops (hasOrd==0) in freeroam (popType 1..5 + c820 guarded)
    bool freeroamStaleOrderReassign = true; // Reassign cops stuck on ended/searching/distant COrders in freeroam
    bool filterPop7Peds = false;         // 1=strictly skip popType==7 (POPTYPE_MISSION), 0=allow freeroam popType==7
    bool patrolQuotaBoostEnabled = true; // Raise svc=1[0] patrol car quota by star level at stage >= 2
    int patrolQuotaStars[5] = { 2, 4, 5, 6, 6 }; // 1..5 stars (0 = keep native)
    bool manualDispatchEnabled = false;
    bool dispatchInitial = true;
    bool dispatchOnTier = true;
    int dispatchIntervalMinSec = 5;
    int dispatchIntervalMaxSec = 30;
    int maxDispatchRequests = 0;   // 0 = unlimited
    bool escapeTaskEnabled = true; // CTaskVehicleFlee for fleeing suspect vehicles
    float escapeSpeed = 0.0f;      // 0 = use DEFAULT_ESCAPE_SPEED_MPS (20.0 m/s)
    int escapeReissueMs = 2000;
    bool attachDescription = true;
    bool testSpawnKeyEnabled = true;
    int testSpawnKeyVk = VK_OEM_PLUS; // 0xBB = '=' / '+'
    bool testSpawnRequireShift = true;
    float testSpawnDistance = 16.0f;
    bool testSpawnSnapRoad = true;
    bool testSpawnUseNativeReportCrime = false;
    int testSpawnStars = 2;
    bool diagOrderLog = false;
    bool diagRecruitLog = false;
    bool persistWantedNpcs = true;
    int persistMaxCount = 1;
    float persistMinDistance = 180.0f;  // Only promote wanted freeroam NPCs once >= this far (0 = immediate)
    float persistMaxDistance = 500.0f;  // <= 0 means unlimited
    bool persistLoadCollision = false;
    int persistMaxDurationSec = 90;     // <= 0 means unlimited
    bool armedNoFleeWanted = true;
    bool armedNoFleeFreeroam = true;
    float armedNoFleeRadius = 120.0f;
    bool armedNoFleeBreakFlee = true;
    bool debugLog = true;
};
static Config g_cfg;
static mission_guard::Guard g_missionGuard;

static void LogMsg(const char* fmt, ...) {
    if (!g_cfg.debugLog || !g_logFile) return;
    SYSTEMTIME st{}; GetLocalTime(&st);
    fprintf(g_logFile, "[%02u:%02u:%02u.%03u] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap; va_start(ap, fmt); vfprintf(g_logFile, fmt, ap); va_end(ap);
    fputc('\n', g_logFile); fflush(g_logFile);
}
static bool RefreshGameLanguage(ULONGLONG now, bool force = false) {
    if (g_lang.Update(now, g_gameBase, vh::nativeInit, vh::nativeCall, force)) {
        LogMsg("[LANG] hash=0x%08X iso='%s' -> %s",
               g_lang.lastHash, g_lang.lastIso, g_lang.IsChinese() ? "zh" : "en");
        return true;
    }
    return false;
}
static int RdInt(const char* key, int def) {
    return g_iniPath[0] ? static_cast<int>(GetPrivateProfileIntA("PursuitDispatch", key, def, g_iniPath)) : def;
}
static float RdFloat(const char* key, float def) {
    if (!g_iniPath[0]) return def;
    char buf[64] = {}; GetPrivateProfileStringA("PursuitDispatch", key, "", buf, sizeof(buf), g_iniPath);
    if (!buf[0]) return def;
    char* end = nullptr;
    float v = std::strtof(buf, &end);
    return (end != buf && std::isfinite(v)) ? v : def;
}
static void InitPathsAndConfig() {
    char exe[MAX_PATH] = {}; GetModuleFileNameA(g_hModule, exe, MAX_PATH);
    char* slash = strrchr(exe, '\\'); if (slash) *(slash + 1) = 0;
    std::snprintf(g_iniPath, sizeof(g_iniPath), "%sPursuitDispatch.ini", exe);
    g_cfg.enabled = RdInt("enabled", 1) != 0;
    g_cfg.missionGuardEnabled = RdInt("mission_guard_enabled", 1) != 0;
    g_cfg.missionGuardResumeDelayMs = RdInt("mission_guard_resume_delay_ms", 2000);
    g_cfg.tickMs = RdInt("tick_ms", 250);
    g_cfg.requireFleeing = RdInt("require_fleeing", 1) != 0;
    g_cfg.fleeSpeedMin = RdFloat("flee_speed_min", 1.5f);
    g_cfg.minStars = RdInt("min_stars", 1);
    g_cfg.star1To2Sec = RdInt("star_1_to_2_sec", 45);
    g_cfg.star2To3Sec = RdInt("star_2_to_3_sec", 100);
    g_cfg.star3To4Sec = RdInt("star_3_to_4_sec", 120);
    g_cfg.star4To5Sec = RdInt("star_4_to_5_sec", 150);
    g_cfg.nativeAutoDispatchPatch = RdInt("native_auto_dispatch_patch", 1) != 0;
    g_cfg.freeroamIdleCopRecruit = RdInt("freeroam_idle_cop_recruit", 1) != 0;
    g_cfg.freeroamStaleOrderReassign = RdInt("freeroam_stale_order_reassign", 1) != 0;
    g_cfg.filterPop7Peds = RdInt("filter_pop7_peds", 0) != 0;
    g_cfg.patrolQuotaBoostEnabled = RdInt("patrol_quota_boost_enabled", 1) != 0;
    g_cfg.patrolQuotaStars[0] = RdInt("patrol_quota_1star", 2);
    g_cfg.patrolQuotaStars[1] = RdInt("patrol_quota_2star", 4);
    g_cfg.patrolQuotaStars[2] = RdInt("patrol_quota_3star", 5);
    g_cfg.patrolQuotaStars[3] = RdInt("patrol_quota_4star", 6);
    g_cfg.patrolQuotaStars[4] = RdInt("patrol_quota_5star", 6);
    for (int i = 0; i < 5; ++i) {
        if (g_cfg.patrolQuotaStars[i] < 0) g_cfg.patrolQuotaStars[i] = 0;
        if (g_cfg.patrolQuotaStars[i] > 12) g_cfg.patrolQuotaStars[i] = 12;
    }
    g_cfg.manualDispatchEnabled = RdInt("manual_dispatch_enabled", 0) != 0;
    g_cfg.dispatchInitial = RdInt("dispatch_initial", 1) != 0;
    g_cfg.dispatchOnTier = RdInt("dispatch_on_tier", 1) != 0;
    g_cfg.dispatchIntervalMinSec = RdInt("dispatch_interval_min_sec", 5);
    g_cfg.dispatchIntervalMaxSec = RdInt("dispatch_interval_max_sec", 30);
    g_cfg.maxDispatchRequests = RdInt("max_dispatch_requests", 0);
    g_cfg.escapeTaskEnabled = RdInt("escape_task_enabled", 1) != 0;
    g_cfg.escapeSpeed = RdFloat("escape_speed", 0.0f);
    g_cfg.escapeReissueMs = RdInt("escape_reissue_ms", 2000);
    g_cfg.attachDescription = RdInt("attach_description", 1) != 0;
    g_cfg.testSpawnKeyEnabled = RdInt("test_spawn_key_enabled", 1) != 0;
    {
        char vkBuf[64] = {};
        GetPrivateProfileStringA("PursuitDispatch", "test_spawn_key_vk", "0xBB", vkBuf, sizeof(vkBuf), g_iniPath);
        char* end = nullptr;
        long parsed = std::strtol(vkBuf, &end, 0);
        g_cfg.testSpawnKeyVk = (end != vkBuf && parsed > 0 && parsed < 256) ? static_cast<int>(parsed) : VK_OEM_PLUS;
    }
    g_cfg.testSpawnRequireShift = RdInt("test_spawn_require_shift", 1) != 0;
    g_cfg.testSpawnDistance = RdFloat("test_spawn_distance", 16.0f);
    if (g_cfg.testSpawnDistance < 6.0f) g_cfg.testSpawnDistance = 6.0f;
    if (g_cfg.testSpawnDistance > 60.0f) g_cfg.testSpawnDistance = 60.0f;
    g_cfg.testSpawnSnapRoad = RdInt("test_spawn_snap_road", 1) != 0;
    g_cfg.testSpawnUseNativeReportCrime = RdInt("test_spawn_use_native_report_crime", 0) != 0;
    g_cfg.testSpawnStars = RdInt("test_spawn_stars", 2);
    if (g_cfg.testSpawnStars < 1) g_cfg.testSpawnStars = 1;
    if (g_cfg.testSpawnStars > 5) g_cfg.testSpawnStars = 5;
    g_cfg.diagOrderLog = RdInt("diag_order_log", 0) != 0;
    g_cfg.diagRecruitLog = RdInt("diag_recruit_log", 0) != 0;
    g_cfg.persistWantedNpcs = RdInt("persist_wanted_npcs", 1) != 0;
    g_cfg.persistMaxCount = RdInt("persist_max_count", 1);
    if (g_cfg.persistMaxCount < 1) g_cfg.persistMaxCount = 1;
    if (g_cfg.persistMaxCount > WantedPersistCoord::MAX_SLOTS) g_cfg.persistMaxCount = WantedPersistCoord::MAX_SLOTS;
    g_cfg.persistMinDistance = RdFloat("persist_min_distance", 180.0f);
    if (g_cfg.persistMinDistance < 0.0f) g_cfg.persistMinDistance = 0.0f;
    if (g_cfg.persistMinDistance > 500.0f) g_cfg.persistMinDistance = 500.0f;
    g_cfg.persistMaxDistance = RdFloat("persist_max_distance", 500.0f);
    if (g_cfg.persistMaxDistance > 0.0f) {
        if (g_cfg.persistMaxDistance < 100.0f) g_cfg.persistMaxDistance = 100.0f;
        if (g_cfg.persistMaxDistance > 20000.0f) g_cfg.persistMaxDistance = 20000.0f;
    } else {
        g_cfg.persistMaxDistance = 0.0f;
    }
    g_cfg.persistLoadCollision = RdInt("persist_load_collision", 0) != 0;
    g_cfg.persistMaxDurationSec = RdInt("persist_max_duration_sec", 90);
    if (g_cfg.persistMaxDurationSec < 0) g_cfg.persistMaxDurationSec = 0;
    else if (g_cfg.persistMaxDurationSec > 0 && g_cfg.persistMaxDurationSec < 15) g_cfg.persistMaxDurationSec = 15;
    if (g_cfg.persistMaxDurationSec > 1800) g_cfg.persistMaxDurationSec = 1800;
    g_cfg.armedNoFleeWanted = RdInt("armed_noflee_wanted", 1) != 0;
    g_cfg.armedNoFleeFreeroam = RdInt("armed_noflee_freeroam", 1) != 0;
    g_cfg.armedNoFleeRadius = RdFloat("armed_noflee_radius", 120.0f);
    if (g_cfg.armedNoFleeRadius < 20.0f) g_cfg.armedNoFleeRadius = 20.0f;
    if (g_cfg.armedNoFleeRadius > 300.0f) g_cfg.armedNoFleeRadius = 300.0f;
    g_cfg.armedNoFleeBreakFlee = RdInt("armed_noflee_break_flee", 1) != 0;
    g_cfg.debugLog = RdInt("debug_log", 1) != 0;
    if (g_cfg.debugLog) {
        char tmp[MAX_PATH] = {}; GetTempPathA(MAX_PATH, tmp);
        char logPath[MAX_PATH] = {};
        std::snprintf(logPath, sizeof(logPath), "%sPursuitDispatch.log", tmp);
        g_logFile = fopen(logPath, "w");
    }
    if (g_cfg.tickMs < 50) g_cfg.tickMs = 50;
    if (g_cfg.tickMs > 2000) g_cfg.tickMs = 2000;
    if (g_cfg.fleeSpeedMin < 0.0f) g_cfg.fleeSpeedMin = 0.0f;
    if (g_cfg.minStars < 1) g_cfg.minStars = 1;
    if (g_cfg.minStars > 5) g_cfg.minStars = 5;
    auto clampStep = [](int& s) {
        if (s < 0) s = 0;
        else if (s > 0 && s < 5) s = 5;
        if (s > 3600) s = 3600;
    };
    clampStep(g_cfg.star1To2Sec);
    clampStep(g_cfg.star2To3Sec);
    clampStep(g_cfg.star3To4Sec);
    clampStep(g_cfg.star4To5Sec);
    if (g_cfg.dispatchIntervalMinSec < 1) g_cfg.dispatchIntervalMinSec = 1;
    if (g_cfg.dispatchIntervalMaxSec < 1) g_cfg.dispatchIntervalMaxSec = 1;
    if (g_cfg.dispatchIntervalMinSec > 3600) g_cfg.dispatchIntervalMinSec = 3600;
    if (g_cfg.dispatchIntervalMaxSec > 3600) g_cfg.dispatchIntervalMaxSec = 3600;
    if (g_cfg.dispatchIntervalMaxSec < g_cfg.dispatchIntervalMinSec) g_cfg.dispatchIntervalMaxSec = g_cfg.dispatchIntervalMinSec;
    if (g_cfg.escapeSpeed < 0.0f) g_cfg.escapeSpeed = 0.0f;
    if (g_cfg.escapeSpeed > 0.0f && g_cfg.escapeSpeed < 5.0f) g_cfg.escapeSpeed = 5.0f;
    if (g_cfg.escapeSpeed > 200.0f) g_cfg.escapeSpeed = 200.0f;
    if (g_cfg.escapeReissueMs < 0) g_cfg.escapeReissueMs = 0;
    else if (g_cfg.escapeReissueMs > 0 && g_cfg.escapeReissueMs < 500) g_cfg.escapeReissueMs = 500;
    if (g_cfg.escapeReissueMs > 10000) g_cfg.escapeReissueMs = 10000;
    if (g_cfg.maxDispatchRequests < 0) g_cfg.maxDispatchRequests = 0;
    if (g_cfg.maxDispatchRequests > 1000) g_cfg.maxDispatchRequests = 1000;
    g_missionGuard.enabled = g_cfg.missionGuardEnabled;
    g_missionGuard.resumeDelayMs = static_cast<DWORD>(g_cfg.missionGuardResumeDelayMs);
}
static int GetStarStepIntervalSec(int currentTier) {
    switch (currentTier) {
        case 1: return g_cfg.star1To2Sec;
        case 2: return g_cfg.star2To3Sec;
        case 3: return g_cfg.star3To4Sec;
        case 4: return g_cfg.star4To5Sec;
        default: return 0;
    }
}

template <typename T> static bool SafeReadT(uintptr_t addr, T& out) {
    out = T{};
    return fast_mem::SafeReadT(addr, out);
}
static bool ValidateGameTimestamp(uintptr_t base, uint32_t& outTs) {
    outTs = 0; IMAGE_DOS_HEADER dos{};
    if (!SafeReadT(base, dos) || dos.e_magic != IMAGE_DOS_SIGNATURE) return false;
    IMAGE_NT_HEADERS64 nt{};
    if (!SafeReadT(base + static_cast<uintptr_t>(dos.e_lfanew), nt) || nt.Signature != IMAGE_NT_SIGNATURE) return false;
    outTs = nt.FileHeader.TimeDateStamp; return outTs == EXPECTED_PE_TIMESTAMP;
}

using FnResolveEntity = uintptr_t (*)(EntityRef*);
using FnBuildRef      = EntityRef* (*)(void* pedObj, EntityRef* outRef, int mode);
using FnSlotBool      = uint8_t (*)(uint32_t pedHandle);
using FnSlotPtr       = void* (*)(uint32_t pedHandle);
using FnIsPedACopEng  = bool (*)(void* lawComp, uint8_t);
using FnAttachPedComp = void* (*)(void* ecsMgr, void* pedObj);
using FnRaiseWanted   = void (*)(void* pedObj, int level, int flagA, int flagB, uint8_t attachDesc);
using FnClearWanted   = void (*)(void* pedObj);
using FnWantedThreshold = int (*)(int level);
using FnResolveCrimeHash = void (*)(uint32_t* outHash, const uint32_t* desc);
using FnCrimeReportInit = void* (*)(void* report);
using FnCrimeReportSetup = void* (*)(void* report, uint32_t crimeHash, void* suspectPed, void* victimPed, void* a5, void* a6);
using FnCapturePedDesc = void (*)(void* dst, void* pedObj, int a3, uint8_t a4, uint8_t a5);
using FnCaptureVehDesc = void (*)(void* dst, void* pedObj, int a3);
using FnCrimeReportFin = void (*)(void* report);
using FnLawReportCrime = void (*)(void* report, void* witness);
using FnCheckDispType  = bool (*)(void* copObj, uint32_t t940);
using FnCanReassignOld = bool (*)(void* newInc, uint32_t copRaw, uint32_t oldIncId);
using FnPercEntry      = void* (*)(void* percComp, void* targetPed);
using FnLocalToWorld   = void (*)(const float* inLocal4, float* outWorld4);

static FnResolveEntity g_fnResolve = nullptr;
static FnBuildRef g_fnBuildRef = nullptr;
static FnSlotBool g_fnIsLocalPlayer = nullptr;
static FnSlotBool g_fnIsPlayerCompanion = nullptr;
static FnSlotBool g_fnHasC4A = nullptr;
static FnSlotPtr  g_fnGetC4A = nullptr;
static FnSlotBool g_fnHasC40 = nullptr;
static FnAttachPedComp g_fnAttachC4A = nullptr;
static FnAttachPedComp g_fnAttachC40 = nullptr;
static FnSlotPtr  g_fnGetLawComp = nullptr;
static FnIsPedACopEng g_fnIsPedACop = nullptr;
static FnRaiseWanted g_fnRaiseWanted = nullptr;
static FnClearWanted g_fnClearWanted = nullptr;
static FnWantedThreshold g_fnThreshold = nullptr;
static FnResolveCrimeHash g_fnCrimeDescHash = nullptr;
static FnCrimeReportInit g_fnReportInit = nullptr;
static FnCrimeReportSetup g_fnReportSetup = nullptr;
static FnCapturePedDesc g_fnCapturePedDesc = nullptr;
static FnCaptureVehDesc g_fnCaptureVehDesc = nullptr;
static FnCrimeReportFin g_fnReportFin = nullptr;
static FnLawReportCrime g_fnReportCrime = nullptr;
static FnSlotPtr        g_fnGetLawOrder = nullptr;
static FnSlotPtr        g_fnGetCOrder = nullptr;
static FnSlotPtr        g_fnGetIncident = nullptr;
static FnSlotPtr        g_fnResolvePedByRaw = nullptr;
static FnSlotPtr        g_fnGetPercComp = nullptr;
static FnPercEntry      g_fnGetPercEntry = nullptr;
static FnLocalToWorld   g_fnLocalToWorld = nullptr;

static inline bool ReadEntityWorldPosFast(uintptr_t pedObj, Vec3& out) {
    if (!g_fnLocalToWorld || pedObj <= 0x10000ULL) return false;
    alignas(16) float local4[4] = {};
    if (!fast_mem::SafeRead(pedObj + 0x70, local4, sizeof(local4))) return false;
    alignas(16) float world4[4] = {};
    g_fnLocalToWorld(local4, world4);
    if (!std::isfinite(world4[0]) || !std::isfinite(world4[1]) || !std::isfinite(world4[2])) return false;
    out.x = world4[0];
    out.y = world4[1];
    out.z = world4[2];
    return true;
}
static FnCheckDispType  g_fnOrigCheckDispType = nullptr;
static FnCanReassignOld g_fnOrigCanReassign = nullptr;
static FnSlotPtr        g_fnOrigGetLawCompB2 = nullptr;

static bool IsPedACopFast(uint32_t rawSlot, const EntityRef& ref) {
    if (g_fnGetLawComp && g_fnIsPedACop && rawSlot != 0) {
        void* lawComp = g_fnGetLawComp(rawSlot);
        if (lawComp) return g_fnIsPedACop(lawComp, 0);
    }
    return CallBoolE(N_IS_PED_A_COP, ref);
}
static bool DoesEntityExist(const EntityRef& e) { return CallBoolE(N_DOES_ENTITY_EXIST, e); }
static bool IsPedAPlayer(const EntityRef& e) { return CallBoolE(N_IS_PED_A_PLAYER, e); }
static bool IsPedDeadOrDying(const EntityRef& e) {
    vh::nativeInit(N_IS_PED_DEAD_OR_DYING); PushEntity(e); vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall(); return r && ((r[0] & 0xFF) != 0);
}
static int GetPedWantedLevel(const EntityRef& e) { return CallIntE(N_GET_PLAYER_WANTED_LEVEL, e); }
static int GetPedWantedScore(const EntityRef& e) { return CallIntE(N_GET_WANTED_SCORE, e); }
static bool IsLawIncidentActive(const EntityRef& e) {
    vh::nativeInit(N_IS_LAW_INCIDENT_ACTIVE); PushEntity(e); vh::nativePush64(0ULL); vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall(); return r && ((r[0] & 0xFF) != 0);
}
static void SetCanLawArrest(const EntityRef& e, bool can) {
    vh::nativeInit(N_SET_CAN_LAW_ARREST_PED); PushEntity(e); vh::nativePush64(can ? 1ULL : 0ULL); vh::nativeCall();
}
static bool IsPedFleeing(const EntityRef& e) { return CallBoolE(N_IS_PED_FLEEING, e); }
static bool IsPedRunning(const EntityRef& e) { return CallBoolE(N_IS_PED_RUNNING, e); }
static bool IsPedSprinting(const EntityRef& e) { return CallBoolE(N_IS_PED_SPRINTING, e); }
static bool IsPedCuffed(const EntityRef& e) { return CallBoolE(N_IS_PED_CUFFED, e); }
static float GetEntitySpeed(const EntityRef& e) { return CallFloatE(N_GET_ENTITY_SPEED, e); }

// v1.4/v1.10 vehicle escape helpers (same native layouts as ArrestNPC's verified wrappers).
static bool IsPedInAnyVehicle(const EntityRef& ped, bool atGetIn = false) {
    vh::nativeInit(N_IS_PED_IN_ANY_VEHICLE); PushEntity(ped);
    vh::nativePush64(atGetIn ? 1ULL : 0ULL); vh::nativePush64(0ULL); vh::nativePush64(0ULL);
    uint64_t* r = vh::nativeCall(); return r && ((r[0] & 0xFF) != 0);
}
static EntityRef GetVehiclePedIsIn(const EntityRef& ped, bool includeLast = false) {
    if (!ped.Valid()) return EntityRef{};
    vh::nativeInit(N_GET_VEHICLE_PED_IS_IN); PushEntity(ped);
    vh::nativePush64(includeLast ? 1ULL : 0ULL);
    uint64_t* r = vh::nativeCall(); return r ? EntityRef{r[0], r[1]} : EntityRef{};
}
static EntityRef GetPedInVehicleSeat(const EntityRef& veh, int seat) {
    if (!veh.Valid()) return EntityRef{};
    vh::nativeInit(N_GET_PED_IN_VEHICLE_SEAT); PushEntity(veh); PushInt(seat);
    uint64_t* r = vh::nativeCall(); return r ? EntityRef{r[0], r[1]} : EntityRef{};
}
// v1.20 smooth non-waypoint CTaskVehicleFlee helpers (TASK_VEHICLE_MISSION_PED_TARGET, 0x0EA29A856BABAD72).
static constexpr int COMBAT_ATTR_FLEE_WHILST_IN_VEHICLE = 65;
static constexpr int VEHICLE_MISSION_FLEE = 8;
// 0x003C003C: avoid cars/empty cars/peds/objects (0x3C) + normal road-network pathing (0xC0000)
// + ignore police sirens/emergency pull-over (0x300000), while explicitly omitting
// DF_GoOffRoadWhenAvoiding (0x100) and DF_DriveIntoOncomingTraffic (0x200).
static constexpr uint32_t DRIVING_STYLE_ESCAPE_SMOOTH = 0x003C003Cu;
static constexpr float DEFAULT_ESCAPE_SPEED_MPS = 20.0f; // ~72 km/h
static constexpr float ESCAPE_DRIVER_AGGRESSIVENESS = 0.55f;

static int GetActiveVehicleMissionType(const EntityRef& veh) {
    if (!veh.Valid()) return 0;
    return CallIntE(N_GET_ACTIVE_VEHICLE_MISSION_TYPE, veh);
}
static void SetDriverAggressiveness(const EntityRef& ped, float v) {
    if (!ped.Valid()) return;
    vh::nativeInit(N_SET_DRIVER_AGGRESSIVENESS); PushEntity(ped); PushFloat(v); vh::nativeCall();
}
static void SetDriverAbility(const EntityRef& ped, float v) {
    if (!ped.Valid()) return;
    vh::nativeInit(N_SET_DRIVER_ABILITY); PushEntity(ped); PushFloat(v); vh::nativeCall();
}
static void SetPedCombatAttribute(const EntityRef& ped, int attr, bool val) {
    if (!ped.Valid()) return;
    vh::nativeInit(N_SET_PED_COMBAT_ATTRIBUTES); PushEntity(ped); PushInt(attr);
    vh::nativePush64(val ? 1ULL : 0ULL); vh::nativeCall();
}
static inline void SetPedFleeAttribute(const EntityRef& ped, int attrFlags, bool enable) {
    if (!ped.Valid() || !IsNativeAvailable(N_SET_PED_FLEE_ATTRIBUTES)) return;
    vh::nativeInit(N_SET_PED_FLEE_ATTRIBUTES);
    PushEntity(ped);
    PushInt(attrFlags);
    vh::nativePush64(enable ? 1ULL : 0ULL);
    vh::nativeCall();
}
// Verified 12-slot layout for TASK_VEHICLE_MISSION_PED_TARGET (0x0EA29A856BABAD72):
//   driver(2), veh(2), targetPed(2), missionType(1), speed(1), drivingStyle(1),
//   targetReached(1), straightLineDist(1), driveAgainstTraffic(1)
static void TaskVehicleFleePedTarget(const EntityRef& driver, const EntityRef& veh,
                                     const EntityRef& targetPed, float speed, uint32_t style) {
    vh::nativeInit(N_TASK_VEHICLE_MISSION_PED_TARGET);
    PushEntity(driver);
    PushEntity(veh);
    PushEntity(targetPed);
    PushInt(VEHICLE_MISSION_FLEE);
    PushFloat(speed);
    vh::nativePush64(static_cast<uint64_t>(style));
    PushFloat(-1.0f);
    PushFloat(1.0f);
    vh::nativePush64(0ULL); // driveAgainstTraffic = false
    vh::nativeCall();
}

struct PoolMeta { uintptr_t base = 0; uint32_t stride = 0; uint32_t count = 0; uintptr_t flags = 0; uint32_t mask = 0; };
static bool ReadPoolMeta(uintptr_t poolPtrRva, PoolMeta& out) {
    out = {}; uintptr_t poolObj = 0;
    if (!SafeReadT(g_gameBase + poolPtrRva, poolObj) || !poolObj) return false;
    if (!SafeReadT(poolObj + 0x00, out.base) || !out.base) return false;
    if (!SafeReadT(poolObj + 0x08, out.stride) || out.stride == 0) return false;
    if (!SafeReadT(poolObj + 0x0C, out.count) || out.count == 0 || out.count > 4096) return false;
    if (!SafeReadT(poolObj + 0x28, out.flags) || !out.flags) return false;
    SafeReadT(poolObj + 0x30, out.mask); return true;
}

static bool EnsureNpcLawComponents(uintptr_t pedObj, uint32_t rawSlot) {
    if (!pedObj || !g_fnHasC4A || !g_fnGetC4A) return false;
    if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(rawSlot)) return false;
    if (g_fnIsPlayerCompanion && g_fnIsPlayerCompanion(rawSlot)) return false;
    uintptr_t ecsMgr = 0; if (!SafeReadT(g_gameBase + RVA_PED_ECS_MGR, ecsMgr) || !ecsMgr) return false;
    if (!g_fnHasC4A(rawSlot)) {
        if (!g_fnAttachC4A) return false;
        void* c4a = g_fnAttachC4A(reinterpret_cast<void*>(ecsMgr), reinterpret_cast<void*>(pedObj));
        if (!c4a) return false;
        *reinterpret_cast<uint8_t*>(reinterpret_cast<uintptr_t>(c4a) + 0xCC64) |= 0x02;
    }
    if (!g_fnHasC40 || !g_fnHasC40(rawSlot)) { if (g_fnAttachC40) g_fnAttachC40(reinterpret_cast<void*>(ecsMgr), reinterpret_cast<void*>(pedObj)); }
    return g_fnGetC4A(rawSlot) != nullptr;
}
static npc_wanted_report::Api MakeReportApi() {
    npc_wanted_report::Api api{};
    api.reportInit = g_fnReportInit; api.reportSetup = g_fnReportSetup; api.crimeDescHash = g_fnCrimeDescHash;
    api.threshold = g_fnThreshold; api.capturePedDesc = g_fnCapturePedDesc; api.captureVehDesc = g_fnCaptureVehDesc;
    api.reportFin = g_fnReportFin; api.reportCrime = g_fnReportCrime; return api;
}

static constexpr int MAX_TRACKS = 32;
struct Track {
    bool active = false;
    uint32_t rawSlot = 0;
    uintptr_t pedObj = 0;
    EntityRef ref{};
    DWORD startMs = 0;
    DWORD lastSeenMs = 0;
    DWORD lastRaiseAttemptMs = 0;
    DWORD lastDispatchMs = 0;
    DWORD nextDispatchIntervalMs = 0;
    DWORD notFleeingSinceMs = 0;
    bool notFleeingNoted = false;
    bool nonLethalDownNoted = false;
    DWORD lastEscapeLogMs = 0;
    int lastTier = 1;
    DWORD chaseSinceLastStarMs = 0;
    DWORD lastChaseTickMs = 0;
    int raiseAttemptsForTier = 0;
    int dispatchCount = 0;
};
static Track g_tracks[MAX_TRACKS];

// Track suspects and vehicles created by PursuitDispatch's own Shift+= test vehicle hotkey
static constexpr int kTestPursuitWhitelistCap = 8;
struct OwnTestPursuitEntry {
    bool      active = false;
    uint32_t  susRawSlot = 0;
    EntityRef susRef{};
    EntityRef vehRef{};
    DWORD     spawnMs = 0;
    bool      susReleased = false;
    bool      vehReleased = false;
};
static OwnTestPursuitEntry g_ownTestPursuits[kTestPursuitWhitelistCap];
static int                 g_ownTestPursuitNext = 0;
static int                 g_ownTestPursuitActiveCount = 0;

static OwnTestPursuitEntry* FindOwnTestPursuitBySlot(uint32_t rawSlot) {
    if (g_ownTestPursuitActiveCount <= 0 || rawSlot == 0u) return nullptr;
    for (int i = 0; i < kTestPursuitWhitelistCap; ++i) {
        if (g_ownTestPursuits[i].active && g_ownTestPursuits[i].susRawSlot == rawSlot) {
            return &g_ownTestPursuits[i];
        }
    }
    return nullptr;
}

static bool IsOwnTestPursuitSlot(uint32_t rawSlot) {
    return FindOwnTestPursuitBySlot(rawSlot) != nullptr;
}

static bool IsOwnTestPursuitVehicle(uint32_t susRawSlot, const EntityRef& vehRef) {
    if (!vehRef.Valid()) return false;
    OwnTestPursuitEntry* e = FindOwnTestPursuitBySlot(susRawSlot);
    return e && !e->vehReleased && e->vehRef == vehRef;
}

static void MarkOwnTestEntityReleased(uint32_t rawSlot, const EntityRef& releasedEntity, bool isPed) {
    if (!releasedEntity.Valid()) return;
    OwnTestPursuitEntry* e = FindOwnTestPursuitBySlot(rawSlot);
    if (!e) return;
    if (isPed) {
        if (e->susRef == releasedEntity) e->susReleased = true;
    } else {
        if (e->vehRef == releasedEntity) e->vehReleased = true;
    }
    const bool pedDone = e->susReleased || !e->susRef.Valid();
    const bool vehDone = e->vehReleased || !e->vehRef.Valid();
    if (pedDone && vehDone) {
        *e = OwnTestPursuitEntry{};
        if (g_ownTestPursuitActiveCount > 0) --g_ownTestPursuitActiveCount;
    }
}

static void ReleaseOwnTestEntry(OwnTestPursuitEntry& e, const char* reason);

static void RecordOwnTestPursuit(uint32_t rawSlot, const EntityRef& susRef, const EntityRef& vehRef, DWORD nowMs) {
    if (rawSlot == 0u && !susRef.Valid() && !vehRef.Valid()) return;
    if (rawSlot != 0u) {
        if (OwnTestPursuitEntry* existing = FindOwnTestPursuitBySlot(rawSlot)) {
            if (existing->susRef == susRef && existing->vehRef == vehRef) return;
            ReleaseOwnTestEntry(*existing, "slot_reused");
        }
    }
    OwnTestPursuitEntry& dst = g_ownTestPursuits[g_ownTestPursuitNext % kTestPursuitWhitelistCap];
    if (dst.active) {
        ReleaseOwnTestEntry(dst, "ring_evict");
    }
    dst = OwnTestPursuitEntry{};
    dst.active = true;
    dst.susRawSlot = rawSlot;
    dst.susRef = susRef;
    dst.vehRef = vehRef;
    dst.spawnMs = nowMs;
    dst.susReleased = !susRef.Valid();
    dst.vehReleased = !vehRef.Valid();
    ++g_ownTestPursuitActiveCount;
    g_ownTestPursuitNext = (g_ownTestPursuitNext + 1) % kTestPursuitWhitelistCap;
}

// ============================================================================
// Wanted NPC Distance Persistence Pool (Plan A)
// Keeps living, uncuffed, non-fatally-injured freeroam wanted suspects (and
// their current vehicle) from being despawned when far from the player.
// ============================================================================
static constexpr int MAX_PERSIST_SLOTS = WantedPersistCoord::MAX_SLOTS;
struct PersistedSuspect {
    bool      active = false;
    uint32_t  rawSlot = 0;
    EntityRef ped{};
    EntityRef veh{};
    uint32_t  origPopType = 0;
    bool      pedPromoted = false;
    bool      vehPromoted = false;
    bool      pedColApplied = false;
    bool      vehColApplied = false;
    float     lastDistPlr = 0.0f;
    DWORD     startMs = 0;
    DWORD     lastSeenMs = 0;
};
static PersistedSuspect g_persisted[MAX_PERSIST_SLOTS];

static PersistedSuspect* FindPersistedBySlot(uint32_t rawSlot) {
    if (rawSlot == 0u) return nullptr;
    for (int i = 0; i < MAX_PERSIST_SLOTS; ++i) {
        if (g_persisted[i].active && g_persisted[i].rawSlot == rawSlot) return &g_persisted[i];
    }
    return nullptr;
}
static bool IsPersistedSuspectSlot(uint32_t rawSlot) {
    return FindPersistedBySlot(rawSlot) != nullptr;
}
static PersistedSuspect* FindFreePersistedSlot() {
    for (int i = 0; i < MAX_PERSIST_SLOTS; ++i) {
        if (!g_persisted[i].active) return &g_persisted[i];
    }
    return nullptr;
}
static int CountActivePersisted() {
    int n = 0;
    for (int i = 0; i < MAX_PERSIST_SLOTS; ++i) {
        if (g_persisted[i].active) ++n;
    }
    return n;
}
static void SetEntityCollisionPersistence(const EntityRef& e, bool enable) {
    if (!e.Valid() || !DoesEntityExist(e)) return;
    if (enable) {
        Native_SetEntityLoadCollisionFlag(e, true);
        Native_SetEntityShouldFreezeWaitingOnCollision(e, true);
    } else {
        Native_SetEntityShouldFreezeWaitingOnCollision(e, false);
        Native_SetEntityLoadCollisionFlag(e, false);
    }
}
static void ApplyEntityPersistence(const EntityRef& e, bool promote, bool applyCol) {
    if (!e.Valid() || !DoesEntityExist(e)) return;
    if (promote) Native_SetEntityAsMissionEntity(e, true, true);
    if (applyCol) {
        SetEntityCollisionPersistence(e, true);
    }
}
static safe_entity_release::ReleaseOutcome ReleaseEntityPersistence(
    const EntityRef& e, bool wasPromoted, bool hadCol, bool callNoLongerNeeded) {
    safe_entity_release::ReleaseOutcome out{};
    if (!e.Valid() || !DoesEntityExist(e)) {
        out.released = true;
        return out;
    }
    if (hadCol) {
        SetEntityCollisionPersistence(e, false);
    }
    if (wasPromoted && callNoLongerNeeded) {
        return Native_SetEntityAsNoLongerNeeded(e, g_gameBase);
    }
    out.released = true;
    return out;
}
static void ReleaseOwnTestEntry(OwnTestPursuitEntry& e, const char* reason) {
    if (!e.active) return;
    safe_entity_release::ReleaseOutcome vehOut{};
    safe_entity_release::ReleaseOutcome pedOut{};
    if (!e.vehReleased && e.vehRef.Valid()) {
        vehOut = ReleaseEntityPersistence(e.vehRef, true, false, true);
        e.vehReleased = true;
    }
    if (!e.susReleased && e.susRef.Valid()) {
        pedOut = ReleaseEntityPersistence(e.susRef, true, false, true);
        e.susReleased = true;
    }
    LogMsg("[TEST-PURSUIT] RELEASE slotraw=0x%X ped=0x%llX veh=0x%llX reason=%s pedRel=%d(fb=%d,pop=%u->%u) vehRel=%d(fb=%d,pop=%u->%u)",
           e.susRawSlot,
           static_cast<unsigned long long>(e.susRef.hi),
           static_cast<unsigned long long>(e.vehRef.hi),
           reason ? reason : "?",
           pedOut.released ? 1 : 0, pedOut.usedFallback ? 1 : 0, pedOut.popBefore, pedOut.popAfter,
           vehOut.released ? 1 : 0, vehOut.usedFallback ? 1 : 0, vehOut.popBefore, vehOut.popAfter);
    e = OwnTestPursuitEntry{};
    if (g_ownTestPursuitActiveCount > 0) --g_ownTestPursuitActiveCount;
}
static void ReleaseAllOwnTestPursuits(const char* reason) {
    if (g_ownTestPursuitActiveCount <= 0) return;
    for (int i = 0; i < kTestPursuitWhitelistCap; ++i) {
        if (g_ownTestPursuits[i].active) {
            ReleaseOwnTestEntry(g_ownTestPursuits[i], reason);
        }
    }
}
static void ReleasePersistedSlot(PersistedSuspect& s, const char* reason, bool releasePed = true) {
    if (!s.active) return;
    safe_entity_release::ReleaseOutcome vehOut{};
    safe_entity_release::ReleaseOutcome pedOut{};
    if (s.veh.Valid()) {
        vehOut = ReleaseEntityPersistence(s.veh, s.vehPromoted, s.vehColApplied, true);
        MarkOwnTestEntityReleased(s.rawSlot, s.veh, false);
    }
    pedOut = ReleaseEntityPersistence(s.ped, s.pedPromoted, s.pedColApplied, releasePed);
    if (releasePed) {
        MarkOwnTestEntityReleased(s.rawSlot, s.ped, true);
    }
    LogMsg("[PERSIST] END slotraw=0x%X ped=0x%llX veh=0x%llX dist=%.1fm origPop=%u releasePed=%d reason=%s pedRel=%d(fb=%d,pop=%u->%u) vehRel=%d(fb=%d,pop=%u->%u)",
           s.rawSlot,
           static_cast<unsigned long long>(s.ped.hi),
           static_cast<unsigned long long>(s.veh.hi),
           s.lastDistPlr,
           s.origPopType,
           releasePed ? 1 : 0,
           reason,
           pedOut.released ? 1 : 0, pedOut.usedFallback ? 1 : 0, pedOut.popBefore, pedOut.popAfter,
           s.veh.Valid() ? (vehOut.released ? 1 : 0) : -1,
           s.veh.Valid() ? (vehOut.usedFallback ? 1 : 0) : 0,
           vehOut.popBefore, vehOut.popAfter);
    s = PersistedSuspect{};
}
static void ReleaseAllPersisted(const char* reason) {
    for (int i = 0; i < MAX_PERSIST_SLOTS; ++i) {
        if (g_persisted[i].active) ReleasePersistedSlot(g_persisted[i], reason, true);
    }
    ReleaseAllOwnTestPursuits(reason);
    WantedPersistCoord::Clear();
}
static void SweepOwnTestPursuits(DWORD nowMs, const Vec3& playerPos) {
    if (g_ownTestPursuitActiveCount <= 0) return;
    for (int i = 0; i < kTestPursuitWhitelistCap; ++i) {
        OwnTestPursuitEntry& e = g_ownTestPursuits[i];
        if (!e.active) continue;
        if (PersistedSuspect* ps = FindPersistedBySlot(e.susRawSlot)) {
            if (e.vehRef.Valid() && !e.vehReleased &&
                ps->veh != e.vehRef && (nowMs - e.spawnMs) >= 15000u) {
                auto vehOut = ReleaseEntityPersistence(e.vehRef, true, false, true);
                e.vehReleased = true;
                LogMsg("[TEST-PURSUIT] VEH_RELEASE_ABANDONED slotraw=0x%X veh=0x%llX rel=%d(fb=%d,pop=%u->%u)",
                       e.susRawSlot,
                       static_cast<unsigned long long>(e.vehRef.hi),
                       vehOut.released ? 1 : 0, vehOut.usedFallback ? 1 : 0, vehOut.popBefore, vehOut.popAfter);
            }
            continue;
        }
        if ((nowMs - e.spawnMs) < 3000u) continue;
        const bool exists = e.susRef.Valid() && DoesEntityExist(e.susRef);
        if (!exists) {
            ReleaseOwnTestEntry(e, "entity_gone");
            continue;
        }
        if (g_cfg.persistMaxDurationSec > 0 &&
            (nowMs - e.spawnMs) >= static_cast<DWORD>(g_cfg.persistMaxDurationSec) * 1000u) {
            ReleaseOwnTestEntry(e, "max_duration");
            continue;
        }
        if (IsPedDeadOrDying(e.susRef) ||
            (g_fnHasC4A && e.susRawSlot != 0u && !g_fnHasC4A(e.susRawSlot))) {
            ReleaseOwnTestEntry(e, "unwanted_or_dead");
            continue;
        }
        if (g_cfg.persistMaxDistance > 0.0f) {
            const Vec3 susPos = Native_GetEntityCoords(e.susRef);
            const float dx = susPos.x - playerPos.x;
            const float dy = susPos.y - playerPos.y;
            const float dz = susPos.z - playerPos.z;
            if ((dx * dx + dy * dy + dz * dz) > (g_cfg.persistMaxDistance * g_cfg.persistMaxDistance)) {
                ReleaseOwnTestEntry(e, "max_distance");
                continue;
            }
        }
    }
}
static void PublishPersistedSlots(uint64_t now64) {
    uint32_t handles[MAX_PERSIST_SLOTS] = {};
    int count = 0;
    for (int i = 0; i < MAX_PERSIST_SLOTS; ++i) {
        if (g_persisted[i].active && g_persisted[i].rawSlot != 0u) {
            handles[count++] = g_persisted[i].rawSlot;
        }
    }
    WantedPersistCoord::Publish(handles, count, now64);
}
static void MaintainPersistedSuspect(uint32_t rawSlot, uintptr_t pedObj, const EntityRef& ref,
                                     const EntityRef& curVeh, float distPlr, DWORD nowMs) {
    if (!g_cfg.persistWantedNpcs) return;
    PersistedSuspect* ps = FindPersistedBySlot(rawSlot);
    if (ps && ps->ped != ref) {
        ReleasePersistedSlot(*ps, "slot_reused", true);
        ps = nullptr;
    }
    const bool isOwnTest = IsOwnTestPursuitSlot(rawSlot);
    if (g_cfg.persistMaxDistance > 0.0f && distPlr > g_cfg.persistMaxDistance) {
        if (ps) ReleasePersistedSlot(*ps, "max_distance", true);
        return;
    }
    if (!ps) {
        if (!isOwnTest && distPlr < g_cfg.persistMinDistance) {
            return;
        }
        const uint32_t pop = entity_script_guard::GetPopType(pedObj);
        // CRITICAL: Never promote POPTYPE_PERMANENT (6) or external POPTYPE_MISSION (7).
        if (!isOwnTest && (pop < 1u || pop > 5u)) {
            return;
        }
        const int activeCount = CountActivePersisted();
        if (activeCount >= g_cfg.persistMaxCount) {
            PersistedSuspect* worst = nullptr;
            for (int i = 0; i < MAX_PERSIST_SLOTS; ++i) {
                if (!g_persisted[i].active) continue;
                if (!worst || g_persisted[i].lastDistPlr > worst->lastDistPlr) worst = &g_persisted[i];
            }
            if (worst && distPlr + 50.0f < worst->lastDistPlr) {
                ReleasePersistedSlot(*worst, "evict_farther", true);
            } else {
                return;
            }
        }
        ps = FindFreePersistedSlot();
        if (!ps) return;
        *ps = PersistedSuspect{};
        ps->active = true;
        ps->rawSlot = rawSlot;
        ps->ped = ref;
        ps->origPopType = pop;
        ps->pedPromoted = true;
        ps->lastDistPlr = distPlr;
        ps->startMs = nowMs;
        ps->lastSeenMs = nowMs;
        const bool isOwnTestVeh = isOwnTest && IsOwnTestPursuitVehicle(rawSlot, curVeh);
        const bool attachVeh = curVeh.Valid() && (isOwnTestVeh || !Native_IsEntityAMissionEntity(curVeh));
        if (attachVeh) {
            // Never hold two collision bubbles for one occupied vehicle.
            ps->pedColApplied = false;
            ps->vehColApplied = g_cfg.persistLoadCollision;
            ApplyEntityPersistence(ref, !isOwnTest, false);
            ps->veh = curVeh;
            ps->vehPromoted = true;
            ApplyEntityPersistence(curVeh, !isOwnTestVeh, ps->vehColApplied);
        } else {
            ps->pedColApplied = g_cfg.persistLoadCollision;
            ps->vehColApplied = false;
            ApplyEntityPersistence(ref, !isOwnTest, ps->pedColApplied);
        }
        LogMsg("[PERSIST] START slotraw=0x%X ped=0x%llX veh=0x%llX origPop=%u ownTest=%d dist=%.1fm col=%d/%d",
               rawSlot,
               static_cast<unsigned long long>(ref.hi),
               static_cast<unsigned long long>(ps->veh.hi),
               pop, isOwnTest ? 1 : 0, distPlr,
               ps->pedColApplied ? 1 : 0, ps->vehColApplied ? 1 : 0);
        return;
    }

    if (g_cfg.persistMaxDurationSec > 0 &&
        (nowMs - ps->startMs) >= static_cast<DWORD>(g_cfg.persistMaxDurationSec) * 1000u) {
        ReleasePersistedSlot(*ps, "max_duration", true);
        return;
    }

    if (!isOwnTest && !curVeh.Valid() && g_cfg.persistMinDistance >= 40.0f &&
        distPlr < (g_cfg.persistMinDistance - 30.0f)) {
        ReleasePersistedSlot(*ps, "returned_near_player", true);
        return;
    }
    ps->lastDistPlr = distPlr;
    ps->lastSeenMs = nowMs;
    if (ps->veh != curVeh) {
        if (ps->veh.Valid()) {
            ReleaseEntityPersistence(ps->veh, ps->vehPromoted, ps->vehColApplied, true);
            MarkOwnTestEntityReleased(rawSlot, ps->veh, false);
            ps->veh = EntityRef{};
            ps->vehPromoted = false;
            ps->vehColApplied = false;
        }
        const bool isOwnTestVeh = isOwnTest && IsOwnTestPursuitVehicle(rawSlot, curVeh);
        if (curVeh.Valid() && (isOwnTestVeh || !Native_IsEntityAMissionEntity(curVeh))) {
            ps->veh = curVeh;
            ps->vehPromoted = true;
            ps->vehColApplied = g_cfg.persistLoadCollision;
            ApplyEntityPersistence(curVeh, !isOwnTestVeh, ps->vehColApplied);
            if (ps->pedColApplied) {
                SetEntityCollisionPersistence(ps->ped, false);
                ps->pedColApplied = false;
            }
            LogMsg("[PERSIST] VEH_ATTACH slotraw=0x%X veh=0x%llX dist=%.1fm col=%d/%d",
                   rawSlot, static_cast<unsigned long long>(curVeh.hi), distPlr,
                   ps->pedColApplied ? 1 : 0, ps->vehColApplied ? 1 : 0);
        } else if (g_cfg.persistLoadCollision && !ps->pedColApplied) {
            SetEntityCollisionPersistence(ps->ped, true);
            ps->pedColApplied = true;
        }
    }
}

static constexpr int MAX_COP_SNAPS = 64;
struct CopSnap {
    uint32_t rawSlot = 0;
    EntityRef ref{};
    Vec3 pos{};
};
static const CopSnap* FindNearestCop(const CopSnap* cops, int copCount, const Vec3& fromPos, float maxRangeSq, float& outDist);

// ============================================================================
// Armed NPC No-Flee Pool (v1.29)
// Keeps on-foot armed NPCs (firearms + melee, including holstered inventory
// weapons) from fleeing by clearing BF_AlwaysFlee and setting BF_AlwaysFight.
// In-vehicle suspects are intentionally excluded to preserve vehicle pursuits.
// ============================================================================
static constexpr int MAX_ARMED_NOFLEE_SLOTS = 128;
struct ArmedNoFleeSlot {
    bool      active = false;
    uint32_t  rawSlot = 0;
    EntityRef ped{};
    uint32_t  weaponHash = 0;
    bool      isArmed = false;
    bool      isWanted = false;
    DWORD     lastWeaponCheckMs = 0;
    DWORD     lastAttrApplyMs = 0;
    DWORD     lastBreakFleeMs = 0;
    DWORD     lastSeenMs = 0;
};
static ArmedNoFleeSlot g_armedNoFlee[MAX_ARMED_NOFLEE_SLOTS];
static uint32_t        g_statArmedFleeBroken = 0;

static ArmedNoFleeSlot* FindArmedSlot(uint32_t rawSlot) {
    if (rawSlot == 0u) return nullptr;
    for (int i = 0; i < MAX_ARMED_NOFLEE_SLOTS; ++i) {
        if (g_armedNoFlee[i].active && g_armedNoFlee[i].rawSlot == rawSlot) return &g_armedNoFlee[i];
    }
    return nullptr;
}
static ArmedNoFleeSlot* FindOrCreateArmedSlot(uint32_t rawSlot, const EntityRef& ref, DWORD nowMs) {
    ArmedNoFleeSlot* freeSlot = nullptr;
    for (int i = 0; i < MAX_ARMED_NOFLEE_SLOTS; ++i) {
        if (g_armedNoFlee[i].active && g_armedNoFlee[i].rawSlot == rawSlot) return &g_armedNoFlee[i];
        if (!g_armedNoFlee[i].active && !freeSlot) freeSlot = &g_armedNoFlee[i];
    }
    if (!freeSlot) {
        freeSlot = &g_armedNoFlee[0];
        for (int i = 1; i < MAX_ARMED_NOFLEE_SLOTS; ++i) {
            if (g_armedNoFlee[i].lastSeenMs < freeSlot->lastSeenMs) freeSlot = &g_armedNoFlee[i];
        }
    }
    *freeSlot = ArmedNoFleeSlot{};
    freeSlot->active = true;
    freeSlot->rawSlot = rawSlot;
    freeSlot->ped = ref;
    freeSlot->lastSeenMs = nowMs;
    return freeSlot;
}
static void ClearArmedSlot(uint32_t rawSlot) {
    ArmedNoFleeSlot* slot = FindArmedSlot(rawSlot);
    if (slot) *slot = ArmedNoFleeSlot{};
}
static void ClearAllArmedSlots() {
    for (int i = 0; i < MAX_ARMED_NOFLEE_SLOTS; ++i) {
        g_armedNoFlee[i] = ArmedNoFleeSlot{};
    }
}
static int CountActiveArmedNoFlee() {
    int n = 0;
    for (int i = 0; i < MAX_ARMED_NOFLEE_SLOTS; ++i) {
        if (g_armedNoFlee[i].active && g_armedNoFlee[i].isArmed) ++n;
    }
    return n;
}
template <typename EnsureCopsFn>
static bool MaintainArmedNoFlee(uint32_t rawSlot, const EntityRef& ref, bool isWanted,
                                DWORD nowMs, const CopSnap* cops, int copCount,
                                EnsureCopsFn&& ensureCops) {
    ArmedNoFleeSlot* slot = FindOrCreateArmedSlot(rawSlot, ref, nowMs);
    if (!slot) return false;
    if (slot->ped != ref) {
        *slot = ArmedNoFleeSlot{};
        slot->active = true;
        slot->rawSlot = rawSlot;
        slot->ped = ref;
    }
    slot->lastSeenMs = nowMs;

    const bool fleeingNow = IsPedFleeing(ref);
    const DWORD recheckMs = slot->isArmed ? 1500u : 2000u;
    if (slot->lastWeaponCheckMs == 0 || slot->isWanted != isWanted ||
        (fleeingNow && !slot->isArmed) || (nowMs - slot->lastWeaponCheckMs) >= recheckMs) {
        uint32_t w = GetPedArmedWeapon(ref);
        if (w != 0u) {
            slot->weaponHash = w;
            slot->isArmed = true;
        } else if (slot->isArmed && slot->weaponHash != 0u && Native_IsPedArmed(ref, 7)) {
            // Retain armed state across temporary holster/reload/ragdoll frames.
            slot->isArmed = true;
        } else {
            slot->weaponHash = 0u;
            slot->isArmed = false;
        }
        slot->lastWeaponCheckMs = nowMs;
    }
    slot->isWanted = isWanted;
    if (!slot->isArmed) return false;

    if (slot->lastAttrApplyMs == 0 || (nowMs - slot->lastAttrApplyMs) >= 4000u) {
        const bool firstApply = (slot->lastAttrApplyMs == 0);
        SetPedCombatAttribute(ref, COMBAT_ATTR_ALWAYS_FLEE, false);
        SetPedCombatAttribute(ref, COMBAT_ATTR_ALWAYS_FIGHT, true);
        SetPedCombatAttribute(ref, COMBAT_ATTR_CHASE_ON_FOOT, true);
        SetPedCombatAttribute(ref, COMBAT_ATTR_FIGHT_ARMED_WHEN_UNARMED, true);
        SetPedCombatAttribute(ref, COMBAT_ATTR_USE_COVER, true);
        SetPedCombatAttribute(ref, COMBAT_ATTR_DISABLE_FLEE, true);
        SetPedFleeAttribute(ref, FLEE_ATTR_NEVER_FLEE, true);
        slot->lastAttrApplyMs = nowMs;
        if (firstApply) {
            LogMsg("[ARMED-NOFLEE] APPLY slotraw=0x%X ped=0x%llX weapon=0x%08X wanted=%d",
                   rawSlot, static_cast<unsigned long long>(ref.lo), slot->weaponHash, isWanted ? 1 : 0);
        }
    }

    if (g_cfg.armedNoFleeBreakFlee && fleeingNow &&
        (slot->lastBreakFleeMs == 0 || (nowMs - slot->lastBreakFleeMs) >= 2000u)) {
        slot->lastBreakFleeMs = nowMs;
        if (!Native_IsPedArmed(ref, 5)) {
            Native_SetCurrentPedWeapon(ref, slot->weaponHash, true);
        }
        Native_ClearPedTasks(ref, false);
        if (isWanted) {
            ensureCops();
            const Vec3 sPos = Native_GetEntityCoords(ref);
            float copDist = -1.0f;
            const CopSnap* nearCop = FindNearestCop(cops, copCount, sPos, 100.0f * 100.0f, copDist);
            if (nearCop) {
                Native_TaskCombatPed(ref, nearCop->ref, 0u, 16, 0xFFFFFFFFu, 0);
            } else {
                Native_TaskCombatHatedTargets(ref, 80.0f);
            }
        } else {
            Native_TaskCombatHatedTargets(ref, 60.0f);
        }
        ++g_statArmedFleeBroken;
        LogMsg("[ARMED-NOFLEE] BREAK_FLEE slotraw=0x%X ped=0x%llX weapon=0x%08X wanted=%d",
               rawSlot, static_cast<unsigned long long>(ref.lo), slot->weaponHash, isWanted ? 1 : 0);
    }
    return true;
}
struct VehEscapeSlot {
    bool active = false;
    EntityRef veh{};
    EntityRef driver{};
    uint32_t targetCopSlot = 0;
    DWORD lastSeenMs = 0;
    DWORD lastTickMs = 0;
    DWORD lastIssueMs = 0;
    DWORD slowSinceMs = 0;
    int issueCount = 0;
};
static VehEscapeSlot g_vehEscapes[MAX_TRACKS];

static VehEscapeSlot* FindOrCreateVehEscape(const EntityRef& veh, DWORD nowMs) {
    VehEscapeSlot* freeSlot = nullptr;
    for (int i = 0; i < MAX_TRACKS; ++i) {
        if (g_vehEscapes[i].active && g_vehEscapes[i].veh == veh) return &g_vehEscapes[i];
        if (!g_vehEscapes[i].active && !freeSlot) freeSlot = &g_vehEscapes[i];
    }
    if (!freeSlot) {
        // Evict oldest slot if saturated.
        freeSlot = &g_vehEscapes[0];
        for (int i = 1; i < MAX_TRACKS; ++i) {
            if (g_vehEscapes[i].lastSeenMs < freeSlot->lastSeenMs) freeSlot = &g_vehEscapes[i];
        }
    }
    *freeSlot = VehEscapeSlot{};
    freeSlot->active = true;
    freeSlot->veh = veh;
    freeSlot->lastSeenMs = nowMs;
    return freeSlot;
}
static void ClearAllVehEscapes() {
    for (int i = 0; i < MAX_TRACKS; ++i) g_vehEscapes[i] = VehEscapeSlot{};
}
static const CopSnap* FindNearestCop(const CopSnap* cops, int copCount, const Vec3& fromPos, float maxRangeSq, float& outDist) {
    const CopSnap* best = nullptr;
    float bestDistSq = maxRangeSq;
    for (int i = 0; i < copCount; ++i) {
        const float dx = cops[i].pos.x - fromPos.x;
        const float dy = cops[i].pos.y - fromPos.y;
        const float dz = cops[i].pos.z - fromPos.z;
        const float d2 = dx * dx + dy * dy + dz * dz;
        if (d2 <= bestDistSq) {
            bestDistSq = d2;
            best = &cops[i];
        }
    }
    outDist = best ? std::sqrt(bestDistSq) : -1.0f;
    return best;
}

static Track* FindTrackBySlot(uint32_t rawSlot) {
    for (int i = 0; i < MAX_TRACKS; ++i) if (g_tracks[i].active && g_tracks[i].rawSlot == rawSlot) return &g_tracks[i];
    return nullptr;
}
static Track* FindFreeTrack() {
    for (int i = 0; i < MAX_TRACKS; ++i) if (!g_tracks[i].active) return &g_tracks[i];
    return nullptr;
}
static void CleanupTrack(Track& t, DWORD nowMs, const char* reason, bool clearWanted = false) {
    if (!t.active) return;
    DWORD elapsed = nowMs - t.startMs;
    if (clearWanted && g_fnClearWanted && t.pedObj != 0 && DoesEntityExist(t.ref)) {
        g_fnClearWanted(reinterpret_cast<void*>(t.pedObj));
        LogMsg("[CLEAR] slotraw=0x%X cleared wanted/incident on track end (reason=%s)", t.rawSlot, reason);
    }
    LogMsg("[PURSUIT] END slotraw=0x%X ref=0x%llX elapsed=%lums dispatches=%d reason=%s",
           t.rawSlot, static_cast<unsigned long long>(t.ref.lo), static_cast<unsigned long>(elapsed), t.dispatchCount, reason);
    t = Track{};
}
static uint64_t g_rngState = 0;
static DWORD RollNextDispatchIntervalMs() {
    if (g_rngState == 0) {
        g_rngState = GetTickCount64() ^ (static_cast<uint64_t>(GetCurrentProcessId()) << 16) ^ 0x9E3779B97F4A7C15ULL;
    }
    uint64_t x = g_rngState;
    x ^= x >> 12; x ^= x << 25; x ^= x >> 27;
    g_rngState = x;
    uint64_t r = x * 0x2545F4914F6CDD1DULL;
    const DWORD minMs = static_cast<DWORD>(g_cfg.dispatchIntervalMinSec) * 1000u;
    const DWORD maxMs = static_cast<DWORD>(g_cfg.dispatchIntervalMaxSec) * 1000u;
    if (maxMs <= minMs) return minMs;
    const DWORD span = maxMs - minMs + 1u;
    return minMs + static_cast<DWORD>(r % span);
}
static bool g_autoDispatchGatePatched[kAutoDispatchGateCount] = {};
static uint8_t g_origAutoDispatchGateBytes[kAutoDispatchGateCount][5] = {};
static int g_autoDispatchPatchedCount = 0;

static std::atomic<bool>     g_missionSuspended{false};
static std::atomic<int>      g_recruitHookActive{0};
static std::atomic<uint32_t> g_statIdleCopUnlocked{0};
static std::atomic<uint32_t> g_statStaleOrderReassigned{0};
static std::atomic<uint32_t> g_statPresetIncProtected{0};
static std::atomic<uint32_t> g_statPop7CopUnlocked{0};

static void*   g_recruitStubPage = nullptr;
static bool    g_idleCopGatePatched = false;
static uint8_t g_origIdleCopGateBytes[5] = {};
static bool    g_staleOrdGatePatched = false;
static uint8_t g_origStaleOrdGateBytes[5] = {};
static bool    g_pop7PatrolGatePatched = false;
static uint8_t g_origPop7PatrolGateBytes[5] = {};
alignas(16) static uint8_t g_pop7AllowLawDummy[0xB0] = {};

// Atomic 5-byte E8 callsite patcher: when opcode 0xE8 is unchanged and callAddr+1..callAddr+4
// stay within one 64-byte cache line, LOCK XCHG swaps rel32 atomically with zero instruction tearing.
static bool WriteCallsite5Atomic(const char* name, uintptr_t callAddr, const uint8_t bytes5[5]) {
    const uint8_t curOp = *reinterpret_cast<const uint8_t*>(callAddr);
    if (curOp != 0xE8 || bytes5[0] != 0xE8) {
        LogMsg("[PATCH] %s unexpected opcode 0x%02X at 0x%llX", name, curOp, (unsigned long long)callAddr);
        return false;
    }
    if ((((callAddr + 1u) ^ (callAddr + 4u)) & ~static_cast<uintptr_t>(63u)) != 0u) {
        LogMsg("[PATCH] %s rel32 crosses 64B cache line at 0x%llX — refusing non-atomic write", name, (unsigned long long)callAddr);
        return false;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(reinterpret_cast<LPVOID>(callAddr + 1u), 4u, PAGE_EXECUTE_READWRITE, &oldProt)) {
        LogMsg("[PATCH] %s VirtualProtect failed at 0x%llX (err=%lu)", name, (unsigned long long)(callAddr + 1u), GetLastError());
        return false;
    }
    LONG newRel32 = 0;
    std::memcpy(&newRel32, bytes5 + 1, sizeof(newRel32));
    InterlockedExchange(reinterpret_cast<volatile LONG*>(callAddr + 1u), newRel32);
    DWORD dummy = 0;
    VirtualProtect(reinterpret_cast<LPVOID>(callAddr + 1u), 4u, oldProt, &dummy);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<LPCVOID>(callAddr), 5);
    return true;
}

static void* AllocNearExecutablePage(uintptr_t centerAddr) {
    const uintptr_t gran = 0x10000ULL;
    const uintptr_t maxSpan = 0x60000000ULL; // ±1.5 GB keeps all game .text callsites in rel32 range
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

// Engine-thread hook for Gate 5 (0x00B2F4D0 inside SUB_B2F490):
// NEVER uses FastMem (unsynchronized static cache) or stdio; uses direct reads on engine-validated pointers only.
static bool Hook_CheckDispatchType_B2F4D0(void* copObj, uint32_t t940) {
    g_recruitHookActive.fetch_add(1, std::memory_order_acq_rel);
    bool blocked = g_fnOrigCheckDispType ? g_fnOrigCheckDispType(copObj, t940) : false;
    if (blocked &&
        g_cfg.freeroamIdleCopRecruit &&
        !g_missionSuspended.load(std::memory_order_acquire) &&
        (t940 == 3u || t940 == 4u) &&
        copObj != nullptr) {
        const uintptr_t copAddr = reinterpret_cast<uintptr_t>(copObj);
        const uint32_t e8 = *reinterpret_cast<const uint32_t*>(copAddr + 0xE8);
        const uint32_t popType = (e8 >> 18) & 0xFu;
        // Allow ambient/patrol/dispatch population (1..5), plus popType==7 when filter_pop7_peds=0; never touch permanent (6).
        if ((popType >= 1u && popType <= 5u) || (!g_cfg.filterPop7Peds && popType == 7u)) {
            const uint32_t copRaw = *reinterpret_cast<const uint32_t*>(copAddr + 0x9C);
            void* loc = (copRaw != 0 && g_fnGetLawOrder) ? g_fnGetLawOrder(copRaw) : nullptr;
            bool isIdle = (loc == nullptr);
            if (loc != nullptr) {
                const uint8_t queued = *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(loc) + 0x30);
                const uint32_t ordId = *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(loc) + 0x14);
                void* curOrd = (ordId != 0 && g_fnGetCOrder) ? g_fnGetCOrder(ordId) : nullptr;
                isIdle = (queued == 0u && curOrd == nullptr);
            }
            if (isIdle) {
                // Returning false skips 0x140B2F52A (cmp edi, 3) and falls into 0x140B2F4D9,
                // where the engine STILL enforces popType (1..5) and c820 (world-event/script lock) checks.
                blocked = false;
                g_statIdleCopUnlocked.fetch_add(1, std::memory_order_relaxed);
            }
        }
    }
    g_recruitHookActive.fetch_sub(1, std::memory_order_acq_rel);
    return blocked;
}

// Engine-thread hook for Gate 6 (0x053225CB inside CanRecruitPedToIncident):
// Allows freeroam cops stuck on ended/unwanted/searching/distant COrders to switch to a closer active incident.
// Returning true still flows through 0x145322561 -> 0x1405E1040 -> SUB_B2F490 (popType 1..5 + c820 guards).
static bool Hook_CanReassignFromOldInc(void* newInc, uint32_t copRaw, uint32_t oldIncId) {
    g_recruitHookActive.fetch_add(1, std::memory_order_acq_rel);
    bool allow = g_fnOrigCanReassign ? g_fnOrigCanReassign(newInc, copRaw, oldIncId) : false;

    void* oldInc = nullptr;
    uint32_t oldType = 0u;
    uint32_t oldSusRaw = 0u;
    void* oldSusObj = nullptr;
    bool oldDeadBit = false;
    void* oldC4A = nullptr;
    int32_t oldWL = 0;

    if (!g_missionSuspended.load(std::memory_order_acquire) &&
        newInc != nullptr &&
        oldIncId != 0u &&
        g_fnGetIncident != nullptr) {
        oldInc = g_fnGetIncident(oldIncId);
        if (oldInc != nullptr && oldInc != newInc) {
            const uintptr_t oldAddr = reinterpret_cast<uintptr_t>(oldInc);
            const uintptr_t newAddr = reinterpret_cast<uintptr_t>(newInc);
            oldType = *reinterpret_cast<const uint32_t*>(oldAddr + 0x2B58);
            const uint32_t newSusRaw = *reinterpret_cast<const uint32_t*>(newAddr + 0x2A78);
            const bool newIsPlayer = (newSusRaw != 0u && g_fnIsLocalPlayer && g_fnIsLocalPlayer(newSusRaw) != 0);
            if (oldType == 1u && !newIsPlayer) {
                oldSusRaw = *reinterpret_cast<const uint32_t*>(oldAddr + 0x2A78);
                bool oldIsPresetOrScripted = (oldSusRaw == 0u);
                if (oldSusRaw != 0u && g_fnResolvePedByRaw != nullptr) {
                    oldSusObj = g_fnResolvePedByRaw(oldSusRaw);
                    if (oldSusObj != nullptr) {
                        oldDeadBit = ((*reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(oldSusObj) + 0x37)) & 1u) != 0;
                        oldC4A = g_fnGetC4A ? g_fnGetC4A(oldSusRaw) : nullptr;
                        if (oldC4A != nullptr) {
                            oldWL = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(oldC4A) + 0x5F2C);
                        } else if (!oldDeadBit) {
                            oldIsPresetOrScripted = true;
                        }
                    }
                }
                if (oldIsPresetOrScripted) {
                    g_statPresetIncProtected.fetch_add(1, std::memory_order_relaxed);
                    g_recruitHookActive.fetch_sub(1, std::memory_order_acq_rel);
                    return false;
                }
                if (allow && oldSusRaw != 0u && oldSusObj != nullptr && !oldDeadBit && oldC4A != nullptr && oldWL > 0) {
                    // Prevent native zero-hysteresis ping-pong between two live NPC LAW incidents;
                    // fall through to Rule B/C/D below which enforce strict distance hysteresis.
                    allow = false;
                }
            }
        }
    }

    if (!allow &&
        g_cfg.freeroamStaleOrderReassign &&
        !g_missionSuspended.load(std::memory_order_acquire) &&
        newInc != nullptr &&
        copRaw != 0 &&
        g_fnGetIncident != nullptr &&
        g_fnResolvePedByRaw != nullptr) {
        void* copObj = g_fnResolvePedByRaw(copRaw);
        if (copObj != nullptr) {
            const uintptr_t copAddr = reinterpret_cast<uintptr_t>(copObj);
            const uint32_t e8 = *reinterpret_cast<const uint32_t*>(copAddr + 0xE8);
            const uint32_t popType = (e8 >> 18) & 0xFu;
            // Allow ambient/patrol/dispatch (1..5), plus popType==7 when filter_pop7_peds=0; never touch permanent (6).
            if ((popType >= 1u && popType <= 5u) || (!g_cfg.filterPop7Peds && popType == 7u)) {
                if (oldInc == nullptr) {
                    oldInc = g_fnGetIncident(oldIncId);
                }
                if (oldInc == nullptr) {
                    // Orphaned/non-incident order: let SUB_B2F490 decide (enforces popType + c820 + patrol preemptability).
                    allow = true;
                } else if (oldInc != newInc) {
                    const uintptr_t oldAddr = reinterpret_cast<uintptr_t>(oldInc);
                    const uintptr_t newAddr = reinterpret_cast<uintptr_t>(newInc);
                    if (oldType == 0u) {
                        oldType = *reinterpret_cast<const uint32_t*>(oldAddr + 0x2B58);
                    }
                    if (oldType == 1u) { // LAW incident only
                        if (oldSusRaw == 0u) {
                            oldSusRaw = *reinterpret_cast<const uint32_t*>(oldAddr + 0x2A78);
                        }
                        if (oldSusRaw != 0u && oldSusObj == nullptr) {
                            oldSusObj = g_fnResolvePedByRaw(oldSusRaw);
                            if (oldSusObj != nullptr) {
                                oldDeadBit = ((*reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(oldSusObj) + 0x37)) & 1u) != 0;
                                oldC4A = g_fnGetC4A ? g_fnGetC4A(oldSusRaw) : nullptr;
                                if (oldC4A != nullptr) {
                                    oldWL = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(oldC4A) + 0x5F2C);
                                }
                            }
                        }
                        const bool oldIsStaleSuspect = (oldSusRaw != 0u) &&
                            (oldSusObj == nullptr || oldDeadBit || (oldC4A != nullptr && oldWL <= 0));
                        if (oldIsStaleSuspect) {
                            // Rule A: old incident's suspect is dead, gone, arrested, or no longer wanted -> stale COrder!
                            allow = true;
                        } else if (oldSusRaw != 0u && g_fnLocalToWorld != nullptr) {
                            const float* oldPos = reinterpret_cast<const float*>(oldAddr + 0x2AD0);
                            const float* newPos = reinterpret_cast<const float*>(newAddr + 0x2AD0);
                            if ((oldPos[0] * oldPos[0] + oldPos[1] * oldPos[1]) > 1.0f) {
                                alignas(16) float localPos[4] = {};
                                alignas(16) float copWorld[4] = {};
                                std::memcpy(localPos, reinterpret_cast<const void*>(copAddr + 0x70), sizeof(localPos));
                                g_fnLocalToWorld(localPos, copWorld);

                                const float odx = oldPos[0] - copWorld[0];
                                const float ody = oldPos[1] - copWorld[1];
                                const float odz = oldPos[2] - copWorld[2];
                                const float ndx = newPos[0] - copWorld[0];
                                const float ndy = newPos[1] - copWorld[1];
                                const float ndz = newPos[2] - copWorld[2];
                                const float distOld = std::sqrt(odx * odx + ody * ody + odz * odz);
                                const float distNew = std::sqrt(ndx * ndx + ndy * ndy + ndz * ndz);
                                if (std::isfinite(distOld) && std::isfinite(distNew)) {
                                    const bool oldSearching = ((*reinterpret_cast<const uint8_t*>(oldAddr + 0xB26E)) & 1u) != 0;
                                    const bool oldIsPlayer = (g_fnIsLocalPlayer && g_fnIsLocalPlayer(oldSusRaw) != 0);
                                    // Never pull cops off an active close-range player chase.
                                    if (!(oldIsPlayer && !oldSearching && distOld <= 85.0f)) {
                                        if (oldSearching && distNew <= 70.0f && (distNew + 20.0f) < distOld) {
                                            // Rule B: old incident is in unspotted search mode and new incident is significantly closer.
                                            allow = true;
                                        } else if (distOld >= 75.0f && distNew <= 60.0f && (distNew + 25.0f) < distOld) {
                                            // Rule C: old incident has moved far away while new incident is right next to this cop.
                                            allow = true;
                                        } else if (distNew <= 45.0f && (distNew + 15.0f) < distOld &&
                                                   g_fnGetPercComp && g_fnGetPercEntry) {
                                            // Rule D: cop has direct LOS awareness of the closer new suspect (even before full 0x40 match).
                                            const uint32_t newSusRaw = *reinterpret_cast<const uint32_t*>(newAddr + 0x2A78);
                                            void* newSusObj = (newSusRaw != 0) ? g_fnResolvePedByRaw(newSusRaw) : nullptr;
                                            void* perc = g_fnGetPercComp(copRaw);
                                            void* entry = (perc && newSusObj) ? g_fnGetPercEntry(perc, newSusObj) : nullptr;
                                            if (entry) {
                                                const uint8_t fl215 = *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(entry) + 0x215);
                                                const int32_t los208 = *reinterpret_cast<const int32_t*>(reinterpret_cast<uintptr_t>(entry) + 0x208);
                                                if ((fl215 & 0x02u) != 0 && los208 < 3) {
                                                    allow = true;
                                                }
                                            }
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
        if (allow) {
            g_statStaleOrderReassigned.fetch_add(1, std::memory_order_relaxed);
        }
    }
    g_recruitHookActive.fetch_sub(1, std::memory_order_acq_rel);
    return allow;
}

// Engine-thread hook for Gate 7 (0x00B2F5D3 inside SUB_B2F490):
// When filter_pop7_peds=0, lets freeroam popType==7 patrol cops bypass the l22/lAE check at 0x140B2F5E1
// without mutating CLawComp; caller immediately flows to 0x140B2F4F8 where c820 is still enforced.
static void* Hook_Pop7LawGate_B2F5D3(uint32_t copRaw) {
    g_recruitHookActive.fetch_add(1, std::memory_order_acq_rel);
    void* lc = g_fnOrigGetLawCompB2 ? g_fnOrigGetLawCompB2(copRaw) : nullptr;
    if (lc != nullptr &&
        !g_cfg.filterPop7Peds &&
        !g_missionSuspended.load(std::memory_order_acquire) &&
        copRaw != 0 &&
        g_fnResolvePedByRaw != nullptr) {
        const uint8_t b22 = *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(lc) + 0x22);
        const uint8_t bAE = *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(lc) + 0xAE);
        if (((b22 | bAE) & 0x04u) == 0u) {
            void* copObj = g_fnResolvePedByRaw(copRaw);
            if (copObj != nullptr &&
                entity_script_guard::GetPopTypeDirect(reinterpret_cast<uintptr_t>(copObj)) == 7u) {
                g_statPop7CopUnlocked.fetch_add(1, std::memory_order_relaxed);
                lc = g_pop7AllowLawDummy;
            }
        }
    }
    g_recruitHookActive.fetch_sub(1, std::memory_order_acq_rel);
    return lc;
}

static bool EnsureRecruitHookStubs(uintptr_t& outStubIdle, uintptr_t& outStubReassign, uintptr_t& outStubPop7) {
    outStubIdle = 0;
    outStubReassign = 0;
    outStubPop7 = 0;
    if (!g_gameBase) return false;
    g_pop7AllowLawDummy[0x22] = 0x04u;
    if (!g_recruitStubPage) {
        void* page = AllocNearExecutablePage(g_gameBase + 0x02800000ULL);
        if (!page) {
            LogMsg("[PATCH] Failed to allocate near executable stub page for freeroam recruit hooks");
            return false;
        }
        uint8_t* code = static_cast<uint8_t*>(page);
        auto writeJmpStub = [](uint8_t* dst, uintptr_t targetFn) {
            dst[0] = 0xFF;
            dst[1] = 0x25;
            std::memset(dst + 2, 0, 4);
            const uint64_t addr64 = static_cast<uint64_t>(targetFn);
            std::memcpy(dst + 6, &addr64, sizeof(addr64));
        };
        writeJmpStub(code + 0x00, reinterpret_cast<uintptr_t>(&Hook_CheckDispatchType_B2F4D0));
        writeJmpStub(code + 0x20, reinterpret_cast<uintptr_t>(&Hook_CanReassignFromOldInc));
        writeJmpStub(code + 0x40, reinterpret_cast<uintptr_t>(&Hook_Pop7LawGate_B2F5D3));
        FlushInstructionCache(GetCurrentProcess(), page, 0x60);
        g_recruitStubPage = page;
        LogMsg("[PATCH] Allocated near recruit stub page at 0x%llX (idle=+0x00, reassign=+0x20, pop7=+0x40)",
               (unsigned long long)reinterpret_cast<uintptr_t>(page));
    }
    const uintptr_t base = reinterpret_cast<uintptr_t>(g_recruitStubPage);
    outStubIdle = base + 0x00;
    outStubReassign = base + 0x20;
    outStubPop7 = base + 0x40;
    return true;
}

static void FreeRecruitHookStubs() {
    if (!g_recruitStubPage) return;
    for (int i = 0; i < 200 && g_recruitHookActive.load(std::memory_order_acquire) > 0; ++i) {
        Sleep(1);
    }
    if (g_recruitHookActive.load(std::memory_order_acquire) == 0) {
        VirtualFree(g_recruitStubPage, 0, MEM_RELEASE);
        g_recruitStubPage = nullptr;
    }
}

static bool InstallSingleCallRedirect(const char* name, uintptr_t ctxRva, uintptr_t callRva,
                                      const uint8_t* expectedCtx, size_t expectedLen,
                                      uintptr_t targetAddr, bool& installedFlag, uint8_t origBytes[5]) {
    if (installedFlag) return true;
    if (!g_gameBase || !targetAddr) return false;
    const uintptr_t ctxAddr  = g_gameBase + ctxRva;
    const uintptr_t callAddr = g_gameBase + callRva;
    if (std::memcmp(reinterpret_cast<const void*>(ctxAddr), expectedCtx, expectedLen) != 0) {
        LogMsg("[PATCH] %s context mismatch at 0x%08X — skipped", name, static_cast<unsigned>(ctxRva));
        return false;
    }
    const int64_t delta = static_cast<int64_t>(targetAddr) - static_cast<int64_t>(callAddr + 5);
    if (delta < INT32_MIN || delta > INT32_MAX) {
        LogMsg("[PATCH] %s rel32 out of range — skipped", name);
        return false;
    }
    std::memcpy(origBytes, reinterpret_cast<const void*>(callAddr), 5);
    uint8_t patch[5] = { 0xE8, 0, 0, 0, 0 };
    const int32_t rel32 = static_cast<int32_t>(delta);
    std::memcpy(patch + 1, &rel32, 4);
    if (!WriteCallsite5Atomic(name, callAddr, patch)) {
        return false;
    }
    installedFlag = true;
    LogMsg("[PATCH] %s at 0x%08X redirected -> 0x%llX (rel=0x%08X)",
           name, static_cast<unsigned>(callRva), (unsigned long long)targetAddr, static_cast<unsigned>(rel32));
    return true;
}

static void RestoreSingleCallRedirect(const char* name, uintptr_t callRva, bool& installedFlag, const uint8_t origBytes[5]) {
    if (!installedFlag || !g_gameBase) return;
    const uintptr_t callAddr = g_gameBase + callRva;
    if (!WriteCallsite5Atomic(name, callAddr, origBytes)) {
        LogMsg("[PATCH] FAILED to restore %s at 0x%08X — keeping installed state for retry", name, static_cast<unsigned>(callRva));
        return;
    }
    installedFlag = false;
    LogMsg("[PATCH] Restored %s at 0x%08X", name, static_cast<unsigned>(callRva));
}

static bool AnyEnginePatchInstalled() {
    for (size_t i = 0; i < kAutoDispatchGateCount; ++i) {
        if (g_autoDispatchGatePatched[i]) return true;
    }
    return g_idleCopGatePatched || g_staleOrdGatePatched || g_pop7PatrolGatePatched;
}

static bool InstallNativeAutoDispatchPatch() {
    if (!g_gameBase) return false;
    int count = 0;
    if (g_cfg.nativeAutoDispatchPatch) {
        for (size_t i = 0; i < kAutoDispatchGateCount; ++i) {
            const auto& g = kAutoDispatchGates[i];
            if (InstallSingleCallRedirect(g.name, g.contextRva, g.callsiteRva,
                                          g.expectedContext, g.expectedLen,
                                          g_gameBase + RVA_HAS_PED_C4A,
                                          g_autoDispatchGatePatched[i], g_origAutoDispatchGateBytes[i])) {
                ++count;
            }
        }
    }
    g_autoDispatchPatchedCount = count;

    if (g_cfg.freeroamIdleCopRecruit || g_cfg.freeroamStaleOrderReassign || !g_cfg.filterPop7Peds) {
        uintptr_t stubIdle = 0, stubReassign = 0, stubPop7 = 0;
        if (EnsureRecruitHookStubs(stubIdle, stubReassign, stubPop7)) {
            if (g_cfg.freeroamIdleCopRecruit) {
                InstallSingleCallRedirect("IdleDispatchedCopRecruit",
                                          RVA_CTX_IDLE_COP_RECRUIT, RVA_CALL_IDLE_COP_RECRUIT,
                                          EXPECTED_GATE5_IDLE_COP_RECRUIT, sizeof(EXPECTED_GATE5_IDLE_COP_RECRUIT),
                                          stubIdle, g_idleCopGatePatched, g_origIdleCopGateBytes);
            }
            if (g_cfg.freeroamStaleOrderReassign) {
                InstallSingleCallRedirect("StaleOrderReassign",
                                          RVA_CTX_STALE_ORD_REASSIGN, RVA_CALL_STALE_ORD_REASSIGN,
                                          EXPECTED_GATE6_STALE_ORD_REASSIGN, sizeof(EXPECTED_GATE6_STALE_ORD_REASSIGN),
                                          stubReassign, g_staleOrdGatePatched, g_origStaleOrdGateBytes);
            }
            if (!g_cfg.filterPop7Peds) {
                InstallSingleCallRedirect("Pop7PatrolRecruit",
                                          RVA_CTX_POP7_PATROL_RECRUIT, RVA_CALL_POP7_PATROL_RECRUIT,
                                          EXPECTED_GATE7_POP7_PATROL_RECRUIT, sizeof(EXPECTED_GATE7_POP7_PATROL_RECRUIT),
                                          stubPop7, g_pop7PatrolGatePatched, g_origPop7PatrolGateBytes);
            }
        }
    }
    return (count > 0) || g_idleCopGatePatched || g_staleOrdGatePatched || g_pop7PatrolGatePatched;
}

static void RestoreNativeAutoDispatchPatch() {
    if (!g_gameBase) return;
    RestoreSingleCallRedirect("Pop7PatrolRecruit", RVA_CALL_POP7_PATROL_RECRUIT, g_pop7PatrolGatePatched, g_origPop7PatrolGateBytes);
    RestoreSingleCallRedirect("StaleOrderReassign", RVA_CALL_STALE_ORD_REASSIGN, g_staleOrdGatePatched, g_origStaleOrdGateBytes);
    RestoreSingleCallRedirect("IdleDispatchedCopRecruit", RVA_CALL_IDLE_COP_RECRUIT, g_idleCopGatePatched, g_origIdleCopGateBytes);
    int remaining = 0;
    for (size_t i = 0; i < kAutoDispatchGateCount; ++i) {
        const auto& g = kAutoDispatchGates[i];
        RestoreSingleCallRedirect(g.name, g.callsiteRva, g_autoDispatchGatePatched[i], g_origAutoDispatchGateBytes[i]);
        if (g_autoDispatchGatePatched[i]) ++remaining;
    }
    g_autoDispatchPatchedCount = remaining;
}

static bool DispatchToSuspect(Track& t, DWORD nowMs, const char* reason) {
    if (!g_cfg.manualDispatchEnabled) return false;
    if (g_cfg.maxDispatchRequests > 0 && t.dispatchCount >= g_cfg.maxDispatchRequests) return false;
    Vec3 pos = Native_GetEntityCoords(t.ref);
    if (!std::isfinite(pos.x) || !std::isfinite(pos.y) || !std::isfinite(pos.z)) return false;
    ++t.dispatchCount;
    t.lastDispatchMs = nowMs;
    t.nextDispatchIntervalMs = RollNextDispatchIntervalMs();
    int inc = Native_CreateLawDispatchResponseForCoords(t.ref, pos);
    const char* anchor = "npc";
    if (inc >= 0) {
        LogMsg("[DISPATCH] request#%d incId=%d anchor=%s pos=(%.1f,%.1f,%.1f) reason=%s elapsed=%lums nextIn=%.1fs",
               t.dispatchCount, inc, anchor, pos.x, pos.y, pos.z, reason,
               static_cast<unsigned long>(nowMs - t.startMs),
               static_cast<double>(t.nextDispatchIntervalMs) / 1000.0);
        return true;
    }
    LogMsg("[DISPATCH] request#%d FAILED incId=%d pos=(%.1f,%.1f,%.1f) reason=%s nextIn=%.1fs",
           t.dispatchCount, inc, pos.x, pos.y, pos.z, reason,
           static_cast<double>(t.nextDispatchIntervalMs) / 1000.0);
    return false;
}
static bool RaiseSuspectStars(Track& t, int target, DWORD nowMs, const char* reason) {
    int wlBefore = GetPedWantedLevel(t.ref);
    if (wlBefore >= target) return true;
    t.lastRaiseAttemptMs = nowMs;
    ++t.raiseAttemptsForTier;
    const bool wantLog = g_cfg.debugLog && g_logFile;
    int scBefore = wantLog ? GetPedWantedScore(t.ref) : 0;
    bool c4aOk = EnsureNpcLawComponents(t.pedObj, t.rawSlot);
    void* c4a = (c4aOk && g_fnGetC4A) ? g_fnGetC4A(t.rawSlot) : nullptr;
    SetCanLawArrest(t.ref, target <= 2);
    bool reportOk = false; int delta = 0; const char* method = "none";
    if (c4a) {
        auto api = MakeReportApi();
        reportOk = npc_wanted_report::SubmitBlueCircleReportWithNpcDesc(api, reinterpret_cast<void*>(t.pedObj), c4a,
               target, g_cfg.attachDescription, &delta);
        method = "CCrimeReport";
    }
    int wlAfter = GetPedWantedLevel(t.ref);
    if (wlAfter < target && g_fnRaiseWanted) {
        g_fnRaiseWanted(reinterpret_cast<void*>(t.pedObj), target, 1, 1, g_cfg.attachDescription ? 1 : 0);
        method = reportOk ? "CCrimeReport+RaiseWanted" : "RaiseWanted";
        reportOk = true;
        wlAfter = GetPedWantedLevel(t.ref);
    }
    const bool ok = (wlAfter >= target);
    if (wantLog) {
        int scAfter = GetPedWantedScore(t.ref);
        LogMsg("[STAR] slotraw=0x%X target=%d wanted=%d->%d score=%d->%d method=%s ok=%d delta=%d reason=%s elapsed=%lums",
               t.rawSlot, target, wlBefore, wlAfter, scBefore, scAfter, method, ok ? 1 : 0, delta, reason,
               static_cast<unsigned long>(nowMs - t.startMs));
    }
    return ok;
}

// Smooth non-waypoint CTaskVehicleFlee (TASK_VEHICLE_MISSION_PED_TARGET, missionType=8).
static bool MaintainVehicleEscape(Track& t, const EntityRef& ref, DWORD nowMs, const CopSnap* cops, int copCount) {
    if (!g_cfg.escapeTaskEnabled) return false;
    if (!IsPedInAnyVehicle(ref, false)) return false;
    const EntityRef veh = GetVehiclePedIsIn(ref, false);
    if (!veh.Valid()) return false;
    const EntityRef driver = GetPedInVehicleSeat(veh, -1);
    const bool targetIsDriver = driver.Valid() && driver == ref;
    const bool otherDriver = driver.Valid() && !targetIsDriver;
    if (!driver.Valid() || IsPedDeadOrDying(driver) || IsPedAPlayer(driver) || (otherDriver && IsPedACopFast(0, driver))) {
        if (g_cfg.debugLog && g_logFile && (nowMs - t.lastEscapeLogMs) >= 5000u) {
            t.lastEscapeLogMs = nowMs;
            LogMsg("[ESCAPE] skipped: driver unavailable/player/cop targetSlot=0x%X driver=0x%llX veh=0x%llX vSpeed=%.1f",
                   t.rawSlot, static_cast<unsigned long long>(driver.lo), static_cast<unsigned long long>(veh.lo), GetEntitySpeed(veh));
        }
        return false;
    }
    VehEscapeSlot* vs = FindOrCreateVehEscape(veh, nowMs);
    vs->lastSeenMs = nowMs;
    if (vs->issueCount > 0 && vs->lastTickMs == nowMs && (driver == vs->driver)) {
        return true;
    }
    vs->lastTickMs = nowMs;

    const float vSpeed = GetEntitySpeed(veh);
    if (vSpeed < g_cfg.fleeSpeedMin) {
        if (vs->slowSinceMs == 0) vs->slowSinceMs = nowMs;
    } else {
        vs->slowSinceMs = 0;
    }
    const int activeMission = GetActiveVehicleMissionType(veh);
    const bool driverChanged = !(driver == vs->driver);
    const DWORD sinceIssue = (vs->issueCount > 0) ? (nowMs - vs->lastIssueMs) : 0xFFFFFFFFu;
    const Vec3 vehPos = Native_GetEntityCoords(veh);
    float nearCopDist = -1.0f;
    const CopSnap* nearCop = FindNearestCop(cops, copCount, vehPos, 250.0f * 250.0f, nearCopDist);

    const char* why = nullptr;
    if (vs->issueCount == 0 || driverChanged) {
        why = "initial";
    } else if (activeMission != VEHICLE_MISSION_FLEE && sinceIssue >= 1500u) {
        why = "mission_lost";
    } else if (vs->targetCopSlot == 0 && nearCop != nullptr && sinceIssue >= 3000u) {
        why = "cop_acquired";
    } else if (g_cfg.escapeReissueMs > 0 && vs->slowSinceMs != 0) {
        const DWORD minStallMs = (static_cast<DWORD>(g_cfg.escapeReissueMs) < 6000u)
                                     ? 6000u
                                     : static_cast<DWORD>(g_cfg.escapeReissueMs);
        if ((nowMs - vs->slowSinceMs) >= minStallMs && sinceIssue >= 6000u) {
            why = "slow_reissue";
        }
    }
    if (!why) return true;

    EntityRef fleeTarget{};
    const char* fleeTargetKind = "none";
    if (nearCop && nearCop->ref.Valid()) {
        fleeTarget = nearCop->ref;
        fleeTargetKind = "cop";
    } else {
        fleeTarget = CallEntity0(N_PLAYER_PED_ID);
        fleeTargetKind = "player";
    }
    if (!fleeTarget.Valid()) return false;

    const float wantSpeed = (g_cfg.escapeSpeed > 0.0f) ? g_cfg.escapeSpeed : DEFAULT_ESCAPE_SPEED_MPS;
    SetDriverAggressiveness(driver, ESCAPE_DRIVER_AGGRESSIVENESS);
    SetDriverAbility(driver, 1.0f);
    SetPedCombatAttribute(driver, COMBAT_ATTR_FLEE_WHILST_IN_VEHICLE, true);
    TaskVehicleFleePedTarget(driver, veh, fleeTarget, wantSpeed, DRIVING_STYLE_ESCAPE_SMOOTH);

    ++vs->issueCount;
    vs->driver = driver;
    vs->targetCopSlot = (nearCop && nearCop->ref.Valid()) ? nearCop->rawSlot : 0;
    vs->lastIssueMs = nowMs;
    vs->slowSinceMs = 0;
    t.lastEscapeLogMs = nowMs;
    if (g_cfg.debugLog && g_logFile) {
        char wantBuf[32];
        if (g_cfg.escapeSpeed > 0.0f) snprintf(wantBuf, sizeof(wantBuf), "%.1f", g_cfg.escapeSpeed);
        else snprintf(wantBuf, sizeof(wantBuf), "%.1f(default)", DEFAULT_ESCAPE_SPEED_MPS);
        const int missionAfter = GetActiveVehicleMissionType(veh);
        LogMsg("[ESCAPE] task=%s mode=smooth_flee(target=%s) targetSlot=0x%X seat=%s driver=0x%llX veh=0x%llX copSlot=0x%X copDist=%.1f mission=%d->%d vSpeed=%.1f wantSpeed=%s style=0x%X count=%d elapsed=%lums",
               why, fleeTargetKind, t.rawSlot, targetIsDriver ? "driver" : "other_driver",
               static_cast<unsigned long long>(driver.lo), static_cast<unsigned long long>(veh.lo),
               vs->targetCopSlot, nearCopDist, activeMission, missionAfter,
               vSpeed, wantBuf, DRIVING_STYLE_ESCAPE_SMOOTH, vs->issueCount,
               static_cast<unsigned long>(nowMs - t.startMs));
    }
    return true;
}

static void TickPursuit(DWORD nowMs, uint64_t now64) {
    static DWORD s_lastNoDriverSkipLogMs = 0;
    PoolMeta pp{};
    if (!ReadPoolMeta(RVA_PED_POOL, pp)) return;
    EntityRef playerPed = CallEntity0(N_PLAYER_PED_ID);
    EntityRef secondaryPed = CallEntity0(N_SECONDARY_PLAYER_PED);
    const Vec3 playerPos = playerPed.Valid() ? Native_GetEntityCoords(playerPed) : Vec3{};
    uintptr_t playerObj = 0, secondaryObj = 0;
    uint32_t secondaryRaw = 0;
    if (g_fnResolve) {
        if (playerPed.Valid()) {
            EntityRef pr = playerPed;
            playerObj = g_fnResolve(&pr);
        }
        if (secondaryPed.Valid()) {
            EntityRef sr = secondaryPed;
            secondaryObj = g_fnResolve(&sr);
            if (secondaryObj > 0x10000ULL) SafeReadT(secondaryObj + 0x9C, secondaryRaw);
        }
    }
    const uint32_t playerRelGrp = playerPed.Valid() ? CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, playerPed) : 0u;
    const float armedRadiusSq = g_cfg.armedNoFleeRadius * g_cfg.armedNoFleeRadius;
    uint32_t limit = pp.count < 1024u ? pp.count : 1024u;
    CopSnap cops[MAX_COP_SNAPS];
    int copCount = 0;
    bool copsBuilt = false;
    auto ensureCops = [&]() {
        if (copsBuilt) return;
        copsBuilt = true;
        if ((!g_cfg.escapeTaskEnabled && !g_cfg.armedNoFleeWanted) || !g_fnBuildRef) return;
        for (uint32_t ci = 0; ci < limit && copCount < MAX_COP_SNAPS; ++ci) {
            if (pp.flags > 0x10000ULL && pp.mask != 0) {
                uint32_t fl = 0; if (!SafeReadT(pp.flags + static_cast<uintptr_t>(ci) * 4, fl)) continue;
                if ((fl & pp.mask) != pp.mask) continue;
            }
            uintptr_t pedObj = pp.base + static_cast<uintptr_t>(ci) * pp.stride;
            uint32_t rawSlot = 0;
            if (!SafeReadT(pedObj + 0x9C, rawSlot) || rawSlot == 0) continue;
            if (entity_script_guard::IsProtectedCopPed(g_gameBase, pedObj, rawSlot, g_cfg.filterPop7Peds)) continue;
            bool preCop = false;
            if (g_fnGetLawComp && g_fnIsPedACop) {
                void* lc = g_fnGetLawComp(rawSlot);
                if (!lc || !g_fnIsPedACop(lc, 0)) continue;
                preCop = true;
            }
            EntityRef ref{};
            g_fnBuildRef(reinterpret_cast<void*>(pedObj), &ref, 2);
            if (!ref.Valid() || !DoesEntityExist(ref)) continue;
            if ((!preCop && !IsPedACopFast(rawSlot, ref)) || IsPedDeadOrDying(ref)) continue;
            Vec3 cpos{};
            if (!ReadEntityWorldPosFast(pedObj, cpos)) {
                cpos = Native_GetEntityCoords(ref);
            }
            if (!std::isfinite(cpos.x) || !std::isfinite(cpos.y) || !std::isfinite(cpos.z)) continue;
            cops[copCount].rawSlot = rawSlot;
            cops[copCount].ref = ref;
            cops[copCount].pos = cpos;
            ++copCount;
        }
    };
    for (uint32_t i = 0; i < limit; ++i) {
        if (pp.flags > 0x10000ULL && pp.mask != 0) {
            uint32_t fl = 0; if (!SafeReadT(pp.flags + static_cast<uintptr_t>(i) * 4, fl)) continue;
            if ((fl & pp.mask) != pp.mask) continue;
        }
        uintptr_t pedObj = pp.base + static_cast<uintptr_t>(i) * pp.stride;
        uint32_t rawSlot = 0;
        if (!SafeReadT(pedObj + 0x9C, rawSlot) || rawSlot == 0) continue;
        if ((playerObj != 0 && pedObj == playerObj) ||
            (secondaryObj != 0 && pedObj == secondaryObj) ||
            (secondaryRaw != 0 && rawSlot == secondaryRaw) ||
            (g_fnIsLocalPlayer && g_fnIsLocalPlayer(rawSlot)) ||
            (g_fnIsPlayerCompanion && g_fnIsPlayerCompanion(rawSlot))) {
            Track* tr = FindTrackBySlot(rawSlot);
            if (tr) CleanupTrack(*tr, nowMs, "player_companion");
            continue;
        }
        if (!IsOwnTestPursuitSlot(rawSlot) && !IsPersistedSuspectSlot(rawSlot) &&
            entity_script_guard::IsBlockedScriptPed(pedObj, g_cfg.filterPop7Peds)) {
            Track* tr = FindTrackBySlot(rawSlot);
            if (tr) CleanupTrack(*tr, nowMs, "script_entity", false);
            continue;
        }
        Track* tr = FindTrackBySlot(rawSlot);
        // Fast ECS C4A pre-filter: untracked peds without a wanted component cannot be wanted.
        if (!tr && g_fnHasC4A && !g_fnHasC4A(rawSlot)) {
            if (!g_cfg.armedNoFleeFreeroam || !playerPed.Valid() || !g_fnBuildRef) continue;
            if (entity_script_guard::IsBlockedScriptPed(pedObj, g_cfg.filterPop7Peds)) {
                ClearArmedSlot(rawSlot);
                continue;
            }
            Vec3 sPos{};
            const bool gotFastPos = ReadEntityWorldPosFast(pedObj, sPos);
            if (gotFastPos) {
                const float dx = sPos.x - playerPos.x;
                const float dy = sPos.y - playerPos.y;
                const float dz = sPos.z - playerPos.z;
                if ((dx * dx + dy * dy + dz * dz) > armedRadiusSq) continue;
            }
            EntityRef ref{};
            g_fnBuildRef(reinterpret_cast<void*>(pedObj), &ref, 2);
            if (!ref.Valid() || ref == playerPed || !DoesEntityExist(ref)) continue;
            if (!gotFastPos) {
                sPos = Native_GetEntityCoords(ref);
                const float dx = sPos.x - playerPos.x;
                const float dy = sPos.y - playerPos.y;
                const float dz = sPos.z - playerPos.z;
                if ((dx * dx + dy * dy + dz * dz) > armedRadiusSq) continue;
            }
            if (!FindArmedSlot(rawSlot) && !Native_IsPedArmed(ref, 7)) continue;
            if (entity_script_guard::IsScriptLockedPed(g_gameBase, rawSlot)) {
                ClearArmedSlot(rawSlot);
                continue;
            }
            if (IsPedAPlayer(ref)) continue;
            if ((secondaryPed.Valid() && ref == secondaryPed) ||
                (playerPed.Valid() && CallBoolEE(N_ARE_BOTH_PEDS_IN_SAME_BUDDY_GROUP, playerPed, ref)) ||
                (playerRelGrp != 0u && CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, ref) == playerRelGrp)) {
                ClearArmedSlot(rawSlot);
                continue;
            }
            if (IsPedDeadOrDying(ref) || IsPedACopFast(rawSlot, ref) || !CallBoolE(N_IS_PED_HUMAN, ref)) {
                ClearArmedSlot(rawSlot);
                continue;
            }
            if (IsPedInAnyVehicle(ref, false) || IsPedCuffed(ref) ||
                ArrestCoord::IsSuspectOwned(rawSlot, now64) ||
                CallBoolE(N_IS_PED_FATALLY_INJURED, ref)) {
                ClearArmedSlot(rawSlot);
                continue;
            }
            if (CallBoolE(N_WAS_PED_KNOCKED_OUT, ref) ||
                CallBoolEI(N_IS_PED_BEING_STUNNED, ref, 0) ||
                CallBoolE(N_IS_PED_RAGDOLL, ref)) {
                continue;
            }
            MaintainArmedNoFlee(rawSlot, ref, false, nowMs, cops, copCount, ensureCops);
            continue;
        }
        EntityRef ref{};
        if (!g_fnBuildRef) continue;
        g_fnBuildRef(reinterpret_cast<void*>(pedObj), &ref, 2);
        if (!ref.Valid() || (playerPed.Valid() && ref == playerPed)) continue;
        if (tr && tr->ref != ref) { CleanupTrack(*tr, nowMs, "slot_reused"); tr = nullptr; }
        if (!DoesEntityExist(ref)) {
            if (tr) CleanupTrack(*tr, nowMs, "entity_gone");
            if (PersistedSuspect* ps = FindPersistedBySlot(rawSlot)) ReleasePersistedSlot(*ps, "entity_gone", true);
            ClearArmedSlot(rawSlot);
            continue;
        }
        if (IsPedAPlayer(ref)) {
            if (tr) CleanupTrack(*tr, nowMs, "became_player");
            if (PersistedSuspect* ps = FindPersistedBySlot(rawSlot)) ReleasePersistedSlot(*ps, "became_player", true);
            ClearArmedSlot(rawSlot);
            continue;
        }
        if ((secondaryPed.Valid() && ref == secondaryPed) ||
            (playerPed.Valid() && CallBoolEE(N_ARE_BOTH_PEDS_IN_SAME_BUDDY_GROUP, playerPed, ref)) ||
            (playerRelGrp != 0u && CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, ref) == playerRelGrp)) {
            if (tr) CleanupTrack(*tr, nowMs, "player_companion");
            if (PersistedSuspect* ps = FindPersistedBySlot(rawSlot)) ReleasePersistedSlot(*ps, "player_companion", true);
            ClearArmedSlot(rawSlot);
            continue;
        }
        if (IsPedDeadOrDying(ref)) {
            if (tr) {
                CleanupTrack(*tr, nowMs, "suspect_dead", true);
            } else if (g_fnClearWanted && pedObj != 0 &&
                       !(g_fnIsLocalPlayer && g_fnIsLocalPlayer(rawSlot)) &&
                       !IsPedACopFast(rawSlot, ref) &&
                       (GetPedWantedLevel(ref) > 0 || IsLawIncidentActive(ref))) {
                g_fnClearWanted(reinterpret_cast<void*>(pedObj));
                LogMsg("[CLEAR] slotraw=0x%X cleared wanted/incident on dead suspect (no track)", rawSlot);
            }
            if (PersistedSuspect* ps = FindPersistedBySlot(rawSlot)) ReleasePersistedSlot(*ps, "suspect_dead", true);
            ClearArmedSlot(rawSlot);
            continue;
        }
        if (IsPedACopFast(rawSlot, ref)) {
            if (tr) CleanupTrack(*tr, nowMs, "became_cop");
            if (PersistedSuspect* ps = FindPersistedBySlot(rawSlot)) ReleasePersistedSlot(*ps, "became_cop", true);
            ClearArmedSlot(rawSlot);
            continue;
        }
        if (!CallBoolE(N_IS_PED_HUMAN, ref)) { if (tr) CleanupTrack(*tr, nowMs, "not_human"); continue; }
        int wl = GetPedWantedLevel(ref);
        bool inc = IsLawIncidentActive(ref);
        bool wanted = (wl > 0) || inc;
        bool owned = ArrestCoord::IsSuspectOwned(rawSlot, now64);
        if (!wanted) {
            if (tr) CleanupTrack(*tr, nowMs, "unwanted");
            if (PersistedSuspect* ps = FindPersistedBySlot(rawSlot)) ReleasePersistedSlot(*ps, "unwanted", true);
            ClearArmedSlot(rawSlot);
            continue;
        }
        if (owned) {
            if (tr) CleanupTrack(*tr, nowMs, "arrest_session");
            // Keep ped mission-owned for ArrestNPC; only drop our collision flags and vehicle.
            if (PersistedSuspect* ps = FindPersistedBySlot(rawSlot)) ReleasePersistedSlot(*ps, "arrest_session", false);
            ClearArmedSlot(rawSlot);
            continue;
        }
        if (IsPedCuffed(ref)) {
            if (tr) CleanupTrack(*tr, nowMs, "cuffed");
            if (PersistedSuspect* ps = FindPersistedBySlot(rawSlot)) ReleasePersistedSlot(*ps, "cuffed", true);
            ClearArmedSlot(rawSlot);
            continue;
        }
        {
            const bool fatallyInjured = CallBoolE(N_IS_PED_FATALLY_INJURED, ref);
            if (fatallyInjured) {
                if (PersistedSuspect* ps = FindPersistedBySlot(rawSlot)) ReleasePersistedSlot(*ps, "suspect_fatally_injured", true);
                ClearArmedSlot(rawSlot);
                if (tr) {
                    tr->lastSeenMs = nowMs;
                    LogMsg("[PURSUIT] Suspect fatally injured -> counted as death; clearing wanted");
                    CleanupTrack(*tr, nowMs, "suspect_fatally_injured", true);
                    continue;
                }
                LogMsg("[PURSUIT] Fatally-injured wanted suspect without track -> clearing wanted");
                if (g_fnClearWanted && pedObj != 0) {
                    g_fnClearWanted(reinterpret_cast<void*>(pedObj));
                    LogMsg("[CLEAR] slotraw=0x%X cleared wanted/incident on fatally-injured suspect (no track)", rawSlot);
                }
                continue;
            }
            const bool knockedOut = CallBoolE(N_WAS_PED_KNOCKED_OUT, ref);
            const bool stunned = CallBoolEI(N_IS_PED_BEING_STUNNED, ref, 0);
            const bool ragdoll = CallBoolE(N_IS_PED_RAGDOLL, ref);
            const bool nonLethalDown = knockedOut || stunned || ragdoll;
            if (nonLethalDown) {
                if (g_cfg.persistWantedNpcs) {
                    if (PersistedSuspect* ps = FindPersistedBySlot(rawSlot)) {
                        ps->lastSeenMs = nowMs;
                    }
                }
                if (tr) {
                    tr->lastSeenMs = nowMs;
                    if (!tr->nonLethalDownNoted) {
                        tr->nonLethalDownNoted = true;
                        LogMsg("[PURSUIT] Suspect non-lethally downed (slotraw=0x%X ko=%d stun=%d rag=%d wl=%d) -> keeping wanted for ArrestNPC",
                               rawSlot, knockedOut ? 1 : 0, stunned ? 1 : 0, ragdoll ? 1 : 0, wl);
                    }
                }
                continue;
            }
            if (tr && tr->nonLethalDownNoted) {
                tr->nonLethalDownNoted = false;
            }
        }
        const bool inVeh = IsPedInAnyVehicle(ref, false);
        const EntityRef curVeh = inVeh ? GetVehiclePedIsIn(ref, false) : EntityRef{};
        if (g_cfg.persistWantedNpcs && playerPed.Valid()) {
            const Vec3 sPos = Native_GetEntityCoords(ref);
            const float dx = sPos.x - playerPos.x;
            const float dy = sPos.y - playerPos.y;
            const float dz = sPos.z - playerPos.z;
            const float distPlr = std::sqrt(dx * dx + dy * dy + dz * dz);
            MaintainPersistedSuspect(rawSlot, pedObj, ref, curVeh, distPlr, nowMs);
        }
        if (g_cfg.armedNoFleeWanted && !inVeh) {
            MaintainArmedNoFlee(rawSlot, ref, true, nowMs, cops, copCount, ensureCops);
        }
        float speed = GetEntitySpeed(ref);
        bool fleeing = IsPedFleeing(ref) || IsPedRunning(ref) || IsPedSprinting(ref) || speed >= g_cfg.fleeSpeedMin;
        if (!tr) {
            if (g_cfg.requireFleeing && !fleeing) continue;
            if (inVeh && g_cfg.escapeTaskEnabled) {
                const EntityRef drv = curVeh.Valid() ? GetPedInVehicleSeat(curVeh, -1) : EntityRef{};
                const bool eligible = curVeh.Valid() && drv.Valid() && !IsPedDeadOrDying(drv) && !IsPedAPlayer(drv) &&
                                      (drv == ref || !IsPedACopFast(0, drv));
                if (!eligible) {
                    if ((nowMs - s_lastNoDriverSkipLogMs) >= 5000u) {
                        s_lastNoDriverSkipLogMs = nowMs;
                        LogMsg("[PURSUIT] skip starting in-vehicle target without eligible escape driver slotraw=0x%X", rawSlot);
                    }
                    continue;
                }
            }
            tr = FindFreeTrack();
            if (!tr) continue;
            *tr = Track{};
            tr->active = true; tr->rawSlot = rawSlot; tr->pedObj = pedObj; tr->ref = ref;
            tr->startMs = nowMs; tr->lastSeenMs = nowMs;
            int initTier = (wl > g_cfg.minStars) ? wl : g_cfg.minStars;
            if (initTier > 5) initTier = 5;
            tr->lastTier = initTier;
            tr->chaseSinceLastStarMs = 0;
            tr->lastChaseTickMs = nowMs;
            tr->lastDispatchMs = nowMs;
            tr->nextDispatchIntervalMs = RollNextDispatchIntervalMs();
            LogMsg("[PURSUIT] START slotraw=0x%X ref=0x%llX wanted=%d incident=%d speed=%.2f fleeing=%d inVeh=%d minStars=%d initTier=%d nextStepSec=%d",
                   rawSlot, static_cast<unsigned long long>(ref.lo), wl, inc ? 1 : 0, speed, fleeing ? 1 : 0, inVeh ? 1 : 0, g_cfg.minStars, initTier, GetStarStepIntervalSec(initTier));
            if (wl < g_cfg.minStars) RaiseSuspectStars(*tr, g_cfg.minStars, nowMs, "initial_min_star");
            if (g_cfg.dispatchInitial) DispatchToSuspect(*tr, nowMs, "initial");
            if (inVeh) { ensureCops(); MaintainVehicleEscape(*tr, ref, nowMs, cops, copCount); }
            continue;
        }
        tr->pedObj = pedObj; tr->ref = ref; tr->lastSeenMs = nowMs;
        DWORD elapsed = nowMs - tr->startMs;
        bool vehicleEscape = false;
        if (inVeh) { ensureCops(); vehicleEscape = MaintainVehicleEscape(*tr, ref, nowMs, cops, copCount); }
        if (inVeh && g_cfg.escapeTaskEnabled && !vehicleEscape) {
            LogMsg("[PURSUIT] In-vehicle target has no eligible escape driver (player/cop/dead/missing) -> ending track");
            CleanupTrack(*tr, nowMs, "in_vehicle_no_escape_driver");
            continue;
        }
        if (vehicleEscape) {
            tr->notFleeingSinceMs = 0;
            tr->notFleeingNoted = false;
        } else if (fleeing) {
            tr->notFleeingSinceMs = 0;
            tr->notFleeingNoted = false;
        } else {
            if (tr->notFleeingSinceMs == 0) tr->notFleeingSinceMs = nowMs;
            if ((nowMs - tr->notFleeingSinceMs) >= 5000u && !tr->notFleeingNoted) {
                tr->notFleeingNoted = true;
                LogMsg("[PURSUIT] Target not fleeing for 5s (speed=%.2f wanted=%d) -> keeping track for continuous dispatch only (no star escalation)", speed, wl);
            }
        }
        const bool chasing = fleeing || vehicleEscape;
        if (chasing) {
            // If native crimes raised the suspect's stars organically, adopt the higher level and reset step timer
            if (wl > tr->lastTier) {
                tr->lastTier = (wl > 5) ? 5 : wl;
                tr->chaseSinceLastStarMs = 0;
                tr->raiseAttemptsForTier = 0;
            }
            if (tr->lastChaseTickMs != 0) {
                DWORD dt = nowMs - tr->lastChaseTickMs;
                if (dt > 2000u) dt = 2000u; // Ignore pause menu / mission-guard gaps
                tr->chaseSinceLastStarMs += dt;
            }
            tr->lastChaseTickMs = nowMs;

            const int curStepSec = GetStarStepIntervalSec(tr->lastTier);
            const DWORD stepMs = static_cast<DWORD>(curStepSec) * 1000u;
            if (stepMs > 0 && tr->lastTier < 5 && tr->chaseSinceLastStarMs >= stepMs) {
                int nextStar = tr->lastTier + 1;
                if (nextStar > 5) nextStar = 5;
                tr->lastTier = nextStar;
                tr->chaseSinceLastStarMs = 0;
                tr->raiseAttemptsForTier = 0;
                if (g_cfg.debugLog && g_logFile) {
                    LogMsg("[PURSUIT] STEP_STAR slotraw=0x%X elapsed=%lums target=%d wanted=%d score=%d stepSec=%d",
                           rawSlot, static_cast<unsigned long>(elapsed), nextStar, wl, GetPedWantedScore(ref), curStepSec);
                }
                if (wl < nextStar) RaiseSuspectStars(*tr, nextStar, nowMs, "step_interval");
                if (g_cfg.dispatchOnTier) DispatchToSuspect(*tr, nowMs, "step_interval");
            } else if (wl < tr->lastTier && tr->raiseAttemptsForTier < 3 && (nowMs - tr->lastRaiseAttemptMs) >= 5000u) {
                RaiseSuspectStars(*tr, tr->lastTier, nowMs, "retry_star");
            }
        } else {
            tr->lastChaseTickMs = 0;
        }
        if (g_cfg.manualDispatchEnabled) {
            if (tr->nextDispatchIntervalMs == 0) tr->nextDispatchIntervalMs = RollNextDispatchIntervalMs();
            if ((nowMs - tr->lastDispatchMs) >= tr->nextDispatchIntervalMs) {
                DispatchToSuspect(*tr, nowMs, "refresh");
            }
        }
    }
    for (int i = 0; i < MAX_TRACKS; ++i) {
        Track& t = g_tracks[i]; if (!t.active) continue;
        if ((nowMs - t.lastSeenMs) > 3000u) CleanupTrack(t, nowMs, "lost_3s_not_in_scan");
    }
    for (int i = 0; i < MAX_TRACKS; ++i) {
        VehEscapeSlot& vs = g_vehEscapes[i];
        if (vs.active && (nowMs - vs.lastSeenMs) > 5000u) vs = VehEscapeSlot{};
    }
    for (int i = 0; i < MAX_PERSIST_SLOTS; ++i) {
        PersistedSuspect& ps = g_persisted[i];
        if (!ps.active) continue;
        if (!DoesEntityExist(ps.ped) || (nowMs - ps.lastSeenMs) >= 1500u) {
            ReleasePersistedSlot(ps, !DoesEntityExist(ps.ped) ? "entity_gone" : "unseen_timeout", true);
        }
    }
    SweepOwnTestPursuits(nowMs, playerPos);
    for (int i = 0; i < MAX_ARMED_NOFLEE_SLOTS; ++i) {
        if (g_armedNoFlee[i].active && (nowMs - g_armedNoFlee[i].lastSeenMs) > 4000u) {
            g_armedNoFlee[i] = ArmedNoFleeSlot{};
        }
    }
    PublishPersistedSlots(now64);
}

static void SpawnPursuitTestVehicle(DWORD nowMs) {
    if (!vh::spawnVehicle || !vh::spawnPed) {
        LogMsg("[TEST-PURSUIT] Unavailable (spawnVehicle=%d spawnPed=%d)",
               vh::spawnVehicle ? 1 : 0, vh::spawnPed ? 1 : 0);
        return;
    }
    EntityRef playerRef = CallEntity0(N_PLAYER_PED_ID);
    if (!playerRef.Valid() || !DoesEntityExist(playerRef)) {
        LogMsg("[TEST-PURSUIT] Player entity unavailable");
        return;
    }
    Vec3 playerPos = Native_GetEntityCoords(playerRef);
    Vec3 fwd = Native_GetEntityForwardVector(playerRef);
    float fLen = std::sqrt(fwd.x * fwd.x + fwd.y * fwd.y);
    if (fLen < 0.01f) {
        fwd = Vec3{0.0f, 1.0f, 0.0f};
    } else {
        fwd.x /= fLen;
        fwd.y /= fLen;
        fwd.z = 0.0f;
    }
    float playerHeading = Native_GetEntityHeading(playerRef);
    Vec3 desiredPos{
        playerPos.x + fwd.x * g_cfg.testSpawnDistance,
        playerPos.y + fwd.y * g_cfg.testSpawnDistance,
        playerPos.z
    };

    Vec3 spawnPos = desiredPos;
    float spawnHeading = playerHeading;
    bool snappedRoad = false;
    if (g_cfg.testSpawnSnapRoad) {
        Vec3 roadPos{};
        float roadHeading = 0.0f;
        if (Native_GetClosestVehicleNodeWithHeading(desiredPos, roadPos, roadHeading, 1) &&
            std::isfinite(roadPos.x) && std::isfinite(roadPos.y) && std::isfinite(roadPos.z)) {
            float dxDes = roadPos.x - desiredPos.x;
            float dyDes = roadPos.y - desiredPos.y;
            float distDes = std::sqrt(dxDes * dxDes + dyDes * dyDes);
            float dxPl = roadPos.x - playerPos.x;
            float dyPl = roadPos.y - playerPos.y;
            float distPl = std::sqrt(dxPl * dxPl + dyPl * dyPl);
            float dotFwd = dxPl * fwd.x + dyPl * fwd.y;
            if (distDes <= 25.0f && distPl >= 6.0f && dotFwd > 0.0f) {
                spawnPos = roadPos;
                float hRad = roadHeading * (3.14159265f / 180.0f);
                float hFx = -std::sin(hRad);
                float hFy = std::cos(hRad);
                if ((hFx * fwd.x + hFy * fwd.y) < -0.3f) {
                    roadHeading = std::fmod(roadHeading + 180.0f, 360.0f);
                    if (roadHeading < 0.0f) roadHeading += 360.0f;
                }
                spawnHeading = roadHeading;
                snappedRoad = true;
            }
        }
    }
    spawnPos.z += 0.5f;

    // Single ped-pool scan to randomly pick a live ambient civilian ped model (never Jason/Lucia/allies),
    // a live distant car model, and nearby cops.
    const EntityRef secondaryRef = CallEntity0(N_SECONDARY_PLAYER_PED);
    const uint64_t playerModel = CallU64E(N_GET_ENTITY_MODEL, playerRef);
    const uint64_t secondaryModel = (secondaryRef.Valid() && DoesEntityExist(secondaryRef))
                                        ? CallU64E(N_GET_ENTITY_MODEL, secondaryRef)
                                        : 0ULL;
    const uint32_t playerRelGrp = CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, playerRef);

    uint64_t civPedModels[64] = {};
    int civPedCount = 0;
    uint64_t liveCarModels[16] = {};
    int liveCarCount = 0;
    CopSnap cops[MAX_COP_SNAPS];
    int copCount = 0;
    PoolMeta pp{};
    if (ReadPoolMeta(RVA_PED_POOL, pp) && g_fnBuildRef) {
        uint32_t limit = pp.count < 1024u ? pp.count : 1024u;
        for (uint32_t i = 0; i < limit; ++i) {
            if (pp.flags > 0x10000ULL && pp.mask != 0) {
                uint32_t fl = 0;
                if (!SafeReadT(pp.flags + static_cast<uintptr_t>(i) * 4, fl)) continue;
                if ((fl & pp.mask) != pp.mask) continue;
            }
            uintptr_t pedObj = pp.base + static_cast<uintptr_t>(i) * pp.stride;
            uint32_t rawSlot = 0;
            if (!SafeReadT(pedObj + 0x9C, rawSlot) || rawSlot == 0) continue;
            if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(rawSlot)) continue;
            if (g_fnIsPlayerCompanion && g_fnIsPlayerCompanion(rawSlot)) continue;
            EntityRef ref{};
            g_fnBuildRef(reinterpret_cast<void*>(pedObj), &ref, 2);
            if (!ref.Valid() || ref == playerRef || (secondaryRef.Valid() && ref == secondaryRef) || !DoesEntityExist(ref)) continue;
            if (IsPedAPlayer(ref) || IsPedDeadOrDying(ref)) continue;
            if (IsPedACopFast(rawSlot, ref)) {
                if (copCount < MAX_COP_SNAPS) {
                    Vec3 cpos = Native_GetEntityCoords(ref);
                    if (std::isfinite(cpos.x) && std::isfinite(cpos.y) && std::isfinite(cpos.z)) {
                        cops[copCount].rawSlot = rawSlot;
                        cops[copCount].ref = ref;
                        cops[copCount].pos = cpos;
                        ++copCount;
                    }
                }
                continue;
            }
            if (!CallBoolE(N_IS_PED_HUMAN, ref)) continue;
            if (playerRelGrp != 0u) {
                const uint32_t relGrp = CallU32E(N_GET_PED_RELATIONSHIP_GROUP_HASH, ref);
                if (relGrp == playerRelGrp) continue;
            }
            const uint64_t pm = CallU64E(N_GET_ENTITY_MODEL, ref);
            if (pm != 0ULL && pm != playerModel && (secondaryModel == 0ULL || pm != secondaryModel)) {
                bool dup = false;
                for (int k = 0; k < civPedCount; ++k) {
                    if (civPedModels[k] == pm) { dup = true; break; }
                }
                if (!dup && civPedCount < 64) {
                    civPedModels[civPedCount++] = pm;
                }
            }
            if (liveCarCount < 16 && IsPedInAnyVehicle(ref, false)) {
                EntityRef v = GetVehiclePedIsIn(ref, false);
                if (v.Valid()) {
                    Vec3 vpos = Native_GetEntityCoords(v);
                    float dvx = vpos.x - spawnPos.x;
                    float dvy = vpos.y - spawnPos.y;
                    if ((dvx * dvx + dvy * dvy) > (16.0f * 16.0f)) {
                        uint64_t vm = CallU64E(N_GET_ENTITY_MODEL, v);
                        if (vm != 0ULL && Native_IsThisModelACar(vm)) {
                            bool dup = false;
                            for (int k = 0; k < liveCarCount; ++k) {
                                if (liveCarModels[k] == vm) { dup = true; break; }
                            }
                            if (!dup) liveCarModels[liveCarCount++] = vm;
                        }
                    }
                }
            }
        }
    }
    static uint32_t s_testSpawnSeq = 0u;
    ++s_testSpawnSeq;
    const uint32_t rngSeed = static_cast<uint32_t>(nowMs) ^ (s_testSpawnSeq * 2654435761u) ^ (static_cast<uint32_t>(GetTickCount()) << 7);
    uint64_t pedModel = (civPedCount > 0) ? civPedModels[rngSeed % static_cast<uint32_t>(civPedCount)] : 0ULL;
    uint64_t liveCarModel = (liveCarCount > 0) ? liveCarModels[(rngSeed >> 3) % static_cast<uint32_t>(liveCarCount)] : 0ULL;
    if (pedModel == 0ULL) {
        RefreshGameLanguage(GetTickCount64(), !g_lang.initialized);
        LogMsg("[TEST-PURSUIT] No ambient civilian ped model available nearby (civCount=0, excluding player/secondary)");
        ShowTestNotice(g_lang.IsChinese() ? "追逐测试：附近无可用平民模型" : "Pursuit Test: no civilian model nearby");
        return;
    }

    // Verified GTA VI 1.0.2.1 civilian car models (fallback if no distant live traffic car was found).
    static constexpr uint64_t kFallbackCarModels[] = {
        0xBF0A70C52349C98FULL, // stanierg2
        0x071F190F26C024CCULL, // moocher
        0x81C17FD1616D25F4ULL, // akane
        0x17E47FD641C94862ULL, // sultan
        0x334A71C4C0F2E29EULL, // primo
        0x72373068D9E0599EULL, // stanier
    };
    uint64_t candidates[7] = {};
    int candCount = 0;
    if (liveCarModel != 0ULL) candidates[candCount++] = liveCarModel;
    for (uint64_t m : kFallbackCarModels) {
        if (m != liveCarModel) candidates[candCount++] = m;
    }

    alignas(16) float vehPos4[4] = { spawnPos.x, spawnPos.y, spawnPos.z, 0.0f };
    EntityRef vehRef{};
    uint64_t vehModel = 0ULL;
    for (int i = 0; i < candCount; ++i) {
        EntityRef tryRef{};
        int vRet = vh::spawnVehicle(candidates[i], vehPos4, spawnHeading, &tryRef);
        if (vRet && tryRef.Valid() && DoesEntityExist(tryRef)) {
            vehRef = tryRef;
            vehModel = candidates[i];
            break;
        }
    }
    if (!vehRef.Valid()) {
        RefreshGameLanguage(GetTickCount64(), !g_lang.initialized);
        LogMsg("[TEST-PURSUIT] Failed to spawn vehicle (tried %d models, pos=(%.1f,%.1f,%.1f))",
               candCount, spawnPos.x, spawnPos.y, spawnPos.z);
        ShowTestNotice(g_lang.IsChinese() ? "追逐测试：车辆生成失败" : "Pursuit Test: vehicle spawn failed");
        return;
    }

    Native_SetVehicleOnGroundProperly(vehRef);
    Native_SetEntityVisible(vehRef, true);
    Native_SetEntityAlpha(vehRef, 255, false);
    Native_SetVehicleEngineOn(vehRef, true, true, false);

    Vec3 vehCurPos = Native_GetEntityCoords(vehRef);
    if (!std::isfinite(vehCurPos.x) || !std::isfinite(vehCurPos.y) || !std::isfinite(vehCurPos.z)) {
        vehCurPos = spawnPos;
    }
    alignas(16) float pedPos4[4] = { vehCurPos.x + 2.0f, vehCurPos.y, vehCurPos.z + 0.3f, 0.0f };
    EntityRef susRef{};
    int pRet = vh::spawnPed(pedModel, pedPos4, spawnHeading, &susRef);
    if (!pRet || !susRef.Valid() || !DoesEntityExist(susRef)) {
        Native_SetEntityAsNoLongerNeeded(vehRef, g_gameBase);
        RefreshGameLanguage(GetTickCount64(), !g_lang.initialized);
        LogMsg("[TEST-PURSUIT] Failed to spawn suspect ped (pRet=%d pedModel=0x%llX veh=0x%llX)",
               pRet, static_cast<unsigned long long>(pedModel), static_cast<unsigned long long>(vehRef.hi));
        ShowTestNotice(g_lang.IsChinese() ? "追逐测试：嫌疑人生成失败" : "Pursuit Test: suspect spawn failed");
        return;
    }
    Native_SetEntityVisible(susRef, true);
    Native_SetEntityAlpha(susRef, 255, false);
    Native_SetPedIntoVehicle(susRef, vehRef, -1);

    for (int w = 0; w < 6 && !g_stopRequested.load(std::memory_order_relaxed); ++w) {
        vh::scriptWait(50);
    }
    if (!IsPedInAnyVehicle(susRef, false)) {
        Native_SetPedIntoVehicle(susRef, vehRef, -1);
        for (int w = 0; w < 3 && !g_stopRequested.load(std::memory_order_relaxed); ++w) {
            vh::scriptWait(50);
        }
    }
    Native_SetVehicleEngineOn(vehRef, true, true, false);

    EntityRef susCopy = susRef;
    uintptr_t susObj = g_fnResolve ? g_fnResolve(&susCopy) : 0;
    uint32_t rawSlot = 0;
    if (susObj > 0x10000ULL) {
        SafeReadT(susObj + 0x9C, rawSlot);
    }
    RecordOwnTestPursuit(rawSlot, susRef, vehRef, nowMs);

    // Wait for freshly spawned ped outfit/appearance to become capturable so CapturePedDesc
    // populates all ped traits alongside vehicle traits.
    int pedDescWaits = 0;
    if (susObj > 0x10000ULL && g_fnCapturePedDesc) {
        for (int w = 0; w < 24 && !g_stopRequested.load(std::memory_order_relaxed); ++w) {
            alignas(16) uint8_t probePed[0x60] = {};
            g_fnCapturePedDesc(probePed, reinterpret_cast<void*>(susObj), 0, 1, 1);
            if (probePed[0x5E] == 1 && probePed[0x30] == 1) {
                break;
            }
            ++pedDescWaits;
            vh::scriptWait(50);
        }
    }

    Vec3 curPos = Native_GetEntityCoords(susRef);
    if (!std::isfinite(curPos.x) || !std::isfinite(curPos.y) || !std::isfinite(curPos.z)) {
        curPos = vehCurPos;
    }

    bool reportOk = false;
    bool descSyncOk = false;
    npc_wanted_report::DescSummary descSummary{};
    int delta = 0;
    int32_t incId = -1;
    int32_t dispRet = -1;
    const char* method = g_cfg.testSpawnUseNativeReportCrime ? "native_report_crime" : "legacy_ccrime";
    {
        // Pre-arm 2D police dispatch scanner before CCrimeReport (callVCPD manual override has highest priority).
        int32_t prevMode = 0;
        uint8_t scannerEnabled = 0;
        if (g_scanner.Arm(GetTickCount64(), 6000ULL, &prevMode, &scannerEnabled)) {
            LogMsg("[SCANNER] 2D police dispatch ENABLED (mode %d -> 2, scannerEnabled=%u, hold=6000ms, reason=pre_test_spawn_report)",
                   prevMode, static_cast<unsigned>(scannerEnabled));
        }
    }
    SetCanLawArrest(susRef, g_cfg.testSpawnStars <= 2);
    if (g_cfg.testSpawnUseNativeReportCrime) {
        Native_ReportCrime(susRef, curPos, HASH_CRIME_UNARMED_ASSAULT, true);
        Native_SyncWantedCombatInfo(susRef, false, &incId);
        dispRet = Native_CreateLawDispatchForCoordsWithCombat(susRef, curPos, HASH_LAW_COMBAT_NONLETHAL);
        reportOk = true;
    } else if (susObj > 0x10000ULL && rawSlot != 0 && EnsureNpcLawComponents(susObj, rawSlot)) {
        void* c4a = g_fnGetC4A ? g_fnGetC4A(rawSlot) : nullptr;
        if (c4a) {
            auto api = MakeReportApi();
            reportOk = npc_wanted_report::SubmitBlueCircleReportWithNpcDesc(
                api, reinterpret_cast<void*>(susObj), c4a, g_cfg.testSpawnStars, true, &delta, &descSummary);
        }
    }

    vh::scriptWait(100);

    // Wait briefly until CLawIncident exists, then submit a 0-score follow-up report with a
    // distinct crimeHash so ApplyPedDesc runs all ped-trait incident updates/broadcasts.
    for (int w = 0; w < 4 && !g_stopRequested.load(std::memory_order_relaxed); ++w) {
        if (IsLawIncidentActive(susRef)) break;
        vh::scriptWait(50);
    }
    if (reportOk && susObj > 0x10000ULL && rawSlot != 0 && g_fnGetC4A) {
        void* c4a = g_fnGetC4A(rawSlot);
        if (c4a) {
            uint32_t syncCrimeHash = HASH_CRIME_UNARMED_ASSAULT;
            if (g_cfg.testSpawnUseNativeReportCrime) {
                uint32_t d[4] = { 0x1Eu, 0u, 0x8000u, 0u };
                uint32_t h = 0;
                if (g_fnCrimeDescHash) g_fnCrimeDescHash(&h, d);
                syncCrimeHash = h;
            }
            auto api = MakeReportApi();
            descSyncOk = npc_wanted_report::SubmitDescriptionSyncReport(
                api, reinterpret_cast<void*>(susObj), c4a, syncCrimeHash, &descSummary);
        }
    }

    // Launch smooth non-waypoint CTaskVehicleFlee immediately.
    SetDriverAggressiveness(susRef, ESCAPE_DRIVER_AGGRESSIVENESS);
    SetDriverAbility(susRef, 1.0f);
    SetPedCombatAttribute(susRef, COMBAT_ATTR_FLEE_WHILST_IN_VEHICLE, true);
    const float wantSpeed = (g_cfg.escapeSpeed > 0.0f) ? g_cfg.escapeSpeed : DEFAULT_ESCAPE_SPEED_MPS;
    float nearCopDist = -1.0f;
    const CopSnap* nearCop = FindNearestCop(cops, copCount, curPos, 250.0f * 250.0f, nearCopDist);
    const EntityRef fleeTarget = (nearCop && nearCop->ref.Valid()) ? nearCop->ref : playerRef;
    TaskVehicleFleePedTarget(susRef, vehRef, fleeTarget, wantSpeed, DRIVING_STYLE_ESCAPE_SMOOTH);
    const char* fleeMode = (nearCop && nearCop->ref.Valid()) ? "smooth_flee_cop" : "smooth_flee_player";
    Native_SetVehicleForwardSpeed(vehRef, 6.0f);

    const DWORD tNow = GetTickCount();
    if (rawSlot != 0) {
        Track* tr = FindTrackBySlot(rawSlot);
        if (!tr) tr = FindFreeTrack();
        if (tr) {
            *tr = Track{};
            tr->active = true;
            tr->rawSlot = rawSlot;
            tr->pedObj = susObj;
            tr->ref = susRef;
            tr->startMs = tNow;
            tr->lastSeenMs = tNow;
            int spawnWl = GetPedWantedLevel(susRef);
            int initTier = (spawnWl > g_cfg.minStars) ? spawnWl : g_cfg.minStars;
            if (initTier > 5) initTier = 5;
            tr->lastTier = initTier;
            tr->chaseSinceLastStarMs = 0;
            tr->lastChaseTickMs = tNow;
            tr->lastDispatchMs = tNow;
            tr->nextDispatchIntervalMs = RollNextDispatchIntervalMs();
            tr->dispatchCount = (dispRet >= 0) ? 1 : 0;
        }
    }
    VehEscapeSlot* vs = FindOrCreateVehEscape(vehRef, tNow);
    if (vs) {
        vs->driver = susRef;
        vs->targetCopSlot = (nearCop && nearCop->ref.Valid()) ? nearCop->rawSlot : 0;
        vs->lastSeenMs = tNow;
        vs->lastTickMs = tNow;
        vs->lastIssueMs = tNow;
        vs->slowSinceMs = 0;
        vs->issueCount = 1;
    }

    if (g_cfg.debugLog && g_logFile) {
        int wl = GetPedWantedLevel(susRef);
        bool inc = IsLawIncidentActive(susRef);
        bool inVeh = IsPedInAnyVehicle(susRef, false);
        int missionAfter = GetActiveVehicleMissionType(vehRef);
        LogMsg("[TEST-PURSUIT] spawned veh=0x%llX(model=0x%llX road=%d h=%.1f) sus=0x%llX(slot=0x%X model=0x%llX inVeh=%d) method=%s reqStars=%d reportOk=%d delta=%d wl=%d inc=%d incId=%d dispRet=%d pedDesc=(v=%u f30=%u out=0x%X id=0x%X m=%u/%u waits=%d) vehDesc=0x%X syncOk=%d flee=%s wantSpeed=%.1f copDist=%.1f mission=%d pos=(%.1f,%.1f,%.1f) triggerAt=%lu",
               static_cast<unsigned long long>(vehRef.lo), static_cast<unsigned long long>(vehModel), snappedRoad ? 1 : 0, spawnHeading,
               static_cast<unsigned long long>(susRef.lo), rawSlot, static_cast<unsigned long long>(pedModel), inVeh ? 1 : 0,
               method, g_cfg.testSpawnStars, reportOk ? 1 : 0, delta, wl, inc ? 1 : 0, incId, dispRet,
               static_cast<unsigned>(descSummary.pedValid), static_cast<unsigned>(descSummary.pedFlag30),
               descSummary.pedOutfit, descSummary.pedIdent,
               static_cast<unsigned>(descSummary.pedExtra5C), static_cast<unsigned>(descSummary.pedExtra5D),
               pedDescWaits, static_cast<unsigned>(descSummary.vehFlags), descSyncOk ? 1 : 0,
               fleeMode, wantSpeed, nearCopDist, missionAfter,
               curPos.x, curPos.y, curPos.z, static_cast<unsigned long>(nowMs));
    }
    RefreshGameLanguage(GetTickCount64(), !g_lang.initialized);
    ShowTestNotice(g_lang.IsChinese() ? "追逐测试：已生成通缉逃逸车辆" : "Pursuit Test: spawned wanted fleeing vehicle");
}

static bool IsReadableMem(uintptr_t addr, size_t size) {
    return fast_mem::IsReadable(addr, size);
}

static bool IsWritableMem(uintptr_t addr, size_t size) {
    return fast_mem::IsWritable(addr, size);
}

static constexpr uint32_t HASH_ORDER_PATROL_CAR = 0x5CBF9CB7u;

// Dynamically raise svc=1[0] (patrol car) desired quota for tracked NPC pursuits at stage >= 2.
static void ApplyPatrolQuotaBoost() {
    if (!g_cfg.patrolQuotaBoostEnabled || !g_gameBase) return;
    bool anyActive = false;
    for (int t = 0; t < MAX_TRACKS; ++t) {
        if (g_tracks[t].active) { anyActive = true; break; }
    }
    if (!anyActive) return;
    uintptr_t poolPtrAddr = g_gameBase + RVA_LAW_INCIDENT_POOL;
    if (!IsReadableMem(poolPtrAddr, sizeof(uintptr_t))) return;
    uintptr_t pool = *reinterpret_cast<const uintptr_t*>(poolPtrAddr);
    if (!IsReadableMem(pool, 0x38)) return;
    uintptr_t dataBase = *reinterpret_cast<const uintptr_t*>(pool + 0x00);
    uint32_t stride    = *reinterpret_cast<const uint32_t*>(pool + 0x08);
    uint32_t maxCount  = *reinterpret_cast<const uint32_t*>(pool + 0x0C);
    uintptr_t flagsArr = *reinterpret_cast<const uintptr_t*>(pool + 0x28);
    uint32_t mask      = *reinterpret_cast<const uint32_t*>(pool + 0x30);
    if (!dataBase || !flagsArr || stride < 0x2D00 || stride > 0x20000 || maxCount == 0 || maxCount > 256) return;
    if (!IsReadableMem(flagsArr, static_cast<size_t>(maxCount) * 4)) return;

    int activeLawIncidents = 0;
    uint32_t singleIdx = 0;
    uintptr_t singleInc = 0;
    for (uint32_t i = 0; i < maxCount; ++i) {
        uint32_t fl = reinterpret_cast<const uint32_t*>(flagsArr)[i];
        if ((fl & mask) != mask) continue;
        uintptr_t inc = dataBase + static_cast<uintptr_t>(i) * stride;
        if (!IsReadableMem(inc, 0x2C30)) continue;
        if (*reinterpret_cast<const uint8_t*>(inc + 0x2B58) == 1) {
            ++activeLawIncidents;
            if (activeLawIncidents > 1) return;
            singleIdx = i;
            singleInc = inc;
        }
    }
    if (activeLawIncidents != 1 || singleInc == 0) return;

    {
        const uint32_t i = singleIdx;
        const uintptr_t inc = singleInc;
        uint32_t susHandle = *reinterpret_cast<const uint32_t*>(inc + 0x2A78);
        if (susHandle == 0) return;
        if (g_fnIsLocalPlayer && g_fnIsLocalPlayer(susHandle)) return;

        int stars = 0;
        for (int t = 0; t < MAX_TRACKS; ++t) {
            if (g_tracks[t].active && g_tracks[t].rawSlot == susHandle) {
                stars = GetPedWantedLevel(g_tracks[t].ref);
                break;
            }
        }
        if (stars < 1 || stars > 5) return;
        int targetDes = g_cfg.patrolQuotaStars[stars - 1];
        if (targetDes <= 0) return;
        if (targetDes > 12) targetDes = 12;

        uintptr_t orderMgr = *reinterpret_cast<const uintptr_t*>(inc + 0x2AB8);
        if (!orderMgr || !IsReadableMem(orderMgr, 0x110)) return;
        int32_t stageIdx = *reinterpret_cast<const int32_t*>(orderMgr + 0x104);
        if (stageIdx < 1 || stageIdx > 4) return;

        // svc=1 (automobile police patrol dispatch)
        uintptr_t arrPtr = *reinterpret_cast<const uintptr_t*>(orderMgr + 0x10 + 1 * 0x10);
        uint16_t arrCnt  = *reinterpret_cast<const uint16_t*>(orderMgr + 0x18 + 1 * 0x10);
        if (!arrPtr || arrCnt == 0 || arrCnt > 32) return;
        if (!IsWritableMem(arrPtr, static_cast<size_t>(arrCnt) * 0x50)) return;

        int targetIdx = -1;
        for (uint16_t j = 0; j < arrCnt; ++j) {
            uintptr_t ord = arrPtr + static_cast<uintptr_t>(j) * 0x50;
            uint32_t hash = *reinterpret_cast<const uint32_t*>(ord + 0x28);
            uint8_t en    = *reinterpret_cast<const uint8_t*>(ord + 0x44);
            if (en != 0 && hash == HASH_ORDER_PATROL_CAR) {
                targetIdx = static_cast<int>(j);
                break;
            }
        }
        if (targetIdx < 0) {
            uint8_t en0 = *reinterpret_cast<const uint8_t*>(arrPtr + 0x44);
            if (en0 != 0) targetIdx = 0;
        }
        if (targetIdx < 0) return;

        uintptr_t ord = arrPtr + static_cast<uintptr_t>(targetIdx) * 0x50;
        uint8_t curDes = *reinterpret_cast<const uint8_t*>(ord + 0x35);
        if (curDes > 0 && curDes < static_cast<uint8_t>(targetDes)) {
            *reinterpret_cast<uint8_t*>(ord + 0x35) = static_cast<uint8_t>(targetDes);
            uint32_t hash = *reinterpret_cast<const uint32_t*>(ord + 0x28);
            uint8_t act   = *reinterpret_cast<const uint8_t*>(ord + 0x36);
            uint8_t p39   = *reinterpret_cast<const uint8_t*>(ord + 0x39);
            uint8_t p3a   = *reinterpret_cast<const uint8_t*>(ord + 0x3A);
            uint8_t recr  = *reinterpret_cast<const uint8_t*>(ord + 0x41);
            LogMsg("[QUOTA] inc=%u sus=0x%X stars=%d stage=%d svc=1[%d] hash=0x%08X des %u->%d (act=%u pend=%u+%u recr=%u)",
                   i, susHandle, stars, stageIdx, targetIdx, hash, curDes, targetDes, act, p39, p3a, recr);
        }
    }
}

// Optional read-only 2s diagnostic logger (diag_order_log=1).
static void DumpDispatchOrderDiag() {
    if (!g_cfg.debugLog || !g_logFile || !g_gameBase) return;
    uintptr_t poolPtrAddr = g_gameBase + RVA_LAW_INCIDENT_POOL;
    if (!IsReadableMem(poolPtrAddr, sizeof(uintptr_t))) return;
    uintptr_t pool = *reinterpret_cast<const uintptr_t*>(poolPtrAddr);
    if (!IsReadableMem(pool, 0x38)) return;
    uintptr_t dataBase = *reinterpret_cast<const uintptr_t*>(pool + 0x00);
    uint32_t stride    = *reinterpret_cast<const uint32_t*>(pool + 0x08);
    uint32_t maxCount  = *reinterpret_cast<const uint32_t*>(pool + 0x0C);
    uintptr_t flagsArr = *reinterpret_cast<const uintptr_t*>(pool + 0x28);
    uint32_t mask      = *reinterpret_cast<const uint32_t*>(pool + 0x30);
    if (!dataBase || !flagsArr || stride < 0x2D00 || stride > 0x20000 || maxCount == 0 || maxCount > 256) return;
    if (!IsReadableMem(flagsArr, static_cast<size_t>(maxCount) * 4)) return;

    int foundInc = 0;
    for (uint32_t i = 0; i < maxCount; ++i) {
        uint32_t fl = reinterpret_cast<const uint32_t*>(flagsArr)[i];
        if ((fl & mask) != mask) continue;
        uintptr_t inc = dataBase + static_cast<uintptr_t>(i) * stride;
        if (!IsReadableMem(inc, 0x2C30)) continue;

        uint8_t activeState = *reinterpret_cast<const uint8_t*>(inc + 0x2B58);
        uint32_t susHandle  = *reinterpret_cast<const uint32_t*>(inc + 0x2A78);
        uintptr_t orderMgr  = *reinterpret_cast<const uintptr_t*>(inc + 0x2AB8);
        uint8_t incFlags    = *reinterpret_cast<const uint8_t*>(inc + 0x2C21);

        const char* kind = "NPC";
        int stars = -1;
        if (susHandle != 0 && g_fnIsLocalPlayer) {
            if (g_fnIsLocalPlayer(susHandle)) kind = "PLAYER";
        }
        for (int t = 0; t < MAX_TRACKS; ++t) {
            if (g_tracks[t].active && g_tracks[t].rawSlot == susHandle) {
                stars = GetPedWantedLevel(g_tracks[t].ref);
                kind = "TRACKED_NPC";
                break;
            }
        }
        if (std::strcmp(kind, "PLAYER") == 0) {
            EntityRef pRef = CallEntity0(N_PLAYER_PED_ID);
            if (pRef.Valid()) stars = GetPedWantedLevel(pRef);
        }

        int32_t stageIdx = -99;
        uint32_t incH = 0;
        bool mgrOk = (orderMgr != 0 && IsReadableMem(orderMgr, 0x110));
        if (mgrOk) {
            incH = *reinterpret_cast<const uint32_t*>(orderMgr + 0xF0);
            stageIdx = *reinterpret_cast<const int32_t*>(orderMgr + 0x104);
        }
        ++foundInc;
        LogMsg("[DIAG-INC] slot=%u act=%u flags=0x%02X sus=0x%X(%s stars=%d) stage=%d incH=0x%X mgr=0x%llX",
               i, activeState, incFlags, susHandle, kind, stars, stageIdx, incH,
               static_cast<unsigned long long>(orderMgr));

        if (!mgrOk) continue;
        for (int svc = 0; svc < 14; ++svc) {
            uintptr_t arrPtr = *reinterpret_cast<const uintptr_t*>(orderMgr + 0x10 + svc * 0x10);
            uint16_t arrCnt  = *reinterpret_cast<const uint16_t*>(orderMgr + 0x18 + svc * 0x10);
            if (!arrPtr || arrCnt == 0 || arrCnt > 32) continue;
            if (!IsReadableMem(arrPtr, static_cast<size_t>(arrCnt) * 0x50)) continue;
            for (uint16_t j = 0; j < arrCnt; ++j) {
                uintptr_t ord = arrPtr + static_cast<uintptr_t>(j) * 0x50;
                uint32_t hash = *reinterpret_cast<const uint32_t*>(ord + 0x28);
                float timer   = *reinterpret_cast<const float*>(ord + 0x2C);
                uint8_t fail  = *reinterpret_cast<const uint8_t*>(ord + 0x34);
                uint8_t des   = *reinterpret_cast<const uint8_t*>(ord + 0x35);
                uint8_t act   = *reinterpret_cast<const uint8_t*>(ord + 0x36);
                uint8_t p39   = *reinterpret_cast<const uint8_t*>(ord + 0x39);
                uint8_t p3a   = *reinterpret_cast<const uint8_t*>(ord + 0x3A);
                uint8_t recr  = *reinterpret_cast<const uint8_t*>(ord + 0x41);
                uint8_t en    = *reinterpret_cast<const uint8_t*>(ord + 0x44);
                uint8_t bo    = *reinterpret_cast<const uint8_t*>(ord + 0x45);
                if (!en && !des && !act && !p39 && !p3a && !recr) continue;
                int def = static_cast<int>(des) - (static_cast<int>(act) + static_cast<int>(p39) + static_cast<int>(p3a) + static_cast<int>(recr));
                LogMsg("[DIAG-ORD] inc=%u svc=%d[%u] hash=0x%08X en=%u des=%u act=%u pend=%u+%u recr=%u def=%d tmr=%.1f fail=%u bo=%u",
                       i, svc, static_cast<unsigned>(j), hash, en, des, act, p39, p3a, recr, def, timer, fail, bo);
            }
        }
    }

    if (foundInc > 0) {
        char svcBuf[256] = {};
        int pos = 0;
        uintptr_t svcTable = g_gameBase + RVA_DISPATCH_SERVICES;
        if (IsReadableMem(svcTable, 14 * sizeof(uintptr_t))) {
            for (int svc = 0; svc < 14; ++svc) {
                uintptr_t svcPtr = *reinterpret_cast<const uintptr_t*>(svcTable + svc * sizeof(uintptr_t));
                if (!svcPtr || !IsReadableMem(svcPtr, 0xBC)) continue;
                int32_t cnt = *reinterpret_cast<const int32_t*>(svcPtr + 0xB4);
                if (cnt != 0 && pos < static_cast<int>(sizeof(svcBuf)) - 20) {
                    pos += std::snprintf(svcBuf + pos, sizeof(svcBuf) - pos, "s%d=%d ", svc, cnt);
                }
            }
        }
        LogMsg("[DIAG-SVC] activeInc=%d svcIncCounts: %s", foundInc, svcBuf[0] ? svcBuf : "(all 0)");
    }
}

// Optional read-only 2s diagnostic logger (diag_recruit_log=1).
static void DumpRecruitDiag() {
    if (!g_cfg.debugLog || !g_logFile || !g_gameBase || !g_fnBuildRef) return;
    using FnCanRecruitPed  = bool  (*)(void*, void*);
    using FnCanRecruit0F20 = bool  (*)(void*, void*);
    using FnCanRecruit1040 = bool  (*)(void*);
    using FnRecruitDistOk  = bool  (*)(void*, void*, void*);
    using FnGetOrderCritA  = void* (*)(void*);
    using FnEvalCriteria   = bool  (*)(void*, void*);
    using FnSetFilterEnt   = void  (*)(void*, int, void*);

    auto fnGetLawOrder    = g_fnGetLawOrder;
    auto fnGetCOrder      = g_fnGetCOrder;
    auto fnCanRecruitPed  = reinterpret_cast<FnCanRecruitPed>(g_gameBase + RVA_CAN_RECRUIT_PED);
    auto fnCanRecruit0F20 = reinterpret_cast<FnCanRecruit0F20>(g_gameBase + RVA_CAN_RECRUIT_0F20);
    auto fnCanRecruit1040 = reinterpret_cast<FnCanRecruit1040>(g_gameBase + RVA_CAN_RECRUIT_1040);
    auto fnRecruitDistOk  = reinterpret_cast<FnRecruitDistOk>(g_gameBase + RVA_RECRUIT_DIST_OK);
    auto fnGetOrderCritA  = reinterpret_cast<FnGetOrderCritA>(g_gameBase + RVA_GET_ORDER_CRIT_A);
    auto fnEvalCriteria   = reinterpret_cast<FnEvalCriteria>(g_gameBase + RVA_EVAL_CRITERIA);
    auto fnSetFilterEnt   = reinterpret_cast<FnSetFilterEnt>(g_gameBase + RVA_SET_FILTER_ENTITY);

    PoolMeta incPool{};
    if (!ReadPoolMeta(RVA_LAW_INCIDENT_POOL, incPool)) return;
    PoolMeta pedPool{};
    if (!ReadPoolMeta(RVA_PED_POOL, pedPool)) return;
    PoolMeta ambPool{};
    bool ambPoolOk = ReadPoolMeta(RVA_AMBIENT_LAW_POOL, ambPool);

    uint32_t svc1Cap = 0, svc1Cnt = 0;
    uintptr_t svcTable = g_gameBase + RVA_DISPATCH_SERVICES;
    if (IsReadableMem(svcTable + sizeof(uintptr_t), sizeof(uintptr_t))) {
        uintptr_t svc1 = *reinterpret_cast<const uintptr_t*>(svcTable + sizeof(uintptr_t));
        if (svc1 && IsReadableMem(svc1, 0xC4)) {
            svc1Cap = *reinterpret_cast<const uint32_t*>(svc1 + 0xB8);
            svc1Cnt = *reinterpret_cast<const uint32_t*>(svc1 + 0xBC);
        }
    }

    uint32_t incLimit = incPool.count < 128u ? incPool.count : 128u;
    for (uint32_t i = 0; i < incLimit; ++i) {
        uint32_t fl = 0;
        if (!SafeReadT(incPool.flags + static_cast<uintptr_t>(i) * 4, fl)) continue;
        if ((fl & incPool.mask) != incPool.mask) continue;
        uintptr_t inc = incPool.base + static_cast<uintptr_t>(i) * incPool.stride;
        if (!IsReadableMem(inc, 0xB270)) continue;
        uint32_t activeState = *reinterpret_cast<const uint32_t*>(inc + 0x2B58);
        if (activeState != 1) continue;
        uint32_t susHandle = *reinterpret_cast<const uint32_t*>(inc + 0x2A78);
        if (susHandle == 0 || (g_fnIsLocalPlayer && g_fnIsLocalPlayer(susHandle))) continue;
        Track* tr = FindTrackBySlot(susHandle);
        uintptr_t susObj = 0;
        EntityRef susRef{};
        if (tr && tr->active) {
            susRef = tr->ref;
            if (g_fnResolve) susObj = g_fnResolve(&susRef);
        } else {
            uint32_t sIdx = susHandle & 0x1FFFFu;
            if (sIdx < pedPool.count) {
                uintptr_t cand = pedPool.base + static_cast<uintptr_t>(sIdx) * pedPool.stride;
                uint32_t candRaw = 0;
                if (SafeReadT(cand + 0x9C, candRaw) && candRaw == susHandle) {
                    susObj = cand;
                    g_fnBuildRef(reinterpret_cast<void*>(cand), &susRef, 2);
                }
            }
        }
        if (!susRef.Valid() || !DoesEntityExist(susRef)) continue;
        Vec3 susPos = Native_GetEntityCoords(susRef);
        uint32_t incB238 = *reinterpret_cast<const uint32_t*>(inc + 0xB238);
        uintptr_t orderMgr = *reinterpret_cast<const uintptr_t*>(inc + 0x2AB8);
        uintptr_t ordInfo = 0;
        uint8_t ordDes = 0, ordAct = 0, ordRecr = 0;
        if (orderMgr && IsReadableMem(orderMgr, 0x40)) {
            uintptr_t arrPtr = *reinterpret_cast<const uintptr_t*>(orderMgr + 0x10 + 1 * 0x10);
            uint16_t arrCnt  = *reinterpret_cast<const uint16_t*>(orderMgr + 0x18 + 1 * 0x10);
            if (arrPtr && arrCnt > 0 && arrCnt <= 32 && IsReadableMem(arrPtr, static_cast<size_t>(arrCnt) * 0x50)) {
                ordInfo = *reinterpret_cast<const uintptr_t*>(arrPtr + 0x20);
                ordDes  = *reinterpret_cast<const uint8_t*>(arrPtr + 0x35);
                ordAct  = *reinterpret_cast<const uint8_t*>(arrPtr + 0x36);
                ordRecr = *reinterpret_cast<const uint8_t*>(arrPtr + 0x41);
            }
        }
        void* critA = ordInfo ? fnGetOrderCritA(reinterpret_cast<void*>(ordInfo)) : nullptr;

        int32_t stageIdx = (orderMgr && IsReadableMem(orderMgr, 0x108))
            ? *reinterpret_cast<const int32_t*>(orderMgr + 0x104)
            : -99;
        int loggedVeh = 0;
        int loggedFoot = 0;
        uint32_t pedLimit = pedPool.count < 1024u ? pedPool.count : 1024u;
        for (uint32_t p = 0; p < pedLimit && !(loggedVeh >= 4 && loggedFoot >= 4); ++p) {
            if (pedPool.flags > 0x10000ULL && pedPool.mask != 0) {
                uint32_t pfl = 0;
                if (!SafeReadT(pedPool.flags + static_cast<uintptr_t>(p) * 4, pfl)) continue;
                if ((pfl & pedPool.mask) != pedPool.mask) continue;
            }
            uintptr_t copObj = pedPool.base + static_cast<uintptr_t>(p) * pedPool.stride;
            uint32_t copRaw = 0;
            if (!SafeReadT(copObj + 0x9C, copRaw) || copRaw == 0) continue;
            EntityRef copRef{};
            g_fnBuildRef(reinterpret_cast<void*>(copObj), &copRef, 2);
            if (!copRef.Valid() || !DoesEntityExist(copRef)) continue;
            if (!IsPedACopFast(copRaw, copRef) || IsPedDeadOrDying(copRef)) continue;
            int inVeh = IsPedInAnyVehicle(copRef, false) ? 1 : 0;
            if (inVeh && loggedVeh >= 4) continue;
            if (!inVeh && loggedFoot >= 4) continue;
            Vec3 cpos = Native_GetEntityCoords(copRef);
            float dx = cpos.x - susPos.x, dy = cpos.y - susPos.y, dz = cpos.z - susPos.z;
            float dist = std::sqrt(dx * dx + dy * dy + dz * dz);
            if (dist > 140.0f) continue;

            void* loc = fnGetLawOrder(copRaw);
            void* ord = nullptr;
            uint8_t queued = 0;
            if (loc && IsReadableMem(reinterpret_cast<uintptr_t>(loc), 0x34)) {
                queued = *reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(loc) + 0x30);
                uint32_t ordId = *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(loc) + 0x14);
                if (ordId != 0) ord = fnGetCOrder(ordId);
            }
            // Log both unassigned cops (ord==0) AND cops with an active COrder within 90m so passing patrol cars with patrol/other orders are never missed
            if (ord != nullptr && dist > 90.0f) continue;
            uint32_t oldIncId = 0;
            int sameInc = 0;
            if (ord != nullptr && IsReadableMem(reinterpret_cast<uintptr_t>(ord), 0x90)) {
                SafeReadT(reinterpret_cast<uintptr_t>(ord) + 0x88, oldIncId);
                void* oldInc = (oldIncId != 0 && g_fnGetIncident) ? g_fnGetIncident(oldIncId) : nullptr;
                sameInc = (oldInc == reinterpret_cast<void*>(inc)) ? 1 : 0;
            }
            uint32_t popTypeDiag = entity_script_guard::GetPopType(copObj);

            bool inAmbPool = false;
            if (ambPoolOk) {
                uint32_t ambLim = ambPool.count < 2048u ? ambPool.count : 2048u;
                for (uint32_t a = 0; a < ambLim; ++a) {
                    uint32_t afl = 0;
                    if (!SafeReadT(ambPool.flags + static_cast<uintptr_t>(a) * 4, afl)) continue;
                    if ((afl & ambPool.mask) != ambPool.mask) continue;
                    uintptr_t entry = ambPool.base + static_cast<uintptr_t>(a) * ambPool.stride;
                    uintptr_t owner = 0;
                    if (SafeReadT(entry + 0x8, owner) && (owner & ~0xFULL) == copObj) {
                        inAmbPool = true;
                        break;
                    }
                }
            }

            uint32_t law3C = 0;
            if (g_fnGetLawComp) {
                void* lc = g_fnGetLawComp(copRaw);
                if (lc && IsReadableMem(reinterpret_cast<uintptr_t>(lc), 0x40)) {
                    law3C = *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(lc) + 0x3C);
                }
            }
            int canRecr = fnCanRecruitPed(reinterpret_cast<void*>(inc), reinterpret_cast<void*>(copObj)) ? 1 : 0;
            int f0F20   = fnCanRecruit0F20(reinterpret_cast<void*>(copObj), reinterpret_cast<void*>(inc)) ? 1 : 0;
            int f1040   = fnCanRecruit1040(reinterpret_cast<void*>(copObj)) ? 1 : 0;
            // Sub-checks of 0x005E1040:
            int subB2F4 = reinterpret_cast<bool(*)(void*)>(g_gameBase + 0x00B2F490)(reinterpret_cast<void*>(copObj)) ? 1 : 0;
            uint32_t copA4 = 0;
            SafeReadT(copObj + 0xA4, copA4);
            int subA4 = ((copA4 & 0xFFFEu) != 0x7FFEu) ? 1 : 0;
            void* c34 = reinterpret_cast<void*(*)(uint32_t)>(g_gameBase + 0x04E591D0)(copRaw);
            int subC34b0 = c34 ? (reinterpret_cast<bool(*)(void*)>(g_gameBase + 0x00548080)(c34) ? 1 : 0) : -1;
            int sub9120 = (subC34b0 == 1) ? (reinterpret_cast<bool(*)(uint32_t)>(g_gameBase + 0x04E59120)(copRaw) ? 1 : 0) : -1;
            int subEBE0 = reinterpret_cast<bool(*)(uint32_t)>(g_gameBase + 0x04ECEBE0)(copRaw) ? 1 : 0;
            int distOk  = ordInfo ? (fnRecruitDistOk(reinterpret_cast<void*>(inc), reinterpret_cast<void*>(copObj), reinterpret_cast<void*>(ordInfo)) ? 1 : 0) : -1;
            int critOk  = -1;
            if (critA && susObj) {
                alignas(32) uint8_t filterCtx[0x120] = {};
                filterCtx[2] = 1;
                fnSetFilterEnt(filterCtx, 0, reinterpret_cast<void*>(susObj));
                fnSetFilterEnt(filterCtx, 1, reinterpret_cast<void*>(copObj));
                critOk = fnEvalCriteria(critA, filterCtx) ? 1 : 0;
            }
            LogMsg("[RECR-DIAG] inc=%u tr=%d sus=0x%X cop=0x%X dist=%.1f inVeh=%d loc=%d hasOrd=%d q=%u inPool=%d canRecr=%d f0F20=%d f1040=%d(b2=%d a4=%d c34=%d n91=%d eb=%d) distOk=%d critA=%d(ptr=%d) svc1q=%u/%u ord=%u/%u/r%u incB238=%u law3C=0x%X pop=%u stage=%d sameInc=%d oldInc=0x%X",
                   i, (tr && tr->active) ? 1 : 0, susHandle, copRaw, dist, inVeh, loc ? 1 : 0, ord ? 1 : 0, queued, inAmbPool ? 1 : 0,
                   canRecr, f0F20, f1040, subB2F4, subA4, subC34b0, sub9120, subEBE0, distOk, critOk, critA ? 1 : 0,
                   svc1Cnt, svc1Cap, ordAct, ordDes, ordRecr, incB238, law3C,
                   popTypeDiag, stageIdx, sameInc, oldIncId);
            if (subB2F4 == 0) {
                uint8_t f37 = 0; SafeReadT(copObj + 0x37, f37);
                uint32_t e8 = 0; SafeReadT(copObj + 0xE8, e8);
                uint32_t popType = (e8 >> 18) & 0xFu;

                int bE59 = -1;
                void* cFA = reinterpret_cast<void*(*)(uint32_t)>(g_gameBase + 0x04FA1860)(copRaw);
                if (cFA && IsReadableMem(reinterpret_cast<uintptr_t>(cFA) + 0xE59, 1)) {
                    bE59 = (*reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(cFA) + 0xE59) & 0x10) ? 1 : 0;
                }

                uint32_t t940 = reinterpret_cast<uint32_t(*)(uint32_t)>(g_gameBase + 0x04E23940)(copRaw);
                int c5125 = reinterpret_cast<bool(*)(void*, uint32_t)>(g_gameBase + 0x05125400)(reinterpret_cast<void*>(copObj), t940) ? 1 : 0;
                uint32_t r3e90 = reinterpret_cast<uint32_t(*)(void*)>(g_gameBase + 0x00263E90)(reinterpret_cast<void*>(copObj));

                int l22 = -1, lAE = -1;
                if (g_fnGetLawComp) {
                    void* lc = g_fnGetLawComp(copRaw);
                    if (lc && IsReadableMem(reinterpret_cast<uintptr_t>(lc), 0xB0)) {
                        l22 = (*reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(lc) + 0x22) & 0x4) ? 1 : 0;
                        lAE = (*reinterpret_cast<const uint8_t*>(reinterpret_cast<uintptr_t>(lc) + 0xAE) & 0x4) ? 1 : 0;
                    }
                }

                int c820 = -1;
                void* p820 = reinterpret_cast<void*(*)(uint32_t)>(g_gameBase + 0x04EDA820)(copRaw);
                if (p820 && IsReadableMem(reinterpret_cast<uintptr_t>(p820), 0x18)) {
                    uint32_t x10 = *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(p820) + 0x10);
                    uint32_t x14 = *reinterpret_cast<const uint32_t*>(reinterpret_cast<uintptr_t>(p820) + 0x14);
                    c820 = reinterpret_cast<bool(*)(uint32_t, uint32_t, uint32_t, uint32_t, uint8_t)>(
                        g_gameBase + 0x05478B60)(x10, x14, 0, 0, 1) ? 1 : 0;
                }

                LogMsg("[B2-DIAG] cop=0x%X f37=%u e59=%d t940=%u c5125=%d r3e90=0x%X pop=%u l22=%d lAE=%d c820=%d",
                       copRaw, f37 & 1u, bE59, t940, c5125, r3e90, popType, l22, lAE, c820);
            }
            if (inVeh) ++loggedVeh; else ++loggedFoot;
        }
    }
}

static void ReleaseAllPersisted(const char* reason);

static void ReloadRuntimeConfig() {
    auto clampStep = [](int& s) {
        if (s < 0) s = 0;
        else if (s > 0 && s < 5) s = 5;
        if (s > 3600) s = 3600;
    };

    const bool oldPop7    = g_cfg.filterPop7Peds;
    const bool oldPersist = g_cfg.persistWantedNpcs;
    const bool oldLoadCol = g_cfg.persistLoadCollision;

    g_cfg.missionGuardEnabled       = RdInt("mission_guard_enabled", g_cfg.missionGuardEnabled ? 1 : 0) != 0;
    g_cfg.missionGuardResumeDelayMs = RdInt("mission_guard_resume_delay_ms", g_cfg.missionGuardResumeDelayMs);
    g_cfg.requireFleeing            = RdInt("require_fleeing", g_cfg.requireFleeing ? 1 : 0) != 0;
    g_cfg.star1To2Sec               = RdInt("star_1_to_2_sec", g_cfg.star1To2Sec);
    g_cfg.star2To3Sec               = RdInt("star_2_to_3_sec", g_cfg.star2To3Sec);
    g_cfg.star3To4Sec               = RdInt("star_3_to_4_sec", g_cfg.star3To4Sec);
    g_cfg.star4To5Sec               = RdInt("star_4_to_5_sec", g_cfg.star4To5Sec);
    clampStep(g_cfg.star1To2Sec);
    clampStep(g_cfg.star2To3Sec);
    clampStep(g_cfg.star3To4Sec);
    clampStep(g_cfg.star4To5Sec);

    g_cfg.filterPop7Peds            = RdInt("filter_pop7_peds", g_cfg.filterPop7Peds ? 1 : 0) != 0;
    g_cfg.patrolQuotaBoostEnabled   = RdInt("patrol_quota_boost_enabled", g_cfg.patrolQuotaBoostEnabled ? 1 : 0) != 0;
    g_cfg.patrolQuotaStars[0]       = RdInt("patrol_quota_1star", g_cfg.patrolQuotaStars[0]);
    g_cfg.patrolQuotaStars[1]       = RdInt("patrol_quota_2star", g_cfg.patrolQuotaStars[1]);
    g_cfg.patrolQuotaStars[2]       = RdInt("patrol_quota_3star", g_cfg.patrolQuotaStars[2]);
    g_cfg.patrolQuotaStars[3]       = RdInt("patrol_quota_4star", g_cfg.patrolQuotaStars[3]);
    g_cfg.patrolQuotaStars[4]       = RdInt("patrol_quota_5star", g_cfg.patrolQuotaStars[4]);
    for (int i = 0; i < 5; ++i) {
        if (g_cfg.patrolQuotaStars[i] < 0)  g_cfg.patrolQuotaStars[i] = 0;
        if (g_cfg.patrolQuotaStars[i] > 12) g_cfg.patrolQuotaStars[i] = 12;
    }

    g_cfg.escapeTaskEnabled         = RdInt("escape_task_enabled", g_cfg.escapeTaskEnabled ? 1 : 0) != 0;
    g_cfg.escapeSpeed               = RdFloat("escape_speed", g_cfg.escapeSpeed);
    if (g_cfg.escapeSpeed < 0.0f) g_cfg.escapeSpeed = 0.0f;

    g_cfg.persistWantedNpcs         = RdInt("persist_wanted_npcs", g_cfg.persistWantedNpcs ? 1 : 0) != 0;
    g_cfg.persistMaxCount           = RdInt("persist_max_count", g_cfg.persistMaxCount);
    if (g_cfg.persistMaxCount < 1) g_cfg.persistMaxCount = 1;
    if (g_cfg.persistMaxCount > WantedPersistCoord::MAX_SLOTS) g_cfg.persistMaxCount = WantedPersistCoord::MAX_SLOTS;
    g_cfg.persistMinDistance        = RdFloat("persist_min_distance", g_cfg.persistMinDistance);
    if (g_cfg.persistMinDistance < 0.0f)   g_cfg.persistMinDistance = 0.0f;
    if (g_cfg.persistMinDistance > 500.0f) g_cfg.persistMinDistance = 500.0f;
    g_cfg.persistMaxDistance        = RdFloat("persist_max_distance", g_cfg.persistMaxDistance);
    if (g_cfg.persistMaxDistance > 0.0f) {
        if (g_cfg.persistMaxDistance < 100.0f)   g_cfg.persistMaxDistance = 100.0f;
        if (g_cfg.persistMaxDistance > 20000.0f) g_cfg.persistMaxDistance = 20000.0f;
    } else {
        g_cfg.persistMaxDistance = 0.0f;
    }
    g_cfg.persistLoadCollision      = RdInt("persist_load_collision", g_cfg.persistLoadCollision ? 1 : 0) != 0;
    g_cfg.persistMaxDurationSec     = RdInt("persist_max_duration_sec", g_cfg.persistMaxDurationSec);
    if (g_cfg.persistMaxDurationSec < 0) g_cfg.persistMaxDurationSec = 0;
    else if (g_cfg.persistMaxDurationSec > 0 && g_cfg.persistMaxDurationSec < 15) g_cfg.persistMaxDurationSec = 15;
    if (g_cfg.persistMaxDurationSec > 1800) g_cfg.persistMaxDurationSec = 1800;

    g_cfg.armedNoFleeWanted         = RdInt("armed_noflee_wanted", g_cfg.armedNoFleeWanted ? 1 : 0) != 0;
    g_cfg.armedNoFleeFreeroam       = RdInt("armed_noflee_freeroam", g_cfg.armedNoFleeFreeroam ? 1 : 0) != 0;
    g_cfg.armedNoFleeBreakFlee      = RdInt("armed_noflee_break_flee", g_cfg.armedNoFleeBreakFlee ? 1 : 0) != 0;
    g_cfg.testSpawnKeyEnabled       = RdInt("test_spawn_key_enabled", g_cfg.testSpawnKeyEnabled ? 1 : 0) != 0;
    g_cfg.testSpawnStars            = RdInt("test_spawn_stars", g_cfg.testSpawnStars);
    if (g_cfg.testSpawnStars < 1) g_cfg.testSpawnStars = 1;
    if (g_cfg.testSpawnStars > 5) g_cfg.testSpawnStars = 5;
    const bool newDebugLog          = RdInt("debug_log", g_cfg.debugLog ? 1 : 0) != 0;

    if (g_cfg.missionGuardResumeDelayMs < 0)     g_cfg.missionGuardResumeDelayMs = 0;
    if (g_cfg.missionGuardResumeDelayMs > 10000) g_cfg.missionGuardResumeDelayMs = 10000;
    g_missionGuard.enabled = g_cfg.missionGuardEnabled;
    g_missionGuard.resumeDelayMs = static_cast<DWORD>(g_cfg.missionGuardResumeDelayMs);

    if (oldPop7 != g_cfg.filterPop7Peds && !g_missionSuspended.load(std::memory_order_acquire)) {
        if (g_cfg.filterPop7Peds) {
            RestoreSingleCallRedirect("Pop7PatrolRecruit", RVA_CALL_POP7_PATROL_RECRUIT,
                                      g_pop7PatrolGatePatched, g_origPop7PatrolGateBytes);
        } else {
            uintptr_t stubIdle = 0, stubReassign = 0, stubPop7 = 0;
            if (EnsureRecruitHookStubs(stubIdle, stubReassign, stubPop7)) {
                InstallSingleCallRedirect("Pop7PatrolRecruit",
                                          RVA_CTX_POP7_PATROL_RECRUIT, RVA_CALL_POP7_PATROL_RECRUIT,
                                          EXPECTED_GATE7_POP7_PATROL_RECRUIT, sizeof(EXPECTED_GATE7_POP7_PATROL_RECRUIT),
                                          stubPop7, g_pop7PatrolGatePatched, g_origPop7PatrolGateBytes);
            }
        }
    }

    if (oldPersist && !g_cfg.persistWantedNpcs) {
        ReleaseAllPersisted("settings_disabled");
    } else {
        if (oldLoadCol && !g_cfg.persistLoadCollision) {
            for (int i = 0; i < MAX_PERSIST_SLOTS; ++i) {
                PersistedSuspect& ps = g_persisted[i];
                if (!ps.active) continue;
                if (ps.vehColApplied && ps.veh.Valid()) {
                    SetEntityCollisionPersistence(ps.veh, false);
                    ps.vehColApplied = false;
                }
                if (ps.pedColApplied && ps.ped.Valid()) {
                    SetEntityCollisionPersistence(ps.ped, false);
                    ps.pedColApplied = false;
                }
            }
        }
        while (CountActivePersisted() > g_cfg.persistMaxCount) {
            PersistedSuspect* worst = nullptr;
            for (int i = 0; i < MAX_PERSIST_SLOTS; ++i) {
                if (!g_persisted[i].active) continue;
                if (!worst || g_persisted[i].lastDistPlr > worst->lastDistPlr) worst = &g_persisted[i];
            }
            if (!worst) break;
            ReleasePersistedSlot(*worst, "settings_max_count", true);
        }
    }

    if (newDebugLog && !g_logFile) {
        char tmp[MAX_PATH] = {}; GetTempPathA(MAX_PATH, tmp);
        char logPath[MAX_PATH] = {};
        std::snprintf(logPath, sizeof(logPath), "%sPursuitDispatch.log", tmp);
        g_logFile = fopen(logPath, "a");
    } else if (!newDebugLog && g_logFile) {
        fflush(g_logFile);
        fclose(g_logFile);
        g_logFile = nullptr;
    }
    g_cfg.debugLog = newDebugLog;

    LogMsg("[SETTINGS] Hot-reloaded PursuitDispatch.ini (pop7=%d pop7Gate=%d guard=%d persist=%d max=%d dist=%.0fm col=%d maxDur=%ds debugLog=%d)",
           g_cfg.filterPop7Peds ? 1 : 0, g_pop7PatrolGatePatched ? 1 : 0,
           g_cfg.missionGuardEnabled ? 1 : 0, g_cfg.persistWantedNpcs ? 1 : 0,
           g_cfg.persistMaxCount, g_cfg.persistMaxDistance,
           g_cfg.persistLoadCollision ? 1 : 0, g_cfg.persistMaxDurationSec,
           g_cfg.debugLog ? 1 : 0);
}

static void ScriptMain() {
    LogMsg("=== PursuitDispatch v1.32 started (tick=%dms requireFleeing=%d speedMin=%.2f minStars=%d starSteps=%d/%d/%d/%ds nativeAutoPatch=%d(active=%d/%zu) idleCopPatch=%d(%d) staleOrdPatch=%d(%d) filterPop7=%d pop7Patch=%d patrolQuota=%d(%d/%d/%d/%d/%d) manualDispatch=%d dispatchInitial=%d dispatchTier=%d dispatchInterval=%d-%ds escapeTask=%d escapeSpeed=%.1f escapeReissue=%dms maxReq=%d attachDesc=%d testKey=%d(0x%02X shift=%d dist=%.1fm road=%d nativeReport=%d testStars=%d persist=%d(max=%d dist=%.0fm col=%d maxDur=%ds) armedNoFlee=w:%d/f:%d(r=%.0fm brk=%d) diagOrd=%d diagRecr=%d spawnVeh=%d spawnPed=%d) ===",
           g_cfg.tickMs, g_cfg.requireFleeing ? 1 : 0, g_cfg.fleeSpeedMin, g_cfg.minStars,
           g_cfg.star1To2Sec, g_cfg.star2To3Sec, g_cfg.star3To4Sec, g_cfg.star4To5Sec,
           g_cfg.nativeAutoDispatchPatch ? 1 : 0, g_autoDispatchPatchedCount, kAutoDispatchGateCount,
           g_cfg.freeroamIdleCopRecruit ? 1 : 0, g_idleCopGatePatched ? 1 : 0,
           g_cfg.freeroamStaleOrderReassign ? 1 : 0, g_staleOrdGatePatched ? 1 : 0,
           g_cfg.filterPop7Peds ? 1 : 0, g_pop7PatrolGatePatched ? 1 : 0,
           g_cfg.patrolQuotaBoostEnabled ? 1 : 0,
           g_cfg.patrolQuotaStars[0], g_cfg.patrolQuotaStars[1], g_cfg.patrolQuotaStars[2],
           g_cfg.patrolQuotaStars[3], g_cfg.patrolQuotaStars[4],
           g_cfg.manualDispatchEnabled ? 1 : 0,
           g_cfg.dispatchInitial ? 1 : 0, g_cfg.dispatchOnTier ? 1 : 0,
           g_cfg.dispatchIntervalMinSec, g_cfg.dispatchIntervalMaxSec,
           g_cfg.escapeTaskEnabled ? 1 : 0, g_cfg.escapeSpeed, g_cfg.escapeReissueMs,
           g_cfg.maxDispatchRequests, g_cfg.attachDescription ? 1 : 0,
           g_cfg.testSpawnKeyEnabled ? 1 : 0, g_cfg.testSpawnKeyVk, g_cfg.testSpawnRequireShift ? 1 : 0,
           g_cfg.testSpawnDistance, g_cfg.testSpawnSnapRoad ? 1 : 0, g_cfg.testSpawnUseNativeReportCrime ? 1 : 0,
           g_cfg.testSpawnStars,
           g_cfg.persistWantedNpcs ? 1 : 0, g_cfg.persistMaxCount, g_cfg.persistMaxDistance, g_cfg.persistLoadCollision ? 1 : 0, g_cfg.persistMaxDurationSec,
           g_cfg.armedNoFleeWanted ? 1 : 0, g_cfg.armedNoFleeFreeroam ? 1 : 0, g_cfg.armedNoFleeRadius, g_cfg.armedNoFleeBreakFlee ? 1 : 0,
           g_cfg.diagOrderLog ? 1 : 0, g_cfg.diagRecruitLog ? 1 : 0, vh::spawnVehicle ? 1 : 0, vh::spawnPed ? 1 : 0);
    LogMsg("[MISSION-GUARD] enabled=%d resumeDelayMs=%d flag=%d", g_cfg.missionGuardEnabled ? 1 : 0,
           g_cfg.missionGuardResumeDelayMs, mission_guard::ReadMissionFlag(g_gameBase) ? 1 : 0);
    RefreshGameLanguage(GetTickCount64(), true);
    const DWORD pollMs = 50u;
    const bool hasCutsceneNative = IsNativeAvailable(mission_guard::HASH_IS_CUTSCENE_PLAYING);
    const DWORD myPid = GetCurrentProcessId();
    DWORD lastStats = GetTickCount();
    DWORD lastDiagMs = 0;
    DWORD lastPursuitTickMs = 0;
    DWORD lastPatchRetryMs = 0;
    bool testKeyWasDown = false;
    DWORD lastTestSpawnMs = 0;
    while (!g_stopRequested.load(std::memory_order_acquire)) {
        DWORD now = GetTickCount();
        const bool doTick = (lastPursuitTickMs == 0 || (now - lastPursuitTickMs) >= static_cast<DWORD>(g_cfg.tickMs));
        if (doTick) {
            lastPursuitTickMs = now;
            bool cutscenePlaying = false;
            if (hasCutsceneNative) {
                vh::nativeInit(mission_guard::HASH_IS_CUTSCENE_PLAYING);
                uint64_t* r = vh::nativeCall();
                cutscenePlaying = r && ((r[0] & 0xFF) != 0);
            }
            auto mt = g_missionGuard.Update(g_gameBase, now, cutscenePlaying);
            if (mt == mission_guard::kEntered) {
                LogMsg("[MISSION-GUARD] SUSPEND mission=%d pedSwap=%d cutscene=%d — restoring engine patches and ending all pursuit tracks",
                       g_missionGuard.lastMissionFlag ? 1 : 0,
                       g_missionGuard.lastPedSwap ? 1 : 0,
                       g_missionGuard.lastCutscene ? 1 : 0);
                g_missionSuspended.store(true, std::memory_order_release);
                RestoreNativeAutoDispatchPatch();
                g_scanner.Maintain(GetTickCount64(), false);
                lastPatchRetryMs = now;
                for (int i = 0; i < MAX_TRACKS; ++i) if (g_tracks[i].active) CleanupTrack(g_tracks[i], now, "mission_guard");
                ReleaseAllPersisted("mission_guard");
                ClearAllArmedSlots();
                ClearAllVehEscapes();
            } else if (mt == mission_guard::kExited) {
                LogMsg("[MISSION-GUARD] RESUME flag=0 — reinstalling engine patches");
                g_missionSuspended.store(false, std::memory_order_release);
                InstallNativeAutoDispatchPatch();
            } else if (!g_missionGuard.IsSuspended() && g_missionSuspended.load(std::memory_order_acquire)) {
                // Mission/PedSwap cleared between DllMain and first ScriptMain tick.
                g_missionSuspended.store(false, std::memory_order_release);
                InstallNativeAutoDispatchPatch();
            }
            if (g_missionGuard.IsSuspended()) {
                if (AnyEnginePatchInstalled() && (now - lastPatchRetryMs) >= 1000u) {
                    lastPatchRetryMs = now;
                    RestoreNativeAutoDispatchPatch();
                }
                vh::scriptWait(static_cast<DWORD>(g_cfg.tickMs));
                continue;
            }
            fast_mem::BeginTick(now);
            static uint32_t s_peoSettingsSeq = 0;
            if (PeoSettingsCoord::PollModuleChanged(PeoSettingsCoord::MOD_PURSUIT_DISPATCH, s_peoSettingsSeq)) {
                ReloadRuntimeConfig();
            }
            const ULONGLONG now64 = GetTickCount64();
            RefreshGameLanguage(now64);
            TickPursuit(now, now64);
            ApplyPatrolQuotaBoost();
            bool anyActive = false;
            for (int i = 0; i < MAX_TRACKS; ++i) if (g_tracks[i].active) { anyActive = true; break; }
            g_scanner.Maintain(now64, anyActive);
            if ((g_cfg.diagOrderLog || g_cfg.diagRecruitLog) && (lastDiagMs == 0 || (now - lastDiagMs) >= 2000u)) {
                lastDiagMs = now;
                if (g_cfg.diagOrderLog) DumpDispatchOrderDiag();
                if (g_cfg.diagRecruitLog) DumpRecruitDiag();
            }
            if (g_cfg.debugLog && g_logFile && (now - lastStats) >= 10000u) {
                lastStats = now; int active = 0; for (int i = 0; i < MAX_TRACKS; ++i) if (g_tracks[i].active) ++active;
                LogMsg("[STATS] activeTracks=%d persisted=%d armedNoFlee=%d(brk=%u) idleCopUnlocked=%u staleOrderReassigned=%u presetIncProt=%u pop7CopUnlocked=%u",
                       active,
                       CountActivePersisted(),
                       CountActiveArmedNoFlee(),
                       g_statArmedFleeBroken,
                       g_statIdleCopUnlocked.load(std::memory_order_relaxed),
                       g_statStaleOrderReassigned.load(std::memory_order_relaxed),
                       g_statPresetIncProtected.load(std::memory_order_relaxed),
                       g_statPop7CopUnlocked.load(std::memory_order_relaxed));
            }
        }
        if (g_missionGuard.IsSuspended()) {
            vh::scriptWait(static_cast<DWORD>(g_cfg.tickMs));
            continue;
        }
        if (g_cfg.testSpawnKeyEnabled && g_cfg.testSpawnKeyVk > 0) {
            HWND fg = GetForegroundWindow();
            DWORD fgPid = 0;
            if (fg) GetWindowThreadProcessId(fg, &fgPid);
            bool focused = (fgPid == myPid);
            bool shiftDown = !g_cfg.testSpawnRequireShift || ((GetAsyncKeyState(VK_SHIFT) & 0x8000) != 0);
            bool keyDown = focused && shiftDown && ((GetAsyncKeyState(g_cfg.testSpawnKeyVk) & 0x8000) != 0);
            if (keyDown && !testKeyWasDown && (now - lastTestSpawnMs) >= 2500u) {
                lastTestSpawnMs = now;
                SpawnPursuitTestVehicle(now);
            }
            testKeyWasDown = keyDown;
            vh::scriptWait(pollMs);
        } else {
            vh::scriptWait(static_cast<DWORD>(g_cfg.tickMs));
        }
    }
    for (int i = 0; i < MAX_TRACKS; ++i) if (g_tracks[i].active) CleanupTrack(g_tracks[i], GetTickCount(), "script_exit");
    ReleaseAllPersisted("script_exit");
    ClearAllArmedSlots();
    LogMsg("ScriptMain exiting cleanly");
}

BOOL APIENTRY DllMain(HMODULE hMod, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hMod);
        g_hModule = hMod;
        InitPathsAndConfig();
        if (!vh::Init()) { if (g_logFile) fprintf(g_logFile, "[INIT] ViceHook.dll exports not found — mod disabled\n"); return TRUE; }
        g_gameBase = vh::getGameBase();
        uint32_t ts = 0;
        if (!g_gameBase || !ValidateGameTimestamp(g_gameBase, ts)) {
            LogMsg("[INIT] Unsupported game build (base=0x%llX timestamp=%u, expected=%u) — mod disabled",
                   (unsigned long long)g_gameBase, ts, EXPECTED_PE_TIMESTAMP);
            return TRUE;
        }
        g_fnResolve = reinterpret_cast<FnResolveEntity>(g_gameBase + RVA_RESOLVE_ENTITY);
        g_fnBuildRef = reinterpret_cast<FnBuildRef>(g_gameBase + RVA_BUILD_ENTITY_REF);
        g_fnGetLawComp = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_LAW_COMP);
        g_fnIsPedACop = reinterpret_cast<FnIsPedACopEng>(g_gameBase + RVA_IS_PED_A_COP);
        g_fnIsLocalPlayer = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_IS_LOCAL_PLAYER);
        g_fnIsPlayerCompanion = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_IS_PLAYER_COMPANION);
        g_fnHasC4A = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_HAS_PED_C4A);
        g_fnGetC4A = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_C4A);
        g_fnHasC40 = reinterpret_cast<FnSlotBool>(g_gameBase + RVA_HAS_PED_C40);
        g_fnAttachC4A = reinterpret_cast<FnAttachPedComp>(g_gameBase + RVA_ATTACH_PED_C4A);
        g_fnAttachC40 = reinterpret_cast<FnAttachPedComp>(g_gameBase + RVA_ATTACH_PED_C40);
        g_fnThreshold = reinterpret_cast<FnWantedThreshold>(g_gameBase + RVA_WANTED_THRESHOLD);
        g_fnCrimeDescHash = reinterpret_cast<FnResolveCrimeHash>(g_gameBase + RVA_CRIME_DESC_HASH);
        g_fnReportInit = reinterpret_cast<FnCrimeReportInit>(g_gameBase + RVA_CRIME_REPORT_INIT);
        g_fnReportSetup = reinterpret_cast<FnCrimeReportSetup>(g_gameBase + RVA_CRIME_REPORT_SETUP);
        g_fnCapturePedDesc = reinterpret_cast<FnCapturePedDesc>(g_gameBase + RVA_CAPTURE_PED_DESC);
        g_fnCaptureVehDesc = reinterpret_cast<FnCaptureVehDesc>(g_gameBase + RVA_CAPTURE_VEH_DESC);
        g_fnReportFin = reinterpret_cast<FnCrimeReportFin>(g_gameBase + RVA_CRIME_REPORT_FIN);
        g_fnReportCrime = reinterpret_cast<FnLawReportCrime>(g_gameBase + RVA_LAW_REPORT_CRIME);
        g_fnRaiseWanted = reinterpret_cast<FnRaiseWanted>(g_gameBase + RVA_RAISE_WANTED);
        g_fnClearWanted = reinterpret_cast<FnClearWanted>(g_gameBase + RVA_CLEAR_WANTED);
        g_fnGetLawOrder = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PED_LAW_ORDER);
        g_fnGetCOrder = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_CORDER);
        g_fnGetIncident = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_INCIDENT_BY_ID);
        g_fnResolvePedByRaw = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_RESOLVE_PED_BY_RAW);
        g_fnGetPercComp = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_GET_PERCEPTION_COMP);
        g_fnGetPercEntry = reinterpret_cast<FnPercEntry>(g_gameBase + RVA_GET_PERCEPTION_ENTRY);
        g_fnLocalToWorld = reinterpret_cast<FnLocalToWorld>(g_gameBase + RVA_LOCAL_TO_WORLD);
        g_fnOrigCheckDispType = reinterpret_cast<FnCheckDispType>(g_gameBase + RVA_ORIG_CHECK_DISP_TYPE);
        g_fnOrigCanReassign = reinterpret_cast<FnCanReassignOld>(g_gameBase + RVA_ORIG_CAN_REASSIGN);
        g_fnOrigGetLawCompB2 = reinterpret_cast<FnSlotPtr>(g_gameBase + RVA_ORIG_GET_LAW_COMP_B2);
        bool acInit = ArrestCoord::Init();
        bool wpInit = WantedPersistCoord::Init();
        g_scanner.Init(g_gameBase);
        LogMsg("[INIT] GTA VI v1.0.2.1 verified (base=0x%llX ts=%u); ArrestCoord init=%d WantedPersistCoord init=%d",
               (unsigned long long)g_gameBase, ts, acInit ? 1 : 0, wpInit ? 1 : 0);
        if (g_cfg.enabled) {
            const bool initMission = g_cfg.missionGuardEnabled &&
                (mission_guard::ReadMissionFlag(g_gameBase) || mission_guard::ReadPedSwapActive(g_gameBase));
            g_missionSuspended.store(initMission, std::memory_order_release);
            if (!initMission) {
                InstallNativeAutoDispatchPatch();
            } else {
                LogMsg("[INIT] Mission/PedSwap flag already active — deferring engine patches until MissionGuard resumes");
            }
            vh::scriptRegister(hMod, ScriptMain);
        } else {
            LogMsg("[INIT] Disabled via PursuitDispatch.ini");
        }
    } else if (reason == DLL_PROCESS_DETACH) {
        g_stopRequested.store(true, std::memory_order_release);
        g_missionSuspended.store(true, std::memory_order_release);
        if (vh::scriptUnregister) vh::scriptUnregister(hMod);
        RestoreNativeAutoDispatchPatch();
        FreeRecruitHookStubs();
        g_scanner.Shutdown(false);
        WantedPersistCoord::Shutdown(false);
        ArrestCoord::Shutdown(false);
        PeoSettingsCoord::Shutdown();
        if (g_logFile) { fflush(g_logFile); fclose(g_logFile); g_logFile = nullptr; }
    }
    return TRUE;
}
